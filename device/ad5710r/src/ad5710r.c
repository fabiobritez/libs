#include "ad5710r.h"
#include "spi.h"
#include "private.h"

#include <errno.h>
#include <string.h>

#ifndef BUILD_COMMIT
#define BUILD_COMMIT "unknown"
#endif

#define STR_(x) #x
#define STR(x) STR_(x)

/* --- table --------------------------------------------------------------- */

#define U_NONE ""

#define F_RO AD5710R_REG_R
#define F_RW (AD5710R_REG_R | AD5710R_REG_W)
/* Changes or can change an analog output (REGISTROS.md 3, SALIDA). */
#define F_OUT (F_RW | AD5710R_REG_EFFECT | AD5710R_REG_DANGER)
/* Changes how frames are built (TRAMA). */
#define F_FRAME (F_RW | AD5710R_REG_DANGER)
/* Status flags, write 1 to clear (VIVO; BORRA). */
#define F_FLAGS (F_RW | AD5710R_REG_LIVE | AD5710R_REG_CLEARS)
/* Write only, starts the software LDAC. */
#define F_TRIG (AD5710R_REG_W | AD5710R_REG_EFFECT | AD5710R_REG_DANGER)

#define REG1(name, code, flags) { name, U_NONE, code, 1, 0, flags }
#define REG2(name, code, flags) { name, U_NONE, code, 2, 0, flags }

static const struct ad5710r_reg regs[] = {
	/* SW_RESET resets the chip; ADDR_ASCENSION, SDO_ENABLE: framing. */
	REG1("INTERFACE_CONFIG_A", 0x00,
	     F_OUT | AD5710R_REG_CLEARS),
	/* SINGLE_INST changes frames of several registers. */
	REG1("INTERFACE_CONFIG_B", 0x01, F_FRAME),
	REG1("DEVICE_CONFIG", 0x02, F_RO),
	REG1("CHIP_TYPE", 0x03, F_RO),
	REG1("PRODUCT_ID_L", 0x04, F_RO),
	REG1("PRODUCT_ID_H", 0x05, F_RO),
	REG1("CHIP_GRADE", 0x06, F_RO),
	REG1("SCRATCH_PAD", 0x0a, F_RW),
	REG1("SPI_REVISION", 0x0b, F_RO),
	REG1("VENDOR_L", 0x0c, F_RO),
	REG1("VENDOR_H", 0x0d, F_RO),
	/* LOOP_COUNT goes back to 0 when CS rises, unless kept. */
	REG1("STREAM_MODE", 0x0e, F_FRAME | AD5710R_REG_LIVE),
	REG1("TRANSFER_CONFIG", 0x0f, F_FRAME),
	REG1("INTERFACE_CONFIG_C", 0x10, F_FRAME),
	REG1("INTERFACE_STATUS_A", 0x11, F_FLAGS),
	REG1("OUTPUT_OPERATING_MODE_0", 0x20, F_OUT),
	REG1("OUTPUT_OPERATING_MODE_1", 0x21, F_OUT),
	REG1("OUTPUT_CONTROL_0", 0x2a, F_OUT),
	REG1("REFERENCE_CONTROL_0", 0x3c, F_OUT),
	/* Which chip sends its output to MUX_OUT (p50). */
	REG1("MUX_OUT_GROUP_SELECT", 0x92, F_OUT),
	REG1("MUX_OUT_SELECT", 0x93, F_OUT),
	REG1("STATUS_CONTROL_0", 0xc2, F_FLAGS),
	REG1("HW_LDAC_EN_0", 0xd0, F_RW),
	REG1("SW_LDAC_EN_0", 0xd1, F_RW),
	/* The LDAC pin changes them: LIVE. */
	REG2("DAC_CH0", 0xd2, F_OUT | AD5710R_REG_LIVE),
	REG2("DAC_CH1", 0xd4, F_OUT | AD5710R_REG_LIVE),
	REG2("DAC_CH2", 0xd6, F_OUT | AD5710R_REG_LIVE),
	REG2("DAC_CH3", 0xd8, F_OUT | AD5710R_REG_LIVE),
	REG2("DAC_CH4", 0xda, F_OUT | AD5710R_REG_LIVE),
	REG2("DAC_CH5", 0xdc, F_OUT | AD5710R_REG_LIVE),
	REG2("DAC_CH6", 0xde, F_OUT | AD5710R_REG_LIVE),
	REG2("DAC_CH7", 0xe0, F_OUT | AD5710R_REG_LIVE),
	REG2("MULTI_DAC_CH", 0xe2, F_OUT),
	REG1("MULTI_DAC_SEL_0", 0xe4, F_RW),
	REG1("SW_LDAC_TRIG_A", 0xe5, F_TRIG),
	/* With the LDAC pin held low the input registers are transparent. */
	REG2("MULTI_INPUT_CH", 0xe6, F_OUT),
	REG1("MULTI_INPUT_SEL_0", 0xe8, F_RW),
	REG1("SW_LDAC_TRIG_B", 0xe9, F_TRIG),
	REG2("INPUT_CH0", 0xea, F_OUT),
	REG2("INPUT_CH1", 0xec, F_OUT),
	REG2("INPUT_CH2", 0xee, F_OUT),
	REG2("INPUT_CH3", 0xf0, F_OUT),
	REG2("INPUT_CH4", 0xf2, F_OUT),
	REG2("INPUT_CH5", 0xf4, F_OUT),
	REG2("INPUT_CH6", 0xf6, F_OUT),
	REG2("INPUT_CH7", 0xf8, F_OUT),
	REG1("CHN_VMODE_EN", 0xff, F_OUT),
};

#define N_REGS ((int)(sizeof(regs) / sizeof(regs[0])))

const char *ad5710r_version(void)
{
	return STR(AD5710R_VERSION_MAJOR) "." STR(AD5710R_VERSION_MINOR) "."
	       STR(AD5710R_VERSION_PATCH) "+" BUILD_COMMIT;
}

/* --- checks -------------------------------------------------------------- */

static int ready(const struct ad5710r *dev)
{
	return dev && dev->magic == AD5710R_MAGIC && dev->bus &&
	       dev->address <= AD5710R_ADDRESS_MAX;
}

/* 0 if reg is a descriptor of this table and dev is initialized. */
static int check_reg(const struct ad5710r *dev, const struct ad5710r_reg *reg)
{
	int i;

	if (!ready(dev) || !reg)
		return -EINVAL;
	/* Equality only: comparing pointers into another array with < is UB. */
	for (i = 0; i < N_REGS; i++)
		if (reg == &regs[i])
			return 0;
	return -EINVAL;
}

/* vref above 0 and up to 5.5 V; false for NaN. */
static int valid_vref(float vref)
{
	return vref > 0.0f && vref <= 5.5f;
}

/* --- bus ----------------------------------------------------------------- */

/* One register, one frame. ascending matters only for size 2. */
static int xfer_read(const struct ad5710r *dev, unsigned code, unsigned size,
		     unsigned ascending, unsigned *v)
{
	uint8_t tx[4], rx[4];
	size_t n = ad5710r_frame(tx, 1, dev->address, code, size, ascending, 0);
	int r = spi_xfer(dev->bus, tx, rx, n);

	if (!r)
		*v = ad5710r_answer(rx, size, ascending);
	return r;
}

static int xfer_write(const struct ad5710r *dev, unsigned code,
		      unsigned size, unsigned ascending, unsigned v)
{
	uint8_t tx[4];
	size_t n = ad5710r_frame(tx, 0, dev->address, code, size, ascending, v);

	return spi_xfer(dev->bus, tx, NULL, n);
}

static int read_byte(const struct ad5710r *dev, unsigned code, unsigned *v)
{
	return xfer_read(dev, code, 1, 0, v);
}

static int write_byte(const struct ad5710r *dev, unsigned code, unsigned v)
{
	return xfer_write(dev, code, 1, 0, v);
}

/* The address order the chip has now: ADDR_ASCENSION. Handle held. */
static int order(const struct ad5710r *dev, unsigned *ascending)
{
	unsigned a = 0;
	int r = read_byte(dev, AD5710R_R_CONFIG_A, &a);

	if (r)
		return r;
	/* A false read would put half the word in the next register. */
	if (!ad5710r_config_a_valid(a))
		return -EIO;
	*ascending = a & AD5710R_ADDR_ASCENSION ? 1u : 0u;
	return 0;
}

/* Releases the handle; the first error wins. */
static int unlock(const struct ad5710r *dev, int r)
{
	int u = spi_unlock(dev->bus);

	return r ? r : u;
}

/*
 * Any register: a byte directly, two bytes after reading the order, in one
 * hold of the handle.
 */
static int get(const struct ad5710r *dev, unsigned code, unsigned size,
	       unsigned *v)
{
	unsigned asc = 0;
	int r;

	if (size == 1)
		return read_byte(dev, code, v);
	r = spi_lock(dev->bus);
	if (r)
		return r;
	r = order(dev, &asc);
	if (!r)
		r = xfer_read(dev, code, 2, asc, v);
	return unlock(dev, r);
}

static int put(const struct ad5710r *dev, unsigned code, unsigned size,
	       unsigned v)
{
	unsigned asc = 0;
	int r;

	if (size == 1)
		return write_byte(dev, code, v);
	r = spi_lock(dev->bus);
	if (r)
		return r;
	r = order(dev, &asc);
	if (!r)
		r = xfer_write(dev, code, 2, asc, v);
	return unlock(dev, r);
}

/*
 * Read-modify-write of one byte, the handle held: the new value is
 * fn(old, a, b).
 */
static int modify_byte(const struct ad5710r *dev, unsigned code,
		       unsigned (*fn)(unsigned, unsigned, unsigned),
		       unsigned a, unsigned b)
{
	unsigned old = 0;
	int r = spi_lock(dev->bus);

	if (r)
		return r;
	r = read_byte(dev, code, &old);
	if (!r)
		r = write_byte(dev, code, fn(old, a, b));
	return unlock(dev, r);
}

/* --- init ---------------------------------------------------------------- */

int ad5710r_init_address(struct ad5710r *dev, struct spi *bus,
			 unsigned address)
{
	static const unsigned codes[6] = {
		AD5710R_R_CHIP_TYPE, AD5710R_R_PRODUCT_L, AD5710R_R_PRODUCT_H,
		AD5710R_R_GRADE, AD5710R_R_VENDOR_L, AD5710R_R_VENDOR_H,
	};
	struct ad5710r tmp;
	unsigned v[6];
	int r = 0, u, i;

	if (!dev || !bus || address > AD5710R_ADDRESS_MAX)
		return -EINVAL;
	memset(&tmp, 0, sizeof(tmp));
	tmp.bus = bus;
	tmp.address = address;
	memset(v, 0, sizeof(v));
	r = spi_lock(bus);
	if (r)
		return r;
	for (i = 0; !r && i < 6; i++)
		r = read_byte(&tmp, codes[i], &v[i]);
	u = spi_unlock(bus);
	if (r)
		return r;
	if (u)
		return u;
	if ((v[0] & 0x0fu) != AD5710R_CHIP_TYPE ||
	    (v[2] << 8 | v[1]) != AD5710R_PRODUCT_ID ||
	    (v[5] << 8 | v[4]) != AD5710R_VENDOR_ID)
		return -ENODEV;
	dev->bus = bus;
	dev->address = address;
	dev->grade = v[3] >> 4;
	dev->revision = v[3] & 0x0fu;
	dev->magic = AD5710R_MAGIC;
	return 0;
}

int ad5710r_init(struct ad5710r *dev, struct spi *bus)
{
	return ad5710r_init_address(dev, bus, 0);
}

/* --- register map -------------------------------------------------------- */

int ad5710r_reg_count(const struct ad5710r *dev)
{
	return ready(dev) ? N_REGS : -EINVAL;
}

const struct ad5710r_reg *ad5710r_reg_at(const struct ad5710r *dev, int index)
{
	if (!ready(dev) || index < 0 || index >= N_REGS)
		return NULL;
	return &regs[index];
}

const struct ad5710r_reg *ad5710r_reg_find(const struct ad5710r *dev,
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

static uint32_t reg_max(const struct ad5710r_reg *reg)
{
	return reg->size == 2 ? 0xffffu : 0xffu;
}

int ad5710r_read_reg(struct ad5710r *dev, const struct ad5710r_reg *reg,
		     int page, uint32_t *raw)
{
	unsigned v = 0;
	int r = check_reg(dev, reg);

	if (r)
		return r;
	if (!raw || page != 0)
		return -EINVAL;
	if (!(reg->flags & AD5710R_REG_R))
		return -EACCES;
	r = get(dev, reg->code, reg->size, &v);
	if (!r)
		*raw = v;
	return r;
}

int ad5710r_write_reg(struct ad5710r *dev, const struct ad5710r_reg *reg,
		      int page, uint32_t raw)
{
	int r = check_reg(dev, reg);

	if (r)
		return r;
	if (page != 0)
		return -EINVAL;
	if (raw > reg_max(reg))
		return -ERANGE;
	return put(dev, reg->code, reg->size, (unsigned)raw);
}

int ad5710r_update_reg(struct ad5710r *dev, const struct ad5710r_reg *reg,
		       int page, uint32_t mask, uint32_t val)
{
	unsigned old = 0, asc = 0;
	int r = check_reg(dev, reg);

	if (r)
		return r;
	if (page != 0)
		return -EINVAL;
	if (mask > reg_max(reg))
		return -ERANGE;
	if (val & ~mask)
		return -EINVAL;
	if (!(reg->flags & AD5710R_REG_R))
		return -EACCES;

	r = spi_lock(dev->bus);
	if (r)
		return r;
	if (reg->size == 2)
		r = order(dev, &asc);
	if (!r)
		r = xfer_read(dev, reg->code, reg->size, asc, &old);
	if (!r)
		r = xfer_write(dev, reg->code, reg->size, asc,
			       (old & ~(unsigned)mask & (unsigned)reg_max(reg)) |
				       (unsigned)val);
	return unlock(dev, r);
}

/* --- functional layer ---------------------------------------------------- */

int ad5710r_read_status(struct ad5710r *dev, struct ad5710r_status *status)
{
	unsigned a = 0, c = 0;
	int r;

	if (!ready(dev) || !status)
		return -EINVAL;
	r = spi_lock(dev->bus);
	if (r)
		return r;
	r = read_byte(dev, AD5710R_R_STATUS_A, &a);
	if (!r)
		r = read_byte(dev, AD5710R_R_STATUS_CONTROL, &c);
	r = unlock(dev, r);
	if (r)
		return r;
	status->not_ready = a >> 7 & 1u;
	status->clock_count_err = a >> 4 & 1u;
	status->crc_err = a >> 3 & 1u;
	status->partial_access_err = a >> 1 & 1u;
	status->update_err = c >> 3 & 1u;
	status->reset_warning = c >> 2 & 1u;
	status->interface_err = c >> 1 & 1u;
	return 0;
}

int ad5710r_get_output_type(struct ad5710r *dev, unsigned channel,
			    unsigned *type)
{
	unsigned v = 0;
	int r;

	if (!ready(dev) || channel >= AD5710R_CHANNELS || !type)
		return -EINVAL;
	r = read_byte(dev, AD5710R_R_VMODE, &v);
	if (!r)
		*type = v >> channel & 1u ? AD5710R_VDAC : AD5710R_IDAC;
	return r;
}

int ad5710r_set_output_type(struct ad5710r *dev, unsigned channel,
			    unsigned type)
{
	if (!ready(dev) || channel >= AD5710R_CHANNELS ||
	    (type != AD5710R_IDAC && type != AD5710R_VDAC))
		return -EINVAL;
	return modify_byte(dev, AD5710R_R_VMODE, ad5710r_vmode_value, channel,
			   type);
}

int ad5710r_get_output_enable(struct ad5710r *dev, unsigned channel,
			      unsigned *enabled)
{
	unsigned v = 0;
	int r;

	if (!ready(dev) || channel >= AD5710R_CHANNELS || !enabled)
		return -EINVAL;
	r = read_byte(dev, AD5710R_R_MODE_0 + channel / 4, &v);
	if (!r)
		*enabled = (v >> (channel % 4 * 2) & 3u) == 0 ? 1u : 0u;
	return r;
}

int ad5710r_set_output_enable(struct ad5710r *dev, unsigned channel,
			      unsigned enabled)
{
	if (!ready(dev) || channel >= AD5710R_CHANNELS || enabled > 1)
		return -EINVAL;
	/* 00 enabled; 01 powered down, as in figure 56 (p25). */
	return modify_byte(dev, AD5710R_R_MODE_0 + channel / 4,
			   ad5710r_mode_value, channel, enabled);
}

int ad5710r_get_vdac_range(struct ad5710r *dev, unsigned *range)
{
	unsigned v = 0;
	int r;

	if (!ready(dev) || !range)
		return -EINVAL;
	r = read_byte(dev, AD5710R_R_OUTPUT_CONTROL, &v);
	if (!r)
		*range = v & AD5710R_RANGE_BIT ? AD5710R_RANGE_2VREF :
						 AD5710R_RANGE_VREF;
	return r;
}

int ad5710r_set_vdac_range(struct ad5710r *dev, unsigned range)
{
	if (!ready(dev) ||
	    (range != AD5710R_RANGE_VREF && range != AD5710R_RANGE_2VREF))
		return -EINVAL;
	return write_byte(dev, AD5710R_R_OUTPUT_CONTROL,
			  range == AD5710R_RANGE_2VREF ? AD5710R_RANGE_BIT : 0u);
}

int ad5710r_get_reference(struct ad5710r *dev, unsigned *source)
{
	unsigned v = 0;
	int r;

	if (!ready(dev) || !source)
		return -EINVAL;
	r = read_byte(dev, AD5710R_R_REFERENCE, &v);
	if (!r)
		*source = v & 1u ? AD5710R_REF_INTERNAL : AD5710R_REF_EXTERNAL;
	return r;
}

int ad5710r_set_reference(struct ad5710r *dev, unsigned source)
{
	if (!ready(dev) ||
	    (source != AD5710R_REF_EXTERNAL && source != AD5710R_REF_INTERNAL))
		return -EINVAL;
	return write_byte(dev, AD5710R_R_REFERENCE,
			  source == AD5710R_REF_INTERNAL ? 1u : 0u);
}

int ad5710r_get_dac_code(struct ad5710r *dev, unsigned channel,
			 unsigned *code)
{
	if (!ready(dev) || channel >= AD5710R_CHANNELS || !code)
		return -EINVAL;
	return get(dev, AD5710R_R_DAC_CH0 + 2 * channel, 2, code);
}

int ad5710r_set_dac_code(struct ad5710r *dev, unsigned channel,
			 unsigned code)
{
	if (!ready(dev) || channel >= AD5710R_CHANNELS)
		return -EINVAL;
	if (code > AD5710R_CODE_MAX)
		return -ERANGE;
	return put(dev, AD5710R_R_DAC_CH0 + 2 * channel, 2, code);
}

int ad5710r_get_input_code(struct ad5710r *dev, unsigned channel,
			   unsigned *code)
{
	if (!ready(dev) || channel >= AD5710R_CHANNELS || !code)
		return -EINVAL;
	return get(dev, AD5710R_R_INPUT_CH0 + 2 * channel, 2, code);
}

int ad5710r_set_input_code(struct ad5710r *dev, unsigned channel,
			   unsigned code)
{
	if (!ready(dev) || channel >= AD5710R_CHANNELS)
		return -EINVAL;
	if (code > AD5710R_CODE_MAX)
		return -ERANGE;
	return put(dev, AD5710R_R_INPUT_CH0 + 2 * channel, 2, code);
}

int ad5710r_load_dac(struct ad5710r *dev)
{
	if (!ready(dev))
		return -EINVAL;
	return write_byte(dev, AD5710R_R_TRIG_A, AD5710R_SLD_TRIG);
}

/* --- conversions --------------------------------------------------------- */

/*
 * x * 65536 / full, rounded to the nearest code: -ERANGE below 0 or above
 * 0xFFFF. full is the value of code 65536 (never reached). Values below
 * half a code round to 0; -0 is 0.
 */
static int to_code(double x, double full, unsigned *code)
{
	double c;

	if (x < 0.0)
		return -ERANGE;
	c = x * 65536.0 / full + 0.5;
	if (!(c < 65536.0))
		return -ERANGE;
	*code = (unsigned)c;
	return 0;
}

int ad5710r_code_to_volts(unsigned code, float vref, unsigned range,
			  float *volts)
{
	if (!volts || code > AD5710R_CODE_MAX || !valid_vref(vref) ||
	    (range != AD5710R_RANGE_VREF && range != AD5710R_RANGE_2VREF))
		return -EINVAL;
	/* Exact in double (16 + 24 + 1 bits); one rounding to float. */
	*volts = (float)((double)code * (double)vref * (double)(range + 1) /
			 65536.0);
	return 0;
}

int ad5710r_volts_to_code(float volts, float vref, unsigned range,
			  unsigned *code)
{
	if (!code || volts != volts || !valid_vref(vref) ||
	    (range != AD5710R_RANGE_VREF && range != AD5710R_RANGE_2VREF))
		return -EINVAL;
	return to_code((double)volts, (double)vref * (double)(range + 1),
		       code);
}

int ad5710r_code_to_milliamps(unsigned code, float *milliamps)
{
	if (!milliamps || code > AD5710R_CODE_MAX)
		return -EINVAL;
	*milliamps = (float)((double)code * 50.0 / 65536.0);
	return 0;
}

int ad5710r_milliamps_to_code(float milliamps, unsigned *code)
{
	if (!code || milliamps != milliamps)
		return -EINVAL;
	return to_code((double)milliamps, 50.0, code);
}

/*
 * Monitor inputs are kept within +-100 V, far beyond any pin of the chip,
 * so the result always fits in a float.
 */
#define MON_MAX_V 100.0f

/* finite: not NaN, not infinite */
static int is_finite(float x)
{
	return x == x && x - x == 0.0f;
}

int ad5710r_monitor_to_celsius(float mux_volts, float *celsius)
{
	if (!celsius || !is_finite(mux_volts))
		return -EINVAL;
	if (mux_volts < -MON_MAX_V || mux_volts > MON_MAX_V)
		return -ERANGE;
	*celsius = (float)(((double)mux_volts - 0.434) / 1.774e-3 + 25.0);
	return 0;
}

int ad5710r_monitor_to_milliamps(float mux_volts, float pvdd_volts,
				 float *milliamps)
{
	if (!milliamps || !is_finite(mux_volts) || !is_finite(pvdd_volts))
		return -EINVAL;
	if (mux_volts < -MON_MAX_V || mux_volts > MON_MAX_V ||
	    pvdd_volts < -MON_MAX_V || pvdd_volts > MON_MAX_V)
		return -ERANGE;
	*milliamps = (float)(((double)pvdd_volts - (double)mux_volts) /
			     1.84 * 1000.0);
	return 0;
}

/* --- functional layer, in units ------------------------------------------ */

int ad5710r_get_dac_volts(struct ad5710r *dev, unsigned channel, float vref,
			  float *volts)
{
	unsigned range = 0, code = 0;
	int r;

	if (!ready(dev) || channel >= AD5710R_CHANNELS || !volts ||
	    !valid_vref(vref))
		return -EINVAL;
	r = spi_lock(dev->bus);
	if (r)
		return r;
	r = ad5710r_get_vdac_range(dev, &range);
	if (!r)
		r = ad5710r_get_dac_code(dev, channel, &code);
	r = unlock(dev, r);
	if (!r)
		r = ad5710r_code_to_volts(code, vref, range, volts);
	return r;
}

int ad5710r_set_dac_volts(struct ad5710r *dev, unsigned channel, float vref,
			  float volts)
{
	unsigned range = 0, code = 0;
	int r;

	if (!ready(dev) || channel >= AD5710R_CHANNELS || volts != volts ||
	    !valid_vref(vref))
		return -EINVAL;
	r = spi_lock(dev->bus);
	if (r)
		return r;
	r = ad5710r_get_vdac_range(dev, &range);
	if (!r)
		r = ad5710r_volts_to_code(volts, vref, range, &code);
	if (!r)
		r = ad5710r_set_dac_code(dev, channel, code);
	return unlock(dev, r);
}

int ad5710r_get_dac_milliamps(struct ad5710r *dev, unsigned channel,
			      float *milliamps)
{
	unsigned code = 0;
	int r;

	if (!ready(dev) || channel >= AD5710R_CHANNELS || !milliamps)
		return -EINVAL;
	r = ad5710r_get_dac_code(dev, channel, &code);
	if (!r)
		r = ad5710r_code_to_milliamps(code, milliamps);
	return r;
}

int ad5710r_set_dac_milliamps(struct ad5710r *dev, unsigned channel,
			      float milliamps)
{
	unsigned code = 0;
	int r;

	if (!ready(dev) || channel >= AD5710R_CHANNELS || milliamps != milliamps)
		return -EINVAL;
	r = ad5710r_milliamps_to_code(milliamps, &code);
	if (!r)
		r = ad5710r_set_dac_code(dev, channel, code);
	return r;
}

/* --- monitor ------------------------------------------------------------- */

int ad5710r_get_monitor(struct ad5710r *dev, unsigned *source,
			unsigned *channel)
{
	unsigned v = 0, s = 0, c = 0;
	int r;

	if (!ready(dev) || !source || !channel)
		return -EINVAL;
	r = read_byte(dev, AD5710R_R_MUX_SELECT, &v);
	if (r)
		return r;
	ad5710r_mon_decode(v & 0x1fu, &s, &c);
	*source = s;
	*channel = c;
	return 0;
}

int ad5710r_set_monitor(struct ad5710r *dev, unsigned source,
			unsigned channel)
{
	unsigned sel = 0;
	int r;

	if (!ready(dev) || ad5710r_mon_sel(source, channel, &sel))
		return -EINVAL;
	r = spi_lock(dev->bus);
	if (r)
		return r;
	/* The chip ignores MUX_OUT_SELECT unless GROUP_SEL is its address. */
	r = write_byte(dev, AD5710R_R_MUX_GROUP, dev->address);
	if (!r)
		r = write_byte(dev, AD5710R_R_MUX_SELECT, sel);
	return unlock(dev, r);
}

/* --- reset --------------------------------------------------------------- */

int ad5710r_reset(struct ad5710r *dev)
{
	unsigned a = 0;
	int r;

	if (!ready(dev))
		return -EINVAL;
	r = spi_lock(dev->bus);
	if (r)
		return r;
	r = read_byte(dev, AD5710R_R_CONFIG_A, &a);
	/* Not a valid read: b5 and b4 would be written back as garbage. */
	if (!r && !ad5710r_config_a_valid(a))
		r = -EIO;
	if (!r)
		r = write_byte(dev, AD5710R_R_CONFIG_A, ad5710r_reset_value(a));
	return unlock(dev, r);
}
