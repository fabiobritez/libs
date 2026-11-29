/*
 * pmbus_check - board test of the pmbus library, against the LTC2975.
 *
 * What reaches the bus (LEEME.md has the exact list):
 * - by default, reads of commands that are not paged (PMBUS_NO_PAGE), and
 *   write frames to an address that was just verified absent: only its
 *   START and address byte go out, and nobody acknowledges them;
 * - with -p, also writes of the PAGE register (nothing else), saved at the
 *   start and restored at the end, also after a failure or a signal;
 * - with -m, also one block read with max above the count.
 *
 * Every call with invalid arguments goes to a handle that is not an open
 * bus (see fake_bus): safety never depends on the code under test.
 *
 * Exit status: 0 if every check passed, 1 otherwise. Lines ending in "ok"
 * or "FAIL" are checks, "BUSY" a check not counted because the chip was
 * busy; the rest is a report. SUMMARY lines have a fixed format for grep.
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

static int failures;

static void check(const char *name, int ok)
{
	printf("  %-60s %s\n", name, ok ? "ok" : "FAIL");
	if (!ok)
		failures++;
}

/* The PC tests: same vectors and sweeps, built by the board's compiler. */
#define PMBUS_PURE_ONLY
#include "../test/test_pmbus.c"

#define CHIPS_MAX 8
#define LTC_GLOBAL 0x5b
#define ARA 0x0c
#define NACK_DEFAULT 0x30
#define CUTOFF 3
#define THREADS 4
#define ROUNDS_DEFAULT 100
#define LOG_MAX 4096
#define SENT 0xa5
#define PAGES 4
#define ARG_TIMEOUT_S 20

/* LTC2975 commands (datasheet command summary). */
#define C_PAGE 0x00
#define C_VOUT_MODE 0x20	/* paged */
#define C_VOUT_COMMAND 0x21	/* paged, L16 */
#define C_VIN_ON 0x35		/* L11 */
#define C_VIN_OFF 0x36		/* L11 */
#define C_VOUT_OV_FAULT 0x40	/* paged, L16 */
#define C_STATUS_WORD 0x79	/* paged */
#define C_STATUS_CML 0x7e
#define C_READ_VIN 0x88		/* L11 */
#define C_READ_IIN 0x89		/* L11 */
#define C_READ_VOUT 0x8b	/* paged, L16 */
#define C_READ_IOUT 0x8c	/* paged, L11 */
#define C_READ_TEMP1 0x8d	/* paged, L11 */
#define C_READ_TEMP2 0x8e	/* L11 */
#define C_READ_POUT 0x96	/* paged, L11 */
#define C_READ_PIN 0x97		/* L11 */
#define C_PMBUS_REVISION 0x98
#define C_MFR_EIN 0xc0		/* block, 12 bytes */
#define MFR_EIN_LEN 12
#define C_MFR_IIN_PEAK 0xc4	/* L11 */
#define C_MFR_CONFIG_ALL 0xd1	/* not paged; bit 2 is pec_en */
#define CONFIG_ALL_PEC_EN 0x0004
#define C_MFR_VIN_PEAK 0xde	/* L11 */
#define C_MFR_SPECIAL_ID 0xe7
#define C_MFR_COMMON 0xef
#define C_MFR_VIN_MIN 0xfc	/* L11 */
#define COMMON_NOT_BUSY 0x40
#define VOUT_MODE_LTC2975 0x13	/* ULINEAR16, exponent -13 */
#define L16_EXP (-13)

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
	{ EBADF, "EBADF" },
};

static struct {
	unsigned bus;
	unsigned addrs[CHIPS_MAX];
	int optional[CHIPS_MAX];
	unsigned n_addrs;
	unsigned nack;
	unsigned rounds;
	int paged;		/* -p: writes PAGE */
	int malformed;		/* -m: block read with max above the count */
} opt;

static volatile sig_atomic_t stop;
static struct i2c *bus;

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

/* "-EREMOTEIO(121)": the SUMMARY form, without spaces, like i2c_check. */
static const char *sstr(int r, char *buf, size_t size)
{
	if (r >= 0)
		snprintf(buf, size, "%d", r);
	else
		snprintf(buf, size, "-%s(%d)", ename(r), -r);
	return buf;
}

static long ms_between(const struct timespec *a, const struct timespec *b)
{
	return (long)(b->tv_sec - a->tv_sec) * 1000L +
	       (b->tv_nsec - a->tv_nsec) / 1000000L;
}

static void now(struct timespec *t)
{
	clock_gettime(CLOCK_MONOTONIC, t);
}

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
	unsigned count;
	struct tap_entry e[LOG_MAX];
} tlog;

static void tap(void *ctx, unsigned addr, const uint8_t *tx, size_t tx_len,
		const uint8_t *rx, size_t rx_len, int result)
{
	struct tap_entry *e;

	(void)ctx;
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
	tlog.count = 0;
	i2c_set_tap(bus, tap, NULL);
}

static void tap_off(void)
{
	i2c_set_tap(bus, NULL, NULL);
}

static void tap_dump(const char *indent)
{
	unsigned i;
	size_t k;
	char s[32];

	for (i = 0; i < tlog.count && i < LOG_MAX; i++) {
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

/* PEC of a write frame (bitwise reference): address with W, then bytes. */
static uint8_t pec_w(unsigned addr, const uint8_t *p, size_t n)
{
	uint8_t a = (uint8_t)(addr << 1);

	return ref_crc8(ref_crc8(0, &a, 1), p, n);
}

/* PEC of a read: address W, command, address R, then n bytes read. */
static uint8_t pec_r(unsigned addr, uint8_t cmd, const uint8_t *p, size_t n)
{
	uint8_t h[3];

	h[0] = (uint8_t)(addr << 1);
	h[1] = cmd;
	h[2] = (uint8_t)(addr << 1 | 1);
	return ref_crc8(ref_crc8(0, h, 3), p, n);
}

/* Entry e is a successful read of cmd at addr with the exact frame. */
static int read_frame_ok(const struct tap_entry *e, unsigned addr,
			 unsigned flags, uint8_t cmd, size_t data_len)
{
	size_t want = data_len + ((flags & PMBUS_PEC) ? 1 : 0);

	if (e->addr != addr || e->result != 0 || e->tx_len != 1 ||
	    e->tx[0] != cmd || e->rx_len != want || e->rx_null)
		return 0;
	if (flags & PMBUS_PEC)
		return e->rx[data_len] == pec_r(addr, cmd, e->rx, data_len);
	return 1;
}

/* Entry e is a write of PAGE = page at addr with the exact frame. */
static int page_frame_ok(const struct tap_entry *e, unsigned addr,
			 unsigned flags, int page)
{
	uint8_t f[2];

	f[0] = C_PAGE;
	f[1] = (uint8_t)page;
	if (e->addr != addr || e->rx_len != 0 || e->tx_len !=
	    (size_t)((flags & PMBUS_PEC) ? 3 : 2) || e->tx[0] != f[0] ||
	    e->tx[1] != f[1])
		return 0;
	return !(flags & PMBUS_PEC) || e->tx[2] == pec_w(addr, f, 2);
}

/* Entry e wrote exactly the n bytes of want, read nothing. */
static int tx_is(const struct tap_entry *e, unsigned addr, const uint8_t *want,
		 size_t n)
{
	return e->addr == addr && e->tx_len == n && e->rx_len == 0 &&
	       memcmp(e->tx, want, n) == 0;
}

/* --- chips --------------------------------------------------------------- */

/* STATUS_CML around block reads; the worst result wins. */
#define CML_UNSET 0
#define CML_OK 1
#define CML_INCONCLUSIVE 2
#define CML_NOT_READ 3
#define CML_SET 4

static const char *const cml_names[] = {
	"NOT_MEASURED", "ok", "INCONCLUSIVE", "NOT_READ", "SET"
};

struct chip {
	unsigned addr;
	int optional;
	const char *state;
	int failed;
	int skipped;		/* groups skipped because the chip was busy */
	int busy_mid;		/* checks not counted: busy in the middle */
	uint16_t id;
	int pec_en;		/* -1: not read */
	int page_saved;		/* PAGE saved and not restored yet */
	int page_touched;
	uint8_t page;
	const char *paged;
	int nack;		/* errno when absent */
	int cml;		/* block reads with the exact max */
	int cml_over;		/* -m: max above the count */
	uint8_t cml_over_bits;
};

static struct chip chips[CHIPS_MAX];

static int read_common(unsigned addr, uint8_t *v)
{
	return pmbus_read_byte(bus, addr, 0, PMBUS_NO_PAGE, C_MFR_COMMON, v);
}

/* MFR_COMMON never NACKs, even when the chip is busy. */
static int ready(struct chip *c, const char *group)
{
	uint8_t v;
	char s[32];
	int r = read_common(c->addr, &v);

	if (stop)
		return 0;
	if (r) {
		printf("  %s: MFR_COMMON read gives %s, skipped\n", group,
		       rstr(r, s, sizeof(s)));
		c->skipped++;
		return 0;
	}
	if (!(v & COMMON_NOT_BUSY)) {
		printf("  %s: chip BUSY (MFR_COMMON 0x%02X), skipped\n", group, v);
		c->skipped++;
		return 0;
	}
	return 1;
}

/*
 * A check on a chip. If it failed with a bus error and the chip turns out
 * to be busy, it is reported as BUSY and not counted against the library.
 */
static void chip_check(struct chip *c, const char *name, int ok, int r)
{
	uint8_t v;

	if (!ok && r < 0 && r != -EINVAL && r != -EBADMSG && r != -EMSGSIZE &&
	    read_common(c->addr, &v) == 0 && !(v & COMMON_NOT_BUSY)) {
		printf("  %-60s BUSY\n", name);
		c->busy_mid++;
		return;
	}
	check(name, ok);
}

/* The first error of two results, or 0. */
static int first_err(int a, int b)
{
	return a ? a : b;
}

static int cml_read(unsigned addr, uint8_t *v)
{
	return pmbus_read_byte(bus, addr, PMBUS_PEC, PMBUS_NO_PAGE,
			       C_STATUS_CML, v);
}

static void cml_bits(uint8_t b)
{
	if (b & 0x80)
		printf(" cmd");
	if (b & 0x40)
		printf(" data");
	if (b & 0x20)
		printf(" pec");
	if (b & 0x10)
		printf(" memory");
	if (b & 0x02)
		printf(" other_comm");
	if (b & 0x0d)
		printf(" reserved");
}

/*
 * Like i2c_check: STATUS_CML must be 0 before for the result to mean
 * anything (the bits are sticky). With as_check, a new bit is a FAIL;
 * without it (the -m measurement), only a report. Returns the new state.
 */
static int cml_eval(struct chip *c, int rb, uint8_t before, const char *what,
		    int as_check, uint8_t *bits)
{
	uint8_t after = 0;
	char s[32], name[80];
	int ra = cml_read(c->addr, &after);

	*bits = 0;
	if (rb || ra) {
		printf("    STATUS_CML around %s: not readable (%s)\n", what,
		       rstr(first_err(rb, ra), s, sizeof(s)));
		return CML_NOT_READ;
	}
	if (before) {
		printf("    STATUS_CML around %s: 0x%02X -> 0x%02X: INCONCLUSIVE (not 0 before)\n",
		       what, before, after);
		return CML_INCONCLUSIVE;
	}
	*bits = after;
	if (as_check) {
		snprintf(name, sizeof(name), "STATUS_CML stays 0 around %s", what);
		check(name, after == 0);
	}
	if (after) {
		printf("    STATUS_CML around %s: 0 -> 0x%02X, bits:", what, after);
		cml_bits(after);
		printf("\n");
		return CML_SET;
	}
	if (!as_check)
		printf("    STATUS_CML around %s: 0 -> 0: unchanged\n", what);
	return CML_OK;
}

/* One block read of MFR_EIN with STATUS_CML evaluated around it. */
static int block_cml(struct chip *c, unsigned flags, size_t max, uint8_t *buf,
		     size_t *len, const char *what, int as_check, int *state,
		     uint8_t *bits)
{
	uint8_t before = 0;
	int rb = cml_read(c->addr, &before);
	int r = pmbus_read_block(bus, c->addr, flags, PMBUS_NO_PAGE, C_MFR_EIN,
				 buf, max, len);
	int st = cml_eval(c, rb, before, what, as_check, bits);

	if (st > *state)
		*state = st;
	return r;
}

static int identity(struct chip *c)
{
	uint16_t a = 0, b = 0, cfg = 0;
	uint8_t x = 0, y = 0;
	int ra, rb, rx, ry;
	char s[32];

	printf("  identity\n");
	tap_on();
	ra = pmbus_read_word(bus, c->addr, 0, PMBUS_NO_PAGE, C_MFR_SPECIAL_ID, &a);
	rb = pmbus_read_word(bus, c->addr, PMBUS_PEC, PMBUS_NO_PAGE,
			     C_MFR_SPECIAL_ID, &b);
	tap_off();
	printf("    MFR_SPECIAL_ID: %s 0x%04X without PEC, %s 0x%04X with PEC\n",
	       rstr(ra, s, sizeof(s)), a, rb ? "error" : "ok", b);
	chip_check(c, "MFR_SPECIAL_ID without PEC", ra == 0, ra);
	chip_check(c, "MFR_SPECIAL_ID with PEC", rb == 0, rb);
	check("MFR_SPECIAL_ID: both reads agree", !ra && !rb && a == b);
	if (ra || rb || a != b || (a & 0xfff0) != 0x0220) {
		/* A PEC or byte order defect must not pass for "another chip". */
		printf("    raw frames (tap), for diagnosis:\n");
		tap_dump("      ");
	}
	if (ra || rb)
		return 0;
	c->id = a;
	if ((a & 0xfff0) != 0x0220) {
		printf("    MFR_SPECIAL_ID & 0xFFF0 is 0x%04X, not 0x0220: MISMATCH, not an LTC2975 (see the raw frames)\n",
		       a & 0xfff0);
		return 0;
	}

	rx = pmbus_read_byte(bus, c->addr, PMBUS_PEC, PMBUS_NO_PAGE,
			     C_MFR_COMMON, &x);
	chip_check(c, "MFR_COMMON with PEC", rx == 0, rx);
	printf("    MFR_COMMON 0x%02X (alertb %d, not busy %d, wp %d)\n", x,
	       x >> 7 & 1, x >> 6 & 1, x & 1);
	rx = pmbus_read_byte(bus, c->addr, 0, PMBUS_NO_PAGE, C_PMBUS_REVISION, &x);
	ry = pmbus_read_byte(bus, c->addr, PMBUS_PEC, PMBUS_NO_PAGE,
			     C_PMBUS_REVISION, &y);
	chip_check(c, "PMBUS_REVISION with and without PEC agree",
		   !rx && !ry && x == y, first_err(rx, ry));
	printf("    PMBUS_REVISION 0x%02X (datasheet: 0x11)\n", x);

	rx = pmbus_read_word(bus, c->addr, PMBUS_PEC, PMBUS_NO_PAGE,
			     C_MFR_CONFIG_ALL, &cfg);
	chip_check(c, "MFR_CONFIG_ALL with PEC", rx == 0, rx);
	if (!rx) {
		c->pec_en = (cfg & CONFIG_ALL_PEC_EN) != 0;
		printf("    MFR_CONFIG_ALL 0x%04X: pec_en %d%s\n", cfg, c->pec_en,
		       c->pec_en ? " (writes without PEC are ignored)" : "");
	}
	return 1;
}

static void telemetry(struct chip *c)
{
	static const struct {
		uint8_t cmd;
		const char *name;
		const char *unit;
		int stable;	/* configuration: both reads must agree */
	} cmds[] = {
		{ C_READ_VIN, "READ_VIN", "V", 0 },
		{ C_READ_IIN, "READ_IIN", "A", 0 },
		{ C_READ_PIN, "READ_PIN", "W", 0 },
		{ C_READ_TEMP2, "READ_TEMPERATURE_2", "C", 0 },
		{ C_MFR_VIN_PEAK, "MFR_VIN_PEAK", "V", 0 },
		{ C_MFR_VIN_MIN, "MFR_VIN_MIN", "V", 0 },
		{ C_MFR_IIN_PEAK, "MFR_IIN_PEAK", "A", 0 },
		{ C_VIN_ON, "VIN_ON", "V", 1 },
		{ C_VIN_OFF, "VIN_OFF", "V", 1 },
	};
	char name[80], s1[32], s2[32];
	uint16_t a, b;
	float fa = 0, fb = 0;
	size_t i;
	int ra, rb;

	printf("  telemetry without PAGE (L11)\n");
	for (i = 0; i < sizeof(cmds) / sizeof(cmds[0]); i++) {
		a = b = 0;
		ra = pmbus_read_word(bus, c->addr, 0, PMBUS_NO_PAGE, cmds[i].cmd, &a);
		rb = pmbus_read_word(bus, c->addr, PMBUS_PEC, PMBUS_NO_PAGE,
				     cmds[i].cmd, &b);
		pmbus_l11_decode(a, &fa);
		pmbus_l11_decode(b, &fb);
		printf("    %-20s 0x%02X: %s 0x%04X = %.4f %s; with PEC %s 0x%04X = %.4f %s\n",
		       cmds[i].name, cmds[i].cmd, rstr(ra, s1, sizeof(s1)), a,
		       (double)fa, cmds[i].unit, rstr(rb, s2, sizeof(s2)), b,
		       (double)fb, cmds[i].unit);
		snprintf(name, sizeof(name), "%s with and without PEC%s",
			 cmds[i].name, cmds[i].stable ? ", equal" : "");
		chip_check(c, name, !ra && !rb && (!cmds[i].stable || a == b),
			   first_err(ra, rb));
	}
}

static void print_block(const char *what, int r, const uint8_t *p, size_t n)
{
	char s[32];
	size_t i;

	printf("    %s: %s, len %u:", what, rstr(r, s, sizeof(s)),
	       r ? 0 : (unsigned)n);
	for (i = 0; !r && i < n; i++)
		printf(" %02X", p[i]);
	printf("\n");
}

static void block(struct chip *c)
{
	uint8_t a[255], b[255], bits;
	size_t la = 0, lb = 0;
	int ra, rb;

	printf("  block read of MFR_EIN (0x%02X), max %d (the exact size)\n",
	       C_MFR_EIN, MFR_EIN_LEN);
	ra = block_cml(c, 0, MFR_EIN_LEN, a, &la, "the block read without PEC",
		       1, &c->cml, &bits);
	rb = block_cml(c, PMBUS_PEC, MFR_EIN_LEN, b, &lb,
		       "the block read with PEC", 1, &c->cml, &bits);
	print_block("without PEC", ra, a, la);
	print_block("with PEC", rb, b, lb);
	chip_check(c, "block read without PEC, 12 bytes",
		   ra == 0 && la == MFR_EIN_LEN, ra);
	chip_check(c, "block read with PEC, 12 bytes",
		   rb == 0 && lb == MFR_EIN_LEN, rb);
}

struct holder {
	unsigned addr;
	int r;
	int held;
	pthread_mutex_t m;
	pthread_cond_t cv;
};

/* Waits for "busy" (never true on an idle chip) with the bus held. */
static void *hold_and_poll(void *arg)
{
	struct holder *h = arg;

	i2c_lock(bus);
	pthread_mutex_lock(&h->m);
	h->held = 1;
	pthread_cond_signal(&h->cv);
	pthread_mutex_unlock(&h->m);
	h->r = pmbus_poll_byte(bus, h->addr, 0, PMBUS_NO_PAGE, C_MFR_COMMON,
			       COMMON_NOT_BUSY, 0, 50);
	i2c_unlock(bus);
	return NULL;
}

static void test_poll(struct chip *c)
{
	struct timespec t0, t1;
	struct holder h;
	pthread_t th;
	uint8_t v;
	unsigned i, polls, other_at, last_poll;
	long ms;
	int r, ok;

	printf("  poll_byte on MFR_COMMON bit 6 (not busy)\n");
	now(&t0);
	r = pmbus_poll_byte(bus, c->addr, 0, PMBUS_NO_PAGE, C_MFR_COMMON,
			    COMMON_NOT_BUSY, COMMON_NOT_BUSY, 100);
	now(&t1);
	chip_check(c, "poll for not busy gives 0", r == 0, r);
	printf("    took %ld ms\n", ms_between(&t0, &t1));
	r = pmbus_poll_byte(bus, c->addr, PMBUS_PEC, PMBUS_NO_PAGE,
			    C_MFR_COMMON, COMMON_NOT_BUSY, COMMON_NOT_BUSY, 100);
	chip_check(c, "poll for not busy with PEC gives 0", r == 0, r);
	if (i2c_lock(bus) == 0) {
		r = pmbus_poll_byte(bus, c->addr, 0, PMBUS_NO_PAGE, C_MFR_COMMON,
				    COMMON_NOT_BUSY, COMMON_NOT_BUSY, 100);
		i2c_unlock(bus);
		chip_check(c, "poll with the bus already held gives 0", r == 0, r);
	}

	tap_on();
	r = pmbus_poll_byte(bus, c->addr, 0, PMBUS_NO_PAGE, C_MFR_COMMON,
			    COMMON_NOT_BUSY, 0, 0);
	tap_off();
	check("poll for busy, timeout 0: -EBUSY after exactly one read",
	      r == -EBUSY && tlog.count == 1 &&
	      read_frame_ok(&tlog.e[0], c->addr, 0, C_MFR_COMMON, 1));

	tap_on();
	now(&t0);
	r = pmbus_poll_byte(bus, c->addr, PMBUS_PEC, PMBUS_NO_PAGE,
			    C_MFR_COMMON, COMMON_NOT_BUSY, 0, 20);
	now(&t1);
	tap_off();
	ms = ms_between(&t0, &t1);
	ok = tlog.count > 1 && tlog.count <= LOG_MAX;
	for (i = 0; ok && i < tlog.count; i++)
		ok = read_frame_ok(&tlog.e[i], c->addr, PMBUS_PEC, C_MFR_COMMON, 1);
	printf("    poll for busy, 20 ms: %ld ms, %u reads\n", ms, tlog.count);
	check("poll for busy, 20 ms: -EBUSY (not -ETIMEDOUT)", r == -EBUSY);
	check("... after 20 ms and before 500 ms", ms >= 20 && ms < 500);
	check("... every read is a MFR_COMMON read with PEC", ok);

	/*
	 * Recursive mutex: a thread holds the bus and polls; this thread's
	 * read must wait until it lets go.
	 */
	memset(&h, 0, sizeof(h));
	h.addr = c->addr;
	pthread_mutex_init(&h.m, NULL);
	pthread_cond_init(&h.cv, NULL);
	tap_on();
	if (pthread_create(&th, NULL, hold_and_poll, &h)) {
		tap_off();
		printf("    cannot start a thread: held-bus test not done\n");
		return;
	}
	/* The holder has the bus before this thread asks for it. */
	pthread_mutex_lock(&h.m);
	while (!h.held)
		pthread_cond_wait(&h.cv, &h.m);
	pthread_mutex_unlock(&h.m);
	r = read_common(c->addr, &v);
	pthread_join(th, NULL);
	tap_off();
	pthread_cond_destroy(&h.cv);
	pthread_mutex_destroy(&h.m);
	polls = 0;
	other_at = last_poll = 0;
	for (i = 0; i < tlog.count && i < LOG_MAX; i++) {
		if (pthread_equal(tlog.e[i].thread, th)) {
			polls++;
			last_poll = i;
		} else {
			other_at = i;
		}
	}
	printf("    held bus: poll %u reads, the other read at entry %u of %u\n",
	       polls, other_at, tlog.count);
	check("poll with the bus held by its caller gives -EBUSY", h.r == -EBUSY);
	check("another thread's read waits until the holder unlocks",
	      r == 0 && polls > 1 && other_at > last_poll &&
	      tlog.count == polls + 1);
}

/* Every read function: the frame on the bus, with and without PEC. */
static void frames(struct chip *c)
{
	static const unsigned fl[2] = { 0, PMBUS_PEC };
	uint8_t v, buf[255], bits;
	uint16_t w;
	size_t len;
	unsigned k;
	int r;

	printf("  read frames on the bus (tap)\n");
	for (k = 0; k < 2; k++) {
		const char *p = fl[k] ? "with PEC" : "without PEC";
		char name[80];

		tap_on();
		r = pmbus_read_byte(bus, c->addr, fl[k], PMBUS_NO_PAGE,
				    C_MFR_COMMON, &v);
		tap_off();
		snprintf(name, sizeof(name), "read_byte %s: one frame, exact", p);
		chip_check(c, name, r == 0 && tlog.count == 1 &&
			   read_frame_ok(&tlog.e[0], c->addr, fl[k],
					 C_MFR_COMMON, 1) &&
			   v == tlog.e[0].rx[0], r);

		tap_on();
		r = pmbus_read_word(bus, c->addr, fl[k], PMBUS_NO_PAGE,
				    C_MFR_SPECIAL_ID, &w);
		tap_off();
		snprintf(name, sizeof(name), "read_word %s: one frame, LSB first", p);
		chip_check(c, name, r == 0 && tlog.count == 1 &&
			   read_frame_ok(&tlog.e[0], c->addr, fl[k],
					 C_MFR_SPECIAL_ID, 2) &&
			   w == (tlog.e[0].rx[0] | tlog.e[0].rx[1] << 8), r);

		/* The CML reads around it stay outside the tap. */
		snprintf(name, sizeof(name), "the frame check %s", p);
		{
			uint8_t before = 0;
			int rb = cml_read(c->addr, &before), st;

			tap_on();
			r = pmbus_read_block(bus, c->addr, fl[k], PMBUS_NO_PAGE,
					     C_MFR_EIN, buf, MFR_EIN_LEN, &len);
			tap_off();
			st = cml_eval(c, rb, before, name, 1, &bits);
			if (st > c->cml)
				c->cml = st;
		}
		snprintf(name, sizeof(name), "read_block %s: 1 + 12%s bytes", p,
			 fl[k] ? " + PEC" : "");
		chip_check(c, name, r == 0 && tlog.count == 1 &&
			   read_frame_ok(&tlog.e[0], c->addr, fl[k], C_MFR_EIN,
					 1 + MFR_EIN_LEN) &&
			   tlog.e[0].rx[0] == MFR_EIN_LEN && len == MFR_EIN_LEN &&
			   memcmp(buf, tlog.e[0].rx + 1, MFR_EIN_LEN) == 0, r);
	}
}

/* -m: the one measurement that decides the block read strategy. */
static void overread(struct chip *c)
{
	uint8_t buf[255];
	size_t len = 0;
	int r;

	printf("  block read with max 32 > count 12, with PEC (-m)\n");
	r = block_cml(c, PMBUS_PEC, 32, buf, &len, "the read with max 32", 0,
		      &c->cml_over, &c->cml_over_bits);
	print_block("max 32", r, buf, len);
	chip_check(c, "max 32 > count: 12 bytes, PEC found after them",
		   r == 0 && len == MFR_EIN_LEN, r);
}

/* --- arguments, without a bus ---------------------------------------------- */

/*
 * Every call with invalid arguments goes here: a zeroed, aligned buffer,
 * larger than any handle, that is not an open bus. Sound validation never
 * touches it. If a check were missing, i2c would take its zeroed mutex and
 * call ioctl() on descriptor 0, which main() points at /dev/null first:
 * the call returns -ENOTTY (a FAIL), or the program hangs (alarm() ends it)
 * or crashes; never a transfer to a chip.
 */
static union {
	long double ld;
	void *p;
	long long ll;
	unsigned char b[65536];
} fake;

#define FAKE_BUS ((struct i2c *)(void *)&fake)

static void on_alarm(int sig)
{
	static const char msg[] =
		"\nRESULT: FAIL (timeout in the argument checks: a call reached the fake handle)\n";
	ssize_t w;

	(void)sig;
	w = write(1, msg, sizeof(msg) - 1);
	(void)w;
	_exit(1);
}

static void arguments(void)
{
	static const unsigned bad_addr[] = { 0x00, 0x07, 0x78, 0x7f, 0x80,
					     0x100, 0x15c };
	static const unsigned bad_flags[] = { 0x2, 0x80, 0x80000000u };
	static const int bad_page[] = { -2, 0x100, -1000, 0x7fffffff };
	struct i2c *const b = FAKE_BUS;
	const unsigned a = 0x5c;
	uint8_t v = SENT, buf[8];
	uint16_t w = 0xa5a5;
	size_t len = 99, i;
	unsigned k;
	int all;

	printf("\nArgument checks (handle that is not a bus)\n");
	memset(buf, SENT, sizeof(buf));
	alarm(ARG_TIMEOUT_S);

	all = 1;
	for (k = 0; k < sizeof(bad_addr) / sizeof(bad_addr[0]); k++) {
		unsigned x = bad_addr[k];

		all &= pmbus_read_byte(b, x, 0, PMBUS_NO_PAGE, 0, &v) == -EINVAL;
		all &= pmbus_read_word(b, x, 0, PMBUS_NO_PAGE, 0, &w) == -EINVAL;
		all &= pmbus_read_block(b, x, 0, PMBUS_NO_PAGE, 0, buf, 8,
					&len) == -EINVAL;
		all &= pmbus_poll_byte(b, x, 0, PMBUS_NO_PAGE, 0, 1, 1, 10) ==
		       -EINVAL;
		all &= pmbus_write_byte(b, x, 0, PMBUS_NO_PAGE, 0, 0) == -EINVAL;
		all &= pmbus_write_word(b, x, 0, PMBUS_NO_PAGE, 0, 0) == -EINVAL;
		all &= pmbus_send_byte(b, x, 0, PMBUS_NO_PAGE, 0) == -EINVAL;
	}
	check("reserved or invalid addresses give -EINVAL", all);

	all = 1;
	for (k = 0; k < sizeof(bad_flags) / sizeof(bad_flags[0]); k++) {
		unsigned f = bad_flags[k];

		all &= pmbus_read_byte(b, a, f, PMBUS_NO_PAGE, 0, &v) == -EINVAL;
		all &= pmbus_read_word(b, a, f, PMBUS_NO_PAGE, 0, &w) == -EINVAL;
		all &= pmbus_read_block(b, a, f, PMBUS_NO_PAGE, 0, buf, 8,
					&len) == -EINVAL;
		all &= pmbus_poll_byte(b, a, f, PMBUS_NO_PAGE, 0, 1, 1, 10) ==
		       -EINVAL;
		all &= pmbus_write_byte(b, a, f, PMBUS_NO_PAGE, 0, 0) == -EINVAL;
		all &= pmbus_write_word(b, a, f, PMBUS_NO_PAGE, 0, 0) == -EINVAL;
		all &= pmbus_send_byte(b, a, f, PMBUS_NO_PAGE, 0) == -EINVAL;
	}
	check("unknown flags give -EINVAL", all);

	all = 1;
	for (k = 0; k < sizeof(bad_page) / sizeof(bad_page[0]); k++) {
		int p = bad_page[k];

		all &= pmbus_read_byte(b, a, 0, p, 0, &v) == -EINVAL;
		all &= pmbus_read_word(b, a, 0, p, 0, &w) == -EINVAL;
		all &= pmbus_read_block(b, a, 0, p, 0, buf, 8, &len) == -EINVAL;
		all &= pmbus_poll_byte(b, a, 0, p, 0, 1, 1, 10) == -EINVAL;
		all &= pmbus_write_byte(b, a, 0, p, 0, 0) == -EINVAL;
		all &= pmbus_write_word(b, a, 0, p, 0, 0) == -EINVAL;
		all &= pmbus_send_byte(b, a, 0, p, 0) == -EINVAL;
	}
	check("pages out of range give -EINVAL", all);

	all = pmbus_read_byte(b, a, 0, 0xff, 0, &v) == -EINVAL &&
	      pmbus_read_word(b, a, 0, 0xff, 0, &w) == -EINVAL &&
	      pmbus_read_block(b, a, 0, 0xff, 0, buf, 8, &len) == -EINVAL &&
	      pmbus_poll_byte(b, a, 0, 0xff, 0, 1, 1, 10) == -EINVAL;
	check("reads with page 0xFF give -EINVAL", all);

	all = pmbus_read_byte(b, a, 0, PMBUS_NO_PAGE, 0, NULL) == -EINVAL &&
	      pmbus_read_word(b, a, 0, PMBUS_NO_PAGE, 0, NULL) == -EINVAL &&
	      pmbus_read_block(b, a, 0, PMBUS_NO_PAGE, 0, NULL, 8, &len) ==
	      -EINVAL &&
	      pmbus_read_block(b, a, 0, PMBUS_NO_PAGE, 0, buf, 8, NULL) ==
	      -EINVAL &&
	      pmbus_read_block(b, a, 0, 1, 0, NULL, 8, &len) == -EINVAL;
	check("NULL outputs give -EINVAL", all);
	all = pmbus_read_block(b, a, 0, PMBUS_NO_PAGE, 0, buf, 0, &len) ==
	      -EINVAL &&
	      pmbus_read_block(b, a, 0, PMBUS_NO_PAGE, 0, buf, 256, &len) ==
	      -EINVAL &&
	      pmbus_read_block(b, a, 0, 2, 0, buf, 256, &len) == -EINVAL;
	check("block max 0 or 256 gives -EINVAL", all);
	all = pmbus_poll_byte(b, a, 0, PMBUS_NO_PAGE, 0, 0x40, 0x41, 10) ==
	      -EINVAL &&
	      pmbus_poll_byte(b, a, 0, 3, 0, 0x00, 0x80, 10) == -EINVAL;
	check("poll_byte with value outside mask gives -EINVAL", all);

	alarm(0);
	all = v == SENT && w == 0xa5a5 && len == 99;
	for (i = 0; i < sizeof(buf); i++)
		all = all && buf[i] == SENT;
	check("... every output unchanged", all);
}

/* --- NACK address ------------------------------------------------------------ */

static int nack_measured;	/* errno of a NACK at opt.nack, or 0 */
static int nack_absent;		/* opt.nack verified absent */

static int is_nack(int r)
{
	return r == -EREMOTEIO || r == -EIO || r == -ENXIO;
}

static void measure_nack(void)
{
	uint8_t v;
	char s[32];
	int r;

	printf("\nNACK address 0x%02X\n", opt.nack);
	r = i2c_recv_byte(bus, opt.nack, &v);
	if (r == 0) {
		printf("  0x%02X answers: choose an absent address with -n. NACK and write frame tests skipped\n",
		       opt.nack);
		return;
	}
	if (!is_nack(r)) {
		printf("  i2c_recv_byte gives %s: UNEXPECTED, not a NACK code. NACK and write frame tests skipped\n",
		       rstr(r, s, sizeof(s)));
		return;
	}
	nack_measured = r;
	nack_absent = 1;
	printf("  i2c_recv_byte gives %s: that is the NACK errno of this adapter\n",
	       rstr(r, s, sizeof(s)));
}

static void nack_tests(void)
{
	static const unsigned fl[2] = { 0, PMBUS_PEC };
	uint8_t v, buf[16];
	uint16_t w;
	size_t len, i;
	unsigned k, a = opt.nack;
	int r, same, e = nack_measured;
	char name[80];

	if (!nack_absent)
		return;
	printf("  reads at the absent address\n");
	for (k = 0; k < 2; k++) {
		const char *p = fl[k] ? "with PEC" : "without PEC";

		v = SENT;
		tap_on();
		r = pmbus_read_byte(bus, a, fl[k], PMBUS_NO_PAGE, C_MFR_COMMON, &v);
		tap_off();
		snprintf(name, sizeof(name), "read_byte %s: i2c errno, unchanged", p);
		check(name, r == e && v == SENT && tlog.count == 1 &&
		      tlog.e[0].result == e);

		w = 0xa5a5;
		r = pmbus_read_word(bus, a, fl[k], PMBUS_NO_PAGE, C_MFR_SPECIAL_ID,
				    &w);
		snprintf(name, sizeof(name), "read_word %s: i2c errno, unchanged", p);
		check(name, r == e && w == 0xa5a5);

		memset(buf, SENT, sizeof(buf));
		len = 99;
		r = pmbus_read_block(bus, a, fl[k], PMBUS_NO_PAGE, C_MFR_EIN, buf,
				     MFR_EIN_LEN, &len);
		same = len == 99;
		for (i = 0; i < sizeof(buf); i++)
			same = same && buf[i] == SENT;
		snprintf(name, sizeof(name), "read_block %s: i2c errno, unchanged", p);
		check(name, r == e && same);

		tap_on();
		r = pmbus_poll_byte(bus, a, fl[k], PMBUS_NO_PAGE, C_MFR_COMMON,
				    COMMON_NOT_BUSY, COMMON_NOT_BUSY, 1000);
		tap_off();
		snprintf(name, sizeof(name), "poll_byte %s: i2c errno at once", p);
		check(name, r == e && tlog.count == 1);
	}
}

/*
 * Write frames, read from the tap: the tap gets tx even when the address
 * is NACKed, so the exact bytes are checked without writing to any chip.
 * The vectors are written by hand for 0x30 (W byte 0x60).
 */
struct wvec {
	uint8_t f[3];
	size_t n;
	uint8_t pec30;
};

static const struct wvec v_wbyte = { { 0x21, 0x5a }, 2, 0xff };
static const struct wvec v_wword = { { 0x21, 0x34, 0x12 }, 3, 0xae };
static const struct wvec v_send = { { 0x03 }, 1, 0xfc };
static const struct wvec v_page[3] = {
	{ { 0x00, 0x00 }, 2, 0xc5 },
	{ { 0x00, 0x02 }, 2, 0xcb },
	{ { 0x00, 0xff }, 2, 0x36 },
};
static const int vec_pages[3] = { 0, 2, 0xff };

/* The frame of v at addr, with PEC if asked; returns its length. */
static size_t frame_of(const struct wvec *v, unsigned addr, unsigned flags,
		       uint8_t *out)
{
	memcpy(out, v->f, v->n);
	if (!(flags & PMBUS_PEC))
		return v->n;
	/* Another -n address: the bitwise reference, not pmbus_crc8. */
	out[v->n] = (uint8_t)(addr == NACK_DEFAULT ? v->pec30 :
			       pec_w(addr, v->f, v->n));
	return v->n + 1;
}

static void write_frames(void)
{
	static const unsigned fl[2] = { 0, PMBUS_PEC };
	static const char *const fn_names[3] = {
		"write_byte 21 <- 5A", "write_word 21 <- 0x1234", "send_byte 03"
	};
	const struct wvec *ops[3];
	uint8_t want[4], v, buf[16];
	uint16_t w;
	size_t n, len, i;
	unsigned a = opt.nack, k, f, j;
	int r, e = nack_measured, ok, same;
	char name[96];

	if (!nack_absent)
		return;
	ops[0] = &v_wbyte;
	ops[1] = &v_wword;
	ops[2] = &v_send;
	printf("  write frames at the absent address (tap; nobody ACKs them)\n");
	for (k = 0; k < 3; k++)
		for (f = 0; f < 2; f++) {
			for (j = 0; j < 4; j++) {
				int page = j == 0 ? PMBUS_NO_PAGE : vec_pages[j - 1];

				tap_on();
				if (k == 0)
					r = pmbus_write_byte(bus, a, fl[f], page, 0x21,
							     0x5a);
				else if (k == 1)
					r = pmbus_write_word(bus, a, fl[f], page, 0x21,
							     0x1234);
				else
					r = pmbus_send_byte(bus, a, fl[f], page, 0x03);
				tap_off();
				/* With a page, PAGE is NACKed: the operation never goes. */
				n = frame_of(j == 0 ? ops[k] : &v_page[j - 1], a, fl[f],
					     want);
				ok = r == e && tlog.count == 1 &&
				     tlog.e[0].result == e &&
				     tx_is(&tlog.e[0], a, want, n);
				if (j == 0)
					snprintf(name, sizeof(name), "%s%s: exact bytes",
						 fn_names[k], fl[f] ? " +PEC" : "");
				else
					snprintf(name, sizeof(name),
						 "%s%s page 0x%02X: PAGE only",
						 fn_names[k], fl[f] ? " +PEC" : "",
						 (unsigned)vec_pages[j - 1]);
				check(name, ok);
				if (!ok)
					tap_dump("      ");
			}
		}

	/* A paged read whose PAGE write is NACKed: no read after it. */
	for (f = 0; f < 2; f++) {
		n = frame_of(&v_page[0], a, fl[f], want);
		v = SENT;
		w = 0xa5a5;
		len = 99;
		memset(buf, SENT, sizeof(buf));
		tap_on();
		ok = pmbus_read_byte(bus, a, fl[f], 0, C_MFR_COMMON, &v) == e;
		ok &= pmbus_read_word(bus, a, fl[f], 0, C_MFR_SPECIAL_ID, &w) == e;
		ok &= pmbus_read_block(bus, a, fl[f], 0, C_MFR_EIN, buf,
				       MFR_EIN_LEN, &len) == e;
		ok &= pmbus_poll_byte(bus, a, fl[f], 0, C_MFR_COMMON,
				      COMMON_NOT_BUSY, COMMON_NOT_BUSY, 1000) == e;
		tap_off();
		ok &= tlog.count == 4;
		for (i = 0; i < 4 && i < tlog.count; i++)
			ok &= tx_is(&tlog.e[i], a, want, n);
		same = v == SENT && w == 0xa5a5 && len == 99;
		for (i = 0; i < sizeof(buf); i++)
			same = same && buf[i] == SENT;
		snprintf(name, sizeof(name),
			 "paged reads%s, PAGE NACKed: its errno, no read",
			 fl[f] ? " +PEC" : "");
		check(name, ok);
		check("... outputs unchanged", same);
	}
}

/* --- paged reads (-p) ----------------------------------------------------- */

static int read_page(unsigned addr, uint8_t *page)
{
	return pmbus_read_byte(bus, addr, PMBUS_PEC, PMBUS_NO_PAGE, C_PAGE, page);
}

static void restore_page(struct chip *c)
{
	uint8_t now_page = 0;
	char s[32];
	int r, rr;

	if (!c->page_saved)
		return;
	r = pmbus_write_byte(bus, c->addr, PMBUS_PEC, PMBUS_NO_PAGE, C_PAGE,
			     c->page);
	rr = read_page(c->addr, &now_page);
	printf("  PAGE restored to 0x%02X: write %s, read back 0x%02X\n",
	       c->page, rstr(r, s, sizeof(s)), now_page);
	check("PAGE restored", r == 0 && rr == 0 && now_page == c->page);
	if (r == 0 && rr == 0 && now_page == c->page)
		c->page_saved = 0;
}

struct worker {
	pthread_t th;
	unsigned addr;
	int page;
	int pec_only;
	uint16_t want;
	unsigned rounds;
	unsigned errors, mismatches;
};

static void *worker_fn(void *arg)
{
	struct worker *wk = arg;
	uint16_t v;
	unsigned k;

	for (k = 0; k < wk->rounds && !stop; k++) {
		if (pmbus_read_word(bus, wk->addr,
				    wk->pec_only || k % 2 ? PMBUS_PEC : 0,
				    wk->page, C_VOUT_COMMAND, &v))
			wk->errors++;
		else if (v != wk->want)
			wk->mismatches++;
	}
	return NULL;
}

static void threads(struct chip *c, const uint16_t *sig)
{
	struct worker wk[THREADS];
	sigset_t all, old;
	unsigned i, j, errors = 0, mismatches = 0, reads = 0, bad = 0;
	unsigned switches = 0;
	int started = 0, distinct = 1;

	for (i = 0; i < PAGES; i++)
		for (j = i + 1; j < PAGES; j++)
			if (sig[i] == sig[j])
				distinct = 0;
	printf("  %d threads, one page each, %u reads of VOUT_COMMAND each%s\n",
	       THREADS, opt.rounds,
	       c->pec_en ? ", all with PEC (pec_en is 1)" : "");
	if (!distinct)
		printf("    VOUT_COMMAND is not different on every page: a read of the wrong page could go unseen; the tap check still holds\n");

	/* Signals go to the main thread only. */
	sigfillset(&all);
	pthread_sigmask(SIG_BLOCK, &all, &old);
	tap_on();
	for (i = 0; i < THREADS; i++) {
		memset(&wk[i], 0, sizeof(wk[i]));
		wk[i].addr = c->addr;
		wk[i].page = (int)(i % PAGES);
		wk[i].pec_only = c->pec_en == 1;
		wk[i].want = sig[i % PAGES];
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
		mismatches += wk[i].mismatches;
	}
	/* Each read must follow, in the same hold, its own PAGE write. */
	for (i = 0; i < tlog.count && i < LOG_MAX; i++) {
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
		if (i == 0 || page < 0 ||
		    !pthread_equal(tlog.e[i - 1].thread, e->thread) ||
		    !page_frame_ok(&tlog.e[i - 1], c->addr,
				   e->rx_len == 3 ? PMBUS_PEC : 0, page) ||
		    !read_frame_ok(e, c->addr, e->rx_len == 3 ? PMBUS_PEC : 0,
				   C_VOUT_COMMAND, 2))
			bad++;
	}
	printf("    %d threads started, %u reads in the log, %u thread switches\n",
	       started, reads, switches);
	check("threads: all started", started == THREADS);
	chip_check(c, "threads: no error", errors == 0, errors ? -EIO : 0);
	check("threads: every value is the one of its own page", mismatches == 0);
	check("threads: tap saw every transaction",
	      tlog.count == (unsigned)started * opt.rounds * 2 && !stop);
	check("threads: each read right after its own PAGE write", bad == 0 &&
	      reads == (unsigned)started * opt.rounds);
}

static void paged(struct chip *c)
{
	static const struct {
		uint8_t cmd;
		const char *name;
		int l16;
		const char *unit;
	} cmds[] = {
		{ C_READ_VOUT, "READ_VOUT", 1, "V" },
		{ C_READ_IOUT, "READ_IOUT", 0, "A" },
		{ C_READ_TEMP1, "READ_TEMPERATURE_1", 0, "C" },
		{ C_READ_POUT, "READ_POUT", 0, "W" },
		{ C_VOUT_COMMAND, "VOUT_COMMAND", 1, "V" },
		{ C_VOUT_OV_FAULT, "VOUT_OV_FAULT_LIMIT", 1, "V" },
		{ C_STATUS_WORD, "STATUS_WORD", -1, "" },
	};
	uint16_t sig[PAGES], a, b;
	uint8_t mode, pg;
	float fa = 0, fb = 0;
	char s[32], name[80];
	size_t i;
	int p, r, ra, rb, ok, no_pec;

	printf("  paged reads (-p): writes PAGE, restores it at the end\n");
	c->paged = "error";
	if (!ready(c, "paged reads"))
		return;
	r = read_page(c->addr, &c->page);
	chip_check(c, "PAGE read before starting", r == 0, r);
	if (r)
		return;
	c->page_saved = 1;
	c->page_touched = 1;
	printf("    PAGE is 0x%02X at the start\n", c->page);
	/* With pec_en the chip ignores, silently, a PAGE write without PEC. */
	no_pec = c->pec_en == 0;
	if (!no_pec)
		printf("    pec_en is %s: every PAGE write without PEC is SKIPPED\n",
		       c->pec_en < 0 ? "unknown" : "1");
	memset(sig, 0, sizeof(sig));

	for (p = 0; p < PAGES && !stop; p++) {
		printf("    page %d\n", p);
		ok = 1;
		r = 0;
		for (i = no_pec ? 0 : 1; i < 2; i++) {
			unsigned fl = i ? PMBUS_PEC : 0;
			int rw;

			tap_on();
			rw = pmbus_write_byte(bus, c->addr, fl, PMBUS_NO_PAGE,
					      C_PAGE, (uint8_t)p);
			tap_off();
			ok = ok && rw == 0 && tlog.count == 1 &&
			     page_frame_ok(&tlog.e[0], c->addr, fl, p);
			ra = read_page(c->addr, &pg);
			ok = ok && ra == 0 && pg == p;
			r = first_err(r, first_err(rw, ra));
		}
		snprintf(name, sizeof(name),
			 "page %d: write_byte PAGE, exact frame, read back", p);
		chip_check(c, name, ok, r);

		/* Leave PAGE elsewhere: the paged call must set it itself. */
		pmbus_write_byte(bus, c->addr, PMBUS_PEC, PMBUS_NO_PAGE, C_PAGE,
				 (uint8_t)((p + 1) % PAGES));
		tap_on();
		r = pmbus_read_byte(bus, c->addr, PMBUS_PEC, p, C_VOUT_MODE, &mode);
		tap_off();
		snprintf(name, sizeof(name), "page %d: VOUT_MODE is 0x13 (L16, -13)", p);
		chip_check(c, name, r == 0 && mode == VOUT_MODE_LTC2975, r);
		snprintf(name, sizeof(name),
			 "page %d: tap: PAGE write, then the read", p);
		chip_check(c, name, tlog.count == 2 &&
			   page_frame_ok(&tlog.e[0], c->addr, PMBUS_PEC, p) &&
			   read_frame_ok(&tlog.e[1], c->addr, PMBUS_PEC,
					 C_VOUT_MODE, 1), r);
		ra = read_page(c->addr, &pg);
		snprintf(name, sizeof(name), "page %d: PAGE is %d after the call", p, p);
		chip_check(c, name, ra == 0 && pg == p, ra);

		for (i = 0; i < sizeof(cmds) / sizeof(cmds[0]); i++) {
			a = b = 0;
			ra = 0;
			ok = 1;
			if (no_pec) {
				tap_on();
				ra = pmbus_read_word(bus, c->addr, 0, p, cmds[i].cmd,
						     &a);
				tap_off();
				ok = tlog.count == 2 &&
				     page_frame_ok(&tlog.e[0], c->addr, 0, p) &&
				     read_frame_ok(&tlog.e[1], c->addr, 0,
						   cmds[i].cmd, 2);
			}
			rb = pmbus_read_word(bus, c->addr, PMBUS_PEC, p, cmds[i].cmd,
					     &b);
			if (!no_pec)
				a = b;
			if (cmds[i].l16 > 0) {
				pmbus_l16_decode(a, L16_EXP, &fa);
				pmbus_l16_decode(b, L16_EXP, &fb);
			} else {
				pmbus_l11_decode(a, &fa);
				pmbus_l11_decode(b, &fb);
			}
			if (cmds[i].l16 < 0)
				printf("      %-20s %s 0x%04X; with PEC 0x%04X\n",
				       cmds[i].name, rstr(ra, s, sizeof(s)), a, b);
			else
				printf("      %-20s %s 0x%04X = %.4f %s; with PEC 0x%04X = %.4f %s\n",
				       cmds[i].name, rstr(ra, s, sizeof(s)), a,
				       (double)fa, cmds[i].unit, b, (double)fb,
				       cmds[i].unit);
			snprintf(name, sizeof(name), "page %d: %s%s", p,
				 cmds[i].name, no_pec ? ", with and without PEC" :
				 ", with PEC");
			chip_check(c, name, ra == 0 && rb == 0 && ok &&
				   (cmds[i].cmd != C_VOUT_COMMAND &&
				    cmds[i].cmd != C_VOUT_OV_FAULT ? 1 : a == b),
				   first_err(ra, rb));
			if (cmds[i].cmd == C_VOUT_COMMAND)
				sig[p] = b;
		}
	}

	if (!stop && ready(c, "threads"))
		threads(c, sig);
	c->paged = stop ? "interrupted" : "tested";
}

/* --- per chip ------------------------------------------------------------- */

static void run_chip(struct chip *c)
{
	uint8_t v;
	char s[32];
	int r, f0 = failures;

	printf("\nLTC2975 at 0x%02X%s\n", c->addr,
	       c->optional ? " (alternative address)" : "");
	c->paged = "skipped";
	c->pec_en = -1;
	r = read_common(c->addr, &v);
	if (r) {
		printf("  MFR_COMMON: %s: absent\n", rstr(r, s, sizeof(s)));
		c->state = "absent";
		c->nack = r;
		goto out;
	}
	printf("  MFR_COMMON 0x%02X\n", v);
	if (!ready(c, "identity")) {
		c->state = "busy";
		goto out;
	}
	if (!identity(c)) {
		c->state = "not_ltc2975";
		goto out;
	}
	c->state = "ok";
	if (ready(c, "telemetry"))
		telemetry(c);
	if (ready(c, "block read"))
		block(c);
	if (ready(c, "poll"))
		test_poll(c);
	if (ready(c, "frames"))
		frames(c);
	if (opt.malformed && ready(c, "block read with max above the count"))
		overread(c);
	if (opt.paged) {
		paged(c);
		restore_page(c);
	}
	if (stop)
		c->state = "interrupted";
out:
	c->failed = failures - f0;
}

static void summary(const struct chip *c)
{
	char s[32];

	printf("SUMMARY addr=0x%02X state=%s", c->addr, c->state);
	if (c->id)
		printf(" special_id=0x%04X", c->id);
	else
		printf(" special_id=NOT_READ");
	if (!strcmp(c->state, "absent"))
		printf(" errno=%s", sstr(c->nack, s, sizeof(s)));
	if (c->pec_en < 0)
		printf(" pec_en=NOT_READ");
	else
		printf(" pec_en=%d", c->pec_en);
	printf(" cml_exact=%s", cml_names[c->cml]);
	if (opt.malformed) {
		printf(" cml_overread=%s", cml_names[c->cml_over]);
		if (c->cml_over == CML_SET)
			printf("(0x%02X)", c->cml_over_bits);
	}
	printf(" busy_skips=%d busy_checks=%d paged=%s page_restored=%s failed=%d\n",
	       c->skipped, c->busy_mid, c->paged ? c->paged : "skipped",
	       !c->page_touched ? "n/a" : c->page_saved ? "NO" : "yes",
	       c->failed);
}

/* --- main ----------------------------------------------------------------- */

static void on_signal(int sig)
{
	(void)sig;
	stop = 1;
}

static void usage(const char *argv0)
{
	printf("usage: %s [-b bus] [-a addr]... [-n addr] [-t rounds] [-p] [-m]\n"
	       "  -b bus    /dev/i2c-<bus>. Default 0\n"
	       "  -a addr   LTC2975 address, hex; repeat for several (up to %d).\n"
	       "            Default 5c 5f 62, and 5e as an alternative for 62\n"
	       "  -n addr   an absent address for the NACK and write frame tests, hex.\n"
	       "            Default %02x\n"
	       "  -t n      reads per thread in the paged thread test. Default %d\n"
	       "  -p        paged reads: WRITES the PAGE register, restored at the end\n"
	       "  -m        one block read with max above the count: may set STATUS_CML\n",
	       argv0, CHIPS_MAX, NACK_DEFAULT, ROUNDS_DEFAULT);
}

static int bad_addr(unsigned long v)
{
	return v < 0x08 || v > 0x77 || v == LTC_GLOBAL || v == ARA;
}

static int parse(int argc, char **argv)
{
	unsigned long v;
	char *end;
	int c;

	opt.nack = NACK_DEFAULT;
	opt.rounds = ROUNDS_DEFAULT;
	while ((c = getopt(argc, argv, "b:a:n:t:pmh")) != -1) {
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
		case 'n':
			v = strtoul(optarg, &end, 16);
			if (*end || end == optarg || bad_addr(v))
				return -1;
			opt.nack = (unsigned)v;
			break;
		case 't':
			v = strtoul(optarg, &end, 10);
			if (*end || end == optarg || v < 1 || v > 400)
				return -1;
			opt.rounds = (unsigned)v;
			break;
		case 'p':
			opt.paged = 1;
			break;
		case 'm':
			opt.malformed = 1;
			break;
		default:
			return -1;
		}
	}
	if (optind != argc)
		return -1;
	if (!opt.n_addrs) {
		opt.addrs[0] = 0x5c;
		opt.addrs[1] = 0x5f;
		opt.addrs[2] = 0x62;
		opt.addrs[3] = 0x5e;
		opt.optional[3] = 1;
		opt.n_addrs = 4;
	}
	for (c = 0; c < (int)opt.n_addrs; c++)
		if (opt.addrs[c] == opt.nack)
			return -1;
	return 0;
}

/* Descriptor 0 on /dev/null: see fake_bus. */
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
	printf("pmbus_check %s (i2c %s)\n", pmbus_version(), i2c_version());
	if (parse(argc, argv)) {
		usage(argv[0]);
		printf("\nRESULT: FAIL (bad options)\n");
		return 1;
	}
	printf("options: bus %u, addresses", opt.bus);
	for (i = 0; i < opt.n_addrs; i++)
		printf(" 0x%02X%s", opt.addrs[i], opt.optional[i] ? "?" : "");
	printf(", NACK 0x%02X, rounds %u%s%s\n", opt.nack, opt.rounds,
	       opt.paged ? ", -p (writes PAGE)" : ", no register writes",
	       opt.malformed ? ", -m" : "");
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
	pure_tests();
	if (null_ok) {
		arguments();
	} else {
		printf("\nArgument checks: cannot put /dev/null on descriptor 0, NOT RUN\n");
		failures++;
	}
	printf("SUMMARY vectors_and_arguments failed=%d\n", failures - f0);

	snprintf(path, sizeof(path), "/dev/i2c-%u", opt.bus);
	printf("\nBus %s\n", path);
	r = i2c_open(path, &bus);
	if (r) {
		printf("  i2c_open: %s%s\n", rstr(r, s, sizeof(s)),
		       r == -EACCES ? " (run it as root)" : "");
		printf("\nRESULT: FAIL (vectors and argument checks %s; bus NOT TESTED: cannot open %s)\n",
		       failures ? "FAILED" : "passed", path);
		return 1;
	}
	i2c_set_cutoff(bus, CUTOFF);

	measure_nack();
	nack_tests();
	write_frames();

	for (i = 0; i < opt.n_addrs && !stop; i++) {
		chips[i].addr = opt.addrs[i];
		chips[i].optional = opt.optional[i];
		run_chip(&chips[i]);
		if (!strcmp(chips[i].state, "ok") ||
		    !strcmp(chips[i].state, "interrupted"))
			tested++;
	}
	/* Also after a signal between chips or inside one. */
	for (i = 0; i < opt.n_addrs; i++)
		if (chips[i].page_saved)
			restore_page(&chips[i]);

	r = i2c_close(bus);
	check("i2c_close", r == 0);

	printf("\n");
	for (i = 0; i < opt.n_addrs; i++)
		if (chips[i].state)
			summary(&chips[i]);
	printf("SUMMARY bus=%u nack_errno=%s write_frames=%s\n", opt.bus,
	       nack_measured ? sstr(nack_measured, s, sizeof(s)) : "NOT_MEASURED",
	       nack_absent ? "tested" : "NOT_TESTED");

	for (i = 0; i < opt.n_addrs; i++)
		if (chips[i].page_saved)
			printf("\nWARNING: PAGE of 0x%02X NOT restored (was 0x%02X)\n",
			       chips[i].addr, chips[i].page);
	if (stop) {
		printf("\nRESULT: FAIL (interrupted, %d failed)\n", failures);
		return 1;
	}
	if (!tested) {
		printf("\nRESULT: FAIL (no LTC2975 tested, %d failed)\n", failures);
		return 1;
	}
	printf("\nRESULT: %s (%d failed, %u LTC2975 tested%s%s)\n",
	       failures ? "FAIL" : "PASS", failures, tested,
	       opt.paged ? ", with paged reads" : ", without paged reads",
	       nack_absent ? "" : ", write frames NOT tested");
	return failures ? 1 : 0;
}
