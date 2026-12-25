// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * RTL9601D clocks: CPU 300 MHz, DDR2 325 MHz, LX bus 200 MHz
 */
#include <asm/addrspace.h>
#include <asm/io.h>
#include <linux/bitops.h>
#include <linux/delay.h>
#include "spl.h"

#define SYS_STATUS		0x18000044
#define  STATUS_CPU_PLL_SEL	BIT(2)
#define CPU_PLL			0x18000208
/* 25 MHz * (22 + 2) / 2^1, the analog fields at their reset values */
#define  CPU_PLL_300		(0xba180000 | 1 << 6 | 22)
#define MEM_PLL(n)		(0x18000234 + 4 * (n))
#define MEM_PLL_OE		0x18000244
#define  MEM_PLL_OE_ALL		GENMASK(5, 0)
#define CPU_CMU_CTRL		0x18000380
#define  CMU_MODE		GENMASK(1, 0)
#define CPU_CMU_SYNC		0x18000388
#define LX_CMU_SYNC(n)		(0x180003a8 + 0x10 * (n))
#define  SYNC_DRAM_FASTER	BIT(9)
#define MC_MCR			0x18001000
#define  MCR_SYNC_ALL		GENMASK(3, 0)
#define MC_PBO_SYNC		0x18001014
#define  PBO_SYNC_ALL		GENMASK(7, 4)
/* LX bus divider in bits 15:14, 0 is 200 MHz; SPI flash source in 13:12 */
#define LX_PLL			0x1b01f044

static void cpu_pll_init(void)
{
	/* The CPU runs from the LX clock while its PLL settles */
	clrbits_be32(soc_reg(CPU_CMU_CTRL), CMU_MODE);
	udelay(10);
	clrbits_be32(soc_reg(SYS_STATUS), STATUS_CPU_PLL_SEL);
	udelay(1);
	writel(CPU_PLL_300, soc_reg(CPU_PLL));
	udelay(40);
	setbits_be32(soc_reg(SYS_STATUS), STATUS_CPU_PLL_SEL);
	udelay(1);
}

static void mem_pll_init(void)
{
	clrbits_be32(soc_reg(MEM_PLL_OE), MEM_PLL_OE_ALL);
	udelay(200);
	/* Word 3 has the multiplier in bits 31:24, 2 * (MHz / 25 - 1) */
	writel(0x0008407f, soc_reg(MEM_PLL(0)));
	writel(0x4000018f, soc_reg(MEM_PLL(1)));
	writel(0x26222520, soc_reg(MEM_PLL(2)));
	writel(0x180f0000, soc_reg(MEM_PLL(3)));
	/* Word 4 is the output enable, 5 and 6 the unused spread spectrum */
	writel(0, soc_reg(MEM_PLL(5)));
	writel(0, soc_reg(MEM_PLL(6)));
	udelay(5);
	setbits_be32(soc_reg(MEM_PLL_OE), MEM_PLL_OE_ALL);
	udelay(200);
}

void rtl9601_clock_init(void)
{
	int i;

	cpu_pll_init();
	writel(0, soc_reg(LX_PLL));

	/* The DRAM clock is faster than the bus clocks and asynchronous to them */
	setbits_be32(soc_reg(CPU_CMU_SYNC), SYNC_DRAM_FASTER);
	for (i = 0; i < 4; i++)
		setbits_be32(soc_reg(LX_CMU_SYNC(i)), SYNC_DRAM_FASTER);
	setbits_be32(soc_reg(MC_MCR), MCR_SYNC_ALL);
	setbits_be32(soc_reg(MC_PBO_SYNC), PBO_SYNC_ALL);

	mem_pll_init();
}
