/*
 * si5351 - Si5351A/B/C clock generator (10-MSOP and 20-QFN), over the i2c
 * library. The 16-QFN has another register map and is not supported.
 *
 * Two layers. The register layer follows the device contract shared by
 * every chip library (test/contract.c): the same functions, parameters and
 * descriptor fields, only the prefix changes. It is the tools' escape
 * hatch: it rejects what makes no sense but does not judge what is
 * written. The functional layer talks about status, outputs, PLLs and
 * frequencies.
 *
 * Every function returns 0 or -errno; on error no output is written. An
 * error of i2c reaches the caller unchanged: a NACK is -EREMOTEIO or -EIO
 * depending on the adapter.
 *
 * The chip does not know the frequency of its crystal or of CLKIN: every
 * frequency function takes them (struct si5351_ref). Frequencies are in
 * Hz, as float: 24 bits of mantissa, so a frequency is exact to 1 Hz up to
 * 16.7 MHz, to 16 Hz at 200 MHz, and to 64 Hz for a VCO of 600-900 MHz.
 * Divider arithmetic is done in integers and double, without libm.
 *
 * Almost every writable register changes a clock that may feed the whole
 * board. Nothing here writes unless its name says set_ or reset_, or it is
 * write_reg or update_reg.
 *
 * The library allocates nothing, opens nothing, has no mutex of its own
 * and never sleeps: it holds the bus mutex (i2c_lock) for each sequence.
 * Every function is safe from several threads on the same instance, and
 * works with the bus already held by the caller. si5351_init is like
 * open(): nothing else may use the instance while it runs.
 */
#ifndef DRIVERS_SI5351_H
#define DRIVERS_SI5351_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SI5351_VERSION_MAJOR 0
#define SI5351_VERSION_MINOR 1
#define SI5351_VERSION_PATCH 0

/* Outputs CLK0 to CLK7 (a 10-MSOP has only CLK0 to CLK2). */
#define SI5351_OUTPUTS 8

/* The two PLLs. On the Si5351B, PLLB is the VCXO. */
#define SI5351_PLLS 2
#define SI5351_PLL_A 0u
#define SI5351_PLL_B 1u

/* From i2c.h. */
struct i2c;

/*
 * One chip. The application declares it (Go: C.calloc) and si5351_init
 * fills it; the fields are read-only for the application. Without the magic
 * that si5351_init sets, every function gives -EINVAL.
 */
struct si5351 {
	unsigned magic;
	struct i2c *bus;
	unsigned addr;		/* 7-bit address */
};

/*
 * Register descriptor. Never built by the caller: it comes from
 * si5351_reg_at or si5351_reg_find. One per documented register, all of
 * one byte.
 */
struct si5351_reg {
	const char *name;	/* "CLK0_CONTROL", "MSNA_P3_15_8" */
	const char *unit;	/* always "" */
	unsigned code;		/* register number, 0 to 187 */
	unsigned size;		/* always 1 */
	unsigned pages;		/* always 0: the chip has no pages */
	unsigned flags;		/* SI5351_REG_* */
};

/*
 * Descriptor flags, with the same value in every chip library
 * (test/contract.c checks them).
 *
 *   R, W         readable; writable
 *   FMT_RAW      every register: bit fields and parts of divider
 *                parameters, no physical value of its own
 *   FMT_SCALED, SIGNED, NVM, NVM_WRITE, SLOW, READ_EFFECT, CONTEXT
 *                common flags no register of this chip has
 *   LIVE         changes by itself: Device Status, the sticky bits, the
 *                self-clearing PLL resets
 *   EFFECT       writing it changes a clock, an output, a PLL or the INTR pin
 *   DANGER       a tool writes it only with explicit confirmation: it
 *                changes, stops or resets a clock that may feed the board
 *   CLEARS       writing it clears state: the sticky bits (writing a 0)
 */
#define SI5351_REG_R 0x00000001u
#define SI5351_REG_W 0x00000002u
#define SI5351_REG_FMT_MASK 0x000000f0u
#define SI5351_REG_FMT_RAW 0x00000000u
#define SI5351_REG_FMT_SCALED 0x00000030u
#define SI5351_REG_SIGNED 0x00000100u
#define SI5351_REG_LIVE 0x00000200u
#define SI5351_REG_EFFECT 0x00000400u
#define SI5351_REG_DANGER 0x00000800u
#define SI5351_REG_NVM 0x00001000u
#define SI5351_REG_NVM_WRITE 0x00002000u
#define SI5351_REG_SLOW 0x00004000u
#define SI5351_REG_READ_EFFECT 0x00008000u
#define SI5351_REG_CLEARS 0x00010000u
#define SI5351_REG_CONTEXT 0x00080000u

/* "MAJOR.MINOR.PATCH+<commit>" */
const char *si5351_version(void);

/*
 * The chip has no identification register: init cannot tell a Si5351
 * from another device, so it never gives -ENODEV. It reads Device Status
 * (register 0) once, one byte, and writes nothing: it only checks that
 * something answers at addr and, if it is a Si5351, has finished loading
 * its NVM. dev changes only on success. Errors:
 *   -EAGAIN  SYS_INIT is 1: the chip is still loading its NVM; try again
 *   -EINVAL  NULL pointer
 *   else     the error of the bus, unchanged: a NACK if nothing answers
 */
int si5351_init(struct si5351 *dev, struct i2c *bus, unsigned addr);

/*
 * Register map: 108 registers, one descriptor each, all of 1 byte; the
 * reserved and unlisted addresses are not in it. reg_count gives -EINVAL
 * without an instance; reg_at and reg_find give NULL when there is no such
 * register. page is always 0.
 *
 * Errors of the register layer, before anything reaches the bus:
 *   -EINVAL  no instance, NULL pointer, a descriptor that is not from this
 *            library, page other than 0, update_reg val with bits outside
 *            mask
 *   -ERANGE  raw (or mask) above 0xFF
 * write_reg does not judge the value: the flags tell a tool what each
 * register does, and the tool decides. There is no values level: no
 * register holds a physical value by itself (frequencies need the
 * reference and several registers: the functional layer).
 */
int si5351_reg_count(const struct si5351 *dev);
const struct si5351_reg *si5351_reg_at(const struct si5351 *dev, int index);
const struct si5351_reg *si5351_reg_find(const struct si5351 *dev,
					 const char *name);
int si5351_read_reg(struct si5351 *dev, const struct si5351_reg *reg,
		    int page, uint32_t *raw);
int si5351_write_reg(struct si5351 *dev, const struct si5351_reg *reg,
		     int page, uint32_t raw);
/* Read-modify-write with the bus held; always writes. val within mask. */
int si5351_update_reg(struct si5351 *dev, const struct si5351_reg *reg,
		      int page, uint32_t mask, uint32_t val);

/* --- functional layer ---------------------------------------------------- */

/* Device Status (register 0). Each field is 0 or 1, but revid. */
struct si5351_status {
	unsigned sys_init;	/* 1: still loading the NVM, not operational */
	unsigned lol_a;		/* 1: PLLA not locked */
	unsigned lol_b;		/* 1: PLLB not locked (Si5351A/C) */
	unsigned los_clkin;	/* 1: loss of signal on CLKIN (Si5351C) */
	unsigned los_xtal;	/* 1: loss of signal of the crystal */
	unsigned revid;		/* REVID[1:0] */
};

/* read_status: one read of register 0. Reading has no effect. */
int si5351_read_status(struct si5351 *dev, struct si5351_status *status);

/*
 * get_output_enable / set_output_enable: CLKx_OEB of register 3 for clk 0
 * to 7; enabled is 1 (OEB bit 0) or 0. This is the register only: the OEB
 * pin (register 9), CLKx_PDN and a disable state of "never disabled" also
 * decide what the pin does.
 * set_output_enable reads and writes register 3 in one hold of the bus.
 * Risk: disabling stops a clock that may feed other chips.
 */
int si5351_get_output_enable(struct si5351 *dev, unsigned clk,
			     unsigned *enabled);
int si5351_set_output_enable(struct si5351 *dev, unsigned clk,
			     unsigned enabled);

/*
 * The frequencies of the chip's references, which it cannot know. 0 means
 * absent: a frequency that needs it gives -ENODATA. clkin_hz is the
 * frequency on the CLKIN pin, before CLKIN_DIV (Si5351C).
 */
struct si5351_ref {
	float xtal_hz;
	float clkin_hz;
};

/*
 * get_pll_freq: the VCO frequency of PLL A or B, fREF * (a + b/c), from
 * PLL Input Source (crystal, or CLKIN / CLKIN_DIV) and the feedback divider
 * (registers 15 to 41), read in one 78-byte read of registers 15 to 92.
 * -ERANGE if P3 is 0. On a Si5351B, PLLB is the VCXO: its nominal
 * frequency, the one with VC centred.
 */
int si5351_get_pll_freq(struct si5351 *dev, unsigned pll,
			const struct si5351_ref *ref, float *hz);

/*
 * set_pll_freq: writes the feedback divider of the PLL (8 registers in one
 * write) so that its VCO is hz, 600 to 900 MHz, with a + b/c from 15 to 90
 * and c up to 1048575; the reference is the one PLL Input Source selects
 * (read first, as the arithmetic needs it). With a fractional or odd
 * divider it first clears FBx_INT (registers 22, 23), which an even integer
 * leaves as it is. -ERANGE out of those ranges.
 * If the divider write fails after FBx_INT was cleared, the PLL is left in
 * fractional mode with its old divider (a valid state).
 * On a Si5351B, PLLB is the VCXO, whose c must be 10^6 (AN619 p3, p9): this
 * function picks its own c and cannot know the variant; do not use it on
 * the VCXO.
 * Risk: every output of that PLL changes. The datasheet's loading
 * procedure resets the PLLs after writing the dividers: si5351_reset_pll,
 * a separate call.
 */
int si5351_set_pll_freq(struct si5351 *dev, unsigned pll,
			const struct si5351_ref *ref, float hz);

/*
 * reset_pll: writes 1 to PLLA_RST or PLLB_RST (register 177, self
 * clearing), keeping the reserved bits as read. Risk: the outputs of that
 * PLL stop or jump until it locks again.
 */
int si5351_reset_pll(struct si5351 *dev, unsigned pll);

/*
 * get_output_freq: the frequency of CLKx, clk 0 to 7, from its source
 * (CLKx_SRC: the crystal, CLKIN, Multisynth 0 or 4, or its own Multisynth
 * through the PLL MSx_SRC selects) and its divider Rx, all from one 78-byte
 * read of registers 15 to 92. The frequency the configuration gives, also
 * for an output that is disabled or powered down. CLKIN as a source is
 * taken without CLKIN_DIV (REGISTROS.md D9). -ERANGE for a configuration
 * the datasheet calls reserved or invalid (CLKx_SRC 10 on CLK0 or CLK4,
 * DIVBY4 01 or 10, P3 0, a Multisynth 6 or 7 divider that is not even and
 * at least 6).
 */
int si5351_get_output_freq(struct si5351 *dev, unsigned clk,
			   const struct si5351_ref *ref, float *hz);

/*
 * set_output_freq: writes Multisynth x and Rx so that output x, fed by its
 * own Multisynth from the PLL that MSx_SRC selects (read first, with that
 * PLL's frequency), is hz, 2.5 kHz to 200 MHz. Rx is the smallest that
 * brings the Multisynth divider within range: 4 (with DIVBY4), 6, 8 or
 * 8 + 1/1048575 to 2048 for CLK0-5; an even integer from 6 to 254 for
 * CLK6-7. MSx_INT (CLK0-5) is set for 4, cleared for a fractional or odd
 * divider, and left as it is for another even integer; it is cleared
 * before writing the divider and set after it. -ERANGE if no divider gives
 * hz from that VCO (or the VCO is out of 600-900 MHz).
 * On a failed transfer midway: CLK0-5, a clear MSx_INT may stay written
 * with the old divider, or for divide by 4 the new divider may stay with
 * MSx_INT as it was; CLK6-7, the new Multisynth divider may stay with the
 * old R6/R7.
 * It does not touch CLKx_SRC, MSx_SRC, CLKx_PDN nor the enable: the output
 * shows the new frequency when CLKx_SRC selects its own Multisynth.
 * Risk: that output changes frequency.
 */
int si5351_set_output_freq(struct si5351 *dev, unsigned clk,
			   const struct si5351_ref *ref, float hz);

#ifdef __cplusplus
}
#endif

#endif
