/*
 * i2c_check - board test of the i2c library.
 *
 * Read-only: it never calls a write function and never writes a register.
 * The only bytes it sends after an address are the register numbers of
 * reads (write the register, repeated START, read). LEEME.md lists every
 * register it reads and every address it leaves alone.
 *
 * Exit status: 0 if every check passed, 1 otherwise. Lines ending in "ok"
 * or "FAIL" are checks; everything else is a report. SUMMARY lines have a
 * fixed format, one per bus, for grep.
 */
#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <linux/i2c.h>
#include <linux/i2c-dev.h>

#include "i2c.h"

/* The toolchain's kernel headers are from Linux 3.1, older than the bit. */
#ifndef I2C_FUNC_NOSTART
#define I2C_FUNC_NOSTART 0x00000010
#endif

#define BUS_MAX 16
#define SCAN_FIRST 0x08
#define SCAN_LAST 0x77
/* SMBus Alert Response Address: a read there clears pending alerts. */
#define ARA 0x0c
#define LTC_GLOBAL 0x5b
/* ASEL pins give the LTC2975 base address + 0..8; the default base is 0x5C. */
#define LTC_RANGE_FIRST 0x5c
#define LTC_RANGE_LAST 0x64
#define CUTOFF_DEFAULT 3
#define ROUNDS_DEFAULT 100
#define THREADS 4
#define THREAD_ROUNDS 100
#define LOG_MAX 1024
#define SENTINEL 0xa5

/* LTC2975 commands; none of them is paged. */
#define LTC_STATUS_CML 0x7e
#define LTC_PMBUS_REVISION 0x98
#define LTC_MFR_EIN 0xc0
#define LTC_MFR_EIN_LEN 12
#define LTC_MFR_SPECIAL_ID 0xe7
#define LTC_MFR_COMMON 0xef
#define LTC_COMMON_NOT_BUSY 0x40
/* MAX31730 */
#define MAX_MFR_ID 0x50
#define MAX_REVISION 0x51
/* TPS6287 VSET and SX1509B RegInputDisableB: plain configuration. */
#define TPS_VSET 0x00
#define SX_INPUT_DISABLE_B 0x00
/* EMC2305: read-only identity */
#define EMC_PRODUCT_ID 0xfd
#define EMC_MFR_ID 0xfe
#define EMC_REVISION 0xff
/* Si5351 register 0, Device Status: read-only, not sticky. */
#define SI_DEVICE_STATUS 0x00

enum chip {
	UNKNOWN,
	LTC2975,
	MAX31730,
	TPS6287,
	SX1509B,
	EMC2305,
	SI5351,
	EEPROM
};

struct expect {
	unsigned bus;		/* only for the expected/found report */
	unsigned addr;
	enum chip chip;
	int optional;
	const char *what;
};

/* ideas.md, section 6 . Looked up by address alone. */
static const struct expect expected[] = {
	{ 0, 0x1c, MAX31730, 0, "MAX31730" },
	{ 0, 0x5c, LTC2975, 0, "LTC2975 A" },
	{ 0, 0x5e, LTC2975, 1, "LTC2975 C, firmware emulator address" },
	{ 0, 0x5f, LTC2975, 0, "LTC2975 B" },
	{ 0, 0x62, LTC2975, 0, "LTC2975 C" },
	{ 1, 0x3e, SX1509B, 0, "SX1509B" },
	{ 1, 0x3f, SX1509B, 0, "SX1509B" },
	{ 1, 0x44, TPS6287, 0, "TPS6287 VDDC DSP0" },
	{ 1, 0x46, TPS6287, 0, "TPS6287 VDDC DSP2" },
	{ 1, 0x47, TPS6287, 0, "TPS6287 VDDC DSP1" },
	{ 1, 0x4d, EMC2305, 0, "EMC2305" },
	{ 2, 0x50, EEPROM, 0, "optical module EEPROM" },
	{ 2, 0x60, SI5351, 0, "Si5351" },
};

#define N_EXPECTED (sizeof(expected) / sizeof(expected[0]))

/* I2C_FUNCS of the board, measured (ideas.md, section 1). */
static const unsigned long funcs_seen[BUS_MAX] = {
	0x0C7E0003, 0x0C7E0003, 0x0EFF0009, 0x0EFF0009
};

static const struct {
	unsigned long bit;
	const char *name;
} func_names[] = {
	{ I2C_FUNC_I2C, "I2C" },
	{ I2C_FUNC_10BIT_ADDR, "10BIT_ADDR" },
	{ I2C_FUNC_PROTOCOL_MANGLING, "PROTOCOL_MANGLING" },
	{ I2C_FUNC_SMBUS_PEC, "SMBUS_PEC" },
	{ I2C_FUNC_NOSTART, "NOSTART" },
	{ I2C_FUNC_SMBUS_BLOCK_PROC_CALL, "BLOCK_PROC_CALL" },
	{ I2C_FUNC_SMBUS_QUICK, "QUICK" },
	{ I2C_FUNC_SMBUS_READ_BYTE, "READ_BYTE" },
	{ I2C_FUNC_SMBUS_WRITE_BYTE, "WRITE_BYTE" },
	{ I2C_FUNC_SMBUS_READ_BYTE_DATA, "READ_BYTE_DATA" },
	{ I2C_FUNC_SMBUS_WRITE_BYTE_DATA, "WRITE_BYTE_DATA" },
	{ I2C_FUNC_SMBUS_READ_WORD_DATA, "READ_WORD_DATA" },
	{ I2C_FUNC_SMBUS_WRITE_WORD_DATA, "WRITE_WORD_DATA" },
	{ I2C_FUNC_SMBUS_PROC_CALL, "PROC_CALL" },
	{ I2C_FUNC_SMBUS_READ_BLOCK_DATA, "READ_BLOCK_DATA" },
	{ I2C_FUNC_SMBUS_WRITE_BLOCK_DATA, "WRITE_BLOCK_DATA" },
	{ I2C_FUNC_SMBUS_READ_I2C_BLOCK, "READ_I2C_BLOCK" },
	{ I2C_FUNC_SMBUS_WRITE_I2C_BLOCK, "WRITE_I2C_BLOCK" },
};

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
	{ EISDIR, "EISDIR" }, { EINTR, "EINTR" }, { EFAULT, "EFAULT" },
	{ ENOMEM, "ENOMEM" }, { EBADMSG, "EBADMSG" },
};

static struct {
	unsigned buses;		/* bit mask */
	int buses_given;	/* -b was used */
	unsigned first, last;
	unsigned cutoff;
	unsigned rounds;
	int quiet;		/* -q: no transfer function at all */
	int no_chips;		/* -i: no identity or chip tests */
	int ltc_range;		/* -l: probe the LTC2975 range */
	int block_more;		/* -o: block reads past and short of the count */
	int long_block;		/* -B: block read with max 255 */
} opt;

static int failures;
static unsigned opened;

/* Scan result per address, besides 0 and -errno. */
#define NOT_SCANNED 1
#define SKIPPED 2

struct bus_state {
	unsigned n;
	char path[32];
	struct i2c *bus;
	int scanned;
	int res[128];
	uint8_t val[128];
	int nack;		/* most frequent NACK-like error, or 0 */
	unsigned nack_addr;	/* an absent unknown address, or 0 */
	unsigned timeouts;
	int cut;
	unsigned to_addr;	/* last address that timed out */
	int codes[16], counts[16], nc;
	const char *overread;	/* SUMMARY block_overread, NULL: not measured */
};

struct ref {
	unsigned addr;
	enum chip chip;
	uint8_t byte_cmd, word_cmd;
	uint8_t byte;
	uint16_t word;
};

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

/* "0", or "-EREMOTEIO (121)" */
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

/* --- tap ---------------------------------------------------------------- */

struct tap_entry {
	pthread_t thread;
	unsigned addr;
	size_t tx_len, rx_len;
	uint8_t tx[4], rx[4];
	int rx_null;
	int result;
};

struct tap_log {
	unsigned count;
	struct tap_entry e[LOG_MAX];
};

static struct tap_log tlog;

static void tap(void *ctx, unsigned addr, const uint8_t *tx, size_t tx_len,
		const uint8_t *rx, size_t rx_len, int result)
{
	struct tap_log *log = ctx;
	struct tap_entry *e;

	if (log->count < LOG_MAX) {
		e = &log->e[log->count];
		e->thread = pthread_self();
		e->addr = addr;
		e->tx_len = tx_len;
		e->rx_len = rx_len;
		memset(e->tx, 0, sizeof(e->tx));
		memset(e->rx, 0, sizeof(e->rx));
		if (tx)
			memcpy(e->tx, tx, tx_len < 4 ? tx_len : 4);
		if (rx)
			memcpy(e->rx, rx, rx_len < 4 ? rx_len : 4);
		e->rx_null = rx == NULL;
		e->result = result;
	}
	log->count++;
}

static void tap_on(struct i2c *bus)
{
	tlog.count = 0;
	i2c_set_tap(bus, tap, &tlog);
}

static void tap_off(struct i2c *bus)
{
	i2c_set_tap(bus, NULL, NULL);
}

/* --- addresses ---------------------------------------------------------- */

static const struct expect *find_expected(unsigned addr)
{
	size_t i;

	for (i = 0; i < N_EXPECTED; i++)
		if (expected[i].addr == addr)
			return &expected[i];
	return NULL;
}

static int in_ltc_range(unsigned addr)
{
	return addr >= LTC_RANGE_FIRST && addr <= LTC_RANGE_LAST;
}

/* Why an address is not read at all, or NULL. */
static const char *skip_reason(unsigned addr)
{
	if (addr == ARA)
		return "SMBus Alert Response Address";
	if (addr == LTC_GLOBAL)
		return "LTC2975 global address";
	if (in_ltc_range(addr) && !find_expected(addr) && !opt.ltc_range)
		return "LTC2975 range";
	return NULL;
}

static enum chip chip_of(unsigned addr)
{
	const struct expect *e = find_expected(addr);

	if (e)
		return e->chip;
	if (in_ltc_range(addr) && opt.ltc_range)
		return LTC2975;
	return UNKNOWN;
}

static const char *what_of(unsigned addr)
{
	const struct expect *e = find_expected(addr);

	if (e)
		return e->what;
	return chip_of(addr) == LTC2975 ? "LTC2975 range, not in the table" :
					  "?";
}

/*
 * A plain one-byte read, like i2cdetect -r, except at the addresses of known
 * chips, where the datasheets make a bare read unsafe (the LTC2975 flags it
 * as a CML fault; on the others it reads whatever register the pointer was
 * left at, which may be clear-on-read). There, a register without side
 * effects. On the EEPROM, a current-address read.
 */
static int probe(struct i2c *bus, unsigned addr, uint8_t *val)
{
	switch (chip_of(addr)) {
	case LTC2975:
		/* MFR_COMMON never NACKs, even when the chip is busy. */
		return i2c_read_byte(bus, addr, LTC_MFR_COMMON, val);
	case MAX31730:
		return i2c_read_byte(bus, addr, MAX_MFR_ID, val);
	case TPS6287:
		return i2c_read_byte(bus, addr, TPS_VSET, val);
	case SX1509B:
		return i2c_read_byte(bus, addr, SX_INPUT_DISABLE_B, val);
	case EMC2305:
		return i2c_read_byte(bus, addr, EMC_PRODUCT_ID, val);
	case SI5351:
		return i2c_read_byte(bus, addr, SI_DEVICE_STATUS, val);
	default:
		return i2c_recv_byte(bus, addr, val);
	}
}

/* --- checks without hardware -------------------------------------------- */

static void no_hardware(void)
{
	char want[64], tmp[] = "/tmp/i2c_check.XXXXXX";
	struct i2c *const mark = (struct i2c *)&failures;
	struct i2c *b;
	uint8_t byte = SENTINEL, buf[4];
	uint16_t word = 0xa5a5;
	size_t len = 99;
	int fd, r, all;

	printf("\nWithout hardware\n");
	memset(buf, SENTINEL, sizeof(buf));

	snprintf(want, sizeof(want), "%d.%d.%d+", I2C_VERSION_MAJOR,
		 I2C_VERSION_MINOR, I2C_VERSION_PATCH);
	check("i2c_version() matches the header",
	      strncmp(i2c_version(), want, strlen(want)) == 0);

	b = mark;
	check("open(NULL) gives -EINVAL", i2c_open(NULL, &b) == -EINVAL);
	check("open(path, NULL) gives -EINVAL",
	      i2c_open("/dev/i2c-0", NULL) == -EINVAL);
	r = i2c_open("/dev/i2c-does-not-exist", &b);
	check("open of a missing path gives -ENOENT", r == -ENOENT);
	r = i2c_open("/dev/null", &b);
	check("open of /dev/null gives -ENOTTY", r == -ENOTTY);
	r = i2c_open("/", &b);
	check("open of a directory gives -EISDIR", r == -EISDIR);
	fd = mkstemp(tmp);
	if (fd >= 0) {
		r = i2c_open(tmp, &b);
		check("open of a regular file gives -ENOTTY", r == -ENOTTY);
		close(fd);
		unlink(tmp);
	} else {
		printf("  regular file: cannot create %s, skipped\n", tmp);
	}
	check("failed opens leave the output unchanged", b == mark);

	all = i2c_close(NULL) == -EINVAL && i2c_lock(NULL) == -EINVAL &&
	      i2c_unlock(NULL) == -EINVAL &&
	      i2c_set_tap(NULL, tap, &tlog) == -EINVAL &&
	      i2c_set_cutoff(NULL, 1) == -EINVAL;
	check("handle functions give -EINVAL for a NULL bus", all);
	if (opt.quiet)
		return;
	all = i2c_xfer(NULL, 0x10, NULL, 0, buf, 1) == -EINVAL &&
	      i2c_read_byte(NULL, 0x10, 0, &byte) == -EINVAL &&
	      i2c_write_byte(NULL, 0x10, 0, 0) == -EINVAL &&
	      i2c_read_word(NULL, 0x10, 0, &word) == -EINVAL &&
	      i2c_write_word(NULL, 0x10, 0, 0) == -EINVAL &&
	      i2c_send_byte(NULL, 0x10, 0) == -EINVAL &&
	      i2c_recv_byte(NULL, 0x10, &byte) == -EINVAL &&
	      i2c_read_block(NULL, 0x10, 0, buf, 4, &len) == -EINVAL;
	check("transfer functions give -EINVAL for a NULL bus", all);
	check("... and leave their outputs unchanged",
	      byte == SENTINEL && word == 0xa5a5 && len == 99 &&
	      buf[0] == SENTINEL);
}

/* --- I2C_FUNCS, with an fd of our own (no flock) ------------------------- */

static int read_funcs(const char *path, unsigned long *funcs)
{
	int fd, r = 0;

	fd = open(path, O_RDWR | O_CLOEXEC);
	if (fd < 0)
		return -errno;
	if (ioctl(fd, I2C_FUNCS, funcs) < 0)
		r = -errno;
	close(fd);
	return r;
}

static void print_funcs(unsigned n, unsigned long f)
{
	size_t i;

	printf("  I2C_FUNCS 0x%08lX", f);
	if (n < BUS_MAX && funcs_seen[n])
		printf(" (measured before: 0x%08lX, %s)", funcs_seen[n],
		       f == funcs_seen[n] ? "same" : "DIFFERENT");
	printf("\n   ");
	for (i = 0; i < sizeof(func_names) / sizeof(func_names[0]); i++)
		if (f & func_names[i].bit)
			printf(" %s", func_names[i].name);
	printf("\n");
}

/* --- tests on the handle, without transfers ------------------------------ */

struct other {
	struct i2c *bus;
	int unlock;
};

static void *other_thread(void *arg)
{
	struct other *o = arg;

	o->unlock = i2c_unlock(o->bus);
	return NULL;
}

static void test_handle(struct bus_state *s)
{
	struct i2c *const mark = (struct i2c *)&failures;
	struct i2c *b2 = mark;
	struct other o;
	pthread_t t;
	int r, all;

	r = i2c_open(s->path, &b2);
	check("second open of the same adapter gives -EBUSY (flock)",
	      r == -EBUSY && b2 == mark);
	if (r == 0)
		i2c_close(b2);

	all = i2c_lock(s->bus) == 0 && i2c_lock(s->bus) == 0 &&
	      i2c_unlock(s->bus) == 0 && i2c_unlock(s->bus) == 0;
	check("lock twice, unlock twice (recursive)", all);
	check("unlock without lock gives -EPERM", i2c_unlock(s->bus) == -EPERM);

	if (i2c_lock(s->bus) != 0) {
		check("i2c_lock gives 0", 0);
		return;
	}
	o.bus = s->bus;
	o.unlock = 1;
	if (pthread_create(&t, NULL, other_thread, &o) == 0) {
		pthread_join(t, NULL);
		check("unlock from another thread gives -EPERM",
		      o.unlock == -EPERM);
	} else {
		check("start a thread", 0);
	}
	if (o.unlock == 0)
		printf("  the other thread released the bus: not unlocking again\n");
	else
		i2c_unlock(s->bus);
}

/* Rejected calls, all of them reads: nothing may reach the bus. */
static void test_rejects(struct bus_state *s)
{
	static uint8_t big[8193];
	uint8_t rx[4], buf[4];
	size_t len = 99;
	int all;

	memset(rx, SENTINEL, sizeof(rx));
	memset(buf, SENTINEL, sizeof(buf));
	tap_on(s->bus);
	check("i2c_xfer rejects address 0x80",
	      i2c_xfer(s->bus, 0x80, NULL, 0, rx, 1) == -EINVAL);
	all = i2c_xfer(s->bus, SCAN_FIRST, NULL, 0, NULL, 1) == -EINVAL &&
	      i2c_xfer(s->bus, SCAN_FIRST, NULL, 0, big, 8193) == -EINVAL;
	check("i2c_xfer rejects rx NULL and rx_len 8193", all);
	all = i2c_read_byte(s->bus, SCAN_FIRST, 0, NULL) == -EINVAL &&
	      i2c_read_word(s->bus, SCAN_FIRST, 0, NULL) == -EINVAL &&
	      i2c_recv_byte(s->bus, SCAN_FIRST, NULL) == -EINVAL &&
	      i2c_read_block(s->bus, SCAN_FIRST, 0, NULL, 4, &len) == -EINVAL &&
	      i2c_read_block(s->bus, SCAN_FIRST, 0, buf, 4, NULL) == -EINVAL &&
	      i2c_read_block(s->bus, SCAN_FIRST, 0, buf, 0, &len) == -EINVAL &&
	      i2c_read_block(s->bus, SCAN_FIRST, 0, big, 256, &len) == -EINVAL;
	check("read functions reject NULL outputs and a bad max", all);
	check("... with outputs unchanged",
	      rx[0] == SENTINEL && buf[0] == SENTINEL && len == 99);
	tap_off(s->bus);
	check("no rejected call reached the bus (tap: 0 calls)", tlog.count == 0);
}

/* --- scan --------------------------------------------------------------- */

static void scan(struct bus_state *s)
{
	struct timespec t0, t1;
	unsigned a, row, col, k, i;
	int best = -1, r;
	char buf[32];
	const char *why;

	for (a = 0; a < 128; a++)
		s->res[a] = NOT_SCANNED;

	i2c_set_cutoff(s->bus, opt.cutoff);
	now(&t0);
	for (a = opt.first; a <= opt.last; a++) {
		if (skip_reason(a)) {
			s->res[a] = SKIPPED;
			continue;
		}
		r = probe(s->bus, a, &s->val[a]);
		s->res[a] = r;
		if (r == -ETIMEDOUT) {
			s->to_addr = a;
			s->timeouts++;
		}
		if (r == -ESHUTDOWN) {
			s->cut = 1;
			for (a++; a <= opt.last; a++)
				s->res[a] = SKIPPED;
			break;
		}
	}
	now(&t1);
	s->scanned = 1;

	printf("  scan 0x%02X-0x%02X (cutoff %u): %ld ms\n", opt.first,
	       opt.last, opt.cutoff, us_between(&t0, &t1) / 1000);

	for (a = 0; a < 128; a++) {
		r = s->res[a];
		if (r >= 0)
			continue;
		for (k = 0; k < (unsigned)s->nc; k++)
			if (s->codes[k] == r)
				break;
		if (k == (unsigned)s->nc) {
			if (s->nc == 16)
				continue;
			s->codes[s->nc] = r;
			s->counts[s->nc++] = 0;
		}
		s->counts[k]++;
	}
	for (k = 0; k < (unsigned)s->nc; k++)
		if (s->codes[k] != -ETIMEDOUT && s->codes[k] != -ESHUTDOWN &&
		    (best < 0 || s->counts[k] > s->counts[best]))
			best = (int)k;
	s->nack = best >= 0 ? s->codes[best] : 0;

	printf("       0  1  2  3  4  5  6  7  8  9  a  b  c  d  e  f\n");
	for (row = 0; row < 8; row++) {
		printf("  %02x:", row << 4);
		for (col = 0; col < 16; col++) {
			a = row << 4 | col;
			r = s->res[a];
			if (r == NOT_SCANNED)
				printf("   ");
			else if (r == SKIPPED)
				printf(" SK");
			else if (r == 0)
				printf(" %02x", a);
			else if (r == s->nack)
				printf(" --");
			else if (r == -ETIMEDOUT)
				printf(" TO");
			else if (r == -ESHUTDOWN)
				printf(" SH");
			else
				printf(" EE");
		}
		printf("\n");
	}
	printf("  (--: %s, SK: skipped, TO: -ETIMEDOUT, SH: -ESHUTDOWN, EE: other error)\n",
	       s->nack ? rstr(s->nack, buf, sizeof(buf)) : "none");

	for (a = opt.first; a <= opt.last; a++) {
		why = skip_reason(a);
		if (why && s->res[a] == SKIPPED)
			printf("  0x%02X skipped (%s)\n", a, why);
	}
	if (s->cut)
		printf("  bus cut after %u timeouts in a row; the rest was not scanned\n",
		       opt.cutoff);

	printf("  NACK errno histogram:\n");
	if (!s->nc)
		printf("    no errors\n");
	for (k = 0; k < (unsigned)s->nc; k++) {
		printf("    %-24s %3d address%s", rstr(s->codes[k], buf, sizeof(buf)),
		       s->counts[k], s->counts[k] == 1 ? "" : "es");
		if (s->counts[k] <= 8) {
			printf(":");
			for (a = 0; a < 128; a++)
				if (s->res[a] == s->codes[k])
					printf(" 0x%02X", a);
		}
		printf("\n");
	}

	/* An absent address read with a bare read: no known chip there. */
	for (a = opt.first; a <= opt.last; a++) {
		if (s->nack && s->res[a] == s->nack && chip_of(a) == UNKNOWN &&
		    !in_ltc_range(a)) {
			s->nack_addr = a;
			break;
		}
	}

	printf("  compared with ideas.md, section 6:\n");
	for (i = 0; i < N_EXPECTED; i++) {
		const struct expect *e = &expected[i];

		if (e->bus != s->n || e->addr < opt.first || e->addr > opt.last)
			continue;
		r = s->res[e->addr];
		if (r == 0)
			printf("    0x%02X %-44s expected, present\n", e->addr,
			       e->what);
		else if (r == NOT_SCANNED || r == SKIPPED)
			printf("    0x%02X %-44s not scanned\n", e->addr, e->what);
		else
			printf("    0x%02X %-44s %s, absent (%s)\n", e->addr,
			       e->what, e->optional ? "alternative" : "expected",
			       rstr(r, buf, sizeof(buf)));
	}
	if (s->n == 0 && opt.first <= LTC_GLOBAL && LTC_GLOBAL <= opt.last)
		printf("    0x%02X %-44s not probed (global address)\n",
		       LTC_GLOBAL, "LTC2975 global address");
	for (a = 0; a < 128; a++) {
		const struct expect *e = find_expected(a);

		if (s->res[a] != 0)
			continue;
		if (!e)
			printf("    0x%02X %-44s present, unknown\n", a, what_of(a));
		else if (e->bus != s->n)
			printf("    0x%02X %-44s present, expected on bus %u\n", a,
			       e->what, e->bus);
	}
}

/* --- identity ----------------------------------------------------------- */

static void identity(struct bus_state *s, struct ref *ref, struct ref *ltc)
{
	unsigned a;
	uint8_t b, rev, cml, mid;
	uint16_t id;
	int r, r_rev;
	char buf[32];
	const char *what, *name;

	printf("  identity:\n");
	for (a = 0; a < 128; a++) {
		if (s->res[a] != 0 || chip_of(a) == UNKNOWN)
			continue;
		what = what_of(a);
		b = s->val[a];
		switch (chip_of(a)) {
		case LTC2975:
			printf("    0x%02X %s: MFR_COMMON 0x%02X (%s)\n", a, what,
			       b, b & LTC_COMMON_NOT_BUSY ? "not busy" : "BUSY");
			if (!(b & LTC_COMMON_NOT_BUSY))
				break;
			r = i2c_read_word(s->bus, a, LTC_MFR_SPECIAL_ID, &id);
			if (r) {
				printf("    0x%02X MFR_SPECIAL_ID: %s\n", a,
				       rstr(r, buf, sizeof(buf)));
				break;
			}
			name = (id & 0xfff0) == 0x0220 ? "LTC2975" :
			       (id & 0xfff0) == 0x0310 ? "LTC2972" : "MISMATCH";
			printf("    0x%02X MFR_SPECIAL_ID 0x%04X -> %s\n", a, id, name);
			r_rev = i2c_read_byte(s->bus, a, LTC_PMBUS_REVISION, &rev);
			if (!r_rev)
				printf("    0x%02X PMBUS_REVISION 0x%02X\n", a, rev);
			else
				printf("    0x%02X PMBUS_REVISION: %s\n", a,
				       rstr(r_rev, buf, sizeof(buf)));
			r = i2c_read_byte(s->bus, a, LTC_STATUS_CML, &cml);
			if (!r)
				printf("    0x%02X STATUS_CML 0x%02X\n", a, cml);
			if (!ltc->addr && (id & 0xfff0) == 0x0220) {
				ltc->addr = a;
				ltc->chip = LTC2975;
			}
			if (!ref->addr && (id & 0xfff0) == 0x0220 && !r_rev) {
				ref->addr = a;
				ref->chip = LTC2975;
				ref->byte_cmd = LTC_PMBUS_REVISION;
				ref->word_cmd = LTC_MFR_SPECIAL_ID;
				ref->byte = rev;
				ref->word = id;
			}
			break;
		case MAX31730:
			printf("    0x%02X %s: manufacturer ID 0x%02X -> %s\n", a,
			       what, b, b == 0x4d ? "MAX31730" : "MISMATCH");
			r = i2c_read_byte(s->bus, a, MAX_REVISION, &rev);
			if (r) {
				printf("    0x%02X revision: %s\n", a,
				       rstr(r, buf, sizeof(buf)));
				break;
			}
			printf("    0x%02X revision 0x%02X\n", a, rev);
			/* Receive byte reads the register selected last. */
			r = i2c_recv_byte(s->bus, a, &b);
			if (!r)
				printf("    0x%02X receive byte after revision: 0x%02X (%s)\n",
				       a, b, b == rev ? "same, as the datasheet says" : "DIFFERS");
			else
				printf("    0x%02X receive byte: %s\n", a,
				       rstr(r, buf, sizeof(buf)));
			r = i2c_read_word(s->bus, a, MAX_MFR_ID, &id);
			if (!r)
				printf("    0x%02X word at 0x50: 0x%04X\n", a, id);
			if (!ref->addr && s->val[a] == 0x4d && !r) {
				ref->addr = a;
				ref->chip = MAX31730;
				ref->byte_cmd = MAX_MFR_ID;
				ref->word_cmd = MAX_MFR_ID;
				ref->byte = 0x4d;
				ref->word = id;
			}
			break;
		case EMC2305:
			printf("    0x%02X %s: product ID 0x%02X -> %s\n", a, what,
			       b, b == 0x34 ? "EMC2305" : "MISMATCH");
			if (!i2c_read_byte(s->bus, a, EMC_MFR_ID, &mid) &&
			    !i2c_read_byte(s->bus, a, EMC_REVISION, &rev))
				printf("    0x%02X manufacturer ID 0x%02X (%s), revision 0x%02X\n",
				       a, mid, mid == 0x5d ? "SMSC/Microchip" : "MISMATCH",
				       rev);
			break;
		case SI5351:
			printf("    0x%02X %s: no identity register; status 0x%02X: SYS_INIT %d LOL_B %d LOL_A %d LOS_CLKIN %d LOS_XTAL %d REVID %d\n",
			       a, what, b, b >> 7 & 1, b >> 6 & 1, b >> 5 & 1,
			       b >> 4 & 1, b >> 3 & 1, b & 3);
			break;
		case TPS6287:
			printf("    0x%02X %s: no identity register; VSET 0x%02X\n",
			       a, what, b);
			break;
		case SX1509B:
			printf("    0x%02X %s: no identity register; presence only\n",
			       a, what);
			break;
		default:
			printf("    0x%02X %s: no identity register; presence only\n",
			       a, what);
			break;
		}
	}
}

/* --- tests with transfers ------------------------------------------------ */

static void test_nack(struct bus_state *s)
{
	uint8_t cmd = 0x00, rx[4], byte, buf[8];
	uint16_t word;
	size_t len;
	int r[6], k, all;
	unsigned a = s->nack_addr, i;
	char str[32];

	if (!a) {
		printf("  NACK tests: no absent unknown address in the range, skipped\n");
		return;
	}
	printf("  NACK tests at 0x%02X:\n", a);

	tap_on(s->bus);
	memset(rx, SENTINEL, sizeof(rx));
	memset(buf, SENTINEL, sizeof(buf));
	byte = SENTINEL;
	word = 0xa5a5;
	len = 99;
	r[0] = i2c_xfer(s->bus, a, &cmd, 1, rx, 2);
	r[1] = i2c_xfer(s->bus, a, NULL, 0, rx + 2, 2);
	r[2] = i2c_read_byte(s->bus, a, cmd, &byte);
	r[3] = i2c_read_word(s->bus, a, cmd, &word);
	r[4] = i2c_recv_byte(s->bus, a, &byte);
	r[5] = i2c_read_block(s->bus, a, cmd, buf, sizeof(buf), &len);
	tap_off(s->bus);

	all = 1;
	for (k = 0; k < 6; k++) {
		if (r[k] >= 0)
			all = 0;
		printf("    call %d: %s\n", k, rstr(r[k], str, sizeof(str)));
	}
	check("every read function returns the NACK error", all);
	all = 1;
	for (k = 0; k < 6; k++)
		if (r[k] != s->nack)
			all = 0;
	check("... the same errno as the scan, unchanged", all);
	all = byte == SENTINEL && word == 0xa5a5 && len == 99;
	for (i = 0; i < sizeof(rx); i++)
		if (rx[i] != SENTINEL)
			all = 0;
	for (i = 0; i < sizeof(buf); i++)
		if (buf[i] != SENTINEL)
			all = 0;
	check("outputs unchanged on error (sentinel buffers)", all);

	check("tap called once per transaction", tlog.count == 6);
	all = tlog.count == 6;
	for (k = 0; all && k < 6; k++) {
		const struct tap_entry *e = &tlog.e[k];

		if (e->addr != a || e->result != r[k] || !e->rx_null)
			all = 0;
	}
	all = all && tlog.e[0].tx_len == 1 && tlog.e[0].tx[0] == cmd &&
	      tlog.e[0].rx_len == 2 && tlog.e[1].tx_len == 0 &&
	      tlog.e[1].rx_len == 2 && tlog.e[5].rx_len == 1 + sizeof(buf);
	check("tap sees address, tx, lengths, result; rx NULL", all);

	i2c_set_cutoff(s->bus, 1);
	all = 1;
	for (k = 0; k < 3; k++)
		if (i2c_recv_byte(s->bus, a, &byte) == -ESHUTDOWN)
			all = 0;
	check("cutoff 1: NACKs in a row do not trip it", all);
	i2c_set_cutoff(s->bus, opt.cutoff);

	tap_on(s->bus);
	tap_off(s->bus);
	i2c_recv_byte(s->bus, a, &byte);
	check("NULL removes the tap", tlog.count == 0);
}

struct worker {
	struct i2c *bus;
	const struct ref *ref;
	int errors, mismatches;
};

static void *worker_fn(void *arg)
{
	struct worker *w = arg;
	uint16_t word;
	uint8_t byte;
	int i, r1, r2;

	for (i = 0; i < THREAD_ROUNDS; i++) {
		if (i2c_lock(w->bus)) {
			w->errors++;
			continue;
		}
		r1 = i2c_read_word(w->bus, w->ref->addr, w->ref->word_cmd, &word);
		r2 = i2c_read_byte(w->bus, w->ref->addr, w->ref->byte_cmd, &byte);
		if (i2c_unlock(w->bus))
			w->errors++;
		if (r1 || r2)
			w->errors++;
		else if (word != w->ref->word || byte != w->ref->byte)
			w->mismatches++;
	}
	return NULL;
}

static void test_threads(struct bus_state *s, const struct ref *ref)
{
	struct worker w[THREADS];
	pthread_t t[THREADS];
	struct timespec t0, t1;
	int i, started = 0, errors = 0, mismatches = 0, paired = 1, r;
	unsigned k;
	uint8_t common;
	char str[32];

	if (ref->chip == LTC2975) {
		r = i2c_read_byte(s->bus, ref->addr, LTC_MFR_COMMON, &common);
		if (r || !(common & LTC_COMMON_NOT_BUSY)) {
			printf("  threads: skipped, LTC2975 at 0x%02X busy or unreadable (MFR_COMMON %s 0x%02X)\n",
			       ref->addr, rstr(r, str, sizeof(str)), r ? 0 : common);
			return;
		}
	}

	tap_on(s->bus);
	now(&t0);
	for (i = 0; i < THREADS; i++) {
		w[i].bus = s->bus;
		w[i].ref = ref;
		w[i].errors = w[i].mismatches = 0;
		if (pthread_create(&t[i], NULL, worker_fn, &w[i]))
			break;
		started++;
	}
	for (i = 0; i < started; i++) {
		pthread_join(t[i], NULL);
		errors += w[i].errors;
		mismatches += w[i].mismatches;
	}
	now(&t1);
	tap_off(s->bus);

	for (k = 0; k + 1 < tlog.count && k + 1 < LOG_MAX; k += 2) {
		const struct tap_entry *a = &tlog.e[k], *b = &tlog.e[k + 1];

		if (!pthread_equal(a->thread, b->thread) || a->rx_len != 2 ||
		    b->rx_len != 1)
			paired = 0;
	}
	printf("  threads: %d x %d locked pairs in %ld ms\n", started,
	       THREAD_ROUNDS, us_between(&t0, &t1) / 1000);
	check("threads: all started", started == THREADS);
	check("threads: no error", errors == 0);
	check("threads: every value read back the same", mismatches == 0);
	check("threads: tap saw every transaction",
	      tlog.count == (unsigned)(started * THREAD_ROUNDS * 2));
	check("threads: no transaction inside another's lock", paired);
}

/* STATUS_CML around one block read step. */
struct cml {
	struct bus_state *s;
	unsigned addr;
	int r;
	uint8_t before;
};

static void cml_before(struct cml *c)
{
	c->r = i2c_read_byte(c->s->bus, c->addr, LTC_STATUS_CML, &c->before);
}

/* Outcome of one step, in increasing order of weight for SUMMARY. */
#define CML_UNCHANGED 0
#define CML_INCONCLUSIVE 1
#define CML_ERROR 2
#define CML_CHANGED 3

static const char *const cml_names[] = {
	"UNCHANGED", "INCONCLUSIVE", "ERROR", "CHANGED"
};

static int cml_after(struct cml *c, const char *step)
{
	uint8_t after;
	int r = i2c_read_byte(c->s->bus, c->addr, LTC_STATUS_CML, &after);
	char str[32];

	if (c->r || r) {
		printf("    %-16s STATUS_CML not readable (%s)\n", step,
		       rstr(c->r ? c->r : r, str, sizeof(str)));
		return CML_ERROR;
	}
	if (c->before) {
		printf("    %-16s STATUS_CML 0x%02X -> 0x%02X: INCONCLUSIVE (not 0 before)\n",
		       step, c->before, after);
		return CML_INCONCLUSIVE;
	}
	printf("    %-16s STATUS_CML 0x%02X -> 0x%02X: %s\n", step, c->before,
	       after, after ? "CHANGED" : "unchanged");
	return after ? CML_CHANGED : CML_UNCHANGED;
}

static void test_block(struct bus_state *s, const struct ref *ref)
{
	uint8_t buf[255], raw[1 + 32], tx = LTC_MFR_EIN;
	size_t len, i, n;
	struct cml c;
	struct timespec t0, t1;
	int r, unchanged, over = -1, k;
	uint8_t common;
	char str[32];

	r = i2c_read_byte(s->bus, ref->addr, LTC_MFR_COMMON, &common);
	if (r || !(common & LTC_COMMON_NOT_BUSY)) {
		printf("  block read: skipped, LTC2975 at 0x%02X busy or unreadable (MFR_COMMON %s 0x%02X)\n",
		       ref->addr, rstr(r, str, sizeof(str)), r ? 0 : common);
		return;
	}

	c.s = s;
	c.addr = ref->addr;
	printf("  block read of MFR_EIN (0x%02X, %d bytes) at 0x%02X:\n",
	       LTC_MFR_EIN, LTC_MFR_EIN_LEN, ref->addr);
	cml_before(&c);
	if (!c.r && c.before)
		printf("    STATUS_CML is 0x%02X before starting: the CML results are INCONCLUSIVE\n",
		       c.before);

	r = i2c_read_block(s->bus, ref->addr, LTC_MFR_EIN, buf,
			   LTC_MFR_EIN_LEN, &len);
	cml_after(&c, "max = count");
	check("block read with max = count", r == 0 && len == LTC_MFR_EIN_LEN);

	if (!opt.block_more && !opt.long_block) {
		printf("    reads past or short of the count: not done (-o)\n");
		return;
	}
	if (!opt.block_more)
		goto long_block;

	cml_before(&c);
	r = i2c_read_block(s->bus, ref->addr, LTC_MFR_EIN, buf, 32, &len);
	k = cml_after(&c, "max 32 (more)");
	over = k > over ? k : over;
	check("block read with max > count", r == 0 && len == LTC_MFR_EIN_LEN);

	cml_before(&c);
	memset(raw, SENTINEL, sizeof(raw));
	r = i2c_xfer(s->bus, ref->addr, &tx, 1, raw, sizeof(raw));
	k = cml_after(&c, "raw 33 bytes");
	over = k > over ? k : over;
	printf("    raw read of 33 bytes: %s\n", rstr(r, str, sizeof(str)));
	if (!r) {
		n = 1 + (size_t)raw[0];
		printf("     count 0x%02X, data:", raw[0]);
		for (i = 1; i < n && i < sizeof(raw); i++)
			printf(" %02X", raw[i]);
		printf("\n     after the data:");
		for (i = n; i < sizeof(raw); i++)
			printf(" %02X", raw[i]);
		printf("\n");
	}

	cml_before(&c);
	memset(buf, SENTINEL, sizeof(buf));
	len = 99;
	r = i2c_read_block(s->bus, ref->addr, LTC_MFR_EIN, buf, 4, &len);
	cml_after(&c, "max 4 (less)");
	unchanged = len == 99;
	for (i = 0; i < sizeof(buf); i++)
		if (buf[i] != SENTINEL)
			unchanged = 0;
	check("block read with max < count gives -EMSGSIZE", r == -EMSGSIZE);
	check("... with outputs unchanged", unchanged);

long_block:
	if (opt.long_block) {
		cml_before(&c);
	now(&t0);
		r = i2c_read_block(s->bus, ref->addr, LTC_MFR_EIN, buf, 255, &len);
		now(&t1);
		k = cml_after(&c, "max 255 (-B)");
		over = k > over ? k : over;
		printf("    max 255: %s, len %u, %ld us\n",
		       rstr(r, str, sizeof(str)), r ? 0 : (unsigned)len,
		       us_between(&t0, &t1));
	}
	if (over >= 0)
		s->overread = cml_names[over];
}

static void test_ref(struct bus_state *s, const struct ref *ref)
{
	uint8_t tx, rx[2], byte;
	uint16_t word;
	int r, all, k;

	printf("  reference chip: 0x%02X (%s)\n", ref->addr,
	       ref->chip == LTC2975 ? "LTC2975" : "MAX31730");

	tap_on(s->bus);
	tx = ref->word_cmd;
	memset(rx, SENTINEL, sizeof(rx));
	r = i2c_xfer(s->bus, ref->addr, &tx, 1, rx, 2);
	tap_off(s->bus);
	check("i2c_xfer write+read gives 0", r == 0);
	check("i2c_xfer bytes match i2c_read_word (LSB first)",
	      r == 0 && (rx[0] | rx[1] << 8) == ref->word);
	check("tap sees rx and result 0 on success",
	      tlog.count == 1 && tlog.e[0].result == 0 && !tlog.e[0].rx_null &&
	      tlog.e[0].rx[0] == rx[0] && tlog.e[0].rx[1] == rx[1] &&
	      tlog.e[0].tx[0] == tx);

	all = 1;
	for (k = 0; k < 10; k++) {
		if (i2c_read_byte(s->bus, ref->addr, ref->byte_cmd, &byte) ||
		    byte != ref->byte)
			all = 0;
		if (i2c_read_word(s->bus, ref->addr, ref->word_cmd, &word) ||
		    word != ref->word)
			all = 0;
	}
	check("read_byte and read_word repeat the same value", all);

	if (i2c_lock(s->bus) == 0) {
		r = i2c_read_word(s->bus, ref->addr, ref->word_cmd, &word);
		i2c_unlock(s->bus);
		check("read_word with the bus already held",
		      r == 0 && word == ref->word);
	}

	test_threads(s, ref);
}

/* Only addresses with a safe read: a known chip, never a skipped one. */
static void timing(struct bus_state *s, const struct ref *ref)
{
	struct timespec t0, t1;
	long us, lo, hi, sum;
	unsigned k, a = 0, n = 0;
	uint8_t byte;
	int r;

	if (ref->addr) {
		a = ref->addr;
	} else {
		for (k = opt.first; k <= opt.last; k++)
			if (s->res[k] == 0 && chip_of(k) != UNKNOWN) {
				a = k;
				break;
			}
	}

	if (a) {
		lo = 1L << 30;
		hi = sum = 0;
		for (k = 0; k < opt.rounds; k++) {
			now(&t0);
			r = probe(s->bus, a, &byte);
			now(&t1);
			if (r)
				continue;
			us = us_between(&t0, &t1);
			lo = us < lo ? us : lo;
			hi = us > hi ? us : hi;
			sum += us;
			n++;
		}
		if (n)
			printf("  time of a 1-byte read at 0x%02X: min %ld, avg %ld, max %ld us (%u ok of %u)\n",
			       a, lo, sum / (long)n, hi, n, opt.rounds);
	} else {
		printf("  time of a 1-byte read: no known chip on this bus, not measured\n");
	}

	if (s->nack_addr) {
		lo = 1L << 30;
		hi = sum = 0;
		n = 0;
		for (k = 0; k < opt.rounds; k++) {
			now(&t0);
			r = i2c_recv_byte(s->bus, s->nack_addr, &byte);
			now(&t1);
			if (r != s->nack)
				continue;
			us = us_between(&t0, &t1);
			lo = us < lo ? us : lo;
			hi = us > hi ? us : hi;
			sum += us;
			n++;
		}
		if (n)
			printf("  time of a NACK at 0x%02X: min %ld, avg %ld, max %ld us (%u of %u)\n",
			       s->nack_addr, lo, sum / (long)n, hi, n, opt.rounds);
	}
}

static void test_cut(struct bus_state *s)
{
	struct timespec t0, t1;
	uint8_t byte;
	int r;
	char str[32];

	tap_on(s->bus);
	now(&t0);
	r = probe(s->bus, s->to_addr, &byte);
	now(&t1);
	tap_off(s->bus);
	check("cut bus gives -ESHUTDOWN", r == -ESHUTDOWN);
	printf("  -ESHUTDOWN took %ld us\n", us_between(&t0, &t1));
	check("tap sees the -ESHUTDOWN call",
	      tlog.count == 1 && tlog.e[0].result == -ESHUTDOWN);

	i2c_set_cutoff(s->bus, opt.cutoff);
	r = probe(s->bus, s->to_addr, &byte);
	printf("  after i2c_set_cutoff: %s\n", rstr(r, str, sizeof(str)));
	check("i2c_set_cutoff re-arms the bus", r != -ESHUTDOWN);
}

/* --- per bus ------------------------------------------------------------ */

static void summary(const struct bus_state *s, const char *state,
		    int funcs_r, unsigned long funcs, int failed)
{
	unsigned a, present = 0, unknown = 0, missing = 0, k, j;
	int printed = 0, used[16];
	size_t i;

	printf("SUMMARY bus=%u state=%s", s->n, state);
	if (funcs_r)
		printf(" funcs=none");
	else
		printf(" funcs=0x%08lX", funcs);

	printf(" nack_errno=");
	memset(used, 0, sizeof(used));
	for (j = 0; j < (unsigned)s->nc; j++) {
		int best = -1;

		for (k = 0; k < (unsigned)s->nc; k++)
			if (!used[k] && s->codes[k] != -ETIMEDOUT &&
			    s->codes[k] != -ESHUTDOWN &&
			    (best < 0 || s->counts[k] > s->counts[best]))
				best = (int)k;
		if (best < 0)
			break;
		used[best] = 1;
		printf("%s-%s(%d)", printed ? "," : "", ename(s->codes[best]),
		       -s->codes[best]);
		printed = 1;
	}
	if (!printed)
		printf("NOT_MEASURED");

	if (s->scanned) {
		for (a = 0; a < 128; a++) {
			if (s->res[a] != 0)
				continue;
			present++;
			if (!find_expected(a))
				unknown++;
		}
		for (i = 0; i < N_EXPECTED; i++) {
			const struct expect *e = &expected[i];
			int r = s->res[e->addr];

			if (e->bus == s->n && !e->optional && r < 0)
				missing++;
		}
		printf(" timeouts=%u cut=%d present=%u expected_missing=%u unknown=%u",
		       s->timeouts, s->cut, present, missing, unknown);
	} else {
		printf(" timeouts=NOT_MEASURED cut=0 present=NOT_MEASURED expected_missing=NOT_MEASURED unknown=NOT_MEASURED");
	}
	printf(" block_overread=%s failed=%d\n",
	       s->overread ? s->overread : "NOT_MEASURED", failed);
}

static struct bus_state states[BUS_MAX];
static char summaries[BUS_MAX][16];
static int sum_funcs_r[BUS_MAX], sum_failed[BUS_MAX];
static unsigned long sum_funcs[BUS_MAX];

static void run_bus(unsigned n)
{
	struct bus_state *s = &states[n];
	struct ref ref, ltc;
	struct timespec t0, t1;
	unsigned long funcs = 0;
	int r, fr, failed0 = failures;
	char str[32];
	const char *state = "ok";

	memset(s, 0, sizeof(*s));
	memset(&ref, 0, sizeof(ref));
	memset(&ltc, 0, sizeof(ltc));
	s->n = n;
	snprintf(s->path, sizeof(s->path), "/dev/i2c-%u", n);
	printf("\nBus %u: %s\n", n, s->path);

	now(&t0);
	/* Before i2c_open: this fd has no flock, so it would not conflict. */
	fr = read_funcs(s->path, &funcs);
	if (fr == -ENOENT || fr == -ENODEV || fr == -ENXIO) {
		printf("  absent (%s)\n", rstr(fr, str, sizeof(str)));
		if (opt.buses_given)
			check("bus requested with -b is present", 0);
		state = "absent";
		goto out;
	}
	if (fr)
		printf("  I2C_FUNCS: %s\n", rstr(fr, str, sizeof(str)));
	else
		print_funcs(n, funcs);

	r = i2c_open(s->path, &s->bus);
	check("open", r == 0);
	if (r) {
		printf("  open: %s%s\n", rstr(r, str, sizeof(str)),
		       r == -EACCES ? " (run it as root)" : "");
		state = "error";
		goto out;
	}
	opened++;

	test_handle(s);
	if (opt.quiet) {
		state = "quiet";
	} else {
		test_rejects(s);
		scan(s);
		if (s->cut) {
			test_cut(s);
		} else {
			if (!opt.no_chips)
				identity(s, &ref, &ltc);
			test_nack(s);
			if (ref.addr)
				test_ref(s, &ref);
			else if (!opt.no_chips)
				printf("  no LTC2975 or MAX31730 on this bus: tests with a chip skipped\n");
			/* The first LTC2975, whatever the reference chip is. */
			if (ltc.addr)
				test_block(s, &ltc);
			else if (!opt.no_chips)
				printf("  block read: no LTC2975 identified on this bus, not tested\n");
			timing(s, &ref);
		}
	}

	r = i2c_close(s->bus);
	s->bus = NULL;
	check("close", r == 0);
	now(&t1);
	printf("  bus total: %ld ms\n", us_between(&t0, &t1) / 1000);
out:
	snprintf(summaries[n], sizeof(summaries[n]), "%s", state);
	sum_funcs_r[n] = fr;
	sum_funcs[n] = funcs;
	sum_failed[n] = failures - failed0;
}

/* --- main --------------------------------------------------------------- */

static void usage(const char *argv0)
{
	printf("usage: %s [-b bus]... [-r first-last] [-c n] [-n rounds] [-q] [-i] [-l] [-o] [-B]\n"
	       "  -b bus    only this bus (0-%d); repeat for several. Default 0-3\n"
	       "  -r a-b    scan range, hex, within %02x-%02x (the default)\n"
	       "  -c n      timeouts in a row before a bus is cut. Default %d; 0 disables\n"
	       "  -n n      rounds of each timing. Default %d\n"
	       "  -q        open, I2C_FUNCS and the lock only: no transfer function\n"
	       "  -i        no identity reads and no tests with a chip\n"
	       "  -l        probe the LTC2975 range %02x-%02x with a read of MFR_COMMON (0x%02x)\n"
	       "  -o        block reads past and short of the count (may set STATUS_CML)\n"
	       "  -B        a block read with max 255, timed (may set STATUS_CML)\n",
	       argv0, BUS_MAX - 1, SCAN_FIRST, SCAN_LAST, CUTOFF_DEFAULT,
	       ROUNDS_DEFAULT, LTC_RANGE_FIRST, LTC_RANGE_LAST, LTC_MFR_COMMON);
}

static int parse(int argc, char **argv)
{
	unsigned long v, w;
	char *end;
	int c;

	opt.first = SCAN_FIRST;
	opt.last = SCAN_LAST;
	opt.cutoff = CUTOFF_DEFAULT;
	opt.rounds = ROUNDS_DEFAULT;

	while ((c = getopt(argc, argv, "b:r:c:n:qiloBh")) != -1) {
		switch (c) {
		case 'b':
			v = strtoul(optarg, &end, 10);
			if (*end || end == optarg || v >= BUS_MAX)
				return -1;
			opt.buses |= 1u << v;
			opt.buses_given = 1;
			break;
		case 'r':
			v = strtoul(optarg, &end, 16);
			if (end == optarg || *end != '-')
				return -1;
			w = strtoul(end + 1, &end, 16);
			if (*end || v > w || v < SCAN_FIRST || w > SCAN_LAST)
				return -1;
			opt.first = (unsigned)v;
			opt.last = (unsigned)w;
			break;
		case 'c':
			v = strtoul(optarg, &end, 10);
			if (*end || end == optarg || v > 1000)
				return -1;
			opt.cutoff = (unsigned)v;
			break;
		case 'n':
			v = strtoul(optarg, &end, 10);
			if (*end || end == optarg || v < 1 || v > 100000)
				return -1;
			opt.rounds = (unsigned)v;
			break;
		case 'q':
			opt.quiet = 1;
			break;
		case 'i':
			opt.no_chips = 1;
			break;
		case 'l':
			opt.ltc_range = 1;
			break;
		case 'o':
			opt.block_more = 1;
			break;
		case 'B':
			opt.long_block = 1;
			break;
		default:
			return -1;
		}
	}
	if (optind != argc)
		return -1;
	if (!opt.buses)
		opt.buses = 0xf;
	return 0;
}

int main(int argc, char **argv)
{
	unsigned n;

	/* Lines must reach the file even if the program dies halfway. */
	setvbuf(stdout, NULL, _IOLBF, 0);

	printf("i2c_check %s\n", i2c_version());
	if (parse(argc, argv)) {
		usage(argv[0]);
		printf("\nRESULT: FAIL (bad options)\n");
		return 1;
	}
	printf("options: buses");
	for (n = 0; n < BUS_MAX; n++)
		if (opt.buses & (1u << n))
			printf(" %u", n);
	printf(", range 0x%02X-0x%02X, cutoff %u, rounds %u%s%s%s%s%s\n",
	       opt.first, opt.last, opt.cutoff, opt.rounds,
	       opt.quiet ? ", -q" : "", opt.no_chips ? ", -i" : "",
	       opt.ltc_range ? ", -l" : "", opt.block_more ? ", -o" : "",
	       opt.long_block ? ", -B" : "");
	printf("built with GCC %s\n", __VERSION__);

	no_hardware();
	for (n = 0; n < BUS_MAX; n++)
		if (opt.buses & (1u << n))
			run_bus(n);

	printf("\n");
	for (n = 0; n < BUS_MAX; n++)
		if (opt.buses & (1u << n))
			summary(&states[n], summaries[n], sum_funcs_r[n],
				sum_funcs[n], sum_failed[n]);

	if (!opened) {
		printf("\nRESULT: FAIL (nothing tested)\n");
		return 1;
	}
	printf("\nRESULT: %s (%d failed)\n", failures ? "FAIL" : "PASS", failures);
	return failures ? 1 : 0;
}
