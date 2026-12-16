// SPDX-License-Identifier: GPL-2.0-only
/*
 * Per-station state: PE peer tables, request templates, keys, block ack,
 * beamformee setup and power save tracking.
 */
#include <linux/bitfield.h>
#include <linux/etherdevice.h>
#include <linux/jiffies.h>

#include "wfo.h"

/* Rate mode markers in WFO_REQ3_RATE before rate adaptation reports */
#define WFO_RATE_HT			0x080
#define WFO_RATE_VHT			0x100
#define WFO_RATE_HE			0x180

/* Largest A-MSDU the firmware builds for each peer capability class */
#define WFO_AMSDU_HE_LONG		10896
#define WFO_AMSDU_LONG			7433
#define WFO_AMSDU_SHORT			3793

/* CMAC table extension fields set through send_h2c_cmac_ext() */
#define WFO_CMAC1_DENSITY		GENMASK(31, 28)
#define WFO_CMAC1_AGG_MODE		GENMASK(26, 25)
#define WFO_CMAC2_WD_MODE		GENMASK(8, 0)
#define  WFO_CMAC2_WD_SHORT		0x180
#define WFO_CMAC3_PRELOAD		BIT(15)
#define WFO_CMAC3_SHORT_WD		BIT(7)
#define WFO_CMAC4_AGG_NUM		GENMASK(7, 0)
#define WFO_CMAC4_AGG_256		BIT(8)
#define WFO_CMAC4_AGG			GENMASK(9, 0)
#define WFO_CMAC5_SHORT_WD		BIT(14)

#define WFO_BFEE_MAX_STS		3
#define WFO_RRSC_BASE			0x11
#define WFO_RRSC_HT			0x2900
#define WFO_RRSC_VHT			0x290000
#define WFO_RRSC_HE			0x29000000

#define WFO_HDR_LEN_QOS			26
#define WFO_HDR_LEN			24

static void wfo_bfee_set(struct wfo_radio *r, unsigned int macid,
			 const struct cortina_wfo_sta_caps *caps);

static u32 *wfo_ul_rate(struct wfo_radio *r, unsigned int macid)
{
	return r->ul.states + WFO_UL_PEER_RATE + macid * 4;
}

static bool wfo_peer_ok(struct wfo_radio *r, unsigned int macid)
{
	return READ_ONCE(r->tx_active) && macid && macid < WFO_MACIDS;
}

void wfo_peer_ids(struct wfo_radio *r, unsigned int macid, u8 *addr, u8 *bssid)
{
	unsigned long flags;

	spin_lock_irqsave(&r->lock, flags);
	ether_addr_copy(addr, r->peers[macid].addr);
	ether_addr_copy(bssid, r->peers[macid].bssid);
	spin_unlock_irqrestore(&r->lock, flags);
}

static void wfo_peer_tables_zero(struct wfo_radio *r, unsigned int macid)
{
	memset(wfo_pe1_tid(r, WFO_TX_SEQ, macid, 0), 0, WFO_TIDS * 4);
	memset(wfo_tmpl(r, macid), 0, WFO_REQ_HDR_WORDS * 4);
	memset(wfo_pe1_tid(r, WFO_TX_BA_SIZE, macid, 0), 0, WFO_TIDS * 4);
	memset(wfo_pe1_tbl(r, WFO_TX_PEER_ADDR + macid * 8), 0, 8);
	memset(wfo_pe1_tbl(r, WFO_TX_PEER_BSSID + macid * 8), 0, 8);
	memset(wfo_pe1_tbl(r, WFO_TX_PEER_PS + macid * 16), 0, 16);
	memset(wfo_pe1_tbl(r, WFO_TX_PS_CANCEL + macid * 8), 0, 8);
	memset(wfo_pe1_tbl(r, WFO_TX_PS_DONE + macid * 8), 0, 8);
	WRITE_ONCE(*wfo_pe1_peer(r, WFO_TX_PS_VERSION, macid), 0);
	WRITE_ONCE(*wfo_pe1_peer(r, WFO_TX_PS_TIMEOUT, macid), 0);
	memset(wfo_pe1_tid(r, WFO_TX_PS_PENDING, macid, 0), 0, WFO_TIDS * 4);
	WRITE_ONCE(*wfo_pe1_peer(r, WFO_TX_PEER_CAPS, macid), 0);
	WRITE_ONCE(*wfo_pe1_peer(r, WFO_TX_PEER_AMSDU, macid), 0);
	WRITE_ONCE(*wfo_pe1_peer(r, WFO_TX_PEER_DROPS, macid), 0);
	memset(wfo_pe1_tbl(r, WFO_TX_PEER_FLOWS + macid * 256), 0, 256);
	memset(wfo_pe1_tbl(r, WFO_TX_AMSDU_QUEUES + macid * 128), 0, 128);
	WRITE_ONCE(*wfo_pe1_peer(r, WFO_TX_PEER_ROUTE, macid), 0);
	dma_wmb();
}

/* Everything except the ul_* fields, which belong to r->ul.lock */
static void wfo_peer_host_zero(struct wfo_peer *p)
{
	memset(p->ac_pending, 0, sizeof(p->ac_pending));
	memset(p->tx_activity_seen, 0, sizeof(p->tx_activity_seen));
	memset(p->ba_retry, 0, sizeof(p->ba_retry));
	p->ps_gen = 0;
	p->sp_left = 0;
	memset(p->tx_ba, 0, sizeof(p->tx_ba));
	memset(&p->traffic, 0, sizeof(p->traffic));
	memset(&p->bfee, 0, sizeof(p->bfee));
	eth_zero_addr(p->addr);
	eth_zero_addr(p->bssid);
	p->netdev = NULL;
	p->wifi_id = 0;
	p->rx_ba0 = 0;
	p->arm_rx_bytes = 0;
	p->arm_tx_bytes = 0;
	p->arm_tx_pkts = 0;
	p->route_tim = 0;
	p->is_sta = false;
	p->has_key = false;
	p->keyidx = 0;
	p->qos = false;
	p->client = false;
	p->use_4addr = false;
	p->asleep = false;
	p->authorized = false;
	p->preload = false;
	p->short_wd = false;
	p->rate = 0;
	p->key_word = 0;
	p->ampdu_density = 0;
	p->bw = 0;
	p->ra_rate = 0;
}

void wfo_peer_clear(struct wfo_radio *r, unsigned int macid)
{
	unsigned long flags;

	spin_lock_irqsave(&r->lock, flags);
	if (r->pe1.memory)
		wfo_peer_tables_zero(r, macid);
	wfo_peer_host_zero(&r->peers[macid]);
	clear_bit(macid, r->preload_peers);
	clear_bit(macid, r->sp_peers);
	clear_bit(macid, r->ps_peers);
	spin_unlock_irqrestore(&r->lock, flags);
}

void wfo_peers_reset(struct wfo_radio *r)
{
	memset(r->peers, 0, sizeof(r->peers));
	bitmap_zero(r->preload_peers, WFO_MACIDS);
	bitmap_zero(r->sp_peers, WFO_MACIDS);
	bitmap_zero(r->ps_peers, WFO_MACIDS);
	r->bfee_active = false;
	memset(&r->traffic.wmm, 0, sizeof(r->traffic.wmm));
	r->traffic.peer = 0;
	r->traffic.busy = false;
}

static void wfo_peer_route_on(struct wfo_radio *r, unsigned int macid)
{
	WRITE_ONCE(*wfo_pe1_peer(r, WFO_TX_PEER_ROUTE, macid), 1);
	dma_wmb();
	wfo_ni_route(r, macid, true);
}

void wfo_peer_set_vif(struct wfo_radio *r, unsigned int macid,
		      struct wfo_vif *vif)
{
	r->peers[macid].wifi_id = vif->wifi_id;
	r->peers[macid].ap_isolate = vif->ap_isolate;
	memcpy(wfo_pe1_tbl(r, WFO_TX_PEER_BSSID + macid * 8), vif->addr,
	       ETH_ALEN);
	WRITE_ONCE(*wfo_pe1_peer(r, WFO_TX_PEER_ROUTE, macid), 1);
	dma_wmb();
	mutex_lock(&r->ul.lock);
	wfo_ul_activate_locked(r, macid);
	mutex_unlock(&r->ul.lock);
	wfo_ni_route(r, macid, true);
}

void wfo_preload_undo(struct wfo_radio *r, unsigned int macid, bool short_wd)
{
	r->host_ops->send_h2c_cmac_ext(r->host_ctx, macid,
		0, short_wd ? WFO_CMAC1_DENSITY : 0,
		0, short_wd ? WFO_CMAC2_WD_MODE : 0,
		0, WFO_CMAC3_PRELOAD | (short_wd ? WFO_CMAC3_SHORT_WD : 0),
		0, 0,
		0, short_wd ? WFO_CMAC5_SHORT_WD : 0);
}

/* Caller holds r->lock */
static void wfo_write_peer_w5(struct wfo_radio *r, unsigned int macid)
{
	const struct wfo_peer *p = &r->peers[macid];
	u32 w5;

	w5 = FIELD_PREP(WFO_REQ5_DENSITY, p->ampdu_density) | p->key_word |
	     (p->preload ? WFO_REQ5_PRELOAD : 0);
	WRITE_ONCE(wfo_tmpl(r, macid)[5], w5);
	dma_wmb();
}

static void wfo_peer_preload_drop(struct wfo_radio *r, unsigned int macid)
{
	unsigned long flags;
	bool short_wd;

	if (!test_and_clear_bit(macid, r->preload_peers))
		return;
	spin_lock_irqsave(&r->lock, flags);
	short_wd = r->peers[macid].short_wd;
	r->peers[macid].preload = false;
	WRITE_ONCE(r->peers[macid].short_wd, false);
	wfo_write_peer_w5(r, macid);
	spin_unlock_irqrestore(&r->lock, flags);
	wfo_preload_undo(r, macid, short_wd);
}

static void wfo_rate_caps(struct wfo_radio *r,
			  const struct cortina_wfo_sta_caps *caps,
			  u32 *rate_out, u32 *caps_out)
{
	bool band5g = r->slot == 0;
	bool ldpc = caps->ldpc;
	u32 amsdu = 0, rate, hw_caps;
	u8 bw = caps->bw;

	if (caps->max_amsdu_len) {
		if (caps->has_he && caps->max_amsdu_len >= 11454)
			amsdu = WFO_AMSDU_HE_LONG;
		else if (caps->max_amsdu_len >= 7935)
			amsdu = WFO_AMSDU_LONG;
		else
			amsdu = WFO_AMSDU_SHORT;
		amsdu = min_t(u32, caps->max_amsdu_len, amsdu);
	}
	hw_caps = WFO_CAPS_FIXED_RATE | FIELD_PREP(WFO_CAPS_AMSDU_BYTES, amsdu);

	if (caps->has_he) {
		rate = WFO_RATE_HE;
	} else if (caps->has_ht || caps->has_vht) {
		rate = caps->has_vht ? WFO_RATE_VHT : WFO_RATE_HT;
		hw_caps |= caps->ht_mcs_mask | (caps->sgi ? WFO_CAPS_SGI : 0);
	} else {
		rate = band5g ? WFO_RATE_OFDM6 : WFO_RATE_CCK1;
		hw_caps = WFO_CAPS_FIXED_RATE;
		ldpc = false;
		bw = 0;
	}
	if (ldpc)
		rate |= WFO_REQ3_LDPC;
	rate |= FIELD_PREP(WFO_REQ3_BW, bw);
	if (caps->smps_dynamic)
		rate |= WFO_REQ3_SMPS_DYN;
	*rate_out = rate;
	*caps_out = hw_caps;
}

static void wfo_peer_set_rate(struct wfo_radio *r, unsigned int macid,
			      const struct cortina_wfo_sta_caps *caps)
{
	u32 rate, hw_caps;

	wfo_rate_caps(r, caps, &rate, &hw_caps);
	lockdep_assert_held(&r->lock);
	r->peers[macid].bw = caps->bw;
	r->peers[macid].rate = rate | WFO_PEER_RATE_VALID;
	WRITE_ONCE(wfo_tmpl(r, macid)[3], rate);
	WRITE_ONCE(*wfo_pe1_peer(r, WFO_TX_PEER_CAPS, macid), hw_caps);
	dma_wmb();
}

void wfo_rate_report(void *wfo_ctx, u8 macid, u16 hw_rate, bool is_eht,
		     const struct cortina_wfo_sta_caps *caps)
{
	struct wfo_radio *r = wfo_ctx;
	unsigned long flags;

	if (!wfo_peer_ok(r, macid) || is_eht || !caps)
		return;
	WRITE_ONCE(r->peers[macid].ra_rate, hw_rate & WFO_REQ3_RATE);
	spin_lock_irqsave(&r->lock, flags);
	wfo_peer_set_rate(r, macid, caps);
	spin_unlock_irqrestore(&r->lock, flags);
}

static void wfo_ba_update_cmac(struct wfo_radio *r, unsigned int macid)
{
	const struct wfo_peer *p = &r->peers[macid];
	bool short_wd = READ_ONCE(p->short_wd);
	unsigned int tid, agg = p->tx_ba[0];
	u32 m1 = 0, w3 = 0, m3 = 0, w4 = 0;

	if (short_wd && agg) {
		for (tid = 1; tid < WFO_TIDS; tid++)
			if (p->tx_ba[tid])
				agg = min_t(unsigned int, agg, p->tx_ba[tid]);
		m1 = WFO_CMAC1_AGG_MODE;
		w3 = WFO_CMAC3_SHORT_WD;
		m3 = WFO_CMAC3_SHORT_WD;
		w4 = FIELD_PREP(WFO_CMAC4_AGG_NUM, agg - 1);
	} else {
		for (tid = 0; tid < WFO_TIDS; tid++)
			agg = max_t(unsigned int, agg, p->tx_ba[tid]);
		if (short_wd)
			m3 = WFO_CMAC3_SHORT_WD;
		if (agg > 1)
			w4 = min(agg - 2, 255U);
	}
	if (agg > 64)
		w4 |= WFO_CMAC4_AGG_256;
	r->host_ops->send_h2c_cmac_ext(r->host_ctx, macid, 0, m1, 0, 0,
				       w3, m3, w4, WFO_CMAC4_AGG, 0, 0);
}

int wfo_peer_ssn(void *wfo_ctx, u8 macid, u16 tid)
{
	struct wfo_radio *r = wfo_ctx;

	if (!wfo_peer_ok(r, macid) || !r->peers[macid].is_sta ||
	    tid >= WFO_TIDS)
		return -1;
	return FIELD_GET(WFO_REQ4_SEQ,
			 READ_ONCE(*wfo_pe1_tid(r, WFO_TX_SEQ, macid, tid)));
}

/* TX rate to a peer over the last traffic sample, both PE and host paths */
u32 wfo_peer_tx_kbits(void *wfo_ctx, u8 macid)
{
	struct wfo_radio *r = wfo_ctx;

	if (!wfo_peer_ok(r, macid) || !r->peers[macid].is_sta)
		return 0;
	return READ_ONCE(r->peers[macid].traffic.tx_kbits);
}

/* RX rate from a peer over the last traffic sample, both PE and host paths */
u32 wfo_peer_rx_kbits(void *wfo_ctx, u8 macid)
{
	struct wfo_radio *r = wfo_ctx;

	if (!wfo_peer_ok(r, macid) || !r->peers[macid].is_sta)
		return 0;
	return READ_ONCE(r->peers[macid].traffic.rx_kbits);
}

void wfo_peer_rx_cost(void *wfo_ctx, u8 macid, u32 cost)
{
	struct wfo_radio *r = wfo_ctx;

	if (!wfo_peer_ok(r, macid) || !r->peers[macid].is_sta)
		return;
	WRITE_ONCE(r->peers[macid].traffic.rx_cost, cost);
}

bool wfo_can_aggregate_in_amsdu(void *wfo_ctx, u8 macid, u8 subframes,
				u8 segments, u16 total_len, u8 tid,
				bool has_tx_flags, bool is_ap_vif,
				bool smps_dynamic)
{
	struct wfo_radio *r = wfo_ctx;

	if (!READ_ONCE(r->tx_active))
		return true;
	if (has_tx_flags || subframes > WFO_AMSDU_MAX_SUBFRAMES)
		return false;
	if (!wfo_is_8852c(r) || segments < WFO_TX_ADDRS)
		return true;
	/* Too many segments for a full WD: only a short WD can carry them */
	if (!is_ap_vif || smps_dynamic || !macid || macid >= WFO_MACIDS)
		return false;
	return wfo_tx_short_wd_ok(r, macid, tid, total_len);
}

static void wfo_ba_tx(struct wfo_radio *r, unsigned int macid,
		      unsigned int tid, u16 agg)
{
	WRITE_ONCE(r->peers[macid].tx_ba[tid], agg);
	WRITE_ONCE(*wfo_pe1_tid(r, WFO_TX_BA_SIZE, macid, tid), agg);
	dma_wmb();
	wfo_ba_update_cmac(r, macid);
}

static void wfo_ba_rx(struct wfo_radio *r, unsigned int macid,
		      unsigned int tid, u16 window)
{
	if (!tid)
		r->peers[macid].rx_ba0 = window;
	mutex_lock(&r->ul.lock);
	if (r->ul.states) {
		WRITE_ONCE(wfo_ul_tid(r, macid, tid)[WFO_UL_BA_WINDOW], window);
		dma_wmb();
	}
	mutex_unlock(&r->ul.lock);
}

void wfo_ba_session(void *wfo_ctx, u8 macid, enum cortina_wfo_ba_action action,
		    u16 tid, u16 buf_size)
{
	struct wfo_radio *r = wfo_ctx;

	if (!wfo_peer_ok(r, macid))
		return;
	switch (action) {
	case CORTINA_WFO_BA_TX_OPERATIONAL:
		if (tid >= WFO_TIDS)
			break;
		wfo_w8_clr(r, WFO_R_AMPDU_TXCFG, WFO_AMPDU_TXCFG_CLR);
		wfo_w32_mask(r, WFO_R_AMPDU_AGG_LIMIT, WFO_AMPDU_LIMIT_MASK,
			     WFO_AMPDU_LIMIT_VAL);
		wfo_ba_tx(r, macid, tid, clamp_t(u16, buf_size ?: 64, 1, 128));
		break;
	case CORTINA_WFO_BA_TX_STOP:
		if (tid < WFO_TIDS)
			wfo_ba_tx(r, macid, tid, 0);
		break;
	case CORTINA_WFO_BA_RX_START:
		if (tid < WFO_UL_TIDS)
			wfo_ba_rx(r, macid, tid, buf_size);
		break;
	case CORTINA_WFO_BA_RX_STOP:
		if (tid < WFO_UL_TIDS)
			wfo_ba_rx(r, macid, tid, 0);
		break;
	default:
		break;
	}
}

static u32 wfo_tmpl_w4(struct wfo_radio *r, unsigned int macid)
{
	return FIELD_PREP(WFO_REQ4_MACID, macid) | WFO_REQ4_ENCAP |
	       (r->tx.checksum ? WFO_REQ4_CSUM : 0) |
	       (r->peers[macid].client ? WFO_REQ4_STA : 0) |
	       (r->peers[macid].use_4addr ? WFO_REQ4_4ADDR : 0);
}

static u32 wfo_peer_hdr_len(bool qos, bool use_4addr)
{
	if (use_4addr)
		return qos ? WFO_HDR_LEN_4ADDR_QOS : WFO_HDR_LEN_4ADDR;
	return qos ? WFO_HDR_LEN_QOS : WFO_HDR_LEN;
}

static void wfo_key_uplink(struct wfo_radio *r, unsigned int macid,
			   u8 keyidx, bool added)
{
	struct wfo_peer *p = &r->peers[macid];
	unsigned int tid;

	mutex_lock(&r->ul.lock);
	if (r->ul.states) {
		WRITE_ONCE(*wfo_ul_config(r, macid), 0);
		WRITE_ONCE(*wfo_ul_rate(r, macid), 0);
		dma_wmb();
	}
	p->has_key = added;
	p->keyidx = added ? keyidx : 0;
	p->ul_pending_tids = 0;
	if (added && r->ul.states) {
		/* Restart SN/PN tracking; keep the BA window word */
		for (tid = 0; tid < WFO_UL_TIDS; tid++)
			memset(wfo_ul_tid(r, macid, tid), 0,
			       WFO_UL_BA_WINDOW * 4);
		memset(p->ul_seen, 0, sizeof(p->ul_seen));
		wfo_ul_activate_locked(r, macid);
	}
	mutex_unlock(&r->ul.lock);
}

void wfo_key(void *wfo_ctx, u8 macid, u8 keyidx, u8 hw_key_idx, u64 tx_pn,
	     bool pairwise_ccmp, bool added)
{
	struct wfo_radio *r = wfo_ctx;
	unsigned long flags;
	u32 *tmpl;

	if (!wfo_peer_ok(r, macid) || !pairwise_ccmp)
		return;
	wfo_key_uplink(r, macid, keyidx, added);

	spin_lock_irqsave(&r->lock, flags);
	tmpl = wfo_tmpl(r, macid);
	if (added) {
		r->peers[macid].key_word =
			FIELD_PREP(WFO_REQ5_SEC_CAM, hw_key_idx) |
			FIELD_PREP(WFO_REQ5_KEYID, keyidx);
		WRITE_ONCE(tmpl[4], wfo_tmpl_w4(r, macid) | WFO_REQ4_HW_PN);
	} else {
		r->peers[macid].key_word = 0;
		WRITE_ONCE(tmpl[4], READ_ONCE(tmpl[4]) & ~WFO_REQ4_HW_PN);
	}
	wfo_write_peer_w5(r, macid);
	spin_unlock_irqrestore(&r->lock, flags);

	if (added)
		r->host_ops->send_h2c_dctl_key_pn(r->host_ctx, macid, keyidx,
						  tx_pn);
}

/* Caller holds r->lock */
static void wfo_peer_tables_fill(struct wfo_radio *r, unsigned int macid,
				 const struct cortina_wfo_sta_caps *caps)
{
	WRITE_ONCE(*wfo_pe1_peer(r, WFO_TX_PS_TIMEOUT, macid),
		   WFO_PS_TIMEOUT_SEC);
	WRITE_ONCE(wfo_tmpl(r, macid)[2],
		   FIELD_PREP(WFO_REQ2_HDR_LEN,
			      wfo_peer_hdr_len(caps->wme,
					       r->peers[macid].use_4addr)));
	memcpy(wfo_pe1_tbl(r, WFO_TX_PEER_ADDR + macid * 8), caps->addr,
	       ETH_ALEN);
	memcpy(wfo_pe1_tbl(r, WFO_TX_PEER_BSSID + macid * 8), caps->bssid,
	       ETH_ALEN);
}

/* Caller holds r->lock */
static void wfo_peer_set_ids(struct wfo_radio *r, unsigned int macid,
			     const struct cortina_wfo_sta_caps *caps)
{
	struct wfo_peer *p = &r->peers[macid];

	p->is_sta = true;
	p->qos = caps->wme;
	p->client = caps->iftype == CORTINA_WFO_IFTYPE_STA;
	p->use_4addr |= caps->use_4addr;
	ether_addr_copy(p->addr, caps->addr);
	ether_addr_copy(p->bssid, caps->bssid);
	p->netdev = caps->netdev;
}

void wfo_sta_add(void *wfo_ctx, const struct cortina_wfo_sta_caps *caps)
{
	struct wfo_radio *r = wfo_ctx;
	unsigned int macid = caps->macid;
	unsigned long flags;

	if (!wfo_peer_ok(r, macid))
		return;
	wfo_peer_clear(r, macid);
	spin_lock_irqsave(&r->lock, flags);
	wfo_peer_set_ids(r, macid, caps);
	wfo_peer_tables_fill(r, macid, caps);
	WRITE_ONCE(wfo_tmpl(r, macid)[4], wfo_tmpl_w4(r, macid));
	dma_wmb();
	spin_unlock_irqrestore(&r->lock, flags);
}

void wfo_sta_remove(void *wfo_ctx, u8 macid)
{
	struct wfo_radio *r = wfo_ctx;
	struct wfo_peer *p;

	if (!wfo_peer_ok(r, macid))
		return;
	p = &r->peers[macid];
	wfo_bfee_set(r, macid, NULL);
	wfo_ni_route(r, macid, false);
	wfo_peer_preload_drop(r, macid);
	mutex_lock(&r->ul.lock);
	if (r->ul.states) {
		WRITE_ONCE(*wfo_ul_config(r, macid), 0);
		WRITE_ONCE(*wfo_ul_rate(r, macid), 0);
		dma_wmb();
	}
	p->has_key = false;
	p->keyidx = 0;
	p->ul_trigger_tids = 0;
	p->ul_pending_tids = 0;
	mutex_unlock(&r->ul.lock);
	wfo_peer_clear(r, macid);
}

static u32 wfo_peer_wifi_id(struct wfo_radio *r,
			    const struct cortina_wfo_sta_caps *caps,
			    bool *ap_isolate)
{
	struct wfo_vif *vif = wfo_vif_upsert_peer(r, caps);

	if (ap_isolate)
		*ap_isolate = vif ? vif->ap_isolate : false;
	return vif ? vif->wifi_id : wfo_ni_wifi_id(r, caps->netdev);
}

static bool wfo_peer_preload(struct wfo_radio *r, unsigned int macid,
			     const struct cortina_wfo_sta_caps *caps,
			     bool *short_wd)
{
	u32 density = r->peers[macid].ampdu_density & 7;
	bool swd = !r->tx.checksum && caps->has_he && caps->ldpc;
	int ret;

	if (caps->iftype != CORTINA_WFO_IFTYPE_AP || !wfo_is_8852c(r) ||
	    test_bit(macid, r->preload_peers) ||
	    bitmap_weight(r->preload_peers, WFO_MACIDS) >= WFO_PRELOAD_MAX)
		return false;
	set_bit(macid, r->preload_peers);
	ret = r->host_ops->send_h2c_cmac_ext(r->host_ctx, macid,
			swd ? FIELD_PREP(WFO_CMAC1_DENSITY, density) : 0,
			swd ? WFO_CMAC1_DENSITY | WFO_CMAC1_AGG_MODE : 0,
			swd ? WFO_CMAC2_WD_SHORT : 0,
			swd ? WFO_CMAC2_WD_MODE : 0,
			WFO_CMAC3_PRELOAD,
			WFO_CMAC3_PRELOAD | (swd ? WFO_CMAC3_SHORT_WD : 0),
			0, 0,
			swd ? WFO_CMAC5_SHORT_WD : 0,
			swd ? WFO_CMAC5_SHORT_WD : 0);
	if (ret) {
		clear_bit(macid, r->preload_peers);
		return false;
	}
	*short_wd = swd;
	return true;
}

static u8 wfo_uapsd_tids(u8 uapsd_queues)
{
	/* mac80211 U-APSD queue bits by TID: VO 1, VI 2, BK 4, BE 8 */
	static const u8 queue_bit[WFO_TIDS] = { 8, 4, 4, 8, 2, 2, 1, 1 };
	unsigned int tid;
	u8 tids = 0;

	for (tid = 0; tid < WFO_TIDS; tid++)
		if (uapsd_queues & queue_bit[tid])
			tids |= BIT(tid);
	return tids;
}

static void wfo_sta_authorize(struct wfo_radio *r,
			      const struct cortina_wfo_sta_caps *caps)
{
	unsigned int macid = caps->macid;
	struct wfo_peer *p = &r->peers[macid];
	unsigned long flags;
	bool preload, short_wd = false, ap_isolate = false;
	u32 wifi_id;

	wifi_id = wfo_peer_wifi_id(r, caps, &ap_isolate);

	spin_lock_irqsave(&r->lock, flags);
	wfo_peer_set_ids(r, macid, caps);
	p->ampdu_density = caps->ampdu_density;
	p->wifi_id = wifi_id;
	p->ap_isolate = ap_isolate;
	wfo_peer_tables_fill(r, macid, caps);
	wfo_peer_set_rate(r, macid, caps);
	spin_unlock_irqrestore(&r->lock, flags);

	preload = wfo_peer_preload(r, macid, caps, &short_wd);
	spin_lock_irqsave(&r->lock, flags);
	if (preload) {
		p->preload = true;
		WRITE_ONCE(p->short_wd, short_wd);
	}
	wfo_write_peer_w5(r, macid);
	spin_unlock_irqrestore(&r->lock, flags);

	wfo_bfee_set(r, macid, caps);
	wfo_traffic_peer_init(r, macid, caps);

	if (r->ni.active && !r->ul.armed)
		wfo_ul_arm(r);
	mutex_lock(&r->ul.lock);
	p->ul_trigger_tids = wfo_uapsd_tids(caps->uapsd_queues);
	wfo_ul_activate_locked(r, macid);
	mutex_unlock(&r->ul.lock);
	if (r->ni.active && p->wifi_id)
		wfo_peer_route_on(r, macid);
}

static void wfo_sta_deauthorize(struct wfo_radio *r, unsigned int macid)
{
	WRITE_ONCE(*wfo_pe1_peer(r, WFO_TX_PEER_ROUTE, macid), 0);
	dma_wmb();
	wfo_bfee_set(r, macid, NULL);
	wfo_ni_route(r, macid, false);
	wfo_peer_preload_drop(r, macid);
	mutex_lock(&r->ul.lock);
	if (r->ul.states) {
		WRITE_ONCE(*wfo_ul_config(r, macid), 0);
		dma_wmb();
	}
	mutex_unlock(&r->ul.lock);
}

void wfo_sta_assoc(void *wfo_ctx, const struct cortina_wfo_sta_caps *caps,
		   bool associated)
{
	struct wfo_radio *r = wfo_ctx;

	if (!wfo_peer_ok(r, caps->macid))
		return;
	WRITE_ONCE(r->peers[caps->macid].authorized, associated);
	if (associated)
		wfo_sta_authorize(r, caps);
	else
		wfo_sta_deauthorize(r, caps->macid);
}

void wfo_sta_set_4addr(void *wfo_ctx, u8 macid, bool enabled)
{
	struct wfo_radio *r = wfo_ctx;
	struct wfo_peer *p;
	unsigned long flags;
	u32 *tmpl, w4;

	if (!wfo_peer_ok(r, macid))
		return;
	p = &r->peers[macid];

	spin_lock_irqsave(&r->lock, flags);
	p->use_4addr = enabled;
	tmpl = wfo_tmpl(r, macid);
	WRITE_ONCE(tmpl[2],
		   FIELD_PREP(WFO_REQ2_HDR_LEN,
			      wfo_peer_hdr_len(p->qos, enabled)));
	w4 = wfo_tmpl_w4(r, macid) | (READ_ONCE(tmpl[4]) & WFO_REQ4_HW_PN);
	WRITE_ONCE(tmpl[4], w4);
	dma_wmb();
	spin_unlock_irqrestore(&r->lock, flags);

	mutex_lock(&r->ul.lock);
	if (r->ul.states)
		wfo_ul_activate_locked(r, macid);
	mutex_unlock(&r->ul.lock);
}

void wfo_sta_notify(void *wfo_ctx, u8 macid, bool asleep)
{
	struct wfo_radio *r = wfo_ctx;
	unsigned long flags;

	if (!wfo_peer_ok(r, macid))
		return;

	spin_lock_irqsave(&r->lock, flags);
	WRITE_ONCE(r->peers[macid].asleep, asleep);
	if (asleep)
		set_bit(macid, r->ps_peers);
	else
		clear_bit(macid, r->ps_peers);
	if (READ_ONCE(r->tx_active)) {
		u32 *ps = wfo_pe1_tbl(r, WFO_TX_PEER_PS + macid * 16);
		u32 *ver = wfo_pe1_peer(r, WFO_TX_PS_VERSION, macid);

		/* An odd version tells the PE the wake update is in flight */
		if (!asleep) {
			/* waking ends the SP, and the version bump the grant */
			clear_bit(macid, r->sp_peers);
			WRITE_ONCE(*ver, READ_ONCE(*ver) + 1);
			dma_wmb();
			WRITE_ONCE(ps[WFO_PS_FLAGS], 0);
		}
		WRITE_ONCE(ps[WFO_PS_ASLEEP], asleep);
		dma_wmb();
		if (!asleep)
			WRITE_ONCE(*ver, READ_ONCE(*ver) + 1);
	}
	spin_unlock_irqrestore(&r->lock, flags);
	WRITE_ONCE(r->peers[macid].route_tim, U16_MAX);
	if (READ_ONCE(r->peers[macid].authorized) && READ_ONCE(r->running))
		schedule_work(&r->ps_work);
}

/*
 * Let the PE send one buffered frame of the SP to a dozing peer. The PE
 * reports the grant generation in WFO_TX_PS_DONE once the frame's TX report
 * is in, or in WFO_TX_PS_CANCEL if none of the TIDs has a frame queued.
 * Caller holds r->lock.
 */
static void wfo_ps_grant(struct wfo_radio *r, unsigned int macid)
{
	struct wfo_peer *p = &r->peers[macid];
	u32 *ps = wfo_pe1_tbl(r, WFO_TX_PEER_PS + macid * 16);
	u32 *ver = wfo_pe1_peer(r, WFO_TX_PS_VERSION, macid);
	u32 flags = FIELD_PREP(WFO_PS_FL_TIDS, p->sp_tids);

	p->sp_eosp = p->sp_uapsd && p->sp_left == 1;
	if (p->sp_eosp)
		flags |= WFO_PS_FL_EOSP;
	if (p->sp_more)
		flags |= WFO_PS_FL_MORE;
	if (!++p->ps_gen)
		p->ps_gen = 1;

	WRITE_ONCE(*ver, READ_ONCE(*ver) + 1);
	dma_wmb();
	WRITE_ONCE(ps[WFO_PS_GRANT], p->ps_gen);
	WRITE_ONCE(ps[WFO_PS_FLAGS], flags);
	dma_wmb();
	WRITE_ONCE(*ver, READ_ONCE(*ver) + 1);
}

static bool wfo_ps_queued(struct wfo_radio *r, unsigned int macid, u16 tids)
{
	unsigned int tid;

	for (tid = 0; tid < WFO_TIDS; tid++)
		if ((tids & BIT(tid)) &&
		    READ_ONCE(*wfo_pe1_tid(r, WFO_TX_TID_QUEUED, macid, tid)))
			return true;
	return false;
}

bool wfo_has_buffered_frames(void *wfo_ctx, u8 macid, u16 tids)
{
	struct wfo_radio *r = wfo_ctx;

	return wfo_peer_ok(r, macid) && READ_ONCE(r->tx_active) &&
	       wfo_ps_queued(r, macid, tids);
}

/* PS-Poll or U-APSD trigger for frames the PE holds: start an SP */
bool wfo_release_buffered_frames(void *wfo_ctx, u8 macid, u16 tids,
				 int num_frames, bool is_uapsd, bool more_data)
{
	struct wfo_radio *r = wfo_ctx;
	struct wfo_peer *p;
	unsigned long flags;
	bool started = false;

	if (!wfo_peer_ok(r, macid))
		return false;
	p = &r->peers[macid];

	spin_lock_irqsave(&r->lock, flags);
	if (READ_ONCE(r->tx_active) && p->asleep &&
	    wfo_ps_queued(r, macid, tids)) {
		p->sp_tids = tids;
		p->sp_left = clamp(num_frames, 1, U8_MAX);
		p->sp_tid = fls(tids) - 1;
		p->sp_uapsd = is_uapsd;
		p->sp_more = more_data;
		set_bit(macid, r->sp_peers);
		wfo_ps_grant(r, macid);
		started = true;
	}
	spin_unlock_irqrestore(&r->lock, flags);
	return started;
}

/* Grant the next frame of each SP, or end it once the PE has no more */
static void wfo_ps_sp_poll(struct wfo_radio *r)
{
	u8 addr[ETH_ALEN], bssid[ETH_ALEN];
	unsigned int macid;
	unsigned long flags;

	for_each_set_bit(macid, r->sp_peers, WFO_MACIDS) {
		struct wfo_peer *p = &r->peers[macid];
		bool done, end = false, nullfunc = false;
		u8 tid = 0;

		spin_lock_irqsave(&r->lock, flags);
		if (!test_bit(macid, r->sp_peers))
			goto unlock;
		dma_rmb();
		done = READ_ONCE(*(u32 *)wfo_pe1_tbl(r, WFO_TX_PS_DONE +
						     macid * 8)) == p->ps_gen;
		if (done && --p->sp_left && wfo_ps_queued(r, macid, p->sp_tids)) {
			wfo_ps_grant(r, macid);
		} else if (done ||
			   READ_ONCE(*(u32 *)wfo_pe1_tbl(r, WFO_TX_PS_CANCEL +
							 macid * 8)) == p->ps_gen) {
			/* a U-APSD SP whose last frame had no EOSP needs a Null */
			nullfunc = p->sp_uapsd && !(done && p->sp_eosp);
			tid = p->sp_tid;
			clear_bit(macid, r->sp_peers);
			end = true;
		}
unlock:
		spin_unlock_irqrestore(&r->lock, flags);
		if (!end)
			continue;
		wfo_peer_ids(r, macid, addr, bssid);
		r->host_ops->sta_eosp(r->host_ctx, addr, bssid, nullfunc, tid);
	}
}

u64 wfo_tsf(struct wfo_radio *r)
{
	u32 high, low;
	unsigned int i;

	for (i = 0; i < 8; i++) {
		high = wfo_r32(r, WFO_R_TSF_HIGH);
		low = wfo_r32(r, WFO_R_TSF_LOW);
		if (high == wfo_r32(r, WFO_R_TSF_HIGH))
			break;
	}
	return (u64)high << 32 | low;
}

void wfo_bfee_init(struct wfo_radio *r)
{
	if (!wfo_is_8852c(r))
		return;
	wfo_w32_set(r, WFO_R_BFMER_CTRL0, WFO_BFMER_CTRL0_EN);
	wfo_w32(r, WFO_R_RESP_CSI_RRSC, WFO_CSI_RRSC_DEFAULT);
	wfo_w32(r, WFO_R_BFMEE_RESP_OPTION, WFO_BFMEE_RESP_INIT);
	wfo_w32_set(r, WFO_R_RESP_CSI_CTRL0, WFO_CSI_CTRL0_INIT);
	wfo_w32_set(r, WFO_R_CSIRPT_OPTION, WFO_CSIRPT_OPTION_INIT);
}

static struct wfo_bfee wfo_bfee_params(const struct cortina_wfo_sta_caps *caps)
{
	struct wfo_bfee b = {};
	u8 nss;

	if (!caps || !caps->bfee_capable)
		return b;
	nss = caps->smps_static ? 1 : min_t(u8, caps->rx_nss, 2);
	b.he = caps->bfee_he;
	b.cb = caps->bfee_cb;
	b.nr = min_t(u8, caps->bfee_dimensions, WFO_BFEE_MAX_STS);
	b.nc = min_t(u8, nss ? nss - 1 : 0, b.nr);
	b.rrsc = WFO_RRSC_BASE | (caps->has_ht ? WFO_RRSC_HT : 0) |
		 (caps->has_vht ? WFO_RRSC_VHT : 0) |
		 (b.he ? WFO_RRSC_HE : 0);
	return b;
}

static u16 wfo_bfee_csi(const struct wfo_bfee *b)
{
	return FIELD_PREP(WFO_BFEE_CSI_NC, b->nc) |
	       FIELD_PREP(WFO_BFEE_CSI_NR, b->nr) |
	       FIELD_PREP(WFO_BFEE_CSI_CB, b->cb) | WFO_BFEE_CSI_EN;
}

/* The CSI response is shared: combine all peers, per HE and non-HE */
static void wfo_bfee_merge(struct wfo_radio *r, struct wfo_bfee shared[2])
{
	unsigned int macid;

	for (macid = 1; macid < WFO_MACIDS; macid++) {
		const struct wfo_bfee *b = &r->peers[macid].bfee;
		struct wfo_bfee *s = &shared[b->he];

		if (!b->rrsc)
			continue;
		if (!s->rrsc) {
			*s = *b;
			continue;
		}
		s->nc = min(s->nc, b->nc);
		s->nr = min(s->nr, b->nr);
		s->cb &= b->cb;
		s->rrsc |= b->rrsc;
	}
}

/* caps == NULL drops the peer from the shared setup */
static void wfo_bfee_set(struct wfo_radio *r, unsigned int macid,
			 const struct cortina_wfo_sta_caps *caps)
{
	struct wfo_bfee b = wfo_bfee_params(caps), shared[2] = {};
	unsigned int i;
	u16 csi[2];
	u32 rrsc;

	if (!wfo_is_8852c(r))
		return;
	mutex_lock(&r->ul.lock);
	if (!b.rrsc && !r->peers[macid].bfee.rrsc)
		goto unlock;
	r->peers[macid].bfee = b;
	wfo_bfee_merge(r, shared);
	if (!r->bfee_active) {
		r->bfee_default[0] = wfo_r16(r, WFO_R_RESP_CSI_CTRL0);
		r->bfee_default[1] = wfo_r16(r, WFO_R_RESP_CSI_CTRL1);
	}
	for (i = 0; i < ARRAY_SIZE(shared); i++)
		csi[i] = shared[i].rrsc ? wfo_bfee_csi(&shared[i]) :
					  r->bfee_default[i];
	rrsc = shared[0].rrsc | shared[1].rrsc;
	wfo_w32_set(r, WFO_R_RESP_CSI_CTRL0, WFO_CSI_CTRL0_EN);
	wfo_w16(r, WFO_R_RESP_CSI_CTRL0, csi[0]);
	wfo_w16(r, WFO_R_RESP_CSI_CTRL1, csi[1]);
	wfo_w32(r, WFO_R_RESP_CSI_RRSC, rrsc ?: WFO_CSI_RRSC_DEFAULT);
	r->bfee_active = !!rrsc;
unlock:
	mutex_unlock(&r->ul.lock);
}

static void wfo_tx_activity(struct wfo_radio *r, unsigned int macid,
			    const u8 *addr, const u8 *bssid)
{
	struct wfo_peer *p = &r->peers[macid];
	unsigned long changed = 0;
	unsigned int tid;

	dma_rmb();
	for (tid = 0; tid < WFO_TIDS; tid++) {
		u32 frames = READ_ONCE(*wfo_pe1_tid(r, WFO_TX_ACTIVITY, macid,
						    tid));

		if (frames == p->tx_activity_seen[tid])
			continue;
		p->tx_activity_seen[tid] = frames;
		changed |= BIT(tid);
	}
	/* Traffic on a TID without a TX BA: ask mac80211 to start one */
	for_each_set_bit(tid, &changed, WFO_TIDS) {
		if (READ_ONCE(*wfo_pe1_tid(r, WFO_TX_BA_SIZE, macid, tid))) {
			r->host_ops->sta_tx_ba_activity(r->host_ctx, addr,
							bssid, tid, false);
			r->tx.ba_refreshes++;
			continue;
		}
		if (p->ba_retry[tid] && time_before(jiffies, p->ba_retry[tid]))
			continue;
		p->ba_retry[tid] = jiffies + HZ;
		r->host_ops->sta_tx_ba_activity(r->host_ctx, addr, bssid, tid,
						true);
	}
}

static u16 wfo_ps_buffered(struct wfo_radio *r, unsigned int macid,
			   u16 pending)
{
	unsigned int tid;

	for (tid = 0; tid < WFO_TIDS; tid++)
		if (READ_ONCE(*wfo_pe1_tid(r, WFO_TX_PS_PENDING, macid, tid)))
			pending |= BIT(tid);
	return pending;
}

void wfo_ps_work(struct work_struct *work)
{
	struct wfo_radio *r = container_of(work, struct wfo_radio, ps_work);
	u16 pending[WFO_MACIDS] = {};
	u8 addr[ETH_ALEN], bssid[ETH_ALEN];
	unsigned int macid, id;
	unsigned long flags;

	if (!READ_ONCE(r->running) || !READ_ONCE(r->tx_active))
		return;
	wfo_ps_sp_poll(r);
	spin_lock_irqsave(&r->lock, flags);
	for_each_set_bit(id, r->tx.pending, WFO_TX_ENTRIES) {
		const struct wfo_tx_slot *s = &r->tx.slots[id];

		if (s->tid < WFO_TIDS && s->macid < WFO_MACIDS)
			pending[s->macid] |= BIT(s->tid);
	}
	spin_unlock_irqrestore(&r->lock, flags);

	for (macid = 1; macid < WFO_MACIDS; macid++) {
		struct wfo_peer *p = &r->peers[macid];
		bool authorized = READ_ONCE(p->authorized);
		u16 mask = 0;

		if (!authorized && !READ_ONCE(p->route_tim))
			continue;
		wfo_peer_ids(r, macid, addr, bssid);
		if (authorized)
			wfo_tx_activity(r, macid, addr, bssid);
		if (READ_ONCE(p->asleep))
			mask = wfo_ps_buffered(r, macid, pending[macid]);
		if (mask == READ_ONCE(p->route_tim))
			continue;
		r->host_ops->sta_set_buffered(r->host_ctx, addr, bssid, mask);
		WRITE_ONCE(p->route_tim, mask);
	}
}
