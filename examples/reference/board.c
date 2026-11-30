/*
 * Reference application: the description of the board. Read it next to
 * the schematic.
 *
 * These are reference values: every application sets its own.
 * Several of the LTC2975 ones are outside what its datasheet specifies:
 * device/ltc297x/REGISTROS.md, section 8, lists each case.
 */
#include "board.h"

/*
 * The address comes from the ASEL pins: ltc297x_check reports the one the
 * chip derives from them.
 */
const struct pm_chip pm_chips[PM_CHIPS] = {
	{ "LTC2975_A", 0x5c },
	{ "LTC2975_B", 0x5f },
	{ "LTC2975_C", 0x62 },
};

/*
 * Channel to rail mapping: one supply set per chip, in this order. The net
 * names are placeholders built from the nominals: replace them,
 * and check the channels, with the schematic.
 */
const struct pm_rail pm_rails[PM_RAILS] = {
	{ "VDDC_A", 0, 0, 0.55f },
	{ "VDDM_A", 0, 1, 0.75f },
	{ "VDDA12_A", 0, 2, 1.2f },
	{ "VDDA18_A", 0, 3, 1.8f },
	{ "VDDC_B", 1, 0, 0.55f },
	{ "VDDM_B", 1, 1, 0.75f },
	{ "VDDA12_B", 1, 2, 1.2f },
	{ "VDDA18_B", 1, 3, 1.8f },
	{ "VDDC_C", 2, 0, 0.55f },
	{ "VDDM_C", 2, 1, 0.75f },
	{ "VDDA12_C", 2, 2, 1.2f },
	{ "VDDA18_C", 2, 3, 1.8f },
};

/*
 * REGISTROS.md section 8: the fast supervisor (OV and UV fault) is only
 * specified from 0.8 V, so the VDDC and VDDM fault limits and the VDDA12
 * UV fault have no specified accuracy; margins of +-35 % are wide.
 * VOUT_MAX equals the OV fault limit, so that no command goes above it.
 * POWER_GOOD_OFF only matters with pwrgd_off_uses_uv = 0 (section 8.5).
 */
const struct pm_vout_factors pm_vout_factors = {
	1.40f,	/* max */
	1.40f,	/* ov_fault */
	1.37f,	/* ov_warn */
	0.63f,	/* uv_warn */
	0.60f,	/* uv_fault */
	1.35f,	/* margin_high */
	0.65f,	/* margin_low */
	0.96f,	/* power_good_on */
	0.94f,	/* power_good_off */
};

const struct pm_common pm_common = {
	20.0f,	/* ton_rise_ms */
	30.0f,	/* ton_max_ms */
	100.0f,	/* ot_fault_c */
	95.0f,	/* ot_warn_c */
	/*
	 * Only UT_FAULT_LIMIT: UT_WARN_LIMIT keeps the chip's value (0 C from
	 * the factory: a warning, and ALERTB, below 0 C).
	 */
	-40.0f,	/* ut_fault_c */
	/*
	 * Thresholds are specified only from 4.5 V, and READ_IIN/READ_PIN
	 * are only valid from 4.5 V on VIN_SNS (section 8). 3.1 V encodes
	 * to 3.1015625 V and 2.9 V to 2.8984375 V.
	 */
	3.1f,	/* vin_on_v */
	2.9f,	/* vin_off_v */
};

/*
 * Channel to measuring point. The names are placeholders: replace them,
 * and check that every remote channel has a diode, with the schematic. A
 * remote channel without a diode reports a diode fault all the time.
 */
const struct th_point th_points[TH_POINTS] = {
	{ "MAX31730_DIE", 0 },
	{ "REMOTE_1", 1 },
	{ "REMOTE_2", 2 },
	{ "REMOTE_3", 3 },
};

/*
 * One core supply per DSP, 0.55 V each. The addresses and the net names
 * are placeholders: check both with the schematic.
 */
const struct vc_rail vc_rails[VC_RAILS] = {
	{ "VDDC_DSP0", 0x44, 0.55f },
	{ "VDDC_DSP1", 0x47, 0.55f },
	{ "VDDC_DSP2", 0x46, 0.55f },
};

/* ADDR1 = 0 on both; ADDR0 = 0 on the first, 1 on the second. */
const struct gpio_chip gpio_chips[GPIO_CHIPS] = {
	{ "SX1509B_0", 0x3e },
	{ "SX1509B_1", 0x3f },
};

/*
 * Line to net. The names are placeholders: replace them with the ones of
 * the schematic, and drop the lines that go nowhere.
 */
const struct gpio_line gpio_lines[GPIO_LINES] = {
	{ "EXP0_IO0", 0, 0 }, { "EXP0_IO1", 0, 1 },
	{ "EXP0_IO2", 0, 2 }, { "EXP0_IO3", 0, 3 },
	{ "EXP0_IO4", 0, 4 }, { "EXP0_IO5", 0, 5 },
	{ "EXP0_IO6", 0, 6 }, { "EXP0_IO7", 0, 7 },
	{ "EXP0_IO8", 0, 8 }, { "EXP0_IO9", 0, 9 },
	{ "EXP0_IO10", 0, 10 }, { "EXP0_IO11", 0, 11 },
	{ "EXP0_IO12", 0, 12 }, { "EXP0_IO13", 0, 13 },
	{ "EXP0_IO14", 0, 14 }, { "EXP0_IO15", 0, 15 },
	{ "EXP1_IO0", 1, 0 }, { "EXP1_IO1", 1, 1 },
	{ "EXP1_IO2", 1, 2 }, { "EXP1_IO3", 1, 3 },
	{ "EXP1_IO4", 1, 4 }, { "EXP1_IO5", 1, 5 },
	{ "EXP1_IO6", 1, 6 }, { "EXP1_IO7", 1, 7 },
	{ "EXP1_IO8", 1, 8 }, { "EXP1_IO9", 1, 9 },
	{ "EXP1_IO10", 1, 10 }, { "EXP1_IO11", 1, 11 },
	{ "EXP1_IO12", 1, 12 }, { "EXP1_IO13", 1, 13 },
	{ "EXP1_IO14", 1, 14 }, { "EXP1_IO15", 1, 15 },
};

/*
 * The net names are placeholders: replace them, and check which chip is
 * which, with the schematic.
 */
const struct an_chip an_chips[AN_CHIPS] = {
	{ "AD5593R_A", { "AN_A_IO0", "AN_A_IO1", "AN_A_IO2", "AN_A_IO3",
			 "AN_A_IO4", "AN_A_IO5", "AN_A_IO6", "AN_A_IO7" } },
	{ "AD5593R_B", { "AN_B_IO0", "AN_B_IO1", "AN_B_IO2", "AN_B_IO3",
			 "AN_B_IO4", "AN_B_IO5", "AN_B_IO6", "AN_B_IO7" } },
	{ "AD5593R_C", { "AN_C_IO0", "AN_C_IO1", "AN_C_IO2", "AN_C_IO3",
			 "AN_C_IO4", "AN_C_IO5", "AN_C_IO6", "AN_C_IO7" } },
};

/*
 * Placeholders. Which channels have a fan, and how many poles each one
 * has, come from the board: drop the channels without a fan and set the
 * poles. The names are placeholders too.
 */
const struct fan fans[FANS] = {
	{ "FAN_1", 1, 2 },
	{ "FAN_2", 2, 2 },
	{ "FAN_3", 3, 2 },
	{ "FAN_4", 4, 2 },
	{ "FAN_5", 5, 2 },
};

/*
 * Placeholders: which outputs are used, and what each one drives, come
 * from the schematic. Drop the outputs that go nowhere.
 */
const struct clk_output clk_outputs[CLK_OUTPUTS] = {
	{ "CLK_OUT0", 0 },
	{ "CLK_OUT1", 1 },
	{ "CLK_OUT2", 2 },
};

/*
 * The nets and channels are placeholders: replace them, and check the
 * channels, with the schematic.
 */
const struct adc_input adc_inputs[ADC_INPUTS] = {
	{ "ADC_IN0", 0 },
	{ "ADC_IN1", 1 },
	{ "ADC_IN2", 2 },
	{ "ADC_IN3", 3 },
};

/*
 * The nets and channels are placeholders: replace them, and check the
 * channels, with the schematic. Drop the outputs that go nowhere.
 */
const struct dac_output dac_outputs[DAC_OUTPUTS] = {
	{ "DAC_OUT0", 0 },
	{ "DAC_OUT1", 1 },
	{ "DAC_OUT2", 2 },
	{ "DAC_OUT3", 3 },
};
