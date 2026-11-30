/*
 * Private to the library and to its tests: not installed, not public.
 * m24c64.c and test/test_m24c64.c include it, so the PC tests check the
 * same splitting code the library runs, and build an instance without a
 * bus with the magic.
 */
#ifndef M24C64_PRIVATE_H
#define M24C64_PRIVATE_H

#include <stddef.h>
#include <stdint.h>

/* struct m24c64.magic after a successful m24c64_init: "M24C" */
#define M24C64_MAGIC 0x4d323443u

#define M24C64_ADDR_FIRST 0x50u	/* 1010 000 (p10) */
#define M24C64_ADDR_LAST 0x57u	/* 1010 111 */
#define M24C64_ID_SELECT 0x08u	/* 1011 E2 E1 E0: the identification page */

/*
 * Bytes per read transfer. i2c allows 8192, the whole array, but the
 * adapters time a whole transfer out after about 1 s, which 8194 bytes
 * near at 100 kHz (0.74 s). 256 bytes take 23 ms at 100 kHz and cost 4
 * bytes of overhead each (the device select twice, 2 address bytes).
 */
#define M24C64_READ_CHUNK 256u

/* The wait of a write cycle: twice t_W (5 ms max, p25 and p26). */
#define M24C64_POLL_US 10000L

/* 1 if [offset, offset + len) lies within a space of size bytes. */
static int m24c64_in_range(unsigned offset, size_t len, unsigned size)
{
	return offset < size && len <= (size_t)(size - offset);
}

/* Bytes of the next page write at offset: up to the end of its page. */
static size_t m24c64_page_chunk(unsigned offset, size_t left)
{
	size_t room = M24C64_PAGE_SIZE - offset % M24C64_PAGE_SIZE;

	return left < room ? left : room;
}

/* Bytes of the next read transfer. */
static size_t m24c64_read_chunk(size_t left)
{
	return left < M24C64_READ_CHUNK ? left : M24C64_READ_CHUNK;
}

/*
 * The two address bytes, A15-A8 then A7-A0 (p11, tables 6 and 7). offset
 * is below 8192, so A15-A13 are 0; on the identification page it is below
 * 32, so the first byte is 0 and A10 is 0 (A10 = 1 would be Lock ID, p14).
 */
static void m24c64_header(uint8_t *h, unsigned offset)
{
	h[0] = (uint8_t)(offset >> 8);
	h[1] = (uint8_t)offset;
}

#endif
