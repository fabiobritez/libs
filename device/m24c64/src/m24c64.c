#define _POSIX_C_SOURCE 200809L

#include "m24c64.h"
#include "i2c.h"
#include "private.h"

#include <errno.h>
#include <string.h>
#include <time.h>

#ifndef BUILD_COMMIT
#define BUILD_COMMIT "unknown"
#endif

#define STR_(x) #x
#define STR(x) STR_(x)

const char *m24c64_version(void)
{
	return STR(M24C64_VERSION_MAJOR) "." STR(M24C64_VERSION_MINOR) "."
	       STR(M24C64_VERSION_PATCH) "+" BUILD_COMMIT;
}

/* The array or the identification page: its device select and size. */
struct space {
	unsigned select;	/* added to dev->addr */
	unsigned size;
};

static const struct space array_space = { 0u, M24C64_SIZE };
static const struct space id_space = { M24C64_ID_SELECT, M24C64_ID_SIZE };

static int ready(const struct m24c64 *dev)
{
	return dev && dev->magic == M24C64_MAGIC && dev->bus &&
	       dev->addr >= M24C64_ADDR_FIRST && dev->addr <= M24C64_ADDR_LAST;
}

/*
 * The codes a NACK gives: -EREMOTEIO (DesignWare), -EIO (OpenCores, also
 * other aborts there), -ENXIO (other adapters). Only for the wait of a
 * write cycle, where repeating a read is harmless.
 */
static int nack(int r)
{
	return r == -EREMOTEIO || r == -EIO || r == -ENXIO;
}

static long elapsed_us(const struct timespec *a, const struct timespec *b)
{
	return (long)(b->tv_sec - a->tv_sec) * 1000000L +
	       (b->tv_nsec - a->tv_nsec) / 1000L;
}

/* Releases the bus; the first error wins. */
static int unlock(const struct m24c64 *dev, int r)
{
	int u = i2c_unlock(dev->bus);

	return r ? r : u;
}

/* --- init ---------------------------------------------------------------- */

int m24c64_init(struct m24c64 *dev, struct i2c *bus, unsigned addr)
{
	uint8_t b;
	int r;

	if (!dev || !bus || addr < M24C64_ADDR_FIRST ||
	    addr > M24C64_ADDR_LAST)
		return -EINVAL;
	/* Current address read: no address byte can turn into data. */
	r = i2c_xfer(bus, addr, NULL, 0, &b, 1);
	if (r)
		return r;
	dev->bus = bus;
	dev->addr = addr;
	dev->magic = M24C64_MAGIC;
	return 0;
}

/* --- read ---------------------------------------------------------------- */

/* Several transfers into a buffer of our own: buf changes only on success. */
static int read_long(const struct m24c64 *dev, unsigned a, unsigned offset,
		     uint8_t *buf, size_t len)
{
	uint8_t tmp[M24C64_SIZE], hdr[2];
	size_t done = 0, n;
	int r;

	r = i2c_lock(dev->bus);
	if (r)
		return r;
	while (!r && done < len) {
		n = m24c64_read_chunk(len - done);
		m24c64_header(hdr, offset + (unsigned)done);
		r = i2c_xfer(dev->bus, a, hdr, 2, tmp + done, n);
		done += n;
	}
	r = unlock(dev, r);
	if (!r)
		memcpy(buf, tmp, len);
	return r;
}

static int read_space(struct m24c64 *dev, const struct space *sp,
		      unsigned offset, uint8_t *buf, size_t len)
{
	uint8_t hdr[2];

	if (!ready(dev) || !buf || !m24c64_in_range(offset, len, sp->size))
		return -EINVAL;
	if (!len)
		return 0;
	if (len > M24C64_READ_CHUNK)
		return read_long(dev, dev->addr + sp->select, offset, buf, len);
	/* One transfer: i2c leaves buf unchanged on error. */
	m24c64_header(hdr, offset);
	return i2c_xfer(dev->bus, dev->addr + sp->select, hdr, 2, buf, len);
}

int m24c64_read(struct m24c64 *dev, unsigned offset, uint8_t *buf,
		size_t len)
{
	return read_space(dev, &array_space, offset, buf, len);
}

int m24c64_read_id(struct m24c64 *dev, unsigned offset, uint8_t *buf,
		   size_t len)
{
	return read_space(dev, &id_space, offset, buf, len);
}

/* --- write --------------------------------------------------------------- */

/*
 * The wait of a write cycle (p15): the chip NACKs its device select until
 * the cycle ends. Each poll is the datasheet's "continue the random read"
 * path: device select with R/W = 0, the address just written, a repeated
 * START, one byte read. It never sends a data byte. Polls back to back,
 * without sleeping; the last one starts after the deadline, so a thread
 * that was not scheduled for a while still gets one more chance.
 */
static int wait_cycle(const struct m24c64 *dev, unsigned a,
		      const uint8_t *hdr)
{
	struct timespec t0, t;
	uint8_t b;
	int r, late;

	if (clock_gettime(CLOCK_MONOTONIC, &t0))
		return -errno;
	for (;;) {
		if (clock_gettime(CLOCK_MONOTONIC, &t))
			return -errno;
		late = elapsed_us(&t0, &t) > M24C64_POLL_US;
		r = i2c_xfer(dev->bus, a, hdr, 2, &b, 1);
		if (!nack(r))
			return r;
		if (late)
			return -EINPROGRESS;
	}
}

static int write_space(struct m24c64 *dev, const struct space *sp,
		       unsigned offset, const uint8_t *buf, size_t len)
{
	uint8_t tx[2 + M24C64_PAGE_SIZE];
	unsigned a;
	size_t n;
	int r;

	if (!ready(dev) || !buf || !m24c64_in_range(offset, len, sp->size))
		return -EINVAL;
	a = dev->addr + sp->select;
	while (len) {
		n = m24c64_page_chunk(offset, len);
		m24c64_header(tx, offset);
		memcpy(tx + 2, buf, n);
		r = i2c_lock(dev->bus);
		if (r)
			return r;
		/* The STOP after the last data byte starts the cycle (p11). */
		r = i2c_xfer(dev->bus, a, tx, 2 + n, NULL, 0);
		if (!r)
			r = wait_cycle(dev, a, tx);
		r = unlock(dev, r);
		if (r)
			return r;
		offset += (unsigned)n;
		buf += n;
		len -= n;
	}
	return 0;
}

int m24c64_write(struct m24c64 *dev, unsigned offset, const uint8_t *buf,
		 size_t len)
{
	return write_space(dev, &array_space, offset, buf, len);
}

int m24c64_write_id(struct m24c64 *dev, unsigned offset, const uint8_t *buf,
		    size_t len)
{
	return write_space(dev, &id_space, offset, buf, len);
}
