/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Interface between the host driver and the PE firmware (pe-rx.bin, pe-tx.bin).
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
#define WFO_ENG_MAGIC			0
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

/*
 * Mailbox of one context: 256 words at WFO_MBOX_OFFSET, one layout per core.
 * Words 0-4, 64-69 and 172-173 are common and sit at the same offset in both.
 */
#define WFO_MBOX_BYTES			1024
#define WFO_MBOX_WORD(type, field, word) \
	_Static_assert(__builtin_offsetof(struct type, field) == (word) * 4, \
		      #type "." #field " moved")

#define  WFO_CMD_RUN			WFO_BIT(0)
#define  WFO_DFS_EPOCH_ARMED		WFO_BIT(8)
#define  WFO_DFS_EPOCH_SLOT		WFO_GENMASK(7, 0)
#define  WFO_REORDER_HOLES		0
#define  WFO_REORDER_FILLED		1
#define  WFO_REORDER_WAIT_1MS		2
#define  WFO_REORDER_WAIT_4MS		3
#define  WFO_REORDER_WAIT_16MS		4
#define  WFO_REORDER_WAIT_LONG		5
#define  WFO_REORDER_TIMEOUT		7
#define  WFO_REORDER_ABORT		8
#define WFO_RXM_REJECT_COUNT		15

#ifndef __ASSEMBLER__
/* Words 0-4, the same in both layouts: for code that handles either context. */
struct wfo_mbox_hdr {
	u32 magic;
	u32 tx_built;
	u32 bar;	/* KSEG1 base of the radio BAR */
	u32 cmd;	/* bit 0: run */
	u32 cmd_ack;
};

struct wfo_tx_mbox {
	u32 magic;
	u32 tx_built;
	u32 bar;	/* KSEG1 base of the radio BAR */
	u32 cmd;	/* bit 0: run */
	u32 cmd_ack;
	u32 rsvd5[3];
	u32 req_prod;
	u32 req_cons;
	u32 built;
	u32 ring_dma;
	u32 wd_dma;
	u32 last_id;
	u32 hdr_dma;
	u32 rsvd15;
	u32 ap_addr[2];	/* words 16-17, six bytes */
	u32 last_hdr[4];	/* words 18-21: last built header */
	u32 rsvd22[2];
	u32 ni_enable;
	u32 epp_base;
	u32 epp_cursor;
	u32 legacy_macid;
	u32 ni_sent;
	u32 ni_recycled;
	u32 ni_inflight;
	u32 rsvd31;
	u32 ring_prod[6];
	u32 ni_queued;
	u32 ni_ps_grants;
	u32 ni_no_dest;
	u32 rsvd41[4];
	u32 ni_compl_write;
	u32 ni_compl_read;
	u32 ni_discard;	/* owner slot + 1 of a dropped BID */
	u32 rsvd48[8];
	u32 ni_mpdus;
	u32 ni_amsdus;
	u32 rsvd58[4];
	u32 retired_macid;	/* 128: every peer */
	u32 ni_ps_discards;
	u32 event_addr;	/* soft IRQ register, 0 = off */
	u32 ps_buffered;
	u32 event_ack;
	u32 event_count;
	u32 rpq_dma;
	u32 event_gen;
	u32 rpq_cons;
	u32 rpq_tag;
	u32 fwd_dma;
	u32 fwd_prod;
	u32 fwd_cons;
	u32 ni_reported;
	u32 ni_failed;
	u32 rpq_faults;
	u32 waiters;
	u32 rsvd79;
	u32 rx_addr_dma;	/* zero: marks a TX context */
	u32 rsvd81[31];
	u32 tid_cursor;
	u32 rsvd113;
	u32 epp_wrptr;
	u32 epp_rdptr;
	u32 eq_push;
	u32 eq;
	u32 rsvd118[10];
	u32 no_dest_epp[6];	/* words 128-133: last unrouted EPP */
	u32 rsvd134[33];
	u32 epp_shift;
	u32 rsvd168[2];
	u32 peer_head;
	u32 retire_fence;
	u32 dfs_epoch[2];
	u32 rsvd174[7];
	u32 tx_bytes;
	u32 rsvd182[6];
	u32 pe0_mbox;
	u32 rsvd189[4];
	u32 publish_write;
	u32 publish_read;
	u32 rsvd195;
	u32 ps_scan;
	u32 ring_last[6];	/* last WD context per ring */
	u32 last_wd;
	u32 wd_next[6];
	u32 rsvd210[30];
	u32 ps_queue_limit;
	u32 ni_burst;
	u32 airtime_quantum;
	u32 amsdu_timeout_us;
	u32 amsdu_min_pkt;	/* PE0 (RX) mailbox words */
	u32 awake_queue_limit;	/* frames queued per TID of an awake peer */
	u32 rsvd246[10];
};

_Static_assert(sizeof(struct wfo_tx_mbox) == WFO_MBOX_BYTES, "mailbox size");
WFO_MBOX_WORD(wfo_tx_mbox, magic, 0);
WFO_MBOX_WORD(wfo_tx_mbox, tx_built, 1);
WFO_MBOX_WORD(wfo_tx_mbox, bar, 2);
WFO_MBOX_WORD(wfo_tx_mbox, cmd, 3);
WFO_MBOX_WORD(wfo_tx_mbox, cmd_ack, 4);
WFO_MBOX_WORD(wfo_tx_mbox, req_prod, 8);
WFO_MBOX_WORD(wfo_tx_mbox, req_cons, 9);
WFO_MBOX_WORD(wfo_tx_mbox, built, 10);
WFO_MBOX_WORD(wfo_tx_mbox, ring_dma, 11);
WFO_MBOX_WORD(wfo_tx_mbox, wd_dma, 12);
WFO_MBOX_WORD(wfo_tx_mbox, last_id, 13);
WFO_MBOX_WORD(wfo_tx_mbox, hdr_dma, 14);
WFO_MBOX_WORD(wfo_tx_mbox, ap_addr, 16);
WFO_MBOX_WORD(wfo_tx_mbox, last_hdr, 18);
WFO_MBOX_WORD(wfo_tx_mbox, ni_enable, 24);
WFO_MBOX_WORD(wfo_tx_mbox, epp_base, 25);
WFO_MBOX_WORD(wfo_tx_mbox, epp_cursor, 26);
WFO_MBOX_WORD(wfo_tx_mbox, legacy_macid, 27);
WFO_MBOX_WORD(wfo_tx_mbox, ni_sent, 28);
WFO_MBOX_WORD(wfo_tx_mbox, ni_recycled, 29);
WFO_MBOX_WORD(wfo_tx_mbox, ni_inflight, 30);
WFO_MBOX_WORD(wfo_tx_mbox, ring_prod, 32);
WFO_MBOX_WORD(wfo_tx_mbox, ni_queued, 38);
WFO_MBOX_WORD(wfo_tx_mbox, ni_ps_grants, 39);
WFO_MBOX_WORD(wfo_tx_mbox, ni_no_dest, 40);
WFO_MBOX_WORD(wfo_tx_mbox, ni_compl_write, 45);
WFO_MBOX_WORD(wfo_tx_mbox, ni_compl_read, 46);
WFO_MBOX_WORD(wfo_tx_mbox, ni_discard, 47);
WFO_MBOX_WORD(wfo_tx_mbox, ni_mpdus, 56);
WFO_MBOX_WORD(wfo_tx_mbox, ni_amsdus, 57);
WFO_MBOX_WORD(wfo_tx_mbox, retired_macid, 62);
WFO_MBOX_WORD(wfo_tx_mbox, ni_ps_discards, 63);
WFO_MBOX_WORD(wfo_tx_mbox, event_addr, 64);
WFO_MBOX_WORD(wfo_tx_mbox, ps_buffered, 65);
WFO_MBOX_WORD(wfo_tx_mbox, event_ack, 66);
WFO_MBOX_WORD(wfo_tx_mbox, event_count, 67);
WFO_MBOX_WORD(wfo_tx_mbox, rpq_dma, 68);
WFO_MBOX_WORD(wfo_tx_mbox, event_gen, 69);
WFO_MBOX_WORD(wfo_tx_mbox, rpq_cons, 70);
WFO_MBOX_WORD(wfo_tx_mbox, rpq_tag, 71);
WFO_MBOX_WORD(wfo_tx_mbox, fwd_dma, 72);
WFO_MBOX_WORD(wfo_tx_mbox, fwd_prod, 73);
WFO_MBOX_WORD(wfo_tx_mbox, fwd_cons, 74);
WFO_MBOX_WORD(wfo_tx_mbox, ni_reported, 75);
WFO_MBOX_WORD(wfo_tx_mbox, ni_failed, 76);
WFO_MBOX_WORD(wfo_tx_mbox, rpq_faults, 77);
WFO_MBOX_WORD(wfo_tx_mbox, waiters, 78);
WFO_MBOX_WORD(wfo_tx_mbox, rx_addr_dma, 80);
WFO_MBOX_WORD(wfo_tx_mbox, tid_cursor, 112);
WFO_MBOX_WORD(wfo_tx_mbox, epp_wrptr, 114);
WFO_MBOX_WORD(wfo_tx_mbox, epp_rdptr, 115);
WFO_MBOX_WORD(wfo_tx_mbox, eq_push, 116);
WFO_MBOX_WORD(wfo_tx_mbox, eq, 117);
WFO_MBOX_WORD(wfo_tx_mbox, no_dest_epp, 128);
WFO_MBOX_WORD(wfo_tx_mbox, epp_shift, 167);
WFO_MBOX_WORD(wfo_tx_mbox, peer_head, 170);
WFO_MBOX_WORD(wfo_tx_mbox, retire_fence, 171);
WFO_MBOX_WORD(wfo_tx_mbox, dfs_epoch, 172);
WFO_MBOX_WORD(wfo_tx_mbox, tx_bytes, 181);
WFO_MBOX_WORD(wfo_tx_mbox, pe0_mbox, 188);
WFO_MBOX_WORD(wfo_tx_mbox, publish_write, 193);
WFO_MBOX_WORD(wfo_tx_mbox, publish_read, 194);
WFO_MBOX_WORD(wfo_tx_mbox, ps_scan, 196);
WFO_MBOX_WORD(wfo_tx_mbox, ring_last, 197);
WFO_MBOX_WORD(wfo_tx_mbox, last_wd, 203);
WFO_MBOX_WORD(wfo_tx_mbox, wd_next, 204);
WFO_MBOX_WORD(wfo_tx_mbox, ps_queue_limit, 240);
WFO_MBOX_WORD(wfo_tx_mbox, ni_burst, 241);
WFO_MBOX_WORD(wfo_tx_mbox, airtime_quantum, 242);
WFO_MBOX_WORD(wfo_tx_mbox, amsdu_timeout_us, 243);
WFO_MBOX_WORD(wfo_tx_mbox, amsdu_min_pkt, 244);
WFO_MBOX_WORD(wfo_tx_mbox, awake_queue_limit, 245);

struct wfo_rx_mbox {
	u32 magic;
	u32 tx_built;
	u32 bar;	/* KSEG1 base of the radio BAR */
	u32 cmd;	/* bit 0: run */
	u32 cmd_ack;
	u32 rsvd5[59];
	u32 event_addr;	/* soft IRQ register, 0 = off */
	u32 rsvd65;
	u32 event_ack;
	u32 event_count;
	u32 rsvd68;
	u32 event_gen;
	u32 rsvd70[10];
	u32 addr_dma;
	u32 rxq_cons;
	u32 rxq_tag;
	u32 rxbd_idx;
	u32 arm_release;
	u32 rsvd85;
	u32 captured;
	u32 rsvd87;
	u32 vp_reg;	/* non-zero arms the uplink */
	u32 ul_ring_dma;
	u32 vp_write;
	u32 vp_read;
	u32 default_wifi_id;
	u32 ul_enable;
	u32 arm_prod;
	u32 arm_cons;
	u32 ul_msdus;
	u32 ul_ni_bytes;
	u32 rsvd98[8];
	u32 ul_state_dma;
	u32 ul_fail;
	u32 ul_no_ba;
	u32 ul_ooo;
	u32 ul_replay;
	u32 ul_ni_busy;
	u32 rsvd112;
	u32 ul_amsdu;
	u32 rsvd114[4];
	u32 vp_released;
	u32 rsvd119[2];
	u32 ul_ps;
	u32 rsvd122[12];
	u32 rxbd_dma;
	u32 rsvd135[37];
	u32 dfs_epoch[2];
	u32 work_write;
	u32 work_process;
	u32 work_read;
	u32 idle_count;
	u32 rdu[2];	/* RXQ, RPQ */
	u32 arm_barrier;
	u32 rsvd181;
	u32 hw_prod;
	u32 rsvd183[4];
	u32 pe1_ctx;
	u32 rsvd188[3];
	u32 lookahead;
	u32 cross_tid;	/* Why RX stops */
	u32 stall_idle;	/* capture blocked, pool empty */
	u32 stall_work;	/* capture blocked, work ring full */
	u32 stall_arm;	/* head blocked, ARM ring full */
	u32 rsvd196[3];
	u32 poll_ctr;
	u32 reorder[9];	/* reorder statistics, WFO_REORDER_* */
	u32 rsvd209[11];
	u32 reject[15];	/* uplink reject counters by reason */
	u32 rsvd235;
	u32 ooo_cur;
	u32 rsvd237[14];
	u32 hole_skipped;	/* heads forwarded past a hole */
	u32 skip_hole;	/* set while forwarding such a head */
	u32 rsvd253[3];
};

_Static_assert(sizeof(struct wfo_rx_mbox) == WFO_MBOX_BYTES, "mailbox size");
WFO_MBOX_WORD(wfo_rx_mbox, magic, 0);
WFO_MBOX_WORD(wfo_rx_mbox, tx_built, 1);
WFO_MBOX_WORD(wfo_rx_mbox, bar, 2);
WFO_MBOX_WORD(wfo_rx_mbox, cmd, 3);
WFO_MBOX_WORD(wfo_rx_mbox, cmd_ack, 4);
WFO_MBOX_WORD(wfo_rx_mbox, event_addr, 64);
WFO_MBOX_WORD(wfo_rx_mbox, event_ack, 66);
WFO_MBOX_WORD(wfo_rx_mbox, event_count, 67);
WFO_MBOX_WORD(wfo_rx_mbox, event_gen, 69);
WFO_MBOX_WORD(wfo_rx_mbox, addr_dma, 80);
WFO_MBOX_WORD(wfo_rx_mbox, rxq_cons, 81);
WFO_MBOX_WORD(wfo_rx_mbox, rxq_tag, 82);
WFO_MBOX_WORD(wfo_rx_mbox, rxbd_idx, 83);
WFO_MBOX_WORD(wfo_rx_mbox, arm_release, 84);
WFO_MBOX_WORD(wfo_rx_mbox, captured, 86);
WFO_MBOX_WORD(wfo_rx_mbox, vp_reg, 88);
WFO_MBOX_WORD(wfo_rx_mbox, ul_ring_dma, 89);
WFO_MBOX_WORD(wfo_rx_mbox, vp_write, 90);
WFO_MBOX_WORD(wfo_rx_mbox, vp_read, 91);
WFO_MBOX_WORD(wfo_rx_mbox, default_wifi_id, 92);
WFO_MBOX_WORD(wfo_rx_mbox, ul_enable, 93);
WFO_MBOX_WORD(wfo_rx_mbox, arm_prod, 94);
WFO_MBOX_WORD(wfo_rx_mbox, arm_cons, 95);
WFO_MBOX_WORD(wfo_rx_mbox, ul_msdus, 96);
WFO_MBOX_WORD(wfo_rx_mbox, ul_ni_bytes, 97);
WFO_MBOX_WORD(wfo_rx_mbox, ul_state_dma, 106);
WFO_MBOX_WORD(wfo_rx_mbox, ul_fail, 107);
WFO_MBOX_WORD(wfo_rx_mbox, ul_no_ba, 108);
WFO_MBOX_WORD(wfo_rx_mbox, ul_ooo, 109);
WFO_MBOX_WORD(wfo_rx_mbox, ul_replay, 110);
WFO_MBOX_WORD(wfo_rx_mbox, ul_ni_busy, 111);
WFO_MBOX_WORD(wfo_rx_mbox, ul_amsdu, 113);
WFO_MBOX_WORD(wfo_rx_mbox, vp_released, 118);
WFO_MBOX_WORD(wfo_rx_mbox, ul_ps, 121);
WFO_MBOX_WORD(wfo_rx_mbox, rxbd_dma, 134);
WFO_MBOX_WORD(wfo_rx_mbox, dfs_epoch, 172);
WFO_MBOX_WORD(wfo_rx_mbox, work_write, 174);
WFO_MBOX_WORD(wfo_rx_mbox, work_process, 175);
WFO_MBOX_WORD(wfo_rx_mbox, work_read, 176);
WFO_MBOX_WORD(wfo_rx_mbox, idle_count, 177);
WFO_MBOX_WORD(wfo_rx_mbox, rdu, 178);
WFO_MBOX_WORD(wfo_rx_mbox, arm_barrier, 180);
WFO_MBOX_WORD(wfo_rx_mbox, hw_prod, 182);
WFO_MBOX_WORD(wfo_rx_mbox, pe1_ctx, 187);
WFO_MBOX_WORD(wfo_rx_mbox, lookahead, 191);
WFO_MBOX_WORD(wfo_rx_mbox, cross_tid, 192);
WFO_MBOX_WORD(wfo_rx_mbox, stall_idle, 193);
WFO_MBOX_WORD(wfo_rx_mbox, stall_work, 194);
WFO_MBOX_WORD(wfo_rx_mbox, stall_arm, 195);
WFO_MBOX_WORD(wfo_rx_mbox, poll_ctr, 199);
WFO_MBOX_WORD(wfo_rx_mbox, reorder, 200);
WFO_MBOX_WORD(wfo_rx_mbox, reject, 220);
WFO_MBOX_WORD(wfo_rx_mbox, ooo_cur, 236);
WFO_MBOX_WORD(wfo_rx_mbox, hole_skipped, 251);
WFO_MBOX_WORD(wfo_rx_mbox, skip_hole, 252);
#endif /* __ASSEMBLER__ */

/* PE1 (TX) context tables, byte offsets */
#define WFO_TX_REQ_RING			0x4000
#define  WFO_TX_REQ_ENTRIES		256
#define  WFO_TX_REQ_BYTES		128
#define WFO_TX_PEER_TMPL		0xd000	/* 8 request words per macid */
#define WFO_TX_PEER_CAPS		0xe200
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
#define WFO_TX_PEER_DROPS		0x17400	/* per macid */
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
#define  WFO_AMSDU_MAX_MASK		15
#define  WFO_AMSDU_ACK_DEDUP		WFO_BIT(30)	/* keep the newest TCP ACK of a flow */
#define  WFO_AMSDU_MAX_DEFAULT		9
#define WFO_TX_PEER_BSSID		0x39400	/* 8 bytes per macid */
#define WFO_TX_PEER_AIRTIME		0x39800	/* per macid: 16 x ns per byte, 0 = off */
#define WFO_TX_PEER_DEFICIT		0x39a00	/* per macid: airtime credit, ns */
#define WFO_TX_PEER_AQL			0x39c00	/* per macid: in-flight MPDU cap, 0 = none */
#define  WFO_TX_AIRTIME_BYTES		0x600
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
#define  WFO_RX_WORK_STATUS_BYTES	0x2000
#define  WFO_WORK_NI_PENDING		WFO_BIT(31)	/* low bits: NI sequence */
#define  WFO_WORK_ARM_DONE		WFO_BIT(30)
#define  WFO_WORK_NI_SEQ		WFO_GENMASK(30, 0)
#define  WFO_WORK_FREED			0xffffffffU	/* buffer already back in the pool */
#define WFO_RX_ARM_RING			0x11000
#define WFO_RX_SLOT_MAP			0x1e800	/* 512 words */
#define WFO_RX_NI_TAIL			0x17810	/* two {id + 1, sequence} */
#define  WFO_RX_NI_TAILS		2
#define WFO_RX_REORDER_SEARCH		0x17820	/* key, cursor, start TSF */
#define WFO_RX_WORK_IDS			0x12000	/* 2048 words */
#define  WFO_WORK_ID_OLD		WFO_BIT(31)
#define WFO_RX_IDLE_IDS			0x14000
#define WFO_RX_PEER_BYTES		0x1d800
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
#define WFO_RX_ENTRIES			512	/* RXQ descriptors */
#define WFO_ARM_ENTRIES			256
#define WFO_RPQ_ENTRIES			256
#define WFO_RX_WORK_ENTRIES		2048	/* frames held behind a BA hole */
/*
 * RX buffers per radio. 1792 lasted every load test (clean, rejoined and
 * two-way traffic) without the capture pool running dry; 2560 (a full work
 * ring plus RXQ) stalled just as often behind long BA holes and cost 12 MiB
 * more. A radio takes fewer when the DMA pool is smaller, down to
 * WFO_RX_BUFFERS_MIN.
 */
#define WFO_RX_BUFFERS_MAX		1792	/* 5 GHz radio */
#define WFO_RX_BUFFERS_2G		640	/* 2x2 HE40 needs far less */
#define WFO_RX_BUFFERS_MIN		640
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
#define WFO_HDR_LEN_4ADDR		30
#define WFO_HDR_LEN_4ADDR_QOS		32
#define WFO_REQ2_HDR_LEN		WFO_GENMASK(21, 16)
#define WFO_REQ2_SEGS			WFO_GENMASK(31, 24)
#define WFO_REQ3_RATE			WFO_GENMASK(8, 0)
#define WFO_REQ3_GI_LTF			WFO_GENMASK(14, 12)
#define WFO_REQ3_BW			WFO_GENMASK(17, 16)
#define WFO_REQ3_PROBE_ONCE		WFO_BIT(19)
#define WFO_REQ3_FW_RATE		WFO_BIT(20)
#define WFO_REQ3_LDPC			WFO_BIT(21)
#define WFO_REQ3_SMPS_DYN		WFO_BIT(22)
#define WFO_REQ3_INLINE_LEN		WFO_GENMASK(31, 24)
#define WFO_REQ4_SEQ			WFO_GENMASK(11, 0)
#define WFO_REQ4_TID			WFO_GENMASK(2, 0)
#define WFO_REQ4_4ADDR			WFO_BIT(11)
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
#define  WFO_UL_CFG_AP_ISOLATE		WFO_BIT(24)
#define  WFO_UL_CFG_4ADDR		WFO_BIT(25)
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
