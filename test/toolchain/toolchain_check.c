/*
 * toolchain_check - confirms that a binary built with the project toolchain
 * runs on the board.
 *
 * It opens no bus and no device. It checks the C runtime (loader, glibc,
 * hard-float, pthread, clocks) and reports what the system looks like.
 * Exit status: 0 if every check passed, 1 otherwise.
 */
#define _POSIX_C_SOURCE 200809L

#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <sys/utsname.h>
#include <gnu/libc-version.h>

#define THREADS 4
#define ROUNDS 10000

static int failures;
static pthread_mutex_t lock;
static long counter;

static void check(const char *name, int ok)
{
	printf("  %-40s %s\n", name, ok ? "ok" : "FAIL");
	if (!ok)
		failures++;
}

/* CRC-8, polynomial 0x07: the one PMBus uses for PEC. */
static uint8_t crc8(const uint8_t *p, size_t n)
{
	uint8_t crc = 0;
	size_t i;
	int bit;

	for (i = 0; i < n; i++) {
		crc = (uint8_t)(crc ^ p[i]);
		for (bit = 0; bit < 8; bit++) {
			if (crc & 0x80)
				crc = (uint8_t)((crc << 1) ^ 0x07);
			else
				crc = (uint8_t)(crc << 1);
		}
	}
	return crc;
}

static float l11(uint16_t raw)
{
	int n = (raw >> 11) & 0x1f;
	int y = raw & 0x7ff;
	float v;

	if (n > 15)
		n -= 32;
	if (y > 1023)
		y -= 2048;
	v = (float)y;
	for (; n > 0; n--)
		v *= 2.0f;
	for (; n < 0; n++)
		v *= 0.5f;
	return v;
}

static float l16(uint16_t raw)
{
	return (float)raw * (1.0f / 8192.0f);
}

/* The bus libraries use a recursive mutex: lock it twice on purpose. */
static void *worker(void *arg)
{
	int i;

	(void)arg;
	for (i = 0; i < ROUNDS; i++) {
		pthread_mutex_lock(&lock);
		pthread_mutex_lock(&lock);
		counter++;
		pthread_mutex_unlock(&lock);
		pthread_mutex_unlock(&lock);
	}
	return NULL;
}

static int run_threads(void)
{
	pthread_mutexattr_t attr;
	pthread_t t[THREADS];
	int i;
	int started = 0;

	if (pthread_mutexattr_init(&attr))
		return 0;
	if (pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE))
		return 0;
	if (pthread_mutex_init(&lock, &attr))
		return 0;
	pthread_mutexattr_destroy(&attr);

	for (i = 0; i < THREADS; i++) {
		if (pthread_create(&t[i], NULL, worker, NULL))
			break;
		started++;
	}
	for (i = 0; i < started; i++)
		pthread_join(t[i], NULL);
	pthread_mutex_destroy(&lock);

	return started == THREADS && counter == (long)THREADS * ROUNDS;
}

static long elapsed_ms(const struct timespec *a, const struct timespec *b)
{
	return (long)(b->tv_sec - a->tv_sec) * 1000 +
	       (b->tv_nsec - a->tv_nsec) / 1000000;
}

static void node(const char *path)
{
	const char *state = "absent";

	if (access(path, F_OK) == 0)
		state = access(path, R_OK | W_OK) == 0 ?
			"present, read/write" : "present, no permission";
	printf("  %-40s %s\n", path, state);
}

static void cpuinfo(void)
{
	static const char *const keys[] = {
		"model name", "Features", "Hardware", "CPU part"
	};
	char line[512];
	unsigned seen = 0;
	size_t k;
	FILE *f = fopen("/proc/cpuinfo", "r");

	if (!f) {
		printf("  /proc/cpuinfo not readable\n");
		return;
	}
	while (fgets(line, (int)sizeof(line), f)) {
		for (k = 0; k < sizeof(keys) / sizeof(keys[0]); k++) {
			if (seen & (1u << k))
				continue;
			if (strncmp(line, keys[k], strlen(keys[k])))
				continue;
			seen |= 1u << k;
			printf("  %s", line);
		}
	}
	fclose(f);
}

int main(void)
{
	static const uint8_t crc_in[] = "123456789";
	static const uint8_t pec_in[] = { 0xB8, 0x00, 0x01 };
	struct utsname un;
	struct timespec t0, t1, wall, nap;
	long ms;
	int clock_ok;

	printf("toolchain_check\n");

	printf("\nBuilt with\n");
	printf("  compiler: GCC %s\n", __VERSION__);
	printf("  glibc headers: %d.%d\n", __GLIBC__, __GLIBC_MINOR__);
#ifdef __arm__
	printf("  target: ARMv%d, %s, %s\n", __ARM_ARCH,
#ifdef __thumb__
	       "Thumb",
#else
	       "ARM",
#endif
#ifdef __ARM_PCS_VFP
	       "hard-float");
#else
	       "soft-float ABI");
#endif
#else
	printf("  target: not ARM (PC build)\n");
#endif

	printf("\nRunning on\n");
	printf("  glibc: %s\n", gnu_get_libc_version());
	if (uname(&un) == 0)
		printf("  kernel: %s %s %s\n", un.sysname, un.release, un.machine);
	printf("  sizes: int %u, long %u, pointer %u, float %u, double %u\n",
	       (unsigned)sizeof(int), (unsigned)sizeof(long),
	       (unsigned)sizeof(void *), (unsigned)sizeof(float),
	       (unsigned)sizeof(double));
	cpuinfo();

	printf("\nChecks\n");
	check("CRC-8 of \"123456789\" is 0xF4", crc8(crc_in, 9) == 0xF4);
	check("PEC of B8 00 01 is 0xBC", crc8(pec_in, 3) == 0xBC);
	check("L11 0xD280 is 10.0", l11(0xD280) == 10.0f);
	check("L11 0xBA00 is 1.0", l11(0xBA00) == 1.0f);
	check("L11 0x8000 is 0.0", l11(0x8000) == 0.0f);
	check("L16 0x2000 is 1.0", l16(0x2000) == 1.0f);
	check("L16 0xF800 is 7.75", l16(0xF800) == 7.75f);
	check("4 threads, recursive mutex", run_threads());

	nap.tv_sec = 0;
	nap.tv_nsec = 20 * 1000000L;
	clock_ok = clock_gettime(CLOCK_MONOTONIC, &t0) == 0;
	nanosleep(&nap, NULL);
	clock_ok = clock_ok && clock_gettime(CLOCK_MONOTONIC, &t1) == 0;
	ms = clock_ok ? elapsed_ms(&t0, &t1) : -1;
	check("CLOCK_MONOTONIC measures a 20 ms sleep", ms >= 15 && ms <= 2000);
	printf("  measured: %ld ms\n", ms);

	printf("\nSystem (not checked, only reported)\n");
	if (clock_gettime(CLOCK_REALTIME, &wall) == 0)
		printf("  wall clock: %ld s since 1970\n", (long)wall.tv_sec);
	node("/dev/i2c-0");
	node("/dev/i2c-1");
	node("/dev/i2c-2");
	node("/dev/i2c-3");
	node("/dev/spidev0.0");
	node("/dev/spidev1.0");
	node("/dev/spidev2.0");
	node("/dev/mem");

	printf("\nRESULT: %s (%d failed)\n", failures ? "FAIL" : "PASS", failures);
	return failures ? 1 : 0;
}
