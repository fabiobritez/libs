/*
 * ad5593r - AD5593R, eight pins each configurable as analog input (ADC),
 * analog output (DAC) or digital pin (GPIO), over the i2c library.
 *
 * Two layers. The register layer follows the device contract shared by
 * every chip library (test/contract.c): the same functions, parameters and
 * descriptor fields, only the prefix changes. It holds the 14 control
 * registers and is the tools' escape hatch: it rejects what makes no sense
 * but does not judge what is written. The functional layer talks about
 * analog channels and volts.
 *
 * Every function returns 0 or -errno; on error no output is written. An
 * error of i2c reaches the caller unchanged (a NACK is -EREMOTEIO on the
 * DesignWare adapters, -EIO on the OpenCores ones). A word read from the
 * chip whose channel mark is not the one asked for gives -EBADMSG.
 *
 * Every transaction starts with the pointer byte: a write is pointer, MSB,
 * LSB; a read is the pointer, a repeated START and two bytes, MSB first.
 *
 * Several AD5593R on one bus share the address and are told apart by
 * their A0 pin. Selecting one is the application's job: it takes the bus
 * (i2c_lock), sets A0, calls this library and releases the bus. Every
 * function works with the bus already held by the caller.
 *
 * The library allocates nothing, opens nothing, has no mutex of its own
 * and never sleeps: it holds the bus mutex (i2c_lock) for each sequence.
 * Every function is safe from several threads on the same instance.
 * ad5593r_init is like open(): nothing else may use the instance while it
 * runs.
 */
#ifndef DRIVERS_AD5593R_H
#define DRIVERS_AD5593R_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define AD5593R_VERSION_MAJOR 0
#define AD5593R_VERSION_MINOR 1
#define AD5593R_VERSION_PATCH 0

/* Channels: the pins I/O0 to I/O7. */
#define AD5593R_CHANNELS 8

/* From i2c.h. */
struct i2c;

/*
 * One chip. The application declares it (Go: C.calloc) and ad5593r_init
 * fills it; the fields are read-only for the application. Without the magic
 * that ad5593r_init sets, every function gives -EINVAL.
 */
struct ad5593r {
	unsigned magic;
	struct i2c *bus;
	unsigned addr;		/* 7-bit address: 0x10 or 0x11 */
};

/*
 * Register descriptor. Never built by the caller: it comes from
 * ad5593r_reg_at or ad5593r_reg_find. raw is the 16-bit value as the
 * datasheet writes it, MSB << 8 | LSB.
 */
struct ad5593r_reg {
	const char *name;	/* datasheet name: "GEN_CTRL_REG" */
	const char *unit;	/* always "" */
	unsigned code;		/* register address, 0x0 to 0xF */
	unsigned size;		/* always 2 */
	unsigned pages;		/* always 0: the chip has no pages */
	unsigned flags;		/* AD5593R_REG_* */
};

/*
 * Descriptor flags, with the same value in every chip library
 * (test/contract.c checks them). This chip uses R, W, FMT_RAW, LIVE,
 * EFFECT and DANGER; the others are defined because the contract asks for
 * them.
 *
 *   R, W         readable; writable
 *   FMT_*        value format: RAW (bit field, no decode), SCALED (unused)
 *   SIGNED       FMT_SCALED in two's complement
 *   LIVE         changes by itself (LDAC_MODE goes back from 10 to 01)
 *   EFFECT       writing it changes an output or the function of a pin
 *   DANGER       a tool writes it only with explicit confirmation: here,
 *                the registers that reconfigure the chip
 *   NVM          kept in non-volatile memory
 *   NVM_WRITE    writing it writes the non-volatile memory
 *   SLOW         leaves the chip busy
 *   READ_EFFECT  reading it changes the chip's state
 *   CLEARS       writing it clears history or status
 *   CONTEXT      its conversion needs another register
 */
#define AD5593R_REG_R 0x00000001u
#define AD5593R_REG_W 0x00000002u
#define AD5593R_REG_FMT_MASK 0x000000f0u
#define AD5593R_REG_FMT_RAW 0x00000000u
#define AD5593R_REG_FMT_SCALED 0x00000030u
#define AD5593R_REG_SIGNED 0x00000100u
#define AD5593R_REG_LIVE 0x00000200u
#define AD5593R_REG_EFFECT 0x00000400u
#define AD5593R_REG_DANGER 0x00000800u
#define AD5593R_REG_NVM 0x00001000u
#define AD5593R_REG_NVM_WRITE 0x00002000u
#define AD5593R_REG_SLOW 0x00004000u
#define AD5593R_REG_READ_EFFECT 0x00008000u
#define AD5593R_REG_CLEARS 0x00010000u
#define AD5593R_REG_CONTEXT 0x00080000u

/* "MAJOR.MINOR.PATCH+<commit>" */
const char *ad5593r_version(void);

/*
 * Looks for an AD5593R at addr with reads only: the readback of the DAC
 * input registers of channels 0 and 7 must carry their marks (b15 = 1,
 * b[14:12] = channel). The chip has no identity register, so the check is
 * weak: another chip that answers those patterns passes. If a real chip
 * did not return the mark on a pin that is not a DAC (not yet measured),
 * init would give -ENODEV. And a successful init does not prove that there
 * is one AD5593R at addr: with several chips told apart by A0, the ones
 * not selected answer together at the other address, and no read detects
 * it. dev changes only on success. Errors:
 *   -EINVAL  NULL dev or bus, addr above 0x7F
 *   -ENODEV  addr other than 0x10 and 0x11 (not read), or a mark that does
 *            not match (also a DAC readback during an ADC sequence)
 *   else     the error of the bus, unchanged: a NACK if nothing answers
 */
int ad5593r_init(struct ad5593r *dev, struct i2c *bus, unsigned addr);

/*
 * Register map: the 14 control registers, from NOP (0x0) to SW_RESET (0xF),
 * 2 bytes each. reg_count gives -EINVAL without an instance; reg_at and
 * reg_find give NULL when there is no such register. page is always 0.
 * read_reg uses the register readback pointer (0x70 | code), write_reg the
 * configuration pointer (code).
 *
 * SW_RESET (0xF) is write only. Written with 0x0DAC it resets the chip:
 * every pin back to its pull-down. The chip does not acknowledge the last
 * byte, so write_reg gives the NACK error of the adapter even when the
 * reset worked, and nothing may clock SCL for the next 250 us: the caller
 * waits, with the bus held.
 *
 * Errors of the register layer, before anything reaches the bus:
 *   -EINVAL   no instance, NULL pointer, a descriptor that is not from
 *             this library, page other than 0, update_reg val with bits
 *             outside mask
 *   -EACCES   read_reg or update_reg of SW_RESET
 *   -ERANGE   raw or mask above 0xFFFF
 * write_reg does not judge the value: the flags tell a tool what each
 * register does, and the tool decides.
 */
int ad5593r_reg_count(const struct ad5593r *dev);
const struct ad5593r_reg *ad5593r_reg_at(const struct ad5593r *dev, int index);
const struct ad5593r_reg *ad5593r_reg_find(const struct ad5593r *dev,
					   const char *name);
int ad5593r_read_reg(struct ad5593r *dev, const struct ad5593r_reg *reg,
		     int page, uint32_t *raw);
int ad5593r_write_reg(struct ad5593r *dev, const struct ad5593r_reg *reg,
		      int page, uint32_t raw);
/* Read-modify-write with the bus held; always writes. val within mask. */
int ad5593r_update_reg(struct ad5593r *dev, const struct ad5593r_reg *reg,
		       int page, uint32_t mask, uint32_t val);

/*
 * Functional layer: the analog channels. The digital pins have no
 * function: GPIO_OUTPUT and the rest, by the register layer. channel is 0
 * to 7 (I/On). vref is the voltage of the
 * reference, 1 to 5.5 V: 2.5 with the internal one, the board's value with
 * an external one; the chip cannot report it. Functions that convert read
 * the ranges (GEN_CTRL_REG) in the same hold of the bus. None of them
 * configures a pin or checks how it is configured: that is
 * GEN_CTRL_REG, ADC_CONFIG, DAC_CONFIG and the rest, by the register layer.
 *
 * read_adc_code: one conversion of channel, its 12-bit code. It writes
 * ADC_SEQ with the channel alone and then reads the conversion: the
 * read leaves ADC_SEQ with that channel, in place of any sequence there.
 *
 * read_adc: the same, in volts (code x range x vref / 4096).
 */
int ad5593r_read_adc_code(struct ad5593r *dev, unsigned channel,
			  unsigned *code);
int ad5593r_read_adc(struct ad5593r *dev, unsigned channel, float vref,
		     float *volts);

/*
 * set_dac: writes the DAC input register of channel with the code nearest
 * to volts in the DAC range the chip has; a value that does not encode
 * gives -ERANGE after the read of the range, with nothing written, and NaN
 * gives -EINVAL before it. It
 * does not check that the pin is a DAC. With ALL_DAC set the write goes to
 * every DAC pin; with LDAC_MODE at 01 the output does not move until
 * LDAC_MODE is written with 10.
 *
 * get_dac: the DAC input register of channel, in volts: what was last
 * written, which is not the output while a value waits for LDAC.
 */
int ad5593r_set_dac(struct ad5593r *dev, unsigned channel, float vref,
		    float volts);
int ad5593r_get_dac(struct ad5593r *dev, unsigned channel, float vref,
		    float *volts);

#ifdef __cplusplus
}
#endif

#endif
