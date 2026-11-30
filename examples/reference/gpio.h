/*
 * Reference board I/O expanders: the SX1509B part of the example
 * application.
 */
#ifndef REFERENCE_GPIO_H
#define REFERENCE_GPIO_H

#include "sx1509b.h"

/*
 * Board description: two SX1509B on /dev/i2c-1 (ideas.md section 6). It
 * belongs with the rest in board.h and board.c; it is here until the
 * example is integrated.
 */
#define GPIO_CHIPS 2

struct gpio_chip {
	const char *name;
	unsigned addr;		/* 7-bit I2C address */
};

extern const struct gpio_chip gpio_chips[GPIO_CHIPS];

/* What one line of an SX1509B carries, as the schematic names it. */
struct gpio_line {
	const char *net;
	unsigned chip;		/* index in gpio_chips */
	unsigned line;		/* 0 to 15: IO0 to IO15 */
};

#define GPIO_LINES (GPIO_CHIPS * SX1509B_LINES)

extern const struct gpio_line gpio_lines[GPIO_LINES];

/* Identifies both expanders. Only reads. */
int gpio_init(struct i2c *bus, struct sx1509b devs[GPIO_CHIPS]);

/*
 * Prints the direction and the level of every line of gpio_lines. Only
 * reads, but reading the levels clears the pending interrupts of each
 * chip.
 */
int gpio_report(struct sx1509b devs[GPIO_CHIPS]);

#endif
