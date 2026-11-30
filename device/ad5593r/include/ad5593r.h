/*
 * ad5593r - AD5593R, eight pins each configurable as analog input (ADC),
 * analog output (DAC) or digital pin (GPIO), with a temperature indicator,
 * over the i2c library.
 *
 * Two layers. The register layer follows the device contract shared by
 * every chip library (test/contract.c): the same functions, parameters and
 * descriptor fields, only the prefix changes. It holds the 14 control
 * registers and is the tools' escape hatch: it rejects what makes no sense
 * but does not judge what is written. The functional layer talks about
 * pins, volts, degrees and levels.
 *
 * A pin is a channel, 0 to 7 (I/On). In an 8-bit value, pin n is bit n.
 *
 * Every function returns 0 or -errno; on error no output is written. An
 * error of i2c reaches the caller unchanged (a NACK is -EREMOTEIO on the
 * DesignWare adapters, -EIO on the OpenCores ones). A word read from the
 * chip whose mark is not the one asked for gives -EBADMSG.
 *
 * Every transaction starts with the pointer byte: a write is pointer, MSB,
 * LSB; a read is the pointer, a repeated START and two bytes, MSB first.
 *
 * A pin that drives can be driving anything on a board: every write of the
 * function of a pin, a DAC or a digital output can move a real signal.
 *
 * The library allocates nothing, opens nothing, has no mutex of its own
 * and never sleeps: it holds the bus mutex (i2c_lock) for each sequence.
 * Every function is safe from several threads on the same instance, and
 * works with the bus already held by the caller. ad5593r_init is like
 * open(): nothing else may use the instance while it runs.
 */
#ifndef DRIVERS_AD5593R_H
#define DRIVERS_AD5593R_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define AD5593R_VERSION_MAJOR 0
#define AD5593R_VERSION_MINOR 2
#define AD5593R_VERSION_PATCH 1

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
 * EFFECT, DANGER and CLEARS (SW_RESET); the others are defined because the
 * contract asks for them.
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
 * b[14:12] = channel). The A0 pin chooses the address: 0x10 or 0x11. The
 * chip has no identity register, so the check is weak: another chip that
 * answers those patterns passes, and two AD5593R at the same address
 * answer together without notice. If a real chip did not return the mark
 * on a pin that is not a DAC (not yet measured), init would give -ENODEV.
 * dev changes only on success. Errors:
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
 * Functional layer. channel is 0 to 7 (I/On); 8 or more gives -EINVAL. vref
 * is the voltage of the reference, 1 to 5.5 V: 2.5 with the internal one,
 * the board's value with an external one; the chip cannot report it.
 * Functions that convert read the ranges (GEN_CTRL_REG) in the same hold of
 * the bus. Only set_function configures a pin, and no function checks how
 * a pin is configured.
 */

/*
 * The function of a pin (p22-p23, p26). The chip has one bit per pin in
 * seven registers; each function is a set of them:
 *
 *   PULLDOWN          PULLDWN_CONFIG: 85 kohm to GND, the state at reset
 *   ADC               ADC_CONFIG: analog input
 *   DAC               DAC_CONFIG: analog output
 *   DAC_ADC           ADC_CONFIG and DAC_CONFIG: a DAC that the ADC reads
 *   INPUT             GPIO_INPUT: digital input
 *   OUTPUT            GPIO_CONFIG: push-pull digital output
 *   OPEN_DRAIN        GPIO_CONFIG and GPIO_OPENDRAIN_CONFIG
 *   TRISTATE          IO_TS_CONFIG: three-state
 *   OUTPUT_INPUT      GPIO_CONFIG and GPIO_INPUT: an output whose level
 *                     read_lines reads
 *   OPEN_DRAIN_INPUT  the same, open drain
 *   OTHER             only from get_function: no pattern of the list
 */
#define AD5593R_FUNC_PULLDOWN 0u
#define AD5593R_FUNC_ADC 1u
#define AD5593R_FUNC_DAC 2u
#define AD5593R_FUNC_DAC_ADC 3u
#define AD5593R_FUNC_INPUT 4u
#define AD5593R_FUNC_OUTPUT 5u
#define AD5593R_FUNC_OPEN_DRAIN 6u
#define AD5593R_FUNC_TRISTATE 7u
#define AD5593R_FUNC_OUTPUT_INPUT 8u
#define AD5593R_FUNC_OPEN_DRAIN_INPUT 9u
#define AD5593R_FUNC_OTHER 0xffu

/*
 * get_function: reads the seven registers and gives the function whose
 * set is exactly the bits of the pin. OTHER when it is none: no bit
 * (not specified, REGISTROS.md D22) or bits left by the register layer
 * that no function has, where the pin takes the last one written (p23).
 */
int ad5593r_get_function(struct ad5593r *dev, unsigned channel,
			 unsigned *function);

/*
 * set_function: reads the seven registers, sets the pin's bit in each
 * register of function, in this order: GPIO_INPUT, ADC_CONFIG, DAC_CONFIG,
 * GPIO_OPENDRAIN_CONFIG, GPIO_CONFIG, PULLDWN_CONFIG, IO_TS_CONFIG; then
 * clears it in the others that had it, in the order GPIO_INPUT, ADC_CONFIG,
 * DAC_CONFIG, GPIO_CONFIG, GPIO_OPENDRAIN_CONFIG, PULLDWN_CONFIG,
 * IO_TS_CONFIG. function OTHER or unknown: -EINVAL. With IO_LOCK set the
 * chip ignores the writes without error.
 * A DAC drives at once the code of its DAC register: write it first with
 * set_dac. An output drives at once its GPIO_OUTPUT bit.
 * Going to or from open drain, no step in between leaves GPIO_CONFIG without
 * GPIO_OPENDRAIN_CONFIG. p41 asks for the pin to be an output already; one
 * real AD5593R read back the open drain bit written before (one pin). That
 * the chip applies it when the pin becomes an output is not measured: if
 * not, the pin is push-pull from the write of GPIO_CONFIG.
 * Going to open drain, the open drain bit is written while the pin is still
 * DAC, ADC, input, pull-down or three-state; going from it, it stays set
 * until the last write. Its effect on a pin that is not an output is not
 * specified (p41) and not measured.
 * Each register written goes back with the other pins' bits as read: the
 * datasheet does not say whether rewriting the bit of a pin that has two
 * functions (DAC_ADC, OUTPUT_INPUT) changes which one leads; not measured.
 */
int ad5593r_set_function(struct ad5593r *dev, unsigned channel,
			 unsigned function);

/*
 * read_adc_code: one conversion of channel, its 12-bit code. It writes
 * ADC_SEQ with the channel alone and then reads the conversion: the
 * read leaves ADC_SEQ with that channel, in place of any sequence there.
 * The datasheet reads a DAC back only with no sequence running (p24): what
 * get_dac or ad5593r_init give in that state is not yet measured.
 *
 * read_adc: the same, in volts (code x range x vref / 4096).
 */
int ad5593r_read_adc_code(struct ad5593r *dev, unsigned channel,
			  unsigned *code);
int ad5593r_read_adc(struct ad5593r *dev, unsigned channel, float vref,
		     float *volts);

/*
 * read_temperature: the temperature indicator, in degrees C, with the
 * formula of p19 for the ADC range. Like read_adc, it leaves ADC_SEQ with
 * TEMP alone, with the same unknown for a DAC readback. Without the ADC
 * buffer (ADC_BUF_EN 0) the datasheet gives 20 us for this conversion: if
 * they count from the start of the read, that is more than a 400 kHz bus
 * leaves before the first data bit. Not yet measured (REGISTROS.md D6,
 * D21).
 */
int ad5593r_read_temperature(struct ad5593r *dev, float vref, float *celsius);

/*
 * set_dac: writes the DAC input register of channel with the code nearest
 * to volts in the DAC range the chip has; a value that does not encode
 * gives -ERANGE after the read of the range, with nothing written, and NaN
 * gives -EINVAL before it. With ALL_DAC set the write goes to every DAC
 * pin; with LDAC_MODE at 01 the output does not move until LDAC_MODE is
 * written with 10.
 *
 * get_dac: the DAC input register of channel, in volts: what was last
 * written, which is not the output while a value waits for LDAC.
 */
int ad5593r_set_dac(struct ad5593r *dev, unsigned channel, float vref,
		    float volts);
int ad5593r_get_dac(struct ad5593r *dev, unsigned channel, float vref,
		    float *volts);

/*
 * read_lines: the level of the digital inputs, pin n in bit n (the LSB of
 * the GPIO readback, pointer 0x60). Only the bits of INPUT, OUTPUT_INPUT
 * and OPEN_DRAIN_INPUT pins mean something; the others are not specified.
 */
int ad5593r_read_lines(struct ad5593r *dev, unsigned *levels);

/*
 * set_lines: writes GPIO_OUTPUT with levels, without reading anything
 * first: every output takes its bit, so the caller builds the whole value.
 * The chip ignores the bits of pins that are not outputs (p26). levels
 * above 0xFF: -ERANGE, nothing written.
 */
int ad5593r_set_lines(struct ad5593r *dev, unsigned levels);

#ifdef __cplusplus
}
#endif

#endif
