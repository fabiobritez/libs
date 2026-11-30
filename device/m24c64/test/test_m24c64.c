/*
 * test_m24c64 - PC tests of what m24c64 does without a bus: how a range is
 * split into page writes and read transfers, the address bytes, the range
 * checks and every argument check (none of those calls may reach the bus).
 * The bus functions are tested on the board (m24c64_check), which includes
 * this file with M24C64_PURE_ONLY defined to run the same checks there.
 *
 * There is no model of the chip: the splitting functions of src/private.h
 * (the code the library runs) are checked against counts computed here
 * another way, and against vectors worked out by hand from the datasheet
 * (32-byte pages, p13; 8192 bytes, p1).
 *
 * An initialized instance without a chip is built with the private magic
 * (src/private.h): nothing new in the public header. Its bus is a zeroed
 * buffer that is not an open adapter; sound validation never touches it.
 * If a check were missing, i2c would take its zeroed mutex and ioctl()
 * descriptor 0, which main() points at /dev/null: -ENOTTY, a FAIL. That
 * relies on the layout of struct i2c (bus/i2c/src/i2c.c), private to i2c:
 * a zeroed one is an unlocked default mutex and fd 0. If i2c changes it,
 * these tests must change with it. A
 * zeroed mutex is not recursive, so a call that holds the bus before its
 * transfer would hang there: alarm() catches that.
 */
#ifndef M24C64_PURE_ONLY
#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "m24c64.h"

static int failures;

static void check(const char *name, int ok)
{
	printf("  %-62s %s\n", name, ok ? "ok" : "FAIL");
	if (!ok)
		failures++;
}
#endif

#include <stdint.h>

#include "../src/private.h"

#define SENT8 0xa5u

static union {
	long double ld;
	void *p;
	long long ll;
	unsigned char b[65536];
} fake_bus_mem;

#define FAKE_BUS ((struct i2c *)(void *)&fake_bus_mem)

/* An initialized instance, without a chip. */
static void fake_dev(struct m24c64 *d)
{
	memset(d, 0, sizeof(*d));
	d->bus = FAKE_BUS;
	d->addr = 0x50;
	d->magic = M24C64_MAGIC;
}

/* --- splitting ----------------------------------------------------------- */

/*
 * Walks the page writes of [offset, offset + len) as the library does and
 * checks each one: not empty, at most a page, within one page, contiguous.
 * Gives the number of page writes, or -1 if one was wrong.
 */
static long walk_pages(unsigned offset, size_t len)
{
	size_t n, left = len;
	unsigned at = offset;
	long count = 0;

	while (left) {
		n = m24c64_page_chunk(at, left);
		if (n == 0 || n > M24C64_PAGE_SIZE || n > left ||
		    at / M24C64_PAGE_SIZE !=
			    (at + (unsigned)n - 1) / M24C64_PAGE_SIZE)
			return -1;
		/* Each one but the last ends on a page boundary. */
		if (n < left && (at + (unsigned)n) % M24C64_PAGE_SIZE)
			return -1;
		at += (unsigned)n;
		left -= n;
		count++;
	}
	return at == offset + len ? count : -1;
}

/* The pages that [offset, offset + len) touches, counted another way. */
static long pages_touched(unsigned offset, size_t len)
{
	if (!len)
		return 0;
	return (long)((offset + len - 1) / 32 - offset / 32 + 1);
}

static void test_pages(void)
{
	static const size_t lens[] = { 1, 2, 3, 4, 16, 31, 32, 33, 63, 64, 65,
				       95, 96, 97, 255, 256, 257, 1000, 4096 };
	static const struct {
		unsigned offset;
		size_t len;
		size_t chunks[4];
	} vec[] = {
		{ 0x0000, 1, { 1 } },
		{ 0x0000, 32, { 32 } },
		{ 0x0000, 33, { 32, 1 } },
		{ 0x001e, 4, { 2, 2 } },	/* crosses 0x20 */
		{ 0x001f, 2, { 1, 1 } },
		{ 0x0010, 64, { 16, 32, 16 } },
		{ 0x1fdc, 8, { 4, 4 } },	/* crosses 0x1fe0 */
		{ 0x1fe0, 32, { 32 } },	/* the last page */
		{ 0x1fff, 1, { 1 } },	/* the last byte */
	};
	unsigned off, i, k;
	size_t n, left;
	int ok = 1;

	printf("\nPage writes (32-byte pages, p13)\n");
	for (i = 0; i < sizeof(vec) / sizeof(vec[0]); i++) {
		off = vec[i].offset;
		left = vec[i].len;
		for (k = 0; k < 4 && left; k++) {
			n = m24c64_page_chunk(off, left);
			ok = ok && n == vec[i].chunks[k];
			off += (unsigned)n;
			left -= n;
		}
		ok = ok && left == 0 && (k == 4 || vec[i].chunks[k] == 0);
	}
	check("hand vectors (0x1E+4 is 2+2, 0x10+64 is 16+32+16, ...)", ok);

	ok = 1;
	for (off = 0; off < M24C64_SIZE; off++)
		for (i = 0; i < sizeof(lens) / sizeof(lens[0]); i++) {
			n = lens[i];
			if (n > M24C64_SIZE - off)
				n = M24C64_SIZE - off;
			ok = ok && walk_pages(off, n) == pages_touched(off, n);
		}
	check("every offset, 19 lengths: within a page, contiguous, complete", ok);
	ok = walk_pages(0, M24C64_SIZE) == 256 &&
	     walk_pages(1, M24C64_SIZE - 1) == 256 &&
	     walk_pages(0, M24C64_SIZE - 1) == 256 &&
	     walk_pages(1, M24C64_SIZE - 2) == 256 &&
	     walk_pages(31, 2) == 2 && walk_pages(0x1fff, 1) == 1 &&
	     walk_pages(5, 0) == 0;
	check("the whole array is 256 page writes; length 0 is none", ok);

	ok = 1;
	for (off = 0; off < M24C64_ID_SIZE; off++)
		for (n = 1; n <= M24C64_ID_SIZE - off; n++)
			ok = ok && walk_pages(off, n) == 1 &&
			     m24c64_page_chunk(off, n) == n;
	check("identification page: every valid range is one page write", ok);
}

static void test_reads(void)
{
	size_t len, n, left;
	long count, want;
	int ok = 1;

	printf("\nRead transfers (at most 256 bytes)\n");
	for (len = 1; len <= M24C64_SIZE; len++) {
		count = 0;
		for (left = len; left; left -= n) {
			n = m24c64_read_chunk(left);
			if (n == 0 || n > 256 || n > left ||
			    (n < 256 && n != left)) {
				ok = 0;
				break;
			}
			count++;
		}
		want = (long)((len + 255) / 256);
		ok = ok && count == want;
	}
	check("every length 1 to 8192: chunks of 256 and the rest", ok);
	check("8192 bytes are 32 transfers, 257 are 256 + 1",
	      m24c64_read_chunk(8192) == 256 && m24c64_read_chunk(257) == 256 &&
	      m24c64_read_chunk(1) == 1 && m24c64_read_chunk(256) == 256);
}

static void test_header(void)
{
	uint8_t h[2];
	unsigned off;
	int ok = 1;

	printf("\nAddress bytes (A15-A8, A7-A0, p11)\n");
	for (off = 0; off < M24C64_SIZE; off++) {
		m24c64_header(h, off);
		ok = ok && h[0] == off / 256 && h[1] == off % 256 &&
		     h[0] <= 0x1f;
	}
	check("every offset: MSB first, A15-A13 zero", ok);
	m24c64_header(h, 0x1234);
	check("0x1234 is 12 34", h[0] == 0x12 && h[1] == 0x34);
	ok = 1;
	for (off = 0; off < M24C64_ID_SIZE; off++) {
		m24c64_header(h, off);
		/* First byte 0, so A10 (its bit 2) is 0: 1 is Lock ID (p14). */
		ok = ok && h[0] == 0 && h[1] == off;
	}
	check("identification page: first byte 0, A10 = 0, then the offset",
	      ok);
	check("identification page select is 1011 E2 E1 E0 (addr + 8)",
	      (M24C64_ADDR_FIRST | M24C64_ID_SELECT) == 0x58 &&
	      (M24C64_ADDR_LAST + M24C64_ID_SELECT) == 0x5f);
}

static void test_ranges(void)
{
	static const struct {
		unsigned offset;
		size_t len;
		unsigned size;
		int ok;
	} vec[] = {
		{ 0, 0, 8192, 1 },	{ 0, 1, 8192, 1 },
		{ 0, 8192, 8192, 1 },	{ 0, 8193, 8192, 0 },
		{ 8191, 1, 8192, 1 },	{ 8191, 2, 8192, 0 },
		{ 8191, 0, 8192, 1 },	{ 8192, 0, 8192, 0 },
		{ 8192, 1, 8192, 0 },	{ 0xffffffffu, 1, 8192, 0 },
		{ 1, (size_t)-1, 8192, 0 }, { 4096, 4096, 8192, 1 },
		{ 4096, 4097, 8192, 0 }, { 0, 32, 32, 1 },
		{ 0, 33, 32, 0 },	{ 31, 1, 32, 1 },
		{ 31, 2, 32, 0 },	{ 10, 22, 32, 1 },
		{ 10, 23, 32, 0 },	{ 32, 0, 32, 0 },
	};
	unsigned i;
	int ok = 1;

	printf("\nRanges\n");
	for (i = 0; i < sizeof(vec) / sizeof(vec[0]); i++)
		ok = ok && m24c64_in_range(vec[i].offset, vec[i].len,
					   vec[i].size) == vec[i].ok;
	check("ends, one past them, wrap-around of size_t (20 vectors)", ok);
}

/* --- arguments ----------------------------------------------------------- */

/* Every function with dev: -EINVAL, and buf unchanged. */
static int refuses(struct m24c64 *d)
{
	uint8_t buf[4];
	int ok;

	memset(buf, SENT8, sizeof(buf));
	ok = m24c64_read(d, 0, buf, 1) == -EINVAL &&
	     m24c64_write(d, 0, buf, 1) == -EINVAL &&
	     m24c64_read_id(d, 0, buf, 1) == -EINVAL &&
	     m24c64_write_id(d, 0, buf, 1) == -EINVAL &&
	     m24c64_read(d, 0, buf, 0) == -EINVAL &&
	     m24c64_write(d, 0, buf, 0) == -EINVAL;
	return ok && buf[0] == SENT8 && buf[1] == SENT8;
}

static void test_no_instance(void)
{
	struct m24c64 d;

	printf("\nNo instance\n");
	check("NULL instance: -EINVAL", refuses(NULL));
	memset(&d, 0, sizeof(d));
	check("zeroed instance (C.calloc): -EINVAL", refuses(&d));
	fake_dev(&d);
	d.magic = M24C64_MAGIC + 1;
	check("another magic: -EINVAL", refuses(&d));
	fake_dev(&d);
	d.bus = NULL;
	check("magic without a bus: -EINVAL", refuses(&d));
	fake_dev(&d);
	d.addr = 0x58;
	check("magic with an address out of 0x50-0x57: -EINVAL", refuses(&d));
}

static void test_arguments(void)
{
	struct m24c64 d, copy;
	uint8_t buf[M24C64_SIZE + 1];
	size_t i;
	int ok;

	printf("\nArgument checks (instance without a bus)\n");
	fake_dev(&d);
	memset(buf, SENT8, sizeof(buf));
	ok = m24c64_read(&d, 0, NULL, 1) == -EINVAL &&
	     m24c64_write(&d, 0, NULL, 1) == -EINVAL &&
	     m24c64_read_id(&d, 0, NULL, 1) == -EINVAL &&
	     m24c64_write_id(&d, 0, NULL, 1) == -EINVAL &&
	     m24c64_read(&d, 0, NULL, 0) == -EINVAL &&
	     m24c64_write_id(&d, 0, NULL, 0) == -EINVAL;
	check("NULL buffer: -EINVAL, also with length 0", ok);

	ok = m24c64_read(&d, 8192, buf, 1) == -EINVAL &&
	     m24c64_read(&d, 8191, buf, 2) == -EINVAL &&
	     m24c64_read(&d, 0, buf, 8193) == -EINVAL &&
	     m24c64_read(&d, 8192, buf, 0) == -EINVAL &&
	     m24c64_read(&d, 0xffffffffu, buf, 1) == -EINVAL &&
	     m24c64_read(&d, 1, buf, (size_t)-1) == -EINVAL &&
	     m24c64_write(&d, 8192, buf, 1) == -EINVAL &&
	     m24c64_write(&d, 8191, buf, 2) == -EINVAL &&
	     m24c64_write(&d, 0, buf, 8193) == -EINVAL &&
	     m24c64_write(&d, 0x1fe0, buf, 33) == -EINVAL &&
	     m24c64_write(&d, 1, buf, (size_t)-1) == -EINVAL;
	check("array: past 8192 or wrapping: -EINVAL, nothing on the bus", ok);
	ok = m24c64_read_id(&d, 32, buf, 1) == -EINVAL &&
	     m24c64_read_id(&d, 31, buf, 2) == -EINVAL &&
	     m24c64_read_id(&d, 0, buf, 33) == -EINVAL &&
	     m24c64_read_id(&d, 10, buf, 23) == -EINVAL &&
	     m24c64_write_id(&d, 32, buf, 1) == -EINVAL &&
	     m24c64_write_id(&d, 31, buf, 2) == -EINVAL &&
	     m24c64_write_id(&d, 0, buf, 33) == -EINVAL &&
	     m24c64_write_id(&d, 1024, buf, 1) == -EINVAL;
	check("identification page: past 32: -EINVAL, nothing on the bus", ok);
	ok = m24c64_read(&d, 0, buf, 0) == 0 &&
	     m24c64_read(&d, 8191, buf, 0) == 0 &&
	     m24c64_write(&d, 100, buf, 0) == 0 &&
	     m24c64_read_id(&d, 31, buf, 0) == 0 &&
	     m24c64_write_id(&d, 0, buf, 0) == 0;
	check("length 0 within range: 0, nothing on the bus", ok);
	ok = 1;
	for (i = 0; i < sizeof(buf); i++)
		ok = ok && buf[i] == SENT8;
	check("... every buffer unchanged", ok);

	/*
	 * One valid read reaches the fake bus: one transfer (no lock of
	 * the library), -ENOTTY from /dev/null, and buf must not change.
	 */
	ok = m24c64_read(&d, 0, buf, 16) == -ENOTTY &&
	     m24c64_read_id(&d, 0, buf, 32) == -ENOTTY;
	check("a read that fails on the bus: its error unchanged", ok);
	ok = 1;
	for (i = 0; i < 32; i++)
		ok = ok && buf[i] == SENT8;
	check("... buffer unchanged", ok);

	/* init: invalid arguments never reach the bus. */
	ok = m24c64_init(NULL, FAKE_BUS, 0x50) == -EINVAL &&
	     m24c64_init(&d, NULL, 0x50) == -EINVAL &&
	     m24c64_init(&d, FAKE_BUS, 0x4f) == -EINVAL &&
	     m24c64_init(&d, FAKE_BUS, 0x58) == -EINVAL &&
	     m24c64_init(&d, FAKE_BUS, 0) == -EINVAL &&
	     m24c64_init(&d, FAKE_BUS, 0x150) == -EINVAL;
	check("init: NULL, address out of 0x50-0x57: -EINVAL", ok);
	memset(&d, 0, sizeof(d));
	copy = d;
	check("init that fails on the bus: its error unchanged",
	      m24c64_init(&d, FAKE_BUS, 0x57) == -ENOTTY);
	check("... instance unchanged", memcmp(&copy, &d, sizeof(d)) == 0);
}

static void test_version(void)
{
	char want[32];

	printf("\nVersion\n");
	snprintf(want, sizeof(want), "%d.%d.%d+", M24C64_VERSION_MAJOR,
		 M24C64_VERSION_MINOR, M24C64_VERSION_PATCH);
	check("m24c64_version() matches the header",
	      strncmp(m24c64_version(), want, strlen(want)) == 0);
	check("public sizes: 8192, pages of 32, identification page 32",
	      M24C64_SIZE == 8192 && M24C64_PAGE_SIZE == 32 &&
	      M24C64_ID_SIZE == 32);
}

static void pure_tests(void)
{
	test_version();
	test_pages();
	test_reads();
	test_header();
	test_ranges();
	test_no_instance();
	test_arguments();
}

#ifndef M24C64_PURE_ONLY
int main(void)
{
	int fd = open("/dev/null", O_RDWR);

	/* A call that hangs on the fake bus must fail the build, not hang it. */
	alarm(60);

	/* Descriptor 0 on /dev/null: see the top of this file. */
	if (fd < 0 || (fd != 0 && dup2(fd, 0) < 0)) {
		printf("cannot put /dev/null on descriptor 0\n");
		return 1;
	}
	if (fd != 0)
		close(fd);
	printf("test_m24c64 %s\n", m24c64_version());
	pure_tests();
	printf("\nRESULT: %s (%d failed)\n", failures ? "FAIL" : "PASS",
	       failures);
	return failures ? 1 : 0;
}
#endif
