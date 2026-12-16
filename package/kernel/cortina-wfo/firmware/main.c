// SPDX-License-Identifier: GPL-2.0-only
/*
 * PE main loop. PE0 runs pe-rx.bin (RX contexts) and PE1 runs pe-tx.bin
 * (TX/NI contexts); each core alternates across up to two radio contexts.
 */
#include "pe.h"

#if defined(WFO_PE_RX) == defined(WFO_PE_TX)
#error "Define exactly one of WFO_PE_RX or WFO_PE_TX"
#endif

#ifdef WFO_PE_RX
typedef volatile struct wfo_rx_mbox mbox_t;
#else
typedef volatile struct wfo_tx_mbox mbox_t;
#endif

#define CCTL_DWB_INVAL		BIT(9)
#define NS_PER_SEC		1000000000U
#define WINDOW_NS		200000000U
#define IDLE_SAMPLE_POLLS	2048
#define STUCK_CLOCK_LOOPS	200
#define STAGE_HOLD_US		120

struct slot {
	u32 ctx;
	u32 gen;
	u32 cmd;
#ifdef WFO_PE_RX
	u32 rx_polls;
#else
	u32 stage_tsf;	/* TSF when the first NI request was staged */
	u32 arm_staged;	/* a host request waits in the staging ring */
#endif
};

union role_priv {
#ifdef WFO_PE_RX
	u32 unused;
#else
	u32 staged[2][WFO_TX_PUBLISH_SLOTS][WFO_REQ_MAX_WORDS];
#endif
};

struct load {
	u32 start;
	u32 last;
	u32 busy;
	u32 stuck;
	u32 now;	/* clock sampled at the end of busy work */
	u32 have_now;
};

static inline u32 ptp_ns(void)
{
	return rd32(PTP_TIMER) & PTP_NS_MASK;
}

static inline u32 ns_since(u32 now, u32 then)
{
	return now >= then ? now - then : now + NS_PER_SEC - then;
}

/*
 * Write back and invalidate the whole data cache by toggling the CCTL
 * write-back bit, then drain through an uncached load. Used before the host
 * sees an acknowledgement and before a newly attached context is read.
 */
static void __hi dcache_flush(void)
{
	u32 cctl, idle;

	__asm__ volatile("mfc0 %0, $20" : "=r"(cctl));
	idle = cctl & ~CCTL_DWB_INVAL;
	__asm__ volatile(
		"sync\n\t"
		"mtc0	%0, $20\n\t"
		"nop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\t"
		"mtc0	%1, $20\n\t"
		"nop\n\tnop\n\tnop\n\tnop\n\tnop\n\tnop\n\t"
		"lw	$zero, 0(%2)\n\t"
		"sync"
		:: "r"(idle), "r"(idle | CCTL_DWB_INVAL), "r"(KSEG1)
		: "memory");
}

void copy_bytes(u8 *dst, const u8 *src, u32 len)
{
	u32 i;

	for (i = 0; i + 4 <= len; i += 4)
		put_u32(dst + i, get_u32(src + i));
	for (; i < len; i++)
		dst[i] = src[i];
}

#ifdef WFO_PE_TX
/*
 * One soft IRQ line serves both cores, so PE1 raises it for its own
 * context and for the paired PE0 context. A new interrupt goes out only
 * once the host has acknowledged the previous generation.
 */
static void __vec_slack event_flush(mbox_t *mb)
{
	u32 *notify, now;
	volatile u32 *irq;

	if (!mb->event_addr)
		return;
	notify = tbl(ctx_mem(mb), WFO_TX_NOTIFY_TIME);
	if (notify[1]) {
		now = tsf_low(mb);
		/* The host samples TX activity at 10 ms resolution. */
		if (now - notify[0] >= 10000) {
			notify[0] = now;
			notify[1] = 0;
			raise_event(mb);
		}
	}
	if (mb->event_gen != mb->event_ack ||
	    mb->event_gen == mb->event_count)
		return;
	irq = (volatile u32 *)mb->event_addr;
	mb->event_gen = mb->event_count;
	sync();
	*irq = 1;
}
#endif

static u32 __attribute__((noinline)) permille(u32 busy, u32 total)
{
	u32 p;

	if (!total)
		return 0;
	if (busy >= total)
		return 1000;
	if (busy > 0x400000) {
		total >>= 8;
		p = total ? (busy >> 8) * 1000 / total : 0;
	} else {
		p = busy * 1000 / total;
	}
	return p > 1000 ? 1000 : p;
}

static void __hi load_publish(volatile u32 *eng, u32 window, u32 busy,
			      u32 uptime_ms)
{
	eng[WFO_ENG_WINDOW_CYCLES] = window;
	eng[WFO_ENG_BUSY_CYCLES] = busy;
	eng[WFO_ENG_UTIL_PERMILLE] = permille(busy, window);
	eng[WFO_ENG_UPTIME_MS] = eng[WFO_ENG_UPTIME_MS] + uptime_ms;
	sync();
	eng[WFO_ENG_HEARTBEAT] = eng[WFO_ENG_HEARTBEAT] + 1;
}

static void __attribute__((noinline)) load_sample(volatile u32 *eng, struct load *ld, u32 now)
{
	u32 elapsed;

	if (now == ld->last) {
		/* A stopped PTP clock still advances the heartbeat. */
		if (++ld->stuck >= STUCK_CLOCK_LOOPS) {
			load_publish(eng, 0, 0, STUCK_CLOCK_LOOPS);
			ld->busy = 0;
			ld->stuck = 0;
		}
		return;
	}
	ld->last = now;
	ld->stuck = 0;
	elapsed = ns_since(now, ld->start);
	if (elapsed < WINDOW_NS)
		return;
	load_publish(eng, elapsed, ld->busy, elapsed / 1000000);
	ld->busy = 0;
	ld->start = now;
}

static inline void load_add(struct load *ld, u32 then)
{
	u32 dt;

	ld->now = ptp_ns();
	ld->have_now = 1;
	dt = ns_since(ld->now, then);
	if (dt < WINDOW_NS)
		ld->busy += dt;
}

#ifdef WFO_PE_RX
static inline void rx_turn(mbox_t *mb, const u32 *bufs)
{
	rx_capture(mb, bufs);
	rx_process(mb, bufs);
}

/* Returns whether the RX turn moved any work cursor. */
static u32 __hi rx_service(mbox_t *mb, const u32 *bufs, struct slot *s,
			   struct load *ld)
{
	u32 rd = mb->work_read, wr = mb->work_write;
	u32 proc = mb->work_process, vp = mb->vp_write;
	u32 id = tbl(ctx_mem(mb), WFO_RX_SLOT_MAP)[mb->rxq_cons];
	u32 info = *(volatile u32 *)kseg1(bufs[id]);
	u32 t0;

	if (rd != wr || proc != wr ||
	    WFO_GET(WFO_RXI_TAG, info) == next_tag(mb->rxq_tag)) {
		t0 = ptp_ns();
		rx_turn(mb, bufs);
		if (mb->work_read == rd && mb->work_write == wr &&
		    mb->work_process == proc && mb->vp_write == vp)
			return 0;
		load_add(ld, t0);
		return 1;
	}
	if (++s->rx_polls & 15)
		return 0;
	/* Poll an idle ring now and then for RDU and NI completions. */
	rx_turn(mb, bufs);
	return mb->work_read != rd || mb->work_write != wr ||
	       mb->work_process != proc || mb->vp_write != vp;
}

static inline void slot_init(struct slot *s)
{
	s->ctx = s->gen = s->cmd = 0;
	s->rx_polls = 0;
}

static inline void slot_attach_reset(struct slot *s)
{
	s->cmd = 0;
}

static inline u32 role_pause(mbox_t *mb, struct slot *s,
			     union role_priv *priv, u32 idx, u32 cmd)
{
	(void)mb;
	(void)s;
	(void)priv;
	(void)idx;
	(void)cmd;
	return 1;
}

static inline void role_start(mbox_t *mb, union role_priv *priv,
			      u32 idx, u32 cmd)
{
	(void)mb;
	(void)priv;
	(void)idx;
	(void)cmd;
}

static inline u32 role_service(mbox_t *mb, struct slot *s,
			       union role_priv *priv, u32 idx, struct load *ld)
{
	(void)priv;
	(void)idx;
	if (!mb->addr_dma)
		return 0;
	return rx_service(mb, kseg1(mb->addr_dma), s, ld);
}
#else
/* Whether a TX turn has anything to do, so that it counts as busy time. */
static u32 __hi tx_pending(mbox_t *mb, u32 cons)
{
	u32 tag, info, epp;

	if (cons != mb->req_prod ||
	    mb->publish_write != mb->publish_read ||
	    mb->ni_queued)
		return 1;
	if (mb->ni_inflight &&
	    (mb->ni_discard ||
	     mb->ni_compl_read != mb->ni_compl_write))
		return 1;
	if (mb->rpq_dma) {
		tag = next_tag(mb->rpq_tag);
		info = *(volatile u32 *)kseg1(mb->rpq_dma +
					      mb->rpq_cons * WFO_RPQ_BUFFER_BYTES);
		if (WFO_GET(WFO_RXI_TAG, info) == tag)
			return 1;
	}
	if (mb->ni_enable && !mb->ni_discard) {
		epp = mb->epp_wrptr - NI_EPP_WRPTR;
		if ((*ni_reg(NI_EPP_STATUS + ((epp >> 5) & ~3U)) >> ((epp >> 2) & 31)) & 255)
			return 1;
	}
	return 0;
}

static inline u32 tx_staged(mbox_t *mb)
{
	return (mb->publish_write - mb->publish_read) &
	       (WFO_TX_PUBLISH_SLOTS - 1);
}

/*
 * Publish staged requests when a host request is among them, when half the
 * staging ring is used, when the head's DMA ring is idle, or after a short
 * hold that lets NI frames for a busy ring share one doorbell.
 */
static void tx_flush_staged(mbox_t *mb, struct slot *s,
			    u32 (*staged)[WFO_REQ_MAX_WORDS])
{
	u32 n = tx_staged(mb), now, ring;

	if (!n)
		return;
	if (s->arm_staged || n >= WFO_TX_PUBLISH_SLOTS / 2) {
		tx_publish(mb, WFO_TX_PUBLISH_SLOTS, staged);
		if (!tx_staged(mb))
			s->arm_staged = 0;
		return;
	}
	now = tsf_low(mb);
	ring = staged[mb->publish_read][1] & WFO_REQ1_RING;
	if (txbd_hw_idx(mb, ring) == mb->ring_prod[ring] ||
	    now - s->stage_tsf >= STAGE_HOLD_US)
		tx_publish(mb, WFO_TX_PUBLISH_SLOTS, staged);
}

/*
 * Stage host requests, then selected NI frames once the host ring is
 * empty, at most TX_BURST per turn. Only the host requests up to @prod,
 * sampled before the barrier, are taken this turn.
 */
static u32 tx_stage(mbox_t *mb, struct slot *s,
		    u32 (*staged)[WFO_REQ_MAX_WORDS], u32 cons, u32 prod)
{
	u8 *mem = ctx_mem(mb);
	u32 burst, wr, n, i;
	const u32 *req;
	u32 *out;

	sync();
	for (burst = 0; burst < TX_BURST; burst++) {
		wr = mb->publish_write;
		if (((wr + 1) & (WFO_TX_PUBLISH_SLOTS - 1)) == mb->publish_read)
			break;
		out = staged[wr];
		if (cons == prod) {
			if (!mb->ni_enable)
				break;
			if (!burst || mb->ni_queued < 8)
				ni_ingest(mb, mem);
			if (!ni_select(mb, mem, out))
				break;
			if (wr == mb->publish_read)
				s->stage_tsf = tsf_low(mb);
		} else {
			req = (const u32 *)(mem + WFO_TX_REQ_RING + cons * WFO_TX_REQ_BYTES);
			n = req_words(WFO_GET(WFO_REQ2_SEGS, req[2]));
			for (i = 0; i < n; i++)
				out[i] = req[i];
			cons = (cons + 1) & (WFO_TX_REQ_ENTRIES - 1);
			s->arm_staged = 1;
		}
		mb->publish_write = (wr + 1) & (WFO_TX_PUBLISH_SLOTS - 1);
	}
	return cons;
}

/* Returns whether the TX turn moved any cursor or counter. */
static u32 __hi tx_service(mbox_t *mb, struct slot *s,
			   u32 (*staged)[WFO_REQ_MAX_WORDS], struct load *ld)
{
	u8 *mem = ctx_mem(mb);
	u32 first = mb->req_cons, cons = first;
	u32 rpq, rec, sent, comp, rpt, queued, pw, pr, prod, busy, t0;

	if (mb->pe0_mbox)
		event_flush(kseg1(mb->pe0_mbox));
	rpq = mb->rpq_cons;
	rec = mb->ni_recycled;
	sent = mb->ni_sent;
	comp = mb->ni_compl_write;
	rpt = mb->ni_reported;
	queued = mb->ni_queued;
	pw = mb->publish_write;
	pr = mb->publish_read;
	busy = tx_pending(mb, cons);
	t0 = busy ? ptp_ns() : 0;

	tx_report(mb, mem);
	event_flush(mb);
	if (mb->ni_enable)
		ni_ps_scan(mb, mem);
	if (mb->ni_inflight)
		ni_recycle(mb, mem);
	prod = mb->req_prod;
	/* An idle radio without NI offload has nothing to stage or publish. */
	if (mb->ni_enable || cons != prod || tx_staged(mb)) {
		cons = tx_stage(mb, s, staged, cons, prod);
		if (cons != first) {
			sync();
			mb->req_cons = cons;
		}
		tx_flush_staged(mb, s, staged);
	}
	if (mb->rpq_cons == rpq && mb->ni_recycled == rec &&
	    cons == first && mb->publish_write == pw &&
	    mb->publish_read == pr && mb->ni_queued == queued &&
	    mb->ni_sent == sent && mb->ni_compl_write == comp &&
	    mb->ni_reported == rpt)
		return 0;
	if (busy)
		load_add(ld, t0);
	return 1;
}

static inline void slot_init(struct slot *s)
{
	s->ctx = s->gen = s->cmd = 0;
	s->stage_tsf = s->arm_staged = 0;
}

static inline void slot_attach_reset(struct slot *s)
{
	s->cmd = 0;
	s->arm_staged = 0;
}

static inline u32 role_pause(mbox_t *mb, struct slot *s,
			     union role_priv *priv, u32 idx, u32 cmd)
{
	/* PE1 publishes staged requests and drains queued NI BIDs before pause. */
	if (!(cmd & WFO_CMD_RUN)) {
		tx_publish(mb, WFO_TX_PUBLISH_SLOTS, priv->staged[idx]);
		if (tx_staged(mb))
			return 0;
		s->arm_staged = 0;
		tx_report(mb, ctx_mem(mb));
		if (!ni_drain_all(mb, ctx_mem(mb)))
			return 0;
	}
	return 1;
}

static inline void role_start(mbox_t *mb, union role_priv *priv,
			      u32 idx, u32 cmd)
{
	(void)mb;
	(void)priv;
	(void)idx;
	(void)cmd;
}

static inline u32 role_service(mbox_t *mb, struct slot *s,
			       union role_priv *priv, u32 idx, struct load *ld)
{
	return tx_service(mb, s, priv->staged[idx], ld);
}
#endif

static void attach(mbox_t *mb)
{
	sync();
	mb->magic = WFO_MBOX_MAGIC;
}

void __attribute__((section(".text.main"), used)) pe_main(volatile u32 *eng)
{
	struct slot slots[2];
	struct load ld;
	union role_priv priv;
	u32 idx = 1, idle = 0, cp0, gen, cmd, work, i;
	mbox_t *mb;
	struct slot *s;

	/* No memset in a freestanding image */
	for (i = 0; i < 2; i++)
		slot_init(&slots[i]);

	__asm__ volatile("mfc0 %0, $15" : "=r"(cp0));
	eng[WFO_ENG_PRID] = cp0;
	__asm__ volatile("mfc0 %0, $12" : "=r"(cp0));
	eng[WFO_ENG_PRID + 1] = cp0;
	__asm__ volatile("mfc0 %0, $16" : "=r"(cp0));
	eng[WFO_ENG_PRID + 2] = cp0;
	__asm__ volatile("mfc0 %0, $16, 1" : "=r"(cp0));
	eng[WFO_ENG_PRID + 3] = cp0;
	eng[WFO_ENG_PEDIV] = rd32(GLB_PEDIV);
	for (i = WFO_ENG_HEARTBEAT; i <= WFO_ENG_UTIL_PERMILLE; i++)
		eng[i] = 0;
	sync();
	eng[WFO_ENG_MAGIC] = WFO_MBOX_MAGIC;

	ld.start = ld.last = ptp_ns();
	ld.busy = ld.stuck = 0;
	for (;;) {
		work = 0;
		ld.have_now = 0;
		idx ^= 1;
		s = &slots[idx];
		/* Only a generation change attaches or detaches a context. */
		gen = eng[WFO_ENG_CTX_GEN(idx)];
		if (gen != s->gen) {
			dcache_flush();
			sync();
			s->ctx = eng[WFO_ENG_CTX(idx)];
			s->gen = gen;
			slot_attach_reset(s);
			eng[WFO_ENG_CTX_ACK(idx)] = gen;
		}
		if (!s->ctx)
			goto sample;
		mb = (mbox_t *)s->ctx;
		if (!mb->magic)
			attach(mb);
		cmd = mb->cmd;
		if (cmd != s->cmd) {
			if (!role_pause(mb, s, &priv, idx, cmd))
				goto sample;
			dcache_flush();
			role_start(mb, &priv, idx, cmd);
			sync();
			mb->cmd_ack = cmd;
			s->cmd = cmd;
		}
		if (!(cmd & WFO_CMD_RUN))
			goto sample;
		work = role_service(mb, s, &priv, idx, &ld);
sample:
		if (work) {
			idle = 0;
			load_sample(eng, &ld, ld.have_now ? ld.now : ptp_ns());
		} else if (++idle >= IDLE_SAMPLE_POLLS) {
			idle = 0;
			load_sample(eng, &ld, ptp_ns());
		}
	}
}
