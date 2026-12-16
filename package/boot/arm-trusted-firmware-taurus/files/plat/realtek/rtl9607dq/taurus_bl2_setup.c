/* SPDX-License-Identifier: BSD-3-Clause */
/*
 * Copyright (C) 2026 Ifran Ali <khanu.i.i.k.2000@gmail.com>
 *
 * BL2 for the RTL9607DQ. BL1 (mask ROM) loads it into SRAM from the Active
 * FIP slot (fip0), or from the Standby one (fip1) when that fails, and enters
 * it at S-EL1. Every boot counts itself in GLOBAL_SCRATCH and arms a 10 s
 * watchdog; BL33 clears both once it is up. A count left over from a boot
 * that hung before that makes BL2 load BL31 and BL33 from the other slot,
 * and the slots alternate while the hangs go on.
 */

#include <assert.h>

#include <arch_helpers.h>
#include <common/bl_common.h>
#include <common/debug.h>
#include <common/desc_image_load.h>
#include <drivers/console.h>
#include <drivers/delay_timer.h>
#include <lib/mmio.h>
#include <lib/xlat_tables/xlat_tables_v2.h>
#include <plat/common/platform.h>

#include <platform_def.h>

#include "ddr/taurus_ddr.h"
#include "taurus_private.h"

/* U-Boot's SYS_BOOTCOUNT_SINGLEWORD layout: magic in the top half, count below */
#define BOOTCOUNT_MAGIC		0xb0010000U
#define BOOTCOUNT_MASK		0xffffU

/* BL33's x1: the FIP slot BL31 and BL33 came from, 0 = fip0, 1 = fip1 */
#define BL33_ARG_FIP_SLOT	0x46495000U

#define PER_WDT_CTRL		(TAURUS_WDT_BASE + 0x00)
#define  WDT_WDTEN		BIT_32(0)
#define  WDT_RSTEN		BIT_32(1)
#define  WDT_CLKSEL		BIT_32(2)
#define PER_WDT_PS		(TAURUS_WDT_BASE + 0x04)
#define PER_WDT_DIV		(TAURUS_WDT_BASE + 0x08)
#define PER_WDT_LD		(TAURUS_WDT_BASE + 0x0c)
#define PER_WDT_LOADE		(TAURUS_WDT_BASE + 0x10)
#define PER_WDT_IE_0		(TAURUS_WDT_BASE + 0x18)
#define PER_WDT_IE_1		(TAURUS_WDT_BASE + 0x24)

/* GLOBAL_CONFIG: what a watchdog reset resets */
#define WD_RESET_SUBSYS_ENABLE	BIT_32(4)
#define WD_RESET_ALL_BLOCKS	BIT_32(6)
#define WD_RESET_REMAP		BIT_32(7)
#define WD_RESET_EXT_RESET	BIT_32(8)

/* GLOBAL_DDR_RESET_MODE */
#define DDR_WARM_RST_MODE	BIT_32(0)

static console_t taurus_console;
static bool boot_standby;

/* 125 MHz / 125000 / 1000 = 1 Hz ticks; a healthy boot reaches U-Boot in under 3 s */
static void wdt_setup(void)
{
	mmio_clrbits_32(PER_WDT_LOADE, BIT_32(1) | BIT_32(0));
	mmio_clrbits_32(PER_WDT_IE_0, BIT_32(0));
	mmio_clrbits_32(PER_WDT_IE_1, BIT_32(0));
	mmio_write_32(PER_WDT_PS, 125000);
	mmio_clrsetbits_32(PER_WDT_DIV, 0xffffU, 1000);
	mmio_clrbits_32(PER_WDT_CTRL, WDT_CLKSEL | WDT_RSTEN | WDT_WDTEN);
}

static void wdt_start(void)
{
	mmio_write_32(PER_WDT_LD, 10);
	mmio_setbits_32(PER_WDT_LOADE, BIT_32(1) | BIT_32(0));
	mmio_setbits_32(PER_WDT_CTRL, WDT_RSTEN | WDT_WDTEN);
}

/* keep the cores BL1 left in reset there, and power them down */
static void hold_secondaries(void)
{
	uint32_t rst = mmio_read_32(TAURUS_GLB_ARM_RESET) & ~GENMASK_32(4, 1);
	uint32_t cfg = mmio_read_32(TAURUS_GLB_ARM_CONFIG_B) & ~GENMASK_32(27, 16);
	uint32_t held = (rst >> 5) & 0xfU;

	mmio_write_32(TAURUS_GLB_ARM_RESET, rst | held << 1);
	mdelay(1);
	for (unsigned int shift = 16; shift <= 24; shift += 4) {
		cfg |= held << shift;
		mmio_write_32(TAURUS_GLB_ARM_CONFIG_B, cfg);
		mdelay(1);
	}
}

/* BL1 ran with its D-cache on: write its line back before reading SRAM */
static bool bl1_booted_standby(void)
{
	flush_dcache_range(TAURUS_BL1_BOOT_PARTITION, sizeof(uint8_t));
	return mmio_read_8(TAURUS_BL1_BOOT_PARTITION) == 0U;
}

void bl2_early_platform_setup2(u_register_t arg0, u_register_t arg1,
			       u_register_t arg2, u_register_t arg3)
{
	uint32_t bootcount;

	console_taurus_register(TAURUS_UART0_BASE, TAURUS_UART0_CLK_IN_HZ,
				TAURUS_UART0_BAUDRATE, &taurus_console);
	taurus_timer_init();

	bootcount = mmio_read_32(TAURUS_GLB_SCRATCH);
	if ((bootcount & ~BOOTCOUNT_MASK) != BOOTCOUNT_MAGIC)
		bootcount = BOOTCOUNT_MAGIC;
	boot_standby = bl1_booted_standby();
	if ((bootcount & BOOTCOUNT_MASK) != 0U)
		NOTICE("BL2: %u boot(s) did not reach BL33\n", bootcount & BOOTCOUNT_MASK);
	if ((bootcount & 1U) != 0U)
		boot_standby = !boot_standby;
	if (boot_standby)
		NOTICE("BL2: loading BL31 and BL33 from the standby FIP (fip1)\n");

	hold_secondaries();
	wdt_setup();
	mmio_write_32(TAURUS_GLB_SCRATCH, BOOTCOUNT_MAGIC |
		      ((bootcount + 1U) & BOOTCOUNT_MASK));
	mmio_setbits_32(TAURUS_GLB_GLOBAL_CONFIG, WD_RESET_SUBSYS_ENABLE |
			WD_RESET_ALL_BLOCKS | WD_RESET_REMAP | WD_RESET_EXT_RESET);
	wdt_start();

	if ((mmio_read_32(TAURUS_GLB_DDR_RESET_MODE) & DDR_WARM_RST_MODE) == 0U &&
	    taurus_ddr_init() != 0)
		panic();

	/* BL31's DRAM is secure-only */
	mmio_write_32(TAURUS_DDR_SEC_BASE_0, BL31_BASE);
	mmio_write_32(TAURUS_DDR_SEC_END_0, (BL31_LIMIT - 0x1000U) | 0x3U);
}

void bl2_plat_arch_setup(void)
{
	const mmap_region_t bl_regions[] = {
		MAP_REGION_FLAT(BL_CODE_BASE, BL_CODE_END - BL_CODE_BASE,
				MT_CODE | MT_SECURE),
		MAP_REGION_FLAT(BL_CODE_END, BL2_LIMIT - BL_CODE_END,
				MT_MEMORY | MT_RW | MT_SECURE),
		{0}
	};
	const mmap_region_t plat_regions[] = {
		MAP_REGION_FLAT(PLAT_TAURUS_PERIPH_BASE, PLAT_TAURUS_PERIPH_SIZE,
				MT_DEVICE | MT_RW | MT_SECURE),
		MAP_REGION_FLAT(BL31_BASE, BL31_LIMIT - BL31_BASE,
				MT_MEMORY | MT_RW | MT_SECURE),
		MAP_REGION_FLAT(PLAT_TAURUS_BL33_BASE,
				PLAT_TAURUS_BL33_MAX_SIZE + PLAT_TAURUS_BL33_STAGE_SIZE,
				MT_MEMORY | MT_RW | MT_NS),
		{0}
	};

	setup_page_tables(bl_regions, plat_regions);
	enable_mmu_el1(0);
}

void bl2_platform_setup(void)
{
	if (taurus_io_setup(boot_standby) != 0)
		panic();
}

int bl2_plat_handle_pre_image_load(unsigned int image_id)
{
	if (image_id == BL33_IMAGE_ID)
		taurus_bl33_load_begin(&get_bl_mem_params_node(image_id)->image_info);
	return 0;
}

int bl2_plat_handle_post_image_load(unsigned int image_id)
{
	bl_mem_params_node_t *p = get_bl_mem_params_node(image_id);

	assert(p != NULL);
	if (image_id == BL33_IMAGE_ID) {
		p->ep_info.spsr = SPSR_64(MODE_EL2, MODE_SP_ELX, DISABLE_ALL_EXCEPTIONS);
		p->ep_info.args.arg1 = BL33_ARG_FIP_SLOT | (boot_standby ? 1U : 0U);
		return taurus_bl33_load_end(&p->image_info);
	}
	return 0;
}

static bl_mem_params_node_t bl2_mem_params_descs[] = {
	{
		.image_id = BL31_IMAGE_ID,
		SET_STATIC_PARAM_HEAD(ep_info, PARAM_EP, VERSION_2,
				      entry_point_info_t,
				      SECURE | EXECUTABLE | EP_FIRST_EXE),
		.ep_info.pc = BL31_BASE,
		.ep_info.spsr = SPSR_64(MODE_EL3, MODE_SP_ELX, DISABLE_ALL_EXCEPTIONS),
		SET_STATIC_PARAM_HEAD(image_info, PARAM_EP, VERSION_2, image_info_t,
				      IMAGE_ATTRIB_PLAT_SETUP),
		.image_info.image_base = BL31_BASE,
		.image_info.image_max_size = BL31_LIMIT - BL31_BASE,
		.next_handoff_image_id = BL33_IMAGE_ID,
	},
	{
		.image_id = BL33_IMAGE_ID,
		SET_STATIC_PARAM_HEAD(ep_info, PARAM_EP, VERSION_2,
				      entry_point_info_t, NON_SECURE | EXECUTABLE),
		.ep_info.pc = PLAT_TAURUS_BL33_BASE,
		SET_STATIC_PARAM_HEAD(image_info, PARAM_EP, VERSION_2, image_info_t, 0),
		.image_info.image_base = PLAT_TAURUS_BL33_BASE,
		.image_info.image_max_size = PLAT_TAURUS_BL33_MAX_SIZE,
		.next_handoff_image_id = INVALID_IMAGE_ID,
	},
};

REGISTER_BL_IMAGE_DESCS(bl2_mem_params_descs)

bl_load_info_t *plat_get_bl_image_load_info(void)
{
	return get_bl_load_info_from_mem_params_desc();
}

bl_params_t *plat_get_next_bl_params(void)
{
	return get_next_bl_params_from_mem_params_desc();
}

void plat_flush_next_bl_params(void)
{
	flush_bl_params_desc();
}
