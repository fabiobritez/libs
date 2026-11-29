/*
 * mmio - 32-bit registers mapped from a file, normally /dev/mem.
 *
 * Every function returns 0 or -errno. An error from the kernel reaches the
 * caller unchanged, and on error no output is written.
 *
 * A window is the only protection against touching an address without a
 * component, which on the FPGA bridge can hang the SoC: open one window per
 * component, of its exact size, and every offset outside it is refused.
 */
#ifndef DRIVERS_MMIO_H
#define DRIVERS_MMIO_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MMIO_VERSION_MAJOR 0
#define MMIO_VERSION_MINOR 1
#define MMIO_VERSION_PATCH 0

/* One mapped window. Opaque: only mmio_open creates it. */
struct mmio;

/* "MAJOR.MINOR.PATCH+<commit>" */
const char *mmio_version(void);

/*
 * Maps [base, base + size) of the file at path ("/dev/mem"), and only the
 * pages that range touches. base and size are multiples of 4, size is not
 * 0, and the range must not wrap around: otherwise -EINVAL. base need not
 * be page-aligned. Opening maps but never reads or writes a register.
 */
int mmio_open(const char *path, unsigned long base, size_t size,
	      struct mmio **out);

/*
 * Unmaps and frees the window. Like close(2), the caller guarantees that no
 * other thread uses the window, during the call or after it. As a debugging
 * aid only, a window still held gives -EBUSY and stays valid: that catches
 * some mistakes, it is not a protection.
 */
int mmio_close(struct mmio *win);

/*
 * Holds the window for a sequence. The mutex is recursive: every function
 * of this library works with the window held. mmio_unlock gives -EPERM if
 * the calling thread does not hold the window. A window is not used in the
 * child after fork().
 */
int mmio_lock(struct mmio *win);
int mmio_unlock(struct mmio *win);

/*
 * One 32-bit access each. offset is relative to base, a multiple of 4 and
 * inside the window; otherwise -EINVAL without touching memory.
 */
int mmio_read32(struct mmio *win, size_t offset, uint32_t *val);
int mmio_write32(struct mmio *win, size_t offset, uint32_t val);

/*
 * Read-modify-write with the window held: one read, then one write of
 * (old & ~mask) | (val & mask), even when the value does not change.
 */
int mmio_update32(struct mmio *win, size_t offset, uint32_t mask,
		  uint32_t val);

#ifdef __cplusplus
}
#endif

#endif
