/*
 * ads7953 - ADS7953 16-channel 12-bit ADC, over the spi library. Not yet
 * tested on hardware.
 *
 * The chip has no registers that can be read: every frame sends a 16-bit
 * command and returns a 16-bit conversion result at the same time. There
 * is no register layer; the functions read channels in manual mode and
 * convert codes to volts.
 *
 * One frame is one call of spi_xfer16 with one word: the chip needs chip
 * select to rise between frames, and the controller keeps it low for every
 * word of a call. A sequence of frames runs with the handle held
 * (spi_lock). The chip needs SPI mode 0; the library does not set it (the
 * application does, with spi_set_mode, if the node needs it).
 *
 * The reads only select a channel (manual mode, DI11 = 0): range, power
 * down, GPIO and alarms keep what the chip has. Reading a channel leaves
 * the chip in manual mode with that channel selected. If another program
 * left the chip in the middle of a programming sequence, the first frame
 * is taken as data of that sequence.
 *
 * Every function returns 0 or -errno; on error no output is written. An
 * error of spi reaches the caller unchanged.
 *
 * The library allocates nothing, opens nothing, has no mutex of its own
 * and never sleeps. Every function is safe from several threads on the
 * same instance, and works with the handle already held by the caller.
 */
#ifndef DRIVERS_ADS7953_H
#define DRIVERS_ADS7953_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ADS7953_VERSION_MAJOR 0
#define ADS7953_VERSION_MINOR 2
#define ADS7953_VERSION_PATCH 0

/* Channels 0 to 15. */
#define ADS7953_CHANNELS 16

/* Codes 0 to 0xFFF. */
#define ADS7953_CODE_MAX 0x0fffu

/* From spi.h. */
struct spi;

/*
 * One chip, on one spidev node (one chip select). The application declares
 * it (Go: C.calloc) and ads7953_init fills it; the fields are read-only for
 * the application. Without the magic that ads7953_init sets, every
 * function gives -EINVAL.
 */
struct ads7953 {
	unsigned magic;
	struct spi *bus;
};

/* "MAJOR.MINOR.PATCH+<commit>" */
const char *ads7953_version(void);

/*
 * Keeps the handle and sets the magic. Sends no frame and never gives
 * -ENODEV: the chip cannot be identified (a stuck data line gives valid
 * answers). The chip has no device address: addr must be 0, as the
 * contract asks of a chip that is not addressed. dev changes only on
 * success. Errors: -EINVAL, NULL dev or bus, addr other than 0.
 */
int ads7953_init(struct ads7953 *dev, struct spi *bus, unsigned addr);

/*
 * read_code: the 12-bit code of one channel, in manual mode. Three frames
 * with the handle held: one that selects the channel and two "continue"
 * frames; the data comes in the third (it comes two frames after the
 * request).
 *
 * The answer carries the channel it converted, and a channel other than
 * the one requested gives -EBADMSG and no code. That checks only that the
 * answer names the requested channel: it does not prove that there is a
 * chip (a data line stuck at 0 passes as channel 0, code 0), nor the
 * latency (the continue frames repeat the channel). It fails if someone
 * left DI04 = 1 (GPIO in the answer). -EINVAL: channel above 15, NULL code.
 */
int ads7953_read_code(struct ads7953 *dev, unsigned channel, uint16_t *code);

/*
 * code_to_volts: code x k x vref / 4096, with k = 1 in range 1 (0 to vref)
 * and 2 in range 2 (0 to 2 x vref). No bus: the chip does not report its
 * reference or the range a conversion used; the application knows both.
 * -EINVAL: code above 0xFFF, range other than 1 or 2, vref not above 0 or
 * not finite, NULL volts.
 */
int ads7953_code_to_volts(uint16_t code, float vref, unsigned range,
			  float *volts);

#ifdef __cplusplus
}
#endif

#endif
