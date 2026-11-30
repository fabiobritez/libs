/*
 * Reference application: how the libraries are used.
 *
 *   reference            reads: identifies the chips and prints the power
 *                        telemetry, the temperatures, the core supply
 *                        setpoints, the I/O expander lines, the fans, the
 *                        ADC channels, the clock outputs, a block of the
 *                        EEPROM and the DAC outputs. It writes no
 *                        configuration.
 *   reference configure  WRITES the reference configuration first (LTC2975
 *                        limits and VOUT_COMMAND, TPS6287 VSET), then
 *                        reads as above. It writes nothing to the fans,
 *                        the clock generator, the EEPROM nor the DAC.
 *   reference analog     reads the three AD5593R, and nothing else.
 *
 * The read mode is not free of effects in two chips: reading the levels of
 * an SX1509B clears its pending interrupts, also for any other program
 * that uses it, and reading a channel of the ADS7953 leaves that channel
 * selected in the chip.
 *
 * The AD5593R are not read by default: the three answer at the same
 * address, and only one may be selected (by its A0 pin) while it is read.
 * That selection is the application's, and it is not written yet
 * (analog.c says where it goes): until it is, "analog" reads whichever
 * chips answer together.
 *
 * It exists to show how the libraries are used and to check that they
 * link. Do not run "configure" on a board without the board owner's
 * agreement: it changes limits and voltages of regulators that are
 * running.
 *
 * Each bus, and each SPI node, is opened once, here, and its handle goes to
 * every part on it. A part that fails says so and the next one runs; the
 * exit status is 1 if any failed.
 */
#include <stdio.h>
#include <string.h>

#include "i2c.h"
#include "spi.h"

#include "adc.h"
#include "analog.h"
#include "board.h"
#include "clocks.h"
#include "dac.h"
#include "eeprom.h"
#include "fans.h"
#include "gpio.h"
#include "power.h"
#include "thermal.h"
#include "vcore.h"

static unsigned failed;

static struct i2c *open_i2c(const char *path)
{
	struct i2c *bus = NULL;
	int r = i2c_open(path, &bus);

	if (r)
		fprintf(stderr, "%s: cannot open: %s\n", path, strerror(-r));
	return r ? NULL : bus;
}

static struct spi *open_spi(const char *path)
{
	struct spi *node = NULL;
	int r = spi_open(path, &node);

	if (r)
		fprintf(stderr, "%s: cannot open: %s\n", path, strerror(-r));
	return r ? NULL : node;
}

/* The end of one part: r is 0, or the error that stopped it. */
static void done(const char *part, int r)
{
	if (r) {
		printf("-- %s: FAILED\n", part);
		failed++;
	}
}

/* The AD5593R, alone: see the comment at the top. */
static int analog(void)
{
	struct i2c *bus = open_i2c(AN_I2C_PATH);
	unsigned i;

	for (i = 0; i < AN_CHIPS; i++) {
		printf("-- %s\n", an_chips[i].name);
		done(an_chips[i].name, !bus || analog_report(bus, i));
	}
	if (bus)
		i2c_close(bus);
	return failed ? 1 : 0;
}

int main(int argc, char **argv)
{
	struct ltc297x pm[PM_CHIPS];
	struct max31730 th;
	struct tps6287 vc[VC_RAILS];
	struct sx1509b io[GPIO_CHIPS];
	struct emc2305 fan;
	struct si5351 clk;
	struct ads7953 adc;
	struct m24c64 ee;
	struct ad5710r dac;
	struct i2c *i2c0, *i2c1, *i2c2;
	struct spi *spi, *spi_dac;
	int configure = argc == 2 && strcmp(argv[1], "configure") == 0;
	int an = argc == 2 && strcmp(argv[1], "analog") == 0;

	if (argc > 2 || (argc == 2 && !configure && !an)) {
		fprintf(stderr, "usage: %s [configure | analog]\n", argv[0]);
		return 2;
	}
	/* Lines in order with the errors on stderr, also through a pipe. */
	setvbuf(stdout, NULL, _IOLBF, 0);
	if (an) {
		printf("analog: reads the AD5593R only, without selecting them\n");
		return analog();
	}
	printf(configure ? "configure: WRITES the configuration, then reads\n"
			 : "read: writes no configuration\n");
	memset(pm, 0, sizeof(pm));
	memset(&th, 0, sizeof(th));
	memset(vc, 0, sizeof(vc));
	memset(io, 0, sizeof(io));
	memset(&fan, 0, sizeof(fan));
	memset(&clk, 0, sizeof(clk));
	memset(&adc, 0, sizeof(adc));
	memset(&ee, 0, sizeof(ee));
	memset(&dac, 0, sizeof(dac));

	i2c0 = open_i2c(I2C0_PATH);
	i2c1 = open_i2c(I2C1_PATH);
	i2c2 = open_i2c(CLK_I2C_PATH);
	spi = open_spi(ADC_SPI_PATH);
	spi_dac = open_spi(DAC_SPI_PATH);

	/* Each condition stops its part at the first error. */
	printf("-- power\n");
	done("power", !i2c0 || power_init(i2c0, pm) ||
		      (configure && power_configure(pm)) || power_report(pm));
	printf("-- temperatures\n");
	done("temperatures", !i2c0 || thermal_init(i2c0, &th) ||
			     thermal_report(&th));
	printf("-- core supplies\n");
	done("core supplies", !i2c1 || vcore_init(i2c1, vc) ||
			      (configure && vcore_configure(vc)) ||
			      vcore_report(vc));
	printf("-- I/O expanders\n");
	done("I/O expanders", !i2c1 || gpio_init(i2c1, io) || gpio_report(io));
	printf("-- fans\n");
	done("fans", !i2c1 || fans_init(i2c1, &fan) || fans_report(&fan));
	printf("-- ADC\n");
	done("ADC", !spi || adc_init(spi, &adc) || adc_report(&adc));
	printf("-- clocks\n");
	done("clocks", !i2c2 || clocks_init(i2c2, &clk) ||
		       clocks_report(&clk));
	printf("-- EEPROM\n");
	done("EEPROM", !i2c0 || eeprom_init(i2c0, &ee) || eeprom_report(&ee));
	printf("-- DAC\n");
	done("DAC", !spi_dac || dac_init(spi_dac, &dac) || dac_report(&dac));

	if (spi_dac)
		spi_close(spi_dac);

	if (spi)
		spi_close(spi);
	if (i2c2)
		i2c_close(i2c2);
	if (i2c1)
		i2c_close(i2c1);
	if (i2c0)
		i2c_close(i2c0);
	return failed ? 1 : 0;
}
