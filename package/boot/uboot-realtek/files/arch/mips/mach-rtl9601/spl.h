/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef __MACH_RTL9601_SPL_H
#define __MACH_RTL9601_SPL_H

#include <linux/compiler.h>
#include <asm/addrspace.h>

#define soc_reg(addr)	((void __iomem *)CKSEG1ADDR(addr))

void rtl9601_trim_init(void);
void rtl9601_thermal_check(void);
void rtl9601_clock_init(void);

int rtl9601_dram_init(void);

void __noreturn rtl9601_board_init_r(void);

#endif
