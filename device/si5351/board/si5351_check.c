/*
 * si5351_check - board test of the si5351 library.
 *
 * Levels, one per run (LEEME.md, "Prueba en la placa", has the exact list
 * of what each one emits):
 * - no option: reads only. One-byte reads of documented registers, and
 *   the 78-byte read of registers 15 to 92 of the frequency functions;
 *   the tap checks it. With -x (and -c), the frequency of each PLL and
 *   output, computed from the registers, goes to SUMMARY.
 * - -m: also writes Interrupt Status Mask (register 2) twice, each time
 *   with the value it already holds (write_reg, update_reg): the only
 *   register whose documented effect is the INTR pin alone.
 * -m runs only if the read-only part had no failure. No option changes a
 * frequency, resets a PLL, or enables, disables or powers down an output:
 * these clocks may feed the whole board.
 *
 * After the guard aborts, the program makes no transfer but one: in -m, a
 * read of register 2, to show how it was left. The library call in
 * progress finishes, and so does the one each other thread of the thread
 * test has started.
 *
 * Every call with invalid arguments goes to an instance whose bus is not
 * an open adapter (test/test_si5351.c): safety never depends on the code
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
#include "si5351.h"

static int failures;

static void check(const char *name, int ok)
{
	printf("  %-62s %s\n", name, ok ? "ok" : "FAIL");
	if (!ok)
		failures++;
}

/* The PC tests: same table, vectors and argument checks, this compiler. */
#define SI5351_PURE_ONLY
#include "../test/test_si5351.c"

#define ADDR_DEFAULT 0x60	/* datasheet p18, A0 = 0 */
#define CUTOFF 3
#define ROUNDS 100
#define THREADS 4
#define LOG_MAX 4096
#define RX_MAX 80
#define ARG_TIMEOUT_S 20

#define C_STATUS 0
#define C_STICKY 1
#define C_MASK 2
#define C_OEB 3
#define C_OEB_MASK 9
#define C_SOURCE 15
#define C_CONTROL 16		/* 16 + x */
#define C_DIS30 24
#define C_DIS74 25
#define C_IMG 15		/* the burst: 15 to 92 */
#define C_IMG_LEN 78
#define C_RESET 177
#define C_XTAL_CL 183
#define C_FANOUT 187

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
#define LEVEL_MASK 1

static const char *const level_names[2] = { "read_only", "mask_same" };

static struct {
	int bus;		/* -1 until -b */
	unsigned addr;
	int level;
	double xtal;		/* -x, 0 if not given */
	double clkin;		/* -c, 0 if not given */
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

/* --- tap ----------------------------------------------------------------- */

struct tap_entry {
	pthread_t thread;
	unsigned addr;
	size_t tx_len, rx_len;
	uint8_t tx[4], rx[RX_MAX];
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
 * one byte of a documented register (the program's own list, in_map of
 * test_si5351.c), or of the 78 bytes from register 15; writes only in the
 * -m step, to register 2 with exactly the value read. Anything else, or
 * anything to another address, aborts the run.
 */
#define G_READ 0
#define G_SAME 1

static struct {
	int mode;
	unsigned addr;
	uint8_t val;
	unsigned writes;	/* every write transaction seen */
} guard;

static volatile sig_atomic_t aborted;
static char abort_why[160];

static const char *guard_fault(unsigned addr, const uint8_t *tx,
			       size_t tx_len, size_t rx_len)
{
	if (addr != guard.addr)
		return "transaction to another address";
	if (!rx_len) {
		if (guard.mode == G_SAME && tx_len == 2 && tx[0] == C_MASK &&
		    tx[1] == guard.val)
			return NULL;
		return "write not allowed in this step";
	}
	if (tx_len != 1)
		return "read without exactly one register byte";
	if (tx[0] == C_IMG && rx_len == C_IMG_LEN)
		return NULL;
	if (!in_map(tx[0]))
		return "read of a register outside the documented map";
	if (rx_len != 1)
		return "read of more than one byte";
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
		for (k = 0; !e->rx_null && k < e->rx_len && k < 8; k++)
			printf(" %02X", e->rx[k]);
		if (e->rx_len > 8)
			printf(" ...");
		printf(", %s\n", rstr(e->result, s, sizeof(s)));
	}
}

/* e is a successful read of n bytes from register code, at addr. */
static int read_ok(const struct tap_entry *e, unsigned code, size_t n)
{
	return e->addr == opt.addr && e->result == 0 && e->tx_len == 1 &&
	       e->tx[0] == code && e->rx_len == n && !e->rx_null;
}

/* e writes exactly code and one byte. */
static int write_ok(const struct tap_entry *e, unsigned code, unsigned val)
{
	return e->addr == opt.addr && e->result == 0 && e->rx_len == 0 &&
	       e->tx_len == 2 && e->tx[0] == code && e->tx[1] == val;
}

/* --- the chip ------------------------------------------------------------ */

static struct {
	struct si5351 dev;
	const char *state;
	int init_r;
	uint8_t init_status;
	int init_status_read;
	unsigned init_reads, init_writes, read_only_writes;
	int have[256];
	uint8_t val[256];	/* the register file, from the sweep */
	int burst_ok;		/* the 78 bytes equal the sweep */
	int pll_r[SI5351_PLLS], out_r[SI5351_OUTPUTS];
	int pll_done[SI5351_PLLS], out_done[SI5351_OUTPUTS];
	float pll_hz[SI5351_PLLS], out_hz[SI5351_OUTPUTS];
	unsigned enabled[SI5351_OUTPUTS];
	int enabled_ok[SI5351_OUTPUTS];
	struct si5351_status st;
	int st_ok;
	const char *write;
	int mask_read, mask_after_r;
	uint8_t mask_before, mask_after;
	int failed;
} chip;

static const struct si5351_reg *creg(const char *name)
{
	return si5351_reg_find(&chip.dev, name);
}

static int init_chip(void)
{
	char s[32];
	unsigned i, w = 0;

	printf("  si5351_init, with the tap\n");
	memset(&chip.dev, 0, sizeof(chip.dev));
	tap_on();
	chip.init_r = si5351_init(&chip.dev, bus, opt.addr);
	tap_off();
	for (i = 0; i < tap_n(); i++) {
		const struct tap_entry *e = &tlog.e[i];

		if (!e->rx_len)
			w++;
		printf("    %s %u, %u bytes, %s\n", e->rx_len ? "read" : "WRITE",
		       e->tx[0], (unsigned)(e->rx_len ? e->rx_len : e->tx_len),
		       rstr(e->result, s, sizeof(s)));
	}
	chip.init_writes = w;
	chip.init_reads = tap_n() - w;
	printf("    init gives %s\n", rstr(chip.init_r, s, sizeof(s)));
	check("init: no write on the bus", w == 0 && tlog.count <= LOG_MAX);
	check("init: one read of register 0, one byte, nothing else",
	      tap_n() == 1 && tlog.e[0].addr == opt.addr &&
	      tlog.e[0].tx_len == 1 && tlog.e[0].tx[0] == C_STATUS &&
	      tlog.e[0].rx_len == 1);
	if (aborted)
		return 0;
	if (tap_n() == 1 && read_ok(&tlog.e[0], C_STATUS, 1)) {
		chip.init_status = tlog.e[0].rx[0];
		chip.init_status_read = 1;
	}

	if (chip.init_r == -EREMOTEIO || chip.init_r == -EIO ||
	    chip.init_r == -ENXIO) {
		chip.state = "absent";
		return 0;
	}
	if (chip.init_r == -EAGAIN) {
		chip.state = "initializing";
		printf("    register 0 is 0x%02X: SYS_INIT is 1\n", chip.init_status);
		return 0;
	}
	if (chip.init_r) {
		chip.state = "error";
		tap_dump("      ");
		return 0;
	}
	printf("    Device Status 0x%02X (bit 2 %u, REVID %u)\n", chip.init_status,
	       (unsigned)chip.init_status >> 2 & 1u,
	       (unsigned)chip.init_status & 3u);
	check("init: SYS_INIT 0 in what was read",
	      chip.init_status_read && (chip.init_status & 0x80) == 0);
	check("init fills the instance (address, bus)",
	      chip.dev.addr == opt.addr && chip.dev.bus == bus);
	return 1;
}

/*
 * Every register of the library's table: one read each, checked in the
 * tap as one transfer of one byte, and the value as the bus carried it;
 * the ones without LIVE twice.
 */
static void sweep(void)
{
	const struct si5351_reg *r;
	uint32_t a, b;
	int i, n, ra, rb, ok = 1, frames = 1, stable = 1, known = 1, read = 0;
	char s[32];

	n = si5351_reg_count(&chip.dev);
	for (i = 0; i < n && !aborted; i++) {
		r = si5351_reg_at(&chip.dev, i);
		if (!in_map(r->code) || r->size != 1) {
			printf("    %s %u: not in the program's map, not read\n",
			       r->name, r->code);
			known = 0;
			continue;
		}
		read++;
		a = b = 0;
		tap_on();
		ra = si5351_read_reg(&chip.dev, r, 0, &a);
		tap_off();
		if (aborted)
			break;
		if (!(tap_n() == 1 && read_ok(&tlog.e[0], r->code, 1) &&
		      tlog.e[0].rx[0] == a) && !(ra && tap_n() == 1)) {
			printf("    %s: frames:\n", r->name);
			tap_dump("      ");
			frames = 0;
		}
		printf("    %3u 0x%02X %-34s ", r->code, r->code, r->name);
		if (ra) {
			printf("%s\n", rstr(ra, s, sizeof(s)));
			ok = 0;
			continue;
		}
		printf("0x%02X\n", (unsigned)a);
		chip.have[r->code] = 1;
		chip.val[r->code] = (uint8_t)a;
		if (!(r->flags & SI5351_REG_LIVE)) {
			rb = si5351_read_reg(&chip.dev, r, 0, &b);
			if (aborted)
				break;
			if (rb || a != b) {
				printf("      second read: %s 0x%02X\n",
				       rstr(rb, s, sizeof(s)), (unsigned)b);
				stable = 0;
			}
		}
	}
	if (aborted)
		return;
	printf("    %d registers read\n", read);
	check("every descriptor is in the program's map, one byte", known);
	check("register layer: the 108 registers, no error", ok && read == 108);
	check("... each one transfer of one byte, the byte it returns", frames);
	check("... what does not change by itself reads the same twice", stable);
}

/* The frames of a frequency function: one 78-byte read from 15. */
static int burst_frames(void)
{
	return tap_n() == 1 && read_ok(&tlog.e[0], C_IMG, C_IMG_LEN);
}

/* A register file: the sweep, with 15-92 from the burst just seen. */
static void file_from_burst(uint8_t *r)
{
	memcpy(r, chip.val, 256);
	memcpy(r + C_IMG, tlog.e[0].rx, C_IMG_LEN);
}

/* What a library result must be, from the second decoder's result. */
static int expected_r(double g)
{
	return g == -1.0 ? -ERANGE : g == -2.0 ? -ENODATA : 0;
}

/*
 * get_pll_freq and get_output_freq: each one 78-byte read of 15 to 92,
 * whose bytes must be the sweep's, and the frequency as the second decoder
 * of test_si5351.c gives it from those bytes. Without -x and -c the
 * reference is 0: -ENODATA, or -ERANGE for what is reserved.
 */
static void frequencies(void)
{
	struct si5351_ref ref;
	uint8_t r[256];
	unsigned k;
	double g;
	float f;
	int rv, frames = 1, same = 1, values = 1;
	char s[32];

	ref.xtal_hz = (float)opt.xtal;
	ref.clkin_hz = (float)opt.clkin;
	printf("  frequencies (crystal %.0f Hz, CLKIN %.0f Hz; 0 = not given)\n",
	       opt.xtal, opt.clkin);
	for (k = 0; k < SI5351_PLLS + SI5351_OUTPUTS && !aborted; k++) {
		f = SENTF;
		tap_on();
		if (k < SI5351_PLLS)
			rv = si5351_get_pll_freq(&chip.dev, k, &ref, &f);
		else
			rv = si5351_get_output_freq(&chip.dev, k - SI5351_PLLS,
						    &ref, &f);
		tap_off();
		if (aborted)
			return;
		if (!burst_frames()) {
			tap_dump("      ");
			frames = 0;
			continue;
		}
		file_from_burst(r);
		if (memcmp(r + C_IMG, chip.val + C_IMG, C_IMG_LEN))
			same = 0;
		if (k < SI5351_PLLS) {
			g = ref_pll_hz(r, (int)k, (double)ref.xtal_hz,
				       (double)ref.clkin_hz);
			chip.pll_r[k] = rv;
			chip.pll_done[k] = 1;
			chip.pll_hz[k] = f;
			printf("    PLL%c: %s", k ? 'B' : 'A', rstr(rv, s, sizeof(s)));
		} else {
			g = ref_out_hz(r, (int)(k - SI5351_PLLS),
				       (double)ref.xtal_hz, (double)ref.clkin_hz);
			chip.out_r[k - SI5351_PLLS] = rv;
			chip.out_done[k - SI5351_PLLS] = 1;
			chip.out_hz[k - SI5351_PLLS] = f;
			printf("    CLK%u: %s", k - SI5351_PLLS, rstr(rv, s, sizeof(s)));
		}
		if (!rv)
			printf(", %.3f Hz", (double)f);
		printf("\n");
		if (rv != expected_r(g) || (rv == 0 && !near((double)f, g, 1e-6)) ||
		    (rv != 0 && f != SENTF)) {
			printf("      second decoder: %.3f\n", g);
			values = 0;
		}
	}
	if (aborted)
		return;
	chip.burst_ok = frames && same;
	check("get_pll_freq, get_output_freq: one 78-byte read from 15 each",
	      frames);
	check("... the 78 bytes are the 108-register sweep's (M5)", frames && same);
	check("... results as the second decoder gives them from those bytes",
	      frames && values);
}

/* read_status and get_output_enable, checked against the bus bytes. */
static void status_and_enables(void)
{
	unsigned k, en, u;
	int r, ok = 1, frames = 1;
	char s[32];

	tap_on();
	r = si5351_read_status(&chip.dev, &chip.st);
	tap_off();
	if (aborted)
		return;
	frames = tap_n() == 1 && read_ok(&tlog.e[0], C_STATUS, 1);
	u = frames ? tlog.e[0].rx[0] : 0u;
	printf("  read_status: %s", rstr(r, s, sizeof(s)));
	if (!r)
		printf(", SYS_INIT %u LOL_A %u LOL_B %u LOS_CLKIN %u LOS_XTAL %u REVID %u",
		       chip.st.sys_init, chip.st.lol_a, chip.st.lol_b,
		       chip.st.los_clkin, chip.st.los_xtal, chip.st.revid);
	printf("\n");
	chip.st_ok = r == 0;
	check("read_status: one read of register 0, the bits it carried",
	      r == 0 && frames && chip.st.sys_init == (u >> 7 & 1u) &&
	      chip.st.lol_b == (u >> 6 & 1u) && chip.st.lol_a == (u >> 5 & 1u) &&
	      chip.st.los_clkin == (u >> 4 & 1u) &&
	      chip.st.los_xtal == (u >> 3 & 1u) && chip.st.revid == (u & 3u));

	frames = 1;
	for (k = 0; k < SI5351_OUTPUTS && !aborted; k++) {
		en = SENT32;
		tap_on();
		r = si5351_get_output_enable(&chip.dev, k, &en);
		tap_off();
		if (aborted)
			return;
		if (!(tap_n() == 1 && read_ok(&tlog.e[0], C_OEB, 1))) {
			tap_dump("      ");
			frames = 0;
			continue;
		}
		u = tlog.e[0].rx[0];
		if (r || en != ((u >> k & 1u) ? 0u : 1u))
			ok = 0;
		chip.enabled[k] = en;
		chip.enabled_ok[k] = r == 0;
	}
	if (aborted)
		return;
	printf("  get_output_enable:");
	for (k = 0; k < SI5351_OUTPUTS; k++)
		printf(" CLK%u=%u", k, chip.enabled[k]);
	printf("\n");
	check("get_output_enable: one read of register 3 each, CLKx_OEB 0 = 1",
	      ok && frames);
}

struct worker {
	pthread_t th;
	unsigned clk;
	unsigned errors;
};

static void *worker_fn(void *arg)
{
	struct worker *wk = arg;
	struct si5351_status st;
	unsigned k, en;

	for (k = 0; k < ROUNDS && !aborted; k++) {
		if (si5351_read_status(&chip.dev, &st))
			wk->errors++;
		if (si5351_get_output_enable(&chip.dev, wk->clk, &en) ||
		    en != chip.enabled[wk->clk])
			wk->errors++;
	}
	return NULL;
}

/* Several threads on the same instance, each one with its own output. */
static void threads(void)
{
	struct worker wk[THREADS];
	sigset_t all, old;
	unsigned i, errors = 0, bad = 0;
	int started = 0;

	printf("  %u threads on the same instance, %u read_status and get_output_enable each\n",
	       THREADS, ROUNDS);
	sigfillset(&all);
	pthread_sigmask(SIG_BLOCK, &all, &old);
	tap_on();
	for (i = 0; i < THREADS; i++) {
		memset(&wk[i], 0, sizeof(wk[i]));
		wk[i].clk = i;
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
	for (i = 0; i < tap_n(); i++)
		if (!read_ok(&tlog.e[i], C_STATUS, 1) &&
		    !read_ok(&tlog.e[i], C_OEB, 1))
			bad++;
	check("threads: all started", started == THREADS);
	check("threads: no error, every enable as read before",
	      errors == 0);
	check("threads: tap saw every transaction, each a one-byte read of 0 or 3",
	      tlog.count == (unsigned)started * ROUNDS * 2 && bad == 0);
}

static void read_only_part(void)
{
	unsigned w0 = guard.writes;

	printf("  every register of the table (register layer)\n");
	sweep();
	if (!aborted)
		frequencies();
	if (!aborted)
		status_and_enables();
	if (!aborted)
		threads();
	chip.read_only_writes = guard.writes - w0;
	if (aborted)
		return;
	printf("    %u writes in the read-only part\n", chip.read_only_writes);
	check("read-only part: no write (guard)", chip.read_only_writes == 0);
}

/* --- level 2: Interrupt Status Mask with its own value ------------------- */

static void mask_after_abort(const struct si5351_reg *m)
{
	uint32_t v = 0;
	char s[32];

	chip.mask_after_r = si5351_read_reg(&chip.dev, m, 0, &v);
	chip.mask_after = (uint8_t)v;
	printf("    after the abort: register 2 was 0x%02X, reads %s 0x%02X\n",
	       chip.mask_before, rstr(chip.mask_after_r, s, sizeof(s)),
	       chip.mask_after);
	chip.write = "aborted";
}

static void mask_part(void)
{
	const struct si5351_reg *m = creg("INTERRUPT_STATUS_MASK");
	uint32_t raw = 0, back = 0;
	int r, rb, ok, done = 0;
	char s[32];

	printf("  INTERRUPT_STATUS_MASK (-m): written twice with the value it holds\n");
	chip.write = "error";
	tap_on();
	r = si5351_read_reg(&chip.dev, m, 0, &raw);
	tap_off();
	if (aborted)
		return;
	ok = tap_n() == 1 && read_ok(&tlog.e[0], C_MASK, 1);
	printf("    register 2: %s 0x%02X on the bus, 0x%02X in the sweep\n",
	       rstr(r, s, sizeof(s)), ok ? tlog.e[0].rx[0] : 0u,
	       chip.val[C_MASK]);
	check("register 2 read before writing it", r == 0 && ok);
	if (r || !ok)
		return;
	/* The value to write comes from the bus byte, not from the library. */
	chip.mask_read = 1;
	chip.mask_before = chip.mask_after = tlog.e[0].rx[0];
	if (!chip.have[C_MASK] || chip.val[C_MASK] != chip.mask_before) {
		printf("    register 2 changed since the sweep: NOT written\n");
		chip.write = "skipped_moving";
		return;
	}
	i2c_lock(bus);
	guard.val = chip.mask_before;
	guard.mode = G_SAME;
	i2c_unlock(bus);

	tap_on();
	r = si5351_write_reg(&chip.dev, m, 0, chip.mask_before);
	tap_off();
	tap_dump("      ");
	if (aborted) {
		mask_after_abort(m);
		return;
	}
	ok = tap_n() == 1 && write_ok(&tlog.e[0], C_MASK, chip.mask_before);
	rb = si5351_read_reg(&chip.dev, m, 0, &back);
	check("write_reg: one write of register 2 and its value, nothing else",
	      r == 0 && ok);
	check("... reads back the same", rb == 0 && back == chip.mask_before);
	done += r == 0 && ok && rb == 0 && back == chip.mask_before;
	chip.mask_after_r = rb;
	chip.mask_after = (uint8_t)back;
	if (!done) {
		printf("    write_reg failed: update_reg NOT run\n");
		guard_set(G_READ);
		return;
	}

	tap_on();
	r = si5351_update_reg(&chip.dev, m, 0, 0xff, chip.mask_before);
	tap_off();
	tap_dump("      ");
	if (aborted) {
		mask_after_abort(m);
		return;
	}
	ok = tap_n() == 2 && read_ok(&tlog.e[0], C_MASK, 1) &&
	     write_ok(&tlog.e[1], C_MASK, chip.mask_before) &&
	     pthread_equal(tlog.e[0].thread, tlog.e[1].thread);
	rb = si5351_read_reg(&chip.dev, m, 0, &back);
	check("update_reg: one read and one write of register 2, same value",
	      r == 0 && ok);
	check("... reads back the same", rb == 0 && back == chip.mask_before);
	done += r == 0 && ok && rb == 0 && back == chip.mask_before;
	chip.mask_after_r = rb;
	chip.mask_after = (uint8_t)back;
	guard_set(G_READ);
	chip.write = done == 2 ? "tested" : "error";
}

/* --- run ----------------------------------------------------------------- */

static void run_chip(void)
{
	int f0 = failures;

	printf("\nChip at 0x%02X\n", opt.addr);
	chip.state = "error";
	chip.write = "skipped";
	i2c_lock(bus);
	guard.addr = opt.addr;
	guard.mode = G_READ;
	i2c_unlock(bus);
	if (!init_chip())
		goto out;
	chip.state = "ok";
	read_only_part();
	/* What writes runs only after a clean read-only part. */
	if (opt.level == LEVEL_MASK && !aborted && failures) {
		printf("\n  the read-only part failed: -m NOT run\n");
		chip.write = "not_run";
	} else if (opt.level == LEVEL_MASK && !aborted) {
		mask_part();
	}
out:
	if (aborted)
		chip.state = "aborted";
	chip.failed = failures - f0;
}

static void print_reg(const char *key, unsigned code)
{
	if (chip.have[code])
		printf(" %s=0x%02X", key, chip.val[code]);
	else
		printf(" %s=NOT_READ", key);
}

/* 1 if registers code to code + n - 1 were all read in the sweep. */
static int have_range(unsigned code, unsigned n)
{
	unsigned i;

	for (i = 0; i < n; i++)
		if (!chip.have[code + i])
			return 0;
	return 1;
}

static void print_hz(const char *key, int done, int r, float hz)
{
	char s[32];

	if (!done)
		printf(" %s=NOT_READ", key);
	else if (r)
		printf(" %s=%s", key, sstr(r, s, sizeof(s)));
	else
		printf(" %s=%.3f", key, (double)hz);
}

/* The divider of Multisynth x from the sweep, for SUMMARY. */
static void print_divider(unsigned x)
{
	uint32_t p1, p2, p3;
	const uint8_t *b;

	if (x >= 6) {
		print_reg("ms_p1", 90 + x - 6);
		return;
	}
	if (!have_range(42 + 8 * x, 8)) {
		printf(" ms_p1=NOT_READ ms_p2=NOT_READ ms_p3=NOT_READ divby4=NOT_READ");
		return;
	}
	b = &chip.val[42 + 8 * x];
	fmt_params_get(b, &p1, &p2, &p3);
	printf(" ms_p1=%u ms_p2=%u ms_p3=%u divby4=%u", p1, p2, p3,
	       (unsigned)b[2] >> 2 & 3u);
}

static void summary(void)
{
	static const char *const srcs[4] = { "xtal", "clkin", "ms0_or_ms4", "own" };
	static const char *const idrv[4] = { "2mA", "4mA", "6mA", "8mA" };
	uint32_t p1, p2, p3;
	unsigned k, c, v;
	char s[32];

	printf("SUMMARY addr=0x%02X state=%s", opt.addr, chip.state);
	if (chip.init_r)
		printf(" errno=%s", sstr(chip.init_r, s, sizeof(s)));
	if (chip.init_status_read)
		printf(" device_status=0x%02X bit2=%u revid=%u", chip.init_status,
		       (unsigned)chip.init_status >> 2 & 1u,
		       (unsigned)chip.init_status & 3u);
	else
		printf(" device_status=NOT_READ");
	printf(" init_reads=%u init_writes=%u", chip.init_reads, chip.init_writes);
	if (!strcmp(chip.state, "ok") || !strcmp(chip.state, "aborted"))
		printf(" read_only_writes=%u", chip.read_only_writes);
	printf(" level=%s write=%s failed=%d\n", level_names[opt.level],
	       chip.write, chip.failed);
	if (!chip.dev.magic)
		return;

	if (chip.st_ok)
		printf("SUMMARY status sys_init=%u lol_a=%u lol_b=%u los_clkin=%u los_xtal=%u revid=%u\n",
		       chip.st.sys_init, chip.st.lol_a, chip.st.lol_b,
		       chip.st.los_clkin, chip.st.los_xtal, chip.st.revid);
	printf("SUMMARY config");
	print_reg("sticky", C_STICKY);
	print_reg("mask", C_MASK);
	print_reg("oeb", C_OEB);
	print_reg("oeb_mask", C_OEB_MASK);
	print_reg("pll_input_source", C_SOURCE);
	if (chip.have[C_SOURCE]) {
		v = (unsigned)chip.val[C_SOURCE];
		printf(" clkin_div=%u plla_src=%s pllb_src=%s", 1u << (v >> 6),
		       v & 4u ? "clkin" : "xtal", v & 8u ? "clkin" : "xtal");
	}
	print_reg("disable_state_3_0", C_DIS30);
	print_reg("disable_state_7_4", C_DIS74);
	print_reg("pll_reset", C_RESET);
	print_reg("xtal_cl", C_XTAL_CL);
	print_reg("fanout", C_FANOUT);
	printf(" burst=%s\n", chip.burst_ok ? "same" : "DIFFERS_OR_NOT_READ");

	for (k = 0; k < SI5351_PLLS; k++) {
		printf("SUMMARY pll%c", k ? 'b' : 'a');
		if (have_range(26 + 8 * k, 8)) {
			fmt_params_get(&chip.val[26 + 8 * k], &p1, &p2, &p3);
			printf(" p1=%u p2=%u p3=%u", p1, p2, p3);
		} else {
			printf(" p1=NOT_READ p2=NOT_READ p3=NOT_READ");
		}
		if (chip.have[22 + k])
			printf(" fb_int=%u", (unsigned)chip.val[22 + k] >> 6 & 1u);
		else
			printf(" fb_int=NOT_READ");
		print_hz("hz", chip.pll_done[k], chip.pll_r[k], chip.pll_hz[k]);
		printf("\n");
	}
	for (k = 0; k < SI5351_OUTPUTS; k++) {
		c = (unsigned)chip.val[C_CONTROL + k];
		printf("SUMMARY clk%u", k);
		if (chip.have[C_CONTROL + k]) {
			printf(" control=0x%02X pdn=%u", c, c >> 7 & 1u);
			if (k < 6)
				printf(" ms_int=%u", c >> 6 & 1u);
			printf(" ms_src=%s inv=%u src=%s idrv=%s",
			       c & 0x20u ? "pllb" : "plla", c >> 4 & 1u,
			       srcs[c >> 2 & 3u], idrv[c & 3u]);
		} else {
			printf(" control=NOT_READ");
		}
		if (chip.enabled_ok[k])
			printf(" enabled=%u", chip.enabled[k]);
		else
			printf(" enabled=NOT_READ");
		v = k < 6 ? 44 + 8 * k : 92;
		if (chip.have[v])
			printf(" rdiv=%u", k < 6 ? (unsigned)chip.val[v] >> 4 & 7u :
			       (unsigned)chip.val[v] >> (k == 6 ? 0u : 4u) & 7u);
		else
			printf(" rdiv=NOT_READ");
		print_divider(k);
		if (k < 6 && chip.have[165 + k])
			printf(" phoff=%u", (unsigned)chip.val[165 + k] & 0x7fu);
		else if (k < 6)
			printf(" phoff=NOT_READ");
		print_hz("hz", chip.out_done[k], chip.out_r[k], chip.out_hz[k]);
		printf("\n");
	}
	if (chip.mask_read) {
		printf("SUMMARY write register=2 before=0x%02X", chip.mask_before);
		if (chip.mask_after_r)
			printf(" after=%s\n", sstr(chip.mask_after_r, s, sizeof(s)));
		else
			printf(" after=0x%02X\n", chip.mask_after);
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
	printf("usage: %s -b bus [-a addr] [-x hz] [-c hz] [-m]\n"
	       "  -b bus    /dev/i2c-<bus>. Required\n"
	       "  -a addr   chip address, hex: 60 or 61. Default %x\n"
	       "  -x hz     frequency of the crystal (or the clock on XA), for\n"
	       "            the frequencies in SUMMARY. Default: not given\n"
	       "  -c hz     frequency on CLKIN (Si5351C). Default: not given\n"
	       "  (none)    reads only\n"
	       "  -m        also WRITES Interrupt Status Mask (register 2)\n"
	       "            with the value it already holds, twice\n",
	       argv0, ADDR_DEFAULT);
}

static int parse_hz(const char *s, double *hz)
{
	char *end;
	double v = strtod(s, &end);

	if (*end || end == s || !(v >= 1.0 && v <= 1e9))
		return -1;
	*hz = v;
	return 0;
}

static int parse(int argc, char **argv)
{
	unsigned long v;
	char *end;
	int c, addrs = 0;

	opt.bus = -1;
	opt.addr = ADDR_DEFAULT;
	while ((c = getopt(argc, argv, "b:a:x:c:mh")) != -1) {
		switch (c) {
		case 'b':
			v = strtoul(optarg, &end, 10);
			if (*end || end == optarg || v > 99 || opt.bus >= 0)
				return -1;
			opt.bus = (int)v;
			break;
		case 'a':
			v = strtoul(optarg, &end, 16);
			/* Only the datasheet's: init cannot identify the chip. */
			if (*end || end == optarg || (v != 0x60 && v != 0x61) ||
			    addrs++)
				return -1;
			opt.addr = (unsigned)v;
			break;
		case 'x':
			if (parse_hz(optarg, &opt.xtal))
				return -1;
			break;
		case 'c':
			if (parse_hz(optarg, &opt.clkin))
				return -1;
			break;
		case 'm':
			opt.level = LEVEL_MASK;
			break;
		default:
			return -1;
		}
	}
	return optind != argc || opt.bus < 0 ? -1 : 0;
}

/* Descriptor 0 on /dev/null: see test/test_si5351.c. */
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
	printf("si5351_check %s (i2c %s)\n", si5351_version(), i2c_version());
	if (parse(argc, argv)) {
		usage(argv[0]);
		printf("\nRESULT: FAIL (bad options)\n");
		return 1;
	}
	printf("options: bus %d, address 0x%02X, crystal %.0f Hz, CLKIN %.0f Hz, level %s (%s)\n",
	       opt.bus, opt.addr, opt.xtal, opt.clkin, level_names[opt.level],
	       opt.level == LEVEL_READ ? "no writes" :
	       "WRITES register 2 with its own value");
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

	snprintf(path, sizeof(path), "/dev/i2c-%d", opt.bus);
	printf("\nBus %s\n", path);
	r = i2c_open(path, &bus);
	if (r) {
		printf("  i2c_open: %s%s\n", rstr(r, s, sizeof(s)),
		       r == -EACCES ? " (run it as root)" : "");
		printf("SUMMARY bus=%d open=%s chips_tested=0\n", opt.bus,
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
	printf("SUMMARY bus=%d open=ok chips_tested=%d\n", opt.bus, tested);

	if (aborted) {
		printf("\nABORTED: %s\n", abort_why);
		printf("\nRESULT: FAIL (aborted: unexpected transaction; nothing more was done, %d failed)\n",
		       failures);
		return 1;
	}
	if (!tested) {
		printf("\nRESULT: FAIL (nothing tested: no Si5351 at 0x%02X, %d failed)\n",
		       opt.addr, failures);
		return 1;
	}
	printf("\nRESULT: %s (%d failed, level %s)\n", failures ? "FAIL" : "PASS",
	       failures, level_names[opt.level]);
	return failures ? 1 : 0;
}
