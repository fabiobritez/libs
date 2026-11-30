/*
 * ad5710r_check - board test of the ad5710r library.
 *
 * The node is always given (-n): the program does not guess where the chip
 * is. -a gives the device address (pins A1:A0, 0 by default). Levels, one
 * per run (LEEME.md, "Prueba en la placa", has the exact list of what each
 * one emits):
 * - read_only (no level option): the PC tests, the node's settings, then
 *   only read frames: init, every readable register twice, the functional
 *   layer's get_ and read_ functions against a second decoder of this
 *   program, threads, and one injected spi error;
 * - scratch (-s): the same, and then SCRATCH_PAD (0x0A), the only register
 *   the datasheet calls free of side effects (p45), written with two
 *   patterns and its own value back, read after each write.
 * No option writes any other register: no output, range, reference,
 * monitor or reset is touched.
 *
 * The guard: this program defines ioctl() itself, because a frame must be
 * stopped before it goes out and the tap of spi only sees it afterwards.
 * Every ioctl of the program and of the libraries linked into it comes here
 * before the kernel; one of spidev's (type 'k') goes on only if it reads a
 * setting of the node, or if it is one transfer of 8-bit words that the
 * step running now allows, by this program's own list of registers. A read
 * frame of a documented readable register is allowed in every step with a
 * node; a write frame only in -s, only to SCRATCH_PAD, only with the values
 * that step announced. Anything else is refused before it reaches the node,
 * and the whole run stops. Other ioctls go on unchanged.
 *
 * The tap of spi records the same frames from inside the library: the run
 * checks that both saw the same thing.
 *
 * After each transfer the guard releases the handle once and takes it
 * again, with a short pause: if the library holds the handle around its
 * sequence, the recursive mutex stays held; if not, other threads get in
 * between, and the thread test sees it.
 *
 * Every call with invalid arguments goes to an instance whose bus is not
 * an open node (test/test_ad5710r.c), and while those run the guard
 * refuses every spidev ioctl: safety never depends on the code under test.
 *
 * Exit status 0 if every check passed, 1 otherwise. Lines ending in "ok" or
 * "FAIL" are checks; the rest is a report. SUMMARY lines have a fixed
 * format for grep.
 */
#define _GNU_SOURCE	/* syscall() */

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <linux/types.h>
#include <linux/spi/spidev.h>

#include "spi.h"
#include "ad5710r.h"

/* The toolchain's kernel headers are from Linux 3.1; 4.1 has these. */
#ifndef SPI_IOC_RD_MODE32
#define SPI_IOC_RD_MODE32 _IOR(SPI_IOC_MAGIC, 5, __u32)
#endif

static int failures;

static void check(const char *name, int ok)
{
	printf("  %-62s %s\n", name, ok ? "ok" : "FAIL");
	if (!ok)
		failures++;
}

/* The PC tests: table, frames, conversions and argument checks. */
#define AD5710R_PURE_ONLY
#include "../test/test_ad5710r.c"

#define LOG_MAX 2048
#define ARG_TIMEOUT_S 20
#define THREADS 3
#define ROUNDS 20
#define YIELD_NS 50000L
#define READ_HZ_MAX 25000000u	/* SCLK for reads, p8 */

static const struct {
	int code;
	const char *name;
} errno_names[] = {
	{ EIO, "EIO" }, { ENOENT, "ENOENT" }, { EACCES, "EACCES" },
	{ EBUSY, "EBUSY" }, { ENOTTY, "ENOTTY" }, { EINVAL, "EINVAL" },
	{ EPERM, "EPERM" }, { EBADMSG, "EBADMSG" }, { EMSGSIZE, "EMSGSIZE" },
	{ ETIMEDOUT, "ETIMEDOUT" }, { EINTR, "EINTR" }, { ENODEV, "ENODEV" },
	{ ENXIO, "ENXIO" }, { EISDIR, "EISDIR" }, { EAGAIN, "EAGAIN" },
	{ ERANGE, "ERANGE" },
};

#define LEVEL_READ_ONLY 0
#define LEVEL_SCRATCH 1

static const char *const level_names[2] = { "read_only", "scratch" };

static struct {
	const char *node;
	unsigned address;
	int level;
	int have_vref;
	float vref;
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

/* "-EIO(5)": the SUMMARY form, without spaces. */
static const char *sstr(int r, char *buf, size_t size)
{
	if (r >= 0)
		snprintf(buf, size, "%d", r);
	else
		snprintf(buf, size, "-%s(%d)", ename(r), -r);
	return buf;
}

static volatile sig_atomic_t stop;
static struct spi *bus;

/* --- this program's own register list ------------------------------------ */

/*
 * Typed from REGISTROS.md section 3, independently of src/: the readable
 * registers of one byte, and the first address of the registers of two.
 */
static const unsigned own_one[] = {
	0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x0a, 0x0b, 0x0c, 0x0d,
	0x0e, 0x0f, 0x10, 0x11, 0x20, 0x21, 0x2a, 0x3c, 0x92, 0x93, 0xc2,
	0xd0, 0xd1, 0xe4, 0xe8, 0xff,
};

static const unsigned own_two[] = {
	0xd2, 0xd4, 0xd6, 0xd8, 0xda, 0xdc, 0xde, 0xe0, 0xe2, 0xe6,
	0xea, 0xec, 0xee, 0xf0, 0xf2, 0xf4, 0xf6, 0xf8,
};

#define N_ONE (sizeof(own_one) / sizeof(own_one[0]))
#define N_TWO (sizeof(own_two) / sizeof(own_two[0]))

static int is_one(unsigned a)
{
	size_t i;

	for (i = 0; i < N_ONE; i++)
		if (own_one[i] == a)
			return 1;
	return 0;
}

#define SCRATCH 0x0au

/* --- the guard: ioctl() ------------------------------------------------- */

#define G_PURE 0	/* PC tests: no spidev ioctl at all */
#define G_NONE 1	/* settings may be read; no frame */
#define G_READ 2	/* read frames of readable registers */
#define G_SCRATCH 3	/* and writes of SCRATCH_PAD with listed values */

#define INJ_NONE 0
#define INJ_EIO 1	/* frame after inj_skip more: not sent, EIO */

struct frame {
	pthread_t thread;
	size_t len;
	uint8_t tx[4];
	uint8_t rx[4];
	int rx_wanted;
	int sent;		/* reached the kernel */
	int injected;
	int result;		/* 0 or -errno */
};

/*
 * Written by the guard and by the tap. Frames go through the one handle,
 * whose mutex spi holds around each transfer: they are serialized without
 * a lock here.
 */
static struct {
	int recording;
	unsigned count;
	struct frame e[LOG_MAX];
} tlog;

static struct {
	unsigned count;
	size_t len[LOG_MAX];
	uint8_t tx[LOG_MAX][4];
	int result[LOG_MAX];
	int has_rx[LOG_MAX];
	uint8_t rx[LOG_MAX][4];
	unsigned total;
} taplog;

static struct {
	int mode;
	int inject;
	unsigned inj_skip;
	unsigned values[3];
	size_t n_values;
	unsigned sent, refused, injected, writes, messages;
	/* The frame just before: a read of INTERFACE_CONFIG_A, its answer. */
	int cfg_last;
	unsigned cfg_value;
	pthread_t cfg_thread;
} guard;

static volatile sig_atomic_t aborted;
static char abort_why[160];

static void guard_abort(const char *why)
{
	if (!aborted)
		snprintf(abort_why, sizeof(abort_why), "%s", why);
	aborted = 1;
	stop = 1;
}

/*
 * This program's own check of a read of INTERFACE_CONFIG_A (table 18, p42):
 * reserved b6 and b[3:1] at 0, SDO_ENABLE at 1.
 */
static int own_config_ok(unsigned a)
{
	return (a & 0x40u) == 0 && (a & 0x0eu) == 0 && (a & 0x10u) != 0;
}

/*
 * A read of a register of two bytes only right after a sound read of
 * INTERFACE_CONFIG_A from the same thread, and only at the address that
 * order asks for: code + 1 descending, code ascending (p32-p34).
 */
static int two_allowed(unsigned a, pthread_t self)
{
	size_t i;
	unsigned asc;

	if (!guard.cfg_last || !pthread_equal(guard.cfg_thread, self) ||
	    !own_config_ok(guard.cfg_value))
		return 0;
	asc = guard.cfg_value >> 5 & 1u;
	for (i = 0; i < N_TWO; i++)
		if (a == (asc ? own_two[i] : own_two[i] + 1))
			return 1;
	return 0;
}

static int frame_allowed(const uint8_t *tx, size_t len, pthread_t self)
{
	unsigned rd = 0x80u | opt.address << 4, wr = opt.address << 4;
	size_t i;

	if (guard.mode != G_READ && guard.mode != G_SCRATCH)
		return 0;
	if (tx[0] == rd) {
		for (i = 2; i < len; i++)
			if (tx[i] != 0x00)
				return 0;
		return len == 3 ? is_one(tx[1]) : two_allowed(tx[1], self);
	}
	if (guard.mode != G_SCRATCH || tx[0] != wr || len != 3 ||
	    tx[1] != SCRATCH)
		return 0;
	for (i = 0; i < guard.n_values; i++)
		if (tx[2] == guard.values[i])
			return 1;
	return 0;
}

static long real_ioctl(int fd, unsigned long req, void *arg)
{
	return syscall(SYS_ioctl, fd, req, arg);
}

static int message(int fd, unsigned long req, struct spi_ioc_transfer *t)
{
	struct frame f;
	char why[160];
	long r = 0;

	memset(&f, 0, sizeof(f));
	f.thread = pthread_self();
	guard.messages++;
	if (aborted) {
		guard.refused++;
		errno = EPERM;
		return -1;
	}
	if ((t->len != 3 && t->len != 4) || t->bits_per_word != 8 ||
	    !t->tx_buf || t->cs_change || t->delay_usecs || t->speed_hz) {
		snprintf(why, sizeof(why),
			 "transfer not allowed: len %u, bits %u, cs_change %u, speed %u",
			 (unsigned)t->len, (unsigned)t->bits_per_word,
			 (unsigned)t->cs_change, (unsigned)t->speed_hz);
		guard_abort(why);
		guard.refused++;
		errno = EPERM;
		return -1;
	}
	f.len = t->len;
	memcpy(f.tx, (const void *)(uintptr_t)t->tx_buf, f.len);
	f.rx_wanted = t->rx_buf != 0;
	if (!frame_allowed(f.tx, f.len, f.thread)) {
		snprintf(why, sizeof(why),
			 "frame not allowed in this step: tx %02X %02X %02X%s",
			 f.tx[0], f.tx[1], f.tx[2], f.len == 4 ? " .." : "");
		guard_abort(why);
		guard.refused++;
		errno = EPERM;
		return -1;
	}

	if (guard.inject == INJ_EIO && guard.inj_skip-- == 0) {
		guard.inject = INJ_NONE;
		f.injected = 1;
		f.result = -EIO;
		guard.injected++;
	} else {
		struct timespec pause = { 0, YIELD_NS };

		r = real_ioctl(fd, req, t);
		f.result = r < 0 ? -errno : 0;
		f.sent = 1;
		guard.sent++;
		if (!(f.tx[0] & 0x80))
			guard.writes++;
		/* spi holds the handle here; see the top of this file. */
		spi_unlock(bus);
		nanosleep(&pause, NULL);
		spi_lock(bus);
		if (r >= 0 && f.rx_wanted)
			memcpy(f.rx, (const void *)(uintptr_t)t->rx_buf, f.len);
	}
	guard.cfg_last = f.sent && !f.result && f.rx_wanted && f.len == 3 &&
			 f.tx[1] == 0x00;
	guard.cfg_value = f.rx[2];
	guard.cfg_thread = f.thread;
	if (tlog.recording) {
		if (tlog.count < LOG_MAX)
			tlog.e[tlog.count] = f;
		tlog.count++;
	}
	if (f.result) {
		errno = -f.result;
		return -1;
	}
	return (int)r;
}

/*
 * Replaces the C library's ioctl for this program and the libraries
 * linked into it (spi). The spidev requests are checked; the rest goes on.
 * It relies on spi reaching the kernel through ioctl(): if spi ever used
 * another way, the guard would be left out, and it would show, because
 * the frame log of this program would stay empty.
 */
int ioctl(int fd, unsigned long req, ...)
{
	va_list ap;
	void *arg;
	char why[96];

	va_start(ap, req);
	arg = va_arg(ap, void *);
	va_end(ap);

	if (_IOC_TYPE(req) != SPI_IOC_MAGIC)
		return (int)real_ioctl(fd, req, arg);
	if (guard.mode != G_PURE && _IOC_DIR(req) == _IOC_READ)
		return (int)real_ioctl(fd, req, arg);
	if (guard.mode != G_PURE && req == SPI_IOC_MESSAGE(1))
		return message(fd, req, arg);
	snprintf(why, sizeof(why), "spidev ioctl not allowed in this step: 0x%08lX",
		 req);
	guard_abort(why);
	guard.refused++;
	errno = EPERM;
	return -1;
}

/* The tap of spi: called with the handle held, after each transfer. */
static void tap(void *ctx, unsigned bits, const void *tx, const void *rx,
		size_t words, int result)
{
	(void)ctx;
	taplog.total++;
	if (!tlog.recording)
		return;
	if (taplog.count < LOG_MAX) {
		size_t n = bits == 8 && words <= 4 ? words : 0;

		taplog.len[taplog.count] = bits == 8 ? words : 0;
		memset(taplog.tx[taplog.count], 0, 4);
		if (tx && n)
			memcpy(taplog.tx[taplog.count], tx, n);
		taplog.result[taplog.count] = result;
		taplog.has_rx[taplog.count] = rx && n;
		memset(taplog.rx[taplog.count], 0, 4);
		if (rx && n)
			memcpy(taplog.rx[taplog.count], rx, n);
	}
	taplog.count++;
}

/*
 * The tap saw exactly the frames of the guard's log, in the same order:
 * what went out, the result and what came back.
 */
static int tap_agrees(void)
{
	unsigned i;

	if (taplog.count != tlog.count)
		return 0;
	for (i = 0; i < tlog.count && i < LOG_MAX; i++) {
		const struct frame *e = &tlog.e[i];
		int rx = e->sent && !e->result && e->rx_wanted;

		if (taplog.len[i] != e->len ||
		    memcmp(taplog.tx[i], e->tx, e->len) != 0 ||
		    taplog.result[i] != e->result || taplog.has_rx[i] != rx ||
		    (rx && memcmp(taplog.rx[i], e->rx, e->len) != 0))
			return 0;
	}
	return 1;
}

static void guard_set(int mode)
{
	spi_lock(bus);
	guard.mode = mode;
	spi_unlock(bus);
}

static void inject(int what, unsigned skip)
{
	spi_lock(bus);
	guard.inject = what;
	guard.inj_skip = skip;
	spi_unlock(bus);
}

static void log_on(void)
{
	spi_lock(bus);
	tlog.count = 0;
	taplog.count = 0;
	tlog.recording = 1;
	spi_unlock(bus);
}

static void log_off(void)
{
	spi_lock(bus);
	tlog.recording = 0;
	spi_unlock(bus);
}

static unsigned log_n(void)
{
	return tlog.count < LOG_MAX ? tlog.count : LOG_MAX;
}

static void log_dump(const char *indent)
{
	unsigned i;
	size_t k;
	char s[32];

	for (i = 0; i < log_n(); i++) {
		const struct frame *e = &tlog.e[i];

		printf("%stx", indent);
		for (k = 0; k < e->len; k++)
			printf(" %02X", e->tx[k]);
		if (!e->sent)
			printf(", NOT SENT");
		else if (e->rx_wanted) {
			printf(", rx");
			for (k = 0; k < e->len; k++)
				printf(" %02X", e->rx[k]);
		}
		if (e->injected)
			printf(" [fault injected]");
		printf(", %s\n", rstr(e->result, s, sizeof(s)));
	}
}

/* --- second decoder ------------------------------------------------------ */

/* Entry i is a sent read frame of one byte of register reg, from thread th. */
static int is_read1(unsigned i, unsigned reg)
{
	const struct frame *e = &tlog.e[i];

	return i < log_n() && e->sent && !e->result && e->len == 3 &&
	       e->tx[0] == (0x80u | opt.address << 4) && e->tx[1] == reg &&
	       e->rx_wanted;
}

/*
 * Entries i, i + 1: the read of INTERFACE_CONFIG_A, then the read of the
 * register of two bytes at code in the order that byte gives (p32-p34),
 * both from one thread. Gives the value in *v.
 */
static int is_read2(unsigned i, unsigned code, unsigned *v)
{
	const struct frame *c = &tlog.e[i], *e = &tlog.e[i + 1];
	unsigned asc;

	if (!is_read1(i, 0x00) || i + 1 >= log_n() || !e->sent || e->result ||
	    e->len != 4 || e->tx[0] != (0x80u | opt.address << 4) ||
	    !e->rx_wanted || !pthread_equal(c->thread, e->thread))
		return 0;
	if (!own_config_ok(c->rx[2]))
		return 0;
	asc = c->rx[2] >> 5 & 1u;
	if (e->tx[1] != (asc ? code : code + 1))
		return 0;
	*v = asc ? (unsigned)e->rx[3] << 8 | e->rx[2] :
		   (unsigned)e->rx[2] << 8 | e->rx[3];
	return 1;
}

static const char *mode_name(unsigned field)
{
	return field == 0 ? "on" : "off";
}

/* The name of SEL, from table 10 typed here. */
static void sel_name(unsigned sel, char *buf, size_t size)
{
	static const char *const kind[3] = { "voltage", "current", "pvdd" };

	if (sel == 0)
		snprintf(buf, size, "off");
	else if (sel <= 24)
		snprintf(buf, size, "%s_ch%u", kind[(sel - 1) % 3], (sel - 1) / 3);
	else if (sel == 25)
		snprintf(buf, size, "temperature");
	else if (sel == 26)
		snprintf(buf, size, "agnd");
	else
		snprintf(buf, size, "other_%u", sel);
}

/* --- the node ------------------------------------------------------------ */

struct cfg {
	int err;
	__u32 mode;
	__u8 lsb;
	__u8 bits;
	__u32 speed;
};

static struct cfg cfg;

/* What the kernel holds for the node, on a descriptor of our own. */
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
	if (ioctl(fd, SPI_IOC_RD_MODE32, &c->mode) < 0) {
		if (ioctl(fd, SPI_IOC_RD_MODE, &mode8) < 0) {
			c->err = -errno;
			goto out;
		}
		c->mode = mode8;
	}
	if (ioctl(fd, SPI_IOC_RD_LSB_FIRST, &c->lsb) < 0 ||
	    ioctl(fd, SPI_IOC_RD_BITS_PER_WORD, &c->bits) < 0 ||
	    ioctl(fd, SPI_IOC_RD_MAX_SPEED_HZ, &c->speed) < 0)
		c->err = -errno;
out:
	close(fd);
}

/*
 * Mode flags of spidev.h: CS_HIGH 0x04, LSB_FIRST 0x08, 3WIRE 0x10, LOOP
 * 0x20, NO_CS 0x40. The chip needs mode 0, MSB first, chip select active
 * low and driven, SDI and SDO apart (REGISTROS.md 2): none of them.
 */
#define MODE_OTHER 0x7cu

static int cfg_fits(const struct cfg *c)
{
	return !c->err && (c->mode & 3u) == 0 && !(c->mode & MODE_OTHER) &&
	       !c->lsb;
}

static void node_part(void)
{
	char s[32];

	printf("  settings of the node, read from the kernel\n");
	read_cfg(opt.node, &cfg);
	if (cfg.err) {
		printf("    %s\n", rstr(cfg.err, s, sizeof(s)));
		check("settings of the node read", 0);
		return;
	}
	printf("    SPI mode %u (CPOL %u, CPHA %u), mode flags 0x%02X\n",
	       (unsigned)(cfg.mode & 3u), (unsigned)(cfg.mode >> 1 & 1u),
	       (unsigned)(cfg.mode & 1u), (unsigned)cfg.mode);
	printf("    bit order: %s first\n", cfg.lsb ? "LSB" : "MSB");
	printf("    other flags:%s%s%s%s%s\n", cfg.mode & 0x04 ? " CS_HIGH" : "",
	       cfg.mode & 0x10 ? " 3WIRE" : "", cfg.mode & 0x20 ? " LOOP" : "",
	       cfg.mode & 0x40 ? " NO_CS" : "",
	       cfg.mode & MODE_OTHER & ~0x08u ? "" : " none");
	printf("    bits per word of the node: %u (each frame asks for 8)\n",
	       (unsigned)cfg.bits);
	printf("    max speed: %lu Hz\n", (unsigned long)cfg.speed);
	check("settings of the node read", 1);
	if (!cfg_fits(&cfg))
		printf("    note: the chip needs mode 0, MSB first, no CS_HIGH, 3WIRE, LOOP or NO_CS: no frame is sent here\n");
	if (cfg.speed > READ_HZ_MAX)
		printf("    note: reads are specified up to 25 MHz (p8); this program does not change the speed\n");
}

/* --- init ---------------------------------------------------------------- */

static struct ad5710r dev;
static int init_r = 1;
static unsigned init_frames, init_writes;
static int init_tap;
/* Identity bytes as seen on the bus: CHIP_TYPE ... VENDOR_H. */
static int id_seen;
static unsigned id[6];

static void init_part(void)
{
	static const unsigned want[6] = { 0x03, 0x04, 0x05, 0x06, 0x0c, 0x0d };
	unsigned i;
	char s[32];
	int frames_ok = 1;

	printf("  ad5710r_init_address(%u), with the guard and the tap\n",
	       opt.address);
	memset(&dev, 0, sizeof(dev));
	guard_set(G_READ);
	log_on();
	init_r = ad5710r_init_address(&dev, bus, opt.address);
	log_off();
	log_dump("    ");
	init_frames = tlog.count;
	for (i = 0; i < log_n(); i++)
		if (!(tlog.e[i].tx[0] & 0x80))
			init_writes++;
	init_tap = tap_agrees();
	if (log_n() != 6)
		frames_ok = 0;
	for (i = 0; frames_ok && i < 6; i++)
		if (!is_read1(i, want[i]))
			frames_ok = 0;
	if (frames_ok) {
		id_seen = 1;
		for (i = 0; i < 6; i++)
			id[i] = tlog.e[i].rx[2];
	}
	printf("    init gives %s\n", rstr(init_r, s, sizeof(s)));
	if (id_seen)
		printf("    identity on the bus: CHIP_TYPE 0x%02X, PRODUCT_ID 0x%02X%02X, CHIP_GRADE 0x%02X, VENDOR 0x%02X%02X\n",
		       id[0], id[2], id[1], id[3], id[5], id[4]);
	check("init: no write on the bus", init_writes == 0 && !aborted);
	check("init: six reads of one byte, 0x03-0x06, 0x0C, 0x0D", frames_ok);
	check("init: the tap saw the same frames", init_tap);
	if (init_r == -ENODEV) {
		check("init: an AD5710R at this address", 0);
		return;
	}
	check("init: 0", init_r == 0);
	if (init_r || !id_seen)
		return;
	/* Second decoder: what the datasheet gives (REGISTROS.md 1). */
	check("... identity is the datasheet's (vendor 0x0456, type 8, product 8)",
	      (id[0] & 0x0f) == 0x08 && id[1] == 0x08 && id[2] == 0x00 &&
	      id[4] == 0x56 && id[5] == 0x04);
	check("... grade and revision kept as read",
	      dev.grade == id[3] >> 4 && dev.revision == (id[3] & 0x0fu) &&
	      dev.address == opt.address && dev.bus == bus);
}

/* --- dump: every readable register, twice --------------------------------- */

#define N_REG_MAX 64

static struct {
	int done;
	int n;
	const struct ad5710r_reg *reg[N_REG_MAX];
	int r[2][N_REG_MAX];
	uint32_t raw[2][N_REG_MAX];
	unsigned errors, frame_bad, value_bad, unstable, readable;
	int tap_ok;
} dump;

/* The value of a register from the first pass; 0 if not read (see dhas). */
static unsigned dval(unsigned code)
{
	int i;

	for (i = 0; i < dump.n; i++)
		if (dump.reg[i]->code == code && !dump.r[0][i])
			return (unsigned)dump.raw[0][i];
	return 0;
}

/* The first pass read the register. */
static int dhas(unsigned code)
{
	int i;

	for (i = 0; i < dump.n; i++)
		if (dump.reg[i]->code == code)
			return dump.done && !dump.r[0][i];
	return 0;
}

/* " key=0x.." from the first pass, or " key=NOT_READ". */
static void pv(const char *key, unsigned code, int digits)
{
	if (dhas(code))
		printf(" %s=0x%0*X", key, digits, dval(code));
	else
		printf(" %s=NOT_READ", key);
}

/* " key=a" if the register was read and bit is set, b if clear. */
static void pb(const char *key, unsigned code, unsigned bit, const char *a,
	       const char *b)
{
	if (dhas(code))
		printf(" %s=%s", key, dval(code) & bit ? a : b);
	else
		printf(" %s=NOT_READ", key);
}

static void dump_part(void)
{
	const struct ad5710r_reg *r;
	unsigned v = 0;
	char s[32];
	int n, i, p, tap_ok = 1;

	n = ad5710r_reg_count(&dev);
	printf("  read_reg of every readable register, two passes\n");
	for (i = 0; i < n && dump.n < N_REG_MAX; i++) {
		r = ad5710r_reg_at(&dev, i);
		if (r && (r->flags & AD5710R_REG_R))
			dump.reg[dump.n++] = r;
	}
	dump.readable = (unsigned)dump.n;
	for (p = 0; p < 2 && !stop; p++)
		for (i = 0; i < dump.n && !stop; i++) {
			r = dump.reg[i];
			dump.raw[p][i] = 0xdeadbeefu;
			log_on();
			dump.r[p][i] = ad5710r_read_reg(&dev, r, 0, &dump.raw[p][i]);
			log_off();
			if (!tap_agrees())
				tap_ok = 0;
			if (dump.r[p][i]) {
				dump.errors++;
				printf("    %s: %s\n", r->name,
				       rstr(dump.r[p][i], s, sizeof(s)));
				log_dump("      ");
				continue;
			}
			/* Frames as the datasheet asks, value as they carry it. */
			if (r->size == 1) {
				if (log_n() != 1 || !is_read1(0, r->code)) {
					dump.frame_bad++;
					log_dump("      bad frames: ");
					continue;
				}
				v = tlog.e[0].rx[2];
			} else if (log_n() != 2 || !is_read2(0, r->code, &v)) {
				dump.frame_bad++;
				log_dump("      bad frames: ");
				continue;
			}
			if (v != dump.raw[p][i]) {
				dump.value_bad++;
				printf("    %s: read_reg 0x%X, the frames carry 0x%X\n",
				       r->name, (unsigned)dump.raw[p][i], v);
			}
		}
	dump.tap_ok = tap_ok;
	dump.done = 1;
	for (i = 0; i < dump.n; i++) {
		r = dump.reg[i];
		printf("    0x%02X %-24s %s", r->code, r->name,
		       dump.r[0][i] ? "NOT_READ" : "");
		if (!dump.r[0][i])
			printf(r->size == 2 ? "0x%04X" : "0x%02X",
			       (unsigned)dump.raw[0][i]);
		if (!dump.r[0][i] && !dump.r[1][i] &&
		    dump.raw[0][i] != dump.raw[1][i]) {
			printf(" then 0x%X%s", (unsigned)dump.raw[1][i],
			       r->flags & AD5710R_REG_LIVE ? " (changes by itself)" : "");
			if (!(r->flags & AD5710R_REG_LIVE))
				dump.unstable++;
		}
		printf("\n");
	}
	printf("    %d registers read, twice\n", dump.n);
	check("register layer: every readable register, no error",
	      dump.n == 45 && dump.errors == 0 && !stop);
	check("... one frame per byte register, config and value per word",
	      dump.frame_bad == 0);
	check("... read_reg gives what the frames carry (second decoder)",
	      dump.value_bad == 0);
	check("... what does not change by itself reads the same twice",
	      dump.unstable == 0);
	check("... the tap saw the same frames", dump.tap_ok);
}

/* --- functional layer against the second decoder ------------------------- */

static struct {
	int done;
	unsigned bad, errors;
	unsigned type[8], enabled[8], dac[8], input[8];
	unsigned range, reference, source, channel;
	struct ad5710r_status st;
} fn;

static void fn_result(const char *what, int r, int ok)
{
	char s[32];

	if (r) {
		fn.errors++;
		printf("    %s: %s\n", what, rstr(r, s, sizeof(s)));
		log_dump("      ");
	} else if (!ok) {
		fn.bad++;
		printf("    %s: differs from the second decoder\n", what);
		log_dump("      ");
	}
}

static void functions_part(void)
{
	unsigned ch, u = 0, u2 = 0, v = 0, b, field;
	float f = 0.0f;
	double want;
	char name[48];
	int r, ok;

	printf("  the functional layer, each call against its own frames\n");
	for (ch = 0; ch < AD5710R_CHANNELS && !stop; ch++) {
		snprintf(name, sizeof(name), "get_output_type(%u)", ch);
		log_on();
		r = ad5710r_get_output_type(&dev, ch, &u);
		log_off();
		ok = log_n() == 1 && is_read1(0, 0xff);
		b = ok ? tlog.e[0].rx[2] : 0;
		ok = ok && u == (b >> ch & 1u ? AD5710R_VDAC : AD5710R_IDAC);
		fn_result(name, r, ok);
		fn.type[ch] = u;

		snprintf(name, sizeof(name), "get_output_enable(%u)", ch);
		log_on();
		r = ad5710r_get_output_enable(&dev, ch, &u);
		log_off();
		ok = log_n() == 1 && is_read1(0, ch < 4 ? 0x20 : 0x21);
		b = ok ? tlog.e[0].rx[2] : 0;
		field = b >> (ch % 4 * 2) & 3u;
		ok = ok && u == (field == 0 ? 1u : 0u);
		fn_result(name, r, ok);
		fn.enabled[ch] = u;

		snprintf(name, sizeof(name), "get_dac_code(%u)", ch);
		log_on();
		r = ad5710r_get_dac_code(&dev, ch, &u);
		log_off();
		ok = log_n() == 2 && is_read2(0, 0xd2 + 2 * ch, &v) && u == v;
		fn_result(name, r, ok);
		fn.dac[ch] = u;

		snprintf(name, sizeof(name), "get_input_code(%u)", ch);
		log_on();
		r = ad5710r_get_input_code(&dev, ch, &u);
		log_off();
		ok = log_n() == 2 && is_read2(0, 0xea + 2 * ch, &v) && u == v;
		fn_result(name, r, ok);
		fn.input[ch] = u;

		snprintf(name, sizeof(name), "get_dac_milliamps(%u)", ch);
		log_on();
		r = ad5710r_get_dac_milliamps(&dev, ch, &f);
		log_off();
		ok = log_n() == 2 && is_read2(0, 0xd2 + 2 * ch, &v);
		want = (double)v * 50.0 / 65536.0;
		ok = ok && f >= want - 1e-4 && f <= want + 1e-4;
		fn_result(name, r, ok);

		if (opt.have_vref) {
			snprintf(name, sizeof(name), "get_dac_volts(%u)", ch);
			log_on();
			r = ad5710r_get_dac_volts(&dev, ch, opt.vref, &f);
			log_off();
			ok = log_n() == 3 && is_read1(0, 0x2a) &&
			     is_read2(1, 0xd2 + 2 * ch, &v);
			b = ok ? tlog.e[0].rx[2] : 0;
			want = (double)opt.vref * (double)v *
			       (b & 0x04 ? 2.0 : 1.0) / 65536.0;
			/* One rounding to float: 2^-24 relative. */
			ok = ok && f >= want * (1.0 - 2e-7) - 1e-9 &&
			     f <= want * (1.0 + 2e-7) + 1e-9;
			fn_result(name, r, ok);
		}
	}

	log_on();
	r = ad5710r_get_vdac_range(&dev, &u);
	log_off();
	ok = log_n() == 1 && is_read1(0, 0x2a) &&
	     u == (tlog.e[0].rx[2] & 0x04 ? AD5710R_RANGE_2VREF : AD5710R_RANGE_VREF);
	fn_result("get_vdac_range", r, ok);
	fn.range = u;

	log_on();
	r = ad5710r_get_reference(&dev, &u);
	log_off();
	ok = log_n() == 1 && is_read1(0, 0x3c) &&
	     u == (tlog.e[0].rx[2] & 1 ? AD5710R_REF_INTERNAL : AD5710R_REF_EXTERNAL);
	fn_result("get_reference", r, ok);
	fn.reference = u;

	log_on();
	r = ad5710r_get_monitor(&dev, &u, &u2);
	log_off();
	ok = log_n() == 1 && is_read1(0, 0x93);
	b = ok ? tlog.e[0].rx[2] & 0x1fu : 0;
	/* Table 10, typed here: 1 + 3n voltage, 2 + 3n current, 3 + 3n PVDD. */
	if (b == 0)
		ok = ok && u == AD5710R_MON_OFF && u2 == 0;
	else if (b <= 24)
		ok = ok && u == AD5710R_MON_VOLTAGE + (b - 1) % 3 && u2 == (b - 1) / 3;
	else if (b == 25)
		ok = ok && u == AD5710R_MON_TEMPERATURE && u2 == 0;
	else if (b == 26)
		ok = ok && u == AD5710R_MON_AGND && u2 == 0;
	else
		ok = ok && u == AD5710R_MON_OTHER && u2 == 0;
	fn_result("get_monitor", r, ok);
	fn.source = u;
	fn.channel = u2;

	log_on();
	r = ad5710r_read_status(&dev, &fn.st);
	log_off();
	ok = log_n() == 2 && is_read1(0, 0x11) && is_read1(1, 0xc2) &&
	     pthread_equal(tlog.e[0].thread, tlog.e[1].thread);
	if (ok) {
		unsigned a = tlog.e[0].rx[2], c = tlog.e[1].rx[2];

		ok = fn.st.not_ready == (a >> 7 & 1u) &&
		     fn.st.clock_count_err == (a >> 4 & 1u) &&
		     fn.st.crc_err == (a >> 3 & 1u) &&
		     fn.st.partial_access_err == (a >> 1 & 1u) &&
		     fn.st.update_err == (c >> 3 & 1u) &&
		     fn.st.reset_warning == (c >> 2 & 1u) &&
		     fn.st.interface_err == (c >> 1 & 1u);
	}
	fn_result("read_status", r, ok);
	fn.done = 1;
	printf("    %u calls differ, %u errors\n", fn.bad, fn.errors);
	check("functional layer: no error", fn.errors == 0 && !stop);
	check("... every result as the second decoder gives it from its frames",
	      fn.bad == 0);
}

/* --- an error of spi ---------------------------------------------------- */

static struct {
	int done;
	int r;
	int unchanged;
} fault;

static void fault_part(void)
{
	unsigned code = T_SENT32;
	char s[32];

	printf("  get_dac_code(0), with the guard refusing the second frame (EIO, not sent)\n");
	inject(INJ_EIO, 1);
	log_on();
	fault.r = ad5710r_get_dac_code(&dev, 0, &code);
	log_off();
	inject(INJ_NONE, 0);
	log_dump("    ");
	fault.unchanged = code == T_SENT32;
	fault.done = 1;
	printf("    get_dac_code gives %s\n", rstr(fault.r, s, sizeof(s)));
	check("an error of spi: unchanged, the sequence stops, code unchanged",
	      fault.r == -EIO && fault.unchanged && log_n() == 2 &&
	      is_read1(0, 0x00) && !tlog.e[1].sent && tlog.e[1].injected);
}

/* --- threads ------------------------------------------------------------- */

struct worker {
	pthread_t th;
	unsigned first;
	unsigned errors;
};

static void *worker_fn(void *arg)
{
	struct worker *wk = arg;
	struct ad5710r_status st;
	unsigned code, k;

	for (k = 0; k < ROUNDS && !stop; k++) {
		if (ad5710r_get_dac_code(&dev, (wk->first + k) % 8, &code))
			wk->errors++;
		if (ad5710r_read_status(&dev, &st))
			wk->errors++;
	}
	return NULL;
}

static struct {
	int done;
	unsigned errors, bad, switches, seqs;
} thr;

static void threads_part(void)
{
	struct worker wk[THREADS];
	sigset_t all, old;
	unsigned i, v;
	int started = 0;

	printf("  %d threads on the same instance, %d get_dac_code and %d read_status each\n",
	       THREADS, ROUNDS, ROUNDS);
	sigfillset(&all);
	pthread_sigmask(SIG_BLOCK, &all, &old);
	log_on();
	for (i = 0; i < THREADS; i++) {
		memset(&wk[i], 0, sizeof(wk[i]));
		wk[i].first = i;
		if (pthread_create(&wk[i].th, NULL, worker_fn, &wk[i]))
			break;
		started++;
	}
	pthread_sigmask(SIG_SETMASK, &old, NULL);
	for (i = 0; i < (unsigned)started; i++)
		pthread_join(wk[i].th, NULL);
	log_off();

	for (i = 0; i < (unsigned)started; i++)
		thr.errors += wk[i].errors;
	/*
	 * Every call is two frames in a row from one thread: the config and a
	 * DAC register, or STATUS_A and STATUS_CONTROL_0.
	 */
	for (i = 0; i + 2 <= log_n(); i += 2) {
		const struct frame *a = &tlog.e[i];

		if (i > 0 && !pthread_equal(a->thread, tlog.e[i - 1].thread))
			thr.switches++;
		if (a->len == 3 && a->tx[1] == 0x00 && i + 1 < log_n() &&
		    tlog.e[i + 1].len == 4 && tlog.e[i + 1].tx[1] >= 0xd2 &&
		    tlog.e[i + 1].tx[1] <= 0xe1 &&
		    is_read2(i, (unsigned)(tlog.e[i + 1].tx[1] & ~1u), &v))
			thr.seqs++;
		else if (is_read1(i, 0x11) && is_read1(i + 1, 0xc2) &&
			 pthread_equal(a->thread, tlog.e[i + 1].thread))
			thr.seqs++;
		else
			thr.bad++;
	}
	if (log_n() % 2)
		thr.bad++;
	thr.done = 1;
	printf("    %d threads started, %u frames, %u calls, %u thread switches\n",
	       started, log_n(), thr.seqs, thr.switches);
	check("threads: all started", started == THREADS);
	check("threads: no error", thr.errors == 0);
	check("threads: the guard saw every frame",
	      tlog.count == (unsigned)started * ROUNDS * 4 && !stop);
	check("threads: every call is its two frames in a row, one thread",
	      thr.bad == 0);
	check("threads: the tap saw the same frames", tap_agrees());
}

/* --- the flags: right after init, and at the end ------------------------- */

/* INTERFACE_STATUS_A and STATUS_CONTROL_0, as read_status got them. */
struct flags {
	int done;
	int ok;		/* read, and its two frames as they should be */
	unsigned a, c;
};

static struct flags startf, endf;
static unsigned new_flags;

static void read_flags(struct flags *f, const char *when)
{
	struct ad5710r_status st;
	char s[32];
	int r;

	printf("  read_status %s\n", when);
	log_on();
	r = ad5710r_read_status(&dev, &st);
	log_off();
	log_dump("    ");
	f->done = 1;
	f->ok = !r && log_n() == 2 && is_read1(0, 0x11) && is_read1(1, 0xc2);
	if (f->ok) {
		f->a = tlog.e[0].rx[2];
		f->c = tlog.e[1].rx[2];
	} else {
		printf("    read_status gives %s\n", rstr(r, s, sizeof(s)));
	}
	check(when[0] == 'r' ? "read_status right after init" :
			       "read_status at the end", f->ok);
}

static void start_part(void)
{
	read_flags(&startf, "right after init");
	/* Already set before this program's own frames, but reset_warning. */
	if (startf.ok && ((startf.a & 0x9au) || (startf.c & 0x0au)))
		printf("    note: flags already set: INTERFACE_STATUS_A 0x%02X, STATUS_CONTROL_0 0x%02X (not a failure; report it)\n",
		       startf.a, startf.c);
}

static void end_part(void)
{
	read_flags(&endf, "at the end");
	if (!endf.ok || !startf.ok)
		return;
	/* Interface flags 0 right after init and 1 now (p47-p48). */
	new_flags = ~startf.a & endf.a & 0x9au;
	check("no interface flag set by this run (M3)", new_flags == 0);
}

/* --- -s: SCRATCH_PAD ----------------------------------------------------- */

static struct {
	int state;	/* 0 and 2 not run, 1 tested, 3 aborted */
	unsigned before, after, p1, p2;
	int after_read;
} scr;

static int scratch_read(unsigned *v)
{
	const struct ad5710r_reg *r = ad5710r_reg_find(&dev, "SCRATCH_PAD");
	uint32_t raw = 0;
	int e;

	log_on();
	e = ad5710r_read_reg(&dev, r, 0, &raw);
	log_off();
	if (!e && (log_n() != 1 || !is_read1(0, SCRATCH) ||
		   tlog.e[0].rx[2] != raw))
		e = -EBADMSG;
	if (!e)
		*v = (unsigned)raw;
	return e;
}

static int is_write(unsigned i, unsigned v)
{
	const struct frame *e = &tlog.e[i];

	return i < log_n() && e->sent && !e->result && e->len == 3 &&
	       e->tx[0] == opt.address << 4 && e->tx[1] == SCRATCH &&
	       e->tx[2] == v;
}

static void scratch_part(void)
{
	const struct ad5710r_reg *r = ad5710r_reg_find(&dev, "SCRATCH_PAD");
	unsigned v = 0;
	int e, ok;

	printf("  SCRATCH_PAD (-s): two patterns and its own value back\n");
	if (failures) {
		printf("    the read-only part failed: -s NOT run\n");
		scr.state = 2;
		return;
	}
	e = scratch_read(&scr.before);
	check("SCRATCH_PAD read before writing it", e == 0);
	if (e) {
		scr.state = 2;
		return;
	}
	scr.p1 = scr.before ^ 0xffu;
	scr.p2 = 0xa5u;
	if (scr.p2 == scr.before || scr.p2 == scr.p1)
		scr.p2 = 0x3cu;
	printf("    before: 0x%02X; patterns 0x%02X and 0x%02X\n", scr.before,
	       scr.p1, scr.p2);
	spi_lock(bus);
	guard.values[0] = scr.p1;
	guard.values[1] = scr.p2;
	guard.values[2] = scr.before;
	guard.n_values = 3;
	spi_unlock(bus);
	guard_set(G_SCRATCH);
	scr.state = 1;

	log_on();
	e = ad5710r_write_reg(&dev, r, 0, scr.p1);
	log_off();
	log_dump("    ");
	check("write_reg: one frame, the register and the pattern",
	      e == 0 && log_n() == 1 && is_write(0, scr.p1));
	ok = e == 0 && scratch_read(&v) == 0 && v == scr.p1;
	check("... reads back the pattern", ok);

	if (!stop) {
		log_on();
		e = ad5710r_update_reg(&dev, r, 0, 0xff, scr.p2);
		log_off();
		log_dump("    ");
		check("update_reg: one read and one write, the second pattern",
		      e == 0 && log_n() == 2 && is_read1(0, SCRATCH) &&
		      is_write(1, scr.p2) &&
		      pthread_equal(tlog.e[0].thread, tlog.e[1].thread));
		ok = e == 0 && scratch_read(&v) == 0 && v == scr.p2;
		check("... reads back the pattern", ok);
	}

	/* Back to the value it had, even after a failure (not after an abort). */
	log_on();
	e = ad5710r_write_reg(&dev, r, 0, scr.before);
	log_off();
	log_dump("    ");
	check("write_reg: its own value back", e == 0 && log_n() == 1 &&
	      is_write(0, scr.before));
	e = scratch_read(&scr.after);
	scr.after_read = e == 0;
	printf("    after: %s0x%02X\n", e ? "NOT_READ " : "", scr.after);
	check("... reads back the value it had", e == 0 && scr.after == scr.before);
	if (aborted)
		scr.state = 3;
	guard_set(G_READ);
}

/* --- main ---------------------------------------------------------------- */

static void print_flags(const char *name, const struct flags *f)
{
	printf("SUMMARY %s", name);
	if (!f->ok) {
		printf(" NOT_READ\n");
		return;
	}
	/* Decoded here (p47-p48, p52). */
	printf(" status_a=0x%02X status_control=0x%02X not_ready=%u clock_count=%u crc=%u partial=%u update=%u reset_warning=%u interface=%u",
	       f->a, f->c, f->a >> 7 & 1u, f->a >> 4 & 1u, f->a >> 3 & 1u,
	       f->a >> 1 & 1u, f->c >> 3 & 1u, f->c >> 2 & 1u, f->c >> 1 & 1u);
	if (f == &startf)
		printf(" already_set=0x%02X,0x%02X", f->a & 0x9au, f->c & 0x0au);
	else if (startf.ok)
		printf(" new_interface_flags=0x%02X", new_flags);
	else
		printf(" new_interface_flags=NOT_READ");
	printf("\n");
}

static void summary_chip(void)
{
	char s[32], mon[24];
	unsigned ch;

	printf("SUMMARY identity chip_type=0x%02X product_id=0x%02X%02X chip_grade=0x%02X grade=%u revision=%u vendor=0x%02X%02X",
	       id[0], id[2], id[1], id[3], id[3] >> 4, id[3] & 0x0fu, id[5],
	       id[4]);
	pv("spi_revision", 0x0b, 2);
	printf("\n");
	if (!dump.done)
		return;
	printf("SUMMARY interface");
	pv("config_a", 0x00, 2);
	pb("order", 0x00, 0x20, "ascending", "descending");
	pb("sdo", 0x00, 0x10, "on", "off");
	pv("config_b", 0x01, 2);
	pb("mode", 0x01, 0x80, "single_instruction", "streaming");
	pv("config_c", 0x10, 2);
	pb("crc", 0x10, 0xc0, "on", "off");
	pv("stream_mode", 0x0e, 2);
	pv("transfer_config", 0x0f, 2);
	pv("device_config", 0x02, 2);
	pv("scratch_pad", 0x0a, 2);
	printf("\n");
	if (startf.done)
		print_flags("flags_start", &startf);
	if (endf.done)
		print_flags("flags_end", &endf);
	printf("SUMMARY outputs");
	pv("vmode", 0xff, 2);
	pv("mode_0", 0x20, 2);
	pv("mode_1", 0x21, 2);
	pb("range", 0x2a, 0x04, "2vref", "vref");
	pb("reference", 0x3c, 0x01, "internal", "external");
	pv("mux_group", 0x92, 2);
	if (dhas(0x93)) {
		sel_name(dval(0x93) & 0x1fu, mon, sizeof(mon));
		printf(" monitor=%s", mon);
	} else {
		printf(" monitor=NOT_READ");
	}
	pv("hw_ldac", 0xd0, 2);
	pv("sw_ldac", 0xd1, 2);
	pv("multi_dac_sel", 0xe4, 2);
	pv("multi_dac", 0xe2, 4);
	pv("multi_input_sel", 0xe8, 2);
	pv("multi_input", 0xe6, 4);
	printf("\n");
	for (ch = 0; ch < 8; ch++) {
		unsigned mreg = ch < 4 ? 0x20u : 0x21u, dreg = 0xd2 + 2 * ch;
		unsigned field = dval(mreg) >> (ch % 4 * 2) & 3u;
		unsigned vdac = dval(0xff) >> ch & 1u;
		unsigned code = dval(dreg);

		printf("SUMMARY ch%u", ch);
		if (dhas(0xff))
			printf(" type=%s", vdac ? "vdac" : "idac");
		else
			printf(" type=NOT_READ");
		if (dhas(mreg))
			printf(" output=%s mode=%u%u", mode_name(field), field >> 1,
			       field & 1u);
		else
			printf(" output=NOT_READ mode=NOT_READ");
		pv("dac", dreg, 4);
		pv("input", 0xea + 2 * ch, 4);
		if (dhas(0xff) && dhas(dreg) && !vdac)
			printf(" ma=%.4f", (double)code * 50.0 / 65536.0);
		else if (dhas(0xff) && dhas(dreg) && dhas(0x2a) && opt.have_vref)
			printf(" volts=%.5f", (double)opt.vref * (double)code *
						 (dval(0x2a) & 0x04 ? 2.0 : 1.0) / 65536.0);
		printf("\n");
	}
	printf("SUMMARY dump registers=%d errors=%u bad_frames=%u bad_values=%u unstable=%u tap=%s\n",
	       dump.n, dump.errors, dump.frame_bad, dump.value_bad, dump.unstable,
	       dump.tap_ok ? "same" : "DIFFERS");
	if (fn.done)
		printf("SUMMARY functions errors=%u differ=%u\n", fn.errors, fn.bad);
	if (fault.done)
		printf("SUMMARY spi_error=%s codes_unchanged=%s\n",
		       sstr(fault.r, s, sizeof(s)), fault.unchanged ? "yes" : "NO");
	if (thr.done)
		printf("SUMMARY threads=done errors=%u bad=%u calls=%u switches=%u\n",
		       thr.errors, thr.bad, thr.seqs, thr.switches);
}

static unsigned expected_frames;

static void summary(int open_r)
{
	static const char *const states[4] = { "not_run", "tested", "not_run",
					       "aborted" };
	char s[32];

	if (!open_r && init_r != 1 && id_seen)
		summary_chip();
	if (opt.level == LEVEL_SCRATCH) {
		printf("SUMMARY scratch write=%s", states[scr.state]);
		if (scr.state == 1 || scr.state == 3)
			printf(" before=0x%02X patterns=0x%02X,0x%02X", scr.before,
			       scr.p1, scr.p2);
		if (scr.after_read)
			printf(" after=0x%02X", scr.after);
		else if (scr.state == 1 || scr.state == 3)
			printf(" after=NOT_READ");
		printf("\n");
	}
	printf("SUMMARY node=%s open=%s", opt.node,
	       open_r ? sstr(open_r, s, sizeof(s)) : "ok");
	if (!open_r && !cfg.err)
		printf(" mode=%u mode_flags=0x%02X lsb_first=%u bits_per_word=%u max_speed_hz=%lu",
		       (unsigned)(cfg.mode & 3u), (unsigned)cfg.mode,
		       (unsigned)cfg.lsb, (unsigned)cfg.bits,
		       (unsigned long)cfg.speed);
	else if (!open_r)
		printf(" settings=%s", sstr(cfg.err, s, sizeof(s)));
	printf(" address=%u init=%s init_frames=%u init_writes=%u level=%s frames_sent=%u",
	       opt.address, open_r || init_r == 1 ? "skipped" :
						    sstr(init_r, s, sizeof(s)),
	       init_frames, init_writes, level_names[opt.level], guard.sent);
	if (expected_frames)
		printf(" frames_expected=%u", expected_frames);
	printf(" frames_refused=%u writes=%u tap_frames=%u failed=%d\n",
	       guard.refused, guard.writes, taplog.total, failures);
}

static void on_signal(int sig)
{
	(void)sig;
	stop = 1;
}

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
	printf("usage: %s -n node [-a address] [-V vref] [-s]\n"
	       "  -n node     the spidev node of the AD5710R, from the firmware:\n"
	       "              required, there is no default (e.g. /dev/spidevB.C)\n"
	       "  -a address  device address, pins A1:A0: 0 to 3 (default 0)\n"
	       "  -V vref     the reference, in V, to show the volts of VDAC channels\n"
	       "  (none)      read frames only\n"
	       "  -s          also WRITES SCRATCH_PAD (0x0A): two patterns and its\n"
	       "              own value back\n",
	       argv0);
}

/* Decimal digits only, at most max. */
static int parse_uint(const char *s, unsigned max, unsigned *out)
{
	unsigned v = 0;

	if (!*s)
		return -1;
	for (; *s; s++) {
		if (*s < '0' || *s > '9')
			return -1;
		v = v * 10 + (unsigned)(*s - '0');
		if (v > max)
			return -1;
	}
	*out = v;
	return 0;
}

/*
 * Volts written as digits with at most one point ("2.5", "2", ".5"): no
 * sign, no exponent, no hexadecimal, no spaces.
 */
static int parse_volts(const char *s, double *out)
{
	double v = 0.0, scale = 1.0;
	int digits = 0, point = 0;

	for (; *s; s++) {
		if (*s == '.' && !point) {
			point = 1;
		} else if (*s >= '0' && *s <= '9') {
			if (++digits > 12)
				return -1;
			if (point) {
				scale /= 10.0;
				v += (double)(*s - '0') * scale;
			} else {
				v = v * 10.0 + (double)(*s - '0');
			}
		} else {
			return -1;
		}
	}
	if (!digits)
		return -1;
	*out = v;
	return 0;
}

static int parse(int argc, char **argv)
{
	unsigned v;
	double d = 0.0;
	int c, have_a = 0;

	while ((c = getopt(argc, argv, "n:a:V:s")) != -1) {
		switch (c) {
		case 'n':
			if (opt.node || !*optarg)
				return -1;
			opt.node = optarg;
			break;
		case 'a':
			if (have_a || parse_uint(optarg, AD5710R_ADDRESS_MAX, &v))
				return -1;
			opt.address = v;
			have_a = 1;
			break;
		case 'V':
			if (opt.have_vref || parse_volts(optarg, &d) ||
			    !(d > 0.0 && d <= 5.5))
				return -1;
			opt.vref = (float)d;
			opt.have_vref = 1;
			break;
		case 's':
			if (opt.level == LEVEL_SCRATCH)
				return -1;
			opt.level = LEVEL_SCRATCH;
			break;
		default:
			return -1;
		}
	}
	return optind != argc ? -1 : 0;
}

/* Descriptor 0 on /dev/null: see test/test_ad5710r.c. */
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
	char s[32];
	int r, f0, null_ok, open_r;

	setvbuf(stdout, NULL, _IOLBF, 0);
	null_ok = stdin_to_null() == 0;
	printf("ad5710r_check %s (spi %s)\n", ad5710r_version(), spi_version());
	if (parse(argc, argv)) {
		usage(argv[0]);
		printf("\nRESULT: FAIL (bad options)\n");
		return 1;
	}
	if (!opt.node) {
		usage(argv[0]);
		printf("\nthe node is required: -n /dev/spidevB.C, the one the firmware uses for the AD5710R on this board\n");
		printf("\nRESULT: FAIL (bad options: no -n node)\n");
		return 1;
	}
	printf("options: node %s, address %u, level %s (%s)", opt.node,
	       opt.address, level_names[opt.level],
	       opt.level == LEVEL_READ_ONLY ? "read frames only" :
	       "WRITES SCRATCH_PAD with two patterns and its own value");
	if (opt.have_vref)
		printf(", vref %.4f V", (double)opt.vref);
	printf("\nbuilt with GCC %s\n", __VERSION__);

	memset(&sa, 0, sizeof(sa));
	sa.sa_handler = on_signal;
	sigemptyset(&sa.sa_mask);
	sigaction(SIGINT, &sa, NULL);
	sigaction(SIGTERM, &sa, NULL);
	sigaction(SIGHUP, &sa, NULL);
	sigaction(SIGQUIT, &sa, NULL);
	sa.sa_handler = on_alarm;
	sigaction(SIGALRM, &sa, NULL);

	f0 = failures;
	guard.mode = G_PURE;
	if (null_ok) {
		alarm(ARG_TIMEOUT_S);
		pure_tests();
		alarm(0);
	} else {
		printf("\nPC tests: cannot put /dev/null on descriptor 0, NOT RUN\n");
		failures++;
	}
	check("PC tests: no spidev ioctl", !aborted && guard.refused == 0);
	printf("SUMMARY vectors_and_arguments failed=%d\n", failures - f0);
	/* The library failed without a bus: it does not get one. */
	if (failures) {
		printf("\nRESULT: FAIL (vectors or argument checks failed: node NOT opened, nothing tested)\n");
		return 1;
	}
	guard.mode = G_NONE;

	printf("\nNode %s\n", opt.node);
	open_r = spi_open(opt.node, &bus);
	if (open_r) {
		printf("  spi_open: %s%s\n", rstr(open_r, s, sizeof(s)),
		       open_r == -EACCES ? " (run it as root)" :
		       open_r == -EBUSY ? " (is the firmware running?)" : "");
		summary(open_r);
		printf("\nRESULT: FAIL (nothing tested: cannot open %s)\n", opt.node);
		return 1;
	}
	r = spi_set_tap(bus, tap, NULL);
	check("spi_set_tap", r == 0);
	node_part();
	if (!stop && !cfg_fits(&cfg))
		check("node in mode 0, MSB first, before any frame", 0);
	else if (!stop)
		init_part();
	if (!stop && init_r == 0) {
		start_part();
		if (!stop)
			dump_part();
		if (!stop)
			functions_part();
		if (!stop)
			fault_part();
		if (!stop)
			threads_part();
		if (!stop && opt.level == LEVEL_SCRATCH)
			scratch_part();
		if (!stop)
			end_part();
	}
	if (!stop && cfg_fits(&cfg)) {
		/*
		 * Every frame this run sends, counted from LEEME.md 7.4 and 7.5:
		 * init 6; status 2 + 2; the dump 2 x (27 + 2 x 18); per channel
		 * type 1, enable 1, DAC 2, input 2, mA 2 and, with -V, volts 3;
		 * range, reference, monitor 1 each and status 2; the injected
		 * error 1 (its second frame does not go out); threads 3 x 20 x
		 * 4; SCRATCH_PAD 8.
		 */
		expected_frames = 6;
		if (init_r == 0)
			expected_frames += 2 + 2 * (27 + 2 * 18) +
					   8 * (8 + (opt.have_vref ? 3u : 0u)) + 5 +
					   1 + THREADS * ROUNDS * 4 + 2 +
					   (scr.state == 1 ? 8u : 0u);
		check("frames sent: exactly what the step emits",
		      guard.sent == expected_frames);
	}
	check("writes only where the level allows them",
	      !aborted && (opt.level == LEVEL_SCRATCH || guard.writes == 0));

	guard_set(G_NONE);
	spi_set_tap(bus, NULL, NULL);
	check("the tap saw every transfer the guard saw",
	      taplog.total == guard.messages);
	r = spi_close(bus);
	check("spi_close", r == 0);

	printf("\n");
	summary(open_r);
	if (aborted) {
		printf("\nABORTED: %s\n", abort_why);
		printf("\nRESULT: FAIL (aborted: refused before it reached the node; %u frames sent before; %d failed)\n",
		       guard.sent, failures);
		return 1;
	}
	if (stop) {
		printf("\nRESULT: FAIL (interrupted, %d failed)\n", failures);
		return 1;
	}
	if (init_r == -ENODEV) {
		printf("\nRESULT: FAIL (nothing tested: no AD5710R at address %u of %s; %d failed)\n",
		       opt.address, opt.node, failures);
		return 1;
	}
	printf("\nRESULT: %s (%d failed, level %s, %u frames sent, %u writes)\n",
	       failures ? "FAIL" : "PASS", failures, level_names[opt.level],
	       guard.sent, guard.writes);
	return failures ? 1 : 0;
}
