/*
 * Private to the library and to its tests: not installed, not public.
 * The tests build an instance without a bus with it (test/test_ltc297x.c).
 */
#ifndef LTC297X_PRIVATE_H
#define LTC297X_PRIVATE_H

/* struct ltc297x.magic after a successful ltc297x_init: "LTC7" */
#define LTC297X_MAGIC 0x4c544337u

#endif
