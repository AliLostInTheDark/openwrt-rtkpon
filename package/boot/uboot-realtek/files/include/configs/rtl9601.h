/* SPDX-License-Identifier: GPL-2.0+ */
#ifndef __CONFIG_RTL9601_H
#define __CONFIG_RTL9601_H

#define CFG_SYS_SDRAM_BASE	0x80000000

/* Long uncached reads hang the bus in the boot window at 0xbfc00000 */
#define CFG_SYS_FLASH_BASE	0xb4000000
#define CFG_SYS_UBOOT_BASE	(CFG_SYS_FLASH_BASE + CONFIG_SPL_PAD_TO)

#ifdef CONFIG_XPL_BUILD
/* Top of the 32 KiB SRAM at 0x9f000000 */
#define CFG_SYS_INIT_SP_OFFSET	0x1f008000
#else
#define CFG_SYS_INIT_SP_OFFSET	0x00400000
#endif

/* SPL console */
#define CFG_SYS_NS16550_COM1	0xb8002000
#define CFG_SYS_NS16550_CLK	197235200

#endif
