// SPDX-License-Identifier: GPL-2.0-only
/*
 * PE1 transmit path: builds a WD page for each staged request, assigns it
 * a WP tag, publishes it on the TXBD ring and consumes the release
 * reports (RPQ) that return the tags.
 */
#include "pe.h"

#define TXBD_BUF_ADDR_LEN	0x3fff
#define TXBD_LS			BIT(30)
#define DMA_SEG_MAX		2047
#define WD_LONG_BYTES		64
#define WD_SHORT_BYTES		40
#define WP_VALID		0x8000
#define WP_NO_ACK		BIT(14)
#define RPQ_ENTRIES		256
#define REPORT_RING_NONE	6

#define REQ4_MACID(f)		WFO_GET(WFO_REQ4_MACID, f)

static const u16 txbd_idx_reg[WFO_TX_RINGS] = {
	0x1058, 0x105c, 0x1060, 0x1064, 0x1078, 0x107c
};

/* WD DMA channel and report queue select of each host ring */
static const u8 ring_dma_ch[WFO_TX_RINGS] = { 0, 1, 2, 3, 8, 9 };

u32 txbd_hw_idx(volatile struct wfo_tx_mbox *mb, u32 ring)
{
	return (*bar_reg(mb, txbd_idx_reg[ring]) >> 16) & (WFO_TX_ENTRIES - 1);
}

/* One six-byte WP address entry: length, last flag, DMA address. */
static void wp_addr(u8 *e, u32 dma, u32 len, u32 last)
{
	e[0] = len;
	e[1] = len >> 8 | last << 7;
	put_u32(e + 2, dma);
}

static inline void wd_word(u8 *wd, u32 off, u32 v)
{
	*(u32 *)(wd + off) = v;
}

static inline u32 *wp_map(u8 *mem, u32 ring, u32 tag)
{
	return tbl(mem, WFO_TX_WP_TAG_MAP + (ring * WFO_TX_WP_TAG_STRIDE + tag) * 4);
}

static inline u32 tag_next(u32 tag)
{
	return tag + 1 == WFO_TX_WP_TAGS ? 1 : tag + 1;
}

/*
 * Ring 0 hands out tags from a FIFO free list. The other rings use a
 * cursor over the tag map and take the next free tag after it.
 */
u32 wp_available(u8 *mem, u32 ring)
{
	u32 *st = tbl(mem, WFO_TX_OWNER_STATE);
	u32 start, tag;

	if (!ring)
		return (st[WFO_OWN_WP_READ] + 1) % WFO_TX_WP_TAGS != st[WFO_OWN_WP_WRITE];
	start = tag = st[WFO_OWN_TAG_CURSOR + ring];
	do {
		if (!*wp_map(mem, ring, tag)) {
			st[WFO_OWN_TAG_CURSOR + ring] = tag;
			return 1;
		}
		tag = tag_next(tag);
	} while (tag != start);
	return 0;
}

static u32 wp_take(u8 *mem, u32 ring, u32 id)
{
	u32 *st = tbl(mem, WFO_TX_OWNER_STATE);
	u16 *fifo = (u16 *)(mem + WFO_TX_WP_FREE);
	u32 tag;

	if (ring) {
		tag = st[WFO_OWN_TAG_CURSOR + ring];
		*wp_map(mem, ring, tag) = id + 1;
		st[WFO_OWN_TAG_CURSOR + ring] = tag_next(tag);
	} else {
		tag = fifo[st[WFO_OWN_WP_READ]];
		*wp_map(mem, 0, tag) = id + 1;
		st[WFO_OWN_WP_READ] = (st[WFO_OWN_WP_READ] + 1) % WFO_TX_WP_TAGS;
	}
	if (is_ni_id(id))
		tbl(cached(mem), WFO_TX_NI_COOKIES)[id - WFO_TX_NI_ID_BASE] = ring << 12 | tag;
	return tag;
}

void wp_release(u8 *mem, u32 cookie)
{
	u32 ring = cookie >> 12, tag = cookie & 4095;
	u32 *st = tbl(mem, WFO_TX_OWNER_STATE);

	*wp_map(mem, ring, tag) = 0;
	if (ring)
		return;
	((u16 *)(mem + WFO_TX_WP_FREE))[st[WFO_OWN_WP_WRITE]] = tag;
	st[WFO_OWN_WP_WRITE] = (st[WFO_OWN_WP_WRITE] + 1) % WFO_TX_WP_TAGS;
}

static u32 report_ring(u32 rpt)
{
	u32 qsel = WFO_GET(WFO_RPT_QSEL, rpt);

	if (qsel < 8)
		return qsel & 3;
	if (qsel == 0x12)
		return 4;
	if (qsel == 0x11)
		return 5;
	return REPORT_RING_NONE;
}

/* Owner id of a report's WP tag, ~0 when the tag is not ours. */
static u32 report_owner(u8 *mem, u32 rpt)
{
	u32 ring = report_ring(rpt), tag = WFO_GET(WFO_RPT_ID, rpt);

	if (ring == REPORT_RING_NONE || tag == WFO_TX_WP_TAGS)
		return ~0U;
	return *wp_map(mem, ring, tag) - 1;
}

static inline u32 report_cookie(u32 rpt)
{
	return report_ring(rpt) << 12 | WFO_GET(WFO_RPT_ID, rpt);
}

/* Record a rejected report; the sequence word is written last. */
static void rpq_fault(u8 *mem, u32 why, u32 info, u32 wd, u32 rpt,
			   u32 chain, u32 details, u32 cons)
{
	volatile u32 *trace = vtbl(mem, WFO_TX_RPQ_FAULT_TRACE);
	u32 seq = trace[0] + 1;
	volatile u32 *e = trace + 1 +
		((seq - 1) & (WFO_RPQ_FAULT_SLOTS - 1)) * WFO_RPQ_FAULT_WORDS;

	e[0] = 0;
	sync();
	e[1] = why;
	e[2] = info;
	e[3] = wd;
	e[4] = rpt;
	e[5] = chain;
	e[6] = details;
	e[7] = cons;
	sync();
	e[0] = seq;
	sync();
	trace[0] = seq;
}

static inline volatile u32 *ni_owner(u8 *mem, u32 slot)
{
	return vtbl(mem, WFO_TX_NI_OWNERS + slot * 8);
}

/*
 * A full forward ring holds the entry unless it is a pure NI report whose
 * frames need no forwarding, i.e. none of them completes a PS grant.
 */
static u32 rpq_must_wait(u8 *mem, const u8 *rpts, u32 len)
{
	u32 i, rpt, id, details;
	volatile u32 *own;

	for (i = 0; i + 4 <= len; i += 4) {
		rpt = get_u32(rpts + i);
		id = report_owner(mem, rpt);
		if (!is_ni_id(id))
			return 1;
		own = ni_owner(mem, id - WFO_TX_NI_ID_BASE);
		details = own[1];
		if (own[0] && !(details & WFO_OWN_DONE) &&
		    WFO_GET(WFO_OWN_MACID, details) == (rpt & WFO_RPT_MACID) &&
		    (details & WFO_OWN_PS))
			return 1;
	}
	return 0;
}

static void rpq_forward_word(u8 *out, const u8 *in, u32 hdr, u32 *fwd,
			     u32 rpt, u32 id)
{
	if (!*fwd)
		copy_bytes(out, in, hdr);
	put_u32(out + hdr + *fwd, (rpt & ~WFO_RPT_ID) | id << 16);
	*fwd += 4;
}

/*
 * Consume one RPQ entry. TX reports release WP tags; reports of host
 * frames, PS grant completions and every other entry type are forwarded
 * to the host ring. NI frames complete into the recycle queue.
 */
void __attribute__((noinline)) tx_report(volatile struct wfo_tx_mbox *mb, u8 *mem)
{
	volatile u32 *bar, *buf, *own;
	u32 cons, prod, info, tag, wd, type, len, hdr, size, fwd = 0;
	u32 done, reports = 0, failures = 0, cstart, cw, stale;
	u32 i, rpt, id, status, slot, details, gen, macid;
	volatile u32 *rec;
	u8 *out;

	if (!mb->rpq_dma)
		return;
	bar = (volatile u32 *)mb->bar;
	cons = mb->rpq_cons;
	prod = mb->fwd_prod;
	buf = kseg1(mb->rpq_dma + cons * WFO_RPQ_BUFFER_BYTES);
	info = buf[0];
	tag = next_tag(mb->rpq_tag);
	if (WFO_GET(WFO_RXI_TAG, info) != tag)
		return;
	if (PCIE_IDX_HW(bar[PCIE_RPQ_IDX / 4]) == cons)
		return;
	sync();
	wd = buf[1];
	type = WFO_GET(WFO_RXWD0_TYPE, wd);
	len = wd & WFO_RXWD0_LEN;
	hdr = rx_body_offset(wd);
	size = info & WFO_RXI_LEN;
	done = mb->ni_reported;
	cstart = cw = mb->ni_compl_write;
	stale = dfs_stale(&mb->dfs_epoch[1], cons);
	out = kseg1(mb->fwd_dma + prod * WFO_RPQ_BUFFER_BYTES);

	if ((info & WFO_RXI_VALID) != WFO_RXI_VALID || size > WFO_RPQ_BUFFER_BYTES ||
	    hdr > size || len > size - hdr) {
		rpq_fault(mem, 1, info, wd, 0, 0, 0, cons);
		mb->rpq_faults++;
		goto consume;
	}
	if (((prod + 1) & (RPQ_ENTRIES - 1)) == mb->fwd_cons &&
	    !(type == WFO_RX_TYPE_DFS && stale)) {
		if (type != WFO_RX_TYPE_TX_REPORT ||
		    rpq_must_wait(mem, (const u8 *)buf + hdr, len))
			return;
	}
	if (type == WFO_RX_TYPE_DFS && stale) {
		/* radar report of the previous channel: drop it */
	} else if (type != WFO_RX_TYPE_TX_REPORT) {
		copy_bytes(out, (const u8 *)buf, size);
		fwd = len;
	} else {
		for (i = 0; i + 4 <= len; i += 4) {
			rpt = get_u32((const u8 *)buf + hdr + i);
			id = report_owner(mem, rpt);
			status = WFO_GET(WFO_RPT_STATUS, rpt);
			if (id == ~0U) {
				rpq_fault(mem, 2, info, wd, rpt, 0, 0, cons);
				mb->rpq_faults++;
				continue;
			}
			if (!is_ni_id(id)) {
				rpq_forward_word(out, (const u8 *)buf, hdr, &fwd, rpt, id);
				wp_release(mem, report_cookie(rpt));
				continue;
			}
			slot = id - WFO_TX_NI_ID_BASE;
			own = ni_owner(mem, slot);
			details = own[1];
			macid = rpt & WFO_RPT_MACID;
			if (!own[0] || (details & WFO_OWN_DONE) ||
			    WFO_GET(WFO_OWN_MACID, details) != macid) {
				rpq_fault(mem, 2, info, wd, rpt, own[0], details, cons);
				mb->rpq_faults++;
				continue;
			}
			if (details & WFO_OWN_PS) {
				gen = tbl(mem, WFO_TX_NI_GENERATIONS)[slot];
				/* A late report must not complete a newer grant. */
				if (gen == vtbl(mem, WFO_TX_PEER_PS + macid * 16)[WFO_PS_GRANT]) {
					rec = vtbl(mem, WFO_TX_PS_DONE + macid * 8);
					rec[0] = gen;
					sync();
					rec[1]++;
				}
				rpq_forward_word(out, (const u8 *)buf, hdr, &fwd, rpt, id);
			}
			own[1] = details | WFO_OWN_DONE | status;
			tbl(mem, WFO_TX_NI_COMPLETIONS)[cw] = slot;
			cw = (cw + 1) & WFO_NI_COMPLETION_MASK;
			reports++;
			failures += status || (rpt & WFO_RPT_POLLUTED);
		}
	}
	if (fwd) {
		wd_word(out, 4, (wd & ~WFO_RXWD0_LEN) | fwd);
		sync();
		mb->fwd_prod = (prod + 1) & (RPQ_ENTRIES - 1);
		if (prod == mb->fwd_cons)
			raise_event(mb);
	}
consume:
	if (cw != cstart) {
		mb->ni_reported = done + reports;
		if (failures)
			mb->ni_failed += failures;
		/* Completed owners must be visible before the recycler runs. */
		sync();
		mb->ni_compl_write = cw;
	}
	buf[0] = 0;
	mb->rpq_cons = (cons + 1) & (RPQ_ENTRIES - 1);
	mb->rpq_tag = tag;
	sync();
	wr16((u32)bar + PCIE_RPQ_IDX, mb->rpq_cons);
	bar[PCIE_ISR / 4] = PCIE_ISR_RPQ;
	/* Someone waits for NI completions; wake them even while TX runs. */
	if (mb->waiters && mb->ni_reported != done)
		raise_event(mb);
}

static inline u32 next_seq(u8 *mem, u32 flags)
{
	u32 *seq = tbl(mem, WFO_TX_SEQ) + REQ4_MACID(flags) * 8 + (flags & WFO_REQ4_TID);
	u32 cur = *seq;

	*seq = (cur + 1) & WFO_REQ4_SEQ;
	return cur;
}

/* Our own address towards a peer: its BSSID entry, else the radio's. */
static inline void local_addr(volatile struct wfo_tx_mbox *mb, u8 *mem, u32 macid, u32 a[2])
{
	const u32 *p = tbl(mem, WFO_TX_PEER_BSSID + macid * 8);

	a[0] = p[0];
	a[1] = p[1];
	if (!(a[0] | (a[1] & 0xffff))) {
		a[0] = mb->ap_addr[0];
		a[1] = mb->ap_addr[1];
	}
}

static inline void llc_snap(u8 *p, const u8 *type)
{
	p[0] = 0xaa;
	p[1] = 0xaa;
	p[2] = 0x03;
	p[3] = 0;
	p[4] = 0;
	p[5] = 0;
	p[6] = type[0];
	p[7] = type[1];
}

/*
 * Build the 802.11 header of an NI frame directly in front of its payload
 * in the NI buffer, and the WP address entries of each A-MSDU subframe.
 * The words are assembled with addresses read straight from the frame.
 */
static u32 ni_frame(volatile struct wfo_tx_mbox *mb, u8 *mem, const u32 *req, u8 *wd)
{
	u32 flags = req[4], macid = REQ4_MACID(flags);
	u32 frames = req[2] >> 24, hlen = REQ2_HDR(req[2]);
	u32 seq = next_seq(mem, flags);
	u32 amsdu = !!(flags & WFO_REQ4_AMSDU), sta = !!(flags & WFO_REQ4_STA);
	u32 a4 = !!(flags & WFO_REQ4_4ADDR);
	const u32 *eth = kseg1(req[8] - (req[9] & WFO_REQ9_PREFIXED ? 8 : 0));
	const u32 *bss = tbl(mem, WFO_TX_PEER_ADDR + macid * 8);
	u32 da = eth[0], da_sa = eth[1], sa = eth[2];
	u32 ap[2], a1lo, a1hi, a3lo, a3hi, h[10], qctl, ahdr;
	u32 n, in, meta, len, dma, pad = 0, i;
	u8 *hb = (u8 *)h, *dst;

	local_addr(mb, mem, macid, ap);
	if (sta || a4) {
		a1lo = bss[0];
		a1hi = bss[1] & 0xffff;
		a3lo = amsdu ? a1lo : da;
		a3hi = amsdu ? a1hi : da_sa & 0xffff;
	} else {
		a1lo = da;
		a1hi = da_sa & 0xffff;
		a3lo = amsdu ? ap[0] : da_sa >> 16 | sa << 16;
		a3hi = amsdu ? ap[1] & 0xffff : sa >> 16;
	}
	qctl = (flags & WFO_REQ4_TID) | (flags & WFO_REQ4_EOSP ? 0x10 : 0) |
	       (amsdu ? 0x80 : 0);
	h[0] = (hlen == (a4 ? 32 : 26) ? 0x88 : 0x08) |
	       (a4 ? 0x0300 : (sta ? 0x0100 : 0x0200)) |
	       (flags & (WFO_REQ4_SW_PN | WFO_REQ4_HW_PN) ? 0x4000 : 0) |
	       (flags & WFO_REQ4_MORE_DATA ? 0x2000 : 0);
	h[1] = a1lo;
	h[2] = a1hi | ap[0] << 16;
	h[3] = ap[0] >> 16 | ap[1] << 16;
	h[4] = a3lo;
	h[5] = a3hi | seq << 20;
	if (a4) {
		h[6] = amsdu ? ap[0] : da_sa >> 16 | sa << 16;
		h[7] = (amsdu ? ap[1] & 0xffff : sa >> 16) | qctl << 16;
	} else {
		h[6] = qctl;
	}

	if (!amsdu) {
		llc_snap(hb + hlen, (const u8 *)kseg1(req[8] + 12));
		dma = req[8] + 14 - hlen - 8;
		copy_bytes(kseg1(dma), hb, hlen + 8);
		wp_addr(wd + WD_LONG_BYTES, dma, req[2] & WFO_REQ2_LEN, 1);
		goto out;
	}
	ahdr = hlen + 8;
	for (n = 0; n < frames; n++) {
		in = req[8 + n * 2];
		meta = req[9 + n * 2];
		len = meta & 0xffff;
		dma = in - (n ? 8 + pad : ahdr);
		if (!(meta & WFO_REQ9_PREFIXED))
			amsdu_subframe_hdr(kseg1(in), len);
		dst = kseg1(dma);
		if (!n) {
			/* Keep u32 stores aligned when NI headroom is 2 mod 4 (hlen=26). */
			if (hlen & 2) {
				dst[0] = hb[0];
				dst[1] = hb[1];
				i = 2;
			} else {
				i = 0;
			}
			for (; i < hlen; i += 4)
				*(u32 *)(dst + i) = get_u32(hb + i);
		} else {
			for (i = 0; i < pad; i++)
				dst[i] = 0;
		}
		wp_addr(wd + WD_LONG_BYTES + n * 6, dma, len + (n ? 8 + pad : ahdr),
			n + 1 == frames);
		pad = (0U - len - 8) & 3;
	}
	mb->ni_amsdus++;
out:
	mb->last_hdr[0] = req[0];
	mb->last_hdr[1] = flags;
	mb->last_hdr[2] = req[2];
	mb->last_hdr[3] = req[8];
	return seq;
}

/*
 * Build the 802.11 header of a host frame that arrived as Ethernet. The
 * header buffer of the request holds the Ethernet header on entry and
 * receives the 802.11 header and LLC once the WD is complete.
 */
static u32 encap_hdr(volatile struct wfo_tx_mbox *mb, u8 *mem, const u32 *req, u8 *hb)
{
	u32 id = req[0], flags = req[4], macid = REQ4_MACID(flags);
	u32 hlen = REQ2_HDR(req[2]);
	const u8 *src = kseg1(mb->hdr_dma + id * WFO_TX_HDR_BYTES);
	u32 eh[4], ap[2], seq, i;
	const u8 *e = (const u8 *)eh, *a = (const u8 *)ap;
	const u8 *bss = mem + WFO_TX_PEER_ADDR + macid * 8;
	u32 sta = !!(flags & WFO_REQ4_STA), a4 = !!(flags & WFO_REQ4_4ADDR);
	u32 amsdu = flags & WFO_REQ4_AMSDU, qos_len = a4 ? 32 : 26;

	eh[0] = get_u32(src);
	eh[1] = get_u32(src + 4);
	eh[2] = get_u32(src + 8);
	eh[3] = src[12] | (u32)src[13] << 8;
	local_addr(mb, mem, macid, ap);
	seq = next_seq(mem, flags);

	hb[0] = hlen == qos_len ? 0x88 : 0x08;
	hb[1] = (a4 ? 0x03 : (sta ? 0x01 : 0x02)) |
		!!(flags & (WFO_REQ4_SW_PN | WFO_REQ4_HW_PN)) << 6 |
		(flags & WFO_REQ4_MORE_DATA ? 0x20 : 0);
	hb[2] = 0;
	hb[3] = 0;
#pragma clang loop unroll(disable)
	for (i = 0; i < 6; i++) {
		hb[4 + i] = (sta || a4) ? bss[i] : e[i];
		hb[10 + i] = a[i];
		if (sta || a4)
			hb[16 + i] = amsdu ? bss[i] : e[i];
		else
			hb[16 + i] = amsdu ? a[i] : e[6 + i];
		if (a4)
			hb[24 + i] = amsdu ? a[i] : e[6 + i];
	}
	hb[22] = seq << 4;
	hb[23] = seq >> 4;
	if (hlen == qos_len) {
		hb[hlen - 2] = (flags & WFO_REQ4_TID) |
			       (flags & WFO_REQ4_EOSP ? 0x10 : 0) |
			       (amsdu ? 0x80 : 0);
		hb[hlen - 1] = 0;
	}
	llc_snap(hb + hlen, e + 12);
	mb->last_hdr[0] = id;
	mb->last_hdr[1] = flags;
	mb->last_hdr[2] = req[2];
	mb->last_hdr[3] = req[8];
	return seq;
}

/* WP address entries of the payload segments, split at DMA_SEG_MAX. */
static u32 host_segments(const u32 *req, u8 *wd, u32 used, u32 *count)
{
	u32 segs = req[2] >> 24, flags = req[4], s, w, dma, len, chunk;

	for (s = 0; s < segs; s++) {
		w = s == WFO_REQ_INLINE_SEGS ? WFO_REQ_SEG13_WORD :
					       WFO_REQ_HDR_WORDS + s * 2;
		dma = req[w];
		len = req[w + 1];
		if (!s && (flags & WFO_REQ4_ENCAP)) {
			dma += 14;
			len -= 14;
		}
		if (!s && (flags & WFO_REQ4_PE_SEQ) && !(req[3] >> 24)) {
			dma += REQ2_HDR(req[2]);
			len -= REQ2_HDR(req[2]);
		}
		while (len) {
			chunk = len > DMA_SEG_MAX ? DMA_SEG_MAX : len;
			wp_addr(wd + used, dma, chunk, s + 1 == segs && len == chunk);
			used += 6;
			++*count;
			dma += chunk;
			len -= chunk;
		}
	}
	return used;
}

/*
 * Build and publish the WD page of one request on its TXBD slot. The page
 * is assembled in DMEM and copied out once, so no partially written WD is
 * ever visible to the PCIe DMA.
 */
static u32 __hi tx_build(volatile struct wfo_tx_mbox *mb, u8 *mem, const u32 *req)
{
	u32 id = req[0], ring = req[1] & WFO_REQ1_RING, pkt = req[2];
	u32 rate = req[3], flags = req[4], agg = req[5];
	u32 ni = is_ni_id(id), frames = ni ? pkt >> 24 : 1;
	u32 slot = WFO_GET(WFO_REQ1_SLOT, req[1]), next = WFO_GET(WFO_REQ1_NEXT, req[1]);
	u32 wd_slot = mb->wd_next[ring];
	u32 page = ring * WFO_TX_WD_PER_RING + wd_slot;
	u32 len = pkt & WFO_REQ2_LEN, hlen = REQ2_HDR(pkt), naggr = agg & 0xff;
	u32 short_wd = !ni && (flags & WFO_REQ4_SHORT_WD);
	u32 used, count = 0, seq, dw0, dw1, dw4 = 0, dw5 = 0, dw10, ctx, last;
	u32 hdr_dma = mb->hdr_dma + id * WFO_TX_HDR_BYTES;
	u32 w[32], h[16], i, seq_off;
	u8 *wd = (u8 *)w, *hb = (u8 *)h, *txbd;
	u32 *hdr, *dst, *stats;
	u16 csum;

	if (mb->ni_enable) {
		slot = mb->ring_prod[ring];
		next = (slot + 1) & (WFO_TX_ENTRIES - 1);
	}
	flags &= ~WFO_REQ4_SHORT_WD;
	used = short_wd ? WD_SHORT_BYTES : WD_LONG_BYTES;
	if (ni)
		tbl(mem, WFO_TX_NI_RATES)[id - WFO_TX_NI_ID_BASE] = rate;
	txbd = kseg1(mb->ring_dma + (ring * WFO_TX_ENTRIES + slot) * 8);
	seq = flags & WFO_REQ4_SEQ;

	wd_word(wd, 24, 0);
	if (!short_wd) {
		wd_word(wd, 44, 0);
		wd_word(wd, 52, 0);
	}
	if (ni) {
		seq = ni_frame(mb, mem, req, wd);
		count = frames;
		used = WD_LONG_BYTES + count * 6;
	} else {
		if (flags & WFO_REQ4_PE_SEQ) {
			hdr = kseg1(hdr_dma);
			seq = next_seq(mem, flags);
			hdr[5] = (hdr[5] & 0x000fffff) | seq << 20;
			wp_addr(wd + used, hdr_dma, rate >> 24 ? rate >> 24 : hlen, 0);
			used += 6;
			count++;
		}
		if (flags & WFO_REQ4_ENCAP) {
			seq = encap_hdr(mb, mem, req, hb);
			wp_addr(wd + used, hdr_dma, hlen + (flags & WFO_REQ4_AMSDU ? 0 : 8), 0);
			used += 6;
			count++;
		}
		used = host_segments(req, wd, used, &count);
	}
	/* The last entry ends the frame, also for a header-only host frame. */
	wd[used - 5] |= 0x80;
	wd[used] = 0;
	wd[used + 1] = 0;

	dw0 = BIT(7) | ring_dma_ch[ring] << 16 | (short_wd ? 0 : BIT(22)) |
	      (hlen / 2) << 11 | (flags & WFO_REQ4_NO_ACK ? BIT(31) : 0);
	dw1 = count << 26;
	dw10 = naggr ? WFO_GET(WFO_REQ5_DENSITY, agg) << 18 : 0;
	if (flags & (WFO_REQ4_SW_PN | WFO_REQ4_HW_PN)) {
		dw0 |= BIT(24);
		dw1 |= 6 | (agg >> 24 & 3) << 4;
		dw10 |= BIT(8) | (agg >> 16 & 127);
		if (flags & WFO_REQ4_HW_PN) {
			dw0 |= BIT(6);
		} else {
			dw1 |= BIT(6);
			dw4 = req[6] << 16;
			dw5 = req[6] >> 16 | req[7] << 16;
		}
	}
	wd_word(wd, 0, dw0);
	wd_word(wd, 4, dw1);
	wd_word(wd, 8, (flags & 0x7f000000) |
		(ring < 4 ? ring : ring == 4 ? 0x12 : 0x11) << 17 |
		(flags & WFO_REQ4_TID_IND ? BIT(23) : 0) | len);
	/*
	 * Without preload, start a new aggregation boundary when the frame is
	 * shorter than the previous one of the same peer/TID on this ring;
	 * mixed lengths otherwise stall the DMA. A peer/TID change needs no
	 * boundary: the WDE queues WDs per macid and AC, and a break there
	 * would end the other peer's A-MPDU at every ring switch.
	 */
	ctx = (flags & 0x7f000000) | (flags & WFO_REQ4_TID_IND) << 11;
	last = mb->ring_last[ring];
	mb->ring_last[ring] = ctx | len;
	wd_word(wd, 12, seq | (naggr ? BIT(12) : BIT(13)) |
		(!(agg & WFO_REQ5_PRELOAD) && (last & ~0x3fffU) == ctx &&
		 len < (last & 0x3fff) ? BIT(13) : 0));
	wd_word(wd, 16, dw4);
	wd_word(wd, 20, dw5);
	wd_word(wd, 28, (rate & WFO_REQ3_FW_RATE ? 0 : BIT(31)) |
		WFO_GET(WFO_REQ3_BW, rate) << 28 | WFO_GET(WFO_REQ3_GI_LTF, rate) << 25 |
		(rate & WFO_REQ3_RATE) << 16);
	if (!short_wd) {
		wd_word(wd, 32, (rate & WFO_REQ3_FW_RATE ? 0 : BIT(9) | BIT(10)) |
			(rate & WFO_REQ3_LDPC ? BIT(11) : 0));
		/* Retries of a long MPDU stay within the rate's PHY family. */
		wd_word(wd, 36, (flags & WFO_REQ4_MCAST ? BIT(11) : 0) |
			(naggr ? (naggr - 1) & 0xff : 0) |
			(len > 2300 ? (rate & 0x180) << 16 : 0));
		wd_word(wd, 40, dw10);
		wd_word(wd, 48, rate & WFO_REQ3_SMPS_DYN ? BIT(27) | BIT(31) : 0);
		if (flags & WFO_REQ4_CSUM) {
			csum = 0;
#pragma clang loop unroll(disable)
			for (i = 0; i < 14; i++)
				csum ^= w[i] ^ w[i] >> 16;
			wd[16] = csum;
			wd[17] = csum >> 8;
		}
	}
	seq_off = short_wd ? 32 : 56;
	wd_word(wd, seq_off, WP_VALID | wp_take(mem, ring, id) |
		(flags & WFO_REQ4_TID_IND ? WP_NO_ACK : 0));
	wd_word(wd, seq_off + 4, 0);
	if (!ni && (flags & WFO_REQ4_ENCAP))
		copy_bytes(kseg1(hdr_dma), hb, hlen + 8);

	/* The WD page stays with PCIe after the RPQ releases the WP. */
	dst = kseg1(mb->wd_dma + page * WFO_TX_WD_BYTES);
	for (i = 0; i < (used + 3) / 4; i++)
		dst[i] = w[i];
	wd_word(txbd, 0, TXBD_LS | used);
	wd_word(txbd, 4, mb->wd_dma + page * WFO_TX_WD_BYTES);
	mb->wd_next[ring] = wd_slot + 1 == WFO_TX_WD_PER_RING ? 0 : wd_slot + 1;
	mb->last_wd = page;
	if (mb->ni_enable)
		mb->ring_prod[ring] = next;
	if (ni) {
		mb->ni_sent += frames;
		mb->ni_mpdus++;
		stats = tbl(mem, WFO_TX_PEER_STATS + REQ4_MACID(flags) * 8);
		stats[0] += len - hlen - 8;
		stats[1] += frames;
		tbl(mem, WFO_TX_ACTIVITY)[REQ4_MACID(flags) * 8 + (flags & WFO_REQ4_TID)] += frames;
		/* Report even a lone sparse frame without waiting for more TX. */
		tbl(mem, WFO_TX_NOTIFY_TIME)[1] = 1;
	}
	mb->built++;
	mb->tx_bytes += len;
	mb->tx_built++;
	mb->last_id = id;
	return next;
}

/*
 * Build WDs for staged requests while their TXBD ring has room and a WP
 * tag is free, then ring each touched doorbell once.
 */
void __hi tx_publish(volatile struct wfo_tx_mbox *mb, u32 budget, u32 (*staged)[WFO_REQ_MAX_WORDS])
{
	u32 rd = mb->publish_read, wr = mb->publish_write;
	u32 touched = 0, checked = 0, prod[WFO_TX_RINGS], room[WFO_TX_RINGS];
	u8 *mem = ctx_mem(mb);
	const u32 *req;
	u32 ring, hw, sw;

	if (rd == wr)
		return;
	while (rd != wr && budget--) {
		req = staged[rd];
		ring = req[1] & WFO_REQ1_RING;
		/* Host frames share the ring, so its room is read from hardware. */
		if (!(checked & BIT(ring))) {
			hw = txbd_hw_idx(mb, ring);
			sw = mb->ni_enable ? mb->ring_prod[ring] :
						     WFO_GET(WFO_REQ1_SLOT, req[1]);
			room[ring] = (hw - sw - 1) & (WFO_TX_ENTRIES - 1);
			checked |= BIT(ring);
		}
		if (!room[ring] || !wp_available(mem, ring))
			break;
		room[ring]--;
		prod[ring] = tx_build(mb, mem, req);
		touched |= BIT(ring);
		rd = (rd + 1) & (WFO_TX_PUBLISH_SLOTS - 1);
	}
	sync();
	for (ring = 0; ring < WFO_TX_RINGS; ring++) {
		if (!(touched & BIT(ring)))
			continue;
		/* Read back the last TXBD so the posted writes have landed. */
		(void)*(volatile u32 *)kseg1(mb->ring_dma +
			(ring * WFO_TX_ENTRIES + ((prod[ring] - 1) & (WFO_TX_ENTRIES - 1))) * 8 + 4);
		sync();
		wr16(mb->bar + txbd_idx_reg[ring], prod[ring]);
	}
	sync();
	mb->publish_read = rd;
}
