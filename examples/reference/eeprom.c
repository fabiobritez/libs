/*
 * Reference application: the M24C64 part.
 *
 * What the EEPROM holds is the application's, so this part only reads: it
 * writes nothing, not even in "configure". The library sends two address
 * bytes: use it only at an address known to hold an M24C64 (m24c64.h).
 */
#include <stdint.h>
#include <stdio.h>

#include "i2c.h"
#include "m24c64.h"

#include "board.h"
#include "eeprom.h"

int eeprom_init(struct i2c *bus, struct m24c64 *dev)
{
	/* A current address read of one byte: something answers, no more. */
	int r = m24c64_init(dev, bus, EE_ADDR);

	if (r)
		fprintf(stderr, "M24C64 at 0x%02x: %d\n", EE_ADDR, r);
	return r;
}

int eeprom_report(struct m24c64 *dev)
{
	uint8_t buf[EE_READ_LEN];
	unsigned i;
	int r = m24c64_read(dev, EE_READ_OFFSET, buf, sizeof(buf));

	if (r) {
		fprintf(stderr, "M24C64 read: %d\n", r);
		return r;
	}
	/* 16 bytes per line, after the offset of the first one. */
	for (i = 0; i < EE_READ_LEN; i++) {
		if (i % 16 == 0)
			printf("0x%04x", EE_READ_OFFSET + i);
		printf(" %02x", (unsigned)buf[i]);
		if (i % 16 == 15 || i == EE_READ_LEN - 1)
			printf("\n");
	}
	return 0;
}
