/*
 * Reference board analog inputs: the ADS7953 part of the example
 * application.
 *
 * The board data of this part (node, channels, reference, range) is here
 * and in adc.c until it joins board.h and board.c with the rest. None of
 * it is known yet: what each channel measures, the reference and the range
 * come from the schematic and the firmware (device/ads7953/LEEME.md).
 */
#ifndef REFERENCE_ADC_H
#define REFERENCE_ADC_H

#include "ads7953.h"

/*
 * The spidev node of the ADS7953: the application opens it with
 * spi_open(ADC_SPI_PATH, &bus) and passes the handle to adc_init. The
 * device tree of each board sets it; the library never assumes one.
 */
#define ADC_SPI_PATH "/dev/spidev2.0"

/* What one channel of the ADS7953 measures. */
struct adc_input {
	const char *net;	/* the net at the pin, as in the schematic */
	unsigned channel;	/* 0 to 15 */
};

#define ADC_INPUTS 4

extern const struct adc_input adc_inputs[ADC_INPUTS];

/* The voltage at REFP, in V, and the input range: 1 (0 to vref) or 2. */
extern const float adc_vref_v;
extern const unsigned adc_range;

/*
 * Puts the node in mode 0, which the chip needs (on the FPGA block it
 * already is, and nothing is written), and initializes dev. Sends no frame.
 */
int adc_init(struct spi *bus, struct ads7953 *dev);

/*
 * Prints the voltage at the pin of every input of adc_inputs, one channel
 * at a time. Stops at the first error and returns it. Leaves the chip in
 * manual mode with the last channel selected; range, GPIO and alarms keep
 * what the chip has.
 */
int adc_report(struct ads7953 *dev);

#endif
