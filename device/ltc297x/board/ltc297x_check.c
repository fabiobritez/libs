/*
 * ltc297x_check - board test of the ltc297x library, LTC2975 and LTC2972.
 *
 * Levels, one per run (LEEME.md, "Prueba en la placa", has the exact list
 * of what each one emits):
 * - no option: reads only. Not one write to a chip, not even PAGE; the tap
 *   checks it;
 * - -p: also writes PAGE (nothing else), saved first and restored at the
 *   end, also after a failure or a signal;
 * - -u (one chip): also writes USER_DATA_04, a scratch register without
 *   electrical effect, and restores it;
 * - -s (one chip): the set_ functions write back, to every limit they
 *   handle, the value it already has; PAGE is restored at the end.
 * No option writes a value that differs from what the chip holds in a
 * register with an effect, and none touches OPERATION, ON_OFF_CONFIG,
 * STORE_USER_ALL, CLEAR_FAULTS, the EEPROM or the global address 0x5B.
 *
 * Every call with invalid arguments goes to an instance whose bus is not
 * an open adapter (test/test_ltc297x.c): safety never depends on the code
 * under test.
 *
 * Exit status 0 if every check passed, 1 otherwise. Lines ending in "ok" or
 * "FAIL" are checks, "BUSY" a check not counted because the chip was busy;
 * the rest is a report. SUMMARY lines have a fixed format for grep.
 */
#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "i2c.h"
#include "pmbus.h"
#include "ltc297x.h"

static int failures;

static void check(const char *name, int ok)
{
	printf("  %-62s %s\n", name, ok ? "ok" : "FAIL");
	if (!ok)
		failures++;
}

/* The PC tests: same tables, vectors and argument checks, this compiler. */
#define LTC297X_PURE_ONLY
#include "../test/test_ltc297x.c"

#define CHIPS_MAX 8
#define LTC_GLOBAL 0x5b
#define ARA 0x0c
#define CUTOFF 3
#define ROUNDS_DEFAULT 100
#define LOG_MAX 4096
#define ARG_TIMEOUT_S 20
#define CHANNELS_MAX 4

#define C_PAGE 0x00
#define C_VOUT_MODE 0x20
#define C_VOUT_COMMAND 0x21
#define C_USER_DATA_04 0xb4
#define C_MFR_COMMON 0xef
#define COMMON_NOT_BUSY 0x40
#define VOUT_MODE_VALUE 0x13

static const struct {
	int code;
	const char *name;
} errno_names[] = {
	{ EREMOTEIO, "EREMOTEIO" }, { EIO, "EIO" }, { ENXIO, "ENXIO" },
	{ ETIMEDOUT, "ETIMEDOUT" }, { EAGAIN, "EAGAIN" },
	{ ESHUTDOWN, "ESHUTDOWN" }, { EOPNOTSUPP, "EOPNOTSUPP" },
	{ ENODEV, "ENODEV" }, { EPROTO, "EPROTO" }, { EINVAL, "EINVAL" },
	{ EBUSY, "EBUSY" }, { EPERM, "EPERM" }, { EMSGSIZE, "EMSGSIZE" },
	{ ENOENT, "ENOENT" }, { ENOTTY, "ENOTTY" }, { EACCES, "EACCES" },
	{ EINTR, "EINTR" }, { EBADMSG, "EBADMSG" }, { ERANGE, "ERANGE" },
	{ EBADF, "EBADF" }, { ENODATA, "ENODATA" },
};

#define LEVEL_READ 0
#define LEVEL_PAGE 1
#define LEVEL_USER 2
#define LEVEL_SET 3

static const char *const level_names[4] = {
	"read_only", "page", "user_data", "set_same"
};

static struct {
	unsigned bus;
	unsigned addrs[CHIPS_MAX];
	int optional[CHIPS_MAX];
	unsigned n_addrs;
	unsigned rounds;
	int level;
} opt;


/* --- output -------------------------------------------------------------- */

static const char *ename(int code)
{
	size_t i;

	if (code < 0)
		code = -code;
	for (i = 0; i < sizeof(errno_names) / sizeof(errno_names[0]); i++)
		if (errno_names[i].code == code)
			return errno_names[i].name;
	return "E?";
}

static const char *rstr(int r, char *buf, size_t size)
{
	if (r >= 0)
		snprintf(buf, size, "%d", r);
	else
		snprintf(buf, size, "-%s (%d)", ename(r), -r);
	return buf;
}

/* "-EREMOTEIO(121)": the SUMMARY form, without spaces. */
static const char *sstr(int r, char *buf, size_t size)
{
	if (r >= 0)
		snprintf(buf, size, "%d", r);
	else
		snprintf(buf, size, "-%s(%d)", ename(r), -r);
	return buf;
}

static volatile sig_atomic_t stop;
static struct i2c *bus;

/* --- tap ----------------------------------------------------------------- */

struct tap_entry {
	pthread_t thread;
	unsigned addr;
	size_t tx_len, rx_len;
	uint8_t tx[8], rx[260];
	int rx_null;
	int result;
};

/* Written by the tap, which runs with the bus held: no lock of its own. */
static struct {
	int recording;
	unsigned count;
	struct tap_entry e[LOG_MAX];
} tlog;

/*
 * The guard: what the step running now may write, checked by the tap on
 * every transaction, whatever the library under test does. Anything else,
 * and every read of a command that is never read (own list, REGISTROS.md
 * 6.4, not the library's flags), stops the whole run.
 */
#define G_NONE 0	/* no write at all */
#define G_PAGE 1	/* PAGE, below the number of channels */
#define G_USER 2	/* USER_DATA_04 */
#define G_SAME 3	/* PAGE = page, and the codes in same[] with their value */
#define G_RESTORE 4	/* PAGE = page, USER_DATA_04 = ud: the saved values */
#define SAME_MAX 10

static struct {
	int mode;
	unsigned addr;
	unsigned channels;
	unsigned page;
	uint32_t ud;
	unsigned n;
	uint8_t code[SAME_MAX];
	uint16_t val[SAME_MAX];
} guard;

static volatile sig_atomic_t aborted;
static char abort_why[160];
static int abort_page;		/* the frame that aborted was a PAGE write */
static char abort_left[1024];	/* what the call in progress left changed */

/* MFR_FAULT_LOG, MFR_EE_DATA, the Command Plus ones, EEPROM unlock/erase. */
static const uint8_t never_read[] = { 0xee, 0xbf, 0xc8, 0xc9, 0xca, 0xbd, 0xbe };

static int never_read_code(uint8_t code)
{
	size_t i;

	for (i = 0; i < sizeof(never_read); i++)
		if (never_read[i] == code)
			return 1;
	return 0;
}

static int write_allowed(unsigned addr, const uint8_t *tx, size_t n)
{
	unsigned i, v;

	if (addr != guard.addr || n < 2)
		return 0;
	v = n == 3 ? tx[1] : n == 4 ? (unsigned)(tx[1] | tx[2] << 8) : 0x10000u;
	if (tx[0] == 0x00 && n == 3) {
		switch (guard.mode) {
		case G_PAGE:
			return v < guard.channels;
		case G_SAME:
		case G_RESTORE:
			return v == guard.page;
		}
		return 0;
	}
	if (guard.mode == G_USER)
		return tx[0] == 0xb4 && n == 4;
	if (guard.mode == G_RESTORE)
		return tx[0] == 0xb4 && n == 4 && v == guard.ud;
	if (guard.mode == G_SAME)
		for (i = 0; i < guard.n; i++)
			if (guard.code[i] == tx[0] && n == 4 && guard.val[i] == v)
				return 1;
	return 0;
}

static void guard_check(unsigned addr, const uint8_t *tx, size_t tx_len,
			size_t rx_len)
{
	size_t k;
	int len;

	if (!tx_len || aborted)
		return;
	if (rx_len ? !never_read_code(tx[0]) : write_allowed(addr, tx, tx_len))
		return;
	len = snprintf(abort_why, sizeof(abort_why), "%s at 0x%02X:",
		       rx_len ? "read of a command never read" :
		       "write not allowed in this step", addr);
	for (k = 0; k < tx_len && k < 4 && len > 0 &&
	     (size_t)len < sizeof(abort_why) - 4; k++)
		len += snprintf(abort_why + len, sizeof(abort_why) - (size_t)len,
				" %02X", tx[k]);
	abort_page = !rx_len && tx[0] == 0x00;
	aborted = 1;
	stop = 1;
}

static void guard_set(int mode)
{
	i2c_lock(bus);
	guard.mode = mode;
	i2c_unlock(bus);
}

static void tap(void *ctx, unsigned addr, const uint8_t *tx, size_t tx_len,
		const uint8_t *rx, size_t rx_len, int result)
{
	struct tap_entry *e;

	(void)ctx;
	guard_check(addr, tx, tx_len, rx_len);
	if (!tlog.recording)
		return;
	if (tlog.count < LOG_MAX) {
		e = &tlog.e[tlog.count];
		e->thread = pthread_self();
		e->addr = addr;
		e->tx_len = tx_len;
		e->rx_len = rx_len;
		memset(e->tx, 0, sizeof(e->tx));
		memset(e->rx, 0, sizeof(e->rx));
		if (tx)
			memcpy(e->tx, tx, tx_len < sizeof(e->tx) ? tx_len :
			       sizeof(e->tx));
		if (rx)
			memcpy(e->rx, rx, rx_len < sizeof(e->rx) ? rx_len :
			       sizeof(e->rx));
		e->rx_null = rx == NULL;
		e->result = result;
	}
	tlog.count++;
}

static void tap_on(void)
{
	i2c_lock(bus);
	tlog.count = 0;
	tlog.recording = 1;
	i2c_unlock(bus);
}

static void tap_off(void)
{
	i2c_lock(bus);
	tlog.recording = 0;
	i2c_unlock(bus);
}

static unsigned tap_n(void)
{
	return tlog.count < LOG_MAX ? tlog.count : LOG_MAX;
}

static void tap_dump(const char *indent)
{
	unsigned i;
	size_t k;
	char s[32];

	for (i = 0; i < tap_n(); i++) {
		const struct tap_entry *e = &tlog.e[i];

		printf("%s0x%02X tx", indent, e->addr);
		for (k = 0; k < e->tx_len && k < sizeof(e->tx); k++)
			printf(" %02X", e->tx[k]);
		printf(", rx %u:", (unsigned)e->rx_len);
		for (k = 0; !e->rx_null && k < e->rx_len && k < 16; k++)
			printf(" %02X", e->rx[k]);
		printf("%s, %s\n", e->rx_len > 16 ? " ..." : "",
		       rstr(e->result, s, sizeof(s)));
	}
}

/* Bitwise CRC-8, polynomial 0x07: the reference, not pmbus_crc8. */
static uint8_t bit_crc8(uint8_t crc, const uint8_t *p, size_t n)
{
	size_t i;
	int bit;

	for (i = 0; i < n; i++) {
		crc = (uint8_t)(crc ^ p[i]);
		for (bit = 0; bit < 8; bit++)
			crc = (uint8_t)(crc & 0x80 ? (crc << 1) ^ 0x07 : crc << 1);
	}
	return crc;
}

static int is_write(const struct tap_entry *e)
{
	return e->rx_len == 0;
}

/* e is a successful read of cmd, n data bytes and a correct PEC. */
static int read_ok(const struct tap_entry *e, unsigned addr, uint8_t cmd,
		   size_t n)
{
	uint8_t h[3];

	if (e->addr != addr || e->result || e->tx_len != 1 || e->tx[0] != cmd ||
	    e->rx_len != n + 1 || e->rx_null)
		return 0;
	h[0] = (uint8_t)(addr << 1);
	h[1] = cmd;
	h[2] = (uint8_t)(addr << 1 | 1);
	return e->rx[n] == bit_crc8(bit_crc8(0, h, 3), e->rx, n);
}

/* e writes exactly cmd and the n bytes of data, with a correct PEC. */
static int write_ok(const struct tap_entry *e, unsigned addr, uint8_t cmd,
		    const uint8_t *data, size_t n)
{
	uint8_t f[4];

	f[0] = (uint8_t)(addr << 1);
	if (e->addr != addr || e->result || e->rx_len != 0 ||
	    e->tx_len != n + 2 || e->tx[0] != cmd ||
	    (n && memcmp(e->tx + 1, data, n) != 0))
		return 0;
	memcpy(f + 1, e->tx, n + 1);
	return e->tx[n + 1] == bit_crc8(0, f, n + 2);
}

static int page_ok(const struct tap_entry *e, unsigned addr, unsigned page)
{
	uint8_t p = (uint8_t)page;

	return write_ok(e, addr, C_PAGE, &p, 1);
}

/* A MFR_COMMON read that says "not busy": the wait before a write. */
static int ready_ok(const struct tap_entry *e, unsigned addr)
{
	return read_ok(e, addr, C_MFR_COMMON, 1) && (e->rx[0] & COMMON_NOT_BUSY);
}

/*
 * A wait from entry *i on: MFR_COMMON reads, as many as the chip was busy,
 * the last one "ready". Moves *i past it.
 */
static int wait_at(unsigned *i, unsigned addr)
{
	unsigned k = *i;

	while (k < tap_n() && read_ok(&tlog.e[k], addr, C_MFR_COMMON, 1) &&
	       !(tlog.e[k].rx[0] & COMMON_NOT_BUSY))
		k++;
	if (k >= tap_n() || !ready_ok(&tlog.e[k], addr))
		return 0;
	*i = k + 1;
	return 1;
}

/* Entry *i is a read of cmd (n data bytes); moves *i past it. */
static int read_at(unsigned *i, unsigned addr, uint8_t cmd, size_t n)
{
	if (*i >= tap_n() || !read_ok(&tlog.e[*i], addr, cmd, n))
		return 0;
	(*i)++;
	return 1;
}

/* --- chips --------------------------------------------------------------- */

struct chip {
	unsigned addr;
	int optional;
	struct ltc297x dev;
	const char *state;
	int init_r;
	unsigned init_reads, init_writes;
	unsigned writes_read_only;	/* write frames during the read-only part */
	int failed;
	int busy;		/* checks not counted: the chip was busy */
	int pec_en, long_timeout;	/* -1: not read */
	int asel_addr;		/* -1: not read */
	int wp_pin, write_protect;	/* -1: not read */
	int page_saved, page_touched;
	uint32_t page;
	const char *paged, *userdata, *set;
	int ud_saved;
	uint32_t ud;
};

static struct chip chips[CHIPS_MAX];

/* A check on a chip: a failure with -EBUSY is reported, not counted. */
static void chip_check(struct chip *c, const char *name, int ok, int r)
{
	if (!ok && r == -EBUSY) {
		printf("  %-62s BUSY\n", name);
		c->busy++;
		return;
	}
	check(name, ok);
}

static const struct ltc297x_reg *creg(struct chip *c, const char *name)
{
	return ltc297x_reg_find(&c->dev, name);
}

/* "0x0F3C = 3900 ppm/C": raw, and decoded when there is a format. */
static void print_value(struct chip *c, const struct ltc297x_reg *r,
			uint32_t raw)
{
	float v;
	int d = ltc297x_decode(&c->dev, r, raw, &v);

	printf(r->size == 1 ? "0x%02X" : "0x%04X", (unsigned)raw);
	if (!d)
		printf(" = %.6g %s", (double)v, r->unit);
	else if (d == -ENODATA)
		printf(" (no sample yet)");
}

static void print_bits(const char *const *names, unsigned v, int bits)
{
	int b, any = 0;

	for (b = bits - 1; b >= 0; b--)
		if ((v >> b & 1u) && names[b]) {
			printf(" %s", names[b]);
			any = 1;
		}
	if (!any)
		printf(" none");
}

/* --- level 1: init and reads without PAGE -------------------------------- */

static int init_chip(struct chip *c)
{
	char s[32];
	unsigned i, bad = 0;
	int nonpaged = 1, pec = 1;

	printf("  ltc297x_init, with the tap\n");
	memset(&c->dev, 0, sizeof(c->dev));
	tap_on();
	c->init_r = ltc297x_init(&c->dev, bus, c->addr);
	tap_off();
	for (i = 0; i < tap_n(); i++) {
		const struct tap_entry *e = &tlog.e[i];

		if (is_write(e) || e->tx_len != 1)
			bad++;
		else if (e->tx[0] != 0xef && e->tx[0] != 0xe7 &&
			 e->tx[0] != 0x19 && e->tx[0] != 0x98)
			nonpaged = 0;
		if (!is_write(e) && e->result == 0 &&
		    !read_ok(e, c->addr, e->tx[0], e->rx_len - 1))
			pec = 0;
		printf("    %s 0x%02X%s, %s\n", is_write(e) ? "WRITE" : "read",
		       e->tx[0], is_write(e) ? "" : e->rx_len == 2 ? " (byte)" :
		       " (word)", rstr(e->result, s, sizeof(s)));
	}
	c->init_writes = bad;
	c->init_reads = tap_n() - bad;
	printf("    init gives %s\n", rstr(c->init_r, s, sizeof(s)));
	check("init: no write on the bus (not even PAGE)", bad == 0);
	check("init: the first transaction reads MFR_COMMON",
	      tap_n() > 0 && tlog.e[0].tx_len == 1 && tlog.e[0].tx[0] == 0xef);
	check("init: only MFR_COMMON, MFR_SPECIAL_ID, CAPABILITY, PMBUS_REVISION",
	      nonpaged);
	check("init: every read carries a correct PEC", pec);

	if (c->init_r == -EREMOTEIO || c->init_r == -EIO || c->init_r == -ENXIO) {
		c->state = "absent";
		return 0;
	}
	if (c->init_r == -EBUSY) {
		c->state = "busy";
		return 0;
	}
	if (c->init_r == -ENODEV) {
		c->state = "not_ltc297x";
		printf("    not an LTC2975 or LTC2972; raw frames:\n");
		tap_dump("      ");
		return 0;
	}
	if (c->init_r) {
		c->state = "error";
		tap_dump("      ");
		return 0;
	}
	printf("    LTC%u, MFR_SPECIAL_ID 0x%04X, %u channels\n", c->dev.model,
	       c->dev.special_id, c->dev.channels);
	check("init fills the instance (address, bus, channels)",
	      c->dev.addr == c->addr && c->dev.bus == bus &&
	      c->dev.channels == (c->dev.model == LTC297X_MODEL_LTC2975 ? 4u : 2u));
	return 1;
}

static const char *const cml_names[8] = {
	NULL, "other_comm", NULL, NULL, "memory", "pec", "data", "cmd"
};
static const char *const input_names[8] = {
	NULL, NULL, NULL, "off", "uv_fault", "uv_warn", "ov_warn", "ov_fault"
};

/* L = 0, NC = 1, H = 2 (MFR_PADS: 00 low, 10 open, 11 high, 01 reserved). */
static int asel_index(unsigned two_bits)
{
	switch (two_bits) {
	case 0:
		return 0;
	case 2:
		return 1;
	case 3:
		return 2;
	}
	return -1;
}

/* The registers of the read-only part, decoded where it helps. */
static void decode_report(struct chip *c, const struct ltc297x_reg *r,
			  uint32_t v)
{
	static const char *const pin[3] = { "L", "NC", "H" };
	uint32_t base;
	int a1, a0;

	if (!strcmp(r->name, "MFR_COMMON")) {
		c->wp_pin = (int)(v & 1u);
		printf("      alertb %u (1: high), not busy %u, share_clk %u, wp pin %u\n",
		       (unsigned)(v >> 7 & 1u), (unsigned)(v >> 6 & 1u),
		       (unsigned)(v >> 1 & 1u), (unsigned)(v & 1u));
	} else if (!strcmp(r->name, "STATUS_CML")) {
		printf("      bits:");
		print_bits(cml_names, v, 8);
		printf("\n");
	} else if (!strcmp(r->name, "STATUS_INPUT")) {
		printf("      bits:");
		print_bits(input_names, v, 8);
		printf("\n");
	} else if (!strncmp(r->name, "MFR_CONFIG_ALL_", 15)) {
		c->pec_en = (int)(v >> 2 & 1u);
		c->long_timeout = (int)(v >> 1 & 1u);
		printf("      pec_en %d, longer_pmbus_timeout %d (%s ms), fault_log_enable %u,\n"
		       "      pwrgd_off_uses_uv %u, vin_share_enable %u, vin_on_clr_faults_en %u\n",
		       c->pec_en, c->long_timeout,
		       c->long_timeout ? "200 to 280" : "25 to 35",
		       (unsigned)(v >> 7 & 1u), (unsigned)(v >> 11 & 1u),
		       (unsigned)(v >> 3 & 1u), (unsigned)(v >> 6 & 1u));
	} else if (!strcmp(r->name, "WRITE_PROTECT")) {
		c->write_protect = (int)v;
		printf("      %s\n", v == 0 ? "no write protection" :
		       v == 0x80 ? "level 1: almost every write is ignored" :
		       v == 0x40 ? "level 2: most writes are ignored" :
		       "reserved value");
	} else if (!strcmp(r->name, "MFR_PADS")) {
		a1 = asel_index(v >> 8 & 3u);
		a0 = asel_index(v >> 6 & 3u);
		printf("      ASEL1 %s, ASEL0 %s, CONTROL0 %u, CONTROL1 %u\n",
		       a1 < 0 ? "reserved" : pin[a1], a0 < 0 ? "reserved" : pin[a0],
		       (unsigned)(v >> 4 & 1u), (unsigned)(v >> 5 & 1u));
		if (a1 >= 0 && a0 >= 0 &&
		    ltc297x_read_reg(&c->dev, creg(c, "MFR_I2C_BASE_ADDRESS"), 0,
				     &base) == 0) {
			c->asel_addr = (int)(base & 0x7fu) + 3 * a1 + a0;
			printf("      MFR_I2C_BASE_ADDRESS 0x%02X + N %d = 0x%02X\n",
			       (unsigned)(base & 0x7fu), 3 * a1 + a0,
			       (unsigned)c->asel_addr);
		}
	} else if (!strcmp(r->name, "MFR_FAULT_LOG_STATUS")) {
		printf("      ram locked %u, eeprom log stored %u\n",
		       (unsigned)(v >> 1 & 1u), (unsigned)(v & 1u));
	}
}

/* Reads every register of one page (or of none: page < 0). */
static void sweep(struct chip *c, int page)
{
	const struct ltc297x_reg *r;
	uint32_t a, b;
	uint8_t buf[255];
	size_t len, k;
	int i, n, ra, rb, ok_all = 1, stable = 1, busy = 0, read = 0;
	char s[32], name[96];

	n = ltc297x_reg_count(&c->dev);
	for (i = 0; i < n && !stop; i++) {
		r = ltc297x_reg_at(&c->dev, i);
		/* The program's own list, not the library's flags. */
		if (!(r->flags & LTC297X_REG_R) ||
		    never_read_code((uint8_t)r->code))
			continue;
		if (page < 0 ? r->pages != 0 : !(r->pages >> page & 1u))
			continue;
		read++;
		if (r->flags & LTC297X_REG_BLOCK) {
			ra = ltc297x_read_block(&c->dev, r, page < 0 ? 0 : page,
						buf, sizeof(buf), &len);
			printf("    %-30s 0x%02X: ", r->name, r->code);
			if (ra)
				printf("%s", rstr(ra, s, sizeof(s)));
			else
				printf("%u bytes:", (unsigned)len);
			for (k = 0; !ra && k < len; k++)
				printf(" %02X", buf[k]);
			printf("\n");
			if (ra == -EBUSY)
				busy++;
			else if (ra || len != r->size)
				ok_all = 0;
			continue;
		}
		a = b = 0;
		ra = ltc297x_read_reg(&c->dev, r, page < 0 ? 0 : page, &a);
		printf("    %-30s 0x%02X: ", r->name, r->code);
		if (ra)
			printf("%s", rstr(ra, s, sizeof(s)));
		else
			print_value(c, r, a);
		printf("\n");
		if (ra == -EBUSY) {
			busy++;
			continue;
		}
		if (ra) {
			ok_all = 0;
			continue;
		}
		if (page < 0)
			decode_report(c, r, a);
		/* Configuration does not change by itself: read it again. */
		if (!(r->flags & LTC297X_REG_LIVE)) {
			rb = ltc297x_read_reg(&c->dev, r, page < 0 ? 0 : page, &b);
			if (rb == -EBUSY)
				busy++;
			else if (rb || a != b) {
				printf("      second read: %s 0x%04X\n",
				       rstr(rb, s, sizeof(s)), (unsigned)b);
				stable = 0;
			}
		}
	}
	if (page < 0)
		snprintf(name, sizeof(name), "not paged: %d registers read, no error",
			 read);
	else
		snprintf(name, sizeof(name), "page %d: %d registers read, no error",
			 page, read);
	check(name, ok_all);
	check("... configuration reads the same twice", stable);
	if (busy) {
		printf("    %d reads found the chip BUSY (not counted)\n", busy);
		c->busy += busy;
	}
}

static void read_only_part(struct chip *c)
{
	struct ltc297x_vin vin;
	struct ltc297x_input in;
	float on = 0, off = 0;
	unsigned i, w = 0;
	int r, r1, r2;
	char s[32];

	printf("  registers that are not paged (register layer)\n");
	tap_on();
	sweep(c, -1);

	printf("  functional layer, without PAGE\n");
	r = ltc297x_get_vin(&c->dev, &vin);
	printf("    get_vin: %s, VIN_ON %.6g V, VIN_OFF %.6g V\n",
	       rstr(r, s, sizeof(s)), r ? 0.0 : (double)vin.on_v,
	       r ? 0.0 : (double)vin.off_v);
	r1 = ltc297x_read_value(&c->dev, creg(c, "VIN_ON"), 0, &on);
	r2 = ltc297x_read_value(&c->dev, creg(c, "VIN_OFF"), 0, &off);
	chip_check(c, "get_vin equals read_value of VIN_ON and VIN_OFF",
		   !r && !r1 && !r2 && vin.on_v == on && vin.off_v == off,
		   r ? r : r1 ? r1 : r2);
	if (c->dev.model == LTC297X_MODEL_LTC2975) {
		r = ltc297x_read_input(&c->dev, &in);
		printf("    read_input: %s, VIN %.4f V, IIN %.4f A, PIN %.4f W\n",
		       rstr(r, s, sizeof(s)), r ? 0.0 : (double)in.vin_v,
		       r ? 0.0 : (double)in.iin_a, r ? 0.0 : (double)in.pin_w);
		chip_check(c, "read_input", r == 0, r);
	} else {
		printf("    read_input: not here, it writes PAGE = 0 in the LTC2972 (-p)\n");
	}
	tap_off();
	for (i = 0; i < tap_n(); i++)
		if (is_write(&tlog.e[i]))
			w++;
	c->writes_read_only = w;
	printf("    %u transactions in the tap, %u writes\n", tap_n(), w);
	check("read-only part: no write on the bus, not even PAGE",
	      w == 0 && tlog.count <= LOG_MAX);
	if (c->asel_addr >= 0)
		check("MFR_I2C_BASE_ADDRESS + ASEL pins is this address",
		      (unsigned)c->asel_addr == c->addr);
}

/* --- PAGE: saved and restored -------------------------------------------- */

static int save_page(struct chip *c)
{
	int r = ltc297x_read_reg(&c->dev, creg(c, "PAGE"), 0, &c->page);

	chip_check(c, "PAGE read before writing it", r == 0, r);
	if (r)
		return 0;
	printf("    PAGE is 0x%02X at the start\n", (unsigned)c->page);
	c->page_saved = 1;
	c->page_touched = 1;
	return 1;
}

static void restore_page(struct chip *c)
{
	uint32_t now_page = 0;
	char s[32];
	int r, rr;

	if (!c->page_saved)
		return;
	guard.addr = c->addr;
	guard.page = c->page;
	guard_set(G_RESTORE);
	r = ltc297x_write_reg(&c->dev, creg(c, "PAGE"), 0, c->page);
	rr = ltc297x_read_reg(&c->dev, creg(c, "PAGE"), 0, &now_page);
	guard_set(G_NONE);
	printf("  PAGE restored to 0x%02X: write %s, read back 0x%02X\n",
	       (unsigned)c->page, rstr(r, s, sizeof(s)), (unsigned)now_page);
	check("PAGE restored", r == 0 && rr == 0 && now_page == c->page);
	if (r == 0 && rr == 0 && now_page == c->page)
		c->page_saved = 0;
}

/* --- level 2: pages ------------------------------------------------------ */

static void print_vout(const struct ltc297x_vout *v)
{
	printf("      command %.6g, max %.6g, ov fault %.6g, ov warn %.6g, margin high %.6g\n"
	       "      margin low %.6g, pg on %.6g, pg off %.6g, uv warn %.6g, uv fault %.6g (V)\n",
	       (double)v->command_v, (double)v->max_v, (double)v->ov_fault_v,
	       (double)v->ov_warn_v, (double)v->margin_high_v,
	       (double)v->margin_low_v, (double)v->power_good_on_v,
	       (double)v->power_good_off_v, (double)v->uv_warn_v,
	       (double)v->uv_fault_v);
}

/* get_vout matches read_value of each register. */
static int vout_matches(struct chip *c, unsigned ch, const struct ltc297x_vout *v)
{
	static const char *const names[10] = {
		"VOUT_COMMAND", "VOUT_MAX", "VOUT_OV_FAULT_LIMIT",
		"VOUT_OV_WARN_LIMIT", "VOUT_UV_WARN_LIMIT", "VOUT_UV_FAULT_LIMIT",
		"VOUT_MARGIN_HIGH", "VOUT_MARGIN_LOW", "POWER_GOOD_ON",
		"POWER_GOOD_OFF",
	};
	const float want[10] = {
		v->command_v, v->max_v, v->ov_fault_v, v->ov_warn_v, v->uv_warn_v,
		v->uv_fault_v, v->margin_high_v, v->margin_low_v,
		v->power_good_on_v, v->power_good_off_v,
	};
	float f;
	int i;

	for (i = 0; i < 10; i++)
		if (ltc297x_read_value(&c->dev, creg(c, names[i]), (int)ch, &f) ||
		    f != want[i])
			return 0;
	return 1;
}

static void channel_report(struct chip *c, unsigned ch)
{
	struct ltc297x_vout v;
	struct ltc297x_ton t;
	struct ltc297x_temp_limits tl;
	struct ltc297x_telemetry te;
	unsigned i, pages = 0;
	char s[32], name[96];
	int r, ok;

	printf("    channel %u, functional layer\n", ch);
	r = ltc297x_get_vout(&c->dev, ch, &v);
	printf("      get_vout: %s\n", rstr(r, s, sizeof(s)));
	if (!r)
		print_vout(&v);
	snprintf(name, sizeof(name), "channel %u: get_vout equals read_value", ch);
	chip_check(c, name, r == 0 && vout_matches(c, ch, &v), r);

	r = ltc297x_get_ton(&c->dev, ch, &t);
	printf("      get_ton: %s, TON_RISE %.6g ms, TON_MAX_FAULT_LIMIT %.6g ms\n",
	       rstr(r, s, sizeof(s)), r ? 0.0 : (double)t.rise_ms,
	       r ? 0.0 : (double)t.max_fault_ms);
	snprintf(name, sizeof(name), "channel %u: get_ton", ch);
	chip_check(c, name, r == 0, r);

	r = ltc297x_get_temp_limits(&c->dev, ch, &tl);
	printf("      get_temp_limits: %s, OT fault %.6g, OT warn %.6g, UT warn %.6g, UT fault %.6g (C)\n",
	       rstr(r, s, sizeof(s)), r ? 0.0 : (double)tl.ot_fault_c,
	       r ? 0.0 : (double)tl.ot_warn_c, r ? 0.0 : (double)tl.ut_warn_c,
	       r ? 0.0 : (double)tl.ut_fault_c);
	snprintf(name, sizeof(name), "channel %u: get_temp_limits", ch);
	chip_check(c, name, r == 0, r);

	tap_on();
	r = ltc297x_read_telemetry(&c->dev, ch, &te);
	tap_off();
	printf("      read_telemetry: %s, VOUT %.5g V, IOUT %.5g A, TEMP %.4g C, POUT %.5g W\n",
	       rstr(r, s, sizeof(s)), r ? 0.0 : (double)te.vout_v,
	       r ? 0.0 : (double)te.iout_a, r ? 0.0 : (double)te.temperature_c,
	       r ? 0.0 : (double)te.pout_w);
	for (i = 0; i < tap_n(); i++)
		if (is_write(&tlog.e[i]))
			pages++;
	i = 0;
	ok = wait_at(&i, c->addr) && i < tap_n() &&
	     page_ok(&tlog.e[i++], c->addr, ch) &&
	     read_at(&i, c->addr, 0x8b, 2) && read_at(&i, c->addr, 0x8c, 2) &&
	     read_at(&i, c->addr, 0x8d, 2) && read_at(&i, c->addr, 0x96, 2) &&
	     i == tap_n() && pages == 1;
	snprintf(name, sizeof(name),
		 "channel %u: read_telemetry: wait, one PAGE write, four reads", ch);
	chip_check(c, name, r == 0 && ok, r);
}

struct worker {
	pthread_t th;
	struct chip *c;
	int page;
	uint32_t want;
	unsigned rounds;
	unsigned errors, busy, mismatches;
};

static void *worker_fn(void *arg)
{
	struct worker *wk = arg;
	const struct ltc297x_reg *r = creg(wk->c, "VOUT_COMMAND");
	uint32_t v;
	unsigned k;

	int e;

	for (k = 0; k < wk->rounds && !stop; k++) {
		e = ltc297x_read_reg(&wk->c->dev, r, wk->page, &v);
		if (e == -EBUSY)
			wk->busy++;
		else if (e)
			wk->errors++;
		else if (v != wk->want)
			wk->mismatches++;
	}
	return NULL;
}

/* One thread per channel, the same instance, each reading its page. */
static void threads(struct chip *c, const uint32_t *sig)
{
	struct worker wk[CHANNELS_MAX];
	sigset_t all, old;
	unsigned i, j, n = c->dev.channels, errors = 0, mismatches = 0, busy = 0;
	unsigned reads = 0, bad = 0, switches = 0;
	int started = 0, distinct = 1;

	for (i = 0; i < n; i++)
		for (j = i + 1; j < n; j++)
			if (sig[i] == sig[j])
				distinct = 0;
	printf("  %u threads on the same instance, one page each, %u reads of VOUT_COMMAND each\n",
	       n, opt.rounds);
	if (!distinct)
		printf("    VOUT_COMMAND is not different on every page: a read of the wrong page could go unseen; the tap check still holds\n");

	sigfillset(&all);
	pthread_sigmask(SIG_BLOCK, &all, &old);
	tap_on();
	for (i = 0; i < n; i++) {
		memset(&wk[i], 0, sizeof(wk[i]));
		wk[i].c = c;
		wk[i].page = (int)i;
		wk[i].want = sig[i];
		wk[i].rounds = opt.rounds;
		if (pthread_create(&wk[i].th, NULL, worker_fn, &wk[i]))
			break;
		started++;
	}
	pthread_sigmask(SIG_SETMASK, &old, NULL);
	for (i = 0; i < (unsigned)started; i++)
		pthread_join(wk[i].th, NULL);
	tap_off();

	for (i = 0; i < (unsigned)started; i++) {
		errors += wk[i].errors;
		busy += wk[i].busy;
		mismatches += wk[i].mismatches;
	}
	/* Each read follows, in the same hold, its wait and its own PAGE. */
	for (i = 0; i < tap_n(); i++) {
		const struct tap_entry *e = &tlog.e[i];
		int page = -1;

		if (i > 0 && !pthread_equal(e->thread, tlog.e[i - 1].thread))
			switches++;
		if (e->tx_len != 1 || e->tx[0] != C_VOUT_COMMAND)
			continue;
		reads++;
		for (j = 0; j < (unsigned)started; j++)
			if (pthread_equal(e->thread, wk[j].th))
				page = wk[j].page;
		if (i < 2 || page < 0 ||
		    !pthread_equal(tlog.e[i - 1].thread, e->thread) ||
		    !pthread_equal(tlog.e[i - 2].thread, e->thread) ||
		    !ready_ok(&tlog.e[i - 2], c->addr) ||
		    !page_ok(&tlog.e[i - 1], c->addr, (unsigned)page) ||
		    !read_ok(e, c->addr, C_VOUT_COMMAND, 2))
			bad++;
	}
	printf("    %d threads started, %u reads in the log, %u thread switches\n",
	       started, reads, switches);
	check("threads: all started", started == (int)n);
	chip_check(c, "threads: no error", errors == 0, errors ? -EIO : 0);
	check("threads: every value is the one of its own page", mismatches == 0);
	/* A busy chip changes the count of frames: BUSY, as in pmbus_check. */
	if (busy)
		printf("    %u reads found the chip busy\n", busy);
	chip_check(c, "threads: tap saw every transaction",
		   tlog.count == (unsigned)started * opt.rounds * 3 && !stop,
		   busy ? -EBUSY : 0);
	chip_check(c, "threads: each read right after its wait and its own PAGE",
		   bad == 0 && reads == (unsigned)started * opt.rounds,
		   busy ? -EBUSY : 0);
}

/*
 * LTC2972 MFR_IOUT_SENSE_VOLTAGE (CONTEXT): read_value must be the raw
 * code times 0.025 or 0.75 * 2^-13 V, by imon_sel (MFR_CONFIG_LTC2972 b8)
 * of the channel (p72-78). The code is live: one of the two raw reads
 * around read_value must give exactly the value; a few tries.
 */
static void sense_check(struct chip *c, unsigned ch)
{
	const struct ltc297x_reg *sv = creg(c, "MFR_IOUT_SENSE_VOLTAGE");
	const struct ltc297x_reg *cfg = creg(c, "MFR_CONFIG_LTC2972");
	uint32_t a = 0, b = 0, conf = 0;
	float v = 0.0f, lsb = 0.0f;
	char name[96];
	int k, r = -EINVAL, ok = 0;

	for (k = 0; k < 3 && !ok; k++) {
		r = ltc297x_read_reg(&c->dev, cfg, (int)ch, &conf);
		if (!r)
			r = ltc297x_read_reg(&c->dev, sv, (int)ch, &a);
		if (!r)
			r = ltc297x_read_value(&c->dev, sv, (int)ch, &v);
		if (!r)
			r = ltc297x_read_reg(&c->dev, sv, (int)ch, &b);
		if (r)
			break;
		lsb = (conf & 0x0100u) ? 0.75f / 8192.0f : 0.025f / 8192.0f;
		ok = v == (float)a * lsb || v == (float)b * lsb;
	}
	printf("    channel %u: MFR_IOUT_SENSE_VOLTAGE 0x%04X, imon_sel %u, read_value %.6g V\n",
	       ch, (unsigned)a, (unsigned)(conf >> 8 & 1u), (double)v);
	snprintf(name, sizeof(name),
		 "channel %u: read_value of the sense voltage uses imon_sel", ch);
	chip_check(c, name, r == 0 && ok, r);
}

static void paged_part(struct chip *c)
{
	const struct ltc297x_reg *mode = creg(c, "VOUT_MODE");
	const struct ltc297x_reg *vc = creg(c, "VOUT_COMMAND");
	struct ltc297x_input in;
	uint32_t sig[CHANNELS_MAX], v;
	unsigned ch, i, pages;
	char s[32], name[96];
	int r, ok;

	printf("  paged registers (-p): writes PAGE, restores it at the end\n");
	c->paged = "error";
	if (!save_page(c))
		return;
	memset(sig, 0, sizeof(sig));
	for (ch = 0; ch < c->dev.channels && !stop; ch++) {
		printf("  page %u (register layer)\n", ch);
		/* Leave PAGE elsewhere: the read must set it itself. */
		ltc297x_write_reg(&c->dev, creg(c, "PAGE"), 0,
				  (ch + 1) % c->dev.channels);
		tap_on();
		r = ltc297x_read_reg(&c->dev, mode, (int)ch, &v);
		tap_off();
		snprintf(name, sizeof(name),
			 "page %u: VOUT_MODE is 0x13: wait, PAGE, read (tap)", ch);
		i = 0;
		ok = wait_at(&i, c->addr) && i < tap_n() &&
		     page_ok(&tlog.e[i++], c->addr, ch) &&
		     read_at(&i, c->addr, C_VOUT_MODE, 1) && i == tap_n();
		chip_check(c, name, r == 0 && v == VOUT_MODE_VALUE && ok, r);
		sweep(c, (int)ch);
		r = ltc297x_read_reg(&c->dev, vc, (int)ch, &sig[ch]);
		(void)r;
		channel_report(c, ch);
	}
	if (c->dev.model == LTC297X_MODEL_LTC2972 && !stop) {
		tap_on();
		r = ltc297x_read_input(&c->dev, &in);
		tap_off();
		pages = 0;
		for (i = 0; i < tap_n(); i++)
			if (page_ok(&tlog.e[i], c->addr, 0))
				pages++;
		printf("    read_input: %s, VIN %.4f V, IIN %.4f A, PIN %.4f W\n",
		       rstr(r, s, sizeof(s)), r ? 0.0 : (double)in.vin_v,
		       r ? 0.0 : (double)in.iin_a, r ? 0.0 : (double)in.pin_w);
		chip_check(c, "read_input (LTC2972): one PAGE = 0 write",
			   r == 0 && pages == 1, r);
		for (ch = 0; ch < c->dev.channels && !stop; ch++)
			sense_check(c, ch);
	}
	if (!stop)
		threads(c, sig);
	c->paged = stop ? "interrupted" : "tested";
}

/* --- level 3: USER_DATA_04 ----------------------------------------------- */

static void restore_user_data(struct chip *c)
{
	const struct ltc297x_reg *ud = creg(c, "USER_DATA_04");
	uint32_t v = 0;
	char s[32];
	int r, rr;

	if (!c->ud_saved)
		return;
	guard.addr = c->addr;
	guard.ud = c->ud;
	guard_set(G_RESTORE);
	r = ltc297x_write_reg(&c->dev, ud, 0, c->ud);
	rr = ltc297x_read_reg(&c->dev, ud, 0, &v);
	guard_set(G_NONE);
	printf("  USER_DATA_04 restored to 0x%04X: write %s, read back 0x%04X\n",
	       (unsigned)c->ud, rstr(r, s, sizeof(s)), (unsigned)v);
	check("USER_DATA_04 restored", r == 0 && rr == 0 && v == c->ud);
	if (r == 0 && rr == 0 && v == c->ud) {
		c->ud_saved = 0;
		c->userdata = "restored";
	}
}

static void user_data_part(struct chip *c)
{
	const struct ltc297x_reg *ud = creg(c, "USER_DATA_04");
	const struct ltc297x_reg *cml = creg(c, "STATUS_CML");
	uint32_t pat, v = 0, cml0 = 0, cml1 = 0, upd, want;
	uint8_t d[2];
	unsigned i;
	char s[32];
	int r, rc, ok;

	printf("  USER_DATA_04 (-u): writes a pattern, then the original value\n");
	c->userdata = "error";
	rc = ltc297x_read_reg(&c->dev, cml, 0, &cml0);
	r = ltc297x_read_reg(&c->dev, ud, 0, &c->ud);
	chip_check(c, "USER_DATA_04 read before writing it", r == 0, r);
	if (r)
		return;
	c->ud_saved = 1;
	printf("    USER_DATA_04 is 0x%04X; STATUS_CML 0x%02X\n", (unsigned)c->ud,
	       (unsigned)cml0);
	pat = (c->ud ^ 0xa55au) & 0xffffu;

	tap_on();
	r = ltc297x_write_reg(&c->dev, ud, 0, pat);
	tap_off();
	tap_dump("      ");
	d[0] = (uint8_t)(pat & 0xff);
	d[1] = (uint8_t)(pat >> 8);
	i = 0;
	ok = wait_at(&i, c->addr) && i + 1 == tap_n() &&
	     write_ok(&tlog.e[i], c->addr, C_USER_DATA_04, d, 2);
	chip_check(c, "write_reg: wait (MFR_COMMON), then B4 lo hi PEC, nothing else",
		   r == 0 && ok, r);
	r = ltc297x_read_reg(&c->dev, ud, 0, &v);
	printf("    wrote 0x%04X, read back 0x%04X\n", (unsigned)pat, (unsigned)v);
	chip_check(c, "the pattern reads back", r == 0 && v == pat, r);

	/* Only the high byte changes; the low byte must survive. */
	upd = (~pat & 0xff00u);
	want = (pat & 0x00ffu) | upd;
	tap_on();
	r = ltc297x_update_reg(&c->dev, ud, 0, 0xff00u, upd);
	tap_off();
	tap_dump("      ");
	d[0] = (uint8_t)(want & 0xff);
	d[1] = (uint8_t)(want >> 8);
	i = 0;
	ok = wait_at(&i, c->addr) && read_at(&i, c->addr, C_USER_DATA_04, 2) &&
	     wait_at(&i, c->addr) && i + 1 == tap_n() &&
	     write_ok(&tlog.e[i], c->addr, C_USER_DATA_04, d, 2);
	chip_check(c, "update_reg: wait, read, wait, write of the merged word",
		   r == 0 && ok, r);
	r = ltc297x_read_reg(&c->dev, ud, 0, &v);
	printf("    update 0xFF00 <- 0x%04X: read back 0x%04X (expected 0x%04X)\n",
	       (unsigned)upd, (unsigned)v, (unsigned)want);
	chip_check(c, "update_reg keeps the bits outside the mask",
		   r == 0 && v == want, r);

	restore_user_data(c);
	if (!rc && ltc297x_read_reg(&c->dev, cml, 0, &cml1) == 0) {
		printf("    STATUS_CML 0x%02X -> 0x%02X\n", (unsigned)cml0,
		       (unsigned)cml1);
		check("STATUS_CML has no new bit after the writes",
		      (cml1 & ~cml0) == 0);
	}
	(void)s;
}

/* --- level 4: set_ with the values the chip holds ------------------------ */

/* A set_ group: get_ reads and set_ writes the codes in this order. */
struct group {
	const char *what;
	int paged;
	unsigned n;
	const uint8_t *codes;
};

/* The write order of each set_ (ltc297x.h): the struct's, VOUT_MAX first. */
static const uint8_t vout_codes[] = { 0x24, 0x21, 0x40, 0x42, 0x43, 0x44, 0x25, 0x26, 0x5e, 0x5f };
static const uint8_t ton_codes[] = { 0x61, 0x62 };
static const uint8_t temp_codes[] = { 0x4f, 0x51, 0x52, 0x53 };
static const uint8_t vin_codes[] = { 0x35, 0x36 };

static const struct group groups[4] = {
	{ "set_vout", 1, 10, vout_codes },
	{ "set_ton", 1, 2, ton_codes },
	{ "set_temp_limits", 1, 4, temp_codes },
	{ "set_vin", 0, 2, vin_codes },
};

/* RAM commands that leave the chip busy (REGISTROS.md, table 2). */
static int slow_code(unsigned code)
{
	return code == 0x40 || code == 0x44 || code == 0x61;
}

static const struct ltc297x_reg *by_code(struct chip *c, unsigned code)
{
	int i, n = ltc297x_reg_count(&c->dev);

	for (i = 0; i < n; i++)
		if (ltc297x_reg_at(&c->dev, i)->code == code)
			return ltc297x_reg_at(&c->dev, i);
	return NULL;
}

/*
 * The frames of a set_ call that writes back what the chip holds: no read
 * but the waits; every write preceded by its wait, PAGE once before the
 * first (paged), each code with exactly the value read, in the order of
 * the struct, and a wait after the slow ones.
 */
static int set_frames_ok(struct chip *c, const struct group *g, unsigned page,
			 const uint32_t *raw)
{
	unsigned i = 0, k;
	uint8_t d[2];

	for (k = 0; k < g->n; k++) {
		d[0] = (uint8_t)(raw[k] & 0xff);
		d[1] = (uint8_t)(raw[k] >> 8);
		if (!wait_at(&i, c->addr))
			return 0;
		if (k == 0 && g->paged && (i >= tap_n() ||
					   !page_ok(&tlog.e[i++], c->addr, page)))
			return 0;
		if (i >= tap_n() ||
		    !write_ok(&tlog.e[i++], c->addr, g->codes[k], d, 2))
			return 0;
		if (slow_code(g->codes[k]) && !wait_at(&i, c->addr))
			return 0;
	}
	return i == tap_n() && tlog.count <= LOG_MAX;
}

/* Every write frame in the tap carries the code read for that register. */
static int no_other_value(const struct group *g, unsigned page,
			  const uint32_t *raw)
{
	unsigned i, j;

	for (i = 0; i < tap_n(); i++) {
		const struct tap_entry *e = &tlog.e[i];

		if (!is_write(e))
			continue;
		if (e->tx[0] == C_PAGE) {
			if (!g->paged || e->tx_len != 3 || e->tx[1] != page)
				return 0;
			continue;
		}
		for (j = 0; j < g->n && g->codes[j] != e->tx[0]; j++)
			;
		if (j == g->n || e->tx_len != 4 ||
		    (e->tx[1] | e->tx[2] << 8) != (int)raw[j])
			return 0;
	}
	return 1;
}

static int call_set(struct chip *c, int gi, unsigned ch)
{
	struct ltc297x_vout v;
	struct ltc297x_ton t;
	struct ltc297x_temp_limits tl;
	struct ltc297x_vin vi;
	int r;

	switch (gi) {
	case 0:
		r = ltc297x_get_vout(&c->dev, ch, &v);
		return r ? r : ltc297x_set_vout(&c->dev, ch, &v);
	case 1:
		r = ltc297x_get_ton(&c->dev, ch, &t);
		return r ? r : ltc297x_set_ton(&c->dev, ch, &t);
	case 2:
		r = ltc297x_get_temp_limits(&c->dev, ch, &tl);
		return r ? r : ltc297x_set_temp_limits(&c->dev, ch, &tl);
	default:
		r = ltc297x_get_vin(&c->dev, &vi);
		return r ? r : ltc297x_set_vin(&c->dev, &vi);
	}
}

/* 1 if the group was written back; 0 if it was skipped or failed. */
static int set_group_same(struct chip *c, int gi, unsigned ch)
{
	const struct group *g = &groups[gi];
	const struct ltc297x_reg *r[10];
	uint32_t raw[10], back[10], again[10];
	float f;
	unsigned k;
	char s[32], name[96];
	int e, ok = 1;

	if (g->paged)
		snprintf(name, sizeof(name), "channel %u, %s", ch, g->what);
	else
		snprintf(name, sizeof(name), "%s", g->what);
	printf("    %s\n", name);
	for (k = 0; k < g->n; k++) {
		r[k] = by_code(c, g->codes[k]);
		e = r[k] ? ltc297x_read_reg(&c->dev, r[k], g->paged ? (int)ch : 0,
					    &raw[k]) : -EOPNOTSUPP;
		/* Written back only if its value encodes to the same code. */
		if (!e)
			e = ltc297x_decode(&c->dev, r[k], raw[k], &f);
		if (!e)
			e = ltc297x_encode(&c->dev, r[k], f, &back[k]);
		if (e || back[k] != raw[k]) {
			printf("      %s: %s, code 0x%04X: NOT written back (it would not be the same code)\n",
			       r[k] ? r[k]->name : "?", rstr(e, s, sizeof(s)),
			       (unsigned)raw[k]);
			ok = 0;
		} else {
			printf("      %-28s 0x%04X = %.6g %s\n", r[k]->name,
			       (unsigned)raw[k], (double)f, r[k]->unit);
		}
	}
	if (!ok)
		return 0;

	/* The guard lets through exactly these codes with these values. */
	i2c_lock(bus);
	guard.n = g->n;
	guard.page = ch;
	for (k = 0; k < g->n; k++) {
		guard.code[k] = g->codes[k];
		guard.val[k] = (uint16_t)raw[k];
	}
	guard.mode = G_SAME;
	i2c_unlock(bus);
	tap_on();
	e = call_set(c, gi, ch);
	tap_off();
	guard_set(G_PAGE);
	if (aborted) {
		size_t n = 0;
		int any = 0;

		/* The call ran to its end: say what it left in this group. */
		n += (size_t)snprintf(abort_left, sizeof(abort_left),
				      "registers of %s, channel %u, now:", g->what,
				      ch);
		for (k = 0; k < g->n && n < sizeof(abort_left) - 64; k++) {
			uint32_t now = 0;
			int rr = ltc297x_read_reg(&c->dev, r[k], g->paged ? (int)ch : 0,
						  &now);

			if (rr || now != raw[k]) {
				any = 1;
				n += (size_t)snprintf(abort_left + n,
						      sizeof(abort_left) - n,
						      "\n  %s: 0x%04X -> %s0x%04X",
						      r[k]->name, (unsigned)raw[k],
						      rr ? "(not readable) " : "",
						      (unsigned)now);
			}
		}
		if (!any)
			snprintf(abort_left + n, sizeof(abort_left) - n,
				 " none changed");
		return 0;
	}
	if (e == -EINVAL) {
		printf("      the current values fail the check of %s: nothing written\n",
		       g->what);
		return 0;
	}
	/* The tap holds the get_ first: drop it, keep the set_ frames. */
	{
		unsigned skip = 0;

		if (wait_at(&skip, c->addr) && g->paged)
			skip++;
		skip += g->n;
		if (tap_n() > skip) {
			memmove(&tlog.e[0], &tlog.e[skip],
				(tap_n() - skip) * sizeof(tlog.e[0]));
			tlog.count -= skip;
		}
	}
	snprintf(name, sizeof(name), "%s: same codes written back", g->what);
	chip_check(c, name, e == 0, e);
	snprintf(name, sizeof(name), "%s: no write frame with another value", g->what);
	check(name, no_other_value(g, ch, raw));
	snprintf(name, sizeof(name),
		 "%s: frames: wait + write each%s, wait after slow", g->what,
		 g->paged ? ", PAGE once" : "");
	chip_check(c, name, e == 0 && set_frames_ok(c, g, ch, raw), e);
	if (e)
		tap_dump("      ");
	for (k = 0, ok = 1; k < g->n; k++)
		if (ltc297x_read_reg(&c->dev, r[k], g->paged ? (int)ch : 0,
				     &again[k]) || again[k] != raw[k])
			ok = 0;
	snprintf(name, sizeof(name), "%s: every register reads back unchanged",
		 g->what);
	check(name, ok);
	return e == 0;
}

static void set_part(struct chip *c)
{
	unsigned ch, done = 0, total = 0;
	int gi;

	printf("  set_ functions (-s): every limit written back with its own value\n");
	c->set = "error";
	if (!save_page(c))
		return;
	for (ch = 0; ch < c->dev.channels && !stop; ch++)
		for (gi = 0; gi < 3 && !stop; gi++) {
			total++;
			done += (unsigned)set_group_same(c, gi, ch);
		}
	if (!stop) {
		total++;
		done += (unsigned)set_group_same(c, 3, 0);
	}
	printf("    %u of %u groups written back\n", done, total);
	c->set = stop ? "interrupted" : done == total ? "tested" : "partial";
}

/* --- per chip ------------------------------------------------------------ */

static void run_chip(struct chip *c)
{
	int f0 = failures;

	printf("\nChip at 0x%02X%s\n", c->addr,
	       c->optional ? " (alternative address)" : "");
	c->paged = c->userdata = c->set = "skipped";
	c->pec_en = c->long_timeout = c->asel_addr = -1;
	c->wp_pin = c->write_protect = -1;
	c->state = "error";
	i2c_lock(bus);
	guard.addr = c->addr;
	guard.channels = 0;
	guard.mode = G_NONE;
	i2c_unlock(bus);
	if (!init_chip(c))
		goto out;
	c->state = "ok";
	guard.channels = c->dev.channels;
	read_only_part(c);
	if (!stop && opt.level == LEVEL_PAGE) {
		guard_set(G_PAGE);
		paged_part(c);
	}
	if (!stop && opt.level == LEVEL_USER) {
		guard_set(G_USER);
		user_data_part(c);
	}
	if (!stop && opt.level == LEVEL_SET) {
		guard_set(G_PAGE);
		set_part(c);
	}
	guard_set(G_NONE);
	restore_user_data(c);
	restore_page(c);
	if (aborted)
		c->state = "aborted";
	else if (stop)
		c->state = "interrupted";
out:
	c->failed = failures - f0;
}

static void summary(const struct chip *c)
{
	char s[32];

	printf("SUMMARY addr=0x%02X state=%s", c->addr, c->state);
	if (c->init_r && strcmp(c->state, "ok") && strcmp(c->state, "interrupted"))
		printf(" errno=%s", sstr(c->init_r, s, sizeof(s)));
	if (c->dev.magic)
		printf(" model=LTC%u special_id=0x%04X", c->dev.model,
		       c->dev.special_id);
	else
		printf(" model=NONE special_id=NOT_READ");
	printf(" init_reads=%u init_writes=%u", c->init_reads, c->init_writes);
	if (!strcmp(c->state, "ok") || !strcmp(c->state, "interrupted"))
		printf(" read_only_writes=%u", c->writes_read_only);
	printf(c->asel_addr < 0 ? " asel_addr=NOT_READ" : " asel_addr=0x%02X",
	       (unsigned)c->asel_addr);
	printf(c->pec_en < 0 ? " pec_en=NOT_READ" : " pec_en=%d", c->pec_en);
	printf(c->long_timeout < 0 ? " long_timeout=NOT_READ" : " long_timeout=%d",
	       c->long_timeout);
	printf(c->wp_pin < 0 ? " wp_pin=NOT_READ" : " wp_pin=%d", c->wp_pin);
	printf(c->write_protect < 0 ? " write_protect=NOT_READ" :
	       " write_protect=0x%02X", (unsigned)c->write_protect);
	printf(" busy=%d level=%s paged=%s page_restored=%s userdata=%s set=%s failed=%d\n",
	       c->busy, level_names[opt.level], c->paged ? c->paged : "skipped",
	       !c->page_touched ? "n/a" : c->page_saved ? "NO" : "yes",
	       c->ud_saved ? "NOT_RESTORED" : c->userdata ? c->userdata : "skipped",
	       c->set ? c->set : "skipped", c->failed);
}

/* --- main ---------------------------------------------------------------- */

static void on_signal(int sig)
{
	(void)sig;
	stop = 1;
}

static void on_alarm(int sig)
{
	static const char msg[] =
		"\nRESULT: FAIL (timeout in the argument checks: a call reached the fake bus)\n";
	ssize_t w;

	(void)sig;
	w = write(1, msg, sizeof(msg) - 1);
	(void)w;
	_exit(1);
}

static void usage(const char *argv0)
{
	printf("usage: %s [-b bus] [-a addr]... [-t rounds] [-p | -u | -s]\n"
	       "  -b bus    /dev/i2c-<bus>. Default 0\n"
	       "  -a addr   chip address, hex; repeat for several (up to %d).\n"
	       "            Default 5c 5f 62, and 5e as an alternative for 62\n"
	       "  -t n      reads per thread in the thread test (-p). Default %d\n"
	       "  (none)    reads only: no write at all, not even PAGE\n"
	       "  -p        also WRITES PAGE, restored at the end\n"
	       "  -u        also WRITES USER_DATA_04 and restores it; needs one -a\n"
	       "  -s        WRITES every limit of the set_ functions with the value\n"
	       "            it already has; needs one -a\n",
	       argv0, CHIPS_MAX, ROUNDS_DEFAULT);
}

static int bad_addr(unsigned long v)
{
	return v < 0x08 || v > 0x77 || v == LTC_GLOBAL || v == ARA;
}

static int parse(int argc, char **argv)
{
	unsigned long v;
	char *end;
	int c, levels = 0;

	opt.rounds = ROUNDS_DEFAULT;
	while ((c = getopt(argc, argv, "b:a:t:push")) != -1) {
		switch (c) {
		case 'b':
			v = strtoul(optarg, &end, 10);
			if (*end || end == optarg || v > 99)
				return -1;
			opt.bus = (unsigned)v;
			break;
		case 'a':
			v = strtoul(optarg, &end, 16);
			if (*end || end == optarg || bad_addr(v) ||
			    opt.n_addrs == CHIPS_MAX)
				return -1;
			opt.addrs[opt.n_addrs++] = (unsigned)v;
			break;
		case 't':
			v = strtoul(optarg, &end, 10);
			if (*end || end == optarg || v < 1 || v > 300)
				return -1;
			opt.rounds = (unsigned)v;
			break;
		case 'p':
			opt.level = LEVEL_PAGE;
			levels++;
			break;
		case 'u':
			opt.level = LEVEL_USER;
			levels++;
			break;
		case 's':
			opt.level = LEVEL_SET;
			levels++;
			break;
		default:
			return -1;
		}
	}
	if (optind != argc || levels > 1)
		return -1;
	/* The levels that write more than PAGE go to one chip, named. */
	if ((opt.level == LEVEL_USER || opt.level == LEVEL_SET) &&
	    opt.n_addrs != 1)
		return -1;
	if (!opt.n_addrs) {
		opt.addrs[0] = 0x5c;
		opt.addrs[1] = 0x5f;
		opt.addrs[2] = 0x62;
		opt.addrs[3] = 0x5e;
		opt.optional[3] = 1;
		opt.n_addrs = 4;
	}
	return 0;
}

/* Descriptor 0 on /dev/null: see test/test_ltc297x.c. */
static int stdin_to_null(void)
{
	int fd = open("/dev/null", O_RDWR);

	if (fd < 0)
		return -1;
	if (fd != 0) {
		if (dup2(fd, 0) < 0) {
			close(fd);
			return -1;
		}
		close(fd);
	}
	return 0;
}

int main(int argc, char **argv)
{
	struct sigaction sa;
	char path[32], s[32];
	unsigned i, tested = 0;
	int r, f0, null_ok;

	setvbuf(stdout, NULL, _IOLBF, 0);
	null_ok = stdin_to_null() == 0;
	printf("ltc297x_check %s (pmbus %s, i2c %s)\n", ltc297x_version(),
	       pmbus_version(), i2c_version());
	if (parse(argc, argv)) {
		usage(argv[0]);
		printf("\nRESULT: FAIL (bad options)\n");
		return 1;
	}
	printf("options: bus %u, addresses", opt.bus);
	for (i = 0; i < opt.n_addrs; i++)
		printf(" 0x%02X%s", opt.addrs[i], opt.optional[i] ? "?" : "");
	printf(", rounds %u, level %s (%s)\n", opt.rounds, level_names[opt.level],
	       opt.level == LEVEL_READ ? "no writes at all, not even PAGE" :
	       opt.level == LEVEL_PAGE ? "writes PAGE only" :
	       opt.level == LEVEL_USER ? "writes PAGE never, USER_DATA_04 yes" :
	       "WRITES limits with their own values, and PAGE");
	printf("built with GCC %s\n", __VERSION__);

	memset(&sa, 0, sizeof(sa));
	sa.sa_handler = on_signal;
	sigemptyset(&sa.sa_mask);
	sigaction(SIGINT, &sa, NULL);
	sigaction(SIGTERM, &sa, NULL);
	sigaction(SIGHUP, &sa, NULL);
	sigaction(SIGQUIT, &sa, NULL);
	sigaction(SIGPIPE, &sa, NULL);
	sa.sa_handler = on_alarm;
	sigaction(SIGALRM, &sa, NULL);

	f0 = failures;
	if (null_ok) {
		alarm(ARG_TIMEOUT_S);
		pure_tests();
		alarm(0);
	} else {
		printf("\nPC tests: cannot put /dev/null on descriptor 0, NOT RUN\n");
		failures++;
	}
	printf("SUMMARY vectors_and_arguments failed=%d\n", failures - f0);
	/* The library failed without a bus: it does not get one. */
	if (failures) {
		printf("\nRESULT: FAIL (vectors or argument checks failed: bus NOT opened, nothing tested)\n");
		return 1;
	}

	snprintf(path, sizeof(path), "/dev/i2c-%u", opt.bus);
	printf("\nBus %s\n", path);
	r = i2c_open(path, &bus);
	if (r) {
		printf("  i2c_open: %s%s\n", rstr(r, s, sizeof(s)),
		       r == -EACCES ? " (run it as root)" : "");
		printf("SUMMARY bus=%u open=%s chips_tested=0\n", opt.bus,
		       sstr(r, s, sizeof(s)));
		printf("\nRESULT: FAIL (nothing tested: cannot open %s; vectors and argument checks %s)\n",
		       path, failures ? "FAILED" : "passed");
		return 1;
	}
	i2c_set_cutoff(bus, CUTOFF);
	/* Installed for the whole run: the guard checks every transaction. */
	i2c_set_tap(bus, tap, NULL);

	for (i = 0; i < opt.n_addrs && !stop; i++) {
		chips[i].addr = opt.addrs[i];
		chips[i].optional = opt.optional[i];
		run_chip(&chips[i]);
		if (!strcmp(chips[i].state, "ok") ||
		    !strcmp(chips[i].state, "interrupted") ||
		    !strcmp(chips[i].state, "aborted"))
			tested++;
	}
	/* Also after a signal between chips or inside one. */
	for (i = 0; i < opt.n_addrs; i++) {
		restore_user_data(&chips[i]);
		restore_page(&chips[i]);
	}

	i2c_set_tap(bus, NULL, NULL);
	r = i2c_close(bus);
	check("i2c_close", r == 0);

	printf("\n");
	for (i = 0; i < opt.n_addrs; i++)
		if (chips[i].state)
			summary(&chips[i]);
	printf("SUMMARY bus=%u open=ok chips_tested=%u\n", opt.bus, tested);

	for (i = 0; i < opt.n_addrs; i++) {
		if (chips[i].page_saved)
			printf("\nWARNING: PAGE of 0x%02X NOT restored (was 0x%02X)\n",
			       chips[i].addr, (unsigned)chips[i].page);
		if (chips[i].ud_saved)
			printf("\nWARNING: USER_DATA_04 of 0x%02X NOT restored (was 0x%04X)\n",
			       chips[i].addr, (unsigned)chips[i].ud);
	}
	if (aborted) {
		printf("\nABORTED: %s\n", abort_why);
		printf("The call in progress ran to its end and may have changed the registers of its group.\n");
		if (abort_left[0])
			printf("%s\n", abort_left);
		for (i = 0; i < opt.n_addrs; i++)
			if (abort_page && chips[i].state && !chips[i].page_touched &&
			    chips[i].addr == guard.addr)
				printf("PAGE of 0x%02X was never saved: it may differ from its value at the start\n",
				       chips[i].addr);
		printf("\nRESULT: FAIL (aborted: unexpected write or read; the call in progress may have changed its group; nothing else was done, %d failed)\n",
		       failures);
		return 1;
	}
	if (stop) {
		printf("\nRESULT: FAIL (interrupted, %d failed)\n", failures);
		return 1;
	}
	if (!tested) {
		printf("\nRESULT: FAIL (nothing tested: no LTC2975 or LTC2972 found, %d failed)\n",
		       failures);
		return 1;
	}
	printf("\nRESULT: %s (%d failed, %u chips tested, level %s)\n",
	       failures ? "FAIL" : "PASS", failures, tested,
	       level_names[opt.level]);
	return failures ? 1 : 0;
}
