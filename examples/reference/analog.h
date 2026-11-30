/*
 * Reference board analog I/O: the AD5593R part of the example
 * application.
 *
 * The board has three AD5593R on one bus, at the same address, told apart
 * by their A0 pins, which the FPGA drives (ideas.md section 5). The one
 * selected answers at AN_ADDR; the other two answer together at the other
 * address, which nothing here touches.
 *
 * Board data (to move to board.h and board.c): which bus, how each channel
 * is configured and which reference the chips use are not known
 * (DUDAS.md 14). The net names are placeholders: replace them with the
 * ones of the schematic.
 */
#ifndef REFERENCE_ANALOG_H
#define REFERENCE_ANALOG_H

#include "ad5593r.h"

#define AN_CHIPS 3
#define AN_ADDR 0x10		/* the selected chip */

/*
 * The voltage on the VREF pin of every AD5593R: 2.5 V with the internal
 * reference, or the external one's. Not known: check it with the
 * schematic.
 */
#define AN_VREF_V 2.5f

/* One chip and the net on each of its pins I/O0 to I/O7. */
struct an_chip {
	const char *name;
	const char *net[AD5593R_CHANNELS];
};

extern const struct an_chip an_chips[AN_CHIPS];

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
