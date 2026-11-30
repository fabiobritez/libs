#include "sx1509b.h"
#include "i2c.h"
#include "private.h"

#include <errno.h>
#include <string.h>

#ifndef BUILD_COMMIT
#define BUILD_COMMIT "unknown"
#endif

#define STR_(x) #x
#define STR(x) STR_(x)

/* Registers the driver uses by itself (REGISTROS.md section 3); bank A at +1. */
#define R_DIR_B 0x0e
#define R_DATA_B 0x10
#define R_RESET 0x7d	/* always reads 0 (p31) */

#define ADDR_MAX 0x7f

/* --- table --------------------------------------------------------------- */

#define F_RW (SX1509B_REG_R | SX1509B_REG_W)
/* Writing it can move a pin: an I/O line, NINT or OSCIO. */
#define F_PIN (F_RW | SX1509B_REG_EFFECT)
/* Written to the latch, read from the pins; reading clears interrupts. */
#define F_DATA (F_PIN | SX1509B_REG_LIVE | SX1509B_REG_READ_EFFECT)
/* Changing the sensitivity clears the events of the line. */
#define F_SENSE (F_PIN | SX1509B_REG_CLEARS)
/* Writing a 1 clears the bit (and releases NINT). */
#define F_W1C (F_PIN | SX1509B_REG_LIVE | SX1509B_REG_CLEARS)
#define F_KEY1 (SX1509B_REG_R | SX1509B_REG_LIVE)
#define F_KEY2 (F_KEY1 | SX1509B_REG_READ_EFFECT)
#define F_RESET (F_PIN | SX1509B_REG_CLEARS | SX1509B_REG_DANGER)
/* "not to be written" (p27) */
#define F_TEST (F_RW | SX1509B_REG_DANGER)

#define REG(name, code, flags) { name, "", code, 1, 0, flags }

/*
 * REGISTROS.md sections 3 and 8. Input-only settings (input buffer,
 * debounce) move no pin: no EFFECT. RegHighInput has it, for caution: it
 * changes what an input tolerates; RegKeyConfig1 too: with the keypad
 * scanning, it changes how long each row is driven.
 */
static const struct sx1509b_reg regs[] = {
	REG("REG_INPUT_DISABLE_B", 0x00, F_RW),
	REG("REG_INPUT_DISABLE_A", 0x01, F_RW),
	REG("REG_LONG_SLEW_B", 0x02, F_PIN),
	REG("REG_LONG_SLEW_A", 0x03, F_PIN),
	REG("REG_LOW_DRIVE_B", 0x04, F_PIN),
	REG("REG_LOW_DRIVE_A", 0x05, F_PIN),
	REG("REG_PULL_UP_B", 0x06, F_PIN),
	REG("REG_PULL_UP_A", 0x07, F_PIN),
	REG("REG_PULL_DOWN_B", 0x08, F_PIN),
	REG("REG_PULL_DOWN_A", 0x09, F_PIN),
	REG("REG_OPEN_DRAIN_B", 0x0a, F_PIN),
	REG("REG_OPEN_DRAIN_A", 0x0b, F_PIN),
	REG("REG_POLARITY_B", 0x0c, F_PIN),
	REG("REG_POLARITY_A", 0x0d, F_PIN),
	REG("REG_DIR_B", 0x0e, F_PIN),
	REG("REG_DIR_A", 0x0f, F_PIN),
	REG("REG_DATA_B", 0x10, F_DATA),
	REG("REG_DATA_A", 0x11, F_DATA),
	REG("REG_INTERRUPT_MASK_B", 0x12, F_PIN),
	REG("REG_INTERRUPT_MASK_A", 0x13, F_PIN),
	REG("REG_SENSE_HIGH_B", 0x14, F_SENSE),
	REG("REG_SENSE_LOW_B", 0x15, F_SENSE),
	REG("REG_SENSE_HIGH_A", 0x16, F_SENSE),
	REG("REG_SENSE_LOW_A", 0x17, F_SENSE),
	REG("REG_INTERRUPT_SOURCE_B", 0x18, F_W1C),
	REG("REG_INTERRUPT_SOURCE_A", 0x19, F_W1C),
	REG("REG_EVENT_STATUS_B", 0x1a, F_W1C),
	REG("REG_EVENT_STATUS_A", 0x1b, F_W1C),
	REG("REG_LEVEL_SHIFTER_1", 0x1c, F_PIN),
	REG("REG_LEVEL_SHIFTER_2", 0x1d, F_PIN),
	REG("REG_CLOCK", 0x1e, F_PIN),
	REG("REG_MISC", 0x1f, F_PIN),
	REG("REG_LED_DRIVER_ENABLE_B", 0x20, F_PIN),
	REG("REG_LED_DRIVER_ENABLE_A", 0x21, F_PIN),
	REG("REG_DEBOUNCE_CONFIG", 0x22, F_RW),
	REG("REG_DEBOUNCE_ENABLE_B", 0x23, F_RW),
	REG("REG_DEBOUNCE_ENABLE_A", 0x24, F_RW),
	REG("REG_KEY_CONFIG_1", 0x25, F_PIN),
	REG("REG_KEY_CONFIG_2", 0x26, F_PIN),
	REG("REG_KEY_DATA_1", 0x27, F_KEY1),
	REG("REG_KEY_DATA_2", 0x28, F_KEY2),
	/* LED driver: a waveform on a line with the driver on. */
	REG("REG_T_ON_0", 0x29, F_PIN),
	REG("REG_I_ON_0", 0x2a, F_PIN),
	REG("REG_OFF_0", 0x2b, F_PIN),
	REG("REG_T_ON_1", 0x2c, F_PIN),
	REG("REG_I_ON_1", 0x2d, F_PIN),
	REG("REG_OFF_1", 0x2e, F_PIN),
	REG("REG_T_ON_2", 0x2f, F_PIN),
	REG("REG_I_ON_2", 0x30, F_PIN),
	REG("REG_OFF_2", 0x31, F_PIN),
	REG("REG_T_ON_3", 0x32, F_PIN),
	REG("REG_I_ON_3", 0x33, F_PIN),
	REG("REG_OFF_3", 0x34, F_PIN),
	REG("REG_T_ON_4", 0x35, F_PIN),
	REG("REG_I_ON_4", 0x36, F_PIN),
	REG("REG_OFF_4", 0x37, F_PIN),
	REG("REG_T_RISE_4", 0x38, F_PIN),
	REG("REG_T_FALL_4", 0x39, F_PIN),
	REG("REG_T_ON_5", 0x3a, F_PIN),
	REG("REG_I_ON_5", 0x3b, F_PIN),
	REG("REG_OFF_5", 0x3c, F_PIN),
	REG("REG_T_RISE_5", 0x3d, F_PIN),
	REG("REG_T_FALL_5", 0x3e, F_PIN),
	REG("REG_T_ON_6", 0x3f, F_PIN),
	REG("REG_I_ON_6", 0x40, F_PIN),
	REG("REG_OFF_6", 0x41, F_PIN),
	REG("REG_T_RISE_6", 0x42, F_PIN),
	REG("REG_T_FALL_6", 0x43, F_PIN),
	REG("REG_T_ON_7", 0x44, F_PIN),
	REG("REG_I_ON_7", 0x45, F_PIN),
	REG("REG_OFF_7", 0x46, F_PIN),
	REG("REG_T_RISE_7", 0x47, F_PIN),
	REG("REG_T_FALL_7", 0x48, F_PIN),
	REG("REG_T_ON_8", 0x49, F_PIN),
	REG("REG_I_ON_8", 0x4a, F_PIN),
	REG("REG_OFF_8", 0x4b, F_PIN),
	REG("REG_T_ON_9", 0x4c, F_PIN),
	REG("REG_I_ON_9", 0x4d, F_PIN),
	REG("REG_OFF_9", 0x4e, F_PIN),
	REG("REG_T_ON_10", 0x4f, F_PIN),
	REG("REG_I_ON_10", 0x50, F_PIN),
	REG("REG_OFF_10", 0x51, F_PIN),
	REG("REG_T_ON_11", 0x52, F_PIN),
	REG("REG_I_ON_11", 0x53, F_PIN),
	REG("REG_OFF_11", 0x54, F_PIN),
	REG("REG_T_ON_12", 0x55, F_PIN),
	REG("REG_I_ON_12", 0x56, F_PIN),
	REG("REG_OFF_12", 0x57, F_PIN),
	REG("REG_T_RISE_12", 0x58, F_PIN),
	REG("REG_T_FALL_12", 0x59, F_PIN),
	REG("REG_T_ON_13", 0x5a, F_PIN),
	REG("REG_I_ON_13", 0x5b, F_PIN),
	REG("REG_OFF_13", 0x5c, F_PIN),
	REG("REG_T_RISE_13", 0x5d, F_PIN),
	REG("REG_T_FALL_13", 0x5e, F_PIN),
	REG("REG_T_ON_14", 0x5f, F_PIN),
	REG("REG_I_ON_14", 0x60, F_PIN),
	REG("REG_OFF_14", 0x61, F_PIN),
	REG("REG_T_RISE_14", 0x62, F_PIN),
	REG("REG_T_FALL_14", 0x63, F_PIN),
	REG("REG_T_ON_15", 0x64, F_PIN),
	REG("REG_I_ON_15", 0x65, F_PIN),
	REG("REG_OFF_15", 0x66, F_PIN),
	REG("REG_T_RISE_15", 0x67, F_PIN),
	REG("REG_T_FALL_15", 0x68, F_PIN),
	REG("REG_HIGH_INPUT_B", 0x69, F_PIN),
	REG("REG_HIGH_INPUT_A", 0x6a, F_PIN),
	REG("REG_RESET", 0x7d, F_RESET),
	REG("REG_TEST_1", 0x7e, F_TEST),
	REG("REG_TEST_2", 0x7f, F_TEST),
};

#define N_REGS ((int)(sizeof(regs) / sizeof(regs[0])))

const char *sx1509b_version(void)
{
	return STR(SX1509B_VERSION_MAJOR) "." STR(SX1509B_VERSION_MINOR) "."
	       STR(SX1509B_VERSION_PATCH) "+" BUILD_COMMIT;
}

/* --- checks -------------------------------------------------------------- */

static int ready(const struct sx1509b *dev)
{
	return dev && dev->magic == SX1509B_MAGIC && dev->bus;
}

/* 0 if reg is one of the table, dev is initialized and page is 0. */
static int check_reg(const struct sx1509b *dev, const struct sx1509b_reg *reg,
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

static int check_write(const struct sx1509b_reg *reg, uint32_t raw)
{
	if (!(reg->flags & SX1509B_REG_W))
		return -EACCES;
	return raw > 0xffu ? -ERANGE : 0;
}

/* Releases the bus; the first error wins. */
static int unlock(const struct sx1509b *dev, int r)
{
	int u = i2c_unlock(dev->bus);

	return r ? r : u;
}

/* --- bus: one data byte per transaction ---------------------------------- */

static int read_byte(const struct sx1509b *dev, unsigned code, uint8_t *v)
{
	return i2c_read_byte(dev->bus, dev->addr, (uint8_t)code, v);
}

static int write_byte(const struct sx1509b *dev, unsigned code, uint8_t v)
{
	return i2c_write_byte(dev->bus, dev->addr, (uint8_t)code, v);
}

/* Bank B, then bank A (code_b + 1), in one hold of the bus. */
static int read_pair(const struct sx1509b *dev, unsigned code_b,
		     unsigned *lines)
{
	uint8_t b = 0, a = 0;
	int r;

	r = i2c_lock(dev->bus);
	if (r)
		return r;
	r = read_byte(dev, code_b, &b);
	if (!r)
		r = read_byte(dev, code_b + 1, &a);
	r = unlock(dev, r);
	if (!r)
		*lines = sx1509b_join(b, a);
	return r;
}

static int write_pair(const struct sx1509b *dev, unsigned code_b,
		      unsigned lines)
{
	int r;

	r = i2c_lock(dev->bus);
	if (r)
		return r;
	r = write_byte(dev, code_b, sx1509b_bank_b(lines));
	if (!r)
		r = write_byte(dev, code_b + 1, sx1509b_bank_a(lines));
	return unlock(dev, r);
}

/* --- init ---------------------------------------------------------------- */

static int known_addr(unsigned addr)
{
	return addr == 0x3e || addr == 0x3f || addr == 0x70 || addr == 0x71;
}

int sx1509b_init(struct sx1509b *dev, struct i2c *bus, unsigned addr)
{
	uint8_t v;
	int r;

	if (!dev || !bus || addr > ADDR_MAX)
		return -EINVAL;
	if (!known_addr(addr))
		return -ENODEV;
	r = i2c_read_byte(bus, addr, R_RESET, &v);
	if (r)
		return r;
	if (v != 0)
		return -ENODEV;

	dev->bus = bus;
	dev->addr = addr;
	dev->magic = SX1509B_MAGIC;
	return 0;
}

/* --- register map -------------------------------------------------------- */

int sx1509b_reg_count(const struct sx1509b *dev)
{
	return ready(dev) ? N_REGS : -EINVAL;
}

const struct sx1509b_reg *sx1509b_reg_at(const struct sx1509b *dev, int index)
{
	if (!ready(dev) || index < 0 || index >= N_REGS)
		return NULL;
	return &regs[index];
}

const struct sx1509b_reg *sx1509b_reg_find(const struct sx1509b *dev,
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

int sx1509b_read_reg(struct sx1509b *dev, const struct sx1509b_reg *reg,
		     int page, uint32_t *raw)
{
	uint8_t v;
	int r = check_reg(dev, reg, page);

	if (r)
		return r;
	if (!raw)
		return -EINVAL;
	r = read_byte(dev, reg->code, &v);
	if (!r)
		*raw = v;
	return r;
}

int sx1509b_write_reg(struct sx1509b *dev, const struct sx1509b_reg *reg,
		      int page, uint32_t raw)
{
	int r = check_reg(dev, reg, page);

	if (!r)
		r = check_write(reg, raw);
	if (r)
		return r;
	return write_byte(dev, reg->code, (uint8_t)raw);
}

int sx1509b_update_reg(struct sx1509b *dev, const struct sx1509b_reg *reg,
		       int page, uint32_t mask, uint32_t val)
{
	uint8_t old = 0;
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
		r = write_byte(dev, reg->code,
			       (uint8_t)((old & ~mask) | val));
	return unlock(dev, r);
}

/* --- functional layer ---------------------------------------------------- */

int sx1509b_read_lines(struct sx1509b *dev, unsigned *levels)
{
	if (!ready(dev) || !levels)
		return -EINVAL;
	return read_pair(dev, R_DATA_B, levels);
}

int sx1509b_set_lines(struct sx1509b *dev, unsigned levels)
{
	if (!ready(dev))
		return -EINVAL;
	if (levels > 0xffffu)
		return -ERANGE;
	return write_pair(dev, R_DATA_B, levels);
}

int sx1509b_get_direction(struct sx1509b *dev, unsigned *outputs)
{
	unsigned dir = 0;
	int r;

	if (!ready(dev) || !outputs)
		return -EINVAL;
	r = read_pair(dev, R_DIR_B, &dir);
	if (!r)
		*outputs = sx1509b_dir_to_outputs(dir);
	return r;
}

int sx1509b_set_direction(struct sx1509b *dev, unsigned outputs)
{
	if (!ready(dev))
		return -EINVAL;
	if (outputs > 0xffffu)
		return -ERANGE;
	return write_pair(dev, R_DIR_B, sx1509b_outputs_to_dir(outputs));
}
