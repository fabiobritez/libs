/*
 * The value formats of the MAX31730 (REGISTROS.md section 3), without the
 * bus. Private to the library and to its tests: max31730.c and
 * test/test_max31730.c include it, so the PC tests check the conversions
 * that read_value and write_value use, with EXTRANGE given.
 */
#ifndef MAX31730_FORMAT_H
#define MAX31730_FORMAT_H

#include <errno.h>
#include <stdint.h>

/* Nearest integer, ties to even; |s| < 2^23, so every step is exact. */
static long fmt_round(float s)
{
	long i = (long)s;
	float frac = s - (float)i;

	if (frac > 0.5f || (frac == 0.5f && i % 2 != 0))
		i++;
	else if (frac < -0.5f || (frac == -0.5f && i % 2 != 0))
		i--;
	return i;
}

/*
 * Temperature, limit and reference: two's complement, 1/256 degrees C per
 * code, D3-D0 always 0; the extended format adds 64 degrees C.
 */
static void fmt_temp_decode(uint16_t raw, int extended, float *val)
{
	long n = raw > 0x7fffu ? (long)raw - 0x10000L : (long)raw;

	*val = (float)n / 256.0f + (extended ? 64.0f : 0.0f);
}

/* Rounds to 1/16 degrees C; -ERANGE outside the 12 bits of the format. */
static int fmt_temp_encode(float val, int extended, uint16_t *raw)
{
	float s;
	long n;

	if (val != val)
		return -EINVAL;
	s = (extended ? val - 64.0f : val) * 16.0f;
	if (!(s > -2049.0f && s < 2048.0f))
		return -ERANGE;
	n = fmt_round(s);
	if (n < -2048 || n > 2047)
		return -ERANGE;
	/* n * 16 as a two's complement code, without shifting a negative. */
	*raw = (uint16_t)((unsigned long)(n * 16) & 0xffffu);
	return 0;
}

/* Custom Offset: -14.875 + code / 8 degrees C, 0x77 = 0. */
static void fmt_offset_decode(uint8_t raw, float *val)
{
	*val = (float)raw / 8.0f - 14.875f;
}

static int fmt_offset_encode(float val, uint8_t *raw)
{
	float s;
	long n;

	if (val != val)
		return -EINVAL;
	s = (val + 14.875f) * 8.0f;
	if (!(s > -1.0f && s < 256.0f))
		return -ERANGE;
	n = fmt_round(s);
	if (n < 0 || n > 255)
		return -ERANGE;
	*raw = (uint8_t)n;
	return 0;
}

/* Custom Ideality Factor: table 9 of the datasheet, codes 0x00 to 0x3F. */
#define FMT_IDEALITY_CODES 64

static const float fmt_ideality[FMT_IDEALITY_CODES] = {
	0.9844f, 0.9853f, 0.9863f, 0.9873f, 0.9882f, 0.9892f, 0.9902f,
	0.991f, /* sic: three decimals in the datasheet (REGISTROS.md D12) */
	0.9921f, 0.9931f, 0.9941f, 0.9950f, 0.9960f, 0.9970f, 0.9980f,
	0.9990f, 1.0000f, 1.0010f, 1.0020f, 1.0030f, 1.0040f, 1.0050f,
	1.0060f, 1.0070f, 1.0080f, 1.0090f, 1.0100f, 1.0110f, 1.0120f,
	1.0130f, 1.0141f, 1.0151f, 1.0161f, 1.0171f, 1.0182f, 1.0192f,
	1.0202f, 1.0213f, 1.0223f, 1.0233f, 1.0244f, 1.0254f, 1.0265f,
	1.0275f, 1.0286f, 1.0296f, 1.0307f, 1.0317f, 1.0328f, 1.0338f,
	1.0349f, 1.0360f, 1.0370f, 1.0381f, 1.0392f, 1.0402f, 1.0413f,
	1.0424f, 1.0435f, 1.0445f, 1.0456f, 1.0467f, 1.0478f, 1.0489f,
};

/* -ERANGE for the codes from 0x40, "not valid". */
static int fmt_ideality_decode(uint8_t raw, float *val)
{
	if (raw >= FMT_IDEALITY_CODES)
		return -ERANGE;
	*val = fmt_ideality[raw];
	return 0;
}

/*
 * The nearest code (the lower one on a tie); -ERANGE beyond half a step
 * outside the table.
 */
static int fmt_ideality_encode(float val, uint8_t *raw)
{
	const float *t = fmt_ideality;
	unsigned i, best = 0;
	float d, best_d;

	if (val != val)
		return -EINVAL;
	if (val < t[0] - (t[1] - t[0]) / 2 ||
	    val > t[FMT_IDEALITY_CODES - 1] +
		  (t[FMT_IDEALITY_CODES - 1] - t[FMT_IDEALITY_CODES - 2]) / 2)
		return -ERANGE;
	best_d = val > t[0] ? val - t[0] : t[0] - val;
	for (i = 1; i < FMT_IDEALITY_CODES; i++) {
		d = val > t[i] ? val - t[i] : t[i] - val;
		if (d < best_d) {
			best_d = d;
			best = i;
		}
	}
	*raw = (uint8_t)best;
	return 0;
}

#endif
