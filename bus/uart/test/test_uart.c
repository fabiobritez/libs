/*
 * PC tests of the uart library.
 *
 * Argument checks need nothing. The rest runs on a pseudo-terminal pair of
 * the kernel (posix_openpt): a real tty, not a model of any UART. It has no
 * line speed and no overruns, so it only checks what the library does with
 * a tty: settings asked and read back, bytes in both directions, the time
 * limit of uart_read, flush, the tap, the lock and the second open. If no
 * pty can be made (a container without /dev/pts, an emulator), that part
 * says "skipped" and is not a failure.
 */
#define _DEFAULT_SOURCE
#define _XOPEN_SOURCE 600

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#include "uart.h"

#define SENTINEL 0xa5

static int failures;

static void check(const char *name, int ok)
{
	printf("  %-60s %s\n", name, ok ? "ok" : "FAIL");
	if (!ok)
		failures++;
}

static long ms_since(const struct timespec *t0)
{
	struct timespec t1;

	clock_gettime(CLOCK_MONOTONIC, &t1);
	return (long)(t1.tv_sec - t0->tv_sec) * 1000L +
	       (t1.tv_nsec - t0->tv_nsec) / 1000000L;
}

static int all_bytes(const uint8_t *p, size_t len, uint8_t v)
{
	size_t i;

	for (i = 0; i < len; i++)
		if (p[i] != v)
			return 0;
	return 1;
}

/* --- tap ----------------------------------------------------------------- */

static struct {
	unsigned count;
	int was_write;
	size_t len;
	int null_other;		/* the pointer of the other direction is NULL */
	uint8_t data[64];
	int result;
} tl;

static void tap(void *ctx, const uint8_t *tx, size_t tx_len,
		const uint8_t *rx, size_t rx_len, int result)
{
	const uint8_t *p = tx ? tx : rx;
	size_t n = tx ? tx_len : rx_len;

	(void)ctx;
	tl.count++;
	tl.was_write = tx != NULL;
	tl.len = n;
	tl.null_other = tx ? rx == NULL && rx_len == 0 : tx_len == 0;
	if (p)
		memcpy(tl.data, p, n < sizeof(tl.data) ? n : sizeof(tl.data));
	tl.result = result;
}

/* --- without a tty ------------------------------------------------------- */

static void no_tty(void)
{
	char want[64], tmp[] = "/tmp/test_uart.XXXXXX";
	struct uart *const mark = (struct uart *)&failures;
	struct uart *d = mark;
	uint8_t buf[4];
	size_t got = 7;
	int fd, all;

	printf("Without a tty\n");
	snprintf(want, sizeof(want), "%d.%d.%d+", UART_VERSION_MAJOR,
		 UART_VERSION_MINOR, UART_VERSION_PATCH);
	check("uart_version() matches the header",
	      strncmp(uart_version(), want, strlen(want)) == 0);

	check("open(NULL) gives -EINVAL", uart_open(NULL, 9600, &d) == -EINVAL);
	check("open(path, baud, NULL) gives -EINVAL",
	      uart_open("/dev/null", 9600, NULL) == -EINVAL);
	all = uart_open("/dev/null", 0, &d) == -EINVAL &&
	      uart_open("/dev/null", 12345, &d) == -EINVAL &&
	      uart_open("/dev/null", 4000001, &d) == -EINVAL &&
	      uart_open("/dev/null", 49, &d) == -EINVAL;
	check("a rate with no Bnnn constant gives -EINVAL", all);
	/* The rate is checked before the path: a missing one stays -EINVAL. */
	check("... before the node is opened",
	      uart_open("/dev/does-not-exist", 12345, &d) == -EINVAL);
	check("open of a missing path gives -ENOENT",
	      uart_open("/dev/does-not-exist", 9600, &d) == -ENOENT);
	check("open of /dev/null gives -ENOTTY",
	      uart_open("/dev/null", 9600, &d) == -ENOTTY);
	check("open of a directory gives -EISDIR",
	      uart_open("/", 9600, &d) == -EISDIR);
	fd = mkstemp(tmp);
	if (fd >= 0) {
		check("open of a regular file gives -ENOTTY",
		      uart_open(tmp, 9600, &d) == -ENOTTY);
		close(fd);
		unlink(tmp);
	} else {
		printf("  regular file: cannot create %s, skipped\n", tmp);
	}
	check("failed opens leave the output unchanged", d == mark);

	memset(buf, SENTINEL, sizeof(buf));
	all = uart_close(NULL) == -EINVAL && uart_lock(NULL) == -EINVAL &&
	      uart_unlock(NULL) == -EINVAL &&
	      uart_write(NULL, buf, 1) == -EINVAL &&
	      uart_drain(NULL) == -EINVAL &&
	      uart_read(NULL, buf, 1, 0, &got) == -EINVAL &&
	      uart_flush(NULL) == -EINVAL &&
	      uart_set_tap(NULL, tap, NULL) == -EINVAL;
	check("every function gives -EINVAL for a NULL handle", all);
	check("... and leaves its outputs unchanged",
	      all_bytes(buf, sizeof(buf), SENTINEL) && got == 7);
}

/* --- on a pty ------------------------------------------------------------ */

/* Every rate uart_open accepts, with the constant it must leave. */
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

#define N_RATES (sizeof(rates) / sizeof(rates[0]))

/* Waits up to 1 s for the slave side to have input. */
static int wait_input(int fd)
{
	struct pollfd p;

	p.fd = fd;
	p.events = POLLIN;
	p.revents = 0;
	return poll(&p, 1, 1000) == 1;
}

/* Reads exactly len bytes from fd, waiting up to 1 s for each. */
static int read_all(int fd, uint8_t *buf, size_t len)
{
	size_t n = 0;
	ssize_t k;

	while (n < len) {
		if (!wait_input(fd))
			return 0;
		k = read(fd, buf + n, len - n);
		if (k <= 0)
			return 0;
		n += (size_t)k;
	}
	return 1;
}

struct other {
	struct uart *dev;
	int unlock;
};

static void *other_thread(void *arg)
{
	struct other *o = arg;

	o->unlock = uart_unlock(o->dev);
	return NULL;
}

static void rates_on(const char *slave)
{
	struct termios t;
	struct uart *d;
	size_t i;
	int fd, bad = 0, r;

	/* A descriptor of our own, to read what the library left. */
	fd = open(slave, O_RDWR | O_NOCTTY | O_NONBLOCK);
	if (fd < 0) {
		printf("  rates: cannot open the slave a second time (%s), skipped\n",
		       strerror(errno));
		return;
	}
	for (i = 0; i < N_RATES; i++) {
		r = uart_open(slave, rates[i].baud, &d);
		if (r) {
			printf("  uart_open at %u: %d\n", rates[i].baud, r);
			bad++;
			continue;
		}
		if (tcgetattr(fd, &t) || cfgetospeed(&t) != rates[i].code ||
		    (t.c_cflag & (CSIZE | PARENB | CSTOPB | CRTSCTS)) != CS8 ||
		    (t.c_lflag & (ICANON | ECHO | ISIG)) || (t.c_oflag & OPOST)) {
			printf("  uart_open at %u: not what was asked\n",
			       rates[i].baud);
			bad++;
		}
		uart_close(d);
	}
	close(fd);
	/*
	 * Only the speed and the raw flags tell something: a pty forces
	 * CS8 and CREAD and clears PARENB by itself, so 8N1 here proves
	 * nothing about the library.
	 */
	check("every standard rate gives its Bnnn constant, raw mode", !bad);
}

#define BIG (100 * 1024)

/* Empties the master while uart_write fills the slave. */
struct drainer {
	int m;
	size_t got;
	int same;
};

static void *drainer_fn(void *arg)
{
	struct drainer *d = arg;
	uint8_t b[4096];
	ssize_t k, i;

	d->same = 1;
	while (d->got < BIG && wait_input(d->m)) {
		k = read(d->m, b, sizeof(b));
		if (k <= 0)
			break;
		for (i = 0; i < k; i++)
			if (b[i] != (uint8_t)((d->got + (size_t)i) * 7))
				d->same = 0;
		d->got += (size_t)k;
	}
	return NULL;
}

/* Three bytes, then the master goes away in the middle of a read. */
static void *hangup_fn(void *arg)
{
	int m = *(int *)arg;
	struct timespec t = { 0, 100000000L };

	if (write(m, "abc", 3) != 3)
		return NULL;
	nanosleep(&t, NULL);
	close(m);
	return NULL;
}

static void on_pty(void)
{
	static const uint8_t hello[] = { 'h', 'e', 'l', 'l', 'o', '\n', 0x00,
					 0xff, 0x03, 0x11, 0x13, '\r' };
	struct uart *const mark = (struct uart *)&failures;
	struct uart *dev = NULL, *d2 = mark;
	struct timespec t0;
	struct other o;
	pthread_t th;
	uint8_t buf[64], in[64];
	const char *slave;
	size_t got;
	long ms;
	int m, r, all;

	printf("On a pseudo-terminal\n");
	m = posix_openpt(O_RDWR | O_NOCTTY);
	if (m < 0 || grantpt(m) || unlockpt(m) || !(slave = ptsname(m))) {
		printf("  no pty here (%s): skipped\n", strerror(errno));
		if (m >= 0)
			close(m);
		return;
	}
	/* A master without a usable slave (an emulator, a sandbox). */
	r = open(slave, O_RDWR | O_NOCTTY | O_NONBLOCK);
	if (r < 0) {
		printf("  cannot open the pty slave %s (%s): skipped\n", slave,
		       strerror(errno));
		close(m);
		return;
	}
	close(r);

	rates_on(slave);

	r = uart_open(slave, 115200, &dev);
	check("uart_open of the pty slave at 115200", r == 0);
	if (r) {
		close(m);
		return;
	}

	r = uart_open(slave, 115200, &d2);
	check("second uart_open of the same node gives -EBUSY", r == -EBUSY);
	check("... and leaves the output unchanged", d2 == mark);

	check("uart_set_tap gives 0", uart_set_tap(dev, tap, NULL) == 0);
	tl.count = 0;
	memset(buf, SENTINEL, sizeof(buf));
	got = 7;
	all = uart_write(dev, NULL, 1) == -EINVAL &&
	      uart_write(dev, buf, 0) == -EINVAL &&
	      uart_read(dev, NULL, 1, 0, &got) == -EINVAL &&
	      uart_read(dev, buf, 0, 0, &got) == -EINVAL &&
	      uart_read(dev, buf, 1, 0, NULL) == -EINVAL;
	check("NULL buffers or length 0 give -EINVAL", all);
	check("... with outputs unchanged and no tap call",
	      all_bytes(buf, sizeof(buf), SENTINEL) && got == 7 &&
	      tl.count == 0);

	/* Raw: control bytes and CR/LF go through untouched. */
	r = uart_write(dev, hello, sizeof(hello));
	check("uart_write gives 0", r == 0);
	check("tap: one call, the bytes written, rx NULL, 0",
	      tl.count == 1 && tl.was_write && tl.len == sizeof(hello) &&
	      tl.null_other && !memcmp(tl.data, hello, sizeof(hello)) &&
	      tl.result == 0);
	check("uart_drain gives 0", uart_drain(dev) == 0);
	check("the other end reads exactly those bytes",
	      read_all(m, in, sizeof(hello)) && !memcmp(in, hello, sizeof(hello)));

	if (write(m, hello, sizeof(hello)) != (ssize_t)sizeof(hello))
		check("write on the master", 0);
	got = 0;
	memset(buf, SENTINEL, sizeof(buf));
	tl.count = 0;
	r = uart_read(dev, buf, sizeof(hello), 1000, &got);
	check("uart_read gives every byte written at the other end",
	      r == 0 && got == sizeof(hello) && !memcmp(buf, hello, got));
	check("tap: one call, the bytes read, tx NULL, 0",
	      tl.count == 1 && !tl.was_write && tl.len == got &&
	      tl.null_other && !memcmp(tl.data, hello, got) && tl.result == 0);

	/* Fewer bytes than asked: 0, *got short, after the time limit. */
	if (write(m, hello, 3) != 3)
		check("write on the master", 0);
	clock_gettime(CLOCK_MONOTONIC, &t0);
	got = 0;
	r = uart_read(dev, buf, sizeof(buf), 100, &got);
	ms = ms_since(&t0);
	printf("  short read: %d, got %u in %ld ms\n", r, (unsigned)got, ms);
	check("time out is not an error: 0 with the 3 bytes there were",
	      r == 0 && got == 3 && !memcmp(buf, hello, 3));
	check("... after the time asked (100 ms), not much later",
	      ms >= 99 && ms < 1000);

	clock_gettime(CLOCK_MONOTONIC, &t0);
	got = 7;
	r = uart_read(dev, buf, sizeof(buf), 0, &got);
	ms = ms_since(&t0);
	check("timeout 0 with nothing there: 0, got 0, at once",
	      r == 0 && got == 0 && ms < 50);
	check("tap: rx NULL and length 0 when nothing came",
	      tl.null_other && tl.len == 0 && tl.result == 0);

	/* Flush: what arrived and was not read is gone. */
	if (write(m, hello, sizeof(hello)) != (ssize_t)sizeof(hello))
		check("write on the master", 0);
	{
		int fd = open(slave, O_RDONLY | O_NOCTTY | O_NONBLOCK);

		if (fd >= 0) {
			wait_input(fd);
			close(fd);
		}
	}
	check("uart_flush gives 0", uart_flush(dev) == 0);
	got = 7;
	r = uart_read(dev, buf, sizeof(buf), 50, &got);
	check("... and a read after it finds nothing", r == 0 && got == 0);

	tl.count = 0;
	uart_set_tap(dev, NULL, NULL);
	uart_read(dev, buf, 1, 0, &got);
	check("NULL removes the tap", tl.count == 0);

	all = uart_lock(dev) == 0 && uart_lock(dev) == 0 &&
	      uart_write(dev, hello, 1) == 0 &&
	      uart_read(dev, buf, 1, 1000, &got) == 0 &&
	      uart_unlock(dev) == 0 && uart_unlock(dev) == 0;
	check("lock twice, write and read with it held, unlock twice", all);
	read_all(m, in, 1);
	check("unlock without lock gives -EPERM", uart_unlock(dev) == -EPERM);
	if (uart_lock(dev) == 0) {
		o.dev = dev;
		o.unlock = 1;
		if (pthread_create(&th, NULL, other_thread, &o) == 0) {
			pthread_join(th, NULL);
			check("unlock from another thread gives -EPERM",
			      o.unlock == -EPERM);
		}
		r = uart_close(dev);
		check("close while held gives -EBUSY", r == -EBUSY);
		uart_unlock(dev);
	}

	/* More than the kernel holds: write waits in poll(POLLOUT). */
	{
		static uint8_t big[BIG];
		struct drainer dr;
		size_t i;

		for (i = 0; i < BIG; i++)
			big[i] = (uint8_t)(i * 7);
		dr.m = m;
		dr.got = 0;
		if (pthread_create(&th, NULL, drainer_fn, &dr) == 0) {
			r = uart_write(dev, big, BIG);
			pthread_join(th, NULL);
			check("uart_write of 100 KiB while the other end empties it",
			      r == 0 && dr.got == BIG && dr.same);
		} else {
			check("start a thread", 0);
		}

		/* A read longer than any internal piece, in one call. */
		if (write(m, big, 1000) != 1000)
			check("write on the master", 0);
		got = 0;
		r = uart_read(dev, big + 1000, 1000, 1000, &got);
		check("uart_read of 1000 bytes in one call",
		      r == 0 && got == 1000 && !memcmp(big, big + 1000, 1000));
	}

	/*
	 * Three bytes come, then the other end goes away while the read
	 * waits for more: the bytes are returned with 0, and the hang-up
	 * shows on the next call.
	 */
	if (pthread_create(&th, NULL, hangup_fn, &m) == 0) {
		got = 0;
		memset(buf, SENTINEL, sizeof(buf));
		r = uart_read(dev, buf, 10, 2000, &got);
		pthread_join(th, NULL);
		printf("  read across the hang-up: %d, got %u\n", r,
		       (unsigned)got);
		check("bytes before a hang-up: 0 with the 3 bytes",
		      r == 0 && got == 3 && !memcmp(buf, "abc", 3));
		got = 7;
		memset(buf, SENTINEL, sizeof(buf));
		r = uart_read(dev, buf, sizeof(buf), 200, &got);
		printf("  next read: %d\n", r);
		check("next read on the hung-up tty gives -EIO, outputs unchanged",
		      r == -EIO && got == 7 && all_bytes(buf, sizeof(buf), SENTINEL));
	} else {
		check("start a thread", 0);
		close(m);
	}

	check("close", uart_close(dev) == 0);
}

int main(void)
{
	setvbuf(stdout, NULL, _IOLBF, 0);
	printf("test_uart %s\n", uart_version());
	no_tty();
	on_pty();
	printf("RESULT: %s (%d failed)\n", failures ? "FAIL" : "PASS", failures);
	return failures ? 1 : 0;
}
