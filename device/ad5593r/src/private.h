/*
 * Private to the library and to its tests: not installed, not public.
 * The tests build an instance without a bus with the magic, and test the
 * conversions, the words read from the chip and the pin functions without
 * one (test/test_ad5593r.c). REGISTROS.md sections 2, 3 and 6.
 */
#ifndef AD5593R_PRIVATE_H
#define AD5593R_PRIVATE_H

#include <errno.h>
#include <stdint.h>

#include "ad5593r.h"

/* struct ad5593r.magic after a successful ad5593r_init: "AD59" */
#define AD5593R_MAGIC 0x41443539u

#define AD5593R_CODE_MAX 0xfffu

/* GEN_CTRL_REG b5 ADC_RANGE and b4 DAC_RANGE: 0 is 0 to vref, 1 is 0 to 2 vref. */
#define AD5593R_GEN_ADC_RANGE 0x20u
#define AD5593R_GEN_DAC_RANGE 0x10u

/*
 * Marks, b[15:12] of a word read: ADC channel n is n, a DAC readback 8 | n,
 * the temperature 8 (the same as DAC 0: the pointer tells them apart).
 */
#define AD5593R_MARK_DAC 0x8u
#define AD5593R_MARK_TEMP 0x8u

/* ADC_SEQ b8 TEMP: the temperature indicator alone. */
#define AD5593R_SEQ_TEMP 0x100u

/*
 * The seven pin function registers (REGISTROS.md section 6), in the order
 * set_function writes them: an input before an output, the ADC before the
 * DAC. GPIO_CONFIG and GPIO_OPENDRAIN_CONFIG: see ad5593r_fn_writes. Bit k
 * of a pin pattern is register k of this list.
 */
#define AD5593R_FN_REGS 7u

static inline unsigned ad5593r_fn_reg(unsigned k)
{
	static const unsigned char code[AD5593R_FN_REGS] = {
		0xa,	/* GPIO_INPUT */
		0x4,	/* ADC_CONFIG */
		0x5,	/* DAC_CONFIG */
		0x8,	/* GPIO_CONFIG */
		0xc,	/* GPIO_OPENDRAIN_CONFIG */
		0x6,	/* PULLDWN_CONFIG */
		0xd,	/* IO_TS_CONFIG */
	};

	return k < AD5593R_FN_REGS ? code[k] : 0u;
}

/* The pattern of each AD5593R_FUNC_*, by its value. */
#define AD5593R_N_FUNCS 10u

static inline unsigned ad5593r_func_bits(unsigned function)
{
	static const unsigned char bits[AD5593R_N_FUNCS] = {
		0x20,	/* PULLDOWN: PULLDWN_CONFIG */
		0x02,	/* ADC */
		0x04,	/* DAC */
		0x06,	/* DAC_ADC: ADC_CONFIG, then DAC_CONFIG */
		0x01,	/* INPUT: GPIO_INPUT */
		0x08,	/* OUTPUT: GPIO_CONFIG */
		0x18,	/* OPEN_DRAIN: GPIO_CONFIG, GPIO_OPENDRAIN_CONFIG */
		0x40,	/* TRISTATE: IO_TS_CONFIG */
		0x09,	/* OUTPUT_INPUT */
		0x19,	/* OPEN_DRAIN_INPUT */
	};

	return function < AD5593R_N_FUNCS ? bits[function] : 0u;
}

/* One register write: code, then the 16-bit value. */
struct ad5593r_wr {
	unsigned code, value;
};

/*
 * The writes of set_function, in order, from val (the seven function
 * registers as read, in the order of ad5593r_fn_reg): the registers of the
 * pattern want with the bit of channel set, always; then the others that
 * had that bit, with it cleared. The other bits go back as read. Fills w
 * and gives how many (at most AD5593R_FN_REGS).
 * Both in the order of ad5593r_fn_reg, but setting GPIO_OPENDRAIN_CONFIG
 * before GPIO_CONFIG, and clearing GPIO_CONFIG before it: going to or from
 * open drain, no step in between has GPIO_CONFIG without
 * GPIO_OPENDRAIN_CONFIG. One real AD5593R read back that bit written while
 * the pin was not an output (REGISTROS.md D24); that it applies it when the
 * pin becomes an output is not measured (M12).
 */
static inline unsigned ad5593r_fn_writes(const unsigned val[], unsigned channel,
					 unsigned want, struct ad5593r_wr w[])
{
	/* The set order: GPIO_OPENDRAIN_CONFIG (4) before GPIO_CONFIG (3). */
	static const unsigned char set[AD5593R_FN_REGS] = { 0, 1, 2, 4, 3, 5, 6 };
	unsigned i, k, n = 0, bit = 1u << channel;

	for (i = 0; i < AD5593R_FN_REGS; i++) {
		k = set[i];
		if (want >> k & 1u) {
			w[n].code = ad5593r_fn_reg(k);
			w[n++].value = val[k] | bit;
		}
	}
	for (k = 0; k < AD5593R_FN_REGS; k++)
		if (!(want >> k & 1u) && (val[k] & bit)) {
			w[n].code = ad5593r_fn_reg(k);
			w[n++].value = val[k] & ~bit;
		}
	return n;
}

/* The function of a pin pattern; AD5593R_FUNC_OTHER if none has it. */
static inline unsigned ad5593r_func_of(unsigned bits)
{
	unsigned f;

	for (f = 0; f < AD5593R_N_FUNCS; f++)
		if (ad5593r_func_bits(f) == bits)
			return f;
	return AD5593R_FUNC_OTHER;
}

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
 * Volts to the nearest DAC code (ties to even). Less than half a step
 * beyond either end rounds to it; exactly half a step is a tie: below 0 it
 * goes to 0, above 4095 to 4096, which is -ERANGE. Further (or NaN) is
 * -ERANGE. In double: a code decoded above encodes back to itself.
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
 * The temperature indicator (p19), in double and then one rounding to
 * float. The two formulas of the datasheet, for gain 1 and 2, are this one:
 * 25 + (code - 0.5 / (gain x vref) x 4095) / (2.654 / gain x 2.5 / vref).
 */
static inline float ad5593r_code_to_celsius(unsigned code, unsigned gain,
					     float vref)
{
	double g = (double)gain, v = (double)vref;

	return (float)(25.0 + ((double)code - 0.5 / (g * v) * 4095.0) /
			      (2.654 / g * (2.5 / v)));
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
