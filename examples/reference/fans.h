/*
 * Reference board fans: the EMC2305 part of the example application.
 */
#ifndef REFERENCE_FANS_H
#define REFERENCE_FANS_H

#include "emc2305.h"

/* Identifies the EMC2305 at FAN_ADDR. Only reads. */
int fans_init(struct i2c *bus, struct emc2305 *dev);

/*
 * Prints the drive and the speed of every fan of fans. Only reads: not
 * the status registers, which clear when read.
 */
int fans_report(struct emc2305 *dev);

#endif
