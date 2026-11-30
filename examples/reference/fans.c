/*
 * Reference board fans: the EMC2305 part of the example application.
 *
 * What the firmware does with this chip today (direct drive or the speed
 * algorithm, polarity, output type, watchdog) is not known
 * (device/emc2305/REGISTROS.md, questions P1 to P3). So this part only
 * reads, and writes nothing, not even in "configure": the chip runs with
 * what it has. It does not read the status registers either (0x24 to
 * 0x27): reading clears them, also for the firmware.
 */
#include <stdio.h>

#include "i2c.h"
#include "emc2305.h"

#include "board.h"
#include "fans.h"

int fans_init(struct i2c *bus, struct emc2305 *dev)
{
	int r = emc2305_init(dev, bus, FAN_ADDR);

	if (r)
		fprintf(stderr, "EMC2305 at 0x%02x: %d\n", FAN_ADDR, r);
	return r;
}

int fans_report(struct emc2305 *dev)
{
	float drive, rpm;
	unsigned i;
	int r = 0;

	for (i = 0; !r && i < FANS; i++) {
		r = emc2305_get_drive(dev, fans[i].channel, &drive);
		if (!r)
			r = emc2305_read_rpm(dev, fans[i].channel, fans[i].poles,
					     &rpm);
		if (r) {
			fprintf(stderr, "EMC2305, fan %u: %d\n", fans[i].channel,
				r);
			return r;
		}
		/*
		 * 0 RPM is the most the count holds: a stopped fan, one slower
		 * than the range, or no fan on the channel.
		 */
		printf("%-14s drive %6.2f %%  %8.1f RPM\n", fans[i].name,
		       (double)drive, (double)rpm);
	}
	return 0;
}
