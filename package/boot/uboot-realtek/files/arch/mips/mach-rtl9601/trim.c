// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * RTL9601D factory trims
 *
 * The efuse holds the settings of each chip for the internal switching
 * regulators, the DRAM LDO and the analog part of the Ethernet PHYs.
 */
#include <hang.h>
#include <log.h>
#include <stdio.h>
#include <asm/io.h>
#include <linux/bitfield.h>
#include <linux/bitops.h>
#include <linux/delay.h>
#include <linux/errno.h>
#include <linux/iopoll.h>
#include "spl.h"

#define GPHY_WDATA		0x1b000000
#define GPHY_CMD		0x1b000004
#define  GPHY_CMD_WR		BIT(22)
#define  GPHY_CMD_EN		BIT(21)
#define  GPHY_CMD_ADDR		GENMASK(20, 0)
#define GPHY_RDATA		0x1b000008
#define EFUSE_CMD		0x1b00001c
#define  EFUSE_CMD_WR		BIT(17)
#define  EFUSE_CMD_EN		BIT(16)
#define  EFUSE_CMD_ADDR		GENMASK(15, 0)
#define EFUSE_RDATA		0x1b000020
#define  IND_BUSY		BIT(16)
#define  IND_DATA		GENMASK(15, 0)
#define LDO_WDATA		0x1b00003c
#define LDO_CMD			0x1b000040
#define  LDO_WRITE(reg)		(BIT(17) | BIT(16) | (reg))
#define  LDO_READ(reg)		(BIT(16) | (reg))
#define  LDO_LEVEL		0xfdc9
#define  LDO_CTRL		0xfdca
#define  LDO_LEVEL_EN		BIT(7)
#define LDO_RDATA		0x1b000044
#define IO_GPIO_EN0		0x1b000048
#define GPIO_DIR0		0x18003308
#define GPIO_DATA0		0x1800330c
#define THERMAL_CTRL0		0x1b000130
#define  TM_HIGHCMP_EN		BIT(23)
#define  TM_HIGH_THR		GENMASK(22, 16)
#define THERMAL_STS0		0x1b000134
#define THERMAL_CTRL2		0x1b000138
#define  TM_ENABLE		BIT(16)
#define THERMAL_RESULT		0x1b00013c
#define  TEMP_VALID		BIT(24)
#define  TEMP_OUT		GENMASK(22, 16)
#define  TEMP_MAX		108
#define SWR_CORE		0x1b000144
#define SWR_DRAM		0x1b000154
#define  SWR_SAW		GENMASK(25, 22)
#define  SWR_SAW_VALID		BIT(21)
#define  SWR_LEVEL_RESET	7
#define  SWR_SAW_RESET		5

/* Word 3 says which of the others hold a trim */
#define EFUSE_FLAGS		3
#define EFUSE_WORDS		11
#define  FLAG_DRAM_FIRST	GENMASK(1, 0)
#define  FLAG_DRAM_SECOND	GENMASK(3, 2)
#define  FLAG_CORE		GENMASK(5, 4)
#define  FLAG_LDO_DDR2		BIT(7)
#define  FLAG_PHY_RC		BIT(10)
#define  FLAG_PHY_AMPLITUDE	BIT(11)
#define  FLAG_PHY_ADO		BIT(12)
#define  FLAG_PHY_R		BIT(13)
#define  FLAG_PHY_NO_500M	BIT(14)
#define  FLAG_SAW		BIT(15)

static int ind_read(u32 reg)
{
	u32 val, i;

	for (i = 0; i < 100000; i++) {
		val = readl(soc_reg(reg));
		if (!(val & IND_BUSY))
			return val & IND_DATA;
	}
	printf("Timeout at register %08x\n", reg);

	return -ETIMEDOUT;
}

static int efuse_read(u32 word)
{
	clrsetbits_be32(soc_reg(EFUSE_CMD), EFUSE_CMD_WR | EFUSE_CMD_ADDR,
			EFUSE_CMD_EN | word);
	return ind_read(EFUSE_RDATA);
}

static int gphy_read(u32 reg)
{
	clrsetbits_be32(soc_reg(GPHY_CMD), GPHY_CMD_WR | GPHY_CMD_ADDR,
			GPHY_CMD_EN | reg);
	return ind_read(GPHY_RDATA);
}

static void gphy_write(u32 reg, u32 val)
{
	writel(val, soc_reg(GPHY_WDATA));
	clrsetbits_be32(soc_reg(GPHY_CMD), GPHY_CMD_ADDR,
			GPHY_CMD_WR | GPHY_CMD_EN | reg);
	ind_read(GPHY_RDATA);
}

static void gphy_update(u32 reg, u32 clear, u32 set)
{
	int val = gphy_read(reg);

	if (val >= 0)
		gphy_write(reg, (val & ~clear) | set);
}

static void phy_trim(const u16 *efuse)
{
	u32 flags = efuse[EFUSE_FLAGS], val;

	if (flags & FLAG_PHY_NO_500M)
		gphy_update(0x1a4a2, BIT(8), 0);
	if (flags & FLAG_PHY_ADO) {
		gphy_update(0x1bc08, 0, BIT(2));
		gphy_write(0x1bcfc, efuse[9]);
	}
	if (flags & FLAG_PHY_AMPLITUDE)
		gphy_write(0x1bcac, efuse[8]);
	if (flags & FLAG_PHY_R) {
		val = (efuse[10] & 0xf) * 0x1111;
		gphy_write(0x1bce0, val);
		gphy_write(0x1bce2, val);
	}
	if (flags & FLAG_PHY_RC) {
		gphy_write(0x1bcdc, efuse[7]);
		gphy_write(0x1bcde, efuse[7]);
	}
}

static void ldo_trim(const u16 *efuse)
{
	if (efuse[EFUSE_FLAGS] & FLAG_LDO_DDR2) {
		writel(0xe0 | (efuse[6] & 0x1f), soc_reg(LDO_WDATA));
		writel(LDO_WRITE(LDO_LEVEL), soc_reg(LDO_CMD));
	}

	writel(LDO_READ(LDO_CTRL), soc_reg(LDO_CMD));
	udelay(1000);
	writel(readl(soc_reg(LDO_RDATA)) & ~GENMASK(3, 2),
	       soc_reg(LDO_WDATA));
	writel(LDO_WRITE(LDO_CTRL), soc_reg(LDO_CMD));
	udelay(1000);
	writel(LDO_READ(LDO_CTRL), soc_reg(LDO_CMD));
}

/* The sawtooth sets the switching frequency */
static void saw_trim(const u16 *efuse)
{
	u32 level = SWR_SAW_RESET, target;

	if (!(efuse[EFUSE_FLAGS] & FLAG_SAW))
		return;

	target = efuse[10] >> 4 & 0xf;
	while (level != target) {
		level += level < target ? 1 : -1;
		clrbits_be32(soc_reg(SWR_CORE), SWR_SAW_VALID);
		clrsetbits_be32(soc_reg(SWR_CORE), SWR_SAW,
				FIELD_PREP(SWR_SAW, level));
		setbits_be32(soc_reg(SWR_CORE), SWR_SAW_VALID);
	}
	clrbits_be32(soc_reg(SWR_CORE), SWR_SAW_VALID);
}

/*
 * Step from the reset level, so the voltage never jumps. The level is in bits
 * 3:0, the sequence around it is fixed.
 */
static void swr_set_level(u32 swr, u32 target)
{
	u32 level = SWR_LEVEL_RESET;

	writel(0x23790000, soc_reg(swr + 4));
	writel(0x15400000, soc_reg(swr));
	writel(0x1d400000, soc_reg(swr));
	do {
		if (level != target)
			level += level < target ? 1 : -1;
		writel(0x1d405620 | level, soc_reg(swr));
		writel(0x23790001, soc_reg(swr + 4));
	} while (level != target);
	writel(0, soc_reg(swr + 4));
	writel(0x05400000, soc_reg(swr));
	writel(0x0d400000, soc_reg(swr));
	writel(0x05400000, soc_reg(swr));
}

/* A field can be programmed twice: flag 1 picks the first value, else the second */
static u32 pick_level(u32 val, u32 flag)
{
	return (flag == 1 ? val : val >> 4) & 0xf;
}

static void core_trim(const u16 *efuse)
{
	u32 flag = FIELD_GET(FLAG_CORE, efuse[EFUSE_FLAGS]);
	u32 level;

	if (!flag)
		return;

	level = pick_level(efuse[5], flag);
	debug("Core regulator level %u\n", level);
	swr_set_level(SWR_CORE, level);
}

static void dram_trim(const u16 *efuse)
{
	u32 flags = efuse[EFUSE_FLAGS], level;

	/*
	 * With neither flag set, as on the V2802RH, the last field applies. It
	 * is 0 on this board and selects level 0.
	 */
	if (flags & FLAG_DRAM_FIRST)
		level = pick_level(efuse[4], FIELD_GET(FLAG_DRAM_FIRST, flags));
	else
		level = pick_level(efuse[4] >> 8,
				   FIELD_GET(FLAG_DRAM_SECOND, flags));

	debug("DRAM regulator level %u\n", level);
	swr_set_level(SWR_DRAM, level);
}

void rtl9601_trim_init(void)
{
	u16 efuse[EFUSE_WORDS];
	int i, val;

	/* Read all words first: without them, the reset levels are the safe ones */
	for (i = EFUSE_FLAGS; i < EFUSE_WORDS; i++) {
		val = efuse_read(i);
		if (val < 0)
			return;
		efuse[i] = val;
	}

	phy_trim(efuse);
	ldo_trim(efuse);
	saw_trim(efuse);
	core_trim(efuse);
	dram_trim(efuse);
	udelay(1000);
}

static void gpio_drive_low(u32 bank, u32 mask)
{
	setbits_be32(soc_reg(IO_GPIO_EN0 + bank * 4), mask);
	clrbits_be32(soc_reg(GPIO_DATA0 + bank * 0x1c), mask);
	setbits_be32(soc_reg(GPIO_DIR0 + bank * 0x1c), mask);
}

/*
 * A short circuit on the DRAM supply overheats the LDO inside the SoC. Turn the
 * LDO off in this case and stop, instead of heating it up again after a reset.
 */
void rtl9601_thermal_check(void)
{
	u32 val, temp;

	clrsetbits_be32(soc_reg(THERMAL_CTRL0), TM_HIGH_THR,
			TM_HIGHCMP_EN | FIELD_PREP(TM_HIGH_THR, TEMP_MAX));
	/* The sensor takes its analog settings along with the enable bit */
	writel(0x24ad7 | TM_ENABLE, soc_reg(THERMAL_CTRL2));
	/* The first read starts the sensor */
	readl(soc_reg(THERMAL_STS0));
	udelay(1000);
	if (readl_poll_timeout(soc_reg(THERMAL_RESULT), val, val & TEMP_VALID,
			       10000)) {
		printf("No reading from the temperature sensor\n");
		return;
	}

	temp = FIELD_GET(TEMP_OUT, val);
	debug("SoC temperature %u C\n", temp);
	if (temp <= TEMP_MAX)
		return;

	/*
	 * Light the LOS and PON LEDs, GPIO 26 and 35. The purpose of GPIO 28
	 * and 36 is unknown.
	 */
	gpio_drive_low(0, BIT(26) | BIT(28));
	gpio_drive_low(1, BIT(3) | BIT(4));

	writel(LDO_READ(LDO_LEVEL), soc_reg(LDO_CMD));
	udelay(1000);
	writel(readl(soc_reg(LDO_RDATA)) & ~LDO_LEVEL_EN, soc_reg(LDO_WDATA));
	udelay(1000);
	writel(LDO_WRITE(LDO_LEVEL), soc_reg(LDO_CMD));
	printf("SoC temperature is %u C, too hot to boot\n", temp);
	hang();
}
