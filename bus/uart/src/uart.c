/* CRTSCTS and the rates above 38400 are not POSIX. */
#define _DEFAULT_SOURCE
#define _POSIX_C_SOURCE 200809L

#include "uart.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <pthread.h>
#include <stdlib.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>
#include <sys/file.h>

#ifndef BUILD_COMMIT
#define BUILD_COMMIT "unknown"
#endif

#define STR_(x) #x
#define STR(x) STR_(x)

/* What uart_open asks of c_cflag, and the bits it checks afterwards. */
#define CFLAG_MASK (CSIZE | PARENB | CSTOPB | CRTSCTS | CREAD | CLOCAL)
#define CFLAG_WANT (CS8 | CREAD | CLOCAL)
#define IFLAG_OFF (IGNBRK | BRKINT | IGNPAR | PARMRK | INPCK | ISTRIP | \
		   INLCR | IGNCR | ICRNL | IXON | IXOFF | IXANY)
#define LFLAG_OFF (ISIG | ICANON | ECHO | ECHOE | ECHOK | ECHONL | IEXTEN)

struct uart {
	pthread_mutex_t mutex;
	/* Everything below is guarded by mutex. */
	int fd;
	void (*tap)(void *ctx, const uint8_t *tx, size_t tx_len,
		    const uint8_t *rx, size_t rx_len, int result);
	void *tap_ctx;
};

/* The standard rates of Linux termios; anything else needs BOTHER. */
static const struct {
	unsigned baud;
	speed_t code;
} rates[] = {
	{ 50, B50 }, { 75, B75 }, { 110, B110 }, { 134, B134 },
	{ 150, B150 }, { 200, B200 }, { 300, B300 }, { 600, B600 },
	{ 1200, B1200 }, { 1800, B1800 }, { 2400, B2400 }, { 4800, B4800 },
	{ 9600, B9600 }, { 19200, B19200 }, { 38400, B38400 },
	{ 57600, B57600 }, { 115200, B115200 }, { 230400, B230400 },
	{ 460800, B460800 }, { 500000, B500000 }, { 576000, B576000 },
	{ 921600, B921600 }, { 1000000, B1000000 }, { 1152000, B1152000 },
	{ 1500000, B1500000 }, { 2000000, B2000000 }, { 2500000, B2500000 },
	{ 3000000, B3000000 }, { 3500000, B3500000 }, { 4000000, B4000000 },
};

const char *uart_version(void)
{
	return STR(UART_VERSION_MAJOR) "." STR(UART_VERSION_MINOR) "."
	       STR(UART_VERSION_PATCH) "+" BUILD_COMMIT;
}

static int take(struct uart *dev)
{
	return -pthread_mutex_lock(&dev->mutex);
}

static void release(struct uart *dev)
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

/* 0 (B0, hang up) is never a valid answer: it is not in the table. */
static speed_t rate_code(unsigned baud)
{
	size_t i;

	for (i = 0; i < sizeof(rates) / sizeof(rates[0]); i++)
		if (rates[i].baud == baud)
			return rates[i].code;
	return B0;
}

static void make_raw(struct termios *t, speed_t code)
{
	t->c_iflag &= ~(tcflag_t)IFLAG_OFF;
	t->c_oflag &= ~(tcflag_t)OPOST;
	t->c_lflag &= ~(tcflag_t)LFLAG_OFF;
	t->c_cflag &= ~(tcflag_t)CFLAG_MASK;
	t->c_cflag |= CFLAG_WANT;
	/*
	 * VMIN 1: with VMIN and VTIME both 0, a read with nothing to give
	 * returns 0, the same as a hang-up. With O_NONBLOCK it gives EAGAIN.
	 */
	t->c_cc[VMIN] = 1;
	t->c_cc[VTIME] = 0;
	cfsetospeed(t, code);
	cfsetispeed(t, code);
}

/* What the driver kept is what was asked, in the bits that matter. */
static int kept(const struct termios *t, speed_t code)
{
	return cfgetospeed(t) == code &&
	       (t->c_cflag & CFLAG_MASK) == CFLAG_WANT &&
	       !(t->c_iflag & IFLAG_OFF) && !(t->c_oflag & OPOST) &&
	       !(t->c_lflag & LFLAG_OFF) && t->c_cc[VMIN] == 1 &&
	       t->c_cc[VTIME] == 0;
}

int uart_open(const char *path, unsigned baud, struct uart **out)
{
	struct termios old, t;
	struct uart *dev;
	speed_t code;
	int fd, r;

	if (!path || !out)
		return -EINVAL;
	code = rate_code(baud);
	if (code == B0)
		return -EINVAL;

	/*
	 * O_NONBLOCK: open does not wait for carrier, and read and write
	 * wait in poll(), where the time can be bounded. O_NOCTTY: the port
	 * never becomes the controlling terminal of the caller.
	 */
	fd = open(path, O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
	if (fd < 0)
		return -errno;
	/* Read-only probe. A regular file, a FIFO or /dev/null: -ENOTTY. */
	if (tcgetattr(fd, &old) < 0) {
		r = -errno;
		goto fail_fd;
	}
	/*
	 * Two handles would mean two mutexes for one port. flock() conflicts
	 * between two open() even in the same process; it is advisory, so it
	 * does not stop a program that does not take it.
	 */
	if (flock(fd, LOCK_EX | LOCK_NB) < 0) {
		r = errno == EWOULDBLOCK ? -EBUSY : -errno;
		goto fail_fd;
	}

	/*
	 * tcsetattr succeeds if the driver took any part of the request, so
	 * the only way to know is to read it back. A driver that keeps a
	 * speed it cannot produce is not caught here (LEEME.md).
	 */
	t = old;
	make_raw(&t, code);
	if (tcsetattr(fd, TCSANOW, &t) < 0) {
		r = -errno;
		goto fail_restore;
	}
	if (tcgetattr(fd, &t) < 0) {
		r = -errno;
		goto fail_restore;
	}
	if (!kept(&t, code)) {
		r = -EOPNOTSUPP;
		goto fail_restore;
	}

	dev = calloc(1, sizeof(*dev));
	if (!dev) {
		r = -ENOMEM;
		goto fail_restore;
	}
	r = init_mutex(&dev->mutex);
	if (r) {
		free(dev);
		goto fail_restore;
	}
	dev->fd = fd;

	*out = dev;
	return 0;

fail_restore:
	/* Best effort: the error the caller gets is the first one. */
	tcsetattr(fd, TCSANOW, &old);
fail_fd:
	close(fd);
	return r;
}

int uart_close(struct uart *dev)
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

int uart_lock(struct uart *dev)
{
	if (!dev)
		return -EINVAL;
	return take(dev);
}

int uart_unlock(struct uart *dev)
{
	if (!dev)
		return -EINVAL;
	/* -EPERM if this thread does not hold the handle. */
	return -pthread_mutex_unlock(&dev->mutex);
}

/* Waits for events on the descriptor; ms < 0 waits for ever. */
static int wait_fd(int fd, short events, int ms)
{
	struct pollfd p;
	int r;

	p.fd = fd;
	p.events = events;
	p.revents = 0;
	r = poll(&p, 1, ms);
	return r < 0 ? -errno : r;
}

int uart_write(struct uart *dev, const uint8_t *buf, size_t len)
{
	size_t n = 0;
	ssize_t k;
	int r;

	if (!dev || !buf || !len)
		return -EINVAL;
	r = take(dev);
	if (r)
		return r;

	/*
	 * EINTR is passed up, never retried here: the caller may want to
	 * stop. The bytes already taken are on their way; the tap says how
	 * many.
	 */
	while (n < len) {
		k = write(dev->fd, buf + n, len - n);
		if (k > 0) {
			n += (size_t)k;
			continue;
		}
		if (k == 0) {
			r = -EIO;
			break;
		}
		if (errno != EAGAIN && errno != EWOULDBLOCK) {
			r = -errno;
			break;
		}
		r = wait_fd(dev->fd, POLLOUT, -1);
		if (r < 0)
			break;
		r = 0;
	}

	/* tx is buf even when nothing was taken: tx != NULL marks a write. */
	if (dev->tap)
		dev->tap(dev->tap_ctx, buf, n, NULL, 0, r);
	release(dev);
	return r;
}

int uart_drain(struct uart *dev)
{
	int r;

	if (!dev)
		return -EINVAL;
	r = take(dev);
	if (r)
		return r;
	r = tcdrain(dev->fd) ? -errno : 0;
	release(dev);
	return r;
}

/* Milliseconds left until end, rounded up so poll never wakes up early. */
static int ms_left(const struct timespec *end)
{
	struct timespec now;
	long long ns;

	clock_gettime(CLOCK_MONOTONIC, &now);
	ns = (long long)(end->tv_sec - now.tv_sec) * 1000000000LL +
	     (end->tv_nsec - now.tv_nsec);
	if (ns <= 0)
		return 0;
	ns = (ns + 999999) / 1000000;
	return ns > INT_MAX ? INT_MAX : (int)ns;
}

int uart_read(struct uart *dev, uint8_t *buf, size_t len,
	      unsigned timeout_ms, size_t *got)
{
	struct timespec end;
	size_t n = 0;
	ssize_t k;
	int r, ms;

	if (!dev || !buf || !len || !got)
		return -EINVAL;
	r = take(dev);
	if (r)
		return r;

	/* CLOCK_MONOTONIC: the board's clock starts in 1970 and may jump. */
	clock_gettime(CLOCK_MONOTONIC, &end);
	end.tv_sec += (time_t)(timeout_ms / 1000);
	end.tv_nsec += (long)(timeout_ms % 1000) * 1000000L;
	if (end.tv_nsec >= 1000000000L) {
		end.tv_sec++;
		end.tv_nsec -= 1000000000L;
	}

	/*
	 * Straight into the caller's buffer: n_tty's read(2) either returns
	 * the bytes it copied or fails having copied none, so a failure here
	 * writes nothing, and once a byte is in buf the result is 0.
	 */
	while (n < len) {
		k = read(dev->fd, buf + n, len - n);
		if (k > 0) {
			n += (size_t)k;
			continue;
		}
		/* With VMIN 1, 0 is end of file: the tty hung up. */
		if (k == 0) {
			r = -EIO;
			break;
		}
		if (errno != EAGAIN && errno != EWOULDBLOCK) {
			r = -errno;
			break;
		}
		/*
		 * If another reader took the bytes poll() saw, read gives
		 * EAGAIN again and this loops until the time is up: the
		 * limit still holds.
		 */
		ms = ms_left(&end);
		if (!ms)
			break;
		r = wait_fd(dev->fd, POLLIN, ms);
		if (r < 0)
			break;
		r = 0;
	}

	/*
	 * Bytes already read are never dropped to report an error. A
	 * lasting error (a hang-up) shows again on the next call; a passing
	 * one (EINTR) is gone.
	 */
	if (n)
		r = 0;
	if (!r)
		*got = n;
	if (dev->tap)
		dev->tap(dev->tap_ctx, NULL, 0, n ? buf : NULL, n, r);
	release(dev);
	return r;
}

int uart_flush(struct uart *dev)
{
	int r;

	if (!dev)
		return -EINVAL;
	r = take(dev);
	if (r)
		return r;
	r = tcflush(dev->fd, TCIFLUSH) ? -errno : 0;
	release(dev);
	return r;
}

int uart_set_tap(struct uart *dev,
		 void (*fn)(void *ctx, const uint8_t *tx, size_t tx_len,
			    const uint8_t *rx, size_t rx_len, int result),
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
