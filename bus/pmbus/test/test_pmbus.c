/*
 * test_pmbus - PC tests of the pure functions of pmbus: CRC-8/PEC, LINEAR11
 * and ULINEAR16. The bus functions are tested on the board (pmbus_check),
 * which also includes this file with PMBUS_PURE_ONLY defined to run the
 * same checks with the board's compiler and processor.
 *
 * The references here are independent of src/: a bitwise CRC and formats
 * computed in double.
 */
#ifndef PMBUS_PURE_ONLY
#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "pmbus.h"

static int failures;

static void check(const char *name, int ok)
{
	printf("  %-60s %s\n", name, ok ? "ok" : "FAIL");
	if (!ok)
		failures++;
}
#endif

#define SENT16 0xa5a5u
#define SENTF 1234.5f

/* --- references ---------------------------------------------------------- */

static uint8_t ref_crc8(uint8_t crc, const uint8_t *p, size_t n)
{
	size_t i;
	int bit;

	for (i = 0; i < n; i++) {
		crc = (uint8_t)(crc ^ p[i]);
		for (bit = 0; bit < 8; bit++)
			crc = (uint8_t)(crc & 0x80 ? (crc << 1) ^ 0x07 : crc << 1);
	}
	return crc;
}

static double ref_pow2(int n)
{
	double d = 1.0;

	for (; n > 0; n--)
		d *= 2.0;
	for (; n < 0; n++)
		d /= 2.0;
	return d;
}

static double ref_l11(uint16_t raw)
{
	int n = raw >> 11;
	int y = raw & 0x7ff;

	if (n >= 16)
		n -= 32;
	if (y >= 1024)
		y -= 2048;
	return (double)y * ref_pow2(n);
}

/* |s| < 2^31 */
static long long ref_round(double s)
{
	long long i = (long long)s;
	double fr = s - (double)i;

	if (fr > 0.5 || (fr == 0.5 && (i & 1)))
		i++;
	else if (fr < -0.5 || (fr == -0.5 && (i & 1)))
		i--;
	return i;
}

/* 0 and the code, or -ERANGE. v is finite. */
static int ref_l11_encode(float v, uint16_t *raw)
{
	double s;
	long long y;
	int n;

	for (n = -16; n <= 15; n++) {
		s = (double)v / ref_pow2(n);
		if (!(s > -1025.0 && s < 1024.0))
			continue;
		y = ref_round(s);
		if (y < -1024 || y > 1023)
			continue;
		*raw = (uint16_t)((((unsigned)n & 0x1fu) << 11) |
				  ((unsigned)(y & 0x7ff)));
		return 0;
	}
	return -ERANGE;
}

static int ref_l16_encode(float v, int e, uint16_t *raw)
{
	double s = (double)v / ref_pow2(e);
	long long y;

	if (!(s > -1.0 && s < 65536.0))
		return -ERANGE;
	y = ref_round(s);
	if (y < 0 || y > 65535)
		return -ERANGE;
	*raw = (uint16_t)y;
	return 0;
}

static uint32_t rng_state = 0x12345678u;

static uint32_t rng(void)
{
	/* xorshift32 */
	rng_state ^= rng_state << 13;
	rng_state ^= rng_state >> 17;
	rng_state ^= rng_state << 5;
	return rng_state;
}

static float from_bits(uint32_t u)
{
	float f;

	memcpy(&f, &u, sizeof(f));
	return f;
}

static uint32_t to_bits(float f)
{
	uint32_t u;

	memcpy(&u, &f, sizeof(u));
	return u;
}

/* The neighbour of x with the next larger, or smaller, magnitude. */
static float away(float x)
{
	return from_bits(to_bits(x) + 1);
}

static float toward0(float x)
{
	return from_bits(to_bits(x) - 1);
}

static float inf_f(void)
{
	return from_bits(0x7f800000u);
}

static float nan_f(void)
{
	return from_bits(0x7fc00000u);
}

/* --- CRC-8 --------------------------------------------------------------- */

static void test_crc(void)
{
	static const uint8_t check_in[] = "123456789";
	static const uint8_t pec_in[] = { 0xb8, 0x00, 0x01 };
	uint8_t buf[300];
	unsigned bad = 0, c, b;
	size_t len, i, cut;

	printf("\nCRC-8 and PEC\n");
	check("CRC-8 of \"123456789\" is 0xF4",
	      pmbus_crc8(0, check_in, 9) == 0xf4);
	check("PEC of B8 00 01 is 0xBC", pmbus_crc8(0, pec_in, 3) == 0xbc);
	check("CRC-8 of nothing returns the initial value",
	      pmbus_crc8(0x5a, check_in, 0) == 0x5a &&
	      pmbus_crc8(0x5a, NULL, 0) == 0x5a);

	for (c = 0; c < 256; c++)
		for (b = 0; b < 256; b++) {
			uint8_t x = (uint8_t)b;

			if (pmbus_crc8((uint8_t)c, &x, 1) !=
			    ref_crc8((uint8_t)c, &x, 1))
				bad++;
		}
	check("every (crc, byte) pair matches the bitwise CRC", bad == 0);

	bad = 0;
	for (len = 0; len <= sizeof(buf); len++) {
		for (i = 0; i < len; i++)
			buf[i] = (uint8_t)(len % 3 == 0 ? 0xff :
					   len % 3 == 1 ? i : rng());
		if (pmbus_crc8(0, buf, len) != ref_crc8(0, buf, len))
			bad++;
		cut = len / 3;
		if (pmbus_crc8(pmbus_crc8(0, buf, cut), buf + cut, len - cut) !=
		    ref_crc8(0, buf, len))
			bad++;
	}
	check("lengths 0-300, varied content, also split in two", bad == 0);
}

/* --- LINEAR11 ------------------------------------------------------------ */

struct l11_example {
	uint16_t raw;
	float val;
};

/* LTC2975 datasheet: data formats and command summary defaults. */
static const struct l11_example l11_examples[] = {
	{ 0xd280, 10.0f }, { 0xd240, 9.0f }, { 0xba00, 1.0f },
	{ 0xca80, 5.0f }, { 0xb400, -1.0f }, { 0xea08, 65.0f },
	{ 0xe3c0, 60.0f }, { 0x8000, 0.0f }, { 0xcd80, -5.0f },
	{ 0xd3c0, 15.0f }, { 0xd380, 14.0f }, { 0xf320, 200.0f },
	{ 0xfb20, 400.0f }, { 0xeb20, 100.0f }, { 0xc200, 2.0f },
};

static void test_l11(void)
{
	char name[80];
	unsigned bad_dec = 0, bad_rt = 0, bad_best = 0, bad_ref = 0, k;
	uint32_t u;
	uint16_t raw, raw2, rr;
	float v, v2;
	size_t i;
	int r, rref, n, y;

	printf("\nLINEAR11\n");
	check("0xD280 is 10.0", pmbus_l11_decode(0xd280, &v) == 0 && v == 10.0f);
	check("0xBA00 is 1.0", pmbus_l11_decode(0xba00, &v) == 0 && v == 1.0f);
	check("0x8000 is 0", pmbus_l11_decode(0x8000, &v) == 0 && v == 0.0f);
	for (i = 0; i < sizeof(l11_examples) / sizeof(l11_examples[0]); i++) {
		const struct l11_example *e = &l11_examples[i];

		r = pmbus_l11_decode(e->raw, &v);
		raw = 0;
		snprintf(name, sizeof(name), "datasheet 0x%04X <-> %g",
			 e->raw, (double)e->val);
		check(name, r == 0 && v == e->val &&
		      pmbus_l11_encode(e->val, &raw) == 0 && raw == e->raw);
	}

	for (k = 0; k < 65536; k++) {
		raw = (uint16_t)k;
		if (pmbus_l11_decode(raw, &v) || (double)v != ref_l11(raw)) {
			bad_dec++;
			continue;
		}
		if (pmbus_l11_encode(v, &raw2) || pmbus_l11_decode(raw2, &v2) ||
		    v2 != v) {
			bad_rt++;
			continue;
		}
		/* Best resolution: one exponent less would not fit. */
		n = raw2 >> 11;
		y = raw2 & 0x7ff;
		if (n >= 16)
			n -= 32;
		if (y >= 1024)
			y -= 2048;
		if (n != -16 && 2 * y >= -1024 && 2 * y <= 1023)
			bad_best++;
	}
	check("65536 codes decode exactly (double reference)", bad_dec == 0);
	check("65536 codes: encode(decode(x)) decodes to the same value",
	      bad_rt == 0);
	check("65536 codes: encoding uses the smallest exponent that fits",
	      bad_best == 0);

	for (k = 0; k < 400000; k++) {
		if (k % 2) {
			/* Any finite float, both signs. */
			u = rng();
			if ((u & 0x7f800000u) == 0x7f800000u)
				u ^= 0x00800000u;
			v = from_bits(u);
		} else
			v = (float)(rng() & 0xffffff) *
			    (float)ref_pow2((int)(rng() % 47) - 44) *
			    (rng() & 1 ? 1.0f : -1.0f);
		raw = 0x1111;
		rr = 0x2222;
		r = pmbus_l11_encode(v, &raw);
		rref = ref_l11_encode(v, &rr);
		if (r != rref || (r == 0 && raw != rr) ||
		    (r != 0 && raw != 0x1111))
			bad_ref++;
	}
	check("400000 random values encode like the double reference",
	      bad_ref == 0);
}

static void test_l11_edges(void)
{
	float top = 1023.0f * 32768.0f, tie_top = 1023.5f * 32768.0f;
	float bottom = -1024.0f * 32768.0f, tie_bottom = -1024.5f * 32768.0f;
	float tiny = 1.0f / 131072.0f;	/* half of 2^-16 */
	unsigned bad = 0, y;
	uint16_t raw, want;
	float v;

	printf("\nLINEAR11 rounding and limits\n");
	for (y = 0; y < 1023; y++) {
		/* (y + 0.5) * 2^-16 and its negative: ties go to even. */
		v = ((float)y + 0.5f) / 65536.0f;
		want = (uint16_t)(0x8000 | (y % 2 ? y + 1 : y));
		if (pmbus_l11_encode(v, &raw) || raw != want)
			bad++;
		if (pmbus_l11_encode(away(v), &raw) || raw != (0x8000 | (y + 1)))
			bad++;
		if (pmbus_l11_encode(toward0(v), &raw) || raw != (0x8000 | y))
			bad++;
		want = (uint16_t)(0x8000 | ((2048 - (y % 2 ? y + 1 : y)) & 0x7ff));
		if (pmbus_l11_encode(-v, &raw) || raw != want)
			bad++;
	}
	check("exponent -16: ties to even, neighbours to nearest",
	      bad == 0);
	check("1023.5 * 2^-16 goes up to exponent -15 (mantissa 512)",
	      pmbus_l11_encode(1023.5f / 65536.0f, &raw) == 0 && raw == 0x8a00);

	check("1023 * 2^15 (largest) is 0x7BFF",
	      pmbus_l11_encode(top, &raw) == 0 && raw == 0x7bff);
	check("just below 1023.5 * 2^15 rounds down to 0x7BFF",
	      pmbus_l11_encode(toward0(tie_top), &raw) == 0 && raw == 0x7bff);
	raw = SENT16;
	check("1023.5 * 2^15 gives -ERANGE, output unchanged",
	      pmbus_l11_encode(tie_top, &raw) == -ERANGE && raw == SENT16);
	check("-1024 * 2^15 (most negative) is 0x7C00",
	      pmbus_l11_encode(bottom, &raw) == 0 && raw == 0x7c00);
	check("-1024.5 * 2^15 ties to even: 0x7C00",
	      pmbus_l11_encode(tie_bottom, &raw) == 0 && raw == 0x7c00);
	raw = SENT16;
	check("beyond -1024.5 * 2^15 gives -ERANGE, output unchanged",
	      pmbus_l11_encode(away(tie_bottom), &raw) == -ERANGE &&
	      raw == SENT16);
	raw = SENT16;
	check("+infinity gives -ERANGE, output unchanged",
	      pmbus_l11_encode(inf_f(), &raw) == -ERANGE && raw == SENT16);
	check("-infinity gives -ERANGE, output unchanged",
	      pmbus_l11_encode(-inf_f(), &raw) == -ERANGE && raw == SENT16);
	check("NaN gives -EINVAL, output unchanged",
	      pmbus_l11_encode(nan_f(), &raw) == -EINVAL && raw == SENT16);
	check("NULL output gives -EINVAL",
	      pmbus_l11_encode(1.0f, NULL) == -EINVAL &&
	      pmbus_l11_decode(0x1234, NULL) == -EINVAL);

	check("2^-17 (a tie) rounds to 0: 0x8000",
	      pmbus_l11_encode(tiny, &raw) == 0 && raw == 0x8000);
	check("just above 2^-17 rounds to 2^-16: 0x8001",
	      pmbus_l11_encode(away(tiny), &raw) == 0 && raw == 0x8001);
	check("just below -2^-17 rounds to -2^-16: 0x87FF",
	      pmbus_l11_encode(away(-tiny), &raw) == 0 && raw == 0x87ff);
	check("-0.0 and the smallest float encode as 0x8000",
	      pmbus_l11_encode(-0.0f, &raw) == 0 && raw == 0x8000 &&
	      pmbus_l11_encode(from_bits(1), &raw) == 0 && raw == 0x8000);
}

/* --- ULINEAR16 ----------------------------------------------------------- */

struct l16_example {
	uint16_t raw;
	float val;	/* encodes to raw */
	int exact;	/* raw decodes to val exactly */
};

/* LTC2975 datasheet, VOUT_MODE exponent -13. */
static const struct l16_example l16_examples[] = {
	{ 0x2000, 1.0f, 1 }, { 0x9800, 4.75f, 1 }, { 0x8000, 4.0f, 1 },
	{ 0xf800, 7.75f, 1 }, { 0x219a, 1.05f, 0 }, { 0x1e66, 0.95f, 0 },
	{ 0x2333, 1.1f, 0 }, { 0x2266, 1.075f, 0 }, { 0x1d9a, 0.925f, 0 },
	{ 0x1ccd, 0.9f, 0 }, { 0x1eb8, 0.96f, 0 }, { 0x1e14, 0.94f, 0 },
};

static void test_l16(void)
{
	char name[80];
	unsigned bad_dec = 0, bad_rt = 0, bad_all = 0, bad_ref = 0, k;
	uint16_t raw, rr;
	float v;
	size_t i;
	int e, r, rref;

	printf("\nULINEAR16\n");
	check("0x2000 is 1.0 with exponent -13",
	      pmbus_l16_decode(0x2000, -13, &v) == 0 && v == 1.0f);
	for (i = 0; i < sizeof(l16_examples) / sizeof(l16_examples[0]); i++) {
		const struct l16_example *x = &l16_examples[i];

		r = pmbus_l16_decode(x->raw, -13, &v);
		raw = 0;
		snprintf(name, sizeof(name), "datasheet %g V <-> 0x%04X",
			 (double)x->val, x->raw);
		check(name, r == 0 &&
		      (double)v == (double)x->raw / 8192.0 &&
		      (!x->exact || v == x->val) &&
		      pmbus_l16_encode(x->val, -13, &raw) == 0 &&
		      raw == x->raw);
	}

	for (k = 0; k < 65536; k++) {
		if (pmbus_l16_decode((uint16_t)k, -13, &v) ||
		    (double)v != (double)k / 8192.0) {
			bad_dec++;
			continue;
		}
		if (pmbus_l16_encode(v, -13, &raw) || raw != k)
			bad_rt++;
	}
	check("65536 codes, exponent -13, decode exactly", bad_dec == 0);
	check("65536 codes, exponent -13, encode back to the same code",
	      bad_rt == 0);

	for (e = -16; e <= 15; e++)
		for (k = 0; k < 65536; k += 7) {
			if (pmbus_l16_decode((uint16_t)k, e, &v) ||
			    (double)v != (double)k * ref_pow2(e) ||
			    pmbus_l16_encode(v, e, &raw) || raw != k)
				bad_all++;
		}
	check("every exponent -16..15: decode exact, encode back", bad_all == 0);

	for (k = 0; k < 400000; k++) {
		e = (int)(rng() % 32) - 16;
		v = (float)(rng() % 140000) * (float)ref_pow2(e) / 2.0f;
		v += (float)((int)(rng() % 2001) - 1000) * (float)ref_pow2(e) /
		     1000.0f;
		raw = 0x1111;
		rr = 0x2222;
		r = pmbus_l16_encode(v, e, &raw);
		rref = ref_l16_encode(v, e, &rr);
		if (r != rref || (r == 0 && raw != rr) ||
		    (r != 0 && raw != 0x1111))
			bad_ref++;
	}
	check("400000 random values encode like the double reference",
	      bad_ref == 0);
}

static void test_l16_edges(void)
{
	float top = 65535.0f / 8192.0f, tie_top = 65535.5f / 8192.0f;
	float tie_zero = -0.5f / 8192.0f;
	unsigned bad = 0, k;
	uint16_t raw;
	float v;

	printf("\nULINEAR16 rounding and limits (exponent -13)\n");
	for (k = 0; k < 65535; k++) {
		v = ((float)k + 0.5f) / 8192.0f;
		if (pmbus_l16_encode(v, -13, &raw) ||
		    raw != (k % 2 ? k + 1 : k))
			bad++;
		if (pmbus_l16_encode(away(v), -13, &raw) || raw != k + 1)
			bad++;
		if (pmbus_l16_encode(toward0(v), -13, &raw) || raw != k)
			bad++;
	}
	check("65535 midpoints round to even, neighbours to nearest", bad == 0);

	check("65535 / 8192 (largest) is 0xFFFF",
	      pmbus_l16_encode(top, -13, &raw) == 0 && raw == 0xffff);
	check("just below 65535.5 / 8192 rounds down to 0xFFFF",
	      pmbus_l16_encode(toward0(tie_top), -13, &raw) == 0 &&
	      raw == 0xffff);
	raw = SENT16;
	check("65535.5 / 8192 gives -ERANGE, output unchanged",
	      pmbus_l16_encode(tie_top, -13, &raw) == -ERANGE && raw == SENT16);
	check("-0.5 / 8192 ties to even: 0",
	      pmbus_l16_encode(tie_zero, -13, &raw) == 0 && raw == 0);
	raw = SENT16;
	check("beyond -0.5 / 8192 gives -ERANGE, output unchanged",
	      pmbus_l16_encode(away(tie_zero), -13, &raw) == -ERANGE &&
	      raw == SENT16);
	check("-1.0 gives -ERANGE, output unchanged",
	      pmbus_l16_encode(-1.0f, -13, &raw) == -ERANGE && raw == SENT16);
	check("+infinity and -infinity give -ERANGE, output unchanged",
	      pmbus_l16_encode(inf_f(), -13, &raw) == -ERANGE &&
	      pmbus_l16_encode(-inf_f(), -13, &raw) == -ERANGE &&
	      raw == SENT16);
	check("NaN gives -EINVAL, output unchanged",
	      pmbus_l16_encode(nan_f(), -13, &raw) == -EINVAL && raw == SENT16);
	check("exponent -17 or 16 gives -EINVAL, output unchanged",
	      pmbus_l16_encode(1.0f, -17, &raw) == -EINVAL &&
	      pmbus_l16_encode(1.0f, 16, &raw) == -EINVAL && raw == SENT16);
	v = SENTF;
	check("decode with exponent -17 or 16 gives -EINVAL, output unchanged",
	      pmbus_l16_decode(1, -17, &v) == -EINVAL &&
	      pmbus_l16_decode(1, 16, &v) == -EINVAL && v == SENTF);
	check("exponents -16 and 15 are accepted",
	      pmbus_l16_decode(1, -16, &v) == 0 && v == 1.0f / 65536.0f &&
	      pmbus_l16_decode(1, 15, &v) == 0 && v == 32768.0f);
	check("NULL output gives -EINVAL",
	      pmbus_l16_encode(1.0f, -13, NULL) == -EINVAL &&
	      pmbus_l16_decode(1, -13, NULL) == -EINVAL);
}

/* --- bus functions without a bus ----------------------------------------- */

static void test_null_bus(void)
{
	uint8_t b = 0xa5, buf[4];
	uint16_t w = SENT16;
	size_t len = 99;
	int all;

	printf("\nBus functions with a NULL bus\n");
	memset(buf, 0xa5, sizeof(buf));
	all = pmbus_read_byte(NULL, 0x5c, 0, PMBUS_NO_PAGE, 0xef, &b) == -EINVAL &&
	      pmbus_read_word(NULL, 0x5c, 0, PMBUS_NO_PAGE, 0xe7, &w) == -EINVAL &&
	      pmbus_write_byte(NULL, 0x5c, 0, PMBUS_NO_PAGE, 0, 0) == -EINVAL &&
	      pmbus_write_word(NULL, 0x5c, 0, PMBUS_NO_PAGE, 0, 0) == -EINVAL &&
	      pmbus_send_byte(NULL, 0x5c, 0, PMBUS_NO_PAGE, 3) == -EINVAL &&
	      pmbus_read_block(NULL, 0x5c, 0, PMBUS_NO_PAGE, 0xc0, buf, 4,
			       &len) == -EINVAL &&
	      pmbus_poll_byte(NULL, 0x5c, 0, PMBUS_NO_PAGE, 0xef, 0x40, 0x40,
			      0) == -EINVAL;
	check("every bus function gives -EINVAL", all);
	check("... with outputs unchanged",
	      b == 0xa5 && w == SENT16 && len == 99 && buf[0] == 0xa5);
}

static void test_version(void)
{
	char want[32];

	printf("\nVersion\n");
	snprintf(want, sizeof(want), "%d.%d.%d+", PMBUS_VERSION_MAJOR,
		 PMBUS_VERSION_MINOR, PMBUS_VERSION_PATCH);
	check("pmbus_version() matches the header",
	      strncmp(pmbus_version(), want, strlen(want)) == 0);
}

static void pure_tests(void)
{
	test_version();
	test_crc();
	test_l11();
	test_l11_edges();
	test_l16();
	test_l16_edges();
	test_null_bus();
}

#ifndef PMBUS_PURE_ONLY
int main(void)
{
	printf("test_pmbus %s\n", pmbus_version());
	pure_tests();
	printf("\nRESULT: %s (%d failed)\n", failures ? "FAIL" : "PASS",
	       failures);
	return failures ? 1 : 0;
}
#endif
