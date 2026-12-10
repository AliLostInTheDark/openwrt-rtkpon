/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Reset entry and exception handler of the Taroko PE core.
 *
 * The host patches the immediates of the first three instructions and of
 * the first two exception instructions (WFO_FW_*) with the engine mailbox
 * and image addresses before releasing the core.
 */
#include "wfo-pe-abi.h"

#define CP0_BADVADDR	$8
#define CP0_STATUS	$12
#define CP0_CAUSE	$13
#define CP0_EPC		$14
#define CP0_CCTL	$20

/* Lexra CP3 has no assembler mnemonic: mtc3 $t0, rd */
#define MTC3_T0(rd)	.word 0x4c880000 | ((rd) << 11)
#define CP3_IW_BASE	0
#define CP3_IW_TOP	1
#define CP3_DW_BASE	4
#define CP3_DW_TOP	5

/* pe_main runs from the cached physical alias that ATU window 5 maps. */
#define PE_MAIN_ADDR	0x8fc00400

	.set	noreorder
	.set	noat

	.macro	hazard n
	.rept	\n
	nop
	.endr
	.endm

	.section .entry, "ax"
	.globl	pe_entry
pe_entry:
	lui	$a0, 0				/* engine mailbox */
	ori	$a0, $a0, 0
	lui	$sp, 0				/* image base: the stack top */
	ori	$sp, $sp, 0xfff0

	/* Invalidate both caches before any context is attached. */
	mfc0	$t0, CP0_CCTL
	sw	$t0, WFO_ENG_CCTL_BOOT * 4($a0)
	li	$t1, -4
	and	$t1, $t0, $t1
	mtc0	$t1, CP0_CCTL
	hazard	6
	ori	$t1, $t1, 3
	mtc0	$t1, CP0_CCTL
	hazard	6

	/* Enable coprocessor 3 for the memory window registers. */
	mfc0	$t0, CP0_STATUS
	lui	$t1, 0x8000
	or	$t0, $t0, $t1
	mtc0	$t0, CP0_STATUS
	hazard	6

	/* 32 KiB instruction window at the 28-bit image address */
	lui	$t0, 0x0fc0
	MTC3_T0(CP3_IW_BASE)
	ori	$t0, $t0, 0x7fff
	MTC3_T0(CP3_IW_TOP)

	/* 8 KiB data window around the stack only */
	lui	$t0, 0x0fff
	ori	$t0, $t0, 0xe000
	and	$t0, $sp, $t0
	MTC3_T0(CP3_DW_BASE)
	ori	$t0, $t0, 0x1fff
	MTC3_T0(CP3_DW_TOP)

	/* Switch the windows on, one CCTL step at a time. */
	mfc0	$t0, CP0_CCTL
	li	$t1, -113
	and	$t0, $t0, $t1
	mtc0	$t0, CP0_CCTL
	hazard	3
	ori	$t0, $t0, 0x10
	mtc0	$t0, CP0_CCTL
	hazard	3
	ori	$t0, $t0, 0x440
	mtc0	$t0, CP0_CCTL
	hazard	6

	mfc0	$t0, CP0_CCTL
	sw	$t0, WFO_ENG_CCTL * 4($a0)
	sw	$sp, WFO_ENG_SP * 4($a0)
	lui	$t9, PE_MAIN_ADDR >> 16
	ori	$t9, $t9, PE_MAIN_ADDR & 0xffff
	sw	$t9, WFO_ENG_ENTRY * 4($a0)
	jr	$t9
	nop
1:	b	1b
	nop

	/* Taroko takes exceptions at the BEV vector 0xbfc00180. */
	.section .vector, "ax"
	b	pe_exception
	nop

	/*
	 * Record the fault in the engine mailbox, flag it, poke the host's
	 * fault interrupt if one is set up, then stop.
	 */
	.section .exception, "ax"
pe_exception:
	lui	$t0, 0				/* engine mailbox */
	ori	$t0, $t0, 0
	mfc0	$t1, CP0_CAUSE
	sw	$t1, WFO_ENG_CAUSE * 4($t0)
	mfc0	$t1, CP0_EPC
	sw	$t1, WFO_ENG_EPC * 4($t0)
	mfc0	$t1, CP0_BADVADDR
	sw	$t1, WFO_ENG_BADVADDR * 4($t0)
	mfc0	$t1, CP0_STATUS
	sw	$t1, WFO_ENG_STATUS * 4($t0)
	/* The record is complete before the flag, even for Cause 0. */
	sync
	li	$t1, 1
	sw	$t1, WFO_ENG_FAULT * 4($t0)
	sync
	lw	$t2, WFO_ENG_FAULT_ADDR * 4($t0)
	nop
	beq	$t2, $zero, 2f
	nop
	sw	$t1, 0($t2)
	sync
2:	b	2b
	nop
