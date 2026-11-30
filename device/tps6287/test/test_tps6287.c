/*
 * test_tps6287 - PC tests of what tps6287 does without a bus: the register
 * table, the conversion between VSET and volts in the four ranges, and
 * every argument check (none of those calls may reach the bus). The bus
 * functions are tested on the board (tps6287_check), which includes this
 * file with TPS6287_PURE_ONLY defined to run the same checks there.
 *
 * An initialized instance without a chip is built with the private magic
 * (src/private.h), which also has the conversion: nothing new in the
 * public header. Its bus is a zeroed buffer that is not an open adapter;
 * sound validation never touches it. If a check were missing, i2c would
 * take its zeroed mutex and ioctl() descriptor 0, which main() points at
 * /dev/null: -ENOTTY, a FAIL.
 *
 * The references are typed from device/tps6287/REGISTROS.md, not taken
 * from src/.
 */
#ifndef TPS6287_PURE_ONLY
#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "tps6287.h"

static int failures;

static void check(const char *name, int ok)
{
	printf("  %-60s %s\n", name, ok ? "ok" : "FAIL");
	if (!ok)
		failures++;
}
#endif

#include "../src/private.h"

#define T_SENT32 0xa5a5a5a5u
#define T_SENTF 1234.5f

static union {
	long double ld;
	void *p;
	long long ll;
	unsigned char b[65536];
} t_fake_bus_mem;

#define T_FAKE_BUS ((struct i2c *)(void *)&t_fake_bus_mem)

/* An initialized instance without a chip. */
static void t_fake_dev(struct tps6287 *d)
{
	memset(d, 0, sizeof(*d));
	d->bus = T_FAKE_BUS;
	d->addr = 0x44;
	d->magic = TPS6287_MAGIC;
}

#define T_N(a) (sizeof(a) / sizeof((a)[0]))

/* --- table --------------------------------------------------------------- */

#define X_R TPS6287_REG_R
#define X_W TPS6287_REG_W
#define X_SCALED TPS6287_REG_FMT_SCALED
#define X_LIVE TPS6287_REG_LIVE
#define X_EFFECT TPS6287_REG_EFFECT
#define X_DANGER TPS6287_REG_DANGER
#define X_READ_EFFECT TPS6287_REG_READ_EFFECT
#define X_CONTEXT TPS6287_REG_CONTEXT

struct t_row {
	const char *name;
	const char *unit;
	unsigned code;
	unsigned flags;
};

/*
 * REGISTROS.md section 5 (R/W column) and section 10, with the decisions
 * of the project: DANGER and EFFECT on VSET, CONTROL1 and CONTROL2; EFFECT
 * on CONTROL3; STATUS read only, LIVE and READ_EFFECT; VSET scaled with
 * CONTEXT (its step is in CONTROL2).
 */
static const struct t_row t_rows[] = {
	{ "VSET", "V", 0x00, X_R | X_W | X_SCALED | X_CONTEXT | X_EFFECT | X_DANGER },
	{ "CONTROL1", "", 0x01, X_R | X_W | X_EFFECT | X_DANGER },
	{ "CONTROL2", "", 0x02, X_R | X_W | X_EFFECT | X_DANGER },
	{ "CONTROL3", "", 0x03, X_R | X_W | X_EFFECT },
	{ "STATUS", "", 0x04, X_R | X_LIVE | X_READ_EFFECT },
};

static void test_table(void)
{
	struct tps6287 d;
	const struct tps6287_reg *r;
	int n, i, rows = 1, found = 1;
	unsigned k;

	t_fake_dev(&d);
	printf("\nRegister table\n");
	n = tps6287_reg_count(&d);
	check("reg_count is 5 (REGISTROS.md section 5)", n == (int)T_N(t_rows));
	check("reg_at(-1) and reg_at(count) are NULL",
	      tps6287_reg_at(&d, -1) == NULL && tps6287_reg_at(&d, n) == NULL);
	for (k = 0; k < T_N(t_rows); k++) {
		const struct t_row *e = &t_rows[k];

		r = tps6287_reg_find(&d, e->name);
		if (!r || strcmp(r->name, e->name) || strcmp(r->unit, e->unit) ||
		    r->code != e->code || r->size != 1 || r->pages != 0 ||
		    r->flags != e->flags) {
			printf("    row %s differs\n", e->name);
			rows = 0;
		}
	}
	for (i = 0; i < n; i++) {
		r = tps6287_reg_at(&d, i);
		if (!r || tps6287_reg_find(&d, r->name) != r)
			found = 0;
	}
	check("every row: name, unit, code, size 1, pages 0, flags", rows);
	check("reg_at(i) is reg_find(its name)", found);
	check("reg_find of an unknown name, lower case, or NULL: NULL",
	      tps6287_reg_find(&d, "VOUT") == NULL &&
	      tps6287_reg_find(&d, "vset") == NULL &&
	      tps6287_reg_find(&d, "") == NULL &&
	      tps6287_reg_find(&d, NULL) == NULL);
}

/* --- conversion ---------------------------------------------------------- */

/* REGISTROS.md section 4, by VRANGE: step in V, maximum (VSET = 255). */
static const struct {
	unsigned vrange;
	float step;
	float max;
	uint32_t code_055;	/* VSET for 0.55 V */
	float v_60;		/* what VSET = 60 is */
} t_ranges[4] = {
	{ 0, 0.00125f, 0.71875f, 120, 0.475f },
	{ 1, 0.0025f, 1.0375f, 60, 0.55f },
	{ 2, 0.005f, 1.675f, 30, 0.70f },
	{ 3, 0.005f, 1.675f, 30, 0.70f },
};

static int t_code_is(unsigned c2, float v, uint32_t want)
{
	uint32_t got = T_SENT32;

	return tps6287_v_to_vset(c2, v, &got) == 0 && got == want;
}

static int t_refused(unsigned c2, float v, int err)
{
	uint32_t got = T_SENT32;

	return tps6287_v_to_vset(c2, v, &got) == err && got == T_SENT32;
}

static const long t_step_uv[4] = { 1250, 2500, 5000, 5000 };

/* The next float up or down, for a positive finite f. */
static float t_next(float f, int up)
{
	uint32_t u;

	memcpy(&u, &f, sizeof(u));
	u = up ? u + 1 : u - 1;
	memcpy(&f, &u, sizeof(f));
	return f;
}

/*
 * f is the float nearest to uv microvolts. f * 1e6 is exact in double (24
 * + 20 bits), so the distances compare exactly.
 */
static int t_nearest(float f, long uv)
{
	double d = (double)f * 1e6 - (double)uv;
	double lo = (double)t_next(f, 0) * 1e6 - (double)uv;
	double hi = (double)t_next(f, 1) * 1e6 - (double)uv;

	if (d < 0)
		d = -d;
	if (lo < 0)
		lo = -lo;
	if (hi < 0)
		hi = -hi;
	return d <= lo && d <= hi;
}

static void test_conversion(void)
{
	unsigned k, c2, noise;
	uint32_t c, back;
	char name[96];
	int ok, trip, near, edges, others, exact, halves;
	float inf = 1e30f * 1e30f, nan = inf - inf, step, v;

	printf("\nConversion between VSET and volts\n");
	for (k = 0; k < 4; k++) {
		c2 = t_ranges[k].vrange << 2;
		step = t_ranges[k].step;

		snprintf(name, sizeof(name),
			 "range %u%u: 0 is 0.4 V, 255 is %g V, 60 is %g V",
			 k >> 1, k & 1, (double)t_ranges[k].max,
			 (double)t_ranges[k].v_60);
		check(name, tps6287_vset_to_v(c2, 0) == 0.4f &&
			    tps6287_vset_to_v(c2, 255) == t_ranges[k].max &&
			    tps6287_vset_to_v(c2, 60) == t_ranges[k].v_60);
		snprintf(name, sizeof(name), "range %u%u: 0.55 V is %u, 0.4 V is 0, max is 255",
			 k >> 1, k & 1, (unsigned)t_ranges[k].code_055);
		check(name, t_code_is(c2, 0.55f, t_ranges[k].code_055) &&
			    t_code_is(c2, 0.4f, 0) &&
			    t_code_is(c2, t_ranges[k].max, 255));

		trip = near = 1;
		for (c = 0; c < 256; c++) {
			v = tps6287_vset_to_v(c2, c);
			if (tps6287_v_to_vset(c2, v, &back) || back != c)
				trip = 0;
			/* 0.4 of a step either side: the same code. */
			if (!t_code_is(c2, v + 0.4f * step, c) ||
			    !t_code_is(c2, v - 0.4f * step, c))
				near = 0;
			/* 0.6 of a step: the next code, inside the range. */
			if ((c < 255 && !t_code_is(c2, v + 0.6f * step, c + 1)) ||
			    (c > 0 && !t_code_is(c2, v - 0.6f * step, c - 1)))
				near = 0;
		}
		snprintf(name, sizeof(name),
			 "range %u%u: the 256 codes decode and encode back", k >> 1,
			 k & 1);
		check(name, trip);
		snprintf(name, sizeof(name),
			 "range %u%u: rounds to the nearest code", k >> 1, k & 1);
		check(name, near);

		edges = t_code_is(c2, 0.4f - 0.4f * step, 0) &&
			t_code_is(c2, t_ranges[k].max + 0.4f * step, 255) &&
			t_refused(c2, 0.4f - 0.6f * step, -ERANGE) &&
			t_refused(c2, t_ranges[k].max + 0.6f * step, -ERANGE) &&
			t_refused(c2, 0.0f, -ERANGE) &&
			t_refused(c2, -1.0f, -ERANGE) &&
			t_refused(c2, 1e9f, -ERANGE) &&
			t_refused(c2, inf, -ERANGE) &&
			t_refused(c2, -inf, -ERANGE) &&
			t_refused(c2, nan, -EINVAL);
		snprintf(name, sizeof(name),
			 "range %u%u: half a step outside the ends, -ERANGE; NaN -EINVAL",
			 k >> 1, k & 1);
		check(name, edges);
		check("... output unchanged on error", edges);
	}

	/* Exact ties (representable floats, exact half steps): to even. */
	check("ties to even: 0.40625/01 is 2, 0.5625/10 is 32, 0.421875/00 is 18",
	      t_code_is(0x04, 0.40625f, 2) && t_code_is(0x08, 0.5625f, 32) &&
	      t_code_is(0x00, 0.421875f, 18));

	/*
	 * The float nearest to each half step: it is a little above or below
	 * the tie, and the exact comparison (in double, where f * 1e6 is
	 * exact) says which code is nearest. An encoder in float misses many.
	 */
	halves = 1;
	for (k = 0; k < 4; k++)
		for (c = 0; c < 255; c++) {
			double half = ((double)c + 0.5) * (double)t_step_uv[k];
			float hv = (float)((400000.0 + half) / 1e6);
			double n = (double)hv * 1e6 - 400000.0;
			uint32_t want = n > half ? c + 1 : n < half ? c :
					c % 2 ? c + 1 : c;

			if (!t_code_is(t_ranges[k].vrange << 2, hv, want))
				halves = 0;
		}
	check("the float nearest to each half step: the nearest code", halves);

	/* Every code decodes to the float nearest to 0.4 V + code x step. */
	exact = 1;
	for (k = 0; k < 4; k++)
		for (c = 0; c < 256; c++)
			if (!t_nearest(tps6287_vset_to_v(t_ranges[k].vrange << 2, c),
				       400000L + (long)c * t_step_uv[k]))
				exact = 0;
	check("the 256 codes of each range decode to the nearest float", exact);

	/* Only CONTROL2 b[3:2] selects the step. */
	others = 1;
	for (k = 0; k < 4; k++)
		for (noise = 0; noise < 256; noise++) {
			if (noise & 0x0c)
				continue;
			c2 = noise | t_ranges[k].vrange << 2;
			if (tps6287_vset_to_v(c2, 60) != t_ranges[k].v_60 ||
			    !t_code_is(c2, 0.55f, t_ranges[k].code_055))
				others = 0;
		}
	check("only CONTROL2 b[3:2] changes the conversion", others);

	/* The cases of REGISTROS.md 7.6 that put more than 0.70 V. */
	ok = tps6287_vset_to_v(0x08, 60) == 0.70f &&
	     tps6287_vset_to_v(0x04, 121) > 0.70f &&
	     tps6287_vset_to_v(0x04, 120) == 0.70f &&
	     tps6287_vset_to_v(0x00, 241) > 0.70f &&
	     tps6287_vset_to_v(0x08, 61) > 0.70f &&
	     tps6287_vset_to_v(0x04, 0xff) == 1.0375f &&
	     tps6287_vset_to_v(0x0c, 0xff) == 1.675f;
	check("REGISTROS.md 7.6: 60 in 10 is 0.70 V, 121/241/61 pass 0.70 V", ok);
	check("JE2 examples (p23): 0x50 is 0.8 V, 0x5F 0.875 V in 5 mV",
	      tps6287_vset_to_v(0x08, 0x50) == 0.8f &&
	      tps6287_vset_to_v(0x08, 0x5f) == 0.875f &&
	      t_code_is(0x08, 0.8f, 0x50) && t_code_is(0x08, 0.875f, 0x5f));
}

/* --- no instance --------------------------------------------------------- */

static void test_no_instance(void)
{
	struct tps6287 z, other, nobus, *cases[4];
	struct tps6287 d;
	const struct tps6287_reg *vset;
	uint32_t raw = T_SENT32;
	float f = T_SENTF;
	unsigned st = T_SENT32;
	int i, ok = 1;

	printf("\nWithout an instance\n");
	t_fake_dev(&d);
	vset = tps6287_reg_find(&d, "VSET");
	memset(&z, 0, sizeof(z));
	t_fake_dev(&other);
	other.magic = 0x4c544337u;
	t_fake_dev(&nobus);
	nobus.bus = NULL;
	cases[0] = &z;
	cases[1] = &other;
	cases[2] = &nobus;
	cases[3] = NULL;
	for (i = 0; i < 4; i++) {
		struct tps6287 *c = cases[i];

		ok = ok && tps6287_reg_count(c) == -EINVAL &&
		     tps6287_reg_at(c, 0) == NULL &&
		     tps6287_reg_find(c, "VSET") == NULL &&
		     tps6287_read_reg(c, vset, 0, &raw) == -EINVAL &&
		     tps6287_write_reg(c, vset, 0, 60) == -EINVAL &&
		     tps6287_update_reg(c, vset, 0, 0xff, 60) == -EINVAL &&
		     tps6287_decode(c, vset, 60, &f) == -EINVAL &&
		     tps6287_encode(c, vset, 0.55f, &raw) == -EINVAL &&
		     tps6287_read_value(c, vset, 0, &f) == -EINVAL &&
		     tps6287_write_value(c, vset, 0, 0.55f) == -EINVAL &&
		     tps6287_get_vout(c, &f) == -EINVAL &&
		     tps6287_set_vout(c, 0.55f) == -EINVAL &&
		     tps6287_read_status(c, &st) == -EINVAL;
	}
	check("zeroed, other magic, no bus, NULL: -EINVAL or NULL everywhere", ok);
	check("... outputs unchanged",
	      raw == T_SENT32 && f == T_SENTF && st == T_SENT32);
}

/* --- arguments ----------------------------------------------------------- */

static void test_arguments(void)
{
	struct tps6287 d, copy;
	struct tps6287_reg fake;
	const struct tps6287_reg *vset, *c1, *st;
	uint32_t raw = T_SENT32;
	float f = T_SENTF, inf = 1e30f * 1e30f, nan = inf - inf;
	int i, n, ok;

	printf("\nArgument checks (none reaches the bus)\n");
	t_fake_dev(&d);
	vset = tps6287_reg_find(&d, "VSET");
	c1 = tps6287_reg_find(&d, "CONTROL1");
	st = tps6287_reg_find(&d, "STATUS");
	fake = *vset;

	ok = tps6287_read_reg(&d, vset, 1, &raw) == -EINVAL &&
	     tps6287_read_reg(&d, vset, -1, &raw) == -EINVAL &&
	     tps6287_write_reg(&d, vset, 1, 60) == -EINVAL &&
	     tps6287_update_reg(&d, vset, 1, 1, 1) == -EINVAL &&
	     tps6287_read_value(&d, vset, 1, &f) == -EINVAL &&
	     tps6287_write_value(&d, vset, 1, 0.55f) == -EINVAL;
	check("page other than 0: -EINVAL", ok);
	ok = tps6287_read_reg(&d, &fake, 0, &raw) == -EINVAL &&
	     tps6287_write_reg(&d, &fake, 0, 60) == -EINVAL &&
	     tps6287_read_value(&d, &fake, 0, &f) == -EINVAL &&
	     tps6287_write_value(&d, &fake, 0, 0.55f) == -EINVAL &&
	     tps6287_decode(&d, &fake, 60, &f) == -EINVAL &&
	     tps6287_read_reg(&d, NULL, 0, &raw) == -EINVAL;
	check("a descriptor that is not from the table, or NULL: -EINVAL", ok);
	ok = tps6287_read_reg(&d, vset, 0, NULL) == -EINVAL &&
	     tps6287_read_value(&d, vset, 0, NULL) == -EINVAL &&
	     tps6287_decode(&d, vset, 60, NULL) == -EINVAL &&
	     tps6287_encode(&d, vset, 0.55f, NULL) == -EINVAL &&
	     tps6287_get_vout(&d, NULL) == -EINVAL &&
	     tps6287_read_status(&d, NULL) == -EINVAL;
	check("NULL output: -EINVAL", ok);
	ok = tps6287_write_reg(&d, vset, 0, 0x100) == -ERANGE &&
	     tps6287_write_reg(&d, c1, 0, 0xffffffffu) == -ERANGE &&
	     tps6287_update_reg(&d, vset, 0, 0x1ff, 0) == -ERANGE &&
	     tps6287_update_reg(&d, c1, 0, 0x0f, 0x10) == -EINVAL;
	check("raw or mask above 0xFF -ERANGE; val outside mask -EINVAL", ok);
	ok = tps6287_write_reg(&d, st, 0, 0) == -EACCES &&
	     tps6287_update_reg(&d, st, 0, 1, 0) == -EACCES &&
	     tps6287_write_value(&d, st, 0, 0.0f) == -EACCES;
	check("write of STATUS: -EACCES", ok);

	n = tps6287_reg_count(&d);
	ok = 1;
	for (i = 0; i < n; i++)
		ok = ok && tps6287_decode(&d, tps6287_reg_at(&d, i), 60, &f) ==
				   -EOPNOTSUPP &&
		     tps6287_encode(&d, tps6287_reg_at(&d, i), 0.55f, &raw) ==
			     -EOPNOTSUPP;
	check("decode and encode of every register: -EOPNOTSUPP", ok);
	ok = tps6287_read_value(&d, c1, 0, &f) == -EOPNOTSUPP &&
	     tps6287_read_value(&d, st, 0, &f) == -EOPNOTSUPP &&
	     tps6287_write_value(&d, c1, 0, 1.0f) == -EOPNOTSUPP;
	check("read_value/write_value of a bit field: -EOPNOTSUPP", ok);
	ok = tps6287_write_value(&d, vset, 0, nan) == -EINVAL &&
	     tps6287_set_vout(&d, nan) == -EINVAL;
	check("write_value of VSET and set_vout with NaN: -EINVAL", ok);
	check("... every output unchanged",
	      raw == T_SENT32 && f == T_SENTF);

	copy = d;
	ok = tps6287_init(NULL, T_FAKE_BUS, 0x44) == -EINVAL &&
	     tps6287_init(&d, NULL, 0x44) == -EINVAL &&
	     tps6287_init(&d, T_FAKE_BUS, 0x80) == -EINVAL &&
	     tps6287_init(&d, T_FAKE_BUS, 0x144) == -EINVAL;
	check("init: NULL, address above 0x7F: -EINVAL", ok);
	ok = tps6287_init(&d, T_FAKE_BUS, 0x00) == -ENODEV &&
	     tps6287_init(&d, T_FAKE_BUS, 0x43) == -ENODEV &&
	     tps6287_init(&d, T_FAKE_BUS, 0x48) == -ENODEV &&
	     tps6287_init(&d, T_FAKE_BUS, 0x4d) == -ENODEV &&
	     tps6287_init(&d, T_FAKE_BUS, 0x7f) == -ENODEV;
	check("init: an address outside 0x44-0x47: -ENODEV, not read", ok);
	check("... instance unchanged", memcmp(&copy, &d, sizeof(d)) == 0);
}

static void test_version(void)
{
	char want[32];

	printf("\nVersion\n");
	snprintf(want, sizeof(want), "%d.%d.%d+", TPS6287_VERSION_MAJOR,
		 TPS6287_VERSION_MINOR, TPS6287_VERSION_PATCH);
	check("tps6287_version() matches the header",
	      strncmp(tps6287_version(), want, strlen(want)) == 0);
}

static void pure_tests(void)
{
	test_version();
	test_table();
	test_conversion();
	test_no_instance();
	test_arguments();
}

#ifndef TPS6287_PURE_ONLY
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
	printf("test_tps6287 %s\n", tps6287_version());
	pure_tests();
	printf("\nRESULT: %s (%d failed)\n", failures ? "FAIL" : "PASS",
	       failures);
	return failures ? 1 : 0;
}
#endif
