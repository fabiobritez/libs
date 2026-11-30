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

#include "thermal.h"

/*
 * Channel to measuring point. The names are placeholders: replace them,
 * and check that every remote channel has a diode, with the schematic. A
 * remote channel without a diode reports a diode fault all the time.
 */
const struct thermal_point thermal_points[THERMAL_POINTS] = {
	{ "MAX31730_DIE", 0 },
	{ "REMOTE_1", 1 },
	{ "REMOTE_2", 2 },
	{ "REMOTE_3", 3 },
};

int thermal_init(struct i2c *bus, struct max31730 *dev)
{
	int r = max31730_init(dev, bus, THERMAL_ADDR);

	if (r)
		fprintf(stderr, "MAX31730 at 0x%02x: %d\n", THERMAL_ADDR, r);
	return r;
}

int thermal_read(struct max31730 *dev,
		 struct thermal_reading out[THERMAL_POINTS])
{
	struct thermal_reading t[THERMAL_POINTS];
	unsigned i, faults = 0;
	int r = 0;

	/*
	 * Temperatures first, faults after. valid holds only if the previous
	 * thermal_read was at least one conversion cycle (350 ms) ago, and
	 * never before the first conversion, when 0x0000 has no fault bit.
	 */
	for (i = 0; !r && i < THERMAL_POINTS; i++)
		r = max31730_read_temperature(dev, thermal_points[i].channel,
					      &t[i].temperature_c);
	if (!r)
		r = max31730_read_diode_faults(dev, &faults);
	if (r)
		return r;
	for (i = 0; i < THERMAL_POINTS; i++) {
		out[i].temperature_c = t[i].temperature_c;
		out[i].valid = !(faults >> thermal_points[i].channel & 1u);
	}
	return 0;
}

int thermal_report(struct max31730 *dev)
{
	struct thermal_reading t[THERMAL_POINTS];
	unsigned i;
	int r;

	r = thermal_read(dev, t);
	if (r) {
		fprintf(stderr, "MAX31730: %d\n", r);
		return r;
	}
	for (i = 0; i < THERMAL_POINTS; i++) {
		if (t[i].valid)
			printf("%-14s %8.4f C\n", thermal_points[i].name,
			       (double)t[i].temperature_c);
		else
			printf("%-14s diode fault\n", thermal_points[i].name);
	}
	return 0;
}
