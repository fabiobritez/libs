/*
 * Reference application: the AD5710R part.
 */
#ifndef REFERENCE_DAC_H
#define REFERENCE_DAC_H

#include "ad5710r.h"

/*
 * Puts the node in mode 0, which the chip needs, and identifies the
 * AD5710R at DAC_ADDRESS. Only reads.
 */
int dac_init(struct spi *bus, struct ad5710r *dev);

/*
 * Prints the status flags, the reference and the VDAC range, and the type,
 * enable, code and value (mA or V) of every output of dac_outputs. Only
 * reads: no set_, no output changes.
 */
int dac_report(struct ad5710r *dev);

#endif
