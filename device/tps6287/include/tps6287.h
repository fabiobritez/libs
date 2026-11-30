/*
 * tps6287 - TPS6287Bxx step-down converters with I2C, over the i2c
 * library. Written for the TPS6287B30LA0, not yet tested on hardware; the
 * other variants share the register map and were never tried.
 *
 * Two layers. The register layer follows the device contract shared by
 * every chip library (test/contract.c): the same functions, parameters and
 * descriptor fields, only the prefix changes. It is the tools' escape
 * hatch: it rejects what makes no sense but does not judge what is
 * written. The functional layer talks about volts.
 *
 * Every function returns 0 or -errno; on error no output is written. An
 * error of i2c reaches the caller unchanged (a NACK is -EREMOTEIO on the
 * DesignWare adapters, -EIO on the OpenCores ones).
 *
 * The output voltage is 0.4 V + VSET times a step that the range,
 * VRANGE in CONTROL2, selects. Every conversion between VSET and volts
 * reads CONTROL2 in the same hold of the bus; nothing is kept in the
 * instance.
 *
 * The library allocates nothing, opens nothing, has no mutex of its own
 * and never sleeps: it holds the bus mutex (i2c_lock) for each sequence.
 * Every function is safe from several threads on the same instance, and
 * works with the bus already held by the caller. tps6287_init is like
 * open(): nothing else may use the instance while it runs.
 */
#ifndef DRIVERS_TPS6287_H
#define DRIVERS_TPS6287_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define TPS6287_VERSION_MAJOR 0
#define TPS6287_VERSION_MINOR 1
#define TPS6287_VERSION_PATCH 0

/* STATUS bits, as tps6287_read_status gives them. */
#define TPS6287_STATUS_HICCUP 0x20u
#define TPS6287_STATUS_ILIM 0x10u
#define TPS6287_STATUS_TWARN 0x08u
#define TPS6287_STATUS_TSHUT 0x04u
#define TPS6287_STATUS_PBUV 0x02u
#define TPS6287_STATUS_PBOV 0x01u

/* From i2c.h. */
struct i2c;

/*
 * One chip. The application declares it (Go: C.calloc) and tps6287_init
 * fills it; the fields are read-only for the application. Without the magic
 * that tps6287_init sets, every function gives -EINVAL.
 */
struct tps6287 {
	unsigned magic;
	struct i2c *bus;
	unsigned addr;		/* 7-bit address */
};

/*
 * Register descriptor. Never built by the caller: it comes from
 * tps6287_reg_at or tps6287_reg_find.
 */
struct tps6287_reg {
	const char *name;	/* datasheet name: "VSET" */
	const char *unit;	/* "V", or "" */
	unsigned code;		/* register address */
	unsigned size;		/* data bytes: always 1 */
	unsigned pages;		/* always 0: the chip has no pages */
	unsigned flags;		/* TPS6287_REG_* */
};

/*
 * Descriptor flags, with the same value in every chip library
 * (test/contract.c checks them). This chip uses R, W, FMT_RAW,
 * FMT_SCALED, LIVE, EFFECT, DANGER, READ_EFFECT and CONTEXT.
 *
 *   R, W         readable; writable
 *   FMT_*        value format: RAW (bit field, no decode), SCALED (an
 *                integer times a scale; VSET also has the 0.4 V offset)
 *   SIGNED       FMT_SCALED in two's complement
 *   LIVE         changes by itself: a status
 *   EFFECT       writing it changes an output or a protection
 *   DANGER       a tool writes it only with explicit confirmation
 *   NVM          kept in non-volatile memory
 *   NVM_WRITE    writing it writes the non-volatile memory
 *   SLOW         leaves the chip busy
 *   READ_EFFECT  reading it changes the chip's state (STATUS clears)
 *   CLEARS       writing it clears history or status
 *   CONTEXT      its conversion needs another register: only read_value
 *                and write_value convert it; decode and encode give
 *                -EOPNOTSUPP
 */
#define TPS6287_REG_R 0x00000001u
#define TPS6287_REG_W 0x00000002u
#define TPS6287_REG_FMT_MASK 0x000000f0u
#define TPS6287_REG_FMT_RAW 0x00000000u
#define TPS6287_REG_FMT_SCALED 0x00000030u
#define TPS6287_REG_SIGNED 0x00000100u
#define TPS6287_REG_LIVE 0x00000200u
#define TPS6287_REG_EFFECT 0x00000400u
#define TPS6287_REG_DANGER 0x00000800u
#define TPS6287_REG_NVM 0x00001000u
#define TPS6287_REG_NVM_WRITE 0x00002000u
#define TPS6287_REG_SLOW 0x00004000u
#define TPS6287_REG_READ_EFFECT 0x00008000u
#define TPS6287_REG_CLEARS 0x00010000u
#define TPS6287_REG_CONTEXT 0x00080000u

/* "MAJOR.MINOR.PATCH+<commit>" */
const char *tps6287_version(void);

/*
 * Looks for a TPS6287 at addr with reads only: 0xFE and 0xFF must read
 * 0x00, and the bits the datasheet gives as 0 (CONTROL1 b7, CONTROL2
 * b[7:5], CONTROL3 b[7:3]) must be 0. It never reads STATUS, which clears
 * when read. The chip has no identity register, so success does not prove
 * that the chip is a TPS6287: another chip with those bytes at 0 passes.
 * dev changes only on success. Errors:
 *   -EINVAL  NULL dev or bus, addr above 0x7F
 *   -ENODEV  addr outside 0x44-0x47 (not read), or a chip answered with
 *            one of the bits the datasheet gives as 0 set
 *   else     the error of the bus, unchanged: a NACK if nothing answers
 */
int tps6287_init(struct tps6287 *dev, struct i2c *bus, unsigned addr);

/*
 * Register map: VSET, CONTROL1, CONTROL2, CONTROL3, STATUS (5 entries).
 * reg_count gives -EINVAL without an instance; reg_at and reg_find give
 * NULL when there is no such register. page is always 0.
 *
 * Errors of the register layer, before anything reaches the bus:
 *   -EINVAL      no instance, NULL pointer, a descriptor that is not from
 *                this library, page not 0, update_reg val with bits outside
 *                mask, NaN
 *   -EOPNOTSUPP  decode or encode (no register converts without the bus);
 *                read_value or write_value of a bit field
 *   -EACCES      write of STATUS
 *   -ERANGE      raw or mask above 0xFF
 * A voltage that does not encode in the chip's range gives -ERANGE after
 * the read of CONTROL2, with nothing written (set_vout, below).
 * write_reg does not judge the value: the flags tell a tool what each
 * register does, and the tool decides. A raw VSET means another voltage in
 * another range, and reading STATUS clears it.
 */
int tps6287_reg_count(const struct tps6287 *dev);
const struct tps6287_reg *tps6287_reg_at(const struct tps6287 *dev, int index);
const struct tps6287_reg *tps6287_reg_find(const struct tps6287 *dev,
					   const char *name);
int tps6287_read_reg(struct tps6287 *dev, const struct tps6287_reg *reg,
		     int page, uint32_t *raw);
int tps6287_write_reg(struct tps6287 *dev, const struct tps6287_reg *reg,
		      int page, uint32_t raw);
/* Read-modify-write with the bus held; always writes. val within mask. */
int tps6287_update_reg(struct tps6287 *dev, const struct tps6287_reg *reg,
		       int page, uint32_t mask, uint32_t val);

/*
 * Physical values. Only VSET has one, and it has CONTEXT: decode and
 * encode give -EOPNOTSUPP, and read_value and write_value of VSET do
 * exactly what tps6287_get_vout and tps6287_set_vout do.
 */
int tps6287_decode(const struct tps6287 *dev, const struct tps6287_reg *reg,
		   uint32_t raw, float *val);
int tps6287_encode(const struct tps6287 *dev, const struct tps6287_reg *reg,
		   float val, uint32_t *raw);
int tps6287_read_value(struct tps6287 *dev, const struct tps6287_reg *reg,
		       int page, float *val);
int tps6287_write_value(struct tps6287 *dev, const struct tps6287_reg *reg,
			int page, float val);

/*
 * Functional layer.
 *
 * get_vout: the output voltage the chip is set to, in V (VSET in the range
 * of CONTROL2, both read in one hold of the bus). It is the setpoint, not a
 * measurement.
 */
int tps6287_get_vout(struct tps6287 *dev, float *v);

/*
 * set_vout: reads CONTROL2 and writes VSET, in one hold of the bus. It
 * rounds to the nearest code of the range the chip has, and never changes
 * the range: a voltage that does not encode there gives -ERANGE and nothing
 * is written (NaN: -EINVAL). It checks nothing else.
 *
 * The same code is another voltage in another range: the code depends on
 * CONTROL2 as read now. The output moves with the ramp of CONTROL1 VRAMP
 * after the write, and the function does not wait for it. The change can
 * pull the PG pin low for a moment (with CONTROL3 PGBLNKDVS at 0, the
 * default).
 */
int tps6287_set_vout(struct tps6287 *dev, float v);

/*
 * read_status: STATUS, TPS6287_STATUS_* bits: the events since the last
 * read. Reading clears every bit whose condition is over, also for any
 * other reader (the firmware).
 */
int tps6287_read_status(struct tps6287 *dev, unsigned *status);

#ifdef __cplusplus
}
#endif

#endif
