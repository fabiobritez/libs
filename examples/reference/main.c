/*
 * Example application for the reference board.
 *
 *   reference            only reads: identifies the chips and prints the
 *                        power telemetry, the temperatures and the core
 *                        supply setpoints. It writes nothing.
 *   reference configure  WRITES the firmware configuration first (LTC2975
 *                        limits and VOUT_COMMAND, TPS6287 VSET), then
 *                        reads as above.
 *
 * It exists to show how the libraries are used and to check that they
 * link. Do not run "configure" on a board without the board owner's
 * agreement: it changes limits and voltages of regulators that are
 * running.
 *
 * Each bus is opened once, here, and its handle goes to every part on it.
 */
#include <stdio.h>
#include <string.h>

#include "i2c.h"

#include "board.h"
#include "power.h"
#include "thermal.h"
#include "vcore.h"

static int open_bus(const char *path, struct i2c **bus)
{
	int r = i2c_open(path, bus);

	if (r)
		fprintf(stderr, "%s: cannot open: %s\n", path, strerror(-r));
	return r;
}

int main(int argc, char **argv)
{
	struct ltc297x pm[PM_CHIPS];
	struct max31730 th;
	struct tps6287 vc[VC_RAILS];
	struct i2c *i2c0 = NULL, *i2c1 = NULL;
	int configure = argc == 2 && strcmp(argv[1], "configure") == 0;
	int r;

	if (argc > 2 || (argc == 2 && !configure)) {
		fprintf(stderr, "usage: %s [configure]\n", argv[0]);
		return 2;
	}
	printf(configure ? "configure: WRITES the configuration, then reads\n"
			 : "read only: writes nothing\n");
	memset(pm, 0, sizeof(pm));
	memset(&th, 0, sizeof(th));
	memset(vc, 0, sizeof(vc));

	r = open_bus(I2C0_PATH, &i2c0);
	if (r)
		return 1;
	r = open_bus(I2C1_PATH, &i2c1);
	if (r) {
		i2c_close(i2c0);
		return 1;
	}

	r = power_init(i2c0, pm);
	if (!r)
		r = thermal_init(i2c0, &th);
	if (!r)
		r = vcore_init(i2c1, vc);
	if (!r && configure)
		r = power_configure(pm);
	if (!r && configure)
		r = vcore_configure(vc);
	if (!r) {
		printf("-- power\n");
		r = power_report(pm);
	}
	if (!r) {
		printf("-- temperatures\n");
		r = thermal_report(&th);
	}
	if (!r) {
		printf("-- core supplies\n");
		r = vcore_report(vc);
	}

	i2c_close(i2c1);
	i2c_close(i2c0);
	return r ? 1 : 0;
}
