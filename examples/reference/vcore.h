/*
 * Reference board: the core supply regulators of the three DSPs.
 *
 * Three TPS6287B30LA0 on /dev/i2c-1, one per DSP core rail. Which address
 * is which DSP, and the nominal of each rail, come from ideas.md section 6:
 * check them with the schematic.
 */
#ifndef REFERENCE_VCORE_H
#define REFERENCE_VCORE_H

#include "tps6287.h"

#define VC_RAILS 3

struct vc_rail {
	const char *net;
	unsigned addr;		/* 7-bit I2C address of its TPS6287 */
	float nominal_v;
};

extern const struct vc_rail vc_rails[VC_RAILS];

/* Identifies the regulator of every rail. Only reads. */
int vcore_init(struct i2c *bus, struct tps6287 regs[VC_RAILS]);

/*
 * What the firmware does today: every rail to its nominal, in the order of
 * vc_rails. The code written depends on the range each chip has. It stops
 * at the first error (-ERANGE: the nominal does not fit that chip's range)
 * and returns it: that rail and the ones after it are not written.
 */
int vcore_configure(struct tps6287 regs[VC_RAILS]);

/* Prints the voltage each regulator is set to. Only reads. */
int vcore_report(struct tps6287 regs[VC_RAILS]);

#endif
