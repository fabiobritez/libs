/*
 * Reference board I/O expanders: the SX1509B part of the example
 * application.
 */
#ifndef REFERENCE_GPIO_H
#define REFERENCE_GPIO_H

#include "sx1509b.h"

#include "board.h"

/* Identifies both expanders. Only reads. */
int gpio_init(struct i2c *bus, struct sx1509b devs[GPIO_CHIPS]);

/*
 * Prints the direction and the level of every line of gpio_lines. Only
 * reads, but reading the levels clears the pending interrupts of each
 * chip.
 */
int gpio_report(struct sx1509b devs[GPIO_CHIPS]);

#endif
