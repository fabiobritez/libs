/*
 * spi_check - board test of the spi library.
 *
 * By default it sends no SPI frame: it does not know which chip sits on
 * each node, and a frame always drives something on MOSI. It opens
 * /dev/spidev0.0, 1.0 and 2.0, shows the configuration the kernel holds
 * for each one, and tests everything that does not reach the bus: argument
 * checks, kernel errors raised before the transfer starts, outputs left
 * unchanged on error, and the lock with several threads.
 *
 * -m changes the clock mode of each node and puts it back (no frame).
 * -x sends the frames given on the command line to one node, in the mode
 * given with -M; with -b 16, as 16-bit words, one spi_xfer16 per word.
 * What comes back is printed, never checked. The tap is checked on the
 * calls each level already makes: rejected calls and kernel errors by
 * default, every frame with -x.
 *
 * Exit status: 0 if every check passed, 1 otherwise, also when no node
 * could be opened. Lines marked "ok" or "FAIL" are checks; everything else
 * is a report. SUMMARY lines have a fixed format, one per node, for grep.
 */
#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <linux/types.h>
#include <linux/spi/spidev.h>

#include "spi.h"

/* The toolchain's kernel headers are from Linux 3.1; 4.1 has these. */
#ifndef SPI_IOC_RD_MODE32
#define SPI_IOC_RD_MODE32 _IOR(SPI_IOC_MAGIC, 5, __u32)
#endif

#define NODE_MAX 8
#define XFER_MAX 4096
#define OPS_MAX 32
#define THREADS 4
#define THREAD_ROUNDS 1000
#define SENTINEL 0xa5
#define SENTINEL16 0xa5a5
/* Tap entries kept, and bytes of tx and rx kept per entry. */
#define LOG_MAX 64
#define LOG_BYTES 16
#define BUFSIZ_PATH "/sys/module/spidev/parameters/bufsiz"
#define CLK_SUMMARY "/sys/kernel/debug/clk/clk_summary"
/* Input clock of the HPS SPI masters in the socfpga device tree. */
#define DW_CLOCK "spi_m_clk"

static const char *const default_nodes[] = {
	"/dev/spidev0.0", "/dev/spidev1.0", "/dev/spidev2.0"
};

#define N_DEFAULT (sizeof(default_nodes) / sizeof(default_nodes[0]))

/* ideas.md, section 1. speed 0: not stated. */
static const struct {
	const char *path;
	unsigned mode;
	unsigned long speed;
	const char *what;
} expected[] = {
	{ "/dev/spidev0.0", 1, 0, "DesignWare (HPS)" },
	{ "/dev/spidev1.0", 1, 0, "DesignWare (HPS)" },
	{ "/dev/spidev2.0", 0, 20000000, "Altera SPI (FPGA)" },
};

static const struct {
	unsigned bit;
	const char *name;
} mode_names[] = {
	{ SPI_CS_HIGH, "CS_HIGH" }, { SPI_LSB_FIRST, "LSB_FIRST" },
	{ SPI_3WIRE, "3WIRE" }, { SPI_LOOP, "LOOP" }, { SPI_NO_CS, "NO_CS" },
	{ SPI_READY, "READY" },
};

static const struct {
	int code;
	const char *name;
} errno_names[] = {
	{ EINVAL, "EINVAL" }, { EMSGSIZE, "EMSGSIZE" }, { EFAULT, "EFAULT" },
	{ ENOTTY, "ENOTTY" }, { EIO, "EIO" }, { ETIMEDOUT, "ETIMEDOUT" },
	{ ESHUTDOWN, "ESHUTDOWN" }, { EBUSY, "EBUSY" }, { EPERM, "EPERM" },
	{ ENOENT, "ENOENT" }, { ENODEV, "ENODEV" }, { ENXIO, "ENXIO" },
	{ EACCES, "EACCES" }, { EISDIR, "EISDIR" }, { EINTR, "EINTR" },
	{ ENOMEM, "ENOMEM" },
};

/* One transfer asked with -w, -W or -r. */
struct op {
	char kind;		/* 'w' full duplex, 'W' write only, 'r' read only */
	size_t len;
	uint8_t *tx;
};

static struct {
	const char *nodes[NODE_MAX];
	unsigned n_nodes;
	int mode_trip;		/* -m */
	const char *xnode;	/* -x */
	int xmode;		/* -M, or -1 */
	int bits;		/* -b: 8 or 16 */
	struct op ops[OPS_MAX];
	unsigned n_ops;
} opt;

static int failures;

/* --- output ------------------------------------------------------------ */

static void check(const char *name, int ok)
{
	printf("  %-56s %s\n", name, ok ? "ok" : "FAIL");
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

static long us_between(const struct timespec *a, const struct timespec *b)
{
	return (long)(b->tv_sec - a->tv_sec) * 1000000L +
	       (b->tv_nsec - a->tv_nsec) / 1000;
}

static void now(struct timespec *t)
{
	clock_gettime(CLOCK_MONOTONIC, t);
}

static void hexdump(const char *label, const uint8_t *p, size_t len)
{
	size_t i;

	printf("    %s", label);
	for (i = 0; i < len; i++) {
		if (i && i % 16 == 0)
			printf("\n    %*s", (int)strlen(label), "");
		printf(" %02x", p[i]);
	}
	printf("\n");
}

static int all_bytes(const uint8_t *p, size_t len, uint8_t v)
{
	size_t i;

	for (i = 0; i < len; i++)
		if (p[i] != v)
			return 0;
	return 1;
}

/* --- tap ---------------------------------------------------------------- */

struct tap_entry {
	unsigned bits;
	size_t words;
	const void *tx_ptr;
	int rx_null;
	uint8_t tx[LOG_BYTES], rx[LOG_BYTES];
	int result;
};

struct tap_log {
	int copy_tx;		/* 0 when tx may be unreadable */
	unsigned count;
	struct tap_entry e[LOG_MAX];
};

static struct tap_log tlog;

static size_t min_size(size_t a, size_t b)
{
	return a < b ? a : b;
}

static void tap(void *ctx, unsigned bits, const void *tx, const void *rx,
		size_t words, int result)
{
	struct tap_log *log = ctx;
	struct tap_entry *e;
	size_t n = min_size(words * (bits / 8), LOG_BYTES);

	if (log->count < LOG_MAX) {
		e = &log->e[log->count];
		e->bits = bits;
		e->words = words;
		e->tx_ptr = tx;
		e->rx_null = rx == NULL;
		memset(e->tx, 0, sizeof(e->tx));
		memset(e->rx, 0, sizeof(e->rx));
		if (tx && log->copy_tx)
			memcpy(e->tx, tx, n);
		if (rx)
			memcpy(e->rx, rx, n);
		e->result = result;
	}
	log->count++;
}

static int tap_on(struct spi *dev, int copy_tx)
{
	tlog.count = 0;
	tlog.copy_tx = copy_tx;
	return spi_set_tap(dev, tap, &tlog);
}

static void tap_off(struct spi *dev)
{
	spi_set_tap(dev, NULL, NULL);
}

/*
 * Entry k shows one call with these arguments and result: rx is what the
 * caller got, or NULL to expect none. Entries past LOG_MAX are not kept.
 */
static int tap_saw(unsigned k, unsigned bits, const void *tx, const void *rx,
		   size_t words, int result)
{
	const struct tap_entry *e;
	size_t n = min_size(words * (bits / 8), LOG_BYTES);

	if (k >= tlog.count)
		return 0;
	if (k >= LOG_MAX)
		return 1;
	e = &tlog.e[k];
	if (e->bits != bits || e->words != words || e->result != result ||
	    e->rx_null != (rx == NULL) || (e->tx_ptr == NULL) != (tx == NULL))
		return 0;
	/* Without the copy, only the pointer: tx may be unreadable. */
	if (!tlog.copy_tx)
		return e->tx_ptr == tx;
	if (tx && memcmp(e->tx, tx, n))
		return 0;
	return !rx || !memcmp(e->rx, rx, n);
}

/* --- configuration, read from the kernel on a descriptor of our own ----- */

struct cfg {
	int err;		/* 0, or -errno of the first read that failed */
	__u32 mode;
	int mode32;		/* SPI_IOC_RD_MODE32 answered */
	__u8 lsb;
	__u8 bits;
	__u32 speed;
};

/* What the SUMMARY line of each node shows. */
static struct node_sum {
	const char *state;	/* present, absent, error */
	struct cfg cfg;
	int have_cfg;
	int failed;
} sums[NODE_MAX];
static unsigned opened;

/*
 * Independent of the library on purpose: it shows what the kernel holds,
 * so a check can tell whether the library changed it.
 */
static void read_cfg(const char *path, struct cfg *c)
{
	__u8 mode8;
	int fd;

	memset(c, 0, sizeof(*c));
	fd = open(path, O_RDONLY | O_CLOEXEC);
	if (fd < 0) {
		c->err = -errno;
		return;
	}
	if (ioctl(fd, SPI_IOC_RD_MODE32, &c->mode) == 0) {
		c->mode32 = 1;
	} else if (ioctl(fd, SPI_IOC_RD_MODE, &mode8) == 0) {
		c->mode = mode8;
	} else {
		c->err = -errno;
		goto out;
	}
	if (ioctl(fd, SPI_IOC_RD_LSB_FIRST, &c->lsb) < 0 ||
	    ioctl(fd, SPI_IOC_RD_BITS_PER_WORD, &c->bits) < 0 ||
	    ioctl(fd, SPI_IOC_RD_MAX_SPEED_HZ, &c->speed) < 0)
		c->err = -errno;
out:
	close(fd);
}

static int same_cfg(const struct cfg *a, const struct cfg *b)
{
	return !a->err && !b->err && a->mode == b->mode && a->lsb == b->lsb &&
	       a->bits == b->bits && a->speed == b->speed;
}

static void print_cfg(const char *path, const struct cfg *c)
{
	char str[32];
	size_t i;
	unsigned rest;

	if (c->err) {
		printf("  configuration: %s\n", rstr(c->err, str, sizeof(str)));
		return;
	}
	printf("  mode 0x%02X (%s): SPI mode %u (CPOL %u, CPHA %u), flags:",
	       (unsigned)c->mode, c->mode32 ? "RD_MODE32" : "RD_MODE",
	       (unsigned)(c->mode & 3), (unsigned)(c->mode >> 1 & 1),
	       (unsigned)(c->mode & 1));
	rest = (unsigned)c->mode & ~3u;
	if (!rest)
		printf(" none");
	for (i = 0; i < sizeof(mode_names) / sizeof(mode_names[0]); i++) {
		if (rest & mode_names[i].bit) {
			printf(" %s", mode_names[i].name);
			rest &= ~mode_names[i].bit;
		}
	}
	if (rest)
		printf(" 0x%X", rest);
	printf("\n");
	printf("  bit order: %s first\n", c->lsb ? "LSB" : "MSB");
	printf("  bits per word: %u%s\n", (unsigned)c->bits,
	       c->bits == 0 ? " (0: the kernel uses 8)" : "");
	printf("  max speed: %lu Hz\n", (unsigned long)c->speed);

	for (i = 0; i < sizeof(expected) / sizeof(expected[0]); i++) {
		if (strcmp(expected[i].path, path))
			continue;
		printf("  compared with ideas.md, section 1 (%s): mode %u %s",
		       expected[i].what, expected[i].mode,
		       (c->mode & 3) == expected[i].mode ? "same" : "DIFFERENT");
		if (expected[i].speed)
			printf(", %lu Hz %s", expected[i].speed,
			       c->speed == expected[i].speed ? "same" : "DIFFERENT");
		printf("\n");
	}
}

/*
 * The driver of the controller behind a node, from sysfs. ".." in a sysfs
 * path follows the real directory tree: spidevB.C/device is spiB.C, and
 * above it come spiB, the spi_master directory and the controller, the
 * first one with a driver.
 */
static void print_controller(const char *path)
{
	char dir[256], link[300], target[256], *slash;
	const char *name = strrchr(path, '/');
	ssize_t n;
	size_t len;
	int up;

	name = name ? name + 1 : path;
	snprintf(dir, sizeof(dir), "/sys/class/spidev/%s/device", name);
	for (up = 0; up < 4; up++) {
		len = strlen(dir);
		if (len + 4 >= sizeof(dir))
			break;
		memcpy(dir + len, "/..", 4);
		snprintf(link, sizeof(link), "%s/driver", dir);
		n = readlink(link, target, sizeof(target) - 1);
		if (n <= 0)
			continue;
		target[n] = '\0';
		slash = strrchr(target, '/');
		printf("  controller driver: %s\n", slash ? slash + 1 : target);
		return;
	}
	printf("  controller driver: unknown (not found from /sys/class/spidev/%s)\n",
	       name);
}

static void print_bufsiz(void)
{
	char buf[32];
	FILE *f = fopen(BUFSIZ_PATH, "r");

	if (!f) {
		printf("spidev bufsiz: unknown (%s: %s)\n", BUFSIZ_PATH,
		       strerror(errno));
		return;
	}
	if (fgets(buf, sizeof(buf), f)) {
		buf[strcspn(buf, "\n")] = '\0';
		printf("spidev bufsiz: %s bytes (the library allows %d)\n", buf,
		       XFER_MAX);
	}
	fclose(f);
}

/*
 * The DesignWare divider works from this clock, so it tells which speeds
 * the HPS masters can give. Needs debugfs mounted; only a report.
 */
static void print_dw_clock(void)
{
	char line[256], *p;
	FILE *f = fopen(CLK_SUMMARY, "r");

	if (!f) {
		printf("%s: unknown (%s: %s)\n", DW_CLOCK, CLK_SUMMARY,
		       strerror(errno));
		return;
	}
	while (fgets(line, sizeof(line), f)) {
		p = line + strspn(line, " \t");
		if (strncmp(p, DW_CLOCK, strlen(DW_CLOCK)) ||
		    !strchr(" \t", p[strlen(DW_CLOCK)]))
			continue;
		p[strcspn(p, "\n")] = '\0';
		printf("%s (name, enable, prepare, rate in Hz, ...): %s\n",
		       DW_CLOCK, p);
		fclose(f);
		return;
	}
	printf("%s: not in %s\n", DW_CLOCK, CLK_SUMMARY);
	fclose(f);
}

/* --- checks without hardware -------------------------------------------- */

static void no_hardware(void)
{
	char want[64], tmp[] = "/tmp/spi_check.XXXXXX";
	struct spi *const mark = (struct spi *)&failures;
	struct spi *d;
	uint8_t buf[4];
	uint16_t w[2] = { SENTINEL16, SENTINEL16 };
	int fd, r, all;

	printf("\nWithout hardware\n");

	snprintf(want, sizeof(want), "%d.%d.%d+", SPI_VERSION_MAJOR,
		 SPI_VERSION_MINOR, SPI_VERSION_PATCH);
	check("spi_version() matches the header",
	      strncmp(spi_version(), want, strlen(want)) == 0);

	d = mark;
	check("open(NULL) gives -EINVAL", spi_open(NULL, &d) == -EINVAL);
	check("open(path, NULL) gives -EINVAL",
	      spi_open("/dev/spidev0.0", NULL) == -EINVAL);
	r = spi_open("/dev/spidev-does-not-exist", &d);
	check("open of a missing path gives -ENOENT", r == -ENOENT);
	r = spi_open("/dev/null", &d);
	check("open of /dev/null gives -ENOTTY", r == -ENOTTY);
	r = spi_open("/", &d);
	check("open of a directory gives -EISDIR", r == -EISDIR);
	fd = mkstemp(tmp);
	if (fd >= 0) {
		r = spi_open(tmp, &d);
		check("open of a regular file gives -ENOTTY", r == -ENOTTY);
		close(fd);
		unlink(tmp);
	} else {
		printf("  regular file: cannot create %s, skipped\n", tmp);
	}
	check("failed opens leave the output unchanged", d == mark);

	memset(buf, SENTINEL, sizeof(buf));
	all = spi_close(NULL) == -EINVAL && spi_lock(NULL) == -EINVAL &&
	      spi_unlock(NULL) == -EINVAL && spi_set_mode(NULL, 0) == -EINVAL &&
	      spi_xfer(NULL, buf, buf, 1) == -EINVAL &&
	      spi_xfer16(NULL, w, w, 1) == -EINVAL &&
	      spi_set_tap(NULL, tap, &tlog) == -EINVAL;
	check("every function gives -EINVAL for a NULL handle", all);
	check("... and leaves its outputs unchanged",
	      all_bytes(buf, sizeof(buf), SENTINEL) &&
	      w[0] == SENTINEL16 && w[1] == SENTINEL16);
}

/* --- per node, no frame ------------------------------------------------- */

struct other {
	struct spi *dev;
	int unlock;
};

/* Only spi_unlock: it never frees the handle. */
static void *other_thread(void *arg)
{
	struct other *o = arg;

	o->unlock = spi_unlock(o->dev);
	return NULL;
}

struct worker {
	struct spi *dev;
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
		if (spi_lock(w->dev)) {
			w->errors++;
			continue;
		}
		if (inside++)
			overlaps++;
		/* Nested, as the library's own functions do. */
		if (spi_lock(w->dev) || spi_unlock(w->dev))
			w->errors++;
		sched_yield();
		entries++;
		inside--;
		if (spi_unlock(w->dev))
			w->errors++;
	}
	return NULL;
}

static void test_threads(struct spi *dev)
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
static int test_no_frame(const char *path, struct spi *dev)
{
	static uint8_t big[XFER_MAX + 1];
	static uint16_t big16[XFER_MAX / 2 + 1];
	uint16_t w[2];
	struct spi *const mark = (struct spi *)&failures;
	struct spi *d2 = mark;
	struct cfg before, after;
	struct other o;
	pthread_t t;
	uint8_t tx[4], rx[4];
	void *page;
	long pagesz;
	int all, r, zfd, tap_set, tap_seen = 0;
	unsigned rejected;
	char str[32];

	read_cfg(path, &before);

	tap_set = tap_on(dev, 1) == 0;
	check("spi_set_tap gives 0", tap_set);
	memset(rx, SENTINEL, sizeof(rx));
	memset(tx, 0, sizeof(tx));
	all = spi_xfer(dev, tx, rx, 0) == -EINVAL &&
	      spi_xfer(dev, NULL, NULL, 1) == -EINVAL &&
	      spi_xfer(dev, NULL, rx, 0) == -EINVAL;
	check("spi_xfer: len 0 or both buffers NULL gives -EINVAL", all);
	all = spi_xfer(dev, big, NULL, XFER_MAX + 1) == -EMSGSIZE &&
	      spi_xfer(dev, NULL, big, XFER_MAX + 1) == -EMSGSIZE &&
	      spi_xfer(dev, big, big, (size_t)-1) == -EMSGSIZE;
	check("spi_xfer: len above 4096 gives -EMSGSIZE", all);
	check("... with outputs unchanged",
	      all_bytes(rx, sizeof(rx), SENTINEL) &&
	      all_bytes(big, sizeof(big), 0));
	w[0] = w[1] = SENTINEL16;
	all = spi_xfer16(dev, w, w, 0) == -EINVAL &&
	      spi_xfer16(dev, NULL, NULL, 1) == -EINVAL &&
	      spi_xfer16(dev, NULL, w, 0) == -EINVAL;
	check("spi_xfer16: 0 words or both buffers NULL gives -EINVAL", all);
	all = spi_xfer16(dev, big16, NULL, XFER_MAX / 2 + 1) == -EMSGSIZE &&
	      spi_xfer16(dev, NULL, big16, XFER_MAX / 2 + 1) == -EMSGSIZE &&
	      spi_xfer16(dev, big16, big16, (size_t)-1 / 2) == -EMSGSIZE;
	check("spi_xfer16: more than 2048 words gives -EMSGSIZE", all);
	check("... with outputs unchanged",
	      w[0] == SENTINEL16 && w[1] == SENTINEL16 &&
	      all_bytes((const uint8_t *)big16, sizeof(big16), 0));
	all = spi_set_mode(dev, 4) == -EINVAL &&
	      spi_set_mode(dev, UINT_MAX) == -EINVAL;
	check("spi_set_mode above 3 gives -EINVAL", all);
	tap_off(dev);
	rejected = tlog.count;

	/*
	 * A tx buffer the kernel cannot read: in Linux 4.1 spidev copies tx
	 * before it starts the transfer, so this is a kernel error with no
	 * frame on the bus.
	 */
	pagesz = sysconf(_SC_PAGESIZE);
	zfd = open("/dev/zero", O_RDONLY | O_CLOEXEC);
	page = MAP_FAILED;
	if (zfd >= 0 && pagesz > 0)
		page = mmap(NULL, (size_t)pagesz, PROT_NONE, MAP_PRIVATE, zfd, 0);
	if (page != MAP_FAILED) {
		/* The tap must not read tx here: the page is unreadable. */
		tap_on(dev, 0);
		memset(rx, SENTINEL, sizeof(rx));
		r = spi_xfer(dev, page, rx, sizeof(rx));
		printf("  spi_xfer with an unreadable tx: %s\n",
		       rstr(r, str, sizeof(str)));
		check("kernel error passed unchanged (-EFAULT)", r == -EFAULT);
		check("... with rx unchanged", all_bytes(rx, sizeof(rx), SENTINEL));
		w[0] = w[1] = SENTINEL16;
		r = spi_xfer16(dev, page, w, 2);
		printf("  spi_xfer16 with an unreadable tx: %s\n",
		       rstr(r, str, sizeof(str)));
		check("kernel error passed unchanged (-EFAULT)", r == -EFAULT);
		check("... with rx unchanged",
		      w[0] == SENTINEL16 && w[1] == SENTINEL16);
		tap_off(dev);
		all = tlog.count == 2 &&
		      tap_saw(0, 8, page, NULL, sizeof(rx), -EFAULT) &&
		      tap_saw(1, 16, page, NULL, 2, -EFAULT);
		check("tap: once per call, bits, words, -EFAULT, rx NULL", all);
		tap_seen = 1;
		r = spi_xfer(dev, page, rx, sizeof(rx));
		check("NULL removes the tap (another -EFAULT call)",
		      r == -EFAULT && tlog.count == 2);
		munmap(page, (size_t)pagesz);
	} else {
		printf("  unreadable tx: cannot map a page, skipped\n");
	}
	if (zfd >= 0)
		close(zfd);
	/* 0 calls proves something only if the tap was set and was seen. */
	if (tap_set && tap_seen)
		check("no rejected call reached the tap", rejected == 0);
	else
		printf("  rejected calls and the tap: tap not set or never seen, skipped\n");

	/* Never a default mode: a write would stay on the node. */
	if (before.err) {
		printf("  spi_set_mode to the current mode: cannot read the mode (%s), skipped\n",
		       rstr(before.err, str, sizeof(str)));
	} else {
		r = spi_set_mode(dev, (unsigned)(before.mode & 3));
		read_cfg(path, &after);
		check("spi_set_mode to the current mode gives 0", r == 0);
		check("... and the node is unchanged", same_cfg(&before, &after));
	}

	r = spi_open(path, &d2);
	check("second spi_open of the same node gives -EBUSY", r == -EBUSY);
	check("... and leaves the output unchanged", d2 == mark);
	if (r == 0)
		spi_close(d2);

	all = spi_lock(dev) == 0 && spi_lock(dev) == 0 &&
	      spi_unlock(dev) == 0 && spi_unlock(dev) == 0;
	check("lock twice, unlock twice (recursive)", all);
	check("unlock without lock gives -EPERM", spi_unlock(dev) == -EPERM);

	if (spi_lock(dev) == 0) {
		o.dev = dev;
		o.unlock = 1;
		if (pthread_create(&t, NULL, other_thread, &o) == 0) {
			pthread_join(t, NULL);
			check("unlock from another thread gives -EPERM",
			      o.unlock == -EPERM);
		} else {
			check("start a thread", 0);
		}
		r = spi_close(dev);
		check("close while this thread holds the handle gives -EBUSY",
		      r == -EBUSY);
		if (r != -EBUSY)
			return 0;	/* the handle may be gone: do not touch it */
		check("unlock after the refused close", spi_unlock(dev) == 0);
	} else {
		check("spi_lock gives 0", 0);
	}

	test_threads(dev);
	return 1;
}

/* --- -m: clock mode round trip, no frame -------------------------------- */

static void block_signals(sigset_t *old)
{
	sigset_t set;

	sigemptyset(&set);
	sigaddset(&set, SIGINT);
	sigaddset(&set, SIGTERM);
	sigaddset(&set, SIGHUP);
	sigaddset(&set, SIGQUIT);
	sigaddset(&set, SIGTSTP);
	/* A "| tee" that dies would kill us with the mode still changed. */
	sigaddset(&set, SIGPIPE);
	pthread_sigmask(SIG_BLOCK, &set, old);
}

static void mode_round_trip(const char *path)
{
	struct cfg c0, c1, c2, c3;
	struct spi *d;
	sigset_t old;
	unsigned cur, other;
	int r, rr;
	char str[32];

	read_cfg(path, &c0);
	if (c0.err) {
		printf("  mode round trip: cannot read the mode, skipped\n");
		return;
	}
	cur = (unsigned)(c0.mode & 3);
	other = cur ^ SPI_CPHA;
	printf("  mode round trip: %u -> %u -> %u (signals blocked meanwhile)\n",
	       cur, other, cur);

	block_signals(&old);
	r = spi_open(path, &d);
	if (r) {
		pthread_sigmask(SIG_SETMASK, &old, NULL);
		check("mode round trip: open", 0);
		return;
	}
	r = spi_set_mode(d, other);
	read_cfg(path, &c1);
	spi_close(d);
	read_cfg(path, &c2);
	printf("  spi_set_mode(%u): %s; mode now 0x%02X, after spi_close 0x%02X\n",
	       other, rstr(r, str, sizeof(str)), (unsigned)c1.mode,
	       (unsigned)c2.mode);
	if (r == 0) {
		check("the node takes the new clock bits",
		      !c1.err && (c1.mode & 3) == other);
		check("... and keeps every other flag",
		      !c1.err && (c1.mode & ~3u) == (c0.mode & ~3u));
		printf("  the new mode %s after spi_close\n",
		       !c2.err && c2.mode == c1.mode ? "persists" : "DOES NOT persist");
	} else {
		check("a mode the kernel rejects leaves the node unchanged",
		      same_cfg(&c0, &c1));
	}

	rr = spi_open(path, &d);
	if (!rr) {
		rr = spi_set_mode(d, cur);
		spi_close(d);
	}
	read_cfg(path, &c3);
	pthread_sigmask(SIG_SETMASK, &old, NULL);
	printf("  restore: %s; mode now 0x%02X\n", rstr(rr, str, sizeof(str)),
	       (unsigned)c3.mode);
	check("mode restored", rr == 0 && same_cfg(&c0, &c3));
}

/* --- -x: the frames the person asked for -------------------------------- */

/*
 * -b 16: every word of every -w is one spi_xfer16 of one word, so chip
 * select goes up between words. Stops at the first error.
 */
static int frames16(struct spi *dev, unsigned *sent, int *tap_ok)
{
	struct timespec t0, t1;
	unsigned k, n = 0;
	size_t i;
	uint16_t tx, rx;
	int r;
	char str[32];

	for (k = 0; k < opt.n_ops; k++) {
		const struct op *o = &opt.ops[k];

		for (i = 0; i + 1 < o->len; i += 2) {
			tx = (uint16_t)(o->tx[i] << 8 | o->tx[i + 1]);
			rx = SENTINEL16;
			now(&t0);
			r = spi_xfer16(dev, &tx, &rx, 1);
			now(&t1);
			if (!tap_saw(n, 16, &tx, r ? NULL : &rx, 1, r))
				*tap_ok = 0;
			*sent = ++n;
			if (r) {
				printf("  frame %u (one 16-bit word): tx 0x%04X: %s in %ld us\n",
				       n, tx, rstr(r, str, sizeof(str)),
				       us_between(&t0, &t1));
				check("... rx unchanged on error", rx == SENTINEL16);
				return 0;
			}
			printf("  frame %u (one 16-bit word): tx 0x%04X rx 0x%04X (not checked) in %ld us\n",
			       n, tx, rx, us_between(&t0, &t1));
		}
	}
	return 1;
}

/* What comes back is shown, never judged: a floating MISO also gives 0. */
static void transfers(const char *path, struct spi *dev)
{
	static uint8_t rx[XFER_MAX];
	struct timespec t0, t1;
	struct cfg c0, c1;
	sigset_t old;
	unsigned k, cur, sent = 0;
	int r, ok = 1, tap_ok = 1;
	char str[32];

	printf("  transfers (-x): %u -w in mode %d, %d-bit words, at the node's speed; rx not checked\n",
	       opt.n_ops, opt.xmode, opt.bits);

	read_cfg(path, &c0);
	if (c0.err) {
		printf("  cannot read the current mode (%s): no frame sent\n",
		       rstr(c0.err, str, sizeof(str)));
		check("read the current mode before -M", 0);
		return;
	}
	cur = (unsigned)(c0.mode & 3);
	block_signals(&old);
	r = spi_set_mode(dev, (unsigned)opt.xmode);
	printf("  spi_set_mode(%d): %s\n", opt.xmode, rstr(r, str, sizeof(str)));
	check("spi_set_mode for the transfers", r == 0);
	if (r) {
		printf("  no frame sent\n");
		pthread_sigmask(SIG_SETMASK, &old, NULL);
		return;
	}

	tap_on(dev, 1);
	if (opt.bits == 16)
		ok = frames16(dev, &sent, &tap_ok);
	for (k = 0; opt.bits == 8 && r == 0 && k < opt.n_ops; k++) {
		const struct op *o = &opt.ops[k];
		uint8_t *rxp = o->kind == 'W' ? NULL : rx;

		memset(rx, SENTINEL, o->len);
		now(&t0);
		r = spi_xfer(dev, o->kind == 'r' ? NULL : o->tx, rxp, o->len);
		now(&t1);
		if (!tap_saw(k, 8, o->kind == 'r' ? NULL : o->tx,
			     r ? NULL : rxp, o->len, r))
			tap_ok = 0;
		sent++;
		printf("  frame %u (%s, %u bytes): %s in %ld us\n", k + 1,
		       o->kind == 'w' ? "full duplex" :
		       o->kind == 'W' ? "write only, rx NULL" :
		       "read only, tx NULL", (unsigned)o->len,
		       rstr(r, str, sizeof(str)), us_between(&t0, &t1));
		if (o->kind != 'r')
			hexdump("tx", o->tx, o->len);
		else
			printf("    tx (zeros)\n");
		if (r == 0 && rxp)
			hexdump("rx (not checked)", rx, o->len);
		else if (r && rxp)
			check("... rx unchanged on error",
			      all_bytes(rx, o->len, SENTINEL));
		if (r)
			ok = 0;
	}
	check(opt.bits == 16 ? "every spi_xfer16 returned 0 (rx not checked)" :
	      "every spi_xfer returned 0 (rx not checked)", ok);
	tap_off(dev);
	check("tap: once per transfer, with bits, words, tx, rx, result",
	      tap_ok && tlog.count == sent);

	r = spi_set_mode(dev, cur);
	read_cfg(path, &c1);
	pthread_sigmask(SIG_SETMASK, &old, NULL);
	printf("  mode restored to %u: %s; mode now 0x%02X\n", cur,
	       rstr(r, str, sizeof(str)), (unsigned)c1.mode);
	check("mode restored", r == 0 && same_cfg(&c0, &c1));
}

/* --- per node ------------------------------------------------------------ */

static void run_node(const char *path, struct node_sum *sum)
{
	struct spi *dev = NULL;
	int r;
	char str[32];

	printf("\nNode %s\n", path);
	r = spi_open(path, &dev);
	if (r == -ENOENT || r == -ENODEV || r == -ENXIO) {
		sum->state = "absent";
		printf("  absent (%s)\n", rstr(r, str, sizeof(str)));
		if (opt.xnode && !strcmp(opt.xnode, path))
			check("node given with -x is present", 0);
		return;
	}
	check("open", r == 0);
	if (r) {
		sum->state = "error";
		printf("  open: %s%s\n", rstr(r, str, sizeof(str)),
		       r == -EACCES ? " (run it as root)" : "");
		return;
	}
	sum->state = "present";
	opened++;

	print_controller(path);
	read_cfg(path, &sum->cfg);
	sum->have_cfg = 1;
	print_cfg(path, &sum->cfg);

	if (!test_no_frame(path, dev))
		return;

	if (opt.xnode && !strcmp(opt.xnode, path))
		transfers(path, dev);

	r = spi_close(dev);
	check("close", r == 0);

	if (opt.mode_trip)
		mode_round_trip(path);
}

/* Configuration as read when the node was opened, before any test. */
static void summary(const char *path, const struct node_sum *sum)
{
	const struct cfg *c = &sum->cfg;
	char str[32];

	printf("SUMMARY node=%s state=%s", path, sum->state);
	if (!sum->have_cfg)
		printf(" mode=none bits=none lsb_first=none max_hz=none");
	else if (c->err)
		printf(" mode=error(%s) bits=none lsb_first=none max_hz=none",
		       rstr(c->err, str, sizeof(str)));
	else
		printf(" mode=%u flags=0x%X bits=%u lsb_first=%u max_hz=%lu",
		       (unsigned)(c->mode & 3), (unsigned)c->mode & ~3u,
		       (unsigned)c->bits, (unsigned)c->lsb,
		       (unsigned long)c->speed);
	printf(" failed=%d\n", sum->failed);
}

/* --- main --------------------------------------------------------------- */

static void usage(const char *argv0)
{
	printf("usage: %s [-n node]... [-m] [-x node -M mode [-b 16] {-w hex | -W hex | -r len}...]\n"
	       "  -n node   only this node; repeat for several. Default /dev/spidev0.0, 1.0, 2.0\n"
	       "  -m        change the clock mode of each node and restore it (no frame)\n"
	       "  -x node   send the frames below to this node: IT WRITES TO THE CHIP\n"
	       "  -M mode   SPI mode 0-3 for those frames, required; restored afterwards\n"
	       "  -b 16     16-bit words: -w takes words of 4 hex digits (-w 1200 or\n"
	       "            -w 1200:1100), each one sent alone with spi_xfer16; no -W, -r\n"
	       "  -w hex    one full-duplex frame, e.g. -w 1000 or -w 10:00\n"
	       "  -W hex    one write-only frame (rx NULL)\n"
	       "  -r len    one read-only frame of len bytes (tx NULL: sends zeros)\n"
	       "  Each -w, -W or -r is one transfer with its own chip select, in order,\n"
	       "  at the node's speed. What comes back is printed, not checked.\n"
	       "  Up to %d frames of up to %d bytes.\n",
	       argv0, OPS_MAX, XFER_MAX);
}

static int hexval(int c)
{
	if (c >= '0' && c <= '9')
		return c - '0';
	if (c >= 'a' && c <= 'f')
		return c - 'a' + 10;
	if (c >= 'A' && c <= 'F')
		return c - 'A' + 10;
	return -1;
}

/* Hex digits in pairs; ' ', ':', ',', '.' and '-' are ignored. */
static int parse_hex(const char *s, uint8_t *out, size_t *len)
{
	size_t n = 0;
	int hi = -1, v;

	for (; *s; s++) {
		if (strchr(" :,.-", *s))
			continue;
		v = hexval((unsigned char)*s);
		if (v < 0)
			return -1;
		if (hi < 0) {
			hi = v;
		} else {
			if (n == XFER_MAX)
				return -1;
			out[n++] = (uint8_t)(hi << 4 | v);
			hi = -1;
		}
	}
	if (hi >= 0 || n == 0)
		return -1;
	*len = n;
	return 0;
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

static int add_op(char kind, const char *arg)
{
	struct op *o;
	unsigned long v;

	if (opt.n_ops == OPS_MAX)
		return -1;
	o = &opt.ops[opt.n_ops];
	o->kind = kind;
	o->tx = NULL;
	if (kind == 'r') {
		if (parse_uint(arg, 1, XFER_MAX, &v))
			return -1;
		o->len = (size_t)v;
	} else {
		o->tx = malloc(XFER_MAX);
		if (!o->tx || parse_hex(arg, o->tx, &o->len))
			return -1;
	}
	opt.n_ops++;
	return 0;
}

static int parse(int argc, char **argv)
{
	unsigned long v;
	int c;

	opt.xmode = -1;
	opt.bits = 8;
	while ((c = getopt(argc, argv, "n:mx:M:b:w:W:r:h")) != -1) {
		switch (c) {
		case 'n':
			if (opt.n_nodes == NODE_MAX)
				return -1;
			opt.nodes[opt.n_nodes++] = optarg;
			break;
		case 'm':
			opt.mode_trip = 1;
			break;
		case 'x':
			opt.xnode = optarg;
			break;
		case 'M':
			if (parse_uint(optarg, 0, 3, &v))
				return -1;
			opt.xmode = (int)v;
			break;
		case 'b':
			if (parse_uint(optarg, 8, 16, &v) || (v != 8 && v != 16))
				return -1;
			opt.bits = (int)v;
			break;
		case 'w':
		case 'W':
		case 'r':
			if (add_op((char)c, optarg))
				return -1;
			break;
		default:
			return -1;
		}
	}
	if (optind != argc)
		return -1;
	/*
	 * Frame options only make sense with -x, and -x needs a frame and a
	 * mode: the node's could be anything, and the chip would read
	 * garbage.
	 */
	if (!opt.xnode != !opt.n_ops || !opt.xnode != (opt.xmode < 0))
		return -1;
	if (opt.bits == 16) {
		if (!opt.xnode)
			return -1;
		/* Whole words only, and only full-duplex frames. */
		for (v = 0; v < opt.n_ops; v++)
			if (opt.ops[v].kind != 'w' || opt.ops[v].len % 2)
				return -1;
	}
	if (!opt.n_nodes) {
		for (v = 0; v < N_DEFAULT; v++)
			opt.nodes[opt.n_nodes++] = default_nodes[v];
	}
	/* The -x node is tested like any other, and only once. */
	if (opt.xnode) {
		for (v = 0; v < opt.n_nodes; v++)
			if (!strcmp(opt.nodes[v], opt.xnode))
				break;
		if (v == opt.n_nodes) {
			if (opt.n_nodes == NODE_MAX)
				return -1;
			opt.nodes[opt.n_nodes++] = opt.xnode;
		}
	}
	return 0;
}

int main(int argc, char **argv)
{
	unsigned n;

	/* Lines must reach the file even if the program dies halfway. */
	setvbuf(stdout, NULL, _IOLBF, 0);

	printf("spi_check %s\n", spi_version());
	if (parse(argc, argv)) {
		usage(argv[0]);
		printf("\nRESULT: FAIL (bad options)\n");
		return 1;
	}
	printf("options: nodes");
	for (n = 0; n < opt.n_nodes; n++)
		printf(" %s", opt.nodes[n]);
	printf("%s", opt.mode_trip ? ", -m" : "");
	if (opt.xnode)
		printf(", -x %s -M %d -b %d with %u -w/-W/-r", opt.xnode,
		       opt.xmode, opt.bits, opt.n_ops);
	printf("\nbuilt with GCC %s\n", __VERSION__);
	print_bufsiz();
	print_dw_clock();

	no_hardware();
	for (n = 0; n < opt.n_nodes; n++) {
		int before = failures;

		run_node(opt.nodes[n], &sums[n]);
		sums[n].failed = failures - before;
	}

	printf("\n");
	for (n = 0; n < opt.n_nodes; n++)
		summary(opt.nodes[n], &sums[n]);

	if (!opened) {
		printf("\nRESULT: FAIL (nothing tested)\n");
		return 1;
	}
	printf("\nRESULT: %s (%d failed)\n", failures ? "FAIL" : "PASS", failures);
	return failures ? 1 : 0;
}
