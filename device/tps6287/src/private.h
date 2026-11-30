/*
 * Private to the library and to its tests: not installed, not public.
 * The tests build an instance without a bus with the magic, and test the
 * conversion between VSET and volts without one (test/test_tps6287.c).
 */
#ifndef TPS6287_PRIVATE_H
#define TPS6287_PRIVATE_H

#include <errno.h>
#include <stdint.h>

/* struct tps6287.magic after a successful tps6287_init: "T687" */
#define TPS6287_MAGIC 0x54363837u

#define TPS6287_VRANGE_SHIFT 2
#define TPS6287_VRANGE_MASK 0x0cu	/* CONTROL2 b[3:2] */
#define TPS6287_VMIN_UV 400000L

/* The step of VSET in uV, by the VRANGE field of CONTROL2 (REGISTROS.md 4). */
static inline long tps6287_step_uv(unsigned control2)
{
	static const long step[4] = { 1250, 2500, 5000, 5000 };

	return step[(control2 & TPS6287_VRANGE_MASK) >> TPS6287_VRANGE_SHIFT];
}

/*
 * VSET to volts, exact to the float: the microvolts are an exact integer
 * and one division rounds them, so 60 in range 01 is the float 0.55f.
 */
static inline float tps6287_vset_to_v(unsigned control2, uint32_t vset)
{
	long uv = TPS6287_VMIN_UV + (long)(vset & 0xffu) * tps6287_step_uv(control2);

	return (float)uv / 1e6f;
}

/*
 * Volts to the nearest VSET in the range of control2 (ties to even); out
 * of the 256 codes, -ERANGE. In double: a code decoded above encodes back
 * to itself.
 */
static inline int tps6287_v_to_vset(unsigned control2, float v, uint32_t *vset)
{
	double s, frac;
	long i;

	if (v != v)
		return -EINVAL;
	s = ((double)v * 1e6 - (double)TPS6287_VMIN_UV) /
	    (double)tps6287_step_uv(control2);
	if (!(s > -1.0 && s < 256.0))
		return -ERANGE;
	i = (long)s;
	frac = s - (double)i;
	if (frac > 0.5 || (frac == 0.5 && i % 2 != 0))
		i++;
	else if (frac < -0.5 || (frac == -0.5 && i % 2 != 0))
		i--;
	if (i < 0 || i > 255)
		return -ERANGE;
	*vset = (uint32_t)i;
	return 0;
}

#endif
