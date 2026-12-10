// SPDX-License-Identifier: GPL-2.0-only
/*
 * PE0 receive path. RX buffers are captured from the RXQ ring into a work
 * ring and the RXBD is refilled from an idle pool at once. Work items are
 * then processed in order: protected unicast TCP/UDP data of admitted
 * peers is checked against the BA window and PN, converted to Ethernet in
 * place and handed to the NI virtual port (the uplink). Everything else,
 * and every exception, goes to the host on the ARM ring.
 */
#include "pe.h"

#define RING_MASK		255
#define VP_MASK			(WFO_NI_UL_ENTRIES - 1)
#define MAX_PLAN		63
#define REORDER_SCAN		16
#define ARM_RING_SLACK		192	/* PPDU status takes at most this much */
#define NI_BUSY			BIT(29)	/* transient, never stored */
#define KEY_VALID		BIT(23)

/* Uplink reject counters, words WFO_RXM_REJECT + n */
enum {
	REJ_PS,
	REJ_CRYPTO,
	REJ_FC,
	REJ_FRAG,
	REJ_STATION,
	REJ_ROUTE,
	REJ_CONFIG,
	REJ_DIRECTION,
	REJ_ADDRESS,
	REJ_KEYID,
	REJ_SHORT,
	REJ_PROTO = 12,
	REJ_AMSDU,
	REJ_EPP,
	REJ_NONE = 0xff,
};

struct rx_frame {
	u8 *wire;		/* 802.11 header in the buffer */
	u32 len;
	u32 macid;
	u32 why;
	u32 pfx[10];		/* aligned copy of the header */
};

/* PN/SN of one TID, kept local until the batch is published. */
struct ul_batch {
	volatile u32 *state;
	volatile u32 *rate;
	u32 next;
	u32 pn_lo;
	u32 pn_hi;
	u32 wd1;
	u32 mpdus;
	u32 msdus;
	u32 rx_bytes;
	u32 ni_bytes;
};

struct plan {
	u32 addr[3];
	u32 range;		/* offset in buffer | length << 16 */
};

static inline u32 *work_status(u8 *mem)
{
	return tbl(mem, WFO_RX_WORK_STATUS);
}

static inline u32 *work_ids(u8 *mem)
{
	return tbl(mem, WFO_RX_WORK_IDS);
}

/* 31-bit sequence comparison of NI descriptor counts */
static inline u32 seq_before(u32 a, u32 b)
{
	return (int)((a - b) << 1) < 0;
}

static inline u32 frame_seq(const u8 *f)
{
	return (f[22] | (u32)f[23] << 8) >> 4;
}

static inline u32 fe_enabled(void)
{
	return (*ni_reg(NI_FE_CTRL) & NI_FE_ENABLE) == NI_FE_ENABLE &&
	       (*ni_reg(NI_FE_PARSER) & NI_FE_PARSER_ON);
}

static inline void reject(volatile u32 *mb, u32 why)
{
	mb[WFO_RXM_REJECT + why]++;
}

static u32 __boot_slack mac_equal(const u8 *a, const u8 *b)
{
	return get_u32(a) == get_u32(b) && a[4] == b[4] && a[5] == b[5];
}

static void __vec_slack idle_put(volatile u32 *mb, u8 *mem, u32 id,
				 const u32 *bufs)
{
	u32 n = mb[WFO_RXM_IDLE_COUNT];
	volatile u32 *info = kseg1(bufs[id]);

	*info = 0;
	/* The clear must land before PCIe can DMA into the buffer again. */
	(void)*info;
	tbl(mem, WFO_RX_IDLE_IDS)[n] = id;
	mb[WFO_RXM_IDLE_COUNT] = n + 1;
}

/* LLC/SNAP of IPv4 or IPv6 carrying TCP or UDP */
static u32 __vec_slack tcp_udp(const u8 *llc)
{
	u32 type;

	if (get_u32(llc) != 0x0003aaaa)
		return 0;
	type = get_u32(llc + 4);
	if (type == 0x00080000)
		return llc[8] == 0x45 && (llc[17] == 6 || llc[17] == 17);
	return type == 0xdd860000 && llc[8] >> 4 == 6 &&
	       (llc[14] == 6 || llc[14] == 17);
}

/*
 * The NI keeps the last two descriptors it consumed, so their buffers
 * return to the pool only once the NI has moved two past them.
 */
static void __attribute__((noinline)) tail_release(volatile u32 *mb, u8 *mem,
						   const u32 *bufs)
{
	u32 *tail = tbl(mem, WFO_RX_NI_TAIL), i;

#pragma clang loop unroll(disable)
	for (i = 0; i < WFO_RX_NI_TAILS; i++, tail += 2) {
		if (!tail[0] || seq_before(mb[WFO_RXM_VP_READ] - 2, tail[1]))
			continue;
		idle_put(mb, mem, tail[0] - 1, bufs);
		tail[0] = 0;
	}
}

/* Return finished work items to the idle pool, in ring order. */
static void __attribute__((noinline)) work_release(volatile u32 *mb, u8 *mem,
						   const u32 *bufs)
{
	u32 rd = mb[WFO_RXM_WORK_READ], proc = mb[WFO_RXM_WORK_PROCESS];
	u32 vp = mb[WFO_RXM_VP_READ], *st, owner, id, end, *tail;

	for (; rd != proc; rd = (rd + 1) & RING_MASK) {
		/* The host's ARM_DONE must be seen before the buffer is reused. */
		sync();
		st = work_status(mem) + rd;
		owner = *st;
		id = work_ids(mem)[rd] & ~WFO_WORK_ID_OLD;
		if (owner & WFO_WORK_NI_PENDING) {
			end = owner & ~WFO_WORK_NI_PENDING;
			if (seq_before(vp, end))
				break;
			if (seq_before(vp - 2, end)) {
				tail = tbl(mem, WFO_RX_NI_TAIL);
				if (tail[0])
					tail += 2;
				tail[0] = id + 1;
				tail[1] = end;
			} else {
				idle_put(mb, mem, id, bufs);
			}
		} else if (owner & WFO_WORK_ARM_DONE) {
			idle_put(mb, mem, id, bufs);
		} else {
			break;
		}
		*st = 0;
	}
	mb[WFO_RXM_WORK_READ] = rd;
}

/* Copy the start of an unaligned frame into DMEM with aligned loads. */
static inline __attribute__((always_inline)) u8 *
stage(u32 *dst, const u8 *src, u32 words)
{
	const u32 *s = (const u32 *)((u32)src & ~3U);
	u32 i;

#pragma clang loop unroll(full)
	for (i = 0; i < words; i++)
		dst[i] = s[i];
	return (u8 *)dst + ((u32)src & 3);
}

/* @f holds the address with the two following bytes; @a is 8-byte aligned. */
static inline __attribute__((always_inline)) u32
addr_match(const u8 *f, const u32 *a)
{
	return get_u32(f) == a[0] && !((get_u32(f + 4) ^ a[1]) & 0xffff);
}

static inline u32 rx_valid(u32 info, u32 wd, u32 limit)
{
	return (info & WFO_RXI_VALID) == WFO_RXI_VALID &&
	       (info & WFO_RXI_LEN) <= limit &&
	       rx_body_offset(wd) + (wd & WFO_RXWD0_LEN) <= (info & WFO_RXI_LEN);
}

/*
 * Decide whether an RX buffer holds a frame the uplink may take: protected
 * QoS data, unfragmented, from an admitted peer with the right direction,
 * addresses and key id. Returns the 802.11 header length, or 0 with the
 * reject reason in @f->why (REJ_NONE for frames that are no data at all).
 */
static u32 __hi __attribute__((minsize)) rx_classify(volatile u32 *mb, u8 *buf,
						     struct rx_frame *f)
{
	u32 info = *(u32 *)buf, wd = *(u32 *)(buf + 4), cfg_ps, sleeping;
	u32 len = wd & WFO_RXWD0_LEN, off = rx_body_offset(wd);
	u32 crypto, fc, macid = 128, cfg, sta, hdr, id;
	u8 *tx = kseg1(mb[WFO_RXM_PE1_CTX]), *ul = kseg1(mb[WFO_RXM_UL_STATE_DMA]);
	const u32 *ap;
	u8 *h;

	if (WFO_GET(WFO_RXWD0_TYPE, wd) || !rx_valid(info, wd, WFO_RX_BUFFER_BYTES) ||
	    len < 54 || (buf[off] & 0x0c) != 0x08)
		return 0;
	f->why = REJ_PS;
	crypto = *(u32 *)(buf + 16);
	if (!(crypto & BIT(2)) || (crypto & (BIT(1) | BIT(9) | BIT(10)))) {
		f->why = REJ_CRYPTO;
		return 0;
	}
	h = stage(f->pfx, buf + off, 10);
	fc = h[0] | h[1] << 8;
	if ((fc & 0x44ff) != 0x4088) {
		f->why = REJ_FC;
		return 0;
	}
	if (h[22] & 15) {
		f->why = REJ_FRAG;
		return 0;
	}
	/* WD5 carries the address CAM hit of long WDs. */
	if ((wd & WFO_RXWD0_LONG) && (*(u32 *)(buf + 24) & BIT(28))) {
		macid = buf[26];
	} else {
		for (id = 1; id < 128; id++)
			if ((tbl(ul, WFO_UL_PEER_CONFIG)[id] & WFO_UL_CFG_ADMIT) &&
			    addr_match(h + 10, tbl(tx, WFO_TX_PEER_ADDR + id * 8))) {
				macid = id;
				break;
			}
	}
	if (macid >= 128) {
		f->why = REJ_STATION;
		return 0;
	}
	if (!*vtbl(tx, WFO_TX_PEER_ROUTE + macid * 4)) {
		f->why = REJ_ROUTE;
		return 0;
	}
	cfg = tbl(ul, WFO_UL_PEER_CONFIG)[macid];
	if (!(cfg & WFO_UL_CFG_ADMIT)) {
		f->why = REJ_CONFIG;
		return 0;
	}
	sta = !!(tbl(tx, WFO_TX_PEER_TMPL + macid * 32)[4] & WFO_REQ4_STA);
	if ((fc & 0x0300) != (sta ? 0x0200 : 0x0100)) {
		f->why = REJ_DIRECTION;
		return 0;
	}
	ap = tbl(tx, WFO_TX_PEER_BSSID + macid * 8);
	if (!(ap[0] | (ap[1] & 0xffff)) || !addr_match(h + 4, ap) ||
	    !addr_match(h + 10, tbl(tx, WFO_TX_PEER_ADDR + macid * 8))) {
		f->why = REJ_ADDRESS;
		return 0;
	}
	hdr = (fc & 0x80 ? 26 : 24) + (fc & 0x8000 ? 4 : 0);
	/* PS changes and U-APSD triggers of a client need mac80211. */
	sleeping = !!(fc & BIT(12));
	cfg_ps = !!*tbl(tx, WFO_TX_PEER_PS + macid * 16);
	if (!sta && (sleeping != cfg_ps ||
		     (sleeping && (WFO_GET(WFO_UL_CFG_TRIGGER_TIDS, cfg) & BIT(h[24] & 15))))) {
		mb[WFO_RXM_UL_PS]++;
		return 0;
	}
	if (h[hdr + 3] != (0x20 | (cfg & WFO_UL_CFG_KEYID) << 6)) {
		f->why = REJ_KEYID;
		return 0;
	}
	if (len < hdr + 28) {
		f->why = REJ_SHORT;
		return 0;
	}
	f->wire = buf + off;
	f->len = len;
	f->macid = macid;
	return hdr;
}

/*
 * Move a 12-byte DA/SA pair into place in uncached payload memory without
 * split stores. The source words are all read first, so the move may
 * overlap.
 */
static inline __attribute__((always_inline)) void
eth_addrs(u8 *dst, const u32 *src)
{
	u32 a = src[0], b = src[1], c = src[2];

	if (!((u32)dst & 3)) {
		((u32 *)dst)[0] = a;
		((u32 *)dst)[1] = b;
		((u32 *)dst)[2] = c;
	} else if (!((u32)dst & 1)) {
		*(u16 *)dst = a;
		*(u32 *)(dst + 2) = a >> 16 | b << 16;
		*(u32 *)(dst + 6) = b >> 16 | c << 16;
		*(u16 *)(dst + 10) = c >> 16;
	} else {
		put_u32(dst, a);
		put_u32(dst + 4, b);
		put_u32(dst + 8, c);
	}
}

/*
 * Fill of the fullest host CPU EPP ring. A ring that reads empty while
 * its status bit is set is either full or was drained in between; read
 * it again to tell.
 */
static u32 __hi epp_peak(void)
{
	u32 peak = 0, bits = *ni_reg(NI_EPP_STATUS), q, rd, wr, rd2, wr2, n;

#pragma clang loop unroll(disable)
	for (q = 0; bits; q++, bits >>= 1) {
		if (!(bits & 1))
			continue;
		rd = *ni_reg(NI_EPP_RDPTR + q * 4);
		wr = *ni_reg(NI_EPP_WRPTR + q * 4);
		n = ((wr - rd) & (WFO_NI_EPP_BYTES - 1)) / 8;
		if (!n && (*ni_reg(NI_EPP_STATUS) & BIT(q))) {
			rd2 = *ni_reg(NI_EPP_RDPTR + q * 4);
			wr2 = *ni_reg(NI_EPP_WRPTR + q * 4);
			n = ((wr2 - rd2) & (WFO_NI_EPP_BYTES - 1)) / 8;
			if (!n && rd2 == rd && wr2 == wr &&
			    (*ni_reg(NI_EPP_STATUS) & BIT(q)))
				n = WFO_NI_EPP_BYTES / 8;
		}
		if (n > peak)
			peak = n;
	}
	return peak;
}

static inline u32 vp_pending(u32 wr, u32 rd)
{
	return (wr - rd) & VP_MASK;
}

/* Collect VP completions and test the EPP gate again. */
static u32 __hi epp_retry(volatile u32 *mb, u32 wr, u32 frames)
{
	volatile u32 *vp = (volatile u32 *)mb[WFO_RXM_VP_REG];
	u32 rd = mb[WFO_RXM_VP_READ], done = (vp[VP_READ / 4] - rd) & VP_MASK;

	if (!done)
		return 0;
	rd += done;
	mb[WFO_RXM_VP_READ] = rd;
	return epp_peak() + vp_pending(wr, rd) + frames <= WFO_NI_EPP_GATE;
}

/* Publish a TID's PN/SN and counters under the odd/even guard word. */
static void __hi ul_publish(volatile u32 *mb, struct ul_batch *b)
{
	volatile u32 *st = b->state;
	u32 guard, before, after;

	if (!st)
		return;
	guard = st[WFO_UL_GUARD] + 1;
	before = st[WFO_UL_FRAMES];
	after = before + b->mpdus;
	st[WFO_UL_GUARD] = guard;
	sync();
	st[WFO_UL_PN_LOW] = b->pn_lo;
	st[WFO_UL_PN_HIGH] = b->pn_hi;
	st[WFO_UL_SN] = WFO_UL_SN_VALID | b->next;
	st[WFO_UL_FRAMES] = after;
	st[WFO_UL_BYTES] += b->rx_bytes;
	st[WFO_UL_MSDUS] += b->msdus;
	*b->rate = b->wd1;
	sync();
	st[WFO_UL_GUARD] = guard + 1;
	mb[WFO_RXM_UL_MSDUS] += b->msdus;
	mb[WFO_RXM_UL_NI_BYTES] += b->ni_bytes;
	/* Let the host refresh its station counters every 1024 frames. */
	if ((before ^ after) & ~1023U)
		raise_event(mb);
	b->state = 0;
}

/* Plan the Ethernet frames of an A-MSDU; returns their count or 0. */
static u32 plan_amsdu(volatile u32 *mb, u8 *buf, const u8 *h, u8 *body,
		      u32 left, u32 sta, u32 room, struct plan *p)
{
	u32 pfx[9], off = 0, n = 0, len;
	u8 *sub;

	while (off < left) {
		if (left - off < 14)
			goto bad;
		if (n == room) {
			mb[WFO_RXM_UL_NI_BUSY]++;
			return room == MAX_PLAN ? 0 : NI_BUSY;
		}
		sub = stage(pfx, body + off, 9);
		len = sub[12] << 8 | sub[13];
		if (len < 36 || len + 6 > 2048 || len > left - off - 14 ||
		    (sub[0] & 1) || !tcp_udp(sub + 14))
			goto bad;
		/* A STA receives from behind the AP, but only for itself. */
		if (sta ? !mac_equal(sub, h + 4) : !mac_equal(sub + 6, h + 10))
			goto bad;
		p[n].addr[0] = get_u32(sub);
		p[n].addr[1] = get_u32(sub + 4);
		p[n].addr[2] = get_u32(sub + 8);
		p[n].range = (u32)(body + off + 8 - buf) | (len + 6) << 16;
		n++;
		off += len + 14;
		if (off != left)
			off = (off + 3) & ~3U;
	}
	if (off == left)
		return n;
bad:
	reject(mb, REJ_AMSDU);
	return 0;
}

/*
 * Forward one MPDU to the NI virtual port. Returns the work status
 * (NI_PENDING with the VP sequence), ARM_DONE for a dropped duplicate,
 * NI_BUSY to retry later, or 0 for the host. An out-of-order MPDU that is
 * otherwise acceptable sets @hole and goes to reorder.
 */
static u32 __hi ul_forward(volatile u32 *mb, u8 *buf, u32 dma, u32 *hole,
			   struct ul_batch *b)
{
	u8 *ul = kseg1(mb[WFO_RXM_UL_STATE_DMA]);
	u32 tid, amsdu, seq, sta, pn_lo, pn_hi, pend, ba, expect, ooo, last_hi;
	u32 replay, order, wr, rd, rel, room, left, frames, cfg, ring, total, n, len;
	struct plan p[MAX_PLAN];
	struct rx_frame f;
	volatile u32 *st;
	u32 *desc;
	u8 *h, *iv, *body, *eth;
	u32 hdr, pfx[5];

	if (!mb[WFO_RXM_VP_REG] || !mb[WFO_RXM_UL_ENABLE])
		return 0;
	/* With FE off the host owns TCP/UDP as well; keep the MPDU intact. */
	if (!fe_enabled())
		return 0;
	f.why = REJ_NONE;
	hdr = rx_classify(mb, buf, &f);
	if (!hdr) {
		if (f.why != REJ_NONE) {
			mb[WFO_RXM_UL_FAIL]++;
			reject(mb, f.why);
		}
		return 0;
	}
	h = (u8 *)f.pfx + ((u32)f.wire & 3);
	sta = !!(h[1] & 2);
	tid = h[24] & 15;
	amsdu = h[24] & 0x80;
	seq = frame_seq(h);
	st = (volatile u32 *)(ul + (f.macid * WFO_UL_TIDS + tid) * WFO_UL_TID_BYTES);
	iv = h + hdr;
	body = f.wire + hdr + 8;
	pn_lo = iv[0] | iv[1] << 8 | iv[4] << 16 | (u32)iv[5] << 24;
	pn_hi = iv[6] | iv[7] << 8;
	pend = b->state == st;
	ba = pend ? WFO_UL_SN_VALID | b->next : st[WFO_UL_SN];
	if (!(ba & WFO_UL_SN_VALID)) {
		mb[WFO_RXM_UL_NO_BA]++;
		return 0;
	}
	expect = ba & 4095;
	ooo = expect != seq;
	last_hi = pend ? b->pn_hi : st[WFO_UL_PN_HIGH];
	replay = pn_hi < last_hi ||
		 (pn_hi == last_hi && pn_lo <= (pend ? b->pn_lo : st[WFO_UL_PN_LOW]));
	order = (f.macid * WFO_UL_TIDS + tid) << 12 | expect;
	if (ooo) {
		/* Reorder already vetted this head; retry without counting. */
		if (tbl(ctx_mem(mb), WFO_RX_REORDER_SEARCH)[0] ==
		    (KEY_VALID | mb[WFO_RXM_WORK_PROCESS] << 24 | order)) {
			*hole = order;
			return 0;
		}
		mb[WFO_RXM_UL_OOO]++;
		/* A retry behind the window with an old PN is a duplicate. */
		if ((h[1] & 8) && ((seq - expect) & 4095) >= 2048 && replay)
			return WFO_WORK_ARM_DONE;
		if (((seq - expect) & 4095) >= st[WFO_UL_BA_WINDOW])
			return 0;
	}
	if (replay) {
		mb[WFO_RXM_UL_REPLAY]++;
		return 0;
	}
	/*
	 * The NI holds two consumed descriptors and wants more than two free
	 * before each submission; its read pointer alone does not free them.
	 */
	wr = mb[WFO_RXM_VP_WRITE];
	rd = mb[WFO_RXM_VP_READ];
	rel = mb[WFO_RXM_VP_RELEASED];
	if (rd - rel > 2)
		mb[WFO_RXM_VP_RELEASED] = rel = rd - 2;
	room = (rel - wr - 1) & VP_MASK;
	if (room <= 2) {
		mb[WFO_RXM_UL_NI_BUSY]++;
		return NI_BUSY;
	}
	room -= 2;
	if (room > MAX_PLAN)
		room = MAX_PLAN;
	left = f.len - hdr - 20;
	if (amsdu) {
		frames = plan_amsdu(mb, buf, h, body, left, sta, room, p);
		if (!frames || frames == NI_BUSY)
			return frames;
	} else {
		/* LLC + IPv4 + UDP is 36 bytes: a 42-byte Ethernet frame. */
		const u8 *da = h + (sta ? 4 : 16);

		if (left < 36 || left + 6 > 2048 || (da[0] & 1) ||
		    !tcp_udp(stage(pfx, body, 5))) {
			reject(mb, REJ_PROTO);
			return 0;
		}
		copy_bytes((u8 *)p[0].addr, da, 6);
		copy_bytes((u8 *)p[0].addr + 6, h + (sta ? 16 : 10), 6);
		p[0].range = (u32)(body - 6 - buf) | (left + 6) << 16;
		frames = 1;
	}
	/* The host must see the exception before later TIDs move on. */
	if (ooo) {
		*hole = order;
		return 0;
	}
	if (epp_peak() + vp_pending(wr, rd) + frames > WFO_NI_EPP_GATE &&
	    !epp_retry(mb, wr, frames)) {
		reject(mb, REJ_EPP);
		return NI_BUSY;
	}
	/* Commit only once every subframe and the NI room are known good. */
	cfg = tbl(ul, WFO_UL_PEER_CONFIG)[f.macid];
	ring = mb[WFO_RXM_UL_RING_DMA];
	total = 0;
	for (n = 0; n < frames; n++) {
		len = p[n].range >> 16;
		eth = buf + (p[n].range & 0xffff);
		eth_addrs(eth, p[n].addr);
		/* The NI maps the real length; padding would hit the next subframe. */
		desc = kseg1(ring + ((wr + n) & VP_MASK) * 8);
		desc[0] = dma + (u32)(eth - buf);
		desc[1] = VP_DESC_OWN | len << 8 | WFO_GET(WFO_UL_CFG_WIFI_ID, cfg) << 1;
		total += len;
	}
	if (!pend) {
		ul_publish(mb, b);
		b->state = st;
		b->rate = (volatile u32 *)(ul + WFO_UL_PEER_RATE + f.macid * 4);
		b->mpdus = 0;
		b->msdus = 0;
		b->rx_bytes = 0;
		b->ni_bytes = 0;
	}
	b->next = (seq + 1) & 4095;
	b->pn_lo = pn_lo;
	b->pn_hi = pn_hi;
	b->wd1 = *(u32 *)(buf + 8);
	b->mpdus++;
	b->msdus += frames;
	b->rx_bytes += f.len - 4;
	b->ni_bytes += total;
	tbl(ctx_mem(mb), WFO_RX_PEER_BYTES)[f.macid] += f.len - 4;
	if (amsdu)
		mb[WFO_RXM_UL_AMSDU]++;
	/* The doorbell rings after the batch publishes the PN/SN. */
	mb[WFO_RXM_VP_WRITE] = wr + frames;
	return WFO_WORK_NI_PENDING | ((wr + frames) & WFO_WORK_NI_SEQ);
}

/*
 * Whether a frame the host handles may change receive state (PN/SN, PS),
 * so that later data must wait for the host. Reports, foreign unicast,
 * beacons and probes, and BAR/PS-Poll/RTS/CTS-style control do not.
 */
static u32 __hi __attribute__((minsize)) needs_barrier(const u8 *buf, u32 wd)
{
	u32 type = WFO_GET(WFO_RXWD0_TYPE, wd), crypto, off, len, fc;

	if (type)
		return !(BIT(type) & (BIT(1) | BIT(8) | BIT(10)));
	crypto = *(u32 *)(buf + 16);
	if (crypto & BIT(9))
		return 0;
	off = rx_body_offset(wd);
	len = wd & WFO_RXWD0_LEN;
	if (len >= 10 && !(crypto & BIT(0)) && !(buf[off + 4] & 1))
		return 0;
	fc = buf[off] & 0xfc;
	if ((fc == 0x80 || fc == 0x40 || fc == 0x50) && len >= 24 &&
	    !(buf[off + 1] & 0x47) && !(buf[off + 22] & 15))
		return 0;
	return fc != 0xb4 && fc != 0xc4 && fc != 0xd4 && fc != 0x94;
}

/*
 * The head MPDU at @rd is ahead of its BA window. Scan later work for the
 * missing MPDU, forwarding frames of other TIDs on the way. Returns 1 to
 * keep the head (retry next turn), 0 to give it to the host. A short wait
 * covers air retries before the TID is left to mac80211's reorder.
 */
static inline __attribute__((always_inline)) u32
reorder(volatile u32 *mb, u8 *mem, u32 rd, u32 order, struct ul_batch *b,
	const u32 *bufs)
{
	u32 wr = mb[WFO_RXM_WORK_WRITE], *search = tbl(mem, WFO_RX_REORDER_SEARCH);
	u32 key = KEY_VALID | rd << 24 | order, scan, n, hint, item, dma, wd;
	u32 same, seq, unused, owner, waited, hold, *st;
	volatile u32 *bar = (volatile u32 *)mb[WFO_MB_BAR];
	struct rx_frame f;
	u8 *buf, *h;

	if (search[0] != key) {
		search[2] = bar[PCIE_TSF_LOW / 4];
		mb[WFO_RXM_REORDER + WFO_REORDER_HOLES]++;
	}
	scan = search[0] == key ? search[1] : (rd + 1) & RING_MASK;
	search[0] = key;
	sync();
	for (n = 0; scan != wr && n < REORDER_SCAN; scan = (scan + 1) & RING_MASK, n++) {
		st = work_status(mem) + scan;
		hint = *st;
		if ((hint & WFO_WORK_NI_PENDING) || hint == WFO_WORK_ARM_DONE)
			continue;
		/* Skip what this head's scan already saw for its own TID. */
		if (hint && hint >> 23 == rd && !((hint ^ order) & 0x7ff000) &&
		    (hint & 4095) != (order & 4095))
			continue;
		item = work_ids(mem)[scan];
		dma = bufs[item & ~WFO_WORK_ID_OLD];
		buf = kseg1(dma);
		wd = *(u32 *)(buf + 4);
		if (!needs_barrier(buf, wd))
			continue;
		if (!rx_classify(mb, buf, &f)) {
			mb[WFO_RXM_REORDER + WFO_REORDER_ABORT]++;
			return 0;
		}
		h = (u8 *)f.pfx + ((u32)f.wire & 3);
		same = f.macid == order >> 16 && (h[24] & 15) == ((order >> 12) & 15);
		seq = frame_seq(h);
		if (same && seq != (order & 4095)) {
			*st = rd << 23 | f.macid << 16 | (h[24] & 15) << 12 | seq;
			continue;
		}
		unused = 0;
		owner = ul_forward(mb, buf, dma, &unused, b);
		if (owner == NI_BUSY) {
			search[1] = scan;
			return 1;
		}
		if (!owner) {
			mb[WFO_RXM_REORDER + WFO_REORDER_ABORT]++;
			return 0;
		}
		*st = owner;
		mb[WFO_RXM_LOOKAHEAD]++;
		if (same) {
			waited = bar[PCIE_TSF_LOW / 4] - search[2];
			mb[WFO_RXM_REORDER + WFO_REORDER_FILLED]++;
			mb[WFO_RXM_REORDER + WFO_REORDER_WAIT_1MS + (waited >= 1000) +
			   (waited >= 4000) + (waited >= 16000)]++;
			return 1;
		}
		mb[WFO_RXM_CROSS_TID]++;
	}
	search[1] = scan;
	if (scan != wr)
		return 1;
	/* Capture may not have seen the latest RXQ batch yet; look again. */
	if (((wr + 1) & RING_MASK) != mb[WFO_RXM_WORK_READ] &&
	    wr == mb[WFO_RXM_WORK_WRITE] && mb[WFO_RXM_RXQ_CONS] == mb[WFO_RXM_HW_PROD])
		mb[WFO_RXM_HW_PROD] = PCIE_IDX_HW(bar[PCIE_RXQ_IDX / 4]);
	/*
	 * Hold while capture has more to deliver or the wait is short; a full
	 * work ring must fall back so the host can free its head. 2.4 GHz
	 * retries take longer than 5 GHz ones.
	 */
	hold = ((wr + 1) & RING_MASK) != mb[WFO_RXM_WORK_READ] &&
	       (wr != mb[WFO_RXM_WORK_WRITE] ||
		mb[WFO_RXM_RXQ_CONS] != mb[WFO_RXM_HW_PROD] ||
		bar[PCIE_TSF_LOW / 4] - search[2] <
		(mb[WFO_MB_BAR] == WFO_PE_BAR_SLOT1 ? 16000 : 4000));
	if (!hold)
		mb[WFO_RXM_REORDER + WFO_REORDER_TIMEOUT]++;
	return hold;
}

static void __attribute__((noinline)) rxq_poll(volatile u32 *mb)
{
	volatile u32 *bar = (volatile u32 *)mb[WFO_MB_BAR];
	u32 rdu;

	mb[WFO_RXM_HW_PROD] = PCIE_IDX_HW(bar[PCIE_RXQ_IDX / 4]);
	rdu = bar[PCIE_ISR / 4] & (PCIE_ISR_RXQ_RDU | PCIE_ISR_RPQ_RDU);
	if (!rdu)
		return;
	mb[WFO_RXM_RDU_RXQ] += !!(rdu & PCIE_ISR_RXQ_RDU);
	mb[WFO_RXM_RDU_RPQ] += !!(rdu & PCIE_ISR_RPQ_RDU);
	bar[PCIE_ISR / 4] = rdu;
}

static void __attribute__((noinline)) reclaim(volatile u32 *mb, const u32 *bufs)
{
	u8 *mem = ctx_mem(mb);
	volatile u32 *vp;

	if (mb[WFO_RXM_VP_REG]) {
		vp = (volatile u32 *)mb[WFO_RXM_VP_REG];
		mb[WFO_RXM_VP_READ] += (vp[VP_READ / 4] - mb[WFO_RXM_VP_READ]) & VP_MASK;
	}
	tail_release(mb, mem, bufs);
	work_release(mb, mem, bufs);
}

/*
 * Move up to RX_BATCH filled RXBDs to the work ring, refilling each RXBD
 * from the idle pool. The cursors are published once at the end.
 */
static void __hi capture(volatile u32 *mb, const u32 *bufs)
{
	u8 *mem = ctx_mem(mb);
	u32 slot = mb[WFO_RXM_RXQ_CONS], wr = mb[WFO_RXM_WORK_WRITE];
	u32 rd = mb[WFO_RXM_WORK_READ], idle = mb[WFO_RXM_IDLE_COUNT];
	u32 tag = mb[WFO_RXM_RXQ_TAG], rxbd = mb[WFO_RXM_RXBD_DMA];
	u32 *map = tbl(mem, WFO_RX_SLOT_MAP), n, id, info, fresh;
	volatile u32 *bd;

	if (!mb[WFO_RXM_ADDR_DMA])
		return;
	for (n = 0; n < RX_BATCH; n++) {
		if (slot == mb[WFO_RXM_HW_PROD])
			rxq_poll(mb);
		if (((wr + 1) & RING_MASK) == rd || mb[WFO_RXM_HW_PROD] == slot)
			break;
		id = map[slot];
		info = *(volatile u32 *)kseg1(bufs[id]);
		if (WFO_GET(WFO_RXI_TAG, info) != next_tag(tag)) {
			/* Keep RDU visible even inside a sampled producer batch. */
			rxq_poll(mb);
			break;
		}
		sync();
		work_ids(mem)[wr] = id |
			(dfs_stale(&mb[WFO_MB_DFS_EPOCH_RXQ], slot) ? WFO_WORK_ID_OLD : 0);
		fresh = tbl(mem, WFO_RX_IDLE_IDS)[--idle];
		map[slot] = fresh;
		bd = kseg1(rxbd + slot * 8);
		bd[1] = bufs[fresh];
		/* Read back so the address is in DDR before PCIe gets the RXBD. */
		(void)bd[1];
		wr = (wr + 1) & RING_MASK;
		tag = next_tag(tag);
		slot = (slot + 1) & RING_MASK;
	}
	if (!n)
		return;
	sync();
	mb[WFO_RXM_IDLE_COUNT] = idle;
	mb[WFO_RXM_WORK_WRITE] = wr;
	mb[WFO_RXM_RXQ_TAG] = tag;
	mb[WFO_RXM_CAPTURED] += n;
	mb[WFO_RXM_RXQ_CONS] = slot;
}

static void __attribute__((noinline)) rxbd_kick(volatile u32 *mb)
{
	if (mb[WFO_RXM_RXBD_IDX] == mb[WFO_RXM_RXQ_CONS])
		return;
	sync();
	wr16(mb[WFO_MB_BAR] + PCIE_RXQ_IDX, mb[WFO_RXM_RXQ_CONS]);
	mb[WFO_RXM_RXBD_IDX] = mb[WFO_RXM_RXQ_CONS];
}

/* Reclaim with one completion snapshot, capture, then return the RXBDs. */
void __hi rx_capture(volatile u32 *mb, const u32 *bufs)
{
	reclaim(mb, bufs);
	capture(mb, bufs);
	rxbd_kick(mb);
}

/*
 * PPDU status for the host's PHY statistics is rate limited per peer:
 * a generic sample, an RSSI sample and a data CFO sample each at most
 * every WFO_PHYSTS_INTERVAL_US.
 */
static inline u32 physts_due(u32 last, u32 now)
{
	return !last || now - last >= WFO_PHYSTS_INTERVAL_US;
}

static inline u32 physts_admit(u32 *last, u32 now, u32 rssi, u32 cfo)
{
	if (!physts_due(last[0], now) && !(rssi && physts_due(last[1], now)) &&
	    !(cfo && physts_due(last[2], now)))
		return 0;
	last[0] = now;
	if (rssi)
		last[1] = now;
	if (cfo)
		last[2] = now;
	return 1;
}

/* Whether a PPDU status report carries an RSSI sample of a user to us. */
static inline u32 physts_rssi(const u8 *d, u32 len, u32 ppdu, u32 to_self,
			      u32 *phy_off, u32 *user)
{
	u32 w0, w1, users, off;
	const u8 *phy;

	if (!to_self || ppdu == 6 || ppdu == 9 || ppdu == 10 || len < 8)
		return 0;
	w0 = get_u32(d);
	w1 = get_u32(d + 4);
	users = w0 & 15;
	if (users > 8)
		return 0;
	off = 8 + ((users + 1) & ~1U) * 4 + (w0 & BIT(29) ? 96 : 0) +
	      ((w1 >> 16) & 255) * 8;
	if (off > len || len - off < 8)
		return 0;
	phy = d + off;
	if (!(phy[0] & BIT(7)) || phy[1] * 8 != len - off || phy[1] < 1)
		return 0;
	if (!users || (phy[0] & 31) <= 5 || (phy[0] & 31) == 8)
		return 0;
	*user = get_u32(d + 8);
	if (!(*user & BIT(0)) || !(*user & (BIT(1) | BIT(4))) ||
	    ((*user >> 8) & 255) >= 128)
		return 0;
	if (phy[1] < 3 || (phy[8] & 31) > 1 || ((phy[8] & 31) == 1 && phy[1] < 5))
		return 0;
	*phy_off = off;
	return 1;
}

/* Returns whether a PPDU status report may be dropped. */
static inline u32 physts_skip(volatile u32 *mb, u8 *mem, u8 *buf, u32 wd)
{
	u32 len = wd & WFO_RXWD0_LEN, off = rx_body_offset(wd), macid, now;
	u32 phy_off = 0, user = 0, rssi, cfo;

	/* Keep room on the ARM ring before any clock advances. */
	if (!(wd & WFO_RXWD0_MAC_INFO) ||
	    ((mb[WFO_RXM_ARM_PROD] - mb[WFO_RXM_ARM_CONS]) & RING_MASK) >= ARM_RING_SLACK)
		return 1;
	if (len < 12 || off + len > (*(u32 *)buf & WFO_RXI_LEN))
		return 1;
	macid = (buf[off] & 15) && (buf[off + 8] & 1) && buf[off + 9] < 128 ?
		buf[off + 9] : 0;
	now = *bar_reg(mb, PCIE_TSF_LOW) | 1;
	rssi = physts_rssi(buf + off, len, *(u32 *)(buf + 8) & 15,
			   !!(*(u32 *)(buf + 16) & BIT(0)), &phy_off, &user);
	cfo = rssi && (buf[off + phy_off + 8] & 31) == 1 && (user & BIT(1)) &&
	      !(user & BIT(4));
	return !physts_admit(tbl(mem, WFO_RX_PHYSTS_LAST) + macid * WFO_PHYSTS_CLOCKS,
			     now, rssi, cfo);
}

/*
 * Process the work item at WORK_PROCESS. Returns 1 when it advanced. While
 * the host handles a frame that may change receive state, data with the
 * FE enabled waits; with FE off the host takes everything in order anyway.
 */
static u32 __hi __attribute__((minsize)) work_one(volatile u32 *mb,
						  struct ul_batch *b,
						  const u32 *bufs)
{
	u8 *mem = ctx_mem(mb), *buf;
	u32 host_only = 0, rd, item, dma, wd, type, owner, hole = 0, prod, sticky;
	u32 *st;

	if (mb[WFO_RXM_ARM_BARRIER]) {
		if (mb[WFO_RXM_ARM_PROD] == mb[WFO_RXM_ARM_CONS]) {
			mb[WFO_RXM_ARM_BARRIER] = 0;
		} else {
			if (fe_enabled())
				return 0;
			host_only = 1;
		}
	}
	rd = mb[WFO_RXM_WORK_PROCESS];
	if (rd == mb[WFO_RXM_WORK_WRITE])
		return 0;
	sync();
	st = work_status(mem) + rd;
	/* Reorder lookahead may have finished this one already. */
	owner = *st;
	if ((owner & WFO_WORK_NI_PENDING) || owner == WFO_WORK_ARM_DONE)
		goto advance;
	item = work_ids(mem)[rd];
	dma = bufs[item & ~WFO_WORK_ID_OLD];
	buf = kseg1(dma);
	wd = *(u32 *)(buf + 4);
	type = WFO_GET(WFO_RXWD0_TYPE, wd);
	if ((item & WFO_WORK_ID_OLD) && type == WFO_RX_TYPE_DFS)
		owner = WFO_WORK_ARM_DONE;
	else if (type == WFO_RX_TYPE_PPDU && !host_only && mb[WFO_RXM_VP_REG] &&
		 mb[WFO_RXM_UL_ENABLE] && physts_skip(mb, mem, buf, wd))
		owner = WFO_WORK_ARM_DONE;
	else if (host_only || type)
		owner = 0;
	else
		owner = ul_forward(mb, buf, dma, &hole, b);
	/* Keep the head on NI congestion rather than pushing it to the host. */
	if (owner == NI_BUSY)
		return 0;
	if (hole && reorder(mb, mem, rd, hole, b, bufs))
		return 0;
	*st = owner;
	if (!owner) {
		prod = mb[WFO_RXM_ARM_PROD];
		if (((prod + 1) & RING_MASK) == mb[WFO_RXM_ARM_CONS])
			return 0;
		/* The host syncs PN/SN from the batch before it dispatches. */
		ul_publish(mb, b);
		sticky = needs_barrier(buf, wd);
		tbl(mem, WFO_RX_ARM_RING)[prod] = rd;
		sync();
		mb[WFO_RXM_ARM_PROD] = (prod + 1) & RING_MASK;
		if (sticky)
			mb[WFO_RXM_ARM_BARRIER] = 1;
		if (prod == mb[WFO_RXM_ARM_CONS])
			raise_event(mb);
	}
advance:
	tbl(mem, WFO_RX_REORDER_SEARCH)[0] = 0;
	sync();
	mb[WFO_RXM_WORK_PROCESS] = (rd + 1) & RING_MASK;
	return 1;
}

/* Process up to RX_BATCH work items, then ring the VP doorbell once. */
void __hi rx_process(volatile u32 *mb, const u32 *bufs)
{
	volatile u32 *vp;
	struct ul_batch b;
	u32 submitted, n;

	if (mb[WFO_RXM_WORK_PROCESS] == mb[WFO_RXM_WORK_WRITE])
		return;
	b.state = 0;
	submitted = mb[WFO_RXM_VP_WRITE];
#pragma clang loop unroll(disable)
	for (n = 0; n < RX_BATCH; n++)
		if (!work_one(mb, &b, bufs))
			break;
	ul_publish(mb, &b);
	if (submitted == mb[WFO_RXM_VP_WRITE])
		return;
	vp = (volatile u32 *)mb[WFO_RXM_VP_REG];
	sync();
	vp[VP_WRITE / 4] = mb[WFO_RXM_VP_WRITE] & VP_MASK;
	vp[VP_DOORBELL / 4] = 1;
}
