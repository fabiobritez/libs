#define _POSIX_C_SOURCE 200809L

#include "si5351.h"
#include "i2c.h"
#include "private.h"
#include "format.h"

#include <errno.h>
#include <string.h>

#ifndef BUILD_COMMIT
#define BUILD_COMMIT "unknown"
#endif

#define STR_(x) #x
#define STR(x) STR_(x)

/* Registers the driver uses by itself (REGISTROS.md section 8). */
#define R_STATUS 0
#define R_OEB 3
#define R_CLK_CONTROL 16	/* 16 + x */
#define R_MSNA 26		/* MSNA at 26, MSNB at 34 */
#define R_MS0 42		/* MSx at 42 + 8 x, x = 0 to 5 */
#define R_MS6_P1 90		/* MS6 at 90, MS7 at 91 */
#define R_R67 92
#define R_PLL_RESET 177

#define STATUS_SYS_INIT 0x80u
#define CONTROL_INT 0x40u	/* MSx_INT, FBA_INT (22), FBB_INT (23) */
#define RESET_BITS 0xa0u	/* PLLB_RST b7, PLLA_RST b5 */

/* --- table --------------------------------------------------------------- */

#define U_NONE ""

#define F_RO SI5351_REG_R
#define F_RW (SI5351_REG_R | SI5351_REG_W)
#define F_CLOCK (F_RW | SI5351_REG_EFFECT | SI5351_REG_DANGER)

/* The 8 registers of a divider block (REGISTROS.md section 5). */
#define MSN_REGS(n, b)                                                       \
	{ "MSN" #n "_P3_15_8", U_NONE, b, 1, 0, F_CLOCK },                   \
	{ "MSN" #n "_P3_7_0", U_NONE, b + 1, 1, 0, F_CLOCK },                \
	{ "MSN" #n "_P1_17_16", U_NONE, b + 2, 1, 0, F_CLOCK },              \
	{ "MSN" #n "_P1_15_8", U_NONE, b + 3, 1, 0, F_CLOCK },               \
	{ "MSN" #n "_P1_7_0", U_NONE, b + 4, 1, 0, F_CLOCK },                \
	{ "MSN" #n "_P3_P2_19_16", U_NONE, b + 5, 1, 0, F_CLOCK },           \
	{ "MSN" #n "_P2_15_8", U_NONE, b + 6, 1, 0, F_CLOCK },               \
	{ "MSN" #n "_P2_7_0", U_NONE, b + 7, 1, 0, F_CLOCK }

#define MS_REGS(n, b)                                                        \
	{ "MS" #n "_P3_15_8", U_NONE, b, 1, 0, F_CLOCK },                    \
	{ "MS" #n "_P3_7_0", U_NONE, b + 1, 1, 0, F_CLOCK },                 \
	{ "MS" #n "_R" #n "_DIV_DIVBY4_P1_17_16", U_NONE, b + 2, 1, 0,       \
	  F_CLOCK },                                                         \
	{ "MS" #n "_P1_15_8", U_NONE, b + 3, 1, 0, F_CLOCK },                \
	{ "MS" #n "_P1_7_0", U_NONE, b + 4, 1, 0, F_CLOCK },                 \
	{ "MS" #n "_P3_P2_19_16", U_NONE, b + 5, 1, 0, F_CLOCK },            \
	{ "MS" #n "_P2_15_8", U_NONE, b + 6, 1, 0, F_CLOCK },                \
	{ "MS" #n "_P2_7_0", U_NONE, b + 7, 1, 0, F_CLOCK }

#define CLOCK_REG(name, code) { name, U_NONE, code, 1, 0, F_CLOCK }

static const struct si5351_reg regs[] = {
	{ "DEVICE_STATUS", U_NONE, 0, 1, 0, F_RO | SI5351_REG_LIVE },
	/* Writing a 0 clears a sticky bit; INTR follows (Si5351C). */
	{ "INTERRUPT_STATUS_STICKY", U_NONE, 1, 1, 0,
	  F_RW | SI5351_REG_LIVE | SI5351_REG_EFFECT | SI5351_REG_CLEARS },
	{ "INTERRUPT_STATUS_MASK", U_NONE, 2, 1, 0, F_RW | SI5351_REG_EFFECT },
	CLOCK_REG("OUTPUT_ENABLE_CONTROL", 3),
	CLOCK_REG("OEB_PIN_ENABLE_CONTROL_MASK", 9),
	CLOCK_REG("PLL_INPUT_SOURCE", 15),
	CLOCK_REG("CLK0_CONTROL", 16),
	CLOCK_REG("CLK1_CONTROL", 17),
	CLOCK_REG("CLK2_CONTROL", 18),
	CLOCK_REG("CLK3_CONTROL", 19),
	CLOCK_REG("CLK4_CONTROL", 20),
	CLOCK_REG("CLK5_CONTROL", 21),
	CLOCK_REG("CLK6_CONTROL", 22),
	CLOCK_REG("CLK7_CONTROL", 23),
	CLOCK_REG("CLK3_0_DISABLE_STATE", 24),
	CLOCK_REG("CLK7_4_DISABLE_STATE", 25),
	MSN_REGS(A, 26),
	MSN_REGS(B, 34),
	MS_REGS(0, 42),
	MS_REGS(1, 50),
	MS_REGS(2, 58),
	MS_REGS(3, 66),
	MS_REGS(4, 74),
	MS_REGS(5, 82),
	CLOCK_REG("MS6_P1_7_0", 90),
	CLOCK_REG("MS7_P1_7_0", 91),
	CLOCK_REG("CLOCK_6_AND_7_OUTPUT_DIVIDER", 92),
	CLOCK_REG("SSC_EN_SSDN_P2_14_8", 149),
	CLOCK_REG("SSDN_P2_7_0", 150),
	CLOCK_REG("SSC_MODE_SSDN_P3_14_8", 151),
	CLOCK_REG("SSDN_P3_7_0", 152),
	CLOCK_REG("SSDN_P1_7_0", 153),
	CLOCK_REG("SSUDP_11_8_SSDN_P1_11_8", 154),
	CLOCK_REG("SSUDP_7_0", 155),
	CLOCK_REG("SSUP_P2_14_8", 156),
	CLOCK_REG("SSUP_P2_7_0", 157),
	CLOCK_REG("SSUP_P3_14_8", 158),
	CLOCK_REG("SSUP_P3_7_0", 159),
	CLOCK_REG("SSUP_P1_7_0", 160),
	CLOCK_REG("SS_NCLK_SSUP_P1_11_8", 161),
	CLOCK_REG("VCXO_PARAM_7_0", 162),
	CLOCK_REG("VCXO_PARAM_15_8", 163),
	CLOCK_REG("VCXO_PARAM_21_16", 164),
	CLOCK_REG("CLK0_INITIAL_PHASE_OFFSET", 165),
	CLOCK_REG("CLK1_INITIAL_PHASE_OFFSET", 166),
	CLOCK_REG("CLK2_INITIAL_PHASE_OFFSET", 167),
	CLOCK_REG("CLK3_INITIAL_PHASE_OFFSET", 168),
	CLOCK_REG("CLK4_INITIAL_PHASE_OFFSET", 169),
	CLOCK_REG("CLK5_INITIAL_PHASE_OFFSET", 170),
	/* Self-clearing reset bits: LIVE. */
	{ "PLL_RESET", U_NONE, 177, 1, 0, F_CLOCK | SI5351_REG_LIVE },
	CLOCK_REG("CRYSTAL_INTERNAL_LOAD_CAPACITANCE", 183),
	CLOCK_REG("FANOUT_ENABLE", 187),
};

#define N_REGS ((int)(sizeof(regs) / sizeof(regs[0])))

const char *si5351_version(void)
{
	return STR(SI5351_VERSION_MAJOR) "." STR(SI5351_VERSION_MINOR) "."
	       STR(SI5351_VERSION_PATCH) "+" BUILD_COMMIT;
}

/* --- checks -------------------------------------------------------------- */

static int ready(const struct si5351 *dev)
{
	return dev && dev->magic == SI5351_MAGIC && dev->bus;
}

/* 0 if reg is a descriptor of this table and dev is initialized. */
static int check_reg(const struct si5351 *dev, const struct si5351_reg *reg)
{
	int i;

	if (!ready(dev) || !reg)
		return -EINVAL;
	/* Equality only: comparing pointers into another array with < is UB. */
	for (i = 0; i < N_REGS; i++)
		if (reg == &regs[i])
			return 0;
	return -EINVAL;
}

/* A reference: each frequency 0 (absent) or positive and finite. */
static int valid_ref(const struct si5351_ref *ref)
{
	return ref && ref->xtal_hz >= 0.0f && ref->xtal_hz <= 1e12f &&
	       ref->clkin_hz >= 0.0f && ref->clkin_hz <= 1e12f;
}

/* --- bus ----------------------------------------------------------------- */

static int read_byte(const struct si5351 *dev, unsigned code, uint8_t *v)
{
	uint8_t cmd = (uint8_t)code;

	return i2c_xfer(dev->bus, dev->addr, &cmd, 1, v, 1);
}

static int write_byte(const struct si5351 *dev, unsigned code, uint8_t v)
{
	uint8_t tx[2];

	tx[0] = (uint8_t)code;
	tx[1] = v;
	return i2c_xfer(dev->bus, dev->addr, tx, 2, NULL, 0);
}

/* Registers 15 to 92 in one burst read. */
static int read_image(const struct si5351 *dev, uint8_t *img)
{
	uint8_t cmd = FMT_FIRST;

	return i2c_xfer(dev->bus, dev->addr, &cmd, 1, img, FMT_LEN);
}

/* The 8 registers of a divider block from the image, in one burst write. */
static int write_block(const struct si5351 *dev, const uint8_t *img,
		       unsigned base)
{
	uint8_t tx[9];

	tx[0] = (uint8_t)base;
	memcpy(tx + 1, &FMT_REG(img, base), 8);
	return i2c_xfer(dev->bus, dev->addr, tx, sizeof(tx), NULL, 0);
}

/* Releases the bus; the first error wins. */
static int unlock(const struct si5351 *dev, int r)
{
	int u = i2c_unlock(dev->bus);

	return r ? r : u;
}

/* --- init ---------------------------------------------------------------- */

int si5351_init(struct si5351 *dev, struct i2c *bus, unsigned addr)
{
	uint8_t cmd = R_STATUS, st = 0;
	int r;

	if (!dev || !bus)
		return -EINVAL;
	r = i2c_xfer(bus, addr, &cmd, 1, &st, 1);
	if (r)
		return r;
	if (st & STATUS_SYS_INIT)
		return -EAGAIN;
	dev->bus = bus;
	dev->addr = addr;
	dev->magic = SI5351_MAGIC;
	return 0;
}

/* --- register map -------------------------------------------------------- */

int si5351_reg_count(const struct si5351 *dev)
{
	return ready(dev) ? N_REGS : -EINVAL;
}

const struct si5351_reg *si5351_reg_at(const struct si5351 *dev, int index)
{
	if (!ready(dev) || index < 0 || index >= N_REGS)
		return NULL;
	return &regs[index];
}

const struct si5351_reg *si5351_reg_find(const struct si5351 *dev,
					 const char *name)
{
	int i;

	if (!ready(dev) || !name)
		return NULL;
	for (i = 0; i < N_REGS; i++)
		if (strcmp(regs[i].name, name) == 0)
			return &regs[i];
	return NULL;
}

int si5351_read_reg(struct si5351 *dev, const struct si5351_reg *reg,
		    int page, uint32_t *raw)
{
	uint8_t v;
	int r = check_reg(dev, reg);

	if (r)
		return r;
	if (!raw || page != 0)
		return -EINVAL;
	r = read_byte(dev, reg->code, &v);
	if (!r)
		*raw = v;
	return r;
}

int si5351_write_reg(struct si5351 *dev, const struct si5351_reg *reg,
		     int page, uint32_t raw)
{
	int r = check_reg(dev, reg);

	if (r)
		return r;
	if (page != 0)
		return -EINVAL;
	if (raw > 0xffu)
		return -ERANGE;
	return write_byte(dev, reg->code, (uint8_t)raw);
}

int si5351_update_reg(struct si5351 *dev, const struct si5351_reg *reg,
		      int page, uint32_t mask, uint32_t val)
{
	uint8_t old = 0;
	int r = check_reg(dev, reg);

	if (r)
		return r;
	if (page != 0)
		return -EINVAL;
	if (mask > 0xffu)
		return -ERANGE;
	if (val & ~mask)
		return -EINVAL;

	r = i2c_lock(dev->bus);
	if (r)
		return r;
	r = read_byte(dev, reg->code, &old);
	if (!r)
		r = write_byte(dev, reg->code,
			       (uint8_t)((old & ~mask) | val));
	return unlock(dev, r);
}

/* --- functional layer ---------------------------------------------------- */

int si5351_read_status(struct si5351 *dev, struct si5351_status *status)
{
	uint8_t v;
	int r;

	if (!ready(dev) || !status)
		return -EINVAL;
	r = read_byte(dev, R_STATUS, &v);
	if (r)
		return r;
	status->sys_init = (unsigned)v >> 7 & 1u;
	status->lol_b = (unsigned)v >> 6 & 1u;
	status->lol_a = (unsigned)v >> 5 & 1u;
	status->los_clkin = (unsigned)v >> 4 & 1u;
	status->los_xtal = (unsigned)v >> 3 & 1u;
	status->revid = (unsigned)v & 3u;
	return 0;
}

int si5351_get_output_enable(struct si5351 *dev, unsigned clk,
			     unsigned *enabled)
{
	uint8_t v;
	int r;

	if (!ready(dev) || !enabled || clk >= SI5351_OUTPUTS)
		return -EINVAL;
	r = read_byte(dev, R_OEB, &v);
	if (!r)
		*enabled = (unsigned)v >> clk & 1u ? 0u : 1u;
	return r;
}

int si5351_set_output_enable(struct si5351 *dev, unsigned clk,
			     unsigned enabled)
{
	uint8_t v = 0, bit;
	int r;

	if (!ready(dev) || clk >= SI5351_OUTPUTS || enabled > 1)
		return -EINVAL;
	bit = (uint8_t)(1u << clk);
	r = i2c_lock(dev->bus);
	if (r)
		return r;
	r = read_byte(dev, R_OEB, &v);
	if (!r)
		r = write_byte(dev, R_OEB,
			       (uint8_t)(enabled ? v & ~bit : v | bit));
	return unlock(dev, r);
}

int si5351_get_pll_freq(struct si5351 *dev, unsigned pll,
			const struct si5351_ref *ref, float *hz)
{
	uint8_t img[FMT_LEN];
	double f = 0.0;
	int r;

	if (!ready(dev) || !hz || pll >= SI5351_PLLS || !valid_ref(ref))
		return -EINVAL;
	r = read_image(dev, img);
	if (!r)
		r = fmt_pll_hz(img, pll, ref->xtal_hz, ref->clkin_hz, &f);
	if (!r)
		*hz = (float)f;
	return r;
}

int si5351_set_pll_freq(struct si5351 *dev, unsigned pll,
			const struct si5351_ref *ref, float hz)
{
	uint8_t img[FMT_LEN];
	unsigned base = R_MSNA + 8 * pll, ctrl = R_CLK_CONTROL + 6 + pll;
	struct fmt_plan pl;
	double in = 0.0;
	int r;

	if (!ready(dev) || pll >= SI5351_PLLS || !valid_ref(ref) || hz != hz)
		return -EINVAL;
	r = i2c_lock(dev->bus);
	if (r)
		return r;
	r = read_image(dev, img);
	if (!r)
		r = fmt_ref_in(img, pll, ref->xtal_hz, ref->clkin_hz, &in);
	if (!r)
		r = fmt_pll_plan(in, hz, &pl);
	/* Fractional mode first: never INT = 1 with a fractional divider. */
	if (!r && pl.int_mode == FMT_INT_CLEAR)
		r = write_byte(dev, ctrl,
			       (uint8_t)(FMT_REG(img, ctrl) & ~CONTROL_INT));
	if (!r) {
		fmt_params_put(&FMT_REG(img, base), pl.p1, pl.p2, pl.p3);
		r = write_block(dev, img, base);
	}
	return unlock(dev, r);
}

int si5351_reset_pll(struct si5351 *dev, unsigned pll)
{
	uint8_t v = 0;
	int r;

	if (!ready(dev) || pll >= SI5351_PLLS)
		return -EINVAL;
	r = i2c_lock(dev->bus);
	if (r)
		return r;
	r = read_byte(dev, R_PLL_RESET, &v);
	if (!r)
		r = write_byte(dev, R_PLL_RESET,
			       (uint8_t)((v & ~RESET_BITS) |
					 (pll == SI5351_PLL_A ? 0x20u : 0x80u)));
	return unlock(dev, r);
}

int si5351_get_output_freq(struct si5351 *dev, unsigned clk,
			   const struct si5351_ref *ref, float *hz)
{
	uint8_t img[FMT_LEN];
	double f = 0.0;
	int r;

	if (!ready(dev) || !hz || clk >= SI5351_OUTPUTS || !valid_ref(ref))
		return -EINVAL;
	r = read_image(dev, img);
	if (!r)
		r = fmt_out_hz(img, clk, ref->xtal_hz, ref->clkin_hz, &f);
	if (!r)
		*hz = (float)f;
	return r;
}

/*
 * Multisynth clk (0 to 5) and its control register, from the image. MSx_INT
 * is cleared before the block (never INT = 1 with a fractional divider,
 * AN619 p20) and set after it for divide by 4 (AN619 p5).
 */
static int write_ms(const struct si5351 *dev, uint8_t *img, unsigned clk,
		    const struct fmt_plan *pl)
{
	unsigned base = R_MS0 + 8 * clk, ctrl = R_CLK_CONTROL + clk;
	uint8_t *b = &FMT_REG(img, base), c = FMT_REG(img, ctrl);
	int r = 0;

	if (pl->int_mode == FMT_INT_CLEAR)
		r = write_byte(dev, ctrl, (uint8_t)(c & ~CONTROL_INT));
	if (r)
		return r;
	fmt_params_put(b, pl->p1, pl->p2, pl->p3);
	b[2] = (uint8_t)((b[2] & 0x83u) | pl->rdiv << 4 | pl->divby4 << 2);
	r = write_block(dev, img, base);
	if (!r && pl->int_mode == FMT_INT_SET)
		r = write_byte(dev, ctrl, (uint8_t)(c | CONTROL_INT));
	return r;
}

/* Multisynth 6 or 7: its divider, then its R in register 92. */
static int write_ms67(const struct si5351 *dev, const uint8_t *img,
		      unsigned clk, const struct fmt_plan *pl)
{
	unsigned shift = clk == 6 ? 0u : 4u, r92 = FMT_REG(img, R_R67);
	int r;

	r = write_byte(dev, R_MS6_P1 + clk - 6, (uint8_t)pl->p1);
	if (!r)
		r = write_byte(dev, R_R67,
			       (uint8_t)((r92 & ~(7u << shift)) |
					 pl->rdiv << shift));
	return r;
}

int si5351_set_output_freq(struct si5351 *dev, unsigned clk,
			   const struct si5351_ref *ref, float hz)
{
	uint8_t img[FMT_LEN];
	struct fmt_plan pl;
	double vco = 0.0;
	unsigned pll;
	int r;

	if (!ready(dev) || clk >= SI5351_OUTPUTS || !valid_ref(ref) || hz != hz)
		return -EINVAL;
	r = i2c_lock(dev->bus);
	if (r)
		return r;
	r = read_image(dev, img);
	if (!r) {
		pll = (unsigned)FMT_REG(img, R_CLK_CONTROL + clk) >> 5 & 1u;
		r = fmt_pll_hz(img, pll, ref->xtal_hz, ref->clkin_hz, &vco);
	}
	if (!r)
		r = fmt_out_plan(vco, hz, clk >= 6, &pl);
	if (!r)
		r = clk < 6 ? write_ms(dev, img, clk, &pl) :
			      write_ms67(dev, img, clk, &pl);
	return unlock(dev, r);
}
