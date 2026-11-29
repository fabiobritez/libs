/*
 * pmbus - PMBus transport over the i2c library.
 *
 * Every function returns 0 or -errno. An error from i2c (and so from the
 * kernel) reaches the caller unchanged, and on error no output is written.
 * The library keeps no state: no globals, no allocation, no page cache.
 */
#ifndef DRIVERS_PMBUS_H
#define DRIVERS_PMBUS_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PMBUS_VERSION_MAJOR 0
#define PMBUS_VERSION_MINOR 1
#define PMBUS_VERSION_PATCH 0

/* Flags. PMBUS_PEC: append a PEC byte to writes, read and check it on reads. */
#define PMBUS_PEC 0x1

/* Page argument: do not write PAGE (the command is not paged). */
#define PMBUS_NO_PAGE (-1)

/* From i2c.h. */
struct i2c;

/* "MAJOR.MINOR.PATCH+<commit>" */
const char *pmbus_version(void);

/*
 * Bus functions. Arguments: bus, 7-bit address (0x08 to 0x77), flags, page,
 * command, data.
 *
 * page is PMBUS_NO_PAGE or 0 to 0xFE; 0xFF (all pages) only for the write
 * functions. With a page, the call holds the bus, writes PAGE (with PEC if
 * the flags ask for it), does the operation and releases the bus. If the
 * PAGE write fails, the operation is not done and that error is returned.
 *
 * Invalid arguments give -EINVAL and nothing reaches the bus. A bad PEC on
 * a read gives -EBADMSG. Words go LSB first.
 *
 * A chip that requires PEC (LTC2975 pec_en = 1) ignores, without an error,
 * a PAGE write without PEC: the operation that follows then gets the data
 * of another page. Drivers pass PMBUS_PEC always.
 */
int pmbus_read_byte(struct i2c *bus, unsigned addr, unsigned flags, int page,
		    uint8_t cmd, uint8_t *val);
int pmbus_write_byte(struct i2c *bus, unsigned addr, unsigned flags, int page,
		     uint8_t cmd, uint8_t val);
int pmbus_read_word(struct i2c *bus, unsigned addr, unsigned flags, int page,
		    uint8_t cmd, uint16_t *val);
int pmbus_write_word(struct i2c *bus, unsigned addr, unsigned flags, int page,
		     uint8_t cmd, uint16_t val);
int pmbus_send_byte(struct i2c *bus, unsigned addr, unsigned flags, int page,
		    uint8_t cmd);

/*
 * Block read: reads the count, max data bytes (1 <= max <= 255) and, with
 * PMBUS_PEC, one more byte, in one transfer. The PEC is the byte right
 * after the count data bytes. -EMSGSIZE if the count is above max. Pass the
 * exact size of the block when it is known: reading past the end of a
 * block is a communication fault in PMBus.
 */
int pmbus_read_block(struct i2c *bus, unsigned addr, unsigned flags, int page,
		     uint8_t cmd, uint8_t *buf, size_t max, size_t *len);

/*
 * Reads cmd until (byte & mask) == value: 0 when it does, -EBUSY if it has
 * not after timeout_ms (CLOCK_MONOTONIC). It always reads at least once. A
 * failed read ends the wait and returns its error. value must be within
 * mask. With a page, every read writes PAGE first; a busy LTC2975 NACKs
 * that write, so a paged poll fails at once: poll MFR_COMMON with
 * PMBUS_NO_PAGE. It does not hold the bus between reads: to wait with the
 * bus held, wrap it in i2c_lock/i2c_unlock.
 */
int pmbus_poll_byte(struct i2c *bus, unsigned addr, unsigned flags, int page,
		    uint8_t cmd, uint8_t mask, uint8_t value,
		    unsigned timeout_ms);

/*
 * CRC-8, polynomial 0x07, no reflection, no final XOR: the SMBus PEC.
 * Start with crc = 0; feed the result back to continue. buf may be NULL
 * only when len is 0.
 */
uint8_t pmbus_crc8(uint8_t crc, const uint8_t *buf, size_t len);

/*
 * LINEAR11: 5-bit signed exponent, 11-bit signed mantissa. Decoding is
 * exact. Encoding rounds to nearest (ties to even) with the smallest
 * exponent whose mantissa fits; -ERANGE if the value does not fit, -EINVAL
 * for NaN or a NULL output.
 */
int pmbus_l11_decode(uint16_t raw, float *val);
int pmbus_l11_encode(float val, uint16_t *raw);

/*
 * ULINEAR16 with the exponent of VOUT_MODE (-16 to 15; -13 in the
 * LTC2975). Same rules as LINEAR11; the mantissa is 0 to 65535, so a value
 * that rounds below 0 gives -ERANGE. An exponent out of range gives -EINVAL.
 */
int pmbus_l16_decode(uint16_t raw, int exponent, float *val);
int pmbus_l16_encode(float val, int exponent, uint16_t *raw);

#ifdef __cplusplus
}
#endif

#endif
