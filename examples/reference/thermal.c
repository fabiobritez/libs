/*
 * Reference board temperatures: the MAX31730 part of the example
 * application.
 *
 * ideas.md says only that the chip measures its own temperature and three
 * remote ones; what the firmware does with it today (limits, THERM, mode)
 * is not known (device/max31730/REGISTROS.md, questions P8 and P9). So
 * this part only reads, and writes no configuration: the chip runs with
 * what it has.
 */
#include <stdio.h>

#include "i2c.h"
#include "max31730.h"

#include "board.h"
#include "thermal.h"

int thermal_init(struct i2c *bus, struct max31730 *dev)
{
	int r = max31730_init(dev, bus, TH_ADDR);

	if (r)
		fprintf(stderr, "MAX31730 at 0x%02x: %d\n", TH_ADDR, r);
	return r;
}

int thermal_report(struct max31730 *dev)
{
	float t[TH_POINTS];
	unsigned i, faults = 0;
	int r = 0;

	/*
	 * Temperatures first, faults after. A 0 fault bit vouches for a
	 * temperature only if the previous read of Diode Fault Status (by
	 * anyone: this program or the firmware) was at least one conversion
	 * cycle (350 ms) ago, and never before the first conversion, when
	 * 0x0000 has no fault bit.
	 */
	for (i = 0; !r && i < TH_POINTS; i++)
		r = max31730_read_temperature(dev, th_points[i].channel, &t[i]);
	if (!r)
		r = max31730_read_diode_faults(dev, &faults);
	if (r) {
		fprintf(stderr, "MAX31730: %d\n", r);
		return r;
	}
	for (i = 0; i < TH_POINTS; i++) {
		if (faults >> th_points[i].channel & 1u)
			printf("%-14s diode fault\n", th_points[i].name);
		else
			printf("%-14s %8.4f C\n", th_points[i].name,
			       (double)t[i]);
	}
	return 0;
}
