#include "ads7953.h"
#include "spi.h"
#include "private.h"

#include <errno.h>
#include <float.h>

#ifndef BUILD_COMMIT
#define BUILD_COMMIT "unknown"
#endif

#define STR_(x) #x
#define STR(x) STR_(x)

const char *ads7953_version(void)
{
	return STR(ADS7953_VERSION_MAJOR) "." STR(ADS7953_VERSION_MINOR) "."
	       STR(ADS7953_VERSION_PATCH) "+" BUILD_COMMIT;
}

static int ready(const struct ads7953 *dev)
{
	return dev && dev->magic == ADS7953_MAGIC && dev->bus;
}

int ads7953_init(struct ads7953 *dev, struct spi *bus, unsigned addr)
{
	if (!dev || !bus || addr != 0)
		return -EINVAL;
	dev->bus = bus;
	dev->magic = ADS7953_MAGIC;
	return 0;
}

/*
 * The manual frame, then two continue frames, one word per call, with the
 * handle held: the data of a request comes two frames after it
 * (REGISTROS.md 7). The first two answers are discarded.
 */
int ads7953_read_code(struct ads7953 *dev, unsigned channel, uint16_t *code)
{
	const uint16_t tx[3] = { ads7953_frame_manual(channel),
				 ADS7953_FRAME_CONTINUE,
				 ADS7953_FRAME_CONTINUE };
	uint16_t word = 0;
	int r, u, i;

	if (!ready(dev) || channel >= ADS7953_CHANNELS || !code)
		return -EINVAL;
	r = spi_lock(dev->bus);
	if (r)
		return r;
	for (i = 0; !r && i < 3; i++)
		r = spi_xfer16(dev->bus, &tx[i], i == 2 ? &word : NULL, 1);
	u = spi_unlock(dev->bus);
	if (r)
		return r;
	if (u)
		return u;
	if (ads7953_answer_channel(word) != channel)
		return -EBADMSG;
	*code = ads7953_answer_code(word);
	return 0;
}

int ads7953_code_to_volts(uint16_t code, float vref, unsigned range,
			  float *volts)
{
	if (!volts || code > ADS7953_CODE_MAX || (range != 1 && range != 2) ||
	    !(vref > 0.0f && vref <= FLT_MAX))
		return -EINVAL;
	/* Exact in double (13 x 24 bits); one rounding to float. */
	*volts = (float)((double)code * (double)range * (double)vref / 4096.0);
	return 0;
}
