/*
 * uart_check - board test of the uart library.
 *
 * By default it transmits nothing: nobody knows what is on the other end
 * of the line. It opens one tty node (-d, /dev/ttyAL0 as a reference),
 * shows the settings the kernel holds, opens it through the library at the
 * speed asked (-b; by default the node's current one), shows what the
 * driver kept, how many bytes were waiting, and tests everything that does
 * not put a byte on the line: argument checks, reads with a time limit,
 * flush, the tap, the second open, the lock with several threads. It
 * counts the bytes the driver sent during the run (TIOCGICOUNT): it must
 * be none. At the end it puts the node's settings back as they were.
 *
 * It does not touch a node that is a system console or that another
 * process has open.
 *
 * Options that do more, one speed after another (-b may be repeated):
 *   -r secs  listen and dump what arrives in hex (transmits nothing);
 *   -t       transmit a pattern and time it: the real bit rate;
 *   -l       loop TX to RX (a wire or an internal loop): bursts of several
 *            sizes compared byte by byte, the time of a one-byte round
 *            trip, and a reader and a writer in two threads.
 *
 * Exit status: 0 if every check passed, 1 otherwise, also when the node
 * could not be tested. Lines marked "ok" or "FAIL" are checks; everything
 * else is a report. SUMMARY lines have a fixed format, for grep.
 */
#define _DEFAULT_SOURCE
#define _POSIX_C_SOURCE 200809L

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <linux/serial.h>

#include "uart.h"

#define DEFAULT_NODE "/dev/ttyAL0"
#define BAUDS_MAX 8
#define THREADS 4
#define THREAD_ROUNDS 1000
#define SENTINEL 0xa5
#define BUF_MAX 65536
#define DEFAULT_BYTES 4096
#define LISTEN_MAX 3600
/* Bytes shown by -r; the count covers everything. */
#define DUMP_MAX 4096
#define LAT_ROUNDS 20
#define CHUNK_W 64
#define LOOP_MAX 16384
/* Room to catch bytes beyond a burst (an echo, a repeat). */
#define EXTRA_MAX 4096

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

static const struct {
	int code;
	const char *name;
} errno_names[] = {
	{ EINVAL, "EINVAL" }, { EOPNOTSUPP, "EOPNOTSUPP" }, { EIO, "EIO" },
	{ ENOTTY, "ENOTTY" }, { EBUSY, "EBUSY" }, { EPERM, "EPERM" },
	{ ENOENT, "ENOENT" }, { ENODEV, "ENODEV" }, { ENXIO, "ENXIO" },
	{ EACCES, "EACCES" }, { EISDIR, "EISDIR" }, { EINTR, "EINTR" },
	{ ENOMEM, "ENOMEM" }, { EAGAIN, "EAGAIN" }, { EFAULT, "EFAULT" },
};

static struct {
	const char *node;
	unsigned bauds[BAUDS_MAX];
	unsigned n_bauds;
	int tx;			/* -t */
	int loop;		/* -l */
	unsigned listen;	/* -r seconds, 0: no */
	unsigned long bytes;	/* -n */
} opt;

static int failures;
static volatile sig_atomic_t stop;

/* --- output ------------------------------------------------------------ */

static void check(const char *name, int ok)
{
	printf("  %-60s %s\n", name, ok ? "ok" : "FAIL");
	if (!ok)
		failures++;
}

static const char *ename(int code)
{
	size_t i;

	if (code < 0)
		code = -code;
	for (i = 0; i < sizeof(errno_names) / sizeof(errno_names[0]); i++)
		if (errno_names[i].code == code)
			return errno_names[i].name;
	return "E?";
}

/* "0", or "-EINVAL (22)" */
static const char *rstr(int r, char *buf, size_t size)
{
	if (r >= 0)
		snprintf(buf, size, "%d", r);
	else
		snprintf(buf, size, "-%s (%d)", ename(r), -r);
	return buf;
}

static void now(struct timespec *t)
{
	clock_gettime(CLOCK_MONOTONIC, t);
}

static long us_between(const struct timespec *a, const struct timespec *b)
{
	return (long)(b->tv_sec - a->tv_sec) * 1000000L +
	       (b->tv_nsec - a->tv_nsec) / 1000;
}

/* Hex and printable ASCII, 16 bytes a line. */
static void hexdump(const uint8_t *p, size_t len)
{
	size_t i, j;

	for (i = 0; i < len; i += 16) {
		printf("    %06lx ", (unsigned long)i);
		for (j = i; j < i + 16; j++) {
			if (j < len)
				printf(" %02x", p[j]);
			else
				printf("   ");
		}
		printf("  |");
		for (j = i; j < i + 16 && j < len; j++)
			putchar(p[j] >= 0x20 && p[j] < 0x7f ? p[j] : '.');
		printf("|\n");
	}
}

static int all_bytes(const uint8_t *p, size_t len, uint8_t v)
{
	size_t i;

	for (i = 0; i < len; i++)
		if (p[i] != v)
			return 0;
	return 1;
}

static void pattern(uint8_t *p, size_t len)
{
	size_t i;

	for (i = 0; i < len; i++)
		p[i] = (uint8_t)i;
}

static unsigned rate_of(speed_t code)
{
	size_t i;

	for (i = 0; i < N_RATES; i++)
		if (rates[i].code == code)
			return rates[i].baud;
	return 0;
}

/* --- signals ------------------------------------------------------------ */

static void on_signal(int sig)
{
	(void)sig;
	stop = 1;
}

/*
 * No SA_RESTART: a signal makes a waiting poll() or tcdrain() return
 * EINTR, the library passes it up, and the program puts the settings back
 * before it ends. A "| tee" that dies must not kill it halfway.
 */
static void signals(void)
{
	struct sigaction sa;

	memset(&sa, 0, sizeof(sa));
	sa.sa_handler = on_signal;
	sigemptyset(&sa.sa_mask);
	sigaction(SIGINT, &sa, NULL);
	sigaction(SIGTERM, &sa, NULL);
	sigaction(SIGHUP, &sa, NULL);
	sigaction(SIGQUIT, &sa, NULL);
	sa.sa_handler = SIG_IGN;
	sigaction(SIGPIPE, &sa, NULL);
}

/* --- tap ---------------------------------------------------------------- */

static struct {
	unsigned count;
	unsigned writes, reads;
	size_t tx_bytes, rx_bytes;
	int bad;		/* a call with both or neither direction */
	int last_result;
} tl;

static void tap(void *ctx, const uint8_t *tx, size_t tx_len,
		const uint8_t *rx, size_t rx_len, int result)
{
	(void)ctx;
	tl.count++;
	if (tx && !rx && !rx_len) {
		tl.writes++;
		tl.tx_bytes += tx_len;
	} else if (!tx && !tx_len && (rx != NULL) == (rx_len != 0)) {
		tl.reads++;
		tl.rx_bytes += rx_len;
	} else {
		tl.bad++;
	}
	tl.last_result = result;
}

static int tap_on(struct uart *dev)
{
	memset(&tl, 0, sizeof(tl));
	return uart_set_tap(dev, tap, NULL);
}

/* --- the node seen from outside the library ------------------------------ */

struct counts {
	int ok;
	struct serial_icounter_struct c;
};

static void get_counts(int fd, struct counts *k)
{
	memset(k, 0, sizeof(*k));
	k->ok = ioctl(fd, TIOCGICOUNT, &k->c) == 0;
}

static void print_counts(const char *label, const struct counts *a,
			 const struct counts *b)
{
	if (!a->ok || !b->ok) {
		printf("  %s: TIOCGICOUNT not available\n", label);
		return;
	}
	printf("  %s: tx %d rx %d overrun %d frame %d parity %d brk %d buf_overrun %d\n",
	       label, b->c.tx - a->c.tx, b->c.rx - a->c.rx,
	       b->c.overrun - a->c.overrun, b->c.frame - a->c.frame,
	       b->c.parity - a->c.parity, b->c.brk - a->c.brk,
	       b->c.buf_overrun - a->c.buf_overrun);
}

static void print_termios(const char *label, const struct termios *t)
{
	unsigned b = rate_of(cfgetospeed(t));
	unsigned cs = (t->c_cflag & CSIZE) == CS5 ? 5 :
		      (t->c_cflag & CSIZE) == CS6 ? 6 :
		      (t->c_cflag & CSIZE) == CS7 ? 7 : 8;

	printf("  %s: ", label);
	if (b)
		printf("%u bit/s", b);
	else
		printf("speed code 0%o (not a standard rate)",
		       (unsigned)cfgetospeed(t));
	printf(", %u%c%u, CRTSCTS %s, CLOCAL %s, CREAD %s, HUPCL %s, %s\n", cs,
	       !(t->c_cflag & PARENB) ? 'N' : (t->c_cflag & PARODD) ? 'O' : 'E',
	       t->c_cflag & CSTOPB ? 2 : 1,
	       t->c_cflag & CRTSCTS ? "on" : "off",
	       t->c_cflag & CLOCAL ? "on" : "off",
	       t->c_cflag & CREAD ? "on" : "off",
	       t->c_cflag & HUPCL ? "on" : "off",
	       t->c_lflag & ICANON ? "canonical (line mode)" : "non-canonical");
}

static int same_termios(const struct termios *a, const struct termios *b)
{
	return cfgetospeed(a) == cfgetospeed(b) && a->c_cflag == b->c_cflag &&
	       a->c_iflag == b->c_iflag && a->c_oflag == b->c_oflag &&
	       a->c_lflag == b->c_lflag &&
	       a->c_cc[VMIN] == b->c_cc[VMIN] && a->c_cc[VTIME] == b->c_cc[VTIME];
}

static int is_raw_8n1(const struct termios *t, unsigned baud)
{
	return rate_of(cfgetospeed(t)) == baud &&
	       (t->c_cflag & (CSIZE | PARENB | CSTOPB | CRTSCTS)) == CS8 &&
	       (t->c_cflag & CREAD) && (t->c_cflag & CLOCAL) &&
	       !(t->c_lflag & (ICANON | ECHO | ISIG)) && !(t->c_oflag & OPOST) &&
	       !(t->c_iflag & (IXON | IXOFF | ICRNL | INPCK | ISTRIP));
}

static const char *base_name(const char *path)
{
	const char *s = strrchr(path, '/');

	return s ? s + 1 : path;
}

/*
 * 1 if the node is a console: making it raw breaks the console. By its
 * real path, so a symbolic link does not hide it; /dev/console, /dev/tty
 * (the caller's terminal) and /dev/tty0 (the current virtual terminal) are
 * consoles whatever /proc/consoles says.
 */
static int is_console(const char *path)
{
	static const char *const always[] = { "/dev/console", "/dev/tty",
					      "/dev/tty0" };
	char line[256], name[64], real[PATH_MAX];
	FILE *f;
	size_t i;
	int found = 0;

	if (!realpath(path, real)) {
		printf("  realpath: %s\n", strerror(errno));
		snprintf(real, sizeof(real), "%s", path);
	} else if (strcmp(real, path)) {
		printf("  real path: %s\n", real);
	}
	for (i = 0; i < sizeof(always) / sizeof(always[0]); i++) {
		if (!strcmp(real, always[i])) {
			printf("  %s is always treated as a console\n", real);
			return 1;
		}
	}
	f = fopen("/proc/consoles", "r");
	if (!f) {
		printf("  /proc/consoles: %s (not checked)\n", strerror(errno));
		return 0;
	}
	while (fgets(line, sizeof(line), f)) {
		if (sscanf(line, "%63s", name) == 1 &&
		    !strcmp(name, base_name(real))) {
			line[strcspn(line, "\n")] = '\0';
			printf("  /proc/consoles: %s\n", line);
			found = 1;
		}
	}
	fclose(f);
	return found;
}

/* Number of other processes with the node open; each one is printed. */
static int holders(const char *path)
{
	char real[PATH_MAX], dir[64], link[PATH_MAX], target[PATH_MAX];
	char cmd[128];
	struct dirent *p, *q;
	DIR *proc, *fds;
	FILE *f;
	ssize_t n;
	size_t k;
	int count = 0, me = (int)getpid(), pid, hit;

	if (!realpath(path, real))
		return 0;
	proc = opendir("/proc");
	if (!proc)
		return 0;
	while ((p = readdir(proc)) != NULL) {
		pid = atoi(p->d_name);
		if (pid <= 0 || pid == me)
			continue;
		snprintf(dir, sizeof(dir), "/proc/%d/fd", pid);
		fds = opendir(dir);
		if (!fds) {
			/* ENOENT: the process just ended. Anything else: unknown. */
			if (errno != ENOENT)
				printf("  pid %d: cannot read its descriptors (%s): not known whether it holds the node\n",
				       pid, strerror(errno));
			continue;
		}
		hit = 0;
		while (!hit && (q = readdir(fds)) != NULL) {
			if (q->d_name[0] == '.')
				continue;
			snprintf(link, sizeof(link), "%s/%s", dir, q->d_name);
			n = readlink(link, target, sizeof(target) - 1);
			if (n <= 0)
				continue;
			target[n] = '\0';
			hit = !strcmp(target, real);
		}
		closedir(fds);
		if (!hit)
			continue;
		count++;
		cmd[0] = '\0';
		snprintf(dir, sizeof(dir), "/proc/%d/cmdline", pid);
		f = fopen(dir, "r");
		if (f) {
			k = fread(cmd, 1, sizeof(cmd) - 1, f);
			cmd[k] = '\0';
			fclose(f);
		}
		printf("  held by pid %d (%s)\n", pid, cmd[0] ? cmd : "?");
	}
	closedir(proc);
	return count;
}

/* Driver from sysfs, port data from the serial core. Only a report. */
static void print_driver(const char *path, int fd, char *drv, size_t size)
{
	char link[256], target[256], line[256], want[16];
	struct serial_struct ss;
	const char *name = base_name(path), *idx;
	char *slash;
	FILE *f;
	ssize_t n;

	snprintf(drv, size, "unknown");
	snprintf(link, sizeof(link), "/sys/class/tty/%s/device/driver", name);
	n = readlink(link, target, sizeof(target) - 1);
	if (n > 0) {
		target[n] = '\0';
		slash = strrchr(target, '/');
		slash = slash ? slash + 1 : target;
		/* A driver name longer than drv is cut; it is only shown. */
		n = (ssize_t)strlen(slash);
		if ((size_t)n >= size)
			n = (ssize_t)size - 1;
		memcpy(drv, slash, (size_t)n);
		drv[n] = '\0';
	}
	printf("  driver: %s\n", drv);

	if (ioctl(fd, TIOCGSERIAL, &ss) == 0)
		printf("  TIOCGSERIAL: type %d, line %d, irq %d, baud_base %d, xmit_fifo_size %d\n",
		       ss.type, ss.line, ss.irq, ss.baud_base,
		       ss.xmit_fifo_size);
	else
		printf("  TIOCGSERIAL: %s\n", strerror(errno));

	/* The serial core's line for this port: counters and modem lines. */
	for (idx = name + strlen(name); idx > name && idx[-1] >= '0' &&
	     idx[-1] <= '9'; idx--)
		;
	if (!*idx || !strcmp(drv, "unknown"))
		return;
	snprintf(link, sizeof(link), "/proc/tty/driver/%s", drv);
	f = fopen(link, "r");
	if (!f) {
		printf("  %s: %s\n", link, strerror(errno));
		return;
	}
	snprintf(want, sizeof(want), "%s:", idx);
	while (fgets(line, sizeof(line), f)) {
		if (!strncmp(line, want, strlen(want))) {
			line[strcspn(line, "\n")] = '\0';
			printf("  %s: %s\n", link, line);
		}
	}
	fclose(f);
}

static int pending(int fd)
{
	int n;

	return ioctl(fd, FIONREAD, &n) == 0 ? n : -1;
}

/* --- without hardware ---------------------------------------------------- */

static void no_hardware(void)
{
	char want[64], tmp[] = "/tmp/uart_check.XXXXXX";
	struct uart *const mark = (struct uart *)&failures;
	struct uart *d = mark;
	uint8_t buf[4];
	size_t got = 7;
	int fd, all;

	printf("\nWithout hardware\n");
	snprintf(want, sizeof(want), "%d.%d.%d+", UART_VERSION_MAJOR,
		 UART_VERSION_MINOR, UART_VERSION_PATCH);
	check("uart_version() matches the header",
	      strncmp(uart_version(), want, strlen(want)) == 0);

	check("open(NULL) gives -EINVAL", uart_open(NULL, 9600, &d) == -EINVAL);
	check("open(path, baud, NULL) gives -EINVAL",
	      uart_open("/dev/null", 9600, NULL) == -EINVAL);
	all = uart_open("/dev/null", 0, &d) == -EINVAL &&
	      uart_open("/dev/null", 12345, &d) == -EINVAL &&
	      uart_open("/dev/null", 4000001, &d) == -EINVAL;
	check("a rate with no Bnnn constant gives -EINVAL", all);
	check("open of a missing path gives -ENOENT",
	      uart_open("/dev/tty-does-not-exist", 9600, &d) == -ENOENT);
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

/* --- default level: nothing transmitted ----------------------------------- */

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

struct worker {
	struct uart *dev;
	int errors;
};

/* Guarded by the handle's mutex, and only by it. */
static int inside;
static unsigned long entries;
static int overlaps;

static void *worker_fn(void *arg)
{
	struct worker *w = arg;
	int i;

	for (i = 0; i < THREAD_ROUNDS; i++) {
		if (uart_lock(w->dev)) {
			w->errors++;
			continue;
		}
		if (inside++)
			overlaps++;
		if (uart_lock(w->dev) || uart_unlock(w->dev))
			w->errors++;
		sched_yield();
		entries++;
		inside--;
		if (uart_unlock(w->dev))
			w->errors++;
	}
	return NULL;
}

static void test_threads(struct uart *dev)
{
	struct worker w[THREADS];
	pthread_t t[THREADS];
	struct timespec t0, t1;
	int i, started = 0, errors = 0;

	inside = 0;
	entries = 0;
	overlaps = 0;
	now(&t0);
	for (i = 0; i < THREADS; i++) {
		w[i].dev = dev;
		w[i].errors = 0;
		if (pthread_create(&t[i], NULL, worker_fn, &w[i]))
			break;
		started++;
	}
	for (i = 0; i < started; i++) {
		pthread_join(t[i], NULL);
		errors += w[i].errors;
	}
	now(&t1);
	printf("  threads: %d x %d locked sections in %ld ms\n", started,
	       THREAD_ROUNDS, us_between(&t0, &t1) / 1000);
	check("threads: all started", started == THREADS);
	check("threads: no error", errors == 0);
	check("threads: never two threads inside the lock", overlaps == 0);
	check("threads: every section counted",
	      entries == (unsigned long)started * THREAD_ROUNDS);
}

/* Returns 0 if the handle is gone. */
static int test_no_tx(const char *path, struct uart *dev)
{
	static uint8_t buf[DUMP_MAX];
	struct uart *const mark = (struct uart *)&failures;
	struct uart *d2 = mark;
	struct timespec t0, t1;
	struct other o;
	pthread_t th;
	size_t got;
	size_t read_total = 0;
	long us;
	int r, all, tap_set;
	char str[32];

	tap_set = tap_on(dev) == 0;
	check("uart_set_tap gives 0", tap_set);
	memset(buf, SENTINEL, 8);
	got = 7;
	all = uart_write(dev, NULL, 1) == -EINVAL &&
	      uart_write(dev, buf, 0) == -EINVAL &&
	      uart_read(dev, NULL, 1, 0, &got) == -EINVAL &&
	      uart_read(dev, buf, 0, 0, &got) == -EINVAL &&
	      uart_read(dev, buf, 1, 0, NULL) == -EINVAL;
	check("NULL buffers or length 0 give -EINVAL", all);
	check("... with outputs unchanged",
	      all_bytes(buf, 8, SENTINEL) && got == 7);
	if (tap_set)
		check("no rejected call reached the tap", tl.count == 0);

	/* What was waiting: read, shown, not judged. */
	got = 0;
	r = uart_read(dev, buf, sizeof(buf), 0, &got);
	printf("  uart_read, timeout 0: %s, %lu bytes that were waiting%s\n",
	       rstr(r, str, sizeof(str)), (unsigned long)got,
	       got ? " (not checked):" : "");
	check("uart_read with timeout 0 gives 0", r == 0);
	if (!r)
		read_total += got;
	if (!r && got)
		hexdump(buf, got > 256 ? 256 : got);

	r = uart_flush(dev);
	check("uart_flush gives 0", r == 0);

	now(&t0);
	got = 0;
	r = uart_read(dev, buf, sizeof(buf), 200, &got);
	now(&t1);
	us = us_between(&t0, &t1);
	printf("  uart_read, timeout 200 ms: %s, %lu bytes in %ld us\n",
	       rstr(r, str, sizeof(str)), (unsigned long)got, us);
	check("uart_read with timeout 200 ms gives 0", r == 0);
	if (!r)
		read_total += got;
	if (got < sizeof(buf))
		check("... and returns after 200 ms, not before, not 1 s later",
		      us >= 199000 && us < 1200000);
	if (!r && got) {
		printf("  the line is not quiet: bytes arrived during the read (not checked):\n");
		hexdump(buf, got > 256 ? 256 : got);
	}
	if (tap_set)
		check("tap: one call per read, rx only, the bytes returned",
		      tl.count == 2 && tl.reads == 2 && !tl.bad &&
		      tl.rx_bytes == read_total);

	now(&t0);
	r = uart_drain(dev);
	now(&t1);
	printf("  uart_drain with nothing written: %s in %ld us\n",
	       rstr(r, str, sizeof(str)), us_between(&t0, &t1));
	check("uart_drain gives 0", r == 0);

	tl.count = 0;
	uart_set_tap(dev, NULL, NULL);
	uart_read(dev, buf, 1, 0, &got);
	check("NULL removes the tap", tl.count == 0);

	r = uart_open(path, opt.bauds[0], &d2);
	check("second uart_open of the same node gives -EBUSY", r == -EBUSY);
	check("... and leaves the output unchanged", d2 == mark);
	if (r == 0)
		uart_close(d2);

	all = uart_lock(dev) == 0 && uart_lock(dev) == 0 &&
	      uart_unlock(dev) == 0 && uart_unlock(dev) == 0;
	check("lock twice, unlock twice (recursive)", all);
	check("unlock without lock gives -EPERM", uart_unlock(dev) == -EPERM);
	if (uart_lock(dev) == 0) {
		o.dev = dev;
		o.unlock = 1;
		if (pthread_create(&th, NULL, other_thread, &o) == 0) {
			pthread_join(th, NULL);
			check("unlock from another thread gives -EPERM",
			      o.unlock == -EPERM);
		} else {
			check("start a thread", 0);
		}
		r = uart_close(dev);
		check("close while this thread holds the handle gives -EBUSY",
		      r == -EBUSY);
		if (r != -EBUSY)
			return 0;
		check("unlock after the refused close", uart_unlock(dev) == 0);
	} else {
		check("uart_lock gives 0", 0);
	}

	test_threads(dev);
	return 1;
}

/* --- options that transmit or listen ------------------------------------- */

/*
 * Opens at baud. -EOPNOTSUPP is the driver's answer, not a failure of
 * the library: it is reported, and the settings must be back as before.
 */
static struct uart *open_at(int fd, unsigned baud)
{
	struct termios before, after;
	struct uart *dev = NULL;
	int r, have;
	char str[32];

	have = tcgetattr(fd, &before) == 0;
	r = uart_open(opt.node, baud, &dev);
	if (r == -EOPNOTSUPP) {
		printf("  %u bit/s: the driver did not keep it (%s)\n", baud,
		       rstr(r, str, sizeof(str)));
		if (have && tcgetattr(fd, &after) == 0)
			check("... and the settings are back as before",
			      same_termios(&before, &after));
		return NULL;
	}
	check("uart_open", r == 0);
	if (r) {
		printf("  uart_open at %u: %s\n", baud, rstr(r, str, sizeof(str)));
		return NULL;
	}
	return dev;
}

static void listen_for(int fd, unsigned baud)
{
	static uint8_t buf[BUF_MAX], scratch[4096];
	struct counts k0, k1;
	struct timespec t0, t1;
	struct uart *dev;
	unsigned long total = 0;
	size_t got, kept = 0;
	long left;
	int r = 0;
	char str[32];

	printf("\nListen (-r): %u s at %u bit/s; nothing is transmitted\n",
	       opt.listen, baud);
	dev = open_at(fd, baud);
	if (!dev)
		return;
	get_counts(fd, &k0);
	now(&t0);
	for (;;) {
		now(&t1);
		left = (long)opt.listen * 1000L - us_between(&t0, &t1) / 1000;
		if (left <= 0 || stop)
			break;
		got = 0;
		/* Once buf is full, bytes are only counted. */
		if (kept < sizeof(buf))
			r = uart_read(dev, buf + kept, sizeof(buf) - kept,
				      (unsigned)left, &got);
		else
			r = uart_read(dev, scratch, sizeof(scratch),
				      (unsigned)left, &got);
		if (r)
			break;
		total += got;
		if (kept < sizeof(buf))
			kept += got;
	}
	get_counts(fd, &k1);
	printf("  received %lu bytes%s; uart_read: %s\n", total,
	       total ? ", first ones (not checked):" : "",
	       rstr(r, str, sizeof(str)));
	if (kept)
		hexdump(buf, kept > DUMP_MAX ? DUMP_MAX : kept);
	print_counts("counters during the listen", &k0, &k1);
	check("every uart_read gave 0", r == 0 || (r == -EINTR && stop));
	printf("SUMMARY listen baud=%u secs=%u bytes=%lu overrun=%d frame=%d parity=%d buf_overrun=%d\n",
	       baud, opt.listen, total,
	       k0.ok && k1.ok ? k1.c.overrun - k0.c.overrun : -1,
	       k0.ok && k1.ok ? k1.c.frame - k0.c.frame : -1,
	       k0.ok && k1.ok ? k1.c.parity - k0.c.parity : -1,
	       k0.ok && k1.ok ? k1.c.buf_overrun - k0.c.buf_overrun : -1);
	check("close", uart_close(dev) == 0);
}

/*
 * Sleeps the time n 8N1 bytes take on the wire at baud, plus 1 ms: what
 * uart_drain does not wait for in a driver without fifosize, before the
 * speed is changed or the settings are put back.
 */
static void wait_bytes(unsigned baud, unsigned n)
{
	struct timespec t;
	long ns = (long)((double)n * 10.0 * 1e9 / baud) + 1000000L;

	t.tv_sec = ns / 1000000000L;
	t.tv_nsec = ns % 1000000000L;
	nanosleep(&t, NULL);
}

/*
 * Time to write and drain n bytes. If the port really runs at baud, an
 * 8N1 byte is 10 bits: n * 10 / seconds comes out near baud. A speed fixed
 * in the hardware shows here, whatever termios says. With altera_uart,
 * uart_drain returns while the last one or two bytes are still in the
 * hardware, so the time is short by up to two bytes.
 */
static void transmit(int fd, unsigned baud)
{
	static uint8_t buf[BUF_MAX];
	struct counts k0, k1;
	struct timespec t0, t1, t2;
	struct uart *dev;
	size_t n = opt.bytes;
	unsigned long measured = 0;
	long us_w, us;
	int r, rd;
	char str[32], str2[32];

	printf("\nTransmit (-t): %lu bytes 00 01 02 ... at %u bit/s: THEY GO OUT ON THE LINE\n",
	       (unsigned long)n, baud);
	dev = open_at(fd, baud);
	if (!dev)
		return;
	pattern(buf, n);
	tap_on(dev);
	get_counts(fd, &k0);
	now(&t0);
	r = uart_write(dev, buf, n);
	now(&t1);
	rd = r ? r : uart_drain(dev);
	now(&t2);
	/* The bytes the driver no longer counts must leave first. */
	wait_bytes(baud, 2);
	get_counts(fd, &k1);
	us_w = us_between(&t0, &t1);
	us = us_between(&t0, &t2);
	if (us > 0)
		measured = (unsigned long)((double)n * 10.0 * 1e6 / (double)us);
	printf("  uart_write: %s in %ld us; uart_drain: %s; total %ld us\n",
	       rstr(r, str, sizeof(str)), us_w, rstr(rd, str2, sizeof(str2)),
	       us);
	printf("  about %lu bit/s if each byte is 10 bits (8N1); asked %u\n",
	       measured, baud);
	print_counts("counters", &k0, &k1);
	check("uart_write gives 0", r == 0);
	check("uart_drain gives 0", rd == 0);
	check("tap: one write with every byte, result 0",
	      tl.count == 1 && tl.writes == 1 && tl.tx_bytes == n && !tl.bad &&
	      tl.last_result == r);
	uart_set_tap(dev, NULL, NULL);
	printf("SUMMARY tx baud=%u bytes=%lu us=%ld measured_baud=%lu result=%d icount_tx=%d\n",
	       baud, (unsigned long)n, us, measured, r ? r : rd,
	       k0.ok && k1.ok ? k1.c.tx - k0.c.tx : -1);
	check("close", uart_close(dev) == 0);
}

/* Bytes in a burst that did not come back right; got may be short. */
static unsigned long mismatches(const uint8_t *buf, size_t got, size_t size)
{
	unsigned long bad = (unsigned long)(size - got);
	size_t i;

	for (i = 0; i < got; i++)
		if (buf[i] != (uint8_t)i)
			bad++;
	return bad;
}

/*
 * Discards what arrives until the line has been quiet for 100 ms (at most
 * 2 s): the tail of an earlier step, through the loop, must not count in
 * the next one. Returns the bytes discarded.
 */
static unsigned long settle(struct uart *dev)
{
	static uint8_t scratch[4096];
	struct timespec t0, t1;
	unsigned long total = 0;
	size_t got;

	now(&t0);
	do {
		got = 0;
		if (uart_read(dev, scratch, sizeof(scratch), 100, &got))
			break;
		total += got;
		now(&t1);
	} while (got && us_between(&t0, &t1) < 2000000);
	uart_flush(dev);
	return total;
}

struct reader {
	struct uart *dev;
	uint8_t *buf;
	size_t want, got;
	int result;
};

/* Reads in short slices so the writer can take the handle in between. */
static void *reader_fn(void *arg)
{
	struct reader *rd = arg;
	struct timespec last, t;
	size_t k;

	now(&last);
	while (rd->got < rd->want && !stop) {
		k = 0;
		rd->result = uart_read(rd->dev, rd->buf + rd->got,
				       rd->want - rd->got, 20, &k);
		if (rd->result)
			break;
		now(&t);
		if (k) {
			rd->got += k;
			last = t;
		} else if (us_between(&last, &t) > 2000000) {
			break;
		}
	}
	return NULL;
}

static void loop_test(int fd, unsigned baud)
{
	/*
	 * Each burst is written whole before it is read: the tty buffers
	 * hold it meanwhile (64 KiB of flip buffers in 4.1), so no larger.
	 */
	static const size_t sizes[] = { 1, 16, 64, 256, 1024, 4096, 16384 };
	static uint8_t tx[LOOP_MAX], rx[LOOP_MAX + EXTRA_MAX];
	struct counts k0, k1;
	struct timespec t0, t1;
	struct uart *dev;
	struct reader rd;
	pthread_t th;
	unsigned long bad;
	size_t s, got, extra, n;
	unsigned timeout, i;
	long us, mn = -1, mx = 0, sum = 0;
	int r, rw, ok_rounds = 0;
	char str[32], name[96];

	printf("\nLoop (-l) at %u bit/s: bytes 00 01 02 ... GO OUT ON THE LINE and must come back\n",
	       baud);
	dev = open_at(fd, baud);
	if (!dev)
		return;
	pattern(tx, sizeof(tx));

	for (s = 0; s < sizeof(sizes) / sizeof(sizes[0]) && !stop; s++) {
		n = sizes[s];
		if (n > opt.bytes || n > LOOP_MAX)
			break;
		/* Twice the time on the wire, plus a second. */
		timeout = (unsigned)((double)n * 20000.0 / baud) + 1000;
		extra = settle(dev);
		if (extra)
			printf("  %lu bytes from before discarded\n",
			       (unsigned long)extra);
		get_counts(fd, &k0);
		memset(rx, SENTINEL, n);
		now(&t0);
		rw = uart_write(dev, tx, n);
		got = 0;
		r = rw ? rw : uart_read(dev, rx, n, timeout, &got);
		now(&t1);
		extra = 0;
		if (!r)
			uart_read(dev, rx + n, EXTRA_MAX, 100, &extra);
		get_counts(fd, &k1);
		bad = mismatches(rx, got, n);
		printf("  burst %5lu: write %s, read %s, %lu back, %lu wrong or missing, %lu extra, %ld ms\n",
		       (unsigned long)n, rstr(rw, str, sizeof(str)),
		       rw ? "-" : r ? "error" : "0", (unsigned long)got, bad,
		       (unsigned long)extra, us_between(&t0, &t1) / 1000);
		print_counts("  counters", &k0, &k1);
		snprintf(name, sizeof(name),
			 "burst of %lu: every byte back, in order",
			 (unsigned long)n);
		check(name, r == 0 && bad == 0 && extra == 0);
		printf("SUMMARY loop baud=%u size=%lu got=%lu bad=%lu extra=%lu overrun=%d frame=%d buf_overrun=%d result=%d\n",
		       baud, (unsigned long)n, (unsigned long)got, bad,
		       (unsigned long)extra,
		       k0.ok && k1.ok ? k1.c.overrun - k0.c.overrun : -1,
		       k0.ok && k1.ok ? k1.c.frame - k0.c.frame : -1,
		       k0.ok && k1.ok ? k1.c.buf_overrun - k0.c.buf_overrun : -1,
		       r);
		if (n == 1 && got == 0) {
			printf("  nothing came back: is the TX-RX loop in place? The rest of -l is skipped\n");
			uart_close(dev);
			return;
		}
	}

	/* One byte there and back, under the lock, as a question would go. */
	for (i = 0; i < LAT_ROUNDS && !stop; i++) {
		uint8_t b = (uint8_t)i, c = 0;

		settle(dev);
		uart_lock(dev);
		now(&t0);
		r = uart_write(dev, &b, 1);
		got = 0;
		if (!r)
			r = uart_read(dev, &c, 1, 1000, &got);
		now(&t1);
		uart_unlock(dev);
		if (r || got != 1 || c != b)
			continue;
		us = us_between(&t0, &t1);
		ok_rounds++;
		sum += us;
		if (mn < 0 || us < mn)
			mn = us;
		if (us > mx)
			mx = us;
	}
	printf("  round trip of one byte: %d of %d came back; min %ld us, max %ld us, mean %ld us (one byte on the wire is %ld us)\n",
	       ok_rounds, LAT_ROUNDS, mn, mx, ok_rounds ? sum / ok_rounds : -1,
	       (long)(10000000.0 / baud));
	check("round trips: every byte came back", ok_rounds == LAT_ROUNDS);
	printf("SUMMARY latency baud=%u rounds=%d ok=%d min_us=%ld max_us=%ld mean_us=%ld\n",
	       baud, LAT_ROUNDS, ok_rounds, mn, mx,
	       ok_rounds ? sum / ok_rounds : -1);

	/* A reader thread and this one writing, both on the same handle. */
	n = opt.bytes < 4096 ? opt.bytes : 4096;
	settle(dev);
	memset(rx, SENTINEL, n);
	rd.dev = dev;
	rd.buf = rx;
	rd.want = n;
	rd.got = 0;
	rd.result = 0;
	get_counts(fd, &k0);
	now(&t0);
	if (pthread_create(&th, NULL, reader_fn, &rd)) {
		check("start the reader thread", 0);
		uart_close(dev);
		return;
	}
	rw = 0;
	for (s = 0; s < n && !rw && !stop; s += CHUNK_W)
		rw = uart_write(dev, tx + s, n - s < CHUNK_W ? n - s : CHUNK_W);
	pthread_join(th, NULL);
	now(&t1);
	get_counts(fd, &k1);
	bad = mismatches(rx, rd.got, n);
	printf("  two threads: %lu bytes written in chunks of %d, %lu read back, %lu wrong or missing, %ld ms; reader %s\n",
	       (unsigned long)n, CHUNK_W, (unsigned long)rd.got, bad,
	       us_between(&t0, &t1) / 1000, rstr(rd.result, str, sizeof(str)));
	print_counts("counters", &k0, &k1);
	check("two threads: every write gives 0", rw == 0);
	check("two threads: every byte back, in order", rd.result == 0 && !bad);
	printf("SUMMARY threads baud=%u bytes=%lu got=%lu bad=%lu overrun=%d\n",
	       baud, (unsigned long)n, (unsigned long)rd.got, bad,
	       k0.ok && k1.ok ? k1.c.overrun - k0.c.overrun : -1);
	check("close", uart_close(dev) == 0);
}

/* --- the node ------------------------------------------------------------ */

static struct {
	const char *state;
	char driver[64];
	unsigned before;	/* speed found, 0 if not standard */
	unsigned read_back;
	char cflag[8];
	int pending_before;
	int pending_after;
	int tx_during;		/* -1 unknown */
} sum;

static int run_node(void)
{
	struct termios c0, c1, c2, quiet;
	struct counts k0, k1;
	struct uart *dev = NULL;
	unsigned b;
	int fd, r, rr, tested = 0;
	char str[32];

	printf("\nNode %s\n", opt.node);
	sum.state = "error";
	sum.tx_during = -1;
	sum.pending_before = sum.pending_after = -1;
	snprintf(sum.driver, sizeof(sum.driver), "unknown");
	snprintf(sum.cflag, sizeof(sum.cflag), "none");

	if (is_console(opt.node)) {
		sum.state = "console";
		printf("  it is a system console: not touched\n");
		return 0;
	}
	if (holders(opt.node)) {
		sum.state = "in-use";
		printf("  another process has it open: not touched\n");
		return 0;
	}

	/*
	 * A descriptor of our own, without the library: what the kernel
	 * holds, before and after, and the settings to put back. Kept open
	 * to the end, so the port is not shut down and started again
	 * between steps.
	 */
	fd = open(opt.node, O_RDONLY | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
	if (fd < 0) {
		r = -errno;
		if (r == -ENOENT || r == -ENODEV || r == -ENXIO)
			sum.state = "absent";
		printf("  open: %s%s\n", rstr(r, str, sizeof(str)),
		       r == -EACCES ? " (run it as root)" : "");
		return 0;
	}
	/* Counted from here: nothing this program does may transmit. */
	get_counts(fd, &k0);
	if (tcgetattr(fd, &c0) < 0) {
		r = -errno;
		printf("  tcgetattr: %s (not a tty?)\n", rstr(r, str, sizeof(str)));
		close(fd);
		return 0;
	}
	/*
	 * A port nobody set up echoes what it receives (ECHO), and IXOFF
	 * sends XOFF when the input fills: both put bytes on the line. They
	 * go off at once; between open() and this call, and between putting
	 * c0 back and close(), a byte that arrives can still be echoed.
	 */
	quiet = c0;
	quiet.c_lflag &= ~(tcflag_t)(ECHO | ECHONL);
	quiet.c_iflag &= ~(tcflag_t)IXOFF;
	if (tcsetattr(fd, TCSANOW, &quiet) < 0)
		printf("  echo off: %s (a byte that arrives may be echoed)\n",
		       strerror(errno));
	/* What the node holds now: the reference for a refused open. */
	if (tcgetattr(fd, &quiet) < 0)
		quiet = c0;
	print_driver(opt.node, fd, sum.driver, sizeof(sum.driver));
	print_termios("settings found", &c0);
	sum.before = rate_of(cfgetospeed(&c0));
	sum.pending_before = pending(fd);
	printf("  bytes waiting before the library opened it: %d\n",
	       sum.pending_before);

	if (!opt.n_bauds) {
		if (!sum.before) {
			printf("  the speed found is not a standard rate: give one with -b\n");
			close(fd);
			return 0;
		}
		opt.bauds[opt.n_bauds++] = sum.before;
	}
	b = opt.bauds[0];

	r = uart_open(opt.node, b, &dev);
	printf("  uart_open at %u bit/s: %s\n", b, rstr(r, str, sizeof(str)));
	if (r == -EOPNOTSUPP) {
		sum.state = "refused";
		printf("  the driver did not keep %u bit/s or 8N1\n", b);
	} else {
		check("uart_open", r == 0);
		if (r == -EBUSY)
			printf("  another program with this library holds it\n");
	}
	if (tcgetattr(fd, &c1) == 0) {
		print_termios("settings now", &c1);
		sum.read_back = rate_of(cfgetospeed(&c1));
		snprintf(sum.cflag, sizeof(sum.cflag), "%c%c%c",
			 (c1.c_cflag & CSIZE) == CS8 ? '8' :
			 (c1.c_cflag & CSIZE) == CS7 ? '7' :
			 (c1.c_cflag & CSIZE) == CS6 ? '6' : '5',
			 !(c1.c_cflag & PARENB) ? 'N' :
			 (c1.c_cflag & PARODD) ? 'O' : 'E',
			 c1.c_cflag & CSTOPB ? '2' : '1');
		if (r == 0)
			check("read from outside: raw 8N1 at the speed asked",
			      is_raw_8n1(&c1, b));
		else if (r == -EOPNOTSUPP)
			check("... and the settings are back as before",
			      same_termios(&quiet, &c1));
	}
	if (r == 0) {
		sum.state = "present";
		tested = 1;
		sum.pending_after = pending(fd);
		printf("  bytes waiting after uart_open: %d\n", sum.pending_after);
		if (!test_no_tx(opt.node, dev))
			goto restore;
		check("close", uart_close(dev) == 0);
	}

	if (opt.listen && !stop)
		listen_for(fd, opt.bauds[0]);

	/* From our open() to here nothing was written: -t and -l come next. */
	get_counts(fd, &k1);
	if (k0.ok && k1.ok) {
		sum.tx_during = k1.c.tx - k0.c.tx;
		print_counts("counters before -t and -l", &k0, &k1);
		check("nothing transmitted (TIOCGICOUNT tx)", sum.tx_during == 0);
	} else {
		printf("  nothing transmitted: TIOCGICOUNT not available, not checked\n");
	}

	for (b = 0; opt.tx && b < opt.n_bauds && !stop; b++)
		transmit(fd, opt.bauds[b]);
	for (b = 0; opt.loop && b < opt.n_bauds && !stop; b++)
		loop_test(fd, opt.bauds[b]);

restore:
	/* Cut short by a signal: what -t or -l left queued does not go out. */
	if (stop)
		tcflush(fd, TCOFLUSH);
	/*
	 * The library leaves its settings on the node; the test does not.
	 * c0 exactly, echo included, and close() right after it.
	 */
	r = tcsetattr(fd, TCSANOW, &c0) ? -errno : 0;
	rr = tcgetattr(fd, &c2);
	close(fd);
	if (!rr)
		print_termios("settings put back", &c2);
	check("settings put back as found",
	      r == 0 && !rr && same_termios(&c0, &c2));
	return tested;
}

/* --- main ---------------------------------------------------------------- */

static void usage(const char *argv0)
{
	printf("usage: %s [-d node] [-b baud]... [-r secs] [-t] [-l] [-n bytes]\n"
	       "  -d node   the tty to test (default %s, a reference value)\n"
	       "  -b baud   speed to open it at; repeat for -t and -l at several\n"
	       "            speeds (default: the node's current speed)\n"
	       "  -r secs   listen for secs seconds and dump what arrives; transmits nothing\n"
	       "  -t        TRANSMIT bytes 00 01 02 ... and time them at each speed\n"
	       "  -l        TRANSMIT and read back through a TX-RX loop at each speed\n"
	       "  -n bytes  bytes for -t, largest burst for -l (default %d, at most %d;\n"
	       "            bursts of -l stop at %d)\n"
	       "  Without -t or -l nothing is transmitted.\n",
	       argv0, DEFAULT_NODE, DEFAULT_BYTES, BUF_MAX, LOOP_MAX);
}

/*
 * Decimal digits only: no sign, no leading space, nothing after, no
 * overflow; strtoul alone accepts "-5" and " 5" and wraps on 32 bits.
 */
static int parse_uint(const char *s, unsigned long min, unsigned long max,
		      unsigned long *out)
{
	unsigned long v = 0;
	unsigned d;

	if (!*s)
		return -1;
	for (; *s; s++) {
		if (*s < '0' || *s > '9')
			return -1;
		d = (unsigned)(*s - '0');
		if (d > max || v > (max - d) / 10)
			return -1;
		v = v * 10 + d;
	}
	if (v < min)
		return -1;
	*out = v;
	return 0;
}

static int parse(int argc, char **argv)
{
	unsigned long v;
	size_t i;
	int c;

	opt.node = DEFAULT_NODE;
	opt.bytes = DEFAULT_BYTES;
	while ((c = getopt(argc, argv, "d:b:r:tln:h")) != -1) {
		switch (c) {
		case 'd':
			opt.node = optarg;
			break;
		case 'b':
			if (opt.n_bauds == BAUDS_MAX ||
			    parse_uint(optarg, 1, 4000000, &v))
				return -1;
			for (i = 0; i < N_RATES; i++)
				if (rates[i].baud == v)
					break;
			if (i == N_RATES)
				return -1;
			opt.bauds[opt.n_bauds++] = (unsigned)v;
			break;
		case 'r':
			if (parse_uint(optarg, 1, LISTEN_MAX, &v))
				return -1;
			opt.listen = (unsigned)v;
			break;
		case 't':
			opt.tx = 1;
			break;
		case 'l':
			opt.loop = 1;
			break;
		case 'n':
			if (parse_uint(optarg, 1, BUF_MAX, &v))
				return -1;
			opt.bytes = v;
			break;
		default:
			return -1;
		}
	}
	return optind == argc ? 0 : -1;
}

int main(int argc, char **argv)
{
	unsigned i;
	int tested;

	/* Lines must reach the file even if the program dies halfway. */
	setvbuf(stdout, NULL, _IOLBF, 0);

	printf("uart_check %s\n", uart_version());
	if (parse(argc, argv)) {
		usage(argv[0]);
		printf("\nRESULT: FAIL (bad options)\n");
		return 1;
	}
	signals();
	printf("options: -d %s, -b", opt.node);
	if (!opt.n_bauds)
		printf(" (current speed)");
	for (i = 0; i < opt.n_bauds; i++)
		printf(" %u", opt.bauds[i]);
	if (opt.listen)
		printf(", -r %u", opt.listen);
	printf("%s%s, -n %lu\n", opt.tx ? ", -t (transmits)" : "",
	       opt.loop ? ", -l (transmits)" : "", opt.bytes);
	printf("built with GCC %s\n", __VERSION__);

	no_hardware();
	tested = run_node();

	printf("\nSUMMARY node=%s state=%s driver=%s speed_found=%u baud_asked=%u baud_read=%u cflag=%s pending_before=%d pending_after=%d tx_during_test=%d failed=%d\n",
	       opt.node, sum.state, sum.driver, sum.before,
	       opt.n_bauds ? opt.bauds[0] : 0, sum.read_back, sum.cflag,
	       sum.pending_before, sum.pending_after, sum.tx_during, failures);

	if (stop) {
		printf("\nRESULT: FAIL (interrupted)\n");
		return 1;
	}
	if (!tested) {
		printf("\nRESULT: FAIL (nothing tested)\n");
		return 1;
	}
	printf("\nRESULT: %s (%d failed)\n", failures ? "FAIL" : "PASS", failures);
	return failures ? 1 : 0;
}
