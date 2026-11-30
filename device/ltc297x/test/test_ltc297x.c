/*
 * test_ltc297x - PC tests of what ltc297x does without a bus: the register
 * tables of both models, decode and encode of every format, and every
 * argument check (none of those calls may reach the bus). The bus
 * functions are tested on the board (ltc297x_check), which includes this
 * file with LTC297X_PURE_ONLY defined to run the same checks there.
 *
 * An initialized instance without a chip is built with the private magic
 * (src/private.h): nothing new in the public header. Its bus is a zeroed
 * buffer that is not an open adapter; sound validation never touches it.
 * If a check were missing, i2c would take its zeroed mutex and ioctl()
 * descriptor 0, which main() points at /dev/null: -ENOTTY, a FAIL.
 *
 * The references are typed from device/ltc297x/REGISTROS.md, not taken
 * from src/.
 */
#ifndef LTC297X_PURE_ONLY
#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "ltc297x.h"

static int failures;

static void check(const char *name, int ok)
{
	printf("  %-60s %s\n", name, ok ? "ok" : "FAIL");
	if (!ok)
		failures++;
}
#endif

#include "../src/private.h"

#define SENT32 0xa5a5a5a5u
#define SENTF 1234.5f

static union {
	long double ld;
	void *p;
	long long ll;
	unsigned char b[65536];
} fake_bus_mem;

#define FAKE_BUS ((struct i2c *)(void *)&fake_bus_mem)

/* An initialized instance of model, without a chip. */
static void fake_dev(struct ltc297x *d, unsigned model)
{
	memset(d, 0, sizeof(*d));
	d->bus = FAKE_BUS;
	d->addr = 0x5c;
	d->model = model;
	d->channels = model == LTC297X_MODEL_LTC2975 ? 4 : 2;
	d->special_id = model == LTC297X_MODEL_LTC2975 ? 0x0226 : 0x0310;
	d->magic = LTC297X_MAGIC;
}

static const struct ltc297x_reg *reg(const struct ltc297x *d, const char *name)
{
	return ltc297x_reg_find(d, name);
}

/* --- tables -------------------------------------------------------------- */

/*
 * REGISTROS.md section 4: the 130 command codes of the LTC2975, less 0xB5,
 * which a real chip NACKs and the table leaves out (D17): 129.
 */
static const unsigned codes_2975[] = {
	0x00, 0x01, 0x02, 0x03, 0x10, 0x15, 0x16, 0x19, 0x20, 0x21, 0x24,
	0x25, 0x26, 0x35, 0x36, 0x38, 0x40, 0x41, 0x42, 0x43, 0x44, 0x45,
	0x46, 0x47, 0x4a, 0x4b, 0x4c, 0x4f, 0x50, 0x51, 0x52, 0x53, 0x54,
	0x55, 0x56, 0x57, 0x58, 0x59, 0x5a, 0x5e, 0x5f, 0x60, 0x61, 0x62,
	0x63, 0x64, 0x78, 0x79, 0x7a, 0x7b, 0x7c, 0x7d, 0x7e, 0x80, 0x88,
	0x89, 0x8b, 0x8c, 0x8d, 0x8e, 0x96, 0x97, 0x98, 0xb0, 0xb1, 0xb2,
	0xb3, 0xb4, 0xb6, 0xb8, 0xb9, 0xba, 0xbb, 0xbc, 0xbd, 0xbe,
	0xbf, 0xc0, 0xc1, 0xc2, 0xc3, 0xc4, 0xc5, 0xc6, 0xc7, 0xc8, 0xc9,
	0xca, 0xcc, 0xd0, 0xd1, 0xd2, 0xd3, 0xd4, 0xd5, 0xd6, 0xd7, 0xd8,
	0xd9, 0xda, 0xdb, 0xdc, 0xdd, 0xde, 0xdf, 0xe0, 0xe1, 0xe2, 0xe3,
	0xe4, 0xe5, 0xe6, 0xe7, 0xe8, 0xe9, 0xea, 0xeb, 0xec, 0xed, 0xee,
	0xef, 0xf6, 0xf7, 0xf8, 0xf9, 0xfa, 0xfb, 0xfc, 0xfd,
};

/*
 * Section 11.2: the LTC2972 lacks four and adds five; and 0xB5, which in the
 * LTC2975 is not in the table (D17).
 */
static const unsigned only_2975[] = { 0x46, 0x47, 0x4b, 0x4c };
static const unsigned only_2972[] = { 0x39, 0xb5, 0xb7, 0xcb, 0xcd, 0xce };

#define N(a) (sizeof(a) / sizeof((a)[0]))

static int in_list(unsigned code, const unsigned *list, size_t n)
{
	size_t i;

	for (i = 0; i < n; i++)
		if (list[i] == code)
			return 1;
	return 0;
}

/* Is code a command of model, per REGISTROS.md? */
static int expected_code(unsigned model, unsigned code)
{
	if (model == LTC297X_MODEL_LTC2975)
		return in_list(code, codes_2975, N(codes_2975));
	if (in_list(code, only_2972, N(only_2972)))
		return 1;
	return in_list(code, codes_2975, N(codes_2975)) &&
	       !in_list(code, only_2975, N(only_2975));
}

#define KNOWN_FLAGS                                                         \
	(LTC297X_REG_R | LTC297X_REG_W | LTC297X_REG_SEND |                 \
	 LTC297X_REG_BLOCK | LTC297X_REG_FMT_MASK | LTC297X_REG_SIGNED |    \
	 LTC297X_REG_LIVE | LTC297X_REG_EFFECT | LTC297X_REG_DANGER |       \
	 LTC297X_REG_NVM | LTC297X_REG_NVM_WRITE | LTC297X_REG_SLOW |       \
	 LTC297X_REG_READ_EFFECT | LTC297X_REG_CLEARS |                     \
	 LTC297X_REG_PAGE_ALL | LTC297X_REG_CONTEXT)

/* The shape of one descriptor: access, size, format and flags agree. */
static int shape_ok(const struct ltc297x_reg *r, unsigned all_pages)
{
	unsigned f = r->flags, fmt = f & LTC297X_REG_FMT_MASK;
	int ok = r->name && r->name[0] && r->unit && r->code <= 0xff;

	ok = ok && !(f & ~KNOWN_FLAGS);
	ok = ok && fmt <= LTC297X_REG_FMT_SCALED;
	if (f & LTC297X_REG_SEND)
		ok = ok && r->size == 0 && !(f & (LTC297X_REG_R | LTC297X_REG_W |
						  LTC297X_REG_BLOCK)) &&
		     fmt == LTC297X_REG_FMT_RAW;
	else if (f & LTC297X_REG_BLOCK)
		ok = ok && (r->size == 12 || r->size == 255) &&
		     (f & LTC297X_REG_R) && !(f & LTC297X_REG_W) &&
		     fmt == LTC297X_REG_FMT_RAW;
	else
		ok = ok && (r->size == 1 || r->size == 2) && (f & LTC297X_REG_R);
	if (fmt != LTC297X_REG_FMT_RAW)
		ok = ok && r->size == 2;
	if (f & (LTC297X_REG_SIGNED | LTC297X_REG_CONTEXT))
		ok = ok && fmt == LTC297X_REG_FMT_SCALED;
	/* Only what can be written can store, clear or have an effect. */
	if (f & (LTC297X_REG_NVM | LTC297X_REG_EFFECT | LTC297X_REG_DANGER |
		 LTC297X_REG_NVM_WRITE | LTC297X_REG_SLOW | LTC297X_REG_CLEARS |
		 LTC297X_REG_PAGE_ALL))
		ok = ok && (f & (LTC297X_REG_W | LTC297X_REG_SEND));
	if (f & LTC297X_REG_PAGE_ALL)
		ok = ok && r->pages == all_pages;
	ok = ok && (r->pages & ~all_pages) == 0;
	return ok;
}

static void test_table(unsigned model)
{
	struct ltc297x d;
	const struct ltc297x_reg *r, *q;
	unsigned all_pages, seen[256];
	int n, i, j, want, shapes = 1, unique = 1, found = 1, codes = 1;
	int pages = 1;
	char name[80];

	fake_dev(&d, model);
	all_pages = model == LTC297X_MODEL_LTC2975 ? 0x0f : 0x03;
	want = model == LTC297X_MODEL_LTC2975 ? 129 : 131;
	printf("\nRegister table, LTC%u\n", model);

	n = ltc297x_reg_count(&d);
	snprintf(name, sizeof(name), "reg_count is %d (REGISTROS.md)", want);
	check(name, n == want);
	check("reg_at(-1) and reg_at(count) are NULL",
	      ltc297x_reg_at(&d, -1) == NULL && ltc297x_reg_at(&d, n) == NULL);

	memset(seen, 0, sizeof(seen));
	for (i = 0; i < n; i++) {
		r = ltc297x_reg_at(&d, i);
		if (!r) {
			shapes = 0;
			continue;
		}
		if (!shape_ok(r, all_pages)) {
			printf("    bad shape: %s 0x%02X\n", r->name, r->code);
			shapes = 0;
		}
		/* Paged: every page of the model, or page 0 only (PG_P0). */
		if (r->pages && r->pages != all_pages &&
		    !(model == LTC297X_MODEL_LTC2972 && r->pages == 0x01)) {
			printf("    bad pages: %s 0x%x\n", r->name, r->pages);
			pages = 0;
		}
		if (r->code <= 0xff && seen[r->code]++)
			unique = 0;
		for (j = 0; j < i; j++)
			if (strcmp(ltc297x_reg_at(&d, j)->name, r->name) == 0)
				unique = 0;
		q = ltc297x_reg_find(&d, r->name);
		if (q != r)
			found = 0;
		if (!expected_code(model, r->code)) {
			printf("    unexpected code 0x%02X (%s)\n", r->code, r->name);
			codes = 0;
		}
	}
	for (i = 0; i < 256; i++)
		if (expected_code(model, (unsigned)i) && !seen[i]) {
			printf("    missing code 0x%02X\n", (unsigned)i);
			codes = 0;
		}
	check("every descriptor: access, size, format and flags agree", shapes);
	check("page masks: within the model, all pages or page 0", pages);
	check("names and codes are unique", unique);
	check("reg_find(name) gives the same descriptor", found);
	check("the codes are exactly those of REGISTROS.md", codes);
	check("reg_find of an unknown name, or NULL, gives NULL",
	      reg(&d, "NOT_A_REGISTER") == NULL && reg(&d, "") == NULL &&
	      reg(&d, "vout_command") == NULL && reg(&d, NULL) == NULL);
}

/*
 * Every row of both tables, from REGISTROS.md: generated once by a script
 * (test/gen_rows.py) with its own rules, from the columns
 * Trans./B/Pag./Formato/EE/Efectos of section 4 and section 11, and pasted
 * here. The rules: SAL, PROT, ALERTB or "cambia" -> EFFECT; OCU -> SLOW;
 * EE in Efectos -> NVM_WRITE; EE column on a writable one -> NVM; BORRA ->
 * CLEARS; LEE* -> READ_EFFECT; FF -> PAGE_ALL; VIVO, STATUS_* and what
 * clears by itself -> LIVE; section 9's DANGER list and every reserved
 * one -> DANGER. By hand: OPERATION CLEARS (off->on, 6.3), MFR_DAC LIVE
 * (the servo moves it), MFR_FAULT_LOG_RESTORE DANGER and CLEARS (locks
 * the fault log RAM), MFR_EIN_CONFIG EFFECT (hd), MFR_DATA_PLUS1 as
 * MFR_DATA_PLUS0 ("idem"), MFR_COMMON and MFR_FAULT_LOG_STATUS LIVE; in
 * the LTC2972, D72-2, P14 (page 0), and CONTEXT on MFR_IOUT_SENSE_VOLTAGE.
 * The script is test/gen_rows.py: "python3 gen_rows.py > rows.c", and
 * rows.c replaces the two tables below when REGISTROS.md changes.
 */
#define X_R LTC297X_REG_R
#define X_W LTC297X_REG_W
#define X_SEND LTC297X_REG_SEND
#define X_BLOCK LTC297X_REG_BLOCK
#define X_L11 LTC297X_REG_FMT_L11
#define X_L16 LTC297X_REG_FMT_L16
#define X_SCALED LTC297X_REG_FMT_SCALED
#define X_SIGNED LTC297X_REG_SIGNED
#define X_LIVE LTC297X_REG_LIVE
#define X_EFFECT LTC297X_REG_EFFECT
#define X_DANGER LTC297X_REG_DANGER
#define X_NVM LTC297X_REG_NVM
#define X_NVM_WRITE LTC297X_REG_NVM_WRITE
#define X_SLOW LTC297X_REG_SLOW
#define X_READ_EFFECT LTC297X_REG_READ_EFFECT
#define X_CLEARS LTC297X_REG_CLEARS
#define X_PAGE_ALL LTC297X_REG_PAGE_ALL
#define X_CONTEXT LTC297X_REG_CONTEXT

struct row {
	unsigned code;
	const char *name;
	unsigned size, pages, flags;
};

/* LTC2975: 129 rows */
static const struct row rows_2975[] = {
	{ 0x00, "PAGE", 1, 0x00, X_R | X_W },
	{ 0x01, "OPERATION", 1, 0x0f, X_R | X_W | X_EFFECT | X_NVM | X_CLEARS | X_PAGE_ALL },
	{ 0x02, "ON_OFF_CONFIG", 1, 0x0f, X_R | X_W | X_EFFECT | X_NVM | X_PAGE_ALL },
	{ 0x03, "CLEAR_FAULTS", 0, 0x0f, X_SEND | X_EFFECT | X_CLEARS | X_PAGE_ALL },
	{ 0x10, "WRITE_PROTECT", 1, 0x00, X_R | X_W | X_DANGER | X_NVM },
	{ 0x15, "STORE_USER_ALL", 0, 0x00, X_SEND | X_DANGER | X_NVM_WRITE | X_SLOW },
	{ 0x16, "RESTORE_USER_ALL", 0, 0x00, X_SEND | X_EFFECT | X_DANGER | X_SLOW },
	{ 0x19, "CAPABILITY", 1, 0x00, X_R },
	{ 0x20, "VOUT_MODE", 1, 0x0f, X_R },
	{ 0x21, "VOUT_COMMAND", 2, 0x0f, X_L16 | X_R | X_W | X_EFFECT | X_NVM },
	{ 0x24, "VOUT_MAX", 2, 0x0f, X_L16 | X_R | X_W | X_EFFECT | X_NVM },
	{ 0x25, "VOUT_MARGIN_HIGH", 2, 0x0f, X_L16 | X_R | X_W | X_EFFECT | X_NVM },
	{ 0x26, "VOUT_MARGIN_LOW", 2, 0x0f, X_L16 | X_R | X_W | X_EFFECT | X_NVM },
	{ 0x35, "VIN_ON", 2, 0x00, X_L11 | X_R | X_W | X_EFFECT | X_NVM },
	{ 0x36, "VIN_OFF", 2, 0x00, X_L11 | X_R | X_W | X_EFFECT | X_NVM },
	{ 0x38, "IOUT_CAL_GAIN", 2, 0x0f, X_L11 | X_R | X_W | X_EFFECT | X_NVM | X_SLOW },
	{ 0x40, "VOUT_OV_FAULT_LIMIT", 2, 0x0f, X_L16 | X_R | X_W | X_EFFECT | X_NVM | X_SLOW },
	{ 0x41, "VOUT_OV_FAULT_RESPONSE", 1, 0x0f, X_R | X_W | X_EFFECT | X_NVM },
	{ 0x42, "VOUT_OV_WARN_LIMIT", 2, 0x0f, X_L16 | X_R | X_W | X_EFFECT | X_NVM },
	{ 0x43, "VOUT_UV_WARN_LIMIT", 2, 0x0f, X_L16 | X_R | X_W | X_EFFECT | X_NVM },
	{ 0x44, "VOUT_UV_FAULT_LIMIT", 2, 0x0f, X_L16 | X_R | X_W | X_EFFECT | X_NVM | X_SLOW },
	{ 0x45, "VOUT_UV_FAULT_RESPONSE", 1, 0x0f, X_R | X_W | X_EFFECT | X_NVM },
	{ 0x46, "IOUT_OC_FAULT_LIMIT", 2, 0x0f, X_L11 | X_R | X_W | X_EFFECT | X_NVM | X_SLOW },
	{ 0x47, "IOUT_OC_FAULT_RESPONSE", 1, 0x0f, X_R | X_W | X_EFFECT | X_NVM },
	{ 0x4a, "IOUT_OC_WARN_LIMIT", 2, 0x0f, X_L11 | X_R | X_W | X_EFFECT | X_NVM },
	{ 0x4b, "IOUT_UC_FAULT_LIMIT", 2, 0x0f, X_L11 | X_R | X_W | X_EFFECT | X_NVM | X_SLOW },
	{ 0x4c, "IOUT_UC_FAULT_RESPONSE", 1, 0x0f, X_R | X_W | X_EFFECT | X_NVM },
	{ 0x4f, "OT_FAULT_LIMIT", 2, 0x0f, X_L11 | X_R | X_W | X_EFFECT | X_NVM },
	{ 0x50, "OT_FAULT_RESPONSE", 1, 0x0f, X_R | X_W | X_EFFECT | X_NVM },
	{ 0x51, "OT_WARN_LIMIT", 2, 0x0f, X_L11 | X_R | X_W | X_EFFECT | X_NVM },
	{ 0x52, "UT_WARN_LIMIT", 2, 0x0f, X_L11 | X_R | X_W | X_EFFECT | X_NVM },
	{ 0x53, "UT_FAULT_LIMIT", 2, 0x0f, X_L11 | X_R | X_W | X_EFFECT | X_NVM },
	{ 0x54, "UT_FAULT_RESPONSE", 1, 0x0f, X_R | X_W | X_EFFECT | X_NVM },
	{ 0x55, "VIN_OV_FAULT_LIMIT", 2, 0x00, X_L11 | X_R | X_W | X_EFFECT | X_NVM },
	{ 0x56, "VIN_OV_FAULT_RESPONSE", 1, 0x00, X_R | X_W | X_EFFECT | X_NVM },
	{ 0x57, "VIN_OV_WARN_LIMIT", 2, 0x00, X_L11 | X_R | X_W | X_EFFECT | X_NVM },
	{ 0x58, "VIN_UV_WARN_LIMIT", 2, 0x00, X_L11 | X_R | X_W | X_EFFECT | X_NVM },
	{ 0x59, "VIN_UV_FAULT_LIMIT", 2, 0x00, X_L11 | X_R | X_W | X_EFFECT | X_NVM },
	{ 0x5a, "VIN_UV_FAULT_RESPONSE", 1, 0x00, X_R | X_W | X_EFFECT | X_NVM },
	{ 0x5e, "POWER_GOOD_ON", 2, 0x0f, X_L16 | X_R | X_W | X_EFFECT | X_NVM },
	{ 0x5f, "POWER_GOOD_OFF", 2, 0x0f, X_L16 | X_R | X_W | X_EFFECT | X_NVM },
	{ 0x60, "TON_DELAY", 2, 0x0f, X_L11 | X_R | X_W | X_EFFECT | X_NVM },
	{ 0x61, "TON_RISE", 2, 0x0f, X_L11 | X_R | X_W | X_EFFECT | X_NVM | X_SLOW },
	{ 0x62, "TON_MAX_FAULT_LIMIT", 2, 0x0f, X_L11 | X_R | X_W | X_EFFECT | X_NVM },
	{ 0x63, "TON_MAX_FAULT_RESPONSE", 1, 0x0f, X_R | X_W | X_EFFECT | X_NVM },
	{ 0x64, "TOFF_DELAY", 2, 0x0f, X_L11 | X_R | X_W | X_EFFECT | X_NVM },
	{ 0x78, "STATUS_BYTE", 1, 0x0f, X_R | X_LIVE },
	{ 0x79, "STATUS_WORD", 2, 0x0f, X_R | X_LIVE },
	{ 0x7a, "STATUS_VOUT", 1, 0x0f, X_R | X_LIVE },
	{ 0x7b, "STATUS_IOUT", 1, 0x0f, X_R | X_LIVE },
	{ 0x7c, "STATUS_INPUT", 1, 0x00, X_R | X_LIVE },
	{ 0x7d, "STATUS_TEMPERATURE", 1, 0x0f, X_R | X_LIVE },
	{ 0x7e, "STATUS_CML", 1, 0x00, X_R | X_LIVE },
	{ 0x80, "STATUS_MFR_SPECIFIC", 1, 0x0f, X_R | X_LIVE },
	{ 0x88, "READ_VIN", 2, 0x00, X_L11 | X_R | X_LIVE },
	{ 0x89, "READ_IIN", 2, 0x00, X_L11 | X_R | X_LIVE },
	{ 0x8b, "READ_VOUT", 2, 0x0f, X_L16 | X_R | X_LIVE },
	{ 0x8c, "READ_IOUT", 2, 0x0f, X_L11 | X_R | X_LIVE },
	{ 0x8d, "READ_TEMPERATURE_1", 2, 0x0f, X_L11 | X_R | X_LIVE },
	{ 0x8e, "READ_TEMPERATURE_2", 2, 0x00, X_L11 | X_R | X_LIVE },
	{ 0x96, "READ_POUT", 2, 0x0f, X_L11 | X_R | X_LIVE },
	{ 0x97, "READ_PIN", 2, 0x00, X_L11 | X_R | X_LIVE },
	{ 0x98, "PMBUS_REVISION", 1, 0x00, X_R },
	{ 0xb0, "USER_DATA_00", 2, 0x00, X_R | X_W | X_DANGER | X_NVM },
	{ 0xb1, "USER_DATA_01", 2, 0x0f, X_R | X_W | X_DANGER | X_NVM },
	{ 0xb2, "USER_DATA_02", 2, 0x00, X_R | X_W | X_DANGER | X_NVM },
	{ 0xb3, "USER_DATA_03", 2, 0x0f, X_R | X_W | X_NVM },
	{ 0xb4, "USER_DATA_04", 2, 0x00, X_R | X_W | X_NVM },
	{ 0xb6, "MFR_INFO", 2, 0x00, X_R },
	{ 0xb8, "MFR_T_SELF_HEAT", 2, 0x0f, X_L11 | X_R | X_LIVE },
	{ 0xb9, "MFR_IOUT_CAL_GAIN_TAU_INV", 2, 0x0f, X_L11 | X_R | X_W | X_EFFECT | X_NVM },
	{ 0xba, "MFR_IOUT_CAL_GAIN_THETA", 2, 0x0f, X_L11 | X_R | X_W | X_EFFECT | X_NVM },
	{ 0xbb, "MFR_READ_IOUT", 2, 0x0f, X_SCALED | X_R | X_SIGNED | X_LIVE },
	{ 0xbc, "MFR_LTC_RESERVED_2", 2, 0x0f, X_R | X_W | X_DANGER },
	{ 0xbd, "MFR_EE_UNLOCK", 1, 0x00, X_R | X_W | X_DANGER },
	{ 0xbe, "MFR_EE_ERASE", 1, 0x00, X_R | X_W | X_DANGER | X_NVM_WRITE | X_SLOW },
	{ 0xbf, "MFR_EE_DATA", 2, 0x00, X_R | X_W | X_DANGER | X_NVM_WRITE | X_SLOW | X_READ_EFFECT },
	{ 0xc0, "MFR_EIN", 12, 0x00, X_R | X_BLOCK | X_LIVE },
	{ 0xc1, "MFR_EIN_CONFIG", 1, 0x00, X_R | X_W | X_EFFECT | X_NVM | X_CLEARS },
	{ 0xc2, "MFR_SPECIAL_LOT", 1, 0x0f, X_R },
	{ 0xc3, "MFR_IIN_CAL_GAIN_TC", 2, 0x00, X_SCALED | X_R | X_W | X_SIGNED | X_EFFECT | X_NVM },
	{ 0xc4, "MFR_IIN_PEAK", 2, 0x00, X_L11 | X_R | X_LIVE },
	{ 0xc5, "MFR_IIN_MIN", 2, 0x00, X_L11 | X_R | X_LIVE },
	{ 0xc6, "MFR_PIN_PEAK", 2, 0x00, X_L11 | X_R | X_LIVE },
	{ 0xc7, "MFR_PIN_MIN", 2, 0x00, X_L11 | X_R | X_LIVE },
	{ 0xc8, "MFR_COMMAND_PLUS", 2, 0x00, X_R | X_W | X_DANGER },
	{ 0xc9, "MFR_DATA_PLUS0", 2, 0x00, X_R | X_W | X_DANGER | X_SLOW | X_READ_EFFECT },
	{ 0xca, "MFR_DATA_PLUS1", 2, 0x00, X_R | X_W | X_DANGER | X_SLOW | X_READ_EFFECT },
	{ 0xcc, "MFR_CLEAR_ENERGY", 0, 0x00, X_SEND | X_CLEARS },
	{ 0xd0, "MFR_CONFIG_LTC2975", 2, 0x0f, X_R | X_W | X_EFFECT | X_NVM | X_SLOW },
	{ 0xd1, "MFR_CONFIG_ALL_LTC2975", 2, 0x00, X_R | X_W | X_EFFECT | X_DANGER | X_NVM },
	{ 0xd2, "MFR_FAULTB0_PROPAGATE", 1, 0x0f, X_R | X_W | X_EFFECT | X_NVM },
	{ 0xd3, "MFR_FAULTB1_PROPAGATE", 1, 0x0f, X_R | X_W | X_EFFECT | X_NVM },
	{ 0xd4, "MFR_PWRGD_EN", 2, 0x00, X_R | X_W | X_EFFECT | X_NVM },
	{ 0xd5, "MFR_FAULTB0_RESPONSE", 1, 0x00, X_R | X_W | X_EFFECT | X_NVM },
	{ 0xd6, "MFR_FAULTB1_RESPONSE", 1, 0x00, X_R | X_W | X_EFFECT | X_NVM },
	{ 0xd7, "MFR_IOUT_PEAK", 2, 0x0f, X_L11 | X_R | X_LIVE },
	{ 0xd8, "MFR_IOUT_MIN", 2, 0x0f, X_L11 | X_R | X_LIVE },
	{ 0xd9, "MFR_CONFIG2_LTC2975", 1, 0x00, X_R | X_W | X_EFFECT | X_NVM },
	{ 0xda, "MFR_CONFIG3_LTC2975", 1, 0x00, X_R | X_W | X_EFFECT | X_NVM },
	{ 0xdb, "MFR_RETRY_DELAY", 2, 0x00, X_L11 | X_R | X_W | X_EFFECT | X_NVM },
	{ 0xdc, "MFR_RESTART_DELAY", 2, 0x00, X_L11 | X_R | X_W | X_EFFECT | X_NVM },
	{ 0xdd, "MFR_VOUT_PEAK", 2, 0x0f, X_L16 | X_R | X_LIVE },
	{ 0xde, "MFR_VIN_PEAK", 2, 0x00, X_L11 | X_R | X_LIVE },
	{ 0xdf, "MFR_TEMPERATURE_1_PEAK", 2, 0x0f, X_L11 | X_R | X_LIVE },
	{ 0xe0, "MFR_DAC", 2, 0x0f, X_R | X_W | X_LIVE | X_EFFECT | X_SLOW },
	{ 0xe1, "MFR_POWERGOOD_ASSERTION_DELAY", 2, 0x00, X_L11 | X_R | X_W | X_EFFECT | X_NVM },
	{ 0xe2, "MFR_WATCHDOG_T_FIRST", 2, 0x00, X_L11 | X_R | X_W | X_EFFECT | X_NVM },
	{ 0xe3, "MFR_WATCHDOG_T", 2, 0x00, X_L11 | X_R | X_W | X_EFFECT | X_NVM },
	{ 0xe4, "MFR_PAGE_FF_MASK", 1, 0x00, X_R | X_W | X_NVM },
	{ 0xe5, "MFR_PADS", 2, 0x00, X_R | X_LIVE },
	{ 0xe6, "MFR_I2C_BASE_ADDRESS", 1, 0x00, X_R | X_W | X_EFFECT | X_DANGER | X_NVM },
	{ 0xe7, "MFR_SPECIAL_ID", 2, 0x00, X_R },
	{ 0xe8, "MFR_IIN_CAL_GAIN", 2, 0x00, X_L11 | X_R | X_W | X_EFFECT | X_NVM | X_SLOW },
	{ 0xe9, "MFR_VOUT_DISCHARGE_THRESHOLD", 2, 0x0f, X_L11 | X_R | X_W | X_EFFECT | X_NVM },
	{ 0xea, "MFR_FAULT_LOG_STORE", 0, 0x00, X_SEND | X_DANGER | X_NVM_WRITE | X_SLOW },
	{ 0xeb, "MFR_FAULT_LOG_RESTORE", 0, 0x00, X_SEND | X_DANGER | X_SLOW | X_CLEARS },
	{ 0xec, "MFR_FAULT_LOG_CLEAR", 0, 0x00, X_SEND | X_DANGER | X_NVM_WRITE | X_SLOW | X_CLEARS },
	{ 0xed, "MFR_FAULT_LOG_STATUS", 1, 0x00, X_R | X_LIVE },
	{ 0xee, "MFR_FAULT_LOG", 255, 0x00, X_R | X_BLOCK | X_READ_EFFECT },
	{ 0xef, "MFR_COMMON", 1, 0x00, X_R | X_LIVE },
	{ 0xf6, "MFR_IOUT_CAL_GAIN_TC", 2, 0x0f, X_SCALED | X_R | X_W | X_SIGNED | X_EFFECT | X_NVM },
	{ 0xf7, "MFR_RETRY_COUNT", 1, 0x00, X_R | X_W | X_EFFECT | X_NVM },
	{ 0xf8, "MFR_TEMP_1_GAIN", 2, 0x0f, X_SCALED | X_R | X_W | X_EFFECT | X_NVM },
	{ 0xf9, "MFR_TEMP_1_OFFSET", 2, 0x0f, X_L11 | X_R | X_W | X_EFFECT | X_NVM },
	{ 0xfa, "MFR_IOUT_SENSE_VOLTAGE", 2, 0x0f, X_SCALED | X_R | X_LIVE },
	{ 0xfb, "MFR_VOUT_MIN", 2, 0x0f, X_L16 | X_R | X_LIVE },
	{ 0xfc, "MFR_VIN_MIN", 2, 0x00, X_L11 | X_R | X_LIVE },
	{ 0xfd, "MFR_TEMPERATURE_1_MIN", 2, 0x0f, X_L11 | X_R | X_LIVE },
};
/* LTC2972: 131 rows */
static const struct row rows_2972[] = {
	{ 0x00, "PAGE", 1, 0x00, X_R | X_W },
	{ 0x01, "OPERATION", 1, 0x03, X_R | X_W | X_EFFECT | X_NVM | X_CLEARS | X_PAGE_ALL },
	{ 0x02, "ON_OFF_CONFIG", 1, 0x03, X_R | X_W | X_EFFECT | X_NVM | X_PAGE_ALL },
	{ 0x03, "CLEAR_FAULTS", 0, 0x03, X_SEND | X_EFFECT | X_CLEARS | X_PAGE_ALL },
	{ 0x10, "WRITE_PROTECT", 1, 0x00, X_R | X_W | X_DANGER | X_NVM },
	{ 0x15, "STORE_USER_ALL", 0, 0x00, X_SEND | X_DANGER | X_NVM_WRITE | X_SLOW },
	{ 0x16, "RESTORE_USER_ALL", 0, 0x00, X_SEND | X_EFFECT | X_DANGER | X_SLOW },
	{ 0x19, "CAPABILITY", 1, 0x00, X_R },
	{ 0x20, "VOUT_MODE", 1, 0x03, X_R },
	{ 0x21, "VOUT_COMMAND", 2, 0x03, X_L16 | X_R | X_W | X_EFFECT | X_NVM },
	{ 0x24, "VOUT_MAX", 2, 0x03, X_L16 | X_R | X_W | X_EFFECT | X_NVM },
	{ 0x25, "VOUT_MARGIN_HIGH", 2, 0x03, X_L16 | X_R | X_W | X_EFFECT | X_NVM },
	{ 0x26, "VOUT_MARGIN_LOW", 2, 0x03, X_L16 | X_R | X_W | X_EFFECT | X_NVM },
	{ 0x35, "VIN_ON", 2, 0x00, X_L11 | X_R | X_W | X_EFFECT | X_NVM },
	{ 0x36, "VIN_OFF", 2, 0x00, X_L11 | X_R | X_W | X_EFFECT | X_NVM },
	{ 0x38, "IOUT_CAL_GAIN", 2, 0x03, X_L11 | X_R | X_W | X_EFFECT | X_NVM | X_SLOW },
	{ 0x39, "IOUT_CAL_OFFSET", 2, 0x03, X_L11 | X_R | X_W | X_EFFECT | X_NVM },
	{ 0x40, "VOUT_OV_FAULT_LIMIT", 2, 0x03, X_L16 | X_R | X_W | X_EFFECT | X_NVM | X_SLOW },
	{ 0x41, "VOUT_OV_FAULT_RESPONSE", 1, 0x03, X_R | X_W | X_EFFECT | X_NVM },
	{ 0x42, "VOUT_OV_WARN_LIMIT", 2, 0x03, X_L16 | X_R | X_W | X_EFFECT | X_NVM },
	{ 0x43, "VOUT_UV_WARN_LIMIT", 2, 0x03, X_L16 | X_R | X_W | X_EFFECT | X_NVM },
	{ 0x44, "VOUT_UV_FAULT_LIMIT", 2, 0x03, X_L16 | X_R | X_W | X_EFFECT | X_NVM | X_SLOW },
	{ 0x45, "VOUT_UV_FAULT_RESPONSE", 1, 0x03, X_R | X_W | X_EFFECT | X_NVM },
	{ 0x4a, "IOUT_OC_WARN_LIMIT", 2, 0x03, X_L11 | X_R | X_W | X_EFFECT },
	{ 0x4f, "OT_FAULT_LIMIT", 2, 0x03, X_L11 | X_R | X_W | X_EFFECT | X_NVM },
	{ 0x50, "OT_FAULT_RESPONSE", 1, 0x03, X_R | X_W | X_EFFECT | X_NVM },
	{ 0x51, "OT_WARN_LIMIT", 2, 0x03, X_L11 | X_R | X_W | X_EFFECT | X_NVM },
	{ 0x52, "UT_WARN_LIMIT", 2, 0x03, X_L11 | X_R | X_W | X_EFFECT | X_NVM },
	{ 0x53, "UT_FAULT_LIMIT", 2, 0x03, X_L11 | X_R | X_W | X_EFFECT | X_NVM },
	{ 0x54, "UT_FAULT_RESPONSE", 1, 0x03, X_R | X_W | X_EFFECT | X_NVM },
	{ 0x55, "VIN_OV_FAULT_LIMIT", 2, 0x00, X_L11 | X_R | X_W | X_EFFECT | X_NVM },
	{ 0x56, "VIN_OV_FAULT_RESPONSE", 1, 0x00, X_R | X_W | X_EFFECT | X_NVM },
	{ 0x57, "VIN_OV_WARN_LIMIT", 2, 0x00, X_L11 | X_R | X_W | X_EFFECT | X_NVM },
	{ 0x58, "VIN_UV_WARN_LIMIT", 2, 0x00, X_L11 | X_R | X_W | X_EFFECT | X_NVM },
	{ 0x59, "VIN_UV_FAULT_LIMIT", 2, 0x00, X_L11 | X_R | X_W | X_EFFECT | X_NVM },
	{ 0x5a, "VIN_UV_FAULT_RESPONSE", 1, 0x00, X_R | X_W | X_EFFECT | X_NVM },
	{ 0x5e, "POWER_GOOD_ON", 2, 0x03, X_L16 | X_R | X_W | X_EFFECT | X_NVM },
	{ 0x5f, "POWER_GOOD_OFF", 2, 0x03, X_L16 | X_R | X_W | X_EFFECT | X_NVM },
	{ 0x60, "TON_DELAY", 2, 0x03, X_L11 | X_R | X_W | X_EFFECT | X_NVM },
	{ 0x61, "TON_RISE", 2, 0x03, X_L11 | X_R | X_W | X_EFFECT | X_NVM | X_SLOW },
	{ 0x62, "TON_MAX_FAULT_LIMIT", 2, 0x03, X_L11 | X_R | X_W | X_EFFECT | X_NVM },
	{ 0x63, "TON_MAX_FAULT_RESPONSE", 1, 0x03, X_R | X_W | X_EFFECT | X_NVM },
	{ 0x64, "TOFF_DELAY", 2, 0x03, X_L11 | X_R | X_W | X_EFFECT | X_NVM },
	{ 0x78, "STATUS_BYTE", 1, 0x03, X_R | X_LIVE },
	{ 0x79, "STATUS_WORD", 2, 0x03, X_R | X_LIVE },
	{ 0x7a, "STATUS_VOUT", 1, 0x03, X_R | X_LIVE },
	{ 0x7b, "STATUS_IOUT", 1, 0x03, X_R | X_LIVE },
	{ 0x7c, "STATUS_INPUT", 1, 0x00, X_R | X_LIVE },
	{ 0x7d, "STATUS_TEMPERATURE", 1, 0x03, X_R | X_LIVE },
	{ 0x7e, "STATUS_CML", 1, 0x00, X_R | X_LIVE },
	{ 0x80, "STATUS_MFR_SPECIFIC", 1, 0x03, X_R | X_LIVE },
	{ 0x88, "READ_VIN", 2, 0x00, X_L11 | X_R | X_LIVE },
	{ 0x89, "READ_IIN", 2, 0x01, X_L11 | X_R | X_LIVE },
	{ 0x8b, "READ_VOUT", 2, 0x03, X_L16 | X_R | X_LIVE },
	{ 0x8c, "READ_IOUT", 2, 0x03, X_L11 | X_R | X_LIVE },
	{ 0x8d, "READ_TEMPERATURE_1", 2, 0x03, X_L11 | X_R | X_LIVE },
	{ 0x8e, "READ_TEMPERATURE_2", 2, 0x00, X_L11 | X_R | X_LIVE },
	{ 0x96, "READ_POUT", 2, 0x03, X_L11 | X_R | X_LIVE },
	{ 0x97, "READ_PIN", 2, 0x01, X_L11 | X_R | X_LIVE },
	{ 0x98, "PMBUS_REVISION", 1, 0x00, X_R },
	{ 0xb0, "USER_DATA_00", 2, 0x00, X_R | X_W | X_DANGER | X_NVM },
	{ 0xb1, "USER_DATA_01", 2, 0x03, X_R | X_W | X_DANGER | X_NVM },
	{ 0xb2, "USER_DATA_02", 2, 0x00, X_R | X_W | X_DANGER | X_NVM },
	{ 0xb3, "USER_DATA_03", 2, 0x03, X_R | X_W | X_NVM },
	{ 0xb4, "USER_DATA_04", 2, 0x00, X_R | X_W | X_NVM },
	{ 0xb5, "MFR_FIRST_FAULT", 2, 0x00, X_R | X_LIVE },
	{ 0xb6, "MFR_INFO", 2, 0x00, X_R },
	{ 0xb7, "MFR_STATUS_2", 2, 0x03, X_R | X_LIVE },
	{ 0xb8, "MFR_T_SELF_HEAT", 2, 0x03, X_L11 | X_R | X_LIVE },
	{ 0xb9, "MFR_IOUT_CAL_GAIN_TAU_INV", 2, 0x03, X_L11 | X_R | X_W | X_EFFECT | X_NVM },
	{ 0xba, "MFR_IOUT_CAL_GAIN_THETA", 2, 0x03, X_L11 | X_R | X_W | X_EFFECT | X_NVM },
	{ 0xbb, "MFR_READ_IOUT", 2, 0x03, X_SCALED | X_R | X_SIGNED | X_LIVE },
	{ 0xbc, "MFR_LTC_RESERVED_2", 2, 0x03, X_R | X_W | X_DANGER },
	{ 0xbd, "MFR_EE_UNLOCK", 1, 0x00, X_R | X_W | X_DANGER },
	{ 0xbe, "MFR_EE_ERASE", 1, 0x00, X_R | X_W | X_DANGER | X_NVM_WRITE | X_SLOW },
	{ 0xbf, "MFR_EE_DATA", 2, 0x00, X_R | X_W | X_DANGER | X_NVM_WRITE | X_SLOW | X_READ_EFFECT },
	{ 0xc0, "MFR_EIN", 12, 0x00, X_R | X_BLOCK | X_LIVE },
	{ 0xc1, "MFR_EIN_CONFIG", 1, 0x00, X_R | X_W | X_EFFECT | X_NVM | X_CLEARS },
	{ 0xc2, "MFR_SPECIAL_LOT", 1, 0x03, X_R },
	{ 0xc3, "MFR_IIN_CAL_GAIN_TC", 2, 0x00, X_SCALED | X_R | X_W | X_SIGNED | X_EFFECT | X_NVM },
	{ 0xc4, "MFR_IIN_PEAK", 2, 0x01, X_L11 | X_R | X_LIVE },
	{ 0xc5, "MFR_IIN_MIN", 2, 0x01, X_L11 | X_R | X_LIVE },
	{ 0xc6, "MFR_PIN_PEAK", 2, 0x01, X_L11 | X_R | X_LIVE },
	{ 0xc7, "MFR_PIN_MIN", 2, 0x01, X_L11 | X_R | X_LIVE },
	{ 0xc8, "MFR_COMMAND_PLUS", 2, 0x00, X_R | X_W | X_DANGER },
	{ 0xc9, "MFR_DATA_PLUS0", 2, 0x00, X_R | X_W | X_DANGER | X_SLOW | X_READ_EFFECT },
	{ 0xca, "MFR_DATA_PLUS1", 2, 0x00, X_R | X_W | X_DANGER | X_SLOW | X_READ_EFFECT },
	{ 0xcb, "MFR_PG_CONFIG", 2, 0x03, X_R | X_W | X_EFFECT | X_NVM },
	{ 0xcc, "MFR_CLEAR_ENERGY", 0, 0x00, X_SEND | X_CLEARS },
	{ 0xcd, "MFR_DAC_STARTUP", 2, 0x03, X_R | X_W | X_EFFECT | X_NVM },
	{ 0xce, "MFR_PG_GPO", 1, 0x03, X_R | X_W | X_EFFECT | X_NVM },
	{ 0xd0, "MFR_CONFIG_LTC2972", 2, 0x03, X_R | X_W | X_EFFECT | X_NVM | X_SLOW },
	{ 0xd1, "MFR_CONFIG_ALL_LTC2972", 2, 0x00, X_R | X_W | X_EFFECT | X_DANGER | X_NVM },
	{ 0xd2, "MFR_FAULTB0_PROPAGATE", 1, 0x03, X_R | X_W | X_EFFECT | X_NVM },
	{ 0xd3, "MFR_FAULTB1_PROPAGATE", 1, 0x03, X_R | X_W | X_EFFECT | X_NVM },
	{ 0xd4, "MFR_PWRGD_EN", 2, 0x00, X_R | X_W | X_EFFECT | X_NVM },
	{ 0xd5, "MFR_FAULTB0_RESPONSE", 1, 0x00, X_R | X_W | X_EFFECT | X_NVM },
	{ 0xd6, "MFR_FAULTB1_RESPONSE", 1, 0x00, X_R | X_W | X_EFFECT | X_NVM },
	{ 0xd7, "MFR_IOUT_PEAK", 2, 0x03, X_L11 | X_R | X_LIVE },
	{ 0xd8, "MFR_IOUT_MIN", 2, 0x03, X_L11 | X_R | X_LIVE },
	{ 0xd9, "MFR_CONFIG2_LTC2972", 1, 0x00, X_R | X_W | X_EFFECT | X_NVM },
	{ 0xda, "MFR_CONFIG3_LTC2972", 1, 0x00, X_R | X_W | X_EFFECT | X_NVM },
	{ 0xdb, "MFR_RETRY_DELAY", 2, 0x00, X_L11 | X_R | X_W | X_EFFECT | X_NVM },
	{ 0xdc, "MFR_RESTART_DELAY", 2, 0x00, X_L11 | X_R | X_W | X_EFFECT | X_NVM },
	{ 0xdd, "MFR_VOUT_PEAK", 2, 0x03, X_L16 | X_R | X_LIVE },
	{ 0xde, "MFR_VIN_PEAK", 2, 0x00, X_L11 | X_R | X_LIVE },
	{ 0xdf, "MFR_TEMPERATURE_1_PEAK", 2, 0x03, X_L11 | X_R | X_LIVE },
	{ 0xe0, "MFR_DAC", 2, 0x03, X_R | X_W | X_LIVE | X_EFFECT | X_SLOW },
	{ 0xe1, "MFR_POWERGOOD_ASSERTION_DELAY", 2, 0x00, X_L11 | X_R | X_W | X_EFFECT | X_NVM },
	{ 0xe2, "MFR_WATCHDOG_T_FIRST", 2, 0x00, X_L11 | X_R | X_W | X_EFFECT | X_NVM },
	{ 0xe3, "MFR_WATCHDOG_T", 2, 0x00, X_L11 | X_R | X_W | X_EFFECT | X_NVM },
	{ 0xe4, "MFR_PAGE_FF_MASK", 1, 0x00, X_R | X_W | X_NVM },
	{ 0xe5, "MFR_PADS", 2, 0x00, X_R | X_LIVE },
	{ 0xe6, "MFR_I2C_BASE_ADDRESS", 1, 0x00, X_R | X_W | X_EFFECT | X_DANGER | X_NVM },
	{ 0xe7, "MFR_SPECIAL_ID", 2, 0x00, X_R },
	{ 0xe8, "MFR_IIN_CAL_GAIN", 2, 0x00, X_L11 | X_R | X_W | X_EFFECT | X_NVM | X_SLOW },
	{ 0xe9, "MFR_VOUT_DISCHARGE_THRESHOLD", 2, 0x03, X_L11 | X_R | X_W | X_EFFECT | X_NVM },
	{ 0xea, "MFR_FAULT_LOG_STORE", 0, 0x00, X_SEND | X_DANGER | X_NVM_WRITE | X_SLOW },
	{ 0xeb, "MFR_FAULT_LOG_RESTORE", 0, 0x00, X_SEND | X_DANGER | X_SLOW | X_CLEARS },
	{ 0xec, "MFR_FAULT_LOG_CLEAR", 0, 0x00, X_SEND | X_DANGER | X_NVM_WRITE | X_SLOW | X_CLEARS },
	{ 0xed, "MFR_FAULT_LOG_STATUS", 1, 0x00, X_R | X_LIVE },
	{ 0xee, "MFR_FAULT_LOG", 255, 0x00, X_R | X_BLOCK | X_READ_EFFECT },
	{ 0xef, "MFR_COMMON", 1, 0x00, X_R | X_LIVE },
	{ 0xf6, "MFR_IOUT_CAL_GAIN_TC", 2, 0x03, X_SCALED | X_R | X_W | X_SIGNED | X_EFFECT | X_NVM },
	{ 0xf7, "MFR_RETRY_COUNT", 1, 0x00, X_R | X_W | X_EFFECT | X_NVM },
	{ 0xf8, "MFR_TEMP_1_GAIN", 2, 0x03, X_SCALED | X_R | X_W | X_EFFECT | X_NVM },
	{ 0xf9, "MFR_TEMP_1_OFFSET", 2, 0x03, X_L11 | X_R | X_W | X_EFFECT | X_NVM },
	{ 0xfa, "MFR_IOUT_SENSE_VOLTAGE", 2, 0x03, X_SCALED | X_R | X_LIVE | X_CONTEXT },
	{ 0xfb, "MFR_VOUT_MIN", 2, 0x03, X_L16 | X_R | X_LIVE },
	{ 0xfc, "MFR_VIN_MIN", 2, 0x00, X_L11 | X_R | X_LIVE },
	{ 0xfd, "MFR_TEMPERATURE_1_MIN", 2, 0x03, X_L11 | X_R | X_LIVE },
};

/* Row by row, both ways: every expected row in the driver, and back. */
static void test_rows(unsigned model, const struct row *e, size_t n)
{
	struct ltc297x d;
	const struct ltc297x_reg *r;
	size_t i;
	int ok = 1;
	char name[80];

	fake_dev(&d, model);
	for (i = 0; i < n; i++) {
		r = reg(&d, e[i].name);
		if (!r || r->code != e[i].code || r->size != e[i].size ||
		    r->pages != e[i].pages || r->flags != e[i].flags) {
			printf("    %s: %s", e[i].name, r ? "differs" : "missing");
			if (r)
				printf(" (flags 0x%x, expected 0x%x)", r->flags,
				       e[i].flags);
			printf("\n");
			ok = 0;
		}
	}
	snprintf(name, sizeof(name),
		 "LTC%u: the %u rows of REGISTROS.md, every field", model,
		 (unsigned)n);
	check(name, ok && ltc297x_reg_count(&d) == (int)n);
}

static void test_models(void)
{
	struct ltc297x a, b;
	const struct ltc297x_reg *ra, *rb;
	uint32_t raw = SENT32;
	float v = SENTF;
	int ok, i;

	printf("\nDifferences between the models\n");
	fake_dev(&a, LTC297X_MODEL_LTC2975);
	fake_dev(&b, LTC297X_MODEL_LTC2972);
	test_rows(LTC297X_MODEL_LTC2975, rows_2975, N(rows_2975));
	test_rows(LTC297X_MODEL_LTC2972, rows_2972, N(rows_2972));

	/* 0xB5: a real LTC2975 NACKs it, so only the LTC2972 has it (D17). */
	ok = 1;
	for (i = 0; i < ltc297x_reg_count(&a); i++)
		if (ltc297x_reg_at(&a, i)->code == 0xb5)
			ok = 0;
	check("0xB5: no descriptor in the LTC2975",
	      ok && reg(&a, "MFR_LTC_RESERVED_1") == NULL &&
	      reg(&a, "MFR_FIRST_FAULT") == NULL);
	rb = reg(&b, "MFR_FIRST_FAULT");
	check("0xB5: MFR_FIRST_FAULT, read-only, in the LTC2972",
	      rb && rb->code == 0xb5 && !(rb->flags & LTC297X_REG_W) &&
	      reg(&b, "MFR_LTC_RESERVED_1") == NULL);
	check("the 2975-only commands are not found in the LTC2972",
	      !reg(&b, "IOUT_OC_FAULT_LIMIT") && !reg(&b, "IOUT_OC_FAULT_RESPONSE") &&
	      !reg(&b, "IOUT_UC_FAULT_LIMIT") && !reg(&b, "IOUT_UC_FAULT_RESPONSE") &&
	      !reg(&b, "MFR_CONFIG_LTC2975"));
	check("the 2972-only commands are not found in the LTC2975",
	      !reg(&a, "IOUT_CAL_OFFSET") && !reg(&a, "MFR_STATUS_2") &&
	      !reg(&a, "MFR_PG_CONFIG") && !reg(&a, "MFR_DAC_STARTUP") &&
	      !reg(&a, "MFR_PG_GPO") && !reg(&a, "MFR_CONFIG_LTC2972"));

	/* A descriptor of the other model: refused, nothing written. */
	ra = reg(&a, "IOUT_OC_FAULT_LIMIT");
	ok = ra && rb && ltc297x_read_reg(&a, rb, 0, &raw) == -EOPNOTSUPP &&
	     ltc297x_write_reg(&b, ra, 0, 0) == -EOPNOTSUPP &&
	     ltc297x_decode(&b, reg(&a, "VOUT_COMMAND"), 0x2000, &v) == -EOPNOTSUPP &&
	     ltc297x_read_value(&a, reg(&b, "READ_VOUT"), 0, &v) == -EOPNOTSUPP;
	check("a descriptor of the other model gives -EOPNOTSUPP", ok);
	check("... outputs unchanged", raw == SENT32 && v == SENTF);
}

/* --- values -------------------------------------------------------------- */

struct vec {
	uint16_t raw;
	float val;
};

/* Datasheet examples and defaults (REGISTROS.md sections 3 and 4). */
static const struct vec l11_vecs[] = {
	{ 0xd280, 10.0f }, { 0xba00, 1.0f }, { 0x8000, 0.0f },
	{ 0xd240, 9.0f }, { 0xd3c0, 15.0f }, { 0xd380, 14.0f },
	{ 0xca80, 5.0f }, { 0xb400, -1.0f }, { 0xea08, 65.0f },
	{ 0xe3c0, 60.0f }, { 0xcd80, -5.0f }, { 0xf320, 200.0f },
	{ 0xfb20, 400.0f }, { 0xeb20, 100.0f }, { 0xc200, 2.0f },
	/* Times and temperatures, round values that encode exactly. */
	{ 0xda80, 20.0f }, { 0xdbc0, 30.0f }, { 0xeaf8, 95.0f },
	{ 0xe580, -40.0f },
};

static const struct vec l16_vecs[] = {
	{ 0x2000, 1.0f }, { 0x9800, 4.75f }, { 0x8000, 4.0f },
	{ 0x1800, 0.75f },
};

/* Encodes to raw, but stands for a slightly different value. */
struct near_vec {
	float asked;
	uint16_t raw;
};

static const struct near_vec l16_near[] = {
	{ 1.05f, 0x219a }, { 0.95f, 0x1e66 }, { 1.1f, 0x2333 },
	{ 1.075f, 0x2266 }, { 0.925f, 0x1d9a }, { 0.9f, 0x1ccd },
	{ 0.96f, 0x1eb8 }, { 0.94f, 0x1e14 },
};

static const struct near_vec l11_near[] = {
	{ 3.1f, 0xc31a }, { 2.9f, 0xc2e6 },
};

static int value_vecs(const struct ltc297x *d, const char *name,
		      const struct vec *v, size_t n)
{
	const struct ltc297x_reg *r = reg(d, name);
	uint32_t raw;
	float f;
	size_t i;
	int ok = r != NULL;

	for (i = 0; ok && i < n; i++) {
		ok = ltc297x_decode(d, r, v[i].raw, &f) == 0 && f == v[i].val &&
		     ltc297x_encode(d, r, v[i].val, &raw) == 0 && raw == v[i].raw;
		if (!ok)
			printf("    %s 0x%04X: %g\n", name, v[i].raw, (double)v[i].val);
	}
	return ok;
}

static int near_vecs(const struct ltc297x *d, const char *name,
		     const struct near_vec *v, size_t n, float lsb)
{
	const struct ltc297x_reg *r = reg(d, name);
	uint32_t raw;
	float f;
	size_t i;
	int ok = r != NULL;

	for (i = 0; ok && i < n; i++) {
		ok = ltc297x_encode(d, r, v[i].asked, &raw) == 0 &&
		     raw == v[i].raw && ltc297x_decode(d, r, raw, &f) == 0 &&
		     f - v[i].asked <= lsb / 2 && v[i].asked - f <= lsb / 2;
		if (!ok)
			printf("    %s %g: 0x%04X\n", name, (double)v[i].asked,
			       (unsigned)raw);
	}
	return ok;
}

/*
 * L16 encoding vectors: four voltages times ten factors, computed in float.
 * The expected codes follow the rounding rule of REGISTROS.md section 8
 * (nearest, ties to even), checked there against a datasheet value
 * (1.05 V -> 0x219A, p25).
 */
static const float volts[4] = { 0.55f, 0.75f, 1.2f, 1.8f };
static const float factors[10] = {
	1.0f, 1.40f, 1.37f, 0.63f, 0.60f, 1.35f, 0.65f, 0.96f, 0.94f, 1.8f
};
static const char *const factor_regs[10] = {
	"VOUT_COMMAND", "VOUT_OV_FAULT_LIMIT", "VOUT_OV_WARN_LIMIT",
	"VOUT_UV_WARN_LIMIT", "VOUT_UV_FAULT_LIMIT", "VOUT_MARGIN_HIGH",
	"VOUT_MARGIN_LOW", "POWER_GOOD_ON", "POWER_GOOD_OFF", "VOUT_MAX",
};
static const uint16_t l16_codes[4][10] = {
	{ 0x119a, 0x18a4, 0x181d, 0x0b17, 0x0a8f, 0x17c3, 0x0b71, 0x10e5, 0x108b, 0x1fae },
	{ 0x1800, 0x219a, 0x20e1, 0x0f1f, 0x0e66, 0x2066, 0x0f9a, 0x170a, 0x168f, 0x2b33 },
	{ 0x2666, 0x35c3, 0x349c, 0x1831, 0x170a, 0x33d7, 0x18f6, 0x24dd, 0x2419, 0x451f },
	{ 0x399a, 0x50a4, 0x4ee9, 0x244a, 0x228f, 0x4dc3, 0x2571, 0x374c, 0x3625, 0x67ae },
};

static void test_values(unsigned model)
{
	struct ltc297x d;
	const struct ltc297x_reg *r;
	uint32_t raw, back;
	float f, g;
	unsigned i, j;
	int ok;
	char name[80];

	fake_dev(&d, model);
	printf("\nValues, LTC%u\n", model);
	check("L11 vectors (VIN_ON)",
	      value_vecs(&d, "VIN_ON", l11_vecs, N(l11_vecs)));
	check("L11 limits that round: 3.1 -> 0xC31A, 2.9 -> 0xC2E6",
	      near_vecs(&d, "VIN_OFF", l11_near, N(l11_near), 1.0f / 256));
	check("L16 datasheet vectors (VOUT_COMMAND)",
	      value_vecs(&d, "VOUT_COMMAND", l16_vecs, N(l16_vecs)));
	check("L16 defaults that round, within half an LSB",
	      near_vecs(&d, "VOUT_MAX", l16_near, N(l16_near), 1.0f / 8192));

	ok = 1;
	for (i = 0; i < 4; i++)
		for (j = 0; j < 10; j++) {
			r = reg(&d, factor_regs[j]);
			if (!r || ltc297x_encode(&d, r, volts[i] * factors[j],
						 &raw) || raw != l16_codes[i][j]) {
				printf("    %g V x %g: 0x%04X, expected 0x%04X\n",
				       (double)volts[i], (double)factors[j],
				       (unsigned)raw, l16_codes[i][j]);
				ok = 0;
			}
		}
	check("L16 vectors: 40 voltage codes", ok);

	/* Every code of every physical format: decode, encode, same code. */
	{
		static const char *const regs[] = {
			"VIN_ON", "VOUT_COMMAND", "MFR_TEMP_1_GAIN",
			"MFR_IIN_CAL_GAIN_TC", "MFR_READ_IOUT",
			"MFR_IOUT_SENSE_VOLTAGE",
		};
		for (j = 0; j < N(regs); j++) {
			r = reg(&d, regs[j]);
			if (!r || (r->flags & LTC297X_REG_CONTEXT) ||
			    (r->flags & LTC297X_REG_FMT_MASK) ==
				    LTC297X_REG_FMT_RAW)
				continue;
			ok = 1;
			for (i = 0; i < 65536; i++) {
				if (ltc297x_decode(&d, r, i, &f) ||
				    ltc297x_encode(&d, r, f, &back) ||
				    ltc297x_decode(&d, r, back, &g) || g != f) {
					ok = 0;
					break;
				}
				/* L11 has several codes per value; the rest one. */
				if ((r->flags & LTC297X_REG_FMT_MASK) !=
				    LTC297X_REG_FMT_L11 && back != i) {
					ok = 0;
					break;
				}
			}
			snprintf(name, sizeof(name),
				 "%s: 65536 codes decode and encode back", regs[j]);
			check(name, ok);
		}
	}

	r = reg(&d, "MFR_TEMP_1_GAIN");
	check("MFR_TEMP_1_GAIN 0x4000 = 1.0 (2^-14)",
	      ltc297x_decode(&d, r, 0x4000, &f) == 0 && f == 1.0f &&
	      ltc297x_encode(&d, r, 1.0f, &raw) == 0 && raw == 0x4000);
	r = reg(&d, "MFR_IIN_CAL_GAIN_TC");
	check("MFR_IIN_CAL_GAIN_TC 0x0F3C = 3900 ppm, 0xFFFF = -1",
	      ltc297x_decode(&d, r, 0x0f3c, &f) == 0 && f == 3900.0f &&
	      ltc297x_decode(&d, r, 0xffff, &f) == 0 && f == -1.0f &&
	      ltc297x_encode(&d, r, -1.0f, &raw) == 0 && raw == 0xffff);
	r = reg(&d, "MFR_READ_IOUT");
	check("MFR_READ_IOUT: 2.5 mA per code, signed, +-81920 mA",
	      ltc297x_decode(&d, r, 4, &f) == 0 && f == 10.0f &&
	      ltc297x_decode(&d, r, 0xffff, &f) == 0 && f == -2.5f &&
	      ltc297x_decode(&d, r, 0x8000, &f) == 0 && f == -81920.0f &&
	      ltc297x_decode(&d, r, 0x7fff, &f) == 0 && f == 81917.5f);
	r = reg(&d, "MFR_IOUT_SENSE_VOLTAGE");
	if (model == LTC297X_MODEL_LTC2975)
		check("MFR_IOUT_SENSE_VOLTAGE: 8192 codes = 25 mV",
		      ltc297x_decode(&d, r, 8192, &f) == 0 && f > 0.024999f &&
		      f < 0.025001f);
	else
		check("MFR_IOUT_SENSE_VOLTAGE (LTC2972): CONTEXT, decode/encode -EOPNOTSUPP",
		      (r->flags & LTC297X_REG_CONTEXT) &&
		      ltc297x_decode(&d, r, 8192, &f) == -EOPNOTSUPP &&
		      ltc297x_encode(&d, r, 0.01f, &raw) == -EOPNOTSUPP);

	f = SENTF;
	ok = ltc297x_decode(&d, reg(&d, "MFR_VIN_PEAK"), 0x7c00, &f) == -ENODATA &&
	     ltc297x_decode(&d, reg(&d, "MFR_VIN_MIN"), 0x7bff, &f) == -ENODATA &&
	     ltc297x_decode(&d, reg(&d, "MFR_IOUT_PEAK"), 0x7c00, &f) == -ENODATA &&
	     ltc297x_decode(&d, reg(&d, "MFR_TEMPERATURE_1_PEAK"), 0x7c00, &f) ==
		     -ENODATA &&
	     ltc297x_decode(&d, reg(&d, "MFR_TEMPERATURE_1_MIN"), 0x7bff, &f) ==
		     -ENODATA &&
	     ltc297x_decode(&d, reg(&d, "MFR_VOUT_MIN"), 0xffff, &f) ==
		     -ENODATA && f == SENTF;
	check("peak 0x7C00, minimum 0x7BFF, MFR_VOUT_MIN 0xFFFF: -ENODATA", ok);
	check("MFR_VOUT_PEAK 0xF800 is 7.75 V (REGISTROS.md D9: measure)",
	      ltc297x_decode(&d, reg(&d, "MFR_VOUT_PEAK"), 0xf800, &f) == 0 &&
	      f == 7.75f);
	check("a peak that holds a sample decodes",
	      ltc297x_decode(&d, reg(&d, "MFR_VIN_PEAK"), 0xd280, &f) == 0 &&
	      f == 10.0f);

	f = SENTF;
	raw = SENT32;
	ok = ltc297x_decode(&d, reg(&d, "STATUS_WORD"), 0, &f) == -EOPNOTSUPP &&
	     ltc297x_decode(&d, reg(&d, "CLEAR_FAULTS"), 0, &f) == -EOPNOTSUPP &&
	     ltc297x_decode(&d, reg(&d, "MFR_EIN"), 0, &f) == -EOPNOTSUPP &&
	     ltc297x_encode(&d, reg(&d, "MFR_DAC"), 1.0f, &raw) == -EOPNOTSUPP;
	check("no physical format: -EOPNOTSUPP", ok);
	ok = ltc297x_decode(&d, reg(&d, "VIN_ON"), 0x10000, &f) == -ERANGE &&
	     ltc297x_encode(&d, reg(&d, "VOUT_COMMAND"), -0.001f, &raw) == -ERANGE &&
	     ltc297x_encode(&d, reg(&d, "VOUT_COMMAND"), 8.0f, &raw) == -ERANGE &&
	     ltc297x_encode(&d, reg(&d, "VIN_ON"), 1e12f, &raw) == -ERANGE &&
	     ltc297x_encode(&d, reg(&d, "MFR_READ_IOUT"), 81920.0f, &raw) == -ERANGE &&
	     ltc297x_encode(&d, reg(&d, "MFR_TEMP_1_GAIN"), -0.1f, &raw) == -ERANGE;
	check("out of range: -ERANGE", ok);
	f = 0.0f;
	ok = ltc297x_encode(&d, reg(&d, "VIN_ON"), f / f, &raw) == -EINVAL &&
	     ltc297x_encode(&d, reg(&d, "VOUT_COMMAND"), f / f, &raw) == -EINVAL &&
	     ltc297x_encode(&d, reg(&d, "MFR_TEMP_1_GAIN"), f / f, &raw) == -EINVAL;
	check("NaN: -EINVAL", ok);
	f = SENTF;
	ok = ltc297x_decode(&d, reg(&d, "VIN_ON"), 0x8000, NULL) == -EINVAL &&
	     ltc297x_encode(&d, reg(&d, "VIN_ON"), 1.0f, NULL) == -EINVAL &&
	     ltc297x_decode(&d, NULL, 0x8000, &f) == -EINVAL;
	check("NULL output or descriptor: -EINVAL", ok);
	check("... every output unchanged", raw == SENT32 && f == SENTF);
}

/* --- argument checks ----------------------------------------------------- */

/* Every function with an instance that init never filled: -EINVAL. */
static void test_no_instance(void)
{
	struct ltc297x z, a;
	const struct ltc297x_reg *r;
	struct ltc297x_vout vo;
	struct ltc297x_ton to;
	struct ltc297x_temp_limits tl;
	struct ltc297x_vin vi;
	struct ltc297x_telemetry te;
	struct ltc297x_input in;
	uint32_t raw = SENT32;
	uint8_t buf[16];
	size_t len = 99;
	float f = SENTF;
	int ok, k;

	printf("\nInstance without magic\n");
	fake_dev(&a, LTC297X_MODEL_LTC2975);
	r = reg(&a, "VOUT_COMMAND");
	memset(buf, 0xa5, sizeof(buf));
	memset(&vo, 0xa5, sizeof(vo));
	memset(&to, 0xa5, sizeof(to));
	memset(&tl, 0xa5, sizeof(tl));
	memset(&vi, 0xa5, sizeof(vi));
	memset(&te, 0xa5, sizeof(te));
	memset(&in, 0xa5, sizeof(in));

	/* Zeroed (C.calloc), then a wrong magic, then an inconsistent one. */
	for (k = 0; k < 4; k++) {
		struct ltc297x *p = &z;

		memset(&z, 0, sizeof(z));
		if (k == 1) {
			fake_dev(&z, LTC297X_MODEL_LTC2975);
			z.magic ^= 1;
		} else if (k == 2) {
			fake_dev(&z, LTC297X_MODEL_LTC2975);
			z.channels = 2;
		} else if (k == 3) {
			p = NULL;
		}
		ok = ltc297x_reg_count(p) == -EINVAL &&
		     ltc297x_reg_at(p, 0) == NULL &&
		     ltc297x_reg_find(p, "VOUT_COMMAND") == NULL &&
		     ltc297x_read_reg(p, r, 0, &raw) == -EINVAL &&
		     ltc297x_write_reg(p, r, 0, 0x2000) == -EINVAL &&
		     ltc297x_update_reg(p, r, 0, 0xff, 0) == -EINVAL &&
		     ltc297x_decode(p, r, 0x2000, &f) == -EINVAL &&
		     ltc297x_encode(p, r, 1.0f, &raw) == -EINVAL &&
		     ltc297x_read_value(p, r, 0, &f) == -EINVAL &&
		     ltc297x_write_value(p, r, 0, 1.0f) == -EINVAL &&
		     ltc297x_read_block(p, reg(&a, "MFR_EIN"), 0, buf, 16, &len) == -EINVAL &&
		     ltc297x_get_vout(p, 0, &vo) == -EINVAL &&
		     ltc297x_set_vout(p, 0, &vo) == -EINVAL &&
		     ltc297x_get_ton(p, 0, &to) == -EINVAL &&
		     ltc297x_set_ton(p, 0, &to) == -EINVAL &&
		     ltc297x_get_temp_limits(p, 0, &tl) == -EINVAL &&
		     ltc297x_set_temp_limits(p, 0, &tl) == -EINVAL &&
		     ltc297x_get_vin(p, &vi) == -EINVAL &&
		     ltc297x_set_vin(p, &vi) == -EINVAL &&
		     ltc297x_read_telemetry(p, 0, &te) == -EINVAL &&
		     ltc297x_read_input(p, &in) == -EINVAL;
		check(k == 0 ? "zeroed instance: every function gives -EINVAL" :
		      k == 1 ? "wrong magic: every function gives -EINVAL" :
		      k == 2 ? "channels that do not match the model: -EINVAL" :
			       "NULL instance: every function gives -EINVAL", ok);
	}
	ok = raw == SENT32 && f == SENTF && len == 99 && buf[0] == 0xa5 &&
	     buf[15] == 0xa5;
	check("... every output unchanged", ok);
}

static int same_bytes(const void *p, size_t n, unsigned char c)
{
	const unsigned char *b = p;
	size_t i;

	for (i = 0; i < n; i++)
		if (b[i] != c)
			return 0;
	return 1;
}

/* Calls that must be refused before the bus, on an instance of model. */
static void test_arguments(unsigned model)
{
	struct ltc297x d, copy;
	struct ltc297x_reg fake;
	const struct ltc297x_reg *vc, *ro, *send, *blk, *np, *byte;
	struct ltc297x_vout vo;
	struct ltc297x_ton to;
	struct ltc297x_temp_limits tl;
	struct ltc297x_vin vi;
	struct ltc297x_telemetry te;
	struct ltc297x_input in;
	uint32_t raw = SENT32;
	uint8_t buf[300];
	size_t len = 99;
	float f = SENTF, nan;
	int ok, pages = model == LTC297X_MODEL_LTC2975 ? 4 : 2;
	unsigned ch = (unsigned)pages;

	printf("\nArgument checks, LTC%u (instance without a bus)\n", model);
	fake_dev(&d, model);
	vc = reg(&d, "VOUT_COMMAND");
	ro = reg(&d, "READ_VOUT");
	send = reg(&d, "CLEAR_FAULTS");
	blk = reg(&d, "MFR_EIN");
	np = reg(&d, "USER_DATA_04");
	byte = reg(&d, "OPERATION");
	fake = *vc;
	memset(buf, 0xa5, sizeof(buf));
	nan = 0.0f;
	nan = nan / nan;

	ok = ltc297x_read_reg(&d, NULL, 0, &raw) == -EINVAL &&
	     ltc297x_read_reg(&d, &fake, 0, &raw) == -EINVAL &&
	     ltc297x_write_reg(&d, &fake, 0, 0) == -EINVAL &&
	     ltc297x_decode(&d, &fake, 0, &f) == -EINVAL;
	check("NULL or a copied descriptor: -EINVAL", ok);
	ok = ltc297x_read_reg(&d, vc, 0, NULL) == -EINVAL &&
	     ltc297x_read_value(&d, vc, 0, NULL) == -EINVAL &&
	     ltc297x_read_block(&d, blk, 0, NULL, 12, &len) == -EINVAL &&
	     ltc297x_read_block(&d, blk, 0, buf, 12, NULL) == -EINVAL;
	check("NULL outputs: -EINVAL", ok);
	ok = ltc297x_read_reg(&d, vc, -1, &raw) == -EINVAL &&
	     ltc297x_read_reg(&d, vc, pages, &raw) == -EINVAL &&
	     ltc297x_read_reg(&d, vc, 0xff, &raw) == -EINVAL &&
	     ltc297x_read_reg(&d, vc, 32, &raw) == -EINVAL &&
	     ltc297x_read_reg(&d, np, 1, &raw) == -EINVAL &&
	     ltc297x_read_reg(&d, np, -1, &raw) == -EINVAL &&
	     ltc297x_write_reg(&d, vc, pages, 0) == -EINVAL &&
	     ltc297x_write_reg(&d, vc, LTC297X_PAGE_ALL, 0) == -EINVAL &&
	     ltc297x_write_reg(&d, np, LTC297X_PAGE_ALL, 0) == -EINVAL &&
	     ltc297x_write_reg(&d, np, 1, 0) == -EINVAL &&
	     ltc297x_update_reg(&d, byte, LTC297X_PAGE_ALL, 0x1, 0) == -EINVAL &&
	     ltc297x_read_value(&d, vc, pages, &f) == -EINVAL &&
	     ltc297x_write_value(&d, vc, -1, 1.0f) == -EINVAL &&
	     ltc297x_read_block(&d, blk, 1, buf, 12, &len) == -EINVAL;
	check("pages not valid for the register or model: -EINVAL", ok);
	if (model == LTC297X_MODEL_LTC2972)
		check("LTC2972 READ_IIN: page 0 only",
		      ltc297x_read_reg(&d, reg(&d, "READ_IIN"), 1, &raw) == -EINVAL);
	ok = ltc297x_write_reg(&d, ro, 0, 0) == -EACCES &&
	     ltc297x_write_reg(&d, reg(&d, "MFR_SPECIAL_ID"), 0, 0) == -EACCES &&
	     ltc297x_write_reg(&d, blk, 0, 0) == -EACCES &&
	     ltc297x_write_value(&d, ro, 0, 1.0f) == -EACCES &&
	     ltc297x_read_reg(&d, send, 0, &raw) == -EACCES &&
	     ltc297x_update_reg(&d, ro, 0, 0xff, 0) == -EACCES &&
	     ltc297x_update_reg(&d, send, 0, 0, 0) == -EACCES;
	check("read-only written, send byte read: -EACCES", ok);
	ok = ltc297x_write_reg(&d, byte, 0, 0x100) == -ERANGE &&
	     ltc297x_write_reg(&d, vc, 0, 0x10000) == -ERANGE &&
	     ltc297x_write_reg(&d, send, 0, 1) == -ERANGE &&
	     ltc297x_update_reg(&d, byte, 0, 0x100, 0) == -ERANGE &&
	     ltc297x_update_reg(&d, np, 0, 0x10000, 0) == -ERANGE &&
	     ltc297x_write_value(&d, vc, 0, -1.0f) == -ERANGE &&
	     ltc297x_write_value(&d, vc, 0, 9.0f) == -ERANGE;
	check("values that do not fit: -ERANGE", ok);
	ok = ltc297x_update_reg(&d, np, 0, 0x00ff, 0x0100) == -EINVAL &&
	     ltc297x_write_value(&d, vc, 0, nan) == -EINVAL;
	check("update_reg val outside mask, NaN value: -EINVAL", ok);
	ok = ltc297x_read_reg(&d, blk, 0, &raw) == -EMSGSIZE &&
	     ltc297x_read_block(&d, blk, 0, buf, 11, &len) == -EMSGSIZE &&
	     ltc297x_read_block(&d, reg(&d, "MFR_FAULT_LOG"), 0, buf, 254, &len) ==
		     -EMSGSIZE &&
	     ltc297x_read_block(&d, vc, 0, buf, 300, &len) == -EINVAL;
	check("block: read_reg, short buffer -EMSGSIZE; not a block -EINVAL", ok);
	ok = ltc297x_read_value(&d, reg(&d, "STATUS_WORD"), 0, &f) == -EOPNOTSUPP &&
	     ltc297x_write_value(&d, np, 0, 1.0f) == -EOPNOTSUPP;
	check("read_value/write_value without a format: -EOPNOTSUPP", ok);

	memset(&vo, 0xa5, sizeof(vo));
	memset(&to, 0xa5, sizeof(to));
	memset(&tl, 0xa5, sizeof(tl));
	memset(&vi, 0xa5, sizeof(vi));
	memset(&te, 0xa5, sizeof(te));
	memset(&in, 0xa5, sizeof(in));
	ok = ltc297x_get_vout(&d, ch, &vo) == -EINVAL &&
	     ltc297x_get_ton(&d, ch, &to) == -EINVAL &&
	     ltc297x_get_temp_limits(&d, ch, &tl) == -EINVAL &&
	     ltc297x_read_telemetry(&d, ch, &te) == -EINVAL &&
	     ltc297x_get_vout(&d, 0, NULL) == -EINVAL &&
	     ltc297x_get_ton(&d, 0, NULL) == -EINVAL &&
	     ltc297x_get_temp_limits(&d, 0, NULL) == -EINVAL &&
	     ltc297x_get_vin(&d, NULL) == -EINVAL &&
	     ltc297x_read_telemetry(&d, 0, NULL) == -EINVAL &&
	     ltc297x_read_input(&d, NULL) == -EINVAL &&
	     ltc297x_set_vout(&d, 0, NULL) == -EINVAL &&
	     ltc297x_set_ton(&d, 0, NULL) == -EINVAL &&
	     ltc297x_set_temp_limits(&d, 0, NULL) == -EINVAL &&
	     ltc297x_set_vin(&d, NULL) == -EINVAL;
	check("functional: channel out of range or NULL: -EINVAL", ok);
	ok = same_bytes(&vo, sizeof(vo), 0xa5) && same_bytes(&to, sizeof(to), 0xa5) &&
	     same_bytes(&tl, sizeof(tl), 0xa5) && same_bytes(&te, sizeof(te), 0xa5);
	check("... outputs unchanged", ok);

	/* A sane window, then one field broken at a time. */
	vo.command_v = 1.0f;
	vo.max_v = 1.8f;
	vo.ov_fault_v = 1.4f;
	vo.ov_warn_v = 1.37f;
	vo.margin_high_v = 1.35f;
	vo.margin_low_v = 0.65f;
	vo.power_good_on_v = 0.96f;
	vo.power_good_off_v = 0.94f;
	vo.uv_warn_v = 0.63f;
	vo.uv_fault_v = 0.6f;
	{
		struct ltc297x_vout b = vo;

		b.uv_fault_v = 1.0f;
		ok = ltc297x_set_vout(&d, 0, &b) == -EINVAL;
		b = vo;
		b.power_good_on_v = 1.2f;
		ok = ok && ltc297x_set_vout(&d, 0, &b) == -EINVAL;
		b = vo;
		b.ov_warn_v = 0.99f;
		ok = ok && ltc297x_set_vout(&d, 0, &b) == -EINVAL;
		b = vo;
		b.max_v = 0.5f;
		ok = ok && ltc297x_set_vout(&d, 0, &b) == -EINVAL;
		check("set_vout: a limit on the wrong side of command: -EINVAL", ok);
		b = vo;
		b.margin_low_v = nan;
		ok = ltc297x_set_vout(&d, 0, &b) == -EINVAL;
		b = vo;
		b.uv_fault_v = -0.1f;
		ok = ok && ltc297x_set_vout(&d, 0, &b) == -ERANGE;
		b = vo;
		b.max_v = 8.5f;
		ok = ok && ltc297x_set_vout(&d, 0, &b) == -ERANGE;
		check("set_vout: NaN -EINVAL, out of L16 range -ERANGE", ok);
		check("set_vout: channel out of range -EINVAL",
		      ltc297x_set_vout(&d, ch, &vo) == -EINVAL);
	}
	tl.ot_fault_c = 100.0f;
	tl.ot_warn_c = 95.0f;
	tl.ut_warn_c = 0.0f;
	tl.ut_fault_c = -40.0f;
	{
		struct ltc297x_temp_limits b = tl;

		b.ut_warn_c = 96.0f;
		ok = ltc297x_set_temp_limits(&d, 0, &b) == -EINVAL;
		b = tl;
		b.ot_fault_c = nan;
		ok = ok && ltc297x_set_temp_limits(&d, 0, &b) == -EINVAL;
		ok = ok && ltc297x_set_temp_limits(&d, ch, &tl) == -EINVAL;
		check("set_temp_limits: ut above ot, NaN, channel: -EINVAL", ok);
	}
	vi.on_v = 2.9f;
	vi.off_v = 3.1f;
	ok = ltc297x_set_vin(&d, &vi) == -EINVAL;
	vi.on_v = 3.1f;
	vi.off_v = 3.1f;
	ok = ok && ltc297x_set_vin(&d, &vi) == -EINVAL;
	vi.off_v = nan;
	ok = ok && ltc297x_set_vin(&d, &vi) == -EINVAL;
	check("set_vin: off not below on, NaN: -EINVAL", ok);
	to.rise_ms = nan;
	to.max_fault_ms = 30.0f;
	ok = ltc297x_set_ton(&d, 0, &to) == -EINVAL;
	to.rise_ms = 20.0f;
	to.max_fault_ms = -1e12f;
	ok = ok && ltc297x_set_ton(&d, 0, &to) == -ERANGE &&
	     ltc297x_set_ton(&d, ch, &to) == -EINVAL;
	to.rise_ms = -1.0f;
	to.max_fault_ms = 30.0f;
	ok = ok && ltc297x_set_ton(&d, 0, &to) == -EINVAL;
	check("set_ton: NaN, negative -EINVAL; out of range -ERANGE", ok);

	ok = raw == SENT32 && f == SENTF && len == 99 &&
	     same_bytes(buf, sizeof(buf), 0xa5);
	check("... every output unchanged", ok);

	/* init: invalid arguments never reach the bus. */
	copy = d;
	ok = ltc297x_init(NULL, FAKE_BUS, 0x5c) == -EINVAL &&
	     ltc297x_init(&d, NULL, 0x5c) == -EINVAL &&
	     ltc297x_init(&d, FAKE_BUS, 0x00) == -EINVAL &&
	     ltc297x_init(&d, FAKE_BUS, 0x07) == -EINVAL &&
	     ltc297x_init(&d, FAKE_BUS, 0x0c) == -EINVAL &&
	     ltc297x_init(&d, FAKE_BUS, 0x5b) == -EINVAL &&
	     ltc297x_init(&d, FAKE_BUS, 0x78) == -EINVAL &&
	     ltc297x_init(&d, FAKE_BUS, 0x15c) == -EINVAL;
	check("init: NULL, reserved, global 0x5B and alert 0x0C: -EINVAL", ok);
	check("... instance unchanged", memcmp(&copy, &d, sizeof(d)) == 0);
}

static void test_version(void)
{
	char want[32];

	printf("\nVersion\n");
	snprintf(want, sizeof(want), "%d.%d.%d+", LTC297X_VERSION_MAJOR,
		 LTC297X_VERSION_MINOR, LTC297X_VERSION_PATCH);
	check("ltc297x_version() matches the header",
	      strncmp(ltc297x_version(), want, strlen(want)) == 0);
}

static void pure_tests(void)
{
	test_version();
	test_table(LTC297X_MODEL_LTC2975);
	test_table(LTC297X_MODEL_LTC2972);
	test_models();
	test_values(LTC297X_MODEL_LTC2975);
	test_values(LTC297X_MODEL_LTC2972);
	test_no_instance();
	test_arguments(LTC297X_MODEL_LTC2975);
	test_arguments(LTC297X_MODEL_LTC2972);
}

#ifndef LTC297X_PURE_ONLY
int main(void)
{
	int fd = open("/dev/null", O_RDWR);

	/* A call that hangs on the fake bus must fail the build, not hang it. */
	alarm(60);

	/* Descriptor 0 on /dev/null: see the top of this file. */
	if (fd < 0 || (fd != 0 && dup2(fd, 0) < 0)) {
		printf("cannot put /dev/null on descriptor 0\n");
		return 1;
	}
	if (fd != 0)
		close(fd);
	printf("test_ltc297x %s\n", ltc297x_version());
	pure_tests();
	printf("\nRESULT: %s (%d failed)\n", failures ? "FAIL" : "PASS",
	       failures);
	return failures ? 1 : 0;
}
#endif
