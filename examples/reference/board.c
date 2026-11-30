/*
 * Reference board description. Read it next to the schematic.
 *
 * The values reproduce the current firmware configuration as it is
 * (ideas.md section 6). Several of the LTC2975 ones are outside what its
 * datasheet specifies: device/ltc297x/REGISTROS.md, sections 8 and 10,
 * lists each case and the open question. They are kept as they are until
 * the board owner answers.
 */
#include "board.h"

/*
 * Chip C: the firmware emulator uses 0x5E. 0x62 is what ideas.md lists;
 * ltc297x_check reports the address the chip derives from its ASEL pins
 * (REGISTROS.md question P1).
 */
const struct pm_chip pm_chips[PM_CHIPS] = {
	{ "LTC2975_A", 0x5c },
	{ "LTC2975_B", 0x5f },
	{ "LTC2975_C", 0x62 },
};

/*
 * Channel to rail mapping: one supply set per chip, in this order. The net
 * names are placeholders built from the nominals of ideas.md: replace them,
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
 * UV fault have no specified accuracy; VOUT_MAX x1.8 lets the channel be
 * commanded above its OV fault (P2); margins of +-35 % are wide.
 * POWER_GOOD_OFF only matters with pwrgd_off_uses_uv = 0 (section 8.5).
 */
const struct pm_vout_factors pm_vout_factors = {
	1.80f,	/* max */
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
	 * The firmware lists one "UT -40 C". Read literally, it is
	 * UT_FAULT_LIMIT, and UT_WARN_LIMIT keeps the chip's value (0 C from
	 * the factory: a warning, and ALERTB, below 0 C). Question P4.
	 */
	-40.0f,	/* ut_fault_c */
	/*
	 * Thresholds are specified only from 4.5 V, and READ_IIN/READ_PIN
	 * are only valid from 4.5 V: what VIN_SNS is connected to is
	 * question P3. 3.1 V encodes to 3.1015625 V and 2.9 V to 2.8984375 V.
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
 * ideas.md section 6: VDDC of DSP0, DSP1 and DSP2, 0.55 V each. Which
 * address is which DSP comes from there too; the net names are
 * placeholders: check both with the schematic.
 */
const struct vc_rail vc_rails[VC_RAILS] = {
	{ "VDDC_DSP0", 0x44, 0.55f },
	{ "VDDC_DSP1", 0x47, 0.55f },
	{ "VDDC_DSP2", 0x46, 0.55f },
};
