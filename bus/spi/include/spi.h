/*
 * spi - SPI transport over Linux spidev.
 *
 * Every function returns 0 or -errno. An error from the kernel reaches the
 * caller unchanged, and on error no output is written.
 */
#ifndef DRIVERS_SPI_H
#define DRIVERS_SPI_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SPI_VERSION_MAJOR 0
#define SPI_VERSION_MINOR 3
#define SPI_VERSION_PATCH 0

/* One open spidev node, that is, one chip select. Opaque: only spi_open
 * creates it. */
struct spi;

/* "MAJOR.MINOR.PATCH+<commit>" */
const char *spi_version(void);

/*
 * Opens a node by path ("/dev/spidev2.0"). The path must be a spidev node:
 * the check is an ioctl, which another character device may act on.
 * Errors: those of open(2) (-ENOENT, -EACCES, -EISDIR, ...); -ENOTTY if
 * the file does not answer the spidev ioctl; -EBUSY if the node is already
 * open through this library, in this process or in another one (an
 * advisory flock). Changes no setting of the node. A handle must not be
 * used in a child after fork().
 */
int spi_open(const char *path, struct spi **out);

/*
 * Like close(2) and free(): no other thread may use the handle during or
 * after the call. Returns -EBUSY without closing if the handle is held;
 * that catches some misuse, it is not a protection.
 */
int spi_close(struct spi *dev);

/*
 * Holds the handle (one chip select, not the whole bus) for a sequence.
 * The mutex is recursive: every function of this library, and of the
 * libraries built on it, works with it held. spi_unlock gives -EPERM if
 * the calling thread does not hold the handle.
 */
int spi_lock(struct spi *dev);
int spi_unlock(struct spi *dev);

/*
 * Sets clock polarity and phase (mode 0 to 3) and keeps every other mode
 * flag of the node. This changes node state in the kernel: it applies to
 * every user of the node, persists after spi_close, and whoever opens the
 * node next inherits it.
 */
int spi_set_mode(struct spi *dev, unsigned mode);

/*
 * One transfer of len bytes, full
 * duplex, at the node's speed, chip select asserted from start to end (on
 * the DesignWare controller only while its FIFO does not run dry; see
 * LEEME.md). tx NULL sends zeros; rx NULL discards what arrives; not both.
 * 1 <= len <= 4096, and -EMSGSIZE above. Words are always 8 bits. tx and
 * rx may be the same buffer.
 */
int spi_xfer(struct spi *dev, const uint8_t *tx, uint8_t *rx, size_t len);

/*
 * Like spi_xfer, in 16-bit words: one SPI_IOC_MESSAGE(1) of `words` words
 * at the node's speed. Each value is the word as it goes on the wire, most
 * significant bit first (0x1200 sends 0001 0010 0000 0000); on this
 * little-endian ARM that is the uint16_t as the CPU holds it. 1 <= words <= 2048, and -EMSGSIZE above.
 *
 * Chip select across the words of one call: the FPGA block (spi_altera)
 * keeps it asserted for the whole call, and each word is one frame of the
 * hardware; the DesignWare keeps it asserted only while its FIFO does not
 * run dry (see LEEME.md). A chip that needs chip select per frame, like the
 * ADS7953, takes one word per call, with spi_lock around a sequence.
 *
 * On a block whose word is 16 bits wide, use this one, not spi_xfer: each
 * byte of spi_xfer would go out as a 16-bit frame of its own.
 */
int spi_xfer16(struct spi *dev, const uint16_t *tx, uint16_t *rx,
	       size_t words);

/*
 * Tap: called after every spi_xfer and spi_xfer16 that passed argument
 * checks, with the handle held and with the value the function returns;
 * also when the kernel failed before any frame went out (-EFAULT).
 * bits is 8 (tx and rx point to uint8_t) or 16 (to uint16_t); words is the
 * count asked for. tx is NULL when the caller passed NULL (zeros went out).
 * rx is NULL unless result is 0 and the caller asked for rx. tx is what
 * was sent even if the caller's rx is the same buffer. The pointers are
 * valid only during the call. The tap must be short and must not call the
 * handle. One tap per handle; NULL removes it.
 */
int spi_set_tap(struct spi *dev,
		void (*fn)(void *ctx, unsigned bits, const void *tx,
			   const void *rx, size_t words, int result),
		void *ctx);

#ifdef __cplusplus
}
#endif

#endif
