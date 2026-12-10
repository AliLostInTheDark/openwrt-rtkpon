// SPDX-License-Identifier: GPL-2.0-only
/*
 * PE main loop. Each core serves up to two radio contexts, alternating
 * between them. A context is either a TX (PE1) or an RX (PE0) context; the
 * host tells them apart by WFO_TXM_RX_ADDR_DMA.
 */
#include "pe.h"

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
	u32 rx_polls;
	u32 stage_tsf;	/* TSF when the first NI request was staged */
	u32 arm_staged;	/* a host request waits in the staging ring */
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

/*
 * One soft IRQ line serves both cores, so PE1 raises it for its own
 * context and for the paired PE0 context. A new interrupt goes out only
 * once the host has acknowledged the previous generation.
 */
static void __vec_slack event_flush(volatile u32 *mb)
{
	u32 *notify, now;
	volatile u32 *irq;

	if (!mb[WFO_MB_EVENT_ADDR])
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
	if (mb[WFO_MB_EVENT_GEN] != mb[WFO_MB_EVENT_ACK] ||
	    mb[WFO_MB_EVENT_GEN] == mb[WFO_MB_EVENT_COUNT])
		return;
	irq = (volatile u32 *)mb[WFO_MB_EVENT_ADDR];
	mb[WFO_MB_EVENT_GEN] = mb[WFO_MB_EVENT_COUNT];
	sync();
	*irq = 1;
}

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

static void __hi load_sample(volatile u32 *eng, struct load *ld, u32 now)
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

static inline void rx_turn(volatile u32 *mb, const u32 *bufs)
{
	rx_capture(mb, bufs);
	rx_process(mb, bufs);
}

/* Returns whether the RX turn moved any work cursor. */
static u32 __hi rx_service(volatile u32 *mb, const u32 *bufs, struct slot *s,
			   struct load *ld)
{
	u32 rd = mb[WFO_RXM_WORK_READ], wr = mb[WFO_RXM_WORK_WRITE];
	u32 proc = mb[WFO_RXM_WORK_PROCESS], vp = mb[WFO_RXM_VP_WRITE];
	u32 id = tbl(ctx_mem(mb), WFO_RX_SLOT_MAP)[mb[WFO_RXM_RXQ_CONS]];
	u32 info = *(volatile u32 *)kseg1(bufs[id]);
	u32 t0;

	if (rd != wr || proc != wr ||
	    WFO_GET(WFO_RXI_TAG, info) == next_tag(mb[WFO_RXM_RXQ_TAG])) {
		t0 = ptp_ns();
		rx_turn(mb, bufs);
		if (mb[WFO_RXM_WORK_READ] == rd && mb[WFO_RXM_WORK_WRITE] == wr &&
		    mb[WFO_RXM_WORK_PROCESS] == proc && mb[WFO_RXM_VP_WRITE] == vp)
			return 0;
		load_add(ld, t0);
		return 1;
	}
	if (++s->rx_polls & 15)
		return 0;
	/* Poll an idle ring now and then for RDU and NI completions. */
	rx_turn(mb, bufs);
	return mb[WFO_RXM_WORK_READ] != rd || mb[WFO_RXM_WORK_WRITE] != wr ||
	       mb[WFO_RXM_WORK_PROCESS] != proc || mb[WFO_RXM_VP_WRITE] != vp;
}

/* Whether a TX turn has anything to do, so that it counts as busy time. */
static u32 __hi tx_pending(volatile u32 *mb, u32 cons)
{
	u32 tag, info, epp;

	if (cons != mb[WFO_TXM_REQ_PROD] ||
	    mb[WFO_TXM_PUBLISH_WRITE] != mb[WFO_TXM_PUBLISH_READ] ||
	    mb[WFO_TXM_NI_QUEUED])
		return 1;
	if (mb[WFO_TXM_NI_INFLIGHT] &&
	    (mb[WFO_TXM_NI_DISCARD] ||
	     mb[WFO_TXM_NI_COMPL_READ] != mb[WFO_TXM_NI_COMPL_WRITE]))
		return 1;
	if (mb[WFO_TXM_RPQ_DMA]) {
		tag = next_tag(mb[WFO_TXM_RPQ_TAG]);
		info = *(volatile u32 *)kseg1(mb[WFO_TXM_RPQ_DMA] +
					      mb[WFO_TXM_RPQ_CONS] * WFO_RPQ_BUFFER_BYTES);
		if (WFO_GET(WFO_RXI_TAG, info) == tag)
			return 1;
	}
	if (mb[WFO_TXM_NI_ENABLE] && !mb[WFO_TXM_NI_DISCARD]) {
		epp = mb[WFO_TXM_EPP_WRPTR] - NI_EPP_WRPTR;
		if ((*ni_reg(NI_EPP_STATUS + ((epp >> 5) & ~3U)) >> ((epp >> 2) & 31)) & 255)
			return 1;
	}
	return 0;
}

static inline u32 tx_staged(volatile u32 *mb)
{
	return (mb[WFO_TXM_PUBLISH_WRITE] - mb[WFO_TXM_PUBLISH_READ]) &
	       (WFO_TX_PUBLISH_SLOTS - 1);
}

/*
 * Publish staged requests when a host request is among them, when half the
 * staging ring is used, when the head's DMA ring is idle, or after a short
 * hold that lets NI frames for a busy ring share one doorbell.
 */
static void tx_flush_staged(volatile u32 *mb, struct slot *s,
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
	ring = staged[mb[WFO_TXM_PUBLISH_READ]][1] & WFO_REQ1_RING;
	if (txbd_hw_idx(mb, ring) == mb[WFO_TXM_RING_PROD(ring)] ||
	    now - s->stage_tsf >= STAGE_HOLD_US)
		tx_publish(mb, WFO_TX_PUBLISH_SLOTS, staged);
}

/*
 * Stage host requests, then selected NI frames once the host ring is
 * empty, at most TX_BURST per turn. Only the host requests up to @prod,
 * sampled before the barrier, are taken this turn.
 */
static u32 tx_stage(volatile u32 *mb, struct slot *s,
		    u32 (*staged)[WFO_REQ_MAX_WORDS], u32 cons, u32 prod)
{
	u8 *mem = ctx_mem(mb);
	u32 burst, wr, n, i;
	const u32 *req;
	u32 *out;

	sync();
	for (burst = 0; burst < TX_BURST; burst++) {
		wr = mb[WFO_TXM_PUBLISH_WRITE];
		if (((wr + 1) & (WFO_TX_PUBLISH_SLOTS - 1)) == mb[WFO_TXM_PUBLISH_READ])
			break;
		out = staged[wr];
		if (cons == prod) {
			if (!mb[WFO_TXM_NI_ENABLE])
				break;
			if (!burst || mb[WFO_TXM_NI_QUEUED] < 8)
				ni_ingest(mb, mem);
			if (!ni_select(mb, mem, out))
				break;
			if (wr == mb[WFO_TXM_PUBLISH_READ])
				s->stage_tsf = tsf_low(mb);
		} else {
			req = (const u32 *)(mem + WFO_TX_REQ_RING + cons * WFO_TX_REQ_BYTES);
			n = req_words(WFO_GET(WFO_REQ2_SEGS, req[2]));
			for (i = 0; i < n; i++)
				out[i] = req[i];
			cons = (cons + 1) & (WFO_TX_REQ_ENTRIES - 1);
			s->arm_staged = 1;
		}
		mb[WFO_TXM_PUBLISH_WRITE] = (wr + 1) & (WFO_TX_PUBLISH_SLOTS - 1);
	}
	return cons;
}

/* Returns whether the TX turn moved any cursor or counter. */
static u32 __hi tx_service(volatile u32 *mb, struct slot *s,
			   u32 (*staged)[WFO_REQ_MAX_WORDS], struct load *ld)
{
	u8 *mem = ctx_mem(mb);
	u32 first = mb[WFO_TXM_REQ_CONS], cons = first;
	u32 rpq, rec, sent, comp, rpt, queued, pw, pr, prod, busy, t0;

	if (mb[WFO_TXM_PE0_MBOX])
		event_flush(kseg1(mb[WFO_TXM_PE0_MBOX]));
	rpq = mb[WFO_TXM_RPQ_CONS];
	rec = mb[WFO_TXM_NI_RECYCLED];
	sent = mb[WFO_TXM_NI_SENT];
	comp = mb[WFO_TXM_NI_COMPL_WRITE];
	rpt = mb[WFO_TXM_NI_REPORTED];
	queued = mb[WFO_TXM_NI_QUEUED];
	pw = mb[WFO_TXM_PUBLISH_WRITE];
	pr = mb[WFO_TXM_PUBLISH_READ];
	busy = tx_pending(mb, cons);
	t0 = busy ? ptp_ns() : 0;

	tx_report(mb, mem);
	event_flush(mb);
	if (mb[WFO_TXM_NI_ENABLE])
		ni_ps_scan(mb, mem);
	if (mb[WFO_TXM_NI_INFLIGHT])
		ni_recycle(mb, mem);
	prod = mb[WFO_TXM_REQ_PROD];
	/* An idle radio without NI offload has nothing to stage or publish. */
	if (mb[WFO_TXM_NI_ENABLE] || cons != prod || tx_staged(mb)) {
		cons = tx_stage(mb, s, staged, cons, prod);
		if (cons != first) {
			sync();
			mb[WFO_TXM_REQ_CONS] = cons;
		}
		tx_flush_staged(mb, s, staged);
	}
	if (mb[WFO_TXM_RPQ_CONS] == rpq && mb[WFO_TXM_NI_RECYCLED] == rec &&
	    cons == first && mb[WFO_TXM_PUBLISH_WRITE] == pw &&
	    mb[WFO_TXM_PUBLISH_READ] == pr && mb[WFO_TXM_NI_QUEUED] == queued &&
	    mb[WFO_TXM_NI_SENT] == sent && mb[WFO_TXM_NI_COMPL_WRITE] == comp &&
	    mb[WFO_TXM_NI_REPORTED] == rpt)
		return 0;
	if (busy)
		load_add(ld, t0);
	return 1;
}

static void attach(volatile u32 *eng, volatile u32 *mb)
{
	u32 i;

	for (i = WFO_MB_ENG_COPY; i < WFO_MB_ENG_COPY_END; i++)
		mb[i] = eng[i];
	sync();
	mb[WFO_MB_MAGIC] = WFO_MBOX_MAGIC;
}

void __attribute__((section(".text.main"), used)) pe_main(volatile u32 *eng)
{
	struct slot slots[2];
	struct load ld;
	/* PE0 keeps its RX buffer addresses, PE1 its staged requests. */
	union {
		u32 staged[2][WFO_TX_PUBLISH_SLOTS][WFO_REQ_MAX_WORDS];
		u32 bufs[2][WFO_RX_BUFFERS];
	} priv;
	u32 idx = 1, idle = 0, cp0, gen, cmd, work, i;
	const u32 *bufs;
	volatile u32 *mb;
	struct slot *s;

	/* No memset in a freestanding image */
	for (i = 0; i < 2; i++) {
		s = &slots[i];
		s->ctx = s->gen = s->cmd = 0;
		s->rx_polls = s->stage_tsf = s->arm_staged = 0;
	}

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
	eng[WFO_MB_MAGIC] = WFO_MBOX_MAGIC;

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
			s->cmd = 0;
			s->arm_staged = 0;
			eng[WFO_ENG_CTX_ACK(idx)] = gen;
		}
		if (!s->ctx)
			goto sample;
		mb = (volatile u32 *)s->ctx;
		if (!mb[WFO_MB_MAGIC])
			attach(eng, mb);
		cmd = mb[WFO_MB_CMD];
		if (cmd != s->cmd) {
			/* PE1 publishes everything it staged before a pause. */
			if (!mb[WFO_TXM_RX_ADDR_DMA] && !(cmd & WFO_CMD_RUN)) {
				tx_publish(mb, WFO_TX_PUBLISH_SLOTS, priv.staged[idx]);
				if (tx_staged(mb))
					goto sample;
				s->arm_staged = 0;
			}
			dcache_flush();
			if ((cmd & WFO_CMD_RUN) && mb[WFO_RXM_ADDR_DMA]) {
				sync();
				bufs = kseg1(mb[WFO_RXM_ADDR_DMA]);
				for (i = 0; i < WFO_RX_BUFFERS; i++)
					priv.bufs[idx][i] = bufs[i];
			}
			sync();
			mb[WFO_MB_CMD_ACK] = cmd;
			s->cmd = cmd;
		}
		if (!(cmd & WFO_CMD_RUN))
			goto sample;
		if (mb[WFO_RXM_ADDR_DMA])
			work = rx_service(mb, priv.bufs[idx], s, &ld);
		else
			work = tx_service(mb, s, priv.staged[idx], &ld);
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
