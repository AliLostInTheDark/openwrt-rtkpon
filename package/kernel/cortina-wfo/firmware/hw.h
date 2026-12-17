/* SPDX-License-Identifier: GPL-2.0-only */
/* Taroko PE CPU, radio PCIe BAR and NI queue manager access. */
#ifndef PE_HW_H
#define PE_HW_H

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef unsigned long long u64;

#define BIT(n)			(1U << (n))
#define ARRAY_SIZE(a)		(sizeof(a) / sizeof((a)[0]))

/*
 * IMEM is split by the mailbox window: the low region runs from pe_main to
 * the mailbox, the high region follows it. The two pieces of slack around
 * the exception vector take small helpers.
 */
#define __hi			__attribute__((section(".hi.text"), noinline))
#define __boot_slack		__attribute__((section(".boot.text"), noinline))
#define __vec_slack		__attribute__((section(".vec.text"), noinline))

#define KSEG1			0xa0000000U
#define KSEG_CACHED_MASK	0x20000000U

/* Radio PCIe BAR (KSEG1 base in WFO_MB_BAR) */
#define PCIE_ISR		0x10b4
#define  PCIE_ISR_RPQ		BIT(2)
#define  PCIE_ISR_RXQ_RDU	BIT(19)
#define  PCIE_ISR_RPQ_RDU	BIT(20)
#define PCIE_RXQ_IDX		0x1218
#define PCIE_RPQ_IDX		0x121c
#define  PCIE_IDX_HW(v)		(((v) >> 16) & 1023)
#define PCIE_TSF_LOW		0xc438	/* port 0 TSF, microseconds */
#define PCIE_TSF_HIGH		0xc43c

/* NI queue manager */
#define NI_BASE			0xb0000000U
#define NI_FE_CTRL		0x2300
#define  NI_FE_ENABLE		(BIT(31) | BIT(13))
#define NI_FE_PARSER		0x38c4
#define  NI_FE_PARSER_ON	BIT(31)
#define NI_EQ_CREDIT(eq)	(0x6328 + (eq) * 4)
#define  NI_EQ_CREDIT_MASK	0x3fff
#define NI_EQ_PUSH_READY	BIT(31)
#define NI_L2TM_FREECNT		0x2234	/* free cells of the L2TM buffer pool */
#define NI_L2TM_FREECNT_MASK	0x7fff
#define UL_L2TM_FREE_MIN	1500
#define NI_EPP_STATUS		0x659c	/* 4 x 8 COS non-empty bits per CPU */
#define NI_EPP_WRPTR		0x7000
#define NI_EPP_RDPTR		0x7100
#define NI_EPP_VALID		0x50

/* NI virtual port registers (KSEG1 base in WFO_RXM_VP_REG) */
#define VP_WRITE		0x18
#define VP_READ			0x1c
#define VP_DOORBELL		0x68
#define VP_DESC_OWN		0xa5000001U

#define PTP_TIMER		0xb000e01cU
#define  PTP_NS_MASK		0x3fffffffU
#define GLB_PEDIV		0xb0020210U

static inline void sync(void)
{
	__asm__ volatile("sync" ::: "memory");
}

static inline void *kseg1(u32 addr)
{
	return (void *)(addr | KSEG1);
}

/* Only PE-private tables that no other master touches use the cached alias. */
static inline void *cached(void *p)
{
	return (void *)((u32)p & ~KSEG_CACHED_MASK);
}

static inline void dcache_inv_line(const void *p)
{
	__asm__ volatile("cache 0x11, 0(%0); sync" :: "r"((u32)p & ~31U) : "memory");
}

static inline u32 rd32(u32 addr)
{
	return *(volatile u32 *)addr;
}

static inline void wr16(u32 addr, u32 v)
{
	*(volatile u16 *)addr = v;
}

struct unaligned32 {
	u32 v;
} __attribute__((packed));

static inline u32 get_u32(const void *p)
{
	return ((const struct unaligned32 *)p)->v;
}

static inline void put_u32(void *p, u32 v)
{
	((struct unaligned32 *)p)->v = v;
}

#endif
