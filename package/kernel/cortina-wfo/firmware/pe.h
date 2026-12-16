/* SPDX-License-Identifier: GPL-2.0-only */
/* Interfaces between the PE firmware units. */
#ifndef PE_H
#define PE_H

#include "hw.h"
#include "wfo-pe-abi.h"

#define TX_BURST		8
#define RX_BATCH		32
#define TAG_LIMIT		8191	/* RXQ/RPQ tags run 1..8191 */

#define REQ2_HDR(p)		WFO_GET(WFO_REQ2_HDR_LEN, p)

/* A context mailbox and the tables in front of it. */
#define ctx_mem(mb)		((u8 *)(mb) - WFO_MBOX_OFFSET)

static inline u32 *tbl(u8 *mem, u32 off)
{
	return (u32 *)(mem + off);
}

static inline volatile u32 *vtbl(u8 *mem, u32 off)
{
	return (volatile u32 *)(mem + off);
}

#define bar_reg(mb, off)	((volatile u32 *)((mb)->bar + (off)))

static inline volatile u32 *ni_reg(u32 off)
{
	return (volatile u32 *)(NI_BASE + off);
}

static inline u32 next_tag(u32 tag)
{
	return tag == TAG_LIMIT ? 1 : tag + 1;
}

#define tsf_low(mb)		(*bar_reg(mb, PCIE_TSF_LOW))
#define raise_event(mb)		((mb)->event_count++)

/*
 * Offset of the body behind the info word, the RX WD and its optional
 * fields. PPDU status bodies start right after the driver info.
 */
static inline u32 rx_body_offset(u32 wd)
{
	u32 off = 4 + (wd & WFO_RXWD0_LONG ? 32 : 16) +
		  WFO_GET(WFO_RXWD0_SHIFT, wd) * 2 +
		  WFO_GET(WFO_RXWD0_DRV_INFO, wd) * 16;

	if ((wd & WFO_RXWD0_MAC_INFO) &&
	    WFO_GET(WFO_RXWD0_TYPE, wd) != WFO_RX_TYPE_PPDU)
		off += 4;
	return off;
}

/*
 * Turn an Ethernet frame into an A-MSDU subframe in place: DA, SA and
 * length move 8 bytes down and an LLC/SNAP header fills the gap, so the
 * EtherType stays where it is. @a..@c are the first 12 Ethernet bytes.
 */
static inline void amsdu_prefix(u32 *p, u32 a, u32 b, u32 c, u32 len)
{
	u32 body = len - 6;

	p[0] = a;
	p[1] = b;
	p[2] = c;
	p[3] = 0xaaaa0000U | (body & 255) << 8 | body >> 8;
	p[4] = 3;
}

static inline void amsdu_subframe_hdr(u8 *eth, u32 len)
{
	const u32 *in = (const u32 *)eth;

	amsdu_prefix((u32 *)(eth - 8), in[0], in[1], in[2], len);
}

/*
 * A DFS epoch marks the ring slot where the host retuned the channel. Slots
 * before that boundary still carry the old channel's data.
 */
static inline u32 dfs_stale(volatile u32 *epoch, u32 slot)
{
	u32 mark = *epoch;

	if (!(mark & WFO_DFS_EPOCH_ARMED))
		return 0;
	if (slot == (mark & WFO_DFS_EPOCH_SLOT)) {
		*epoch = 0;
		return 0;
	}
	return 1;
}

static inline u32 is_ni_id(u32 id)
{
	return id - WFO_TX_NI_ID_BASE < WFO_TX_NI_REQUESTS;
}

static inline u32 req_words(u32 segs)
{
	return segs < WFO_REQ_INLINE_SEGS ? WFO_REQ_HDR_WORDS + segs * 2 :
					    WFO_REQ_MAX_WORDS;
}

/* main.c */
void copy_bytes(u8 *dst, const u8 *src, u32 len);

/* tx.c */
u32 txbd_hw_idx(volatile struct wfo_tx_mbox *mb, u32 ring);
void wp_release(u8 *mem, u32 cookie);
u32 wp_available(u8 *mem, u32 ring);
void tx_report(volatile struct wfo_tx_mbox *mb, u8 *mem);
void tx_publish(volatile struct wfo_tx_mbox *mb, u32 budget, u32 (*staged)[WFO_REQ_MAX_WORDS]);

/* ni.c */
u32 ni_ingest(volatile struct wfo_tx_mbox *mb, u8 *mem);
u32 ni_select(volatile struct wfo_tx_mbox *mb, u8 *mem, u32 *req);
void ni_ps_scan(volatile struct wfo_tx_mbox *mb, u8 *mem);
void ni_recycle(volatile struct wfo_tx_mbox *mb, u8 *mem);
u32 ni_drain_all(volatile struct wfo_tx_mbox *mb, u8 *mem);

/* rx.c */
void rx_capture(volatile struct wfo_rx_mbox *mb, const u32 *bufs);
void rx_process(volatile struct wfo_rx_mbox *mb, const u32 *bufs);

#endif
