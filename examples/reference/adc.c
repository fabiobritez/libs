/*
 * Reference board analog inputs: the ADS7953 part of the example
 * application.
 *
 * Like the firmware, it reads one channel at a time in manual mode, three
 * frames per channel. It never programs the chip: the range it converts
 * with is the one the board is known to use, not one it sets.
 */
#include <stdio.h>

#include "spi.h"
#include "ads7953.h"

#include "board.h"
#include "adc.h"

int adc_init(struct spi *bus, struct ads7953 *dev)
{
	int r = spi_set_mode(bus, 0);

	if (!r)
		r = ads7953_init(dev, bus);
	if (r)
		fprintf(stderr, "ADS7953 on %s: %d\n", ADC_SPI_PATH, r);
	return r;
}

int adc_report(struct ads7953 *dev)
{
	uint16_t code;
	unsigned i;
	float v;
	int r;

	for (i = 0; i < ADC_INPUTS; i++) {
		/* -EBADMSG: the answer named another channel; no code. */
		r = ads7953_read_code(dev, adc_inputs[i].channel, &code);
		if (!r)
			r = ads7953_code_to_volts(code, ADC_VREF_V, ADC_RANGE, &v);
		if (r) {
			fprintf(stderr, "ADS7953 %s: %d\n", adc_inputs[i].net, r);
			return r;
		}
		/* At the pin: dividers or sensors in front are the board's. */
		printf("%-10s ch %2u  code 0x%03x  %.4f V\n", adc_inputs[i].net,
		       adc_inputs[i].channel, (unsigned)code, (double)v);
	}
	return 0;
}
