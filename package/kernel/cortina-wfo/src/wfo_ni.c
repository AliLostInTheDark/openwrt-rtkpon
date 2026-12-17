// SPDX-License-Identifier: GPL-2.0-only
/*
 * Glue to the Cortina NI: the radio's NI port, Wi-Fi port ids of the virtual
 * interfaces, and per-peer downlink routes into the packet engine.
 */
#include <linux/etherdevice.h>
#include <linux/netdevice.h>
#include <linux/of.h>
#include <linux/of_platform.h>
#include <linux/platform_device.h>

#include "wfo.h"
#if IS_ENABLED(CONFIG_CORTINA_NI_WIFI)
#include <linux/soc/cortina/cortina-wifi.h>
#endif

/* NI destination of a routed peer: the PE port behind this radio's QM CPU */
#define WFO_NI_DEST_CPU_BASE	16
#define WFO_BSSID_BYTES		8

int wfo_ni_get(struct wfo_radio *r)
{
#if IS_ENABLED(CONFIG_CORTINA_NI_WIFI)
	struct platform_device *pdev;
	struct device_node *np;

	np = of_find_compatible_node(NULL, NULL, "realtek,rtl9607dq-ni");
	if (!np)
		return -ENODEV;
	pdev = of_find_device_by_node(np);
	of_node_put(np);
	if (!pdev)
		return -ENODEV;
	r->ni.dev = &pdev->dev;
	return 0;
#else
	return -ENODEV;
#endif
}

void wfo_ni_put(struct wfo_radio *r)
{
	if (r->ni.dev)
		put_device(r->ni.dev);
	r->ni.dev = NULL;
}

u32 wfo_ni_wifi_id(struct wfo_radio *r, struct net_device *netdev)
{
#if IS_ENABLED(CONFIG_CORTINA_NI_WIFI)
	int id;

	if (!r->ni.dev || !netdev)
		return 0;
	id = cortina_ni_wifi_id(r->ni.dev, netdev);
	return id > 0 ? id : 0;
#else
	return 0;
#endif
}

/* Registers @netdev with the NI on first use so its uplink gets a port id */
static u32 wfo_ni_wifi_attach(struct wfo_radio *r, struct net_device *netdev)
{
#if IS_ENABLED(CONFIG_CORTINA_NI_WIFI)
	int id;

	if (!r->ni.dev || !netdev)
		return 0;
	id = cortina_ni_wifi_attach(r->ni.dev, netdev);
	return id > 0 ? id : 0;
#else
	return 0;
#endif
}

void wfo_vif_clear(struct wfo_radio *r, struct wfo_vif *vif)
{
	if (vif->netdev) {
#if IS_ENABLED(CONFIG_CORTINA_NI_WIFI)
		if (r->ni.dev)
			cortina_ni_wifi_detach(r->ni.dev, vif->netdev);
#endif
		dev_put(vif->netdev);
	}
	memset(vif, 0, sizeof(*vif));
}

/* By netdev, or by address for a vif without one */
static struct wfo_vif *wfo_vif_lookup(struct wfo_radio *r,
				      struct net_device *netdev,
				      const u8 *addr)
{
	unsigned int i;

	for (i = 0; i < ARRAY_SIZE(r->vifs); i++) {
		struct wfo_vif *vif = &r->vifs[i];

		if (!vif->valid)
			continue;
		if (netdev && vif->netdev == netdev)
			return vif;
		if (!netdev && addr && !is_zero_ether_addr(addr) &&
		    ether_addr_equal(vif->addr, addr))
			return vif;
	}
	return NULL;
}

struct wfo_vif *wfo_vif_find(struct wfo_radio *r, struct net_device *netdev,
			     const u8 *addr)
{
	return wfo_vif_lookup(r, netdev, addr);
}

/* Prefer a vif with an NI port id, then an AP, then the lowest mac id */
static bool wfo_vif_better(const struct wfo_vif *cand,
			   const struct wfo_vif *best)
{
	bool cand_ap, best_ap;

	if (!best)
		return true;
	if (!!cand->wifi_id != !!best->wifi_id)
		return cand->wifi_id;
	cand_ap = cand->iftype == CORTINA_WFO_IFTYPE_AP;
	best_ap = best->iftype == CORTINA_WFO_IFTYPE_AP;
	if (cand_ap != best_ap)
		return cand_ap;
	return cand->mac_id < best->mac_id;
}

struct wfo_vif *wfo_vif_primary(struct wfo_radio *r)
{
	struct wfo_vif *best = NULL;
	unsigned int i;

	for (i = 0; i < ARRAY_SIZE(r->vifs); i++) {
		struct wfo_vif *vif = &r->vifs[i];

		if (!vif->valid)
			continue;
		/* The NI may have assigned the id after the vif came up */
		if (!vif->wifi_id && vif->netdev)
			vif->wifi_id = wfo_ni_wifi_id(r, vif->netdev);
		if (wfo_vif_better(vif, best))
			best = vif;
	}
	return best;
}

void wfo_vif_refresh_default(struct wfo_radio *r)
{
	struct wfo_vif *primary = wfo_vif_primary(r);

	r->ul.default_wifi_id = primary ? primary->wifi_id : 0;
	if (r->ul.armed && r->pe0.memory) {
		/* The PE needs some port id for uplink it cannot classify */
		wfo_pe0_wr(r, default_wifi_id,
			   r->ul.default_wifi_id ?: 1);
		dma_wmb();
	}
}

/* mac_id < 0: keep the mac id of an existing vif, 0 for a new one */
static struct wfo_vif *wfo_vif_store(struct wfo_radio *r,
				     enum cortina_wfo_iftype iftype,
				     int mac_id, int ap_isolate,
				     const u8 *addr,
				     struct net_device *netdev)
{
	struct wfo_vif *vif = wfo_vif_lookup(r, netdev, addr);
	unsigned int i;

	if (!vif) {
		for (i = 0; i < ARRAY_SIZE(r->vifs) && !vif; i++)
			if (!r->vifs[i].valid)
				vif = &r->vifs[i];
		if (!vif)
			return NULL;
		memset(vif, 0, sizeof(*vif));
		vif->valid = true;
		vif->mac_id = max(mac_id, 0);
		if (netdev) {
			dev_hold(netdev);
			vif->netdev = netdev;
		}
	} else if (mac_id >= 0) {
		vif->mac_id = mac_id;
	}

	vif->iftype = iftype;
	if (ap_isolate >= 0)
		vif->ap_isolate = !!ap_isolate;
	if (addr)
		ether_addr_copy(vif->addr, addr);
	vif->wifi_id = wfo_ni_wifi_attach(r, vif->netdev);
	wfo_vif_refresh_default(r);
	return vif;
}

struct wfo_vif *wfo_vif_upsert(struct wfo_radio *r,
			       const struct cortina_wfo_vif_info *info)
{
	return wfo_vif_store(r, info->iftype, info->mac_id,
			     info->ap_isolate ? 1 : 0, info->addr,
			     info->netdev);
}

/* The vif a new peer belongs to; only a station link names its mac id */
struct wfo_vif *wfo_vif_upsert_peer(struct wfo_radio *r,
				    const struct cortina_wfo_sta_caps *caps)
{
	bool sta = caps->iftype == CORTINA_WFO_IFTYPE_STA;

	return wfo_vif_store(r, caps->iftype, sta ? caps->macid : -1, -1,
			     caps->bssid, caps->netdev);
}

void wfo_vifs_release(struct wfo_radio *r)
{
	unsigned int i;

	for (i = 0; i < ARRAY_SIZE(r->vifs); i++)
		wfo_vif_clear(r, &r->vifs[i]);
	r->ul.default_wifi_id = 0;
}

#if IS_ENABLED(CONFIG_CORTINA_NI_WIFI)
static void wfo_ni_store(struct wfo_radio *r,
			 const struct cortina_wifi_radio_info *info)
{
	r->ni.cpu = info->cpu;
	r->ni.eq = info->eq;
	r->ni.vp = info->vp;
	r->ni.vp_read = info->vp_read;
	r->ni.uplink_dma = info->uplink_dma;
	r->ni.epp_base = info->epp_base;
	r->ni.epp_cursor = info->epp_cursor;
	r->ni.epp_shift = info->epp_shift;
	memcpy(r->ni.epp_cursors, info->epp_cursors,
	       sizeof(r->ni.epp_cursors));
}

/* Clean NI forwarding state in the PE1 context, then enable forwarding */
static void wfo_ni_program(struct wfo_radio *r)
{
	u32 *consumers = wfo_pe1_tbl(r, WFO_TX_EPP_CONSUMERS);
	unsigned int i;

	memset(wfo_pe1_tbl(r, WFO_TX_PEER_STATE), 0, WFO_TX_PEER_STATE_BYTES);
	memset(wfo_pe1_tbl(r, WFO_TX_TID_QUEUED), 0, WFO_TX_TID_QUEUED_BYTES);
	memset(wfo_pe1_tbl(r, WFO_TX_PS_PENDING), 0, WFO_TX_PS_PENDING_BYTES);
	memset(wfo_pe1_tbl(r, WFO_TX_PEER_RING), 0, WFO_TX_PEER_RING_BYTES);
	memset(wfo_pe1_tbl(r, WFO_TX_AMSDU_QUEUES), 0,
	       WFO_TX_AMSDU_QUEUES_BYTES);
	memset(wfo_pe1_tbl(r, WFO_TX_PEER_BSSID), 0,
	       WFO_MACIDS * WFO_BSSID_BYTES);
	memset(wfo_pe1_tbl(r, WFO_TX_PEER_AIRTIME), 0, WFO_TX_AIRTIME_BYTES);
	memset(wfo_pe1_tbl(r, WFO_TX_PEER_DROPS), 0, WFO_MACIDS * 4);

	wfo_pe1_wr(r, ps_queue_limit, WFO_PS_QUEUE_LIMIT);
	wfo_pe1_wr(r, awake_queue_limit, WFO_AWAKE_QUEUE_LIMIT(r->slot));
	wfo_pe1_wr(r, ni_burst, WFO_NI_BURST);
	wfo_pe1_wr(r, airtime_quantum, WFO_AIRTIME_QUANTUM_NS);
	wfo_pe1_wr(r, amsdu_timeout_us, WFO_AMSDU_TIMEOUT_US);
	wfo_pe1_wr(r, amsdu_min_pkt, WFO_AMSDU_MIN_PKT);

	wfo_pe1_wr(r, peer_head, 0);
	wfo_pe1_wr(r, retire_fence, 0);
	wfo_pe1_wr(r, ni_queued, 0);
	wfo_pe1_wr(r, ni_mpdus, 0);
	wfo_pe1_wr(r, ni_amsdus, 0);
	wfo_pe1_wr(r, epp_wrptr, WFO_NI_EPP_WRPTR(r->ni.cpu));
	wfo_pe1_wr(r, epp_rdptr, WFO_NI_EPP_RDPTR(r->ni.cpu));
	wfo_pe1_wr(r, eq_push, WFO_NI_EQ_PUSH(r->ni.cpu));
	wfo_pe1_wr(r, eq, r->ni.eq);
	wfo_pe1_wr(r, epp_shift, r->ni.epp_shift);
	wfo_pe1_wr(r, epp_base, r->ni.epp_base);
	wfo_pe1_wr(r, epp_cursor, r->ni.epp_cursor);
	wfo_pe1_wr(r, legacy_macid, 0);
	for (i = 0; i < ARRAY_SIZE(r->ni.epp_cursors); i++)
		consumers[i] = r->ni.epp_cursors[i];
	for (i = 0; i < WFO_TX_RINGS; i++) {
		wfo_pe1_wr(r, ring_prod[i], 0);
		wfo_pe1_wr(r, wd_next[i], 0);
	}
	wfo_pe1_wr(r, publish_write, 0);
	wfo_pe1_wr(r, publish_read, 0);
	wfo_pe1_wr(r, ni_enable, 1);
	dma_wmb();
}

static unsigned int ack_hold_us = WFO_AMSDU_TIMEOUT_US;
module_param(ack_hold_us, uint, 0644);
MODULE_PARM_DESC(ack_hold_us, "A-MSDU hold timeout in us (ACK dedup uses at least 1000)");
static unsigned int awake_limit;
module_param(awake_limit, uint, 0644);
MODULE_PARM_DESC(awake_limit, "frames queued per TID of an awake peer (0 = per radio default)");
static unsigned int ack_queue = WFO_AMSDU_MIN_PKT;
module_param(ack_queue, uint, 0644);
MODULE_PARM_DESC(ack_queue, "queued MSDUs before a flush (ACK dedup queue depth when above 1)");

void wfo_ni_sync_tuning(struct wfo_radio *r)
{
	if (!r->ni.active || !r->pe1.memory)
		return;
	wfo_pe1_wr(r, ps_queue_limit, WFO_PS_QUEUE_LIMIT);
	wfo_pe1_wr(r, awake_queue_limit,
		   awake_limit ?: WFO_AWAKE_QUEUE_LIMIT(r->slot));
	wfo_pe1_wr(r, ni_burst, WFO_NI_BURST);
	wfo_pe1_wr(r, airtime_quantum,
		   WFO_AIRTIME_QUANTUM_NS);
	wfo_pe1_wr(r, amsdu_timeout_us, ack_hold_us);
	wfo_pe1_wr(r, amsdu_min_pkt, ack_queue);
}
#else
void wfo_ni_sync_tuning(struct wfo_radio *r)
{
}
#endif

#if IS_ENABLED(CONFIG_CORTINA_NI_WIFI)
/*
 * The NI resets its DMA-LSO engine after a TX wedge, which zeroes the uplink
 * VP pointers: stop the PE feeding the VP first and re-sync it afterwards.
 */
static void wfo_ni_pre_dma_reset(void *ctx)
{
	struct wfo_radio *r = ctx;

	if (!r->pe0.memory)
		return;
	wfo_pe0_wr(r, ul_enable, 0);
	wfo_pe0_wr(r, vp_reg, 0);
	dma_wmb();
}

static void wfo_ni_post_dma_reset(void *ctx)
{
	struct wfo_radio *r = ctx;

	if (r->ul.armed)
		wfo_ul_arm(r);
}

static const struct cortina_ni_dma_reset_ops wfo_ni_reset_ops = {
	.pre_reset = wfo_ni_pre_dma_reset,
	.post_reset = wfo_ni_post_dma_reset,
};
#endif

/* Without the NI the radio is still offloaded, only uplink stays on ARM */
void wfo_ni_prepare(struct wfo_radio *r)
{
#if IS_ENABLED(CONFIG_CORTINA_NI_WIFI)
	struct cortina_wifi_radio_info info = {};
	int ret;

	if (!r->ni.dev)
		return;
	ret = cortina_ni_wifi_radio_attach(r->ni.dev, r->slot, &info);
	if (ret) {
		dev_warn(r->dma_dev, "radio%u: NI attach failed: %d\n",
			 r->slot, ret);
		return;
	}
	wfo_ni_store(r, &info);
	r->ni.active = true;
	wfo_ni_program(r);
	cortina_ni_wifi_register_reset(r->ni.dev, r->slot, &wfo_ni_reset_ops, r);
#endif
}

static void wfo_ni_reclaim_pe_bids(struct wfo_radio *r)
{
	u32 *tid_head = wfo_pe1_tbl(r, WFO_TX_TID_HEAD);
	u32 *owners = wfo_pe1_tbl(r, WFO_TX_NI_OWNERS);
	unsigned int i, total = 0;

	for (i = 0; i < WFO_MACIDS * WFO_TIDS; i++) {
		u32 pa = READ_ONCE(tid_head[i]);

		if (!pa)
			continue;
		total += cortina_ni_wifi_bid_chain_return(r->ni.dev, r->slot, pa);
		WRITE_ONCE(tid_head[i], 0);
	}
	for (i = 0; i <= WFO_TX_NI_REQUESTS; i++) {
		u32 pa = READ_ONCE(owners[i * 2]);
		u32 flags = READ_ONCE(owners[i * 2 + 1]);

		if (!pa || !(flags & (WFO_OWN_VALID | WFO_OWN_DONE)))
			continue;
		total += cortina_ni_wifi_bid_chain_return(r->ni.dev, r->slot, pa);
		WRITE_ONCE(owners[i * 2], 0);
		WRITE_ONCE(owners[i * 2 + 1], 0);
	}
	if (total)
		dev_dbg(r->dma_dev, "radio%u: reclaimed %u residual NI BIDs\n",
			r->slot, total);
}

void wfo_ni_release(struct wfo_radio *r)
{
#if IS_ENABLED(CONFIG_CORTINA_NI_WIFI)
	if (!r->ni.active)
		return;
	if (r->pe1.memory) {
		wfo_pe1_wr(r, ni_enable, 0);
		dma_wmb();
		wfo_ni_reclaim_pe_bids(r);
	}
	if (r->pe0.memory) {
		wfo_pe0_wr(r, ul_enable, 0);
		wfo_pe0_wr(r, vp_reg, 0);
		dma_wmb();
	}
	cortina_ni_wifi_unregister_reset(r->ni.dev, r->slot);
	cortina_ni_wifi_radio_detach(r->ni.dev, r->slot);
	r->ni.active = false;
	r->ul.armed = false;
	r->ul.default_wifi_id = 0;
#endif
}

void wfo_ni_route(struct wfo_radio *r, unsigned int macid, bool add)
{
#if IS_ENABLED(CONFIG_CORTINA_NI_WIFI)
	struct wfo_peer *peer;

	if (!r->ni.dev || !r->ni.active || !macid || macid >= WFO_MACIDS)
		return;
	peer = &r->peers[macid];
	if (!peer->netdev)
		return;
	cortina_ni_wifi_peer_route(r->ni.dev, peer->netdev, peer->addr,
				   add ? WFO_NI_DEST_CPU_BASE + r->ni.cpu : 0);
#endif
}
