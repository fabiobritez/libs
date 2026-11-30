/*
 * Private to the library and to its tests: not installed, not public.
 * The tests build an instance without a bus with the magic, and test how
 * each frame is built and each answer taken apart without one
 * (test/test_ads7953.c).
 */
#ifndef ADS7953_PRIVATE_H
#define ADS7953_PRIVATE_H

#include <stdint.h>

/* struct ads7953.magic after a successful ads7953_init: "A795" */
#define ADS7953_MAGIC 0x41373935u

/* Continue in the current mode: DI15-12 = 0000, the rest ignored. */
#define ADS7953_FRAME_CONTINUE 0x0000u

/*
 * Manual mode, channel c, DI11 = 0: DI15-12 = 0001, DI10-07 = c, and
 * DI06-00 kept by the chip (range, power down, GPIO). REGISTROS.md 4.1.
 */
static inline uint16_t ads7953_frame_manual(unsigned channel)
{
	return (uint16_t)(0x1000u | (channel & 0xfu) << 7);
}

/* The answer: DO15-12 the channel converted (with DI04 = 0), DO11-00 the code. */
static inline unsigned ads7953_answer_channel(uint16_t word)
{
	return (unsigned)word >> 12;
}

static inline uint16_t ads7953_answer_code(uint16_t word)
{
	return (uint16_t)(word & 0x0fffu);
}

#endif
