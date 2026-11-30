/*
 * Example application, power part only.
 *
 *   reference            identifies the LTC2975 and prints telemetry (reads)
 *   reference configure  also WRITES the firmware configuration first
 *
 * It exists to show how the libraries are used and to check that they
 * link. Do not run "configure" on a board without the board owner's
 * agreement: it changes limits, and VOUT_COMMAND, of regulators that are
 * running.
 */
#include <stdio.h>
#include <string.h>

#include "i2c.h"
#include "ltc297x.h"

#include "board.h"
#include "power.h"

int main(int argc, char **argv)
{
	struct ltc297x chips[PM_CHIPS];
	struct i2c *bus = NULL;
	int configure = argc == 2 && strcmp(argv[1], "configure") == 0;
	int r;

	if (argc > 2 || (argc == 2 && !configure)) {
		fprintf(stderr, "usage: %s [configure]\n", argv[0]);
		return 2;
	}
	memset(chips, 0, sizeof(chips));
	r = i2c_open(PM_BUS, &bus);
	if (r) {
		fprintf(stderr, "%s: %d\n", PM_BUS, r);
		return 1;
	}
	r = power_init(bus, chips);
	if (!r && configure)
		r = power_configure(chips);
	if (!r)
		r = power_report(chips);
	i2c_close(bus);
	return r ? 1 : 0;
}
