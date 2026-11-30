/*
 * Reference board temperatures: the MAX31730 part of the example
 * application, and its description next to the schematic.
 */
#ifndef REFERENCE_THERMAL_H
#define REFERENCE_THERMAL_H

/*
 * One MAX31730 on /dev/i2c-0, ADD to GND: 0x1C. It shares the bus with the
 * power managers (board.h, PM_BUS): the application opens the bus once and
 * passes the same handle to both parts.
 */
#define THERMAL_BUS "/dev/i2c-0"
#define THERMAL_ADDR 0x1c
#define THERMAL_POINTS 4

/* What one channel of the MAX31730 measures. */
struct thermal_point {
	const char *name;	/* as in the schematic */
	unsigned channel;	/* 0 local, 1 to 3 remote (DXP1..DXP3) */
};

extern const struct thermal_point thermal_points[THERMAL_POINTS];

/* One temperature; valid is 0 when the channel reported a diode fault. */
struct thermal_reading {
	float temperature_c;
	int valid;
};

struct i2c;
struct max31730;

/* Identifies the MAX31730 at THERMAL_ADDR. Only reads. */
int thermal_init(struct i2c *bus, struct max31730 *dev);

/*
 * The four temperatures, in the order of thermal_points. Reads the
 * temperatures, then Diode Fault Status once, which clears it in the chip.
 */
int thermal_read(struct max31730 *dev,
		 struct thermal_reading out[THERMAL_POINTS]);

/* Prints the four temperatures. Only reads (and clears the diode faults). */
int thermal_report(struct max31730 *dev);

#endif
