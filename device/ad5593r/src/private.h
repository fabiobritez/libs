/*
 * Private to the library and to its tests: not installed, not public.
 * The tests build an instance without a bus with the magic, and test the
 * conversions and the words read from the chip without one
 * (test/test_ad5593r.c). REGISTROS.md sections 2 and 3.
 */
#ifndef AD5593R_PRIVATE_H
#define AD5593R_PRIVATE_H

#include <errno.h>
#include <stdint.h>

/* struct ad5593r.magic after a successful ad5593r_init: "AD59" */
#define AD5593R_MAGIC 0x41443539u

#define AD5593R_CODE_MAX 0xfffu

/* GEN_CTRL_REG b5 ADC_RANGE and b4 DAC_RANGE: 0 is 0 to vref, 1 is 0 to 2 vref. */
#define AD5593R_GEN_ADC_RANGE 0x20u
#define AD5593R_GEN_DAC_RANGE 0x10u

/* Marks, b[15:12] of a word read: ADC channel n is n, a DAC readback 8 | n. */
#define AD5593R_MARK_DAC 0x8u

/* A write: the pointer byte, then the 16-bit word MSB first (figure 36). */
static inline void ad5593r_frame(unsigned ptr, unsigned word, uint8_t tx[3])
{
	tx[0] = (uint8_t)ptr;
	tx[1] = (uint8_t)(word >> 8);
	tx[2] = (uint8_t)(word & 0xffu);
}

/* The two bytes of a read, MSB first (figures 37 and 38). */
static inline unsigned ad5593r_word(const uint8_t rx[2])
{
	return (unsigned)rx[0] << 8 | rx[1];
}

static inline unsigned ad5593r_adc_gain(uint32_t gen_ctrl)
{
	return gen_ctrl & AD5593R_GEN_ADC_RANGE ? 2u : 1u;
}

static inline unsigned ad5593r_dac_gain(uint32_t gen_ctrl)
{
	return gen_ctrl & AD5593R_GEN_DAC_RANGE ? 2u : 1u;
}

/* V_REF from 1 V to V_DD, at most 5.5 V (p4, p8). False for NaN. */
static inline int ad5593r_vref_ok(float vref)
{
	return vref >= 1.0f && vref <= 5.5f;
}

/*
 * A 12-bit code to volts: code x gain x vref / 4096, for the DAC (equation
 * 3, p17) and the ADC (deduced, REGISTROS.md section 3). Exact in double,
 * then one rounding to float.
 */
static inline float ad5593r_code_to_v(unsigned code, unsigned gain, float vref)
{
	return (float)((double)code * (double)gain * (double)vref / 4096.0);
}

/*
 * Volts to the nearest DAC code (ties to even); half a step beyond either
 * end still rounds to it, further (or NaN) is -ERANGE. In double: a code decoded
 * above encodes back to itself.
 */
static inline int ad5593r_v_to_code(float v, unsigned gain, float vref,
				    unsigned *code)
{
	double s, frac;
	long i;

	/* NaN fails the comparison below: -ERANGE. */
	s = (double)v * 4096.0 / ((double)gain * (double)vref);
	if (!(s > -1.0 && s < 4096.0))
		return -ERANGE;
	i = (long)s;
	frac = s - (double)i;
	if (frac > 0.5 || (frac == 0.5 && i % 2 != 0))
		i++;
	else if (frac < -0.5 || (frac == -0.5 && i % 2 != 0))
		i--;
	if (i < 0 || i > (long)AD5593R_CODE_MAX)
		return -ERANGE;
	*code = (unsigned)i;
	return 0;
}

/*
 * A word read from the chip: b[15:12] must be mark (ADC channel n: n; DAC
 * readback of channel n: 8 + n), else -EBADMSG. The code
 * is b[11:0].
 */
static inline int ad5593r_word_code(unsigned word, unsigned mark,
				    unsigned *code)
{
	if (word > 0xffffu || word >> 12 != mark)
		return -EBADMSG;
	*code = word & AD5593R_CODE_MAX;
	return 0;
}

#endif
