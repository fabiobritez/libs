/*
 * Reference board temperatures: the MAX31730 part of the example
 * application.
 */
#ifndef REFERENCE_THERMAL_H
#define REFERENCE_THERMAL_H

#include "max31730.h"

/* Identifies the MAX31730 at TH_ADDR. Only reads. */
int thermal_init(struct i2c *bus, struct max31730 *dev);

/*
 * Prints the temperature of every point of th_points. Reads the
 * temperatures, then Diode Fault Status once, which clears it in the chip.
 */
int thermal_report(struct max31730 *dev);

#endif
