#include "tps6287.h"
#include "i2c.h"
#include "private.h"

#include <errno.h>
#include <string.h>

#ifndef BUILD_COMMIT
#define BUILD_COMMIT "unknown"
#endif

#define STR_(x) #x
#define STR(x) STR_(x)

/* REGISTROS.md section 5. */
#define R_VSET 0x00
#define R_CONTROL1 0x01
#define R_CONTROL2 0x02
#define R_CONTROL3 0x03
#define R_STATUS 0x04
#define R_UNLISTED_1 0xfe	/* not listed: reads 0x00 (p36, p37) */
#define R_UNLISTED_2 0xff

/* Bits the datasheet gives as 0 on read (REGISTROS.md section 1). */
#define CONTROL1_ZERO 0x80u	/* RESET: always reads 0 */
#define CONTROL2_ZERO 0xe0u	/* reserved */
#define CONTROL3_ZERO 0xf8u	/* reserved */

#define ADDR_FIRST 0x44
#define ADDR_LAST 0x47
#define ADDR_MAX 0x7f

#define F_R TPS6287_REG_R
#define F_RW (TPS6287_REG_R | TPS6287_REG_W)
#define F_SCALED TPS6287_REG_FMT_SCALED
#define F_LIVE TPS6287_REG_LIVE
#define F_EFFECT TPS6287_REG_EFFECT
#define F_DANGER TPS6287_REG_DANGER
#define F_REFF TPS6287_REG_READ_EFFECT
#define F_CONTEXT TPS6287_REG_CONTEXT

static const struct tps6287_reg regs[] = {
	{ "VSET", "V", R_VSET, 1, 0, F_RW | F_SCALED | F_CONTEXT | F_EFFECT | F_DANGER },
	{ "CONTROL1", "", R_CONTROL1, 1, 0, F_RW | F_EFFECT | F_DANGER },
	{ "CONTROL2", "", R_CONTROL2, 1, 0, F_RW | F_EFFECT | F_DANGER },
	{ "CONTROL3", "", R_CONTROL3, 1, 0, F_RW | F_EFFECT },
	{ "STATUS", "", R_STATUS, 1, 0, F_R | F_LIVE | F_REFF },
};

#define N_REGS ((int)(sizeof(regs) / sizeof(regs[0])))
#define REG_VSET (&regs[0])

const char *tps6287_version(void)
{
	return STR(TPS6287_VERSION_MAJOR) "." STR(TPS6287_VERSION_MINOR) "."
	       STR(TPS6287_VERSION_PATCH) "+" BUILD_COMMIT;
}

/* --- checks -------------------------------------------------------------- */

static int ready(const struct tps6287 *dev)
{
	return dev && dev->magic == TPS6287_MAGIC && dev->bus;
}

/* 0 if reg is one of the table, and page is 0. */
static int check_reg(const struct tps6287 *dev, const struct tps6287_reg *reg,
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

/* Releases the bus; the first error wins. */
static int unlock(const struct tps6287 *dev, int r)
{
	int u = i2c_unlock(dev->bus);

	return r ? r : u;
}

static int read_byte(const struct tps6287 *dev, unsigned code, uint32_t *raw)
{
	uint8_t b;
	int r = i2c_read_byte(dev->bus, dev->addr, (uint8_t)code, &b);

	if (!r)
		*raw = b;
	return r;
}

/* --- init ---------------------------------------------------------------- */

/* Reads code; -ENODEV if a bit of zero is set. */
static int read_zero(struct i2c *bus, unsigned addr, unsigned code,
		     unsigned zero)
{
	uint8_t v;
	int r = i2c_read_byte(bus, addr, (uint8_t)code, &v);

	if (r)
		return r;
	return v & zero ? -ENODEV : 0;
}

int tps6287_init(struct tps6287 *dev, struct i2c *bus, unsigned addr)
{
	int r, u;

	if (!dev || !bus || addr > ADDR_MAX)
		return -EINVAL;
	if (addr < ADDR_FIRST || addr > ADDR_LAST)
		return -ENODEV;

	r = i2c_lock(bus);
	if (r)
		return r;
	/* 0xFE first: where other chips at 0x4X keep a vendor ID. */
	r = read_zero(bus, addr, R_UNLISTED_1, 0xffu);
	if (!r)
		r = read_zero(bus, addr, R_UNLISTED_2, 0xffu);
	if (!r)
		r = read_zero(bus, addr, R_CONTROL1, CONTROL1_ZERO);
	if (!r)
		r = read_zero(bus, addr, R_CONTROL2, CONTROL2_ZERO);
	if (!r)
		r = read_zero(bus, addr, R_CONTROL3, CONTROL3_ZERO);
	u = i2c_unlock(bus);
	if (!r)
		r = u;
	if (r)
		return r;

	dev->bus = bus;
	dev->addr = addr;
	dev->magic = TPS6287_MAGIC;
	return 0;
}

/* --- register map -------------------------------------------------------- */

int tps6287_reg_count(const struct tps6287 *dev)
{
	return ready(dev) ? N_REGS : -EINVAL;
}

const struct tps6287_reg *tps6287_reg_at(const struct tps6287 *dev, int index)
{
	if (!ready(dev) || index < 0 || index >= N_REGS)
		return NULL;
	return &regs[index];
}

const struct tps6287_reg *tps6287_reg_find(const struct tps6287 *dev,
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

int tps6287_read_reg(struct tps6287 *dev, const struct tps6287_reg *reg,
		     int page, uint32_t *raw)
{
	int r = check_reg(dev, reg, page);

	if (r)
		return r;
	if (!raw)
		return -EINVAL;
	return read_byte(dev, reg->code, raw);
}

static int check_write(const struct tps6287_reg *reg, uint32_t raw)
{
	if (!(reg->flags & TPS6287_REG_W))
		return -EACCES;
	return raw > 0xffu ? -ERANGE : 0;
}

int tps6287_write_reg(struct tps6287 *dev, const struct tps6287_reg *reg,
		      int page, uint32_t raw)
{
	int r = check_reg(dev, reg, page);

	if (!r)
		r = check_write(reg, raw);
	if (r)
		return r;
	return i2c_write_byte(dev->bus, dev->addr, (uint8_t)reg->code,
			      (uint8_t)raw);
}

int tps6287_update_reg(struct tps6287 *dev, const struct tps6287_reg *reg,
		       int page, uint32_t mask, uint32_t val)
{
	uint32_t old = 0;
	int r = check_reg(dev, reg, page);

	if (!r)
		r = check_write(reg, mask);
	if (r)
		return r;
	if (val & ~mask)
		return -EINVAL;
	r = i2c_lock(dev->bus);
	if (r)
		return r;
	r = read_byte(dev, reg->code, &old);
	if (!r)
		r = i2c_write_byte(dev->bus, dev->addr, (uint8_t)reg->code,
				   (uint8_t)((old & ~mask) | val));
	return unlock(dev, r);
}

/* --- values -------------------------------------------------------------- */

int tps6287_decode(const struct tps6287 *dev, const struct tps6287_reg *reg,
		   uint32_t raw, float *val)
{
	int r = check_reg(dev, reg, 0);

	(void)raw;
	if (r)
		return r;
	if (!val)
		return -EINVAL;
	/* VSET needs CONTROL2, the others are bit fields. */
	return -EOPNOTSUPP;
}

int tps6287_encode(const struct tps6287 *dev, const struct tps6287_reg *reg,
		   float val, uint32_t *raw)
{
	int r = check_reg(dev, reg, 0);

	(void)val;
	if (r)
		return r;
	if (!raw)
		return -EINVAL;
	return -EOPNOTSUPP;
}

/* CONTROL2, then VSET, in one hold of the bus. */
static int get_vout(struct tps6287 *dev, float *v)
{
	uint32_t c2 = 0, vset = 0;
	int r;

	r = i2c_lock(dev->bus);
	if (r)
		return r;
	r = read_byte(dev, R_CONTROL2, &c2);
	if (!r)
		r = read_byte(dev, R_VSET, &vset);
	r = unlock(dev, r);
	if (!r)
		*v = tps6287_vset_to_v((unsigned)c2, vset);
	return r;
}

/* CONTROL2, then the VSET write, in one hold of the bus. */
static int set_vout(struct tps6287 *dev, float v)
{
	uint32_t c2 = 0, vset = 0;
	int r;

	if (v != v)
		return -EINVAL;
	r = i2c_lock(dev->bus);
	if (r)
		return r;
	r = read_byte(dev, R_CONTROL2, &c2);
	if (!r)
		r = tps6287_v_to_vset((unsigned)c2, v, &vset);
	if (!r)
		r = i2c_write_byte(dev->bus, dev->addr, R_VSET, (uint8_t)vset);
	return unlock(dev, r);
}

int tps6287_read_value(struct tps6287 *dev, const struct tps6287_reg *reg,
		       int page, float *val)
{
	int r = check_reg(dev, reg, page);

	if (r)
		return r;
	if (!val)
		return -EINVAL;
	if (reg != REG_VSET)
		return -EOPNOTSUPP;
	return get_vout(dev, val);
}

int tps6287_write_value(struct tps6287 *dev, const struct tps6287_reg *reg,
			int page, float val)
{
	int r = check_reg(dev, reg, page);

	if (!r)
		r = check_write(reg, 0);
	if (r)
		return r;
	if (reg != REG_VSET)
		return -EOPNOTSUPP;
	return set_vout(dev, val);
}

/* --- functional layer ---------------------------------------------------- */

int tps6287_get_vout(struct tps6287 *dev, float *v)
{
	if (!ready(dev) || !v)
		return -EINVAL;
	return get_vout(dev, v);
}

int tps6287_set_vout(struct tps6287 *dev, float v)
{
	if (!ready(dev))
		return -EINVAL;
	return set_vout(dev, v);
}

int tps6287_read_status(struct tps6287 *dev, unsigned *status)
{
	uint32_t s = 0;
	int r;

	if (!ready(dev) || !status)
		return -EINVAL;
	r = read_byte(dev, R_STATUS, &s);
	if (!r)
		*status = (unsigned)s;
	return r;
}
