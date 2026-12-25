// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * SPL for the Realtek RTL9601 SoCs
 */
#include <cpu_func.h>
#include <init.h>
#include <serial.h>
#include <spl.h>
#include <time.h>
#include <version.h>
#include <asm/global_data.h>
#include <asm/io.h>
#include <asm/reboot.h>
#include <linux/bitfield.h>
#include <linux/bitops.h>
#include <linux/mtd/spi-nor.h>
#include "spl.h"

DECLARE_GLOBAL_DATA_PTR;

/* The second Otto timer: 200 MHz / 64, 28 bits */
#define TC1_DATA	0x18003210
#define TC1_CNT		0x18003214
#define TC1_CTRL	0x18003218
#define  TC1_CTRL_EN	BIT(28)
#define  TC1_CTRL_WRAP	BIT(24)
#define TC1_INT		0x1800321c

#define WDT_CTRL	0x18003268
#define  WDT_CTRL_EN	BIT(31)

/* Pads: GPIO function, then the other functions */
#define IO_GPIO_EN		0x1b000048
#define IO_MODE_EN		0x1b023018
#define  IO_UART0B2_EN		BIT(24)
#define  IO_UART0_EN		GENMASK(5, 4)
#define GPIO_DIR		0x18003308
#define GPIO_DATA		0x1800330c

/* Longer than a terminal's key repeat interval */
#define RECOVERY_KEY		'y'
#define RECOVERY_KEY_WAIT_MS	50

/* Clocked blocks */
#define SOC_IP_EN		0x18000600
#define  IP_EN_GMAC0		BIT(1)
#define SOC_SW_EN		0x1800063c
#define  SW_EN_CORE		BIT(4)

/* The flash window at 0x14000000 is closed after reset */
#define MC_MCR			0x18001000
#define  MCR_FLASH_MAP1_DIS	BIT(18)
#define SPI_SFCR		0x18001200
#define  SFCR_CLK_DIV		GENMASK(31, 29)	/* 2 * (n + 1) */
/* How the flash windows read */
#define SPI_SFCR2		0x18001204
#define  SFCR2_OPCODE		GENMASK(31, 24)
#define  SFCR2_SEQUENTIAL	BIT(20)		/* one read for following addresses */
#define  SFCR2_CMD_IO		GENMASK(19, 18)	/* 2^n lines */
#define  SFCR2_ADDR_IO		GENMASK(17, 16)
#define  SFCR2_DUMMY		GENMASK(15, 13)	/* 2 * n clocks */
#define  SFCR2_DATA_IO		GENMASK(12, 11)

/* Bus timeout monitors: the CPU's, then the eleven on the LX buses */
#define CPU_BUS_TIMEOUT		0x18005100
#define LX_BUS_TIMEOUT(n)	(0x18005200 + 0x10 * (n))
#define  BUS_TIMEOUT_EN		BIT(31)

static void rtl9601_timer_init(void)
{
	writel(0, soc_reg(TC1_CTRL));
	writel(0, soc_reg(TC1_INT));
	writel(GENMASK(27, 0), soc_reg(TC1_DATA));
	writel(TC1_CTRL_EN | TC1_CTRL_WRAP | 64, soc_reg(TC1_CTRL));
}

ulong notrace get_tbclk(void)
{
	return 200000000 / 64;
}

/* The CP0 counter is unsuitable, as its rate follows the CPU clock */
unsigned long notrace timer_read_counter(void)
{
	return readl(soc_reg(TC1_CNT));
}

/* With the shortest timeout, the watchdog resets the SoC after 0.34 s */
void _machine_restart(void)
{
	writel(WDT_CTRL_EN, soc_reg(WDT_CTRL));
	while (1)
		;
}

static void pads_init(void)
{
	/* GPIO 7 is held high on this board for an unknown purpose */
	setbits_be32(soc_reg(IO_GPIO_EN), BIT(7));
	setbits_be32(soc_reg(GPIO_DIR), BIT(7));
	setbits_be32(soc_reg(GPIO_DATA), BIT(7));

	clrsetbits_be32(soc_reg(IO_MODE_EN), IO_UART0_EN, IO_UART0B2_EN);
}

static void flash_init(void)
{
	/* 250 MHz / 6 */
	clrsetbits_be32(soc_reg(SPI_SFCR), SFCR_CLK_DIV,
			FIELD_PREP(SFCR_CLK_DIV, 2));
	/* Dual output read with 8 dummy clocks */
	clrsetbits_be32(soc_reg(SPI_SFCR2),
			SFCR2_OPCODE | SFCR2_CMD_IO | SFCR2_ADDR_IO |
			SFCR2_DUMMY | SFCR2_DATA_IO,
			FIELD_PREP(SFCR2_OPCODE, SPINOR_OP_READ_1_1_2) |
			SFCR2_SEQUENTIAL | FIELD_PREP(SFCR2_DUMMY, 4) |
			FIELD_PREP(SFCR2_DATA_IO, 1));
	clrbits_be32(soc_reg(MC_MCR), MCR_FLASH_MAP1_DIS);
}

static void bus_timeout_disable(void)
{
	int i;

	clrbits_be32(soc_reg(CPU_BUS_TIMEOUT), BUS_TIMEOUT_EN);
	for (i = 0; i < 11; i++)
		clrbits_be32(soc_reg(LX_BUS_TIMEOUT(i)), BUS_TIMEOUT_EN);
}

void board_init_f(ulong dummy)
{
	int ret;

	rtl9601_timer_init();
	pads_init();
	preloader_console_init();

	bus_timeout_disable();
	writel(IP_EN_GMAC0, soc_reg(SOC_IP_EN));
	writel(SW_EN_CORE, soc_reg(SOC_SW_EN));
	rtl9601_trim_init();
	rtl9601_thermal_check();
	rtl9601_clock_init();

	ret = rtl9601_dram_init();
	if (ret)
		panic("DRAM init failed: %d\n", ret);
	printf("DRAM:  %d MiB\n", (int)(gd->ram_size >> 20));

	flash_init();
	rtl9601_board_init_r();
}

/*
 * U-Boot is loaded from the flash, or over YMODEM if that fails. Holding the
 * recovery key at power-on tries YMODEM first, for a U-Boot that does not run.
 */
void board_boot_order(u32 *spl_boot_list)
{
	ulong start;
	int i = 0;

	/* Discard noise received while the board powered on */
	while (tstc())
		getchar();

	start = get_timer(0);
	while (get_timer(start) < RECOVERY_KEY_WAIT_MS) {
		if (tstc() && getchar() == RECOVERY_KEY) {
			spl_boot_list[i++] = BOOT_DEVICE_UART;
			break;
		}
	}

	spl_boot_list[i++] = BOOT_DEVICE_NOR;
	spl_boot_list[i] = BOOT_DEVICE_UART;
}

/* U-Boot was written through the D-cache */
void spl_board_prepare_for_boot(void)
{
	flush_cache(0, 0);
}
