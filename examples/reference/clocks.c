/*
 * Reference application: the Si5351 part.
 *
 * These clocks may feed the rest of the board, so this part only reads:
 * it writes no divider, enables nothing and resets no PLL. The chip runs
 * with what it loaded at power-up or what was written later.
 */
#include <errno.h>
#include <stdio.h>
#include <string.h>

#include "i2c.h"
#include "si5351.h"

#include "board.h"
#include "clocks.h"

int clocks_init(struct i2c *bus, struct si5351 *dev)
{
	int r = si5351_init(dev, bus, CLK_ADDR);

	/* -EAGAIN: still loading its configuration; the next run sees it. */
	if (r)
		fprintf(stderr, "Si5351 at 0x%02x: %d\n", CLK_ADDR, r);
	return r;
}

int clocks_report(struct si5351 *dev)
{
	static const struct si5351_ref ref = { CLK_XTAL_HZ, CLK_CLKIN_HZ };
	struct si5351_status st;
	unsigned i, en;
	float hz;
	int r;

	r = si5351_read_status(dev, &st);
	if (r) {
		fprintf(stderr, "Si5351 status: %d\n", r);
		return r;
	}
	/*
	 * The bits as read: LOL_B is for the Si5351A/C and LOS_CLKIN for the
	 * Si5351C (AN619 p13-p14); on other variants they mean nothing.
	 */
	printf("Si5351 LOL_A=%u LOS_XTAL=%u LOL_B(A/C)=%u LOS_CLKIN(C)=%u\n",
	       st.lol_a, st.los_xtal, st.lol_b, st.los_clkin);
	for (i = 0; i < CLK_OUTPUTS; i++) {
		r = si5351_get_output_enable(dev, clk_outputs[i].clk, &en);
		if (!r)
			r = si5351_get_output_freq(dev, clk_outputs[i].clk, &ref,
						   &hz);
		/*
		 * -ERANGE: the registers hold no valid divider (an unused
		 * output); -ENODATA: it needs a reference board.h says is
		 * absent. Neither is a bus error.
		 */
		if (r == -ERANGE || r == -ENODATA) {
			printf("%-14s CLK%u %-8s %s\n", clk_outputs[i].net,
			       clk_outputs[i].clk, en ? "enabled" : "disabled",
			       strerror(-r));
			continue;
		}
		if (r) {
			fprintf(stderr, "Si5351, CLK%u: %d\n", clk_outputs[i].clk,
				r);
			return r;
		}
		/* What the configuration gives; also when powered down. */
		printf("%-14s CLK%u %-8s %14.3f Hz\n", clk_outputs[i].net,
		       clk_outputs[i].clk, en ? "enabled" : "disabled",
		       (double)hz);
	}
	return 0;
}
