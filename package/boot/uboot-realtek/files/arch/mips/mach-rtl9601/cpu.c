// SPDX-License-Identifier: GPL-2.0+
/*
 * Realtek RTL9601 SoCs with an RLX5281 core
 */
#include <cpu_func.h>
#include <fdtdec.h>
#include <init.h>
#include <asm/io.h>
#include <asm/mipsregs.h>
#include <asm/system.h>
#include <linux/bitops.h>

/*
 * CP0 $20 cache control. The operations cover a whole cache and start when
 * their bit goes from 0 to 1.
 */
#define RLX_CCTL_D_INV		BIT(0)
#define RLX_CCTL_I_INV		BIT(1)
#define RLX_CCTL_D_WB		BIT(8)
#define RLX_CCTL_D_WBINV	BIT(9)
#define RLX_CCTL_OPS		(RLX_CCTL_D_INV | RLX_CCTL_I_INV | \
				 RLX_CCTL_D_WB | RLX_CCTL_D_WBINV)
#define RLX_CCTL_WB_MERGE_ON	BIT(20)
#define RLX_CCTL_WB_MERGE_OFF	BIT(21)

/* In .data, on its own cache line: no BSS before relocation */
u32 rlx_wb_scratch[8] __aligned(32) __section(".data");

static u32 rlx_cctl_read(void)
{
	return __read_32bit_c0_register($20, 0);
}

static void rlx_cctl_write(u32 val)
{
	__write_32bit_c0_register($20, 0, val);
	__asm__ __volatile__("nop; nop; nop; nop");
}

static void rlx_cctl_trigger(u32 clear, u32 bit)
{
	u32 val = rlx_cctl_read() & ~clear;

	rlx_cctl_write(val);
	rlx_cctl_write(val | bit);
	sync();
}

int mach_cpu_init(void)
{
	flush_cache(0, 0);
	/* Disable store merging, it would collapse adjacent register writes */
	rlx_cctl_trigger(RLX_CCTL_OPS | RLX_CCTL_WB_MERGE_ON |
			 RLX_CCTL_WB_MERGE_OFF, RLX_CCTL_WB_MERGE_OFF);

	return 0;
}

int print_cpuinfo(void)
{
	puts("CPU:   Realtek RTL9601D\n");

	return 0;
}

int dram_init(void)
{
	return fdtdec_setup_mem_size_base();
}

/* Write back and invalidate all of both caches, whatever the range */
void flush_cache(ulong start_addr, ulong size)
{
	rlx_cctl_trigger(RLX_CCTL_OPS, RLX_CCTL_D_WBINV);
	rlx_cctl_trigger(RLX_CCTL_OPS, RLX_CCTL_I_INV);
}
