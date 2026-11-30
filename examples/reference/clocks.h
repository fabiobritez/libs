/*
 * Reference application: the Si5351 part.
 */
#ifndef REFERENCE_CLOCKS_H
#define REFERENCE_CLOCKS_H

#include "si5351.h"

/* Identifies the Si5351 at CLK_ADDR, as far as it can be. Only reads. */
int clocks_init(struct i2c *bus, struct si5351 *dev);

/*
 * Prints the status of the chip, and whether every output of clk_outputs
 * is enabled and at what frequency. Only reads.
 */
int clocks_report(struct si5351 *dev);

#endif
