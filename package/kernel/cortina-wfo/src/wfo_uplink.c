// SPDX-License-Identifier: GPL-2.0-only
/*
 * Uplink shortcut: PE0 forwards protected QoS data of admitted peers straight
 * to the NI. The host seeds the per-(macid, tid) BA/PN state from mac80211
 * and reads back what the PE consumed so mac80211 stays in step.
 */
#include <linux/bitfield.h>
#include <linux/etherdevice.h>
#include <linux/ieee80211.h>
#if IS_ENABLED(CONFIG_CORTINA_NI_WIFI)
#include <linux/soc/cortina/cortina-wifi.h>
#endif

#include "wfo.h"

/* Shortest protected QoS data frame worth seeding a shortcut from */
#define WFO_UL_SEED_MIN_BYTES		54
#define WFO_UL_SEED_FC_MASK		(IEEE80211_FCTL_PROTECTED | \
					 IEEE80211_FCTL_MOREFRAGS | \
					 IEEE80211_FCTL_FROMDS | \
					 IEEE80211_FCTL_TODS | \
					 IEEE80211_FCTL_FTYPE | \
					 IEEE80211_FCTL_STYPE | \
					 IEEE80211_FCTL_VERS)
#define WFO_UL_SEED_QOS_DATA		(IEEE80211_FCTL_PROTECTED | \
					 IEEE80211_FTYPE_DATA | \
					 IEEE80211_STYPE_QOS_DATA)
#define WFO_UL_SNAPSHOT_WORDS		WFO_UL_GUARD

static u32 *wfo_ul_rate(struct wfo_radio *r, unsigned int macid)
{
	return r->ul.states + WFO_UL_PEER_RATE + macid * 4;
}

int wfo_ul_alloc(struct wfo_radio *r)
{
	r->ul.states = dma_alloc_coherent(r->dma_dev, WFO_UL_STATE_BYTES,
					  &r->ul.states_dma, GFP_KERNEL);
	return r->ul.states ? 0 : -ENOMEM;
}

void wfo_ul_free(struct wfo_radio *r)
{
	if (!r->ul.states)
		return;
	dma_free_coherent(r->dma_dev, WFO_UL_STATE_BYTES, r->ul.states,
			  r->ul.states_dma);
	r->ul.states = NULL;
}

void wfo_ul_activate_locked(struct wfo_radio *r, unsigned int macid)
{
	struct wfo_peer *peer = &r->peers[macid];
	u32 *config = wfo_ul_config(r, macid);
	unsigned int tid;

	if (!r->ul.states || !peer->wifi_id || !peer->has_key ||
	    !READ_ONCE(peer->authorized))
		return;
	if (!(READ_ONCE(*config) & WFO_UL_CFG_ADMIT)) {
		for (tid = 0; tid < WFO_UL_TIDS; tid++)
			WRITE_ONCE(wfo_ul_tid(r, macid, tid)[WFO_UL_SN], 0);
		peer->ul_pending_tids = 0;
	}
	dma_wmb();
	WRITE_ONCE(*config, WFO_UL_CFG_ADMIT |
		   FIELD_PREP(WFO_UL_CFG_WIFI_ID, peer->wifi_id) |
		   FIELD_PREP(WFO_UL_CFG_KEYID, peer->keyidx) |
		   FIELD_PREP(WFO_UL_CFG_TRIGGER_TIDS, peer->ul_trigger_tids) |
		   (peer->ap_isolate ? WFO_UL_CFG_AP_ISOLATE : 0) |
		   (peer->use_4addr ? WFO_UL_CFG_4ADDR : 0));
	dma_wmb();
}

void wfo_ul_deactivate(struct wfo_radio *r, unsigned int macid)
{
	mutex_lock(&r->ul.lock);
	if (r->ul.states) {
		WRITE_ONCE(*wfo_ul_config(r, macid), 0);
		dma_wmb();
	}
	mutex_unlock(&r->ul.lock);
}

#if IS_ENABLED(CONFIG_CORTINA_NI_WIFI)
static void wfo_ul_reset_peers(struct wfo_radio *r)
{
	unsigned int macid, tid;

	for (macid = 1; macid < WFO_MACIDS; macid++) {
		struct wfo_peer *peer = &r->peers[macid];

		for (tid = 0; tid < WFO_UL_TIDS; tid++)
			WRITE_ONCE(wfo_ul_tid(r, macid, tid)[WFO_UL_SN], 0);
		WRITE_ONCE(*wfo_ul_rate(r, macid), 0);
		if (peer->has_key && peer->wifi_id && r->pe1.memory &&
		    READ_ONCE(*wfo_pe1_peer(r, WFO_TX_PEER_ROUTE, macid)))
			wfo_ul_activate_locked(r, macid);
	}
}
#endif

void wfo_ul_arm(struct wfo_radio *r)
{
#if IS_ENABLED(CONFIG_CORTINA_NI_WIFI)
	struct wfo_vif *primary;
	u32 vp_read, wifi_id = 0;

	if (!r->ni.active || !r->pe0.memory || !r->ul.states)
		return;

	mutex_lock(&r->ul.lock);
	vp_read = cortina_ni_wifi_vp_read(r->ni.dev, r->slot) &
		  (WFO_NI_UL_ENTRIES - 1);
	r->ni.vp_read = vp_read;
	primary = wfo_vif_primary(r);
	if (primary)
		wifi_id = primary->wifi_id;
	r->ul.default_wifi_id = wifi_id;

	wfo_pe0_wr(r, ul_ring_dma, lower_32_bits(r->ni.uplink_dma));
	wfo_pe0_wr(r, vp_write, vp_read);
	wfo_pe0_wr(r, vp_read, vp_read);
	wfo_pe0_wr(r, vp_released, vp_read);
	wfo_pe0_wr(r, default_wifi_id, wifi_id ?: 1);
	wfo_pe0_wr(r, ul_enable, 1);
	wfo_pe0_wr(r, ul_state_dma, lower_32_bits(r->ul.states_dma));
	wfo_ul_reset_peers(r);
	dma_wmb();
	wfo_pe0_wr(r, vp_reg, WFO_NI_VP_REG(r->ni.vp));
	r->ul.armed = true;
	dma_wmb();
	mutex_unlock(&r->ul.lock);
#endif
}

/* Hand mac80211's current SN and PN of one TID to the PE. */
static bool wfo_ul_publish(struct wfo_radio *r, unsigned int macid,
			   unsigned int tid)
{
	struct wfo_peer *peer = &r->peers[macid];
	u32 *state = wfo_ul_tid(r, macid, tid);
	u16 next;
	u8 pn[6];

	if (!r->host_ops->rx_shortcut_snapshot(r->host_ctx, peer->addr,
					       peer->bssid, macid, tid,
					       &next, pn))
		return false;
	WRITE_ONCE(state[WFO_UL_PN_LOW], (u32)pn[2] << 24 | (u32)pn[3] << 16 |
					 (u32)pn[4] << 8 | pn[5]);
	WRITE_ONCE(state[WFO_UL_PN_HIGH], (u32)pn[0] << 8 | pn[1]);
	dma_wmb();
	WRITE_ONCE(state[WFO_UL_SN], WFO_UL_SN_VALID | next);
	peer->ul_pending_tids &= ~BIT(tid);
	if (peer->ul_inval_ns[tid]) {
		u64 us = div_u64(ktime_get_ns() - peer->ul_inval_ns[tid], 1000);

		r->ul.inval_hist[us < 1000 ? 0 : us < 5000 ? 1 : us < 20000 ? 2 :
				 us < 100000 ? 3 : 4]++;
		peer->ul_inval_ns[tid] = 0;
	}
	return true;
}

static bool wfo_ul_seed_tid(const struct cortina_wfo_rx_meta *meta,
			    unsigned int *tid)
{
	u16 fc = meta->fc;

	if ((fc & (IEEE80211_FCTL_FTYPE | IEEE80211_FCTL_STYPE)) !=
	    (IEEE80211_FTYPE_CTL | IEEE80211_STYPE_BACK_REQ)) {
		if (meta->pkt_size < WFO_UL_SEED_MIN_BYTES ||
		    ((fc & WFO_UL_SEED_FC_MASK) !=
		     (WFO_UL_SEED_QOS_DATA | IEEE80211_FCTL_TODS) &&
		     (fc & WFO_UL_SEED_FC_MASK) !=
		     (WFO_UL_SEED_QOS_DATA | IEEE80211_FCTL_FROMDS) &&
		     (fc & WFO_UL_SEED_FC_MASK) !=
		     (WFO_UL_SEED_QOS_DATA | IEEE80211_FCTL_TODS |
		      IEEE80211_FCTL_FROMDS)) ||
		    (meta->seq_ctrl & IEEE80211_SCTL_FRAG))
			return false;
	}
	*tid = meta->tid;
	return *tid < WFO_UL_TIDS;
}

void wfo_ul_seed(struct wfo_radio *r, const struct cortina_wfo_rx_meta *meta)
{
	unsigned int macid, tid;

	if (!r->ul.armed || !r->ul.states || !meta->is_wifi)
		return;
	if (!wfo_ul_seed_tid(meta, &tid))
		return;

	mutex_lock(&r->ul.lock);
	for (macid = 1; macid < WFO_MACIDS; macid++) {
		struct wfo_peer *peer = &r->peers[macid];

		if (!peer->has_key || !peer->wifi_id)
			continue;
		if (ether_addr_equal(meta->ta, peer->addr) &&
		    (is_zero_ether_addr(peer->bssid) ||
		     ether_addr_equal(meta->bssid, peer->bssid)))
			break;
	}
	if (macid < WFO_MACIDS) {
		struct wfo_peer *peer = &r->peers[macid];
		bool was_pending = peer->ul_pending_tids & BIT(tid);

		peer->ul_pending_tids |= BIT(tid);
		if (!wfo_ul_publish(r, macid, tid)) {
			if (!was_pending) {
				peer->ul_inval_ns[tid] = ktime_get_ns();
				r->ul.inval_eps++;
			}
			WRITE_ONCE(wfo_ul_tid(r, macid, tid)[WFO_UL_SN], 0);
		}
	}
	mutex_unlock(&r->ul.lock);
}

static void wfo_ul_report(struct wfo_radio *r, unsigned int macid,
			  unsigned int tid, const u32 *snap)
{
	struct wfo_peer *peer = &r->peers[macid];
	struct wfo_ul_seen *seen = &peer->ul_seen[tid];
	u32 pn_low = snap[WFO_UL_PN_LOW];
	u32 pn_high = snap[WFO_UL_PN_HIGH];
	u8 pn[6] = {
		pn_high >> 8, pn_high, pn_low >> 24,
		pn_low >> 16, pn_low >> 8, pn_low,
	};
	u32 rx_wd1;

	r->host_ops->rx_shortcut_sync(r->host_ctx, peer->addr, peer->bssid,
				      macid, tid,
				      snap[WFO_UL_SN] & IEEE80211_MAX_SN, pn,
				      snap[WFO_UL_FRAMES] - seen->frames,
				      snap[WFO_UL_MSDUS] - seen->msdus,
				      snap[WFO_UL_BYTES] - seen->bytes);
	if (r->host_ops->rx_shortcut_rate) {
		rx_wd1 = READ_ONCE(*wfo_ul_rate(r, macid));
		if (rx_wd1)
			r->host_ops->rx_shortcut_rate(r->host_ctx, peer->addr,
						      peer->bssid, macid,
						      rx_wd1);
	}
	seen->frames = snap[WFO_UL_FRAMES];
	seen->bytes = snap[WFO_UL_BYTES];
	seen->msdus = snap[WFO_UL_MSDUS];
}

/* Returns true when the TID has to be looked at again later. */
static bool wfo_ul_sync_tid(struct wfo_radio *r, unsigned int macid,
			    unsigned int tid, bool changed)
{
	struct wfo_peer *peer = &r->peers[macid];
	u32 *state = wfo_ul_tid(r, macid, tid);
	u32 snap[WFO_UL_SNAPSHOT_WORDS], guard;
	unsigned int i;

	if (changed &&
	    READ_ONCE(state[WFO_UL_FRAMES]) != peer->ul_seen[tid].frames) {
		guard = READ_ONCE(state[WFO_UL_GUARD]);
		if (guard & 1)
			return true;
		dma_rmb();
		for (i = 0; i < WFO_UL_SNAPSHOT_WORDS; i++)
			snap[i] = READ_ONCE(state[i]);
		dma_rmb();
		if (guard != READ_ONCE(state[WFO_UL_GUARD]))
			return true;
		if (snap[WFO_UL_FRAMES] != peer->ul_seen[tid].frames)
			wfo_ul_report(r, macid, tid, snap);
	}
	if ((peer->ul_pending_tids & BIT(tid)) &&
	    (READ_ONCE(*wfo_ul_config(r, macid)) & WFO_UL_CFG_ADMIT))
		return !wfo_ul_publish(r, macid, tid);
	return false;
}

void wfo_ul_sync(struct wfo_radio *r)
{
	unsigned int macid, tid;
	bool changed, retry = false;
	u32 forwarded;

	if (!r->ul.armed || !r->ul.states || !r->pe0.memory)
		return;
	mutex_lock(&r->ul.lock);
	forwarded = wfo_pe0_rd(r, ul_msdus);
	changed = forwarded != r->ul.forwarded_seen;
	if (changed)
		dma_rmb();
	for (macid = 1; macid < WFO_MACIDS; macid++) {
		if (!r->peers[macid].has_key || !r->peers[macid].wifi_id)
			continue;
		for (tid = 0; tid < WFO_UL_TIDS; tid++)
			retry |= wfo_ul_sync_tid(r, macid, tid, changed);
	}
	if (!retry)
		r->ul.forwarded_seen = forwarded;
	mutex_unlock(&r->ul.lock);
	if (retry && READ_ONCE(r->running))
		queue_delayed_work_on(wfo_work_cpu(), system_wq, &r->work, 1);
}
