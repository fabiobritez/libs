/*
 * test_ad5593r - PC tests of what ad5593r does without a bus: the register
 * table, the conversions between codes and volts and to degrees, the words
 * of the bus (byte order, channel mark, 12 bits), the registers of each
 * pin function, and every argument check (none of those calls may reach
 * the bus). The bus functions are tested on
 * the board (ad5593r_check), which includes this file with
 * AD5593R_PURE_ONLY defined to run the same checks there.
 *
 * An initialized instance without a chip is built with the private magic
 * (src/private.h), which also has the conversions and the words: nothing
 * new in the public header. Its bus is a zeroed buffer that is not an open
 * adapter; sound validation never touches it. If a check were missing, i2c
 * would take its zeroed mutex and ioctl() descriptor 0, which main() points
 * at /dev/null: -ENOTTY, a FAIL.
 *
 * The references are typed from device/ad5593r/REGISTROS.md and the
 * datasheet, not taken from src/.
 */
#ifndef AD5593R_PURE_ONLY
#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "ad5593r.h"

static int failures;

static void check(const char *name, int ok)
{
	printf("  %-60s %s\n", name, ok ? "ok" : "FAIL");
	if (!ok)
		failures++;
}
#endif

#include "../src/private.h"

#define T_SENT32 0xa5a5a5a5u
#define T_SENTF 1234.5f

static union {
	long double ld;
	void *p;
	long long ll;
	unsigned char b[65536];
} t_fake_bus_mem;

#define T_FAKE_BUS ((struct i2c *)(void *)&t_fake_bus_mem)

/* An initialized instance without a chip. */
static void t_fake_dev(struct ad5593r *d)
{
	memset(d, 0, sizeof(*d));
	d->bus = T_FAKE_BUS;
	d->addr = 0x10;
	d->magic = AD5593R_MAGIC;
}

#define T_N(a) (sizeof(a) / sizeof((a)[0]))

/* --- table --------------------------------------------------------------- */

#define X_R AD5593R_REG_R
#define X_W AD5593R_REG_W
#define X_EFFECT AD5593R_REG_EFFECT
#define X_LIVE AD5593R_REG_LIVE
#define X_DANGER AD5593R_REG_DANGER
#define X_CLEARS AD5593R_REG_CLEARS

struct row {
	unsigned code;
	const char *name;
	unsigned size, flags;
};

/*
 * Generated from REGISTROS.md by test/gen_rows.py (its rules are in the
 * script) and pasted here.
 */
/* 14 rows */
static const struct row rows[] = {
	{ 0x0, "NOP", 2, X_R | X_W },
	{ 0x2, "ADC_SEQ", 2, X_R | X_W },
	{ 0x3, "GEN_CTRL_REG", 2, X_R | X_W | X_EFFECT | X_DANGER },
	{ 0x4, "ADC_CONFIG", 2, X_R | X_W | X_EFFECT | X_DANGER },
	{ 0x5, "DAC_CONFIG", 2, X_R | X_W | X_EFFECT | X_DANGER },
	{ 0x6, "PULLDWN_CONFIG", 2, X_R | X_W | X_EFFECT | X_DANGER },
	{ 0x7, "LDAC_MODE", 2, X_R | X_W | X_LIVE | X_EFFECT },
	{ 0x8, "GPIO_CONFIG", 2, X_R | X_W | X_EFFECT | X_DANGER },
	{ 0x9, "GPIO_OUTPUT", 2, X_R | X_W | X_EFFECT },
	{ 0xa, "GPIO_INPUT", 2, X_R | X_W | X_EFFECT | X_DANGER },
	{ 0xb, "PD_REF_CTRL", 2, X_R | X_W | X_EFFECT | X_DANGER },
	{ 0xc, "GPIO_OPENDRAIN_CONFIG", 2, X_R | X_W | X_EFFECT | X_DANGER },
	{ 0xd, "IO_TS_CONFIG", 2, X_R | X_W | X_EFFECT | X_DANGER },
	{ 0xf, "SW_RESET", 2, X_W | X_EFFECT | X_DANGER | X_CLEARS },
};

static void test_table(void)
{
	struct ad5593r d;
	const struct ad5593r_reg *r;
	unsigned k;
	int n, i, j, rows_ok = 1, found = 1, unique = 1;

	t_fake_dev(&d);
	printf("\nRegister table\n");
	n = ad5593r_reg_count(&d);
	check("reg_count is 14 (the control registers)", n == (int)T_N(rows));
	check("reg_at(-1) and reg_at(count) are NULL",
	      ad5593r_reg_at(&d, -1) == NULL && ad5593r_reg_at(&d, n) == NULL);
	for (k = 0; k < T_N(rows); k++) {
		const struct row *e = &rows[k];

		r = ad5593r_reg_find(&d, e->name);
		if (!r || strcmp(r->name, e->name) || strcmp(r->unit, "") ||
		    r->code != e->code || r->size != e->size || r->pages != 0 ||
		    r->flags != e->flags) {
			printf("    row %s: %s", e->name, r ? "differs" : "missing");
			if (r)
				printf(" (flags 0x%x, expected 0x%x)", r->flags,
				       e->flags);
			printf("\n");
			rows_ok = 0;
		}
	}
	for (i = 0; i < n; i++) {
		r = ad5593r_reg_at(&d, i);
		if (!r || ad5593r_reg_find(&d, r->name) != r)
			found = 0;
		for (j = 0; r && j < i; j++)
			if (ad5593r_reg_at(&d, j)->code == r->code ||
			    !strcmp(ad5593r_reg_at(&d, j)->name, r->name))
				unique = 0;
	}
	check("the 14 rows of REGISTROS.md: code, name, unit, size, pages, flags",
	      rows_ok);
	check("names and codes are unique; reg_at(i) is reg_find(its name)",
	      found && unique);
	check("reg_find of an unknown name, lower case, DAC_WR or NULL: NULL",
	      ad5593r_reg_find(&d, "DAC_WR") == NULL &&
	      ad5593r_reg_find(&d, "nop") == NULL &&
	      ad5593r_reg_find(&d, "") == NULL &&
	      ad5593r_reg_find(&d, NULL) == NULL);
}

/* --- words --------------------------------------------------------------- */

static void test_words(void)
{
	uint8_t tx[3], rx[2];
	unsigned w, m, c, bad = 0;

	printf("\nWords of the bus (src/private.h)\n");
	ad5593r_frame(0x12, 0x0abc, tx);
	check("write: pointer, then MSB, then LSB (0x12 0x0ABC: 12 0A BC)",
	      tx[0] == 0x12 && tx[1] == 0x0a && tx[2] == 0xbc);
	ad5593r_frame(0x0f, 0x0dac, tx);
	check("the reset frame of p26: 0F 0D AC",
	      tx[0] == 0x0f && tx[1] == 0x0d && tx[2] == 0xac);
	ad5593r_frame(0x05, 0x0082, tx);
	check("figure 40, I/O1 and I/O7 as DAC: 05 00 82",
	      tx[0] == 0x05 && tx[1] == 0x00 && tx[2] == 0x82);
	rx[0] = 0xa1;
	rx[1] = 0x23;
	check("read: the first byte is the MSB (A1 23 is 0xA123)",
	      ad5593r_word(rx) == 0xa123);

	c = T_SENT32;
	check("ADC word of channel 3 (0x3ABC): code 0xABC",
	      ad5593r_word_code(0x3abc, 3, &c) == 0 && c == 0xabc);
	check("DAC readback of channel 2 (figure 41, 0b1010...): code 0x123",
	      ad5593r_word_code(0xa123, 8 | 2, &c) == 0 && c == 0x123);
	c = T_SENT32;
	check("another channel, an ADC word for a DAC one, a DAC one for an ADC one: -EBADMSG",
	      ad5593r_word_code(0x3abc, 2, &c) == -EBADMSG &&
	      ad5593r_word_code(0x2123, 8 | 2, &c) == -EBADMSG &&
	      ad5593r_word_code(0xbabc, 3, &c) == -EBADMSG &&
	      ad5593r_word_code(0x8333, 0, &c) == -EBADMSG &&
	      ad5593r_word_code(0x10000, 0, &c) == -EBADMSG && c == T_SENT32);
	/* Every word against every mark: the mark is b[15:12], the code b[11:0]. */
	for (w = 0; w < 0x10000; w++)
		for (m = 0; m < 16; m++) {
			c = T_SENT32;
			if (w >> 12 == m) {
				if (ad5593r_word_code(w, m, &c) || c != (w & 0xfff))
					bad++;
			} else if (ad5593r_word_code(w, m, &c) != -EBADMSG ||
				   c != T_SENT32) {
				bad++;
			}
		}
	check("the 65536 words against the 16 marks", bad == 0);
}

/* --- conversions --------------------------------------------------------- */

static const float t_vrefs[] = { 1.0f, 2.048f, 2.5f, 3.0f, 3.3f, 4.096f, 5.0f, 5.5f };

static int t_code_is(float v, unsigned gain, float vref, unsigned want)
{
	unsigned got = T_SENT32;

	return ad5593r_v_to_code(v, gain, vref, &got) == 0 && got == want;
}

static int t_refused(float v, unsigned gain, float vref, int err)
{
	unsigned got = T_SENT32;

	return ad5593r_v_to_code(v, gain, vref, &got) == err && got == T_SENT32;
}

/* The next float up or down, for a positive finite f. */
static float t_next(float f, int up)
{
	uint32_t u;

	memcpy(&u, &f, sizeof(u));
	u = up ? u + 1 : u - 1;
	memcpy(&f, &u, sizeof(f));
	return f;
}

/* f is the float nearest to x (f and x positive, or both 0). */
static int t_nearest(float f, double x)
{
	double d, lo, hi;

	if (x == 0.0)
		return f == 0.0f;
	d = (double)f - x;
	lo = (double)t_next(f, 0) - x;
	hi = (double)t_next(f, 1) - x;
	if (d < 0)
		d = -d;
	if (lo < 0)
		lo = -lo;
	if (hi < 0)
		hi = -hi;
	return d <= lo && d <= hi;
}

static void test_volts(void)
{
	float inf = 1e30f * 1e30f, nan = inf - inf, vref, lsb, v;
	unsigned k, g, c, back;
	int trip = 1, near = 1, exact = 1, edges = 1;

	printf("\nCodes and volts, both ranges (DAC eq. 3, p17; ADC the same)\n");
	check("2.5 V x1: 2048 is 1.25 V, 4095 is 2.4993896484375 V, 8 is 4.8828125 mV",
	      ad5593r_code_to_v(2048, 1, 2.5f) == 1.25f &&
	      ad5593r_code_to_v(4095, 1, 2.5f) == 2.4993896484375f &&
	      ad5593r_code_to_v(8, 1, 2.5f) == 0.0048828125f &&
	      ad5593r_code_to_v(0, 1, 2.5f) == 0.0f);
	check("2.5 V x2: 2048 is 2.5 V, 4095 is 4.998779296875 V, 1 is 1.220703125 mV",
	      ad5593r_code_to_v(2048, 2, 2.5f) == 2.5f &&
	      ad5593r_code_to_v(4095, 2, 2.5f) == 4.998779296875f &&
	      ad5593r_code_to_v(1, 2, 2.5f) == 0.001220703125f);
	check("1 V and 5 V: 4096 steps of vref / 4096, times the range",
	      ad5593r_code_to_v(1024, 1, 1.0f) == 0.25f &&
	      ad5593r_code_to_v(1024, 2, 5.0f) == 2.5f &&
	      ad5593r_code_to_v(4095, 2, 5.0f) == 9.99755859375f);
	check("the volts of 2048 (x1, 2.5 V) and of 1024 (x2) are 2048 and 1024",
	      t_code_is(1.25f, 1, 2.5f, 2048) && t_code_is(1.25f, 2, 2.5f, 1024) &&
	      t_code_is(0.0f, 1, 2.5f, 0) && t_code_is(2.4993896484375f, 1, 2.5f, 4095));

	for (k = 0; k < T_N(t_vrefs); k++)
		for (g = 1; g <= 2; g++) {
			vref = t_vrefs[k];
			lsb = (float)g * vref / 4096.0f;
			for (c = 0; c <= 0xfff; c++) {
				v = ad5593r_code_to_v(c, g, vref);
				if (!t_nearest(v, (double)c * g * (double)vref / 4096.0))
					exact = 0;
				if (ad5593r_v_to_code(v, g, vref, &back) || back != c)
					trip = 0;
				if (!t_code_is(v + 0.4f * lsb, g, vref, c) ||
				    !(c == 0 || t_code_is(v - 0.4f * lsb, g, vref, c)) ||
				    !(c == 0xfff || t_code_is(v + 0.6f * lsb, g, vref, c + 1)) ||
				    !(c == 0 || t_code_is(v - 0.6f * lsb, g, vref, c - 1)))
					near = 0;
			}
			edges = edges && t_code_is(-0.4f * lsb, g, vref, 0) &&
				t_refused(-0.6f * lsb, g, vref, -ERANGE) &&
				t_code_is(4095.4f * lsb, g, vref, 0xfff) &&
				t_refused(4095.6f * lsb, g, vref, -ERANGE) &&
				t_refused((float)g * vref, g, vref, -ERANGE) &&
				t_refused(-1.0f, g, vref, -ERANGE) &&
				t_refused(1e30f, g, vref, -ERANGE) &&
				t_refused(inf, g, vref, -ERANGE) &&
				t_refused(-inf, g, vref, -ERANGE) &&
				t_refused(nan, g, vref, -ERANGE);
		}
	check("8 references, both ranges: every code decodes to the nearest float",
	      exact);
	check("... and encodes back to itself", trip);
	check("... rounds to the nearest code (0.4 and 0.6 of a step)", near);
	check("... half a step beyond 0 or 4095, full scale and NaN: -ERANGE",
	      edges);
	check("... output unchanged on error", edges);
	/* Exact half steps: 0.5, 1.5 and 2.5 steps of 2.5 V / 4096. */
	check("ties to even: 0.5 step is 0, 1.5 is 2, 2.5 is 2",
	      t_code_is(0.5f * 2.5f / 4096.0f, 1, 2.5f, 0) &&
	      t_code_is(1.5f * 2.5f / 4096.0f, 1, 2.5f, 2) &&
	      t_code_is(2.5f * 2.5f / 4096.0f, 1, 2.5f, 2));
	check("exactly half a step: below 0 gives 0, above 4095 -ERANGE (tie to 4096)",
	      t_code_is(-0.5f * 2.5f / 4096.0f, 1, 2.5f, 0) &&
	      t_refused(4095.5f * 2.5f / 4096.0f, 1, 2.5f, -ERANGE) &&
	      t_code_is(-0.5f * 5.0f / 4096.0f, 2, 2.5f, 0) &&
	      t_refused(4095.5f * 5.0f / 4096.0f, 2, 2.5f, -ERANGE));
	check("only b5 (ADC) and b4 (DAC) of GEN_CTRL_REG select the range",
	      ad5593r_adc_gain(0x0020) == 2 && ad5593r_adc_gain(0xffdf) == 1 &&
	      ad5593r_dac_gain(0x0010) == 2 && ad5593r_dac_gain(0xffef) == 1 &&
	      ad5593r_adc_gain(0x0010) == 1 && ad5593r_dac_gain(0x0020) == 1);
	check("vref from 1 to 5.5 V; 0.999, 5.501, 0, -2.5, inf, NaN refused",
	      ad5593r_vref_ok(1.0f) && ad5593r_vref_ok(5.5f) &&
	      ad5593r_vref_ok(2.5f) && !ad5593r_vref_ok(0.999f) &&
	      !ad5593r_vref_ok(5.501f) && !ad5593r_vref_ok(0.0f) &&
	      !ad5593r_vref_ok(-2.5f) && !ad5593r_vref_ok(inf) &&
	      !ad5593r_vref_ok(nan));
}

/* --- temperature --------------------------------------------------------- */

/* The two formulas of p19, as printed: gain 1 and gain 2. */
static double t_celsius(unsigned code, unsigned gain, double vref)
{
	if (gain == 1)
		return 25.0 + ((double)code - (0.5 / vref) * 4095.0) /
			      (2.654 * (2.5 / vref));
	return 25.0 + ((double)code - (0.5 / (2.0 * vref)) * 4095.0) /
		      (1.327 * (2.5 / vref));
}

/* Within 1e-6 of want, relative, or of 1 C near 0: a float rounding. */
static int t_close(float got, double want)
{
	double d = (double)got - want, m = want < 0 ? -want : want;

	if (d < 0)
		d = -d;
	return d <= 1e-6 * (m > 1.0 ? m : 1.0);
}

static void test_temperature(void)
{
	unsigned k, g, c;
	int ok = 1;

	printf("\nTemperature indicator (p19)\n");
	check("2.5 V, gain 1: code 819 is 25 C, 645 is -40.56 C, 1035 is 106.39 C",
	      ad5593r_code_to_celsius(819, 1, 2.5f) == 25.0f &&
	      t_close(ad5593r_code_to_celsius(645, 1, 2.5f), -40.5614167) &&
	      t_close(ad5593r_code_to_celsius(1035, 1, 2.5f), 106.3865863));
	check("gain 2: 2.5 V, 409 is 24.6232 C and 410 25.3768 C; 1.25 V, 819 is 25 C",
	      t_close(ad5593r_code_to_celsius(409, 2, 2.5f), 24.6232102) &&
	      t_close(ad5593r_code_to_celsius(410, 2, 2.5f), 25.3767898) &&
	      ad5593r_code_to_celsius(819, 2, 1.25f) == 25.0f);
	for (k = 0; k < T_N(t_vrefs); k++)
		for (g = 1; g <= 2; g++)
			for (c = 0; c <= 0xfff; c++)
				if (!t_close(ad5593r_code_to_celsius(c, g, t_vrefs[k]),
					     t_celsius(c, g, (double)t_vrefs[k])))
					ok = 0;
	check("8 references, both ranges, every code: the formulas of p19", ok);
}

/* --- pin functions ------------------------------------------------------- */

/* The registers of each function, typed from REGISTROS.md section 6. */
static const struct {
	unsigned function;
	unsigned codes;		/* bit c: register c */
} t_funcs[] = {
	{ AD5593R_FUNC_PULLDOWN, 1u << 0x6 },
	{ AD5593R_FUNC_ADC, 1u << 0x4 },
	{ AD5593R_FUNC_DAC, 1u << 0x5 },
	{ AD5593R_FUNC_DAC_ADC, 1u << 0x4 | 1u << 0x5 },
	{ AD5593R_FUNC_INPUT, 1u << 0xa },
	{ AD5593R_FUNC_OUTPUT, 1u << 0x8 },
	{ AD5593R_FUNC_OPEN_DRAIN, 1u << 0x8 | 1u << 0xc },
	{ AD5593R_FUNC_TRISTATE, 1u << 0xd },
	{ AD5593R_FUNC_OUTPUT_INPUT, 1u << 0x8 | 1u << 0xa },
	{ AD5593R_FUNC_OPEN_DRAIN_INPUT, 1u << 0x8 | 1u << 0xa | 1u << 0xc },
};

/* The registers of a pattern, as a set of codes. */
static unsigned t_codes(unsigned bits)
{
	unsigned k, codes = 0;

	for (k = 0; k < AD5593R_FN_REGS; k++)
		if (bits >> k & 1u)
			codes |= 1u << ad5593r_fn_reg(k);
	return codes;
}

/* Index of code in the write order, or 99. */
static unsigned t_pos(unsigned code)
{
	unsigned k;

	for (k = 0; k < AD5593R_FN_REGS; k++)
		if (ad5593r_fn_reg(k) == code)
			return k;
	return 99;
}

/*
 * The writes of set_function: from val (GPIO_INPUT, ADC_CONFIG, DAC_CONFIG,
 * GPIO_CONFIG, GPIO_OPENDRAIN_CONFIG, PULLDWN_CONFIG, IO_TS_CONFIG as read),
 * channel and function, the writes want (code, value), in order.
 */
static int t_writes(const unsigned val[7], unsigned ch, unsigned function,
		    const unsigned want[][2], unsigned n_want)
{
	struct ad5593r_wr w[AD5593R_FN_REGS];
	unsigned k, n;

	n = ad5593r_fn_writes(val, ch, ad5593r_func_bits(function), w);
	if (n != n_want)
		return 0;
	for (k = 0; k < n; k++)
		if (w[k].code != want[k][0] || w[k].value != want[k][1])
			return 0;
	return 1;
}

/* Pin 3 with the pattern bits, the other pins with no bit: the seven values. */
static void t_val(unsigned bits, unsigned val[7])
{
	unsigned k;

	for (k = 0; k < AD5593R_FN_REGS; k++)
		val[k] = (bits >> k & 1u) << 3;
}

/* Index of the write to code in w (n writes), or 99. */
static unsigned t_at(const struct ad5593r_wr w[], unsigned n, unsigned code)
{
	unsigned k;

	for (k = 0; k < n; k++)
		if (w[k].code == code)
			return k;
	return 99;
}

/*
 * Pin 3 from the pattern from to function to: 1 if, after some write but the
 * last, the pin has GPIO_CONFIG without GPIO_OPENDRAIN_CONFIG (push-pull).
 */
static int t_pushpull_between(unsigned from, unsigned to)
{
	struct ad5593r_wr w[AD5593R_FN_REGS];
	unsigned val[7], k, n, cfg, od;

	t_val(from, val);
	cfg = val[t_pos(0x8)] >> 3 & 1u;
	od = val[t_pos(0xc)] >> 3 & 1u;
	n = ad5593r_fn_writes(val, 3, ad5593r_func_bits(to), w);
	for (k = 0; k + 1 < n; k++) {
		if (w[k].code == 0x8)
			cfg = w[k].value >> 3 & 1u;
		if (w[k].code == 0xc)
			od = w[k].value >> 3 & 1u;
		if (cfg && !od)
			return 1;
	}
	return 0;
}

static void test_open_drain_order(void)
{
	static const unsigned not_out[] = {
		AD5593R_FUNC_PULLDOWN, AD5593R_FUNC_ADC, AD5593R_FUNC_DAC,
		AD5593R_FUNC_DAC_ADC, AD5593R_FUNC_INPUT, AD5593R_FUNC_TRISTATE,
	};
	static const unsigned od[] = {
		AD5593R_FUNC_OPEN_DRAIN, AD5593R_FUNC_OPEN_DRAIN_INPUT,
	};
	struct ad5593r_wr w[AD5593R_FN_REGS];
	unsigned val[7], i, j, p, t, n, pp;
	int in = 1, out = 1, never = 1;

	for (i = 0; i < T_N(not_out); i++)
		for (j = 0; j < T_N(od); j++) {
			t_val(ad5593r_func_bits(not_out[i]), val);
			n = ad5593r_fn_writes(val, 3, ad5593r_func_bits(od[j]), w);
			if (!(t_at(w, n, 0xc) < t_at(w, n, 0x8)) ||
			    t_at(w, n, 0x8) == 99)
				in = 0;
			t_val(ad5593r_func_bits(od[j]), val);
			n = ad5593r_fn_writes(val, 3,
					      ad5593r_func_bits(not_out[i]), w);
			if (!(t_at(w, n, 0x8) < t_at(w, n, 0xc)) ||
			    t_at(w, n, 0xc) == 99)
				out = 0;
		}
	check("to OPEN_DRAIN(_INPUT) from a non-output function: 0C set before 08",
	      in);
	check("from OPEN_DRAIN(_INPUT) to a non-output function: 08 cleared before 0C",
	      out);
	/*
	 * From each of the 128 patterns (the ten functions and OTHER) without
	 * GPIO_CONFIG alone of the two, to each function that is not push-pull.
	 */
	pp = 1u << t_pos(0x8);
	for (p = 0; p < 128; p++)
		for (t = 0; t < AD5593R_N_FUNCS; t++) {
			if ((p & (pp | 1u << t_pos(0xc))) == pp ||
			    t == AD5593R_FUNC_OUTPUT ||
			    t == AD5593R_FUNC_OUTPUT_INPUT)
				continue;
			if (t_pushpull_between(p, t))
				never = 0;
		}
	check("not push-pull, from 128 patterns: never a push-pull output in between",
	      never);
}

static void test_function_writes(void)
{
	static const unsigned reset[7] = { 0, 0, 0, 0, 0, 0xff, 0 };
	static const unsigned dac_adc0[7] = { 0, 1, 1, 0, 0, 0xfe, 0 };
	static const unsigned out_in2[7] = { 4, 0, 0, 4, 0, 0xfb, 0 };
	static const unsigned odi0[7] = { 1, 0, 0, 1, 1, 0xfe, 0 };
	static const unsigned mixed[7] = { 0, 0x01, 0, 0, 0, 0x82, 0 };
	static const unsigned a1[3][2] = { { 0x4, 0x0001 }, { 0x5, 0x0001 },
					   { 0x6, 0x00fe } };
	static const unsigned a2[2][2] = { { 0x4, 0x0003 }, { 0x6, 0x00fc } };
	static const unsigned b1[3][2] = { { 0xa, 0x0004 }, { 0x8, 0x0004 },
					   { 0x6, 0x00fb } };
	static const unsigned b2[2][2] = { { 0xa, 0x000c }, { 0x6, 0x00f3 } };
	static const unsigned c[4][2] = { { 0x5, 0x0001 }, { 0xa, 0x0000 },
					  { 0x8, 0x0000 }, { 0xc, 0x0000 } };
	static const unsigned d[3][2] = { { 0xc, 0x0080 }, { 0x8, 0x0080 },
					  { 0x6, 0x0002 } };
	static const unsigned e[1][2] = { { 0x4, 0x0001 } };

	printf("\nset_function: what it writes, from the registers read\n");
	check("pin 0 DAC_ADC after reset: 04 0001, 05 0001, then 06 00FE",
	      t_writes(reset, 0, AD5593R_FUNC_DAC_ADC, a1, 3));
	check("then pin 1 ADC: 04 0003 (rewrites pin 0's ADC bit), 06 00FC",
	      t_writes(dac_adc0, 1, AD5593R_FUNC_ADC, a2, 2));
	check("pin 2 OUTPUT_INPUT after reset: 0A 0004, 08 0004, 06 00FB",
	      t_writes(reset, 2, AD5593R_FUNC_OUTPUT_INPUT, b1, 3));
	check("then pin 3 INPUT: 0A 000C (rewrites pin 2's input bit), 06 00F3",
	      t_writes(out_in2, 3, AD5593R_FUNC_INPUT, b2, 2));
	check("pin 0 OPEN_DRAIN_INPUT to DAC: 05 first, then clears 0A, 08, 0C",
	      t_writes(odi0, 0, AD5593R_FUNC_DAC, c, 4));
	check("pin 7 OPEN_DRAIN, other pins kept: 0C 0080, 08 0080, 06 0002",
	      t_writes(mixed, 7, AD5593R_FUNC_OPEN_DRAIN, d, 3));
	check("the function it already has: one write, the same value",
	      t_writes(mixed, 0, AD5593R_FUNC_ADC, e, 1));
	test_open_drain_order();
}

static void test_functions(void)
{
	unsigned k, p, f, n = 0, codes = 0;
	int ok = 1, back = 1, others = 1;

	printf("\nPin functions (REGISTROS.md section 6)\n");
	for (k = 0; k < AD5593R_FN_REGS; k++)
		codes |= 1u << ad5593r_fn_reg(k);
	check("the seven function registers: 0x4, 0x5, 0x6, 0x8, 0xA, 0xC, 0xD",
	      codes == (1u << 0x4 | 1u << 0x5 | 1u << 0x6 | 1u << 0x8 |
			1u << 0xa | 1u << 0xc | 1u << 0xd));
	for (k = 0; k < T_N(t_funcs); k++)
		if (t_codes(ad5593r_func_bits(t_funcs[k].function)) !=
		    t_funcs[k].codes)
			ok = 0;
	check("each function sets the registers of the datasheet", ok);
	check("written in order: GPIO_INPUT before GPIO_CONFIG, ADC before DAC",
	      t_pos(0xa) < t_pos(0x8) && t_pos(0x4) < t_pos(0x5));
	check("OTHER and values above the list have no registers",
	      ad5593r_func_bits(AD5593R_FUNC_OTHER) == 0 &&
	      ad5593r_func_bits(10) == 0 && ad5593r_func_bits(0xffffffffu) == 0);
	/* Every pattern of the seven bits: a function, or OTHER. */
	for (p = 0; p < 128; p++) {
		f = ad5593r_func_of(p);
		if (f == AD5593R_FUNC_OTHER)
			continue;
		n++;
		if (ad5593r_func_bits(f) != p)
			back = 0;
	}
	for (k = 0; k < T_N(t_funcs); k++)
		if (ad5593r_func_of(ad5593r_func_bits(t_funcs[k].function)) !=
		    t_funcs[k].function)
			others = 0;
	check("the 128 patterns: 10 are a function, the rest OTHER", n == 10 && back);
	check("... each function reads back as itself", others);
	check("no bit, and pull-down with ADC, are OTHER",
	      ad5593r_func_of(0) == AD5593R_FUNC_OTHER &&
	      ad5593r_func_of(1u << t_pos(0x6) | 1u << t_pos(0x4)) ==
	      AD5593R_FUNC_OTHER);
}

/* --- no instance --------------------------------------------------------- */

static void test_no_instance(void)
{
	struct ad5593r z, other, nobus, d, *cases[4];
	const struct ad5593r_reg *seq;
	uint32_t raw = T_SENT32;
	unsigned u = T_SENT32;
	float f = T_SENTF;
	int i, ok = 1;

	printf("\nWithout an instance\n");
	t_fake_dev(&d);
	seq = ad5593r_reg_find(&d, "ADC_SEQ");
	memset(&z, 0, sizeof(z));
	t_fake_dev(&other);
	other.magic ^= 1;
	t_fake_dev(&nobus);
	nobus.bus = NULL;
	cases[0] = &z;
	cases[1] = &other;
	cases[2] = &nobus;
	cases[3] = NULL;
	for (i = 0; i < 4; i++) {
		struct ad5593r *c = cases[i];

		ok = ok && ad5593r_reg_count(c) == -EINVAL &&
		     ad5593r_reg_at(c, 0) == NULL &&
		     ad5593r_reg_find(c, "ADC_SEQ") == NULL &&
		     ad5593r_read_reg(c, seq, 0, &raw) == -EINVAL &&
		     ad5593r_write_reg(c, seq, 0, 1) == -EINVAL &&
		     ad5593r_update_reg(c, seq, 0, 1, 1) == -EINVAL &&
		     ad5593r_read_adc_code(c, 0, &u) == -EINVAL &&
		     ad5593r_read_adc(c, 0, 2.5f, &f) == -EINVAL &&
		     ad5593r_set_dac(c, 0, 2.5f, 1.0f) == -EINVAL &&
		     ad5593r_get_dac(c, 0, 2.5f, &f) == -EINVAL &&
		     ad5593r_read_temperature(c, 2.5f, &f) == -EINVAL &&
		     ad5593r_get_function(c, 0, &u) == -EINVAL &&
		     ad5593r_set_function(c, 0, AD5593R_FUNC_ADC) == -EINVAL &&
		     ad5593r_read_lines(c, &u) == -EINVAL &&
		     ad5593r_set_lines(c, 0) == -EINVAL;
	}
	check("zeroed, other magic, no bus, NULL: -EINVAL or NULL everywhere", ok);
	check("... outputs unchanged",
	      raw == T_SENT32 && u == T_SENT32 && f == T_SENTF);
}

/* --- arguments ----------------------------------------------------------- */

static void test_arguments(void)
{
	struct ad5593r d, copy;
	struct ad5593r_reg fake;
	const struct ad5593r_reg *seq, *rst, *gen;
	uint32_t raw = T_SENT32;
	unsigned u = T_SENT32;
	float f = T_SENTF, inf = 1e30f * 1e30f, nan = inf - inf;
	static const float bad_vref[] = { 0.0f, 0.999f, 5.501f, -2.5f, 1e30f };
	unsigned k;
	int ok;

	printf("\nArgument checks (none reaches the bus)\n");
	t_fake_dev(&d);
	seq = ad5593r_reg_find(&d, "ADC_SEQ");
	gen = ad5593r_reg_find(&d, "GEN_CTRL_REG");
	rst = ad5593r_reg_find(&d, "SW_RESET");
	fake = *seq;

	ok = ad5593r_read_reg(&d, seq, 1, &raw) == -EINVAL &&
	     ad5593r_read_reg(&d, seq, -1, &raw) == -EINVAL &&
	     ad5593r_write_reg(&d, seq, 1, 0) == -EINVAL &&
	     ad5593r_update_reg(&d, seq, 1, 1, 1) == -EINVAL;
	check("page other than 0: -EINVAL", ok);
	ok = ad5593r_read_reg(&d, &fake, 0, &raw) == -EINVAL &&
	     ad5593r_write_reg(&d, &fake, 0, 0) == -EINVAL &&
	     ad5593r_update_reg(&d, &fake, 0, 0, 0) == -EINVAL &&
	     ad5593r_read_reg(&d, NULL, 0, &raw) == -EINVAL &&
	     ad5593r_write_reg(&d, NULL, 0, 0) == -EINVAL;
	check("a descriptor that is not from the table, or NULL: -EINVAL", ok);
	ok = ad5593r_read_reg(&d, seq, 0, NULL) == -EINVAL &&
	     ad5593r_read_adc_code(&d, 0, NULL) == -EINVAL &&
	     ad5593r_read_adc(&d, 0, 2.5f, NULL) == -EINVAL &&
	     ad5593r_get_dac(&d, 0, 2.5f, NULL) == -EINVAL &&
	     ad5593r_read_temperature(&d, 2.5f, NULL) == -EINVAL &&
	     ad5593r_get_function(&d, 0, NULL) == -EINVAL &&
	     ad5593r_read_lines(&d, NULL) == -EINVAL;
	check("NULL output: -EINVAL", ok);
	ok = ad5593r_read_reg(&d, rst, 0, &raw) == -EACCES &&
	     ad5593r_update_reg(&d, rst, 0, 1, 0) == -EACCES;
	check("read_reg and update_reg of SW_RESET (write only): -EACCES", ok);
	ok = ad5593r_write_reg(&d, seq, 0, 0x10000) == -ERANGE &&
	     ad5593r_write_reg(&d, rst, 0, 0xffffffffu) == -ERANGE &&
	     ad5593r_update_reg(&d, gen, 0, 0x10000, 0) == -ERANGE &&
	     ad5593r_update_reg(&d, gen, 0, 0x00f0, 0x0100) == -EINVAL;
	check("raw or mask above 0xFFFF -ERANGE; val outside mask -EINVAL", ok);

	ok = ad5593r_read_adc_code(&d, 8, &u) == -EINVAL &&
	     ad5593r_read_adc_code(&d, 0xffffffffu, &u) == -EINVAL &&
	     ad5593r_read_adc(&d, 8, 2.5f, &f) == -EINVAL &&
	     ad5593r_set_dac(&d, 8, 2.5f, 1.0f) == -EINVAL &&
	     ad5593r_get_dac(&d, 8, 2.5f, &f) == -EINVAL &&
	     ad5593r_get_function(&d, 8, &u) == -EINVAL &&
	     ad5593r_get_function(&d, 0xffffffffu, &u) == -EINVAL &&
	     ad5593r_set_function(&d, 8, AD5593R_FUNC_PULLDOWN) == -EINVAL &&
	     ad5593r_set_function(&d, 0xffffffffu, AD5593R_FUNC_ADC) == -EINVAL;
	check("channel 8 and up: -EINVAL", ok);
	ok = ad5593r_set_function(&d, 0, AD5593R_FUNC_OTHER) == -EINVAL &&
	     ad5593r_set_function(&d, 0, 10) == -EINVAL &&
	     ad5593r_set_function(&d, 7, 0xffffffffu) == -EINVAL;
	check("set_function of OTHER or an unknown function: -EINVAL", ok);
	ok = ad5593r_set_lines(&d, 0x100) == -ERANGE &&
	     ad5593r_set_lines(&d, 0xffffffffu) == -ERANGE;
	check("set_lines above 0xFF: -ERANGE", ok);
	ok = 1;
	for (k = 0; k < T_N(bad_vref); k++)
		ok = ok && ad5593r_read_adc(&d, 0, bad_vref[k], &f) == -EINVAL &&
		     ad5593r_set_dac(&d, 0, bad_vref[k], 1.0f) == -EINVAL &&
		     ad5593r_get_dac(&d, 0, bad_vref[k], &f) == -EINVAL &&
		     ad5593r_read_temperature(&d, bad_vref[k], &f) == -EINVAL;
	ok = ok && ad5593r_read_adc(&d, 0, nan, &f) == -EINVAL &&
	     ad5593r_set_dac(&d, 0, inf, 1.0f) == -EINVAL &&
	     ad5593r_get_dac(&d, 0, nan, &f) == -EINVAL &&
	     ad5593r_read_adc(&d, 0, inf, &f) == -EINVAL &&
	     ad5593r_read_temperature(&d, nan, &f) == -EINVAL &&
	     ad5593r_read_temperature(&d, inf, &f) == -EINVAL;
	check("vref outside 1 to 5.5 V, infinite or NaN: -EINVAL", ok);
	check("set_dac with NaN volts: -EINVAL, before the bus",
	      ad5593r_set_dac(&d, 0, 2.5f, nan) == -EINVAL);
	check("... every output unchanged",
	      raw == T_SENT32 && u == T_SENT32 && f == T_SENTF);

	copy = d;
	ok = ad5593r_init(NULL, T_FAKE_BUS, 0x10) == -EINVAL &&
	     ad5593r_init(&d, NULL, 0x10) == -EINVAL &&
	     ad5593r_init(&d, T_FAKE_BUS, 0x80) == -EINVAL &&
	     ad5593r_init(&d, T_FAKE_BUS, 0x110) == -EINVAL;
	check("init: NULL, address above 0x7F: -EINVAL", ok);
	ok = ad5593r_init(&d, T_FAKE_BUS, 0x00) == -ENODEV &&
	     ad5593r_init(&d, T_FAKE_BUS, 0x0f) == -ENODEV &&
	     ad5593r_init(&d, T_FAKE_BUS, 0x12) == -ENODEV &&
	     ad5593r_init(&d, T_FAKE_BUS, 0x7f) == -ENODEV;
	check("init: an address other than 0x10 and 0x11: -ENODEV, not read", ok);
	check("... instance unchanged", memcmp(&copy, &d, sizeof(d)) == 0);
}

static void test_version(void)
{
	char want[32];

	printf("\nVersion\n");
	snprintf(want, sizeof(want), "%d.%d.%d+", AD5593R_VERSION_MAJOR,
		 AD5593R_VERSION_MINOR, AD5593R_VERSION_PATCH);
	check("ad5593r_version() matches the header",
	      strncmp(ad5593r_version(), want, strlen(want)) == 0);
}

static void pure_tests(void)
{
	test_version();
	test_table();
	test_words();
	test_volts();
	test_temperature();
	test_functions();
	test_function_writes();
	test_no_instance();
	test_arguments();
}

#ifndef AD5593R_PURE_ONLY
int main(void)
{
	int fd = open("/dev/null", O_RDWR);

	/* A call that hangs on the fake bus must fail the build, not hang it. */
	alarm(60);

	/* Descriptor 0 on /dev/null: see the top of this file. */
	if (fd < 0 || (fd != 0 && dup2(fd, 0) < 0)) {
		printf("cannot put /dev/null on descriptor 0\n");
		return 1;
	}
	if (fd != 0)
		close(fd);
	printf("test_ad5593r %s\n", ad5593r_version());
	pure_tests();
	printf("\nRESULT: %s (%d failed)\n", failures ? "FAIL" : "PASS",
	       failures);
	return failures ? 1 : 0;
}
#endif
