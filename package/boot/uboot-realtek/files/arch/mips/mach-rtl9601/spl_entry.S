/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * SPL entry for the Realtek RTL9601 SoCs
 *
 * SPL runs from the 32 KiB on-chip SRAM, but the SoC starts it in the flash.
 * This maps the SRAM, copies SPL there and returns to the copy.
 *
 * After a reset the caches hold garbage, so they are invalidated, and the L2
 * cache is turned off. The copy is made from the cached address, since long
 * uncached reads of the boot window hang the bus. SPL can also be started from
 * RAM for tests, with the caches in use.
 */
#include <asm/addrspace.h>
#include <asm/asm.h>
#include <asm/regdef.h>

#define RTL9601_DRAM_UNMAP_ADDR	CKSEG1ADDR(0x18001300)
#define RTL9601_DRAM_UNMAP_SIZE	CKSEG1ADDR(0x18001304)
#define RTL9601_SRAM_ADDR	CKSEG1ADDR(0x18004000)
#define RTL9601_SRAM_SIZE	CKSEG1ADDR(0x18004004)
#define RTL9601_SRAM_ENABLE	1

#define RTL9601_BOOT_FLASH	0x1fc00000

#define CP0_CCTL		$20
#define CCTL_D_INV		0x001
#define CCTL_I_INV		0x002
#define CCTL_D_WBINV		0x200
#define CCTL_WB_MERGE_OFF	0x200000
#define CCTL1_L2_OFF		0x2000000

	.set	noreorder

	/* An operation starts when its bit goes from 0 to 1 */
	.macro	cctl_op op
	mtc0	zero, CP0_CCTL
	nop
	nop
	li	t0, \op
	mtc0	t0, CP0_CCTL
	nop
	nop
	nop
	nop
	sync
	.endm

/* Called with bal, before there is a stack */
LEAF(mips_mach_early_init)
#ifdef CONFIG_XPL_BUILD
	move	t8, ra
	bal	1f
	 nop
1:	PTR_LA	t0, 1b
	subu	t9, ra, t0		# t9 = run address - link address

	li	t0, 0x1fffffff
	and	t0, ra, t0
	li	t1, RTL9601_BOOT_FLASH
	bltu	t0, t1, 5f
	 nop

	cctl_op	CCTL_I_INV
	cctl_op	CCTL_D_INV
	mtc0	zero, CP0_CCTL, 1
	nop
	nop
	li	t0, CCTL1_L2_OFF
	mtc0	t0, CP0_CCTL, 1
	nop
	nop
	nop
	nop

	li	t0, CKSEG1 - CKSEG0
	and	t0, ra, t0
	subu	t8, t8, t0
	subu	t9, t9, t0
	PTR_LA	t0, 5f
	addu	t0, t0, t9
	jr	t0
	 nop
5:
	/* Merged stores would reach the registers below as one */
	cctl_op	CCTL_WB_MERGE_OFF

	/* Keep the DRAM controller off the SRAM window, then open it */
	li	t0, CPHYSADDR(CONFIG_SPL_TEXT_BASE) | RTL9601_SRAM_ENABLE
	li	t1, RTL9601_SRAM_SIZE
	lw	t2, 0(t1)
	li	t1, RTL9601_DRAM_UNMAP_ADDR
	sw	t0, 0(t1)
	li	t1, RTL9601_DRAM_UNMAP_SIZE
	sw	t2, 0(t1)
	li	t1, RTL9601_SRAM_ADDR
	sw	t0, 0(t1)
	lw	t3, 0(t1)

	PTR_LA	t0, _start
	PTR_LA	t1, __image_copy_end
	addu	t2, t0, t9
2:	lw	t3, 0(t2)
	addiu	t2, t2, 4
	sw	t3, 0(t0)
	addiu	t0, t0, 4
	bltu	t0, t1, 2b
	 nop

	PTR_LA	t0, __bss_start
	PTR_LA	t1, __bss_end
	beq	t0, t1, 4f
	 nop
3:	sw	zero, 0(t0)
	addiu	t0, t0, 4
	bltu	t0, t1, 3b
	 nop
4:
	cctl_op	CCTL_D_WBINV
	cctl_op	CCTL_I_INV
	cctl_op	CCTL_WB_MERGE_OFF

	subu	ra, t8, t9
#endif
	jr	ra
	 nop
END(mips_mach_early_init)

#ifdef CONFIG_XPL_BUILD
/* Move the stack and gd to DRAM and enter board_init_r() there */
LEAF(rtl9601_board_init_r)
	PTR_LA	t9, spl_relocate_stack_gd
	jalr	t9
	 nop
	addiu	sp, v0, -32		# argument area, below gd
	move	a0, zero
	move	a1, zero
	PTR_LA	t9, board_init_r
	jr	t9
	 move	ra, zero
END(rtl9601_board_init_r)
#endif
