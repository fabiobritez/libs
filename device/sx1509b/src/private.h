/*
 * Private to the library and to its tests: not installed, not public.
 * The tests build an instance without a bus with the magic, and test the
 * mapping between the two banks and a 16-bit value without one
 * (test/test_sx1509b.c).
 */
#ifndef SX1509B_PRIVATE_H
#define SX1509B_PRIVATE_H

#include <stdint.h>

/* struct sx1509b.magic after a successful sx1509b_init: "S159" */
#define SX1509B_MAGIC 0x53313539u

/* Line n is bit n: bank B (IO8-IO15) high byte, bank A (IO0-IO7) low. */
static inline unsigned sx1509b_join(uint8_t bank_b, uint8_t bank_a)
{
	return (unsigned)bank_b << 8 | bank_a;
}

static inline uint8_t sx1509b_bank_b(unsigned lines)
{
	return (uint8_t)(lines >> 8 & 0xffu);
}

static inline uint8_t sx1509b_bank_a(unsigned lines)
{
	return (uint8_t)(lines & 0xffu);
}

/* RegDir has a 0 for an output; the API has a 1. */
static inline unsigned sx1509b_dir_to_outputs(unsigned dir)
{
	return ~dir & 0xffffu;
}

static inline unsigned sx1509b_outputs_to_dir(unsigned outputs)
{
	return ~outputs & 0xffffu;
}

#endif
