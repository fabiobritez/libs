/*
 * Reference application: the ADS7953 part.
 */
#ifndef REFERENCE_ADC_H
#define REFERENCE_ADC_H

#include "ads7953.h"

/*
 * Puts the node in mode 0, which the chip needs, and initializes dev.
 * Sends no frame.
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
