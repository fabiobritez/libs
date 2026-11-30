/*
 * Reference board analog I/O: the AD5593R part of the example
 * application.
 */
#ifndef REFERENCE_ANALOG_H
#define REFERENCE_ANALOG_H

#include "ad5593r.h"

/*
 * Reads chip (an index in an_chips): identifies it, prints the
 * configuration of each channel, as the firmware left it, and the voltage
 * of each channel configured as an analog input. It configures nothing.
 * Converting a channel writes ADC_SEQ, which is left with the last
 * channel read: that is the only write.
 *
 * It holds the bus for the whole sequence, and the selection of the chip
 * goes inside that hold. The selection is not written (how the FPGA drives
 * A0 is not known): until it is, do not run this on a board with several
 * AD5593R, or it reads whichever chips answer at AN_ADDR.
 */
int analog_report(struct i2c *bus, unsigned chip);

#endif
