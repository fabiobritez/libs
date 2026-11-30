/*
 * emc2305 - EMC2305 fan controller (five PWM fans with tachometer), over
 * the i2c library.
 *
 * Two layers. The register layer follows the device contract shared by
 * every chip library (test/contract.c): the same functions, parameters and
 * descriptor fields, only the prefix changes. It is the tools' escape
 * hatch: it rejects what makes no sense but does not judge what is
 * written. The functional layer talks about fans, drive and RPM.
 *
 * Every function returns 0 or -errno; on error no output is written. An
 * error of i2c reaches the caller unchanged: a NACK is -EREMOTEIO or -EIO
 * depending on the adapter. No transaction carries a PEC: the datasheet
 * does not give one, and an extra byte would be the next register.
 *
 * Every transaction names its register and reads or writes exactly the
 * bytes of that register. A 13-bit value (tachometer reading, tachometer
 * target, drive fail band) is read with one 2-byte read and written with
 * one 3-byte write: the reading high byte first, as the chip's read
 * interlock needs; the target low byte first, so that the high byte, which
 * applies it, goes last.
 *
 * The library allocates nothing, opens nothing, has no mutex of its own
 * and never sleeps: it holds the bus mutex (i2c_lock) for each sequence.
 * Every function is safe from several threads on the same instance, and
 * works with the bus already held by the caller. emc2305_init is like
 * open(): nothing else may use the instance while it runs.
 *
 * Any access to the chip restarts its watchdog when it runs continuously
 * (WD_EN): four seconds without one, and every fan goes to full drive.
 */
#ifndef DRIVERS_EMC2305_H
#define DRIVERS_EMC2305_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define EMC2305_VERSION_MAJOR 0
#define EMC2305_VERSION_MINOR 1
#define EMC2305_VERSION_PATCH 1

/* Fans are numbered 1 to 5, as in the datasheet (PWM1, Fan 1 Setting). */
#define EMC2305_FANS 5

/* From i2c.h. */
struct i2c;

/*
 * One chip. The application declares it (Go: C.calloc) and emc2305_init
 * fills it; the fields are read-only for the application. Without the magic
 * that emc2305_init sets, every function gives -EINVAL.
 */
struct emc2305 {
	unsigned magic;
	struct i2c *bus;
	unsigned addr;		/* 7-bit address */
};

/*
 * Register descriptor. Never built by the caller: it comes from
 * emc2305_reg_at or emc2305_reg_find. A 13-bit value is one descriptor of
 * size 2 whose code is the even address of its pair; raw is high byte << 8
 * | low byte, whatever the order on the bus: the count is raw >> 3.
 */
struct emc2305_reg {
	const char *name;	/* from the datasheet name: "TACH_1_READING" */
	const char *unit;	/* "%", "RPM" or "" */
	unsigned code;		/* register address */
	unsigned size;		/* 1 or 2 bytes */
	unsigned pages;		/* always 0: the chip has no pages */
	unsigned flags;		/* EMC2305_REG_* */
};

/*
 * Descriptor flags, with the same value in every chip library
 * (test/contract.c checks them).
 *
 *   R, W         readable; writable
 *   FMT_*        value format: RAW (bit field or raw count, no decode),
 *                SCALED (drive: code * 100 / 255, in %), and the format of
 *                this chip, in a code the contract leaves to each chip:
 *                TACH (a tachometer count as RPM, see read_value)
 *   SIGNED, NVM, NVM_WRITE, SLOW, CLEARS
 *                common flags no register of this chip has
 *   LIVE         changes by itself: a measurement, a status, the drive
 *                while the speed algorithm or the watchdog runs, and
 *                Configuration (an alert response read sets MASK)
 *   EFFECT       writing it changes a fan's drive or speed, a pin, or when
 *                /ALERT asserts
 *   DANGER       a tool writes it only with explicit confirmation: it
 *                changes a pin's drive (polarity, push-pull, CLK as an
 *                output), the control mode, the watchdog, or locks
 *                registers until a power cycle
 *   READ_EFFECT  reading it changes the chip's state: the status registers
 *                clear when read
 *   CONTEXT      its conversion needs another register: only read_value
 *                and write_value convert it; decode and encode give
 *                -EOPNOTSUPP
 */
#define EMC2305_REG_R 0x00000001u
#define EMC2305_REG_W 0x00000002u
#define EMC2305_REG_FMT_MASK 0x000000f0u
#define EMC2305_REG_FMT_RAW 0x00000000u
#define EMC2305_REG_FMT_SCALED 0x00000030u
#define EMC2305_REG_FMT_TACH 0x00000040u
#define EMC2305_REG_SIGNED 0x00000100u
#define EMC2305_REG_LIVE 0x00000200u
#define EMC2305_REG_EFFECT 0x00000400u
#define EMC2305_REG_DANGER 0x00000800u
#define EMC2305_REG_NVM 0x00001000u
#define EMC2305_REG_NVM_WRITE 0x00002000u
#define EMC2305_REG_SLOW 0x00004000u
#define EMC2305_REG_READ_EFFECT 0x00008000u
#define EMC2305_REG_CLEARS 0x00010000u
#define EMC2305_REG_CONTEXT 0x00080000u

/* "MAJOR.MINOR.PATCH+<commit>" */
const char *emc2305_version(void);

/*
 * Identifies the chip at addr with two byte reads, Manufacturer ID (0xFE,
 * 0x5D) and Product ID (0xFD, 0x34): it writes nothing. dev changes only
 * on success. Errors:
 *   -ENODEV  a chip answered with another Manufacturer ID or Product ID
 *            (an EMC2301, EMC2302 or EMC2303 too)
 *   -EINVAL  the alert response address (0x0C): reading it with /ALERT
 *            low sets MASK
 *   else     the error of the bus, unchanged: a NACK if nothing answers
 */
int emc2305_init(struct emc2305 *dev, struct i2c *bus, unsigned addr);

/*
 * Register map: 75 entries, one per value (15 of 2 bytes, 60 of 1).
 * reg_count gives -EINVAL without an instance; reg_at and reg_find give
 * NULL when there is no such register. page is always 0.
 *
 * Reading a EMC2305_REG_READ_EFFECT register (0x24 to 0x27, the status
 * registers) clears its bits for every reader. The register layer reads
 * them when asked: the tool decides by the flag.
 *
 * Errors of the register layer, before anything reaches the bus:
 *   -EINVAL      no instance, NULL pointer, a descriptor that is not from
 *                this library, page other than 0, update_reg val with bits
 *                outside mask, NaN
 *   -EOPNOTSUPP  decode or encode of a register without a physical format,
 *                or with CONTEXT; read_value or write_value of one without
 *                a physical format
 *   -EACCES      write of a register that is not writable
 *   -ERANGE      raw (or mask) does not fit in size; a value out of range
 * write_reg does not judge the value: the flags tell a tool what each
 * register does, and the tool decides.
 */
int emc2305_reg_count(const struct emc2305 *dev);
const struct emc2305_reg *emc2305_reg_at(const struct emc2305 *dev,
					 int index);
const struct emc2305_reg *emc2305_reg_find(const struct emc2305 *dev,
					   const char *name);
int emc2305_read_reg(struct emc2305 *dev, const struct emc2305_reg *reg,
		     int page, uint32_t *raw);
int emc2305_write_reg(struct emc2305 *dev, const struct emc2305_reg *reg,
		      int page, uint32_t raw);
/* Read-modify-write with the bus held; always writes. val within mask. */
int emc2305_update_reg(struct emc2305 *dev, const struct emc2305_reg *reg,
		       int page, uint32_t mask, uint32_t val);

/*
 * Physical values, in the unit of the descriptor.
 *
 * Drive (Fan n Setting, Fan n Minimum Drive): code * 100 / 255 %. Decoding
 * is exact to the float; encoding rounds to the nearest code and takes up
 * to half a code past each end.
 *
 * Tachometer (TACH n Reading, TACH n Target) are CONTEXT: read_value and
 * write_value read RNG of Fan n Configuration 1 in the same hold of the bus
 * and convert with equation 4-3 of the datasheet, RPM = 3932160 * m /
 * count, which assumes EDG is set for the fan's poles (the datasheet's
 * table 4-7). With another fan, emc2305_read_rpm takes the poles. A value
 * with its high byte at 0xFF (counts 8160 to 8191) reads as 0 RPM, in a
 * reading and in a target. This is the library's rule, not the datasheet's:
 * a channel with no fan read 0xFFF0 (count 8190) on one real chip; "set the
 * TACH Target Register to FFh" turns the fan off and does not say which
 * byte; and these counts are 480 to 482 RPM times m (equation 4-3), below the
 * minimum of every range. 0 RPM is written as 0xFFF8 (8191, the reset value). A count
 * of 0 gives -ERANGE; so does a speed whose count would not fit, or would
 * fall in 8160 to 8190. Nothing is kept in the instance.
 */
int emc2305_decode(const struct emc2305 *dev, const struct emc2305_reg *reg,
		   uint32_t raw, float *val);
int emc2305_encode(const struct emc2305 *dev, const struct emc2305_reg *reg,
		   float val, uint32_t *raw);
int emc2305_read_value(struct emc2305 *dev, const struct emc2305_reg *reg,
		       int page, float *val);
int emc2305_write_value(struct emc2305 *dev, const struct emc2305_reg *reg,
			int page, float val);

/*
 * Functional layer. fan is 1 to 5. poles is the number of poles of the fan
 * (1 to 4, the datasheet's table 4-7), which the chip cannot know. RPM
 * follows equation 4-2: (n - 1) * m * 32768 * 60 / (poles * count), with n
 * the edges (EDG) and m the range multiplier (RNG) read from Fan n
 * Configuration 1 in the same hold of the bus. The internal oscillator is
 * taken as 32.768 kHz too.
 */

/*
 * read_rpm: the speed the tachometer measures, from TACH n Reading. 0 when
 * the high byte is 0xFF, counts 8160 to 8191 (a channel with no fan and,
 * presumably, a fan slower than the minimum of the range); -ERANGE for a count of 0.
 */
int emc2305_read_rpm(struct emc2305 *dev, unsigned fan, unsigned poles,
		     float *rpm);

/*
 * get_drive: Fan n Setting in %, 0 to 100 (code * 100 / 255, equation
 * 4-1). The datasheet says it shows the drive the chip applies now, in any
 * mode: the algorithm's with the speed algorithm on, the step reached
 * during a ramp, and, by its description of the watchdog, full drive after
 * it expires. With the PWM polarity inverted, the duty cycle on the pin is
 * 100 minus it.
 */
int emc2305_get_drive(struct emc2305 *dev, unsigned fan, float *percent);

/*
 * set_drive: writes Fan n Setting, percent 0 to 100 rounded to the
 * nearest of 256 codes. It changes the fan's drive in direct mode (through the ramp
 * if ENRC is on; from 0, through the spin-up); with the speed algorithm on
 * (ENAG), the chip ignores it. It also disarms the power-up watchdog.
 */
int emc2305_set_drive(struct emc2305 *dev, unsigned fan, float percent);

/*
 * get_target_rpm / set_target_rpm: TACH n Target, the speed the algorithm
 * holds, converted as read_rpm: a target with its high byte at 0xFF reads
 * as 0 RPM (off, see the values above); 0 RPM is written as 0xFFF8, which
 * turns the fan off with the algorithm on.
 * set_target_rpm changes the fan's speed when the algorithm is on (from 0,
 * through the spin-up) and only stores it when it is off; the chip ignores
 * a target slower than Valid TACH Count. Enabling the algorithm is in the
 * register layer (ENAG, bit 7 of Fan n Configuration 1).
 */
int emc2305_get_target_rpm(struct emc2305 *dev, unsigned fan, unsigned poles,
			   float *rpm);
int emc2305_set_target_rpm(struct emc2305 *dev, unsigned fan, unsigned poles,
			   float rpm);

/*
 * Fault status. Each mask has bit n - 1 for fan n. drive_fail is only
 * reported with the speed algorithm on.
 */
struct emc2305_status {
	unsigned watchdog;	/* 1: the watchdog expired (fans at full drive) */
	unsigned stall;		/* Fan Stall Status: count above Valid TACH Count */
	unsigned spin_up;	/* Fan Spin Status: the spin-up did not start it */
	unsigned drive_fail;	/* Drive Fail Status: target out of reach */
};

/*
 * read_status: Fan Status, Fan Stall, Fan Spin and Drive Fail Status (0x24
 * to 0x27) in one 4-byte read. Reading clears them for every reader of the
 * chip; a fault that lasts stays set.
 */
int emc2305_read_status(struct emc2305 *dev, struct emc2305_status *status);

#ifdef __cplusplus
}
#endif

#endif
