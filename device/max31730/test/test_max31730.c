/*
 * test_max31730 - PC tests of what max31730 does without a bus: the
 * register table, every value format (through src/format.h for the
 * temperature format, whose public decode needs EXTRANGE from the chip),
 * and every argument check (none of those calls may reach the bus). The
 * bus functions are tested on the board (max31730_check), which includes
 * this file with MAX31730_PURE_ONLY defined to run the same checks there.
 *
 * An initialized instance without a chip is built with the private magic
 * (src/private.h): nothing new in the public header. Its bus is a zeroed
 * buffer that is not an open adapter; sound validation never touches it.
 * If a check were missing, i2c would take its zeroed mutex and ioctl()
 * descriptor 0, which main() points at /dev/null: -ENOTTY, a FAIL.
 *
 * The references are typed from device/max31730/REGISTROS.md, not taken
 * from src/.
 */
#ifndef MAX31730_PURE_ONLY
#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "max31730.h"

static int failures;

static void check(const char *name, int ok)
{
	printf("  %-60s %s\n", name, ok ? "ok" : "FAIL");
	if (!ok)
		failures++;
}
#endif

#include "../src/private.h"
#include "../src/format.h"

#define SENT32 0xa5a5a5a5u
#define SENTF 1234.5f
#define SENT16 0xa5a5u
#define SENT8 0xa5u

static union {
	long double ld;
	void *p;
	long long ll;
	unsigned char b[65536];
} fake_bus_mem;

#define FAKE_BUS ((struct i2c *)(void *)&fake_bus_mem)

/* An initialized instance, without a chip. */
static void fake_dev(struct max31730 *d)
{
	memset(d, 0, sizeof(*d));
	d->bus = FAKE_BUS;
	d->addr = 0x1c;
	d->revision = 0x01;
	d->magic = MAX31730_MAGIC;
}

static const struct max31730_reg *reg(const struct max31730 *d,
				      const char *name)
{
	return max31730_reg_find(d, name);
}

#define N(a) (sizeof(a) / sizeof((a)[0]))

/* --- table --------------------------------------------------------------- */

/*
 * Every row of REGISTROS.md section 4, one per value: generated once by a
 * script (outside the repository) with its own rules, and pasted here. The
 * rules: an MSB row opens a 2-byte value named without " MSB", its LSB row
 * is dropped; the name in capitals, every run of other characters one
 * '_'; R always, W when L/E is R/W; T16 -> SCALED, SIGNED, CONTEXT;
 * Ofs -> the chip's OFFSET; Ideal -> the chip's IDEALITY; Bits,
 * ID and Beta -> RAW; VIVO -> LIVE; BORRA -> READ_EFFECT; RESET -> DANGER;
 * writable with THERM, MED or CONV -> EFFECT; unit degrees C as the table.
 */
#define X_R MAX31730_REG_R
#define X_W MAX31730_REG_W
#define X_SCALED MAX31730_REG_FMT_SCALED
#define X_SIGNED MAX31730_REG_SIGNED
#define X_LIVE MAX31730_REG_LIVE
#define X_EFFECT MAX31730_REG_EFFECT
#define X_DANGER MAX31730_REG_DANGER
#define X_READ_EFFECT MAX31730_REG_READ_EFFECT
#define X_CONTEXT MAX31730_REG_CONTEXT
#define X_OFFSET MAX31730_REG_FMT_OFFSET
#define X_IDEALITY MAX31730_REG_FMT_IDEALITY
#define U_NONE ""
#define U_C "\xc2\xb0" "C"

struct row {
	unsigned code;
	const char *name;
	const char *unit;
	unsigned size, flags;
};

/* 32 rows */
static const struct row rows[] = {
	{ 0x00, "LOCAL_TEMPERATURE", U_C, 2, X_R | X_SCALED | X_SIGNED | X_CONTEXT | X_LIVE },
	{ 0x02, "REMOTE_1_TEMPERATURE", U_C, 2, X_R | X_SCALED | X_SIGNED | X_CONTEXT | X_LIVE },
	{ 0x04, "REMOTE_2_TEMPERATURE", U_C, 2, X_R | X_SCALED | X_SIGNED | X_CONTEXT | X_LIVE },
	{ 0x06, "REMOTE_3_TEMPERATURE", U_C, 2, X_R | X_SCALED | X_SIGNED | X_CONTEXT | X_LIVE },
	{ 0x10, "HIGHEST_TEMPERATURE", U_C, 2, X_R | X_SCALED | X_SIGNED | X_CONTEXT | X_LIVE },
	{ 0x12, "HIGHEST_TEMPERATURE_ENABLE", U_NONE, 1, X_R | X_W },
	{ 0x13, "CONFIGURATION", U_NONE, 1, X_R | X_W | X_DANGER | X_EFFECT },
	{ 0x14, "CUSTOM_IDEALITY_FACTOR", U_NONE, 1, X_R | X_W | X_IDEALITY | X_EFFECT },
	{ 0x15, "CUSTOM_IDEALITY_ENABLE", U_NONE, 1, X_R | X_W | X_EFFECT },
	{ 0x16, "CUSTOM_OFFSET", U_C, 1, X_R | X_W | X_OFFSET | X_EFFECT },
	{ 0x17, "CUSTOM_OFFSET_ENABLE", U_NONE, 1, X_R | X_W | X_EFFECT },
	{ 0x18, "FILTER_ENABLE", U_NONE, 1, X_R | X_W | X_EFFECT },
	{ 0x19, "BETA_COMPENSATION_ENABLE", U_NONE, 1, X_R | X_W | X_EFFECT },
	{ 0x1a, "BETA_VALUE_CHANNEL_1", U_NONE, 1, X_R | X_LIVE },
	{ 0x1b, "BETA_VALUE_CHANNEL_2", U_NONE, 1, X_R | X_LIVE },
	{ 0x1c, "BETA_VALUE_CHANNEL_3", U_NONE, 1, X_R | X_LIVE },
	{ 0x20, "LOCAL_THERMAL_HIGH_LIMIT", U_C, 2, X_R | X_W | X_SCALED | X_SIGNED | X_CONTEXT | X_EFFECT },
	{ 0x22, "REMOTE_1_THERMAL_HIGH_LIMIT", U_C, 2, X_R | X_W | X_SCALED | X_SIGNED | X_CONTEXT | X_EFFECT },
	{ 0x24, "REMOTE_2_THERMAL_HIGH_LIMIT", U_C, 2, X_R | X_W | X_SCALED | X_SIGNED | X_CONTEXT | X_EFFECT },
	{ 0x26, "REMOTE_3_THERMAL_HIGH_LIMIT", U_C, 2, X_R | X_W | X_SCALED | X_SIGNED | X_CONTEXT | X_EFFECT },
	{ 0x30, "THERMAL_LOW_LIMIT_ALL_CHANNELS", U_C, 2, X_R | X_W | X_SCALED | X_SIGNED | X_CONTEXT | X_EFFECT },
	{ 0x32, "THERMAL_STATUS_HIGH_TEMPERATURE", U_NONE, 1, X_R | X_LIVE | X_READ_EFFECT },
	{ 0x33, "THERMAL_STATUS_LOW_TEMPERATURE", U_NONE, 1, X_R | X_LIVE | X_READ_EFFECT },
	{ 0x34, "THERM_MASK", U_NONE, 1, X_R | X_W | X_EFFECT },
	{ 0x35, "TEMPERATURE_CHANNEL_ENABLE", U_NONE, 1, X_R | X_W | X_EFFECT },
	{ 0x36, "DIODE_FAULT_STATUS", U_NONE, 1, X_R | X_LIVE | X_READ_EFFECT },
	{ 0x40, "LOCAL_REFERENCE_TEMPERATURE", U_C, 2, X_R | X_W | X_SCALED | X_SIGNED | X_CONTEXT },
	{ 0x42, "REMOTE_1_REFERENCE_TEMPERATURE", U_C, 2, X_R | X_W | X_SCALED | X_SIGNED | X_CONTEXT },
	{ 0x44, "REMOTE_2_REFERENCE_TEMPERATURE", U_C, 2, X_R | X_W | X_SCALED | X_SIGNED | X_CONTEXT },
	{ 0x46, "REMOTE_3_REFERENCE_TEMPERATURE", U_C, 2, X_R | X_W | X_SCALED | X_SIGNED | X_CONTEXT },
	{ 0x50, "MANUFACTURER_ID", U_NONE, 1, X_R },
	{ 0x51, "REVISION_CODE", U_NONE, 1, X_R },
};

/* The register map of REGISTROS.md section 4: the 46 byte addresses. */
static int in_map(unsigned a)
{
	return a <= 0x07 || (a >= 0x10 && a <= 0x1c) ||
	       (a >= 0x20 && a <= 0x27) || (a >= 0x30 && a <= 0x36) ||
	       (a >= 0x40 && a <= 0x47) || a == 0x50 || a == 0x51;
}

#define KNOWN_FLAGS                                                         \
	(MAX31730_REG_R | MAX31730_REG_W | MAX31730_REG_FMT_MASK |          \
	 MAX31730_REG_SIGNED | MAX31730_REG_LIVE | MAX31730_REG_EFFECT |    \
	 MAX31730_REG_DANGER | MAX31730_REG_READ_EFFECT |                   \
	 MAX31730_REG_CONTEXT)

/* The shape of one descriptor: access, size, format and flags agree. */
static int shape_ok(const struct max31730_reg *r)
{
	unsigned f = r->flags, fmt = f & MAX31730_REG_FMT_MASK;
	int chip = fmt == MAX31730_REG_FMT_OFFSET ||
		   fmt == MAX31730_REG_FMT_IDEALITY;
	int ok = r->name && r->name[0] && r->unit && in_map(r->code);

	ok = ok && !(f & ~KNOWN_FLAGS) && (f & MAX31730_REG_R) && r->pages == 0;
	ok = ok && (fmt == MAX31730_REG_FMT_RAW || fmt == MAX31730_REG_FMT_SCALED ||
		    chip);
	ok = ok && (r->size == 1 || (r->size == 2 && r->code % 2 == 0 &&
				     in_map(r->code + 1)));
	if (chip)
		ok = ok && r->size == 1;
	if (fmt == MAX31730_REG_FMT_SCALED)
		ok = ok && r->size == 2 && (f & MAX31730_REG_SIGNED) &&
		     (f & MAX31730_REG_CONTEXT);
	if (f & (MAX31730_REG_SIGNED | MAX31730_REG_CONTEXT))
		ok = ok && fmt == MAX31730_REG_FMT_SCALED;
	/* Only what can be written can have an effect when written. */
	if (f & (MAX31730_REG_EFFECT | MAX31730_REG_DANGER))
		ok = ok && (f & MAX31730_REG_W);
	/* What clears when read is a byte: no 2-byte read can drag it. */
	if (f & MAX31730_REG_READ_EFFECT)
		ok = ok && r->size == 1 && !(f & MAX31730_REG_W);
	return ok;
}

static void test_table(void)
{
	struct max31730 d;
	const struct max31730_reg *r;
	unsigned bytes[256];
	size_t i;
	int n, k, j, shapes = 1, unique = 1, found = 1, rows_ok = 1, cover = 1;
	char name[80];

	fake_dev(&d);
	printf("\nRegister table\n");
	n = max31730_reg_count(&d);
	check("reg_count is 32 (14 values of 2 bytes, 18 of 1)", n == 32);
	check("reg_at(-1) and reg_at(count) are NULL",
	      max31730_reg_at(&d, -1) == NULL && max31730_reg_at(&d, n) == NULL);

	memset(bytes, 0, sizeof(bytes));
	for (k = 0; k < n; k++) {
		r = max31730_reg_at(&d, k);
		if (!r) {
			shapes = 0;
			continue;
		}
		if (!shape_ok(r)) {
			printf("    bad shape: %s 0x%02X\n", r->name, r->code);
			shapes = 0;
		}
		/* Every byte of the map in exactly one descriptor. */
		bytes[r->code & 0xff]++;
		if (r->size == 2)
			bytes[(r->code + 1) & 0xff]++;
		for (j = 0; j < k; j++)
			if (strcmp(max31730_reg_at(&d, j)->name, r->name) == 0 ||
			    max31730_reg_at(&d, j)->code == r->code)
				unique = 0;
		if (max31730_reg_find(&d, r->name) != r)
			found = 0;
	}
	for (k = 0; k < 256; k++)
		if (bytes[k] != (in_map((unsigned)k) ? 1u : 0u)) {
			printf("    byte 0x%02X in %u descriptors\n", (unsigned)k,
			       bytes[k]);
			cover = 0;
		}
	check("every descriptor: access, size, format and flags agree", shapes);
	check("names and codes are unique", unique);
	check("reg_find(name) gives the same descriptor", found);
	check("the 46 bytes of the map, each in exactly one descriptor", cover);
	check("reg_find of an unknown name, or NULL, gives NULL",
	      reg(&d, "NOT_A_REGISTER") == NULL && reg(&d, "") == NULL &&
	      reg(&d, "local_temperature") == NULL &&
	      reg(&d, "Local Temperature") == NULL && reg(&d, NULL) == NULL);

	for (i = 0; i < N(rows); i++) {
		r = reg(&d, rows[i].name);
		if (!r || r->code != rows[i].code || r->size != rows[i].size ||
		    r->pages != 0 || r->flags != rows[i].flags ||
		    strcmp(r->unit, rows[i].unit) != 0) {
			printf("    %s: %s", rows[i].name, r ? "differs" : "missing");
			if (r)
				printf(" (flags 0x%x, expected 0x%x)", r->flags,
				       rows[i].flags);
			printf("\n");
			rows_ok = 0;
		}
	}
	snprintf(name, sizeof(name),
		 "the %u rows of REGISTROS.md, every field", (unsigned)N(rows));
	check(name, rows_ok && n == (int)N(rows));
}

/* --- values -------------------------------------------------------------- */

struct tvec {
	float c;
	uint16_t normal, extended;
};

/* Table 2 (p12), without the saturated rows and the diode fault row. */
static const struct tvec table2[] = {
	{ 127.0f, 0x7f00, 0x3f00 }, { 125.0f, 0x7d00, 0x3d00 },
	{ 64.0f, 0x4000, 0x0000 }, { 25.0f, 0x1900, 0xd900 },
	{ 0.5f, 0x0080, 0xc080 }, { 0.0f, 0x0000, 0xc000 },
	{ -0.5f, 0xff80, 0xbf80 }, { -25.0f, 0xe700, 0xa700 },
	{ -55.0f, 0xc900, 0x8900 }, { -64.0f, 0xc000, 0x8000 },
};

static void test_temperature_format(void)
{
	uint16_t w;
	float f, nan, big = 1e30f;
	unsigned i;
	int ok, e;

	printf("\nTemperature format (normal and extended), src/format.h\n");
	ok = 1;
	for (i = 0; i < N(table2); i++) {
		fmt_temp_decode(table2[i].normal, 0, &f);
		ok = ok && f == table2[i].c;
		fmt_temp_decode(table2[i].extended, 1, &f);
		ok = ok && f == table2[i].c;
		ok = ok && fmt_temp_encode(table2[i].c, 0, &w) == 0 &&
		     w == table2[i].normal;
		ok = ok && fmt_temp_encode(table2[i].c, 1, &w) == 0 &&
		     w == table2[i].extended;
		if (!ok) {
			printf("    %g C\n", (double)table2[i].c);
			break;
		}
	}
	check("table 2: ten temperatures, both formats, decode and encode", ok);

	/* +150 and +128: 0x5600 and 0x4000 extended; the normal one saturates. */
	fmt_temp_decode(0x5600, 1, &f);
	ok = f == 150.0f && fmt_temp_encode(150.0f, 1, &w) == 0 && w == 0x5600;
	fmt_temp_decode(0x4000, 1, &f);
	ok = ok && f == 128.0f && fmt_temp_encode(128.0f, 1, &w) == 0 &&
	     w == 0x4000;
	fmt_temp_decode(0x7ff0, 0, &f);
	ok = ok && f == 127.9375f;
	check("+150 and +128: extended 0x5600 and 0x4000, normal saturates at 0x7FF0",
	      ok);
	w = SENT16;
	ok = fmt_temp_encode(128.0f, 0, &w) == -ERANGE &&
	     fmt_temp_encode(150.0f, 0, &w) == -ERANGE && w == SENT16;
	check("... and +128 or +150 do not encode in the normal format: -ERANGE", ok);

	fmt_temp_decode(0x7ff0, 1, &f);
	ok = f == 191.9375f;
	fmt_temp_decode(0x8000, 0, &f);
	ok = ok && f == -128.0f;
	fmt_temp_decode(0x8000, 1, &f);
	ok = ok && f == -64.0f;
	fmt_temp_decode(0x0010, 0, &f);
	ok = ok && f == 0.0625f;
	fmt_temp_decode(0xfff0, 0, &f);
	ok = ok && f == -0.0625f;
	ok = ok && fmt_temp_encode(127.9375f, 0, &w) == 0 && w == 0x7ff0 &&
	     fmt_temp_encode(-128.0f, 0, &w) == 0 && w == 0x8000 &&
	     fmt_temp_encode(191.9375f, 1, &w) == 0 && w == 0x7ff0 &&
	     fmt_temp_encode(-64.0f, 1, &w) == 0 && w == 0x8000;
	check("ends: normal -128 to +127.9375, extended -64 to +191.9375, LSB 0.0625",
	      ok);

	/* The diode fault code is the same in both columns (D27): not marked. */
	fmt_temp_decode(0x0000, 0, &f);
	ok = f == 0.0f;
	fmt_temp_decode(0x0000, 1, &f);
	ok = ok && f == 64.0f;
	check("0x0000 (diode fault, no conversion yet): 0 C normal, 64 C extended",
	      ok);

	/* All 4096 codes of each format, decode and encode back. */
	ok = 1;
	for (e = 0; e < 2 && ok; e++)
		for (i = 0; i < 0x10000 && ok; i += 0x10) {
			fmt_temp_decode((uint16_t)i, e, &f);
			ok = fmt_temp_encode(f, e, &w) == 0 && w == i;
			if (!ok)
				printf("    0x%04X (%s)\n", i, e ? "extended" : "normal");
		}
	check("the 4096 codes of each format decode and encode back", ok);
	/* D3-D0 are always 0 from the chip; decode is exact anyway. */
	fmt_temp_decode(0x1908, 0, &f);
	ok = f == 25.03125f;
	check("decode is exact also with D3-D0 set (0x1908 = 25.03125)", ok);

	/* Rounding to the nearest 1/16, ties to even. */
	ok = fmt_temp_encode(25.03f, 0, &w) == 0 && w == 0x1900 &&
	     fmt_temp_encode(25.04f, 0, &w) == 0 && w == 0x1910 &&
	     fmt_temp_encode(25.03125f, 0, &w) == 0 && w == 0x1900 &&
	     fmt_temp_encode(25.09375f, 0, &w) == 0 && w == 0x1920 &&
	     fmt_temp_encode(-0.03f, 0, &w) == 0 && w == 0x0000 &&
	     fmt_temp_encode(-0.04f, 0, &w) == 0 && w == 0xfff0 &&
	     fmt_temp_encode(89.03f, 1, &w) == 0 && w == 0x1900;
	check("encode rounds to the nearest 0.0625 C, ties to even", ok);

	w = SENT16;
	nan = 0.0f;
	nan = nan / nan;
	ok = fmt_temp_encode(127.97f, 0, &w) == -ERANGE &&
	     fmt_temp_encode(-128.04f, 0, &w) == -ERANGE &&
	     fmt_temp_encode(192.0f, 1, &w) == -ERANGE &&
	     fmt_temp_encode(-64.04f, 1, &w) == -ERANGE &&
	     fmt_temp_encode(1e30f, 0, &w) == -ERANGE &&
	     fmt_temp_encode(-1e30f, 1, &w) == -ERANGE &&
	     fmt_temp_encode(big * big, 0, &w) == -ERANGE &&
	     fmt_temp_encode(nan, 0, &w) == -EINVAL &&
	     fmt_temp_encode(nan, 1, &w) == -EINVAL && w == SENT16;
	check("out of range -ERANGE, NaN -EINVAL, output unchanged", ok);
}

/* Table 9 (p17-p18), typed from REGISTROS.md section 3. */
static const float ideality9[64] = {
	0.9844f, 0.9853f, 0.9863f, 0.9873f, 0.9882f, 0.9892f, 0.9902f, 0.991f,
	0.9921f, 0.9931f, 0.9941f, 0.9950f, 0.9960f, 0.9970f, 0.9980f, 0.9990f,
	1.0000f, 1.0010f, 1.0020f, 1.0030f, 1.0040f, 1.0050f, 1.0060f, 1.0070f,
	1.0080f, 1.0090f, 1.0100f, 1.0110f, 1.0120f, 1.0130f, 1.0141f, 1.0151f,
	1.0161f, 1.0171f, 1.0182f, 1.0192f, 1.0202f, 1.0213f, 1.0223f, 1.0233f,
	1.0244f, 1.0254f, 1.0265f, 1.0275f, 1.0286f, 1.0296f, 1.0307f, 1.0317f,
	1.0328f, 1.0338f, 1.0349f, 1.0360f, 1.0370f, 1.0381f, 1.0392f, 1.0402f,
	1.0413f, 1.0424f, 1.0435f, 1.0445f, 1.0456f, 1.0467f, 1.0478f, 1.0489f,
};

static void test_chip_formats(void)
{
	struct max31730 d;
	const struct max31730_reg *ofs, *ide;
	uint32_t raw, back;
	uint8_t b;
	float f, nan;
	unsigned i;
	int ok;

	printf("\nCustom Offset and Custom Ideality Factor (public decode, encode)\n");
	fake_dev(&d);
	ofs = reg(&d, "CUSTOM_OFFSET");
	ide = reg(&d, "CUSTOM_IDEALITY_FACTOR");
	nan = 0.0f;
	nan = nan / nan;

	ok = ofs && max31730_decode(&d, ofs, 0x00, &f) == 0 && f == -14.875f &&
	     max31730_decode(&d, ofs, 0x77, &f) == 0 && f == 0.0f &&
	     max31730_decode(&d, ofs, 0x78, &f) == 0 && f == 0.125f &&
	     max31730_decode(&d, ofs, 0xff, &f) == 0 && f == 17.0f &&
	     max31730_encode(&d, ofs, 0.0f, &raw) == 0 && raw == 0x77 &&
	     max31730_encode(&d, ofs, -14.875f, &raw) == 0 && raw == 0x00 &&
	     max31730_encode(&d, ofs, 17.0f, &raw) == 0 && raw == 0xff &&
	     max31730_encode(&d, ofs, 1.06f, &raw) == 0 && raw == 0x7f;
	check("offset table 14: 0x00 -14.875, 0x77 0, 0x78 +0.125, 0xFF +17 C", ok);
	ok = 1;
	for (i = 0; i < 256 && ok; i++)
		ok = max31730_decode(&d, ofs, i, &f) == 0 &&
		     max31730_encode(&d, ofs, f, &back) == 0 && back == i;
	/* The same format, through the private header. */
	for (i = 0; i < 256 && ok; i++) {
		fmt_offset_decode((uint8_t)i, &f);
		ok = fmt_offset_encode(f, &b) == 0 && b == i &&
		     f == -14.875f + (float)i * 0.125f;
	}
	check("offset: the 256 codes decode and encode back", ok);
	raw = SENT32;
	f = SENTF;
	ok = max31730_encode(&d, ofs, 17.07f, &raw) == -ERANGE &&
	     max31730_encode(&d, ofs, -14.94f, &raw) == -ERANGE &&
	     max31730_encode(&d, ofs, nan, &raw) == -EINVAL &&
	     max31730_decode(&d, ofs, 0x100, &f) == -ERANGE &&
	     raw == SENT32 && f == SENTF;
	check("offset: out of range -ERANGE, NaN -EINVAL, outputs unchanged", ok);

	ok = ide != NULL;
	for (i = 0; i < 64 && ok; i++) {
		ok = max31730_decode(&d, ide, i, &f) == 0 && f == ideality9[i] &&
		     max31730_encode(&d, ide, ideality9[i], &raw) == 0 && raw == i;
		/* The same table, through the private header. */
		ok = ok && fmt_ideality_decode((uint8_t)i, &f) == 0 &&
		     fmt_ideality_encode(f, &b) == 0 && b == i;
		if (!ok)
			printf("    code 0x%02X\n", i);
	}
	check("ideality table 9: the 64 codes, decode and encode", ok);
	ok = max31730_decode(&d, ide, 0x18, &f) == 0 && f == 1.008f &&
	     max31730_encode(&d, ide, 1.0084f, &raw) == 0 && raw == 0x18 &&
	     max31730_encode(&d, ide, 1.0086f, &raw) == 0 && raw == 0x19 &&
	     max31730_encode(&d, ide, 0.9840f, &raw) == 0 && raw == 0x00 &&
	     max31730_encode(&d, ide, 1.0493f, &raw) == 0 && raw == 0x3f;
	check("ideality: POR 0x18 = 1.008; encode takes the nearest code", ok);
	raw = SENT32;
	f = SENTF;
	ok = max31730_decode(&d, ide, 0x40, &f) == -ERANGE &&
	     max31730_decode(&d, ide, 0xff, &f) == -ERANGE &&
	     max31730_decode(&d, ide, 0x100, &f) == -ERANGE &&
	     max31730_encode(&d, ide, 0.98f, &raw) == -ERANGE &&
	     max31730_encode(&d, ide, 1.05f, &raw) == -ERANGE &&
	     max31730_encode(&d, ide, nan, &raw) == -EINVAL &&
	     raw == SENT32 && f == SENTF;
	check("ideality: codes from 0x40 and values off the table -ERANGE", ok);
}

static void test_public_values(void)
{
	static const char *const context[] = {
		"LOCAL_TEMPERATURE", "REMOTE_3_TEMPERATURE", "HIGHEST_TEMPERATURE",
		"LOCAL_THERMAL_HIGH_LIMIT", "THERMAL_LOW_LIMIT_ALL_CHANNELS",
		"REMOTE_2_REFERENCE_TEMPERATURE",
	};
	static const char *const raws[] = {
		"CONFIGURATION", "DIODE_FAULT_STATUS", "MANUFACTURER_ID",
		"BETA_VALUE_CHANNEL_1", "TEMPERATURE_CHANNEL_ENABLE",
	};
	struct max31730 d;
	uint32_t raw = SENT32;
	float f = SENTF;
	unsigned i;
	int ok = 1;

	printf("\nValues through the public API\n");
	fake_dev(&d);
	for (i = 0; i < N(context); i++)
		ok = ok && max31730_decode(&d, reg(&d, context[i]), 0x1900, &f) ==
				   -EOPNOTSUPP &&
		     max31730_encode(&d, reg(&d, context[i]), 25.0f, &raw) ==
			     -EOPNOTSUPP;
	check("CONTEXT temperatures: decode and encode -EOPNOTSUPP", ok);
	ok = 1;
	for (i = 0; i < N(raws); i++)
		ok = ok && max31730_decode(&d, reg(&d, raws[i]), 0, &f) == -EOPNOTSUPP &&
		     max31730_encode(&d, reg(&d, raws[i]), 0.0f, &raw) == -EOPNOTSUPP &&
		     max31730_read_value(&d, reg(&d, raws[i]), 0, &f) == -EOPNOTSUPP;
	ok = ok && max31730_write_value(&d, reg(&d, "CONFIGURATION"), 0, 1.0f) ==
			   -EOPNOTSUPP;
	check("no physical format: decode, encode, read_value, write_value -EOPNOTSUPP",
	      ok);
	check("... outputs unchanged", raw == SENT32 && f == SENTF);
}

/* --- argument checks ----------------------------------------------------- */

/* Every function with an instance that init never filled: -EINVAL. */
static void test_no_instance(void)
{
	struct max31730 z, a;
	const struct max31730_reg *r;
	uint32_t raw = SENT32;
	unsigned faults = SENT32;
	float f = SENTF;
	int ok, k;

	printf("\nInstance without magic\n");
	fake_dev(&a);
	r = reg(&a, "LOCAL_THERMAL_HIGH_LIMIT");
	for (k = 0; k < 4; k++) {
		struct max31730 *p = &z;

		memset(&z, 0, sizeof(z));
		if (k == 1) {
			fake_dev(&z);
			z.magic ^= 1;
		} else if (k == 2) {
			fake_dev(&z);
			z.bus = NULL;
		} else if (k == 3) {
			p = NULL;
		}
		ok = max31730_reg_count(p) == -EINVAL &&
		     max31730_reg_at(p, 0) == NULL &&
		     max31730_reg_find(p, "CONFIGURATION") == NULL &&
		     max31730_read_reg(p, r, 0, &raw) == -EINVAL &&
		     max31730_write_reg(p, r, 0, 0x7f00) == -EINVAL &&
		     max31730_update_reg(p, r, 0, 0xff00, 0) == -EINVAL &&
		     max31730_decode(p, reg(&a, "CUSTOM_OFFSET"), 0x77, &f) == -EINVAL &&
		     max31730_encode(p, reg(&a, "CUSTOM_OFFSET"), 0.0f, &raw) == -EINVAL &&
		     max31730_read_value(p, r, 0, &f) == -EINVAL &&
		     max31730_write_value(p, r, 0, 100.0f) == -EINVAL &&
		     max31730_read_temperature(p, 0, &f) == -EINVAL &&
		     max31730_read_diode_faults(p, &faults) == -EINVAL;
		check(k == 0 ? "zeroed instance: every function gives -EINVAL" :
		      k == 1 ? "wrong magic: every function gives -EINVAL" :
		      k == 2 ? "magic without a bus: every function gives -EINVAL" :
			       "NULL instance: every function gives -EINVAL", ok);
	}
	check("... every output unchanged",
	      raw == SENT32 && f == SENTF && faults == SENT32);
}

/* Calls that must be refused before the bus. */
static void test_arguments(void)
{
	struct max31730 d, copy;
	struct max31730_reg fake;
	const struct max31730_reg *lim, *temp, *id, *dfs, *cfg, *ofs;
	uint32_t raw = SENT32;
	unsigned faults = SENT32;
	float f = SENTF, nan;
	int ok;

	printf("\nArgument checks (instance without a bus)\n");
	fake_dev(&d);
	lim = reg(&d, "LOCAL_THERMAL_HIGH_LIMIT");
	temp = reg(&d, "REMOTE_1_TEMPERATURE");
	id = reg(&d, "MANUFACTURER_ID");
	dfs = reg(&d, "DIODE_FAULT_STATUS");
	cfg = reg(&d, "CONFIGURATION");
	ofs = reg(&d, "CUSTOM_OFFSET");
	fake = *lim;
	nan = 0.0f;
	nan = nan / nan;

	ok = max31730_read_reg(&d, NULL, 0, &raw) == -EINVAL &&
	     max31730_read_reg(&d, &fake, 0, &raw) == -EINVAL &&
	     max31730_write_reg(&d, &fake, 0, 0) == -EINVAL &&
	     max31730_update_reg(&d, &fake, 0, 0, 0) == -EINVAL &&
	     max31730_read_value(&d, &fake, 0, &f) == -EINVAL &&
	     max31730_write_value(&d, &fake, 0, 1.0f) == -EINVAL &&
	     max31730_decode(&d, &fake, 0, &f) == -EINVAL &&
	     max31730_encode(&d, NULL, 0.0f, &raw) == -EINVAL;
	check("NULL or a copied descriptor: -EINVAL", ok);
	ok = max31730_read_reg(&d, lim, 0, NULL) == -EINVAL &&
	     max31730_read_value(&d, lim, 0, NULL) == -EINVAL &&
	     max31730_decode(&d, ofs, 0, NULL) == -EINVAL &&
	     max31730_encode(&d, ofs, 0.0f, NULL) == -EINVAL &&
	     max31730_read_temperature(&d, 0, NULL) == -EINVAL &&
	     max31730_read_diode_faults(&d, NULL) == -EINVAL;
	check("NULL outputs: -EINVAL", ok);
	ok = max31730_read_reg(&d, lim, 1, &raw) == -EINVAL &&
	     max31730_read_reg(&d, lim, -1, &raw) == -EINVAL &&
	     max31730_read_reg(&d, temp, 0xff, &raw) == -EINVAL &&
	     max31730_write_reg(&d, lim, 1, 0x7f00) == -EINVAL &&
	     max31730_update_reg(&d, lim, 2, 0xff00, 0) == -EINVAL &&
	     max31730_read_value(&d, temp, 3, &f) == -EINVAL &&
	     max31730_write_value(&d, lim, -1, 100.0f) == -EINVAL;
	check("page other than 0: -EINVAL", ok);
	ok = max31730_write_reg(&d, temp, 0, 0) == -EACCES &&
	     max31730_write_reg(&d, id, 0, 0x4d) == -EACCES &&
	     max31730_write_reg(&d, dfs, 0, 0) == -EACCES &&
	     max31730_write_value(&d, temp, 0, 25.0f) == -EACCES &&
	     max31730_update_reg(&d, dfs, 0, 0x0e, 0) == -EACCES &&
	     max31730_update_reg(&d, temp, 0, 0xff00, 0) == -EACCES;
	check("read-only written: -EACCES", ok);
	ok = max31730_write_reg(&d, cfg, 0, 0x100) == -ERANGE &&
	     max31730_write_reg(&d, lim, 0, 0x10000) == -ERANGE &&
	     max31730_update_reg(&d, cfg, 0, 0x100, 0) == -ERANGE &&
	     max31730_update_reg(&d, lim, 0, 0x10000, 0) == -ERANGE &&
	     max31730_write_value(&d, ofs, 0, 17.5f) == -ERANGE &&
	     max31730_write_value(&d, ofs, 0, -15.0f) == -ERANGE;
	check("values that do not fit: -ERANGE", ok);
	ok = max31730_update_reg(&d, cfg, 0, 0x02, 0x40) == -EINVAL &&
	     max31730_update_reg(&d, lim, 0, 0x00ff, 0x0100) == -EINVAL &&
	     max31730_write_value(&d, lim, 0, nan) == -EINVAL &&
	     max31730_write_value(&d, ofs, 0, nan) == -EINVAL;
	check("update_reg val outside mask, NaN value (CONTEXT too): -EINVAL", ok);
	ok = max31730_read_temperature(&d, 4, &f) == -EINVAL &&
	     max31730_read_temperature(&d, 0xffffffffu, &f) == -EINVAL;
	check("read_temperature: channel 4 and up -EINVAL", ok);
	check("... every output unchanged",
	      raw == SENT32 && f == SENTF && faults == SENT32);

	/* init: invalid arguments never reach the bus. */
	copy = d;
	ok = max31730_init(NULL, FAKE_BUS, 0x1c) == -EINVAL &&
	     max31730_init(&d, NULL, 0x1c) == -EINVAL &&
	     max31730_init(&d, FAKE_BUS, 0x0c) == -EINVAL;
	check("init: NULL and the alert address 0x0C: -EINVAL", ok);
	check("... instance unchanged", memcmp(&copy, &d, sizeof(d)) == 0);
}

static void test_version(void)
{
	char want[32];

	printf("\nVersion\n");
	snprintf(want, sizeof(want), "%d.%d.%d+", MAX31730_VERSION_MAJOR,
		 MAX31730_VERSION_MINOR, MAX31730_VERSION_PATCH);
	check("max31730_version() matches the header",
	      strncmp(max31730_version(), want, strlen(want)) == 0);
}

static void pure_tests(void)
{
	test_version();
	test_table();
	test_temperature_format();
	test_chip_formats();
	test_public_values();
	test_no_instance();
	test_arguments();
}

#ifndef MAX31730_PURE_ONLY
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
	printf("test_max31730 %s\n", max31730_version());
	pure_tests();
	printf("\nRESULT: %s (%d failed)\n", failures ? "FAIL" : "PASS",
	       failures);
	return failures ? 1 : 0;
}
#endif
