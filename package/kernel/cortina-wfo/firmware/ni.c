// SPDX-License-Identifier: GPL-2.0-only
/*
 * PE1 NI offload: Ethernet frames that the NI forwarding engine routes to
 * a Wi-Fi peer arrive on an EPP ring. They are queued per peer and TID
 * with their BIDs linked through the buffer headroom, selected round-robin
 * into TX requests, and their BIDs pushed back to the NI once reported.
 */
#include "pe.h"

#define PS_QUEUE_LIMIT		512
/*
 * MPDUs taken from one peer and TID before moving on. The MAC aggregates
 * only consecutive WDs of one peer/TID, so a per-MPDU rotation over several
 * peers sends one MPDU per PPDU.
 */
#define NI_BURST		64
/*
 * Airtime credit a peer in debt gets per pass of the ring. A peer is served
 * while its credit is positive and charged the airtime of what it sends, so
 * a slow peer cannot take more of the medium than a fast one.
 */
#define AIRTIME_QUANTUM_NS	2000000
#define AIRTIME_PASSES		8

static inline u32 ps_queue_limit(volatile struct wfo_tx_mbox *mb)
{
	u32 v = mb->ps_queue_limit;

	return v ? v : PS_QUEUE_LIMIT;
}

static inline u32 awake_queue_limit(volatile struct wfo_tx_mbox *mb)
{
	u32 v = mb->awake_queue_limit;

	return v ? v : 0xffff;
}

static inline u32 ni_burst_limit(volatile struct wfo_tx_mbox *mb)
{
	u32 v = mb->ni_burst;

	return v ? v : NI_BURST;
}

static inline u32 airtime_quantum(volatile struct wfo_tx_mbox *mb)
{
	u32 v = mb->airtime_quantum;

	return v ? v : AIRTIME_QUANTUM_NS;
}

static u32 ni_burst;
#define BIG_MSDU		1000
#define EPP_LINE		32
#define EPP_ENTRY		8
#define INGEST_MAX		(TX_BURST * 8)
/* An uploader's ACK queue waits for this many frames or this long, then thins. */
#define ACK_DEDUP_QUEUE		16
#define ACK_DEDUP_US		1000
#define ACK_DEDUP_SCAN		32
#define RETIRE_ALL		128

/* Queue entry header in the BID headroom: link, length, admission time. */
#define QE_NEXT			0
#define QE_META			1
#define  QE_LEN			0xffff
#define  QE_HDR(m)		(((m) >> 16) & 0xff)
#define QE_TIME_LO		2
#define QE_TIME_HI		3

struct flow {
	u32 key[2];
	u32 hits;
	u32 last_hits;
	u32 time;
	u32 average;
	u32 valid;
	u32 time_high;
};

struct grant {
	u32 gen;
	u32 flags;
	u32 version;
};

static const u8 tid_ac[8] = { 0, 1, 1, 0, 2, 2, 3, 3 };
/* The higher TID of each access category */
static const u8 tid_upper[8] = { 0, 0, 1, 1, 0, 1, 0, 1 };
static const u8 up_tid[8] = { 0, 1, 1, 0, 4, 4, 6, 6 };

static inline volatile u32 *peer_ps(u8 *mem, u32 macid)
{
	return vtbl(mem, WFO_TX_PEER_PS + macid * 16);
}

static inline const u32 *peer_tmpl(u8 *mem, u32 macid)
{
	return tbl(mem, WFO_TX_PEER_TMPL + macid * 32);
}

static inline u32 amsdu_max(u32 policy)
{
	u32 n = policy >> WFO_AMSDU_MAX_SHIFT & WFO_AMSDU_MAX_MASK;

	return n ? n : WFO_AMSDU_MAX_DEFAULT;
}

static inline u32 amsdu_timeout(volatile struct wfo_tx_mbox *mb, u32 policy)
{
	u32 v = mb->amsdu_timeout_us;

	if (policy & WFO_AMSDU_ACK_DEDUP)
		return v > ACK_DEDUP_US ? v : ACK_DEDUP_US;
	return v ? v : (policy & WFO_AMSDU_SHORT_TIMER ? 500 : 1000);
}

/* A queue may go out once it holds a full A-MSDU by count or by size. */
static inline u32 amsdu_ready(volatile struct wfo_tx_mbox *mb, u32 policy, u32 n, u32 bytes)
{
	u32 num = WFO_GET(WFO_AMSDU_NUM, policy);
	u32 min_pkt = mb->amsdu_min_pkt;

	if (!num)
		return 1;
	if (policy & WFO_AMSDU_ACK_DEDUP)
		return n >= (min_pkt > 1 ? min_pkt : ACK_DEDUP_QUEUE);
	if (min_pkt > 1 && n < min_pkt)
		return 0;
	return n >= amsdu_max(policy) ||
	       (n >= num && bytes + n * 8 >= WFO_GET(WFO_AMSDU_BYTES, policy));
}

static u64 tsf64(volatile struct wfo_tx_mbox *mb)
{
	volatile u32 *bar = (volatile u32 *)mb->bar;
	u32 hi, lo;

	do {
		hi = bar[PCIE_TSF_HIGH / 4];
		lo = bar[PCIE_TSF_LOW / 4];
	} while (hi != bar[PCIE_TSF_HIGH / 4]);
	return (u64)hi << 32 | lo;
}

static inline u32 owner_free(u8 *mem)
{
	u32 *st = tbl(mem, WFO_TX_OWNER_STATE);

	return st[WFO_OWN_NI_READ] != st[WFO_OWN_NI_WRITE];
}

static inline u32 owner_get(u8 *mem)
{
	u32 *st = tbl(mem, WFO_TX_OWNER_STATE);
	u16 *fifo = (u16 *)((u8 *)cached(mem) + WFO_TX_NI_FREE);

	return fifo[st[WFO_OWN_NI_READ]++ & (WFO_TX_NI_REQUESTS - 1)];
}

static inline void owner_put(u8 *mem, u32 slot)
{
	u32 *st = tbl(mem, WFO_TX_OWNER_STATE);
	u16 *fifo = (u16 *)((u8 *)cached(mem) + WFO_TX_NI_FREE);

	fifo[st[WFO_OWN_NI_WRITE] & (WFO_TX_NI_REQUESTS - 1)] = slot;
	st[WFO_OWN_NI_WRITE]++;
}

/* Publish which TIDs of a sleeping peer hold frames, for its TIM bit. */
static void __attribute__((noinline)) tim_update(volatile struct wfo_tx_mbox *mb, u8 *mem, u32 macid)
{
	const u32 *pending = tbl(mem, WFO_TX_PS_PENDING) + macid * 8;
	u32 *tim = tbl(cached(mem), WFO_TX_TIM) + macid;
	u32 tids = 0, tid;

	if (*tbl(mem, WFO_TX_PEER_PS + macid * 16))
#pragma clang loop unroll(disable)
		for (tid = 0; tid < 8; tid++)
			if (pending[tid])
				tids |= BIT(tid);
	if (*tim == tids)
		return;
	*tim = tids;
	raise_event(mb);
}

/*
 * TXSC-style flow table: eight streams per peer keyed by source address
 * and EtherType, with a hit rate averaged over 40 ms.
 */
static u64 flow_age(const struct flow *f, u64 now)
{
	return now - ((u64)f->time_high << 32 | f->time);
}

static void flow_hit(struct flow *tab, u32 lo, u32 hi, u64 now, u32 packets)
{
	struct flow *f = 0;
	u32 min = 400, i;
	u64 age;

	for (i = 0; i < WFO_TX_FLOWS_PER_PEER && !f; i++)
		if (tab[i].valid && tab[i].key[0] == lo && tab[i].key[1] == hi)
			f = &tab[i];
	if (!f) {
		for (i = 0; i < WFO_TX_FLOWS_PER_PEER; i++) {
			if (!tab[i].valid || flow_age(&tab[i], now) > 80000) {
				f = &tab[i];
				break;
			}
			if (tab[i].average && tab[i].average < min) {
				min = tab[i].average;
				f = &tab[i];
			}
		}
		if (!f)
			return;
		f->key[0] = lo;
		f->key[1] = hi;
		f->hits = 0;
		f->last_hits = 0;
		f->average = 0;
		f->time = now;
		f->time_high = now >> 32;
		f->valid = 1;
	}
	f->hits += packets;
	age = flow_age(f, now);
	if (age < 40000)
		return;
	f->average = f->hits - f->last_hits;
	if (age >= 120000)
		f->average = 1;
	else if (age >= 80000 && !(f->average >>= 1))
		f->average = 1;
	f->last_hits = f->hits;
	f->time = now;
	f->time_high = now >> 32;
}

static inline void flow_count(u8 *mem, u32 macid, u32 lo, u32 hi, u64 now,
			      u32 packets)
{
	flow_hit((struct flow *)tbl(mem, WFO_TX_PEER_FLOWS + macid * 256),
		 lo, hi, now, packets);
}

/* TID from the IP DSCP precedence, also behind a PPPoE session header. */
static u32 ip_tid(const u8 *p, u32 len)
{
	u32 proto = p[12] << 8 | p[13], off = 14, tos;

	if (proto == 0x8864) {
		if (len < 24)
			return 0;
		proto = p[20] << 8 | p[21];
		if (proto == 0x21)
			proto = 0x0800;
		else if (proto == 0x57)
			proto = 0x86dd;
		else
			return 0;
		off = 22;
	}
	if (proto == 0x0800)
		tos = p[off + 1];
	else if (proto == 0x86dd)
		tos = (p[off] << 4 | p[off + 1] >> 4) & 255;
	else
		return 0;
	return up_tid[tos >> 5];
}

/*
 * Payload length of an EPP entry and the size of the NI header in front of
 * it. The long header carries the length in big-endian bits of word 1.
 */
static u32 epp_len(const u32 *entry, u32 bid, u32 *hdr)
{
	const u32 *nh = kseg1(bid + WFO_QM_HEADROOM);
	u32 w1 = entry[1], skip, raw;

	if ((w1 >> 14) & 63) {
		*hdr = 16;
		return (w1 & 0x3fff) - 16;
	}
	skip = nh[0] & 128 ? 8 : 0;
	raw = nh[1];
	*hdr = 8 + skip;
	return ((raw & 31) << 9 | ((raw >> 8) & 255) << 1 | ((raw >> 23) & 1)) - skip;
}

/* Append a peer to the round-robin ring of peers with queued frames. */
static inline void peer_link(volatile struct wfo_tx_mbox *mb, u8 *mem, u32 macid)
{
	u32 *next = tbl(cached(mem), WFO_TX_PEER_NEXT);
	u32 *prev = tbl(cached(mem), WFO_TX_PEER_PREV);
	u32 head = mb->peer_head, node = macid + 1, tail;

	if (!head) {
		mb->peer_head = node;
		next[macid] = node;
		prev[macid] = node;
		return;
	}
	tail = prev[head - 1];
	next[tail - 1] = node;
	prev[macid] = tail;
	next[macid] = head;
	prev[head - 1] = node;
}

/* Append a chain of BIDs, already linked from @head to @tail, to a queue. */
static void __hi enqueue(volatile struct wfo_tx_mbox *mb, u8 *mem, u32 q, u32 head, u32 tail,
			 u32 n, u32 bytes, u32 now)
{
	u32 *aq = tbl(mem, WFO_TX_AMSDU_QUEUES + q * 16);
	u32 policy = tbl(mem, WFO_TX_PEER_AMSDU)[q >> 3];
	u32 *qlen = tbl(mem, WFO_TX_TID_QUEUED) + q;
	u32 *qtail = tbl(cached(mem), WFO_TX_TID_TAIL) + q;
	u32 macid = q >> 3, *peer_q, *active;

	/* A running A-MSDU timer survives a dequeue; an expired one restarts. */
	if (!aq[WFO_AQ_ARMED] ||
	    (!*qlen && now - aq[WFO_AQ_START] >= amsdu_timeout(mb, policy))) {
		aq[WFO_AQ_START] = now;
		aq[WFO_AQ_ARMED] = 1;
	}
	aq[WFO_AQ_BYTES] += bytes;
	*(u32 *)kseg1(tail) = 0;
	if (*qtail)
		*(u32 *)kseg1(*qtail) = head;
	else
		tbl(cached(mem), WFO_TX_TID_HEAD)[q] = head;
	*qtail = tail;
	peer_q = tbl(mem, WFO_TX_PEER_QUEUED) + macid;
	active = tbl(cached(mem), WFO_TX_TID_ACTIVE) + macid;
	if (!*peer_q) {
		peer_link(mb, mem, macid);
		*active = 0;
	}
	*active |= BIT(q & 7);
	*peer_q += n;
	mb->ni_queued += n;
	*qlen += n;
	if (macid)
		tbl(mem, WFO_TX_PS_PENDING)[q] += n;
	tim_update(mb, mem, macid);
}

/* Peer whose address matches, else the first routed STA interface. */
static u32 peer_lookup(u8 *mem, u32 lo, u32 hi)
{
	u32 macid, sta = 0;
	const u32 *a;

	for (macid = 1; macid < 128; macid++) {
		if (!tbl(mem, WFO_TX_PEER_ROUTE)[macid])
			continue;
		if (peer_tmpl(mem, macid)[4] & WFO_REQ4_STA) {
			if (!sta)
				sta = macid;
			continue;
		}
		a = tbl(mem, WFO_TX_PEER_ADDR + macid * 8);
		if (a[0] == lo && (a[1] & 0xffff) == hi)
			return macid;
	}
	return sta;
}

static void drop_bid(volatile struct wfo_tx_mbox *mb, u8 *mem, u32 bid)
{
	u32 *own = tbl(mem, WFO_TX_NI_OWNERS + WFO_TX_NI_DISCARD * 8);

	*(u32 *)kseg1(bid) = 0;
	own[0] = bid;
	own[1] = WFO_OWN_DONE;
	mb->ni_inflight++;
	mb->ni_discard = WFO_TX_NI_DISCARD + 1;
	mb->ni_ps_discards++;
}

struct ingest {
	u32 head, tail, q, n, bytes;
};

static inline void ingest_flush(volatile struct wfo_tx_mbox *mb, u8 *mem, struct ingest *g,
				u32 now)
{
	enqueue(mb, mem, g->q, g->head, g->tail, g->n, g->bytes, now);
	g->n = 0;
	g->bytes = 0;
}

/*
 * Admit frames from the highest non-empty EPP class: look up the peer
 * by destination, classify the TID and link consecutive frames for one
 * queue into a chain that is appended in a single step.
 */
u32 __hi ni_ingest(volatile struct wfo_tx_mbox *mb, u8 *mem)
{
	volatile u32 *ni = ni_reg(0);
	volatile u32 *cursor = tbl(cached(mem), WFO_TX_EPP_CONSUMERS);
	u32 epp = mb->epp_wrptr - NI_EPP_WRPTR, ready, cos = 0;
	u32 cons, prod, shift, mask, fence, target, crossed = 0, count = 0;
	u32 queued, ring, desc, bid, len, hdr, macid, qos, tid, q, w0, w1, w2, w3;
	u32 hit_peer = 0, hit_lo = 0, hit_hi = 0, hit_qos = 0;
	u32 fl_peer = 0, fl_lo = 0, fl_hi = 0, fl_n = 0, lo, hi, type, *qe;
	struct ingest g = { .n = 0, .bytes = 0 };
	const u32 *entry, *pre;
	u8 *eth;
	u64 now;

	if (mb->ni_discard)
		return 0;
	ready = *ni_reg(NI_EPP_STATUS + ((epp >> 5) & ~3U)) >> ((epp >> 2) & 31) & 255;
	if (!ready)
		return 0;
	if (ready & 0xf0) {
		ready >>= 4;
		cos = 4;
	}
	if (ready & 0x0c) {
		ready >>= 2;
		cos += 2;
	}
	if (ready & 0x02)
		cos++;
	cons = cursor[cos];
	shift = mb->epp_shift;
	mask = (1U << shift) - 1;
	/* Take a producer snapshot; later arrivals wait for the next turn. */
	prod = ni[mb->epp_wrptr / 4 + cos] & mask;
	if (prod == cons)
		return 0;
	fence = mb->retire_fence & BIT(cos);
	target = tbl(mem, WFO_TX_RETIRE_TARGET)[cos];
	queued = mb->ni_queued;
	ring = mb->epp_base + (cos << shift);
	sync();
	now = tsf64(mb);
	for (; count < INGEST_MAX && cons != prod; count++) {
		entry = (const u32 *)((ring + cons) | 0x80000000U);
		/* Invalidate each new cache line of the ring as it is entered. */
		if (!count || !(cons & (EPP_LINE - 1)))
			dcache_inv_line(entry);
		desc = *(volatile u32 *)entry;
		if ((desc & NI_EPP_VALID) != NI_EPP_VALID)
			break;
		bid = desc & 0xffffff80;
		len = epp_len(entry, bid, &hdr);
		eth = kseg1(bid + WFO_QM_HEADROOM + hdr);
		/* Classification reads the cached alias; writes go uncached. */
		pre = cached(eth);
		macid = 0;
		w0 = 0;
		w1 = 0;
		qos = 0;
		if (len >= 14 && len <= WFO_QM_DATA_BYTES - hdr) {
			dcache_inv_line(pre);
			w0 = pre[0];
			w1 = pre[1];
			/* Route state can change at any time; recheck it per frame. */
			if (hit_peer && w0 == hit_lo && (w1 & 0xffff) == hit_hi &&
			    *vtbl(mem, WFO_TX_PEER_ROUTE + hit_peer * 4)) {
				macid = hit_peer;
				qos = hit_qos;
			} else {
				macid = peer_lookup(mem, w0, w1 & 0xffff);
				if (macid)
					qos = REQ2_HDR(peer_tmpl(mem, macid)[2]) == 26;
				hit_peer = macid;
				hit_lo = w0;
				hit_hi = w1 & 0xffff;
				hit_qos = qos;
			}
		}
		w2 = 0;
		w3 = 0;
		tid = 0;
		if (!macid) {
			mb->no_dest_epp[0] = desc;
			mb->no_dest_epp[1] = entry[1];
			mb->no_dest_epp[2] = len;
			mb->no_dest_epp[3] = hdr;
			mb->no_dest_epp[4] = __builtin_bswap32(*(u32 *)eth);
			mb->no_dest_epp[5] = __builtin_bswap32(*(u32 *)(eth + 4));
			mb->ni_no_dest++;
		} else {
			w2 = pre[2];
			w3 = len >= 16 ? pre[3] : eth[12] | (u32)eth[13] << 8;
			if (len >= 16 && qos) {
				type = w3 & 0xffff;
				if (type == 0x0008)
					tid = up_tid[w3 >> 29];
				else if (type == 0xdd86)
					tid = up_tid[(w3 >> 17) & 7];
				else
					tid = ip_tid(eth, len);
			}
			lo = w1 >> 16 | w2 << 16;
			hi = w2 >> 16 | w3 << 16;
			if (fl_n && (macid != fl_peer || lo != fl_lo || hi != fl_hi)) {
				flow_count(mem, fl_peer, fl_lo, fl_hi, now, fl_n);
				fl_n = 0;
			}
			fl_peer = macid;
			fl_lo = lo;
			fl_hi = hi;
			fl_n++;
		}
		q = macid * 8 + tid;
		if (g.n && q != g.q) {
			queued += g.n;
			ingest_flush(mb, mem, &g, now);
		}
		/*
		 * A sleeping peer holds at most ps_queue_limit() frames; a TID of
		 * an awake peer at most awake_queue_limit(), so one stream cannot
		 * empty the EQ pool for every peer.
		 */
		if (macid &&
		    (*tbl(mem, WFO_TX_PEER_PS + macid * 16) ?
		     queued + g.n >= ps_queue_limit(mb) :
		     tbl(mem, WFO_TX_TID_QUEUED)[q] + g.n >= awake_queue_limit(mb))) {
			if (g.n)
				ingest_flush(mb, mem, &g, now);
			drop_bid(mb, mem, bid);
			tbl(mem, WFO_TX_PEER_DROPS)[macid]++;
			cons = (cons + EPP_ENTRY) & mask;
			crossed |= fence && cons == target;
			count++;
			break;
		}
		/* Large frames get their A-MSDU prefix now, from words in hand. */
		if (macid && len > BIG_MSDU)
			amsdu_prefix((u32 *)(eth - 8), w0, w1, w2, len);
		qe = kseg1(bid);
		qe[QE_META] = len | hdr << 16 |
			      (macid && len > BIG_MSDU ? WFO_REQ9_PREFIXED : 0);
		qe[QE_TIME_LO] = now;
		qe[QE_TIME_HI] = now >> 32;
		if (g.n) {
			*(u32 *)kseg1(g.tail) = bid;
		} else {
			g.head = bid;
			g.q = q;
		}
		g.tail = bid;
		g.n++;
		g.bytes += len;
		cons = (cons + EPP_ENTRY) & mask;
		crossed |= fence && cons == target;
	}
	if (g.n)
		ingest_flush(mb, mem, &g, now);
	if (fl_n)
		flow_count(mem, fl_peer, fl_lo, fl_hi, now, fl_n);
	cursor[cos] = cons;
	mb->epp_cursor = cursor[0];
	sync();
	ni[mb->epp_rdptr / 4 + cos] = cons;
	/* The retire fence clears only after the queues and RDPTR are out. */
	if (crossed) {
		sync();
		mb->retire_fence &= ~BIT(cos);
	}
	return count;
}

/*
 * Read a PS grant. The host bumps the version to odd while it writes, so
 * the content is valid only if the version is even and unchanged around
 * the reads. An already consumed version has no content.
 */
static u32 __hi ps_grant(u8 *mem, u32 macid, struct grant *g)
{
	volatile u32 *ver = vtbl(mem, WFO_TX_PS_VERSION + macid * 4);
	volatile u32 *ps = peer_ps(mem, macid);
	u32 v = *ver;

	if (v & 1)
		return 0;
	g->version = v;
	if (v == ps[WFO_PS_ACK]) {
		g->gen = 0;
		g->flags = 0;
		return 1;
	}
	sync();
	g->gen = ps[WFO_PS_GRANT];
	g->flags = ps[WFO_PS_FLAGS];
	sync();
	return v == *ver;
}

/*
 * Visit one peer per turn. A grant for TIDs that have nothing queued is
 * consumed here and cancelled back to the host.
 */
void __hi ni_ps_scan(volatile struct wfo_tx_mbox *mb, u8 *mem)
{
	u32 macid = mb->ps_scan + 1, tid;
	volatile u32 *ps, *rec;
	struct grant g;

	if (macid == 128)
		macid = 1;
	mb->ps_scan = macid;
	ps = peer_ps(mem, macid);
	if (*vtbl(mem, WFO_TX_PS_VERSION + macid * 4) == ps[WFO_PS_ACK])
		return;
	if (!ps_grant(mem, macid, &g) || g.version == ps[WFO_PS_ACK])
		return;
	for (tid = 0; tid < 8; tid++)
		if ((g.flags >> 16 & BIT(tid)) &&
		    tbl(mem, WFO_TX_TID_QUEUED)[macid * 8 + tid])
			return;
	ps[WFO_PS_ACK] = g.version;
	rec = vtbl(mem, WFO_TX_PS_CANCEL + macid * 8);
	rec[0] = g.gen;
	sync();
	rec[1]++;
	raise_event(mb);
}

static inline void ps_done(volatile struct wfo_tx_mbox *mb, u8 *mem, u32 macid, u32 gen)
{
	volatile u32 *rec = vtbl(mem, WFO_TX_PS_DONE + macid * 8);

	rec[0] = gen;
	sync();
	rec[1]++;
	raise_event(mb);
}

struct ack_flow {
	u32 key[3], ack;
};

/* A pure IPv4 TCP ACK without SACK blocks: its flow key and ACK number. */
static u32 ack_flow(const u8 *e, u32 len, struct ack_flow *f)
{
	u32 total, thl;

	if (len < 54 || e[12] != 0x08 || e[13] != 0x00 || e[14] != 0x45 ||
	    e[23] != 6)
		return 0;
	total = e[16] << 8 | e[17];
	thl = (e[46] >> 4) * 4;
	if (thl < 20 || thl > 32 || total != 20 + thl || len != 14 + total ||
	    e[47] != 0x10)
		return 0;
	f->key[0] = e[26] | e[27] << 8 | e[28] << 16 | (u32)e[29] << 24;
	f->key[1] = e[30] | e[31] << 8 | e[32] << 16 | (u32)e[33] << 24;
	f->key[2] = e[34] | e[35] << 8 | e[36] << 16 | (u32)e[37] << 24;
	f->ack = (u32)e[42] << 24 | e[43] << 16 | e[44] << 8 | e[45];
	return 1;
}

/* Index of the queued ACK of the same flow that the new one supersedes. */
static int ack_supersedes(const struct ack_flow *acks, const u8 *known, u32 n,
			  const struct ack_flow *f)
{
	u32 i;

	for (i = 0; i < n; i++)
		if (known[i] && acks[i].key[0] == f->key[0] &&
		    acks[i].key[1] == f->key[1] && acks[i].key[2] == f->key[2])
			return (int)(f->ack - acks[i].ack) > 0 ? (int)i : -2;
	return -1;
}

/*
 * Gather queued MSDUs behind the first into one A-MSDU request. For an
 * uploader a queued TCP ACK that a later ACK of its flow supersedes is not
 * sent: the later frame takes its subframe slot and both stay in the chain
 * to be released together. Returns the frames taken off the queue.
 */
static u32 gather(u32 *req, u32 len, u32 policy, u32 caps, u32 *next,
		  u32 *tail, u32 *bytes)
{
	u32 body = len + 8, total = len, big = len > BIG_MSDU, n = 1, taken = 1;
	u32 max = amsdu_max(policy), at = *next, scanned = 0;
	u32 dedup = policy & WFO_AMSDU_ACK_DEDUP;
	struct ack_flow acks[WFO_AMSDU_MAX_DEFAULT], f;
	u8 known[WFO_AMSDU_MAX_DEFAULT] = {};
	u32 *qe, meta, l, pad;
	int j;

	if (dedup && max > WFO_AMSDU_MAX_DEFAULT)
		max = WFO_AMSDU_MAX_DEFAULT;
	if (dedup)
		known[0] = ack_flow(kseg1(req[8]), len, &acks[0]);
	while (at && (n < max || dedup) && scanned++ < ACK_DEDUP_SCAN) {
		qe = kseg1(at);
		pad = (0U - body) & 3;
		meta = qe[QE_META];
		l = meta & QE_LEN;
		if (dedup && ack_flow(kseg1(at + WFO_QM_HEADROOM + QE_HDR(meta)), l, &f)) {
			j = ack_supersedes(acks, known, n, &f);
			if (j >= 0 && (req[9 + j * 2] & QE_LEN) == l) {
				req[8 + j * 2] = at + WFO_QM_HEADROOM + QE_HDR(meta);
				req[9 + j * 2] = l | (meta & WFO_REQ9_PREFIXED);
				acks[j].ack = f.ack;
				*bytes += l;
				*tail = at;
				at = qe[QE_NEXT];
				taken++;
				continue;
			}
			if (n < max && j == -1) {
				acks[n] = f;
				known[n] = 1;
			}
		}
		if (n >= max)
			break;
		if (total + l > WFO_GET(WFO_AMSDU_BYTES, policy) ||
		    body + pad + l + 8 > (caps >> 18) ||
		    (big == WFO_GET(WFO_AMSDU_NUM, policy) && l > BIG_MSDU))
			break;
		total += l;
		*bytes += l;
		big += l > BIG_MSDU;
		req[8 + n * 2] = at + WFO_QM_HEADROOM + QE_HDR(meta);
		req[9 + n * 2] = l | (meta & WFO_REQ9_PREFIXED);
		body += pad + l + 8;
		*tail = at;
		at = qe[QE_NEXT];
		n++;
		taken++;
	}
	if (taken > 1)
		*next = at;
	if (n > 1) {
		req[4] |= WFO_REQ4_AMSDU;
		req[2] = n << 24 | 26 << 16 | (26 + body);
	}
	return taken;
}

/*
 * Pick the next frame round-robin over peers and, within a peer, over its
 * active TIDs. Frames of retired peers and expired PS frames are dropped;
 * frames over the WMM quota are dropped and counted. A selected frame is
 * built into @req from the peer's request template.
 */
u32 __hi ni_select(volatile struct wfo_tx_mbox *mb, u8 *mem, u32 *req)
{
	u32 *next_peer = tbl(cached(mem), WFO_TX_PEER_NEXT);
	u32 *prev_peer = tbl(cached(mem), WFO_TX_PEER_PREV);
	u32 first = mb->peer_head, node = first, sampled = 0;
	u32 macid, retired, tids, tid, *active, *head, bid, *qe, asleep, drop;
	u32 q, *aq, policy, quota, cap, ac, over, slot, frames, tail, next, bytes;
	u32 meta, len, caps, *peer_q, *qlen, i, skipped = 0, passes = 0;
	u32 *cost = tbl(mem, WFO_TX_PEER_AIRTIME);
	int *credit = (int *)tbl(mem, WFO_TX_PEER_DEFICIT);
	volatile u32 *ps, *own;
	const u32 *tmpl;
	struct grant g;
	u64 now = 0;

	if (!mb->ni_queued)
		return 0;
again:
	do {
		macid = node - 1;
		ps = peer_ps(mem, macid);
		retired = !macid || mb->retired_macid == RETIRE_ALL ||
			  mb->retired_macid == macid ||
			  !*vtbl(mem, WFO_TX_PEER_ROUTE + macid * 4);
		active = tbl(cached(mem), WFO_TX_TID_ACTIVE) + macid;
		tids = *active;
		g.gen = 0;
		g.flags = 0;
		g.version = 0;
		if (!retired && !ps_grant(mem, macid, &g)) {
			node = next_peer[macid];
			continue;
		}
		if (!retired && cost[macid] && credit[macid] < 0 &&
		    next_peer[macid] != node) {
			credit[macid] += airtime_quantum(mb);
			skipped = 1;
			node = next_peer[macid];
			continue;
		}
		tid = mb->tid_cursor;
		for (tids = (tids >> tid | tids << (8 - tid)) & 255; tids;
		     tids >>= 1, tid = (tid + 1) & 7) {
			if (!(tids & 1))
				continue;
			q = macid * 8 + tid;
			head = tbl(cached(mem), WFO_TX_TID_HEAD) + q;
			bid = *head;
			qe = kseg1(bid);
			asleep = ps[WFO_PS_ASLEEP];
			if (!retired && asleep && !sampled) {
				now = tsf64(mb);
				sampled = 1;
			}
			drop = retired ||
			       (asleep && now - ((u64)qe[QE_TIME_HI] << 32 | qe[QE_TIME_LO]) >=
				(u64)tbl(mem, WFO_TX_PS_TIMEOUT)[macid] * 1000000);
			if (drop && mb->ni_discard)
				continue;
			if (!drop && (!owner_free(mem) ||
				      (asleep && (g.version == ps[WFO_PS_ACK] ||
						  !(g.flags >> 16 & BIT(tid))))))
				continue;
			aq = tbl(mem, WFO_TX_AMSDU_QUEUES + q * 16);
			policy = tbl(mem, WFO_TX_PEER_AMSDU)[macid];
			/* Hold an awake queue until its A-MSDU fills or times out. */
			if (!drop && !asleep && WFO_GET(WFO_AMSDU_NUM, policy)) {
				if (!aq[WFO_AQ_DRAIN] &&
				    !amsdu_ready(mb, policy,
						 tbl(mem, WFO_TX_TID_QUEUED)[q],
						 aq[WFO_AQ_BYTES]) &&
				    (!aq[WFO_AQ_ARMED] ||
				     tsf_low(mb) - aq[WFO_AQ_START] < amsdu_timeout(mb, policy)))
					continue;
				if (policy & WFO_AMSDU_BATCH)
					aq[WFO_AQ_DRAIN] = 1;
			}
			/* The PS decision above holds only for this grant version. */
			if (!drop && g.version != *vtbl(mem, WFO_TX_PS_VERSION + macid * 4))
				continue;
			quota = *vtbl(mem, WFO_TX_WMM_QUOTA);
			/* A sole busy peer has no quota and keeps its full window. */
			cap = tbl(mem, WFO_TX_PEER_AQL)[macid];
			if (cap && quota && cap < quota)
				quota = cap;
			ac = macid * 4 + tid_ac[tid];
			over = !drop && quota &&
			       tbl(mem, WFO_TX_NI_AC_PENDING)[ac] +
			       *vtbl(mem, WFO_TX_ARM_AC_PENDING + ac * 4) >= quota;
			if (over && tbl(mem, WFO_TX_PEER_QUEUED)[macid] < 1024)
				continue;
			if (over && mb->ni_discard)
				continue;

			slot = drop || over ? WFO_TX_NI_DISCARD : owner_get(mem);
			frames = 1;
			tail = bid;
			next = qe[QE_NEXT];
			bytes = qe[QE_META] & QE_LEN;
			tmpl = peer_tmpl(mem, macid);
			own = vtbl(mem, WFO_TX_NI_OWNERS + slot * 8);
			own[0] = bid;
			own[1] = WFO_PREP(WFO_OWN_MACID, macid) |
				 WFO_PREP(WFO_OWN_KEY, tmpl[5] >> 16) | WFO_OWN_VALID;
			tbl(mem, WFO_TX_NI_TIDS)[slot] = tid;
			if (drop) {
				own[1] |= WFO_OWN_DONE;
				mb->ni_discard = slot + 1;
				mb->ni_ps_discards++;
				if (macid)
					tbl(mem, WFO_TX_PEER_DROPS)[macid]++;
			} else {
				meta = qe[QE_META];
				len = meta & QE_LEN;
				for (i = 2; i < 8; i++)
					req[i] = tmpl[i];
				req[0] = WFO_TX_NI_ID_BASE + slot;
				req[1] = tid_ac[tid];
				req[2] = WFO_BIT(24) | (req[2] & WFO_REQ2_HDR_LEN) |
					 (len + REQ2_HDR(req[2]) + 8 - 14);
				req[4] = (req[4] & ~0x1fffU) | tid | tid_upper[tid] << 12;
				req[5] = (req[5] & ~0xffU) | tbl(mem, WFO_TX_BA_SIZE)[q];
				req[8] = bid + WFO_QM_HEADROOM + QE_HDR(meta);
				req[9] = len | (meta & WFO_REQ9_PREFIXED);
				caps = tbl(mem, WFO_TX_PEER_CAPS)[macid];
				if (caps & WFO_CAPS_FIXED_RATE)
					req[3] |= WFO_REQ3_FW_RATE;
				if (asleep) {
					if (tbl(mem, WFO_TX_PEER_QUEUED)[macid] > 1 || (g.flags & 2))
						req[4] |= WFO_REQ4_MORE_DATA;
					if (g.flags & 1)
						req[4] |= WFO_REQ4_EOSP;
					own[1] |= WFO_OWN_PS;
					tbl(mem, WFO_TX_NI_GENERATIONS)[slot] = g.gen;
					ps[WFO_PS_ACK] = g.version;
					mb->ni_ps_grants++;
				} else {
					ps[WFO_PS_ACK] = g.version;
					if (!over && REQ2_HDR(req[2]) == 26 &&
					    !(req[3] & WFO_REQ3_PROBE_ONCE))
						frames = gather(req, len, policy, caps, &next,
								&tail, &bytes);
				}
			}
			if (over) {
				own[1] |= WFO_OWN_DONE;
				mb->ni_discard = slot + 1;
				tbl(mem, WFO_TX_WMM_QUOTA)[1]++;
				if (asleep)
					ps_done(mb, mem, macid, g.gen);
			} else if (!drop) {
				tbl(mem, WFO_TX_NI_AC_PENDING)[ac]++;
			}
			/* Detach the selected prefix of the FIFO. */
			*(u32 *)kseg1(tail) = 0;
			*head = next;
			mb->tid_cursor = tid;
			if (!next) {
				tbl(cached(mem), WFO_TX_TID_TAIL)[q] = 0;
				*active &= ~BIT(tid);
			}
			peer_q = tbl(mem, WFO_TX_PEER_QUEUED) + macid;
			qlen = tbl(mem, WFO_TX_TID_QUEUED) + q;
			*peer_q -= frames;
			mb->ni_queued -= frames;
			mb->ni_inflight++;
			*qlen -= frames;
			aq[WFO_AQ_BYTES] -= bytes;
			if (!(policy & WFO_AMSDU_BATCH) || !WFO_GET(WFO_AMSDU_NUM, policy) ||
			    *qlen < WFO_GET(WFO_AMSDU_NUM, policy) || drop || over || asleep)
				aq[WFO_AQ_DRAIN] = 0;
			if (retired && !*head) {
				aq[WFO_AQ_START] = 0;
				aq[WFO_AQ_ARMED] = 0;
			}
			/* A peer alone on the ring is not charged. */
			if (!drop && !over && next_peer[macid] != node)
				credit[macid] -= (u64)bytes * cost[macid] >> 4;
			if (*qlen && !over && ++ni_burst < ni_burst_limit(mb) &&
			    (!cost[macid] || credit[macid] > 0 ||
			     next_peer[macid] == node)) {
				mb->peer_head = node;
			} else {
				ni_burst = 0;
				mb->tid_cursor = (tid + 1) & 7;
				mb->peer_head = next_peer[macid];
			}
			if (!*peer_q) {
				credit[macid] = 0;
				if (next_peer[macid] == node) {
					mb->peer_head = 0;
				} else {
					next_peer[prev_peer[macid] - 1] = next_peer[macid];
					prev_peer[next_peer[macid] - 1] = prev_peer[macid];
				}
			}
			tim_update(mb, mem, macid);
			if (drop && mb->waiters)
				raise_event(mb);
			if (drop || over)
				return 0;
			tbl(mem, WFO_TX_PEER_SENT)[macid] += frames;
			tbl(mem, WFO_TX_PEER_SENT_TIDS)[macid] |= BIT(tid);
			return frames;
		}
		node = next_peer[macid];
	} while (node != first);
	if (skipped && ++passes < AIRTIME_PASSES) {
		skipped = 0;
		goto again;
	}
	return 0;
}

/*
 * Push the BIDs of completed and dropped frames back to the NI EQ. A
 * frame's chain is released together; if EQ credit runs out midway the
 * rest stays with the owner slot for the next turn.
 */
void __hi ni_recycle(volatile struct wfo_tx_mbox *mb, u8 *mem)
{
	volatile u32 *push = ni_reg(mb->eq_push);
	u32 eq = mb->eq, recycled = 0, released = 0, credit = 0;
	u32 dropped, cons, slot, bid, next, n, macid, tid;
	volatile u32 *own;

	for (;;) {
		dropped = mb->ni_discard;
		cons = mb->ni_compl_read;
		if (!dropped && cons == mb->ni_compl_write)
			break;
		sync();
		slot = dropped ? dropped - 1 : tbl(mem, WFO_TX_NI_COMPLETIONS)[cons];
		own = vtbl(mem, WFO_TX_NI_OWNERS + slot * 8);
		bid = own[0];
		n = 0;
		if (!credit)
			credit = *ni_reg(NI_EQ_CREDIT(eq)) & NI_EQ_CREDIT_MASK;
		while (credit && (push[0] & NI_EQ_PUSH_READY)) {
			next = *(u32 *)kseg1(bid);
			push[1] = bid | eq;
			bid = next;
			n++;
			credit--;
			sync();
			if (!bid)
				break;
		}
		if (!n)
			break;
		own[0] = bid;
		recycled += n;
		macid = WFO_GET(WFO_OWN_MACID, own[1]);
		tid = tbl(mem, WFO_TX_NI_TIDS)[slot] & 7;
		if (macid) {
			tbl(mem, WFO_TX_PS_PENDING)[macid * 8 + tid] -= n;
			tim_update(mb, mem, macid);
		}
		if (bid)
			break;
		if (!dropped && macid)
			tbl(mem, WFO_TX_NI_AC_PENDING)[macid * 4 + tid_ac[tid]]--;
		own[1] = 0;
		released++;
		if (dropped) {
			mb->ni_discard = 0;
			continue;
		}
		wp_release(mem, tbl(cached(mem), WFO_TX_NI_COOKIES)[slot]);
		owner_put(mem, slot);
		mb->ni_compl_read = (cons + 1) & WFO_NI_COMPLETION_MASK;
	}
	if (recycled)
		mb->ni_recycled += recycled;
	if (released)
		mb->ni_inflight -= released;
}

/* Return all NI TID-queued BIDs back to the EQ during pause/teardown. */
u32 __hi ni_drain_all(volatile struct wfo_tx_mbox *mb, u8 *mem)
{
	volatile u32 *push = ni_reg(mb->eq_push);
	u32 eq = mb->eq, credit, q, bid, next, recycled = 0;

	if (!mb->ni_enable)
		return 1;
	if (mb->ni_inflight)
		ni_recycle(mb, mem);
	if (!mb->ni_queued) {
		mb->peer_head = 0;
		return 1;
	}

	credit = *ni_reg(NI_EQ_CREDIT(eq)) & NI_EQ_CREDIT_MASK;
	for (q = 0; q < 128 * 8; q++) {
		u32 *head = tbl(cached(mem), WFO_TX_TID_HEAD) + q;
		u32 macid = q >> 3, *aq;

		while ((bid = *head)) {
			if (!credit)
				credit = *ni_reg(NI_EQ_CREDIT(eq)) &
					 NI_EQ_CREDIT_MASK;
			if (!credit || !(push[0] & NI_EQ_PUSH_READY)) {
				if (recycled)
					mb->ni_recycled += recycled;
				return 0;
			}
			next = *(u32 *)kseg1(bid);
			*(u32 *)kseg1(bid) = 0;
			push[1] = bid | eq;
			credit--;
			sync();
			*head = next;
			tbl(mem, WFO_TX_TID_QUEUED)[q]--;
			tbl(mem, WFO_TX_PEER_QUEUED)[macid]--;
			mb->ni_queued--;
			if (macid)
				tbl(mem, WFO_TX_PS_PENDING)[q]--;
			recycled++;
			mb->ni_ps_discards++;
			if (macid)
				tbl(mem, WFO_TX_PEER_DROPS)[macid]++;
			if (!next) {
				tbl(cached(mem), WFO_TX_TID_TAIL)[q] = 0;
				tbl(cached(mem), WFO_TX_TID_ACTIVE)[macid] &=
					~BIT(q & 7);
				if (macid)
					tim_update(mb, mem, macid);
			}
		}
		aq = tbl(mem, WFO_TX_AMSDU_QUEUES + q * 16);
		aq[WFO_AQ_BYTES] = 0;
		aq[WFO_AQ_START] = 0;
		aq[WFO_AQ_ARMED] = 0;
		aq[WFO_AQ_DRAIN] = 0;
	}
	if (recycled)
		mb->ni_recycled += recycled;
	mb->peer_head = 0;
	return 1;
}
