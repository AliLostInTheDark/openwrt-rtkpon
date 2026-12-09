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
		wfo_pe0_wr(r, WFO_RXM_DEFAULT_WIFI_ID,
			   r->ul.default_wifi_id ?: 1);
		dma_wmb();
	}
}

/* mac_id < 0: keep the mac id of an existing vif, 0 for a new one */
static struct wfo_vif *wfo_vif_store(struct wfo_radio *r,
				     enum cortina_wfo_iftype iftype,
				     int mac_id, const u8 *addr,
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
	if (addr)
		ether_addr_copy(vif->addr, addr);
	vif->wifi_id = wfo_ni_wifi_attach(r, vif->netdev);
	wfo_vif_refresh_default(r);
	return vif;
}

struct wfo_vif *wfo_vif_upsert(struct wfo_radio *r,
			       const struct cortina_wfo_vif_info *info)
{
	return wfo_vif_store(r, info->iftype, info->mac_id, info->addr,
			     info->netdev);
}

/* The vif a new peer belongs to; only a station link names its mac id */
struct wfo_vif *wfo_vif_upsert_peer(struct wfo_radio *r,
				    const struct cortina_wfo_sta_caps *caps)
{
	bool sta = caps->iftype == CORTINA_WFO_IFTYPE_STA;

	return wfo_vif_store(r, caps->iftype, sta ? caps->macid : -1,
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

	wfo_pe1_wr(r, WFO_TXM_PEER_HEAD, 0);
	wfo_pe1_wr(r, WFO_TXM_RETIRE_FENCE, 0);
	wfo_pe1_wr(r, WFO_TXM_NI_QUEUED, 0);
	wfo_pe1_wr(r, WFO_TXM_NI_MPDUS, 0);
	wfo_pe1_wr(r, WFO_TXM_NI_AMSDUS, 0);
	wfo_pe1_wr(r, WFO_TXM_EPP_WRPTR, WFO_NI_EPP_WRPTR(r->ni.cpu));
	wfo_pe1_wr(r, WFO_TXM_EPP_RDPTR, WFO_NI_EPP_RDPTR(r->ni.cpu));
	wfo_pe1_wr(r, WFO_TXM_EQ_PUSH, WFO_NI_EQ_PUSH(r->ni.cpu));
	wfo_pe1_wr(r, WFO_TXM_EQ, r->ni.eq);
	wfo_pe1_wr(r, WFO_TXM_EPP_SHIFT, r->ni.epp_shift);
	wfo_pe1_wr(r, WFO_TXM_EPP_BASE, r->ni.epp_base);
	wfo_pe1_wr(r, WFO_TXM_EPP_CURSOR, r->ni.epp_cursor);
	wfo_pe1_wr(r, WFO_TXM_LEGACY_MACID, 0);
	for (i = 0; i < ARRAY_SIZE(r->ni.epp_cursors); i++)
		consumers[i] = r->ni.epp_cursors[i];
	for (i = 0; i < WFO_TX_RINGS; i++) {
		wfo_pe1_wr(r, WFO_TXM_RING_PROD(i), 0);
		wfo_pe1_wr(r, WFO_TXM_WD_NEXT(i), 0);
	}
	wfo_pe1_wr(r, WFO_TXM_PUBLISH_WRITE, 0);
	wfo_pe1_wr(r, WFO_TXM_PUBLISH_READ, 0);
	wfo_pe1_wr(r, WFO_TXM_NI_ENABLE, 1);
	dma_wmb();
}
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
#endif
}

void wfo_ni_release(struct wfo_radio *r)
{
#if IS_ENABLED(CONFIG_CORTINA_NI_WIFI)
	if (!r->ni.active)
		return;
	if (r->pe1.memory) {
		wfo_pe1_wr(r, WFO_TXM_NI_ENABLE, 0);
		dma_wmb();
	}
	if (r->pe0.memory) {
		wfo_pe0_wr(r, WFO_RXM_UL_ENABLE, 0);
		wfo_pe0_wr(r, WFO_RXM_VP_REG, 0);
		dma_wmb();
	}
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
