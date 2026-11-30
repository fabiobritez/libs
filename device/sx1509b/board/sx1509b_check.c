/*
 * sx1509b_check - board test of the sx1509b library.
 *
 * Levels, one per run (LEEME.md, "Prueba en la placa", has the exact list
 * of what each one emits):
 * - no option: reads only, and never a register that clears when read
 *   (RegDataB, RegDataA, RegKeyData2), nor the test registers; the guard
 *   checks it;
 * - -l: also reads the level of the 16 lines (RegDataB and RegDataA),
 *   which clears the pending interrupts;
 * - -s (one chip): also writes RegDirB/A and RegPullUpB/A, each with the
 *   value it already holds (write_reg, update_reg, set_direction);
 * -l and -s run only if the read-only part had no failure. No option
 * writes the outputs (RegData), the reset, the clock, the oscillator,
 * RegMisc, the LED driver, the keypad or the level shifter.
 *
 * After the guard aborts, the program makes no library call; the only
 * transfers left are, in -s, four reads (RegPullUpB/A, RegDirB/A), to show
 * how they were left. The library call in progress finishes, and so does the
 * one each other thread of the thread test has started.
 *
 * Every call with invalid arguments goes to an instance whose bus is not
 * an open adapter (test/test_sx1509b.c): safety never depends on the code
 * under test.
 *
 * Exit status 0 if every check passed, 1 otherwise. Lines ending in "ok" or
 * "FAIL" are checks; the rest is a report. SUMMARY lines have a fixed
 * format for grep. A 16-bit value has line n (IOn) in bit n.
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
#include "sx1509b.h"

static int failures;

static void check(const char *name, int ok)
{
	printf("  %-62s %s\n", name, ok ? "ok" : "FAIL");
	if (!ok)
		failures++;
}

/* The PC tests: same table, mapping and argument checks, this compiler. */
#define SX1509B_PURE_ONLY
#include "../test/test_sx1509b.c"

#define CHIPS_MAX 4
#define CUTOFF 3
#define ROUNDS 100
#define LOG_MAX 4096
#define ARG_TIMEOUT_S 20
#define THREADS 3

/* REGISTROS.md section 3, typed here and not taken from the library. */
#define C_INPUT_DISABLE_B 0x00
#define C_LONG_SLEW_B 0x02
#define C_LOW_DRIVE_B 0x04
#define C_PULL_UP_B 0x06
#define C_PULL_UP_A 0x07
#define C_PULL_DOWN_B 0x08
#define C_OPEN_DRAIN_B 0x0a
#define C_POLARITY_B 0x0c
#define C_DIR_B 0x0e
#define C_DIR_A 0x0f
#define C_DATA_B 0x10
#define C_DATA_A 0x11
#define C_INT_MASK_B 0x12
#define C_SENSE_HIGH_B 0x14
#define C_INT_SOURCE_B 0x18
#define C_EVENT_B 0x1a
#define C_SHIFTER_1 0x1c
#define C_SHIFTER_2 0x1d
#define C_CLOCK 0x1e
#define C_MISC 0x1f
#define C_LED_ENABLE_B 0x20
#define C_DEBOUNCE_CONFIG 0x22
#define C_DEBOUNCE_B 0x23
#define C_KEY_CONFIG_1 0x25
#define C_KEY_CONFIG_2 0x26
#define C_KEY_DATA_1 0x27
#define C_KEY_DATA_2 0x28
#define C_HIGH_INPUT_B 0x69
#define C_RESET 0x7d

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
#define LEVEL_LINES 1
#define LEVEL_SAME 2

static const char *const level_names[3] = {
	"read_only", "read_lines", "write_same"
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

/* --- the program's own register map -------------------------------------- */

/* Read by level 1: the map but the registers that clear and the tests. */
static int own_safe(unsigned code)
{
	return code <= 0x0f || (code >= 0x12 && code <= 0x27) ||
	       (code >= 0x29 && code <= 0x6a) || code == C_RESET;
}

/* Never read by level 1: RegDataB/A, RegKeyData2, RegTest1/2. */
static int own_skipped(unsigned code)
{
	return code == C_DATA_B || code == C_DATA_A || code == C_KEY_DATA_2 ||
	       code == 0x7e || code == 0x7f;
}

/* Registers that change by themselves (REGISTROS.md section 3, VIVO). */
static int own_live(unsigned code)
{
	return (code >= C_INT_SOURCE_B && code <= 0x1b) || code == C_KEY_DATA_1;
}

static unsigned own_join(uint8_t b, uint8_t a)
{
	return (unsigned)b << 8 | a;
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
 * every transaction, whatever the library under test does. Reads: one
 * byte with the register byte, at an address of the run, of a register of
 * own_safe(); RegDataB/A only in -l, at the chip under test, within
 * a budget. Writes: in -s, RegDirB/A and RegPullUpB/A of the chip under
 * test with exactly the value read. Anything else stops the whole run.
 */
#define G_READ 0
#define G_LINES 1	/* also data_left reads of RegDataB/A */
#define G_SAME 2	/* also the four registers, same value */

static struct {
	int mode;
	unsigned addr;
	unsigned data_left;
	uint8_t same[4];	/* RegPullUpB, RegPullUpA, RegDirB, RegDirA */
	unsigned writes;	/* every write transaction seen */
} guard;

static volatile sig_atomic_t aborted;
static char abort_why[160];
static unsigned after_abort;

static int listed(unsigned addr)
{
	unsigned i;

	for (i = 0; i < opt.n_addrs; i++)
		if (opt.addrs[i] == addr)
			return 1;
	return 0;
}

static int same_index(unsigned code)
{
	switch (code) {
	case C_PULL_UP_B:
		return 0;
	case C_PULL_UP_A:
		return 1;
	case C_DIR_B:
		return 2;
	case C_DIR_A:
		return 3;
	}
	return -1;
}

static int read_allowed(unsigned addr, const uint8_t *tx, size_t tx_len,
			size_t rx_len)
{
	if (!listed(addr) || tx_len != 1 || rx_len != 1)
		return 0;
	if (own_safe(tx[0]))
		return 1;
	if ((tx[0] == C_DATA_B || tx[0] == C_DATA_A) && addr == guard.addr &&
	    guard.mode == G_LINES &&
	    guard.data_left) {
		guard.data_left--;
		return 1;
	}
	return 0;
}

static int write_allowed(unsigned addr, const uint8_t *tx, size_t tx_len)
{
	int i;

	if (addr != guard.addr || tx_len != 2)
		return 0;
	if (guard.mode == G_SAME) {
		i = same_index(tx[0]);
		return i >= 0 && tx[1] == guard.same[i];
	}
	return 0;
}

static void guard_check(unsigned addr, const uint8_t *tx, size_t tx_len,
			size_t rx_len)
{
	size_t k;
	int len;

	if (!rx_len)
		guard.writes++;
	if (aborted) {
		after_abort++;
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
	if (len > 0 && (size_t)len < sizeof(abort_why) - 16)
		snprintf(abort_why + len, sizeof(abort_why) - (size_t)len,
			 ", rx %u", (unsigned)rx_len);
	aborted = 1;
	stop = 1;
}

static void guard_mode(int mode, unsigned data_left)
{
	i2c_lock(bus);
	guard.mode = mode;
	guard.data_left = data_left;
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

/* Entry i is a successful one-byte read of code at addr. */
static int read_ok(unsigned i, unsigned addr, unsigned code)
{
	const struct tap_entry *e = &tlog.e[i];

	return i < tap_n() && e->addr == addr && !e->result && e->tx_len == 1 &&
	       e->tx[0] == code && e->rx_len == 1 && !e->rx_null;
}

/* Entry i writes exactly code = val at addr. */
static int write_ok(unsigned i, unsigned addr, unsigned code, unsigned val)
{
	const struct tap_entry *e = &tlog.e[i];

	return i < tap_n() && e->addr == addr && !e->result && e->rx_len == 0 &&
	       e->tx_len == 2 && e->tx[0] == code && e->tx[1] == val;
}

/* Entries i and i + 1: code_b, then code_b + 1, same thread; *v joined. */
static int pair_ok(unsigned i, unsigned addr, unsigned code_b, unsigned *v)
{
	if (!read_ok(i, addr, code_b) || !read_ok(i + 1, addr, code_b + 1) ||
	    !pthread_equal(tlog.e[i].thread, tlog.e[i + 1].thread))
		return 0;
	*v = own_join(tlog.e[i].rx[0], tlog.e[i + 1].rx[0]);
	return 1;
}

/* --- the chip ------------------------------------------------------------ */

struct chip {
	unsigned addr;
	struct sx1509b dev;
	const char *state;
	int init_r;
	unsigned init_reads, init_writes;
	int reset_read;
	uint8_t reset_val;
	unsigned read_only_writes;
	int swept;
	int have[0x80];
	uint8_t val[0x80];
	int unused_zero;
	int outputs_ok;
	unsigned outputs;
	const char *lines, *same, *out;
	int levels_ok;
	unsigned levels;
	uint8_t data_b, data_a;
	int int_after_ok;
	unsigned int_after;
	int same_done;
	unsigned dir_before, dir_after, pu_before, pu_after;
	int after_r;
	int failed;
};

static struct chip chips[CHIPS_MAX];

static const struct sx1509b_reg *creg(struct chip *c, const char *name)
{
	return sx1509b_reg_find(&c->dev, name);
}

/* Bank B at code, bank A at code + 1, as read in the sweep. */
static unsigned pair(const struct chip *c, unsigned code)
{
	return own_join(c->val[code], c->val[code + 1]);
}

static int init_chip(struct chip *c)
{
	char s[32];
	unsigned i, w = 0, other = 0;

	printf("  sx1509b_init, with the tap\n");
	memset(&c->dev, 0, sizeof(c->dev));
	tap_on();
	c->init_r = sx1509b_init(&c->dev, bus, c->addr);
	tap_off();
	tap_dump("    ");
	for (i = 0; i < tap_n(); i++) {
		const struct tap_entry *e = &tlog.e[i];

		if (is_write(e))
			w++;
		else if (e->tx_len != 1 || e->rx_len != 1 || e->tx[0] != C_RESET)
			other++;
	}
	c->init_writes = w;
	c->init_reads = tap_n() - w;
	if (tap_n() >= 1 && read_ok(0, c->addr, C_RESET)) {
		c->reset_read = 1;
		c->reset_val = tlog.e[0].rx[0];
	}
	printf("    init gives %s\n", rstr(c->init_r, s, sizeof(s)));
	check("init: no write on the bus", w == 0);
	check("init: one read of RegReset (0x7D), one byte, nothing else",
	      tap_n() == 1 && other == 0);
	if (aborted) {
		c->state = "aborted";
		return 0;
	}
	if (c->init_r == -EREMOTEIO || c->init_r == -EIO || c->init_r == -ENXIO) {
		c->state = "absent";
		return 0;
	}
	if (c->init_r == -ENODEV) {
		c->state = "not_sx1509b";
		printf("    something answered, and RegReset did not read 0\n");
		return 0;
	}
	if (c->init_r) {
		c->state = "error";
		check("init: no error but a NACK or -ENODEV", 0);
		return 0;
	}
	check("init: RegReset read 0x00", c->reset_read && c->reset_val == 0);
	check("init fills the instance (address, bus)",
	      c->dev.addr == c->addr && c->dev.bus == bus && c->dev.magic);
	return 1;
}

/* --- level 1: every register that does not clear, decoded ---------------- */

/* What the sweep read, 16 registers a row; "--" was not read. */
static void dump(const struct chip *c)
{
	unsigned row, k;

	printf("    registers as read (hex):\n");
	printf("          00 01 02 03 04 05 06 07 08 09 0A 0B 0C 0D 0E 0F\n");
	for (row = 0; row < 0x80; row += 0x10) {
		if (row == 0x70) {
			printf("    0x70: ... 7D=");
			if (c->have[C_RESET])
				printf("%02X\n", c->val[C_RESET]);
			else
				printf("--\n");
			continue;
		}
		printf("    0x%02X:", row);
		for (k = row; k < row + 0x10; k++) {
			if (c->have[k])
				printf(" %02X", c->val[k]);
			else
				printf(" --");
		}
		printf("\n");
	}
}

/*
 * Every descriptor of the library's table that own_safe() allows: one
 * read each, checked in the tap as one transfer of one byte; the ones that
 * do not change by themselves twice.
 */
static void sweep(struct chip *c)
{
	const struct sx1509b_reg *r;
	uint32_t a, b;
	int i, n, ra, rb, ok = 1, frames = 1, stable = 1, known = 1, read = 0;
	char s[32];

	n = sx1509b_reg_count(&c->dev);
	for (i = 0; i < n && !stop; i++) {
		r = sx1509b_reg_at(&c->dev, i);
		if (!r || r->code >= 0x80 || r->size != 1) {
			known = 0;
			continue;
		}
		if (!own_safe(r->code)) {
			if (!own_skipped(r->code)) {
				printf("    %s 0x%02X: not in the program's map, not read\n",
				       r->name, r->code);
				known = 0;
			}
			continue;
		}
		read++;
		a = b = 0;
		tap_on();
		ra = sx1509b_read_reg(&c->dev, r, 0, &a);
		tap_off();
		if (stop)
			break;
		if (!(tap_n() == 1 && read_ok(0, c->addr, r->code) &&
		      (ra || tlog.e[0].rx[0] == a))) {
			printf("    %s: frames:\n", r->name);
			tap_dump("      ");
			frames = 0;
		}
		if (ra) {
			printf("    %s 0x%02X: %s\n", r->name, r->code,
			       rstr(ra, s, sizeof(s)));
			ok = 0;
			continue;
		}
		c->have[r->code] = 1;
		c->val[r->code] = (uint8_t)a;
		if (!own_live(r->code)) {
			rb = sx1509b_read_reg(&c->dev, r, 0, &b);
			if (stop)
				break;
			if (rb || a != b) {
				printf("      second read: %s 0x%02X\n",
				       rstr(rb, s, sizeof(s)), (unsigned)b);
				stable = 0;
			}
		}
	}
	if (stop)
		return;
	dump(c);
	printf("    %d registers read; RegDataB, RegDataA, RegKeyData2, RegTest1, RegTest2 NOT read\n",
	       read);
	check("every descriptor is in the program's map", known && n == 110);
	check("register layer: the 105 registers without a read effect, no error",
	      ok && read == 105);
	check("... each one transfer: its register byte, then one byte", frames);
	check("... what does not change by itself reads the same twice", stable);
	c->swept = ok && read == 105;
}

static const char *bit_name(unsigned v, unsigned n, const char *one,
			    const char *zero)
{
	return v >> n & 1u ? one : zero;
}

/* One row per line, from the sweep. */
static void print_lines(struct chip *c)
{
	unsigned n, dir = pair(c, C_DIR_B), pu = pair(c, C_PULL_UP_B),
		 pd = pair(c, C_PULL_DOWN_B), od = pair(c, C_OPEN_DRAIN_B),
		 pol = pair(c, C_POLARITY_B), led = pair(c, C_LED_ENABLE_B),
		 ind = pair(c, C_INPUT_DISABLE_B), hi = pair(c, C_HIGH_INPUT_B);

	printf("  per line (RegDir, RegPullUp, RegPullDown, RegOpenDrain, RegPolarity,\n"
	       "  RegLEDDriverEnable, RegInputDisable, RegHighInput)\n");
	printf("    line  bank bit  direction pull_up pull_down open_drain polarity led_driver input_off high_input\n");
	for (n = 0; n < SX1509B_LINES; n++)
		printf("    IO%-3u %s    %u    %-9s %-7s %-9s %-10s %-8s %-10s %-9s %s\n",
		       n, n < 8 ? "A" : "B", n % 8,
		       bit_name(dir, n, "input", "OUTPUT"),
		       bit_name(pu, n, "yes", "no"), bit_name(pd, n, "yes", "no"),
		       bit_name(od, n, "yes", "no"),
		       bit_name(pol, n, "inverted", "normal"),
		       bit_name(led, n, "ON", "off"), bit_name(ind, n, "yes", "no"),
		       bit_name(hi, n, "yes", "no"));
	if (pu & pd)
		printf("    note: lines 0x%04X have pull-up and pull-down at once (not specified)\n",
		       pu & pd);
}

static void print_chip_settings(struct chip *c)
{
	uint8_t clk = c->val[C_CLOCK], misc = c->val[C_MISC];
	uint8_t k2 = c->val[C_KEY_CONFIG_2];

	printf("  chip settings\n");
	printf("    RegClock 0x%02X: oscillator %s, OSCIO %s (b[3:0] %u)\n",
	       clk, (clk >> 5 & 3u) == 0 ? "off" : (clk >> 5 & 3u) == 1 ?
	       "external (OSCIN)" : (clk >> 5 & 3u) == 2 ? "internal 2 MHz" :
	       "reserved 11", clk >> 4 & 1u ? "output" : "input", clk & 0xfu);
	printf("    RegMisc 0x%02X: ClkX %u, NRESET %s, auto-increment %s, reading RegData %s\n",
	       misc, misc >> 4 & 7u,
	       misc >> 2 & 1u ? "resets the LED counters only" : "as POR",
	       misc >> 1 & 1u ? "off" : "on",
	       misc & 1u ? "does not clear interrupts" :
	       "CLEARS the pending interrupts");
	printf("    keypad: %s (RegKeyConfig2 0x%02X); level shifter 0x%02X 0x%02X; debounce 0x%02X\n",
	       k2 >> 3 & 7u ? "SCANNING" : "off", k2, c->val[C_SHIFTER_1],
	       c->val[C_SHIFTER_2], c->val[C_DEBOUNCE_CONFIG]);
	printf("    interrupts: mask 0x%04X, source 0x%04X, events 0x%04X; RegKeyData1 0x%02X\n",
	       pair(c, C_INT_MASK_B), pair(c, C_INT_SOURCE_B), pair(c, C_EVENT_B),
	       c->val[C_KEY_DATA_1]);
}

/*
 * REGISTROS.md M3: the bits the datasheet calls unused, as read. The LED
 * registers from 0x29, per line: TOn, IOn, Off, and TRise, TFall on the
 * lines with fading (IO4-IO7, IO12-IO15); b7-5 unused in the times.
 */
static void unused_bits(struct chip *c)
{
	unsigned n, code = 0x29, bad = 0;

	if (c->val[C_CLOCK] & 0x80u || c->val[C_DEBOUNCE_CONFIG] & 0xf8u ||
	    c->val[C_KEY_CONFIG_1] & 0x88u || c->val[C_KEY_CONFIG_2] & 0xc0u)
		bad++;
	for (n = 0; n < SX1509B_LINES; n++) {
		if (c->val[code] & 0xe0u)
			bad++;
		if (n % 8 >= 4) {
			if ((c->val[code + 3] | c->val[code + 4]) & 0xe0u)
				bad++;
			code += 5;
		} else {
			code += 3;
		}
	}
	c->unused_zero = bad == 0 && code == 0x69;
	printf("    unused bits (RegClock b7, RegDebounceConfig b7-3, RegKeyConfig1 b7 b3,\n"
	       "    RegKeyConfig2 b7-6, LED times b7-5): %s\n",
	       c->unused_zero ? "all 0" : "SOME SET (a report, not a failure)");
}

/* get_direction: RegDirB then RegDirA, the outputs as the sweep read them. */
static void direction(struct chip *c)
{
	unsigned out = 0x5a5a, v = 0;
	char s[32];
	int r, ok;

	tap_on();
	r = sx1509b_get_direction(&c->dev, &out);
	tap_off();
	tap_dump("    ");
	if (stop)
		return;
	ok = tap_n() == 2 && pair_ok(0, c->addr, C_DIR_B, &v);
	printf("    get_direction: %s, outputs 0x%04X\n", rstr(r, s, sizeof(s)),
	       out);
	check("get_direction: reads RegDirB, then RegDirA, nothing else",
	      r == 0 && ok);
	check("... outputs are the lines with a 0 in RegDir, bit n = IOn",
	      r == 0 && ok && out == (~v & 0xffffu) &&
	      v == pair(c, C_DIR_B));
	if (r == 0 && ok) {
		c->outputs_ok = 1;
		c->outputs = out;
	}
}

struct worker {
	pthread_t th;
	struct chip *c;
	unsigned errors, mismatches;
};

/* get_direction (two reads in one hold) and a RegPullUpB read, per round. */
static void *worker_fn(void *arg)
{
	struct worker *wk = arg;
	const struct sx1509b_reg *pu = creg(wk->c, "REG_PULL_UP_B");
	uint32_t v;
	unsigned k, out;

	for (k = 0; k < ROUNDS && !stop; k++) {
		if (sx1509b_get_direction(&wk->c->dev, &out))
			wk->errors++;
		else if (out != wk->c->outputs)
			wk->mismatches++;
		if (stop)
			break;
		if (sx1509b_read_reg(&wk->c->dev, pu, 0, &v))
			wk->errors++;
		else if (v != wk->c->val[C_PULL_UP_B])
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

	printf("  %d threads on the same instance, %d rounds each of get_direction and a RegPullUpB read\n",
	       THREADS, ROUNDS);
	sigfillset(&all);
	pthread_sigmask(SIG_BLOCK, &all, &old);
	tap_on();
	for (i = 0; i < THREADS; i++) {
		memset(&wk[i], 0, sizeof(wk[i]));
		wk[i].c = c;
		if (pthread_create(&wk[i].th, NULL, worker_fn, &wk[i]))
			break;
		started++;
	}
	pthread_sigmask(SIG_SETMASK, &old, NULL);
	for (i = 0; i < (unsigned)started; i++)
		pthread_join(wk[i].th, NULL);
	tap_off();
	if (stop)
		return;

	for (i = 0; i < (unsigned)started; i++) {
		errors += wk[i].errors;
		mismatches += wk[i].mismatches;
	}
	/* Each RegDirA read right after the RegDirB read of its own thread. */
	for (i = 0; i < tap_n(); i++) {
		const struct tap_entry *e = &tlog.e[i];

		if (i > 0 && !pthread_equal(e->thread, tlog.e[i - 1].thread))
			switches++;
		if (read_ok(i, c->addr, C_DIR_B) &&
		    !(read_ok(i + 1, c->addr, C_DIR_A) &&
		      pthread_equal(tlog.e[i + 1].thread, e->thread)))
			bad++;
		if (read_ok(i, c->addr, C_DIR_A) &&
		    !(i > 0 && read_ok(i - 1, c->addr, C_DIR_B) &&
		      pthread_equal(tlog.e[i - 1].thread, e->thread)))
			bad++;
	}
	printf("    %d threads started, %u transactions, %u thread switches\n",
	       started, tap_n(), switches);
	check("threads: all started", started == THREADS);
	check("threads: no error", errors == 0);
	check("threads: every value is the one read before", mismatches == 0);
	check("threads: tap saw every transaction",
	      tlog.count == (unsigned)started * ROUNDS * 3);
	check("threads: each RegDirA read right after its own RegDirB read",
	      bad == 0);
}

static void read_only_part(struct chip *c)
{
	unsigned w0 = guard.writes;

	printf("  every register but RegDataB/A, RegKeyData2, RegTest1/2 (register layer)\n");
	sweep(c);
	if (!stop && c->swept) {
		print_lines(c);
		print_chip_settings(c);
		unused_bits(c);
		printf("  direction (functional layer)\n");
		direction(c);
	}
	if (!stop && c->outputs_ok)
		threads(c);
	c->read_only_writes = guard.writes - w0;
	if (stop)
		return;
	printf("    %u writes in the read-only part\n", c->read_only_writes);
	check("read-only part: no write, no read that clears (guard)",
	      c->read_only_writes == 0);
}

/* --- level 2: the levels of the 16 lines --------------------------------- */

static void print_levels(struct chip *c, unsigned levels)
{
	unsigned n;

	printf("    line  direction level\n");
	for (n = 0; n < SX1509B_LINES; n++) {
		printf("    IO%-3u %-9s %u", n,
		       c->outputs_ok ? bit_name(c->outputs, n, "OUTPUT", "input") : "?",
		       levels >> n & 1u);
		printf("\n");
	}
}

static void lines_part(struct chip *c)
{
	uint32_t b = 0, a = 0;
	unsigned v = 0, lv = 0x5a5a;
	char s[32];
	int r, rr = -EINTR, ok, f0 = failures;

	printf("  levels of the 16 lines (-l): read_lines, then read_reg of RegDataB and RegDataA\n");
	guard_mode(G_LINES, 4);
	tap_on();
	r = sx1509b_read_lines(&c->dev, &lv);
	tap_off();
	tap_dump("    ");
	if (stop)
		goto out;
	ok = tap_n() == 2 && pair_ok(0, c->addr, C_DATA_B, &v);
	printf("    read_lines: %s, 0x%04X\n", rstr(r, s, sizeof(s)), lv);
	check("read_lines: reads RegDataB, then RegDataA, nothing else",
	      r == 0 && ok);
	check("... the value is RegDataB << 8 | RegDataA (bit n = IOn)",
	      r == 0 && ok && lv == v);
	rr = sx1509b_read_reg(&c->dev, creg(c, "REG_DATA_B"), 0, &b);
	if (!rr && !stop)
		rr = sx1509b_read_reg(&c->dev, creg(c, "REG_DATA_A"), 0, &a);
	if (stop)
		goto out;
	check("read_reg of RegDataB and RegDataA: no error", rr == 0);
	if (r == 0 && rr == 0) {
		c->levels_ok = 1;
		c->levels = lv;
		c->data_b = (uint8_t)b;
		c->data_a = (uint8_t)a;
		print_levels(c, lv);
		if (own_join((uint8_t)b, (uint8_t)a) != lv)
			printf("    note: lines 0x%04X changed between read_lines and read_reg (inputs can)\n",
			       own_join((uint8_t)b, (uint8_t)a) ^ lv);
	}
	/* REGISTROS.md M5: what reading RegData cleared. */
	rr = sx1509b_read_reg(&c->dev, creg(c, "REG_INTERRUPT_SOURCE_B"), 0, &b);
	if (!rr && !stop)
		rr = sx1509b_read_reg(&c->dev, creg(c, "REG_INTERRUPT_SOURCE_A"), 0,
				      &a);
	if (stop)
		goto out;
	check("RegInterruptSourceB/A read after it", rr == 0);
	if (!rr) {
		c->int_after_ok = 1;
		c->int_after = own_join((uint8_t)b, (uint8_t)a);
		printf("    RegInterruptSource 0x%04X before, 0x%04X after reading the levels\n",
		       pair(c, C_INT_SOURCE_B), c->int_after);
	}
out:
	guard_mode(G_READ, 0);
	c->lines = aborted ? "aborted" : stop ? "interrupted" :
		   failures > f0 ? "failed" : "tested";
}

/* --- level 3: RegDir and RegPullUp with the value they hold -------------- */

static const char *const same_names[4] = {
	"REG_PULL_UP_B", "REG_PULL_UP_A", "REG_DIR_B", "REG_DIR_A"
};
static const unsigned same_codes[4] = {
	C_PULL_UP_B, C_PULL_UP_A, C_DIR_B, C_DIR_A
};

/* The four registers now, by the register layer. */
static int read_four(struct chip *c, uint8_t v[4])
{
	uint32_t x;
	int i, r;

	for (i = 0; i < 4; i++) {
		r = sx1509b_read_reg(&c->dev, creg(c, same_names[i]), 0, &x);
		if (r)
			return r;
		v[i] = (uint8_t)x;
	}
	return 0;
}

/* After an abort in -s: i2c only, to show how the four were left. */
static void same_after_abort(struct chip *c)
{
	uint8_t v[4] = { 0, 0, 0, 0 };
	int i, r = 0;

	for (i = 0; i < 4 && !r; i++)
		r = i2c_read_byte(bus, c->addr, (uint8_t)same_codes[i], &v[i]);
	c->after_r = r;
	c->pu_after = own_join(v[0], v[1]);
	c->dir_after = own_join(v[2], v[3]);
	printf("    after the abort: RegPullUp 0x%04X, RegDir 0x%04X (before 0x%04X, 0x%04X), %d\n",
	       c->pu_after, c->dir_after, c->pu_before, c->dir_before, r);
}

static void same_part(struct chip *c)
{
	uint8_t before[4], now[4];
	unsigned out = 0, out2 = 0;
	char s[32];
	int i, r, f0 = failures;

	printf("  RegPullUpB/A and RegDirB/A (-s): written with the value they hold\n");
	c->same = "error";
	if (read_four(c, before)) {
		check("RegPullUp and RegDir read before writing", 0);
		return;
	}
	c->pu_before = c->pu_after = own_join(before[0], before[1]);
	c->dir_before = c->dir_after = own_join(before[2], before[3]);
	c->same_done = 1;
	printf("    RegPullUp 0x%04X, RegDir 0x%04X (outputs 0x%04X)\n",
	       c->pu_before, c->dir_before, ~c->dir_before & 0xffffu);
	i2c_lock(bus);
	memcpy(guard.same, before, sizeof(guard.same));
	i2c_unlock(bus);
	guard_mode(G_SAME, 0);

	for (i = 0; i < 4 && !stop; i++) {
		const struct sx1509b_reg *reg = creg(c, same_names[i]);

		printf("    write_reg %s 0x%02X\n", same_names[i], before[i]);
		tap_on();
		r = sx1509b_write_reg(&c->dev, reg, 0, before[i]);
		tap_off();
		tap_dump("      ");
		if (stop)
			break;
		check("write_reg: one write, the value read, nothing else",
		      r == 0 && tap_n() == 1 &&
		      write_ok(0, c->addr, same_codes[i], before[i]));
		printf("    update_reg %s, mask 0x00\n", same_names[i]);
		tap_on();
		r = sx1509b_update_reg(&c->dev, reg, 0, 0, 0);
		tap_off();
		tap_dump("      ");
		if (stop)
			break;
		check("update_reg: reads it, writes the same value, nothing else",
		      r == 0 && tap_n() == 2 && read_ok(0, c->addr, same_codes[i]) &&
		      write_ok(1, c->addr, same_codes[i], before[i]));
	}
	if (stop)
		goto out;

	printf("    get_direction, set_direction with what it gave, get_direction\n");
	r = sx1509b_get_direction(&c->dev, &out);
	if (stop)
		goto out;
	check("get_direction before set_direction", r == 0 &&
	      out == (~c->dir_before & 0xffffu));
	if (r)
		goto out;
	tap_on();
	r = sx1509b_set_direction(&c->dev, out);
	tap_off();
	tap_dump("      ");
	if (stop)
		goto out;
	printf("    set_direction 0x%04X: %s\n", out, rstr(r, s, sizeof(s)));
	check("set_direction: writes RegDirB, then RegDirA, the values read",
	      r == 0 && tap_n() == 2 &&
	      write_ok(0, c->addr, C_DIR_B, before[2]) &&
	      write_ok(1, c->addr, C_DIR_A, before[3]) &&
	      pthread_equal(tlog.e[0].thread, tlog.e[1].thread));
	r = sx1509b_get_direction(&c->dev, &out2);
	if (stop)
		goto out;
	check("... get_direction gives the same outputs", r == 0 && out2 == out);

	r = read_four(c, now);
	if (stop)
		goto out;
	if (!r) {
		c->pu_after = own_join(now[0], now[1]);
		c->dir_after = own_join(now[2], now[3]);
	}
	c->after_r = r;
	check("RegPullUp and RegDir read back unchanged",
	      r == 0 && !memcmp(before, now, sizeof(now)));
out:
	guard_mode(G_READ, 0);
	if (aborted) {
		same_after_abort(c);
		c->same = "aborted";
	} else {
		c->same = stop ? "interrupted" : failures > f0 ? "failed" : "tested";
	}
}

/* --- per chip ------------------------------------------------------------ */

static void run_chip(struct chip *c)
{
	int f0 = failures;

	printf("\nChip at 0x%02X\n", c->addr);
	c->lines = c->same = "skipped";
	c->state = "error";
	i2c_lock(bus);
	guard.addr = c->addr;
	guard.mode = G_READ;
	i2c_unlock(bus);
	if (!init_chip(c))
		goto out;
	c->state = "ok";
	read_only_part(c);
	/* What has an effect runs only after a clean read-only part. */
	if (opt.level != LEVEL_READ && !stop && failures) {
		printf("\n  the read-only part failed: %s NOT run\n",
		       level_names[opt.level]);
		if (opt.level == LEVEL_LINES)
			c->lines = "not_run";
		else
			c->same = "not_run";
	} else if (!stop && opt.level == LEVEL_LINES) {
		lines_part(c);
	} else if (!stop && opt.level == LEVEL_SAME) {
		same_part(c);
	}
	if (stop && !aborted)
		c->state = "interrupted";
out:
	if (aborted)
		c->state = "aborted";
	c->failed = failures - f0;
}

static void print_pair(struct chip *c, const char *key, unsigned code)
{
	if (c->have[code] && c->have[code + 1])
		printf(" %s=0x%04X", key, pair(c, code));
	else
		printf(" %s=NOT_READ", key);
}

static void print_one(struct chip *c, const char *key, unsigned code)
{
	if (c->have[code])
		printf(" %s=0x%02X", key, c->val[code]);
	else
		printf(" %s=NOT_READ", key);
}

static void summary(struct chip *c)
{
	char s[32];
	int found = c->dev.magic != 0;

	printf("SUMMARY addr=0x%02X state=%s", c->addr, c->state);
	if (!found)
		printf(" errno=%s", sstr(c->init_r, s, sizeof(s)));
	printf(" init_reads=%u init_writes=%u", c->init_reads, c->init_writes);
	if (c->reset_read)
		printf(" reg_reset=0x%02X", c->reset_val);
	else
		printf(" reg_reset=NOT_READ");
	if (found)
		printf(" read_only_writes=%u", c->read_only_writes);
	printf(" level=%s lines=%s same=%s failed=%d\n",
	       level_names[opt.level], c->lines, c->same, c->failed);
	if (!c->swept)
		return;

	printf("SUMMARY config addr=0x%02X", c->addr);
	if (c->outputs_ok)
		printf(" outputs=0x%04X", c->outputs);
	else
		printf(" outputs=NOT_READ");
	print_pair(c, "dir", C_DIR_B);
	print_pair(c, "pull_up", C_PULL_UP_B);
	print_pair(c, "pull_down", C_PULL_DOWN_B);
	print_pair(c, "open_drain", C_OPEN_DRAIN_B);
	print_pair(c, "polarity", C_POLARITY_B);
	print_pair(c, "led_driver", C_LED_ENABLE_B);
	print_pair(c, "input_disable", C_INPUT_DISABLE_B);
	print_pair(c, "high_input", C_HIGH_INPUT_B);
	print_pair(c, "long_slew", C_LONG_SLEW_B);
	print_pair(c, "low_drive", C_LOW_DRIVE_B);
	print_pair(c, "debounce", C_DEBOUNCE_B);
	print_pair(c, "interrupt_mask", C_INT_MASK_B);
	print_pair(c, "sense_b", C_SENSE_HIGH_B);
	print_pair(c, "sense_a", C_SENSE_HIGH_B + 2);
	print_one(c, "level_shifter_1", C_SHIFTER_1);
	print_one(c, "level_shifter_2", C_SHIFTER_2);
	print_one(c, "clock", C_CLOCK);
	print_one(c, "misc", C_MISC);
	print_one(c, "debounce_config", C_DEBOUNCE_CONFIG);
	print_one(c, "key_config_1", C_KEY_CONFIG_1);
	print_one(c, "key_config_2", C_KEY_CONFIG_2);
	printf(" unused_bits_zero=%s\n", c->unused_zero ? "yes" : "no");

	printf("SUMMARY pending addr=0x%02X", c->addr);
	print_pair(c, "interrupt_source", C_INT_SOURCE_B);
	print_pair(c, "event_status", C_EVENT_B);
	print_one(c, "key_data_1", C_KEY_DATA_1);
	printf("\n");

	if (c->levels_ok && c->int_after_ok && opt.level == LEVEL_LINES)
		printf("SUMMARY lines addr=0x%02X levels=0x%04X data_b=0x%02X data_a=0x%02X interrupt_source_before=0x%04X interrupt_source_after=0x%04X\n",
		       c->addr, c->levels, c->data_b, c->data_a,
		       pair(c, C_INT_SOURCE_B), c->int_after);
	if (c->same_done) {
		printf("SUMMARY write addr=0x%02X pull_up_before=0x%04X dir_before=0x%04X",
		       c->addr, c->pu_before, c->dir_before);
		if (c->after_r)
			printf(" after=%s\n", sstr(c->after_r, s, sizeof(s)));
		else
			printf(" pull_up_after=0x%04X dir_after=0x%04X\n",
			       c->pu_after, c->dir_after);
	}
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
	printf("usage: %s [-b bus] [-a addr]... [-l | -s]\n"
	       "  -b bus    /dev/i2c-<bus>. Default 1\n"
	       "  -a addr   chip address, hex: 3e, 3f, 70 or 71; repeat for\n"
	       "            several. Default 3e 3f\n"
	       "  (none)    reads only, and no read of a register that clears:\n"
	       "            no write at all\n"
	       "  -l        also READS the level of the 16 lines (RegDataB/A),\n"
	       "            which clears the pending interrupts\n"
	       "  -s        also WRITES RegDirB/A and RegPullUpB/A with the value\n"
	       "            they hold; needs one -a\n",
	       argv0);
}

static int parse_hex(const char *s, unsigned long max, unsigned long *v)
{
	char *end;

	if (!*s || strlen(s) > 4)
		return -1;
	*v = strtoul(s, &end, 16);
	return *end || *v > max ? -1 : 0;
}

static int parse(int argc, char **argv)
{
	unsigned long v;
	unsigned i;
	char *end;
	int c, levels = 0;

	opt.bus = 1;
	while ((c = getopt(argc, argv, "b:a:ls")) != -1) {
		switch (c) {
		case 'b':
			v = strtoul(optarg, &end, 10);
			if (*end || end == optarg || v > 99)
				return -1;
			opt.bus = (unsigned)v;
			break;
		case 'a':
			if (parse_hex(optarg, 0x7f, &v) ||
			    (v != 0x3e && v != 0x3f && v != 0x70 && v != 0x71) ||
			    opt.n_addrs == CHIPS_MAX)
				return -1;
			for (i = 0; i < opt.n_addrs; i++)
				if (opt.addrs[i] == v)
					return -1;
			opt.addrs[opt.n_addrs++] = (unsigned)v;
			break;
		case 'l':
			opt.level = LEVEL_LINES;
			levels++;
			break;
		case 's':
			opt.level = LEVEL_SAME;
			levels++;
			break;
		default:
			return -1;
		}
	}
	if (optind != argc || levels > 1)
		return -1;
	/* The level that writes goes to one chip, named. */
	if (opt.level == LEVEL_SAME && opt.n_addrs != 1)
		return -1;
	if (!opt.n_addrs) {
		opt.addrs[0] = 0x3e;
		opt.addrs[1] = 0x3f;
		opt.n_addrs = 2;
	}
	return 0;
}

/* Descriptor 0 on /dev/null: see test/test_sx1509b.c. */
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
	printf("sx1509b_check %s (i2c %s)\n", sx1509b_version(), i2c_version());
	if (parse(argc, argv)) {
		usage(argv[0]);
		printf("\nRESULT: FAIL (bad options)\n");
		return 1;
	}
	printf("options: bus %u, addresses", opt.bus);
	for (i = 0; i < opt.n_addrs; i++)
		printf(" 0x%02X", opt.addrs[i]);
	printf(", level %s (%s)\n", level_names[opt.level],
	       opt.level == LEVEL_READ ? "no writes, no read that clears" :
	       opt.level == LEVEL_LINES ? "no writes, READS the levels: clears interrupts" :
	       "WRITES RegDir and RegPullUp with their own value");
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

	i2c_set_tap(bus, NULL, NULL);
	r = i2c_close(bus);
	check("i2c_close", r == 0);

	printf("\n");
	for (i = 0; i < opt.n_addrs; i++)
		if (chips[i].state)
			summary(&chips[i]);
	printf("SUMMARY bus=%u open=ok chips_tested=%u\n", opt.bus, tested);

	if (aborted) {
		printf("\nABORTED: %s\n", abort_why);
		printf("\nRESULT: FAIL (aborted: unexpected transaction; %u transaction(s) after it; %d failed)\n",
		       after_abort, failures);
		return 1;
	}
	if (stop) {
		printf("\nRESULT: FAIL (interrupted, %d failed)\n", failures);
		return 1;
	}
	if (!tested) {
		printf("\nRESULT: FAIL (nothing tested: no SX1509B found, %d failed)\n",
		       failures);
		return 1;
	}
	printf("\nRESULT: %s (%d failed, %u chips tested, level %s)\n",
	       failures ? "FAIL" : "PASS", failures, tested,
	       level_names[opt.level]);
	return failures ? 1 : 0;
}
