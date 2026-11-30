/*
 * ad5710r - AD5710R, eight 16-bit DAC channels, each a current output
 * (IDAC, 0 to 50 mA) or a voltage output (VDAC, 0 to VREF or 0 to 2 x VREF),
 * with an internal 2.5 V reference and a monitor multiplexer, over the spi
 * library. Not yet tested on hardware.
 *
 * Two layers. The register layer follows the device contract shared by
 * every chip library (test/contract.c): the same functions, parameters and
 * descriptor fields, only the prefix changes. It holds the 47 documented
 * registers and is the tools' escape hatch: it rejects what makes no sense
 * but does not judge what is written. The functional layer talks about
 * channels, codes, volts and milliamps.
 *
 * The bus: SPI mode 0, MSB first, 8-bit words, one register per frame, chip
 * select low for the whole frame (one spi_xfer). SCLK up to 50 MHz for
 * writes but 25 MHz for reads (p8): the node's speed must suit reads. The
 * library does not set the mode or the speed: the application does
 * (spi_set_mode, the device tree), if the node needs it. A
 * frame is a 16-bit instruction (R/W, the device address of pins A1:A0,
 * the register address) and the data, 1 or 2 bytes. Several chips can
 * share one chip select, each with its own device address (0 to 3).
 * A register of two bytes is framed in the address order the chip has
 * (ADDR_ASCENSION, INTERFACE_CONFIG_A b5): every access to one first reads
 * INTERFACE_CONFIG_A, in the same hold of the handle. That read must look
 * valid (reserved b6, b[3:1] at 0, SDO_ENABLE at 1, table 18): if not, the
 * access gives -EIO and the word is not sent, because a word in the wrong
 * order writes half of it in the neighbouring register (SW_LDAC_TRIG_B
 * sits below INPUT_CH0). This is a check of the frame, not of how the
 * chip is configured. The library does not speak CRC: with CRC enabled
 * (INTERFACE_CONFIG_C) the chip ignores its writes. What a read gives with
 * SDO disabled (INTERFACE_CONFIG_A b4) is not described (P10).
 *
 * Model: the datasheet covers the AD5710R (16 bits) and the AD5711R (12
 * bits) with the same identity registers, so init cannot tell them apart.
 * This library is for the AD5710R. Codes are always 16 bits.
 *
 * Every function returns 0 or -errno; on error no output is written. An
 * error of spi reaches the caller unchanged. SPI has no acknowledge: a
 * write to a chip that is not there, or that ignores it, gives 0.
 *
 * Every write to the outputs can drive a real load: up to 50 mA per
 * channel. Nothing here writes unless its name says set_, load_ or reset,
 * or it is write_reg or update_reg.
 *
 * The library allocates nothing, opens nothing, has no mutex of its own
 * and never sleeps: it holds the handle (spi_lock) for each sequence.
 * Every function is safe from several threads on the same instance, and
 * works with the handle already held by the caller. ad5710r_init is like
 * open(): nothing else may use the instance while it runs.
 */
#ifndef DRIVERS_AD5710R_H
#define DRIVERS_AD5710R_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define AD5710R_VERSION_MAJOR 0
#define AD5710R_VERSION_MINOR 1
#define AD5710R_VERSION_PATCH 0

/* Channels OUT0 to OUT7. */
#define AD5710R_CHANNELS 8

/* Codes 0 to 0xFFFF, straight binary. */
#define AD5710R_CODE_MAX 0xffffu

/* Device addresses 0 to 3: pins A1:A0. */
#define AD5710R_ADDRESS_MAX 3u

/* Output type of a channel (CHN_VMODE_EN). */
#define AD5710R_IDAC 0u
#define AD5710R_VDAC 1u

/* VDAC range, shared by every channel (OUTPUT_CONTROL_0 RANGE). */
#define AD5710R_RANGE_VREF 0u		/* 0 to VREF */
#define AD5710R_RANGE_2VREF 1u		/* 0 to 2 x VREF */

/* Reference (REFERENCE_CONTROL_0 SEL). */
#define AD5710R_REF_EXTERNAL 0u	/* VREF pin is an input */
#define AD5710R_REF_INTERNAL 1u	/* 2.5 V, driven on the VREF pin */

/* What MUX_OUT shows (MUX_OUT_SELECT). */
#define AD5710R_MON_OFF 0u		/* powered down */
#define AD5710R_MON_VOLTAGE 1u		/* voltage of a channel */
#define AD5710R_MON_CURRENT 2u		/* current of a channel, through RSENSE */
#define AD5710R_MON_PVDD 3u		/* PVDD of a channel's group */
#define AD5710R_MON_TEMPERATURE 4u	/* die temperature */
#define AD5710R_MON_AGND 5u		/* tied to AGND */
#define AD5710R_MON_OTHER 0xffu	/* only from get_monitor: not in the list */

/* From spi.h. */
struct spi;

/*
 * One chip. The application declares it (Go: C.calloc) and ad5710r_init
 * fills it; the fields are read-only for the application. Without the magic
 * that init sets, every function gives -EINVAL.
 */
struct ad5710r {
	unsigned magic;
	struct spi *bus;
	unsigned address;	/* device address, 0 to 3 (pins A1:A0) */
	unsigned grade;		/* CHIP_GRADE[7:4], as init read it */
	unsigned revision;	/* CHIP_GRADE[3:0], as init read it */
};

/*
 * Register descriptor. Never built by the caller: it comes from
 * ad5710r_reg_at or ad5710r_reg_find. raw is the value of the register,
 * the byte or the 16-bit word (MSB << 8 | LSB).
 */
struct ad5710r_reg {
	const char *name;	/* datasheet name: "DAC_CH0" */
	const char *unit;	/* always "" */
	unsigned code;		/* address, the lower one for 2 bytes */
	unsigned size;		/* 1 or 2 */
	unsigned pages;		/* always 0: the chip has no pages */
	unsigned flags;		/* AD5710R_REG_* */
};

/*
 * Descriptor flags, with the same value in every chip library
 * (test/contract.c checks them). This chip uses R, W, FMT_RAW, LIVE,
 * EFFECT, DANGER and CLEARS; the others are defined because the contract
 * asks for them.
 *
 *   R, W         readable; writable (SW_LDAC_TRIG_A/B are write only)
 *   FMT_RAW      every register: bit fields and codes; a code needs the
 *                range, the reference and the type to mean volts or mA
 *   LIVE         changes without a write to it: status flags, DAC_CHn
 *                (the LDAC pin), STREAM_MODE (back to 0 when CS rises)
 *   EFFECT       writing it changes, or can change, an analog output (an
 *                OUTn pin, VREF, MUX_OUT and which chip drives it) or
 *                resets the chip
 *   DANGER       a tool writes it only with explicit confirmation: every
 *                EFFECT register, and those that change the framing (the
 *                address order, SDO, single instruction, CRC, the stream
 *                loop)
 *   CLEARS       writing it clears state: the status flags (write 1), a
 *                software reset
 */
#define AD5710R_REG_R 0x00000001u
#define AD5710R_REG_W 0x00000002u
#define AD5710R_REG_FMT_MASK 0x000000f0u
#define AD5710R_REG_FMT_RAW 0x00000000u
#define AD5710R_REG_FMT_SCALED 0x00000030u
#define AD5710R_REG_SIGNED 0x00000100u
#define AD5710R_REG_LIVE 0x00000200u
#define AD5710R_REG_EFFECT 0x00000400u
#define AD5710R_REG_DANGER 0x00000800u
#define AD5710R_REG_NVM 0x00001000u
#define AD5710R_REG_NVM_WRITE 0x00002000u
#define AD5710R_REG_SLOW 0x00004000u
#define AD5710R_REG_READ_EFFECT 0x00008000u
#define AD5710R_REG_CLEARS 0x00010000u
#define AD5710R_REG_CONTEXT 0x00080000u

/* "MAJOR.MINOR.PATCH+<commit>" */
const char *ad5710r_version(void);

/*
 * init: the chip at device address 0. init_address: at address 0 to 3, the
 * levels of pins A1:A0 (a chip ignores frames for another address).
 * Reads only, one byte per frame: CHIP_TYPE, PRODUCT_ID_L, PRODUCT_ID_H,
 * CHIP_GRADE, VENDOR_L, VENDOR_H. The vendor must be 0x0456, CHIP_TYPE[3:0]
 * 0x8 and the product 0x0008, as the datasheet gives them; the grade and
 * revision are kept. -ENODEV when what was read is not that: no chip at
 * this address, but also a chip that is there and cannot answer right
 * (SDO disabled, CRC enabled, within 167 us of a reset, chip select rising
 * between bytes, a word size other than 8 on the node). What is read in
 * each case is not described. The AD5711R has the same identity
 * (REGISTROS.md D3): it passes too.
 * dev changes only on success. Errors:
 *   -EINVAL  NULL dev or bus, address above 3
 *   -ENODEV  identity other than the AD5710R's
 *   else     the error of spi, unchanged
 */
int ad5710r_init(struct ad5710r *dev, struct spi *bus);
int ad5710r_init_address(struct ad5710r *dev, struct spi *bus,
			 unsigned address);

/*
 * Register map: 47 registers, one descriptor each; the unlisted addresses
 * are not in it. reg_count gives -EINVAL without an instance; reg_at and
 * reg_find give NULL when there is no such register. page is always 0.
 * A register of 2 bytes goes in one frame, in the address order of
 * INTERFACE_CONFIG_A, read first in the same hold of the handle.
 *
 * Errors of the register layer, before anything reaches the bus:
 *   -EINVAL  no instance, NULL pointer, a descriptor that is not from this
 *            library, page other than 0, update_reg val with bits outside
 *            mask
 *   -EACCES  read_reg or update_reg of a write-only register
 *            (SW_LDAC_TRIG_A, SW_LDAC_TRIG_B)
 *   -ERANGE  raw or mask above 0xFF (1 byte) or 0xFFFF (2 bytes)
 * On the bus, a register of 2 bytes gives -EIO, its word not sent, if the
 * read of INTERFACE_CONFIG_A before it does not look valid (see the top).
 * write_reg does not judge the value: the flags tell a tool what each
 * register does, and the tool decides. After a software reset (both reset
 * bits of INTERFACE_CONFIG_A in one write) the chip takes up to 167 us
 * before the next frame: the caller waits, with the handle held if needed.
 */
int ad5710r_reg_count(const struct ad5710r *dev);
const struct ad5710r_reg *ad5710r_reg_at(const struct ad5710r *dev, int index);
const struct ad5710r_reg *ad5710r_reg_find(const struct ad5710r *dev,
					   const char *name);
int ad5710r_read_reg(struct ad5710r *dev, const struct ad5710r_reg *reg,
		     int page, uint32_t *raw);
int ad5710r_write_reg(struct ad5710r *dev, const struct ad5710r_reg *reg,
		      int page, uint32_t raw);
/*
 * Read-modify-write with the handle held; always writes. val within mask.
 * On INTERFACE_STATUS_A and STATUS_CONTROL_0 (write 1 to clear) it writes
 * back every flag read as 1, so it clears flags outside mask too: to clear
 * some flags only, write_reg with just their bits. On INTERFACE_CONFIG_A,
 * if the reset bits ever read as 1 (REGISTROS.md P5), writing them back
 * resets the chip.
 */
int ad5710r_update_reg(struct ad5710r *dev, const struct ad5710r_reg *reg,
		       int page, uint32_t mask, uint32_t val);

/* --- functional layer ---------------------------------------------------- */

/*
 * channel is 0 to 7 (OUTn); 8 or more gives -EINVAL. Nothing here checks
 * how a channel is configured: a set_ validates its arguments and writes.
 */

/* The status flags. Each field is 0 or 1. Reading clears nothing. */
struct ad5710r_status {
	unsigned not_ready;		/* INTERFACE_STATUS_A b7 */
	unsigned clock_count_err;	/* b4: a frame not a multiple of 8 bits */
	unsigned crc_err;		/* b3 */
	unsigned partial_access_err;	/* b1: part of a 2-byte register */
	unsigned update_err;		/* STATUS_CONTROL_0 b3: DAC updates < 640 ns apart */
	unsigned reset_warning;		/* b2: a reset happened (1 after power-up) */
	unsigned interface_err;		/* b1: a flag of INTERFACE_STATUS_A is set */
};

/* read_status: INTERFACE_STATUS_A and STATUS_CONTROL_0, two frames. */
int ad5710r_read_status(struct ad5710r *dev, struct ad5710r_status *status);

/*
 * get_output_type / set_output_type: IDAC or VDAC (CHN_VMODE_EN, one bit
 * per channel; set_ reads and writes it in one hold of the handle).
 * The datasheet asks for DAC_CHn at 0 before every change between IDAC and
 * VDAC (p24); figure 56 (p25) asks for it only with the channel enabled
 * (REGISTROS.md D5). This function does not check it. Risk: an
 * enabled channel switches between a current and a voltage source on its
 * load.
 */
int ad5710r_get_output_type(struct ad5710r *dev, unsigned channel,
			    unsigned *type);
int ad5710r_set_output_type(struct ad5710r *dev, unsigned channel,
			    unsigned type);

/*
 * get_output_enable / set_output_enable: MODE_CH_n of
 * OUTPUT_OPERATING_MODE_0/1. enabled 1 is 00 (normal operation); 0 writes
 * 01 (power-down: high-Z as IDAC, 15 kohm to GND as VDAC). get_ gives 0 for
 * 01, 10 and 11. set_ reads and writes the register of four channels in
 * one hold of the handle. Figure 56 (p25) asks for DAC_CHn at 0 before an
 * IDAC channel is enabled or disabled; this function does not check it.
 * Risk: enabling drives the DAC register's code on the load at once, up
 * to 50 mA.
 */
int ad5710r_get_output_enable(struct ad5710r *dev, unsigned channel,
			      unsigned *enabled);
int ad5710r_set_output_enable(struct ad5710r *dev, unsigned channel,
			      unsigned enabled);

/*
 * get_vdac_range / set_vdac_range: RANGE of OUTPUT_CONTROL_0, the same for
 * every VDAC channel: AD5710R_RANGE_VREF or AD5710R_RANGE_2VREF. It does not
 * change the IDAC range (0 to 50 mA). set_ writes the register without
 * reading it (its other bits are read-only). Risk: every enabled VDAC
 * output doubles or halves at once.
 */
int ad5710r_get_vdac_range(struct ad5710r *dev, unsigned *range);
int ad5710r_set_vdac_range(struct ad5710r *dev, unsigned range);

/*
 * get_reference / set_reference: SEL of REFERENCE_CONTROL_0,
 * AD5710R_REF_EXTERNAL or AD5710R_REF_INTERNAL. set_ writes the register
 * without reading it. Risk: INTERNAL makes the VREF pin an output, which
 * fights an external reference wired to it; every output moves with the
 * reference.
 */
int ad5710r_get_reference(struct ad5710r *dev, unsigned *source);
int ad5710r_set_reference(struct ad5710r *dev, unsigned source);

/*
 * get_dac_code / set_dac_code: DAC_CHn, the code on the output. set_ is an
 * immediate update: the output moves after the last clock of the frame
 * (p28), if the channel is enabled. The chip flags UPDATE_ERR for two DAC
 * updates less than 640 ns apart. code above 0xFFFF: -ERANGE.
 * Risk: the output changes, up to 50 mA or the full VDAC range.
 */
int ad5710r_get_dac_code(struct ad5710r *dev, unsigned channel,
			 unsigned *code);
int ad5710r_set_dac_code(struct ad5710r *dev, unsigned channel,
			 unsigned code);

/*
 * get_input_code / set_input_code: INPUT_CHn, the staged code. It reaches
 * DAC_CHn on a falling edge of the LDAC pin (channels of HW_LDAC_EN_0) or a
 * software LDAC (load_dac, channels of SW_LDAC_EN_0). Risk: with the LDAC
 * pin held low, the input register is transparent (p28) and the output
 * moves at once.
 */
int ad5710r_get_input_code(struct ad5710r *dev, unsigned channel,
			   unsigned *code);
int ad5710r_set_input_code(struct ad5710r *dev, unsigned channel,
			   unsigned code);

/*
 * load_dac: the software LDAC, SLD_TRIG_A of SW_LDAC_TRIG_A written with 1:
 * every channel enabled in SW_LDAC_EN_0 (all, after reset) copies its input
 * register to its DAC register. Risk: those outputs change at once.
 */
int ad5710r_load_dac(struct ad5710r *dev);

/*
 * The codes in units, for a channel of the matching type; the type is not
 * read (a VDAC code on an IDAC channel is a current). vref is the voltage
 * on the VREF pin, above 0 and up to 5.5 V: 2.5 with the internal
 * reference, the board's value with an external one; the chip cannot
 * report it.
 *
 * get_dac_volts / set_dac_volts: VDAC, V = vref x code / 65536 x G, with
 * G 1 or 2 from the range, read in the same hold of the handle (p24
 * equation 3). set_ writes the nearest code; a value below 0 or that
 * rounds above 0xFFFF gives -ERANGE after reading the range, nothing
 * written; NaN gives -EINVAL. The top code is 65535/65536 of the range.
 * get_dac_milliamps / set_dac_milliamps: IDAC, I = code / 65536 x 50 mA
 * (p24 equation 2; REGISTROS.md D4). No range is read. Same rounding and
 * errors. Risks: those of set_dac_code.
 */
int ad5710r_get_dac_volts(struct ad5710r *dev, unsigned channel, float vref,
			  float *volts);
int ad5710r_set_dac_volts(struct ad5710r *dev, unsigned channel, float vref,
			  float volts);
int ad5710r_get_dac_milliamps(struct ad5710r *dev, unsigned channel,
			      float *milliamps);
int ad5710r_set_dac_milliamps(struct ad5710r *dev, unsigned channel,
			      float milliamps);

/*
 * get_monitor / set_monitor: what MUX_OUT shows (MUX_OUT_SELECT SEL, table
 * 10). source is AD5710R_MON_*; channel is the channel for VOLTAGE,
 * CURRENT and PVDD (PVDD0 for 0-3, PVDD1 for 4-7) and must be 0 for the
 * others. set_ first writes MUX_OUT_GROUP_SELECT with the instance's
 * device address: the chip ignores a write of MUX_OUT_SELECT whose group
 * is not its own address (p26). get_ gives AD5710R_MON_OTHER and channel 0
 * for a SEL outside the table. Risk: MUX_OUT drives what it is wired to,
 * and the datasheet gives a glitch of up to 1.3 mV on the VDAC outputs when
 * a channel is monitored (p7).
 */
int ad5710r_get_monitor(struct ad5710r *dev, unsigned *source,
			unsigned *channel);
int ad5710r_set_monitor(struct ad5710r *dev, unsigned source,
			unsigned channel);

/*
 * reset: the software reset, SW_RESET and RESET_SW in one write of
 * INTERFACE_CONFIG_A, with ADDR_ASCENSION and SDO_ENABLE as read; a read
 * that does not look valid (see the top) gives -EIO, nothing written. Every
 * other register goes back to its reset value: every channel powered down,
 * IDAC, code 0, external reference (p37). The chip needs 167 us before the
 * next frame; the caller waits. Risk: every output switches off at once.
 */
int ad5710r_reset(struct ad5710r *dev);

/* --- conversions, no bus -------------------------------------------------- */

/*
 * code_to_volts / volts_to_code: VDAC, V = vref x code / 65536 x G, G = 1
 * for AD5710R_RANGE_VREF and 2 for AD5710R_RANGE_2VREF. volts_to_code gives
 * the nearest code; below 0, or a code above 0xFFFF: -ERANGE. -EINVAL:
 * code above 0xFFFF, range other than 0 or 1, vref not above 0 or above
 * 5.5, NaN, NULL output.
 * code_to_milliamps / milliamps_to_code: IDAC, I = code / 65536 x 50 mA.
 * The same errors.
 */
int ad5710r_code_to_volts(unsigned code, float vref, unsigned range,
			  float *volts);
int ad5710r_volts_to_code(float volts, float vref, unsigned range,
			  unsigned *code);
int ad5710r_code_to_milliamps(unsigned code, float *milliamps);
int ad5710r_milliamps_to_code(float milliamps, unsigned *code);

/*
 * The voltage on MUX_OUT, as the application measures it, in units (p26):
 * monitor_to_celsius, the die temperature, (V - 0.434) / 1.774 mV + 25;
 * monitor_to_milliamps, the current of a channel, (PVDD - V) / RSENSE with
 * the nominal 1.84 ohm (+-10 %), pvdd the supply of that channel's group.
 * -EINVAL: NaN or infinite input, NULL output. -ERANGE: an input beyond
 * +-100 V.
 */
int ad5710r_monitor_to_celsius(float mux_volts, float *celsius);
int ad5710r_monitor_to_milliamps(float mux_volts, float pvdd_volts,
				 float *milliamps);

#ifdef __cplusplus
}
#endif

#endif
