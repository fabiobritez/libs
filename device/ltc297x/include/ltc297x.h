/*
 * ltc297x - LTC2975 (4 channels) and LTC2972 (2 channels) PMBus power
 * system managers, over the pmbus and i2c libraries.
 *
 * Two layers. The register layer follows the device contract shared by
 * every chip library (test/contract.c): the same functions, parameters and
 * descriptor fields, only the prefix changes. It is the tools' escape
 * hatch: it rejects what makes no sense but does not judge what is
 * written. The functional layer talks about channels, volts and degrees.
 *
 * Every function returns 0 or -errno; on error no output is written. An
 * error of pmbus or i2c reaches the caller unchanged, except in reads and
 * in ltc297x_init: when a read fails with a NACK-like code (-EREMOTEIO,
 * -EIO, -ENXIO) and MFR_COMMON, read right after, says the chip is busy,
 * the function returns -EBUSY. A failed write always returns its own error.
 * Every transaction carries a PEC.
 *
 * Every access waits first for the chip not to be busy (MFR_COMMON): a busy
 * chip NACKs everything else and records a BUSY fault. Busy results:
 *   -EBUSY        the chip stayed busy for 100 ms before the access, and the
 *                 access was not done (nothing written by it); or a read
 *                 NACKed by a busy chip, as above
 *   -EINPROGRESS  the command was written, and the chip was still busy
 *                 when the wait after it ended (100 ms after a RAM command,
 *                 5 s after an EEPROM one)
 * If that wait after a write fails with a bus error instead, the error is
 * returned unchanged, and the command was written too.
 *
 * The library allocates nothing, opens nothing, has no mutex of its own
 * and never sleeps: it holds the bus mutex (i2c_lock) for each sequence
 * and waits for the chip only through pmbus_poll_byte. Every function is
 * safe from several threads on the same instance, and works with the bus
 * already held by the caller. ltc297x_init is like open(): nothing else may
 * use the instance while it runs.
 */
#ifndef DRIVERS_LTC297X_H
#define DRIVERS_LTC297X_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define LTC297X_VERSION_MAJOR 0
#define LTC297X_VERSION_MINOR 1
#define LTC297X_VERSION_PATCH 1

/* Models, as found by ltc297x_init in struct ltc297x.model. */
#define LTC297X_MODEL_LTC2975 2975
#define LTC297X_MODEL_LTC2972 2972

/* page argument of ltc297x_write_reg: every page (LTC297X_REG_PAGE_ALL). */
#define LTC297X_PAGE_ALL 0xff

/* From i2c.h. */
struct i2c;

/*
 * One chip. The application declares it (Go: C.calloc) and ltc297x_init
 * fills it; the fields are read-only for the application. Without the magic
 * that ltc297x_init sets, every function gives -EINVAL.
 */
struct ltc297x {
	unsigned magic;
	struct i2c *bus;
	unsigned addr;		/* 7-bit address */
	unsigned model;		/* LTC297X_MODEL_* */
	unsigned channels;	/* 4 (LTC2975) or 2 (LTC2972) */
	unsigned special_id;	/* MFR_SPECIAL_ID as read */
};

/*
 * Register descriptor, from the table of the detected model. Never built by
 * the caller: it comes from ltc297x_reg_at or ltc297x_reg_find.
 */
struct ltc297x_reg {
	const char *name;	/* datasheet name: "VOUT_COMMAND" */
	const char *unit;	/* datasheet unit, UTF-8 ("V", "ms"), or "" */
	unsigned code;		/* PMBus command code */
	unsigned size;		/* data bytes: 0 (send byte), 1, 2, a block */
	unsigned pages;		/* mask of valid pages; 0 if not paged */
	unsigned flags;		/* LTC297X_REG_* */
};

/*
 * Descriptor flags, with the same value in every chip library
 * (test/contract.c checks them). The PMBus ones are marked (P).
 *
 *   R, W         readable; writable (byte or word)
 *   SEND         (P) command without data: write_reg with raw 0
 *   BLOCK        (P) block read; size is its exact length
 *   FMT_*        value format: RAW (bit field or raw code, no decode),
 *                L11 (P), L16 (P, exponent -13), SCALED (integer times a
 *                scale)
 *   SIGNED       FMT_SCALED in two's complement
 *   LIVE         changes by itself: a measurement, a status, a servo
 *   EFFECT       writing it changes an output or a protection
 *   DANGER       a tool writes it only with explicit confirmation
 *                (manufacturer reserved ones too)
 *   NVM          kept in EEPROM by STORE_USER_ALL
 *   NVM_WRITE    writing it writes the EEPROM
 *   SLOW         leaves the chip busy: the driver waits after it
 *   READ_EFFECT  reading it changes the chip's state
 *   CLEARS       writing it clears history or status
 *   PAGE_ALL     (P) accepts LTC297X_PAGE_ALL on writes
 *   CONTEXT      its conversion needs another register: only read_value
 *                and write_value convert it; decode and encode give
 *                -EOPNOTSUPP
 */
#define LTC297X_REG_R 0x00000001u
#define LTC297X_REG_W 0x00000002u
#define LTC297X_REG_SEND 0x00000004u
#define LTC297X_REG_BLOCK 0x00000008u
#define LTC297X_REG_FMT_MASK 0x000000f0u
#define LTC297X_REG_FMT_RAW 0x00000000u
#define LTC297X_REG_FMT_L11 0x00000010u
#define LTC297X_REG_FMT_L16 0x00000020u
#define LTC297X_REG_FMT_SCALED 0x00000030u
#define LTC297X_REG_SIGNED 0x00000100u
#define LTC297X_REG_LIVE 0x00000200u
#define LTC297X_REG_EFFECT 0x00000400u
#define LTC297X_REG_DANGER 0x00000800u
#define LTC297X_REG_NVM 0x00001000u
#define LTC297X_REG_NVM_WRITE 0x00002000u
#define LTC297X_REG_SLOW 0x00004000u
#define LTC297X_REG_READ_EFFECT 0x00008000u
#define LTC297X_REG_CLEARS 0x00010000u
#define LTC297X_REG_PAGE_ALL 0x00040000u
#define LTC297X_REG_CONTEXT 0x00080000u

/* "MAJOR.MINOR.PATCH+<commit>" */
const char *ltc297x_version(void);

/*
 * Identifies the chip at addr, only with reads of commands that are not
 * paged (MFR_COMMON first): it writes nothing, not even PAGE. dev changes
 * only on success. Errors:
 *   -ENODEV  a chip answered, with a correct PEC, values that are not those
 *            of an LTC2975 or LTC2972
 *   -EBUSY   the chip stayed busy for 100 ms
 *   -EINVAL  the global (0x5B) and alert (0x0C) addresses
 *   else     the error of the bus, unchanged: a NACK if nothing answers,
 *            -EBADMSG if what answers does not send a correct PEC
 */
int ltc297x_init(struct ltc297x *dev, struct i2c *bus, unsigned addr);

/*
 * Register map of the detected model (129 entries in the LTC2975, 131 in
 * the LTC2972). reg_count gives -EINVAL without an instance; reg_at and
 * reg_find give NULL when there is no such register.
 *
 * page: 0 for a register that is not paged, else a page in reg->pages.
 * After a LTC297X_REG_SLOW command the driver waits again: with the bus
 * held for RAM commands, released for EEPROM ones. A paged access writes
 * PAGE first.
 *
 * Errors of the register layer, before anything reaches the bus:
 *   -EINVAL      no instance, NULL pointer, a descriptor that is not from
 *                this library, page not valid for the register, update_reg
 *                val with bits outside mask, read_block of a register that
 *                is not a block
 *   -EOPNOTSUPP  the register is not in this model; decode or encode of a
 *                register without a physical format, or with CONTEXT
 *   -EACCES      read of a register that is not readable, write of one
 *                that is not writable
 *   -ERANGE      raw (or mask) does not fit in size; a value out of range
 *   -EMSGSIZE    read_reg of a block, or a read_block buffer shorter than
 *                the block
 * On the bus: -EBUSY, -EINPROGRESS (above), and the bus errors.
 * write_reg does not judge the value: the flags tell a tool what each
 * register does, and the tool decides.
 */
int ltc297x_reg_count(const struct ltc297x *dev);
const struct ltc297x_reg *ltc297x_reg_at(const struct ltc297x *dev, int index);
const struct ltc297x_reg *ltc297x_reg_find(const struct ltc297x *dev,
					   const char *name);
int ltc297x_read_reg(struct ltc297x *dev, const struct ltc297x_reg *reg,
		     int page, uint32_t *raw);
int ltc297x_write_reg(struct ltc297x *dev, const struct ltc297x_reg *reg,
		      int page, uint32_t raw);
/* Read-modify-write with the bus held; always writes. val within mask. */
int ltc297x_update_reg(struct ltc297x *dev, const struct ltc297x_reg *reg,
		       int page, uint32_t mask, uint32_t val);

/*
 * Physical values, in the datasheet unit of the descriptor. Decoding L11
 * and L16 is exact. Encoding rounds to the nearest code: a limit can move
 * up to half an LSB, sometimes to the less conservative side (3.1 V ->
 * 3.1015625 V). decode of a peak or minimum that has no sample yet (0x7C00,
 * 0x7BFF, and 0xFFFF in MFR_VOUT_MIN) gives -ENODATA. A CONTEXT register
 * (MFR_IOUT_SENSE_VOLTAGE of the LTC2972, scaled by imon_sel of its
 * channel) converts only with read_value and write_value, which read the
 * other register with the bus held.
 */
int ltc297x_decode(const struct ltc297x *dev, const struct ltc297x_reg *reg,
		   uint32_t raw, float *val);
int ltc297x_encode(const struct ltc297x *dev, const struct ltc297x_reg *reg,
		   float val, uint32_t *raw);
int ltc297x_read_value(struct ltc297x *dev, const struct ltc297x_reg *reg,
		       int page, float *val);
int ltc297x_write_value(struct ltc297x *dev, const struct ltc297x_reg *reg,
			int page, float val);

/* Block read of exactly reg->size bytes (MFR_EIN 12, MFR_FAULT_LOG 255). */
int ltc297x_read_block(struct ltc297x *dev, const struct ltc297x_reg *reg,
		       int page, uint8_t *buf, size_t max, size_t *len);

/*
 * Functional layer. channel is 0 to dev->channels - 1. Each function holds
 * the bus for its whole sequence and writes PAGE once.
 *
 * A set_ function checks its arguments only, before anything reaches the
 * bus: every value must encode (-EINVAL for NaN, -ERANGE out of range) and
 * pass the check given with the function (-EINVAL). It never reads the
 * chip's state. Then it writes every field, also those that do not change,
 * in a fixed order (that of the struct, but set_vout: VOUT_MAX first). If a
 * write fails, or ends in -EINPROGRESS, the sequence stops there: the
 * fields before it are written, the rest are not (-EBUSY: that write was
 * not done either).
 */

/* Output voltage window of a channel, in V. */
struct ltc297x_vout {
	float command_v;	/* VOUT_COMMAND */
	float max_v;		/* VOUT_MAX */
	float ov_fault_v;	/* VOUT_OV_FAULT_LIMIT */
	float ov_warn_v;	/* VOUT_OV_WARN_LIMIT */
	float uv_warn_v;	/* VOUT_UV_WARN_LIMIT */
	float uv_fault_v;	/* VOUT_UV_FAULT_LIMIT */
	float margin_high_v;	/* VOUT_MARGIN_HIGH */
	float margin_low_v;	/* VOUT_MARGIN_LOW */
	float power_good_on_v;	/* POWER_GOOD_ON */
	float power_good_off_v;	/* POWER_GOOD_OFF */
};

/*
 * set_vout checks that max, ov_* and margin_high are above command_v, and
 * uv_*, margin_low and power_good_* below it (it catches swapped fields).
 * On a channel that is on, changing the voltage or the limits can trip its
 * OV or UV protection and turn it off, or drop its power good: the output
 * follows VOUT_COMMAND slowly, the supervisor reacts at once. Order:
 * VOUT_MAX, VOUT_COMMAND, then the rest as in the struct.
 */
int ltc297x_get_vout(struct ltc297x *dev, unsigned channel,
		     struct ltc297x_vout *out);
int ltc297x_set_vout(struct ltc297x *dev, unsigned channel,
		     const struct ltc297x_vout *in);

/* Turn-on timing of a channel, in ms. */
struct ltc297x_ton {
	float rise_ms;		/* TON_RISE */
	float max_fault_ms;	/* TON_MAX_FAULT_LIMIT; 0: no limit */
};

/* set checks: neither is negative. */
int ltc297x_get_ton(struct ltc297x *dev, unsigned channel,
		    struct ltc297x_ton *out);
int ltc297x_set_ton(struct ltc297x *dev, unsigned channel,
		    const struct ltc297x_ton *in);

/* Temperature limits of a channel's external sensor, in degrees C. */
struct ltc297x_temp_limits {
	float ot_fault_c;	/* OT_FAULT_LIMIT */
	float ot_warn_c;	/* OT_WARN_LIMIT */
	float ut_warn_c;	/* UT_WARN_LIMIT */
	float ut_fault_c;	/* UT_FAULT_LIMIT */
};

/* set checks: both ut_* below both ot_*. */
int ltc297x_get_temp_limits(struct ltc297x *dev, unsigned channel,
			    struct ltc297x_temp_limits *out);
int ltc297x_set_temp_limits(struct ltc297x *dev, unsigned channel,
			    const struct ltc297x_temp_limits *in);

/* Input thresholds of the chip, in V. set checks off_v below on_v. */
struct ltc297x_vin {
	float on_v;		/* VIN_ON */
	float off_v;		/* VIN_OFF: below it every channel turns off */
};

int ltc297x_get_vin(struct ltc297x *dev, struct ltc297x_vin *out);
int ltc297x_set_vin(struct ltc297x *dev, const struct ltc297x_vin *in);

/* Telemetry of a channel, with one PAGE write. */
struct ltc297x_telemetry {
	float vout_v;		/* READ_VOUT */
	float iout_a;		/* READ_IOUT */
	float temperature_c;	/* READ_TEMPERATURE_1, external sensor */
	float pout_w;		/* READ_POUT */
};

int ltc297x_read_telemetry(struct ltc297x *dev, unsigned channel,
			   struct ltc297x_telemetry *out);

/*
 * Input of the chip. READ_IIN and READ_PIN are only valid with V_IN_SNS
 * from 4.5 V. In the LTC2972 they are read with PAGE = 0 (its datasheet
 * does not agree with itself on whether they are paged).
 */
struct ltc297x_input {
	float vin_v;		/* READ_VIN */
	float iin_a;		/* READ_IIN */
	float pin_w;		/* READ_PIN */
};

int ltc297x_read_input(struct ltc297x *dev, struct ltc297x_input *out);

#ifdef __cplusplus
}
#endif

#endif
