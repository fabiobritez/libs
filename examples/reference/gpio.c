/*
 * Reference board I/O expanders: the SX1509B part of the example
 * application.
 *
 * ideas.md says only that there are two of these chips on the bus; what
 * each line drives, and what the firmware writes to them today, is not
 * known (device/sx1509b/REGISTROS.md, questions P1 and P6). A line can be
 * an enable or a reset, so this part only reads: it writes no direction,
 * no level and no pull.
 */
#include <stdio.h>

#include "i2c.h"
#include "sx1509b.h"

#include "gpio.h"

/* -- board description (to board.c) -------------------------------------- */

/* ADDR1 = 0 on both; ADDR0 = 0 on the first, 1 on the second. */
const struct gpio_chip gpio_chips[GPIO_CHIPS] = {
	{ "SX1509B_0", 0x3e },
	{ "SX1509B_1", 0x3f },
};

/*
 * Line to net. The names are placeholders: replace them with the ones of
 * the schematic, and drop the lines that go nowhere.
 */
const struct gpio_line gpio_lines[GPIO_LINES] = {
	{ "EXP0_IO0", 0, 0 }, { "EXP0_IO1", 0, 1 },
	{ "EXP0_IO2", 0, 2 }, { "EXP0_IO3", 0, 3 },
	{ "EXP0_IO4", 0, 4 }, { "EXP0_IO5", 0, 5 },
	{ "EXP0_IO6", 0, 6 }, { "EXP0_IO7", 0, 7 },
	{ "EXP0_IO8", 0, 8 }, { "EXP0_IO9", 0, 9 },
	{ "EXP0_IO10", 0, 10 }, { "EXP0_IO11", 0, 11 },
	{ "EXP0_IO12", 0, 12 }, { "EXP0_IO13", 0, 13 },
	{ "EXP0_IO14", 0, 14 }, { "EXP0_IO15", 0, 15 },
	{ "EXP1_IO0", 1, 0 }, { "EXP1_IO1", 1, 1 },
	{ "EXP1_IO2", 1, 2 }, { "EXP1_IO3", 1, 3 },
	{ "EXP1_IO4", 1, 4 }, { "EXP1_IO5", 1, 5 },
	{ "EXP1_IO6", 1, 6 }, { "EXP1_IO7", 1, 7 },
	{ "EXP1_IO8", 1, 8 }, { "EXP1_IO9", 1, 9 },
	{ "EXP1_IO10", 1, 10 }, { "EXP1_IO11", 1, 11 },
	{ "EXP1_IO12", 1, 12 }, { "EXP1_IO13", 1, 13 },
	{ "EXP1_IO14", 1, 14 }, { "EXP1_IO15", 1, 15 },
};

/* -- the chips ------------------------------------------------------------ */

int gpio_init(struct i2c *bus, struct sx1509b devs[GPIO_CHIPS])
{
	unsigned i;
	int r;

	for (i = 0; i < GPIO_CHIPS; i++) {
		/* A weak check: the chip has no identity register. */
		r = sx1509b_init(&devs[i], bus, gpio_chips[i].addr);
		if (r) {
			fprintf(stderr, "%s at 0x%02x: %d\n", gpio_chips[i].name,
				gpio_chips[i].addr, r);
			return r;
		}
	}
	return 0;
}

int gpio_report(struct sx1509b devs[GPIO_CHIPS])
{
	unsigned outputs[GPIO_CHIPS], levels[GPIO_CHIPS], i;
	int r;

	for (i = 0; i < GPIO_CHIPS; i++) {
		r = sx1509b_get_direction(&devs[i], &outputs[i]);
		/* The pin levels, not the latch; clears pending interrupts. */
		if (!r)
			r = sx1509b_read_lines(&devs[i], &levels[i]);
		if (r) {
			fprintf(stderr, "%s: %d\n", gpio_chips[i].name, r);
			return r;
		}
	}
	for (i = 0; i < GPIO_LINES; i++) {
		const struct gpio_line *l = &gpio_lines[i];

		printf("%-12s %s IO%-2u %-6s %u\n", l->net,
		       gpio_chips[l->chip].name, l->line,
		       outputs[l->chip] >> l->line & 1u ? "output" : "input",
		       levels[l->chip] >> l->line & 1u);
	}
	return 0;
}
