/*
 * max31730 - MAX31730 temperature sensor (local and three remote diodes),
 * over the i2c library.
 *
 * Two layers. The register layer follows the device contract shared by
 * every chip library (test/contract.c): the same functions, parameters and
 * descriptor fields, only the prefix changes. It is the tools' escape
 * hatch: it rejects what makes no sense but does not judge what is
 * written. The functional layer talks about channels and degrees.
 *
 * Every function returns 0 or -errno; on error no output is written. An
 * error of i2c reaches the caller unchanged. A NACK is -EREMOTEIO on the
 * DesignWare adapters and -EIO on the OpenCores ones. No transaction
 * carries a PEC: the chip has none, and the extra byte would be the next
 * register.
 *
 * Every transaction names its register: a 16-bit value is read with one
 * 2-byte read from its high byte, the only coherent way, and written with
 * one 3-byte write. Nothing is read past the end of a register.
 *
 * The library allocates nothing, opens nothing, has no mutex of its own
 * and never sleeps: it holds the bus mutex (i2c_lock) for each sequence.
 * Every function is safe from several threads on the same instance, and
 * works with the bus already held by the caller. max31730_init is like
 * open(): nothing else may use the instance while it runs.
 */
#ifndef DRIVERS_MAX31730_H
#define DRIVERS_MAX31730_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MAX31730_VERSION_MAJOR 0
#define MAX31730_VERSION_MINOR 1
#define MAX31730_VERSION_PATCH 0

/* Channels: 0 is the local sensor, 1 to 3 the remote diodes. */
#define MAX31730_CHANNELS 4

/* From i2c.h. */
struct i2c;

/*
 * One chip. The application declares it (Go: C.calloc) and max31730_init
 * fills it; the fields are read-only for the application. Without the magic
 * that max31730_init sets, every function gives -EINVAL.
 */
struct max31730 {
	unsigned magic;
	struct i2c *bus;
	unsigned addr;		/* 7-bit address */
	unsigned revision;	/* Revision Code (0x51) as read */
};

/*
 * Register descriptor. Never built by the caller: it comes from
 * max31730_reg_at or max31730_reg_find. A 16-bit value is one descriptor
 * of size 2 whose code is the address of its high byte; raw is the value
 * as the datasheet writes it, high byte << 8 | low byte.
 */
struct max31730_reg {
	const char *name;	/* from the datasheet name: "REMOTE_1_TEMPERATURE" */
	const char *unit;	/* datasheet unit, UTF-8 (degrees C), or "" */
	unsigned code;		/* register address */
	unsigned size;		/* 1 or 2 bytes */
	unsigned pages;		/* always 0: the chip has no pages */
	unsigned flags;		/* MAX31730_REG_* */
};

/*
 * Descriptor flags, with the same value in every chip library
 * (test/contract.c checks them).
 *
 *   R, W         readable; writable
 *   FMT_*        value format: RAW (bit field or raw code, no decode),
 *                SCALED (an integer times a scale), and the two formats of
 *                this chip, in the codes the contract leaves to each chip:
 *                OFFSET (Custom Offset: -14.875 + code / 8, in degrees C)
 *                and IDEALITY (Custom Ideality Factor: code to factor by
 *                the table of the datasheet, 0.9844 to 1.0489; codes from
 *                0x40 are not valid)
 *   SIGNED       FMT_SCALED in two's complement
 *   LIVE         changes by itself: a measurement, a status
 *   EFFECT       writing it changes the THERM pin, the measurement or the
 *                conversions
 *   DANGER       a tool writes it only with explicit confirmation
 *   NVM, NVM_WRITE, SLOW, CLEARS
 *                common flags no register of this chip has: everything is
 *                volatile, nothing leaves the chip busy, no write clears
 *   READ_EFFECT  reading it changes the chip's state: it clears the bits
 *   CONTEXT      its conversion needs another register: only read_value
 *                and write_value convert it; decode and encode give
 *                -EOPNOTSUPP
 */
#define MAX31730_REG_R 0x00000001u
#define MAX31730_REG_W 0x00000002u
#define MAX31730_REG_FMT_MASK 0x000000f0u
#define MAX31730_REG_FMT_RAW 0x00000000u
#define MAX31730_REG_FMT_SCALED 0x00000030u
#define MAX31730_REG_FMT_OFFSET 0x00000040u
#define MAX31730_REG_FMT_IDEALITY 0x00000050u
#define MAX31730_REG_SIGNED 0x00000100u
#define MAX31730_REG_LIVE 0x00000200u
#define MAX31730_REG_EFFECT 0x00000400u
#define MAX31730_REG_DANGER 0x00000800u
#define MAX31730_REG_NVM 0x00001000u
#define MAX31730_REG_NVM_WRITE 0x00002000u
#define MAX31730_REG_SLOW 0x00004000u
#define MAX31730_REG_READ_EFFECT 0x00008000u
#define MAX31730_REG_CLEARS 0x00010000u
#define MAX31730_REG_CONTEXT 0x00080000u

/* "MAJOR.MINOR.PATCH+<commit>" */
const char *max31730_version(void);

/*
 * Identifies the chip at addr with two byte reads, Manufacturer ID (0x50)
 * and Revision Code (0x51): it writes nothing. The chip has no device ID,
 * so another chip that answers 0x4D at 0x50 is taken for a MAX31730; the
 * revision is kept, not compared. dev changes only on success. Errors:
 *   -ENODEV  a chip answered, with a Manufacturer ID that is not 0x4D
 *   -EINVAL  the alert response address (0x0C)
 *   else     the error of the bus, unchanged: a NACK if nothing answers
 */
int max31730_init(struct max31730 *dev, struct i2c *bus, unsigned addr);

/*
 * Register map: 32 entries, one per value (14 of 2 bytes, 18 of 1).
 * reg_count gives -EINVAL without an instance; reg_at and reg_find give
 * NULL when there is no such register. page is always 0.
 *
 * Reading a MAX31730_REG_READ_EFFECT register (the two Thermal Status
 * registers and Diode Fault Status) clears its bits for every reader, and
 * the Thermal Status ones also release THERM in interrupt mode. The
 * register layer reads them when asked: the tool decides by the flag.
 *
 * Errors of the register layer, before anything reaches the bus:
 *   -EINVAL      no instance, NULL pointer, a descriptor that is not from
 *                this library, page other than 0, update_reg val with bits
 *                outside mask, NaN
 *   -EOPNOTSUPP  decode or encode of a register without a physical format,
 *                or with CONTEXT; read_value or write_value of one without
 *                a physical format
 *   -EACCES      write of a register that is not writable
 *   -ERANGE      raw (or mask) does not fit in size; a value out of range;
 *                decode of an ideality code that is not valid
 * write_reg does not judge the value: the flags tell a tool what each
 * register does, and the tool decides.
 */
int max31730_reg_count(const struct max31730 *dev);
const struct max31730_reg *max31730_reg_at(const struct max31730 *dev,
					   int index);
const struct max31730_reg *max31730_reg_find(const struct max31730 *dev,
					     const char *name);
int max31730_read_reg(struct max31730 *dev, const struct max31730_reg *reg,
		      int page, uint32_t *raw);
int max31730_write_reg(struct max31730 *dev, const struct max31730_reg *reg,
		       int page, uint32_t raw);
/* Read-modify-write with the bus held; always writes. val within mask. */
int max31730_update_reg(struct max31730 *dev, const struct max31730_reg *reg,
			int page, uint32_t mask, uint32_t val);

/*
 * Physical values, in the datasheet unit of the descriptor. Temperatures,
 * limits and references are CONTEXT: their format depends on EXTRANGE
 * (bit 1 of Configuration, 0x13), so read_value and write_value read
 * Configuration in the same hold of the bus and convert with it: normal
 * format code / 256 degrees C, extended format code / 256 + 64. Decoding
 * is exact; encoding rounds to the nearest 0.0625 degrees C. Nothing is
 * kept in the instance.
 *
 * A temperature of 0x0000 reads as 0 degrees C (64 in the extended
 * format): it is also what a channel with a diode fault, or one not yet
 * converted, holds. Nothing in the raw value tells them apart.
 *
 * Changing EXTRANGE does not translate the limits: with the factory low
 * limit, the extended format makes every channel under 9 degrees C a
 * fault.
 */
int max31730_decode(const struct max31730 *dev, const struct max31730_reg *reg,
		    uint32_t raw, float *val);
int max31730_encode(const struct max31730 *dev, const struct max31730_reg *reg,
		    float val, uint32_t *raw);
int max31730_read_value(struct max31730 *dev, const struct max31730_reg *reg,
			int page, float *val);
int max31730_write_value(struct max31730 *dev, const struct max31730_reg *reg,
			 int page, float val);

/*
 * Functional layer. channel is 0 (local) to 3 (remote 3).
 *
 * read_temperature: the temperature of a channel in degrees C, as
 * read_value of its register (Configuration and the value, one hold).
 */
int max31730_read_temperature(struct max31730 *dev, unsigned channel,
			      float *celsius);

/*
 * read_diode_faults: Diode Fault Status (0x36), bit n set when remote
 * channel n (1 to 3) found its diode open or shorted; bit 0 is always 0.
 * A channel with its bit set holds 0x0000 instead of a temperature.
 *
 * Reading clears the register, for every reader of the chip; a fault that
 * lasts sets its bit again only at the next conversion (up to 350 ms). So
 * a 0 bit vouches for a temperature only if the previous read of this
 * register was at least one conversion cycle earlier, and never before
 * the first conversion, when the temperatures hold 0x0000 with no bit set.
 */
int max31730_read_diode_faults(struct max31730 *dev, unsigned *channels);

#ifdef __cplusplus
}
#endif

#endif
