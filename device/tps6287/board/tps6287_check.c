/*
 * tps6287_check - board test of the tps6287 library.
 *
 * Levels, one per run (LEEME.md, "Prueba en la placa", has the exact list
 * of what each one emits):
 * - no option: reads only, and never STATUS (it clears when read). Not
 *   one write; the tap checks it;
 * - -r: also reads STATUS once per chip, which clears its latched bits;
 * - -w (one chip): also writes VSET with the code it already has, with
 *   write_reg, update_reg (mask 0), set_vout and write_value;
 * - -d (one chip): one VSET code down, read back, and back to the
 *   original code, also after a failure or a signal. The only level that
 *   changes a voltage.
 * No option changes the range or writes CONTROL1, CONTROL2 or CONTROL3.
 *
 * Every call with invalid arguments goes to an instance whose bus is not
 * an open adapter (test/test_tps6287.c): safety never depends on the code
 * under test.
 *
 * After an abort no library call is made but the restore of VSET, and
 * every write that goes out after it is listed (AFTER ABORT).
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
#include <time.h>
#include <unistd.h>

#include "i2c.h"
#include "tps6287.h"

static int failures;

static void check(const char *name, int ok)
{
	printf("  %-62s %s\n", name, ok ? "ok" : "FAIL");
	if (!ok)
		failures++;
}

/* The PC tests: same table, conversion and argument checks, this compiler. */
#define TPS6287_PURE_ONLY
#include "../test/test_tps6287.c"

#define CHIPS_MAX 4
#define CUTOFF 3
#define ROUNDS 100
#define LOG_MAX 4096
#define ARG_TIMEOUT_S 20
#define THREADS 3
#define RESTORE_TRIES 3

#define C_VSET 0x00
#define C_CONTROL1 0x01
#define C_CONTROL2 0x02
#define C_CONTROL3 0x03
#define C_STATUS 0x04

static const struct {
	int code;
	const char *name;
} errno_names[] = {
	{ EREMOTEIO, "EREMOTEIO" }, { EIO, "EIO" }, { ENXIO, "ENXIO" },
	{ ETIMEDOUT, "ETIMEDOUT" }, { EAGAIN, "EAGAIN" },
	{ ESHUTDOWN, "ESHUTDOWN" }, { EOPNOTSUPP, "EOPNOTSUPP" },
	{ ENODEV, "ENODEV" }, { EPROTO, "EPROTO" }, { EINVAL, "EINVAL" },
	{ EBUSY, "EBUSY" }, { EPERM, "EPERM" }, { ENOENT, "ENOENT" },
	{ ENOTTY, "ENOTTY" }, { EACCES, "EACCES" }, { EINTR, "EINTR" },
	{ ERANGE, "ERANGE" }, { EBADF, "EBADF" },
};

#define LEVEL_READ 0
#define LEVEL_STATUS 1
#define LEVEL_SAME 2
#define LEVEL_STEP 3

static const char *const level_names[4] = {
	"read_only", "status", "same_code", "step"
};

static struct {
	unsigned bus;
	unsigned addrs[CHIPS_MAX];
	unsigned n_addrs;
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
 * every transaction, whatever the library under test does. Reads: one
 * byte, with the register pointer, of VSET, CONTROL1-3, 0xFE or 0xFF, at
 * an address of the run; STATUS only where the step allows it, once. Writes:
 * VSET only, of the chip under test, with the codes the step allows.
 * Anything else stops the whole run.
 */
#define G_NONE 0	/* no write, no STATUS read */
#define G_STATUS 1	/* one STATUS read of guard.addr */
#define G_SAME 2	/* VSET = guard.code */
#define G_STEP 3	/* VSET = guard.down or guard.code */
#define G_RESTORE 4	/* VSET = guard.code: the saved value */

static struct {
	int mode;
	unsigned addr;
	unsigned code, down;
	unsigned status_left;
} guard;

static volatile sig_atomic_t aborted;
static char abort_why[160];

/* Writes that went out after the abort: the restore of VSET, or worse. */
#define AFTER_MAX 8
static struct {
	unsigned n;
	unsigned addr[AFTER_MAX];
	uint8_t reg[AFTER_MAX], val[AFTER_MAX];
} after;

static int listed(unsigned addr)
{
	unsigned i;

	for (i = 0; i < opt.n_addrs; i++)
		if (opt.addrs[i] == addr)
			return 1;
	return 0;
}

static int read_allowed(unsigned addr, const uint8_t *tx, size_t tx_len,
			size_t rx_len)
{
	if (!listed(addr) || tx_len != 1 || rx_len != 1)
		return 0;
	switch (tx[0]) {
	case C_VSET:
	case C_CONTROL1:
	case C_CONTROL2:
	case C_CONTROL3:
	case 0xfe:
	case 0xff:
		return 1;
	case C_STATUS:
		if (guard.mode == G_STATUS && addr == guard.addr &&
		    guard.status_left) {
			guard.status_left--;
			return 1;
		}
	}
	return 0;
}

static int write_allowed(unsigned addr, const uint8_t *tx, size_t tx_len)
{
	if (addr != guard.addr || tx_len != 2 || tx[0] != C_VSET)
		return 0;
	switch (guard.mode) {
	case G_SAME:
	case G_RESTORE:
		return tx[1] == guard.code;
	case G_STEP:
		return tx[1] == guard.code || tx[1] == guard.down;
	}
	return 0;
}

static void guard_check(unsigned addr, const uint8_t *tx, size_t tx_len,
			size_t rx_len)
{
	size_t k;
	int len;

	if (aborted) {
		if (!rx_len) {
			if (after.n < AFTER_MAX) {
				after.addr[after.n] = addr;
				after.reg[after.n] = tx_len > 0 ? tx[0] : 0;
				after.val[after.n] = tx_len > 1 ? tx[1] : 0;
			}
			after.n++;
		}
		return;
	}
	if (rx_len ? read_allowed(addr, tx, tx_len, rx_len) :
	    write_allowed(addr, tx, tx_len))
		return;
	len = snprintf(abort_why, sizeof(abort_why), "%s at 0x%02X, tx %u:",
		       rx_len ? "read not allowed in this step" :
		       "write not allowed in this step", addr,
		       (unsigned)tx_len);
	for (k = 0; tx && k < tx_len && k < 4 && len > 0 &&
	     (size_t)len < sizeof(abort_why) - 4; k++)
		len += snprintf(abort_why + len, sizeof(abort_why) - (size_t)len,
				" %02X", tx[k]);
	aborted = 1;
	stop = 1;
}

static void guard_set(int mode, unsigned code, unsigned down)
{
	i2c_lock(bus);
	guard.mode = mode;
	guard.code = code;
	guard.down = down;
	guard.status_left = mode == G_STATUS ? 1 : 0;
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

static int is_write(const struct tap_entry *e)
{
	return e->rx_len == 0;
}

static void tap_dump(const char *indent)
{
	unsigned i;
	size_t k;
	char s[32];

	for (i = 0; i < tap_n(); i++) {
		const struct tap_entry *e = &tlog.e[i];

		printf("%s0x%02X %s", indent, e->addr,
		       is_write(e) ? "WRITE" : "read");
		for (k = 0; k < e->tx_len && k < sizeof(e->tx); k++)
			printf(" %02X", e->tx[k]);
		if (!is_write(e)) {
			printf(" ->");
			for (k = 0; !e->rx_null && k < e->rx_len && k < 4; k++)
				printf(" %02X", e->rx[k]);
		}
		printf(", %s\n", rstr(e->result, s, sizeof(s)));
	}
}

/* Entry i is a successful one-byte read of reg at addr. */
static int read_ok(unsigned i, unsigned addr, uint8_t reg)
{
	const struct tap_entry *e = &tlog.e[i];

	return i < tap_n() && e->addr == addr && !e->result && e->tx_len == 1 &&
	       e->tx[0] == reg && e->rx_len == 1 && !e->rx_null;
}

/* Entry i writes exactly VSET = code at addr. */
static int vset_write_ok(unsigned i, unsigned addr, unsigned code)
{
	const struct tap_entry *e = &tlog.e[i];

	return i < tap_n() && e->addr == addr && !e->result && e->rx_len == 0 &&
	       e->tx_len == 2 && e->tx[0] == C_VSET && e->tx[1] == code;
}

static unsigned tap_writes(void)
{
	unsigned i, w = 0;

	for (i = 0; i < tap_n(); i++)
		if (is_write(&tlog.e[i]))
			w++;
	return w;
}

/* --- the chip, by the program's own reading of REGISTROS.md -------------- */

/* VRANGE (CONTROL2 b[3:2]): step in uV (section 4). */
static long own_step_uv(uint32_t c2)
{
	switch (c2 >> 2 & 3u) {
	case 0:
		return 1250;
	case 1:
		return 2500;
	}
	return 5000;
}

static double own_volts(uint32_t c2, uint32_t vset)
{
	return (400000.0 + (double)vset * (double)own_step_uv(c2)) / 1e6;
}

/* A voltage from the library is the code's, to a millionth of a volt. */
static int same_volts(float got, double want)
{
	double d = (double)got - want;

	return d < 1e-6 && d > -1e-6;
}

static double now_us(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return (double)t.tv_sec * 1e6 + (double)t.tv_nsec / 1e3;
}

struct chip {
	unsigned addr;
	struct tps6287 dev;
	const char *state;
	int init_r;
	unsigned init_reads, init_writes, init_status;
	unsigned writes_read_only;
	int regs_read;
	uint32_t vset, c1, c2, c3;
	int status;		/* -1: not read */
	const char *same, *step;
	int saved;		/* VSET changed or may have: restore it */
	int wrote;		/* a VSET write was attempted */
	uint32_t orig;
	int step_done;
	uint32_t step_code;
	long step_us;
	int failed;
};

static struct chip chips[CHIPS_MAX];

static const struct tps6287_reg *creg(struct chip *c, const char *name)
{
	return tps6287_reg_find(&c->dev, name);
}

/* --- level 1: init and reads, never STATUS ------------------------------- */

static int init_chip(struct chip *c)
{
	static const uint8_t order[5] = { 0xfe, 0xff, C_CONTROL1, C_CONTROL2,
					  C_CONTROL3 };
	char s[32];
	unsigned i, w = 0, st = 0, other = 0;
	int in_order = 1;

	printf("  tps6287_init, with the tap\n");
	memset(&c->dev, 0, sizeof(c->dev));
	tap_on();
	c->init_r = tps6287_init(&c->dev, bus, c->addr);
	tap_off();
	tap_dump("    ");
	for (i = 0; i < tap_n(); i++) {
		const struct tap_entry *e = &tlog.e[i];

		if (is_write(e))
			w++;
		else if (e->tx_len == 1 && e->tx[0] == C_STATUS)
			st++;
		else if (e->tx_len != 1 || e->rx_len != 1 ||
			 (e->tx[0] != 0xfe && e->tx[0] != 0xff &&
			  e->tx[0] != C_CONTROL1 && e->tx[0] != C_CONTROL2 &&
			  e->tx[0] != C_CONTROL3))
			other++;
		if (i >= 5 || e->tx_len != 1 || e->tx[0] != order[i])
			in_order = 0;
	}
	c->init_writes = w;
	c->init_status = st;
	c->init_reads = tap_n() - w;
	printf("    init gives %s\n", rstr(c->init_r, s, sizeof(s)));
	check("init: no write on the bus", w == 0);
	check("init: no read of STATUS", st == 0);
	check("init: only 0xFE, 0xFF, CONTROL1-3, one byte with pointer",
	      other == 0);
	check("init: in the order 0xFE, 0xFF, CONTROL1, CONTROL2, CONTROL3",
	      in_order && (c->init_r != 0 || tap_n() == 5));

	if (c->init_r == -EREMOTEIO || c->init_r == -EIO || c->init_r == -ENXIO) {
		c->state = "absent";
		return 0;
	}
	if (c->init_r == -ENODEV) {
		c->state = "not_tps6287";
		printf("    something answered, with bits the datasheet gives as 0 set\n");
		return 0;
	}
	if (c->init_r) {
		c->state = "error";
		check("init: no error but a NACK or -ENODEV", 0);
		return 0;
	}
	if (aborted) {
		c->state = "aborted";
		return 0;
	}
	check("init fills the instance (address, bus)",
	      c->dev.addr == c->addr && c->dev.bus == bus && c->dev.magic);
	return 1;
}

static const char *const vramp_names[4] = {
	"10 mV/us", "5 mV/us", "1.25 mV/us", "0.5 mV/us"
};
static const char *const sstime_names[4] = { "0.5 ms", "0.77 ms", "1 ms", "2 ms" };
static const char *const range_names[4] = {
	"0.4-0.71875 V, 1.25 mV steps", "0.4-1.0375 V, 2.5 mV steps",
	"0.4-1.675 V, 5 mV steps", "0.4-1.675 V, 5 mV steps"
};

static void print_bits(struct chip *c)
{
	uint32_t a = c->c1, b = c->c2, d = c->c3;
	unsigned vr = (unsigned)(b >> 2 & 3u);

	printf("    CONTROL1 0x%02X: RESET %u, SSCEN %u, SWEN %u, FPWMEN %u, DISCHEN %u,\n"
	       "                   HICCUPEN %u, VRAMP %u%u (%s)\n",
	       (unsigned)a, (unsigned)(a >> 7 & 1u), (unsigned)(a >> 6 & 1u),
	       (unsigned)(a >> 5 & 1u), (unsigned)(a >> 4 & 1u),
	       (unsigned)(a >> 3 & 1u), (unsigned)(a >> 2 & 1u),
	       (unsigned)(a >> 1 & 1u), (unsigned)(a & 1u), vramp_names[a & 3u]);
	printf("    CONTROL2 0x%02X: reserved b7-5 %u%u%u, SYNC_OUT_PHASE %u (%s),\n"
	       "                   VRANGE %u%u (%s), SSTIME %u%u (%s)\n",
	       (unsigned)b, (unsigned)(b >> 7 & 1u), (unsigned)(b >> 6 & 1u),
	       (unsigned)(b >> 5 & 1u), (unsigned)(b >> 4 & 1u),
	       b >> 4 & 1u ? "180 deg" : "120 deg", vr >> 1, vr & 1u,
	       range_names[vr], (unsigned)(b >> 1 & 1u), (unsigned)(b & 1u),
	       sstime_names[b & 3u]);
	printf("    CONTROL3 0x%02X: reserved b7-3 0x%02X, DROOPEN %u, SINGLE %u, PGBLNKDVS %u\n",
	       (unsigned)d, (unsigned)(d >> 3), (unsigned)(d >> 2 & 1u),
	       (unsigned)(d >> 1 & 1u), (unsigned)(d & 1u));
	printf("    VSET     0x%02X = %u: 0.4 V + %u x %.4g mV = %.6f V\n",
	       (unsigned)c->vset, (unsigned)c->vset, (unsigned)c->vset,
	       (double)own_step_uv(b) / 1000.0, own_volts(b, c->vset));
	if (!(a >> 5 & 1u))
		printf("    note: SWEN = 0, switching disabled by software\n");
	if (vr != 1)
		printf("    note: VRANGE is not 01, the start range of the LA0\n");
	if (d >> 2 & 1u)
		printf("    note: DROOPEN = 1, the default of the JE2 only\n");
}

/* VSET, CONTROL1, CONTROL2, CONTROL3 by the register layer, twice each. */
static int read_regs(struct chip *c)
{
	static const char *const names[4] = {
		"VSET", "CONTROL1", "CONTROL2", "CONTROL3"
	};
	uint32_t *dst[4];
	uint32_t a, b;
	char s[32], s2[32];
	int i, ok = 1, stable = 1, ra, rb;

	dst[0] = &c->vset;
	dst[1] = &c->c1;
	dst[2] = &c->c2;
	dst[3] = &c->c3;
	for (i = 0; i < 4 && !aborted; i++) {
		a = b = 0;
		ra = tps6287_read_reg(&c->dev, creg(c, names[i]), 0, &a);
		rb = tps6287_read_reg(&c->dev, creg(c, names[i]), 0, &b);
		printf("    read_reg %-8s %s 0x%02X, again %s 0x%02X\n", names[i],
		       rstr(ra, s, sizeof(s)), (unsigned)a,
		       rstr(rb, s2, sizeof(s2)), (unsigned)b);
		if (ra || rb)
			ok = 0;
		else if (a != b)
			stable = 0;
		*dst[i] = a;
	}
	if (aborted)
		ok = 0;
	check("read_reg of VSET and CONTROL1-3: no error", ok);
	check("... each reads the same twice", ok && stable);
	return ok;
}

/* The frames of get_vout: CONTROL2, then VSET, nothing else. */
static int get_frames_ok(unsigned addr)
{
	return tap_n() == 2 && read_ok(0, addr, C_CONTROL2) &&
	       read_ok(1, addr, C_VSET);
}

static void read_only_part(struct chip *c)
{
	const struct tps6287_reg *vset = creg(c, "VSET");
	uint32_t raw = 0x5a5a;
	float g = 0, rv = 0, f = 0;
	char s[32];
	int r, r2, ok;

	printf("  registers (register layer), never STATUS\n");
	tap_on();
	c->regs_read = read_regs(c);
	tap_off();
	c->writes_read_only += tap_writes();
	if (!c->regs_read || aborted)
		return;
	print_bits(c);
	check("CONTROL1 b7, CONTROL2 b7-5, CONTROL3 b7-3 read 0",
	      !(c->c1 & 0x80u) && !(c->c2 & 0xe0u) && !(c->c3 & 0xf8u));

	printf("  output voltage (functional layer and read_value)\n");
	tap_on();
	r = tps6287_get_vout(&c->dev, &g);
	tap_off();
	tap_dump("    ");
	c->writes_read_only += tap_writes();
	if (aborted)
		return;
	ok = get_frames_ok(c->addr) && tlog.e[0].rx[0] == c->c2 &&
	     tlog.e[1].rx[0] == c->vset;
	printf("    get_vout: %s, %.6f V\n", rstr(r, s, sizeof(s)), (double)g);
	check("get_vout: reads CONTROL2, then VSET, nothing else", r == 0 && ok);
	check("get_vout is 0.4 V + VSET x the step of VRANGE",
	      r == 0 && same_volts(g, own_volts(c->c2, c->vset)));
	tap_on();
	r2 = tps6287_read_value(&c->dev, vset, 0, &rv);
	tap_off();
	c->writes_read_only += tap_writes();
	printf("    read_value VSET: %s, %.6f V\n", rstr(r2, s, sizeof(s)),
	       (double)rv);
	check("read_value of VSET: the same frames and value as get_vout",
	      r2 == 0 && get_frames_ok(c->addr) && rv == g);
	if (aborted)
		return;
	tap_on();
	ok = tps6287_decode(&c->dev, vset, c->vset, &f) == -EOPNOTSUPP &&
	     tps6287_encode(&c->dev, vset, g, &raw) == -EOPNOTSUPP;
	tap_off();
	check("decode and encode of VSET: -EOPNOTSUPP, no bus",
	      ok && tap_n() == 0 && raw == 0x5a5a);
}

struct worker {
	pthread_t th;
	struct chip *c;
	unsigned rounds;
	unsigned errors, mismatches;
};

/* get_vout (CONTROL2 + VSET in one hold) and a CONTROL1 read, per round. */
static void *worker_fn(void *arg)
{
	struct worker *wk = arg;
	const struct tps6287_reg *c1 = creg(wk->c, "CONTROL1");
	double want = own_volts(wk->c->c2, wk->c->vset);
	uint32_t v;
	float f;
	unsigned k;

	for (k = 0; k < wk->rounds && !stop; k++) {
		if (tps6287_get_vout(&wk->c->dev, &f))
			wk->errors++;
		else if (!same_volts(f, want))
			wk->mismatches++;
		if (stop)
			break;
		if (tps6287_read_reg(&wk->c->dev, c1, 0, &v))
			wk->errors++;
		else if (v != wk->c->c1)
			wk->mismatches++;
	}
	return NULL;
}

static void threads(struct chip *c)
{
	struct worker wk[THREADS];
	sigset_t all, old;
	unsigned i, errors = 0, mismatches = 0, bad = 0, switches = 0;
	int started = 0;

	printf("  %d threads on the same instance, %d rounds each of get_vout and a CONTROL1 read\n",
	       THREADS, ROUNDS);
	sigfillset(&all);
	pthread_sigmask(SIG_BLOCK, &all, &old);
	tap_on();
	for (i = 0; i < THREADS; i++) {
		memset(&wk[i], 0, sizeof(wk[i]));
		wk[i].c = c;
		wk[i].rounds = ROUNDS;
		if (pthread_create(&wk[i].th, NULL, worker_fn, &wk[i]))
			break;
		started++;
	}
	pthread_sigmask(SIG_SETMASK, &old, NULL);
	for (i = 0; i < (unsigned)started; i++)
		pthread_join(wk[i].th, NULL);
	tap_off();
	c->writes_read_only += tap_writes();

	for (i = 0; i < (unsigned)started; i++) {
		errors += wk[i].errors;
		mismatches += wk[i].mismatches;
	}
	/* Each VSET read right after the CONTROL2 read of its own thread. */
	for (i = 0; i < tap_n(); i++) {
		const struct tap_entry *e = &tlog.e[i];

		if (i > 0 && !pthread_equal(e->thread, tlog.e[i - 1].thread))
			switches++;
		if (read_ok(i, c->addr, C_CONTROL2) &&
		    !(read_ok(i + 1, c->addr, C_VSET) &&
		      pthread_equal(tlog.e[i + 1].thread, e->thread)))
			bad++;
		if (read_ok(i, c->addr, C_VSET) &&
		    !(i > 0 && read_ok(i - 1, c->addr, C_CONTROL2) &&
		      pthread_equal(tlog.e[i - 1].thread, e->thread)))
			bad++;
	}
	printf("    %d threads started, %u transactions, %u thread switches\n",
	       started, tap_n(), switches);
	check("threads: all started", started == THREADS);
	check("threads: no error", errors == 0);
	check("threads: every value is the one read before", mismatches == 0);
	check("threads: tap saw every transaction",
	      tlog.count == (unsigned)started * ROUNDS * 3 && !stop);
	check("threads: each VSET read right after its own CONTROL2 read",
	      bad == 0);
}

/* --- level 2: STATUS ----------------------------------------------------- */

static void status_part(struct chip *c)
{
	unsigned st = 0;
	char s[32];
	int r;

	printf("  STATUS (-r): one read, which clears the latched bits\n");
	guard_set(G_STATUS, 0, 0);
	tap_on();
	r = tps6287_read_status(&c->dev, &st);
	tap_off();
	guard_set(G_NONE, 0, 0);
	tap_dump("    ");
	check("read_status: one read of STATUS, nothing else",
	      r == 0 && tap_n() == 1 && read_ok(0, c->addr, C_STATUS) &&
	      tlog.e[0].rx[0] == st);
	if (r) {
		printf("    read_status: %s\n", rstr(r, s, sizeof(s)));
		return;
	}
	c->status = (int)st;
	printf("    STATUS 0x%02X: HICCUP %u, ILIM %u, TWARN %u, TSHUT %u, PBUV %u, PBOV %u (reserved b7-6 %u%u)\n",
	       st, st >> 5 & 1u, st >> 4 & 1u, st >> 3 & 1u, st >> 2 & 1u,
	       st >> 1 & 1u, st & 1u, st >> 7 & 1u, st >> 6 & 1u);
}

/* --- VSET: saved, and restored by the register layer --------------------- */

/* Writes the saved VSET back (only if it differs), and reads it back. */
static void restore_vset(struct chip *c)
{
	const struct tps6287_reg *vset = creg(c, "VSET");
	uint32_t now = 0;
	char s[32];
	int t, r, rr;

	if (!c->saved)
		return;
	i2c_lock(bus);
	guard.addr = c->addr;
	i2c_unlock(bus);
	guard_set(G_RESTORE, c->orig, c->orig);
	for (t = 0; t < RESTORE_TRIES && c->saved; t++) {
		rr = tps6287_read_reg(&c->dev, vset, 0, &now);
		if (!rr && now == c->orig) {
			c->saved = 0;
			break;
		}
		/* The same code again is harmless: retried. */
		r = tps6287_write_reg(&c->dev, vset, 0, c->orig);
		rr = tps6287_read_reg(&c->dev, vset, 0, &now);
		printf("  VSET restored to 0x%02X: write %s, read back 0x%02X\n",
		       (unsigned)c->orig, rstr(r, s, sizeof(s)), (unsigned)now);
		if (!r && !rr && now == c->orig)
			c->saved = 0;
	}
	guard_set(G_NONE, 0, 0);
	check("VSET has its original code", !c->saved);
}

/* VSET and CONTROL2 now, by the register layer. */
static int read_now(struct chip *c, uint32_t *vset, uint32_t *c2)
{
	return tps6287_read_reg(&c->dev, creg(c, "VSET"), 0, vset) ||
	       tps6287_read_reg(&c->dev, creg(c, "CONTROL2"), 0, c2);
}

/* --- level 3: VSET with the code it has ---------------------------------- */

/* How a write part ended. */
static const char *outcome(int f0)
{
	return aborted ? "aborted" : stop ? "interrupted" :
	       failures > f0 ? "failed" : "tested";
}

/* After a write of the same code: VSET and CONTROL2 read back unchanged. */
static void same_after(struct chip *c, uint32_t code, uint32_t c2)
{
	uint32_t v2 = 0, c22 = 0;
	int ok = !read_now(c, &v2, &c22);

	check("... VSET and CONTROL2 read back unchanged",
	      ok && v2 == code && c22 == c2);
}

static void same_part(struct chip *c)
{
	const struct tps6287_reg *vset = creg(c, "VSET");
	uint32_t code = 0, c2 = 0;
	float g = 0;
	int r, f0 = failures;

	printf("  VSET (-w): written with the code it already has\n");
	c->same = "error";
	if (read_now(c, &code, &c2)) {
		check("VSET and CONTROL2 read before writing", 0);
		return;
	}
	printf("    VSET 0x%02X, CONTROL2 0x%02X: %.6f V\n", (unsigned)code,
	       (unsigned)c2, own_volts(c2, code));
	r = tps6287_get_vout(&c->dev, &g);
	check("get_vout before the writes",
	      r == 0 && same_volts(g, own_volts(c2, code)));
	if (r || stop) {
		c->same = r ? "error" : outcome(f0);
		return;
	}
	c->orig = code;
	c->saved = c->wrote = 1;
	guard_set(G_SAME, code, code);

	printf("    write_reg VSET 0x%02X\n", (unsigned)code);
	tap_on();
	r = tps6287_write_reg(&c->dev, vset, 0, code);
	tap_off();
	tap_dump("      ");
	check("write_reg: one write, VSET = the code read, nothing else",
	      r == 0 && tap_n() == 1 && vset_write_ok(0, c->addr, code));
	if (stop)
		goto out;
	same_after(c, code, c2);
	if (stop)
		goto out;

	printf("    update_reg VSET, mask 0x00\n");
	tap_on();
	r = tps6287_update_reg(&c->dev, vset, 0, 0, 0);
	tap_off();
	tap_dump("      ");
	check("update_reg: reads VSET, writes the same code, nothing else",
	      r == 0 && tap_n() == 2 && read_ok(0, c->addr, C_VSET) &&
	      tlog.e[0].rx[0] == code && vset_write_ok(1, c->addr, code));
	if (stop)
		goto out;
	same_after(c, code, c2);
	if (stop)
		goto out;

	printf("    set_vout %.6f V\n", (double)g);
	tap_on();
	r = tps6287_set_vout(&c->dev, g);
	tap_off();
	tap_dump("      ");
	check("set_vout: reads CONTROL2, writes VSET = the code read, nothing else",
	      r == 0 && tap_n() == 2 && read_ok(0, c->addr, C_CONTROL2) &&
	      tlog.e[0].rx[0] == c2 && vset_write_ok(1, c->addr, code));
	if (stop)
		goto out;
	same_after(c, code, c2);
	if (stop)
		goto out;

	printf("    write_value VSET %.6f V\n", (double)g);
	tap_on();
	r = tps6287_write_value(&c->dev, vset, 0, g);
	tap_off();
	tap_dump("      ");
	check("write_value: reads CONTROL2, writes VSET = the code read, nothing else",
	      r == 0 && tap_n() == 2 && read_ok(0, c->addr, C_CONTROL2) &&
	      tlog.e[0].rx[0] == c2 && vset_write_ok(1, c->addr, code));
	if (stop)
		goto out;
	same_after(c, code, c2);
out:
	c->same = outcome(f0);
	guard_set(G_NONE, 0, 0);
	restore_vset(c);
}

/* --- level 4: one code down and back ------------------------------------- */

static void step_part(struct chip *c)
{
	const struct tps6287_reg *vset = creg(c, "VSET");
	uint32_t code = 0, c2 = 0, v2 = 0, c22 = 0;
	double t0, t1, vd;
	float g = 0;
	char s[32];
	int r, rw, ok, f0 = failures;

	printf("  VSET (-d): one code down, then back\n");
	c->step = "error";
	if (read_now(c, &code, &c2)) {
		check("VSET and CONTROL2 read before writing", 0);
		return;
	}
	printf("    VSET 0x%02X, CONTROL2 0x%02X: %.6f V\n", (unsigned)code,
	       (unsigned)c2, own_volts(c2, code));
	if (code == 0) {
		printf("    VSET is 0: there is no code below, nothing written\n");
		c->step = "skipped_code_0";
		return;
	}
	if (stop) {
		c->step = outcome(f0);
		return;
	}
	c->orig = code;
	c->step_code = code - 1;
	vd = own_volts(c2, code - 1);
	printf("    set_vout %.6f V (VSET 0x%02X, %.4g mV less), for a few ms\n",
	       vd, (unsigned)(code - 1), (double)own_step_uv(c2) / 1000.0);

	guard_set(G_STEP, code, code - 1);
	c->saved = c->wrote = 1;
	t0 = now_us();
	tap_on();
	r = tps6287_set_vout(&c->dev, (float)vd);
	tap_off();
	tap_dump("      ");
	check("set_vout: reads CONTROL2, writes VSET = code - 1, nothing else",
	      r == 0 && tap_n() == 2 && read_ok(0, c->addr, C_CONTROL2) &&
	      tlog.e[0].rx[0] == c2 && vset_write_ok(1, c->addr, code - 1));
	/* After an abort, only the restore below calls the library. */
	if (!aborted) {
		ok = !read_now(c, &v2, &c22);
		check("... VSET reads code - 1, CONTROL2 unchanged",
		      ok && v2 == code - 1 && c22 == c2);
	}
	if (!aborted) {
		r = tps6287_get_vout(&c->dev, &g);
		printf("    get_vout: %s, %.6f V\n", rstr(r, s, sizeof(s)),
		       (double)g);
		check("... get_vout follows the code", r == 0 && same_volts(g, vd));
	}

	/* Back, by the register layer: independent of the conversion. */
	guard_set(G_RESTORE, code, code);
	printf("    write_reg VSET 0x%02X (the original)\n", (unsigned)code);
	tap_on();
	rw = tps6287_write_reg(&c->dev, vset, 0, code);
	tap_off();
	t1 = now_us();
	tap_dump("      ");
	check("write_reg: one write, VSET = the original code",
	      rw == 0 && tap_n() == 1 && vset_write_ok(0, c->addr, code));
	ok = !read_now(c, &v2, &c22);
	if (ok && v2 == code)
		c->saved = 0;
	check("... VSET reads the original code, CONTROL2 unchanged",
	      ok && v2 == code && c22 == c2);
	if (!aborted) {
		r = tps6287_get_vout(&c->dev, &g);
		check("... get_vout is the original voltage",
		      r == 0 && same_volts(g, own_volts(c2, code)));
	}
	c->step_us = (long)(t1 - t0);
	c->step_done = 1;
	printf("    %ld us between the write of code - 1 and the original one\n",
	       c->step_us);
	c->step = outcome(f0);
	guard_set(G_NONE, 0, 0);
	restore_vset(c);
}

/* --- per chip ------------------------------------------------------------ */

static void run_chip(struct chip *c)
{
	int f0 = failures;

	printf("\nChip at 0x%02X\n", c->addr);
	c->same = c->step = "skipped";
	c->status = -1;
	c->state = "error";
	i2c_lock(bus);
	guard.addr = c->addr;
	guard.mode = G_NONE;
	i2c_unlock(bus);
	if (!init_chip(c))
		goto out;
	c->state = "ok";
	if (!aborted)
		read_only_part(c);
	if (!stop && c->regs_read)
		threads(c);
	check("read-only part: no write on the bus",
	      c->writes_read_only == 0 && !aborted);
	if (!stop && opt.level == LEVEL_STATUS)
		status_part(c);
	if (!stop && opt.level == LEVEL_SAME)
		same_part(c);
	if (!stop && opt.level == LEVEL_STEP)
		step_part(c);
	restore_vset(c);
	if (stop && !aborted)
		c->state = "interrupted";
out:
	if (aborted)
		c->state = "aborted";
	c->failed = failures - f0;
}

static void summary(const struct chip *c)
{
	char s[32];
	int found = c->dev.magic != 0;

	printf("SUMMARY addr=0x%02X state=%s", c->addr, c->state);
	if (!found)
		printf(" errno=%s", sstr(c->init_r, s, sizeof(s)));
	printf(" init_reads=%u init_writes=%u init_status_reads=%u",
	       c->init_reads, c->init_writes, c->init_status);
	if (found && c->regs_read)
		printf(" vset=0x%02X vrange=%u%u step_mv=%.4g vout_v=%.6f control1=0x%02X control2=0x%02X control3=0x%02X",
		       (unsigned)c->vset, (unsigned)(c->c2 >> 3 & 1u),
		       (unsigned)(c->c2 >> 2 & 1u),
		       (double)own_step_uv(c->c2) / 1000.0,
		       own_volts(c->c2, c->vset), (unsigned)c->c1,
		       (unsigned)c->c2, (unsigned)c->c3);
	else
		printf(" vset=NOT_READ");
	if (found)
		printf(" read_only_writes=%u", c->writes_read_only);
	printf(c->status < 0 ? " status=NOT_READ" : " status=0x%02X",
	       (unsigned)c->status);
	printf(" level=%s same=%s step=%s", level_names[opt.level],
	       c->same ? c->same : "skipped", c->step ? c->step : "skipped");
	if (c->step_done)
		printf(" step_code=0x%02X step_us=%ld", (unsigned)c->step_code,
		       c->step_us);
	printf(" vset_restored=%s failed=%d\n",
	       c->saved ? "NO" : c->wrote ? "yes" : "n/a",
	       c->failed);
}

/* --- main ---------------------------------------------------------------- */

/* val is the original VSET of the chip at addr, saved by -w or -d. */
static int chips_orig(unsigned addr, unsigned val)
{
	unsigned i;

	for (i = 0; i < opt.n_addrs; i++)
		if (chips[i].addr == addr && chips[i].wrote && chips[i].orig == val)
			return 1;
	return 0;
}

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
	printf("usage: %s [-b bus] [-a addr]... [-r | -w | -d]\n"
	       "  -b bus    /dev/i2c-<bus>. Default 1\n"
	       "  -a addr   chip address, hex, 44 to 47; repeat for several.\n"
	       "            Default 44 47 46\n"
	       "  (none)    reads only, and never STATUS: no write at all\n"
	       "  -r        also READS STATUS once, which clears it\n"
	       "  -w        also WRITES VSET with the code it has; needs one -a\n"
	       "  -d        also WRITES VSET one code down, then the original:\n"
	       "            CHANGES THE OUTPUT VOLTAGE one step; needs one -a\n",
	       argv0);
}

static int parse(int argc, char **argv)
{
	unsigned long v;
	unsigned i;
	char *end;
	int c, levels = 0;

	opt.bus = 1;
	while ((c = getopt(argc, argv, "b:a:rwd")) != -1) {
		switch (c) {
		case 'b':
			v = strtoul(optarg, &end, 10);
			if (*end || end == optarg || v > 99)
				return -1;
			opt.bus = (unsigned)v;
			break;
		case 'a':
			v = strtoul(optarg, &end, 16);
			if (*end || end == optarg || v < 0x44 || v > 0x47 ||
			    opt.n_addrs == CHIPS_MAX)
				return -1;
			for (i = 0; i < opt.n_addrs; i++)
				if (opt.addrs[i] == v)
					return -1;
			opt.addrs[opt.n_addrs++] = (unsigned)v;
			break;
		case 'r':
			opt.level = LEVEL_STATUS;
			levels++;
			break;
		case 'w':
			opt.level = LEVEL_SAME;
			levels++;
			break;
		case 'd':
			opt.level = LEVEL_STEP;
			levels++;
			break;
		default:
			return -1;
		}
	}
	if (optind != argc || levels > 1)
		return -1;
	/* The levels that write go to one chip, named. */
	if ((opt.level == LEVEL_SAME || opt.level == LEVEL_STEP) &&
	    opt.n_addrs != 1)
		return -1;
	if (!opt.n_addrs) {
		opt.addrs[0] = 0x44;
		opt.addrs[1] = 0x47;
		opt.addrs[2] = 0x46;
		opt.n_addrs = 3;
	}
	return 0;
}

/* Descriptor 0 on /dev/null: see test/test_tps6287.c. */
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
	printf("tps6287_check %s (i2c %s)\n", tps6287_version(), i2c_version());
	if (parse(argc, argv)) {
		usage(argv[0]);
		printf("\nRESULT: FAIL (bad options)\n");
		return 1;
	}
	printf("options: bus %u, addresses", opt.bus);
	for (i = 0; i < opt.n_addrs; i++)
		printf(" 0x%02X", opt.addrs[i]);
	printf(", level %s (%s)\n", level_names[opt.level],
	       opt.level == LEVEL_READ ? "no writes at all, STATUS not read" :
	       opt.level == LEVEL_STATUS ? "no writes, STATUS read once" :
	       opt.level == LEVEL_SAME ? "WRITES VSET with the code it has" :
	       "WRITES VSET one code down and back: CHANGES THE VOLTAGE");
	printf("built with GCC %s\n", __VERSION__);

	memset(&sa, 0, sizeof(sa));
	sa.sa_handler = on_signal;
	sigemptyset(&sa.sa_mask);
	sigaction(SIGINT, &sa, NULL);
	sigaction(SIGTERM, &sa, NULL);
	sigaction(SIGHUP, &sa, NULL);
	sigaction(SIGQUIT, &sa, NULL);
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
		printf("\nRESULT: FAIL (nothing tested: cannot open %s)\n", path);
		return 1;
	}
	i2c_set_cutoff(bus, CUTOFF);
	/* Installed for the whole run: the guard checks every transaction. */
	i2c_set_tap(bus, tap, NULL);

	for (i = 0; i < opt.n_addrs && !stop; i++) {
		chips[i].addr = opt.addrs[i];
		run_chip(&chips[i]);
		if (chips[i].dev.magic)
			tested++;
	}
	/* Also after a signal between chips or inside one. */
	for (i = 0; i < opt.n_addrs; i++)
		restore_vset(&chips[i]);

	i2c_set_tap(bus, NULL, NULL);
	r = i2c_close(bus);
	check("i2c_close", r == 0);

	printf("\n");
	for (i = 0; i < opt.n_addrs; i++)
		if (chips[i].state)
			summary(&chips[i]);
	printf("SUMMARY bus=%u open=ok chips_tested=%u\n", opt.bus, tested);

	for (i = 0; i < opt.n_addrs; i++)
		if (chips[i].saved)
			printf("\nWARNING: VSET of 0x%02X NOT restored (was 0x%02X)\n",
			       chips[i].addr, (unsigned)chips[i].orig);
	if (aborted) {
		printf("\nABORTED: %s\n", abort_why);
		for (i = 0; i < after.n && i < AFTER_MAX; i++)
			printf("AFTER ABORT: 0x%02X WRITE %02X %02X%s\n", after.addr[i],
			       after.reg[i], after.val[i],
			       after.reg[i] == C_VSET && chips_orig(after.addr[i], after.val[i]) ?
			       " (restore of VSET)" : "");
		if (after.n)
			printf("\nRESULT: FAIL (aborted: unexpected write or read; after it, only the library calls that restore VSET: %u write(s), listed in AFTER ABORT; %d failed)\n",
			       after.n, failures);
		else
			printf("\nRESULT: FAIL (aborted: unexpected write or read; no write after it; %d failed)\n",
			       failures);
		return 1;
	}
	if (stop) {
		printf("\nRESULT: FAIL (interrupted, %d failed)\n", failures);
		return 1;
	}
	if (!tested) {
		printf("\nRESULT: FAIL (nothing tested: no TPS6287 found, %d failed)\n",
		       failures);
		return 1;
	}
	printf("\nRESULT: %s (%d failed, %u chips tested, level %s)\n",
	       failures ? "FAIL" : "PASS", failures, tested,
	       level_names[opt.level]);
	return failures ? 1 : 0;
}
