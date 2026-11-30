/*
 * Private to the library and to its tests: not installed, not public.
 * The tests build an instance without a bus with the magic, and test how
 * each frame is built and each answer taken apart without one
 * (test/test_ad5710r.c).
 */
#ifndef AD5710R_PRIVATE_H
#define AD5710R_PRIVATE_H

#include <stddef.h>
#include <stdint.h>

#include "ad5710r.h"

/* struct ad5710r.magic after a successful init: "5710" */
#define AD5710R_MAGIC 0x35373130u

/* Identity, as the datasheet gives it (REGISTROS.md 1). */
#define AD5710R_VENDOR_ID 0x0456u	/* VENDOR_H:VENDOR_L, p45-p46 */
#define AD5710R_CHIP_TYPE 0x8u		/* CHIP_TYPE[3:0], p43 */
#define AD5710R_PRODUCT_ID 0x0008u	/* PRODUCT_ID_H:PRODUCT_ID_L, p44 */

/* Registers the library uses by itself (REGISTROS.md 8). */
#define AD5710R_R_CONFIG_A 0x00u
#define AD5710R_R_CHIP_TYPE 0x03u
#define AD5710R_R_PRODUCT_L 0x04u
#define AD5710R_R_PRODUCT_H 0x05u
#define AD5710R_R_GRADE 0x06u
#define AD5710R_R_VENDOR_L 0x0cu
#define AD5710R_R_VENDOR_H 0x0du
#define AD5710R_R_STATUS_A 0x11u
#define AD5710R_R_MODE_0 0x20u		/* MODE_CH_0-3; 0x21 MODE_CH_4-7 */
#define AD5710R_R_OUTPUT_CONTROL 0x2au
#define AD5710R_R_REFERENCE 0x3cu
#define AD5710R_R_MUX_GROUP 0x92u
#define AD5710R_R_MUX_SELECT 0x93u
#define AD5710R_R_STATUS_CONTROL 0xc2u
#define AD5710R_R_DAC_CH0 0xd2u	/* DAC_CHn at 0xD2 + 2n */
#define AD5710R_R_TRIG_A 0xe5u
#define AD5710R_R_INPUT_CH0 0xeau	/* INPUT_CHn at 0xEA + 2n */
#define AD5710R_R_VMODE 0xffu

/* INTERFACE_CONFIG_A bits (p42). */
#define AD5710R_SW_RESET 0x80u		/* b7, with RESET_SW b0 */
#define AD5710R_RESET_SW 0x01u
#define AD5710R_ADDR_ASCENSION 0x20u
#define AD5710R_SDO_ENABLE 0x10u

#define AD5710R_RANGE_BIT 0x04u	/* OUTPUT_CONTROL_0 b2 */
#define AD5710R_SLD_TRIG 0x80u		/* SW_LDAC_TRIG_A b7 */

/*
 * The instruction phase, 16 bits, MSB first (p32, p35): R/W in bit 15 (1
 * reads), A[14:12] the device address (A14 is 0 for the four addresses of
 * table 13), A[11:0] the register address. The registers sit at 0x00 to
 * 0xFF, so A[11:8] is 0.
 */
static inline void ad5710r_instruction(uint8_t *b, unsigned read,
				       unsigned address, unsigned reg)
{
	b[0] = (uint8_t)((read ? 0x80u : 0x00u) | (address & 3u) << 4 |
			 (reg >> 8 & 0x0fu));
	b[1] = (uint8_t)(reg & 0xffu);
}

/*
 * The whole frame for one register of size 1 or 2 (code is its lowest
 * address); returns its length, 3 or 4. A read sends 0x00 in the data
 * phase. A register of two bytes is addressed by its most significant
 * byte, data MSB first, when the address descends (ADDR_ASCENSION 0, the
 * default), and by its least significant byte, data LSB first, when it
 * ascends (p32-p34).
 */
static inline size_t ad5710r_frame(uint8_t *tx, unsigned read,
				   unsigned address, unsigned code,
				   unsigned size, unsigned ascending,
				   unsigned raw)
{
	if (size == 1) {
		ad5710r_instruction(tx, read, address, code);
		tx[2] = read ? 0x00u : (uint8_t)(raw & 0xffu);
		return 3;
	}
	ad5710r_instruction(tx, read, address, ascending ? code : code + 1);
	if (read) {
		tx[2] = 0x00u;
		tx[3] = 0x00u;
	} else if (ascending) {
		tx[2] = (uint8_t)(raw & 0xffu);
		tx[3] = (uint8_t)(raw >> 8 & 0xffu);
	} else {
		tx[2] = (uint8_t)(raw >> 8 & 0xffu);
		tx[3] = (uint8_t)(raw & 0xffu);
	}
	return 4;
}

/*
 * A read of INTERFACE_CONFIG_A that can be trusted (table 18, p42): the
 * reserved b6 and b[3:1] read 0, and an answer at all means SDO_ENABLE
 * (b4) is 1. b7 and b0 (the reset bits) are not looked at (P5). A false
 * read (MISO stuck, SDO off, a garbled frame) gives the wrong address
 * order, and a write of 2 bytes in the wrong order lands half in the
 * neighbouring register: SW_LDAC_TRIG_B below INPUT_CH0 (REGISTROS.md 2).
 */
static inline int ad5710r_config_a_valid(unsigned a)
{
	return (a & 0x5eu) == AD5710R_SDO_ENABLE;
}

/* INTERFACE_CONFIG_A for a software reset, from a valid read a. */
static inline unsigned ad5710r_reset_value(unsigned a)
{
	return (a & (AD5710R_ADDR_ASCENSION | AD5710R_SDO_ENABLE)) |
	       AD5710R_SW_RESET | AD5710R_RESET_SW;
}

/* OUTPUT_OPERATING_MODE_0/1 with MODE_CH of channel: 00 on, 01 off. */
static inline unsigned ad5710r_mode_value(unsigned old, unsigned channel,
					  unsigned enabled)
{
	unsigned shift = channel % 4 * 2;

	return (old & ~(3u << shift) & 0xffu) | (enabled ? 0u : 1u << shift);
}

/* CHN_VMODE_EN with the bit of channel: 1 VDAC, 0 IDAC. */
static inline unsigned ad5710r_vmode_value(unsigned old, unsigned channel,
					   unsigned type)
{
	return (old & ~(1u << channel) & 0xffu) |
	       (type == AD5710R_VDAC ? 1u << channel : 0u);
}

/* The value in the answer to a read frame of ad5710r_frame. */
static inline unsigned ad5710r_answer(const uint8_t *rx, unsigned size,
				      unsigned ascending)
{
	if (size == 1)
		return rx[2];
	if (ascending)
		return (unsigned)rx[3] << 8 | rx[2];
	return (unsigned)rx[2] << 8 | rx[3];
}

/*
 * MUX_OUT_SELECT.SEL of table 10 (p25-p26): 0 off; 1 + 3n, 2 + 3n, 3 + 3n
 * the voltage, the current and the PVDD of channel n; 25 the die
 * temperature; 26 AGND.
 */
#define AD5710R_SEL_TEMPERATURE 25u
#define AD5710R_SEL_AGND 26u

/* source and channel to SEL; -1 for a pair that is not in the table. */
static inline int ad5710r_mon_sel(unsigned source, unsigned channel,
				  unsigned *sel)
{
	switch (source) {
	case AD5710R_MON_VOLTAGE:
	case AD5710R_MON_CURRENT:
	case AD5710R_MON_PVDD:
		if (channel >= AD5710R_CHANNELS)
			return -1;
		*sel = 1 + 3 * channel + (source - AD5710R_MON_VOLTAGE);
		return 0;
	case AD5710R_MON_OFF:
	case AD5710R_MON_TEMPERATURE:
	case AD5710R_MON_AGND:
		if (channel != 0)
			return -1;
		*sel = source == AD5710R_MON_OFF ? 0u :
		       source == AD5710R_MON_TEMPERATURE ?
							AD5710R_SEL_TEMPERATURE :
							AD5710R_SEL_AGND;
		return 0;
	}
	return -1;
}

/* SEL[4:0] to source and channel: AD5710R_MON_OTHER, 0 outside the table. */
static inline void ad5710r_mon_decode(unsigned sel, unsigned *source,
				      unsigned *channel)
{
	*channel = 0;
	if (sel == 0) {
		*source = AD5710R_MON_OFF;
	} else if (sel <= 24) {
		*source = AD5710R_MON_VOLTAGE + (sel - 1) % 3;
		*channel = (sel - 1) / 3;
	} else if (sel == AD5710R_SEL_TEMPERATURE) {
		*source = AD5710R_MON_TEMPERATURE;
	} else if (sel == AD5710R_SEL_AGND) {
		*source = AD5710R_MON_AGND;
	} else {
		*source = AD5710R_MON_OTHER;
	}
}

#endif
