/* Reference board power: the LTC2975 part of the example application. */
#ifndef REFERENCE_POWER_H
#define REFERENCE_POWER_H

#include "ltc297x.h"

#include "board.h"

/* Identifies the three LTC2975 of pm_chips. Only reads. */
int power_init(struct i2c *bus, struct ltc297x chips[PM_CHIPS]);

/* Writes the firmware configuration to every channel and chip. */
int power_configure(struct ltc297x chips[PM_CHIPS]);

/* Prints the input and the telemetry of every rail. Only reads. */
int power_report(struct ltc297x chips[PM_CHIPS]);

#endif
