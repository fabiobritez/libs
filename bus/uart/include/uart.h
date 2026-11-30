/*
 * uart - UART transport over a Linux tty (termios).
 *
 * A byte stream, nothing more: no framing, no protocol. The port is set to
 * raw 8N1 with no flow control at the speed asked for.
 *
 * Every function returns 0 or -errno. An error from the kernel reaches the
 * caller unchanged, and on error no output is written.
 */
#ifndef DRIVERS_UART_H
#define DRIVERS_UART_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define UART_VERSION_MAJOR 0
#define UART_VERSION_MINOR 1
#define UART_VERSION_PATCH 0

/* One open tty node. Opaque: only uart_open creates it. */
struct uart;

/* "MAJOR.MINOR.PATCH+<commit>" */
const char *uart_version(void);

/*
 * Opens a tty by path ("/dev/ttyAL0") and sets it to raw 8N1, no flow
 * control, receiver on, modem lines ignored, at baud (a standard rate,
 * 50 to 4000000). Then it reads the settings back.
 * Errors: -EINVAL for a rate with no Bnnn constant, before touching the
 * node; those of open(2) (-ENOENT, -EACCES, -EISDIR, ...); -ENOTTY if the
 * file is not a tty; -EBUSY if the node is already open through this
 * library, in this process or in another one (an advisory flock);
 * -EOPNOTSUPP if the driver did not keep the speed or 8N1 / no flow
 * control, and then the previous settings are put back. The settings are
 * node state in the kernel: they stay after uart_close. A driver may keep
 * a speed it cannot produce (see LEEME.md). A handle must not be used in a
 * child after fork().
 */
int uart_open(const char *path, unsigned baud, struct uart **out);

/*
 * Like close(2) and free(): no other thread may use the handle during or
 * after the call. Returns -EBUSY without closing if the handle is held;
 * that catches some misuse, it is not a protection.
 */
int uart_close(struct uart *dev);

/*
 * Holds the handle for a sequence (a question and its answer). The mutex
 * is recursive: every function of this library works with it held.
 * uart_unlock gives -EPERM if the calling thread does not hold the handle.
 */
int uart_lock(struct uart *dev);
int uart_unlock(struct uart *dev);

/*
 * Hands all len bytes to the kernel, waiting while its output buffer is
 * full, or fails. Returning 0 does not mean the bytes left the wire. On
 * error some bytes may have been taken already; the tap sees how many.
 * len >= 1.
 */
int uart_write(struct uart *dev, const uint8_t *buf, size_t len);

/*
 * Waits until the kernel has handed every byte written to the driver
 * (tcdrain). Whether the last one has also left the wire depends on the
 * driver: altera_uart returns with up to two bytes still going out
 * (LEEME.md).
 */
int uart_drain(struct uart *dev);

/*
 * Reads up to len bytes, waiting at most timeout_ms in total (0: only what
 * is already there). Running out of time is not an error: 0 with *got < len,
 * possibly 0. If an error comes after some bytes were read, those bytes are
 * returned with 0; a lasting error (a hang-up) shows again on the next
 * call, a passing one (-EINTR) is lost. -errno only when nothing was read,
 * and then buf and *got are unchanged. -EIO if the tty hung up. The handle
 * is held while waiting. len >= 1.
 */
int uart_read(struct uart *dev, uint8_t *buf, size_t len,
	      unsigned timeout_ms, size_t *got);

/* Discards what was received and not read yet (tcflush, input only). */
int uart_flush(struct uart *dev);

/*
 * Tap: called after every uart_write and uart_read that passed argument
 * checks, with the handle held and with the value the function returns.
 * After a write, tx and tx_len are the bytes the kernel took (on error,
 * maybe fewer than asked, even 0: tx is still the caller's buffer) and rx
 * is NULL. After a read, tx is NULL and rx and rx_len are the bytes
 * returned (NULL and 0 if none). tx != NULL tells a write from a read. The pointers are
 * valid only during the call. The tap must be short and must not call the
 * handle. One tap per handle; NULL removes it.
 */
int uart_set_tap(struct uart *dev,
		 void (*fn)(void *ctx, const uint8_t *tx, size_t tx_len,
			    const uint8_t *rx, size_t rx_len, int result),
		 void *ctx);

#ifdef __cplusplus
}
#endif

#endif
