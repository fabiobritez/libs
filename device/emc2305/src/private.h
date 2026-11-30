/*
 * Private to the library and to its tests: not installed, not public.
 * The tests build an instance without a bus with it (test/test_emc2305.c).
 */
#ifndef EMC2305_PRIVATE_H
#define EMC2305_PRIVATE_H

/* struct emc2305.magic after a successful emc2305_init: "E235" */
#define EMC2305_MAGIC 0x45323335u

#endif
