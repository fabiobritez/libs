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

#include "board.h"
#include "gpio.h"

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
