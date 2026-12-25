// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * DDR2 setup for the Realtek RTL9601D: 32 MiB on a 16-bit bus at 325 MHz
 */
#include <cpu_func.h>
#include <init.h>
#include <log.h>
#include <asm/addrspace.h>
#include <asm/global_data.h>
#include <asm/io.h>
#include <linux/bitops.h>
#include <linux/delay.h>
#include <linux/errno.h>
#include <linux/iopoll.h>
#include <linux/sizes.h>
#include "spl.h"

DECLARE_GLOBAL_DATA_PTR;

/* DRAM controller */
#define MC_MCR			0x18001000
#define  MCR_INIT_TRIG		BIT(14)
#define MC_DCR			0x18001004
#define MC_DTR0			0x18001008
#define MC_DTR1			0x1800100c
#define MC_DTR2			0x18001010
#define MC_DMCR			0x1800101c
#define  DMCR_BUSY		BIT(31)
#define  DMCR_REF_DIS		BIT(24)
#define  DMCR_MR_EN		BIT(20)
#define  DMCR_MR(n)		(DMCR_MR_EN | (n) << 16)
#define MC_WB_SYNC		0x18001038
#define  WB_SYNC_BUSY		BIT(31)
#define MC_DQS_EN		0x18001050
#define MC_ZQ_PAD		0x18001090
#define MC_ZQ_CTRL		0x18001094
#define  ZQ_START		BIT(31)
#define MC_ZQ_STATUS		0x18001098
#define  ZQ_ERROR		BIT(29)
#define MC_RAW_CTRL0		0x180010c0
#define MC_RAW_CTRL1		0x180010c4

/* Bus priority switch, a weight pattern for each master */
#define PRIO_CTRL		0x18001a00
#define PRIO_PON_US_READ	0x18001a04
#define PRIO_CPU		0x18001a0c
#define PRIO_PON_DS_WRITE	0x18001a10
#define PRIO_PON_US_WRITE	0x18001a14
#define PRIO_PON_DS_READ	0x18001a18
#define PRIO_LX0		0x18001a1c
#define PRIO_LX1		0x18001a20
#define PRIO_LX2		0x18001a24

/* DDR PHY */
#define PHY_DACCR		0x18001500
#define  DACCR_DIGITAL		BIT(31)
#define  DACCR_FIFO_DYN_RST	BIT(5)
#define  DACCR_FIFO_RUN		BIT(4)
#define PHY_DQ(n)		(0x18001510 + 4 * (n))
#define  DQ_WRITE_TAP		24
#define  DQ_READ_MAX		16
#define  DQ_READ_TAP		8
#define PHY_DQM			0x18001590
#define PHY_CMD_DLY(n)		(0x180015b0 + 4 * (n))
#define PHY_CLK_DLY		0x180015c0
#define PHY_DQ_OE(n)		(0x180015d0 + 4 * (n))

/* System controller */
#define SYS_PAD_DQ(n)		(0x18000118 + 4 * (n))
#define SYS_PAD_CLK		0x1800012c
#define SYS_PAD_ADDR		0x18000140
#define SYS_DDR_CLK_PHASE	0x1800021c
#define SYS_MEM_PLL4		0x18000244
#define  MEM_PLL_CLK_OE		GENMASK(5, 0)
#define SYS_DDR_ANALOG_DLL	0x18000608
#define  ANALOG_DLL_EN		BIT(20)

/* Four banks, 16-bit, 8192 rows, 512 columns, parallel bank activation */
#define DCR_32M_X16		0x11211000

/* Timings in clocks at 325 MHz; DTR2 holds tRFC 75 ns and tRAS 45 ns */
#define DTR0_325		0x44322324
#define DTR1_325		0x0404020b
#define DTR2_325		0x01b0e000

/* Burst 4, CL5, write recovery 5; 150 Ohm termination, full drive */
#define MR0_VAL			0x0852
#define  MR0_DLL_RESET		BIT(8)
#define MR1_VAL			0x0040
#define  MR1_DLL_OFF		BIT(0)

/* ZQ codes: 40 Ohm drive both ways, 120 Ohm termination */
#define ZQ_TARGET		(0x3a | 0x3a << 7 | 0x21 << 14)

#define DQ_LINES		32	/* 16 lines, both edges */
#define TAP_STEP		2
#define TAP_POINTS		16
#define MIN_WINDOW		7

#define TRAIN_BASE		((u32 *)CKSEG0)
#define TRAIN_WORDS		(SZ_64K / 4)	/* twice the D-cache */

#define POLL_US			10000

struct window {
	u8 start;
	u8 len;
};

static int wait_clear(u32 reg, u32 bit)
{
	u32 val;

	return readl_poll_timeout(soc_reg(reg), val, !(val & bit), POLL_US);
}

static int mode_set(int mr, u32 val)
{
	writel(DMCR_MR(mr) | val, soc_reg(MC_DMCR));
	udelay(1);
	return wait_clear(MC_DMCR, DMCR_BUSY);
}

/* New delays apply once DMCR is rewritten and the PHY FIFO restarted */
static int phy_update(void)
{
	int ret;

	writel(readl(soc_reg(MC_DMCR)), soc_reg(MC_DMCR));
	udelay(1);
	ret = wait_clear(MC_DMCR, DMCR_BUSY);
	if (ret)
		return ret;

	clrbits_be32(soc_reg(PHY_DACCR), DACCR_FIFO_RUN);
	udelay(1);
	setbits_be32(soc_reg(PHY_DACCR), DACCR_FIFO_RUN);
	return 0;
}

/*
 * Highest priority for the PON packet buffers, which drop data when stalled.
 * Takes effect on the next DMCR write.
 */
static void bus_priority_init(void)
{
	writel(0x43, soc_reg(PRIO_CTRL));
	writel(0xffffffff, soc_reg(PRIO_PON_US_READ));
	writel(0, soc_reg(PRIO_CPU));
	writel(0xffffffff, soc_reg(PRIO_PON_DS_WRITE));
	writel(0x88888888, soc_reg(PRIO_PON_US_WRITE));
	writel(0x44444444, soc_reg(PRIO_PON_DS_READ));
	writel(0x22222222, soc_reg(PRIO_LX0));
	writel(0x11111111, soc_reg(PRIO_LX1));
	writel(0, soc_reg(PRIO_LX2));
}

static int controller_init(void)
{
	int ret;

	setbits_be32(soc_reg(MC_MCR), MCR_INIT_TRIG);
	udelay(1);
	ret = wait_clear(MC_MCR, MCR_INIT_TRIG);
	if (ret)
		return ret;

	writel(DCR_32M_X16, soc_reg(MC_DCR));
	writel(DTR0_325, soc_reg(MC_DTR0));
	writel(DTR1_325, soc_reg(MC_DTR1));
	writel(DTR2_325, soc_reg(MC_DTR2));
	writel(0, soc_reg(SYS_DDR_CLK_PHASE));
	writel(0x1f000000, soc_reg(MC_ZQ_PAD));
	clrbits_be32(soc_reg(SYS_DDR_ANALOG_DLL), ANALOG_DLL_EN);
	writel(DACCR_DIGITAL | DACCR_FIFO_DYN_RST, soc_reg(PHY_DACCR));
	writel(0, soc_reg(PHY_DQM));

	/* The DQS gate and command delays only change with the clock gated */
	clrbits_be32(soc_reg(SYS_MEM_PLL4), MEM_PLL_CLK_OE);
	/* Open the gate half a clock and 31 taps later, for both byte lanes */
	writel(0x9f9f0000, soc_reg(MC_DQS_EN));
	writel(0x0fffffff, soc_reg(PHY_CMD_DLY(0)));
	writel(0x00000fff, soc_reg(PHY_CMD_DLY(1)));
	writel(0xffffffff, soc_reg(PHY_CMD_DLY(2)));
	writel(0xffffffff, soc_reg(PHY_CMD_DLY(3)));
	writel(0, soc_reg(PHY_CLK_DLY));
	setbits_be32(soc_reg(SYS_MEM_PLL4), MEM_PLL_CLK_OE);
	udelay(400);

	return 0;
}

static int mode_init(void)
{
	static const struct {
		u8 mr;
		u16 val;
	} modes[] = {
		{ 2, 0 },
		{ 3, 0 },
		{ 1, MR1_VAL | MR1_DLL_OFF },
		{ 1, MR1_VAL },
		{ 0, MR0_VAL | MR0_DLL_RESET },
	};
	int i, ret;

	for (i = 0; i < ARRAY_SIZE(modes); i++) {
		ret = mode_set(modes[i].mr, modes[i].val);
		if (ret)
			return ret;
	}
	/* The DRAM needs 200 clocks to lock its DLL */
	udelay(10);

	/* phy_update() repeats the last command, which must not reset the DLL */
	return mode_set(2, 0);
}

/* Match the pad drivers to the reference resistor */
static int zq_init(void)
{
	u32 st, fine, coarse, pad;
	int i, ret, tries;

	clrsetbits_be32(soc_reg(MC_DMCR), DMCR_MR_EN, DMCR_REF_DIS);
	for (tries = 0; tries < 8; tries++) {
		writel(ZQ_START | ZQ_TARGET, soc_reg(MC_ZQ_CTRL));
		ret = wait_clear(MC_ZQ_CTRL, ZQ_START);
		if (ret)
			return ret;
		st = readl(soc_reg(MC_ZQ_STATUS));
		if (!(st & ZQ_ERROR))
			break;
		udelay(1000);
	}
	clrbits_be32(soc_reg(MC_DMCR), DMCR_REF_DIS);

	/*
	 * Carry on with the codes that were found. If the pads cannot drive the
	 * DRAM with them, the training fails and the board resets.
	 */
	if (st & ZQ_ERROR)
		printf("ZQ calibration error, status %08x\n", st);

	/* bit 0 enable, 3:1 N, 4 and 14 slope, 7:5 P, then termination */
	fine = (st >> 4 & 1) | (st >> 14 & 1) << 1;
	coarse = (st >> 5 & 7) | (st >> 1 & 7) << 3 | (st & 1) << 6;

	pad = BIT(0) | fine << 1 | coarse << 3;
	pad |= pad << 16;
	writel(pad, soc_reg(SYS_PAD_CLK));
	writel(pad, soc_reg(SYS_PAD_ADDR));

	pad = BIT(21) | coarse << 14 | fine << 12 |
	      (st >> 8 & 7) << 9 | (st >> 15 & 7) << 6 |
	      (st >> 11 & 7) << 3 | (st >> 18 & 7);
	for (i = 0; i < 4; i++)
		writel(pad, soc_reg(SYS_PAD_DQ(i)));

	return 0;
}

static u32 lfsr(u32 x)
{
	return x >> 1 ^ (x & 1 ? 0xedb88320 : 0);
}

/* Return the data bits that read back correctly every time */
static u32 train_test(void)
{
	u32 *p = TRAIN_BASE;
	u32 x, bad = 0;
	int i;

	/* Each word is followed by its inverse, so every line toggles */
	for (i = 0, x = 0xa5c35a3c; i < TRAIN_WORDS; i += 2, x = lfsr(x)) {
		p[i] = x;
		p[i + 1] = ~x;
	}
	flush_cache(0, 0);
	writel(WB_SYNC_BUSY, soc_reg(MC_WB_SYNC));
	if (wait_clear(MC_WB_SYNC, WB_SYNC_BUSY))
		return 0;

	for (i = 0, x = 0xa5c35a3c; i < TRAIN_WORDS; i += 2, x = lfsr(x))
		bad |= (p[i] ^ x) | (p[i + 1] ^ ~x);
	flush_cache(0, 0);

	return ~bad;
}

static int set_all_taps(int write, int read)
{
	int i;

	for (i = 0; i < DQ_LINES; i++)
		writel(write << DQ_WRITE_TAP | read << DQ_READ_TAP,
		       soc_reg(PHY_DQ(i)));
	for (i = 0; i < 4; i++)
		writel(write * 0x01010101, soc_reg(PHY_DQ_OE(i)));

	return phy_update();
}

/* Longest run of set bits, as taps */
static struct window find_window(u32 pass)
{
	struct window best = { 0, 0 };
	int i, start = -1;

	for (i = 0; i <= TAP_POINTS; i++) {
		if (i < TAP_POINTS && pass & BIT(i)) {
			if (start < 0)
				start = i;
		} else if (start >= 0) {
			int len = (i - 1 - start) * TAP_STEP + 1;

			if (len > best.len) {
				best.start = start * TAP_STEP;
				best.len = len;
			}
			start = -1;
		}
	}

	return best;
}

static int train(void)
{
	u32 pass[TAP_POINTS][TAP_POINTS];	/* [write][read] */
	u32 oe[4] = { 0 };
	int w, r, dq, ret;

	for (w = 0; w < TAP_POINTS; w++) {
		for (r = 0; r < TAP_POINTS; r++) {
			ret = set_all_taps(w * TAP_STEP, r * TAP_STEP);
			if (ret)
				return ret;
			pass[w][r] = train_test();
		}
	}

	for (dq = 0; dq < DQ_LINES; dq++) {
		struct window win, rwin = { 0, 0 }, wwin;
		int bit = (dq + 16) % 32;	/* high half first */
		u32 mask, wtap, rtap;

		for (w = 0; w < TAP_POINTS; w++) {
			for (r = 0, mask = 0; r < TAP_POINTS; r++)
				mask |= (pass[w][r] >> bit & 1) << r;
			win = find_window(mask);
			if (win.len > rwin.len)
				rwin = win;
		}

		/* Read in the centre of the window, write at a third of it */
		rtap = rwin.start + rwin.len / 2;
		for (w = 0, mask = 0; w < TAP_POINTS; w++)
			mask |= (pass[w][rtap / TAP_STEP] >> bit & 1) << w;
		wwin = find_window(mask);
		wtap = wwin.start + wwin.len / 3;

		debug("DQ%d: read %d+%d, write %d+%d\n", dq, rwin.start,
		      rwin.len, wwin.start, wwin.len);
		if (rwin.len < MIN_WINDOW || wwin.len < MIN_WINDOW)
			return -EIO;

		writel(wtap << DQ_WRITE_TAP |
		   (rwin.start + rwin.len - 1) << DQ_READ_MAX |
		   rtap << DQ_READ_TAP | rwin.start, soc_reg(PHY_DQ(dq)));
		if (dq < 16)
			oe[dq / 4] |= wtap << (dq % 4 * 8);
	}

	for (r = 0; r < 4; r++)
		writel(oe[r], soc_reg(PHY_DQ_OE(r)));

	return phy_update();
}

int rtl9601_dram_init(void)
{
	int ret;

	bus_priority_init();
	ret = controller_init();
	if (ret)
		return ret;
	ret = mode_init();
	if (ret)
		return ret;
	ret = zq_init();
	if (ret)
		return ret;
	/* The pads changed: lock the DRAM's DLL again */
	ret = mode_init();
	if (ret)
		return ret;
	ret = train();
	if (ret)
		return ret;

	/* Turn off the read-after-write optimisation */
	writel(0x11111100, soc_reg(MC_RAW_CTRL0));
	writel(0x11, soc_reg(MC_RAW_CTRL1));
	ret = phy_update();
	if (ret)
		return ret;

	gd->ram_size = get_ram_size((long *)CKSEG1, SZ_32M);

	return gd->ram_size == SZ_32M ? 0 : -ENODEV;
}
