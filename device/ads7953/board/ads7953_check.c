/*
 * ads7953_check - board test of the ads7953 library.
 *
 * The node is always given (-n): the program does not guess where the chip
 * is. Levels, one per run (LEEME.md, "Prueba en la placa", has the exact
 * list of what each one emits):
 * - no level option: not one frame. The PC tests, the node opened, its
 *   settings read from the kernel, and ads7953_init;
 * - -c: eight "continue" frames (0x0000), which change nothing in the chip
 *   unless it was left in the middle of a programming sequence, or is in
 *   an automatic mode, where they advance the sequence;
 * - -r ch (repeated, at least two distinct channels): reads those channels
 *   in manual mode with the library, which selects each channel and
 *   nothing else. With one distinct channel the run is inconclusive: a
 *   stuck data line names channel 0 or 15 too.
 * No option sends a programming frame or a reset.
 *
 * The guard: this program defines ioctl() itself, because a frame must be
 * stopped before it goes out and the tap of spi only sees it afterwards.
 * Every ioctl of the program and of the libraries linked into it comes here
 * before the kernel; one of spidev's (type 'k') goes on only if it reads a
 * setting of the node, or if it is one transfer of one 16-bit word that
 * the step running now allows. Anything else is refused before it reaches
 * the node, and the whole run stops. Other ioctls go on unchanged.
 *
 * After each transfer the guard releases the handle once and takes it
 * again, with a short pause: if the library holds the handle around its
 * sequence, the recursive mutex stays held; if not, other threads get in
 * between, and the thread test sees it.
 *
 * Every call with invalid arguments goes to an instance whose bus is not
 * an open node (test/test_ads7953.c), and while those run the guard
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
#include "ads7953.h"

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

/* The PC tests: same frames, answers, conversion and argument checks. */
#define ADS7953_PURE_ONLY
#include "../test/test_ads7953.c"

#define CONTINUE_FRAMES 8
#define LOG_MAX 1024
#define ARG_TIMEOUT_S 20
#define THREADS 3
#define ROUNDS 20
#define YIELD_NS 50000L

static const struct {
	int code;
	const char *name;
} errno_names[] = {
	{ EIO, "EIO" }, { ENOENT, "ENOENT" }, { EACCES, "EACCES" },
	{ EBUSY, "EBUSY" }, { ENOTTY, "ENOTTY" }, { EINVAL, "EINVAL" },
	{ EPERM, "EPERM" }, { EBADMSG, "EBADMSG" }, { EMSGSIZE, "EMSGSIZE" },
	{ ETIMEDOUT, "ETIMEDOUT" }, { EINTR, "EINTR" }, { ENODEV, "ENODEV" },
	{ ENXIO, "ENXIO" }, { EISDIR, "EISDIR" }, { EAGAIN, "EAGAIN" },
};

#define LEVEL_NONE 0
#define LEVEL_CONTINUE 1
#define LEVEL_READ 2

static const char *const level_names[3] = { "none", "continue", "read" };

static struct {
	const char *node;
	int level;
	unsigned channels[ADS7953_CHANNELS];
	size_t n_channels;
	int have_vref;
	float vref;
	unsigned range;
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

/* "-EBADMSG(74)": the SUMMARY form, without spaces. */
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

/* --- the guard: ioctl() ------------------------------------------------- */

#define G_PURE 0	/* PC tests: no spidev ioctl at all */
#define G_NONE 1	/* settings may be read; no frame */
#define G_CONTINUE 2	/* frames 0x0000 only */
#define G_READ 3	/* 0x0000 and manual frames of the channels of -r */

/* Faults the guard puts on purpose, to see the library's error path. */
#define INJ_NONE 0
#define INJ_NIBBLE 1	/* next frame with an answer: channel bit 0 flipped */
#define INJ_EIO 2	/* frame after inj_skip more: not sent, EIO */

struct frame {
	pthread_t thread;
	uint16_t tx;
	uint16_t rx;
	int rx_wanted;
	int sent;		/* reached the kernel */
	int injected;
	int result;		/* 0 or -errno */
};

/*
 * Written by the guard. Frames go through the one handle, whose mutex spi
 * holds around each transfer: they are serialized without a lock here.
 */
static struct {
	int recording;
	unsigned count;
	struct frame e[LOG_MAX];
} tlog;

static struct {
	int mode;
	int inject;
	unsigned inj_skip;
	unsigned sent, refused, injected;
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

/* The manual frame of channel c, from the hand-written table of the tests. */
static int listed_frame(uint16_t tx)
{
	size_t i;

	for (i = 0; i < opt.n_channels; i++)
		if (tx == t_manual[opt.channels[i]])
			return 1;
	return 0;
}

static int frame_allowed(uint16_t tx)
{
	switch (guard.mode) {
	case G_CONTINUE:
		return tx == 0x0000;
	case G_READ:
		return tx == 0x0000 || listed_frame(tx);
	}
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
	if (aborted) {
		guard.refused++;
		errno = EPERM;
		return -1;
	}
	if (t->len != 2 || t->bits_per_word != 16 || !t->tx_buf ||
	    t->cs_change || t->delay_usecs || t->speed_hz) {
		snprintf(why, sizeof(why),
			 "transfer not allowed: len %u, bits %u, cs_change %u, speed %u",
			 (unsigned)t->len, (unsigned)t->bits_per_word,
			 (unsigned)t->cs_change, (unsigned)t->speed_hz);
		guard_abort(why);
		guard.refused++;
		errno = EPERM;
		return -1;
	}
	memcpy(&f.tx, (const void *)(uintptr_t)t->tx_buf, sizeof(f.tx));
	f.rx_wanted = t->rx_buf != 0;
	if (!frame_allowed(f.tx)) {
		snprintf(why, sizeof(why),
			 "frame not allowed in this step: tx 0x%04X",
			 (unsigned)f.tx);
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
		/* spi holds the handle here; see the top of this file. */
		spi_unlock(bus);
		nanosleep(&pause, NULL);
		spi_lock(bus);
		if (r >= 0 && f.rx_wanted) {
			memcpy(&f.rx, (const void *)(uintptr_t)t->rx_buf,
			       sizeof(f.rx));
			if (guard.inject == INJ_NIBBLE) {
				uint16_t bad = (uint16_t)(f.rx ^ 0x1000u);

				guard.inject = INJ_NONE;
				f.injected = 1;
				memcpy((void *)(uintptr_t)t->rx_buf, &bad,
				       sizeof(bad));
			}
		}
	}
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
	char s[32];

	for (i = 0; i < log_n(); i++) {
		const struct frame *e = &tlog.e[i];

		printf("%sframe %u: tx 0x%04X", indent, i + 1, (unsigned)e->tx);
		if (!e->sent)
			printf(" NOT SENT");
		else if (e->rx_wanted)
			printf(" rx 0x%04X (channel %u, code 0x%03X)",
			       (unsigned)e->rx, (unsigned)e->rx >> 12,
			       (unsigned)e->rx & 0xfffu);
		else
			printf(" rx discarded");
		if (e->injected && e->sent)
			printf(", given to spi as 0x%04X [fault injected]",
			       (unsigned)(e->rx ^ 0x1000u));
		else if (e->injected)
			printf(" [fault injected]");
		printf(", %s\n", rstr(e->result, s, sizeof(s)));
	}
}

/*
 * Entries from..from+n+1 are the frames of a read of the n channels:
 * the manual frame of each, then two continue frames; an answer read from
 * the third frame on. All sent, from one thread.
 */
static int seq_ok(unsigned from, const unsigned *ch, size_t n)
{
	size_t i;

	for (i = 0; i < n + 2; i++) {
		const struct frame *e = &tlog.e[from + i];
		uint16_t want = i < n ? t_manual[ch[i]] : 0x0000;

		if (from + i >= log_n() || !e->sent || e->result ||
		    e->tx != want || e->rx_wanted != (i >= 2) ||
		    !pthread_equal(e->thread, tlog.e[from].thread))
			return 0;
	}
	return 1;
}

/* The answer to channel i of a read starting at entry from. */
static uint16_t seq_answer(unsigned from, size_t i)
{
	return tlog.e[from + i + 2].rx;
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

/* Mode 0, MSB first: what the chip needs (REGISTROS.md 2). */
static int cfg_fits(const struct cfg *c)
{
	return !c->err && (c->mode & 3u) == 0 && !c->lsb;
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
	printf("    bits per word of the node: %u (each frame asks for 16)\n",
	       (unsigned)cfg.bits);
	printf("    max speed: %lu Hz (the FPGA block keeps its own)\n",
	       (unsigned long)cfg.speed);
	check("settings of the node read", 1);
	if (!cfg_fits(&cfg))
		printf("    note: the chip needs mode 0, MSB first: levels -c and -r send nothing here\n");
}

static struct ads7953 dev;
static int init_r = 1;
static unsigned init_frames;

static void init_part(void)
{
	char s[32];

	printf("  ads7953_init(address 0), with the guard\n");
	memset(&dev, 0, sizeof(dev));
	log_on();
	init_r = ads7953_init(&dev, bus, 0);
	log_off();
	init_frames = tlog.count;
	printf("    init gives %s\n", rstr(init_r, s, sizeof(s)));
	check("init: 0", init_r == 0);
	check("init: not one frame", init_frames == 0 && !aborted);
	check("init: keeps the bus and sets the magic",
	      dev.bus == bus && dev.magic != 0);
}

/* --- level 2: continue frames -------------------------------------------- */

static struct {
	int done;
	unsigned sent, errors;
	unsigned channel;
	int constant;
	uint16_t words[CONTINUE_FRAMES];
} cont;

static void continue_part(void)
{
	static const uint16_t zero = 0x0000;
	uint16_t rx;
	char s[32];
	unsigned i;
	int r = 0, all0 = 1, all1 = 1;

	printf("  %d continue frames (0x0000), one word per call, handle held\n",
	       CONTINUE_FRAMES);
	guard_set(G_CONTINUE);
	log_on();
	r = spi_lock(bus);
	for (i = 0; !r && !stop && i < CONTINUE_FRAMES; i++) {
		rx = 0;
		r = spi_xfer16(bus, &zero, &rx, 1);
		if (r) {
			cont.errors++;
			printf("    frame %u: %s\n", i + 1, rstr(r, s, sizeof(s)));
			break;
		}
		cont.words[cont.sent++] = rx;
	}
	spi_unlock(bus);
	log_off();
	guard_set(G_NONE);
	log_dump("    ");
	cont.done = 1;
	cont.constant = cont.sent == CONTINUE_FRAMES;
	if (cont.sent)
		cont.channel = (unsigned)cont.words[0] >> 12;
	for (i = 0; i < cont.sent; i++) {
		if ((unsigned)cont.words[i] >> 12 != cont.channel)
			cont.constant = 0;
		if (cont.words[i] != 0x0000)
			all0 = 0;
		if (cont.words[i] != 0xffff)
			all1 = 0;
	}
	check("continue: every frame sent, no error",
	      cont.sent == CONTINUE_FRAMES && !cont.errors && !aborted);
	check("continue: one transfer of one word per frame",
	      log_n() == cont.sent && guard.refused == 0);
	check("continue: the same channel in every answer", cont.constant);
	if (cont.sent && (all0 || all1))
		printf("    note: every answer is 0x%04X, which a data line stuck at %d also gives\n",
		       all0 ? 0 : 0xffff, all0 ? 0 : 1);
}

/* --- level 3: read channels ---------------------------------------------- */

static struct {
	int code_r[ADS7953_CHANNELS];
	uint16_t code[ADS7953_CHANNELS];
	uint16_t word[ADS7953_CHANNELS];
	int frames[ADS7953_CHANNELS];
	int bad_nibble_r, eio_r;
	int unchanged;
	unsigned thread_errors, thread_bad;
	int threads_done;
} rd;

static void print_volts(uint16_t code)
{
	float v = 0.0f;
	char s[32];
	int r;

	if (!opt.have_vref)
		return;
	r = ads7953_code_to_volts(code, opt.vref, opt.range, &v);
	if (r)
		printf(" (code_to_volts %s)", rstr(r, s, sizeof(s)));
	else
		printf(", %.6f V (vref %.4f V, range %u)", (double)v,
		       (double)opt.vref, opt.range);
}

static void read_one(size_t k)
{
	unsigned ch = opt.channels[k];
	uint16_t code = T_SENT16, w;
	char s[32];
	int r;

	printf("  read_code channel %u\n", ch);
	log_on();
	r = ads7953_read_code(&dev, ch, &code);
	log_off();
	log_dump("    ");
	rd.code_r[k] = r;
	rd.frames[k] = log_n() == 3 && seq_ok(0, &ch, 1);
	w = rd.frames[k] ? seq_answer(0, 0) : 0;
	rd.word[k] = w;
	printf("    read_code gives %s", rstr(r, s, sizeof(s)));
	if (!r) {
		printf(", code 0x%03X = %u", (unsigned)code, (unsigned)code);
		print_volts(code);
	}
	printf("\n");
	check("read_code: manual frame, two continue, answer from the third",
	      rd.frames[k]);
	check("... the answer names the channel asked for",
	      rd.frames[k] && (unsigned)w >> 12 == ch);
	check("... gives 0 and the code of that answer",
	      r == 0 && rd.frames[k] && code == (w & 0xfffu));
	rd.code[k] = code;
}

/* The library's error path, with the guard spoiling one frame. */
static void faults(void)
{
	unsigned ch = opt.channels[0];
	uint16_t code = T_SENT16;
	char s[32];
	int r, ok = 1;

	printf("  read_code channel %u, with the guard flipping the channel bit 0 of the answer\n",
	       ch);
	inject(INJ_NIBBLE, 0);
	log_on();
	r = ads7953_read_code(&dev, ch, &code);
	log_off();
	inject(INJ_NONE, 0);
	log_dump("    ");
	rd.bad_nibble_r = r;
	printf("    read_code gives %s\n", rstr(r, s, sizeof(s)));
	check("another channel in the answer: -EBADMSG, code unchanged",
	      r == -EBADMSG && code == T_SENT16 && log_n() == 3 &&
	      seq_ok(0, &ch, 1) && tlog.e[2].injected);
	ok = ok && code == T_SENT16;
	if (stop)
		return;

	printf("  read_code channel %u, with the guard refusing the second frame (EIO, not sent)\n",
	       ch);
	code = T_SENT16;
	inject(INJ_EIO, 1);
	log_on();
	r = ads7953_read_code(&dev, ch, &code);
	log_off();
	inject(INJ_NONE, 0);
	log_dump("    ");
	rd.eio_r = r;
	printf("    read_code gives %s\n", rstr(r, s, sizeof(s)));
	ok = ok && code == T_SENT16;
	check("an error of spi: unchanged, the sequence stops, code unchanged",
	      r == -EIO && code == T_SENT16 && log_n() == 2 && tlog.e[0].sent &&
	      tlog.e[0].tx == t_manual[ch] && !tlog.e[1].sent &&
	      tlog.e[1].injected);
	rd.unchanged = ok;
}

struct worker {
	pthread_t th;
	unsigned first;
	unsigned errors;
};

static void *worker_fn(void *arg)
{
	struct worker *wk = arg;
	uint16_t code;
	unsigned k;

	for (k = 0; k < ROUNDS && !stop; k++) {
		unsigned ch = opt.channels[(wk->first + k) % opt.n_channels];

		if (ads7953_read_code(&dev, ch, &code))
			wk->errors++;
	}
	return NULL;
}

static void threads(void)
{
	struct worker wk[THREADS];
	sigset_t all, old;
	unsigned i, switches = 0, seqs = 0;
	int started = 0;

	printf("  %d threads on the same instance, %d read_code each\n", THREADS,
	       ROUNDS);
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
		rd.thread_errors += wk[i].errors;
	/* Every read is three frames in a row, from one thread. */
	for (i = 0; i + 3 <= log_n(); i += 3) {
		unsigned ch = (unsigned)(tlog.e[i].tx >> 7 & 0xfu);

		if (i > 0 && !pthread_equal(tlog.e[i].thread, tlog.e[i - 1].thread))
			switches++;
		if (!listed_frame(tlog.e[i].tx) || !seq_ok(i, &ch, 1))
			rd.thread_bad++;
		else
			seqs++;
	}
	if (log_n() % 3)
		rd.thread_bad++;
	rd.threads_done = 1;
	printf("    %d threads started, %u frames, %u reads, %u thread switches\n",
	       started, log_n(), seqs, switches);
	check("threads: all started", started == THREADS);
	check("threads: no error", rd.thread_errors == 0);
	check("threads: the guard saw every frame",
	      tlog.count == (unsigned)started * ROUNDS * 3 && !stop);
	check("threads: every read is its three frames in a row, one thread",
	      rd.thread_bad == 0);
}

static size_t distinct_channels(void)
{
	size_t k, j, n = 0;

	for (k = 0; k < opt.n_channels; k++) {
		for (j = 0; j < k; j++)
			if (opt.channels[j] == opt.channels[k])
				break;
		if (j == k)
			n++;
	}
	return n;
}

static void read_part(void)
{
	size_t k;
	int stuck = 1;

	guard_set(G_READ);
	for (k = 0; k < opt.n_channels && !stop; k++)
		read_one(k);
	if (!stop)
		faults();
	if (!stop)
		threads();
	guard_set(G_NONE);

	for (k = 0; k < opt.n_channels; k++)
		if (rd.code_r[k] || (rd.code[k] != 0 && rd.code[k] != 0xfff))
			stuck = 0;
	if (distinct_channels() < 2)
		printf("  note: one distinct channel: an answer that names it does not rule out a stuck data line\n");
	if (stuck)
		printf("  note: every code is 0x000 or 0xFFF: look at the inputs before trusting them\n");
}

/* --- main ---------------------------------------------------------------- */

static void summary(int open_r)
{
	char s[32];
	size_t k;

	if (cont.done) {
		printf("SUMMARY continue frames=%u errors=%u channel=%u channel_constant=%s words=",
		       cont.sent, cont.errors, cont.channel,
		       cont.constant ? "yes" : "NO");
		for (k = 0; k < cont.sent; k++)
			printf("%s0x%04X", k ? "," : "", (unsigned)cont.words[k]);
		printf("%s\n", cont.sent ? "" : "none");
	}
	if (opt.level == LEVEL_READ && init_r == 0) {
		for (k = 0; k < opt.n_channels; k++) {
			printf("SUMMARY channel=%u read_code=%s frames=%s",
			       opt.channels[k], sstr(rd.code_r[k], s, sizeof(s)),
			       rd.frames[k] ? "ok" : "BAD");
			if (rd.frames[k])
				printf(" answer=0x%04X nibble=%u",
				       (unsigned)rd.word[k],
				       (unsigned)rd.word[k] >> 12);
			if (!rd.code_r[k]) {
				printf(" code=0x%03X", (unsigned)rd.code[k]);
				if (opt.have_vref) {
					float v = 0.0f;

					if (!ads7953_code_to_volts(rd.code[k], opt.vref,
								   opt.range, &v))
						printf(" volts=%.6f", (double)v);
				}
			}
			printf("\n");
		}
		printf("SUMMARY distinct_channels=%u conclusive=%s",
		       (unsigned)distinct_channels(),
		       distinct_channels() >= 2 ? "yes" : "NO");
		printf(" bad_nibble=%s", sstr(rd.bad_nibble_r, s, sizeof(s)));
		printf(" spi_error=%s outputs_unchanged=%s threads=%s thread_errors=%u thread_bad=%u\n",
		       sstr(rd.eio_r, s, sizeof(s)), rd.unchanged ? "yes" : "NO",
		       rd.threads_done ? "done" : "skipped", rd.thread_errors,
		       rd.thread_bad);
	}
	printf("SUMMARY node=%s open=%s", opt.node,
	       open_r ? sstr(open_r, s, sizeof(s)) : "ok");
	if (!open_r && !cfg.err)
		printf(" mode=%u lsb_first=%u bits_per_word=%u max_speed_hz=%lu",
		       (unsigned)(cfg.mode & 3u), (unsigned)cfg.lsb,
		       (unsigned)cfg.bits, (unsigned long)cfg.speed);
	else if (!open_r)
		printf(" settings=%s", sstr(cfg.err, s, sizeof(s)));
	printf(" init=%s init_frames=%u level=%s frames_sent=%u frames_refused=%u failed=%d\n",
	       open_r ? "skipped" : sstr(init_r, s, sizeof(s)), init_frames,
	       level_names[opt.level], guard.sent, guard.refused, failures);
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
	printf("usage: %s -n node [-c | -r ch [-r ch]... [-V vref -R range]]\n"
	       "  -n node   the spidev node of the ADS7953, from the firmware:\n"
	       "            required, there is no default (e.g. /dev/spidevB.C)\n"
	       "  (none)    sends no frame: PC tests, node settings, init\n"
	       "  -c        also SENDS %d continue frames (0x0000)\n"
	       "  -r ch     also SENDS the frames that read channel ch (0 to 15)\n"
	       "            in manual mode; repeat, up to %d: at least two distinct\n"
	       "            channels, or the run is inconclusive\n"
	       "  -V vref   with -r: the reference, in V, to show volts\n"
	       "  -R range  with -r and -V: 1 (0 to vref) or 2 (0 to 2 x vref)\n",
	       argv0, CONTINUE_FRAMES, ADS7953_CHANNELS);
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

static int parse(int argc, char **argv)
{
	unsigned v;
	double d;
	char *end;
	int c, cont_opt = 0, have_range = 0;

	while ((c = getopt(argc, argv, "n:cr:V:R:")) != -1) {
		switch (c) {
		case 'n':
			if (opt.node || !*optarg)
				return -1;
			opt.node = optarg;
			break;
		case 'c':
			cont_opt = 1;
			break;
		case 'r':
			if (parse_uint(optarg, ADS7953_CHANNELS - 1, &v) ||
			    opt.n_channels == ADS7953_CHANNELS)
				return -1;
			opt.channels[opt.n_channels++] = v;
			break;
		case 'V':
			d = strtod(optarg, &end);
			if (*end || end == optarg || !(d > 0.0 && d < 6.0))
				return -1;
			opt.vref = (float)d;
			opt.have_vref = 1;
			break;
		case 'R':
			if (parse_uint(optarg, 2, &v) || v == 0)
				return -1;
			opt.range = v;
			have_range = 1;
			break;
		default:
			return -1;
		}
	}
	if (optind != argc || (cont_opt && opt.n_channels))
		return -1;
	if (opt.have_vref != have_range || (opt.have_vref && !opt.n_channels))
		return -1;
	opt.level = cont_opt ? LEVEL_CONTINUE :
		    opt.n_channels ? LEVEL_READ : LEVEL_NONE;
	return 0;
}

/* Descriptor 0 on /dev/null: see test/test_ads7953.c. */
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
	size_t k;
	int r, f0, null_ok, open_r;

	setvbuf(stdout, NULL, _IOLBF, 0);
	null_ok = stdin_to_null() == 0;
	printf("ads7953_check %s (spi %s)\n", ads7953_version(), spi_version());
	if (parse(argc, argv)) {
		usage(argv[0]);
		printf("\nRESULT: FAIL (bad options)\n");
		return 1;
	}
	if (!opt.node) {
		usage(argv[0]);
		printf("\nthe node is required: -n /dev/spidevB.C, the one the firmware uses for the ADS7953 on this board\n");
		printf("\nRESULT: FAIL (bad options: no -n node)\n");
		return 1;
	}
	printf("options: node %s, level %s (%s)", opt.node,
	       level_names[opt.level],
	       opt.level == LEVEL_NONE ? "no frame at all" :
	       opt.level == LEVEL_CONTINUE ? "SENDS continue frames 0x0000" :
	       "SENDS manual frames: changes the selected channel");
	for (k = 0; k < opt.n_channels; k++)
		printf("%s%u", k ? "," : ", channels ", opt.channels[k]);
	if (opt.have_vref)
		printf(", vref %.4f V, range %u", (double)opt.vref, opt.range);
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
	node_part();
	if (!stop)
		init_part();
	if (!stop && init_r == 0 && opt.level != LEVEL_NONE) {
		if (!cfg_fits(&cfg)) {
			check("node in mode 0, MSB first, before any frame", 0);
		} else if (opt.level == LEVEL_CONTINUE) {
			continue_part();
		} else {
			read_part();
		}
	}
	check("frames only where the level allows them",
	      !aborted && (opt.level != LEVEL_NONE || guard.sent == 0));

	guard_set(G_NONE);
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
	if (!failures && opt.level == LEVEL_READ && distinct_channels() < 2) {
		printf("\nRESULT: FAIL (inconclusive: one distinct channel, which a stuck data line also passes; 0 failed, %u frames sent)\n",
		       guard.sent);
		return 1;
	}
	printf("\nRESULT: %s (%d failed, level %s, %u frames sent)\n",
	       failures ? "FAIL" : "PASS", failures, level_names[opt.level],
	       guard.sent);
	return failures ? 1 : 0;
}
