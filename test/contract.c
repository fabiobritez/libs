/*
 * contract - the device contract, checked by compiling and by running.
 *
 * Every device library implements the same register layer: the same
 * functions, parameters and descriptor fields; only the prefix changes. It
 * is a naming convention, not a shared type or library. build.sh compiles
 * this file once per device on x86_64, with -Werror -pedantic-errors, links
 * it against the library and runs it: a signature that drifted, a field of
 * another type, a flag with another value or a missing function makes the
 * build fail, and so does, when it runs, a function that does not refuse
 * NULL pointers (see refuses()).
 *
 *   -DCONTRACT_PREFIX=ltc297x  -DCONTRACT_UPPER=LTC297X
 *   -DCONTRACT_HEADER="ltc297x.h"  -DCONTRACT_BUS=i2c  [-DCONTRACT_PMBUS]
 *   [-DCONTRACT_SPI]
 *   [-DCONTRACT_REGISTERS] [-DCONTRACT_VALUES] [-DCONTRACT_BLOCK]
 *
 * The levels come from the CONTRACT file of the device, one per line:
 * "bus pmbus|i2c|spi|mmio", "registers", "values", "block" (pmbus only).
 * init is always there.
 *
 *   level      functions
 *   always     <p>_version, <p>_init(dev, bus, addr); with bus spi,
 *              <p>_init(dev, bus)
 *   registers  <p>_reg_count, _reg_at, _reg_find, _read_reg, _write_reg,
 *              _update_reg
 *   values     <p>_decode, _encode, _read_value, _write_value
 *   block      <p>_read_block
 *
 * The instance (struct <p>) has an unsigned magic, set by init; with bus
 * pmbus or i2c, also struct i2c *bus and unsigned addr; with bus spi,
 * struct spi *bus and no address (the node is the chip select). The rest
 * is the chip's, in any order. The descriptor (struct <p>_reg) has exactly
 * name, unit, code, size, pages, flags. A chip without pages takes page 0.
 *
 * Formats: FMT_RAW 0x00, FMT_SCALED 0x30, and with PMBus FMT_L11 0x10 and
 * FMT_L16 0x20. The codes 0x40 to 0xF0 of FMT_MASK are free for each
 * chip's own formats. A CONTEXT register carries the format read_value
 * converts it with; decode and encode refuse it.
 */
#include <errno.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include CONTRACT_HEADER

#define CAT_(a, b) a##b
#define CAT(a, b) CAT_(a, b)
#define FN(s) CAT(CONTRACT_PREFIX, s)
#define UP(s) CAT(CONTRACT_UPPER, s)
#define DEV struct CONTRACT_PREFIX
#define REG struct FN(_reg)
#define BUS struct CONTRACT_BUS

/* The bus handle is opaque; its header need not be included here. */
BUS;

/* Does not compile when cond is false. */
#define CONTRACT_ASSERT(name, cond) typedef char name[(cond) ? 1 : -1]

CONTRACT_ASSERT(version_macros,
		UP(_VERSION_MAJOR) >= 0 && UP(_VERSION_MINOR) >= 0 &&
		UP(_VERSION_PATCH) >= 0);

/* External linkage: the link needs every function to be defined. */
const char *(*const contract_version)(void) = FN(_version);
#ifdef CONTRACT_SPI
int (*const contract_init)(DEV *, BUS *) = FN(_init);
#else
int (*const contract_init)(DEV *, BUS *, unsigned) = FN(_init);
#endif

#ifdef CONTRACT_REGISTERS
int (*const contract_reg_count)(const DEV *) = FN(_reg_count);
const REG *(*const contract_reg_at)(const DEV *, int) = FN(_reg_at);
const REG *(*const contract_reg_find)(const DEV *, const char *) =
	FN(_reg_find);
int (*const contract_read_reg)(DEV *, const REG *, int, uint32_t *) =
	FN(_read_reg);
int (*const contract_write_reg)(DEV *, const REG *, int, uint32_t) =
	FN(_write_reg);
int (*const contract_update_reg)(DEV *, const REG *, int, uint32_t,
				 uint32_t) = FN(_update_reg);

/* The flags of every chip, with the same values. */
CONTRACT_ASSERT(flag_r, UP(_REG_R) == 0x00000001u);
CONTRACT_ASSERT(flag_w, UP(_REG_W) == 0x00000002u);
CONTRACT_ASSERT(flag_fmt_mask, UP(_REG_FMT_MASK) == 0x000000f0u);
CONTRACT_ASSERT(flag_fmt_raw, UP(_REG_FMT_RAW) == 0x00000000u);
CONTRACT_ASSERT(flag_fmt_scaled, UP(_REG_FMT_SCALED) == 0x00000030u);
CONTRACT_ASSERT(flag_signed, UP(_REG_SIGNED) == 0x00000100u);
CONTRACT_ASSERT(flag_live, UP(_REG_LIVE) == 0x00000200u);
CONTRACT_ASSERT(flag_effect, UP(_REG_EFFECT) == 0x00000400u);
CONTRACT_ASSERT(flag_danger, UP(_REG_DANGER) == 0x00000800u);
CONTRACT_ASSERT(flag_nvm, UP(_REG_NVM) == 0x00001000u);
CONTRACT_ASSERT(flag_nvm_write, UP(_REG_NVM_WRITE) == 0x00002000u);
CONTRACT_ASSERT(flag_slow, UP(_REG_SLOW) == 0x00004000u);
CONTRACT_ASSERT(flag_read_effect, UP(_REG_READ_EFFECT) == 0x00008000u);
CONTRACT_ASSERT(flag_clears, UP(_REG_CLEARS) == 0x00010000u);
CONTRACT_ASSERT(flag_context, UP(_REG_CONTEXT) == 0x00080000u);

/* The descriptor has six fields and nothing else. */
CONTRACT_ASSERT(descriptor_size,
		sizeof(REG) == 2 * sizeof(const char *) + 4 * sizeof(unsigned));
#endif

#ifdef CONTRACT_PMBUS
/* PMBus: send byte, block read, the linear formats, PAGE = 0xFF. */
CONTRACT_ASSERT(flag_send, UP(_REG_SEND) == 0x00000004u);
CONTRACT_ASSERT(flag_block, UP(_REG_BLOCK) == 0x00000008u);
CONTRACT_ASSERT(flag_fmt_l11, UP(_REG_FMT_L11) == 0x00000010u);
CONTRACT_ASSERT(flag_fmt_l16, UP(_REG_FMT_L16) == 0x00000020u);
CONTRACT_ASSERT(flag_page_all, UP(_REG_PAGE_ALL) == 0x00040000u);
#endif

#ifdef CONTRACT_VALUES
int (*const contract_decode)(const DEV *, const REG *, uint32_t, float *) =
	FN(_decode);
int (*const contract_encode)(const DEV *, const REG *, float, uint32_t *) =
	FN(_encode);
int (*const contract_read_value)(DEV *, const REG *, int, float *) =
	FN(_read_value);
int (*const contract_write_value)(DEV *, const REG *, int, float) =
	FN(_write_value);
#endif

#ifdef CONTRACT_BLOCK
int (*const contract_read_block)(DEV *, const REG *, int, uint8_t *, size_t,
				 size_t *) = FN(_read_block);
#endif

/* Each required field with its exact type: another type does not build. */
static int instance_fields(DEV *d)
{
	unsigned *magic = &d->magic;
#ifdef CONTRACT_I2C_FIELDS
	struct i2c **bus = &d->bus;
	unsigned *addr = &d->addr;

	return magic && bus && addr;
#elif defined(CONTRACT_SPI)
	struct spi **bus = &d->bus;

	return magic && bus;
#else
	return magic != NULL;
#endif
}

#ifdef CONTRACT_REGISTERS
static int descriptor_fields(const REG *r)
{
	const char *const *name = &r->name;
	const char *const *unit = &r->unit;
	const unsigned *code = &r->code;
	const unsigned *size = &r->size;
	const unsigned *pages = &r->pages;
	const unsigned *flags = &r->flags;

	return name && unit && code && size && pages && flags;
}
#endif

static int failed;

static void expect(const char *what, int ok)
{
	if (!ok) {
		printf("contract: %s\n", what);
		failed++;
	}
}

/*
 * What this proves, and no more: with NULL pointers nothing reaches a bus.
 * Every function is called with a zeroed instance (what Go gets from
 * C.calloc) and with a NULL one; the functions that take a descriptor get
 * a NULL one, so for them this checks the NULL descriptor, not the check
 * of the instance. reg_count, reg_at, reg_find and init take no
 * descriptor: for them it is the check of the zeroed or NULL instance.
 * They must give -EINVAL, or NULL from the ones that return a pointer.
 */
static void refuses(DEV *d, const char *what)
{
#if defined(CONTRACT_REGISTERS) || defined(CONTRACT_VALUES)
	uint32_t raw = 0;
#endif
#ifdef CONTRACT_BLOCK
	uint8_t buf[4];
	size_t len = 0;
#endif
#ifdef CONTRACT_VALUES
	float f = 0.0f;
#endif
	char name[96];

	(void)name;
	(void)d;
#ifdef CONTRACT_REGISTERS
	snprintf(name, sizeof(name), "%s: reg_count", what);
	expect(name, contract_reg_count(d) == -EINVAL);
	snprintf(name, sizeof(name), "%s: reg_at", what);
	expect(name, contract_reg_at(d, 0) == NULL);
	snprintf(name, sizeof(name), "%s: reg_find", what);
	expect(name, contract_reg_find(d, "") == NULL);
	snprintf(name, sizeof(name), "%s: read_reg, write_reg, update_reg", what);
	expect(name, contract_read_reg(d, NULL, 0, &raw) == -EINVAL &&
		     contract_write_reg(d, NULL, 0, 0) == -EINVAL &&
		     contract_update_reg(d, NULL, 0, 0, 0) == -EINVAL);
#endif
#ifdef CONTRACT_VALUES
	snprintf(name, sizeof(name), "%s: decode, encode, read_value, write_value",
		 what);
	expect(name, contract_decode(d, NULL, 0, &f) == -EINVAL &&
		     contract_encode(d, NULL, 0.0f, &raw) == -EINVAL &&
		     contract_read_value(d, NULL, 0, &f) == -EINVAL &&
		     contract_write_value(d, NULL, 0, 0.0f) == -EINVAL);
#endif
#ifdef CONTRACT_BLOCK
	snprintf(name, sizeof(name), "%s: read_block", what);
	expect(name, contract_read_block(d, NULL, 0, buf, sizeof(buf), &len) ==
		     -EINVAL);
#endif
	(void)what;
}

int main(void)
{
	DEV z;
#ifdef CONTRACT_REGISTERS
	REG r;

	memset(&r, 0, sizeof(r));

	expect("descriptor fields", descriptor_fields(&r));
#endif
	memset(&z, 0, sizeof(z));
	expect("instance fields", instance_fields(&z));
	expect("version", contract_version() != NULL);
#ifdef CONTRACT_SPI
	expect("init(NULL, NULL)", contract_init(NULL, NULL) == -EINVAL);
	expect("init(zeroed, NULL)", contract_init(&z, NULL) == -EINVAL);
#else
	expect("init(NULL, NULL, 0)", contract_init(NULL, NULL, 0) == -EINVAL);
#endif
	refuses(&z, "zeroed instance");
	refuses(NULL, "NULL instance");
	return failed != 0;
}
