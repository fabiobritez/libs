/*
 * Reference board analog I/O: the AD5593R part of the example
 * application.
 *
 * ideas.md says only that there are three AD5593R at 0x10, selected by an
 * A0 pin that the FPGA drives. What each channel is and which reference
 * the chips use are not known, so this part only reads what the firmware
 * configured: it writes no configuration, no DAC and no digital output.
 */
#include <errno.h>
#include <stdio.h>

#include "i2c.h"
#include "ad5593r.h"

#include "analog.h"

/*
 * Board data. The net names are placeholders: replace them, and check
 * which chip is which, with the schematic.
 */
const struct an_chip an_chips[AN_CHIPS] = {
	{ "AD5593R_A", { "AN_A_IO0", "AN_A_IO1", "AN_A_IO2", "AN_A_IO3",
			 "AN_A_IO4", "AN_A_IO5", "AN_A_IO6", "AN_A_IO7" } },
	{ "AD5593R_B", { "AN_B_IO0", "AN_B_IO1", "AN_B_IO2", "AN_B_IO3",
			 "AN_B_IO4", "AN_B_IO5", "AN_B_IO6", "AN_B_IO7" } },
	{ "AD5593R_C", { "AN_C_IO0", "AN_C_IO1", "AN_C_IO2", "AN_C_IO3",
			 "AN_C_IO4", "AN_C_IO5", "AN_C_IO6", "AN_C_IO7" } },
};

/* The registers that give each pin a function, and its name. */
static const struct {
	const char *reg;
	const char *function;
} functions[] = {
	{ "ADC_CONFIG", "analog in" },
	{ "DAC_CONFIG", "analog out" },
	{ "GPIO_CONFIG", "digital out" },
	{ "GPIO_OPENDRAIN_CONFIG", "open drain" },
	{ "GPIO_INPUT", "digital in" },
	{ "IO_TS_CONFIG", "three-state" },
	{ "PULLDWN_CONFIG", "pull-down" },
};

#define N_FUNCTIONS (sizeof(functions) / sizeof(functions[0]))

static int report(struct ad5593r *dev, const struct an_chip *c)
{
	uint32_t bits[N_FUNCTIONS];
	unsigned k, n;
	float v;
	int r = 0, any;

	for (k = 0; !r && k < N_FUNCTIONS; k++)
		r = ad5593r_read_reg(dev, ad5593r_reg_find(dev, functions[k].reg),
				     0, &bits[k]);
	if (r)
		return r;
	printf("%s\n", c->name);
	for (n = 0; n < AD5593R_CHANNELS; n++) {
		printf("  %-10s I/O%u ", c->net[n], n);
		any = 0;
		for (k = 0; k < N_FUNCTIONS; k++)
			if (bits[k] >> n & 1u) {
				printf("%s%s", any ? ", " : "", functions[k].function);
				any = 1;
			}
		if (!any)
			printf("no function");
		/* ADC_CONFIG is the first row: an analog input, also on a DAC pin. */
		if (bits[0] >> n & 1u) {
			r = ad5593r_read_adc(dev, n, AN_VREF_V, &v);
			if (r) {
				printf("\n");
				return r;
			}
			printf(": %.4f V", (double)v);
		}
		printf("\n");
	}
	return 0;
}

int analog_report(struct i2c *bus, unsigned chip)
{
	struct ad5593r dev;
	int r, u;

	if (chip >= AN_CHIPS)
		return -EINVAL;
	r = i2c_lock(bus);
	if (r)
		return r;
	/*
	 * Select an_chips[chip] here: drive the A0 pins through the FPGA so
	 * that it alone answers at AN_ADDR. Not written: which FPGA register
	 * does it, and with which value, is not known (DUDAS.md 14).
	 */
	r = ad5593r_init(&dev, bus, AN_ADDR);
	if (!r)
		r = report(&dev, &an_chips[chip]);
	if (r)
		fprintf(stderr, "%s at 0x%02x: %d\n", an_chips[chip].name,
			AN_ADDR, r);
	u = i2c_unlock(bus);
	return r ? r : u;
}
