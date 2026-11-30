/*
 * Reference board core supplies: the TPS6287 part of the example
 * application.
 */
#ifndef REFERENCE_VCORE_H
#define REFERENCE_VCORE_H

#include "tps6287.h"

#include "board.h"

/* Identifies the regulator of every rail of vc_rails. Only reads. */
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
