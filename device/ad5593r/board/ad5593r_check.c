/*
 * ad5593r_check - board test of the ad5593r library, on one AD5593R at
 * 0x10 or 0x11.
 *
 * Levels, one per run (LEEME.md, "Prueba en la placa", has the exact list
 * of what each one emits):
 * - no option: reads only, each one a pointer byte and two bytes: the 13
 *   control registers (pointer 0x7r), the function of each pin
 *   (get_function) and the eight DAC input registers (0x5n). The only
 *   bytes written are pointer bytes; the tap checks it;
 * - -l: also reads the level of the pins configured as digital inputs
 *   (read_lines, pointer 0x60). Still reads only;
 * - -i: also converts each pin configured as an analog input and the
 *   temperature indicator, and reads DAC 0 back with ADC_SEQ as the
 *   library left it (a measurement, p24). That writes ADC_SEQ: its value
 *   is saved first and written back at the end, also after a failure, an
 *   abort or a signal;
 * - -o: also writes the DAC input register of each pin configured as a
 *   DAC with the code it already holds (read, write what was read, read
 *   back). Only with LDAC_MODE 00 or 01 and ALL_DAC 0;
 * - -g N: a measurement (REGISTROS.md D24, P12): on pin N, not a digital
 *   output, sets its bit of GPIO_OPENDRAIN_CONFIG, reads it back (is it
 *   kept?) and writes the saved value back. Nothing else is written; not
 *   with IO_LOCK 1, nor if the bit is already set.
 * -l, -i, -o and -g run only if the read-only part had no failure, and stop
 * at their first failure. No option changes the function of a pin
 * (set_function), a digital output (set_lines), a range, the reference,
 * LDAC_MODE or the lock, or resets the chip: set_function and set_lines
 * are tested on the PC only, by their argument checks.
 *
 * After an abort no library call is made; the program's own transfers
 * (not the library's) put back ADC_SEQ (-i), the DAC input registers (-o)
 * or GPIO_OPENDRAIN_CONFIG (-g) if they changed. Every write after the abort is listed (AFTER
 * ABORT) as the program's or not, and every write that was not the
 * program's (the one that caused the abort included) is reported with
 * what its register reads at the end (LIBRARY WRITE).
 *
 * Every call with invalid arguments goes to an instance whose bus is not
 * an open adapter (test/test_ad5593r.c): safety never depends on the code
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
#include "ad5593r.h"

static int failures;

static void check(const char *name, int ok)
{
	printf("  %-62s %s\n", name, ok ? "ok" : "FAIL");
	if (!ok)
		failures++;
}

/* The PC tests: same table, words, conversions and arguments, this compiler. */
#define AD5593R_PURE_ONLY
#include "../test/test_ad5593r.c"

#define CUTOFF 3
#define ROUNDS 100
#define THREADS 4
#define LOG_MAX 4096
#define ARG_TIMEOUT_S 20
#define RESTORE_TRIES 3
#define CHANNELS 8

/* Pointer bytes (REGISTROS.md section 2), typed here. */
#define P_ADC_SEQ 0x02
#define P_DAC_WR 0x10
#define P_ADC_RD 0x40
#define P_DAC_RD 0x50
#define P_GPIO_RD 0x60
#define P_REG_RD 0x70
#define SEQ_TEMP 0x0100

/* Control registers, by code. */
#define C_NOP 0x0
#define C_ADC_SEQ 0x2
#define C_GEN 0x3
#define C_ADC 0x4
#define C_DAC 0x5
#define C_PULLDWN 0x6
#define C_LDAC 0x7
#define C_GPO 0x8
#define C_GPIO_OUT 0x9
#define C_GPI 0xa
#define C_PD_REF 0xb
#define C_OD 0xc
#define C_TS 0xd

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
	{ ERANGE, "ERANGE" }, { EBADF, "EBADF" }, { EBADMSG, "EBADMSG" },
};

#define LEVEL_READ 0
#define LEVEL_LINES 1
#define LEVEL_INPUTS 2
#define LEVEL_OUTPUTS 3
#define LEVEL_OPENDRAIN 4

static const char *const level_names[5] = {
	"read_only", "lines", "inputs", "outputs_same", "opendrain_probe"
};

static const char *const level_opts[5] = { "", "-l", "-i", "-o", "-g" };

static struct {
	unsigned bus;
	int have_bus;
	unsigned addr;
	int have_addr;
	float vref;
	int have_vref;
	int level;
	unsigned pin;		/* -g */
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

/* --- the program's own reading of REGISTROS.md --------------------------- */

/* Section 3: a 12-bit code is code x range x vref / 4096 volts. */
static double own_volts(unsigned code, unsigned range, float vref)
{
	return (double)code * (double)range * (double)vref / 4096.0;
}

static int same_volts(float got, double want)
{
	double d = (double)got - want;

	return d < 1e-6 && d > -1e-6;
}

/* Control registers that can be read back (0x70 | code). */
static int reg_readable(unsigned code)
{
	return code == C_NOP || (code >= C_ADC_SEQ && code <= C_TS);
}

static int readable(unsigned ptr)
{
	return (ptr & 0xf8u) == P_DAC_RD ||
	       ((ptr & 0xf0u) == P_REG_RD && reg_readable(ptr & 0xfu));
}

/* Section 4, by code: for the report of a write that was not expected. */
static const char *const reg_names[16] = {
	"NOP", "0x1", "ADC_SEQ", "GEN_CTRL_REG", "ADC_CONFIG", "DAC_CONFIG",
	"PULLDWN_CONFIG", "LDAC_MODE", "GPIO_CONFIG", "GPIO_OUTPUT",
	"GPIO_INPUT", "PD_REF_CTRL", "GPIO_OPENDRAIN_CONFIG", "IO_TS_CONFIG",
	"0xE", "SW_RESET",
};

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
 * every transaction, whatever the library under test does. Reads: a
 * pointer byte and two bytes, at the chip's address, of a control register
 * (0x70, 0x72-0x7D) or a DAC input register (0x50-0x57); the GPIO readback
 * (0x60) only in -l; the ADC (0x40) only in -i. Writes: none in the
 * read-only part and in -l; in -i, ADC_SEQ with the word of the call
 * running or the saved value; in -o, the DAC input register of the channel
 * running, with the code it held; in -g, GPIO_OPENDRAIN_CONFIG with the
 * probe value or the saved one. Anything else stops the whole run. The
 * program's own transfers (own_xfer) are not the library's: they are not
 * checked, and they are told apart in the report.
 */
#define G_READ 0
#define G_INPUTS 1		/* ADC_SEQ = guard.word or guard.seq */
#define G_OUTPUTS 2		/* DAC guard.ch = guard.word */
#define G_LINES 3		/* also reads 0x60 */
#define G_OPENDRAIN 4		/* GPIO_OPENDRAIN_CONFIG = guard.word or guard.od */

static struct {
	int mode;
	unsigned addr;
	unsigned word, seq, ch, od;
	unsigned writes;	/* every write of the library seen */
} guard;

/* Set, with the bus held, around each of the program's own transfers. */
static int own_xfer;

static volatile sig_atomic_t aborted;
static char abort_why[160];

#define LIST_MAX 16

/* Writes that went out after the abort, and whose. */
static struct {
	unsigned n;
	uint8_t tx[LIST_MAX][3];
	size_t len[LIST_MAX];
	int own[LIST_MAX];
} after;

/* Writes of the library that were not expected: the abort, and after it. */
static struct {
	unsigned n;
	uint8_t tx[LIST_MAX][3];
	size_t len[LIST_MAX];
	int now_r[LIST_MAX];	/* 1: not readable; else read result */
	unsigned now[LIST_MAX];
} lib_bad;

static void keep(uint8_t dst[3], size_t *len, const uint8_t *tx, size_t tx_len)
{
	size_t k;

	for (k = 0; k < 3; k++)
		dst[k] = tx && k < tx_len ? tx[k] : 0;
	*len = tx_len;
}

static int write_allowed(const uint8_t *tx, size_t tx_len)
{
	unsigned w;

	if (tx_len != 3)
		return 0;
	w = (unsigned)tx[1] << 8 | tx[2];
	switch (guard.mode) {
	case G_INPUTS:
		return tx[0] == P_ADC_SEQ && (w == guard.word || w == guard.seq);
	case G_OUTPUTS:
		return tx[0] == (P_DAC_WR | guard.ch) && w == guard.word;
	case G_OPENDRAIN:
		return tx[0] == C_OD && (w == guard.word || w == guard.od);
	}
	return 0;
}

static void guard_check(unsigned addr, const uint8_t *tx, size_t tx_len,
			size_t rx_len)
{
	size_t k;
	int len, ok;

	if (!rx_len) {
		if (aborted && after.n < LIST_MAX) {
			keep(after.tx[after.n], &after.len[after.n], tx, tx_len);
			after.own[after.n] = own_xfer;
		}
		if (aborted)
			after.n++;
	}
	if (own_xfer)
		return;
	if (!rx_len)
		guard.writes++;
	if (aborted) {
		if (!rx_len) {
			if (lib_bad.n < LIST_MAX)
				keep(lib_bad.tx[lib_bad.n], &lib_bad.len[lib_bad.n],
				     tx, tx_len);
			lib_bad.n++;
		}
		return;
	}
	if (addr != guard.addr)
		ok = 0;
	else if (rx_len)
		ok = tx_len == 1 && rx_len == 2 &&
		     (readable(tx[0]) ||
		      (tx[0] == P_ADC_RD && guard.mode == G_INPUTS) ||
		      (tx[0] == P_GPIO_RD && guard.mode == G_LINES));
	else
		ok = write_allowed(tx, tx_len);
	if (ok)
		return;
	if (!rx_len) {
		keep(lib_bad.tx[0], &lib_bad.len[0], tx, tx_len);
		lib_bad.n = 1;
	}
	len = snprintf(abort_why, sizeof(abort_why), "%s at 0x%02X, tx %u:",
		       rx_len ? "read not allowed in this step" :
		       "write not allowed in this step", addr, (unsigned)tx_len);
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

static void guard_set(int mode, unsigned word, unsigned ch)
{
	i2c_lock(bus);
	guard.mode = mode;
	guard.word = word;
	guard.ch = ch;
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

static unsigned tap_writes(void)
{
	unsigned i, w = 0;

	for (i = 0; i < tap_n(); i++)
		if (is_write(&tlog.e[i]))
			w++;
	return w;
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
			for (k = 0; !e->rx_null && k < e->rx_len && k < 2; k++)
				printf(" %02X", e->rx[k]);
		}
		printf(", %s\n", rstr(e->result, s, sizeof(s)));
	}
}

/* Entry i is a successful read: pointer ptr, then two bytes. */
static int read_ok(unsigned i, unsigned ptr)
{
	const struct tap_entry *e = &tlog.e[i];

	return i < tap_n() && e->addr == opt.addr && !e->result &&
	       e->tx_len == 1 && e->tx[0] == ptr && e->rx_len == 2 &&
	       !e->rx_null;
}

/* Entry i writes exactly ptr, then word MSB first. */
static int write_ok(unsigned i, unsigned ptr, unsigned word)
{
	const struct tap_entry *e = &tlog.e[i];

	return i < tap_n() && e->addr == opt.addr && !e->result &&
	       e->rx_len == 0 && e->tx_len == 3 && e->tx[0] == ptr &&
	       e->tx[1] == (word >> 8) && e->tx[2] == (word & 0xffu);
}

/* The word entry i read, MSB first. */
static unsigned rx_word(unsigned i)
{
	return (unsigned)tlog.e[i].rx[0] << 8 | tlog.e[i].rx[1];
}

/* --- the program's own transfers ----------------------------------------- */

static int own_read(unsigned ptr, unsigned *w)
{
	uint8_t tx = (uint8_t)ptr, rx[2];
	int r;

	i2c_lock(bus);
	own_xfer = 1;
	r = i2c_xfer(bus, opt.addr, &tx, 1, rx, 2);
	own_xfer = 0;
	i2c_unlock(bus);
	if (!r)
		*w = (unsigned)rx[0] << 8 | rx[1];
	return r;
}

static int own_write(unsigned ptr, unsigned w)
{
	uint8_t tx[3];
	int r;

	tx[0] = (uint8_t)ptr;
	tx[1] = (uint8_t)(w >> 8);
	tx[2] = (uint8_t)(w & 0xffu);
	i2c_lock(bus);
	own_xfer = 1;
	r = i2c_xfer(bus, opt.addr, tx, 3, NULL, 0);
	own_xfer = 0;
	i2c_unlock(bus);
	return r;
}

/* --- the chip ------------------------------------------------------------ */

static struct {
	struct ad5593r dev;
	const char *state;
	int init_r;
	unsigned init_reads, init_writes, read_only_writes;
	int regs_ok, funcs_ok, dacs_ok;
	unsigned reg[16];	/* the control registers, from the tap */
	unsigned func[CHANNELS];	/* get_function of each pin */
	unsigned dac_code[CHANNELS];	/* DAC input registers, from the tap */
	int dac_v_ok[CHANNELS];
	float dac_v[CHANNELS];
	const char *lines, *inputs, *outputs;
	/* -l */
	unsigned input_pins, lines_word, lines_levels;
	int lines_read;
	/* -i: the temperature */
	int temp_ok;
	unsigned temp_code;
	float temp_c;
	/* -i */
	unsigned seq_saved;
	int seq_dirty, seq_wrote, seq_after_read, seq_after_r;
	unsigned seq_after;
	int adc_ok[CHANNELS];
	unsigned adc_code[CHANNELS];
	float adc_v[CHANNELS];
	int dac_seq_read, dac_seq_r;	/* get_dac with ADC_SEQ = TEMP */
	unsigned dac_seq_word;
	/* -o */
	int dac_dirty, dac_wrote;
	unsigned dac_written;	/* the channels -o wrote */
	unsigned rewritten;
	/* -g */
	const char *opendrain;
	int od_read, od_dirty, od_wrote, od_back_read;
	unsigned od_gpio_config, od_saved, od_back;
	int failed;
} chip;

static const struct ad5593r_reg *creg(const char *name)
{
	return ad5593r_reg_find(&chip.dev, name);
}

static unsigned adc_range(void)
{
	return chip.reg[C_GEN] & 0x20u ? 2u : 1u;
}

static unsigned dac_range(void)
{
	return chip.reg[C_GEN] & 0x10u ? 2u : 1u;
}

/* What init reads, in order: the DAC readback of channels 0 and 7. */
#define INIT_READS 2

static unsigned init_ptr(unsigned i)
{
	return P_DAC_RD | (i == 0 ? 0u : 7u);
}

static int init_chip(void)
{
	char s[32];
	unsigned i, n;
	int in_order = 1;

	printf("  ad5593r_init, with the tap\n");
	memset(&chip.dev, 0, sizeof(chip.dev));
	tap_on();
	chip.init_r = ad5593r_init(&chip.dev, bus, opt.addr);
	tap_off();
	tap_dump("    ");
	n = tap_n();
	chip.init_writes = tap_writes();
	chip.init_reads = n - chip.init_writes;
	for (i = 0; i < n; i++)
		if (i >= INIT_READS || tlog.e[i].tx_len != 1 ||
		    tlog.e[i].tx[0] != init_ptr(i) || tlog.e[i].rx_len != 2)
			in_order = 0;
	printf("    init gives %s\n", rstr(chip.init_r, s, sizeof(s)));
	check("init: no write on the bus (only pointer bytes)",
	      chip.init_writes == 0 && tlog.count <= LOG_MAX);
	check("init: DAC readback of channels 0 and 7, two bytes each",
	      in_order && (chip.init_r != 0 || n == INIT_READS));
	if (aborted) {
		chip.state = "aborted";
		return 0;
	}
	if (chip.init_r == -EREMOTEIO || chip.init_r == -EIO ||
	    chip.init_r == -ENXIO) {
		chip.state = "absent";
		return 0;
	}
	if (chip.init_r == -ENODEV) {
		chip.state = "not_ad5593r";
		printf("    something answered without the marks of an AD5593R (frames above)\n");
		return 0;
	}
	if (chip.init_r) {
		chip.state = "error";
		check("init: no error but a NACK or -ENODEV", 0);
		return 0;
	}
	check("init fills the instance (address, bus)",
	      chip.dev.addr == opt.addr && chip.dev.bus == bus && chip.dev.magic);
	return 1;
}

/* The 13 readable registers by read_reg, twice each, against the tap. */
static void registers(void)
{
	const struct ad5593r_reg *r;
	uint32_t a, b;
	unsigned frames_bad = 0, value_bad = 0, unstable = 0, errs = 0, n_read = 0;
	int i, n, ra, rb;
	char s[32];

	n = ad5593r_reg_count(&chip.dev);
	for (i = 0; i < n && !stop; i++) {
		r = ad5593r_reg_at(&chip.dev, i);
		if (!(r->flags & AD5593R_REG_R))
			continue;
		a = b = 0x5a5a5a5au;
		tap_on();
		ra = ad5593r_read_reg(&chip.dev, r, 0, &a);
		rb = ad5593r_read_reg(&chip.dev, r, 0, &b);
		tap_off();
		if (stop)
			break;
		n_read++;
		printf("    %-22s 0x%X: ", r->name, r->code);
		if (ra || rb) {
			printf("%s\n", rstr(ra ? ra : rb, s, sizeof(s)));
			tap_dump("      ");
			errs++;
			continue;
		}
		printf("0x%04X\n", (unsigned)a);
		if (tap_n() != 2 || !read_ok(0, P_REG_RD | r->code) ||
		    !read_ok(1, P_REG_RD | r->code)) {
			tap_dump("      ");
			frames_bad++;
			continue;
		}
		if (a != rx_word(0) || b != rx_word(1))
			value_bad++;
		if (rx_word(0) != rx_word(1))
			unstable++;
		chip.reg[r->code] = rx_word(0);
	}
	if (stop)
		return;
	check("read_reg of the 13 readable registers, no error",
	      errs == 0 && n_read == 13);
	check("... each one transfer: pointer 0x70 | code, then two bytes",
	      frames_bad == 0);
	check("... raw is the first byte << 8 | the second", value_bad == 0);
	check("... each reads the same twice", unstable == 0);
	chip.regs_ok = errs == 0 && n_read == 13 && frames_bad == 0;

	tap_on();
	ra = ad5593r_read_reg(&chip.dev, creg("SW_RESET"), 0, &a);
	tap_off();
	check("read_reg of SW_RESET: -EACCES, nothing on the bus",
	      ra == -EACCES && tap_n() == 0);
}

static const char *const fn_names[7] = {
	"adc", "dac", "gpio_out", "open_drain", "gpio_in", "tristate", "pulldown"
};
static const unsigned fn_regs[7] = { C_ADC, C_DAC, C_GPO, C_OD, C_GPI, C_TS,
				     C_PULLDWN };

/* The functions whose bit is set for channel n, joined by '+'. */
static const char *functions(unsigned n, char *buf, size_t size)
{
	size_t len = 0;
	unsigned k;

	buf[0] = 0;
	for (k = 0; k < 7; k++)
		if (chip.reg[fn_regs[k]] >> n & 1u) {
			snprintf(buf + len, size - len, "%s%s", len ? "+" : "",
				 fn_names[k]);
			len = strlen(buf);
		}
	if (!len)
		snprintf(buf, size, "none");
	return buf;
}

/*
 * The program's own reading of REGISTROS.md section 6: the function of
 * each set of bits, as functions() spells it. Anything else is OTHER.
 */
static const struct {
	const char *bits;
	unsigned function;
	const char *name;
} own_funcs[] = {
	{ "pulldown", AD5593R_FUNC_PULLDOWN, "pulldown" },
	{ "adc", AD5593R_FUNC_ADC, "adc" },
	{ "dac", AD5593R_FUNC_DAC, "dac" },
	{ "adc+dac", AD5593R_FUNC_DAC_ADC, "dac_adc" },
	{ "gpio_in", AD5593R_FUNC_INPUT, "input" },
	{ "gpio_out", AD5593R_FUNC_OUTPUT, "output" },
	{ "gpio_out+open_drain", AD5593R_FUNC_OPEN_DRAIN, "open_drain" },
	{ "tristate", AD5593R_FUNC_TRISTATE, "tristate" },
	{ "gpio_out+gpio_in", AD5593R_FUNC_OUTPUT_INPUT, "output_input" },
	{ "gpio_out+open_drain+gpio_in", AD5593R_FUNC_OPEN_DRAIN_INPUT,
	  "open_drain_input" },
};

#define N_OWN_FUNCS (sizeof(own_funcs) / sizeof(own_funcs[0]))

static unsigned own_function(unsigned n)
{
	char f[96];
	size_t k;

	functions(n, f, sizeof(f));
	for (k = 0; k < N_OWN_FUNCS; k++)
		if (!strcmp(f, own_funcs[k].bits))
			return own_funcs[k].function;
	return AD5593R_FUNC_OTHER;
}

static const char *fname(unsigned function)
{
	size_t k;

	for (k = 0; k < N_OWN_FUNCS; k++)
		if (own_funcs[k].function == function)
			return own_funcs[k].name;
	return function == AD5593R_FUNC_OTHER ? "other" : "UNKNOWN_VALUE";
}

/* The pins whose function is one of a, b, c. */
static unsigned pins_with(unsigned a, unsigned b, unsigned c)
{
	unsigned n, mask = 0;

	for (n = 0; n < CHANNELS; n++)
		if (chip.func[n] == a || chip.func[n] == b || chip.func[n] == c)
			mask |= 1u << n;
	return mask;
}

/*
 * get_function of each pin, against the tap: seven reads, one of each
 * function register, giving what the read-only part read, and the function
 * the program reads in those bits.
 */
static void pin_functions(void)
{
	static const unsigned fregs[7] = { C_ADC, C_DAC, C_PULLDWN, C_GPO, C_GPI,
					   C_OD, C_TS };
	unsigned n, i, k, f, seen, bad_frames = 0, bad_func = 0, errs = 0;
	int r;
	char s[32];

	printf("  get_function of the eight pins\n");
	for (n = 0; n < CHANNELS && !stop; n++) {
		f = T_SENT32;
		tap_on();
		r = ad5593r_get_function(&chip.dev, n, &f);
		tap_off();
		if (stop)
			return;
		seen = 0;
		for (i = 0; i < tap_n(); i++)
			for (k = 0; k < 7; k++)
				if (read_ok(i, P_REG_RD | fregs[k]) &&
				    rx_word(i) == chip.reg[fregs[k]])
					seen |= 1u << k;
		if (r) {
			printf("    I/O%u: get_function %s\n", n, rstr(r, s, sizeof(s)));
			tap_dump("      ");
			errs++;
			continue;
		}
		if (tap_n() != 7 || seen != 0x7fu) {
			tap_dump("      ");
			bad_frames++;
		}
		if (f != own_function(n)) {
			printf("    I/O%u: get_function gives %u (%s), the bits say %s\n",
			       n, f, fname(f), fname(own_function(n)));
			bad_func++;
		}
		chip.func[n] = f;
	}
	if (stop)
		return;
	check("get_function, pins 0-7: no error", errs == 0);
	check("... seven reads, one of each function register, as read before",
	      bad_frames == 0);
	check("... the function of the bits of each pin (REGISTROS.md section 6)",
	      bad_func == 0);
	chip.funcs_ok = errs == 0 && bad_frames == 0 && bad_func == 0;
}

static void print_config(void)
{
	unsigned g = chip.reg[C_GEN], pd = chip.reg[C_PD_REF];
	unsigned seq = chip.reg[C_ADC_SEQ], n, several = 0;
	char f[96];

	printf("  configuration, as read\n");
	printf("    GEN_CTRL_REG 0x%04X: ADC range x%u, DAC range x%u, ALL_DAC %u, IO_LOCK %u,\n"
	       "                        ADC_BUF_EN %u, ADC_BUF_PRECH %u\n",
	       g, adc_range(), dac_range(), g >> 6 & 1u, g >> 7 & 1u,
	       g >> 8 & 1u, g >> 9 & 1u);
	printf("    PD_REF_CTRL  0x%04X: internal reference %s, PD_ALL %u, DAC powered down 0x%02X\n",
	       pd, pd >> 9 & 1u ? "ON (drives VREF)" : "off", pd >> 10 & 1u,
	       pd & 0xffu);
	printf("    LDAC_MODE    0x%04X: %u%u\n", chip.reg[C_LDAC],
	       chip.reg[C_LDAC] >> 1 & 1u, chip.reg[C_LDAC] & 1u);
	printf("    ADC_SEQ      0x%04X: REP %u, TEMP %u, channels 0x%02X\n", seq,
	       seq >> 9 & 1u, seq >> 8 & 1u, seq & 0xffu);
	printf("    GPIO_OUTPUT  0x%04X\n", chip.reg[C_GPIO_OUT]);
	for (n = 0; n < CHANNELS; n++) {
		functions(n, f, sizeof(f));
		printf("    I/O%u: %-16s (bits: %s)\n", n,
		       chip.funcs_ok ? fname(chip.func[n]) : "?", f);
		if (chip.funcs_ok && chip.func[n] == AD5593R_FUNC_OTHER)
			several = 1;
	}
	if (several)
		printf("    note: a pin that is \"other\" has no bit, or bits of several functions:\n"
		       "          it takes the last one written (p23); not a failure\n");
	if (chip.reg[C_LDAC] & 3u)
		printf("    note: LDAC_MODE is not 00: a DAC write waits in the input register\n");
	if (g >> 6 & 1u)
		printf("    note: ALL_DAC is 1: a DAC write goes to every DAC pin\n");
}

/* One get_dac, checked against the tap; *code is the code read. */
static int one_get_dac(unsigned n, float *v, unsigned *code)
{
	unsigned w;
	int r;
	char s[32];

	*v = T_SENTF;
	tap_on();
	r = ad5593r_get_dac(&chip.dev, n, opt.vref, v);
	tap_off();
	if (stop)
		return 0;
	w = tap_n() == 2 ? rx_word(1) : 0;
	if (r || tap_n() != 2 || !read_ok(0, P_REG_RD | C_GEN) ||
	    !read_ok(1, P_DAC_RD | n) || rx_word(0) != chip.reg[C_GEN] ||
	    w >> 12 != (8u | n) ||
	    !same_volts(*v, own_volts(w & 0xfffu, dac_range(), opt.vref))) {
		printf("    get_dac channel %u: %s, %.6f V\n", n,
		       rstr(r, s, sizeof(s)), (double)*v);
		tap_dump("      ");
		return 0;
	}
	*code = w & 0xfffu;
	return 1;
}

/* get_dac of every channel: GEN_CTRL_REG, then the DAC readback. */
static void dac_readback(void)
{
	unsigned n, bad = 0;
	float v;

	printf("  get_dac of the eight channels (the input registers)\n");
	for (n = 0; n < CHANNELS && !stop; n++) {
		if (!one_get_dac(n, &v, &chip.dac_code[n])) {
			bad++;
			continue;
		}
		chip.dac_v_ok[n] = 1;
		chip.dac_v[n] = v;
		printf("    I/O%u: DAC input 0x%03X", n, chip.dac_code[n]);
		if (chip.reg[C_DAC] >> n & 1u)
			printf(" = %.6f V", (double)v);
		printf("\n");
	}
	if (stop)
		return;
	check("get_dac, channels 0-7: GEN_CTRL_REG, then 0x5n; mark 1 n; x range x vref / 4096",
	      bad == 0);
	chip.dacs_ok = bad == 0;
}

struct worker {
	pthread_t th;
	unsigned id;
	unsigned errors, mismatches;
};

/* Two channels per thread: get_dac of each, alternately. */
static void *worker_fn(void *arg)
{
	struct worker *wk = arg;
	unsigned k, n;
	float v;

	for (k = 0; k < ROUNDS && !stop; k++) {
		n = 2 * wk->id + (k & 1u);
		if (ad5593r_get_dac(&chip.dev, n, opt.vref, &v))
			wk->errors++;
		else if (!same_volts(v, own_volts(chip.dac_code[n], dac_range(),
						  opt.vref)))
			wk->mismatches++;
	}
	return NULL;
}

static void threads(void)
{
	struct worker wk[THREADS];
	sigset_t all, old;
	unsigned i, j, errors = 0, mism = 0, bad = 0, switches = 0, pairs = 0;
	int started = 0;

	printf("  %d threads on the same instance, two channels each, %d get_dac each\n",
	       THREADS, ROUNDS);
	sigfillset(&all);
	pthread_sigmask(SIG_BLOCK, &all, &old);
	tap_on();
	for (i = 0; i < THREADS; i++) {
		memset(&wk[i], 0, sizeof(wk[i]));
		wk[i].id = i;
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
		mism += wk[i].mismatches;
	}
	/* Pairs: GEN_CTRL_REG, then a DAC of the same thread's channels. */
	for (i = 0; i + 1 < tap_n(); i += 2) {
		const struct tap_entry *a = &tlog.e[i], *b = &tlog.e[i + 1];
		int id = -1;

		if (i > 0 && !pthread_equal(a->thread, tlog.e[i - 1].thread))
			switches++;
		for (j = 0; j < (unsigned)started; j++)
			if (pthread_equal(a->thread, wk[j].th))
				id = (int)j;
		pairs++;
		if (id < 0 || !pthread_equal(a->thread, b->thread) ||
		    !read_ok(i, P_REG_RD | C_GEN) ||
		    (b->tx[0] != (P_DAC_RD | (2u * (unsigned)id)) &&
		     b->tx[0] != (P_DAC_RD | (2u * (unsigned)id + 1u))) ||
		    !read_ok(i + 1, b->tx[0]))
			bad++;
	}
	printf("    %d threads started, %u pairs in the log, %u thread switches\n",
	       started, pairs, switches);
	check("threads: all started", started == THREADS);
	check("threads: no error", errors == 0);
	check("threads: every value is the one read before", mism == 0);
	check("threads: tap saw every transaction",
	      tlog.count == (unsigned)started * ROUNDS * 2);
	check("threads: each DAC read right after its GEN_CTRL_REG, own channels",
	      bad == 0 && pairs == (unsigned)started * ROUNDS);
}

static void read_only_part(void)
{
	unsigned w0 = guard.writes;

	printf("  the 13 readable control registers (register layer), twice each\n");
	registers();
	if (!stop && chip.regs_ok)
		pin_functions();
	if (!stop && chip.regs_ok)
		print_config();
	if (!stop && chip.regs_ok)
		dac_readback();
	if (!stop && chip.dacs_ok && chip.funcs_ok)
		threads();
	chip.read_only_writes = guard.writes - w0;
	if (stop)
		return;
	printf("    %u writes in the read-only part\n", chip.read_only_writes);
	check("read-only part: no write, only pointer bytes (guard)",
	      chip.read_only_writes == 0);
}

/* --- restores, by the program's own transfers ---------------------------- */

static void restore_seq(void)
{
	unsigned now = 0;
	int t, r, rr;
	char s[32];

	if (!chip.seq_dirty)
		return;
	for (t = 0; t < RESTORE_TRIES && chip.seq_dirty; t++) {
		rr = own_read(P_REG_RD | C_ADC_SEQ, &now);
		chip.seq_after_read = 1;
		chip.seq_after_r = rr;
		chip.seq_after = now;
		if (!rr && now == chip.seq_saved) {
			chip.seq_dirty = 0;
			break;
		}
		r = own_write(P_ADC_SEQ, chip.seq_saved);
		rr = own_read(P_REG_RD | C_ADC_SEQ, &now);
		chip.seq_after_r = rr;
		chip.seq_after = now;
		printf("  ADC_SEQ written back to 0x%04X: write %s, reads 0x%04X\n",
		       chip.seq_saved, rstr(r, s, sizeof(s)), now);
		if (!r && !rr && now == chip.seq_saved)
			chip.seq_dirty = 0;
	}
	check("ADC_SEQ has its original value", !chip.seq_dirty);
}

static void restore_dac(void)
{
	unsigned n, now, left = 0;
	int t, r, rr;
	char s[32];

	if (!chip.dac_dirty)
		return;
	for (n = 0; n < CHANNELS; n++) {
		if (!(chip.dac_written >> n & 1u))
			continue;
		for (t = 0; t < RESTORE_TRIES; t++) {
			now = 0;
			rr = own_read(P_DAC_RD | n, &now);
			if (!rr && now == (0x8000u | n << 12 | chip.dac_code[n]))
				break;
			r = own_write(P_DAC_WR | n, chip.dac_code[n]);
			printf("  DAC %u written back to 0x%03X: %s\n", n,
			       chip.dac_code[n], rstr(r, s, sizeof(s)));
		}
		if (t == RESTORE_TRIES)
			left++;
	}
	if (!left)
		chip.dac_dirty = 0;
	check("every DAC input register has its original code", !chip.dac_dirty);
}

static void restore_od(void)
{
	unsigned now = 0;
	int t, r, rr;
	char s[32], s2[32];

	if (!chip.od_dirty)
		return;
	for (t = 0; t < RESTORE_TRIES && chip.od_dirty; t++) {
		rr = own_read(P_REG_RD | C_OD, &now);
		if (!rr && now == chip.od_saved) {
			chip.od_dirty = 0;
			break;
		}
		r = own_write(C_OD, chip.od_saved);
		rr = own_read(P_REG_RD | C_OD, &now);
		printf("  GPIO_OPENDRAIN_CONFIG written back to 0x%04X: write %s, read %s, 0x%04X\n",
		       chip.od_saved, rstr(r, s, sizeof(s)), rstr(rr, s2, sizeof(s2)),
		       now);
		if (!r && !rr && now == chip.od_saved)
			chip.od_dirty = 0;
	}
	check("GPIO_OPENDRAIN_CONFIG has its original value", !chip.od_dirty);
}

/* What each write of the library that was not expected left, read now. */
static void read_lib_bad(void)
{
	unsigned i, p, w = 0;

	for (i = 0; i < lib_bad.n && i < LIST_MAX; i++) {
		p = lib_bad.tx[i][0];
		lib_bad.now_r[i] = 1;
		if (lib_bad.len[i] != 3)
			continue;
		if ((p & 0xf0u) == 0 && reg_readable(p)) {
			lib_bad.now_r[i] = own_read(P_REG_RD | p, &w);
			lib_bad.now[i] = w;
		} else if ((p & 0xf8u) == P_DAC_WR) {
			lib_bad.now_r[i] = own_read(P_DAC_RD | (p & 7u), &w);
			lib_bad.now[i] = w & 0xfffu;
		}
	}
}

/* "DAC_CONFIG", "DAC 3", "pointer 0x40". */
static const char *ptr_name(const uint8_t *tx, size_t len, char *buf,
			    size_t size)
{
	if (len == 3 && (tx[0] & 0xf0u) == 0)
		snprintf(buf, size, "%s", reg_names[tx[0]]);
	else if (len == 3 && (tx[0] & 0xf8u) == P_DAC_WR)
		snprintf(buf, size, "DAC_%u_INPUT", tx[0] & 7u);
	else
		snprintf(buf, size, "pointer_0x%02X_%u_bytes", tx[0],
			 (unsigned)len);
	return buf;
}

static const char *outcome(int f0)
{
	return aborted ? "aborted" : stop ? "interrupted" :
	       failures > f0 ? "failed" : "tested";
}

/* --- level 1: the digital inputs ----------------------------------------- */

static void lines_part(void)
{
	unsigned levels = T_SENT32;
	int r, f0 = failures;
	char s[32];

	chip.input_pins = pins_with(AD5593R_FUNC_INPUT, AD5593R_FUNC_OUTPUT_INPUT,
				    AD5593R_FUNC_OPEN_DRAIN_INPUT);
	printf("  digital inputs (-l): the pins that are input, output_input or open_drain_input\n");
	if (!chip.input_pins) {
		printf("    no pin is a digital input: nothing read\n");
		chip.lines = "no_input_pins";
		return;
	}
	guard_set(G_LINES, 0, 0);
	tap_on();
	r = ad5593r_read_lines(&chip.dev, &levels);
	tap_off();
	guard_set(G_READ, 0, 0);
	tap_dump("      ");
	if (stop) {
		chip.lines = outcome(f0);
		return;
	}
	check("read_lines: one read, pointer 0x60, levels = the second byte",
	      r == 0 && tap_n() == 1 && read_ok(0, P_GPIO_RD) &&
	      levels == (rx_word(0) & 0xffu));
	printf("    read_lines %s, levels 0x%02X; input pins 0x%02X\n",
	       rstr(r, s, sizeof(s)), levels, chip.input_pins);
	if (!r && tap_n() == 1) {
		chip.lines_read = 1;
		chip.lines_word = rx_word(0);
		chip.lines_levels = levels;
	}
	chip.lines = outcome(f0);
}

/* --- level 2: the ADC inputs and the temperature ------------------------- */

static void one_input(unsigned n)
{
	unsigned code = T_SENT32;
	float v = T_SENTF;
	int r, rv = -EINVAL, f0 = failures;
	char s[32], s2[32];

	guard_set(G_INPUTS, 1u << n, 0);
	tap_on();
	r = ad5593r_read_adc_code(&chip.dev, n, &code);
	tap_off();
	tap_dump("      ");
	if (stop)
		return;
	check("read_adc_code: ADC_SEQ = the channel, pointer 0x40, mark 0 n",
	      r == 0 && tap_n() == 2 && write_ok(0, P_ADC_SEQ, 1u << n) &&
	      read_ok(1, P_ADC_RD) && rx_word(1) >> 12 == n &&
	      code == (rx_word(1) & 0xfffu));
	if (failures == f0) {
		tap_on();
		rv = ad5593r_read_adc(&chip.dev, n, opt.vref, &v);
		tap_off();
		tap_dump("      ");
		if (stop)
			return;
		check("read_adc: GEN_CTRL_REG, ADC_SEQ, pointer 0x40; x range x vref / 4096",
		      rv == 0 && tap_n() == 3 && read_ok(0, P_REG_RD | C_GEN) &&
		      write_ok(1, P_ADC_SEQ, 1u << n) && read_ok(2, P_ADC_RD) &&
		      rx_word(2) >> 12 == n &&
		      same_volts(v, own_volts(rx_word(2) & 0xfffu,
					      (rx_word(0) & 0x20u) ? 2u : 1u,
					      opt.vref)));
	}
	printf("    I/O%u: read_adc_code %s, 0x%03X; read_adc %s, %.6f V\n", n,
	       rstr(r, s, sizeof(s)), code, rstr(rv, s2, sizeof(s2)), (double)v);
	if (!r && !rv && failures == f0) {
		chip.adc_ok[n] = 1;
		chip.adc_code[n] = code;
		chip.adc_v[n] = v;
	}
}

/* The two formulas of p19, as printed, by the ADC range. */
static double own_celsius(unsigned code, unsigned range, double vref)
{
	if (range == 1)
		return 25.0 + ((double)code - (0.5 / vref) * 4095.0) /
			      (2.654 * (2.5 / vref));
	return 25.0 + ((double)code - (0.5 / (2.0 * vref)) * 4095.0) /
		      (1.327 * (2.5 / vref));
}

static void temperature(void)
{
	unsigned range;
	float c = T_SENTF;
	double want = 0.0, d = 1.0;
	int r;
	char s[32];

	guard_set(G_INPUTS, SEQ_TEMP, 0);
	tap_on();
	r = ad5593r_read_temperature(&chip.dev, opt.vref, &c);
	tap_off();
	tap_dump("      ");
	if (stop)
		return;
	if (tap_n() == 3) {
		range = (rx_word(0) & 0x20u) ? 2u : 1u;
		want = own_celsius(rx_word(2) & 0xfffu, range, (double)opt.vref);
		d = (double)c - want;
	}
	check("read_temperature: GEN_CTRL_REG, ADC_SEQ = TEMP, pointer 0x40, mark 8; p19",
	      r == 0 && tap_n() == 3 && read_ok(0, P_REG_RD | C_GEN) &&
	      write_ok(1, P_ADC_SEQ, SEQ_TEMP) && read_ok(2, P_ADC_RD) &&
	      rx_word(2) >> 12 == 8u && d < 1e-3 && d > -1e-3);
	printf("    temperature: read_temperature %s, code 0x%03X, %.2f C\n",
	       rstr(r, s, sizeof(s)), tap_n() == 3 ? rx_word(2) & 0xfffu : 0u,
	       (double)c);
	if (!r && tap_n() == 3) {
		chip.temp_ok = 1;
		chip.temp_code = rx_word(2) & 0xfffu;
		chip.temp_c = c;
		if (!(c >= -40.0f && c <= 105.0f))
			printf("    note: outside -40 to +105 C, the range of the indicator (p5)\n");
	}
}

/*
 * get_dac of channel 0 with ADC_SEQ as the library leaves it (TEMP, after
 * read_temperature). The datasheet reads a DAC back only with no sequence
 * running (p24) and does not say what it gives otherwise: a measurement,
 * where -EBADMSG (another mark) is a result, not a failure.
 */
static void dac_in_sequence(void)
{
	float v = T_SENTF;
	char s[32];

	tap_on();
	chip.dac_seq_r = ad5593r_get_dac(&chip.dev, 0, opt.vref, &v);
	tap_off();
	tap_dump("      ");
	if (stop)
		return;
	chip.dac_seq_read = 1;
	chip.dac_seq_word = tap_n() == 2 ? rx_word(1) : 0;
	printf("    get_dac of channel 0 with ADC_SEQ 0x%04X: %s, word 0x%04X (read-only part: 0x%04X)\n",
	       SEQ_TEMP, rstr(chip.dac_seq_r, s, sizeof(s)), chip.dac_seq_word,
	       0x8000u | chip.dac_code[0]);
	check("get_dac with ADC_SEQ as the library left it: 0 or -EBADMSG",
	      chip.dac_seq_r == 0 || chip.dac_seq_r == -EBADMSG);
}

static void inputs_part(void)
{
	const struct ad5593r_reg *seq = creg("ADC_SEQ");
	uint32_t now = 0;
	unsigned n, mask;
	int r, f0 = failures;

	mask = pins_with(AD5593R_FUNC_ADC, AD5593R_FUNC_DAC_ADC,
			 AD5593R_FUNC_ADC);
	printf("  ADC inputs (-i): the pins that are adc or dac_adc, and the temperature\n");
	chip.inputs = "error";
	if (!mask)
		printf("    no pin is adc or dac_adc: only the temperature\n");
	tap_on();
	r = ad5593r_read_reg(&chip.dev, seq, 0, &now);
	tap_off();
	if (stop || r || tap_n() != 1 || !read_ok(0, P_REG_RD | C_ADC_SEQ)) {
		check("ADC_SEQ read before writing it", 0);
		chip.inputs = outcome(f0);
		return;
	}
	chip.seq_saved = rx_word(0);
	printf("    ADC_SEQ before: 0x%04X; ADC pins 0x%02X\n", chip.seq_saved,
	       mask);
	i2c_lock(bus);
	guard.seq = chip.seq_saved;
	i2c_unlock(bus);
	chip.seq_dirty = chip.seq_wrote = 1;

	/* Stops at the first failure. */
	for (n = 0; n < CHANNELS && !stop && failures == f0; n++)
		if (mask >> n & 1u)
			one_input(n);
	if (!stop && failures == f0)
		temperature();
	if (!stop && failures == f0)
		dac_in_sequence();

	/* Back to the saved value, by the register layer: write_reg, update_reg. */
	if (!stop && failures == f0) {
		guard_set(G_INPUTS, chip.seq_saved, 0);
		tap_on();
		r = ad5593r_write_reg(&chip.dev, seq, 0, chip.seq_saved);
		tap_off();
		tap_dump("      ");
		check("write_reg ADC_SEQ, the saved value: one write 02 hi lo",
		      r == 0 && tap_n() == 1 && write_ok(0, P_ADC_SEQ, chip.seq_saved));
	}
	if (!stop && failures == f0) {
		tap_on();
		r = ad5593r_update_reg(&chip.dev, seq, 0, 0, 0);
		tap_off();
		tap_dump("      ");
		check("update_reg ADC_SEQ, mask 0: reads 0x72, writes what it read",
		      r == 0 && tap_n() == 2 && read_ok(0, P_REG_RD | C_ADC_SEQ) &&
		      rx_word(0) == chip.seq_saved &&
		      write_ok(1, P_ADC_SEQ, chip.seq_saved));
	}
	if (!stop && failures == f0) {
		chip.seq_after_r = ad5593r_read_reg(&chip.dev, seq, 0, &now);
		chip.seq_after_read = 1;
		chip.seq_after = now;
		if (!chip.seq_after_r && now == chip.seq_saved)
			chip.seq_dirty = 0;
		check("ADC_SEQ reads its value from before",
		      !chip.seq_after_r && now == chip.seq_saved);
	}
	chip.inputs = outcome(f0);
	guard_set(G_READ, 0, 0);
	restore_seq();
}

/* --- level 3: the DAC outputs with their own codes ----------------------- */

static void outputs_part(void)
{
	unsigned n, mask, ldac = chip.reg[C_LDAC] & 3u;
	unsigned code = 0, back = 0;
	float v, v2;
	int r, f0 = failures;

	mask = pins_with(AD5593R_FUNC_DAC, AD5593R_FUNC_DAC_ADC,
			 AD5593R_FUNC_DAC);
	printf("  DAC outputs (-o): each pin that is dac or dac_adc written with the code it holds\n");
	chip.outputs = "error";
	if (ldac > 1) {
		printf("    LDAC_MODE is %u%u, not 00 or 01: nothing written\n",
		       ldac >> 1, ldac & 1u);
		chip.outputs = "skipped_ldac_mode";
		return;
	}
	if (chip.reg[C_GEN] >> 6 & 1u) {
		printf("    ALL_DAC is 1: a write would go to every DAC; nothing written\n");
		chip.outputs = "skipped_all_dac";
		return;
	}
	if (!mask) {
		printf("    no pin is dac or dac_adc: nothing written\n");
		chip.outputs = "no_dac_channels";
		return;
	}

	/* Stops at the first failure. */
	for (n = 0; n < CHANNELS && !stop && failures == f0; n++) {
		if (!(mask >> n & 1u))
			continue;
		if (!one_get_dac(n, &v, &code) || code != chip.dac_code[n]) {
			check("get_dac before writing: the code of the read-only part",
			      0);
			break;
		}
		printf("    I/O%u: code 0x%03X, %.6f V; set_dac %.6f V\n", n, code,
		       (double)v, (double)v);
		guard_set(G_OUTPUTS, code, n);
		chip.dac_dirty = chip.dac_wrote = 1;
		chip.dac_written |= 1u << n;
		tap_on();
		r = ad5593r_set_dac(&chip.dev, n, opt.vref, v);
		tap_off();
		tap_dump("      ");
		guard_set(G_READ, 0, 0);
		if (stop)
			break;
		check("set_dac: GEN_CTRL_REG, then one write 1n hi lo of the same code",
		      r == 0 && tap_n() == 2 && read_ok(0, P_REG_RD | C_GEN) &&
		      write_ok(1, P_DAC_WR | n, code));
		if (failures > f0)
			break;
		r = one_get_dac(n, &v2, &back);
		if (stop)
			break;
		check("... get_dac reads back the same code and volts",
		      r && back == code && v2 == v);
		printf("    I/O%u: reads back 0x%03X, %.6f V\n", n, back, (double)v2);
		if (failures == f0)
			chip.rewritten++;
	}
	chip.outputs = outcome(f0);
	restore_dac();
}

/* --- level 4: is the open-drain bit kept on a pin that is not an output? -- */

static void opendrain_part(void)
{
	const struct ad5593r_reg *gc = creg("GPIO_CONFIG");
	const struct ad5593r_reg *od = creg("GPIO_OPENDRAIN_CONFIG");
	unsigned bit = 1u << opt.pin, probe;
	uint32_t a = 0, b = 0;
	int r, rb, f0 = failures;
	char s[32];

	printf("  open-drain bit on I/O%u, not a digital output (-g): kept or not?\n",
	       opt.pin);
	chip.opendrain = "error";
	if (chip.reg[C_GEN] >> 7 & 1u) {
		printf("    IO_LOCK is 1: the write would be ignored; nothing written\n");
		chip.opendrain = "skipped_io_lock";
		return;
	}
	tap_on();
	r = ad5593r_read_reg(&chip.dev, gc, 0, &a);
	rb = ad5593r_read_reg(&chip.dev, od, 0, &b);
	tap_off();
	tap_dump("      ");
	if (stop || r || rb || tap_n() != 2 || !read_ok(0, P_REG_RD | C_GPO) ||
	    !read_ok(1, P_REG_RD | C_OD) || a != rx_word(0) ||
	    b != rx_word(1)) {
		if (!stop)
			check("GPIO_CONFIG and GPIO_OPENDRAIN_CONFIG read before writing",
			      0);
		chip.opendrain = outcome(f0);
		return;
	}
	chip.od_read = 1;
	chip.od_gpio_config = rx_word(0);
	chip.od_saved = rx_word(1);
	printf("    GPIO_CONFIG 0x%04X, GPIO_OPENDRAIN_CONFIG 0x%04X\n",
	       chip.od_gpio_config, chip.od_saved);
	if (chip.od_gpio_config & bit) {
		printf("    I/O%u is a digital output: nothing written\n", opt.pin);
		chip.opendrain = "skipped_output";
		return;
	}
	if (chip.od_saved & bit) {
		printf("    the bit of I/O%u is already 1: nothing written\n", opt.pin);
		chip.opendrain = "skipped_already_set";
		return;
	}
	if (stop) {
		chip.opendrain = outcome(f0);
		return;
	}
	probe = chip.od_saved | bit;
	i2c_lock(bus);
	guard.od = chip.od_saved;
	i2c_unlock(bus);
	guard_set(G_OPENDRAIN, probe, 0);
	chip.od_dirty = chip.od_wrote = 1;

	tap_on();
	r = ad5593r_write_reg(&chip.dev, od, 0, probe);
	tap_off();
	tap_dump("      ");
	if (!stop)
		check("write_reg GPIO_OPENDRAIN_CONFIG, the pin's bit set: one write 0C hi lo",
		      r == 0 && tap_n() == 1 && write_ok(0, C_OD, probe));
	if (!stop && failures == f0) {
		tap_on();
		r = ad5593r_read_reg(&chip.dev, od, 0, &b);
		tap_off();
		tap_dump("      ");
		if (!stop) {
			check("GPIO_OPENDRAIN_CONFIG read back after the write",
			      r == 0 && tap_n() == 1 &&
			      read_ok(0, P_REG_RD | C_OD) && b == rx_word(0));
			if (failures == f0) {
				chip.od_back_read = 1;
				chip.od_back = rx_word(0);
				printf("    wrote 0x%04X, reads 0x%04X: bit of I/O%u %s\n",
				       probe, chip.od_back, opt.pin,
				       chip.od_back & bit ? "KEPT" : "NOT kept");
			}
		}
	}

	/* Back to the saved value, by the register layer. */
	if (!stop && failures == f0) {
		guard_set(G_OPENDRAIN, chip.od_saved, 0);
		tap_on();
		r = ad5593r_write_reg(&chip.dev, od, 0, chip.od_saved);
		tap_off();
		tap_dump("      ");
		if (!stop)
			check("write_reg GPIO_OPENDRAIN_CONFIG, the saved value: one write 0C hi lo",
			      r == 0 && tap_n() == 1 &&
			      write_ok(0, C_OD, chip.od_saved));
	}
	/* Confirmed by the bytes on the bus (tap), not by the library. */
	if (!stop && failures == f0) {
		tap_on();
		r = ad5593r_read_reg(&chip.dev, od, 0, &b);
		tap_off();
		tap_dump("      ");
		if (!stop) {
			int ok = !r && tap_n() == 1 &&
				 read_ok(0, P_REG_RD | C_OD) &&
				 rx_word(0) == chip.od_saved && b == rx_word(0);

			if (ok)
				chip.od_dirty = 0;
			printf("    GPIO_OPENDRAIN_CONFIG now: %s, 0x%04X\n",
			       rstr(r, s, sizeof(s)),
			       tap_n() == 1 ? rx_word(0) : (unsigned)b);
			check("GPIO_OPENDRAIN_CONFIG reads its value from before",
			      ok);
		}
	}
	chip.opendrain = outcome(f0);
	guard_set(G_READ, 0, 0);
	/* After any failure or a signal: the program's own transfers. */
	restore_od();
}

/* --- run ----------------------------------------------------------------- */

static void run_chip(void)
{
	int f0 = failures;

	printf("\nChip at 0x%02X (vref %.4f V)\n", opt.addr, (double)opt.vref);
	chip.state = "error";
	chip.lines = chip.inputs = chip.outputs = chip.opendrain = "skipped";
	i2c_lock(bus);
	guard.addr = opt.addr;
	guard.mode = G_READ;
	i2c_unlock(bus);
	if (!init_chip())
		goto out;
	chip.state = "ok";
	read_only_part();
	/* The other levels run only after a clean read-only part. */
	if (opt.level != LEVEL_READ && !stop && failures) {
		printf("\n  the read-only part failed: %s NOT run\n",
		       level_opts[opt.level]);
		if (opt.level == LEVEL_LINES)
			chip.lines = "not_run";
		else if (opt.level == LEVEL_INPUTS)
			chip.inputs = "not_run";
		else if (opt.level == LEVEL_OUTPUTS)
			chip.outputs = "not_run";
		else
			chip.opendrain = "not_run";
	} else if (!stop && opt.level == LEVEL_LINES) {
		lines_part();
	} else if (!stop && opt.level == LEVEL_INPUTS) {
		inputs_part();
	} else if (!stop && opt.level == LEVEL_OUTPUTS) {
		outputs_part();
	} else if (!stop && opt.level == LEVEL_OPENDRAIN) {
		opendrain_part();
	}
	/* Also after an abort or a signal. */
	guard_set(G_READ, 0, 0);
	restore_seq();
	restore_dac();
	restore_od();
	if (stop && !aborted)
		chip.state = "interrupted";
out:
	if (aborted)
		chip.state = "aborted";
	read_lib_bad();
	chip.failed = failures - f0;
}

static void summary(void)
{
	static const unsigned codes[13] = {
		C_NOP, C_ADC_SEQ, C_GEN, C_ADC, C_DAC, C_PULLDWN, C_LDAC, C_GPO,
		C_GPIO_OUT, C_GPI, C_PD_REF, C_OD, C_TS,
	};
	static const char *const keys[13] = {
		"nop", "adc_seq", "gen_ctrl", "adc_config", "dac_config",
		"pulldwn_config", "ldac_mode", "gpio_config", "gpio_output",
		"gpio_input", "pd_ref_ctrl", "opendrain_config", "io_ts_config",
	};
	unsigned g = chip.reg[C_GEN], pd = chip.reg[C_PD_REF], k, n;
	char s[32], f[96];

	printf("SUMMARY addr=0x%02X state=%s", opt.addr, chip.state);
	if (!chip.dev.magic)
		printf(" errno=%s", sstr(chip.init_r, s, sizeof(s)));
	printf(" init_reads=%u init_writes=%u", chip.init_reads, chip.init_writes);
	if (chip.dev.magic)
		printf(" read_only_writes=%u", chip.read_only_writes);
	printf(" vref_v=%.4f level=%s lines=%s inputs=%s outputs=%s opendrain_probe=%s seq_restored=%s opendrain_restored=%s dac_restored=%s library_unexpected_writes=%u failed=%d\n",
	       (double)opt.vref, level_names[opt.level], chip.lines,
	       chip.inputs, chip.outputs, chip.opendrain,
	       chip.seq_dirty ? "NO" : chip.seq_wrote ? "yes" : "n/a",
	       chip.od_dirty ? "NO" : chip.od_wrote ? "yes" : "n/a",
	       chip.dac_dirty ? "NO" : chip.dac_wrote ? "yes" : "n/a",
	       lib_bad.n, chip.failed);
	for (k = 0; k < lib_bad.n && k < LIST_MAX; k++) {
		printf("SUMMARY library_write register=%s value=0x%02X%02X",
		       ptr_name(lib_bad.tx[k], lib_bad.len[k], f, sizeof(f)),
		       lib_bad.tx[k][1], lib_bad.tx[k][2]);
		if (lib_bad.now_r[k] == 1)
			printf(" now=NOT_READABLE\n");
		else if (lib_bad.now_r[k])
			printf(" now=%s\n", sstr(lib_bad.now_r[k], s, sizeof(s)));
		else
			printf(" now=0x%04X\n", lib_bad.now[k]);
	}
	if (!chip.dev.magic || !chip.regs_ok)
		return;

	printf("SUMMARY regs");
	for (k = 0; k < 13; k++)
		printf(" %s=0x%04X", keys[k], chip.reg[codes[k]]);
	printf("\n");
	printf("SUMMARY config adc_range=x%u dac_range=x%u internal_ref=%s pd_all=%u dac_powered_down=0x%02X io_lock=%u all_dac=%u ldac_mode=%u%u adc_buffer=%u adc_precharge=%u seq_rep=%u seq_temp=%u seq_channels=0x%02X\n",
	       adc_range(), dac_range(), pd >> 9 & 1u ? "on" : "off",
	       pd >> 10 & 1u, pd & 0xffu, g >> 7 & 1u, g >> 6 & 1u,
	       chip.reg[C_LDAC] >> 1 & 1u, chip.reg[C_LDAC] & 1u, g >> 8 & 1u,
	       g >> 9 & 1u, chip.reg[C_ADC_SEQ] >> 9 & 1u,
	       chip.reg[C_ADC_SEQ] >> 8 & 1u, chip.reg[C_ADC_SEQ] & 0xffu);
	if (chip.funcs_ok) {
		printf("SUMMARY functions");
		for (n = 0; n < CHANNELS; n++) {
			printf(" io%u=%s", n, fname(chip.func[n]));
			if (chip.func[n] == AD5593R_FUNC_OTHER)
				printf(":%s", functions(n, f, sizeof(f)));
		}
		printf("\n");
	}
	if (chip.lines_read)
		printf("SUMMARY lines input_pins=0x%02X levels=0x%02X word=0x%04X\n",
		       chip.input_pins, chip.lines_levels & chip.input_pins,
		       chip.lines_word);
	if (chip.dacs_ok) {
		printf("SUMMARY dac_input");
		for (n = 0; n < CHANNELS; n++) {
			printf(" io%u_code=0x%03X", n, chip.dac_code[n]);
			if ((chip.reg[C_DAC] >> n & 1u) && chip.dac_v_ok[n])
				printf(" io%u_v=%.6f", n, (double)chip.dac_v[n]);
		}
		printf("\n");
	}
	if (chip.seq_wrote) {
		printf("SUMMARY inputs seq_before=0x%04X", chip.seq_saved);
		if (!chip.seq_after_read)
			printf(" seq_after=NOT_READ");
		else if (chip.seq_after_r)
			printf(" seq_after=%s", sstr(chip.seq_after_r, s, sizeof(s)));
		else
			printf(" seq_after=0x%04X", chip.seq_after);
		for (n = 0; n < CHANNELS; n++)
			if (chip.adc_ok[n])
				printf(" io%u_code=0x%03X io%u_v=%.6f", n,
				       chip.adc_code[n], n, (double)chip.adc_v[n]);
		if (chip.temp_ok)
			printf(" temp_code=0x%03X temp_c=%.2f", chip.temp_code,
			       (double)chip.temp_c);
		else
			printf(" temp=NOT_READ");
		printf("\n");
		if (chip.dac_seq_read)
			printf("SUMMARY dac_readback_in_sequence adc_seq=0x%04X result=%s word=0x%04X same_as_before=%s\n",
			       SEQ_TEMP, sstr(chip.dac_seq_r, s, sizeof(s)),
			       chip.dac_seq_word,
			       chip.dac_seq_word == (0x8000u | chip.dac_code[0]) ?
			       "yes" : "no");
	}
	if (opt.level == LEVEL_OUTPUTS)
		printf("SUMMARY outputs ldac_mode=%u%u all_dac=%u dac_channels=0x%02X rewritten=%u\n",
		       chip.reg[C_LDAC] >> 1 & 1u, chip.reg[C_LDAC] & 1u,
		       g >> 6 & 1u, chip.reg[C_DAC] & 0xffu, chip.rewritten);
	if (chip.od_read) {
		printf("SUMMARY opendrain pin=%u gpio_config=0x%04X before=0x%04X",
		       opt.pin, chip.od_gpio_config, chip.od_saved);
		if (chip.od_back_read)
			printf(" written=0x%04X read_back=0x%04X bit_kept=%s\n",
			       chip.od_saved | 1u << opt.pin, chip.od_back,
			       chip.od_back >> opt.pin & 1u ? "yes" : "no");
		else
			printf(" bit_kept=NOT_MEASURED\n");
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
	printf("usage: %s -b bus [-a addr] [-v vref] [-l | -i | -o | -g pin]\n"
	       "  -b bus    /dev/i2c-<bus>; required\n"
	       "  -a addr   10 or 11 (hex), the address set by the A0 pin. Default 10\n"
	       "  -v vref   reference voltage of the chip, in V, 1 to 5.5. Default 2.5;\n"
	       "            required with -i and -o\n"
	       "  (none)    reads only: control registers, pin functions, DAC input\n"
	       "            registers\n"
	       "  -l        also reads the digital inputs (pointer 0x60); reads only\n"
	       "  -i        also WRITES ADC_SEQ to convert the ADC pins and the\n"
	       "            temperature, and writes back its value\n"
	       "  -o        also WRITES each DAC pin with the code it holds\n"
	       "  -g pin    0 to 7, not a digital output: also WRITES its bit of\n"
	       "            GPIO_OPENDRAIN_CONFIG, reads it back, writes it back\n",
	       argv0);
}

static int parse(int argc, char **argv)
{
	unsigned long v;
	double d;
	char *end;
	int c, levels = 0;

	opt.vref = 2.5f;
	opt.addr = 0x10;
	while ((c = getopt(argc, argv, "b:a:v:liog:")) != -1) {
		switch (c) {
		case 'b':
			v = strtoul(optarg, &end, 10);
			if (*end || end == optarg || v > 99 || opt.have_bus)
				return -1;
			opt.bus = (unsigned)v;
			opt.have_bus = 1;
			break;
		case 'a':
			v = strtoul(optarg, &end, 16);
			if (*end || end == optarg || (v != 0x10 && v != 0x11) ||
			    opt.have_addr)
				return -1;
			opt.addr = (unsigned)v;
			opt.have_addr = 1;
			break;
		case 'v':
			d = strtod(optarg, &end);
			if (*end || end == optarg || !(d >= 1.0 && d <= 5.5) ||
			    opt.have_vref)
				return -1;
			opt.vref = (float)d;
			opt.have_vref = 1;
			break;
		case 'l':
			opt.level = LEVEL_LINES;
			levels++;
			break;
		case 'i':
			opt.level = LEVEL_INPUTS;
			levels++;
			break;
		case 'o':
			opt.level = LEVEL_OUTPUTS;
			levels++;
			break;
		case 'g':
			v = strtoul(optarg, &end, 10);
			if (*end || end == optarg || v > 7)
				return -1;
			opt.pin = (unsigned)v;
			opt.level = LEVEL_OPENDRAIN;
			levels++;
			break;
		default:
			return -1;
		}
	}
	if (optind != argc || levels > 1 || !opt.have_bus)
		return -1;
	if ((opt.level == LEVEL_INPUTS || opt.level == LEVEL_OUTPUTS) &&
	    !opt.have_vref)
		return -1;
	return 0;
}

/* Descriptor 0 on /dev/null: see test/test_ad5593r.c. */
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
	char path[32], s[32], f[64];
	unsigned i, theirs = 0;
	int r, f0, null_ok, tested;

	setvbuf(stdout, NULL, _IOLBF, 0);
	null_ok = stdin_to_null() == 0;
	printf("ad5593r_check %s (i2c %s)\n", ad5593r_version(), i2c_version());
	if (parse(argc, argv)) {
		usage(argv[0]);
		printf("\nRESULT: FAIL (bad options)\n");
		return 1;
	}
	printf("options: bus %u, address 0x%02X%s, vref %.4f V%s, level %s (%s)\n",
	       opt.bus, opt.addr, opt.have_addr ? "" : " (default)",
	       (double)opt.vref, opt.have_vref ? "" : " (default)",
	       level_names[opt.level],
	       opt.level == LEVEL_READ ? "reads only, writes only pointer bytes" :
	       opt.level == LEVEL_LINES ?
	       "reads only, also the digital inputs" :
	       opt.level == LEVEL_INPUTS ?
	       "WRITES ADC_SEQ to convert, then its value back" :
	       opt.level == LEVEL_OUTPUTS ?
	       "WRITES each DAC with the code it holds" :
	       "WRITES one bit of GPIO_OPENDRAIN_CONFIG, then its value back");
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

	run_chip();
	tested = chip.dev.magic != 0;

	i2c_set_tap(bus, NULL, NULL);
	r = i2c_close(bus);
	check("i2c_close", r == 0);

	printf("\n");
	summary();
	printf("SUMMARY bus=%u open=ok chips_tested=%d\n", opt.bus, tested);

	if (chip.seq_dirty)
		printf("\nWARNING: ADC_SEQ NOT restored (was 0x%04X)\n",
		       chip.seq_saved);
	if (chip.dac_dirty)
		printf("\nWARNING: a DAC input register NOT restored (see the lines above)\n");
	if (chip.od_dirty)
		printf("\nWARNING: GPIO_OPENDRAIN_CONFIG NOT restored (was 0x%04X)\n",
		       chip.od_saved);
	for (i = 0; i < lib_bad.n && i < LIST_MAX; i++) {
		printf("\nWARNING: LIBRARY WRITE not expected: %02X %02X %02X (%s = 0x%02X%02X)",
		       lib_bad.tx[i][0], lib_bad.tx[i][1], lib_bad.tx[i][2],
		       ptr_name(lib_bad.tx[i], lib_bad.len[i], f, sizeof(f)),
		       lib_bad.tx[i][1], lib_bad.tx[i][2]);
		if (lib_bad.now_r[i] == 1)
			printf("; that register cannot be read back\n");
		else if (lib_bad.now_r[i])
			printf("; reading it back gave %s\n",
			       rstr(lib_bad.now_r[i], s, sizeof(s)));
		else
			printf("; it now reads 0x%04X\n", lib_bad.now[i]);
	}
	if (aborted) {
		printf("\nABORTED: %s\n", abort_why);
		for (i = 0; i < after.n && i < LIST_MAX; i++) {
			if (!after.own[i])
				theirs++;
			printf("AFTER ABORT: 0x%02X WRITE %02X %02X %02X (%s)\n",
			       opt.addr, after.tx[i][0], after.tx[i][1],
			       after.tx[i][2],
			       after.own[i] ? "the program: restore" :
			       "the LIBRARY: not expected");
		}
		printf("\nRESULT: FAIL (aborted: unexpected write or read; %u unexpected write(s) by the library, in LIBRARY WRITE; %u write(s) after the abort, %u by the program; %d failed)\n",
		       lib_bad.n, after.n, after.n - theirs, failures);
		return 1;
	}
	if (stop) {
		printf("\nRESULT: FAIL (interrupted, %d failed)\n", failures);
		return 1;
	}
	if (!tested) {
		printf("\nRESULT: FAIL (nothing tested: no AD5593R at 0x%02X, %d failed)\n",
		       opt.addr, failures);
		return 1;
	}
	printf("\nRESULT: %s (%d failed, level %s)\n", failures ? "FAIL" : "PASS",
	       failures, level_names[opt.level]);
	return failures ? 1 : 0;
}
