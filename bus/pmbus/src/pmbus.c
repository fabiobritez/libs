#define _POSIX_C_SOURCE 200809L

#include "pmbus.h"
#include "i2c.h"

#include <errno.h>
#include <time.h>

#ifndef BUILD_COMMIT
#define BUILD_COMMIT "unknown"
#endif

#define STR_(x) #x
#define STR(x) STR_(x)

/* 0x00-0x07 and 0x78-0x7F are reserved by I2C; 0x00 is the general call. */
#define ADDR_FIRST 0x08
#define ADDR_LAST 0x77
#define PAGE_CMD 0x00
#define PAGE_ALL 0xff
#define BLOCK_MAX 255
#define EXP_MIN (-16)
#define EXP_MAX 15
/* poll_byte: the wait between reads doubles from the first to the last. */
#define POLL_FIRST_US 50
#define POLL_LAST_US 1000

const char *pmbus_version(void)
{
	return STR(PMBUS_VERSION_MAJOR) "." STR(PMBUS_VERSION_MINOR) "."
	       STR(PMBUS_VERSION_PATCH) "+" BUILD_COMMIT;
}

/* --- CRC-8 --------------------------------------------------------------- */

static const uint8_t crc_table[256] = {
	0x00, 0x07, 0x0e, 0x09, 0x1c, 0x1b, 0x12, 0x15,
	0x38, 0x3f, 0x36, 0x31, 0x24, 0x23, 0x2a, 0x2d,
	0x70, 0x77, 0x7e, 0x79, 0x6c, 0x6b, 0x62, 0x65,
	0x48, 0x4f, 0x46, 0x41, 0x54, 0x53, 0x5a, 0x5d,
	0xe0, 0xe7, 0xee, 0xe9, 0xfc, 0xfb, 0xf2, 0xf5,
	0xd8, 0xdf, 0xd6, 0xd1, 0xc4, 0xc3, 0xca, 0xcd,
	0x90, 0x97, 0x9e, 0x99, 0x8c, 0x8b, 0x82, 0x85,
	0xa8, 0xaf, 0xa6, 0xa1, 0xb4, 0xb3, 0xba, 0xbd,
	0xc7, 0xc0, 0xc9, 0xce, 0xdb, 0xdc, 0xd5, 0xd2,
	0xff, 0xf8, 0xf1, 0xf6, 0xe3, 0xe4, 0xed, 0xea,
	0xb7, 0xb0, 0xb9, 0xbe, 0xab, 0xac, 0xa5, 0xa2,
	0x8f, 0x88, 0x81, 0x86, 0x93, 0x94, 0x9d, 0x9a,
	0x27, 0x20, 0x29, 0x2e, 0x3b, 0x3c, 0x35, 0x32,
	0x1f, 0x18, 0x11, 0x16, 0x03, 0x04, 0x0d, 0x0a,
	0x57, 0x50, 0x59, 0x5e, 0x4b, 0x4c, 0x45, 0x42,
	0x6f, 0x68, 0x61, 0x66, 0x73, 0x74, 0x7d, 0x7a,
	0x89, 0x8e, 0x87, 0x80, 0x95, 0x92, 0x9b, 0x9c,
	0xb1, 0xb6, 0xbf, 0xb8, 0xad, 0xaa, 0xa3, 0xa4,
	0xf9, 0xfe, 0xf7, 0xf0, 0xe5, 0xe2, 0xeb, 0xec,
	0xc1, 0xc6, 0xcf, 0xc8, 0xdd, 0xda, 0xd3, 0xd4,
	0x69, 0x6e, 0x67, 0x60, 0x75, 0x72, 0x7b, 0x7c,
	0x51, 0x56, 0x5f, 0x58, 0x4d, 0x4a, 0x43, 0x44,
	0x19, 0x1e, 0x17, 0x10, 0x05, 0x02, 0x0b, 0x0c,
	0x21, 0x26, 0x2f, 0x28, 0x3d, 0x3a, 0x33, 0x34,
	0x4e, 0x49, 0x40, 0x47, 0x52, 0x55, 0x5c, 0x5b,
	0x76, 0x71, 0x78, 0x7f, 0x6a, 0x6d, 0x64, 0x63,
	0x3e, 0x39, 0x30, 0x37, 0x22, 0x25, 0x2c, 0x2b,
	0x06, 0x01, 0x08, 0x0f, 0x1a, 0x1d, 0x14, 0x13,
	0xae, 0xa9, 0xa0, 0xa7, 0xb2, 0xb5, 0xbc, 0xbb,
	0x96, 0x91, 0x98, 0x9f, 0x8a, 0x8d, 0x84, 0x83,
	0xde, 0xd9, 0xd0, 0xd7, 0xc2, 0xc5, 0xcc, 0xcb,
	0xe6, 0xe1, 0xe8, 0xef, 0xfa, 0xfd, 0xf4, 0xf3,
};

uint8_t pmbus_crc8(uint8_t crc, const uint8_t *buf, size_t len)
{
	size_t i;

	if (!buf)
		return crc;
	for (i = 0; i < len; i++)
		crc = crc_table[crc ^ buf[i]];
	return crc;
}

/* --- transactions -------------------------------------------------------- */

static int check_args(const struct i2c *bus, unsigned addr, unsigned flags,
		      int page, int write)
{
	if (!bus || addr < ADDR_FIRST || addr > ADDR_LAST)
		return -EINVAL;
	if (flags & ~(unsigned)PMBUS_PEC)
		return -EINVAL;
	if (page < PMBUS_NO_PAGE || page > PAGE_ALL)
		return -EINVAL;
	/* PMBus: a read with PAGE = 0xFF has no defined page to read. */
	if (page == PAGE_ALL && !write)
		return -EINVAL;
	return 0;
}

static uint8_t wr_addr(unsigned addr)
{
	return (uint8_t)(addr << 1);
}

static uint8_t rd_addr(unsigned addr)
{
	return (uint8_t)(addr << 1 | 1);
}

/* Writes cmd and n data bytes (n <= 2), and the PEC if asked. */
static int write_frame(struct i2c *bus, unsigned addr, unsigned flags,
		       uint8_t cmd, const uint8_t *data, size_t n)
{
	uint8_t tx[4], a = wr_addr(addr);
	size_t i, len = 0;

	tx[len++] = cmd;
	for (i = 0; i < n; i++)
		tx[len++] = data[i];
	if (flags & PMBUS_PEC) {
		tx[len] = pmbus_crc8(pmbus_crc8(0, &a, 1), tx, len);
		len++;
	}
	return i2c_xfer(bus, addr, tx, len, NULL, 0);
}

/* Reads n data bytes (n <= 2) of cmd and checks the PEC if asked. */
static int read_frame(struct i2c *bus, unsigned addr, unsigned flags,
		      uint8_t cmd, uint8_t *out, size_t n)
{
	uint8_t rx[3], hdr[3];
	size_t i, len = n + ((flags & PMBUS_PEC) ? 1 : 0);
	int r;

	r = i2c_xfer(bus, addr, &cmd, 1, rx, len);
	if (r)
		return r;
	if (flags & PMBUS_PEC) {
		hdr[0] = wr_addr(addr);
		hdr[1] = cmd;
		hdr[2] = rd_addr(addr);
		if (pmbus_crc8(pmbus_crc8(0, hdr, 3), rx, n) != rx[n])
			return -EBADMSG;
	}
	for (i = 0; i < n; i++)
		out[i] = rx[i];
	return 0;
}

/*
 * With a page: holds the bus and writes PAGE. On success the caller must
 * call end(); on error the bus is already released.
 */
static int begin(struct i2c *bus, unsigned addr, unsigned flags, int page)
{
	uint8_t p;
	int r;

	if (page == PMBUS_NO_PAGE)
		return 0;
	r = i2c_lock(bus);
	if (r)
		return r;
	p = (uint8_t)page;
	r = write_frame(bus, addr, flags, PAGE_CMD, &p, 1);
	if (r)
		i2c_unlock(bus);
	return r;
}

/*
 * A failed unlock is returned even if the operation, maybe a write that
 * already reached the chip, succeeded. It only happens on misuse (the
 * caller's own i2c_unlock count is wrong).
 */
static int end(struct i2c *bus, int page, int r)
{
	int u;

	if (page == PMBUS_NO_PAGE)
		return r;
	u = i2c_unlock(bus);
	return r ? r : u;
}

int pmbus_read_byte(struct i2c *bus, unsigned addr, unsigned flags, int page,
		    uint8_t cmd, uint8_t *val)
{
	uint8_t rx[1];
	int r;

	r = check_args(bus, addr, flags, page, 0);
	if (r)
		return r;
	if (!val)
		return -EINVAL;
	r = begin(bus, addr, flags, page);
	if (r)
		return r;
	r = end(bus, page, read_frame(bus, addr, flags, cmd, rx, 1));
	if (!r)
		*val = rx[0];
	return r;
}

int pmbus_read_word(struct i2c *bus, unsigned addr, unsigned flags, int page,
		    uint8_t cmd, uint16_t *val)
{
	uint8_t rx[2];
	int r;

	r = check_args(bus, addr, flags, page, 0);
	if (r)
		return r;
	if (!val)
		return -EINVAL;
	r = begin(bus, addr, flags, page);
	if (r)
		return r;
	r = end(bus, page, read_frame(bus, addr, flags, cmd, rx, 2));
	if (!r)
		*val = (uint16_t)(rx[0] | rx[1] << 8);
	return r;
}

static int write_n(struct i2c *bus, unsigned addr, unsigned flags, int page,
		   uint8_t cmd, const uint8_t *data, size_t n)
{
	int r;

	r = check_args(bus, addr, flags, page, 1);
	if (r)
		return r;
	r = begin(bus, addr, flags, page);
	if (r)
		return r;
	return end(bus, page, write_frame(bus, addr, flags, cmd, data, n));
}

int pmbus_write_byte(struct i2c *bus, unsigned addr, unsigned flags, int page,
		     uint8_t cmd, uint8_t val)
{
	return write_n(bus, addr, flags, page, cmd, &val, 1);
}

int pmbus_write_word(struct i2c *bus, unsigned addr, unsigned flags, int page,
		     uint8_t cmd, uint16_t val)
{
	uint8_t data[2];

	data[0] = (uint8_t)(val & 0xff);
	data[1] = (uint8_t)(val >> 8);
	return write_n(bus, addr, flags, page, cmd, data, 2);
}

int pmbus_send_byte(struct i2c *bus, unsigned addr, unsigned flags, int page,
		    uint8_t cmd)
{
	return write_n(bus, addr, flags, page, cmd, NULL, 0);
}

int pmbus_read_block(struct i2c *bus, unsigned addr, unsigned flags, int page,
		     uint8_t cmd, uint8_t *buf, size_t max, size_t *len)
{
	uint8_t rx[1 + BLOCK_MAX + 1], hdr[3];
	size_t i, count, n;
	int r;

	r = check_args(bus, addr, flags, page, 0);
	if (r)
		return r;
	if (!buf || !len || max < 1 || max > BLOCK_MAX)
		return -EINVAL;
	n = 1 + max + ((flags & PMBUS_PEC) ? 1 : 0);
	r = begin(bus, addr, flags, page);
	if (r)
		return r;
	r = end(bus, page, i2c_xfer(bus, addr, &cmd, 1, rx, n));
	if (r)
		return r;
	count = rx[0];
	if (count > max)
		return -EMSGSIZE;
	if (flags & PMBUS_PEC) {
		hdr[0] = wr_addr(addr);
		hdr[1] = cmd;
		hdr[2] = rd_addr(addr);
		/* The PEC follows the last byte the chip counted, not max. */
		if (pmbus_crc8(pmbus_crc8(0, hdr, 3), rx, 1 + count) !=
		    rx[1 + count])
			return -EBADMSG;
	}
	for (i = 0; i < count; i++)
		buf[i] = rx[1 + i];
	*len = count;
	return 0;
}

/* --- poll ---------------------------------------------------------------- */

/* Microseconds from a to b; negative if b is before a. */
static long long us_until(const struct timespec *a, const struct timespec *b)
{
	return ((long long)b->tv_sec - (long long)a->tv_sec) * 1000000LL +
	       ((long long)b->tv_nsec - (long long)a->tv_nsec) / 1000;
}

int pmbus_poll_byte(struct i2c *bus, unsigned addr, unsigned flags, int page,
		    uint8_t cmd, uint8_t mask, uint8_t value,
		    unsigned timeout_ms)
{
	struct timespec deadline, now, nap;
	long long left;
	long wait_us = POLL_FIRST_US;
	uint8_t v;
	int r;

	r = check_args(bus, addr, flags, page, 0);
	if (r)
		return r;
	if (value & ~mask)
		return -EINVAL;
	/* The wall clock starts in 1970 on the board and may jump. */
	if (clock_gettime(CLOCK_MONOTONIC, &deadline))
		return -errno;
	deadline.tv_sec += (time_t)(timeout_ms / 1000);
	deadline.tv_nsec += (long)(timeout_ms % 1000) * 1000000L;
	if (deadline.tv_nsec >= 1000000000L) {
		deadline.tv_sec++;
		deadline.tv_nsec -= 1000000000L;
	}

	for (;;) {
		r = pmbus_read_byte(bus, addr, flags, page, cmd, &v);
		if (r)
			return r;
		if ((v & mask) == value)
			return 0;
		if (clock_gettime(CLOCK_MONOTONIC, &now))
			return -errno;
		left = us_until(&now, &deadline);
		if (left <= 0)
			return -EBUSY;
		if (left > wait_us)
			left = wait_us;
		nap.tv_sec = 0;
		nap.tv_nsec = (long)left * 1000L;
		/* An interrupted sleep only makes the next read come early. */
		nanosleep(&nap, NULL);
		if (wait_us < POLL_LAST_US)
			wait_us = wait_us * 2 < POLL_LAST_US ? wait_us * 2 :
							       POLL_LAST_US;
	}
}

/* --- formats ------------------------------------------------------------- */

/* 2^n, exact for the exponents PMBus uses. No libm. */
static float pow2f(int n)
{
	float f = 1.0f;

	for (; n > 0; n--)
		f *= 2.0f;
	for (; n < 0; n++)
		f *= 0.5f;
	return f;
}

/*
 * Nearest integer, ties to even. |s| < 2^24, so the truncation and the
 * fraction are exact.
 */
static long round_even(float s)
{
	long i = (long)s;
	float frac = s - (float)i;

	if (frac > 0.5f || (frac == 0.5f && i % 2 != 0))
		i++;
	else if (frac < -0.5f || (frac == -0.5f && i % 2 != 0))
		i--;
	return i;
}

int pmbus_l11_decode(uint16_t raw, float *val)
{
	int n = (raw >> 11) & 0x1f;
	int y = raw & 0x7ff;

	if (!val)
		return -EINVAL;
	if (n > 15)
		n -= 32;
	if (y > 1023)
		y -= 2048;
	*val = (float)y * pow2f(n);
	return 0;
}

int pmbus_l11_encode(float val, uint16_t *raw)
{
	float s;
	long y;
	int n;

	if (!raw || val != val)
		return -EINVAL;
	/* The smallest exponent whose rounded mantissa fits: best resolution. */
	for (n = EXP_MIN; n <= EXP_MAX; n++) {
		s = val * pow2f(-n);
		if (!(s > -1025.0f && s < 1024.0f))
			continue;
		y = round_even(s);
		if (y < -1024 || y > 1023)
			continue;
		*raw = (uint16_t)(((unsigned)n & 0x1fu) << 11 |
				  ((unsigned long)y & 0x7ffu));
		return 0;
	}
	return -ERANGE;
}

int pmbus_l16_decode(uint16_t raw, int exponent, float *val)
{
	if (!val || exponent < EXP_MIN || exponent > EXP_MAX)
		return -EINVAL;
	*val = (float)raw * pow2f(exponent);
	return 0;
}

int pmbus_l16_encode(float val, int exponent, uint16_t *raw)
{
	float s;
	long y;

	if (!raw || val != val || exponent < EXP_MIN || exponent > EXP_MAX)
		return -EINVAL;
	s = val * pow2f(-exponent);
	if (!(s > -1.0f && s < 65536.0f))
		return -ERANGE;
	y = round_even(s);
	if (y < 0 || y > 65535)
		return -ERANGE;
	*raw = (uint16_t)y;
	return 0;
}
