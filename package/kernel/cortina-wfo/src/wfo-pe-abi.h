/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Interface between the host driver and the PE firmware (pe-radio.bin).
 *
 * Each core runs one image from its own engine memory and keeps an engine
 * mailbox at WFO_MBOX_OFFSET in it. Each radio then owns two contexts: the PE1
 * (TX) context of 512 KiB and the PE0 (RX) context of 128 KiB. Both carry a
 * mailbox of 32-bit words at WFO_MBOX_OFFSET; the remaining space holds tables
 * addressed by byte offset.
 *
 * This header is shared by the kernel module and the freestanding firmware
 * build, and its plain integer word indices are also used from assembly.
 */
#ifndef WFO_PE_ABI_H
#define WFO_PE_ABI_H

#define WFO_BIT(n)			(1U << (n))
#define WFO_GENMASK(h, l)		((~0U >> (31 - (h))) & (~0U << (l)))
#define WFO_GET(mask, v)		(((v) & (mask)) / ((mask) & -(mask)))
#define WFO_PREP(mask, v)		(((v) * ((mask) & -(mask))) & (mask))

#define WFO_CTX_RX_BYTES		0x20000
#define WFO_CTX_TX_BYTES		0x80000
#define WFO_MBOX_OFFSET			0x2000
#define WFO_MBOX_MAGIC			0x50455744	/* "PEWD" */

/* Image words whose immediates receive the mailbox and image addresses */
#define WFO_FW_MBOX_HI			0
#define WFO_FW_MBOX_LO			1
#define WFO_FW_BASE_HI			2
#define WFO_FW_EXC_MBOX_HI		(0x380 / 4)
#define WFO_FW_EXC_MBOX_LO		(0x384 / 4)

/* Engine mailbox words (engine memory + WFO_MBOX_OFFSET) */
#define WFO_ENG_CAUSE			5
#define WFO_ENG_EPC			6
#define WFO_ENG_BADVADDR		7
#define WFO_ENG_STATUS			8
#define WFO_ENG_FAULT			9
#define WFO_ENG_FAULT_ADDR		10
#define WFO_ENG_PRID			48	/* words 48-51: PRId, Status, Config, Config1 */
#define WFO_ENG_CCTL_BOOT		52
#define WFO_ENG_ENTRY			53
#define WFO_ENG_CCTL			54
#define WFO_ENG_PEDIV			60
#define WFO_ENG_SP			61
#define WFO_ENG_CTX(slot)		(140 + (slot))
#define WFO_ENG_CTX_GEN(slot)		(142 + (slot))
#define WFO_ENG_CTX_ACK(slot)		(144 + (slot))
#define WFO_ENG_HEARTBEAT		150
#define WFO_ENG_UPTIME_MS		151
#define WFO_ENG_WINDOW_CYCLES		152
#define WFO_ENG_BUSY_CYCLES		153
#define WFO_ENG_UTIL_PERMILLE		154

/* Mailbox words common to both contexts */
#define WFO_MB_MAGIC			0
#define WFO_MB_TX_BUILT			1
#define WFO_MB_BAR			2	/* KSEG1 base of the radio BAR */
#define WFO_MB_CMD			3	/* bit 0: run */
#define WFO_MB_CMD_ACK			4
#define  WFO_CMD_RUN			WFO_BIT(0)
#define WFO_MB_ENG_COPY			48	/* words 48-61 mirror the engine */
#define WFO_MB_ENG_COPY_END		62
#define WFO_MB_EVENT_ADDR		64	/* soft IRQ register, 0 = off */
#define WFO_MB_EVENT_ACK		66
#define WFO_MB_EVENT_COUNT		67
#define WFO_MB_EVENT_GEN		69
#define WFO_MB_DFS_EPOCH_RXQ		172
#define WFO_MB_DFS_EPOCH_RPQ		173
#define  WFO_DFS_EPOCH_ARMED		WFO_BIT(8)
#define  WFO_DFS_EPOCH_SLOT		WFO_GENMASK(7, 0)

/* PE1 (TX) mailbox words */
#define WFO_TXM_REQ_PROD		8
#define WFO_TXM_REQ_CONS		9
#define WFO_TXM_BUILT			10
#define WFO_TXM_RING_DMA		11
#define WFO_TXM_WD_DMA			12
#define WFO_TXM_LAST_ID			13
#define WFO_TXM_HDR_DMA			14
#define WFO_TXM_AP_ADDR			16	/* words 16-17, six bytes */
#define WFO_TXM_LAST_HDR		18	/* words 18-21: last built header */
#define WFO_TXM_NI_ENABLE		24
#define WFO_TXM_EPP_BASE		25
#define WFO_TXM_EPP_CURSOR		26
#define WFO_TXM_LEGACY_MACID		27
#define WFO_TXM_NI_SENT			28
#define WFO_TXM_NI_RECYCLED		29
#define WFO_TXM_NI_INFLIGHT		30
#define WFO_TXM_RING_PROD(r)		(32 + (r))
#define WFO_TXM_NI_QUEUED		38
#define WFO_TXM_NI_PS_GRANTS		39
#define WFO_TXM_NI_NO_DEST		40
#define WFO_TXM_NI_COMPL_WRITE		45
#define WFO_TXM_NI_COMPL_READ		46
#define WFO_TXM_NI_DISCARD		47	/* owner slot + 1 of a dropped BID */
#define WFO_TXM_NI_MPDUS		56
#define WFO_TXM_NI_AMSDUS		57
#define WFO_TXM_RETIRED_MACID		62	/* 128: every peer */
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
#define WFO_TXM_TID_CURSOR		112
#define WFO_TXM_EPP_WRPTR		114
#define WFO_TXM_EPP_RDPTR		115
#define WFO_TXM_EQ_PUSH			116
#define WFO_TXM_EQ			117
#define WFO_TXM_NO_DEST_EPP		128	/* words 128-133: last unrouted EPP */
#define WFO_TXM_EPP_SHIFT		167
#define WFO_TXM_PEER_HEAD		170
#define WFO_TXM_RETIRE_FENCE		171
#define WFO_TXM_TX_BYTES		181
#define WFO_TXM_PE0_MBOX		188
#define WFO_TXM_PUBLISH_WRITE		193
#define WFO_TXM_PUBLISH_READ		194
#define WFO_TXM_PS_SCAN			196
#define WFO_TXM_RING_LAST(r)		(197 + (r))	/* last WD context per ring */
#define WFO_TXM_LAST_WD			203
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
#define WFO_RXM_UL_NI_BYTES		97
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
#define WFO_RXM_LOOKAHEAD		191
#define WFO_RXM_CROSS_TID		192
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
#define  WFO_CAPS_MCS_MASK		WFO_GENMASK(15, 0)
#define  WFO_CAPS_SGI			WFO_BIT(16)
#define  WFO_CAPS_FIXED_RATE		WFO_BIT(17)
#define  WFO_CAPS_AMSDU_BYTES		WFO_GENMASK(31, 18)
#define WFO_TX_PEER_ADDR		0xe400	/* 8 bytes per macid */
#define WFO_TX_PEER_PS			0xe800	/* 4 words per macid */
#define  WFO_PS_ASLEEP			0
#define  WFO_PS_GRANT			1	/* generation of the host grant */
#define  WFO_PS_ACK			2	/* last consumed version */
#define  WFO_PS_FLAGS			3
#define   WFO_PS_FL_EOSP		WFO_BIT(0)
#define   WFO_PS_FL_MORE		WFO_BIT(1)
#define   WFO_PS_FL_TIDS		WFO_GENMASK(23, 16)
#define WFO_TX_SEQ			0x10000	/* per (macid, tid) */
#define WFO_TX_PEER_STATE		0x11000
#define  WFO_TX_PEER_STATE_BYTES	0xc00
#define WFO_TX_PEER_QUEUED		0x11800	/* per macid */
#define WFO_TX_PEER_ROUTE		0x11a00	/* per macid: uplink/NI admitted */
#define WFO_TX_EPP_CONSUMERS		0x11c00
#define WFO_TX_BA_SIZE			0x12000	/* per (macid, tid) */
#define WFO_TX_TID_QUEUED		0x13000
#define  WFO_TX_TID_QUEUED_BYTES	0x4000
#define WFO_TX_TIM			0x14000	/* per macid: TIDs with PS frames */
#define WFO_TX_TID_HEAD			0x15000	/* per (macid, tid) */
#define WFO_TX_TID_TAIL			0x16000	/* per (macid, tid) */
#define WFO_TX_PEER_SENT		0x17000	/* per macid */
#define WFO_TX_PEER_SENT_TIDS		0x17200	/* per macid */
#define WFO_TX_PS_PENDING		0x18000	/* per (macid, tid) */
#define  WFO_TX_PS_PENDING_BYTES	0x1000
#define WFO_TX_PEER_RING		0x19000	/* next links, then prev links */
#define  WFO_TX_PEER_RING_BYTES		0x400
#define WFO_TX_PEER_NEXT		0x19000
#define WFO_TX_PEER_PREV		0x19200
#define WFO_TX_RETIRE_TARGET		0x19400	/* per EPP class */
#define WFO_TX_TID_ACTIVE		0x19600	/* per macid */
#define WFO_TX_PS_TIMEOUT		0x19800
#define WFO_TX_PS_CANCEL		0x19a00	/* 8 bytes per macid */
#define WFO_TX_PS_VERSION		0x19e00	/* odd while the host writes */
#define WFO_TX_PS_DONE			0x1ba00	/* 8 bytes per macid */
#define WFO_TX_ACTIVITY			0x1c000	/* per (macid, tid) */
#define WFO_TX_NOTIFY_TIME		0x1d000	/* last event TSF, pending flag */
#define WFO_TX_RPQ_FAULT_TRACE		0x1e000
#define  WFO_RPQ_FAULT_SLOTS		16
#define  WFO_RPQ_FAULT_WORDS		8
#define WFO_TX_NI_OWNERS		0x20000	/* {BID chain, details} per slot */
#define  WFO_OWN_STATUS			WFO_GENMASK(2, 0)
#define  WFO_OWN_MACID			WFO_GENMASK(14, 8)
#define  WFO_OWN_VALID			WFO_BIT(15)
#define  WFO_OWN_PS			WFO_BIT(16)
#define  WFO_OWN_KEY			WFO_GENMASK(23, 17)
#define  WFO_OWN_DONE			WFO_BIT(31)
#define WFO_TX_NI_RATES			0x25000
#define WFO_TX_NI_GENERATIONS		0x28000
#define WFO_TX_NI_TIDS			0x2b000
#define WFO_TX_NI_FREE			0x2e000
#define WFO_TX_NI_COMPLETIONS		0x30000
#define  WFO_NI_COMPLETION_MASK		4095
#define WFO_TX_OWNER_STATE		0x34000
#define  WFO_OWN_NI_READ		0
#define  WFO_OWN_NI_WRITE		1
#define  WFO_OWN_WP_READ		2
#define  WFO_OWN_WP_WRITE		3
#define  WFO_OWN_TAG_CURSOR		4	/* words 4-9, per ring */
#define WFO_TX_NI_COOKIES		0x35000
#define WFO_TX_PEER_STATS		0x38000	/* 8 bytes per macid */
#define WFO_TX_PEER_AMSDU		0x39000
#define  WFO_AMSDU_BYTES		WFO_GENMASK(15, 0)
#define  WFO_AMSDU_NUM			WFO_GENMASK(23, 16)
#define  WFO_AMSDU_BATCH		WFO_BIT(24)
#define  WFO_AMSDU_SHORT_TIMER		WFO_BIT(25)
#define  WFO_AMSDU_MAX_SHIFT		26
#define  WFO_AMSDU_MAX_DEFAULT		9
#define WFO_TX_PEER_BSSID		0x39400	/* 8 bytes per macid */
#define WFO_TX_AMSDU_QUEUES		0x3a000	/* 128 bytes per macid */
#define  WFO_TX_AMSDU_QUEUES_BYTES	0x4000
#define  WFO_AQ_BYTES			0
#define  WFO_AQ_START			1
#define  WFO_AQ_ARMED			2
#define  WFO_AQ_DRAIN			3
#define WFO_TX_NI_AC_PENDING		0x3e000	/* per (macid, ac) */
#define WFO_TX_ARM_AC_PENDING		0x3e800	/* per (macid, ac) */
#define WFO_TX_WMM_QUOTA		0x3f000	/* word 0 quota, word 1 drops */
#define WFO_TX_WP_TAG_MAP		0x40000	/* owner id + 1 per (ring, tag) */
#define WFO_TX_WP_FREE			0x58000
#define WFO_TX_PEER_FLOWS		0x60000	/* 256 bytes per macid */
#define  WFO_TX_FLOWS_PER_PEER		8

/* PE0 (RX) context tables, byte offsets */
#define WFO_RX_WORK_STATUS		0xf000
#define  WFO_RX_WORK_STATUS_BYTES	0x800
#define  WFO_WORK_NI_PENDING		WFO_BIT(31)	/* low bits: NI sequence */
#define  WFO_WORK_ARM_DONE		WFO_BIT(30)
#define  WFO_WORK_NI_SEQ		WFO_GENMASK(30, 0)
#define WFO_RX_ARM_RING			0xf400
#define WFO_RX_SLOT_MAP			0x17400
#define WFO_RX_NI_TAIL			0x17810	/* two {id + 1, sequence} */
#define  WFO_RX_NI_TAILS		2
#define WFO_RX_REORDER_SEARCH		0x17820	/* key, cursor, start TSF */
#define WFO_RX_WORK_IDS			0x1a000
#define  WFO_WORK_ID_OLD		WFO_BIT(31)
#define WFO_RX_IDLE_IDS			0x1a400
#define WFO_RX_PEER_BYTES		0x1d800
#define WFO_RX_PHYSTS_TSF		0x1dc00
#define WFO_RX_PHYSTS_LAST		0x1e200	/* three TSFs per macid */
#define  WFO_PHYSTS_CLOCKS		3
#define  WFO_PHYSTS_INTERVAL_US		8000

/* Rings */
#define WFO_TX_RINGS			6
#define WFO_TX_ENTRIES			512
#define WFO_TX_WD_PER_RING		(WFO_TX_ENTRIES + 8)
#define WFO_TX_WD_PAGES			(WFO_TX_RINGS * WFO_TX_WD_PER_RING)
#define WFO_TX_WD_BYTES			128
#define WFO_TX_NI_ID_BASE		512
#define WFO_TX_HDR_IDS			2560	/* ARM ids plus NI ids */
#define WFO_TX_HDR_BYTES		128
#define WFO_TX_NI_REQUESTS		2048
#define WFO_TX_NI_DISCARD		WFO_TX_NI_REQUESTS	/* reserved owner slot */
#define WFO_TX_WP_TAGS			4095
#define WFO_TX_WP_TAG_STRIDE		4096
#define WFO_TX_PUBLISH_SLOTS		16
#define WFO_RX_ENTRIES			256
#define WFO_RX_BUFFERS			(WFO_RX_ENTRIES * 2 + WFO_RX_NI_TAILS)
#define WFO_RX_BUFFER_BYTES		12288
#define WFO_RPQ_BUFFER_BYTES		1024
#define WFO_RPQ_FWD_ENTRIES		256
#define WFO_NI_UL_ENTRIES		1024

/* TX request: 8 header words, then {dma, length} pairs */
#define WFO_REQ_HDR_WORDS		8
#define WFO_REQ_INLINE_SEGS		12
#define WFO_REQ_MAX_WORDS		(WFO_REQ_HDR_WORDS + 2 * WFO_REQ_INLINE_SEGS)
#define WFO_REQ_SEG13_WORD		6	/* replaces the software PN */
#define WFO_REQ1_RING			WFO_GENMASK(2, 0)
#define WFO_REQ1_SLOT			WFO_GENMASK(16, 8)
#define WFO_REQ1_NEXT			WFO_GENMASK(28, 20)
#define WFO_REQ2_LEN			WFO_GENMASK(13, 0)
#define WFO_REQ2_HDR_LEN		WFO_GENMASK(21, 16)
#define WFO_REQ2_SEGS			WFO_GENMASK(31, 24)
#define WFO_REQ3_RATE			WFO_GENMASK(8, 0)
#define WFO_REQ3_PROBE			WFO_BIT(7)
#define WFO_REQ3_GI_LTF			WFO_GENMASK(14, 12)
#define WFO_REQ3_BW			WFO_GENMASK(17, 16)
#define WFO_REQ3_PROBE_ONCE		WFO_BIT(19)
#define WFO_REQ3_FW_RATE		WFO_BIT(20)
#define WFO_REQ3_LDPC			WFO_BIT(21)
#define WFO_REQ3_SMPS_DYN		WFO_BIT(22)
#define WFO_REQ3_INLINE_LEN		WFO_GENMASK(31, 24)
#define WFO_REQ4_SEQ			WFO_GENMASK(11, 0)
#define WFO_REQ4_TID			WFO_GENMASK(2, 0)
#define WFO_REQ4_TID_IND		WFO_BIT(12)
#define WFO_REQ4_NO_ACK			WFO_BIT(13)
#define WFO_REQ4_MCAST			WFO_BIT(14)
#define WFO_REQ4_SW_PN			WFO_BIT(15)
#define WFO_REQ4_HW_PN			WFO_BIT(16)
#define WFO_REQ4_CSUM			WFO_BIT(17)
#define WFO_REQ4_ENCAP			WFO_BIT(18)
#define WFO_REQ4_MORE_DATA		WFO_BIT(19)
#define WFO_REQ4_EOSP			WFO_BIT(20)
#define WFO_REQ4_AMSDU			WFO_BIT(21)
#define WFO_REQ4_PE_SEQ			WFO_BIT(22)
#define WFO_REQ4_STA			WFO_BIT(23)
#define WFO_REQ4_MACID			WFO_GENMASK(30, 24)
#define WFO_REQ4_SHORT_WD		WFO_BIT(31)
#define WFO_REQ5_AGG			WFO_GENMASK(7, 0)
#define WFO_REQ5_DENSITY		WFO_GENMASK(10, 8)
#define WFO_REQ5_PRELOAD		WFO_BIT(15)
#define WFO_REQ5_SEC_CAM		WFO_GENMASK(23, 16)
#define WFO_REQ5_KEYID			WFO_GENMASK(31, 24)
#define WFO_REQ9_PREFIXED		WFO_BIT(24)	/* NI: A-MSDU prefix built */

/* TX report record, one word in a type 7 RPQ entry */
#define WFO_RPT_MACID			WFO_GENMASK(6, 0)
#define WFO_RPT_STATUS			WFO_GENMASK(15, 13)
#define WFO_RPT_QSEL			WFO_GENMASK(12, 8)
#define WFO_RPT_ID			WFO_GENMASK(27, 16)
#define WFO_RPT_POLLUTED		WFO_BIT(31)

/* RX/RPQ buffer: info word, then the hardware RX WD */
#define WFO_RXI_LEN			WFO_GENMASK(13, 0)
#define WFO_RXI_VALID			WFO_GENMASK(15, 14)
#define WFO_RXI_TAG			WFO_GENMASK(28, 16)
#define WFO_RXWD0_LEN			WFO_GENMASK(13, 0)
#define WFO_RXWD0_SHIFT			WFO_GENMASK(15, 14)
#define WFO_RXWD0_MAC_INFO		WFO_BIT(23)
#define WFO_RXWD0_TYPE			WFO_GENMASK(27, 24)
#define WFO_RXWD0_DRV_INFO		WFO_GENMASK(30, 28)
#define WFO_RXWD0_LONG			WFO_BIT(31)
#define  WFO_RX_TYPE_PPDU		1
#define  WFO_RX_TYPE_TX_REPORT		7
#define  WFO_RX_TYPE_DFS		8

/* Uplink state block (host DMA, address in WFO_RXM_UL_STATE_DMA) */
#define WFO_UL_STATE_BYTES		0x20000
#define WFO_UL_TIDS			16
#define WFO_UL_TID_BYTES		32	/* per (macid, tid) */
#define  WFO_UL_SN			0
#define   WFO_UL_SN_VALID		WFO_BIT(31)
#define  WFO_UL_PN_LOW			1
#define  WFO_UL_PN_HIGH			2
#define  WFO_UL_FRAMES			3
#define  WFO_UL_BYTES			4
#define  WFO_UL_MSDUS			5
#define  WFO_UL_GUARD			6	/* odd while the PE writes */
#define  WFO_UL_BA_WINDOW		7
#define WFO_UL_PEER_CONFIG		0x10000	/* per macid */
#define  WFO_UL_CFG_KEYID		WFO_GENMASK(1, 0)
#define  WFO_UL_CFG_WIFI_ID		WFO_GENMASK(13, 8)
#define  WFO_UL_CFG_TRIGGER_TIDS	WFO_GENMASK(23, 16)
#define  WFO_UL_CFG_ADMIT		WFO_BIT(31)
#define WFO_UL_PEER_RATE		0x10200	/* last RX WD1 per macid */

/* NI queue manager */
#define WFO_NI_EPP_WRPTR(cpu)		(0x7000 + (cpu) * 32)
#define WFO_NI_EPP_RDPTR(cpu)		(0x7100 + (cpu) * 32)
#define WFO_NI_EQ_PUSH(cpu)		(0x6368 + (cpu) * 8)
#define WFO_NI_VP_REG(vp)		(0xb3001100 + (vp) * 0xa0)
#define WFO_NI_EPP_BYTES		1024	/* per ARM CPU ring, 8-byte entries */
#define WFO_NI_EPP_GATE			96	/* entries usable by the uplink */

/* L3QM buffer geometry */
#define WFO_QM_HEADROOM			64
#define WFO_QM_DATA_BYTES		(2048 - WFO_QM_HEADROOM - 384)

/* PE-side (KSEG1) addresses */
#define WFO_PE_BAR_SLOT0		0xb1000000
#define WFO_PE_BAR_SLOT1		0xb2000000
#define WFO_PE_SOFT_EVENT		0xb0029014
#define WFO_PE_SOFT_FAULT		0xb0029018

#endif
