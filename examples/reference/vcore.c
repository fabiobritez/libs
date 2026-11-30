/*
 * Reference board core supplies: the TPS6287 part of the example
 * application.
 *
 * vcore_configure() leaves every regulator at its nominal, which is what
 * the firmware does today (ideas.md section 6), with tps6287_set_vout and
 * nothing else: it does not change the range, the ramp or the enable. The
 * output follows with a ramp, and the change can pull the PG pin low for a
 * moment; what that means for the board is the application's business.
 */
#include <stdio.h>

#include "i2c.h"
#include "tps6287.h"

#include "vcore.h"

/* ideas.md section 6: VDDC of DSP0, DSP1 and DSP2, 0.55 V each. */
const struct vc_rail vc_rails[VC_RAILS] = {
	{ "VDDC_DSP0", 0x44, 0.55f },
	{ "VDDC_DSP1", 0x47, 0.55f },
	{ "VDDC_DSP2", 0x46, 0.55f },
};

int vcore_init(struct i2c *bus, struct tps6287 regs[VC_RAILS])
{
	unsigned i;
	int r;

	for (i = 0; i < VC_RAILS; i++) {
		/* A weak check: the chip has no identity register. */
		r = tps6287_init(&regs[i], bus, vc_rails[i].addr);
		if (r) {
			fprintf(stderr, "%s at 0x%02x: %d\n", vc_rails[i].net,
				vc_rails[i].addr, r);
			return r;
		}
	}
	return 0;
}

int vcore_configure(struct tps6287 regs[VC_RAILS])
{
	unsigned i;
	int r;

	for (i = 0; i < VC_RAILS; i++) {
		r = tps6287_set_vout(&regs[i], vc_rails[i].nominal_v);
		if (r) {
			fprintf(stderr, "%s: %d\n", vc_rails[i].net, r);
			return r;
		}
	}
	return 0;
}

int vcore_report(struct tps6287 regs[VC_RAILS])
{
	unsigned i;
	float v;
	int r, err = 0;

	for (i = 0; i < VC_RAILS; i++) {
		r = tps6287_get_vout(&regs[i], &v);
		if (r) {
			printf("%-10s error %d\n", vc_rails[i].net, r);
			err = r;
			continue;
		}
		/* The setpoint, not a measurement: the chip measures nothing. */
		printf("%-10s set to %.5f V (nominal %.3f)\n", vc_rails[i].net,
		       (double)v, (double)vc_rails[i].nominal_v);
	}
	return err;
}
