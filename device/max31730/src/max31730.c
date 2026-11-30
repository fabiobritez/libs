#define _POSIX_C_SOURCE 200809L

#include "max31730.h"
#include "i2c.h"
#include "private.h"
#include "format.h"

#include <errno.h>
#include <string.h>

#ifndef BUILD_COMMIT
#define BUILD_COMMIT "unknown"
#endif

#define STR_(x) #x
#define STR(x) STR_(x)

/* Registers the driver uses by itself (REGISTROS.md section 4). */
#define R_LOCAL_TEMP 0x00	/* channel n at 0x00 + 2n */
#define R_CONFIG 0x13
#define R_DIODE_FAULT 0x36
#define R_MFR_ID 0x50
#define R_REVISION 0x51

#define MFR_ID_VALUE 0x4d
#define CONFIG_EXTRANGE 0x02	/* 1: extended format, +64 degrees C */
#define DIODE_FAULT_CHANNELS 0x0e	/* b3..b1: remote 3..1 */

#define ADDR_ARA 0x0c

/* --- table --------------------------------------------------------------- */

#define U_NONE ""
#define U_C "\xc2\xb0" "C"

#define F_RO MAX31730_REG_R
#define F_RW (MAX31730_REG_R | MAX31730_REG_W)
#define F_T16 (MAX31730_REG_FMT_SCALED | MAX31730_REG_SIGNED | MAX31730_REG_CONTEXT)
#define F_OFS MAX31730_REG_FMT_OFFSET
#define F_IDEAL MAX31730_REG_FMT_IDEALITY
#define F_LIVE MAX31730_REG_LIVE
#define F_EFFECT MAX31730_REG_EFFECT
#define F_DANGER MAX31730_REG_DANGER
#define F_REFF MAX31730_REG_READ_EFFECT

/*
 * REGISTROS.md sections 4 and 8: one entry per value; a 16-bit value at the
 * address of its high byte. The references only move Highest Temperature,
 * no pin: no EFFECT.
 */
static const struct max31730_reg regs[] = {
	{ "LOCAL_TEMPERATURE", U_C, 0x00, 2, 0, F_RO | F_T16 | F_LIVE },
	{ "REMOTE_1_TEMPERATURE", U_C, 0x02, 2, 0, F_RO | F_T16 | F_LIVE },
	{ "REMOTE_2_TEMPERATURE", U_C, 0x04, 2, 0, F_RO | F_T16 | F_LIVE },
	{ "REMOTE_3_TEMPERATURE", U_C, 0x06, 2, 0, F_RO | F_T16 | F_LIVE },
	{ "HIGHEST_TEMPERATURE", U_C, 0x10, 2, 0, F_RO | F_T16 | F_LIVE },
	{ "HIGHEST_TEMPERATURE_ENABLE", U_NONE, 0x12, 1, 0, F_RW },
	/* POR (b6) resets the chip, STOP and TIMEOUT, EXTRANGE (format). */
	{ "CONFIGURATION", U_NONE, 0x13, 1, 0, F_RW | F_EFFECT | F_DANGER },
	{ "CUSTOM_IDEALITY_FACTOR", U_NONE, 0x14, 1, 0, F_RW | F_IDEAL | F_EFFECT },
	{ "CUSTOM_IDEALITY_ENABLE", U_NONE, 0x15, 1, 0, F_RW | F_EFFECT },
	{ "CUSTOM_OFFSET", U_C, 0x16, 1, 0, F_RW | F_OFS | F_EFFECT },
	{ "CUSTOM_OFFSET_ENABLE", U_NONE, 0x17, 1, 0, F_RW | F_EFFECT },
	{ "FILTER_ENABLE", U_NONE, 0x18, 1, 0, F_RW | F_EFFECT },
	{ "BETA_COMPENSATION_ENABLE", U_NONE, 0x19, 1, 0, F_RW | F_EFFECT },
	/* A code of table 12, with undefined codes and a fault code: raw. */
	{ "BETA_VALUE_CHANNEL_1", U_NONE, 0x1a, 1, 0, F_RO | F_LIVE },
	{ "BETA_VALUE_CHANNEL_2", U_NONE, 0x1b, 1, 0, F_RO | F_LIVE },
	{ "BETA_VALUE_CHANNEL_3", U_NONE, 0x1c, 1, 0, F_RO | F_LIVE },
	{ "LOCAL_THERMAL_HIGH_LIMIT", U_C, 0x20, 2, 0, F_RW | F_T16 | F_EFFECT },
	{ "REMOTE_1_THERMAL_HIGH_LIMIT", U_C, 0x22, 2, 0, F_RW | F_T16 | F_EFFECT },
	{ "REMOTE_2_THERMAL_HIGH_LIMIT", U_C, 0x24, 2, 0, F_RW | F_T16 | F_EFFECT },
	{ "REMOTE_3_THERMAL_HIGH_LIMIT", U_C, 0x26, 2, 0, F_RW | F_T16 | F_EFFECT },
	{ "THERMAL_LOW_LIMIT_ALL_CHANNELS", U_C, 0x30, 2, 0, F_RW | F_T16 | F_EFFECT },
	{ "THERMAL_STATUS_HIGH_TEMPERATURE", U_NONE, 0x32, 1, 0, F_RO | F_LIVE | F_REFF },
	{ "THERMAL_STATUS_LOW_TEMPERATURE", U_NONE, 0x33, 1, 0, F_RO | F_LIVE | F_REFF },
	{ "THERM_MASK", U_NONE, 0x34, 1, 0, F_RW | F_EFFECT },
	{ "TEMPERATURE_CHANNEL_ENABLE", U_NONE, 0x35, 1, 0, F_RW | F_EFFECT },
	/* D4: R in the map, R/W in its own page; taken as R. */
	{ "DIODE_FAULT_STATUS", U_NONE, 0x36, 1, 0, F_RO | F_LIVE | F_REFF },
	{ "LOCAL_REFERENCE_TEMPERATURE", U_C, 0x40, 2, 0, F_RW | F_T16 },
	{ "REMOTE_1_REFERENCE_TEMPERATURE", U_C, 0x42, 2, 0, F_RW | F_T16 },
	{ "REMOTE_2_REFERENCE_TEMPERATURE", U_C, 0x44, 2, 0, F_RW | F_T16 },
	{ "REMOTE_3_REFERENCE_TEMPERATURE", U_C, 0x46, 2, 0, F_RW | F_T16 },
	/* D5: R in the map, R/W in their own page; taken as R. */
	{ "MANUFACTURER_ID", U_NONE, 0x50, 1, 0, F_RO },
	{ "REVISION_CODE", U_NONE, 0x51, 1, 0, F_RO },
};

#define N_REGS ((int)(sizeof(regs) / sizeof(regs[0])))

const char *max31730_version(void)
{
	return STR(MAX31730_VERSION_MAJOR) "." STR(MAX31730_VERSION_MINOR) "."
	       STR(MAX31730_VERSION_PATCH) "+" BUILD_COMMIT;
}

/* --- checks -------------------------------------------------------------- */

static int ready(const struct max31730 *dev)
{
	return dev && dev->magic == MAX31730_MAGIC && dev->bus;
}

static const struct max31730_reg *by_code(unsigned code)
{
	int i;

	for (i = 0; i < N_REGS; i++)
		if (regs[i].code == code)
			return &regs[i];
	return NULL;
}

/* 0 if reg is a descriptor of this table and dev is initialized. */
static int check_reg(const struct max31730 *dev, const struct max31730_reg *reg)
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

static uint32_t raw_max(const struct max31730_reg *reg)
{
	return reg->size == 1 ? 0xffu : 0xffffu;
}

static int is_raw(const struct max31730_reg *reg)
{
	return (reg->flags & MAX31730_REG_FMT_MASK) == MAX31730_REG_FMT_RAW;
}

/* --- bus ----------------------------------------------------------------- */

/* One transfer: the register address, then exactly reg->size bytes. */
static int raw_read(const struct max31730 *dev, const struct max31730_reg *reg,
		    uint32_t *raw)
{
	uint8_t cmd = (uint8_t)reg->code, b[2];
	int r;

	r = i2c_xfer(dev->bus, dev->addr, &cmd, 1, b, reg->size);
	if (!r)
		*raw = reg->size == 1 ? b[0] : (uint32_t)(b[0] << 8 | b[1]);
	return r;
}

/* One transfer: the register address and its bytes, high byte first. */
static int raw_write(const struct max31730 *dev,
		     const struct max31730_reg *reg, uint32_t raw)
{
	uint8_t tx[3];

	tx[0] = (uint8_t)reg->code;
	if (reg->size == 1) {
		tx[1] = (uint8_t)raw;
	} else {
		tx[1] = (uint8_t)(raw >> 8);
		tx[2] = (uint8_t)(raw & 0xffu);
	}
	return i2c_xfer(dev->bus, dev->addr, tx, 1 + reg->size, NULL, 0);
}

/* Releases the bus; the first error wins. */
static int unlock(const struct max31730 *dev, int r)
{
	int u = i2c_unlock(dev->bus);

	return r ? r : u;
}

/* --- init ---------------------------------------------------------------- */

int max31730_init(struct max31730 *dev, struct i2c *bus, unsigned addr)
{
	uint8_t id, rev;
	int r;

	if (!dev || !bus || addr == ADDR_ARA)
		return -EINVAL;
	r = i2c_read_byte(bus, addr, R_MFR_ID, &id);
	if (r)
		return r;
	if (id != MFR_ID_VALUE)
		return -ENODEV;
	r = i2c_read_byte(bus, addr, R_REVISION, &rev);
	if (r)
		return r;

	dev->bus = bus;
	dev->addr = addr;
	dev->revision = rev;
	dev->magic = MAX31730_MAGIC;
	return 0;
}

/* --- register map -------------------------------------------------------- */

int max31730_reg_count(const struct max31730 *dev)
{
	return ready(dev) ? N_REGS : -EINVAL;
}

const struct max31730_reg *max31730_reg_at(const struct max31730 *dev,
					   int index)
{
	if (!ready(dev) || index < 0 || index >= N_REGS)
		return NULL;
	return &regs[index];
}

const struct max31730_reg *max31730_reg_find(const struct max31730 *dev,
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

static int check_read(const struct max31730 *dev,
		      const struct max31730_reg *reg, int page, const void *out)
{
	int r = check_reg(dev, reg);

	if (r)
		return r;
	if (!out || page != 0)
		return -EINVAL;
	if (!(reg->flags & MAX31730_REG_R))
		return -EACCES;
	return 0;
}

static int check_write(const struct max31730 *dev,
		       const struct max31730_reg *reg, int page)
{
	int r = check_reg(dev, reg);

	if (r)
		return r;
	if (page != 0)
		return -EINVAL;
	if (!(reg->flags & MAX31730_REG_W))
		return -EACCES;
	return 0;
}

int max31730_read_reg(struct max31730 *dev, const struct max31730_reg *reg,
		      int page, uint32_t *raw)
{
	uint32_t v;
	int r;

	r = check_read(dev, reg, page, raw);
	if (!r)
		r = raw_read(dev, reg, &v);
	if (!r)
		*raw = v;
	return r;
}

int max31730_write_reg(struct max31730 *dev, const struct max31730_reg *reg,
		       int page, uint32_t raw)
{
	int r;

	r = check_write(dev, reg, page);
	if (r)
		return r;
	if (raw > raw_max(reg))
		return -ERANGE;
	return raw_write(dev, reg, raw);
}

int max31730_update_reg(struct max31730 *dev, const struct max31730_reg *reg,
			int page, uint32_t mask, uint32_t val)
{
	uint32_t old = 0;
	int r;

	r = check_write(dev, reg, page);
	if (r)
		return r;
	if (mask > raw_max(reg))
		return -ERANGE;
	if (val & ~mask)
		return -EINVAL;

	r = i2c_lock(dev->bus);
	if (r)
		return r;
	r = raw_read(dev, reg, &old);
	if (!r)
		r = raw_write(dev, reg, (old & ~mask) | val);
	return unlock(dev, r);
}

/* --- values -------------------------------------------------------------- */

/* reg checked; extended: EXTRANGE, used by the temperature format only. */
static int decode_with(const struct max31730_reg *reg, uint32_t raw,
		       int extended, float *val)
{
	float f;
	int r = 0;

	if (is_raw(reg))
		return -EOPNOTSUPP;
	if (raw > raw_max(reg))
		return -ERANGE;
	switch (reg->flags & MAX31730_REG_FMT_MASK) {
	case MAX31730_REG_FMT_OFFSET:
		fmt_offset_decode((uint8_t)raw, &f);
		break;
	case MAX31730_REG_FMT_IDEALITY:
		r = fmt_ideality_decode((uint8_t)raw, &f);
		break;
	default:
		fmt_temp_decode((uint16_t)raw, extended, &f);
		break;
	}
	if (!r)
		*val = f;
	return r;
}

static int encode_with(const struct max31730_reg *reg, float val,
		       int extended, uint32_t *raw)
{
	uint16_t w = 0;
	uint8_t b = 0;
	int r;

	if (is_raw(reg))
		return -EOPNOTSUPP;
	switch (reg->flags & MAX31730_REG_FMT_MASK) {
	case MAX31730_REG_FMT_OFFSET:
		r = fmt_offset_encode(val, &b);
		w = b;
		break;
	case MAX31730_REG_FMT_IDEALITY:
		r = fmt_ideality_encode(val, &b);
		w = b;
		break;
	default:
		r = fmt_temp_encode(val, extended, &w);
		break;
	}
	if (!r)
		*raw = w;
	return r;
}

int max31730_decode(const struct max31730 *dev, const struct max31730_reg *reg,
		    uint32_t raw, float *val)
{
	int r = check_reg(dev, reg);

	if (r)
		return r;
	if (!val)
		return -EINVAL;
	if (reg->flags & MAX31730_REG_CONTEXT)
		return -EOPNOTSUPP;
	return decode_with(reg, raw, 0, val);
}

int max31730_encode(const struct max31730 *dev, const struct max31730_reg *reg,
		    float val, uint32_t *raw)
{
	int r = check_reg(dev, reg);

	if (r)
		return r;
	if (!raw)
		return -EINVAL;
	if (reg->flags & MAX31730_REG_CONTEXT)
		return -EOPNOTSUPP;
	return encode_with(reg, val, 0, raw);
}

int max31730_read_value(struct max31730 *dev, const struct max31730_reg *reg,
			int page, float *val)
{
	uint32_t raw = 0, cfg = 0;
	float f;
	int r;

	r = check_read(dev, reg, page, val);
	if (r)
		return r;
	if (is_raw(reg))
		return -EOPNOTSUPP;
	if (reg->flags & MAX31730_REG_CONTEXT) {
		/* EXTRANGE and the value in one hold of the bus. */
		r = i2c_lock(dev->bus);
		if (r)
			return r;
		r = raw_read(dev, by_code(R_CONFIG), &cfg);
		if (!r)
			r = raw_read(dev, reg, &raw);
		r = unlock(dev, r);
	} else {
		r = raw_read(dev, reg, &raw);
	}
	if (!r)
		r = decode_with(reg, raw, (cfg & CONFIG_EXTRANGE) != 0, &f);
	if (!r)
		*val = f;
	return r;
}

int max31730_write_value(struct max31730 *dev, const struct max31730_reg *reg,
			 int page, float val)
{
	uint32_t raw = 0, cfg = 0;
	int r;

	r = check_write(dev, reg, page);
	if (r)
		return r;
	if (is_raw(reg))
		return -EOPNOTSUPP;
	if (val != val)
		return -EINVAL;
	if (!(reg->flags & MAX31730_REG_CONTEXT)) {
		r = encode_with(reg, val, 0, &raw);
		return r ? r : raw_write(dev, reg, raw);
	}
	/* The format is read, and the value written, in one hold. */
	r = i2c_lock(dev->bus);
	if (r)
		return r;
	r = raw_read(dev, by_code(R_CONFIG), &cfg);
	if (!r)
		r = encode_with(reg, val, (cfg & CONFIG_EXTRANGE) != 0, &raw);
	if (!r)
		r = raw_write(dev, reg, raw);
	return unlock(dev, r);
}

/* --- functional layer ---------------------------------------------------- */

int max31730_read_temperature(struct max31730 *dev, unsigned channel,
			      float *celsius)
{
	if (!ready(dev) || !celsius || channel >= MAX31730_CHANNELS)
		return -EINVAL;
	return max31730_read_value(dev, by_code(R_LOCAL_TEMP + 2 * channel), 0,
				   celsius);
}

int max31730_read_diode_faults(struct max31730 *dev, unsigned *channels)
{
	uint32_t v;
	int r;

	if (!ready(dev) || !channels)
		return -EINVAL;
	r = max31730_read_reg(dev, by_code(R_DIODE_FAULT), 0, &v);
	if (!r)
		*channels = (unsigned)(v & DIODE_FAULT_CHANNELS);
	return r;
}
