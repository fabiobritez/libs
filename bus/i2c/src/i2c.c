#define _POSIX_C_SOURCE 200809L

#include "i2c.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <linux/i2c.h>
#include <linux/i2c-dev.h>

#ifndef BUILD_COMMIT
#define BUILD_COMMIT "unknown"
#endif

#define STR_(x) #x
#define STR(x) STR_(x)

#define ADDR_MAX 0x7f
/* i2c-dev in Linux 4.1 rejects longer messages; i2c_msg.len is 16 bits. */
#define XFER_MAX 8192
#define BLOCK_MAX 255

struct i2c {
	/* Serializes transfers and guards tap, cutoff, timeouts and rx. */
	pthread_mutex_t mutex;
	int fd;
	void (*tap)(void *ctx, unsigned addr, const uint8_t *tx, size_t tx_len,
		    const uint8_t *rx, size_t rx_len, int result);
	void *tap_ctx;
	unsigned cutoff;
	unsigned timeouts;
	/*
	 * The kernel copies read data back whenever i2c_transfer() returns
	 * >= 0, even a short count; reading into this buffer keeps the
	 * caller's rx untouched unless the whole transfer succeeded.
	 */
	uint8_t rx[XFER_MAX];
};

const char *i2c_version(void)
{
	return STR(I2C_VERSION_MAJOR) "." STR(I2C_VERSION_MINOR) "."
	       STR(I2C_VERSION_PATCH) "+" BUILD_COMMIT;
}

static int take(struct i2c *bus)
{
	return -pthread_mutex_lock(&bus->mutex);
}

static void release(struct i2c *bus)
{
	pthread_mutex_unlock(&bus->mutex);
}

static int init_mutex(pthread_mutex_t *m)
{
	pthread_mutexattr_t attr;
	int r;

	r = pthread_mutexattr_init(&attr);
	if (r)
		return -r;
	r = pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
	if (!r)
		r = pthread_mutex_init(m, &attr);
	pthread_mutexattr_destroy(&attr);
	return -r;
}

int i2c_open(const char *path, struct i2c **out)
{
	struct i2c *bus;
	unsigned long funcs;
	int fd, r;

	if (!path || !out)
		return -EINVAL;

	fd = open(path, O_RDWR | O_CLOEXEC);
	if (fd < 0)
		return -errno;
	/* A regular file, a FIFO or another device gives -ENOTTY here. */
	if (ioctl(fd, I2C_FUNCS, &funcs) < 0) {
		r = -errno;
		goto fail_fd;
	}
	/* Everything goes through I2C_RDWR. */
	if (!(funcs & I2C_FUNC_I2C)) {
		r = -EOPNOTSUPP;
		goto fail_fd;
	}
	/*
	 * Two handles would mean two mutexes for one bus. flock() conflicts
	 * between two open() even in the same process; it is advisory, so
	 * it does not stop i2cdetect.
	 */
	if (flock(fd, LOCK_EX | LOCK_NB) < 0) {
		r = errno == EWOULDBLOCK ? -EBUSY : -errno;
		goto fail_fd;
	}

	bus = calloc(1, sizeof(*bus));
	if (!bus) {
		r = -ENOMEM;
		goto fail_fd;
	}
	r = init_mutex(&bus->mutex);
	if (r) {
		free(bus);
		goto fail_fd;
	}
	bus->fd = fd;
	*out = bus;
	return 0;

fail_fd:
	close(fd);
	return r;
}

int i2c_close(struct i2c *bus)
{
	int r;

	if (!bus)
		return -EINVAL;

	/* glibc refuses to destroy a held mutex: catches some misuse. */
	r = pthread_mutex_destroy(&bus->mutex);
	if (r)
		return -r;
	/* Linux releases the descriptor, and the flock, even on error. */
	r = close(bus->fd) ? -errno : 0;
	free(bus);
	return r;
}

int i2c_lock(struct i2c *bus)
{
	if (!bus)
		return -EINVAL;
	return take(bus);
}

int i2c_unlock(struct i2c *bus)
{
	if (!bus)
		return -EINVAL;
	/* -EPERM if this thread does not hold the bus. */
	return -pthread_mutex_unlock(&bus->mutex);
}

int i2c_xfer(struct i2c *bus, unsigned addr,
	     const uint8_t *tx, size_t tx_len, uint8_t *rx, size_t rx_len)
{
	struct i2c_msg msgs[2];
	struct i2c_rdwr_ioctl_data data;
	unsigned n = 0;
	int r;

	if (!bus || addr > ADDR_MAX || (!tx_len && !rx_len) ||
	    (tx_len && !tx) || (rx_len && !rx) ||
	    tx_len > XFER_MAX || rx_len > XFER_MAX)
		return -EINVAL;
	if (!tx_len)
		tx = NULL;
	if (!rx_len)
		rx = NULL;

	r = take(bus);
	if (r)
		return r;

	if (bus->cutoff && bus->timeouts >= bus->cutoff) {
		r = -ESHUTDOWN;
	} else {
		if (tx_len) {
			msgs[n].addr = (__u16)addr;
			msgs[n].flags = 0;
			msgs[n].len = (__u16)tx_len;
			/* The kernel only reads a write message. */
			msgs[n].buf = (__u8 *)(uintptr_t)tx;
			n++;
		}
		if (rx_len) {
			msgs[n].addr = (__u16)addr;
			msgs[n].flags = I2C_M_RD;
			msgs[n].len = (__u16)rx_len;
			msgs[n].buf = bus->rx;
			n++;
		}
		data.msgs = msgs;
		data.nmsgs = n;

		/*
		 * EINTR is passed up like any other error, never retried:
		 * part of the transfer may already have reached the chip.
		 */
		r = ioctl(bus->fd, I2C_RDWR, &data);
		if (r < 0)
			r = -errno;
		else if ((unsigned)r != n)
			r = -EIO;
		else
			r = 0;

		if (r == -ETIMEDOUT) {
			if (bus->timeouts < UINT_MAX)
				bus->timeouts++;
		} else {
			bus->timeouts = 0;
		}
		if (!r && rx_len)
			memcpy(rx, bus->rx, rx_len);
	}

	if (bus->tap)
		bus->tap(bus->tap_ctx, addr, tx, tx_len, r ? NULL : rx, rx_len,
			 r);
	release(bus);
	return r;
}

int i2c_read_byte(struct i2c *bus, unsigned addr, uint8_t cmd, uint8_t *val)
{
	uint8_t rx[1];
	int r;

	if (!val)
		return -EINVAL;
	r = i2c_xfer(bus, addr, &cmd, 1, rx, 1);
	if (!r)
		*val = rx[0];
	return r;
}

int i2c_write_byte(struct i2c *bus, unsigned addr, uint8_t cmd, uint8_t val)
{
	uint8_t tx[2];

	tx[0] = cmd;
	tx[1] = val;
	return i2c_xfer(bus, addr, tx, 2, NULL, 0);
}

int i2c_read_word(struct i2c *bus, unsigned addr, uint8_t cmd, uint16_t *val)
{
	uint8_t rx[2];
	int r;

	if (!val)
		return -EINVAL;
	r = i2c_xfer(bus, addr, &cmd, 1, rx, 2);
	if (!r)
		*val = (uint16_t)(rx[0] | rx[1] << 8);
	return r;
}

int i2c_write_word(struct i2c *bus, unsigned addr, uint8_t cmd, uint16_t val)
{
	uint8_t tx[3];

	tx[0] = cmd;
	tx[1] = (uint8_t)(val & 0xff);
	tx[2] = (uint8_t)(val >> 8);
	return i2c_xfer(bus, addr, tx, 3, NULL, 0);
}

int i2c_send_byte(struct i2c *bus, unsigned addr, uint8_t val)
{
	return i2c_xfer(bus, addr, &val, 1, NULL, 0);
}

int i2c_recv_byte(struct i2c *bus, unsigned addr, uint8_t *val)
{
	uint8_t rx[1];
	int r;

	if (!val)
		return -EINVAL;
	r = i2c_xfer(bus, addr, NULL, 0, rx, 1);
	if (!r)
		*val = rx[0];
	return r;
}

int i2c_read_block(struct i2c *bus, unsigned addr, uint8_t cmd,
		   uint8_t *buf, size_t max, size_t *len)
{
	uint8_t rx[1 + BLOCK_MAX];
	int r;

	if (!buf || !len || max < 1 || max > BLOCK_MAX)
		return -EINVAL;
	r = i2c_xfer(bus, addr, &cmd, 1, rx, 1 + max);
	if (r)
		return r;
	if (rx[0] > max)
		return -EMSGSIZE;
	memcpy(buf, rx + 1, rx[0]);
	*len = rx[0];
	return 0;
}

int i2c_set_tap(struct i2c *bus,
		void (*fn)(void *ctx, unsigned addr,
			   const uint8_t *tx, size_t tx_len,
			   const uint8_t *rx, size_t rx_len, int result),
		void *ctx)
{
	int r;

	if (!bus)
		return -EINVAL;
	r = take(bus);
	if (r)
		return r;
	bus->tap = fn;
	bus->tap_ctx = fn ? ctx : NULL;
	release(bus);
	return 0;
}

int i2c_set_cutoff(struct i2c *bus, unsigned n)
{
	int r;

	if (!bus)
		return -EINVAL;
	r = take(bus);
	if (r)
		return r;
	bus->cutoff = n;
	bus->timeouts = 0;
	release(bus);
	return 0;
}
