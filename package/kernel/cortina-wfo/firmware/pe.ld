/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * IMEM layout: boot code, the BEV exception vector at 0x180, the handler
 * at 0x380, pe_main at 0x400 (the boot code jumps there), the mailbox
 * window at 0x2000-0x23ff and the high code region up to 32 KiB.
 * Small helpers fill the slack behind the boot code and the vector.
 */
ENTRY(pe_entry)

SECTIONS
{
	. = 0xbfc00000;
	.entry : { *(.entry) *(.boot.text) }
	ASSERT(. <= 0xbfc00180, "boot region overflows into the exception vector")

	. = 0xbfc00180;
	.vector : { *(.vector) *(.vec.text) }
	ASSERT(. <= 0xbfc00380, "vector region overflows into the exception handler")

	. = 0xbfc00380;
	.exception : { *(.exception) }
	ASSERT(. <= 0xbfc00400, "exception handler overflows into pe_main")

	. = 0xbfc00400;
	.text : { *(.text.main) *(.text .text.*) }
	ASSERT(pe_main == 0xbfc00400, "pe_main must start the low region")
	.rodata : { *(.rodata .rodata.*) }
	.data : { *(.data .data.*) }
	.bss : { *(.bss .bss.*) *(COMMON) }
	ASSERT(. <= 0xbfc02000, "low region overflows into the mailbox")

	. = 0xbfc02400;
	.hi : { *(.hi.text) }
	ASSERT(. <= 0xbfc08000, "high region overflows the 32 KiB IMEM")

	/DISCARD/ : { *(.MIPS.abiflags) *(.reginfo) *(.pdr) *(.comment) *(.note*) *(.got) }
}
