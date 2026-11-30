/*
 * Reference board: what is on the board, as the schematic shows it.
 *
 * Everything that belongs to this board lives here and not in the
 * libraries: which chip is on which bus and address, net names, nominals,
 * and limits as a fraction of the nominal. The drivers only see chips,
 * channels and volts.
 */
#ifndef REFERENCE_BOARD_H
#define REFERENCE_BOARD_H

/* The power managers: three LTC2975 on /dev/i2c-0. */
#define PM_BUS "/dev/i2c-0"
#define PM_CHIPS 3

struct pm_chip {
	const char *name;
	unsigned addr;
};

extern const struct pm_chip pm_chips[PM_CHIPS];

/* One supply rail: the net, and the LTC2975 channel that manages it. */
struct pm_rail {
	const char *net;
	unsigned chip;		/* index in pm_chips */
	unsigned channel;	/* LTC2975 page, 0 to 3 */
	float nominal_v;
};

#define PM_RAILS 12

extern const struct pm_rail pm_rails[PM_RAILS];

/*
 * Limits of every rail, as a fraction of its nominal (firmware
 * configuration, ideas.md section 6).
 */
struct pm_vout_factors {
	float max;
	float ov_fault;
	float ov_warn;
	float uv_warn;
	float uv_fault;
	float margin_high;
	float margin_low;
	float power_good_on;
	float power_good_off;
};

extern const struct pm_vout_factors pm_vout_factors;

/* Settings that are the same on every channel and every chip. */
struct pm_common {
	float ton_rise_ms;
	float ton_max_ms;
	float ot_fault_c;
	float ot_warn_c;
	float ut_fault_c;
	float vin_on_v;
	float vin_off_v;
};

extern const struct pm_common pm_common;

#endif
