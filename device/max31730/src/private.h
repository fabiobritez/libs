/*
 * Private to the library and to its tests: not installed, not public.
 * The tests build an instance without a bus with it (test/test_max31730.c).
 */
#ifndef MAX31730_PRIVATE_H
#define MAX31730_PRIVATE_H

/* struct max31730.magic after a successful max31730_init: "M317" */
#define MAX31730_MAGIC 0x4d333137u

#endif
