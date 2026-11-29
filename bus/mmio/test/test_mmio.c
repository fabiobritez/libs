/*
 * test_mmio - PC tests of the mmio library, on a temporary file.
 *
 * A mapped file is real memory, not a model of the FPGA: these tests cover
 * the window limits, byte order, the mapping itself and the locking. The
 * board program (board/mmio_check.c) includes this file with MMIO_CHECK
 * defined and runs the same tests on the board.
 *
 * Exit status: 0 if every check passed, 1 otherwise.
 */
#define _FILE_OFFSET_BITS 64
/* realpath() is XSI in glibc 2.19. */
#define _XOPEN_SOURCE 700

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/types.h>

#include "mmio.h"

#define SENTINEL 0xa5a5a5a5u
#define THREADS 8
#define THREAD_ROUNDS 20000
/* A sparse file this big puts windows at the bridge and at the top of 4 GB. */
#define HIGH_FILE_SIZE 0x100000000ULL
#define BRIDGE_BASE 0xFF200000UL
#define BRIDGE_SIZE 0x200000UL
#define TOP_BASE 0xFFFFF000UL
/* Generous: a locking bug must give FAIL, not hang the build. */
#define TIMEOUT_S 120

static int failures;
static size_t page;

/* --- output ------------------------------------------------------------- */

static void check(const char *name, int ok)
{
	printf("  %-56s %s\n", name, ok ? "ok" : "FAIL");
	if (!ok)
		failures++;
}

static const struct {
	int code;
	const char *name;
} errno_names[] = {
	{ EINVAL, "EINVAL" }, { ENOENT, "ENOENT" }, { EACCES, "EACCES" },
	{ EPERM, "EPERM" }, { EISDIR, "EISDIR" }, { ENODEV, "ENODEV" },
	{ EBUSY, "EBUSY" }, { ENOMEM, "ENOMEM" }, { EOVERFLOW, "EOVERFLOW" },
	{ EFBIG, "EFBIG" }, { ENOSPC, "ENOSPC" }, { ENXIO, "ENXIO" },
	{ EIO, "EIO" }, { EROFS, "EROFS" },
};

/* "0", or "-EINVAL (22)" */
static const char *rstr(int r, char *buf, size_t size)
{
	size_t i;
	const char *name = "E?";

	if (r >= 0) {
		snprintf(buf, size, "%d", r);
		return buf;
	}
	for (i = 0; i < sizeof(errno_names) / sizeof(errno_names[0]); i++)
		if (errno_names[i].code == -r)
			name = errno_names[i].name;
	snprintf(buf, size, "-%s (%d)", name, -r);
	return buf;
}

/* --- helpers ------------------------------------------------------------ */

struct tfile {
	char path[256];
	int fd;
};

/* A file of the given size, filled with a known pattern up to fill bytes. */
static int tfile_create(struct tfile *t, const char *dir, off_t size,
			size_t fill)
{
	uint8_t buf[256];
	size_t i, n;
	off_t pos;

	snprintf(t->path, sizeof(t->path), "%s/mmio_test.XXXXXX", dir);
	t->fd = mkstemp(t->path);
	if (t->fd < 0)
		return -errno;
	if (ftruncate(t->fd, size)) {
		int r = -errno;

		close(t->fd);
		unlink(t->path);
		return r;
	}
	for (pos = 0; (size_t)pos < fill; pos += (off_t)n) {
		n = fill - (size_t)pos < sizeof(buf) ? fill - (size_t)pos :
						       sizeof(buf);
		for (i = 0; i < n; i++)
			buf[i] = (uint8_t)((size_t)pos + i * 7 + ((size_t)pos >> 8));
		if (pwrite(t->fd, buf, n, pos) != (ssize_t)n) {
			close(t->fd);
			unlink(t->path);
			return -EIO;
		}
	}
	return 0;
}

static void tfile_remove(struct tfile *t)
{
	close(t->fd);
	unlink(t->path);
}

/* The 4 bytes at pos, read with read(), not through the mapping. */
static int bytes_at(const struct tfile *t, off_t pos, uint8_t b[4])
{
	return pread(t->fd, b, 4, pos) == 4 ? 0 : -1;
}

/* Little-endian value of the 4 bytes at pos, or SENTINEL if unreadable. */
static uint32_t le_at(const struct tfile *t, off_t pos)
{
	uint8_t b[4];

	if (bytes_at(t, pos, b))
		return SENTINEL;
	return (uint32_t)b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 |
	       (uint32_t)b[3] << 24;
}

static int bytes_are(const struct tfile *t, off_t pos, uint8_t b0, uint8_t b1,
		     uint8_t b2, uint8_t b3)
{
	uint8_t b[4];

	return !bytes_at(t, pos, b) && b[0] == b0 && b[1] == b1 &&
	       b[2] == b2 && b[3] == b3;
}

/*
 * Bytes this process has mapped from path, from /proc/self/maps; -1 if it
 * cannot be read.
 */
static long mapped_bytes(const char *path)
{
	FILE *f = fopen("/proc/self/maps", "r");
	char line[512], *p;
	unsigned long lo, hi;
	long total = 0;
	int n;

	if (!f)
		return -1;
	while (fgets(line, sizeof(line), f)) {
		n = 0;
		if (sscanf(line, "%lx-%lx %*s %*s %*s %*s %n", &lo, &hi, &n) < 2 ||
		    !n)
			continue;
		p = line + n;
		p[strcspn(p, "\n")] = 0;
		if (strcmp(p, path) == 0)
			total += (long)(hi - lo);
	}
	fclose(f);
	return total;
}

/* The lowest free descriptor: equal before and after means nothing leaked. */
static int next_fd(void)
{
	int fd = open("/dev/null", O_RDONLY);

	if (fd >= 0)
		close(fd);
	return fd;
}

static void sleep_ms(long ms)
{
	struct timespec ts;

	ts.tv_sec = ms / 1000;
	ts.tv_nsec = (ms % 1000) * 1000000L;
	while (nanosleep(&ts, &ts) && errno == EINTR)
		;
}

/* --- tests -------------------------------------------------------------- */

static void test_open_errors(const char *dir)
{
	struct mmio *const mark = (struct mmio *)&failures;
	struct mmio *w = mark;
	struct tfile t;
	char buf[32];
	int fd0, r, all;

	printf("\nOpen errors\n");
	fd0 = next_fd();

	all = mmio_open(NULL, 0, 4, &w) == -EINVAL &&
	      mmio_open("/dev/null", 0, 4, NULL) == -EINVAL;
	check("NULL path or output gives -EINVAL", all);
	all = mmio_open("/dev/null", 0, 0, &w) == -EINVAL &&
	      mmio_open("/dev/null", 0, 2, &w) == -EINVAL &&
	      mmio_open("/dev/null", 0, 6, &w) == -EINVAL &&
	      mmio_open("/dev/null", 2, 4, &w) == -EINVAL &&
	      mmio_open("/dev/null", 0x1001, 4, &w) == -EINVAL;
	check("size 0, size or base not a multiple of 4: -EINVAL", all);
	all = mmio_open("/dev/null", ULONG_MAX - 3, 8, &w) == -EINVAL &&
	      mmio_open("/dev/null", 4, SIZE_MAX - 3, &w) == -EINVAL &&
	      mmio_open("/dev/null", ULONG_MAX - 7, SIZE_MAX - 3, &w) == -EINVAL;
	check("base + size past the top of memory: -EINVAL", all);
	check("size whose whole pages do not fit in size_t: -EINVAL",
	      mmio_open("/dev/null", 0, SIZE_MAX - 3, &w) == -EINVAL);
#if ULONG_MAX > 0xffffffffUL
	check("base beyond the range of off_t: -EINVAL",
	      mmio_open("/dev/null", 0x8000000000000000UL, 4, &w) == -EINVAL);
#endif

	r = mmio_open("/does/not/exist", 0, 4, &w);
	printf("  missing path: %s\n", rstr(r, buf, sizeof(buf)));
	check("missing path gives -ENOENT", r == -ENOENT);
	r = mmio_open("/", 0, 4, &w);
	check("a directory gives -EISDIR", r == -EISDIR);
	r = mmio_open("/dev/null", 0, 4, &w);
	printf("  /dev/null: %s\n", rstr(r, buf, sizeof(buf)));
	check("/dev/null (no mmap) gives -ENODEV, after a good open()",
	      r == -ENODEV);

	r = tfile_create(&t, dir, (off_t)page, 0);
	if (r == 0) {
		fchmod(t.fd, 0444);
		r = mmio_open(t.path, 0, 4, &w);
		if (geteuid() == 0) {
			printf("  read-only file: running as root, %s (not checked)\n",
			       rstr(r, buf, sizeof(buf)));
			if (r == 0)
				mmio_close(w);
			w = mark;
		} else {
			check("a read-only file gives -EACCES", r == -EACCES);
		}
		tfile_remove(&t);
	} else {
		check("create a file", 0);
	}
	check("failed opens leave the output unchanged", w == mark);
	check("failed opens leave no descriptor open", next_fd() == fd0);
}

static void test_null(void)
{
	uint32_t v = SENTINEL;
	int all;

	printf("\nNULL handle\n");
	all = mmio_close(NULL) == -EINVAL && mmio_lock(NULL) == -EINVAL &&
	      mmio_unlock(NULL) == -EINVAL &&
	      mmio_read32(NULL, 0, &v) == -EINVAL &&
	      mmio_write32(NULL, 0, 1) == -EINVAL &&
	      mmio_update32(NULL, 0, 1, 1) == -EINVAL;
	check("every function gives -EINVAL for a NULL window", all);
	check("... and leaves its output unchanged", v == SENTINEL);
}

static void test_access(const char *dir)
{
	static const size_t bad[] = { 1, 2, 3, 0, 0, 0, 0 };
	size_t offs[sizeof(bad) / sizeof(bad[0])];
	struct mmio *w = NULL;
	struct tfile t;
	uint8_t *before, *after;
	size_t size = 2 * page, i;
	uint32_t v, old;
	int r, all;
	long m;

	printf("\nRead, write, update (window of 2 pages at 0)\n");
	before = malloc(size);
	after = malloc(size);
	r = tfile_create(&t, dir, (off_t)size, size);
	if (r || !before || !after) {
		check("create a file", 0);
		free(before);
		free(after);
		return;
	}
	r = mmio_open(t.path, 0, size, &w);
	check("open", r == 0);
	if (r) {
		tfile_remove(&t);
		free(before);
		free(after);
		return;
	}
	m = mapped_bytes(t.path);
	if (m >= 0)
		check("maps exactly the window's pages", m == (long)size);

	v = SENTINEL;
	r = mmio_read32(w, 0, &v);
	check("read32 at 0 gives the file's bytes, little-endian",
	      r == 0 && v == le_at(&t, 0));
	r = mmio_read32(w, size - 4, &v);
	check("read32 at the last offset", r == 0 && v == le_at(&t, (off_t)size - 4));

	r = mmio_write32(w, 4, 0x11223344u);
	check("write32 0x11223344 writes 44 33 22 11 (read())",
	      r == 0 && bytes_are(&t, 4, 0x44, 0x33, 0x22, 0x11));
	r = mmio_read32(w, 4, &v);
	check("read32 reads it back", r == 0 && v == 0x11223344u);
	r = mmio_write32(w, size - 4, 0xdeadbeefu);
	check("write32 at the last offset",
	      r == 0 && le_at(&t, (off_t)size - 4) == 0xdeadbeefu);

	mmio_write32(w, 8, 0x12345678u);
	r = mmio_update32(w, 8, 0x00ff00f0u, 0xabcdef01u);
	check("update32 changes only the bits of mask",
	      r == 0 && le_at(&t, 8) == 0x12cd5608u);
	r = mmio_update32(w, 8, 0, 0xffffffffu);
	check("update32 with mask 0 leaves the value",
	      r == 0 && le_at(&t, 8) == 0x12cd5608u);
	r = mmio_update32(w, 8, 0xffffffffu, 0x0badf00du);
	check("update32 with mask ~0 writes val",
	      r == 0 && le_at(&t, 8) == 0x0badf00du);

	/* Offsets outside the window: memory and outputs must not change. */
	for (i = 0; i < sizeof(bad) / sizeof(bad[0]); i++)
		offs[i] = bad[i];
	offs[3] = size;
	offs[4] = size + 4;
	offs[5] = SIZE_MAX & ~(size_t)3;
	offs[6] = SIZE_MAX;
	if (pread(t.fd, before, size, 0) != (ssize_t)size)
		check("read the file", 0);
	all = 1;
	v = SENTINEL;
	for (i = 0; i < sizeof(offs) / sizeof(offs[0]); i++) {
		if (mmio_read32(w, offs[i], &v) != -EINVAL ||
		    mmio_write32(w, offs[i], 0) != -EINVAL ||
		    mmio_update32(w, offs[i], ~0u, 0) != -EINVAL)
			all = 0;
	}
	check("unaligned or outside offsets give -EINVAL", all);
	check("... read32 leaves its output unchanged", v == SENTINEL);
	all = pread(t.fd, after, size, 0) == (ssize_t)size &&
	      memcmp(before, after, size) == 0;
	check("... and no byte of the file changed", all);
	check("read32 with a NULL output gives -EINVAL",
	      mmio_read32(w, 0, NULL) == -EINVAL);

	old = le_at(&t, 12);
	mmio_lock(w);
	r = mmio_read32(w, 12, &v);
	mmio_unlock(w);
	check("read32 with the window already held", r == 0 && v == old);

	check("close", mmio_close(w) == 0);
	m = mapped_bytes(t.path);
	if (m >= 0)
		check("nothing left mapped after close", m == 0);
	tfile_remove(&t);
	free(before);
	free(after);
}

/* A window at an unaligned base and one across several pages. */
static void test_layout(const char *dir)
{
	struct mmio *w = NULL;
	struct tfile t;
	off_t base;
	size_t size;
	uint32_t v;
	int r;
	long m;

	printf("\nWindow placement\n");
	r = tfile_create(&t, dir, (off_t)(4 * page), 4 * page);
	if (r) {
		check("create a file", 0);
		return;
	}

	base = (off_t)page + 0x10;
	r = mmio_open(t.path, (unsigned long)base, 16, &w);
	check("open 16 bytes at page + 0x10 (base not page-aligned)", r == 0);
	if (r == 0) {
		m = mapped_bytes(t.path);
		if (m >= 0)
			check("... maps one page", m == (long)page);
		r = mmio_read32(w, 0, &v);
		check("offset 0 is base, not the page start",
		      r == 0 && v == le_at(&t, base));
		r = mmio_write32(w, 12, 0xcafe0001u);
		check("write32 at 12 lands at base + 12",
		      r == 0 && le_at(&t, base + 12) == 0xcafe0001u);
		check("offset 16 is outside: -EINVAL",
		      mmio_read32(w, 16, &v) == -EINVAL);
		check("close", mmio_close(w) == 0);
	}

	/* From 8 bytes before a page to 8 bytes into the third one after. */
	base = (off_t)page - 8;
	size = 2 * page + 16;
	r = mmio_open(t.path, (unsigned long)base, size, &w);
	check("open 2 pages + 16 bytes at page - 8", r == 0);
	if (r == 0) {
		m = mapped_bytes(t.path);
		if (m >= 0)
			check("... maps four pages", m == (long)(4 * page));
		r = mmio_write32(w, 4, 0x01020304u) ||
		    mmio_write32(w, 8, 0x05060708u) ||
		    mmio_write32(w, page + 8, 0x090a0b0cu) ||
		    mmio_write32(w, size - 4, 0x0d0e0f10u);
		check("write32 on every page of the window",
		      !r && le_at(&t, base + 4) == 0x01020304u &&
		      le_at(&t, base + 8) == 0x05060708u &&
		      le_at(&t, base + (off_t)page + 8) == 0x090a0b0cu &&
		      le_at(&t, base + (off_t)size - 4) == 0x0d0e0f10u);
		r = mmio_read32(w, page + 8, &v);
		check("read32 on the middle page", r == 0 && v == 0x090a0b0cu);
		check("close", mmio_close(w) == 0);
	}
	tfile_remove(&t);
}

/* Offsets above 2 GB: they need a 64-bit off_t on 32-bit ARM. */
static void test_high(const char *dir)
{
	struct mmio *w = NULL;
	struct tfile t;
	uint32_t v;
	char buf[32];
	int r;
	long m;

	printf("\nHigh base (sparse file of 4 GB)\n");
	r = tfile_create(&t, dir, (off_t)HIGH_FILE_SIZE, 0);
	if (r) {
		printf("  create a sparse file of 4 GB in %s: %s\n", dir,
		       rstr(r, buf, sizeof(buf)));
		check("create a sparse file of 4 GB", 0);
		return;
	}

	r = mmio_open(t.path, BRIDGE_BASE, BRIDGE_SIZE, &w);
	printf("  open 0x%08lX, 0x%lX bytes: %s\n", BRIDGE_BASE, BRIDGE_SIZE,
	       rstr(r, buf, sizeof(buf)));
	check("open at 0xFF200000 (above a signed 32-bit off_t)", r == 0);
	if (r == 0) {
		m = mapped_bytes(t.path);
		if (m >= 0)
			check("... maps 2 MB, not more", m == (long)BRIDGE_SIZE);
		r = mmio_write32(w, 0, 0x600df00du) ||
		    mmio_write32(w, BRIDGE_SIZE - 4, 0x5eed5eedu);
		check("write32 lands at 0xFF200000 and 0xFF3FFFFC (read())",
		      !r && le_at(&t, (off_t)BRIDGE_BASE) == 0x600df00du &&
		      le_at(&t, (off_t)(BRIDGE_BASE + BRIDGE_SIZE - 4)) ==
			      0x5eed5eedu);
		r = mmio_read32(w, BRIDGE_SIZE - 4, &v);
		check("read32 reads it back", r == 0 && v == 0x5eed5eedu);
		check("close", mmio_close(w) == 0);
	}

	r = mmio_open(t.path, BRIDGE_BASE + 0x10, 16, &w);
	check("open 16 bytes at 0xFF200010", r == 0);
	if (r == 0) {
		r = mmio_write32(w, 4, 0x13579bdfu);
		check("write32 at 4 lands at 0xFF200014",
		      r == 0 && le_at(&t, (off_t)(BRIDGE_BASE + 0x14)) ==
					0x13579bdfu);
		check("close", mmio_close(w) == 0);
	}

	r = mmio_open(t.path, TOP_BASE, 0x1000, &w);
	check("open the last 4 KB below 4 GB (window ends at the top)", r == 0);
	if (r == 0) {
		r = mmio_write32(w, 0xffc, 0x7e7e7e7eu);
		check("write32 at 0xFFFFFFFC",
		      r == 0 && le_at(&t, (off_t)0xfffffffcUL) == 0x7e7e7e7eu);
		check("close", mmio_close(w) == 0);
	}
	tfile_remove(&t);
}

static void *unlock_thread(void *arg)
{
	return (void *)(intptr_t)mmio_unlock(arg);
}

#define OP_READ 0
#define OP_WRITE 1
#define OP_UPDATE 2

/* One access from another thread, which says when it starts and ends. */
struct waiter {
	struct mmio *win;
	int op;
	pthread_mutex_t m;	/* guards started, done and result */
	pthread_cond_t cv;
	int started, done, result;
	uint32_t val;
};

static void *waiter_fn(void *arg)
{
	struct waiter *wt = arg;
	int r;

	pthread_mutex_lock(&wt->m);
	wt->started = 1;
	pthread_cond_signal(&wt->cv);
	pthread_mutex_unlock(&wt->m);

	if (wt->op == OP_READ)
		r = mmio_read32(wt->win, 0, &wt->val);
	else if (wt->op == OP_WRITE)
		r = mmio_write32(wt->win, 0, 0x0000beefu);
	else
		r = mmio_update32(wt->win, 0, 0xffff0000u, 0xbeef0000u);

	pthread_mutex_lock(&wt->m);
	wt->done = 1;
	wt->result = r;
	pthread_mutex_unlock(&wt->m);
	return NULL;
}

/*
 * The access must not finish while this thread holds the window, and must
 * finish once it lets go.
 */
static void test_wait(struct mmio *w, const struct tfile *t, int op,
		      const char *name)
{
	struct waiter wt;
	pthread_t th;
	int done_held, r;
	uint32_t want;

	mmio_write32(w, 0, 0x00001234u);
	memset(&wt, 0, sizeof(wt));
	wt.win = w;
	wt.op = op;
	wt.val = SENTINEL;
	pthread_mutex_init(&wt.m, NULL);
	pthread_cond_init(&wt.cv, NULL);

	mmio_lock(w);
	if (pthread_create(&th, NULL, waiter_fn, &wt)) {
		mmio_unlock(w);
		check("start a thread", 0);
		return;
	}
	pthread_mutex_lock(&wt.m);
	while (!wt.started)
		pthread_cond_wait(&wt.cv, &wt.m);
	pthread_mutex_unlock(&wt.m);
	sleep_ms(50);
	pthread_mutex_lock(&wt.m);
	done_held = wt.done;
	pthread_mutex_unlock(&wt.m);
	mmio_unlock(w);
	pthread_join(th, NULL);

	want = op == OP_READ ? 0x00001234u :
	       op == OP_WRITE ? 0x0000beefu : 0xbeef1234u;
	r = wt.result == 0 && le_at(t, 0) == want &&
	    (op != OP_READ || wt.val == 0x00001234u);
	printf("  %s from another thread: %s while held, %s after unlock\n",
	       op == OP_READ ? "read32" : op == OP_WRITE ? "write32" : "update32",
	       done_held ? "FINISHED" : "waiting",
	       r ? "done" : "WRONG");
	check(name, !done_held && r);
	pthread_cond_destroy(&wt.cv);
	pthread_mutex_destroy(&wt.m);
}

struct worker {
	struct mmio *win;
	unsigned bit;
	int errors, wrong;
};

/* Sets and clears its own bit; any lost update shows up as a wrong bit. */
static void *worker_fn(void *arg)
{
	struct worker *wk = arg;
	uint32_t mask = 1u << wk->bit, v;
	int i;

	for (i = 0; i < THREAD_ROUNDS; i++) {
		if (mmio_update32(wk->win, 4, mask, mask) ||
		    mmio_read32(wk->win, 4, &v)) {
			wk->errors++;
			continue;
		}
		if (!(v & mask))
			wk->wrong++;
		if (mmio_update32(wk->win, 4, mask, 0) ||
		    mmio_read32(wk->win, 4, &v)) {
			wk->errors++;
			continue;
		}
		if (v & mask)
			wk->wrong++;
	}
	if (mmio_update32(wk->win, 4, mask, mask))
		wk->errors++;
	return NULL;
}

static void test_threads(const char *dir)
{
	struct mmio *w = NULL;
	struct tfile t;
	struct worker wk[THREADS];
	pthread_t th[THREADS];
	struct timespec t0, t1;
	uint32_t v;
	int r, i, all, started = 0, errors = 0, wrong = 0;

	printf("\nLocking and threads\n");
	if (tfile_create(&t, dir, (off_t)page, 0)) {
		check("create a file", 0);
		return;
	}
	r = mmio_open(t.path, 0, 16, &w);
	check("open", r == 0);
	if (r) {
		tfile_remove(&t);
		return;
	}

	all = mmio_lock(w) == 0 && mmio_lock(w) == 0 && mmio_unlock(w) == 0 &&
	      mmio_unlock(w) == 0;
	check("lock twice, unlock twice (recursive)", all);
	check("unlock without lock gives -EPERM", mmio_unlock(w) == -EPERM);

	mmio_lock(w);
	if (pthread_create(&th[0], NULL, unlock_thread, w) == 0) {
		void *res;

		pthread_join(th[0], &res);
		check("unlock from another thread gives -EPERM",
		      (intptr_t)res == -EPERM);
	} else {
		check("start a thread", 0);
	}
	/* Only a debugging aid (see mmio.h), but deterministic here. */
	check("close while this thread holds it gives -EBUSY",
	      mmio_close(w) == -EBUSY);
	check("... and the window still works", mmio_read32(w, 0, &v) == 0);
	mmio_unlock(w);

	test_wait(w, &t, OP_READ, "read32 waits for mmio_unlock");
	test_wait(w, &t, OP_WRITE, "write32 waits for mmio_unlock");
	test_wait(w, &t, OP_UPDATE, "update32 waits for mmio_unlock");

	/* Bits 24-31 belong to nobody and must survive. */
	mmio_write32(w, 4, 0xa5000000u);
	clock_gettime(CLOCK_MONOTONIC, &t0);
	for (i = 0; i < THREADS; i++) {
		wk[i].win = w;
		wk[i].bit = (unsigned)i;
		wk[i].errors = wk[i].wrong = 0;
		if (pthread_create(&th[i], NULL, worker_fn, &wk[i]))
			break;
		started++;
	}
	for (i = 0; i < started; i++) {
		pthread_join(th[i], NULL);
		errors += wk[i].errors;
		wrong += wk[i].wrong;
	}
	clock_gettime(CLOCK_MONOTONIC, &t1);
	printf("  %d threads x %d set/clear rounds on one register: %ld ms\n",
	       started, THREAD_ROUNDS,
	       (long)(t1.tv_sec - t0.tv_sec) * 1000L +
		       (t1.tv_nsec - t0.tv_nsec) / 1000000L);
	check("threads: all started", started == THREADS);
	check("threads: no error", errors == 0);
	check("threads: every thread always saw its own bit right", wrong == 0);
	v = SENTINEL;
	mmio_read32(w, 4, &v);
	printf("  final register 0x%08X (expected 0xA50000FF)\n", v);
	check("threads: no update lost (every bit set, others kept)",
	      v == (0xa5000000u | ((1u << THREADS) - 1)));

	check("close", mmio_close(w) == 0);
	tfile_remove(&t);
}

static void on_alarm(int sig)
{
	static const char msg[] = "\nRESULT: FAIL (timeout: a test hung)\n";
	ssize_t n;

	(void)sig;
	n = write(STDOUT_FILENO, msg, sizeof(msg) - 1);
	(void)n;
	_exit(1);
}

/* Ends the program with FAIL if the tests take more than TIMEOUT_S. */
static void timeout_on(void)
{
	signal(SIGALRM, on_alarm);
	alarm(TIMEOUT_S);
}

static void timeout_off(void)
{
	alarm(0);
	signal(SIGALRM, SIG_DFL);
}

/*
 * Every file test; dir is where the temporary files go. It is resolved
 * first: /proc/self/maps shows the resolved path.
 */
static int file_tests(const char *dir)
{
	char want[32];
	char *real = realpath(dir, NULL);
	long ps = sysconf(_SC_PAGESIZE);

	if (real)
		dir = real;
	page = ps > 0 ? (size_t)ps : 4096;
	printf("temporary files in %s, page size %lu\n", dir,
	       (unsigned long)page);

	printf("\nVersion\n");
	snprintf(want, sizeof(want), "%d.%d.%d+", MMIO_VERSION_MAJOR,
		 MMIO_VERSION_MINOR, MMIO_VERSION_PATCH);
	check("mmio_version() matches the header",
	      strncmp(mmio_version(), want, strlen(want)) == 0);

	test_open_errors(dir);
	test_null();
	test_access(dir);
	test_layout(dir);
	test_high(dir);
	test_threads(dir);
	free(real);
	return failures;
}

#ifndef MMIO_CHECK
int main(void)
{
	const char *dir = getenv("TMPDIR");

	setvbuf(stdout, NULL, _IOLBF, 0);
	printf("test_mmio %s\n", mmio_version());
	timeout_on();
	file_tests(dir && *dir ? dir : "/tmp");
	timeout_off();
	printf("\nRESULT: %s (%d failed)\n", failures ? "FAIL" : "PASS", failures);
	return failures ? 1 : 0;
}
#endif
