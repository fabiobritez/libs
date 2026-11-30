/*
 * The value formats of the EMC2305 (REGISTROS.md section 3), without the
 * bus. Private to the library and to its tests: emc2305.c and
 * test/test_emc2305.c include it, so the PC tests check the conversions
 * that read_value, write_value and the functional layer use, with the
 * range, edges and poles given.
 */
#ifndef EMC2305_FORMAT_H
#define EMC2305_FORMAT_H

#include <errno.h>
#include <stdint.h>

/* Nearest integer, ties to even; the caller keeps |s| well inside long. */
static long fmt_round(double s)
{
	long i = (long)s;
	double frac = s - (double)i;

	if (frac > 0.5 || (frac == 0.5 && i % 2 != 0))
		i++;
	else if (frac < -0.5 || (frac == -0.5 && i % 2 != 0))
		i--;
	return i;
}

/*
 * Drive, equation 4-1: code * 100 / 255 %. Encoding rounds to the nearest
 * code and takes half a code past each end.
 */
static void fmt_drive_decode(uint8_t code, float *val)
{
	*val = (float)code * 100.0f / 255.0f;
}

static int fmt_drive_encode(float val, uint8_t *code)
{
	double s;
	long n;

	if (val != val)
		return -EINVAL;
	s = (double)val * 255.0 / 100.0;
	if (!(s > -1.0 && s < 256.0))
		return -ERANGE;
	n = fmt_round(s);
	if (n < 0 || n > 255)
		return -ERANGE;
	*code = (uint8_t)n;
	return 0;
}

/*
 * Tachometer count (13 bits, raw >> 3) and RPM, equation 4-2:
 * RPM = (edges - 1) * m * 32768 * 60 / (poles * count). 8191, the reset
 * value and the most the count holds, is 0 RPM both ways: a stopped fan or
 * one slower than the range, and the target that turns the fan off. A
 * speed is never encoded to 8160-8191, whose high byte 0xFF a target may
 * take as off (REGISTROS.md D9).
 */
#define FMT_TACH_OFF 0x1fffu
#define FMT_TACH_TOP 0x1fdfu
#define FMT_TACH_CLOCK_MIN 1966080.0 /* 32768 Hz * 60 s */

/* The m of RNG (b6-b5) and the edges of EDG (b4-b3) of Configuration 1. */
static unsigned fmt_range_m(uint32_t config1)
{
	return 1u << (config1 >> 5 & 3u);
}

static unsigned fmt_edges(uint32_t config1)
{
	return 3u + 2u * (config1 >> 3 & 3u);
}

/*
 * A target with its high byte at 0xFF: off, the library's reading of "set
 * the TACH Target Register to FFh" (p14, p45), which names no byte.
 */
static int fmt_target_off(uint32_t raw)
{
	return (raw >> 8) == 0xffu;
}

static int fmt_tach_decode(unsigned count, unsigned edges, unsigned m,
			   unsigned poles, float *rpm)
{
	if (count == FMT_TACH_OFF) {
		*rpm = 0.0f;
		return 0;
	}
	if (count == 0 || count > FMT_TACH_OFF)
		return -ERANGE;
	*rpm = (float)((double)(edges - 1u) * (double)m * FMT_TACH_CLOCK_MIN /
		       ((double)poles * (double)count));
	return 0;
}

static int fmt_tach_encode(float rpm, unsigned edges, unsigned m,
			   unsigned poles, unsigned *count)
{
	double s;
	long n;

	if (rpm != rpm)
		return -EINVAL;
	if (rpm == 0.0f) {
		*count = FMT_TACH_OFF;
		return 0;
	}
	if (!(rpm > 0.0f))
		return -ERANGE;
	s = (double)(edges - 1u) * (double)m * FMT_TACH_CLOCK_MIN /
	    ((double)poles * (double)rpm);
	if (!(s < (double)FMT_TACH_TOP + 1.0))
		return -ERANGE;
	n = fmt_round(s);
	if (n < 1 || n > (long)FMT_TACH_TOP)
		return -ERANGE;
	*count = (unsigned)n;
	return 0;
}

#endif
