/*
 * Reference board power: the LTC2975 part of the example application.
 *
 * power_configure() writes what the firmware writes today to every
 * channel (ideas.md section 6), with the set_ functions; it reads only the
 * temperature limits, to keep UT_WARN_LIMIT, which the firmware does not
 * set.
 * On a channel that is on, new limits or a new VOUT_COMMAND can trip its
 * OV or UV protection: configure with the channels off. power_report()
 * only reads.
 */
#include <errno.h>
#include <stdio.h>

#include "i2c.h"
#include "ltc297x.h"

#include "board.h"
#include "power.h"

static void vout_of(float nominal_v, struct ltc297x_vout *v)
{
	const struct pm_vout_factors *f = &pm_vout_factors;

	v->command_v = nominal_v;
	v->max_v = nominal_v * f->max;
	v->ov_fault_v = nominal_v * f->ov_fault;
	v->ov_warn_v = nominal_v * f->ov_warn;
	v->uv_warn_v = nominal_v * f->uv_warn;
	v->uv_fault_v = nominal_v * f->uv_fault;
	v->margin_high_v = nominal_v * f->margin_high;
	v->margin_low_v = nominal_v * f->margin_low;
	v->power_good_on_v = nominal_v * f->power_good_on;
	v->power_good_off_v = nominal_v * f->power_good_off;
}

int power_init(struct i2c *bus, struct ltc297x chips[PM_CHIPS])
{
	unsigned i;
	int r;

	for (i = 0; i < PM_CHIPS; i++) {
		r = ltc297x_init(&chips[i], bus, pm_chips[i].addr);
		if (r) {
			fprintf(stderr, "%s at 0x%02x: %d\n", pm_chips[i].name,
				pm_chips[i].addr, r);
			return r;
		}
		if (chips[i].model != LTC297X_MODEL_LTC2975) {
			fprintf(stderr, "%s: model %u, expected an LTC2975\n",
				pm_chips[i].name, chips[i].model);
			return -ENODEV;
		}
	}
	return 0;
}

/* One rail: output voltage window, sequencing times, temperature limits. */
static int configure_rail(struct ltc297x *dev, const struct pm_rail *rail)
{
	struct ltc297x_vout v;
	struct ltc297x_ton t;
	struct ltc297x_temp_limits tl;
	int r;

	vout_of(rail->nominal_v, &v);
	r = ltc297x_set_vout(dev, rail->channel, &v);
	if (r)
		return r;

	t.rise_ms = pm_common.ton_rise_ms;
	t.max_fault_ms = pm_common.ton_max_ms;
	r = ltc297x_set_ton(dev, rail->channel, &t);
	if (r)
		return r;

	/* UT_WARN_LIMIT is not in the firmware configuration: kept as it is. */
	r = ltc297x_get_temp_limits(dev, rail->channel, &tl);
	if (r)
		return r;
	tl.ot_fault_c = pm_common.ot_fault_c;
	tl.ot_warn_c = pm_common.ot_warn_c;
	tl.ut_fault_c = pm_common.ut_fault_c;
	return ltc297x_set_temp_limits(dev, rail->channel, &tl);
}

int power_configure(struct ltc297x chips[PM_CHIPS])
{
	struct ltc297x_vin vin;
	unsigned i;
	int r;

	for (i = 0; i < PM_RAILS; i++) {
		r = configure_rail(&chips[pm_rails[i].chip], &pm_rails[i]);
		if (r) {
			fprintf(stderr, "%s: %d\n", pm_rails[i].net, r);
			return r;
		}
	}
	vin.on_v = pm_common.vin_on_v;
	vin.off_v = pm_common.vin_off_v;
	for (i = 0; i < PM_CHIPS; i++) {
		r = ltc297x_set_vin(&chips[i], &vin);
		if (r) {
			fprintf(stderr, "%s VIN_ON/VIN_OFF: %d\n", pm_chips[i].name,
				r);
			return r;
		}
	}
	return 0;
}

int power_report(struct ltc297x chips[PM_CHIPS])
{
	struct ltc297x_telemetry t;
	struct ltc297x_input in;
	unsigned i;
	int r, err = 0;

	for (i = 0; i < PM_CHIPS; i++) {
		r = ltc297x_read_input(&chips[i], &in);
		if (r)
			err = r;
		else
			printf("%-10s VIN %.3f V  IIN %.3f A  PIN %.3f W\n",
			       pm_chips[i].name, (double)in.vin_v,
			       (double)in.iin_a, (double)in.pin_w);
	}
	for (i = 0; i < PM_RAILS; i++) {
		r = ltc297x_read_telemetry(&chips[pm_rails[i].chip],
					   pm_rails[i].channel, &t);
		if (r) {
			printf("%-10s error %d\n", pm_rails[i].net, r);
			err = r;
			continue;
		}
		printf("%-10s %.4f V (nominal %.3f)  %.3f A  %.1f C  %.3f W\n",
		       pm_rails[i].net, (double)t.vout_v,
		       (double)pm_rails[i].nominal_v, (double)t.iout_a,
		       (double)t.temperature_c, (double)t.pout_w);
	}
	return err;
}
