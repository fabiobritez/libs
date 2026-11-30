/*
 * test_ads7953 - PC tests of what ads7953 does without a bus: how every
 * frame the library sends is built, bit by bit, how an answer is taken
 * apart, the conversion to volts in both ranges, and every argument check
 * (none of those calls may reach the bus). The frames on the bus are
 * tested on the board (ads7953_check), which includes this file with
 * ADS7953_PURE_ONLY defined to run the same checks there.
 *
 * An initialized instance without a chip is built with the private magic
 * (src/private.h), which also builds the frames: nothing new in the public
 * header. Its bus is a zeroed buffer that is not an open node; sound
 * validation never touches it. If a check were missing, spi would take its
 * zeroed mutex twice and hang (alarm() ends the run) or ioctl() descriptor
 * 0, which main() points at /dev/null: -ENOTTY, a FAIL.
 *
 * The references are typed from device/ads7953/REGISTROS.md (sections 3,
 * 4.1, 4.4, 6 and 7), not taken from src/.
 */
#ifndef ADS7953_PURE_ONLY
#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "ads7953.h"

static int failures;

static void check(const char *name, int ok)
{
	printf("  %-60s %s\n", name, ok ? "ok" : "FAIL");
	if (!ok)
		failures++;
}
#endif

#include "../src/private.h"

#define T_SENT16 0xa5a5u
#define T_SENTF 1234.5f

static union {
	long double ld;
	void *p;
	long long ll;
	unsigned char b[65536];
} t_fake_bus_mem;

#define T_FAKE_BUS ((struct spi *)(void *)&t_fake_bus_mem)

/* An initialized instance without a chip. */
static void t_fake_dev(struct ads7953 *d)
{
	memset(d, 0, sizeof(*d));
	d->bus = T_FAKE_BUS;
	d->magic = ADS7953_MAGIC;
}

#define T_N(a) (sizeof(a) / sizeof((a)[0]))

/* --- frames ------------------------------------------------------------- */

/*
 * Manual mode with DI11 = 0, channel c (REGISTROS.md 4.1, "Tramas útiles",
 * and section 7: 4 is 0x1200, 7 is 0x1380, 9 is 0x1480).
 */
static const uint16_t t_manual[16] = {
	0x1000, 0x1080, 0x1100, 0x1180, 0x1200, 0x1280, 0x1300, 0x1380,
	0x1400, 0x1480, 0x1500, 0x1580, 0x1600, 0x1680, 0x1700, 0x1780,
};

/* Bit DI<n> of a frame. */
static unsigned t_di(uint16_t w, unsigned n)
{
	return (unsigned)w >> n & 1u;
}

static void test_frames(void)
{
	unsigned c, b;
	int table = 1, mode = 1, chan = 1, rest = 1;

	printf("\nFrames\n");
	for (c = 0; c < 16; c++) {
		uint16_t w = ads7953_frame_manual(c);

		if (w != t_manual[c])
			table = 0;
		/* DI15-12 = 0001: manual; DI11 = 0: keep DI06-00. */
		if (t_di(w, 15) || t_di(w, 14) || t_di(w, 13) || !t_di(w, 12) ||
		    t_di(w, 11))
			mode = 0;
		/* DI10-07: the channel, DI10 the MSB. */
		if (t_di(w, 10) != (c >> 3 & 1u) || t_di(w, 9) != (c >> 2 & 1u) ||
		    t_di(w, 8) != (c >> 1 & 1u) || t_di(w, 7) != (c & 1u))
			chan = 0;
		/* DI06-00: range, power down, GPIO in SDO, GPO data: 0. */
		for (b = 0; b <= 6; b++)
			if (t_di(w, b))
				rest = 0;
	}
	check("manual frame of the 16 channels: 0x1000 + c x 0x80", table);
	check("... DI15-12 = 0001 and DI11 = 0 in all", mode);
	check("... DI10-07 is the channel, DI10 first", chan);
	check("... DI06-00 are 0 in all", rest);
	check("REGISTROS.md 7: channels 4, 7, 9 are 0x1200, 0x1380, 0x1480",
	      ads7953_frame_manual(4) == 0x1200 &&
	      ads7953_frame_manual(7) == 0x1380 &&
	      ads7953_frame_manual(9) == 0x1480);
	check("continue frame is 0x0000 (REGISTROS.md 4.4)",
	      ADS7953_FRAME_CONTINUE == 0x0000u);
}

/* --- answers ------------------------------------------------------------ */

static int t_answer(uint16_t w, unsigned ch, uint16_t code)
{
	return ads7953_answer_channel(w) == ch && ads7953_answer_code(w) == code;
}

static void test_answers(void)
{
	unsigned w;
	int all = 1;

	printf("\nAnswers\n");
	check("0x54D2 is channel 5, code 0x4D2 = 1234 (REGISTROS.md 3)",
	      t_answer(0x54d2, 5, 1234));
	check("0x0000 is channel 0, code 0; 0xFFFF channel 15, code 0xFFF",
	      t_answer(0x0000, 0, 0) && t_answer(0xffff, 15, 0xfff));
	check("0xF000 is channel 15, code 0; 0x0FFF channel 0, code 0xFFF",
	      t_answer(0xf000, 15, 0) && t_answer(0x0fff, 0, 0xfff));
	for (w = 0; w < 0x10000; w++)
		if (!t_answer((uint16_t)w, w >> 12, (uint16_t)(w & 0xfff)))
			all = 0;
	check("the 65536 words: DO15-12 the channel, DO11-00 the code", all);
}

/* --- volts -------------------------------------------------------------- */

/* The next float up or down, for a positive finite f. */
static float t_next(float f, int up)
{
	uint32_t u;

	memcpy(&u, &f, sizeof(u));
	u = up ? u + 1 : u - 1;
	memcpy(&f, &u, sizeof(f));
	return f;
}

/* f is the float nearest to x (no float is nearer). */
static int t_nearest(float f, double x)
{
	double d = (double)f - x;
	double lo = (double)t_next(f, 0) - x;
	double hi = (double)t_next(f, 1) - x;

	if (d < 0)
		d = -d;
	if (lo < 0)
		lo = -lo;
	if (hi < 0)
		hi = -hi;
	return d <= lo && d <= hi;
}

static int t_volts(uint16_t code, float vref, unsigned range, float *v)
{
	*v = T_SENTF;
	return ads7953_code_to_volts(code, vref, range, v);
}

/* Within tol of want, as the table of REGISTROS.md 6 prints it. */
static int t_about(uint16_t code, float vref, unsigned range, double want,
		   double tol)
{
	float v;
	double d;

	if (t_volts(code, vref, range, &v))
		return 0;
	d = (double)v - want;
	return d <= tol && d >= -tol;
}

static int t_exact(uint16_t code, float vref, unsigned range, float want)
{
	float v;

	return t_volts(code, vref, range, &v) == 0 && v == want;
}

static void test_volts(void)
{
	static const float vrefs[] = { 2.0f, 2.048f, 2.5f, 3.0f, 2.4999f };
	float inf = 1e30f * 1e30f, nan = inf - inf, v = T_SENTF;
	unsigned c, k, range;
	int exact = 1, nearest = 1, ok;

	printf("\nCode to volts\n");
	/* REGISTROS.md 6: the table of examples, to its printed digits. */
	check("2.5 V range 1: 0x001 0.61 mV, 1234 0.753174, 0x800 1.25, 0xFFF 2.499390",
	      t_about(0x001, 2.5f, 1, 0.00061035, 5e-9) &&
	      t_about(1234, 2.5f, 1, 0.753174, 5e-7) &&
	      t_exact(0x800, 2.5f, 1, 1.25f) &&
	      t_about(0xfff, 2.5f, 1, 2.499390, 5e-7));
	check("2.5 V range 2: 0x001 1.22 mV, 1234 1.506348, 0x800 2.5, 0xFFF 4.998779",
	      t_about(0x001, 2.5f, 2, 0.0012207, 5e-8) &&
	      t_about(1234, 2.5f, 2, 1.506348, 5e-7) &&
	      t_exact(0x800, 2.5f, 2, 2.5f) &&
	      t_about(0xfff, 2.5f, 2, 4.998779, 5e-7));
	check("2.048 V range 1: 0x001 0.5 mV, 1234 0.617, 0x800 1.024, 0xFFF 2.0475",
	      t_about(0x001, 2.048f, 1, 0.0005, 1e-9) &&
	      t_about(1234, 2.048f, 1, 0.617, 1e-7) &&
	      t_about(0x800, 2.048f, 1, 1.024, 1e-7) &&
	      t_about(0xfff, 2.048f, 1, 2.0475, 3e-7));
	check("3.0 V range 1: 0x001 0.73 mV, 1234 0.903809, 0x800 1.5, 0xFFF 2.999268",
	      t_about(0x001, 3.0f, 1, 0.00073242, 5e-9) &&
	      t_about(1234, 3.0f, 1, 0.903809, 5e-7) &&
	      t_exact(0x800, 3.0f, 1, 1.5f) &&
	      t_about(0xfff, 3.0f, 1, 2.999268, 5e-7));
	/* Table 8 (p41): zero, midscale, midscale - 1 LSB, full scale. */
	check("table 8: 0 is 0 V; 0x800 vref/2 or vref; 0x7FF and 0xFFF one LSB below",
	      t_exact(0, 2.5f, 1, 0.0f) && t_exact(0, 2.5f, 2, 0.0f) &&
	      t_exact(0x800, 2.0f, 1, 1.0f) && t_exact(0x800, 2.0f, 2, 2.0f) &&
	      t_exact(0x7ff, 2.0f, 1, 1.0f - 2.0f / 4096) &&
	      t_exact(0x7ff, 2.0f, 2, 2.0f - 4.0f / 4096) &&
	      t_exact(0xfff, 2.0f, 1, 2.0f - 2.0f / 4096) &&
	      t_exact(0xfff, 2.0f, 2, 4.0f - 4.0f / 4096));

	/*
	 * Exact values: with vref 2.0 a code is code / 2048 (or / 1024), with
	 * 2.5 it is code x 5 / 8192 (or / 4096); all are floats.
	 */
	for (c = 0; c <= 0xfff; c++)
		if (!t_exact((uint16_t)c, 2.0f, 1, (float)c / 2048.0f) ||
		    !t_exact((uint16_t)c, 2.0f, 2, (float)c / 1024.0f) ||
		    !t_exact((uint16_t)c, 2.5f, 1, (float)(c * 5) / 8192.0f) ||
		    !t_exact((uint16_t)c, 2.5f, 2, (float)(c * 5) / 4096.0f))
			exact = 0;
	check("the 4096 codes, vref 2.0 and 2.5, both ranges: exact", exact);

	for (k = 0; k < T_N(vrefs); k++)
		for (range = 1; range <= 2; range++)
			for (c = 1; c <= 0xfff; c++) {
				double want = (double)c * range *
					      (double)vrefs[k] / 4096.0;

				if (t_volts((uint16_t)c, vrefs[k], range, &v) ||
				    !t_nearest(v, want))
					nearest = 0;
			}
	check("the 4096 codes, five references, both ranges: nearest float",
	      nearest);

	v = T_SENTF;
	ok = ads7953_code_to_volts(0x1000, 2.5f, 1, &v) == -EINVAL &&
	     ads7953_code_to_volts(0xffff, 2.5f, 1, &v) == -EINVAL &&
	     ads7953_code_to_volts(0, 2.5f, 0, &v) == -EINVAL &&
	     ads7953_code_to_volts(0, 2.5f, 3, &v) == -EINVAL &&
	     ads7953_code_to_volts(0, 0.0f, 1, &v) == -EINVAL &&
	     ads7953_code_to_volts(0, -2.5f, 1, &v) == -EINVAL &&
	     ads7953_code_to_volts(0, nan, 1, &v) == -EINVAL &&
	     ads7953_code_to_volts(0, inf, 1, &v) == -EINVAL &&
	     ads7953_code_to_volts(0, -inf, 2, &v) == -EINVAL &&
	     ads7953_code_to_volts(0, 2.5f, 1, NULL) == -EINVAL;
	check("code above 0xFFF, range not 1 or 2, vref <= 0, NaN, inf, NULL: -EINVAL",
	      ok);
	check("... output unchanged", v == T_SENTF);
}

/* --- no instance -------------------------------------------------------- */

static void test_no_instance(void)
{
	struct ads7953 z, other, nobus, *cases[4];
	uint16_t code = T_SENT16;
	int i, ok = 1;

	printf("\nWithout an instance\n");
	memset(&z, 0, sizeof(z));
	t_fake_dev(&other);
	other.magic = 0x54363837u;
	t_fake_dev(&nobus);
	nobus.bus = NULL;
	cases[0] = &z;
	cases[1] = &other;
	cases[2] = &nobus;
	cases[3] = NULL;
	for (i = 0; i < 4; i++)
		ok = ok && ads7953_read_code(cases[i], 4, &code) == -EINVAL;
	check("read_code: zeroed, other magic, no bus, NULL: -EINVAL", ok);
	check("... code unchanged", code == T_SENT16);
}

/* --- arguments ---------------------------------------------------------- */

static void test_arguments(void)
{
	struct ads7953 d, copy;
	uint16_t code = T_SENT16;
	int ok;

	printf("\nArgument checks (none reaches the bus)\n");
	t_fake_dev(&d);
	ok = ads7953_read_code(&d, 16, &code) == -EINVAL &&
	     ads7953_read_code(&d, 0xffffffffu, &code) == -EINVAL &&
	     ads7953_read_code(&d, 0, NULL) == -EINVAL;
	check("read_code: channel above 15, NULL code: -EINVAL", ok);
	check("... code unchanged", code == T_SENT16);

	copy = d;
	ok = ads7953_init(NULL, T_FAKE_BUS, 0) == -EINVAL &&
	     ads7953_init(&d, NULL, 0) == -EINVAL &&
	     ads7953_init(&d, T_FAKE_BUS, 1) == -EINVAL &&
	     ads7953_init(&d, T_FAKE_BUS, 0xffffffffu) == -EINVAL;
	check("init: NULL dev or bus, addr other than 0: -EINVAL", ok);
	check("... instance unchanged", memcmp(&copy, &d, sizeof(d)) == 0);
	memset(&d, 0, sizeof(d));
	ok = ads7953_init(&d, T_FAKE_BUS, 0) == 0 && d.bus == T_FAKE_BUS &&
	     d.magic == ADS7953_MAGIC;
	check("init: keeps the bus and sets the magic", ok);
}

static void test_version(void)
{
	char want[32];

	printf("\nVersion\n");
	snprintf(want, sizeof(want), "%d.%d.%d+", ADS7953_VERSION_MAJOR,
		 ADS7953_VERSION_MINOR, ADS7953_VERSION_PATCH);
	check("ads7953_version() matches the header",
	      strncmp(ads7953_version(), want, strlen(want)) == 0);
}

static void pure_tests(void)
{
	test_version();
	test_frames();
	test_answers();
	test_volts();
	test_no_instance();
	test_arguments();
}

#ifndef ADS7953_PURE_ONLY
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
	printf("test_ads7953 %s\n", ads7953_version());
	pure_tests();
	printf("\nRESULT: %s (%d failed)\n", failures ? "FAIL" : "PASS",
	       failures);
	return failures ? 1 : 0;
}
#endif
