/*
 * emc2305_check - board test of the emc2305 library.
 *
 * Levels, one per run (LEEME.md, "Prueba en la placa", has the exact list
 * of what each one emits):
 * - no option: reads only, and not one read of a register that clears
 *   when read (the four status registers, 0x24 to 0x27), nor of the alert
 *   address 0x0C; the tap checks it;
 * - -s: also reads the four status registers once, with read_status, and
 *   shows what they held;
 * - -d N: also writes Fan N Setting, three times, each time with the value
 *   it already holds (write_reg, write_value, set_drive); only in direct
 *   mode (ENAG 0), without the continuous watchdog (WD_EN 0), without the
 *   direct-mode ramp (ENRC 0), and with the drive as the sweep read it.
 * -s and -d run only if the read-only part had no failure. No option
 * writes a value that differs from what the chip holds, and none changes
 * the speed of a fan or the configuration.
 *
 * After the guard aborts, the program makes no transfer but one: in -d, a
 * read of the drive, to show how it was left. The library call in progress
 * finishes, and so does the one each other thread of the thread test has
 * started.
 *
 * Every call with invalid arguments goes to an instance whose bus is not
 * an open adapter (test/test_emc2305.c): safety never depends on the code
 * under test.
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
#include <unistd.h>

#include "i2c.h"
#include "emc2305.h"

static int failures;

static void check(const char *name, int ok)
{
	printf("  %-62s %s\n", name, ok ? "ok" : "FAIL");
	if (!ok)
		failures++;
}

/* The PC tests: same table, vectors and argument checks, this compiler. */
#define EMC2305_PURE_ONLY
#include "../test/test_emc2305.c"

#define BUS_DEFAULT 1
#define ADDR_DEFAULT 0x4d
#define ARA 0x0c
#define CUTOFF 3
#define ROUNDS 100
#define LOG_MAX 4096
#define ARG_TIMEOUT_S 20
#define FANS EMC2305_FANS

#define C_CONFIG 0x20
#define C_STATUS 0x24		/* 0x24-0x27, the ones that clear */
#define C_INT_ENABLE 0x29
#define C_POLARITY 0x2a
#define C_OUTPUT 0x2b
#define C_BASEF45 0x2c
#define C_BASEF123 0x2d
#define C_LOCK 0xef
#define C_FEATURES 0xfc
#define C_PRODUCT_ID 0xfd
#define C_MFR_ID 0xfe
#define C_REVISION 0xff

/* Offsets in the block of fan n, at 0x20 + 0x10 n (REGISTROS.md 4). */
#define O_SETTING 0x0
#define O_DIVIDE 0x1
#define O_CONFIG1 0x2
#define O_CONFIG2 0x3
#define O_GAIN 0x5
#define O_SPIN 0x6
#define O_MAX_STEP 0x7
#define O_MIN_DRIVE 0x8
#define O_VALID 0x9
#define O_BAND 0xa
#define O_TARGET 0xc
#define O_READING 0xe

#define FAN_CODE(n, off) (0x20u + 0x10u * (unsigned)(n) + (off))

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
	{ ENODATA, "ENODATA" },
};

#define LEVEL_READ 0
#define LEVEL_STATUS 1
#define LEVEL_DRIVE 2

static const char *const level_names[3] = { "read_only", "status", "drive_same" };

static struct {
	unsigned bus;
	unsigned addr;
	int level;
	unsigned fan;		/* -d */
	unsigned poles;		/* -p; 0: from EDG, fan by fan */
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

static struct i2c *bus;

/* --- the program's own register map -------------------------------------- */

/*
 * REGISTROS.md section 4, typed here and not taken from the library: each
 * value with its size, the order of its bytes on the bus, and the four
 * registers that clear when read.
 */
static const struct {
	uint8_t code, size, clears;
} map_common[] = {
	{ C_CONFIG, 1, 0 }, { 0x24, 1, 1 }, { 0x25, 1, 1 }, { 0x26, 1, 1 },
	{ 0x27, 1, 1 }, { C_INT_ENABLE, 1, 0 }, { C_POLARITY, 1, 0 },
	{ C_OUTPUT, 1, 0 }, { C_BASEF45, 1, 0 }, { C_BASEF123, 1, 0 },
	{ C_LOCK, 1, 0 }, { C_FEATURES, 1, 0 }, { C_PRODUCT_ID, 1, 0 },
	{ C_MFR_ID, 1, 0 }, { C_REVISION, 1, 0 },
};

static const struct {
	uint8_t off, size;
} map_fan[] = {
	{ O_SETTING, 1 }, { O_DIVIDE, 1 }, { O_CONFIG1, 1 }, { O_CONFIG2, 1 },
	{ O_GAIN, 1 }, { O_SPIN, 1 }, { O_MAX_STEP, 1 }, { O_MIN_DRIVE, 1 },
	{ O_VALID, 1 }, { O_BAND, 2 }, { O_TARGET, 2 }, { O_READING, 2 },
};

/* The size of the value at code, 0 if none starts there; *clears too. */
static unsigned map_size(unsigned code, int *clears)
{
	unsigned i;

	*clears = 0;
	for (i = 0; i < sizeof(map_common) / sizeof(map_common[0]); i++)
		if (map_common[i].code == code) {
			*clears = map_common[i].clears;
			return map_common[i].size;
		}
	if (code < 0x30 || code > 0x7f)
		return 0;
	for (i = 0; i < sizeof(map_fan) / sizeof(map_fan[0]); i++)
		if (map_fan[i].off == (code & 0x0fu))
			return map_fan[i].size;
	return 0;
}

/* A 13-bit value from its two bus bytes: the reading high byte first. */
static uint32_t own_raw(unsigned code, const uint8_t *b, size_t n)
{
	if (n == 1)
		return b[0];
	if ((code & 0x0fu) == O_READING)
		return (uint32_t)b[0] << 8 | b[1];
	return (uint32_t)b[1] << 8 | b[0];
}

/*
 * Equation 4-2 (p16), computed here; high byte 0xFF (counts 8160-8191) is
 * 0 RPM, in a reading and in a target (header); -1 for a count of 0.
 */
static double own_rpm(uint32_t raw, unsigned config1, unsigned poles)
{
	unsigned count = raw >> 3, m = 1u << (config1 >> 5 & 3u);
	unsigned edges = 3u + 2u * (config1 >> 3 & 3u);

	if (raw >> 8 == 0xff)
		return 0.0;
	if (count == 0)
		return -1.0;
	return (double)(edges - 1u) * (double)m * 1966080.0 /
	       ((double)poles * (double)count);
}

/* --- tap ----------------------------------------------------------------- */

struct tap_entry {
	pthread_t thread;
	unsigned addr;
	size_t tx_len, rx_len;
	uint8_t tx[4], rx[4];
	int rx_null;
	int result;
};

/* Written by the tap, which runs with the bus held: no lock of its own. */
static struct {
	int recording;
	unsigned count;
	struct tap_entry e[LOG_MAX];
} tlog;

/*
 * The guard: what the step running now may emit, checked by the tap on
 * every transaction, whatever the library under test does. Reads only of
 * a value of the program's map, with one register byte and exactly its
 * size, never of 0x24-0x27; in the -s step, also one 4-byte read from
 * 0x24, once; writes only in the -d step, to Fan N Setting with the value
 * read. Anything else, or anything to another address, aborts the run.
 */
#define G_READ 0	/* reads that change nothing */
#define G_STATUS 1	/* also the 4 status registers, once */
#define G_SAME 2	/* also guard.code written with exactly guard.val */

static struct {
	int mode;
	unsigned addr;
	unsigned code;
	uint8_t val;
	unsigned status_reads;
	unsigned writes;	/* every write transaction seen */
} guard;

static volatile sig_atomic_t aborted;
static char abort_why[160];

static const char *guard_fault(unsigned addr, const uint8_t *tx,
			       size_t tx_len, size_t rx_len)
{
	unsigned size;
	int clears;

	if (addr != guard.addr)
		return "transaction to another address";
	if (!rx_len) {
		if (guard.mode == G_SAME && tx_len == 2 && tx[0] == guard.code &&
		    tx[1] == guard.val)
			return NULL;
		return "write not allowed in this step";
	}
	if (tx_len != 1)
		return "read without exactly one register byte";
	if (guard.mode == G_STATUS && tx[0] == C_STATUS && rx_len == 4)
		return guard.status_reads++ == 0 ? NULL :
		       "read of the registers that clear, a second time";
	size = map_size(tx[0], &clears);
	if (!size)
		return "read of an address outside the map";
	if (rx_len != size)
		return "read of another size than the register's";
	if (clears)
		return "read of a register that clears when read";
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
	for (k = 0; k < tx_len && k < 4 && len > 0 &&
	     (size_t)len < sizeof(abort_why) - 4; k++)
		len += snprintf(abort_why + len, sizeof(abort_why) - (size_t)len,
				" %02X", tx[k]);
	if (len > 0 && (size_t)len < sizeof(abort_why) - 16)
		snprintf(abort_why + len, sizeof(abort_why) - (size_t)len,
			 ", rx %u", (unsigned)rx_len);
	aborted = 1;
}

static void guard_set(int mode)
{
	i2c_lock(bus);
	guard.mode = mode;
	i2c_unlock(bus);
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
		memset(e->rx, 0, sizeof(e->rx));
		if (tx)
			memcpy(e->tx, tx, tx_len < sizeof(e->tx) ? tx_len :
			       sizeof(e->tx));
		if (rx)
			memcpy(e->rx, rx, rx_len < sizeof(e->rx) ? rx_len :
			       sizeof(e->rx));
		e->rx_null = rx == NULL;
		e->result = result;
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

	for (i = 0; i < tap_n(); i++) {
		const struct tap_entry *e = &tlog.e[i];

		printf("%s0x%02X tx", indent, e->addr);
		for (k = 0; k < e->tx_len && k < sizeof(e->tx); k++)
			printf(" %02X", e->tx[k]);
		printf(", rx %u:", (unsigned)e->rx_len);
		for (k = 0; !e->rx_null && k < e->rx_len && k < sizeof(e->rx); k++)
			printf(" %02X", e->rx[k]);
		printf(", %s\n", rstr(e->result, s, sizeof(s)));
	}
}

static int is_write(const struct tap_entry *e)
{
	return e->rx_len == 0;
}

/* e is a successful read of n bytes from register code, at addr. */
static int read_ok(const struct tap_entry *e, unsigned addr, unsigned code,
		   size_t n)
{
	return e->addr == addr && e->result == 0 && e->tx_len == 1 &&
	       e->tx[0] == code && e->rx_len == n && !e->rx_null;
}

/* e writes exactly code and one byte. */
static int write_ok(const struct tap_entry *e, unsigned addr, unsigned code,
		    unsigned val)
{
	return e->addr == addr && e->result == 0 && e->rx_len == 0 &&
	       e->tx_len == 2 && e->tx[0] == code && e->tx[1] == val;
}

/* --- the chip ------------------------------------------------------------ */

static struct {
	struct emc2305 dev;
	const char *state;
	int init_r;
	uint8_t init_mfr, init_product;
	unsigned init_reads, init_writes, read_only_writes;
	int have[0x100];
	uint32_t val[0x100];
	int rpm_ok[FANS + 1], target_ok[FANS + 1], drive_ok[FANS + 1];
	float rpm[FANS + 1], target[FANS + 1], drive[FANS + 1];
	unsigned poles[FANS + 1];
	const char *status, *write;
	struct emc2305_status st;
	int drive_read, drive_after_r;
	uint32_t drive_before, drive_after;
	int failed;
} chip;

static const struct emc2305_reg *creg(const char *name)
{
	return emc2305_reg_find(&chip.dev, name);
}

static int init_chip(void)
{
	char s[32];
	unsigned i, w = 0;
	int order;

	printf("  emc2305_init, with the tap\n");
	memset(&chip.dev, 0, sizeof(chip.dev));
	tap_on();
	chip.init_r = emc2305_init(&chip.dev, bus, opt.addr);
	tap_off();
	for (i = 0; i < tap_n(); i++) {
		const struct tap_entry *e = &tlog.e[i];

		if (is_write(e))
			w++;
		printf("    %s 0x%02X, %u bytes, %s\n",
		       is_write(e) ? "WRITE" : "read", e->tx[0],
		       (unsigned)(is_write(e) ? e->tx_len : e->rx_len),
		       rstr(e->result, s, sizeof(s)));
	}
	chip.init_writes = w;
	chip.init_reads = tap_n() - w;
	printf("    init gives %s\n", rstr(chip.init_r, s, sizeof(s)));
	check("init: no write on the bus", w == 0 && tlog.count <= LOG_MAX);
	/* Two reads unless the first one fails or is not 0x5D. */
	order = tap_n() >= 1 && tlog.e[0].tx_len == 1 &&
		tlog.e[0].tx[0] == C_MFR_ID && tlog.e[0].rx_len == 1;
	if (tap_n() >= 1 && read_ok(&tlog.e[0], opt.addr, C_MFR_ID, 1))
		chip.init_mfr = tlog.e[0].rx[0];
	if (chip.init_r == 0 || (tap_n() == 2 && chip.init_r == -ENODEV))
		order = order && tap_n() == 2 &&
			read_ok(&tlog.e[0], opt.addr, C_MFR_ID, 1) &&
			tlog.e[1].tx_len == 1 && tlog.e[1].tx[0] == C_PRODUCT_ID &&
			tlog.e[1].rx_len == 1;
	else
		order = order && tap_n() == 1;
	if (tap_n() == 2 && read_ok(&tlog.e[1], opt.addr, C_PRODUCT_ID, 1))
		chip.init_product = tlog.e[1].rx[0];
	check(tap_n() == 2 ?
	      "init: reads 0xFE and then 0xFD, one byte each, nothing else" :
	      "init: one read of 0xFE, one byte, nothing else", order);
	if (aborted)
		return 0;

	if (chip.init_r == -EREMOTEIO || chip.init_r == -EIO ||
	    chip.init_r == -ENXIO) {
		chip.state = "absent";
		return 0;
	}
	if (chip.init_r == -ENODEV) {
		chip.state = "not_emc2305";
		printf("    Manufacturer ID is not 0x5D, or Product ID is not 0x34; raw frames:\n");
		tap_dump("      ");
		return 0;
	}
	if (chip.init_r) {
		chip.state = "error";
		tap_dump("      ");
		return 0;
	}
	printf("    Manufacturer ID 0x%02X, Product ID 0x%02X\n", chip.init_mfr,
	       chip.init_product);
	check("init fills the instance (address, bus)",
	      chip.dev.addr == opt.addr && chip.dev.bus == bus);
	return 1;
}

static void print_fans(unsigned v)
{
	unsigned f;
	int any = 0;

	for (f = 1; f <= FANS; f++)
		if (v >> (f - 1) & 1u) {
			printf(" fan%u", f);
			any = 1;
		}
	if (!any)
		printf(" none");
	if (v & ~0x1fu)
		printf(" (other bits 0x%02X)", v & ~0x1fu);
}

/*
 * Every register of the library's table that the program's map says does
 * not clear: one read each, checked in the tap as one transfer of its
 * exact size, and the value as assembled here from the bus bytes; the
 * ones without LIVE twice.
 */
static void sweep(void)
{
	const struct emc2305_reg *r;
	uint32_t a, b;
	unsigned size;
	int i, n, ra, rb, clears, ok = 1, frames = 1, stable = 1, known = 1,
		read = 0;
	char s[32];

	n = emc2305_reg_count(&chip.dev);
	for (i = 0; i < n && !aborted; i++) {
		r = emc2305_reg_at(&chip.dev, i);
		size = map_size(r->code, &clears);
		if (!size || size != r->size) {
			printf("    %s 0x%02X: not in the program's map, not read\n",
			       r->name, r->code);
			known = 0;
			continue;
		}
		if (clears)
			continue;
		read++;
		a = b = 0;
		tap_on();
		ra = emc2305_read_reg(&chip.dev, r, 0, &a);
		tap_off();
		if (aborted)
			break;
		if (!(tap_n() == 1 && read_ok(&tlog.e[0], opt.addr, r->code, size) &&
		      (ra || own_raw(r->code, tlog.e[0].rx, size) == a)) &&
		    !(ra && tap_n() == 1)) {
			printf("    %s: frames:\n", r->name);
			tap_dump("      ");
			frames = 0;
		}
		printf("    %-30s 0x%02X: ", r->name, r->code);
		if (ra) {
			printf("%s\n", rstr(ra, s, sizeof(s)));
			ok = 0;
			continue;
		}
		printf(r->size == 1 ? "0x%02X\n" : "0x%04X (count %u)\n",
		       (unsigned)a, (unsigned)(a >> 3));
		chip.have[r->code] = 1;
		chip.val[r->code] = a;
		if (!(r->flags & EMC2305_REG_LIVE)) {
			rb = emc2305_read_reg(&chip.dev, r, 0, &b);
			if (aborted)
				break;
			if (rb || a != b) {
				printf("      second read: %s 0x%04X\n",
				       rstr(rb, s, sizeof(s)), (unsigned)b);
				stable = 0;
			}
		}
	}
	if (aborted)
		return;
	printf("    %d registers read; Fan Status, Fan Stall, Fan Spin and Drive Fail Status NOT read\n",
	       read);
	check("every descriptor is in the program's map with its size", known);
	check("register layer: every register without a read effect, no error",
	      ok && read == 71);
	check("... each one transfer of its size; bytes in the bus order", frames);
	check("... what does not change by itself reads the same twice", stable);
}

/* Product Features: ADR[2:0] is the address ADDR_SEL decoded (p48). */
static void features(void)
{
	static const unsigned adr_addr[6] = { 0x2e, 0x2f, 0x2c, 0x2d, 0x4c, 0x4d };
	unsigned v, adr;

	if (!chip.have[C_FEATURES])
		return;
	v = chip.val[C_FEATURES];
	adr = v >> 3 & 7u;
	printf("    Product Features 0x%02X: ADR %u (address 0x%02X), FSP %u\n", v,
	       adr, adr < 6 ? adr_addr[adr] : 0u, v & 7u);
	check("Product Features: ADR is the address of the chip",
	      adr < 6 && adr_addr[adr] == opt.addr);
}

/*
 * The frames of a read_value or functional read of a tachometer value, from
 * entry 0: a byte read of Configuration 1 of the fan, then a 2-byte read of
 * the value, same thread. *cfg and *raw are what they carried.
 */
static int tach_frames(unsigned fan, unsigned off, unsigned *cfg,
		       uint32_t *raw)
{
	if (tap_n() != 2 ||
	    !read_ok(&tlog.e[0], opt.addr, FAN_CODE(fan, O_CONFIG1), 1) ||
	    !read_ok(&tlog.e[1], opt.addr, FAN_CODE(fan, off), 2) ||
	    !pthread_equal(tlog.e[0].thread, tlog.e[1].thread))
		return 0;
	*cfg = tlog.e[0].rx[0];
	*raw = own_raw(FAN_CODE(fan, off), tlog.e[1].rx, 2);
	return 1;
}

/*
 * read_value of every register with a physical format, checked in the tap
 * against a conversion done here: drive code * 100 / 255, a tachometer
 * value with equation 4-3.
 */
static void values(void)
{
	const struct emc2305_reg *r;
	unsigned cfg = 0;
	uint32_t raw = 0;
	float f, want = 0.0f;
	int i, n, k, rv, ok = 1, frames = 1;
	char s[32];

	n = emc2305_reg_count(&chip.dev);
	for (i = 0; i < n && !aborted; i++) {
		r = emc2305_reg_at(&chip.dev, i);
		if ((r->flags & EMC2305_REG_FMT_MASK) == EMC2305_REG_FMT_RAW)
			continue;
		tap_on();
		rv = emc2305_read_value(&chip.dev, r, 0, &f);
		tap_off();
		if (aborted)
			break;
		if (r->flags & EMC2305_REG_CONTEXT) {
			k = tach_frames((r->code >> 4) - 2u, r->code & 0x0fu, &cfg,
					&raw);
			if (k && raw >> 8 == 0xff)
				want = 0.0f;
			else if (k && raw >> 3)
				want = (float)eq43(raw >> 3, 1u << (cfg >> 5 & 3u));
		} else {
			k = tap_n() == 1 && read_ok(&tlog.e[0], opt.addr, r->code, 1);
			if (k)
				want = (float)tlog.e[0].rx[0] * 100.0f / 255.0f;
		}
		printf("    %-30s %s", r->name, rstr(rv, s, sizeof(s)));
		if (!rv)
			printf(", %.4f %s", (double)f, r->unit);
		printf("\n");
		if (rv) {
			tap_dump("      ");
			ok = 0;
			continue;
		}
		if (!k || f != want) {
			tap_dump("      ");
			frames = 0;
		}
	}
	if (aborted)
		return;
	check("read_value of every register with a format, no error", ok);
	check("... the frames expected, and the value as converted here", frames);
}

/* The poles for fan: -p, or the ones EDG is set for (table 4-7). */
static unsigned poles_of(unsigned fan)
{
	if (opt.poles)
		return opt.poles;
	return (3u + 2u * (chip.val[FAN_CODE(fan, O_CONFIG1)] >> 3 & 3u) - 1u) / 2u;
}

/* Each fan: get_drive, read_rpm and get_target_rpm, frames and values. */
static void fans(void)
{
	unsigned fan, cfg = 0, p;
	uint32_t raw = 0;
	float f;
	double want;
	int r, k;
	char s[32], name[96];

	printf("  each fan: get_drive, read_rpm, get_target_rpm\n");
	for (fan = 1; fan <= FANS && !aborted; fan++) {
		p = chip.poles[fan] = poles_of(fan);

		tap_on();
		r = emc2305_get_drive(&chip.dev, fan, &f);
		tap_off();
		if (aborted)
			return;
		k = tap_n() == 1 &&
		    read_ok(&tlog.e[0], opt.addr, FAN_CODE(fan, O_SETTING), 1);
		printf("    fan %u: drive %s", fan, rstr(r, s, sizeof(s)));
		if (!r && k)
			printf(", 0x%02X = %.4f %%", tlog.e[0].rx[0], (double)f);
		printf("\n");
		snprintf(name, sizeof(name),
			 "fan %u: get_drive, one byte read of 0x%02X, code * 100 / 255",
			 fan, FAN_CODE(fan, O_SETTING));
		check(name, r == 0 && k &&
		      f == (float)tlog.e[0].rx[0] * 100.0f / 255.0f);
		if (!r) {
			chip.drive_ok[fan] = 1;
			chip.drive[fan] = f;
		}

		tap_on();
		r = emc2305_read_rpm(&chip.dev, fan, p, &f);
		tap_off();
		if (aborted)
			return;
		k = tach_frames(fan, O_READING, &cfg, &raw);
		want = k ? own_rpm(raw, cfg, p) : -2.0;
		printf("    fan %u: read_rpm (%u poles) %s", fan, p,
		       rstr(r, s, sizeof(s)));
		if (!r)
			printf(", %.1f RPM", (double)f);
		if (k)
			printf(" (reading 0x%04X, count %u, m %u, %u edges)",
			       (unsigned)raw, (unsigned)(raw >> 3),
			       1u << (cfg >> 5 & 3u), 3u + 2u * (cfg >> 3 & 3u));
		if (k && raw >> 8 == 0xff)
			printf(" (high byte 0xFF: no speed)");
		printf("\n");
		snprintf(name, sizeof(name),
			 "fan %u: read_rpm, Configuration 1 and reading in one hold", fan);
		check(name, r == 0 && k && f == (float)want);
		if (!r) {
			chip.rpm_ok[fan] = 1;
			chip.rpm[fan] = f;
		}

		tap_on();
		r = emc2305_get_target_rpm(&chip.dev, fan, p, &f);
		tap_off();
		if (aborted)
			return;
		k = tach_frames(fan, O_TARGET, &cfg, &raw);
		/* A target with high byte 0xFF is off (header, D9). */
		want = k ? own_rpm(raw, cfg, p) : -2.0;
		printf("    fan %u: get_target_rpm %s", fan, rstr(r, s, sizeof(s)));
		if (!r)
			printf(", %.1f RPM%s", (double)f,
			       k && raw >> 8 == 0xff ? " (high byte 0xFF: off)" : "");
		printf("\n");
		snprintf(name, sizeof(name),
			 "fan %u: get_target_rpm, Configuration 1 and target in one hold",
			 fan);
		check(name, r == 0 && k && f == (float)want);
		if (!r) {
			chip.target_ok[fan] = 1;
			chip.target[fan] = f;
		}
	}
}

struct worker {
	pthread_t th;
	unsigned fan;
	unsigned errors;
};

static void *worker_fn(void *arg)
{
	struct worker *wk = arg;
	unsigned k;
	float f;

	for (k = 0; k < ROUNDS && !aborted; k++)
		if (emc2305_read_rpm(&chip.dev, wk->fan, chip.poles[wk->fan], &f))
			wk->errors++;
	return NULL;
}

/* One thread per fan, the same instance, each reading its fan. */
static void threads(void)
{
	struct worker wk[FANS];
	sigset_t all, old;
	unsigned i, j, errors = 0, pairs = 0, bad = 0, switches = 0;
	int started = 0;

	printf("  %u threads on the same instance, one fan each, %u read_rpm each\n",
	       FANS, ROUNDS);
	sigfillset(&all);
	pthread_sigmask(SIG_BLOCK, &all, &old);
	tap_on();
	for (i = 0; i < FANS; i++) {
		memset(&wk[i], 0, sizeof(wk[i]));
		wk[i].fan = i + 1;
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
	/* Pairs: Configuration 1, then the reading of the same fan, same thread. */
	for (i = 0; i + 1 < tap_n(); i += 2) {
		const struct tap_entry *a = &tlog.e[i], *b = &tlog.e[i + 1];
		unsigned fan = 0;

		if (i > 0 && !pthread_equal(a->thread, tlog.e[i - 1].thread))
			switches++;
		for (j = 0; j < (unsigned)started; j++)
			if (pthread_equal(a->thread, wk[j].th))
				fan = wk[j].fan;
		pairs++;
		if (!fan || !pthread_equal(a->thread, b->thread) ||
		    !read_ok(a, opt.addr, FAN_CODE(fan, O_CONFIG1), 1) ||
		    !read_ok(b, opt.addr, FAN_CODE(fan, O_READING), 2))
			bad++;
	}
	printf("    %d threads started, %u pairs in the log, %u thread switches\n",
	       started, pairs, switches);
	check("threads: all started", started == FANS);
	check("threads: no error", errors == 0);
	check("threads: tap saw every transaction",
	      tlog.count == (unsigned)started * ROUNDS * 2);
	check("threads: each reading right after its Configuration 1, own fan",
	      bad == 0 && pairs == (unsigned)started * ROUNDS);
}

static void read_only_part(void)
{
	unsigned w0 = guard.writes;

	printf("  every register that does not clear when read (register layer)\n");
	sweep();
	if (!aborted)
		features();
	if (!aborted) {
		printf("  read_value\n");
		values();
	}
	if (!aborted)
		fans();
	if (!aborted)
		threads();
	chip.read_only_writes = guard.writes - w0;
	if (aborted)
		return;
	printf("    %u writes in the read-only part\n", chip.read_only_writes);
	check("read-only part: no write, no read that clears (guard)",
	      chip.read_only_writes == 0);
}

/* --- level 2: the status registers --------------------------------------- */

static void status_part(void)
{
	const struct tap_entry *e;
	int r, ok;
	char s[32];

	printf("  status registers (-s): read_status, once\n");
	chip.status = "error";
	guard_set(G_STATUS);
	tap_on();
	r = emc2305_read_status(&chip.dev, &chip.st);
	tap_off();
	guard_set(G_READ);
	if (aborted) {
		chip.status = "aborted";
		return;
	}
	e = &tlog.e[0];
	ok = tap_n() == 1 && read_ok(e, opt.addr, C_STATUS, 4);
	tap_dump("      ");
	printf("    read_status: %s", rstr(r, s, sizeof(s)));
	if (!r) {
		printf(", watchdog %u\n    stall:", chip.st.watchdog);
		print_fans(chip.st.stall);
		printf("\n    spin-up failed:");
		print_fans(chip.st.spin_up);
		printf("\n    drive fail:");
		print_fans(chip.st.drive_fail);
	}
	printf("\n");
	check("read_status: one 4-byte read from 0x24, nothing else",
	      r == 0 && ok);
	check("read_status: the fields are the bits that were read",
	      r == 0 && ok && chip.st.watchdog == (e->rx[0] >> 7 & 1u) &&
	      chip.st.stall == (e->rx[1] & 0x1fu) &&
	      chip.st.spin_up == (e->rx[2] & 0x1fu) &&
	      chip.st.drive_fail == (e->rx[3] & 0x1fu));
	if (!r && ok) {
		chip.val[C_STATUS] = e->rx[0];
		chip.have[C_STATUS] = 1;
		chip.status = "tested";
	}
}

/* --- level 3: one drive written with its own value ----------------------- */

/* After an abort in -d: the one transfer left, to show how the drive is. */
static void drive_after_abort(const struct emc2305_reg *set)
{
	char s[32];

	chip.drive_after_r = emc2305_read_reg(&chip.dev, set, 0,
					      &chip.drive_after);
	printf("    after the abort: Fan %u Setting was 0x%02X, reads %s 0x%02X\n",
	       opt.fan, (unsigned)chip.drive_before,
	       rstr(chip.drive_after_r, s, sizeof(s)),
	       (unsigned)chip.drive_after);
	chip.write = "aborted";
}

static void drive_part(void)
{
	char sname[32], cname[32], s[32];
	const struct emc2305_reg *set, *cfg;
	unsigned code = FAN_CODE(opt.fan, O_SETTING);
	unsigned c2 = FAN_CODE(opt.fan, O_CONFIG2);
	uint32_t raw = 0, c1 = 0, back;
	int r, rc, rb, ok, done = 0;

	snprintf(sname, sizeof(sname), "FAN_%u_SETTING", opt.fan);
	snprintf(cname, sizeof(cname), "FAN_%u_CONFIGURATION_1", opt.fan);
	set = creg(sname);
	cfg = creg(cname);
	printf("  %s (-d %u): written three times with the value it holds\n",
	       sname, opt.fan);
	chip.write = "error";
	rc = emc2305_read_reg(&chip.dev, cfg, 0, &c1);
	/* The value to write comes from the bus bytes, not from the library. */
	tap_on();
	r = emc2305_read_reg(&chip.dev, set, 0, &raw);
	tap_off();
	if (aborted)
		return;
	ok = tap_n() == 1 && read_ok(&tlog.e[0], opt.addr, code, 1);
	printf("    Configuration 1: %s 0x%02X (%s)\n", rstr(rc, s, sizeof(s)),
	       (unsigned)c1, c1 & 0x80u ? "speed algorithm ON" : "direct mode");
	printf("    drive: %s 0x%02X on the bus, 0x%02X in the sweep\n",
	       rstr(r, s, sizeof(s)), ok ? tlog.e[0].rx[0] : 0u,
	       (unsigned)chip.val[code]);
	check("Configuration 1 and the drive read before writing it",
	      rc == 0 && r == 0 && ok && raw == tlog.e[0].rx[0]);
	if (rc || r || !ok || raw != tlog.e[0].rx[0])
		return;
	raw = tlog.e[0].rx[0];
	chip.drive_read = 1;
	chip.drive_before = chip.drive_after = raw;
	chip.drive_after_r = 0;
	if (c1 & 0x80u) {
		printf("    the speed algorithm is on (ENAG = 1): the chip ignores the drive, NOT written\n");
		chip.write = "skipped_fsc";
		return;
	}
	/*
	 * A watchdog that expired leaves every fan at full drive until the
	 * drive is written: rewriting it could take the fans out of that.
	 */
	if (!chip.have[C_CONFIG] || chip.val[C_CONFIG] & 0x20u) {
		printf("    WD_EN = 1 (continuous watchdog): NOT written\n");
		chip.write = "skipped_watchdog";
		return;
	}
	/* A ramp steps every 100 ms to 1.6 s: a rewrite would stop it there. */
	if (!chip.have[c2] || chip.val[c2] & 0x40u) {
		printf("    ENRC = 1 (ramp in direct mode): NOT written\n");
		chip.write = "skipped_ramp";
		return;
	}
	if (!chip.have[code] || chip.val[code] != raw) {
		printf("    the drive changed since the sweep: NOT written\n");
		chip.write = "skipped_moving";
		return;
	}
	i2c_lock(bus);
	guard.code = code;
	guard.val = (uint8_t)raw;
	guard.mode = G_SAME;
	i2c_unlock(bus);

	tap_on();
	r = emc2305_write_reg(&chip.dev, set, 0, raw);
	tap_off();
	tap_dump("      ");
	if (aborted) {
		drive_after_abort(set);
		return;
	}
	ok = tap_n() == 1 && write_ok(&tlog.e[0], opt.addr, code, raw);
	rb = emc2305_read_reg(&chip.dev, set, 0, &back);
	check("write_reg: one write of the register and the code, nothing else",
	      r == 0 && ok);
	check("... reads back the same", rb == 0 && back == raw);
	done += r == 0 && ok && rb == 0 && back == raw;

	tap_on();
	r = emc2305_write_value(&chip.dev, set, 0, (float)raw * 100.0f / 255.0f);
	tap_off();
	tap_dump("      ");
	if (aborted) {
		drive_after_abort(set);
		return;
	}
	ok = tap_n() == 1 && write_ok(&tlog.e[0], opt.addr, code, raw);
	rb = emc2305_read_reg(&chip.dev, set, 0, &back);
	printf("    write_value %.4f %%: %s\n", (double)((float)raw * 100.0f / 255.0f),
	       rstr(r, s, sizeof(s)));
	check("write_value: one write, the same code", r == 0 && ok);
	check("... reads back the same", rb == 0 && back == raw);
	done += r == 0 && ok && rb == 0 && back == raw;

	tap_on();
	r = emc2305_set_drive(&chip.dev, opt.fan, (float)raw * 100.0f / 255.0f);
	tap_off();
	tap_dump("      ");
	if (aborted) {
		drive_after_abort(set);
		return;
	}
	ok = tap_n() == 1 && write_ok(&tlog.e[0], opt.addr, code, raw);
	rb = emc2305_read_reg(&chip.dev, set, 0, &back);
	printf("    set_drive %.4f %%: %s\n", (double)((float)raw * 100.0f / 255.0f),
	       rstr(r, s, sizeof(s)));
	check("set_drive: one write, the same code", r == 0 && ok);
	check("... reads back the same", rb == 0 && back == raw);
	done += r == 0 && ok && rb == 0 && back == raw;
	chip.drive_after_r = rb;
	chip.drive_after = back;
	guard_set(G_READ);
	chip.write = done == 3 ? "tested" : "error";
}

/* --- run ----------------------------------------------------------------- */

static void run_chip(void)
{
	int f0 = failures;

	printf("\nChip at 0x%02X\n", opt.addr);
	chip.state = "error";
	chip.status = chip.write = "skipped";
	i2c_lock(bus);
	guard.addr = opt.addr;
	guard.mode = G_READ;
	i2c_unlock(bus);
	if (!init_chip())
		goto out;
	chip.state = "ok";
	read_only_part();
	/* What has an effect runs only after a clean read-only part. */
	if (opt.level != LEVEL_READ && !aborted && failures) {
		printf("\n  the read-only part failed: %s NOT run\n",
		       opt.level == LEVEL_STATUS ? "-s" : "-d");
		chip.status = opt.level == LEVEL_STATUS ? "not_run" : chip.status;
		chip.write = opt.level == LEVEL_DRIVE ? "not_run" : chip.write;
	} else if (!aborted && opt.level == LEVEL_STATUS) {
		status_part();
	} else if (!aborted && opt.level == LEVEL_DRIVE) {
		drive_part();
	}
out:
	if (aborted)
		chip.state = "aborted";
	chip.failed = failures - f0;
}

static void print_reg(const char *key, unsigned code, int width)
{
	if (chip.have[code])
		printf(width == 1 ? " %s=0x%02X" : " %s=0x%04X", key,
		       (unsigned)chip.val[code]);
	else
		printf(" %s=NOT_READ", key);
}

static void print_rpm(const char *key, int ok, float v)
{
	if (ok)
		printf(" %s=%.1f", key, (double)v);
	else
		printf(" %s=NOT_READ", key);
}

static void summary(void)
{
	unsigned fan, c, v;
	char s[32];

	printf("SUMMARY addr=0x%02X state=%s", opt.addr, chip.state);
	if (chip.init_r)
		printf(" errno=%s", sstr(chip.init_r, s, sizeof(s)));
	if (chip.init_reads >= 1)
		printf(" manufacturer_id=0x%02X", chip.init_mfr);
	if (chip.init_reads >= 2)
		printf(" product_id=0x%02X", chip.init_product);
	print_reg("revision", C_REVISION, 1);
	printf(" init_reads=%u init_writes=%u", chip.init_reads, chip.init_writes);
	if (!strcmp(chip.state, "ok") || !strcmp(chip.state, "aborted"))
		printf(" read_only_writes=%u", chip.read_only_writes);
	printf(" level=%s status=%s write=%s failed=%d\n", level_names[opt.level],
	       chip.status, chip.write, chip.failed);
	if (!chip.dev.magic)
		return;

	printf("SUMMARY config");
	print_reg("configuration", C_CONFIG, 1);
	if (chip.have[C_CONFIG]) {
		v = chip.val[C_CONFIG];
		printf(" mask=%u dis_to=%u wd_en=%u dreck=%u useck=%u", v >> 7 & 1u,
		       v >> 6 & 1u, v >> 5 & 1u, v >> 1 & 1u, v & 1u);
	}
	print_reg("interrupt_enable", C_INT_ENABLE, 1);
	print_reg("polarity", C_POLARITY, 1);
	print_reg("output", C_OUTPUT, 1);
	print_reg("basef45", C_BASEF45, 1);
	print_reg("basef123", C_BASEF123, 1);
	print_reg("software_lock", C_LOCK, 1);
	print_reg("product_features", C_FEATURES, 1);
	if (chip.have[C_FEATURES])
		printf(" adr=%u fsp=%u", chip.val[C_FEATURES] >> 3 & 7u,
		       chip.val[C_FEATURES] & 7u);
	printf("\n");

	for (fan = 1; fan <= FANS; fan++) {
		c = FAN_CODE(fan, O_CONFIG1);
		printf("SUMMARY fan%u", fan);
		print_reg("setting", FAN_CODE(fan, O_SETTING), 1);
		if (chip.drive_ok[fan])
			printf(" drive=%.4f", (double)chip.drive[fan]);
		print_reg("config1", c, 1);
		if (chip.have[c])
			printf(" mode=%s range_m=%u edges=%u",
			       chip.val[c] & 0x80u ? "fsc" : "direct",
			       1u << (chip.val[c] >> 5 & 3u),
			       3u + 2u * (chip.val[c] >> 3 & 3u));
		printf(" poles=%u poles_from=%s", chip.poles[fan],
		       opt.poles ? "option" : "edges");
		print_reg("reading", FAN_CODE(fan, O_READING), 2);
		print_rpm("rpm", chip.rpm_ok[fan], chip.rpm[fan]);
		print_reg("target", FAN_CODE(fan, O_TARGET), 2);
		print_rpm("target_rpm", chip.target_ok[fan], chip.target[fan]);
		print_reg("valid_tach", FAN_CODE(fan, O_VALID), 1);
		print_reg("config2", FAN_CODE(fan, O_CONFIG2), 1);
		print_reg("gain", FAN_CODE(fan, O_GAIN), 1);
		print_reg("spin_up", FAN_CODE(fan, O_SPIN), 1);
		print_reg("max_step", FAN_CODE(fan, O_MAX_STEP), 1);
		print_reg("min_drive", FAN_CODE(fan, O_MIN_DRIVE), 1);
		print_reg("divide", FAN_CODE(fan, O_DIVIDE), 1);
		print_reg("drive_fail_band", FAN_CODE(fan, O_BAND), 2);
		printf("\n");
	}

	if (!strcmp(chip.status, "tested"))
		printf("SUMMARY status fan_status=0x%02X watchdog=%u stall=0x%02X spin_up=0x%02X drive_fail=0x%02X\n",
		       (unsigned)chip.val[C_STATUS], chip.st.watchdog, chip.st.stall,
		       chip.st.spin_up, chip.st.drive_fail);
	if (chip.drive_read) {
		printf("SUMMARY write fan=%u register=0x%02X before=0x%02X", opt.fan,
		       FAN_CODE(opt.fan, O_SETTING), (unsigned)chip.drive_before);
		if (chip.drive_after_r)
			printf(" after=%s\n", sstr(chip.drive_after_r, s, sizeof(s)));
		else
			printf(" after=0x%02X\n", (unsigned)chip.drive_after);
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
	printf("usage: %s [-b bus] [-a addr] [-p poles] [-s | -d fan]\n"
	       "  -b bus    /dev/i2c-<bus>. Default %u\n"
	       "  -a addr   chip address, hex. Default %x\n"
	       "  -p poles  poles of the fans, 1 to 4, for read_rpm and\n"
	       "            get_target_rpm. Default: what EDG of each fan says\n"
	       "  (none)    reads only, and no read of a register that clears\n"
	       "  -s        also READS, once, the four status registers, which\n"
	       "            clear when read\n"
	       "  -d fan    also WRITES Fan <fan> Setting (1 to 5) with the value\n"
	       "            it already holds, three times; only with ENAG, WD_EN\n"
	       "            and ENRC at 0 and the drive as the sweep read it\n",
	       argv0, BUS_DEFAULT, ADDR_DEFAULT);
}

static int parse(int argc, char **argv)
{
	unsigned long v;
	char *end;
	int c, levels = 0, addrs = 0;

	opt.bus = BUS_DEFAULT;
	opt.addr = ADDR_DEFAULT;
	while ((c = getopt(argc, argv, "b:a:p:sd:h")) != -1) {
		switch (c) {
		case 'b':
			v = strtoul(optarg, &end, 10);
			if (*end || end == optarg || v > 99)
				return -1;
			opt.bus = (unsigned)v;
			break;
		case 'a':
			v = strtoul(optarg, &end, 16);
			if (*end || end == optarg || v < 0x08 || v > 0x77 ||
			    v == ARA || addrs++)
				return -1;
			opt.addr = (unsigned)v;
			break;
		case 'p':
			v = strtoul(optarg, &end, 10);
			if (*end || end == optarg || v < 1 || v > 4)
				return -1;
			opt.poles = (unsigned)v;
			break;
		case 's':
			opt.level = LEVEL_STATUS;
			levels++;
			break;
		case 'd':
			v = strtoul(optarg, &end, 10);
			if (*end || end == optarg || v < 1 || v > FANS)
				return -1;
			opt.fan = (unsigned)v;
			opt.level = LEVEL_DRIVE;
			levels++;
			break;
		default:
			return -1;
		}
	}
	return optind != argc || levels > 1 ? -1 : 0;
}

/* Descriptor 0 on /dev/null: see test/test_emc2305.c. */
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
	printf("emc2305_check %s (i2c %s)\n", emc2305_version(), i2c_version());
	if (parse(argc, argv)) {
		usage(argv[0]);
		printf("\nRESULT: FAIL (bad options)\n");
		return 1;
	}
	printf("options: bus %u, address 0x%02X, poles %s, level %s (%s)\n",
	       opt.bus, opt.addr, opt.poles ? (opt.poles == 1 ? "1" :
	       opt.poles == 2 ? "2" : opt.poles == 3 ? "3" : "4") : "from EDG",
	       level_names[opt.level],
	       opt.level == LEVEL_READ ? "no writes, no read that clears" :
	       opt.level == LEVEL_STATUS ? "READS the status registers, once" :
	       "WRITES one fan's drive with its own value");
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

	snprintf(path, sizeof(path), "/dev/i2c-%u", opt.bus);
	printf("\nBus %s\n", path);
	r = i2c_open(path, &bus);
	if (r) {
		printf("  i2c_open: %s%s\n", rstr(r, s, sizeof(s)),
		       r == -EACCES ? " (run it as root)" : "");
		printf("SUMMARY bus=%u open=%s chips_tested=0\n", opt.bus,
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
	printf("SUMMARY bus=%u open=ok chips_tested=%d\n", opt.bus, tested);

	if (aborted) {
		printf("\nABORTED: %s\n", abort_why);
		printf("\nRESULT: FAIL (aborted: unexpected transaction; nothing more was done, %d failed)\n",
		       failures);
		return 1;
	}
	if (!tested) {
		printf("\nRESULT: FAIL (nothing tested: no EMC2305 at 0x%02X, %d failed)\n",
		       opt.addr, failures);
		return 1;
	}
	printf("\nRESULT: %s (%d failed, level %s)\n", failures ? "FAIL" : "PASS",
	       failures, level_names[opt.level]);
	return failures ? 1 : 0;
}
