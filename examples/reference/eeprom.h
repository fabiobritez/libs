/*
 * Reference application: the M24C64 part.
 */
#ifndef REFERENCE_EEPROM_H
#define REFERENCE_EEPROM_H

#include "m24c64.h"

/*
 * Checks that something answers at EE_ADDR (the chip has no identity).
 * Only reads.
 */
int eeprom_init(struct i2c *bus, struct m24c64 *dev);

/* Prints EE_READ_LEN bytes from EE_READ_OFFSET in hex. Only reads. */
int eeprom_report(struct m24c64 *dev);

#endif
