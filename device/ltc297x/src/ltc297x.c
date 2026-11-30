#define _POSIX_C_SOURCE 200809L

#include "ltc297x.h"
#include "pmbus.h"
#include "i2c.h"
#include "private.h"

#include <errno.h>
#include <string.h>

#ifndef BUILD_COMMIT
#define BUILD_COMMIT "unknown"
#endif

#define STR_(x) #x
#define STR(x) STR_(x)

/* Commands the driver uses by itself (REGISTROS.md section 4). */
#define C_CAPABILITY 0x19
#define C_VOUT_COMMAND 0x21
#define C_VOUT_MAX 0x24
#define C_VOUT_MARGIN_HIGH 0x25
#define C_VOUT_MARGIN_LOW 0x26
#define C_VIN_ON 0x35
#define C_VIN_OFF 0x36
#define C_VOUT_OV_FAULT 0x40
#define C_VOUT_OV_WARN 0x42
#define C_VOUT_UV_WARN 0x43
#define C_VOUT_UV_FAULT 0x44
#define C_OT_FAULT 0x4f
#define C_OT_WARN 0x51
#define C_UT_WARN 0x52
#define C_UT_FAULT 0x53
#define C_POWER_GOOD_ON 0x5e
#define C_POWER_GOOD_OFF 0x5f
#define C_TON_RISE 0x61
#define C_TON_MAX_FAULT 0x62
#define C_READ_VIN 0x88
#define C_READ_IIN 0x89
#define C_READ_VOUT 0x8b
#define C_READ_IOUT 0x8c
#define C_READ_TEMP1 0x8d
#define C_READ_POUT 0x96
#define C_READ_PIN 0x97
#define C_PMBUS_REVISION 0x98
#define C_MFR_CONFIG 0xd0
#define C_IOUT_SENSE 0xfa
#define C_MFR_SPECIAL_ID 0xe7
#define C_MFR_COMMON 0xef

#define COMMON_NOT_BUSY 0x40	/* Mfr_common_busyb: 1 = ready */
#define COMMON_RESERVED 0x3c	/* b[5:2] always read 1 */
#define CONFIG_IMON_SEL 0x0100	/* MFR_CONFIG_LTC2972: IMON input of the channel */
#define ID_MASK 0xfff0		/* Linux ltc2978.c (REGISTROS.md P5) */
#define ID_LTC2975 0x0220
#define ID_LTC2972 0x0310
#define CAPABILITY_VALUE 0xb0
#define REVISION_VALUE 0x11
#define L16_EXPONENT (-13)	/* VOUT_MODE is fixed at 0x13 in both models */
#define ADDR_FIRST 0x08
#define ADDR_LAST 0x77
#define ADDR_GLOBAL 0x5b
#define ADDR_ARA 0x0c

/*
 * Waits on MFR_COMMON. The datasheet gives a maximum only for
 * STORE_USER_ALL (4.1 s); RAM commands are typically under 0.5 ms, and the
 * chip may also go busy by itself for about 20 ms while it saves a fault
 * log. READY_MS covers that 20 ms five times, and the bus stays held for
 * it at most. EEPROM_MS covers STORE_USER_ALL and is over 10 times every
 * other typical EEPROM time (MFR_EE_ERASE, about 400 ms).
 */
#define READY_MS 100
#define RAM_MS 100
#define EEPROM_MS 5000

#define PAGES_LTC2975 0x0fu
#define PAGES_LTC2972 0x03u

/* --- tables -------------------------------------------------------------- */

#define U_NONE ""
#define U_V "V"
#define U_A "A"
#define U_W "W"
#define U_MS "ms"
#define U_MA "mA"
#define U_C "\xc2\xb0" "C"
#define U_CW "\xc2\xb0" "C/W"
#define U_PPM "ppm/\xc2\xb0" "C"
#define U_MOHM "m\xce\xa9"

#define F_RO LTC297X_REG_R
#define F_RW (LTC297X_REG_R | LTC297X_REG_W)
#define F_SEND LTC297X_REG_SEND
#define F_BLK (LTC297X_REG_R | LTC297X_REG_BLOCK)
#define F_L11 LTC297X_REG_FMT_L11
#define F_L16 LTC297X_REG_FMT_L16
#define F_SCALED LTC297X_REG_FMT_SCALED
#define F_SIGNED LTC297X_REG_SIGNED
#define F_LIVE LTC297X_REG_LIVE
#define F_EFFECT LTC297X_REG_EFFECT
#define F_DANGER LTC297X_REG_DANGER
#define F_NVM LTC297X_REG_NVM
#define F_NVMW LTC297X_REG_NVM_WRITE
#define F_SLOW LTC297X_REG_SLOW
#define F_REFF LTC297X_REG_READ_EFFECT
#define F_CLEARS LTC297X_REG_CLEARS
#define F_PALL LTC297X_REG_PAGE_ALL
#define F_CONTEXT LTC297X_REG_CONTEXT

#define PG_NO 0u
#define PG_YES PAGES_LTC2975
#define PG_P0 0u
#define REG_BOTH(n, u, c, s, p, f) { n, u, c, s, p, f },
#define REG_2975(n, u, c, s, p, f) { n, u, c, s, p, f },
#define REG_2972(n, u, c, s, p, f)
static const struct ltc297x_reg regs_2975[] = {
#include "regs.h"
};
#undef PG_YES
#undef PG_P0
#undef REG_2975
#undef REG_2972

#define PG_YES PAGES_LTC2972
#define PG_P0 0x01u
#define REG_2975(n, u, c, s, p, f)
#define REG_2972(n, u, c, s, p, f) { n, u, c, s, p, f },
static const struct ltc297x_reg regs_2972[] = {
#include "regs.h"
};

struct model {
	unsigned model;
	unsigned channels;
	const struct ltc297x_reg *regs;
	int count;
};

static const struct model models[2] = {
	{ LTC297X_MODEL_LTC2975, 4, regs_2975,
	  (int)(sizeof(regs_2975) / sizeof(regs_2975[0])) },
	{ LTC297X_MODEL_LTC2972, 2, regs_2972,
	  (int)(sizeof(regs_2972) / sizeof(regs_2972[0])) },
};

const char *ltc297x_version(void)
{
	return STR(LTC297X_VERSION_MAJOR) "." STR(LTC297X_VERSION_MINOR) "."
	       STR(LTC297X_VERSION_PATCH) "+" BUILD_COMMIT;
}

/* --- checks -------------------------------------------------------------- */

/* The model of an initialized instance, or NULL. */
static const struct model *model_of(const struct ltc297x *dev)
{
	size_t i;

	if (!dev || dev->magic != LTC297X_MAGIC || !dev->bus)
		return NULL;
	for (i = 0; i < sizeof(models) / sizeof(models[0]); i++)
		if (dev->model == models[i].model &&
		    dev->channels == models[i].channels)
			return &models[i];
	return NULL;
}

static int in_table(const struct model *m, const struct ltc297x_reg *reg)
{
	int i;

	/* Equality only: comparing pointers into another array with < is UB. */
	for (i = 0; i < m->count; i++)
		if (reg == &m->regs[i])
			return 1;
	return 0;
}

/* 0 if reg is a descriptor of dev's model. */
static int check_reg(const struct ltc297x *dev, const struct ltc297x_reg *reg)
{
	const struct model *m = model_of(dev);
	size_t i;

	if (!m || !reg)
		return -EINVAL;
	if (in_table(m, reg))
		return 0;
	for (i = 0; i < sizeof(models) / sizeof(models[0]); i++)
		if (&models[i] != m && in_table(&models[i], reg))
			return -EOPNOTSUPP;
	return -EINVAL;
}

static int check_page(const struct ltc297x_reg *reg, int page)
{
	if (!reg->pages)
		return page == 0 ? 0 : -EINVAL;
	if (page < 0 || page > 31 || !(reg->pages >> page & 1u))
		return -EINVAL;
	return 0;
}

/* The pmbus page argument for a valid page. */
static int pm_page(const struct ltc297x_reg *reg, int page)
{
	return reg->pages ? page : PMBUS_NO_PAGE;
}

static uint32_t raw_max(const struct ltc297x_reg *reg)
{
	return reg->size == 1 ? 0xffu : reg->size == 2 ? 0xffffu : 0u;
}

/* --- bus ----------------------------------------------------------------- */

/*
 * A busy chip NACKs the command byte of everything but MFR_COMMON. After a
 * read fails with a NACK-like error, MFR_COMMON tells a busy chip from an
 * absent one. Only for reads: a failed write keeps its own error (in the
 * OpenCores adapters -EIO is also a lost arbitration).
 */
static int busy_or(struct i2c *bus, unsigned addr, int r)
{
	uint8_t v;

	if (r != -EREMOTEIO && r != -EIO && r != -ENXIO)
		return r;
	if (pmbus_read_byte(bus, addr, PMBUS_PEC, PMBUS_NO_PAGE, C_MFR_COMMON,
			    &v) == 0 && !(v & COMMON_NOT_BUSY))
		return -EBUSY;
	return r;
}

static int wait_ready(const struct ltc297x *dev, unsigned ms)
{
	return pmbus_poll_byte(dev->bus, dev->addr, PMBUS_PEC, PMBUS_NO_PAGE,
			       C_MFR_COMMON, COMMON_NOT_BUSY, COMMON_NOT_BUSY,
			       ms);
}

/* The wait after a command that was written: -EBUSY there means that. */
static int wait_after(const struct ltc297x *dev, unsigned ms)
{
	int r = wait_ready(dev, ms);

	return r == -EBUSY ? -EINPROGRESS : r;
}

/* The commands of the datasheet's table 1 (EEPROM): waited for unlocked. */
static int eeprom_command(unsigned code)
{
	switch (code) {
	case 0x15:	/* STORE_USER_ALL */
	case 0x16:	/* RESTORE_USER_ALL */
	case 0xbe:	/* MFR_EE_ERASE */
	case 0xbf:	/* MFR_EE_DATA */
	case 0xea:	/* MFR_FAULT_LOG_STORE */
	case 0xeb:	/* MFR_FAULT_LOG_RESTORE */
	case 0xec:	/* MFR_FAULT_LOG_CLEAR */
		return 1;
	}
	return 0;
}

/* One read with the bus held and the chip already found ready. */
static int raw_read(const struct ltc297x *dev, const struct ltc297x_reg *reg,
		    int pmpage, uint32_t *raw)
{
	uint16_t w;
	uint8_t b;
	int r;

	if (reg->size == 1) {
		r = pmbus_read_byte(dev->bus, dev->addr, PMBUS_PEC, pmpage,
				    (uint8_t)reg->code, &b);
		if (!r)
			*raw = b;
	} else {
		r = pmbus_read_word(dev->bus, dev->addr, PMBUS_PEC, pmpage,
				    (uint8_t)reg->code, &w);
		if (!r)
			*raw = w;
	}
	return busy_or(dev->bus, dev->addr, r);
}

/*
 * Holds the bus and waits for the chip. Every access starts here, but the
 * read of MFR_COMMON itself: a busy chip NACKs everything else and records
 * a BUSY fault. On success the caller must unlock().
 */
static int begin(const struct ltc297x *dev)
{
	int r = i2c_lock(dev->bus);

	if (r)
		return r;
	r = wait_ready(dev, READY_MS);
	if (r)
		i2c_unlock(dev->bus);
	return r;
}

/* Releases the bus; the first error wins. */
static int unlock(const struct ltc297x *dev, int r)
{
	int u = i2c_unlock(dev->bus);

	return r ? r : u;
}

/*
 * One write, with the bus held by the caller: waits for the chip (-EBUSY:
 * nothing written), writes (PAGE first with a page; a failed write keeps
 * its error), and waits again after a RAM command that leaves the chip
 * busy (-EINPROGRESS). *eeprom tells the caller to wait after it releases
 * the bus.
 */
static int do_write(const struct ltc297x *dev, const struct ltc297x_reg *reg,
		    int pmpage, uint32_t raw, int *eeprom)
{
	uint8_t cmd = (uint8_t)reg->code;
	int r;

	r = wait_ready(dev, READY_MS);
	if (r)
		return r;
	if (reg->flags & LTC297X_REG_SEND)
		r = pmbus_send_byte(dev->bus, dev->addr, PMBUS_PEC, pmpage,
				    cmd);
	else if (reg->size == 1)
		r = pmbus_write_byte(dev->bus, dev->addr, PMBUS_PEC, pmpage,
				     cmd, (uint8_t)raw);
	else
		r = pmbus_write_word(dev->bus, dev->addr, PMBUS_PEC, pmpage,
				     cmd, (uint16_t)raw);
	if (r)
		return r;
	if (reg->flags & LTC297X_REG_SLOW) {
		if (eeprom_command(reg->code))
			*eeprom = 1;
		else
			r = wait_after(dev, RAM_MS);
	}
	return r;
}

/* After unlock(): the wait of an EEPROM command, with the bus free. */
static int finish(const struct ltc297x *dev, int r, int eeprom)
{
	if (!r && eeprom)
		r = wait_after(dev, EEPROM_MS);
	return r;
}

/* --- init ---------------------------------------------------------------- */

int ltc297x_init(struct ltc297x *dev, struct i2c *bus, unsigned addr)
{
	const struct model *m;
	uint16_t id;
	uint8_t v;
	int r;

	if (!dev || !bus || addr < ADDR_FIRST || addr > ADDR_LAST ||
	    addr == ADDR_GLOBAL || addr == ADDR_ARA)
		return -EINVAL;

	/* MFR_COMMON first: the only command a busy chip does not NACK. */
	r = pmbus_read_byte(bus, addr, PMBUS_PEC, PMBUS_NO_PAGE, C_MFR_COMMON,
			    &v);
	if (r)
		return r;
	if ((v & COMMON_RESERVED) != COMMON_RESERVED)
		return -ENODEV;
	if (!(v & COMMON_NOT_BUSY)) {
		r = pmbus_poll_byte(bus, addr, PMBUS_PEC, PMBUS_NO_PAGE,
				    C_MFR_COMMON, COMMON_NOT_BUSY,
				    COMMON_NOT_BUSY, READY_MS);
		if (r)
			return r;
	}

	/* Nothing paged: init does not know, and does not set, PAGE. */
	r = pmbus_read_word(bus, addr, PMBUS_PEC, PMBUS_NO_PAGE,
			    C_MFR_SPECIAL_ID, &id);
	if (r)
		return busy_or(bus, addr, r);
	if ((id & ID_MASK) == ID_LTC2975)
		m = &models[0];
	else if ((id & ID_MASK) == ID_LTC2972)
		m = &models[1];
	else
		return -ENODEV;

	r = pmbus_read_byte(bus, addr, PMBUS_PEC, PMBUS_NO_PAGE, C_CAPABILITY,
			    &v);
	if (r)
		return busy_or(bus, addr, r);
	if (v != CAPABILITY_VALUE)
		return -ENODEV;
	r = pmbus_read_byte(bus, addr, PMBUS_PEC, PMBUS_NO_PAGE,
			    C_PMBUS_REVISION, &v);
	if (r)
		return busy_or(bus, addr, r);
	if (v != REVISION_VALUE)
		return -ENODEV;

	dev->bus = bus;
	dev->addr = addr;
	dev->model = m->model;
	dev->channels = m->channels;
	dev->special_id = id;
	dev->magic = LTC297X_MAGIC;
	return 0;
}

/* --- register map -------------------------------------------------------- */

int ltc297x_reg_count(const struct ltc297x *dev)
{
	const struct model *m = model_of(dev);

	return m ? m->count : -EINVAL;
}

const struct ltc297x_reg *ltc297x_reg_at(const struct ltc297x *dev, int index)
{
	const struct model *m = model_of(dev);

	if (!m || index < 0 || index >= m->count)
		return NULL;
	return &m->regs[index];
}

const struct ltc297x_reg *ltc297x_reg_find(const struct ltc297x *dev,
					   const char *name)
{
	const struct model *m = model_of(dev);
	int i;

	if (!m || !name)
		return NULL;
	for (i = 0; i < m->count; i++)
		if (strcmp(m->regs[i].name, name) == 0)
			return &m->regs[i];
	return NULL;
}

static int check_read(const struct ltc297x *dev, const struct ltc297x_reg *reg,
		      int page, const void *out)
{
	int r = check_reg(dev, reg);

	if (r)
		return r;
	if (!out)
		return -EINVAL;
	if (!(reg->flags & LTC297X_REG_R))
		return -EACCES;
	if (reg->flags & LTC297X_REG_BLOCK)
		return -EMSGSIZE;
	return check_page(reg, page);
}

/* A read with its wait; MFR_COMMON is read as it is, without one. */
static int read_one(struct ltc297x *dev, const struct ltc297x_reg *reg,
		    int page, uint32_t *raw)
{
	int r;

	if (reg->code == C_MFR_COMMON)
		return raw_read(dev, reg, PMBUS_NO_PAGE, raw);
	r = begin(dev);
	if (r)
		return r;
	return unlock(dev, raw_read(dev, reg, pm_page(reg, page), raw));
}

int ltc297x_read_reg(struct ltc297x *dev, const struct ltc297x_reg *reg,
		     int page, uint32_t *raw)
{
	uint32_t v;
	int r;

	r = check_read(dev, reg, page, raw);
	if (!r)
		r = read_one(dev, reg, page, &v);
	if (!r)
		*raw = v;
	return r;
}

static int check_write(const struct ltc297x_reg *reg, int page, uint32_t raw)
{
	if (!(reg->flags & (LTC297X_REG_W | LTC297X_REG_SEND)))
		return -EACCES;
	if (!(page == LTC297X_PAGE_ALL && reg->pages &&
	      (reg->flags & LTC297X_REG_PAGE_ALL)) && check_page(reg, page))
		return -EINVAL;
	if (raw > raw_max(reg))
		return -ERANGE;
	return 0;
}

int ltc297x_write_reg(struct ltc297x *dev, const struct ltc297x_reg *reg,
		      int page, uint32_t raw)
{
	int r, eeprom = 0;

	r = check_reg(dev, reg);
	if (!r)
		r = check_write(reg, page, raw);
	if (r)
		return r;
	r = i2c_lock(dev->bus);
	if (r)
		return r;
	r = unlock(dev, do_write(dev, reg, pm_page(reg, page), raw, &eeprom));
	return finish(dev, r, eeprom);
}

int ltc297x_update_reg(struct ltc297x *dev, const struct ltc297x_reg *reg,
		       int page, uint32_t mask, uint32_t val)
{
	uint32_t old = 0;
	int r, eeprom = 0;

	r = check_reg(dev, reg);
	if (r)
		return r;
	if ((reg->flags & (LTC297X_REG_R | LTC297X_REG_W)) !=
	    (LTC297X_REG_R | LTC297X_REG_W))
		return -EACCES;
	r = check_page(reg, page);
	if (r)
		return r;
	if (mask > raw_max(reg))
		return -ERANGE;
	if (val & ~mask)
		return -EINVAL;

	r = begin(dev);
	if (r)
		return r;
	r = raw_read(dev, reg, pm_page(reg, page), &old);
	/* PAGE was just written and the bus is held: no second PAGE write. */
	if (!r)
		r = do_write(dev, reg, PMBUS_NO_PAGE, (old & ~mask) | val,
			     &eeprom);
	return finish(dev, unlock(dev, r), eeprom);
}

int ltc297x_read_block(struct ltc297x *dev, const struct ltc297x_reg *reg,
		       int page, uint8_t *buf, size_t max, size_t *len)
{
	size_t n;
	int r;

	r = check_reg(dev, reg);
	if (r)
		return r;
	if (!buf || !len || !(reg->flags & LTC297X_REG_BLOCK))
		return -EINVAL;
	r = check_page(reg, page);
	if (r)
		return r;
	if (max < reg->size)
		return -EMSGSIZE;

	r = begin(dev);
	if (r)
		return r;
	/* The exact size: reading past the end is a PMBus fault. */
	r = busy_or(dev->bus, dev->addr,
		    pmbus_read_block(dev->bus, dev->addr, PMBUS_PEC,
				     pm_page(reg, page), (uint8_t)reg->code,
				     buf, reg->size, &n));
	r = unlock(dev, r);
	if (!r)
		*len = n;
	return r;
}

/* --- values -------------------------------------------------------------- */

struct scale {
	unsigned code;
	float lsb;
};

/* FMT_SCALED registers: value = code * lsb (REGISTROS.md section 3). */
static const struct scale scales[] = {
	{ 0xbb, 2.5f },			/* MFR_READ_IOUT, mA */
	{ 0xc3, 1.0f },			/* MFR_IIN_CAL_GAIN_TC, ppm/C */
	{ 0xf6, 1.0f },			/* MFR_IOUT_CAL_GAIN_TC, ppm/C */
	{ 0xf8, 1.0f / 16384.0f },	/* MFR_TEMP_1_GAIN, 2^-14 */
	{ 0xfa, 0.025f / 8192.0f },	/* MFR_IOUT_SENSE_VOLTAGE, V (2975) */
};

/* LTC2972 MFR_IOUT_SENSE_VOLTAGE with imon_sel = 1 (p72-78). */
#define LSB_IMON (0.75f / 8192.0f)

static int scale_of(unsigned code, float *lsb)
{
	size_t i;

	for (i = 0; i < sizeof(scales) / sizeof(scales[0]); i++)
		if (scales[i].code == code) {
			*lsb = scales[i].lsb;
			return 0;
		}
	return -EOPNOTSUPP;
}

/*
 * After a reset, peaks hold 0x7C00 and minimums 0x7BFF (L11), and
 * MFR_VOUT_MIN 0xFFFF (L16): "no sample yet".
 */
static int no_sample(unsigned code, uint32_t raw)
{
	switch (code) {
	case 0xc4:	/* MFR_IIN_PEAK */
	case 0xc6:	/* MFR_PIN_PEAK */
	case 0xd7:	/* MFR_IOUT_PEAK */
	case 0xde:	/* MFR_VIN_PEAK */
	case 0xdf:	/* MFR_TEMPERATURE_1_PEAK */
		return raw == 0x7c00;
	case 0xc5:	/* MFR_IIN_MIN */
	case 0xc7:	/* MFR_PIN_MIN */
	case 0xd8:	/* MFR_IOUT_MIN */
	case 0xfc:	/* MFR_VIN_MIN */
	case 0xfd:	/* MFR_TEMPERATURE_1_MIN */
		return raw == 0x7bff;
	case 0xfb:	/* MFR_VOUT_MIN */
		return raw == 0xffff;
	}
	return 0;
}

/* Nearest integer, ties to even; |s| < 2^24, so every step is exact. */
static long round_even(float s)
{
	long i = (long)s;
	float frac = s - (float)i;

	if (frac > 0.5f || (frac == 0.5f && i % 2 != 0))
		i++;
	else if (frac < -0.5f || (frac == -0.5f && i % 2 != 0))
		i--;
	return i;
}

/* reg already checked; lsb is used by FMT_SCALED (0: from the table). */
static int decode_lsb(const struct ltc297x_reg *reg, uint32_t raw, float lsb,
		      float *val)
{
	float f = 0.0f;
	long y;
	int r = 0;

	if (raw > 0xffffu)
		return -ERANGE;
	if (no_sample(reg->code, raw))
		return -ENODATA;
	switch (reg->flags & LTC297X_REG_FMT_MASK) {
	case LTC297X_REG_FMT_L11:
		r = pmbus_l11_decode((uint16_t)raw, &f);
		break;
	case LTC297X_REG_FMT_L16:
		r = pmbus_l16_decode((uint16_t)raw, L16_EXPONENT, &f);
		break;
	case LTC297X_REG_FMT_SCALED:
		if (lsb == 0.0f)
			r = scale_of(reg->code, &lsb);
		if (r)
			break;
		y = (long)raw;
		if ((reg->flags & LTC297X_REG_SIGNED) && y > 0x7fff)
			y -= 0x10000;
		f = (float)y * lsb;
		break;
	default:
		return -EOPNOTSUPP;
	}
	if (!r)
		*val = f;
	return r;
}

static int decode(const struct ltc297x_reg *reg, uint32_t raw, float *val)
{
	if (reg->flags & LTC297X_REG_CONTEXT)
		return -EOPNOTSUPP;
	return decode_lsb(reg, raw, 0.0f, val);
}

static int encode(const struct ltc297x_reg *reg, float val, uint32_t *raw)
{
	uint16_t w = 0;
	float lsb, s;
	long y;
	int r;

	if (reg->flags & LTC297X_REG_CONTEXT)
		return -EOPNOTSUPP;
	switch (reg->flags & LTC297X_REG_FMT_MASK) {
	case LTC297X_REG_FMT_L11:
		r = pmbus_l11_encode(val, &w);
		break;
	case LTC297X_REG_FMT_L16:
		r = pmbus_l16_encode(val, L16_EXPONENT, &w);
		break;
	case LTC297X_REG_FMT_SCALED:
		r = scale_of(reg->code, &lsb);
		if (r)
			return r;
		if (val != val)
			return -EINVAL;
		s = val / lsb;
		if (!(s > -32769.0f && s < 65536.0f))
			return -ERANGE;
		y = round_even(s);
		if (reg->flags & LTC297X_REG_SIGNED ? y < -32768 || y > 32767 :
		    y < 0 || y > 65535)
			return -ERANGE;
		w = (uint16_t)((unsigned long)y & 0xffffu);
		break;
	default:
		return -EOPNOTSUPP;
	}
	if (!r)
		*raw = w;
	return r;
}

int ltc297x_decode(const struct ltc297x *dev, const struct ltc297x_reg *reg,
		   uint32_t raw, float *val)
{
	int r = check_reg(dev, reg);

	if (r)
		return r;
	if (!val)
		return -EINVAL;
	return decode(reg, raw, val);
}

int ltc297x_encode(const struct ltc297x *dev, const struct ltc297x_reg *reg,
		   float val, uint32_t *raw)
{
	int r = check_reg(dev, reg);

	if (r)
		return r;
	if (!raw)
		return -EINVAL;
	return encode(reg, val, raw);
}

/*
 * The only CONTEXT register: MFR_IOUT_SENSE_VOLTAGE of the LTC2972, whose
 * LSB is 0.025 or 0.75 times 2^-13 V by imon_sel (MFR_CONFIG_LTC2972 b8)
 * of the same channel. Both read in one hold of the bus, one PAGE write.
 */
static int read_context(struct ltc297x *dev, const struct ltc297x_reg *reg,
			int page, float *val)
{
	const struct ltc297x_reg *cfg = NULL;
	uint32_t raw = 0, c = 0;
	int i, r;

	for (i = 0; i < model_of(dev)->count; i++)
		if (model_of(dev)->regs[i].code == C_MFR_CONFIG)
			cfg = &model_of(dev)->regs[i];
	if (reg->code != C_IOUT_SENSE || !cfg)
		return -EOPNOTSUPP;
	r = begin(dev);
	if (r)
		return r;
	r = raw_read(dev, reg, page, &raw);
	if (!r)
		r = raw_read(dev, cfg, PMBUS_NO_PAGE, &c);
	r = unlock(dev, r);
	if (!r)
		r = decode_lsb(reg, raw, c & CONFIG_IMON_SEL ? LSB_IMON :
			       0.025f / 8192.0f, val);
	return r;
}

int ltc297x_read_value(struct ltc297x *dev, const struct ltc297x_reg *reg,
		       int page, float *val)
{
	uint32_t raw;
	float f;
	int r;

	r = check_read(dev, reg, page, val);
	if (r)
		return r;
	if ((reg->flags & LTC297X_REG_FMT_MASK) == LTC297X_REG_FMT_RAW)
		return -EOPNOTSUPP;
	if (reg->flags & LTC297X_REG_CONTEXT)
		return read_context(dev, reg, page, val);
	r = read_one(dev, reg, page, &raw);
	if (!r)
		r = decode(reg, raw, &f);
	if (!r)
		*val = f;
	return r;
}

int ltc297x_write_value(struct ltc297x *dev, const struct ltc297x_reg *reg,
			int page, float val)
{
	uint32_t raw;
	int r;

	r = check_reg(dev, reg);
	if (!r)
		r = check_write(reg, page, 0);
	/* No writable CONTEXT register yet: it would convert here. */
	if (!r)
		r = encode(reg, val, &raw);
	if (!r)
		r = ltc297x_write_reg(dev, reg, page, raw);
	return r;
}

/* --- functional layer ---------------------------------------------------- */

#define GROUP_MAX 10

static const struct ltc297x_reg *by_code(const struct model *m, unsigned code)
{
	int i;

	for (i = 0; i < m->count; i++)
		if (m->regs[i].code == code)
			return &m->regs[i];
	return NULL;
}

static int resolve(const struct model *m, const uint8_t *codes, size_t n,
		   const struct ltc297x_reg **regs)
{
	size_t i;

	for (i = 0; i < n; i++) {
		regs[i] = by_code(m, codes[i]);
		if (!regs[i])
			return -EOPNOTSUPP;
	}
	return 0;
}

/*
 * Reads n registers; the bus is held and the chip was found ready. page
 * >= 0: the first read writes PAGE and the others reuse it.
 */
static int read_raws(const struct ltc297x *dev,
		     const struct ltc297x_reg *const *regs, size_t n, int page,
		     uint32_t *raw)
{
	size_t i;
	int r = 0;

	for (i = 0; !r && i < n; i++)
		r = raw_read(dev, regs[i], i == 0 && page >= 0 ? page :
			     PMBUS_NO_PAGE, &raw[i]);
	return r;
}

/* Reads and decodes a group: one PAGE write with page >= 0. */
static int read_group(struct ltc297x *dev, const uint8_t *codes, size_t n,
		      int page, float *out)
{
	const struct ltc297x_reg *regs[GROUP_MAX];
	uint32_t raw[GROUP_MAX];
	float v[GROUP_MAX];
	size_t i;
	int r;

	r = resolve(model_of(dev), codes, n, regs);
	if (!r)
		r = begin(dev);
	if (r)
		return r;
	r = unlock(dev, read_raws(dev, regs, n, page, raw));
	for (i = 0; !r && i < n; i++)
		r = decode(regs[i], raw[i], &v[i]);
	if (r)
		return r;
	for (i = 0; i < n; i++)
		out[i] = v[i];
	return 0;
}

/*
 * Writes n registers in the order given, the bus held by the caller. The
 * first write carries PAGE when page >= 0 and PAGE was not set yet.
 */
static int write_raws(const struct ltc297x *dev,
		      const struct ltc297x_reg *const *regs, size_t n,
		      int page, const uint32_t *raw)
{
	size_t i;
	int r = 0, eeprom = 0;

	for (i = 0; !r && i < n; i++)
		r = do_write(dev, regs[i], i == 0 && page >= 0 ? page :
			     PMBUS_NO_PAGE, raw[i], &eeprom);
	return r;
}

/* Encodes a group: the raw codes and the values they stand for. */
static int encode_group(struct ltc297x *dev, const uint8_t *codes, size_t n,
			const float *vals, const struct ltc297x_reg **regs,
			uint32_t *raw, float *exact)
{
	size_t i;
	int r;

	r = resolve(model_of(dev), codes, n, regs);
	for (i = 0; !r && i < n; i++) {
		r = encode(regs[i], vals[i], &raw[i]);
		if (!r)
			r = decode(regs[i], raw[i], &exact[i]);
	}
	return r;
}

/*
 * The write order: VOUT_MAX before VOUT_COMMAND, so that a command above
 * the old maximum does not set Status_vout_max_warn (and latch ALERTB).
 */
static const uint8_t vout_codes[] = {
	C_VOUT_MAX, C_VOUT_COMMAND, C_VOUT_OV_FAULT, C_VOUT_OV_WARN,
	C_VOUT_UV_WARN, C_VOUT_UV_FAULT, C_VOUT_MARGIN_HIGH, C_VOUT_MARGIN_LOW,
	C_POWER_GOOD_ON, C_POWER_GOOD_OFF,
};

#define N_VOUT (sizeof(vout_codes) / sizeof(vout_codes[0]))

/* Index of VOUT_COMMAND, and the side of it each field is on. */
#define V_COMMAND 1
static const int vout_side[N_VOUT] = { 1, 0, 1, 1, -1, -1, 1, -1, -1, -1 };

static int check_channel(const struct ltc297x *dev, unsigned channel,
			 const void *p)
{
	const struct model *m = model_of(dev);

	if (!m || !p || channel >= m->channels)
		return -EINVAL;
	return 0;
}

/* Encodes a group and writes it in its order, PAGE once, the bus held. */
static int set_group(struct ltc297x *dev, const uint8_t *codes, size_t n,
		     int page, const float *vals, float *exact)
{
	const struct ltc297x_reg *regs[GROUP_MAX];
	uint32_t raw[GROUP_MAX];
	int r;

	r = encode_group(dev, codes, n, vals, regs, raw, exact);
	if (r)
		return r;
	r = i2c_lock(dev->bus);
	if (r)
		return r;
	return unlock(dev, write_raws(dev, regs, n, page, raw));
}

/*
 * The set_ functions check the arguments only, never the chip: these are
 * checked on the encoded values before set_group writes.
 */
static int encoded_ok(struct ltc297x *dev, const uint8_t *codes, size_t n,
		      const float *vals, float *exact)
{
	const struct ltc297x_reg *regs[GROUP_MAX];
	uint32_t raw[GROUP_MAX];

	return encode_group(dev, codes, n, vals, regs, raw, exact);
}

static void vout_to_array(const struct ltc297x_vout *v, float *a)
{
	a[0] = v->max_v;
	a[1] = v->command_v;
	a[2] = v->ov_fault_v;
	a[3] = v->ov_warn_v;
	a[4] = v->uv_warn_v;
	a[5] = v->uv_fault_v;
	a[6] = v->margin_high_v;
	a[7] = v->margin_low_v;
	a[8] = v->power_good_on_v;
	a[9] = v->power_good_off_v;
}

int ltc297x_get_vout(struct ltc297x *dev, unsigned channel,
		     struct ltc297x_vout *out)
{
	float a[N_VOUT];
	int r;

	r = check_channel(dev, channel, out);
	if (!r)
		r = read_group(dev, vout_codes, N_VOUT, (int)channel, a);
	if (r)
		return r;
	out->max_v = a[0];
	out->command_v = a[1];
	out->ov_fault_v = a[2];
	out->ov_warn_v = a[3];
	out->uv_warn_v = a[4];
	out->uv_fault_v = a[5];
	out->margin_high_v = a[6];
	out->margin_low_v = a[7];
	out->power_good_on_v = a[8];
	out->power_good_off_v = a[9];
	return 0;
}

int ltc297x_set_vout(struct ltc297x *dev, unsigned channel,
		     const struct ltc297x_vout *in)
{
	float a[N_VOUT], e[N_VOUT];
	size_t i;
	int r;

	r = check_channel(dev, channel, in);
	if (r)
		return r;
	vout_to_array(in, a);
	r = encoded_ok(dev, vout_codes, N_VOUT, a, e);
	if (r)
		return r;
	/* Catches swapped fields: each limit on its side of the command. */
	for (i = 0; i < N_VOUT; i++)
		if (vout_side[i] && (vout_side[i] > 0 ? !(e[i] > e[V_COMMAND]) :
				     !(e[i] < e[V_COMMAND])))
			return -EINVAL;
	return set_group(dev, vout_codes, N_VOUT, (int)channel, a, e);
}

static const uint8_t ton_codes[] = { C_TON_RISE, C_TON_MAX_FAULT };

int ltc297x_get_ton(struct ltc297x *dev, unsigned channel,
		    struct ltc297x_ton *out)
{
	float a[2];
	int r;

	r = check_channel(dev, channel, out);
	if (!r)
		r = read_group(dev, ton_codes, 2, (int)channel, a);
	if (r)
		return r;
	out->rise_ms = a[0];
	out->max_fault_ms = a[1];
	return 0;
}

int ltc297x_set_ton(struct ltc297x *dev, unsigned channel,
		    const struct ltc297x_ton *in)
{
	float a[2], e[2];
	int r;

	r = check_channel(dev, channel, in);
	if (r)
		return r;
	a[0] = in->rise_ms;
	a[1] = in->max_fault_ms;
	r = encoded_ok(dev, ton_codes, 2, a, e);
	if (r)
		return r;
	if (!(e[0] >= 0.0f && e[1] >= 0.0f))
		return -EINVAL;
	return set_group(dev, ton_codes, 2, (int)channel, a, e);
}

/* The order of struct ltc297x_temp_limits. */
static const uint8_t temp_codes[] = {
	C_OT_FAULT, C_OT_WARN, C_UT_WARN, C_UT_FAULT,
};

int ltc297x_get_temp_limits(struct ltc297x *dev, unsigned channel,
			    struct ltc297x_temp_limits *out)
{
	float a[4];
	int r;

	r = check_channel(dev, channel, out);
	if (!r)
		r = read_group(dev, temp_codes, 4, (int)channel, a);
	if (r)
		return r;
	out->ot_fault_c = a[0];
	out->ot_warn_c = a[1];
	out->ut_warn_c = a[2];
	out->ut_fault_c = a[3];
	return 0;
}

int ltc297x_set_temp_limits(struct ltc297x *dev, unsigned channel,
			    const struct ltc297x_temp_limits *in)
{
	float a[4], e[4];
	int r;

	r = check_channel(dev, channel, in);
	if (r)
		return r;
	a[0] = in->ot_fault_c;
	a[1] = in->ot_warn_c;
	a[2] = in->ut_warn_c;
	a[3] = in->ut_fault_c;
	r = encoded_ok(dev, temp_codes, 4, a, e);
	if (r)
		return r;
	/* Both UT limits below both OT limits. */
	if (!(e[2] < e[0] && e[2] < e[1] && e[3] < e[0] && e[3] < e[1]))
		return -EINVAL;
	return set_group(dev, temp_codes, 4, (int)channel, a, e);
}

/* The order of struct ltc297x_vin. */
static const uint8_t vin_codes[] = { C_VIN_ON, C_VIN_OFF };

int ltc297x_get_vin(struct ltc297x *dev, struct ltc297x_vin *out)
{
	float a[2];
	int r;

	r = check_channel(dev, 0, out);
	if (!r)
		r = read_group(dev, vin_codes, 2, -1, a);
	if (r)
		return r;
	out->on_v = a[0];
	out->off_v = a[1];
	return 0;
}

int ltc297x_set_vin(struct ltc297x *dev, const struct ltc297x_vin *in)
{
	float a[2], e[2];
	int r;

	r = check_channel(dev, 0, in);
	if (r)
		return r;
	a[0] = in->on_v;
	a[1] = in->off_v;
	r = encoded_ok(dev, vin_codes, 2, a, e);
	if (r)
		return r;
	if (!(e[1] < e[0]))
		return -EINVAL;
	return set_group(dev, vin_codes, 2, -1, a, e);
}

static const uint8_t telemetry_codes[] = {
	C_READ_VOUT, C_READ_IOUT, C_READ_TEMP1, C_READ_POUT,
};

int ltc297x_read_telemetry(struct ltc297x *dev, unsigned channel,
			   struct ltc297x_telemetry *out)
{
	float a[4];
	int r;

	r = check_channel(dev, channel, out);
	if (!r)
		r = read_group(dev, telemetry_codes, 4, (int)channel, a);
	if (r)
		return r;
	out->vout_v = a[0];
	out->iout_a = a[1];
	out->temperature_c = a[2];
	out->pout_w = a[3];
	return 0;
}

/* READ_IIN first: in the LTC2972 it carries the PAGE = 0 write. */
static const uint8_t input_codes[] = { C_READ_IIN, C_READ_PIN, C_READ_VIN };

int ltc297x_read_input(struct ltc297x *dev, struct ltc297x_input *out)
{
	const struct ltc297x_reg *iin;
	float a[3];
	int r;

	r = check_channel(dev, 0, out);
	if (r)
		return r;
	iin = by_code(model_of(dev), C_READ_IIN);
	r = read_group(dev, input_codes, 3, iin && iin->pages ? 0 : -1, a);
	if (r)
		return r;
	out->iin_a = a[0];
	out->pin_w = a[1];
	out->vin_v = a[2];
	return 0;
}
