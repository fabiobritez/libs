/*
 * 0xFF200000 does not fit in a signed 32-bit off_t: with 64-bit off_t,
 * glibc maps mmap() to mmap64(), which passes the offset in pages (mmap2).
 */
#define _FILE_OFFSET_BITS 64
#define _POSIX_C_SOURCE 200809L

#include "mmio.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/types.h>

#ifndef BUILD_COMMIT
#define BUILD_COMMIT "unknown"
#endif

#define STR_(x) #x
#define STR(x) STR_(x)

/* Fails to build if _FILE_OFFSET_BITS did not take effect. */
typedef char off_t_is_64_bits[sizeof(off_t) == 8 ? 1 : -1];

struct mmio {
	pthread_mutex_t mutex;
	/* Fixed at open. */
	volatile uint32_t *regs;	/* base of the window */
	size_t size;
	void *map;		/* the whole pages around the window */
	size_t map_len;
};

const char *mmio_version(void)
{
	return STR(MMIO_VERSION_MAJOR) "." STR(MMIO_VERSION_MINOR) "."
	       STR(MMIO_VERSION_PATCH) "+" BUILD_COMMIT;
}

static int take(struct mmio *win)
{
	return -pthread_mutex_lock(&win->mutex);
}

static void release(struct mmio *win)
{
	pthread_mutex_unlock(&win->mutex);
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

int mmio_open(const char *path, unsigned long base, size_t size,
	      struct mmio **out)
{
	struct mmio *win;
	unsigned long page, delta;
	size_t len;
	long ps;
	void *map;
	int fd, r;

	if (!path || !out || !size || base % 4 || size % 4)
		return -EINVAL;
	/* The last byte, not the end: a window may end at the top of memory. */
	if (size - 1 > ULONG_MAX - base)
		return -EINVAL;

	ps = sysconf(_SC_PAGESIZE);
	if (ps <= 0)
		return -EINVAL;
	page = (unsigned long)ps;
	delta = base % page;
	if (size > SIZE_MAX - delta - (page - 1))
		return -EINVAL;
	len = (delta + size + page - 1) / page * page;
	if ((uint64_t)(base - delta) > (uint64_t)INT64_MAX - len)
		return -EINVAL;

	/*
	 * O_SYNC: without it /dev/mem maps RAM cached. Addresses that are not
	 * RAM, like the FPGA bridge, are mapped uncached either way.
	 */
	fd = open(path, O_RDWR | O_SYNC | O_CLOEXEC);
	if (fd < 0)
		return -errno;
	map = mmap(NULL, len, PROT_READ | PROT_WRITE, MAP_SHARED, fd,
		   (off_t)(base - delta));
	r = map == MAP_FAILED ? -errno : 0;
	/* The mapping keeps its own reference to the file. */
	close(fd);
	if (r)
		return r;

	win = calloc(1, sizeof(*win));
	if (!win) {
		r = -ENOMEM;
		goto fail_map;
	}
	r = init_mutex(&win->mutex);
	if (r)
		goto fail_win;
	win->regs = (volatile uint32_t *)((char *)map + delta);
	win->size = size;
	win->map = map;
	win->map_len = len;

	*out = win;
	return 0;

fail_win:
	free(win);
fail_map:
	munmap(map, len);
	return r;
}

int mmio_close(struct mmio *win)
{
	int r;

	if (!win)
		return -EINVAL;

	/*
	 * A debugging aid, not a protection: glibc refuses to destroy a held
	 * mutex, so a window still held gives -EBUSY and stays mapped.
	 */
	r = pthread_mutex_destroy(&win->mutex);
	if (r)
		return -r;
	r = munmap(win->map, win->map_len) ? -errno : 0;
	free(win);
	return r;
}

int mmio_lock(struct mmio *win)
{
	if (!win)
		return -EINVAL;
	return take(win);
}

int mmio_unlock(struct mmio *win)
{
	if (!win)
		return -EINVAL;
	/* glibc gives EPERM for a recursive mutex this thread does not hold. */
	return -pthread_mutex_unlock(&win->mutex);
}

/* Whether offset is one of the window's registers. */
static int in_window(const struct mmio *win, size_t offset)
{
	return offset % 4 == 0 && offset <= win->size - 4;
}

int mmio_read32(struct mmio *win, size_t offset, uint32_t *val)
{
	volatile uint32_t *p;
	uint32_t v;
	int r;

	if (!win || !val)
		return -EINVAL;
	if (!in_window(win, offset))
		return -EINVAL;
	p = win->regs + offset / 4;
	r = take(win);
	if (r)
		return r;
	v = *p;
	release(win);
	*val = v;
	return 0;
}

int mmio_write32(struct mmio *win, size_t offset, uint32_t val)
{
	volatile uint32_t *p;
	int r;

	if (!win)
		return -EINVAL;
	if (!in_window(win, offset))
		return -EINVAL;
	p = win->regs + offset / 4;
	r = take(win);
	if (r)
		return r;
	*p = val;
	release(win);
	return 0;
}

int mmio_update32(struct mmio *win, size_t offset, uint32_t mask,
		  uint32_t val)
{
	volatile uint32_t *p;
	uint32_t old;
	int r;

	if (!win)
		return -EINVAL;
	if (!in_window(win, offset))
		return -EINVAL;
	p = win->regs + offset / 4;
	r = take(win);
	if (r)
		return r;
	old = *p;
	*p = (old & ~mask) | (val & mask);
	release(win);
	return 0;
}
