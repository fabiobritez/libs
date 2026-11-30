/*
 * Private to the library and to its tests: not installed, not public.
 * The tests build an instance without a bus with it (test/test_si5351.c).
 */
#ifndef SI5351_PRIVATE_H
#define SI5351_PRIVATE_H

/* struct si5351.magic after a successful si5351_init: "S351" */
#define SI5351_MAGIC 0x53333531u

#endif
