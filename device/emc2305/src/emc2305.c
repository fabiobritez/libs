#define _POSIX_C_SOURCE 200809L

#include "emc2305.h"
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
#define R_FAN_STATUS 0x24	/* 0x24-0x27: the four status registers */
#define R_FAN_BASE 0x20		/* fan n at 0x20 + 0x10 n */
#define R_PRODUCT_ID 0xfd
#define R_MFR_ID 0xfe

/* Offsets in the block of a fan. */
#define O_SETTING 0x0
#define O_CONFIG1 0x2
#define O_TARGET 0xc
#define O_READING 0xe

#define PRODUCT_ID_EMC2305 0x34
#define MFR_ID_VALUE 0x5d
#define STATUS_WATCH 0x80u
#define STATUS_FANS 0x1fu

#define ADDR_ARA 0x0c
#define POLES_MAX 4

/* --- table --------------------------------------------------------------- */

#define U_NONE ""
#define U_PCT "%"
#define U_RPM "RPM"

#define F_RO EMC2305_REG_R
#define F_RW (EMC2305_REG_R | EMC2305_REG_W)
#define F_DRIVE EMC2305_REG_FMT_SCALED
#define F_TACH (EMC2305_REG_FMT_TACH | EMC2305_REG_CONTEXT)
#define F_LIVE EMC2305_REG_LIVE
#define F_EFFECT EMC2305_REG_EFFECT
#define F_DANGER EMC2305_REG_DANGER
#define F_REFF EMC2305_REG_READ_EFFECT

/*
 * The twelve values of fan n, whose block starts at b (REGISTROS.md
 * section 4). The 13-bit values are one entry at the even address of their
 * pair. Configuration 1 switches the mode and the meaning of the reading:
 * DANGER.
 */
#define FAN_REGS(n, b)                                                       \
	{ "FAN_" #n "_SETTING", U_PCT, b, 1, 0,                              \
	  F_RW | F_DRIVE | F_LIVE | F_EFFECT },                              \
	{ "PWM_" #n "_DIVIDE", U_NONE, b + 0x1, 1, 0, F_RW | F_EFFECT },     \
	{ "FAN_" #n "_CONFIGURATION_1", U_NONE, b + 0x2, 1, 0,               \
	  F_RW | F_EFFECT | F_DANGER },                                      \
	{ "FAN_" #n "_CONFIGURATION_2", U_NONE, b + 0x3, 1, 0,               \
	  F_RW | F_EFFECT },                                                 \
	{ "GAIN_" #n, U_NONE, b + 0x5, 1, 0, F_RW | F_EFFECT },              \
	{ "FAN_" #n "_SPIN_UP_CONFIGURATION", U_NONE, b + 0x6, 1, 0,         \
	  F_RW | F_EFFECT },                                                 \
	{ "FAN_" #n "_MAX_STEP", U_NONE, b + 0x7, 1, 0, F_RW | F_EFFECT },   \
	{ "FAN_" #n "_MINIMUM_DRIVE", U_PCT, b + 0x8, 1, 0,                  \
	  F_RW | F_DRIVE | F_EFFECT },                                       \
	{ "FAN_" #n "_VALID_TACH_COUNT", U_NONE, b + 0x9, 1, 0,              \
	  F_RW | F_EFFECT },                                                 \
	{ "FAN_" #n "_DRIVE_FAIL_BAND", U_NONE, b + 0xa, 2, 0,               \
	  F_RW | F_EFFECT },                                                 \
	{ "TACH_" #n "_TARGET", U_RPM, b + 0xc, 2, 0,                        \
	  F_RW | F_TACH | F_EFFECT },                                        \
	{ "TACH_" #n "_READING", U_RPM, b + 0xe, 2, 0,                       \
	  F_RO | F_TACH | F_LIVE }

static const struct emc2305_reg regs[] = {
	/*
	 * MASK (ALERT), DIS_TO, WD_EN (watchdog), DRECK (CLK drives). LIVE: an
	 * alert response read with /ALERT low sets MASK.
	 */
	{ "CONFIGURATION", U_NONE, 0x20, 1, 0,
	  F_RW | F_LIVE | F_EFFECT | F_DANGER },
	{ "FAN_STATUS", U_NONE, 0x24, 1, 0, F_RO | F_LIVE | F_REFF },
	{ "FAN_STALL_STATUS", U_NONE, 0x25, 1, 0, F_RO | F_LIVE | F_REFF },
	{ "FAN_SPIN_STATUS", U_NONE, 0x26, 1, 0, F_RO | F_LIVE | F_REFF },
	{ "DRIVE_FAIL_STATUS", U_NONE, 0x27, 1, 0, F_RO | F_LIVE | F_REFF },
	{ "FAN_INTERRUPT_ENABLE", U_NONE, 0x29, 1, 0, F_RW | F_EFFECT },
	/* Polarity inverts the drive; output type: push-pull or open drain. */
	{ "PWM_POLARITY_CONFIG", U_NONE, 0x2a, 1, 0, F_RW | F_EFFECT | F_DANGER },
	{ "PWM_OUTPUT_CONFIG", U_NONE, 0x2b, 1, 0, F_RW | F_EFFECT | F_DANGER },
	{ "PWM_BASEF45", U_NONE, 0x2c, 1, 0, F_RW | F_EFFECT },
	{ "PWM_BASEF123", U_NONE, 0x2d, 1, 0, F_RW | F_EFFECT },
	FAN_REGS(1, 0x30),
	FAN_REGS(2, 0x40),
	FAN_REGS(3, 0x50),
	FAN_REGS(4, 0x60),
	FAN_REGS(5, 0x70),
	/* LOCK: read-only SWL registers until a power cycle. */
	{ "SOFTWARE_LOCK", U_NONE, 0xef, 1, 0, F_RW | F_EFFECT | F_DANGER },
	{ "PRODUCT_FEATURES", U_NONE, 0xfc, 1, 0, F_RO },
	{ "PRODUCT_ID", U_NONE, 0xfd, 1, 0, F_RO },
	{ "MANUFACTURER_ID", U_NONE, 0xfe, 1, 0, F_RO },
	{ "REVISION", U_NONE, 0xff, 1, 0, F_RO },
};

#define N_REGS ((int)(sizeof(regs) / sizeof(regs[0])))

const char *emc2305_version(void)
{
	return STR(EMC2305_VERSION_MAJOR) "." STR(EMC2305_VERSION_MINOR) "."
	       STR(EMC2305_VERSION_PATCH) "+" BUILD_COMMIT;
}

/* --- checks -------------------------------------------------------------- */

static int ready(const struct emc2305 *dev)
{
	return dev && dev->magic == EMC2305_MAGIC && dev->bus;
}

static const struct emc2305_reg *by_code(unsigned code)
{
	int i;

	for (i = 0; i < N_REGS; i++)
		if (regs[i].code == code)
			return &regs[i];
	return NULL;
}

/* fan 1 to 5; the caller checked it. */
static const struct emc2305_reg *fan_reg(unsigned fan, unsigned offset)
{
	return by_code(R_FAN_BASE + 0x10u * fan + offset);
}

/* 0 if reg is a descriptor of this table and dev is initialized. */
static int check_reg(const struct emc2305 *dev, const struct emc2305_reg *reg)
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

static uint32_t raw_max(const struct emc2305_reg *reg)
{
	return reg->size == 1 ? 0xffu : 0xffffu;
}

static unsigned fmt_of(const struct emc2305_reg *reg)
{
	return reg->flags & EMC2305_REG_FMT_MASK;
}

static int valid_fan(unsigned fan)
{
	return fan >= 1 && fan <= EMC2305_FANS;
}

static int valid_poles(unsigned poles)
{
	return poles >= 1 && poles <= POLES_MAX;
}

/* --- bus ----------------------------------------------------------------- */

/*
 * The 13-bit values: TACH n Reading has its high byte at the even address,
 * the target and the drive fail band their low byte (REGISTROS.md 2).
 */
static int high_first(const struct emc2305_reg *reg)
{
	return (reg->code & 0x0fu) == O_READING;
}

/* One transfer: the register address, then exactly reg->size bytes. */
static int raw_read(const struct emc2305 *dev, const struct emc2305_reg *reg,
		    uint32_t *raw)
{
	uint8_t cmd = (uint8_t)reg->code, b[2];
	int r;

	r = i2c_xfer(dev->bus, dev->addr, &cmd, 1, b, reg->size);
	if (r)
		return r;
	if (reg->size == 1)
		*raw = b[0];
	else if (high_first(reg))
		*raw = (uint32_t)b[0] << 8 | b[1];
	else
		*raw = (uint32_t)b[1] << 8 | b[0];
	return 0;
}

/* One transfer: the register address and its bytes, in the bus order. */
static int raw_write(const struct emc2305 *dev, const struct emc2305_reg *reg,
		     uint32_t raw)
{
	uint8_t tx[3], hi = (uint8_t)(raw >> 8), lo = (uint8_t)(raw & 0xffu);

	tx[0] = (uint8_t)reg->code;
	if (reg->size == 1) {
		tx[1] = lo;
	} else if (high_first(reg)) {
		tx[1] = hi;
		tx[2] = lo;
	} else {
		tx[1] = lo;
		tx[2] = hi;
	}
	return i2c_xfer(dev->bus, dev->addr, tx, 1 + reg->size, NULL, 0);
}

/* Releases the bus; the first error wins. */
static int unlock(const struct emc2305 *dev, int r)
{
	int u = i2c_unlock(dev->bus);

	return r ? r : u;
}

/* --- init ---------------------------------------------------------------- */

int emc2305_init(struct emc2305 *dev, struct i2c *bus, unsigned addr)
{
	uint8_t mfr, product;
	int r;

	if (!dev || !bus || addr == ADDR_ARA)
		return -EINVAL;
	r = i2c_read_byte(bus, addr, R_MFR_ID, &mfr);
	if (r)
		return r;
	if (mfr != MFR_ID_VALUE)
		return -ENODEV;
	r = i2c_read_byte(bus, addr, R_PRODUCT_ID, &product);
	if (r)
		return r;
	if (product != PRODUCT_ID_EMC2305)
		return -ENODEV;

	dev->bus = bus;
	dev->addr = addr;
	dev->magic = EMC2305_MAGIC;
	return 0;
}

/* --- register map -------------------------------------------------------- */

int emc2305_reg_count(const struct emc2305 *dev)
{
	return ready(dev) ? N_REGS : -EINVAL;
}

const struct emc2305_reg *emc2305_reg_at(const struct emc2305 *dev, int index)
{
	if (!ready(dev) || index < 0 || index >= N_REGS)
		return NULL;
	return &regs[index];
}

const struct emc2305_reg *emc2305_reg_find(const struct emc2305 *dev,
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

static int check_read(const struct emc2305 *dev, const struct emc2305_reg *reg,
		      int page, const void *out)
{
	int r = check_reg(dev, reg);

	if (r)
		return r;
	if (!out || page != 0)
		return -EINVAL;
	if (!(reg->flags & EMC2305_REG_R))
		return -EACCES;
	return 0;
}

static int check_write(const struct emc2305 *dev,
		       const struct emc2305_reg *reg, int page)
{
	int r = check_reg(dev, reg);

	if (r)
		return r;
	if (page != 0)
		return -EINVAL;
	if (!(reg->flags & EMC2305_REG_W))
		return -EACCES;
	return 0;
}

int emc2305_read_reg(struct emc2305 *dev, const struct emc2305_reg *reg,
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

int emc2305_write_reg(struct emc2305 *dev, const struct emc2305_reg *reg,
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

int emc2305_update_reg(struct emc2305 *dev, const struct emc2305_reg *reg,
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

/*
 * The conversions of read_value and write_value. A tachometer value uses
 * config1 (its fan's Configuration 1) for m only: with EDG set for the
 * fan's poles, (edges - 1) / poles is 2, equation 4-3 (REGISTROS.md 9).
 */
static int decode_with(const struct emc2305_reg *reg, uint32_t raw,
		       uint32_t config1, float *val)
{
	if (raw > raw_max(reg))
		return -ERANGE;
	if (fmt_of(reg) == EMC2305_REG_FMT_SCALED) {
		fmt_drive_decode((uint8_t)raw, val);
		return 0;
	}
	if ((reg->code & 0x0fu) == O_TARGET && fmt_target_off(raw)) {
		*val = 0.0f;
		return 0;
	}
	return fmt_tach_decode(raw >> 3, 5, fmt_range_m(config1), 2, val);
}

static int encode_with(const struct emc2305_reg *reg, float val,
		       uint32_t config1, uint32_t *raw)
{
	unsigned count = 0;
	uint8_t code = 0;
	int r;

	if (fmt_of(reg) == EMC2305_REG_FMT_SCALED) {
		r = fmt_drive_encode(val, &code);
		if (!r)
			*raw = code;
		return r;
	}
	r = fmt_tach_encode(val, 5, fmt_range_m(config1), 2, &count);
	if (!r)
		*raw = (uint32_t)count << 3;
	return r;
}

/* Configuration 1 of the fan whose block holds reg. */
static const struct emc2305_reg *config1_of(const struct emc2305_reg *reg)
{
	return by_code((reg->code & 0xf0u) | O_CONFIG1);
}

int emc2305_decode(const struct emc2305 *dev, const struct emc2305_reg *reg,
		   uint32_t raw, float *val)
{
	float f;
	int r = check_reg(dev, reg);

	if (r)
		return r;
	if (!val)
		return -EINVAL;
	if (fmt_of(reg) == EMC2305_REG_FMT_RAW ||
	    (reg->flags & EMC2305_REG_CONTEXT))
		return -EOPNOTSUPP;
	r = decode_with(reg, raw, 0, &f);
	if (!r)
		*val = f;
	return r;
}

int emc2305_encode(const struct emc2305 *dev, const struct emc2305_reg *reg,
		   float val, uint32_t *raw)
{
	int r = check_reg(dev, reg);

	if (r)
		return r;
	if (!raw)
		return -EINVAL;
	if (fmt_of(reg) == EMC2305_REG_FMT_RAW ||
	    (reg->flags & EMC2305_REG_CONTEXT))
		return -EOPNOTSUPP;
	return encode_with(reg, val, 0, raw);
}

int emc2305_read_value(struct emc2305 *dev, const struct emc2305_reg *reg,
		       int page, float *val)
{
	uint32_t raw = 0, cfg = 0;
	float f;
	int r;

	r = check_read(dev, reg, page, val);
	if (r)
		return r;
	if (fmt_of(reg) == EMC2305_REG_FMT_RAW)
		return -EOPNOTSUPP;
	if (reg->flags & EMC2305_REG_CONTEXT) {
		/* The range and the value in one hold of the bus. */
		r = i2c_lock(dev->bus);
		if (r)
			return r;
		r = raw_read(dev, config1_of(reg), &cfg);
		if (!r)
			r = raw_read(dev, reg, &raw);
		r = unlock(dev, r);
	} else {
		r = raw_read(dev, reg, &raw);
	}
	if (!r)
		r = decode_with(reg, raw, cfg, &f);
	if (!r)
		*val = f;
	return r;
}

int emc2305_write_value(struct emc2305 *dev, const struct emc2305_reg *reg,
			int page, float val)
{
	uint32_t raw = 0, cfg = 0;
	int r;

	r = check_write(dev, reg, page);
	if (r)
		return r;
	if (fmt_of(reg) == EMC2305_REG_FMT_RAW)
		return -EOPNOTSUPP;
	if (val != val)
		return -EINVAL;
	if (!(reg->flags & EMC2305_REG_CONTEXT)) {
		r = encode_with(reg, val, 0, &raw);
		return r ? r : raw_write(dev, reg, raw);
	}
	/* The range is read, and the value written, in one hold. */
	r = i2c_lock(dev->bus);
	if (r)
		return r;
	r = raw_read(dev, config1_of(reg), &cfg);
	if (!r)
		r = encode_with(reg, val, cfg, &raw);
	if (!r)
		r = raw_write(dev, reg, raw);
	return unlock(dev, r);
}

/* --- functional layer ---------------------------------------------------- */

/* Configuration 1 and a tachometer value of fan, in one hold. */
static int read_tach(struct emc2305 *dev, unsigned fan, unsigned offset,
		     unsigned poles, float *rpm)
{
	uint32_t cfg = 0, raw = 0;
	float f;
	int r;

	r = i2c_lock(dev->bus);
	if (r)
		return r;
	r = raw_read(dev, fan_reg(fan, O_CONFIG1), &cfg);
	if (!r)
		r = raw_read(dev, fan_reg(fan, offset), &raw);
	r = unlock(dev, r);
	if (!r && offset == O_TARGET && fmt_target_off(raw))
		f = 0.0f;
	else if (!r)
		r = fmt_tach_decode(raw >> 3, fmt_edges(cfg), fmt_range_m(cfg),
				    poles, &f);
	if (!r)
		*rpm = f;
	return r;
}

int emc2305_read_rpm(struct emc2305 *dev, unsigned fan, unsigned poles,
		     float *rpm)
{
	if (!ready(dev) || !rpm || !valid_fan(fan) || !valid_poles(poles))
		return -EINVAL;
	return read_tach(dev, fan, O_READING, poles, rpm);
}

int emc2305_get_target_rpm(struct emc2305 *dev, unsigned fan, unsigned poles,
			   float *rpm)
{
	if (!ready(dev) || !rpm || !valid_fan(fan) || !valid_poles(poles))
		return -EINVAL;
	return read_tach(dev, fan, O_TARGET, poles, rpm);
}

int emc2305_set_target_rpm(struct emc2305 *dev, unsigned fan, unsigned poles,
			   float rpm)
{
	uint32_t cfg = 0;
	unsigned count = 0;
	int r;

	if (!ready(dev) || !valid_fan(fan) || !valid_poles(poles) || rpm != rpm)
		return -EINVAL;
	if (!(rpm >= 0.0f))
		return -ERANGE;
	/* The range and edges are read, and the target written, in one hold. */
	r = i2c_lock(dev->bus);
	if (r)
		return r;
	r = raw_read(dev, fan_reg(fan, O_CONFIG1), &cfg);
	if (!r)
		r = fmt_tach_encode(rpm, fmt_edges(cfg), fmt_range_m(cfg), poles,
				    &count);
	if (!r)
		r = raw_write(dev, fan_reg(fan, O_TARGET), (uint32_t)count << 3);
	return unlock(dev, r);
}

int emc2305_get_drive(struct emc2305 *dev, unsigned fan, float *percent)
{
	uint32_t raw;
	int r;

	if (!ready(dev) || !percent || !valid_fan(fan))
		return -EINVAL;
	r = raw_read(dev, fan_reg(fan, O_SETTING), &raw);
	if (!r)
		fmt_drive_decode((uint8_t)raw, percent);
	return r;
}

int emc2305_set_drive(struct emc2305 *dev, unsigned fan, float percent)
{
	uint8_t code = 0;
	int r;

	if (!ready(dev) || !valid_fan(fan))
		return -EINVAL;
	r = fmt_drive_encode(percent, &code);
	return r ? r : raw_write(dev, fan_reg(fan, O_SETTING), code);
}

int emc2305_read_status(struct emc2305 *dev, struct emc2305_status *status)
{
	uint8_t cmd = R_FAN_STATUS, b[4];
	int r;

	if (!ready(dev) || !status)
		return -EINVAL;
	r = i2c_xfer(dev->bus, dev->addr, &cmd, 1, b, sizeof(b));
	if (r)
		return r;
	status->watchdog = b[0] & STATUS_WATCH ? 1u : 0u;
	status->stall = b[1] & STATUS_FANS;
	status->spin_up = b[2] & STATUS_FANS;
	status->drive_fail = b[3] & STATUS_FANS;
	return 0;
}
