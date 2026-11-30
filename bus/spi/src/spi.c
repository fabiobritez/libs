#define _POSIX_C_SOURCE 200809L

#include "spi.h"

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <linux/types.h>
#include <linux/spi/spidev.h>

/* The toolchain's kernel headers are from Linux 3.1; 4.1 has these. */
#ifndef SPI_IOC_RD_MODE32
#define SPI_IOC_RD_MODE32 _IOR(SPI_IOC_MAGIC, 5, __u32)
#define SPI_IOC_WR_MODE32 _IOW(SPI_IOC_MAGIC, 5, __u32)
#endif

#ifndef BUILD_COMMIT
#define BUILD_COMMIT "unknown"
#endif

#define STR_(x) #x
#define STR(x) STR_(x)

/* spidev's default bufsiz: its bounce buffers are this long in 4.1. */
#define XFER_MAX 4096
#define MODE_MAX 3
#define CLOCK_BITS (SPI_CPOL | SPI_CPHA)

struct spi {
	pthread_mutex_t mutex;
	/* Everything below is guarded by mutex. */
	int fd;
	void (*tap)(void *ctx, unsigned bits, const void *tx, const void *rx,
		    size_t words, int result);
	void *tap_ctx;
	/*
	 * spidev copies the received bytes to user space only after the
	 * transfer succeeded, but one transfer at a time and stopping at a
	 * fault, so a failed copy leaves part of rx written. Receiving here
	 * keeps the caller's rx untouched unless everything succeeded. The
	 * union aligns it for 16-bit words.
	 */
	union {
		uint8_t b[XFER_MAX];
		uint16_t w[XFER_MAX / 2];
	} rx;
};

const char *spi_version(void)
{
	return STR(SPI_VERSION_MAJOR) "." STR(SPI_VERSION_MINOR) "."
	       STR(SPI_VERSION_PATCH) "+" BUILD_COMMIT;
}

static int take(struct spi *dev)
{
	return -pthread_mutex_lock(&dev->mutex);
}

static void release(struct spi *dev)
{
	pthread_mutex_unlock(&dev->mutex);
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

int spi_open(const char *path, struct spi **out)
{
	struct spi *dev;
	__u8 mode;
	int fd, r;

	if (!path || !out)
		return -EINVAL;

	fd = open(path, O_RDWR | O_CLOEXEC);
	if (fd < 0)
		return -errno;
	/* Read-only probe. A regular file, a FIFO or /dev/null: -ENOTTY. */
	if (ioctl(fd, SPI_IOC_RD_MODE, &mode) < 0) {
		r = -errno;
		goto fail_fd;
	}
	/*
	 * Two handles would mean two mutexes for one chip select. flock()
	 * conflicts between two open() even in the same process; it is
	 * advisory, so it does not stop a program that does not take it.
	 */
	if (flock(fd, LOCK_EX | LOCK_NB) < 0) {
		r = errno == EWOULDBLOCK ? -EBUSY : -errno;
		goto fail_fd;
	}

	dev = calloc(1, sizeof(*dev));
	if (!dev) {
		r = -ENOMEM;
		goto fail_fd;
	}
	r = init_mutex(&dev->mutex);
	if (r) {
		free(dev);
		goto fail_fd;
	}
	dev->fd = fd;

	*out = dev;
	return 0;

fail_fd:
	close(fd);
	return r;
}

int spi_close(struct spi *dev)
{
	int r;

	if (!dev)
		return -EINVAL;

	/* glibc refuses to destroy a held mutex: catches some misuse. */
	r = pthread_mutex_destroy(&dev->mutex);
	if (r)
		return -r;
	/* Linux releases the descriptor, and the flock, even on error. */
	r = close(dev->fd) ? -errno : 0;
	free(dev);
	return r;
}

int spi_lock(struct spi *dev)
{
	if (!dev)
		return -EINVAL;
	return take(dev);
}

int spi_unlock(struct spi *dev)
{
	if (!dev)
		return -EINVAL;
	/* -EPERM if this thread does not hold the handle. */
	return -pthread_mutex_unlock(&dev->mutex);
}

int spi_set_mode(struct spi *dev, unsigned mode)
{
	__u32 cur, want;
	int r;

	if (!dev || mode > MODE_MAX)
		return -EINVAL;
	r = take(dev);
	if (r)
		return r;

	/*
	 * Read, change the clock bits, write back: the other flags (CS_HIGH
	 * from the device tree, say) belong to the board. The 32-bit form
	 * keeps the flags above bit 7, which the 8-bit one would clear.
	 */
	if (ioctl(dev->fd, SPI_IOC_RD_MODE32, &cur) < 0) {
		r = -errno;
	} else {
		want = (cur & ~(__u32)CLOCK_BITS) | (__u32)mode;
		/* Nothing to do: spare spi_setup() and its side effects. */
		if (want != cur && ioctl(dev->fd, SPI_IOC_WR_MODE32, &want) < 0)
			r = -errno;
	}

	release(dev);
	return r;
}

/* One SPI_IOC_MESSAGE(1) of len bytes in words of bits; arguments checked. */
static int xfer(struct spi *dev, const void *tx, void *rx, size_t len,
		__u8 bits)
{
	struct spi_ioc_transfer t;
	int r;

	r = take(dev);
	if (r)
		return r;

	/* Unused fields must be zero: newer kernels give them a meaning. */
	memset(&t, 0, sizeof(t));
	t.tx_buf = (__u64)(uintptr_t)tx;
	t.rx_buf = rx ? (__u64)(uintptr_t)dev->rx.b : 0;
	t.len = (__u32)len;
	/* speed_hz 0: the node's, which the device tree sets per chip select. */
	/* Per transfer, so a word size left on the node does not apply. */
	t.bits_per_word = bits;

	/*
	 * EINTR is passed up like any other error, never retried: the
	 * frame may already have reached the chip.
	 */
	r = ioctl(dev->fd, SPI_IOC_MESSAGE(1), &t);
	if (r < 0)
		r = -errno;
	else if ((size_t)r != len)
		r = -EIO;
	else
		r = 0;

	/* Before the copy: if rx is tx, the tap still sees what was sent. */
	if (dev->tap)
		dev->tap(dev->tap_ctx, bits, tx, !r && rx ? dev->rx.b : NULL,
			 len / (bits / 8), r);
	if (!r && rx)
		memcpy(rx, dev->rx.b, len);

	release(dev);
	return r;
}

int spi_xfer(struct spi *dev, const uint8_t *tx, uint8_t *rx, size_t len)
{
	if (!dev || !len || (!tx && !rx))
		return -EINVAL;
	if (len > XFER_MAX)
		return -EMSGSIZE;
	return xfer(dev, tx, rx, len, 8);
}

/*
 * spidev copies the buffer as it is; spi-dw reads each word in CPU order
 * and spi_altera as little endian, which on this ARM is the same: an array
 * of uint16_t needs no byte swapping here.
 */
int spi_xfer16(struct spi *dev, const uint16_t *tx, uint16_t *rx,
	       size_t words)
{
	if (!dev || !words || (!tx && !rx))
		return -EINVAL;
	if (words > XFER_MAX / 2)
		return -EMSGSIZE;
	return xfer(dev, tx, rx, words * 2, 16);
}

int spi_set_tap(struct spi *dev,
		void (*fn)(void *ctx, unsigned bits, const void *tx,
			   const void *rx, size_t words, int result),
		void *ctx)
{
	int r;

	if (!dev)
		return -EINVAL;
	r = take(dev);
	if (r)
		return r;
	dev->tap = fn;
	dev->tap_ctx = fn ? ctx : NULL;
	release(dev);
	return 0;
}
