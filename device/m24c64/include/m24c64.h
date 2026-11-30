/*
 * m24c64 - M24C64 64-Kbit I2C EEPROM (8192 bytes, 32-byte pages), over
 * the i2c library. Also the identification page of the M24C64-D.
 *
 * An EEPROM is memory, not a register map: there is no register layer.
 * read and write take a byte offset and a length; the library splits them
 * into transfers and pages. Nothing is cached, verified, compared or
 * formatted: a write writes and nothing more, a read reads.
 *
 * Every function returns 0 or -errno; on error no output is written. An
 * error of i2c reaches the caller unchanged: a NACK is -EREMOTEIO, -EIO or
 * -ENXIO depending on the adapter.
 *
 * Two-byte addressing. Every read and write sends two address bytes. On an
 * EEPROM of another family that takes ONE address byte, the second byte
 * arrives as data of a write; whether that chip then writes it is not in
 * this chip's datasheet. Use this library only at an address known to hold
 * an M24C64 (or another two-byte-addressed EEPROM with 32-byte pages).
 * m24c64_init sends no address byte, and cannot tell the two apart.
 *
 * The library allocates nothing, opens nothing, has no mutex of its own
 * and never sleeps: it holds the bus mutex (i2c_lock) for each sequence.
 * Every function is safe from several threads on the same instance, and
 * works with the bus already held by the caller. m24c64_init is like
 * open(): nothing else may use the instance while it runs.
 */
#ifndef DRIVERS_M24C64_H
#define DRIVERS_M24C64_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define M24C64_VERSION_MAJOR 0
#define M24C64_VERSION_MINOR 1
#define M24C64_VERSION_PATCH 0

/* Memory array: offsets 0 to 8191. Pages of 32 bytes (datasheet p1, p13). */
#define M24C64_SIZE 8192u
#define M24C64_PAGE_SIZE 32u

/* Identification page of the M24C64-D: offsets 0 to 31 (p14). */
#define M24C64_ID_SIZE 32u

/* From i2c.h. */
struct i2c;

/*
 * One chip. The application declares it (Go: C.calloc) and m24c64_init
 * fills it; the fields are read-only for the application. Without the magic
 * that m24c64_init sets, every function gives -EINVAL.
 */
struct m24c64 {
	unsigned magic;
	struct i2c *bus;
	unsigned addr;		/* 7-bit address of the array, 0x50 to 0x57 */
};

/* "MAJOR.MINOR.PATCH+<commit>" */
const char *m24c64_version(void);

/*
 * addr is 0x50 to 0x57 (1010 E2 E1 E0, p10); anything else is -EINVAL.
 * The chip has no identification: init cannot tell an M24C64 from another
 * device, so it never gives -ENODEV. It makes one current address read of
 * one byte (p17): no address byte, nothing written; the byte is discarded
 * and the chip's address counter moves by one. It only checks that
 * something answers at addr. dev changes only on success. Errors:
 *   -EINVAL  NULL pointer, addr out of range
 *   else     the error of the bus, unchanged: a NACK if nothing answers,
 *            or if the chip is in a write cycle (it answers nothing
 *            then, p11; t_W is up to 5 ms, p25)
 */
int m24c64_init(struct m24c64 *dev, struct i2c *bus, unsigned addr);

/*
 * Reads len bytes of the array from offset: random address read and
 * sequential read (p17), in transfers of up to 256 bytes, with the bus
 * held for the whole read. offset is 0 to 8191 and len at most
 * 8192 - offset: the read never wraps to 0 (-EINVAL). len 0 gives 0 and
 * touches nothing. On error buf is unchanged. A read of more than 256
 * bytes uses about 8 KB of stack (it reads into a buffer of its own).
 * Worst case, 8192 bytes hold the bus about 0.75 s at 100 kHz.
 */
int m24c64_read(struct m24c64 *dev, unsigned offset, uint8_t *buf,
		size_t len);

/*
 * Writes len bytes to the array from offset, one page write per 32-byte
 * page the range touches (never a roll-over, p13). After each page it
 * waits for the write cycle by polling for ACK (p15): a random read of one
 * byte, repeated until the chip answers, at most 10 ms (twice t_W, p25).
 * The bus is held for each page and its wait, and free between pages: a
 * write of several pages is not atomic for other threads (hold i2c_lock
 * around it for that). Same range rules as read; len 0 gives 0.
 * It reads nothing before, verifies nothing after, compares nothing.
 * Errors:
 *   -EINVAL       NULL pointer, range out of the array
 *   -EINPROGRESS  a page was sent and the chip still did not answer
 *                 10 ms later; later pages not sent
 *   else          the error of the bus, unchanged. With WC high the chip
 *                 NACKs the first data byte (p5, p13): the caller sees the
 *                 adapter's NACK code, the same as an absent chip, and
 *                 nothing is written
 * On error the pages before the failed one are written; the failed one may
 * be unwritten or, if the transfer broke midway, unknown; the rest are not
 * sent. After an error the chip may still be in its write cycle for up to
 * 5 ms and NACK whatever comes.
 * Every page write costs one write cycle of that page (endurance, p21).
 */
int m24c64_write(struct m24c64 *dev, unsigned offset, const uint8_t *buf,
		 size_t len);

/*
 * The identification page of an M24C64-D, at addr + 8 (1011 E2 E1 E0,
 * p10): read_id as a random read, write_id as one page write and its wait,
 * like write. offset is 0 to 31 and offset + len at most 32 (-EINVAL).
 * A10 is always sent as 0: A10 = 1 is the Lock ID instruction (p14), which
 * this library never sends. Locking the page is irreversible and not
 * offered; neither is reading the lock status (p17), which needs a START
 * and a STOP right after a data byte that i2c cannot emit.
 * addr + 8 (0x58 to 0x5F) may belong to another chip on the bus: only the
 * application knows. What a chip without the page (no -D) answers there is
 * not in the datasheet. With the page locked, the chip NACKs the data
 * bytes (p14): the error of the bus, as with WC high.
 */
int m24c64_read_id(struct m24c64 *dev, unsigned offset, uint8_t *buf,
		   size_t len);
int m24c64_write_id(struct m24c64 *dev, unsigned offset, const uint8_t *buf,
		    size_t len);

#ifdef __cplusplus
}
#endif

#endif
