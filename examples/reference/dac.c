/*
 * Reference application: the AD5710R part.
 *
 * Its outputs drive real loads, up to 50 mA each, so this part only reads,
 * not even in "configure": no set_, no load_dac, no reset. The chip keeps
 * the types, enables, codes, range and reference it has. Reading has no
 * effect on any register (the flags are not cleared).
 */
#include <stdio.h>

#include "spi.h"
#include "ad5710r.h"

#include "board.h"
#include "dac.h"

int dac_init(struct spi *bus, struct ad5710r *dev)
{
	int r = spi_set_mode(bus, 0);

	if (!r)
		r = ad5710r_init_address(dev, bus, DAC_ADDRESS);
	/* -ENODEV: not the AD5710R's identity, or no chip at that address. */
	if (r)
		fprintf(stderr, "AD5710R on %s, address %u: %d\n", DAC_SPI_PATH,
			DAC_ADDRESS, r);
	return r;
}

int dac_report(struct ad5710r *dev)
{
	struct ad5710r_status st;
	unsigned i, ref, range, type, en, code;
	float v;
	int r;

	r = ad5710r_read_status(dev, &st);
	if (!r)
		r = ad5710r_get_reference(dev, &ref);
	if (!r)
		r = ad5710r_get_vdac_range(dev, &range);
	if (r) {
		fprintf(stderr, "AD5710R status: %d\n", r);
		return r;
	}
	/* RESET_WARNING is 1 after power-up until somebody clears it. */
	printf("AD5710R grade %u rev %u NOT_READY=%u CLOCK_COUNT_ERR=%u "
	       "CRC_ERR=%u PARTIAL_ACCESS_ERR=%u UPDATE_ERR=%u "
	       "RESET_WARNING=%u INTERFACE_ERR=%u\n",
	       dev->grade, dev->revision, st.not_ready, st.clock_count_err,
	       st.crc_err, st.partial_access_err, st.update_err,
	       st.reset_warning, st.interface_err);
	printf("AD5710R reference %s, VDAC range 0 to %sVREF\n",
	       ref == AD5710R_REF_INTERNAL ? "internal" : "external",
	       range == AD5710R_RANGE_2VREF ? "2 x " : "");
	for (i = 0; i < DAC_OUTPUTS; i++) {
		r = ad5710r_get_output_type(dev, dac_outputs[i].channel, &type);
		if (!r)
			r = ad5710r_get_output_enable(dev, dac_outputs[i].channel,
						      &en);
		if (!r)
			r = ad5710r_get_dac_code(dev, dac_outputs[i].channel,
						 &code);
		/*
		 * In units, as the type read says: the library converts, it
		 * does not read the type for that. The volts need the
		 * voltage on VREF, which the chip cannot report: board.h.
		 */
		if (!r)
			r = type == AD5710R_VDAC ?
			    ad5710r_code_to_volts(code, DAC_VREF_V, range, &v) :
			    ad5710r_code_to_milliamps(code, &v);
		if (r) {
			fprintf(stderr, "AD5710R %s: %d\n", dac_outputs[i].net,
				r);
			return r;
		}
		printf("%-10s OUT%u %s %-8s code 0x%04x %9.4f %s\n",
		       dac_outputs[i].net, dac_outputs[i].channel,
		       type == AD5710R_VDAC ? "VDAC" : "IDAC",
		       en ? "enabled" : "disabled", code, (double)v,
		       type == AD5710R_VDAC ? "V" : "mA");
	}
	return 0;
}
