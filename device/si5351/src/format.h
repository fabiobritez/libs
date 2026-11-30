/*
 * The divider arithmetic of the Si5351 (REGISTROS.md sections 5 and 6),
 * without the bus. Private to the library and to its tests: si5351.c and
 * test/test_si5351.c include it, so the PC tests check the same code that
 * the functional layer runs, on register images built by hand.
 *
 * An image is registers 15 to 92, as one burst read gives them. The P1, P2,
 * P3 parameters are integers; the ratio a + b/c is an exact fraction of
 * 64-bit integers; only the frequency in Hz goes through double.
 */
#ifndef SI5351_FORMAT_H
#define SI5351_FORMAT_H

#include <errno.h>
#include <stdint.h>

#define FMT_FIRST 15
#define FMT_LEN 78		/* registers 15 to 92 */
#define FMT_REG(img, r) ((img)[(r) - FMT_FIRST])

#define FMT_C_MAX 1048575u	/* 20 bits: the largest c */
#define FMT_VCO_MIN 600e6	/* AN619 p2 */
#define FMT_VCO_MAX 900e6
#define FMT_OUT_MIN 2500.0	/* datasheet p10 */
#define FMT_OUT_MAX 200e6

/* What a divider plan does with MSx_INT or FBx_INT. */
#define FMT_INT_KEEP 0u		/* even integer: either mode works */
#define FMT_INT_SET 1u		/* divide by 4: integer mode required */
#define FMT_INT_CLEAR 2u	/* fractional or odd: fractional mode */

struct fmt_plan {
	uint32_t p1, p2, p3;
	unsigned rdiv;		/* Rx_DIV: R = 2^rdiv */
	unsigned divby4;	/* MSx_DIVBY4: 3 or 0 */
	unsigned int_mode;	/* FMT_INT_* */
};

/* P1, P2, P3 of the 8 registers of a divider block (MSNx or MS0-5). */
static void fmt_params_get(const uint8_t *b, uint32_t *p1, uint32_t *p2,
			   uint32_t *p3)
{
	*p3 = (uint32_t)(b[5] >> 4) << 16 | (uint32_t)b[0] << 8 | b[1];
	*p1 = (uint32_t)(b[2] & 3u) << 16 | (uint32_t)b[3] << 8 | b[4];
	*p2 = (uint32_t)(b[5] & 15u) << 16 | (uint32_t)b[6] << 8 | b[7];
}

/* The reverse; keeps bits 7:2 of b[2] (R, DIVBY4, reserved). */
static void fmt_params_put(uint8_t *b, uint32_t p1, uint32_t p2, uint32_t p3)
{
	b[0] = (uint8_t)(p3 >> 8);
	b[1] = (uint8_t)p3;
	b[2] = (uint8_t)((b[2] & 0xfcu) | (p1 >> 16 & 3u));
	b[3] = (uint8_t)(p1 >> 8);
	b[4] = (uint8_t)p1;
	b[5] = (uint8_t)((p3 >> 16 & 15u) << 4 | (p2 >> 16 & 15u));
	b[6] = (uint8_t)(p2 >> 8);
	b[7] = (uint8_t)p2;
}

/* a + b/c to P1, P2, P3 (AN619 p3, p5); a >= 4, b < c <= FMT_C_MAX. */
static void fmt_encode(uint32_t a, uint32_t b, uint32_t c, uint32_t *p1,
		       uint32_t *p2, uint32_t *p3)
{
	uint64_t f = (uint64_t)128 * b / c;

	*p1 = (uint32_t)((uint64_t)128 * a + f - 512);
	*p2 = (uint32_t)((uint64_t)128 * b - (uint64_t)c * f);
	*p3 = c;
}

/*
 * P1, P2, P3 to a + b/c = (P1 + 512 + P2 / P3) / 128, as num / den.
 * -ERANGE if P3 is 0.
 */
static int fmt_decode(uint32_t p1, uint32_t p2, uint32_t p3, uint64_t *num,
		      uint64_t *den)
{
	if (p3 == 0)
		return -ERANGE;
	*num = ((uint64_t)p1 + 512) * p3 + p2;
	*den = (uint64_t)128 * p3;
	return 0;
}

/* |f - h/k| */
static double fmt_err(double f, uint64_t h, uint64_t k)
{
	double e = f - (double)h / (double)k;

	return e < 0.0 ? -e : e;
}

/*
 * x (0 <= x < 2^31, else -ERANGE, nothing written) as a + b/c, b/c the closest fraction to the fractional
 * part with c up to 1048575: its continued fraction, cut at the last
 * convergent that fits, or the semiconvergent after it when that is
 * closer. b/c is in lowest terms: an integer gives b = 0, c = 1, and 0.25
 * gives 1/4.
 */
static int fmt_approx(double x, uint32_t *a, uint32_t *b, uint32_t *c)
{
	uint64_t h0 = 0, k0 = 1, h1 = 1, k1 = 0, h, k, t, m;
	uint32_t ia;
	double f, y;
	int i;

	/* Bounded before any conversion to an integer. */
	if (!(x >= 0.0 && x < 2147483648.0))
		return -ERANGE;
	ia = (uint32_t)x;
	f = x - (double)ia;
	y = f;

	for (i = 0; i < 64; i++) {
		if (y >= 4294967296.0)
			break;		/* f is h1/k1 to far below 1/c^2 */
		t = (uint64_t)y;
		if (t * k1 + k0 > FMT_C_MAX) {
			m = (FMT_C_MAX - k0) / k1;
			if (m > 0 && fmt_err(f, m * h1 + h0, m * k1 + k0) <
					     fmt_err(f, h1, k1)) {
				h1 = m * h1 + h0;
				k1 = m * k1 + k0;
			}
			break;
		}
		h = t * h1 + h0;
		k = t * k1 + k0;
		h0 = h1;
		k0 = k1;
		h1 = h;
		k1 = k;
		y -= (double)t;
		if (y < 1e-12)
			break;		/* exact, to the double */
		y = 1.0 / y;
	}
	if (h1 >= k1) {
		ia++;
		h1 = 0;
		k1 = 1;
	}
	*a = ia;
	*b = (uint32_t)h1;
	*c = (uint32_t)k1;
	return 0;
}

/*
 * The feedback divider for a VCO of vco Hz from a PLL input of ref Hz:
 * vco 600 to 900 MHz and a + b/c 15 to 90, else -ERANGE. An even integer
 * keeps FBx_INT; anything else clears it.
 */
static int fmt_pll_plan(double ref, double vco, struct fmt_plan *pl)
{
	uint32_t a, b, c;
	double r;

	if (!(ref > 0.0) || !(vco >= FMT_VCO_MIN && vco <= FMT_VCO_MAX))
		return -ERANGE;
	r = vco / ref;
	if (!(r >= 15.0 && r <= 90.0))
		return -ERANGE;
	if (fmt_approx(r, &a, &b, &c))
		return -ERANGE;
	if (a < 15 || a > 90 || (a == 90 && b))
		return -ERANGE;
	fmt_encode(a, b, c, &pl->p1, &pl->p2, &pl->p3);
	pl->rdiv = 0;
	pl->divby4 = 0;
	pl->int_mode = b == 0 && a % 2 == 0 ? FMT_INT_KEEP : FMT_INT_CLEAR;
	return 0;
}

/*
 * Multisynth and R for an output of out Hz from a VCO of vco Hz: vco 600 to
 * 900 MHz, out 2.5 kHz to 200 MHz (so the divider stays below 360000); R the smallest of 1 to 128 that brings the divider to
 * 2048 or less (254 for Multisynth 6-7, ms67). Valid dividers: 4 (DIVBY4,
 * integer mode), 6, 8, 8 + 1/1048575 to 2048; for Multisynth 6-7, even
 * integers 6 to 254, in p1. Else -ERANGE.
 */
static int fmt_out_plan(double vco, double out, int ms67, struct fmt_plan *pl)
{
	struct fmt_plan p;
	uint32_t a = 0, b = 0, c = 1, max = ms67 ? 254u : 2048u;
	unsigned r;

	if (!(vco >= FMT_VCO_MIN && vco <= FMT_VCO_MAX) ||
	    !(out >= FMT_OUT_MIN && out <= FMT_OUT_MAX))
		return -ERANGE;
	/* The smallest R that brings the divider within range. */
	for (r = 0; r < 8; r++) {
		if (fmt_approx(vco / (out * (double)(1u << r)), &a, &b, &c))
			return -ERANGE;
		if (a < max || (a == max && b == 0))
			break;
	}
	if (r == 8)
		return -ERANGE;
	p.rdiv = r;
	p.divby4 = 0;
	p.int_mode = FMT_INT_KEEP;
	p.p1 = a;
	p.p2 = 0;
	p.p3 = 1;
	if (ms67) {
		if (b || a % 2 || a < 6)
			return -ERANGE;
	} else if (b == 0 && a == 4) {
		p.p1 = 0;
		p.divby4 = 3;
		p.int_mode = FMT_INT_SET;
	} else if (a < 8 || (a == 8 && b == 0)) {
		if (b || (a != 6 && a != 8))
			return -ERANGE;
		fmt_encode(a, 0, 1, &p.p1, &p.p2, &p.p3);
	} else {
		fmt_encode(a, b, c, &p.p1, &p.p2, &p.p3);
		if (b || a % 2)
			p.int_mode = FMT_INT_CLEAR;
	}
	*pl = p;
	return 0;
}

/*
 * The input of PLL pll: the crystal, or CLKIN / CLKIN_DIV (register 15).
 * -ENODATA if that reference is 0 (absent).
 */
static int fmt_ref_in(const uint8_t *img, unsigned pll, double xtal,
		      double clkin, double *in)
{
	unsigned r15 = FMT_REG(img, 15);

	if (r15 >> (2 + pll) & 1u) {
		if (!(clkin > 0.0))
			return -ENODATA;
		*in = clkin / (double)(1u << (r15 >> 6 & 3u));
	} else {
		if (!(xtal > 0.0))
			return -ENODATA;
		*in = xtal;
	}
	return 0;
}

/* The VCO of PLL pll, in Hz. */
static int fmt_pll_hz(const uint8_t *img, unsigned pll, double xtal,
		      double clkin, double *hz)
{
	uint32_t p1, p2, p3;
	uint64_t num = 0, den = 1;
	double in = 0.0;
	int r;

	r = fmt_ref_in(img, pll, xtal, clkin, &in);
	if (r)
		return r;
	fmt_params_get(&FMT_REG(img, 26 + 8 * pll), &p1, &p2, &p3);
	r = fmt_decode(p1, p2, p3, &num, &den);
	if (!r)
		*hz = in * (double)num / (double)den;
	return r;
}

/* The divider of Multisynth ms, 0 to 7, as num / den. */
static int fmt_ms_ratio(const uint8_t *img, unsigned ms, uint64_t *num,
			uint64_t *den)
{
	const uint8_t *b;
	uint32_t p1, p2, p3;
	unsigned d4;

	if (ms >= 6) {
		p1 = FMT_REG(img, 90 + ms - 6);
		if (p1 < 6 || p1 % 2)
			return -ERANGE;
		*num = p1;
		*den = 1;
		return 0;
	}
	b = &FMT_REG(img, 42 + 8 * ms);
	d4 = (unsigned)b[2] >> 2 & 3u;
	if (d4 == 3) {
		*num = 4;
		*den = 1;
		return 0;
	}
	if (d4 != 0)
		return -ERANGE;
	fmt_params_get(b, &p1, &p2, &p3);
	return fmt_decode(p1, p2, p3, num, den);
}

/* Rx_DIV of output clk. */
static unsigned fmt_rdiv(const uint8_t *img, unsigned clk)
{
	if (clk < 6)
		return (unsigned)FMT_REG(img, 44 + 8 * clk) >> 4 & 7u;
	return (unsigned)FMT_REG(img, 92) >> (clk == 6 ? 0u : 4u) & 7u;
}

/*
 * The frequency of output clk, 0 to 7: its source (CLKx_SRC) divided by
 * Rx. CLKIN is taken without CLKIN_DIV (REGISTROS.md D9). -ERANGE for a
 * reserved source or an invalid divider; -ENODATA without the reference.
 */
static int fmt_out_hz(const uint8_t *img, unsigned clk, double xtal,
		      double clkin, double *hz)
{
	unsigned src = (unsigned)FMT_REG(img, 16 + clk) >> 2 & 3u, ms = clk, pll;
	uint64_t num = 1, den = 1;
	double f = 0.0;
	int r;

	if (src == 0 || src == 1) {
		f = src == 0 ? xtal : clkin;
		if (!(f > 0.0))
			return -ENODATA;
	} else {
		if (src == 2) {
			if (clk == 0 || clk == 4)
				return -ERANGE;
			ms = clk < 4 ? 0u : 4u;
		}
		pll = (unsigned)FMT_REG(img, 16 + ms) >> 5 & 1u;
		r = fmt_pll_hz(img, pll, xtal, clkin, &f);
		if (!r)
			r = fmt_ms_ratio(img, ms, &num, &den);
		if (r)
			return r;
		f = f * (double)den / (double)num;
	}
	*hz = f / (double)(1u << fmt_rdiv(img, clk));
	return 0;
}

#endif
