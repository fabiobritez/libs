#include "ad5593r.h"
#include "i2c.h"
#include "private.h"

#include <errno.h>
#include <string.h>

#ifndef BUILD_COMMIT
#define BUILD_COMMIT "unknown"
#endif

#define STR_(x) #x
#define STR(x) STR_(x)

/* Pointer byte modes (REGISTROS.md section 2). */
#define PTR_DAC_WR 0x10u	/* | channel, then MSB and LSB */
#define PTR_ADC_RD 0x40u
#define PTR_DAC_RD 0x50u	/* | channel */
#define PTR_GPIO_RD 0x60u
#define PTR_REG_RD 0x70u	/* | register */

#define R_ADC_SEQ 0x2u
#define R_GEN_CTRL 0x3u
#define R_GPIO_OUTPUT 0x9u

#define ADDR_A0_LOW 0x10u
#define ADDR_A0_HIGH 0x11u
#define ADDR_MAX 0x7fu

#define F_RW (AD5593R_REG_R | AD5593R_REG_W)
#define F_EFFECT AD5593R_REG_EFFECT
#define F_CONFIG (AD5593R_REG_EFFECT | AD5593R_REG_DANGER)

/*
 * REGISTROS.md section 4. DANGER on what reconfigures the chip: the
 * function of the pins, the ranges and ALL_DAC and the lock, the power
 * and the reference, the reset. EFFECT alone on the data of the outputs.
 */
static const struct ad5593r_reg regs[] = {
	{ "NOP", "", 0x0, 2, 0, F_RW },
	{ "ADC_SEQ", "", 0x2, 2, 0, F_RW },
	{ "GEN_CTRL_REG", "", 0x3, 2, 0, F_RW | F_CONFIG },
	{ "ADC_CONFIG", "", 0x4, 2, 0, F_RW | F_CONFIG },
	{ "DAC_CONFIG", "", 0x5, 2, 0, F_RW | F_CONFIG },
	{ "PULLDWN_CONFIG", "", 0x6, 2, 0, F_RW | F_CONFIG },
	/* Goes back by itself from 10 to 01. */
	{ "LDAC_MODE", "", 0x7, 2, 0, F_RW | F_EFFECT | AD5593R_REG_LIVE },
	{ "GPIO_CONFIG", "", 0x8, 2, 0, F_RW | F_CONFIG },
	{ "GPIO_OUTPUT", "", 0x9, 2, 0, F_RW | F_EFFECT },
	{ "GPIO_INPUT", "", 0xa, 2, 0, F_RW | F_CONFIG },
	{ "PD_REF_CTRL", "", 0xb, 2, 0, F_RW | F_CONFIG },
	{ "GPIO_OPENDRAIN_CONFIG", "", 0xc, 2, 0, F_RW | F_CONFIG },
	{ "IO_TS_CONFIG", "", 0xd, 2, 0, F_RW | F_CONFIG },
	/* Write only; the chip does not ACK its last byte (section 2). */
	{ "SW_RESET", "", 0xf, 2, 0,
	  AD5593R_REG_W | F_CONFIG | AD5593R_REG_CLEARS },
};

#define N_REGS ((int)(sizeof(regs) / sizeof(regs[0])))

const char *ad5593r_version(void)
{
	return STR(AD5593R_VERSION_MAJOR) "." STR(AD5593R_VERSION_MINOR) "."
	       STR(AD5593R_VERSION_PATCH) "+" BUILD_COMMIT;
}

/* --- bus ----------------------------------------------------------------- */

/* The pointer, a repeated START, two bytes, MSB first. */
static int read_word(struct i2c *bus, unsigned addr, unsigned ptr,
		     unsigned *word)
{
	uint8_t tx = (uint8_t)ptr, rx[2];
	int r = i2c_xfer(bus, addr, &tx, 1, rx, 2);

	if (!r)
		*word = ad5593r_word(rx);
	return r;
}

/* The pointer, then MSB and LSB. */
static int write_word(const struct ad5593r *dev, unsigned ptr, unsigned word)
{
	uint8_t tx[3];

	ad5593r_frame(ptr, word, tx);
	return i2c_xfer(dev->bus, dev->addr, tx, 3, NULL, 0);
}

/* Releases the bus; the first error wins. */
static int unlock(struct i2c *bus, int r)
{
	int u = i2c_unlock(bus);

	return r ? r : u;
}

/* --- checks -------------------------------------------------------------- */

static int ready(const struct ad5593r *dev)
{
	return dev && dev->magic == AD5593R_MAGIC && dev->bus;
}

/* 0 if reg is one of the table, dev is initialized and page is 0. */
static int check_reg(const struct ad5593r *dev, const struct ad5593r_reg *reg,
		     int page)
{
	int i;

	if (!ready(dev) || !reg || page != 0)
		return -EINVAL;
	/* Equality only: comparing pointers into another array with < is UB. */
	for (i = 0; i < N_REGS; i++)
		if (reg == &regs[i])
			return 0;
	return -EINVAL;
}

/* --- init ---------------------------------------------------------------- */

/* Two channels with different marks: the DAC readback of 0 and 7. */
static int identify(struct i2c *bus, unsigned addr)
{
	static const unsigned ch[2] = { 0, 7 };
	unsigned k, w = 0;
	int r = 0;

	for (k = 0; !r && k < 2; k++) {
		r = read_word(bus, addr, PTR_DAC_RD | ch[k], &w);
		if (!r && (w & 0xf000u) != (0x8000u | ch[k] << 12))
			r = -ENODEV;
	}
	return r;
}

int ad5593r_init(struct ad5593r *dev, struct i2c *bus, unsigned addr)
{
	int r;

	if (!dev || !bus || addr > ADDR_MAX)
		return -EINVAL;
	if (addr != ADDR_A0_LOW && addr != ADDR_A0_HIGH)
		return -ENODEV;
	r = i2c_lock(bus);
	if (r)
		return r;
	r = unlock(bus, identify(bus, addr));
	if (r)
		return r;

	dev->bus = bus;
	dev->addr = addr;
	dev->magic = AD5593R_MAGIC;
	return 0;
}

/* --- register map -------------------------------------------------------- */

int ad5593r_reg_count(const struct ad5593r *dev)
{
	return ready(dev) ? N_REGS : -EINVAL;
}

const struct ad5593r_reg *ad5593r_reg_at(const struct ad5593r *dev, int index)
{
	if (!ready(dev) || index < 0 || index >= N_REGS)
		return NULL;
	return &regs[index];
}

const struct ad5593r_reg *ad5593r_reg_find(const struct ad5593r *dev,
					   const char *name)
{
	int i;

	if (!ready(dev) || !name)
		return NULL;
	for (i = 0; i < N_REGS; i++)
		if (strcmp(regs[i].name, name) == 0)
			return &regs[i];
	return NULL;
}

int ad5593r_read_reg(struct ad5593r *dev, const struct ad5593r_reg *reg,
		     int page, uint32_t *raw)
{
	unsigned w = 0;
	int r = check_reg(dev, reg, page);

	if (r)
		return r;
	if (!raw)
		return -EINVAL;
	if (!(reg->flags & AD5593R_REG_R))
		return -EACCES;
	r = read_word(dev->bus, dev->addr, PTR_REG_RD | reg->code, &w);
	if (!r)
		*raw = w;
	return r;
}

int ad5593r_write_reg(struct ad5593r *dev, const struct ad5593r_reg *reg,
		      int page, uint32_t raw)
{
	int r = check_reg(dev, reg, page);

	if (r)
		return r;
	if (!(reg->flags & AD5593R_REG_W))
		return -EACCES;
	if (raw > 0xffffu)
		return -ERANGE;
	return write_word(dev, reg->code, raw);
}

int ad5593r_update_reg(struct ad5593r *dev, const struct ad5593r_reg *reg,
		       int page, uint32_t mask, uint32_t val)
{
	unsigned old = 0;
	int r = check_reg(dev, reg, page);

	if (r)
		return r;
	if ((reg->flags & F_RW) != F_RW)
		return -EACCES;
	if (mask > 0xffffu)
		return -ERANGE;
	if (val & ~mask)
		return -EINVAL;
	r = i2c_lock(dev->bus);
	if (r)
		return r;
	r = read_word(dev->bus, dev->addr, PTR_REG_RD | reg->code, &old);
	if (!r)
		r = write_word(dev, reg->code, (old & ~mask) | val);
	return unlock(dev->bus, r);
}

/* --- functional layer ---------------------------------------------------- */

/* Bus held: GEN_CTRL_REG, for the ranges. */
static int read_gen_ctrl(const struct ad5593r *dev, unsigned *gen)
{
	return read_word(dev->bus, dev->addr, PTR_REG_RD | R_GEN_CTRL, gen);
}

/* Bus held: ADC_SEQ = seq, then one conversion, whose mark must be mark. */
static int convert(const struct ad5593r *dev, unsigned seq, unsigned mark,
		   unsigned *code)
{
	unsigned w = 0;
	int r = write_word(dev, R_ADC_SEQ, seq);

	if (!r)
		r = read_word(dev->bus, dev->addr, PTR_ADC_RD, &w);
	if (!r)
		r = ad5593r_word_code(w, mark, code);
	return r;
}

int ad5593r_read_adc_code(struct ad5593r *dev, unsigned channel,
			  unsigned *code)
{
	unsigned c = 0;
	int r;

	if (!ready(dev) || !code || channel >= AD5593R_CHANNELS)
		return -EINVAL;
	r = i2c_lock(dev->bus);
	if (r)
		return r;
	r = unlock(dev->bus, convert(dev, 1u << channel, channel, &c));
	if (!r)
		*code = c;
	return r;
}

int ad5593r_read_adc(struct ad5593r *dev, unsigned channel, float vref,
		     float *volts)
{
	unsigned gen = 0, c = 0;
	int r;

	if (!ready(dev) || !volts || channel >= AD5593R_CHANNELS ||
	    !ad5593r_vref_ok(vref))
		return -EINVAL;
	r = i2c_lock(dev->bus);
	if (r)
		return r;
	r = read_gen_ctrl(dev, &gen);
	if (!r)
		r = convert(dev, 1u << channel, channel, &c);
	r = unlock(dev->bus, r);
	if (!r)
		*volts = ad5593r_code_to_v(c, ad5593r_adc_gain(gen), vref);
	return r;
}

int ad5593r_read_temperature(struct ad5593r *dev, float vref, float *celsius)
{
	unsigned gen = 0, c = 0;
	int r;

	if (!ready(dev) || !celsius || !ad5593r_vref_ok(vref))
		return -EINVAL;
	r = i2c_lock(dev->bus);
	if (r)
		return r;
	r = read_gen_ctrl(dev, &gen);
	if (!r)
		r = convert(dev, AD5593R_SEQ_TEMP, AD5593R_MARK_TEMP, &c);
	r = unlock(dev->bus, r);
	if (!r)
		*celsius = ad5593r_code_to_celsius(c, ad5593r_adc_gain(gen), vref);
	return r;
}

int ad5593r_set_dac(struct ad5593r *dev, unsigned channel, float vref,
		    float volts)
{
	unsigned gen = 0, c = 0;
	int r;

	if (!ready(dev) || channel >= AD5593R_CHANNELS ||
	    !ad5593r_vref_ok(vref) || volts != volts)
		return -EINVAL;
	r = i2c_lock(dev->bus);
	if (r)
		return r;
	r = read_gen_ctrl(dev, &gen);
	if (!r)
		r = ad5593r_v_to_code(volts, ad5593r_dac_gain(gen), vref, &c);
	if (!r)
		r = write_word(dev, PTR_DAC_WR | channel, c);
	return unlock(dev->bus, r);
}

int ad5593r_get_dac(struct ad5593r *dev, unsigned channel, float vref,
		    float *volts)
{
	unsigned gen = 0, w = 0, c = 0;
	int r;

	if (!ready(dev) || !volts || channel >= AD5593R_CHANNELS ||
	    !ad5593r_vref_ok(vref))
		return -EINVAL;
	r = i2c_lock(dev->bus);
	if (r)
		return r;
	r = read_gen_ctrl(dev, &gen);
	if (!r)
		r = read_word(dev->bus, dev->addr, PTR_DAC_RD | channel, &w);
	if (!r)
		r = ad5593r_word_code(w, AD5593R_MARK_DAC | channel, &c);
	r = unlock(dev->bus, r);
	if (!r)
		*volts = ad5593r_code_to_v(c, ad5593r_dac_gain(gen), vref);
	return r;
}

/* Bus held: the seven function registers, in the order of private.h. */
static int read_fn_regs(const struct ad5593r *dev, unsigned val[])
{
	unsigned k;
	int r = 0;

	for (k = 0; !r && k < AD5593R_FN_REGS; k++)
		r = read_word(dev->bus, dev->addr, PTR_REG_RD | ad5593r_fn_reg(k),
			      &val[k]);
	return r;
}

int ad5593r_get_function(struct ad5593r *dev, unsigned channel,
			 unsigned *function)
{
	unsigned val[AD5593R_FN_REGS] = { 0 }, k, bits = 0;
	int r;

	if (!ready(dev) || !function || channel >= AD5593R_CHANNELS)
		return -EINVAL;
	r = i2c_lock(dev->bus);
	if (r)
		return r;
	r = unlock(dev->bus, read_fn_regs(dev, val));
	if (r)
		return r;
	for (k = 0; k < AD5593R_FN_REGS; k++)
		bits |= (val[k] >> channel & 1u) << k;
	*function = ad5593r_func_of(bits);
	return 0;
}

int ad5593r_set_function(struct ad5593r *dev, unsigned channel,
			 unsigned function)
{
	unsigned val[AD5593R_FN_REGS] = { 0 }, want, n = 0, k;
	struct ad5593r_wr w[AD5593R_FN_REGS];
	int r;

	want = ad5593r_func_bits(function);
	if (!ready(dev) || channel >= AD5593R_CHANNELS || !want)
		return -EINVAL;
	r = i2c_lock(dev->bus);
	if (r)
		return r;
	/* Read-modify-write: the other pins keep their bits. */
	r = read_fn_regs(dev, val);
	if (!r)
		n = ad5593r_fn_writes(val, channel, want, w);
	for (k = 0; !r && k < n; k++)
		r = write_word(dev, w[k].code, w[k].value);
	return unlock(dev->bus, r);
}

int ad5593r_read_lines(struct ad5593r *dev, unsigned *levels)
{
	unsigned w = 0;
	int r;

	if (!ready(dev) || !levels)
		return -EINVAL;
	r = read_word(dev->bus, dev->addr, PTR_GPIO_RD, &w);
	if (!r)
		*levels = w & 0xffu;
	return r;
}

int ad5593r_set_lines(struct ad5593r *dev, unsigned levels)
{
	if (!ready(dev))
		return -EINVAL;
	if (levels > 0xffu)
		return -ERANGE;
	return write_word(dev, R_GPIO_OUTPUT, levels);
}
