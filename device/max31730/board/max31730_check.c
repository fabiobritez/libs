/*
 * max31730_check - board test of the max31730 library.
 *
 * Levels, one per run (LEEME.md, "Prueba en la placa", has the exact list
 * of what each one emits):
 * - no option: reads only, and not one read of a register that clears
 *   when read (Thermal Status High and Low, Diode Fault Status), nor of
 *   the alert address 0x0C; the tap checks it;
 * - -c: also reads those three registers, once each, and shows what they
 *   held;
 * - -w: also writes LOCAL_THERMAL_HIGH_LIMIT, three times, each time with
 *   the value it already holds (write_reg, write_value, update_reg).
 * -c and -w run only if the read-only part had no failure. No option
 * writes a value that differs from what the chip holds.
 *
 * After the guard aborts, the program makes no transfer but one: in -w, a
 * read of the limit, to show how it was left. The library call in progress
 * finishes, and so does the one each other thread of the thread test has
 * started.
 *
 * Every call with invalid arguments goes to an instance whose bus is not
 * an open adapter (test/test_max31730.c): safety never depends on the code
 * under test.
 *
 * Exit status 0 if every check passed, 1 otherwise. Lines ending in "ok" or
 * "FAIL" are checks; the rest is a report. SUMMARY lines have a fixed
 * format for grep.
 */
#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "i2c.h"
#include "max31730.h"

static int failures;

static void check(const char *name, int ok)
{
	printf("  %-62s %s\n", name, ok ? "ok" : "FAIL");
	if (!ok)
		failures++;
}

/* The PC tests: same table, vectors and argument checks, this compiler. */
#define MAX31730_PURE_ONLY
#include "../test/test_max31730.c"

#define ADDR_DEFAULT 0x1c
#define ARA 0x0c
#define CUTOFF 3
#define ROUNDS 100
#define LOG_MAX 4096
#define ARG_TIMEOUT_S 20
#define TEMP_AGREE_C 2.0f

#define C_CONFIG 0x13
#define C_OFFSET 0x16
#define C_IDEALITY 0x14
#define C_LIMIT 0x20		/* LOCAL_THERMAL_HIGH_LIMIT, the one -w writes */
#define C_MFR_ID 0x50
#define C_REVISION 0x51
#define CONFIG_EXTRANGE 0x02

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
	{ EINTR, "EINTR" }, { ERANGE, "ERANGE" }, { EBADF, "EBADF" },
	{ ENODATA, "ENODATA" },
};

#define LEVEL_READ 0
#define LEVEL_CLEARS 1
#define LEVEL_WRITE 2

static const char *const level_names[3] = { "read_only", "clears", "write_same" };

static struct {
	unsigned bus;
	unsigned addr;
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

static struct i2c *bus;

/* --- the program's own register map -------------------------------------- */

/*
 * REGISTROS.md section 4, typed here and not taken from the library: each
 * value with its size, and the three registers that clear when read.
 */
static const struct {
	uint8_t code;
	uint8_t size;
	uint8_t clears;
} map[] = {
	{ 0x00, 2, 0 }, { 0x02, 2, 0 }, { 0x04, 2, 0 }, { 0x06, 2, 0 },
	{ 0x10, 2, 0 }, { 0x12, 1, 0 }, { 0x13, 1, 0 }, { 0x14, 1, 0 },
	{ 0x15, 1, 0 }, { 0x16, 1, 0 }, { 0x17, 1, 0 }, { 0x18, 1, 0 },
	{ 0x19, 1, 0 }, { 0x1a, 1, 0 }, { 0x1b, 1, 0 }, { 0x1c, 1, 0 },
	{ 0x20, 2, 0 }, { 0x22, 2, 0 }, { 0x24, 2, 0 }, { 0x26, 2, 0 },
	{ 0x30, 2, 0 }, { 0x32, 1, 1 }, { 0x33, 1, 1 }, { 0x34, 1, 0 },
	{ 0x35, 1, 0 }, { 0x36, 1, 1 }, { 0x40, 2, 0 }, { 0x42, 2, 0 },
	{ 0x44, 2, 0 }, { 0x46, 2, 0 }, { 0x50, 1, 0 }, { 0x51, 1, 0 },
};

#define MAP_N (sizeof(map) / sizeof(map[0]))

static int map_index(unsigned code)
{
	unsigned i;

	for (i = 0; i < MAP_N; i++)
		if (map[i].code == code)
			return (int)i;
	return -1;
}

/* Two's complement, 1/256 C; +64 C with EXTRANGE (REGISTROS.md 3). */
static float own_temp(uint32_t raw, unsigned cfg)
{
	long n = raw & 0x8000u ? (long)raw - 65536L : (long)raw;

	return (float)n / 256.0f + (cfg & CONFIG_EXTRANGE ? 64.0f : 0.0f);
}

/*
 * Offset and ideality, computed here: table 14 and the table 9 typed in
 * test/test_max31730.c from REGISTROS.md. 0 if raw has no value.
 */
static int own_value(unsigned code, uint32_t raw, float *f)
{
	if (code == C_OFFSET) {
		*f = -14.875f + (float)raw * 0.125f;
		return 1;
	}
	if (code == C_IDEALITY && raw < 64) {
		*f = ideality9[raw];
		return 1;
	}
	return 0;
}

/* --- tap ----------------------------------------------------------------- */

struct tap_entry {
	pthread_t thread;
	unsigned addr;
	size_t tx_len, rx_len;
	uint8_t tx[4], rx[4];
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
 * The guard: what the step running now may emit, checked by the tap on
 * every transaction, whatever the library under test does. Reads only of
 * a register of the program's map, with one register byte and exactly its
 * size; the ones that clear only in the -c step, once each; writes only in
 * the -w step, to C_LIMIT with the value read. Anything else, or anything
 * to another address, aborts the run.
 */
#define G_READ 0	/* reads that change nothing */
#define G_CLEARS 1	/* also each clearing register, once */
#define G_SAME 2	/* also C_LIMIT written with exactly guard.val */

static struct {
	int mode;
	unsigned addr;
	uint16_t val;
	unsigned cleared[MAP_N];
	unsigned writes;	/* every write transaction seen */
} guard;

static volatile sig_atomic_t aborted;
static char abort_why[160];

static const char *guard_fault(unsigned addr, const uint8_t *tx,
			       size_t tx_len, size_t rx_len)
{
	int i;

	if (addr != guard.addr)
		return "transaction to another address";
	if (!rx_len) {
		if (guard.mode == G_SAME && tx_len == 3 && tx[0] == C_LIMIT &&
		    tx[1] == (guard.val >> 8) && tx[2] == (guard.val & 0xff))
			return NULL;
		return "write not allowed in this step";
	}
	if (tx_len != 1)
		return "read without exactly one register byte";
	i = map_index(tx[0]);
	if (i < 0)
		return "read of an address outside the map";
	if (rx_len != map[i].size)
		return "read of another size than the register's";
	if (map[i].clears &&
	    (guard.mode != G_CLEARS || guard.cleared[i]++ != 0))
		return "read of a register that clears when read";
	return NULL;
}

static void guard_check(unsigned addr, const uint8_t *tx, size_t tx_len,
			size_t rx_len)
{
	const char *why;
	size_t k;
	int len;

	if (!rx_len)
		guard.writes++;
	if (aborted)
		return;
	why = guard_fault(addr, tx, tx_len, rx_len);
	if (!why)
		return;
	len = snprintf(abort_why, sizeof(abort_why), "%s, at 0x%02X: tx", why,
		       addr);
	for (k = 0; k < tx_len && k < 4 && len > 0 &&
	     (size_t)len < sizeof(abort_why) - 4; k++)
		len += snprintf(abort_why + len, sizeof(abort_why) - (size_t)len,
				" %02X", tx[k]);
	if (len > 0 && (size_t)len < sizeof(abort_why) - 16)
		snprintf(abort_why + len, sizeof(abort_why) - (size_t)len,
			 ", rx %u", (unsigned)rx_len);
	aborted = 1;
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
		for (k = 0; !e->rx_null && k < e->rx_len && k < sizeof(e->rx); k++)
			printf(" %02X", e->rx[k]);
		printf(", %s\n", rstr(e->result, s, sizeof(s)));
	}
}

static int is_write(const struct tap_entry *e)
{
	return e->rx_len == 0;
}

/* e is a successful read of n bytes from register code, at addr. */
static int read_ok(const struct tap_entry *e, unsigned addr, unsigned code,
		   size_t n)
{
	return e->addr == addr && e->result == 0 && e->tx_len == 1 &&
	       e->tx[0] == code && e->rx_len == n && !e->rx_null;
}

/* e writes exactly code and its two bytes, high byte first. */
static int write_ok(const struct tap_entry *e, unsigned addr, unsigned code,
		    uint32_t raw)
{
	return e->addr == addr && e->result == 0 && e->rx_len == 0 &&
	       e->tx_len == 3 && e->tx[0] == code && e->tx[1] == (raw >> 8) &&
	       e->tx[2] == (raw & 0xffu);
}

static uint32_t rx_value(const struct tap_entry *e)
{
	return e->rx_len == 1 ? e->rx[0] : (uint32_t)(e->rx[0] << 8 | e->rx[1]);
}

/* --- the chip ------------------------------------------------------------ */

static struct {
	struct max31730 dev;
	const char *state;
	int init_r;
	unsigned init_reads, init_writes, read_only_writes;
	int have[0x60];
	uint32_t val[0x60];
	int temp_ok[MAX31730_CHANNELS];
	float temp_c[MAX31730_CHANNELS];
	int high_ok, limit_ok[5];
	float high_c, limit_c[5];
	const char *clears, *write;
	int status_read;
	uint32_t st_high, st_low;
	unsigned diode;
	int limit_read, limit_after_r;
	uint32_t limit_before, limit_after;
	int failed;
} chip;

static const struct max31730_reg *creg(const char *name)
{
	return max31730_reg_find(&chip.dev, name);
}

static int init_chip(void)
{
	char s[32];
	unsigned i, w = 0;
	int order;

	printf("  max31730_init, with the tap\n");
	memset(&chip.dev, 0, sizeof(chip.dev));
	tap_on();
	chip.init_r = max31730_init(&chip.dev, bus, opt.addr);
	tap_off();
	for (i = 0; i < tap_n(); i++) {
		const struct tap_entry *e = &tlog.e[i];

		if (is_write(e))
			w++;
		printf("    %s 0x%02X, %u bytes, %s\n",
		       is_write(e) ? "WRITE" : "read", e->tx[0],
		       (unsigned)(is_write(e) ? e->tx_len : e->rx_len),
		       rstr(e->result, s, sizeof(s)));
	}
	chip.init_writes = w;
	chip.init_reads = tap_n() - w;
	printf("    init gives %s\n", rstr(chip.init_r, s, sizeof(s)));
	check("init: no write on the bus", w == 0 && tlog.count <= LOG_MAX);
	/* Two reads after a success; a failure stops after the first one. */
	order = tap_n() >= 1 && read_ok(&tlog.e[0], opt.addr, C_MFR_ID, 1);
	if (chip.init_r == 0)
		order = order && tap_n() == 2 &&
			read_ok(&tlog.e[1], opt.addr, C_REVISION, 1);
	else
		order = tap_n() == 1 && tlog.e[0].tx_len == 1 &&
			tlog.e[0].tx[0] == C_MFR_ID && tlog.e[0].rx_len == 1;
	check(chip.init_r == 0 ?
	      "init: reads 0x50 and then 0x51, one byte each, nothing else" :
	      "init: one read of 0x50, one byte, nothing else", order);
	if (aborted)
		return 0;

	if (chip.init_r == -EREMOTEIO || chip.init_r == -EIO ||
	    chip.init_r == -ENXIO) {
		chip.state = "absent";
		return 0;
	}
	if (chip.init_r == -ENODEV) {
		chip.state = "not_max31730";
		printf("    Manufacturer ID is not 0x4D; raw frames:\n");
		tap_dump("      ");
		return 0;
	}
	if (chip.init_r) {
		chip.state = "error";
		tap_dump("      ");
		return 0;
	}
	printf("    Manufacturer ID 0x%02X, Revision Code 0x%02X\n",
	       tlog.e[0].rx[0], chip.dev.revision);
	check("init fills the instance (address, bus, revision as read)",
	      chip.dev.addr == opt.addr && chip.dev.bus == bus &&
	      tap_n() == 2 && chip.dev.revision == tlog.e[1].rx[0]);
	return 1;
}

static const char *const ch_names[MAX31730_CHANNELS] = {
	"local", "remote1", "remote2", "remote3"
};

static void print_channels(unsigned v)
{
	unsigned c;
	int any = 0;

	for (c = 0; c < MAX31730_CHANNELS; c++)
		if (v >> c & 1u) {
			printf(" %s", ch_names[c]);
			any = 1;
		}
	if (!any)
		printf(" none");
	if (v & 0xf0u)
		printf(" (reserved bits 0x%02X)", v & 0xf0u);
}

/*
 * Every register of the library's table that the program's map says does
 * not clear: one read each, checked in the tap as one transfer of its
 * exact size; the ones without LIVE twice, Configuration three times.
 */
static void sweep(void)
{
	const struct max31730_reg *r;
	uint32_t a, b;
	float f;
	int i, n, m, ra, rb, ok = 1, frames = 1, stable = 1, known = 1, read = 0;
	char s[32];

	/* Configuration first: the temperatures below are shown with it. */
	if (max31730_read_reg(&chip.dev, creg("CONFIGURATION"), 0, &a) == 0) {
		chip.have[C_CONFIG] = 1;
		chip.val[C_CONFIG] = a;
	}
	n = max31730_reg_count(&chip.dev);
	for (i = 0; i < n && !aborted; i++) {
		r = max31730_reg_at(&chip.dev, i);
		m = map_index(r->code);
		if (m < 0 || map[m].size != r->size) {
			printf("    %s 0x%02X: not in the program's map, not read\n",
			       r->name, r->code);
			known = 0;
			continue;
		}
		if (map[m].clears)
			continue;
		read++;
		a = b = 0;
		tap_on();
		ra = max31730_read_reg(&chip.dev, r, 0, &a);
		tap_off();
		if (aborted)
			break;
		if (!(tap_n() == 1 && read_ok(&tlog.e[0], opt.addr, r->code,
					       map[m].size)) &&
		    !(ra && tap_n() == 1)) {
			printf("    %s: frames:\n", r->name);
			tap_dump("      ");
			frames = 0;
		}
		printf("    %-32s 0x%02X: ", r->name, r->code);
		if (ra) {
			printf("%s\n", rstr(ra, s, sizeof(s)));
			ok = 0;
			continue;
		}
		printf(r->size == 1 ? "0x%02X" : "0x%04X", (unsigned)a);
		if (r->flags & MAX31730_REG_CONTEXT) {
			if (chip.have[C_CONFIG])
				printf(" = %.4f %s", (double)own_temp(a, chip.val[C_CONFIG]),
				       r->unit);
		} else if (own_value(r->code, a, &f)) {
			printf(" = %.6g%s%s", (double)f, r->unit[0] ? " " : "", r->unit);
		} else if (r->code == C_CONFIG) {
			printf(" (EXTRANGE %u, %s mode)", (unsigned)(a >> 1 & 1u),
			       a >> 4 & 1u ? "comparator" : "interrupt");
		}
		printf("\n");
		chip.have[r->code] = 1;
		chip.val[r->code] = a;
		if (!(r->flags & MAX31730_REG_LIVE)) {
			rb = max31730_read_reg(&chip.dev, r, 0, &b);
			if (aborted)
				break;
			if (rb || a != b) {
				printf("      second read: %s 0x%04X\n",
				       rstr(rb, s, sizeof(s)), (unsigned)b);
				stable = 0;
			}
		}
	}
	if (aborted)
		return;
	printf("    %d registers read; Thermal Status High, Low and Diode Fault Status NOT read\n",
	       read);
	check("every descriptor is in the program's map with its size", known);
	check("register layer: every register without a read effect, no error",
	      ok && read == 29);
	check("... each one transfer: its register, then exactly its size", frames);
	check("... what does not change by itself reads the same twice", stable);
}

/*
 * The frames of a read_value of a CONTEXT register, from entry i: a byte
 * read of Configuration, then a 2-byte read of the value; *f is what they
 * decode to, computed here.
 */
static int context_frames(unsigned i, unsigned code, float *f)
{
	if (i + 2 != tap_n() || !read_ok(&tlog.e[i], opt.addr, C_CONFIG, 1) ||
	    !read_ok(&tlog.e[i + 1], opt.addr, code, 2) ||
	    !pthread_equal(tlog.e[i].thread, tlog.e[i + 1].thread))
		return 0;
	*f = own_temp(rx_value(&tlog.e[i + 1]), tlog.e[i].rx[0]);
	return 1;
}

static const char *const limit_names[5] = {
	"LOCAL_THERMAL_HIGH_LIMIT", "REMOTE_1_THERMAL_HIGH_LIMIT",
	"REMOTE_2_THERMAL_HIGH_LIMIT", "REMOTE_3_THERMAL_HIGH_LIMIT",
	"THERMAL_LOW_LIMIT_ALL_CHANNELS",
};

/*
 * read_value of every register with a physical format, checked in the tap
 * against a conversion done here.
 */
static void values(void)
{
	const struct max31730_reg *r;
	float f, want = 0.0f;
	int i, n, k, rv, ok = 1, frames = 1;
	char s[32];

	n = max31730_reg_count(&chip.dev);
	for (i = 0; i < n && !aborted; i++) {
		r = max31730_reg_at(&chip.dev, i);
		if ((r->flags & MAX31730_REG_FMT_MASK) == MAX31730_REG_FMT_RAW)
			continue;
		tap_on();
		rv = max31730_read_value(&chip.dev, r, 0, &f);
		tap_off();
		if (aborted)
			break;
		if (r->flags & MAX31730_REG_CONTEXT)
			k = context_frames(0, r->code, &want);
		else
			k = tap_n() == 1 && read_ok(&tlog.e[0], opt.addr, r->code, 1) &&
			    own_value(r->code, rx_value(&tlog.e[0]), &want);
		printf("    %-32s %s", r->name, rstr(rv, s, sizeof(s)));
		if (!rv)
			printf(", %.4f%s%s", (double)f, r->unit[0] ? " " : "", r->unit);
		printf("\n");
		if (rv) {
			tap_dump("      ");
			ok = 0;
			continue;
		}
		if (!k || f != want) {
			tap_dump("      ");
			frames = 0;
		}
		for (k = 0; k < 5; k++)
			if (!strcmp(r->name, limit_names[k])) {
				chip.limit_ok[k] = 1;
				chip.limit_c[k] = f;
			}
		if (r->code == 0x10) {
			chip.high_ok = 1;
			chip.high_c = f;
		}
	}
	if (aborted)
		return;
	check("read_value of every register with a format, no error", ok);
	check("... the frames expected, and the value as converted here", frames);
}

/* The four temperatures, functional layer and register layer. */
static void temperatures(void)
{
	static const char *const names[MAX31730_CHANNELS] = {
		"LOCAL_TEMPERATURE", "REMOTE_1_TEMPERATURE",
		"REMOTE_2_TEMPERATURE", "REMOTE_3_TEMPERATURE",
	};
	uint32_t raw;
	float f, want = 0.0f, g;
	unsigned c;
	int r, rr, k;
	char s[32], name[96];

	printf("  temperatures: read_temperature, then read_reg of the same register\n");
	for (c = 0; c < MAX31730_CHANNELS; c++) {
		tap_on();
		r = max31730_read_temperature(&chip.dev, c, &f);
		tap_off();
		if (aborted)
			return;
		k = context_frames(0, 2 * c, &want);
		rr = max31730_read_reg(&chip.dev, creg(names[c]), 0, &raw);
		if (aborted)
			return;
		g = rr ? 0.0f : own_temp(raw, k ? tlog.e[0].rx[0] : 0);
		printf("    channel %u (%s): %s", c, ch_names[c], rstr(r, s, sizeof(s)));
		if (!r)
			printf(", %.4f C", (double)f);
		if (!rr)
			printf("; read_reg 0x%04X = %.4f C%s", (unsigned)raw, (double)g,
			       raw == 0 ? " (0x0000: a diode fault, no conversion yet, or 0 C)" : "");
		printf("\n");
		snprintf(name, sizeof(name),
			 "channel %u: Configuration and 0x%02X in one hold, value as decoded",
			 c, 2 * c);
		check(name, r == 0 && k && f == want);
		snprintf(name, sizeof(name),
			 "channel %u: read_reg agrees within %.0f C", c,
			 (double)TEMP_AGREE_C);
		check(name, r == 0 && rr == 0 && f - g <= TEMP_AGREE_C &&
		      g - f <= TEMP_AGREE_C);
		if (!r) {
			chip.temp_ok[c] = 1;
			chip.temp_c[c] = f;
		}
	}
	check("local temperature within the chip's range (-40 to +125 C)",
	      chip.temp_ok[0] && chip.temp_c[0] >= -40.0f &&
	      chip.temp_c[0] <= 125.0f);
}

struct worker {
	pthread_t th;
	unsigned channel;
	unsigned errors;
};

static void *worker_fn(void *arg)
{
	struct worker *wk = arg;
	unsigned k;
	float f;

	for (k = 0; k < ROUNDS && !aborted; k++)
		if (max31730_read_temperature(&chip.dev, wk->channel, &f))
			wk->errors++;
	return NULL;
}

/* One thread per channel, the same instance, each reading its channel. */
static void threads(void)
{
	struct worker wk[MAX31730_CHANNELS];
	sigset_t all, old;
	unsigned i, j, errors = 0, pairs = 0, bad = 0, switches = 0;
	int started = 0;

	printf("  %u threads on the same instance, one channel each, %u read_temperature each\n",
	       MAX31730_CHANNELS, ROUNDS);
	sigfillset(&all);
	pthread_sigmask(SIG_BLOCK, &all, &old);
	tap_on();
	for (i = 0; i < MAX31730_CHANNELS; i++) {
		memset(&wk[i], 0, sizeof(wk[i]));
		wk[i].channel = i;
		if (pthread_create(&wk[i].th, NULL, worker_fn, &wk[i]))
			break;
		started++;
	}
	pthread_sigmask(SIG_SETMASK, &old, NULL);
	for (i = 0; i < (unsigned)started; i++)
		pthread_join(wk[i].th, NULL);
	tap_off();
	if (aborted)
		return;

	for (i = 0; i < (unsigned)started; i++)
		errors += wk[i].errors;
	/* Pairs: Configuration, then the thread's own channel, same thread. */
	for (i = 0; i + 1 < tap_n(); i += 2) {
		const struct tap_entry *a = &tlog.e[i], *b = &tlog.e[i + 1];
		int ch = -1;

		if (i > 0 && !pthread_equal(a->thread, tlog.e[i - 1].thread))
			switches++;
		for (j = 0; j < (unsigned)started; j++)
			if (pthread_equal(a->thread, wk[j].th))
				ch = (int)wk[j].channel;
		pairs++;
		if (ch < 0 || !pthread_equal(a->thread, b->thread) ||
		    !read_ok(a, opt.addr, C_CONFIG, 1) ||
		    !read_ok(b, opt.addr, 2u * (unsigned)ch, 2))
			bad++;
	}
	printf("    %d threads started, %u pairs in the log, %u thread switches\n",
	       started, pairs, switches);
	check("threads: all started", started == MAX31730_CHANNELS);
	check("threads: no error", errors == 0);
	check("threads: tap saw every transaction",
	      tlog.count == (unsigned)started * ROUNDS * 2);
	check("threads: each value read right after its Configuration, own channel",
	      bad == 0 && pairs == (unsigned)started * ROUNDS);
}

static void read_only_part(void)
{
	unsigned w0 = guard.writes;

	printf("  every register that does not clear when read (register layer)\n");
	sweep();
	if (!aborted) {
		printf("  read_value\n");
		values();
	}
	if (!aborted)
		temperatures();
	if (!aborted)
		threads();
	chip.read_only_writes = guard.writes - w0;
	if (aborted)
		return;
	printf("    %u writes in the read-only part\n", chip.read_only_writes);
	check("read-only part: no write, no read that clears (guard)",
	      chip.read_only_writes == 0);
}

/* --- level 2: the registers that clear when read ------------------------- */

static void clears_part(void)
{
	static const char *const names[MAX31730_CHANNELS] = {
		"LOCAL_TEMPERATURE", "REMOTE_1_TEMPERATURE",
		"REMOTE_2_TEMPERATURE", "REMOTE_3_TEMPERATURE",
	};
	uint32_t raw[MAX31730_CHANNELS];
	unsigned c, faults = 0;
	int r1, r2 = -EINVAL, r3, rt = 0, ok;
	char s[3][32];

	printf("  registers that clear when read (-c): once each\n");
	chip.clears = "error";
	guard_set(G_CLEARS);
	tap_on();
	r1 = max31730_read_reg(&chip.dev, creg("THERMAL_STATUS_HIGH_TEMPERATURE"),
			       0, &chip.st_high);
	if (!aborted)
		r2 = max31730_read_reg(&chip.dev,
				       creg("THERMAL_STATUS_LOW_TEMPERATURE"), 0,
				       &chip.st_low);
	tap_off();
	if (aborted) {
		chip.clears = "aborted";
		return;
	}
	ok = tap_n() == 2 && read_ok(&tlog.e[0], opt.addr, 0x32, 1) &&
	     read_ok(&tlog.e[1], opt.addr, 0x33, 1);
	printf("    Thermal Status, High: %s", rstr(r1, s[0], sizeof(s[0])));
	if (!r1) {
		printf(", 0x%02X:", (unsigned)chip.st_high);
		print_channels(chip.st_high);
	}
	printf("\n    Thermal Status, Low: %s", rstr(r2, s[1], sizeof(s[1])));
	if (!r2) {
		printf(", 0x%02X:", (unsigned)chip.st_low);
		print_channels(chip.st_low);
	}
	printf("\n");
	check("read_reg of 0x32 and 0x33: one byte read each, nothing else",
	      r1 == 0 && r2 == 0 && ok);

	/* Temperatures first, faults after, as the header says. */
	for (c = 0; c < MAX31730_CHANNELS && !rt && !aborted; c++)
		rt = max31730_read_reg(&chip.dev, creg(names[c]), 0, &raw[c]);
	if (aborted) {
		chip.clears = "aborted";
		return;
	}
	tap_on();
	r3 = max31730_read_diode_faults(&chip.dev, &faults);
	tap_off();
	if (aborted) {
		chip.clears = "aborted";
		return;
	}
	ok = tap_n() == 1 && read_ok(&tlog.e[0], opt.addr, 0x36, 1);
	printf("    read_diode_faults: %s", rstr(r3, s[2], sizeof(s[2])));
	if (!r3) {
		printf(", Diode Fault Status 0x%02X:", ok ? tlog.e[0].rx[0] : 0u);
		print_channels(faults);
	}
	printf("\n");
	check("read_diode_faults: one byte read of 0x36, nothing else",
	      r3 == 0 && ok);
	check("read_diode_faults: the bits of remote 1 to 3 of what was read",
	      r3 == 0 && ok && faults == (tlog.e[0].rx[0] & 0x0eu));
	for (c = 1; !rt && !r3 && c < MAX31730_CHANNELS; c++)
		if (faults >> c & 1u)
			printf("    channel %u has a diode fault; its temperature read 0x%04X%s\n",
			       c, (unsigned)raw[c],
			       raw[c] == 0 ? " (0x0000, as the datasheet says)" : "");
	guard_set(G_READ);
	if (!r1 && !r2 && !r3) {
		chip.status_read = 1;
		chip.diode = faults;
		chip.clears = "tested";
	}
}

/* --- level 3: one limit written with its own value ----------------------- */

/* After an abort in -w: the one transfer left, to show how the limit is. */
static void limit_after_abort(const struct max31730_reg *lim)
{
	char s[32];

	chip.limit_after_r = max31730_read_reg(&chip.dev, lim, 0,
					       &chip.limit_after);
	printf("    after the abort: LOCAL_THERMAL_HIGH_LIMIT was 0x%04X, reads %s 0x%04X\n",
	       (unsigned)chip.limit_before,
	       rstr(chip.limit_after_r, s, sizeof(s)),
	       (unsigned)chip.limit_after);
	chip.write = "aborted";
}

static void write_part(void)
{
	const struct max31730_reg *lim = creg("LOCAL_THERMAL_HIGH_LIMIT");
	uint32_t raw = 0, back;
	float f;
	int r, rb, ok, done = 0;
	char s[32];

	printf("  LOCAL_THERMAL_HIGH_LIMIT (-w): written three times with the value it holds\n");
	chip.write = "error";
	r = max31730_read_reg(&chip.dev, lim, 0, &raw);
	if (aborted)
		return;
	printf("    read 0x%04X: %s\n", (unsigned)raw, rstr(r, s, sizeof(s)));
	check("LOCAL_THERMAL_HIGH_LIMIT read before writing it", r == 0);
	if (r)
		return;
	chip.limit_read = 1;
	chip.limit_before = chip.limit_after = raw;
	chip.limit_after_r = 0;
	if (raw & 0x000fu) {
		printf("    D3-D0 are not 0: the value would not encode back, NOT written\n");
		chip.write = "skipped";
		return;
	}
	i2c_lock(bus);
	guard.val = (uint16_t)raw;
	guard.mode = G_SAME;
	i2c_unlock(bus);

	tap_on();
	r = max31730_write_reg(&chip.dev, lim, 0, raw);
	tap_off();
	tap_dump("      ");
	if (aborted) {
		limit_after_abort(lim);
		return;
	}
	ok = tap_n() == 1 && write_ok(&tlog.e[0], opt.addr, C_LIMIT, raw);
	rb = max31730_read_reg(&chip.dev, lim, 0, &back);
	check("write_reg: one write of 20 hi lo, nothing else", r == 0 && ok);
	check("... reads back the same", rb == 0 && back == raw);
	done += r == 0 && ok && rb == 0 && back == raw;

	f = own_temp(raw, chip.val[C_CONFIG]);
	tap_on();
	r = max31730_write_value(&chip.dev, lim, 0, f);
	tap_off();
	tap_dump("      ");
	if (aborted) {
		limit_after_abort(lim);
		return;
	}
	ok = tap_n() == 2 && read_ok(&tlog.e[0], opt.addr, C_CONFIG, 1) &&
	     write_ok(&tlog.e[1], opt.addr, C_LIMIT, raw);
	rb = max31730_read_reg(&chip.dev, lim, 0, &back);
	printf("    write_value %.4f C: %s\n", (double)f, rstr(r, s, sizeof(s)));
	check("write_value: Configuration read, then one write, same code",
	      r == 0 && ok);
	check("... reads back the same", rb == 0 && back == raw);
	done += r == 0 && ok && rb == 0 && back == raw;

	tap_on();
	r = max31730_update_reg(&chip.dev, lim, 0, 0xff00u, raw & 0xff00u);
	tap_off();
	tap_dump("      ");
	if (aborted) {
		limit_after_abort(lim);
		return;
	}
	ok = tap_n() == 2 && read_ok(&tlog.e[0], opt.addr, C_LIMIT, 2) &&
	     write_ok(&tlog.e[1], opt.addr, C_LIMIT, raw);
	rb = max31730_read_reg(&chip.dev, lim, 0, &back);
	check("update_reg: one 2-byte read, then one write of the merged value",
	      r == 0 && ok);
	check("... reads back the same", rb == 0 && back == raw);
	done += r == 0 && ok && rb == 0 && back == raw;
	chip.limit_after_r = rb;
	chip.limit_after = back;
	guard_set(G_READ);
	chip.write = done == 3 ? "tested" : "error";
}

/* --- run ----------------------------------------------------------------- */

static void run_chip(void)
{
	int f0 = failures;

	printf("\nChip at 0x%02X\n", opt.addr);
	chip.state = "error";
	chip.clears = chip.write = "skipped";
	i2c_lock(bus);
	guard.addr = opt.addr;
	guard.mode = G_READ;
	i2c_unlock(bus);
	if (!init_chip())
		goto out;
	chip.state = "ok";
	read_only_part();
	/* What has an effect runs only after a clean read-only part. */
	if (opt.level != LEVEL_READ && !aborted && failures) {
		printf("\n  the read-only part failed: %s NOT run\n",
		       opt.level == LEVEL_CLEARS ? "-c" : "-w");
		chip.clears = opt.level == LEVEL_CLEARS ? "not_run" : chip.clears;
		chip.write = opt.level == LEVEL_WRITE ? "not_run" : chip.write;
	} else if (!aborted && opt.level == LEVEL_CLEARS) {
		clears_part();
	} else if (!aborted && opt.level == LEVEL_WRITE) {
		write_part();
	}
out:
	if (aborted)
		chip.state = "aborted";
	chip.failed = failures - f0;
}

static void print_reg(const char *key, unsigned code, int width)
{
	if (chip.have[code])
		printf(width == 1 ? " %s=0x%02X" : " %s=0x%04X", key,
		       (unsigned)chip.val[code]);
	else
		printf(" %s=NOT_READ", key);
}

static void print_c(const char *key, int ok, float c)
{
	if (ok)
		printf(" %s=%.4f", key, (double)c);
	else
		printf(" %s=NOT_READ", key);
}

static void summary(void)
{
	static const char *const lim_keys[5] = {
		"local_high", "remote1_high", "remote2_high", "remote3_high", "low"
	};
	char s[32];
	unsigned c;

	printf("SUMMARY addr=0x%02X state=%s", opt.addr, chip.state);
	if (chip.init_r)
		printf(" errno=%s", sstr(chip.init_r, s, sizeof(s)));
	print_reg("manufacturer_id", C_MFR_ID, 1);
	print_reg("revision", C_REVISION, 1);
	printf(" init_reads=%u init_writes=%u", chip.init_reads, chip.init_writes);
	if (!strcmp(chip.state, "ok") || !strcmp(chip.state, "aborted"))
		printf(" read_only_writes=%u", chip.read_only_writes);
	printf(" level=%s clears=%s write=%s failed=%d\n", level_names[opt.level],
	       chip.clears, chip.write, chip.failed);
	if (!chip.dev.magic)
		return;

	printf("SUMMARY config");
	print_reg("configuration", C_CONFIG, 1);
	if (chip.have[C_CONFIG])
		printf(" extrange=%u mode=%s stop=%u timeout_disabled=%u fault_queue_bits=%u",
		       (unsigned)(chip.val[C_CONFIG] >> 1 & 1u),
		       chip.val[C_CONFIG] >> 4 & 1u ? "comparator" : "interrupt",
		       (unsigned)(chip.val[C_CONFIG] >> 7 & 1u),
		       (unsigned)(chip.val[C_CONFIG] >> 5 & 1u),
		       (unsigned)(chip.val[C_CONFIG] >> 2 & 3u));
	print_reg("channel_enable", 0x35, 1);
	print_reg("therm_mask", 0x34, 1);
	print_reg("highest_enable", 0x12, 1);
	print_reg("filter", 0x18, 1);
	print_reg("beta_enable", 0x19, 1);
	print_reg("offset", 0x16, 1);
	print_reg("offset_enable", 0x17, 1);
	print_reg("ideality", 0x14, 1);
	print_reg("ideality_enable", 0x15, 1);
	printf("\n");

	printf("SUMMARY temperatures");
	for (c = 0; c < MAX31730_CHANNELS; c++)
		print_c(ch_names[c], chip.temp_ok[c], chip.temp_c[c]);
	print_c("highest", chip.high_ok, chip.high_c);
	print_reg("raw_local", 0x00, 2);
	print_reg("raw_remote1", 0x02, 2);
	print_reg("raw_remote2", 0x04, 2);
	print_reg("raw_remote3", 0x06, 2);
	printf("\n");

	printf("SUMMARY limits");
	for (c = 0; c < 5; c++)
		print_c(lim_keys[c], chip.limit_ok[c], chip.limit_c[c]);
	print_reg("raw_local_high", 0x20, 2);
	print_reg("raw_low", 0x30, 2);
	print_reg("ref_local", 0x40, 2);
	print_reg("ref_remote1", 0x42, 2);
	print_reg("ref_remote2", 0x44, 2);
	print_reg("ref_remote3", 0x46, 2);
	printf("\n");

	if (chip.status_read)
		printf("SUMMARY status status_high=0x%02X status_low=0x%02X diode_fault=0x%02X\n",
		       (unsigned)chip.st_high, (unsigned)chip.st_low, chip.diode);
	if (chip.limit_read) {
		printf("SUMMARY write register=0x%02X before=0x%04X", C_LIMIT,
		       (unsigned)chip.limit_before);
		if (chip.limit_after_r)
			printf(" after=%s\n", sstr(chip.limit_after_r, s, sizeof(s)));
		else
			printf(" after=0x%04X\n", (unsigned)chip.limit_after);
	}
}

/* --- main ---------------------------------------------------------------- */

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
	printf("usage: %s [-b bus] [-a addr] [-c | -w]\n"
	       "  -b bus    /dev/i2c-<bus>. Default 0\n"
	       "  -a addr   chip address, hex. Default %x\n"
	       "  (none)    reads only, and no read of a register that clears\n"
	       "  -c        also READS, once each, the registers that clear when\n"
	       "            read (Thermal Status High and Low, Diode Fault Status)\n"
	       "  -w        also WRITES LOCAL_THERMAL_HIGH_LIMIT with the value it\n"
	       "            already holds, three times\n",
	       argv0, ADDR_DEFAULT);
}

static int parse(int argc, char **argv)
{
	unsigned long v;
	char *end;
	int c, levels = 0, addrs = 0;

	opt.addr = ADDR_DEFAULT;
	while ((c = getopt(argc, argv, "b:a:cwh")) != -1) {
		switch (c) {
		case 'b':
			v = strtoul(optarg, &end, 10);
			if (*end || end == optarg || v > 99)
				return -1;
			opt.bus = (unsigned)v;
			break;
		case 'a':
			v = strtoul(optarg, &end, 16);
			if (*end || end == optarg || v < 0x08 || v > 0x77 ||
			    v == ARA || addrs++)
				return -1;
			opt.addr = (unsigned)v;
			break;
		case 'c':
			opt.level = LEVEL_CLEARS;
			levels++;
			break;
		case 'w':
			opt.level = LEVEL_WRITE;
			levels++;
			break;
		default:
			return -1;
		}
	}
	return optind != argc || levels > 1 ? -1 : 0;
}

/* Descriptor 0 on /dev/null: see test/test_max31730.c. */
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
	int r, f0, null_ok, tested;

	setvbuf(stdout, NULL, _IOLBF, 0);
	null_ok = stdin_to_null() == 0;
	printf("max31730_check %s (i2c %s)\n", max31730_version(), i2c_version());
	if (parse(argc, argv)) {
		usage(argv[0]);
		printf("\nRESULT: FAIL (bad options)\n");
		return 1;
	}
	printf("options: bus %u, address 0x%02X, level %s (%s)\n",
	       opt.bus, opt.addr, level_names[opt.level],
	       opt.level == LEVEL_READ ? "no writes, no read that clears" :
	       opt.level == LEVEL_CLEARS ? "READS the registers that clear, once" :
	       "WRITES one limit with its own value");
	printf("built with GCC %s\n", __VERSION__);

	memset(&sa, 0, sizeof(sa));
	sa.sa_handler = on_alarm;
	sigemptyset(&sa.sa_mask);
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
		printf("\nRESULT: FAIL (nothing tested: cannot open %s)\n", path);
		return 1;
	}
	i2c_set_cutoff(bus, CUTOFF);
	/* Installed for the whole run: the guard checks every transaction. */
	i2c_set_tap(bus, tap, NULL);

	run_chip();
	tested = !strcmp(chip.state, "ok") || !strcmp(chip.state, "aborted");

	i2c_set_tap(bus, NULL, NULL);
	r = i2c_close(bus);
	check("i2c_close", r == 0);

	printf("\n");
	summary();
	printf("SUMMARY bus=%u open=ok chips_tested=%d\n", opt.bus, tested);

	if (aborted) {
		printf("\nABORTED: %s\n", abort_why);
		printf("\nRESULT: FAIL (aborted: unexpected transaction; nothing more was done, %d failed)\n",
		       failures);
		return 1;
	}
	if (!tested) {
		printf("\nRESULT: FAIL (nothing tested: no MAX31730 at 0x%02X, %d failed)\n",
		       opt.addr, failures);
		return 1;
	}
	printf("\nRESULT: %s (%d failed, level %s)\n", failures ? "FAIL" : "PASS",
	       failures, level_names[opt.level]);
	return failures ? 1 : 0;
}
