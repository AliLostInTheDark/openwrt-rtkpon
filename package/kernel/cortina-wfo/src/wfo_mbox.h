/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Memory layout shared with the PE firmware (pe-radio.bin).
 *
 * Each radio owns two DMA-coherent contexts: the PE1 (TX) context of 512 KiB
 * and the PE0 (RX) context of 128 KiB. Both carry a mailbox of 32-bit words at
 * WFO_MBOX_OFFSET; the remaining space holds tables addressed by byte offset.
 * Every value here is fixed by the firmware and must not change on its own.
 */
#ifndef WFO_MBOX_H
#define WFO_MBOX_H

#include <linux/bits.h>
#include <linux/sizes.h>

#define WFO_CTX_RX_BYTES		SZ_128K
#define WFO_CTX_TX_BYTES		SZ_512K
#define WFO_MBOX_OFFSET			0x2000
#define WFO_MBOX_MAGIC			0x50455744	/* "PEWD" */

/* Mailbox words common to both contexts */
#define WFO_MB_MAGIC			0
#define WFO_MB_BAR			2	/* KSEG1 base of the radio BAR */
#define WFO_MB_CMD			3	/* bit 0: run */
#define WFO_MB_CMD_ACK			4
#define  WFO_CMD_RUN			BIT(0)
#define WFO_MB_EVENT_ADDR		64	/* soft IRQ register, 0 = off */
#define WFO_MB_EVENT_ACK		66
#define WFO_MB_EVENT_COUNT		67
#define WFO_MB_EVENT_GEN		69
#define WFO_MB_DFS_EPOCH_RXQ		172
#define WFO_MB_DFS_EPOCH_RPQ		173
#define  WFO_DFS_EPOCH_ARMED		BIT(8)
#define  WFO_DFS_EPOCH_SLOT		GENMASK(7, 0)

/* PE1 (TX) mailbox words */
#define WFO_TXM_REQ_PROD		8
#define WFO_TXM_REQ_CONS		9
#define WFO_TXM_RING_DMA		11
#define WFO_TXM_WD_DMA			12
#define WFO_TXM_HDR_DMA			14
#define WFO_TXM_AP_ADDR			16	/* words 16-17, six bytes */
#define WFO_TXM_NI_ENABLE		24
#define WFO_TXM_EPP_BASE		25
#define WFO_TXM_EPP_CURSOR		26
#define WFO_TXM_LEGACY_MACID		27
#define WFO_TXM_NI_SENT			28
#define WFO_TXM_NI_RECYCLED		29
#define WFO_TXM_NI_INFLIGHT		30
#define WFO_TXM_RING_PROD(r)		(32 + (r))
#define WFO_TXM_NI_QUEUED		38
#define WFO_TXM_NI_NO_DEST		40
#define WFO_TXM_NI_COMPL_WRITE		45
#define WFO_TXM_NI_COMPL_READ		46
#define WFO_TXM_NI_DISCARD		47
#define WFO_TXM_NI_MPDUS		56
#define WFO_TXM_NI_AMSDUS		57
#define WFO_TXM_NI_PS_DISCARDS		63
#define WFO_TXM_PS_BUFFERED		65
#define WFO_TXM_RPQ_DMA			68
#define WFO_TXM_RPQ_CONS		70
#define WFO_TXM_RPQ_TAG			71
#define WFO_TXM_FWD_DMA			72
#define WFO_TXM_FWD_PROD		73
#define WFO_TXM_FWD_CONS		74
#define WFO_TXM_NI_REPORTED		75
#define WFO_TXM_NI_FAILED		76
#define WFO_TXM_RPQ_FAULTS		77
#define WFO_TXM_WAITERS			78
#define WFO_TXM_RX_ADDR_DMA		80	/* zero: marks a TX context */
#define WFO_TXM_EPP_WRPTR		114
#define WFO_TXM_EPP_RDPTR		115
#define WFO_TXM_EQ_PUSH			116
#define WFO_TXM_EQ			117
#define WFO_TXM_EPP_SHIFT		167
#define WFO_TXM_PEER_HEAD		170
#define WFO_TXM_RETIRE_FENCE		171
#define WFO_TXM_PE0_MBOX		188
#define WFO_TXM_PUBLISH_WRITE		193
#define WFO_TXM_PUBLISH_READ		194
#define WFO_TXM_WD_NEXT(r)		(204 + (r))

/* PE0 (RX) mailbox words */
#define WFO_RXM_ADDR_DMA		80
#define WFO_RXM_RXQ_CONS		81
#define WFO_RXM_RXQ_TAG			82
#define WFO_RXM_RXBD_IDX		83
#define WFO_RXM_ARM_RELEASE		84
#define WFO_RXM_CAPTURED		86
#define WFO_RXM_VP_REG			88	/* non-zero arms the uplink */
#define WFO_RXM_UL_RING_DMA		89
#define WFO_RXM_VP_WRITE		90
#define WFO_RXM_VP_READ			91
#define WFO_RXM_DEFAULT_WIFI_ID		92
#define WFO_RXM_UL_ENABLE		93
#define WFO_RXM_ARM_PROD		94
#define WFO_RXM_ARM_CONS		95
#define WFO_RXM_UL_MSDUS		96
#define WFO_RXM_UL_STATE_DMA		106
#define WFO_RXM_UL_FAIL			107
#define WFO_RXM_UL_NO_BA		108
#define WFO_RXM_UL_OOO			109
#define WFO_RXM_UL_REPLAY		110
#define WFO_RXM_UL_NI_BUSY		111
#define WFO_RXM_UL_AMSDU		113
#define WFO_RXM_VP_RELEASED		118
#define WFO_RXM_UL_PS			121
#define WFO_RXM_RXBD_DMA		134
#define WFO_RXM_WORK_WRITE		174
#define WFO_RXM_WORK_PROCESS		175
#define WFO_RXM_WORK_READ		176
#define WFO_RXM_IDLE_COUNT		177
#define WFO_RXM_RDU_RXQ			178
#define WFO_RXM_RDU_RPQ			179
#define WFO_RXM_ARM_BARRIER		180
#define WFO_RXM_HW_PROD			182
#define WFO_RXM_PE1_CTX			187
#define WFO_RXM_REORDER			200	/* words 200-208 */
#define  WFO_REORDER_HOLES		0
#define  WFO_REORDER_FILLED		1
#define  WFO_REORDER_WAIT_1MS		2
#define  WFO_REORDER_WAIT_4MS		3
#define  WFO_REORDER_WAIT_16MS		4
#define  WFO_REORDER_WAIT_LONG		5
#define  WFO_REORDER_SPARE		6	/* never written */
#define  WFO_REORDER_TIMEOUT		7
#define  WFO_REORDER_ABORT		8
#define WFO_RXM_REJECT			220	/* words 220-234 */
#define WFO_RXM_REJECT_COUNT		15

/* PE1 (TX) context tables, byte offsets */
#define WFO_TX_REQ_RING			0x4000
#define  WFO_TX_REQ_ENTRIES		256
#define  WFO_TX_REQ_BYTES		128
#define WFO_TX_PEER_TMPL		0xd000	/* 8 request words per macid */
#define WFO_TX_PEER_CAPS		0xe200
#define  WFO_CAPS_MCS_MASK		GENMASK(15, 0)
#define  WFO_CAPS_SGI			BIT(16)
#define  WFO_CAPS_FIXED_RATE		BIT(17)
#define  WFO_CAPS_AMSDU_BYTES		GENMASK(31, 18)
#define WFO_TX_PEER_ADDR		0xe400	/* 8 bytes per macid */
#define WFO_TX_PEER_PS			0xe800	/* 4 words per macid */
#define  WFO_PS_ASLEEP			0
#define  WFO_PS_FLAGS			3
#define WFO_TX_SEQ			0x10000	/* per (macid, tid) */
#define WFO_TX_PEER_STATE		0x11000
#define  WFO_TX_PEER_STATE_BYTES	0xc00
#define WFO_TX_PEER_ROUTE		0x11a00	/* per macid: uplink/NI admitted */
#define WFO_TX_EPP_CONSUMERS		0x11c00
#define WFO_TX_BA_SIZE			0x12000	/* per (macid, tid) */
#define WFO_TX_TID_QUEUED		0x13000
#define  WFO_TX_TID_QUEUED_BYTES	0x4000
#define WFO_TX_PS_PENDING		0x18000	/* per (macid, tid) */
#define  WFO_TX_PS_PENDING_BYTES	0x1000
#define WFO_TX_PEER_RING		0x19000
#define  WFO_TX_PEER_RING_BYTES		0x400
#define WFO_TX_PS_TIMEOUT		0x19800
#define WFO_TX_PS_CANCEL		0x19a00	/* 8 bytes per macid */
#define WFO_TX_PS_VERSION		0x19e00	/* odd while the host writes */
#define WFO_TX_PS_DONE			0x1ba00	/* 8 bytes per macid */
#define WFO_TX_ACTIVITY			0x1c000	/* per (macid, tid) */
#define WFO_TX_RPQ_FAULT_TRACE		0x1e000
#define  WFO_RPQ_FAULT_SLOTS		16
#define  WFO_RPQ_FAULT_WORDS		8
#define WFO_TX_OWNER_STATE		0x34000
#define WFO_TX_NI_FREE			0x2e000
#define WFO_TX_PEER_STATS		0x38000	/* 8 bytes per macid */
#define WFO_TX_PEER_AMSDU		0x39000
#define WFO_TX_PEER_BSSID		0x39400	/* 8 bytes per macid */
#define WFO_TX_AMSDU_QUEUES		0x3a000	/* 128 bytes per macid */
#define  WFO_TX_AMSDU_QUEUES_BYTES	0x4000
#define WFO_TX_NI_AC_PENDING		0x3e000	/* per (macid, ac) */
#define WFO_TX_ARM_AC_PENDING		0x3e800	/* per (macid, ac) */
#define WFO_TX_WMM_QUOTA		0x3f000	/* word 0 quota, word 1 drops */
#define WFO_TX_WP_FREE			0x58000
#define WFO_TX_PEER_FLOWS		0x60000	/* 256 bytes per macid */
#define  WFO_TX_FLOWS_PER_PEER		8

/* PE0 (RX) context tables, byte offsets */
#define WFO_RX_WORK_STATUS		0xf000
#define  WFO_RX_WORK_STATUS_BYTES	0x800
#define  WFO_WORK_NI_PENDING		BIT(31)	/* low bits: NI sequence */
#define  WFO_WORK_ARM_DONE		BIT(30)
#define  WFO_WORK_NI_SEQ		GENMASK(30, 0)
#define WFO_RX_ARM_RING			0xf400
#define WFO_RX_SLOT_MAP			0x17400
#define WFO_RX_NI_TAIL			0x17810	/* two {id + 1, sequence} */
#define  WFO_RX_NI_TAILS		2
#define WFO_RX_REORDER_SEARCH		0x17820
#define WFO_RX_WORK_IDS			0x1a000
#define  WFO_WORK_ID_OLD		BIT(31)
#define WFO_RX_IDLE_IDS			0x1a400
#define WFO_RX_PEER_BYTES		0x1d800

/* Rings */
#define WFO_TX_RINGS			6
#define WFO_TX_ENTRIES			512
#define WFO_TX_WD_PER_RING		(WFO_TX_ENTRIES + 8)
#define WFO_TX_WD_PAGES			(WFO_TX_RINGS * WFO_TX_WD_PER_RING)
#define WFO_TX_WD_BYTES			128
#define WFO_TX_HDR_IDS			2560	/* ARM ids plus NI ids */
#define WFO_TX_HDR_BYTES		128
#define WFO_TX_NI_REQUESTS		2048
#define WFO_TX_WP_TAGS			4095
#define WFO_RX_ENTRIES			256
#define WFO_RX_BUFFERS			(WFO_RX_ENTRIES * 2 + WFO_RX_NI_TAILS)
#define WFO_RX_BUFFER_BYTES		12288
#define WFO_RPQ_BUFFER_BYTES		1024
#define WFO_NI_UL_ENTRIES		1024

/* TX request: 8 header words, then {dma, length} pairs */
#define WFO_REQ_HDR_WORDS		8
#define WFO_REQ_INLINE_SEGS		12
#define WFO_REQ_MAX_WORDS		(WFO_REQ_HDR_WORDS + 2 * WFO_REQ_INLINE_SEGS)
#define WFO_REQ_SEG13_WORD		6	/* replaces the software PN */
#define WFO_REQ1_RING			GENMASK(2, 0)
#define WFO_REQ1_SLOT			GENMASK(16, 8)
#define WFO_REQ1_NEXT			GENMASK(28, 20)
#define WFO_REQ2_LEN			GENMASK(13, 0)
#define WFO_REQ2_HDR_LEN		GENMASK(21, 16)
#define WFO_REQ2_SEGS			GENMASK(31, 24)
#define WFO_REQ3_RATE			GENMASK(8, 0)
#define WFO_REQ3_GI_LTF			GENMASK(14, 12)
#define WFO_REQ3_BW			GENMASK(17, 16)
#define WFO_REQ3_FW_RATE		BIT(20)
#define WFO_REQ3_LDPC			BIT(21)
#define WFO_REQ3_SMPS_DYN		BIT(22)
#define WFO_REQ3_INLINE_LEN		GENMASK(31, 24)
#define WFO_REQ4_SEQ			GENMASK(11, 0)
#define WFO_REQ4_TID_IND		BIT(12)
#define WFO_REQ4_NO_ACK			BIT(13)
#define WFO_REQ4_MCAST			BIT(14)
#define WFO_REQ4_SW_PN			BIT(15)
#define WFO_REQ4_HW_PN			BIT(16)
#define WFO_REQ4_CSUM			BIT(17)
#define WFO_REQ4_ENCAP			BIT(18)
#define WFO_REQ4_PE_SEQ			BIT(22)
#define WFO_REQ4_STA			BIT(23)
#define WFO_REQ4_MACID			GENMASK(30, 24)
#define WFO_REQ4_SHORT_WD		BIT(31)
#define WFO_REQ5_AGG			GENMASK(7, 0)
#define WFO_REQ5_DENSITY		GENMASK(10, 8)
#define WFO_REQ5_PRELOAD		BIT(15)
#define WFO_REQ5_SEC_CAM		GENMASK(23, 16)
#define WFO_REQ5_KEYID			GENMASK(31, 24)

/* TX report record, one word in a type 7 RPQ entry */
#define WFO_RPT_STATUS			GENMASK(15, 13)
#define WFO_RPT_QSEL			GENMASK(12, 8)
#define WFO_RPT_ID			GENMASK(27, 16)
#define WFO_RPT_POLLUTED		BIT(31)

/* RX/RPQ buffer: info word, then the hardware RX WD */
#define WFO_RXI_LEN			GENMASK(13, 0)
#define WFO_RXI_VALID			GENMASK(15, 14)
#define WFO_RXWD0_LEN			GENMASK(13, 0)
#define WFO_RXWD0_SHIFT			GENMASK(15, 14)
#define WFO_RXWD0_MAC_INFO		BIT(23)
#define WFO_RXWD0_TYPE			GENMASK(27, 24)
#define WFO_RXWD0_DRV_INFO		GENMASK(30, 28)
#define WFO_RXWD0_LONG			BIT(31)
#define  WFO_RX_TYPE_TX_REPORT		7
#define  WFO_RX_TYPE_DFS		8

/* Uplink state block (host DMA, address in WFO_RXM_UL_STATE_DMA) */
#define WFO_UL_STATE_BYTES		SZ_128K
#define WFO_UL_TIDS			16
#define WFO_UL_TID_BYTES		32	/* per (macid, tid) */
#define  WFO_UL_SN			0
#define   WFO_UL_SN_VALID		BIT(31)
#define  WFO_UL_PN_LOW			1
#define  WFO_UL_PN_HIGH			2
#define  WFO_UL_FRAMES			3
#define  WFO_UL_BYTES			4
#define  WFO_UL_MSDUS			5
#define  WFO_UL_GUARD			6	/* odd while the PE writes */
#define  WFO_UL_BA_WINDOW		7
#define WFO_UL_PEER_CONFIG		0x10000	/* per macid */
#define  WFO_UL_CFG_KEYID		GENMASK(1, 0)
#define  WFO_UL_CFG_WIFI_ID		GENMASK(13, 8)
#define  WFO_UL_CFG_TRIGGER_TIDS	GENMASK(23, 16)
#define  WFO_UL_CFG_ADMIT		BIT(31)
#define WFO_UL_PEER_RATE		0x10200	/* last RX WD1 per macid */

/* NI queue manager */
#define WFO_NI_EPP_WRPTR(cpu)		(0x7000 + (cpu) * 32)
#define WFO_NI_EPP_RDPTR(cpu)		(0x7100 + (cpu) * 32)
#define WFO_NI_EQ_PUSH(cpu)		(0x6368 + (cpu) * 8)
#define WFO_NI_VP_REG(vp)		(0xb3001100 + (vp) * 0xa0)

/* PE-side (KSEG1) addresses */
#define WFO_PE_BAR_SLOT0		0xb1000000
#define WFO_PE_BAR_SLOT1		0xb2000000
#define WFO_PE_SOFT_EVENT		0xb0029014
#define WFO_PE_SOFT_FAULT		0xb0029018

#endif
