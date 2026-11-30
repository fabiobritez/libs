/*
 * Reference application: the board it runs on, as the schematic shows it.
 * Reference values: replace them with those of the board.
 *
 * Everything that belongs to the board lives here and not in the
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
#define I2C0_PATH "/dev/i2c-0"	/* LTC2975 x3, MAX31730, M24C64 */
#define I2C1_PATH "/dev/i2c-1"	/* TPS6287 x3, SX1509B x2, EMC2305 */

/*
 * The bus of the three AD5593R is a placeholder. Only the "analog" mode
 * of main.c opens it, alone.
 */
#define AN_I2C_PATH "/dev/i2c-1"

/*
 * The spidev node of the ADS7953 (one chip select). The device tree of
 * each board sets it; the library never assumes one.
 */
#define ADC_SPI_PATH "/dev/spidev2.0"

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
 * Limits of every rail, as a fraction of its nominal.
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

/* I/O expanders: two SX1509B on I2C1_PATH. */
#define GPIO_CHIPS 2

struct gpio_chip {
	const char *name;
	unsigned addr;		/* 7-bit I2C address */
};

extern const struct gpio_chip gpio_chips[GPIO_CHIPS];

/* What one line of an SX1509B carries. */
struct gpio_line {
	const char *net;
	unsigned chip;		/* index in gpio_chips */
	unsigned line;		/* 0 to 15: IO0 to IO15 */
};

#define GPIO_LINES 32	/* 16 per chip */

extern const struct gpio_line gpio_lines[GPIO_LINES];

/*
 * Analog I/O: three AD5593R on AN_I2C_PATH, all at AN_ADDR, told apart by
 * their A0 pins, as the datasheet allows: the selected one answers at
 * AN_ADDR, the other two together at the other address. Driving A0 is the
 * application's business.
 */
#define AN_CHIPS 3
#define AN_ADDR 0x10		/* the selected chip */
#define AN_CHANNELS 8		/* I/O0 to I/O7 */

/*
 * The voltage on the VREF pin of every AD5593R: 2.5 V with the internal
 * reference, or the external one's. A placeholder.
 */
#define AN_VREF_V 2.5f

/* One chip and the net on each of its pins I/O0 to I/O7. */
struct an_chip {
	const char *name;
	const char *net[AN_CHANNELS];
};

extern const struct an_chip an_chips[AN_CHIPS];

/* Fans: one EMC2305 on I2C1_PATH. */
#define FAN_ADDR 0x4d

/* One fan: its name, the EMC2305 channel that drives it, its poles. */
struct fan {
	const char *name;
	unsigned channel;	/* 1 to 5: PWM1/TACH1 to PWM5/TACH5 */
	unsigned poles;		/* 1 to 4, what the chip cannot know */
};

#define FANS 5

extern const struct fan fans[FANS];

/*
 * Clock generator: one Si5351 on CLK_I2C_PATH. The bus is a placeholder;
 * 0x60 is the datasheet's address with A0 low.
 */
#define CLK_I2C_PATH "/dev/i2c-2"
#define CLK_ADDR 0x60

/*
 * The frequency of the crystal on XA/XB (25 or 27 MHz in the datasheet)
 * and of CLKIN (Si5351C only; 0: not used). The chip cannot know either.
 * Placeholders.
 */
#define CLK_XTAL_HZ 25e6f
#define CLK_CLKIN_HZ 0.0f

/* One output of the Si5351: the net it drives, and its CLKx. */
struct clk_output {
	const char *net;
	unsigned clk;		/* 0 to 7: CLK0 to CLK7 */
};

#define CLK_OUTPUTS 3

extern const struct clk_output clk_outputs[CLK_OUTPUTS];

/* Analog inputs: one ADS7953 on ADC_SPI_PATH. */
struct adc_input {
	const char *net;	/* the net at the pin */
	unsigned channel;	/* 0 to 15 */
};

#define ADC_INPUTS 4

extern const struct adc_input adc_inputs[ADC_INPUTS];

/*
 * The voltage at REFP, and the input range: 1 (0 to vref) or 2. The chip
 * reports neither; both are placeholders. The reference comes from the
 * schematic (2 to 3 V on REFP); range 1 is the one at power-up, kept while
 * nobody programs another.
 */
#define ADC_VREF_V 2.5f
#define ADC_RANGE 1u

/*
 * EEPROM: one M24C64 on I2C0_PATH, E2 E1 E0 low. The library sends two
 * address bytes: the address must hold an M24C64, not an EEPROM of one
 * address byte. The block read is a placeholder: what the EEPROM holds,
 * and where, is the application's.
 */
#define EE_ADDR 0x50
#define EE_READ_OFFSET 0x0000u
#define EE_READ_LEN 32u

/*
 * DAC: one AD5710R on its own spidev node, at device address DAC_ADDRESS
 * (pins A1:A0, 0 to 3). Node and address are placeholders.
 */
#define DAC_SPI_PATH "/dev/spidev2.1"
#define DAC_ADDRESS 0u

/*
 * The voltage on the VREF pin: 2.5 V with the internal reference, the
 * external one's otherwise. The chip cannot report it. A placeholder.
 */
#define DAC_VREF_V 2.5f

/* One output of the AD5710R: the net it drives, and its OUTn. */
struct dac_output {
	const char *net;
	unsigned channel;	/* 0 to 7: OUT0 to OUT7 */
};

#define DAC_OUTPUTS 4

extern const struct dac_output dac_outputs[DAC_OUTPUTS];

#endif
