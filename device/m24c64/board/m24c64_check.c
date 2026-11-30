/*
 * m24c64_check - board test of the m24c64 library.
 *
 * Levels (LEEME.md, "Prueba en la placa", has the exact list of what each
 * one emits):
 * - no option: reads only. init (one current address read of one byte)
 *   and random reads of the array, of several sizes and places; the tap
 *   checks every transfer. The content is not printed, only how many bytes
 *   are 0xFF and a hash; -d prints it.
 * - -i: also reads the identification page (M24C64-D) at the address + 8.
 *   A read there sends two address bytes to whatever answers at that
 *   address: run it only where that is known to be an M24C64-D.
 * - -w ADDR: also writes. ADDR is a page boundary chosen by the person in
 *   charge; the 8 bytes from ADDR - 4 to ADDR + 3 (two pages) are saved,
 *   written with their complement, read back, written again with what they
 *   held and read back. Four page writes: two write cycles on each of the
 *   two pages. SIGINT, SIGTERM, SIGHUP and SIGQUIT do not stop it before
 *   the restore. -w runs only if the read-only part had no failure.
 *
 * The guard: the tap checks every transaction against what the step may
 * emit, whatever the library does, and the run aborts at the first one
 * out of it. The tap runs after the transaction: what aborts has already
 * reached the bus. After an abort the program makes no transfer but one:
 * in -w, a read of the 8 bytes, to show how they were left.
 *
 * Every call with invalid arguments that could write goes to an instance
 * whose bus is not an open adapter (test/test_m24c64.c): safety never
 * depends on the code under test. Reads out of range also go to the real
 * instance, where the guard would catch them.
 *
 * Exit status 0 if every check passed, 1 otherwise. Lines ending in "ok" or
 * "FAIL" are checks; the rest is a report. SUMMARY lines have a fixed
 * format for grep.
 */
#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "i2c.h"
#include "m24c64.h"

static int failures;

static void check(const char *name, int ok)
{
	printf("  %-62s %s\n", name, ok ? "ok" : "FAIL");
	if (!ok)
		failures++;
}

/* The PC tests: same splitting, vectors and argument checks, this compiler. */
#define M24C64_PURE_ONLY
#include "../test/test_m24c64.c"

#define ADDR_DEFAULT 0x50	/* E2 E1 E0 = 000, p10 */
#define CUTOFF 3
#define ROUNDS 100
#define THREADS 4
#define LOG_MAX 4096
#define TX_MAX 40
#define RX_MAX 256
#define ARG_TIMEOUT_S 20
#define WLEN 8			/* bytes the write step writes */

static const struct {
	int code;
	const char *name;
} errno_names[] = {
	{ EREMOTEIO, "EREMOTEIO" }, { EIO, "EIO" }, { ENXIO, "ENXIO" },
	{ ETIMEDOUT, "ETIMEDOUT" }, { EAGAIN, "EAGAIN" },
	{ ESHUTDOWN, "ESHUTDOWN" }, { EOPNOTSUPP, "EOPNOTSUPP" },
	{ ENODEV, "ENODEV" }, { EPROTO, "EPROTO" }, { EINVAL, "EINVAL" },
	{ EBUSY, "EBUSY" }, { EPERM, "EPERM" }, { EMSGSIZE, "EMSGSIZE" },
	{ ENOENT, "ENOENT" }, { ENOTTY, "ENOTTY" }, { EACCES, "EACCES" },
	{ EINTR, "EINTR" }, { ERANGE, "ERANGE" }, { EBADF, "EBADF" },
	{ EINPROGRESS, "EINPROGRESS" },
};

static struct {
	int bus;		/* -1 until -b */
	unsigned addr;
	int dump;		/* -d */
	int id;			/* -i */
	int write;		/* -w */
	unsigned wat;		/* -w: the page boundary */
} opt;

/* --- output -------------------------------------------------------------- */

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

static const char *rstr(int r, char *buf, size_t size)
{
	if (r >= 0)
		snprintf(buf, size, "%d", r);
	else
		snprintf(buf, size, "-%s (%d)", ename(r), -r);
	return buf;
}

/* "-EREMOTEIO(121)": the SUMMARY form, without spaces. */
static const char *sstr(int r, char *buf, size_t size)
{
	if (r >= 0)
		snprintf(buf, size, "%d", r);
	else
		snprintf(buf, size, "-%s(%d)", ename(r), -r);
	return buf;
}

static int is_nack(int r)
{
	return r == -EREMOTEIO || r == -EIO || r == -ENXIO;
}

static long long now_us(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return (long long)t.tv_sec * 1000000LL + t.tv_nsec / 1000;
}

static void hex(const uint8_t *b, size_t n)
{
	size_t i;

	for (i = 0; i < n; i++)
		printf("%s%02X", i ? " " : "", b[i]);
}

static struct i2c *bus;

/* --- tap ----------------------------------------------------------------- */

struct tap_entry {
	pthread_t thread;
	unsigned addr;
	size_t tx_len, rx_len;
	uint8_t tx[TX_MAX], rx[RX_MAX];
	int rx_null;
	int result;
	long long us;		/* CLOCK_MONOTONIC when the tap ran */
};

/* Written by the tap, which runs with the bus held: no lock of its own. */
static struct {
	int recording;
	unsigned count;
	struct tap_entry e[LOG_MAX];
} tlog;

/*
 * The guard: what the step running now may emit. Reads at the chip's
 * address: one byte with no address (init), or a random read of 1 to 256
 * bytes that does not run past 8192. With -i, at the address + 8, a random
 * read within the 32 bytes, first address byte 0. Writes only in -w: a
 * page write inside the 8 bytes of the step, within one page, whose data
 * are the complement or the saved bytes. Anything else aborts the run.
 */
#define G_READ 0
#define G_WRITE 1

static struct {
	int mode;
	unsigned addr;
	int id;
	unsigned w0;		/* first byte of the write step */
	uint8_t pattern[WLEN], saved[WLEN];
	unsigned writes;	/* every write transaction seen */
} guard;

static volatile sig_atomic_t aborted;
static char abort_why[200];

static int data_is(const uint8_t *data, size_t n, unsigned off,
		   const uint8_t *ref)
{
	return memcmp(data, ref + (off - guard.w0), n) == 0;
}

static const char *guard_fault(unsigned addr, const uint8_t *tx,
			       size_t tx_len, size_t rx_len)
{
	unsigned off;
	size_t n;

	if (addr == guard.addr + 8 && guard.id) {
		if (!rx_len)
			return "write to the identification page";
		if (tx_len != 2 || tx[0] != 0 || tx[1] >= 32 ||
		    rx_len > 32u - tx[1])
			return "identification page read out of its 32 bytes";
		return NULL;
	}
	if (addr != guard.addr)
		return "transaction to another address";
	if (!rx_len) {
		if (guard.mode != G_WRITE)
			return "write not allowed in this step";
		if (tx_len < 3 || tx_len > 2 + M24C64_PAGE_SIZE)
			return "write of another length";
		off = (unsigned)tx[0] << 8 | tx[1];
		n = tx_len - 2;
		if (off < guard.w0 || off + n > guard.w0 + WLEN)
			return "write outside the 8 bytes of the step";
		if (off / 32 != (off + (unsigned)n - 1) / 32)
			return "write across a page boundary";
		if (!data_is(tx + 2, n, off, guard.pattern) &&
		    !data_is(tx + 2, n, off, guard.saved))
			return "write of other data";
		return NULL;
	}
	if (tx_len == 0)
		return rx_len == 1 ? NULL : "current address read of more than one byte";
	if (tx_len != 2)
		return "read without exactly two address bytes";
	off = (unsigned)tx[0] << 8 | tx[1];
	if (off >= M24C64_SIZE || rx_len > RX_MAX ||
	    rx_len > M24C64_SIZE - off)
		return "read out of the array, or of more than 256 bytes";
	return NULL;
}

static void guard_check(unsigned addr, const uint8_t *tx, size_t tx_len,
			size_t rx_len)
{
	const char *why;
	size_t k;
	int len;

	if (!rx_len)
		guard.writes++;
	if (aborted)
		return;
	why = guard_fault(addr, tx, tx_len, rx_len);
	if (!why)
		return;
	len = snprintf(abort_why, sizeof(abort_why), "%s, at 0x%02X: tx", why,
		       addr);
	for (k = 0; k < tx_len && k < 12 && len > 0 &&
	     (size_t)len < sizeof(abort_why) - 4; k++)
		len += snprintf(abort_why + len, sizeof(abort_why) - (size_t)len,
				" %02X", tx[k]);
	if (len > 0 && (size_t)len < sizeof(abort_why) - 16)
		snprintf(abort_why + len, sizeof(abort_why) - (size_t)len,
			 ", rx %u", (unsigned)rx_len);
	aborted = 1;
}

static void tap(void *ctx, unsigned addr, const uint8_t *tx, size_t tx_len,
		const uint8_t *rx, size_t rx_len, int result)
{
	struct tap_entry *e;

	(void)ctx;
	guard_check(addr, tx, tx_len, rx_len);
	if (!tlog.recording)
		return;
	if (tlog.count < LOG_MAX) {
		e = &tlog.e[tlog.count];
		e->thread = pthread_self();
		e->addr = addr;
		e->tx_len = tx_len;
		e->rx_len = rx_len;
		memset(e->tx, 0, sizeof(e->tx));
		if (tx)
			memcpy(e->tx, tx, tx_len < sizeof(e->tx) ? tx_len :
			       sizeof(e->tx));
		if (rx)
			memcpy(e->rx, rx, rx_len < sizeof(e->rx) ? rx_len :
			       sizeof(e->rx));
		e->rx_null = rx == NULL;
		e->result = result;
		e->us = now_us();
	}
	tlog.count++;
}

static void tap_on(void)
{
	i2c_lock(bus);
	tlog.count = 0;
	tlog.recording = 1;
	i2c_unlock(bus);
}

static void tap_off(void)
{
	i2c_lock(bus);
	tlog.recording = 0;
	i2c_unlock(bus);
}

static unsigned tap_n(void)
{
	return tlog.count < LOG_MAX ? tlog.count : LOG_MAX;
}

static void tap_dump(const char *indent)
{
	unsigned i;
	size_t k;
	char s[32];

	for (i = 0; i < tap_n() && i < 40; i++) {
		const struct tap_entry *e = &tlog.e[i];

		printf("%s0x%02X tx", indent, e->addr);
		for (k = 0; k < e->tx_len && k < sizeof(e->tx); k++)
			printf(" %02X", e->tx[k]);
		printf(", rx %u:", (unsigned)e->rx_len);
		for (k = 0; !e->rx_null && k < e->rx_len && k < 8; k++)
			printf(" %02X", e->rx[k]);
		if (e->rx_len > 8)
			printf(" ...");
		printf(", %s\n", rstr(e->result, s, sizeof(s)));
	}
	if (tap_n() > 40)
		printf("%s... %u more\n", indent, tap_n() - 40);
}

/* e is a random read of n bytes from off at addr, with result r. */
static int is_read(const struct tap_entry *e, unsigned addr, unsigned off,
		   size_t n)
{
	return e->addr == addr && e->tx_len == 2 && e->tx[0] == (off >> 8) &&
	       e->tx[1] == (off & 0xffu) && e->rx_len == n;
}

/*
 * The frames of one m24c64_read of [off, off + len), all successful: one
 * random read per 256 bytes, in order, from the same thread, with the bytes
 * of buf on the bus.
 */
static int read_frames(unsigned addr, unsigned off, size_t len,
		       const uint8_t *buf)
{
	size_t done = 0, n;
	unsigned i = 0;

	while (done < len) {
		n = len - done < 256 ? len - done : 256;
		if (i >= tap_n() ||
		    !is_read(&tlog.e[i], addr, off + (unsigned)done, n) ||
		    tlog.e[i].result != 0 || tlog.e[i].rx_null ||
		    !pthread_equal(tlog.e[i].thread, tlog.e[0].thread) ||
		    memcmp(tlog.e[i].rx, buf + done, n))
			return 0;
		done += n;
		i++;
	}
	return i == tap_n() && tlog.count <= LOG_MAX;
}

/* --- the chip ------------------------------------------------------------ */

static uint8_t img[M24C64_SIZE];	/* the array, from the first read */

static struct {
	struct m24c64 dev;
	const char *state;
	int init_r;
	unsigned init_reads, init_writes, read_only_writes;
	int img_ok;
	long long full_us;
	unsigned ff;
	uint32_t hash;
	const char *id;
	int id_r;
	unsigned id_ff;
	uint8_t idbuf[M24C64_ID_SIZE];
	int failed;
} chip;

/* FNV-1a, 32 bits: tells two contents apart without printing them. */
static uint32_t fnv(const uint8_t *b, size_t n)
{
	uint32_t h = 2166136261u;
	size_t i;

	for (i = 0; i < n; i++) {
		h ^= b[i];
		h *= 16777619u;
	}
	return h;
}

static int init_chip(void)
{
	char s[32];
	unsigned i, w = 0;

	printf("  m24c64_init, with the tap\n");
	memset(&chip.dev, 0, sizeof(chip.dev));
	tap_on();
	chip.init_r = m24c64_init(&chip.dev, bus, opt.addr);
	tap_off();
	for (i = 0; i < tap_n(); i++) {
		const struct tap_entry *e = &tlog.e[i];

		if (!e->rx_len)
			w++;
		printf("    %s, %u address bytes, %u bytes, %s\n",
		       e->rx_len ? "read" : "WRITE", (unsigned)e->tx_len,
		       (unsigned)(e->rx_len ? e->rx_len : e->tx_len),
		       rstr(e->result, s, sizeof(s)));
	}
	chip.init_writes = w;
	chip.init_reads = tap_n() - w;
	printf("    init gives %s\n", rstr(chip.init_r, s, sizeof(s)));
	check("init: no write on the bus", w == 0 && tlog.count <= LOG_MAX);
	check("init: one read of one byte, no address byte, nothing else",
	      tap_n() == 1 && tlog.e[0].addr == opt.addr &&
	      tlog.e[0].tx_len == 0 && tlog.e[0].rx_len == 1);
	if (aborted)
		return 0;
	if (is_nack(chip.init_r)) {
		chip.state = "absent";
		return 0;
	}
	if (chip.init_r) {
		chip.state = "error";
		return 0;
	}
	check("init fills the instance (address, bus)",
	      chip.dev.addr == opt.addr && chip.dev.bus == bus);
	return 1;
}

/* The whole array in one call: 32 transfers of 256 bytes. */
static void full_read(void)
{
	static uint8_t again[M24C64_SIZE];
	long long t0;
	unsigned i;
	int r, frames;
	char s[32];

	printf("  the whole array, one m24c64_read of 8192 bytes\n");
	tap_on();
	t0 = now_us();
	r = m24c64_read(&chip.dev, 0, img, sizeof(img));
	chip.full_us = now_us() - t0;
	tap_off();
	if (aborted)
		return;
	frames = r == 0 && read_frames(opt.addr, 0, sizeof(img), img);
	if (!frames)
		tap_dump("      ");
	printf("    %s, %lld us\n", rstr(r, s, sizeof(s)), chip.full_us);
	check("8192 bytes: no error", r == 0);
	check("... 32 random reads of 256 bytes, in order, bytes as on the bus",
	      frames);
	if (r)
		return;
	chip.img_ok = 1;
	for (i = 0; i < sizeof(img); i++)
		chip.ff += img[i] == 0xff;
	chip.hash = fnv(img, sizeof(img));
	printf("    %u bytes are 0xFF, hash 0x%08X\n", chip.ff,
	       (unsigned)chip.hash);
	r = m24c64_read(&chip.dev, 0, again, sizeof(again));
	if (aborted)
		return;
	check("... a second read gives the same bytes",
	      r == 0 && memcmp(again, img, sizeof(img)) == 0);
}

/* Reads of several sizes and places, each one against the whole read. */
static void placed_reads(void)
{
	static const struct {
		unsigned off;
		size_t len;
		const char *what;
	} rd[] = {
		{ 0x0000, 1, "first byte" },
		{ 0x1fff, 1, "last byte" },
		{ 0x0010, 32, "across the page boundary 0x0020" },
		{ 0x001e, 4, "2 + 2 around 0x0020" },
		{ 0x0fff, 2, "across 0x1000" },
		{ 0x00f0, 300, "across the 256-byte transfers" },
		{ 0x0100, 256, "exactly one transfer" },
		{ 0x0100, 257, "one transfer and one byte" },
		{ 0x1fc0, 64, "the last two pages" },
		{ 0x1f00, 256, "the last 256 bytes" },
		{ 0x0003, 8189, "from 3 to the end" },
	};
	static uint8_t buf[M24C64_SIZE];
	unsigned i;
	int r, ok = 1, frames = 1;
	char s[32];

	printf("  reads of several sizes and places\n");
	for (i = 0; i < sizeof(rd) / sizeof(rd[0]) && !aborted; i++) {
		memset(buf, 0, sizeof(buf));
		tap_on();
		r = m24c64_read(&chip.dev, rd[i].off, buf, rd[i].len);
		tap_off();
		if (aborted)
			return;
		printf("    0x%04X + %4u (%s): %s\n", rd[i].off,
		       (unsigned)rd[i].len, rd[i].what, rstr(r, s, sizeof(s)));
		if (r || memcmp(buf, img + rd[i].off, rd[i].len))
			ok = 0;
		if (!read_frames(opt.addr, rd[i].off, rd[i].len, buf)) {
			tap_dump("      ");
			frames = 0;
		}
	}
	check("each one gives the bytes of the whole read", ok);
	check("... with one random read per 256 bytes, at its address",
	      frames);
}

/* The whole array again, in short reads of varied sizes. */
static void short_reads(void)
{
	static const size_t sizes[] = { 1, 7, 31, 32, 33, 64, 100, 255, 256,
					257, 300, 2, 3 };
	static uint8_t sum[M24C64_SIZE];
	unsigned off = 0, k = 0, calls = 0;
	size_t n;
	int r, ok = 1;

	printf("  the whole array again, in short reads (1 to 300 bytes)\n");
	memset(sum, 0, sizeof(sum));
	while (off < M24C64_SIZE && !aborted) {
		n = sizes[k++ % (sizeof(sizes) / sizeof(sizes[0]))];
		if (n > M24C64_SIZE - off)
			n = M24C64_SIZE - off;
		r = m24c64_read(&chip.dev, off, sum + off, n);
		if (r)
			ok = 0;
		off += (unsigned)n;
		calls++;
	}
	if (aborted)
		return;
	printf("    %u calls\n", calls);
	check("the short reads put together equal the long one",
	      ok && memcmp(sum, img, sizeof(img)) == 0);
}

/* Out of range and length 0, on the real instance: nothing on the bus. */
static void refused(void)
{
	uint8_t buf[4];
	int ok;

	printf("  out of range and length 0 (the tap must see nothing)\n");
	memset(buf, 0xa5, sizeof(buf));
	tap_on();
	ok = m24c64_read(&chip.dev, 8192, buf, 1) == -EINVAL &&
	     m24c64_read(&chip.dev, 8191, buf, 2) == -EINVAL &&
	     m24c64_read(&chip.dev, 0, buf, 8193) == -EINVAL &&
	     m24c64_read(&chip.dev, 0xffffffffu, buf, 1) == -EINVAL &&
	     m24c64_read(&chip.dev, 0, NULL, 1) == -EINVAL &&
	     m24c64_read_id(&chip.dev, 32, buf, 1) == -EINVAL &&
	     m24c64_read_id(&chip.dev, 31, buf, 2) == -EINVAL &&
	     m24c64_read(&chip.dev, 0, buf, 0) == 0 &&
	     m24c64_read(&chip.dev, 8191, buf, 0) == 0;
	tap_off();
	if (aborted)
		return;
	check("-EINVAL past 8192, 0 for length 0", ok);
	check("... no transaction, buffer unchanged",
	      tlog.count == 0 && buf[0] == 0xa5 && buf[3] == 0xa5);
}

struct worker {
	pthread_t th;
	unsigned base;
	unsigned errors;
};

static void *worker_fn(void *arg)
{
	struct worker *wk = arg;
	uint8_t buf[64];
	unsigned k, off;

	for (k = 0; k < ROUNDS && !aborted; k++) {
		/* 64 bytes that cross a page, moving through a quarter. */
		off = wk->base + (k * 48u) % 1920u + 16u;
		if (m24c64_read(&chip.dev, off, buf, sizeof(buf)) ||
		    memcmp(buf, img + off, sizeof(buf)))
			wk->errors++;
	}
	return NULL;
}

/* Several threads on the same instance, each one in its own quarter. */
static void threads(void)
{
	struct worker wk[THREADS];
	sigset_t all, old;
	unsigned i, errors = 0, bad = 0;
	int started = 0;

	printf("  %u threads on the same instance, %u reads of 64 bytes each\n",
	       THREADS, ROUNDS);
	sigfillset(&all);
	pthread_sigmask(SIG_BLOCK, &all, &old);
	tap_on();
	for (i = 0; i < THREADS; i++) {
		memset(&wk[i], 0, sizeof(wk[i]));
		wk[i].base = i * 2048u;
		if (pthread_create(&wk[i].th, NULL, worker_fn, &wk[i]))
			break;
		started++;
	}
	pthread_sigmask(SIG_SETMASK, &old, NULL);
	for (i = 0; i < (unsigned)started; i++)
		pthread_join(wk[i].th, NULL);
	tap_off();
	if (aborted)
		return;
	for (i = 0; i < (unsigned)started; i++)
		errors += wk[i].errors;
	for (i = 0; i < tap_n(); i++)
		if (tlog.e[i].tx_len != 2 || tlog.e[i].rx_len != 64 ||
		    tlog.e[i].result != 0)
			bad++;
	check("threads: every read gives the bytes of the whole read",
	      started == THREADS && errors == 0);
	check("... one random read of 64 bytes each, nothing else",
	      tlog.count == (unsigned)started * ROUNDS && bad == 0);
}

static void dump(const uint8_t *b, size_t n, const char *what)
{
	size_t i;

	printf("  %s (-d)\n", what);
	for (i = 0; i < n; i += 16) {
		printf("    %04X:", (unsigned)i);
		printf(" ");
		hex(b + i, n - i < 16 ? n - i : 16);
		printf("\n");
	}
}

static void read_only_part(void)
{
	unsigned w0 = guard.writes;

	full_read();
	if (!aborted && chip.img_ok) {
		placed_reads();
		if (!aborted)
			short_reads();
		if (!aborted)
			threads();
	}
	if (!aborted)
		refused();
	chip.read_only_writes = guard.writes - w0;
	if (aborted)
		return;
	printf("    %u writes in the read-only part\n", chip.read_only_writes);
	check("read-only part: no write (guard)", chip.read_only_writes == 0);
	if (opt.dump && chip.img_ok)
		dump(img, sizeof(img), "content of the array");
}

/* --- -i: the identification page ------------------------------------------ */

static void id_part(void)
{
	uint8_t part[M24C64_ID_SIZE];
	unsigned ida = opt.addr + 8, i;
	int r, frames;
	char s[32];

	printf("\n  identification page at 0x%02X (-i)\n", ida);
	chip.id = "error";
	tap_on();
	r = m24c64_read_id(&chip.dev, 0, chip.idbuf, sizeof(chip.idbuf));
	tap_off();
	if (aborted)
		return;
	chip.id_r = r;
	frames = tap_n() == 1 && is_read(&tlog.e[0], ida, 0, 32);
	printf("    32 bytes from 0: %s\n", rstr(r, s, sizeof(s)));
	check("read_id: one random read of 32 bytes at the address + 8",
	      frames);
	if (is_nack(r)) {
		printf("    nothing answers at 0x%02X: not an M24C64-D, or no page\n",
		       ida);
		chip.id = "nack";
		return;
	}
	if (r) {
		tap_dump("      ");
		check("read_id: no error other than a NACK", 0);
		return;
	}
	for (i = 0; i < sizeof(chip.idbuf); i++)
		chip.id_ff += chip.idbuf[i] == 0xff;
	printf("    %u bytes are 0xFF\n", chip.id_ff);
	memset(part, 0, sizeof(part));
	r = m24c64_read_id(&chip.dev, 10, part, 22);
	if (aborted)
		return;
	check("read_id from 10, 22 bytes: the same bytes",
	      r == 0 && memcmp(part, chip.idbuf + 10, 22) == 0);
	chip.id = "read";
	if (opt.dump)
		dump(chip.idbuf, sizeof(chip.idbuf),
		     "content of the identification page");
}

/* --- -w: write, read back, restore --------------------------------------- */

static volatile sig_atomic_t stop_req;

/* Before a restore that follows a failed write: covers t_W (5 ms, p25). */
#define RESTORE_WAIT_MS 20

/* Sleeps ms, resumed after a signal. */
static void pause_ms(long ms)
{
	struct timespec t, left;

	t.tv_sec = ms / 1000;
	t.tv_nsec = ms % 1000 * 1000000L;
	while (nanosleep(&t, &left) && errno == EINTR)
		t = left;
}

static void on_stop(int sig)
{
	(void)sig;
	stop_req = 1;
}

static struct {
	const char *state;
	int saved_r;
	int write_r, back_r, restore_r, verify_r, array_r;
	int back_same, restored, array_same;
	long long tw_us[2];
	unsigned polls[2];
	int timed[2];
	unsigned cycles;
	int attempted;		/* the complement was sent to the library */
	uint8_t after[WLEN];
	int after_r;
} wr;

/*
 * The frames of one m24c64_write of the 8 bytes, as the datasheet wants
 * them: per page, one page write, then polls (random reads of one byte at
 * the same address) until one succeeds. Fills tw_us and polls when cycles
 * is set (the write of the complement).
 */
static int write_frames(const uint8_t *data, int timed)
{
	unsigned i = 0, page, off, np;
	size_t n;

	for (page = 0; page < 2; page++) {
		off = guard.w0 + page * 4u;
		n = 4;
		if (i >= tap_n())
			return 0;
		{
			const struct tap_entry *e = &tlog.e[i];

			if (e->addr != opt.addr || e->rx_len != 0 ||
			    e->tx_len != 2 + n || e->tx[0] != (off >> 8) ||
			    e->tx[1] != (off & 0xffu) || e->result != 0 ||
			    memcmp(e->tx + 2, data + page * 4u, n))
				return 0;
		}
		np = 0;
		for (i++; i < tap_n() && is_read(&tlog.e[i], opt.addr, off, 1) &&
		     tlog.e[i].result != 0; i++)
			np++;
		if (i >= tap_n() || !is_read(&tlog.e[i], opt.addr, off, 1) ||
		    tlog.e[i].result != 0)
			return 0;
		if (timed) {
			/* From the end of the page write to the poll that answered. */
			wr.tw_us[page] = tlog.e[i].us - tlog.e[i - np - 1].us;
			wr.polls[page] = np;
			wr.timed[page] = 1;
		}
		i++;
	}
	return i == tap_n() && tlog.count <= LOG_MAX;
}

/* How many page writes reached the bus without a NACK-like error. */
static unsigned writes_sent(void)
{
	unsigned i, n = 0;

	for (i = 0; i < tap_n(); i++)
		if (tlog.e[i].rx_len == 0 && !is_nack(tlog.e[i].result))
			n++;
	return n;
}

static void after_abort(void)
{
	char s[32];

	wr.after_r = m24c64_read(&chip.dev, guard.w0, wr.after, WLEN);
	printf("    after the abort: the 8 bytes read %s:",
	       rstr(wr.after_r, s, sizeof(s)));
	if (!wr.after_r) {
		printf(" ");
		hex(wr.after, WLEN);
	}
	printf(" (saved: ");
	hex(guard.saved, WLEN);
	printf(")\n");
	wr.state = "aborted";
}

static void write_part(void)
{
	struct sigaction sa, old[4];
	static const int sigs[4] = { SIGINT, SIGTERM, SIGHUP, SIGQUIT };
	struct sigaction ign, old_pipe;
	uint8_t now[WLEN], back[WLEN];
	unsigned i, k, w0 = opt.wat - 4, sent;
	int r, ok;
	char s[32];

	printf("\n  write step (-w 0x%04X): bytes 0x%04X to 0x%04X, two pages\n",
	       opt.wat, w0, w0 + WLEN - 1);
	wr.state = "error";
	memset(&sa, 0, sizeof(sa));
	sa.sa_handler = on_stop;
	sigemptyset(&sa.sa_mask);
	sa.sa_flags = SA_RESTART;
	for (i = 0; i < 4; i++)
		sigaction(sigs[i], &sa, &old[i]);
	/* A closed pipe on stdout must not kill the step before the restore. */
	memset(&ign, 0, sizeof(ign));
	ign.sa_handler = SIG_IGN;
	sigemptyset(&ign.sa_mask);
	sigaction(SIGPIPE, &ign, &old_pipe);

	wr.saved_r = r = m24c64_read(&chip.dev, w0, now, WLEN);
	if (aborted)
		goto out;
	if (r || memcmp(now, img + w0, WLEN)) {
		printf("    the 8 bytes changed since the whole read, or cannot be read (%s): NOT written\n",
		       rstr(r, s, sizeof(s)));
		wr.state = "skipped_moving";
		goto out;
	}
	i2c_lock(bus);
	guard.w0 = w0;
	memcpy(guard.saved, now, WLEN);
	for (i = 0; i < WLEN; i++)
		guard.pattern[i] = (uint8_t)~now[i];
	i2c_unlock(bus);
	/* Before anything is written: if the run dies, this line says it. */
	printf("SUMMARY saved at=0x%04X bytes=", w0);
	hex(guard.saved, WLEN);
	printf("\n");
	if (stop_req) {
		printf("    signal before writing: NOT written\n");
		wr.state = "interrupted";
		goto out;
	}

	i2c_lock(bus);
	guard.mode = G_WRITE;
	i2c_unlock(bus);

	/* 1: the complement, every bit flipped. */
	printf("    writing the complement: ");
	hex(guard.pattern, WLEN);
	printf("\n");
	wr.attempted = 1;
	tap_on();
	wr.write_r = m24c64_write(&chip.dev, w0, guard.pattern, WLEN);
	tap_off();
	sent = writes_sent();
	wr.cycles += sent;
	tap_dump("      ");
	if (aborted) {
		after_abort();
		goto out;
	}
	printf("    write: %s\n", rstr(wr.write_r, s, sizeof(s)));
	if (is_nack(wr.write_r) && sent == 0) {
		/* NACK at the first page: WC high, or something else. */
		wr.back_r = m24c64_read(&chip.dev, w0, back, WLEN);
		if (aborted)
			goto out;
		if (wr.back_r == 0 && memcmp(back, guard.saved, WLEN) == 0) {
			wr.restored = 1;
			memcpy(wr.after, back, WLEN);
			wr.after_r = 0;
			check("refused write: the 8 bytes unchanged", 1);
			printf("    the chip answers reads and refused the write: WC high? (deduction)\n");
			wr.state = "refused";
			goto out;
		}
		printf("    refused write, but the 8 bytes read %s: restoring\n",
		       rstr(wr.back_r, s, sizeof(s)));
	}
	ok = wr.write_r == 0 && write_frames(guard.pattern, 1);
	check("write: two page writes of 4 bytes, each one polled until ACK",
	      ok);
	for (i = 0; i < 2; i++)
		if (wr.timed[i])
			printf("    page %u: write cycle at most %lld us, %u polls with NACK before the ACK\n",
			       i + 1, wr.tw_us[i], wr.polls[i]);
	if (wr.write_r == 0) {
		wr.back_r = m24c64_read(&chip.dev, w0, back, WLEN);
		if (aborted)
			goto out;
		wr.back_same = wr.back_r == 0 &&
			       memcmp(back, guard.pattern, WLEN) == 0;
		printf("    read back: %s ", rstr(wr.back_r, s, sizeof(s)));
		hex(back, WLEN);
		printf("\n");
		check("... reads back the complement", wr.back_same);
	}

	/*
	 * 2: restore, whatever happened, also after a signal. After a failed
	 * write the chip may still be in its write cycle (5 ms max, p25):
	 * wait first, and try once more if the restore gets a NACK. The
	 * program may sleep; the library does not.
	 */
	if (wr.write_r)
		pause_ms(RESTORE_WAIT_MS);
	for (k = 0; k < 2; k++) {
		printf("    restoring%s: ", k ? " again" : "");
		hex(guard.saved, WLEN);
		printf("\n");
		tap_on();
		wr.restore_r = m24c64_write(&chip.dev, w0, guard.saved, WLEN);
		tap_off();
		wr.cycles += writes_sent();
		if (aborted) {
			tap_dump("      ");
			after_abort();
			goto out;
		}
		if (!is_nack(wr.restore_r))
			break;
		printf("    restore: %s\n", rstr(wr.restore_r, s, sizeof(s)));
		if (k == 0)
			pause_ms(RESTORE_WAIT_MS);
	}
	ok = wr.restore_r == 0 && write_frames(guard.saved, 0);
	if (!ok)
		tap_dump("      ");
	printf("    restore: %s\n", rstr(wr.restore_r, s, sizeof(s)));
	check("restore: two page writes of 4 bytes, each one polled", ok);
	wr.verify_r = m24c64_read(&chip.dev, w0, back, WLEN);
	if (aborted)
		goto out;
	wr.restored = wr.verify_r == 0 && memcmp(back, guard.saved, WLEN) == 0;
	memcpy(wr.after, back, WLEN);
	wr.after_r = wr.verify_r;
	check("... reads back what it held", wr.restored);
	if (!wr.restored) {
		printf("WARNING: bytes 0x%04X to 0x%04X NOT restored (were ", w0,
		       w0 + WLEN - 1);
		hex(guard.saved, WLEN);
		printf(")\n");
	}
	{
		static uint8_t all[M24C64_SIZE];

		wr.array_r = m24c64_read(&chip.dev, 0, all, sizeof(all));
		if (aborted)
			goto out;
		wr.array_same = wr.array_r == 0 &&
				memcmp(all, img, sizeof(all)) == 0;
		check("... and the whole array is as before the step",
		      wr.array_same);
	}
	wr.state = stop_req ? "interrupted" :
		   wr.write_r == 0 && wr.back_same && wr.restored ? "tested" :
		   "error";
out:
	i2c_lock(bus);
	guard.mode = G_READ;
	i2c_unlock(bus);
	for (i = 0; i < 4; i++)
		sigaction(sigs[i], &old[i], NULL);
	sigaction(SIGPIPE, &old_pipe, NULL);
}

/* --- run ----------------------------------------------------------------- */

static void run_chip(void)
{
	int f0 = failures;

	printf("\nChip at 0x%02X\n", opt.addr);
	chip.state = "error";
	chip.id = "not_asked";
	wr.state = "skipped";
	i2c_lock(bus);
	guard.addr = opt.addr;
	guard.id = opt.id;
	guard.mode = G_READ;
	i2c_unlock(bus);
	if (!init_chip())
		goto out;
	chip.state = "ok";
	read_only_part();
	if (opt.id && !aborted)
		id_part();
	/* What writes runs only after a clean read-only part. */
	if (opt.write && !aborted && (failures || !chip.img_ok)) {
		printf("\n  the read-only part failed: -w NOT run\n");
		wr.state = "not_run";
	} else if (opt.write && !aborted) {
		write_part();
	}
out:
	if (aborted)
		chip.state = "aborted";
	chip.failed = failures - f0;
}

static void summary(void)
{
	char s[32];
	unsigned i;

	printf("SUMMARY addr=0x%02X state=%s", opt.addr, chip.state);
	if (!strcmp(chip.state, "absent") || !strcmp(chip.state, "error"))
		printf(" errno=%s", sstr(chip.init_r, s, sizeof(s)));
	printf(" init_reads=%u init_writes=%u read_only_writes=%u",
	       chip.init_reads, chip.init_writes, chip.read_only_writes);
	if (chip.img_ok)
		printf(" full_read_us=%lld ff_bytes=%u hash=0x%08X",
		       chip.full_us, chip.ff, (unsigned)chip.hash);
	else
		printf(" full_read_us=NOT_READ ff_bytes=NOT_READ hash=NOT_READ");
	printf(" write=%s failed=%d\n", wr.state, chip.failed);
	if (opt.id) {
		printf("SUMMARY id addr=0x%02X read=%s", opt.addr + 8, chip.id);
		if (strcmp(chip.id, "read") && strcmp(chip.id, "not_asked"))
			printf(" errno=%s", sstr(chip.id_r, s, sizeof(s)));
		if (!strcmp(chip.id, "read"))
			printf(" ff_bytes=%u", chip.id_ff);
		printf("\n");
	}
	if (opt.write && wr.attempted) {
		printf("SUMMARY write at=0x%04X len=%d result=%s", opt.wat - 4,
		       WLEN, sstr(wr.write_r, s, sizeof(s)));
		for (i = 0; i < 2; i++) {
			if (wr.timed[i])
				printf(" page%u_tw_us=%lld page%u_polls=%u", i + 1,
				       wr.tw_us[i], i + 1, wr.polls[i]);
			else
				printf(" page%u_tw_us=NOT_MEASURED page%u_polls=NOT_MEASURED",
				       i + 1, i + 1);
		}
		if (!strcmp(wr.state, "refused"))
			printf(" readback=refused restore=%s array=NOT_READ",
			       wr.restored ? "not_needed" : "NOT_RESTORED");
		else
			printf(" readback=%s restore=%s array=%s",
			       wr.back_same ? "same" : "DIFFERS_OR_NOT_READ",
			       wr.restored ? "ok" : "NOT_RESTORED",
			       wr.array_same ? "same" : "DIFFERS_OR_NOT_READ");
		printf(" cycles=%u\n", wr.cycles);
		if (!wr.restored) {
			printf("SUMMARY write_after bytes=");
			if (wr.after_r)
				printf("%s", sstr(wr.after_r, s, sizeof(s)));
			else
				hex(wr.after, WLEN);
			printf("\n");
		}
	}
}

/* --- main ---------------------------------------------------------------- */

static void on_alarm(int sig)
{
	static const char msg[] =
		"\nRESULT: FAIL (timeout in the argument checks: a call reached the fake bus)\n";
	ssize_t w;

	(void)sig;
	w = write(1, msg, sizeof(msg) - 1);
	(void)w;
	_exit(1);
}

static void usage(const char *argv0)
{
	printf("usage: %s -b bus [-a addr] [-d] [-i] [-w addr]\n"
	       "  -b bus    /dev/i2c-<bus>. Required\n"
	       "  -a addr   chip address, hex, 50 to 57. Default %x\n"
	       "  (none)    reads only\n"
	       "  -d        print the content read (array, and page with -i)\n"
	       "  -i        also read the identification page at addr + 8\n"
	       "  -w addr   also WRITES: a page boundary, hex, 20 to 1FE0;\n"
	       "            bytes addr-4 to addr+3 are written and restored\n",
	       argv0, ADDR_DEFAULT);
}

static int parse(int argc, char **argv)
{
	unsigned long v;
	char *end;
	int c, addrs = 0;

	opt.bus = -1;
	opt.addr = ADDR_DEFAULT;
	while ((c = getopt(argc, argv, "b:a:diw:h")) != -1) {
		switch (c) {
		case 'b':
			v = strtoul(optarg, &end, 10);
			if (*end || end == optarg || v > 99 || opt.bus >= 0)
				return -1;
			opt.bus = (int)v;
			break;
		case 'a':
			v = strtoul(optarg, &end, 16);
			if (*end || end == optarg || v < 0x50 || v > 0x57 ||
			    addrs++)
				return -1;
			opt.addr = (unsigned)v;
			break;
		case 'd':
			opt.dump = 1;
			break;
		case 'i':
			opt.id = 1;
			break;
		case 'w':
			v = strtoul(optarg, &end, 16);
			if (*end || end == optarg || v % 32 || v < 0x20 ||
			    v > 0x1fe0 || opt.write)
				return -1;
			opt.write = 1;
			opt.wat = (unsigned)v;
			break;
		default:
			return -1;
		}
	}
	return optind != argc || opt.bus < 0 ? -1 : 0;
}

/* Descriptor 0 on /dev/null: see test/test_m24c64.c. */
static int stdin_to_null(void)
{
	int fd = open("/dev/null", O_RDWR);

	if (fd < 0)
		return -1;
	if (fd != 0) {
		if (dup2(fd, 0) < 0) {
			close(fd);
			return -1;
		}
		close(fd);
	}
	return 0;
}

int main(int argc, char **argv)
{
	struct sigaction sa;
	char path[32], s[32];
	int r, f0, null_ok, tested;

	setvbuf(stdout, NULL, _IOLBF, 0);
	null_ok = stdin_to_null() == 0;
	printf("m24c64_check %s (i2c %s)\n", m24c64_version(), i2c_version());
	if (parse(argc, argv)) {
		usage(argv[0]);
		printf("\nRESULT: FAIL (bad options)\n");
		return 1;
	}
	printf("options: bus %d, address 0x%02X, dump %s, identification page %s, ",
	       opt.bus, opt.addr, opt.dump ? "yes" : "no",
	       opt.id ? "READ" : "no");
	if (opt.write)
		printf("level write (WRITES 0x%04X to 0x%04X and restores them)\n",
		       opt.wat - 4, opt.wat + 3);
	else
		printf("level read_only (no writes)\n");
	printf("built with GCC %s\n", __VERSION__);

	memset(&sa, 0, sizeof(sa));
	sa.sa_handler = on_alarm;
	sigemptyset(&sa.sa_mask);
	sigaction(SIGALRM, &sa, NULL);

	f0 = failures;
	if (null_ok) {
		alarm(ARG_TIMEOUT_S);
		pure_tests();
		alarm(0);
	} else {
		printf("\nPC tests: cannot put /dev/null on descriptor 0, NOT RUN\n");
		failures++;
	}
	printf("SUMMARY vectors_and_arguments failed=%d\n", failures - f0);
	/* The library failed without a bus: it does not get one. */
	if (failures) {
		printf("\nRESULT: FAIL (vectors or argument checks failed: bus NOT opened, nothing tested)\n");
		return 1;
	}

	snprintf(path, sizeof(path), "/dev/i2c-%d", opt.bus);
	printf("\nBus %s\n", path);
	r = i2c_open(path, &bus);
	if (r) {
		printf("  i2c_open: %s%s\n", rstr(r, s, sizeof(s)),
		       r == -EACCES ? " (run it as root)" : "");
		printf("SUMMARY bus=%d open=%s chips_tested=0\n", opt.bus,
		       sstr(r, s, sizeof(s)));
		printf("\nRESULT: FAIL (nothing tested: cannot open %s)\n", path);
		return 1;
	}
	i2c_set_cutoff(bus, CUTOFF);
	/* Installed for the whole run: the guard checks every transaction. */
	i2c_set_tap(bus, tap, NULL);

	run_chip();
	tested = !strcmp(chip.state, "ok") || !strcmp(chip.state, "aborted");

	i2c_set_tap(bus, NULL, NULL);
	r = i2c_close(bus);
	check("i2c_close", r == 0);

	printf("\n");
	summary();
	printf("SUMMARY bus=%d open=ok chips_tested=%d\n", opt.bus, tested);

	if (aborted) {
		printf("\nABORTED: %s\n", abort_why);
		printf("\nRESULT: FAIL (aborted: unexpected transaction; nothing more was done, %d failed)\n",
		       failures);
		return 1;
	}
	if (!tested) {
		printf("\nRESULT: FAIL (nothing tested: nothing answers at 0x%02X, %d failed)\n",
		       opt.addr, failures);
		return 1;
	}
	if (stop_req) {
		printf("\nRESULT: FAIL (interrupted by a signal; restore=%s, %d failed)\n",
		       wr.restored ? "ok" : "see SUMMARY write", failures);
		return 1;
	}
	printf("\nRESULT: %s (%d failed, level %s)\n", failures ? "FAIL" : "PASS",
	       failures, opt.write ? "write" : "read_only");
	return failures ? 1 : 0;
}
