/*
 * Reference board: what is on the board, as the schematic shows it.
 *
 * Everything that belongs to this board lives here and not in the
 * libraries: which chip is on which bus and address, net names, nominals,
 * and limits as a fraction of the nominal. The drivers only see chips,
 * channels and volts. The net names are placeholders: replace them with
 * the ones of the schematic.
 */
#ifndef REFERENCE_BOARD_H
#define REFERENCE_BOARD_H

/*
 * The buses. The application opens each one once (i2c_open gives -EBUSY
 * the second time) and passes the handle to every part that uses it.
 */
#define I2C0_PATH "/dev/i2c-0"	/* the three LTC2975 and the MAX31730 */
#define I2C1_PATH "/dev/i2c-1"	/* the three TPS6287 */

/* Power managers: three LTC2975 on I2C0_PATH. */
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

/* Temperature sensor: one MAX31730 on I2C0_PATH, ADD to GND. */
#define TH_ADDR 0x1c
#define TH_POINTS 4

/* What one channel of the MAX31730 measures. */
struct th_point {
	const char *name;	/* the measuring point, as in the schematic */
	unsigned channel;	/* 0 local, 1 to 3 remote (DXP1..DXP3) */
};

extern const struct th_point th_points[TH_POINTS];

/* Core supplies: three TPS6287B30LA0 on I2C1_PATH, one per DSP core. */
#define VC_RAILS 3

struct vc_rail {
	const char *net;
	unsigned addr;		/* 7-bit I2C address of its TPS6287 */
	float nominal_v;
};

extern const struct vc_rail vc_rails[VC_RAILS];

#endif
