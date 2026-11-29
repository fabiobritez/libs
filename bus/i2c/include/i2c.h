/*
 * i2c - I2C transport over Linux i2c-dev.
 *
 * Every function returns 0 or -errno. An error from the kernel reaches the
 * caller unchanged, and on error no output is written.
 */
#ifndef DRIVERS_I2C_H
#define DRIVERS_I2C_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define I2C_VERSION_MAJOR 0
#define I2C_VERSION_MINOR 1
#define I2C_VERSION_PATCH 0

/* One open adapter. Opaque: only i2c_open creates it. */
struct i2c;

/* "MAJOR.MINOR.PATCH+<commit>" */
const char *i2c_version(void);

/*
 * Opens an adapter by path ("/dev/i2c-0") and takes an advisory flock on
 * it: -EBUSY if it is already open through this library, in this process
 * or another one. -ENOTTY if the path is not an i2c-dev node, -EOPNOTSUPP
 * if the adapter cannot do plain I2C transfers. A handle is not used in the
 * child after fork().
 */
int i2c_open(const char *path, struct i2c **out);

/*
 * Like close(2) and free(): the caller guarantees that no other thread uses
 * the handle, during the call or after it. -EBUSY if the bus is held, with
 * nothing closed: that catches some misuse, it is not a protection.
 */
int i2c_close(struct i2c *bus);

/*
 * Holds the bus for a sequence. The mutex is recursive: every function of
 * this library, and of the libraries built on it, works with the bus held.
 * i2c_unlock gives -EPERM if the calling thread does not hold the bus.
 */
int i2c_lock(struct i2c *bus);
int i2c_unlock(struct i2c *bus);

/*
 * The only function that reaches the kernel: one ioctl(I2C_RDWR) that
 * writes tx, then a repeated START, then reads rx. Either length may be 0,
 * not both. addr is a 7-bit address; each length is at most 8192.
 */
int i2c_xfer(struct i2c *bus, unsigned addr,
	     const uint8_t *tx, size_t tx_len, uint8_t *rx, size_t rx_len);

/* SMBus transactions, each one a single i2c_xfer. Words go LSB first. */
int i2c_read_byte(struct i2c *bus, unsigned addr, uint8_t cmd, uint8_t *val);
int i2c_write_byte(struct i2c *bus, unsigned addr, uint8_t cmd, uint8_t val);
int i2c_read_word(struct i2c *bus, unsigned addr, uint8_t cmd, uint16_t *val);
int i2c_write_word(struct i2c *bus, unsigned addr, uint8_t cmd, uint16_t val);
int i2c_send_byte(struct i2c *bus, unsigned addr, uint8_t val);
int i2c_recv_byte(struct i2c *bus, unsigned addr, uint8_t *val);

/*
 * SMBus block read: reads the count byte and max data bytes in one
 * transfer (1 <= max <= 255). -EMSGSIZE if the count is above max.
 */
int i2c_read_block(struct i2c *bus, unsigned addr, uint8_t cmd,
		   uint8_t *buf, size_t max, size_t *len);

/*
 * Tap: called after every i2c_xfer that passed argument checks, with the
 * bus held and with the value i2c_xfer returns. rx is NULL unless result
 * is 0. The pointers are valid only during the call. The tap must be short
 * and must not call the bus. One tap per bus; NULL removes it.
 */
int i2c_set_tap(struct i2c *bus,
		void (*fn)(void *ctx, unsigned addr,
			   const uint8_t *tx, size_t tx_len,
			   const uint8_t *rx, size_t rx_len, int result),
		void *ctx);

/*
 * Cutoff: after n -ETIMEDOUT in a row, i2c_xfer returns -ESHUTDOWN without
 * touching the bus. Any other result resets the count. Calling it again
 * re-arms the bus; n = 0 disables the cutoff (the default).
 */
int i2c_set_cutoff(struct i2c *bus, unsigned n);

#ifdef __cplusplus
}
#endif

#endif
