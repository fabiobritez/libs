/*
 * sx1509b - SX1509B 16-line I/O expander, over the i2c library.
 *
 * Two layers. The register layer follows the device contract shared by
 * every chip library (test/contract.c): the same functions, parameters and
 * descriptor fields, only the prefix changes. It is the tools' escape
 * hatch: it rejects what makes no sense but does not judge what is
 * written. The functional layer reads the 16 lines and writes the outputs
 * and the direction, as 16-bit values.
 *
 * A 16-bit value has line n (IOn) in bit n: bank A (IO0-IO7) in bits 7-0,
 * bank B (IO8-IO15) in bits 15-8.
 *
 * Every function returns 0 or -errno; on error no output is written. An
 * error of i2c reaches the caller unchanged. A NACK is -EREMOTEIO on the
 * DesignWare adapters and -EIO on the OpenCores ones.
 *
 * Every transaction carries one data byte: a read is the register byte and
 * one byte read, a write is the register byte and one byte. So nothing
 * depends on the auto-increment bit of RegMisc, and no transfer ever
 * reaches the next register.
 *
 * Lines can be driving anything on a board (an enable, a reset): every
 * write of RegDir, RegData, the pulls, polarity or open drain can move a
 * real signal.
 *
 * The library allocates nothing, opens nothing, has no mutex of its own
 * and never sleeps: it holds the bus mutex (i2c_lock) for each sequence.
 * Every function is safe from several threads on the same instance, and
 * works with the bus already held by the caller. sx1509b_init is like
 * open(): nothing else may use the instance while it runs.
 */
#ifndef DRIVERS_SX1509B_H
#define DRIVERS_SX1509B_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SX1509B_VERSION_MAJOR 0
#define SX1509B_VERSION_MINOR 1
#define SX1509B_VERSION_PATCH 0

#define SX1509B_LINES 16

/* From i2c.h. */
struct i2c;

/*
 * One chip. The application declares it (Go: C.calloc) and sx1509b_init
 * fills it; the fields are read-only for the application. Without the magic
 * that sx1509b_init sets, every function gives -EINVAL.
 */
struct sx1509b {
	unsigned magic;
	struct i2c *bus;
	unsigned addr;		/* 7-bit address */
};

/*
 * Register descriptor. Never built by the caller: it comes from
 * sx1509b_reg_at or sx1509b_reg_find.
 */
struct sx1509b_reg {
	const char *name;	/* from the datasheet name: "REG_DATA_B" */
	const char *unit;	/* always "" */
	unsigned code;		/* register address */
	unsigned size;		/* always 1 */
	unsigned pages;		/* always 0: the chip has no pages */
	unsigned flags;		/* SX1509B_REG_* */
};

/*
 * Descriptor flags, with the same value in every chip library
 * (test/contract.c checks them). This chip uses R, W, FMT_RAW, LIVE,
 * EFFECT, DANGER, READ_EFFECT and CLEARS.
 *
 *   R, W         readable; writable
 *   FMT_*        value format: every register is RAW (bits, no decode)
 *   SIGNED       not used
 *   LIVE         changes by itself: the pins, interrupts, the keypad
 *   EFFECT       writing it can move a pin (an I/O line, NINT, OSCIO)
 *   DANGER       a tool writes it only with explicit confirmation: the
 *                software reset and the two test registers
 *   NVM, NVM_WRITE, SLOW, CONTEXT
 *                common flags no register of this chip has
 *   READ_EFFECT  reading it changes the chip's state: RegDataB/A clear
 *                the pending interrupts (with RegMisc b0 = 0, the reset
 *                value), RegKeyData2 clears the key and resumes the scan
 *   CLEARS       writing it clears state: a 1 clears an interrupt or
 *                event, a sensitivity write clears events, the reset
 */
#define SX1509B_REG_R 0x00000001u
#define SX1509B_REG_W 0x00000002u
#define SX1509B_REG_FMT_MASK 0x000000f0u
#define SX1509B_REG_FMT_RAW 0x00000000u
#define SX1509B_REG_FMT_SCALED 0x00000030u
#define SX1509B_REG_SIGNED 0x00000100u
#define SX1509B_REG_LIVE 0x00000200u
#define SX1509B_REG_EFFECT 0x00000400u
#define SX1509B_REG_DANGER 0x00000800u
#define SX1509B_REG_NVM 0x00001000u
#define SX1509B_REG_NVM_WRITE 0x00002000u
#define SX1509B_REG_SLOW 0x00004000u
#define SX1509B_REG_READ_EFFECT 0x00008000u
#define SX1509B_REG_CLEARS 0x00010000u
#define SX1509B_REG_CONTEXT 0x00080000u

/* "MAJOR.MINOR.PATCH+<commit>" */
const char *sx1509b_version(void);

/*
 * Looks for an SX1509B at addr with one byte read: RegReset (0x7D), which
 * always reads 0. It writes no register and reads no data register, but
 * the read sends the register byte 0x7D first: at 0x70 or 0x71 an I2C
 * multiplexer would take it as data. The chip
 * has no identity register, so success does not prove that the chip is an
 * SX1509B: anything that answers 0 at 0x7D passes. dev changes only on
 * success. Errors:
 *   -EINVAL  NULL dev or bus, addr above 0x7F
 *   -ENODEV  addr is not 0x3E, 0x3F, 0x70 or 0x71 (not read), or RegReset
 *            did not read 0
 *   else     the error of the bus, unchanged: a NACK if nothing answers
 */
int sx1509b_init(struct sx1509b *dev, struct i2c *bus, unsigned addr);

/*
 * Register map: the 110 registers of the datasheet, one byte each, named
 * as identifiers (RegDataB is REG_DATA_B). reg_count gives -EINVAL without
 * an instance; reg_at and reg_find give NULL when there is no such
 * register. page is always 0.
 *
 * What the flags do not say:
 * - RegData is written to the output latch but reads the pins: what
 *   read_reg gives is not what write_reg wrote, and update_reg of RegData
 *   writes the pin levels of every other line of the bank into the latch.
 * - update_reg of RegInterruptSource or RegEventStatus writes back every 1
 *   it read, which clears everything pending, not only the masked bits.
 * - Reading RegKeyData2 also clears RegKeyData1: read RegKeyData1 first.
 * - The reset is 0x12 and then 0x34 to RegReset: two write_reg, with the
 *   bus held and nothing in between.
 *
 * Errors of the register layer, before anything reaches the bus:
 *   -EINVAL  no instance, NULL pointer, a descriptor that is not from this
 *            library, page other than 0, update_reg val with bits outside
 *            mask
 *   -EACCES  write of RegKeyData1 or RegKeyData2
 *   -ERANGE  raw or mask above 0xFF
 * write_reg does not judge the value: the flags tell a tool what each
 * register does, and the tool decides.
 */
int sx1509b_reg_count(const struct sx1509b *dev);
const struct sx1509b_reg *sx1509b_reg_at(const struct sx1509b *dev, int index);
const struct sx1509b_reg *sx1509b_reg_find(const struct sx1509b *dev,
					   const char *name);
int sx1509b_read_reg(struct sx1509b *dev, const struct sx1509b_reg *reg,
		     int page, uint32_t *raw);
int sx1509b_write_reg(struct sx1509b *dev, const struct sx1509b_reg *reg,
		      int page, uint32_t raw);
/* Read-modify-write with the bus held; always writes. val within mask. */
int sx1509b_update_reg(struct sx1509b *dev, const struct sx1509b_reg *reg,
		       int page, uint32_t mask, uint32_t val);

/*
 * Functional layer. Each function makes two transactions, bank B
 * (RegDataB, RegDirB) and then bank A, with the bus held.
 *
 * read_lines: the level of the 16 pins (RegDataB, RegDataA), after the
 * polarity inversion of RegPolarity, for inputs and outputs alike. It is
 * what the pins show, not what set_lines wrote last, and the two banks are
 * read one after the other, not at the same instant. Reading clears the
 * pending interrupts of the chip (with RegMisc b0 = 0, the reset value),
 * also for any other reader.
 */
int sx1509b_read_lines(struct sx1509b *dev, unsigned *levels);

/*
 * set_lines: writes the output latch of the 16 lines (RegDataB, RegDataA)
 * with levels, without reading anything first: every line takes its bit,
 * so the caller builds the whole value. Bank B changes before bank A; if
 * the second write fails, bank B has already been written. levels above
 * 0xFFFF: -ERANGE, nothing written.
 */
int sx1509b_set_lines(struct sx1509b *dev, unsigned levels);

/*
 * get_direction: which lines are outputs, bit n set when line n is an
 * output (RegDirB, RegDirA, where the chip has a 0 for an output).
 */
int sx1509b_get_direction(struct sx1509b *dev, unsigned *outputs);

/*
 * set_direction: makes the lines with their bit set outputs and the others
 * inputs, without reading anything first. A line that becomes an output
 * drives at once the level its latch holds, and whether the latch keeps
 * what set_lines wrote while the line was an input is not specified. Bank
 * B changes before bank A; if the second write fails, bank B has
 * already been written. outputs above 0xFFFF: -ERANGE, nothing written.
 */
int sx1509b_set_direction(struct sx1509b *dev, unsigned outputs);

#ifdef __cplusplus
}
#endif

#endif
