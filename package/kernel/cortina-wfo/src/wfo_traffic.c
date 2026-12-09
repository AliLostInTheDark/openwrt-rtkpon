// SPDX-License-Identifier: GPL-2.0-only
/*
 * Traffic sampler: every 100 ms measure per-peer throughput, pick the
 * A-MSDU policy for each peer, switch WMM quota mode when several ACs are
 * busy, and tune the BE EDCA and TX batching for a dominant peer.
 */
#include <linux/bitfield.h>
#include <linux/build_bug.h>
#include <linux/etherdevice.h>
#include <linux/math64.h>

#include "wfo.h"

/* A-MSDU policy word in WFO_TX_PEER_AMSDU */
#define WFO_AMSDU_BYTES			GENMASK(15, 0)
#define WFO_AMSDU_NUM			GENMASK(23, 16)
#define WFO_AMSDU_BATCH			BIT(24)
#define WFO_AMSDU_SHORT_TIMER		BIT(25)
#define WFO_AMSDU_LIMIT			GENMASK(31, 26)

#define WFO_EDCA(txop, cwmax, cwmin, aifs) \
	((txop) << 16 | (cwmax) << 12 | (cwmin) << 8 | (aifs))

#define WFO_MBPS(kbits)			((kbits) >> 10)

/* Firmware flow record, WFO_TX_FLOWS_PER_PEER of them per peer */
struct wfo_flow {
	u32 key[2];
	u32 hits;
	u32 last_hits;
	u32 time;		/* TSF of the last average update */
	u32 average;		/* hits per 40 ms */
	u32 valid;
	u32 time_high;
};

static_assert(sizeof(struct wfo_flow) == 32);

#define WFO_FLOW_AGE_US			80000
#define WFO_FLOW_ACTIVE_HITS		50

static unsigned int wfo_peer_flows(struct wfo_radio *r, unsigned int macid)
{
	struct wfo_flow flows[WFO_TX_FLOWS_PER_PEER];
	unsigned int i, active = 0;
	u64 now;

	memcpy(flows, wfo_pe1_tbl(r, WFO_TX_PEER_FLOWS + macid * sizeof(flows)),
	       sizeof(flows));
	now = wfo_tsf(r);
	for (i = 0; i < ARRAY_SIZE(flows); i++) {
		u64 time = (u64)flows[i].time_high << 32 | flows[i].time;

		if (flows[i].valid && now - time <= WFO_FLOW_AGE_US &&
		    flows[i].average > WFO_FLOW_ACTIVE_HITS)
			active++;
	}
	return active;
}

static u32 wfo_amsdu_policy(const struct wfo_traffic_peer *p,
			    unsigned int peer_max_subframes)
{
	unsigned int limit = min_t(unsigned int, peer_max_subframes,
				   WFO_AMSDU_MAX_SUBFRAMES);
	u32 tx = WFO_MBPS(p->tx_kbits), rx = WFO_MBPS(p->rx_kbits);
	u32 policy;

	if (limit == 1)
		return 0;
	policy = FIELD_PREP(WFO_AMSDU_BYTES, p->amsdu_bytes) |
		 FIELD_PREP(WFO_AMSDU_NUM, p->amsdu_num) |
		 FIELD_PREP(WFO_AMSDU_LIMIT, limit);
	if (p->bandwidth == CORTINA_WFO_BW_160 && tx > 1300)
		policy |= WFO_AMSDU_BATCH;
	/* Light 5 GHz downlink: flush partial A-MSDUs sooner */
	if (p->band5g && rx > 16 && rx < 680 && tx < 16)
		policy |= WFO_AMSDU_SHORT_TIMER;
	return policy;
}

static void wfo_amsdu_apply(struct wfo_radio *r, unsigned int macid,
			    const struct wfo_traffic_peer *p,
			    const u8 *addr, const u8 *bssid,
			    unsigned int max_subframes)
{
	/* mac80211 reads 0 as "no limit": 1 keeps A-MSDU off */
	u16 limit = p->amsdu_num && p->amsdu_bytes ? p->amsdu_bytes : 1;

	r->host_ops->set_sta_rc_amsdu(r->host_ctx, addr, bssid, limit);
	WRITE_ONCE(*wfo_pe1_peer(r, WFO_TX_PEER_AMSDU, macid),
		   wfo_amsdu_policy(p, max_subframes));
	dma_wmb();
}

static u16 wfo_amsdu_bytes(u8 num)
{
	if (num < 2)
		return 0;
	if (num <= 2)
		return 3793;
	return num <= 4 ? 7433 : 10896;
}

/* Hardware rate codes at or near the top MCS for 1 or 2 streams */
static bool wfo_traffic_high_rate(const struct wfo_traffic_peer *p)
{
	u16 rate = p->rate;

	if (p->smooth_mode == WFO_TRAFFIC_RX || rate == 0x8e || rate == 0x8f ||
	    (rate >= 0x117 && rate <= 0x119) ||
	    (rate >= 0x197 && rate <= 0x19b))
		return true;
	if (p->nss != 1 && WFO_MBPS(p->tx_kbits) <= 300)
		return false;
	return rate == 0x87 || (rate >= 0x107 && rate <= 0x109) ||
	       (rate >= 0x187 && rate <= 0x18b);
}

static void wfo_traffic_amsdu(struct wfo_traffic_peer *p)
{
	u32 tp = WFO_MBPS(p->tx_kbits);
	u8 num;

	if (p->bandwidth == CORTINA_WFO_BW_160 && tp > 1300)
		num = p->max_num <= 4 ? p->max_num : 7;
	else if (p->mode == WFO_TRAFFIC_IDLE)
		num = p->he && p->band5g ? p->max_num : 0;
	else if (tp > (p->band5g ? 600 : 300) || wfo_traffic_high_rate(p))
		num = p->max_num;
	else if (tp > (p->band5g ? 300 : 100))
		num = p->max_num / 2;
	else
		num = 0;
	if (num == 1)
		num = 0;
	p->amsdu_num = num;
	p->amsdu_bytes = wfo_amsdu_bytes(num);
}

static u8 wfo_traffic_mode(u32 tx, u32 rx)
{
	if (tx > 8192 && tx > rx << 3)
		return WFO_TRAFFIC_TX;
	if (rx > 8192 && rx > tx << 3)
		return WFO_TRAFFIC_RX;
	if (tx > 8192 && rx > 8192)
		return WFO_TRAFFIC_BIDIR;
	return WFO_TRAFFIC_IDLE;
}

static u32 wfo_kbits(u32 bytes, u64 elapsed_us)
{
	return div64_u64((u64)bytes * 8 * USEC_PER_SEC, elapsed_us * 1024);
}

static void wfo_traffic_sample(struct wfo_traffic_peer *p, u32 tx, u32 rx,
			       u64 now_ns)
{
	u64 elapsed_us = div_u64(now_ns - p->sample_ns, NSEC_PER_USEC);

	if (!elapsed_us)
		return;
	p->sample_ns = now_ns;
	p->tx_kbits = wfo_kbits(tx - p->tx_seen, elapsed_us);
	p->rx_kbits = wfo_kbits(rx - p->rx_seen, elapsed_us);
	p->tx_seen = tx;
	p->rx_seen = rx;
	p->smooth_tx = p->smooth_tx * 6 / 10 + p->tx_kbits * 4 / 10;
	p->smooth_rx = p->smooth_rx * 6 / 10 + p->rx_kbits * 4 / 10;
	p->mode = wfo_traffic_mode(p->tx_kbits, p->rx_kbits);
	p->smooth_mode = wfo_traffic_mode(p->smooth_tx, p->smooth_rx);
}

static u32 wfo_peer_tx_bytes(struct wfo_radio *r, unsigned int macid)
{
	return r->peers[macid].arm_tx_bytes +
	       READ_ONCE(*(u32 *)wfo_pe1_tbl(r, WFO_TX_PEER_STATS + macid * 8));
}

static u32 wfo_peer_rx_bytes(struct wfo_radio *r, unsigned int macid)
{
	u32 bytes = r->peers[macid].arm_rx_bytes;

	if (r->pe0.memory)
		bytes += READ_ONCE(*(u32 *)wfo_pe0_tbl(r, WFO_RX_PEER_BYTES +
						      macid * 4));
	return bytes;
}

/* Several ACs above 250 frames/s: switch to WMM quota mode, with hysteresis */
static bool wfo_traffic_wmm_update(struct wfo_wmm *w, const u32 ac[WFO_ACS],
				   u64 now_ns)
{
	u64 elapsed_ms = div_u64(now_ns - w->sample_ns, NSEC_PER_MSEC);
	unsigned int i;
	u8 streams = 0;

	if (!elapsed_ms)
		return w->enabled;
	w->sample_ns = now_ns;
	for (i = 0; i < WFO_ACS; i++) {
		streams += (u64)(ac[i] - w->ac_seen[i]) * 1000 >
			   250 * elapsed_ms;
		w->ac_seen[i] = ac[i];
	}
	if (streams > 1) {
		u64 hold_ms = w->hold_ms + elapsed_ms;

		w->hold_ms = hold_ms >= 2500 ? 16500 : hold_ms;
		w->streams = max(w->streams, streams);
		w->enabled = true;
		return true;
	}
	w->hold_ms = w->hold_ms > elapsed_ms ? w->hold_ms - elapsed_ms : 0;
	if (w->hold_ms < 1500) {
		w->hold_ms = 0;
		w->streams = 1;
		w->enabled = false;
	}
	return w->enabled;
}

static u64 wfo_traffic_peer_run(struct wfo_radio *r, unsigned int macid,
				u32 ac[WFO_ACS], u64 now_ns)
{
	struct wfo_traffic_peer *p = &r->peers[macid].traffic;
	struct cortina_wfo_sta_caps caps = {};
	u8 addr[ETH_ALEN], bssid[ETH_ALEN];
	unsigned int tid;

	for (tid = 0; tid < WFO_TIDS; tid++)
		ac[wfo_tid_to_ac[tid]] +=
			READ_ONCE(*wfo_pe1_tid(r, WFO_TX_ACTIVITY, macid, tid));
	wfo_traffic_sample(p, wfo_peer_tx_bytes(r, macid),
			   wfo_peer_rx_bytes(r, macid), now_ns);
	p->rate = READ_ONCE(r->peers[macid].ra_rate);

	wfo_peer_ids(r, macid, addr, bssid);
	if (r->host_ops->get_sta_caps(r->host_ctx, addr, bssid, &caps) &&
	    caps.max_amsdu_len) {
		p->bandwidth = caps.bw;
		p->nss = caps.rx_nss;
		wfo_traffic_amsdu(p);
		wfo_amsdu_apply(r, macid, p, addr, bssid,
				caps.max_amsdu_subframes);
	}
	return (u64)p->tx_kbits + p->rx_kbits;
}

static void wfo_traffic_wmm(struct wfo_radio *r, const u32 ac[WFO_ACS],
			    u64 now_ns)
{
	struct wfo_traffic *t = &r->traffic;
	bool was_wmm = t->wmm.enabled;
	u32 quota = 0;

	if (wfo_traffic_wmm_update(&t->wmm, ac, now_ns))
		quota = (r->slot ? 1024 : 2048) / max_t(u32, t->wmm.streams, 1);
	spin_lock_bh(&r->lock);
	r->tx.wmm_quota = quota;
	spin_unlock_bh(&r->lock);
	WRITE_ONCE(*(u32 *)wfo_pe1_tbl(r, WFO_TX_WMM_QUOTA), quota);
	dma_wmb();

	if (t->wmm.enabled && !was_wmm) {
		t->edca_wmm_saved[0] = wfo_r32(r, WFO_R_EDCA_BE);
		t->edca_wmm_saved[1] = wfo_r32(r, WFO_R_EDCA_BK);
		wfo_w32(r, WFO_R_EDCA_BE, WFO_EDCA_WMM_BE);
	} else if (!t->wmm.enabled && was_wmm) {
		wfo_w32(r, WFO_R_EDCA_BE, t->edca_wmm_saved[0]);
		wfo_w32(r, WFO_R_EDCA_BK, t->edca_wmm_saved[1]);
	}
}

static u32 wfo_traffic_edca(const struct wfo_traffic_peer *p, u16 rx_window,
			    u8 flows, u8 channel_busy, bool *busy)
{
	if (p->rx_kbits > 8192 && p->tx_kbits <= p->rx_kbits * 4)
		return WFO_EDCA_WMM_BE;
	if (p->tx_kbits <= 8192 && p->rx_kbits <= 8192)
		return WFO_EDCA(0x3f, 6, 4, 0x2b);
	if (!p->band5g || (p->vht && !p->he))
		return WFO_EDCA(0x138, 6, 4, 0x1f);
	if (p->bandwidth == CORTINA_WFO_BW_160 && WFO_MBPS(p->tx_kbits) > 1300) {
		if (rx_window && rx_window <= 64)
			return WFO_EDCA(0x178, 6, 6, 0x15);
		return flows == 3 ? WFO_EDCA(0xbc, 6, 4, 0x3f) :
				    WFO_EDCA(0xbc, 8, 6, 0x3f);
	}
	*busy = channel_busy >= 10 || (*busy && channel_busy >= 8);
	if (*busy)
		return WFO_EDCA(0x138, 6, 4, 0x2b);
	if (p->bandwidth == CORTINA_WFO_BW_80 && flows == 1)
		return WFO_EDCA(0x5e, 8, 6, 0x2b);
	return WFO_EDCA(0x5e, 6, 4, 0x2b);
}

static void wfo_edca_be_write(struct wfo_radio *r, u32 edca)
{
	r->traffic.edca_be = edca;
	if (wfo_r32(r, WFO_R_EDCA_BE) != edca)
		wfo_w32(r, WFO_R_EDCA_BE, edca);
}

static void wfo_traffic_tune(struct wfo_radio *r, unsigned int macid,
			     unsigned int peers, unsigned int previous,
			     bool was_wmm)
{
	struct wfo_traffic *t = &r->traffic;
	struct wfo_traffic_peer *p = &r->peers[macid].traffic;
	unsigned int batch_us = WFO_BATCH_US;
	unsigned int batch_frames = WFO_BATCH_FRAMES;
	u32 edca;

	if (macid && p->mode == WFO_TRAFFIC_RX) {
		batch_us = WFO_BATCH_RX_US;
		if (peers == 1 && !t->wmm.enabled && p->he &&
		    p->bandwidth == CORTINA_WFO_BW_160 &&
		    p->rx_kbits > (1024U << 10))
			batch_us = WFO_BATCH_BULK_RX_US;
	}
	if (macid && !t->wmm.enabled) {
		edca = wfo_traffic_edca(p, r->peers[macid].rx_ba0,
					wfo_peer_flows(r, macid),
					r->host_ops->get_channel_busy(r->host_ctx),
					&t->busy);
		if (wfo_is_8852c(r) && p->he &&
		    p->bandwidth == CORTINA_WFO_BW_160 &&
		    edca == WFO_EDCA(0x138, 6, 4, 0x2b) &&
		    p->tx_kbits > (100U << 10)) {
			if (p->rx_kbits >= 1024) {
				edca = WFO_EDCA(0x138, 8, 6, 0x3f);
				batch_frames = WFO_BATCH_BIDIR_FRAMES;
			} else {
				edca = WFO_EDCA(0x1ff, 4, 3, 0x22);
			}
		}
		wfo_edca_be_write(r, edca);
	} else if (!macid && !t->wmm.enabled && (previous || was_wmm) &&
		   t->edca_be_valid) {
		t->busy = false;
		wfo_edca_be_write(r, t->edca_be_saved);
	}
	WRITE_ONCE(r->tx.batch_us, batch_us);
	WRITE_ONCE(r->tx.batch_frames, batch_frames);
}

static void wfo_traffic_work(struct work_struct *work)
{
	struct wfo_radio *r = container_of(to_delayed_work(work),
					   struct wfo_radio, traffic.work);
	unsigned int macid, best = 0, peers = 0;
	unsigned int previous = r->traffic.peer;
	bool was_wmm = r->traffic.wmm.enabled;
	u64 now_ns = ktime_get_ns();
	u64 total = 0, peak = 0;
	u32 ac[WFO_ACS] = {};

	if (!READ_ONCE(r->running) || !READ_ONCE(r->tx_active))
		return;
	if (r->ul.armed && r->pe0.memory &&
	    wfo_pe0_rd(r, WFO_RXM_UL_MSDUS) != r->ul.forwarded_seen)
		wfo_ul_sync(r);

	for (macid = 1; macid < WFO_MACIDS; macid++) {
		u64 tp;

		if (!READ_ONCE(r->peers[macid].authorized))
			continue;
		peers++;
		tp = wfo_traffic_peer_run(r, macid, ac, now_ns);
		total += tp;
		if (tp > peak || (tp == peak && macid == previous)) {
			peak = tp;
			best = macid;
		}
	}
	wfo_traffic_wmm(r, ac, now_ns);

	/* A peer is dominant when it carries at least a quarter of the load */
	macid = peak && peak * 4 >= total ? best : 0;
	WRITE_ONCE(r->traffic.peer, macid);
	wfo_traffic_tune(r, macid, peers, previous, was_wmm);

	if (READ_ONCE(r->running))
		schedule_delayed_work(&r->traffic.work, HZ / 10);
}

void wfo_traffic_init(struct wfo_radio *r)
{
	INIT_DELAYED_WORK(&r->traffic.work, wfo_traffic_work);
}

void wfo_traffic_start(struct wfo_radio *r)
{
	schedule_delayed_work(&r->traffic.work, HZ);
}

void wfo_traffic_stop(struct wfo_radio *r)
{
	cancel_delayed_work_sync(&r->traffic.work);
}

void wfo_traffic_peer_init(struct wfo_radio *r, unsigned int macid,
			   const struct cortina_wfo_sta_caps *caps)
{
	struct wfo_traffic_peer *p = &r->peers[macid].traffic;
	u32 hw_caps = READ_ONCE(*wfo_pe1_peer(r, WFO_TX_PEER_CAPS, macid));

	memset(p, 0, sizeof(*p));
	p->band5g = r->slot == 0;
	p->he = caps->has_he;
	p->vht = caps->has_vht;
	p->bandwidth = caps->bw;
	p->nss = caps->rx_nss;
	p->max_bytes = FIELD_GET(WFO_CAPS_AMSDU_BYTES, hw_caps);
	p->max_num = p->max_bytes > 7433 ? 7 : p->max_bytes > 3793 ? 4 : 2;
	p->amsdu_num = p->max_num;
	p->amsdu_bytes = p->max_bytes;
	p->tx_seen = wfo_peer_tx_bytes(r, macid);
	p->rx_seen = wfo_peer_rx_bytes(r, macid);
	p->sample_ns = ktime_get_ns();
	wfo_amsdu_apply(r, macid, p, caps->addr, caps->bssid,
			caps->max_amsdu_subframes);
}

void wfo_traffic_restore(struct wfo_radio *r)
{
	struct wfo_traffic *t = &r->traffic;

	if (t->wmm.enabled) {
		wfo_w32(r, WFO_R_EDCA_BE, t->edca_wmm_saved[0]);
		wfo_w32(r, WFO_R_EDCA_BK, t->edca_wmm_saved[1]);
	}
	if (t->edca_be_valid)
		wfo_w32(r, WFO_R_EDCA_BE, t->edca_be_saved);
}

void wfo_conf_tx(void *wfo_ctx, u16 ac, u32 val)
{
	struct wfo_radio *r = wfo_ctx;

	if (ac != WFO_AC_BE)
		return;
	r->traffic.edca_be_saved = val;
	r->traffic.edca_be_valid = true;
}
