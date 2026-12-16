// SPDX-License-Identifier: GPL-2.0-only
/*
 * Cortina Taurus packet engine Wi-Fi offload: the platform driver and the
 * radio lifecycle (probe, attach, detach, free) plus VIF bookkeeping.
 */
#include <linux/etherdevice.h>
#include <linux/ktime.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/slab.h>

#include "wfo.h"

const u8 wfo_tid_to_ac[WFO_TIDS] = { 0, 1, 1, 0, 2, 2, 3, 3 };

static u8 *wfo_ap_addr(struct wfo_radio *r)
{
	return (u8 *)wfo_tx_mbox(r)->ap_addr;
}

static u8 *wfo_peer_bssid(struct wfo_radio *r, unsigned int macid)
{
	return wfo_pe1_tbl(r, WFO_TX_PEER_BSSID + macid * 8);
}

static bool wfo_peer_routed(struct wfo_radio *r, unsigned int macid)
{
	return r->peers[macid].authorized ||
	       READ_ONCE(*wfo_pe1_peer(r, WFO_TX_PEER_ROUTE, macid));
}

void wfo_vif_up(void *wfo_ctx, const struct cortina_wfo_vif_info *vif)
{
	struct wfo_radio *r = wfo_ctx;
	struct wfo_vif *v;
	unsigned int macid;

	if (!r || !READ_ONCE(r->tx_active) || !vif)
		return;

	v = wfo_vif_upsert(r, vif);
	if (vif->iftype == CORTINA_WFO_IFTYPE_AP) {
		if (!vif->mac_id || is_zero_ether_addr(wfo_ap_addr(r)))
			memcpy(wfo_ap_addr(r), vif->addr, ETH_ALEN);
		if (vif->mac_id < WFO_MACIDS && !r->peers[vif->mac_id].is_sta)
			memcpy(wfo_peer_bssid(r, vif->mac_id), vif->addr,
			       ETH_ALEN);
	}
	dma_wmb();

	if (!r->ni.active || !v || !v->wifi_id)
		return;

	if (!r->ul.armed || !r->ul.default_wifi_id)
		wfo_ul_arm(r);
	/* Peers authorized before the VIF came up still need its wifi_id */
	for (macid = 1; macid < WFO_MACIDS; macid++) {
		struct wfo_peer *p = &r->peers[macid];

		if (!p->authorized)
			continue;
		if (p->netdev != v->netdev &&
		    !ether_addr_equal(p->bssid, vif->addr))
			continue;
		wfo_peer_set_vif(r, macid, v);
	}
}

static void wfo_vif_unbind_peers(struct wfo_radio *r,
				 const struct cortina_wfo_vif_info *vif)
{
	unsigned int macid;

	for (macid = 1; macid < WFO_MACIDS; macid++) {
		struct wfo_peer *p = &r->peers[macid];
		bool match;

		if (vif->netdev)
			match = p->netdev == vif->netdev;
		else
			match = !is_zero_ether_addr(vif->addr) &&
				ether_addr_equal(p->bssid, vif->addr);
		if (!match)
			continue;

		if (wfo_peer_routed(r, macid))
			wfo_ni_route(r, macid, false);
		WRITE_ONCE(*wfo_pe1_peer(r, WFO_TX_PEER_ROUTE, macid), 0);
		dma_wmb();
		wfo_ul_deactivate(r, macid);
		p->wifi_id = 0;
	}
}

void wfo_vif_down(void *wfo_ctx, const struct cortina_wfo_vif_info *vif)
{
	struct wfo_radio *r = wfo_ctx;
	struct wfo_vif *v;

	if (!r || !vif)
		return;

	wfo_vif_unbind_peers(r, vif);

	if (vif->mac_id < WFO_MACIDS && !r->peers[vif->mac_id].is_sta) {
		memset(wfo_peer_bssid(r, vif->mac_id), 0, 8);
		dma_wmb();
	}

	v = wfo_vif_find(r, vif->netdev, vif->addr);
	if (v)
		wfo_vif_clear(r, v);
	wfo_vif_refresh_default(r);

	if (vif->iftype == CORTINA_WFO_IFTYPE_AP &&
	    ether_addr_equal(wfo_ap_addr(r), vif->addr)) {
		struct wfo_vif *primary = wfo_vif_primary(r);

		if (primary && primary->iftype == CORTINA_WFO_IFTYPE_AP)
			memcpy(wfo_ap_addr(r), primary->addr, ETH_ALEN);
		else
			eth_zero_addr(wfo_ap_addr(r));
		dma_wmb();
	}
}

static void wfo_cancel_all(struct wfo_radio *r)
{
	wfo_traffic_stop(r);
	wfo_tx_cancel(r);
	cancel_delayed_work_sync(&r->work);
	cancel_work_sync(&r->ps_work);
}

static void wfo_stop_engines(struct wfo_radio *r)
{
	unsigned long flags;
	unsigned int macid;

	r->host_ops->quiesce_irq_napi(r->host_ctx);

	WRITE_ONCE(r->attached, false);
	spin_lock_irqsave(&r->lock, flags);
	WRITE_ONCE(r->running, false);
	spin_unlock_irqrestore(&r->lock, flags);
	wfo_sync_state(r);

	wfo_cancel_all(r);
	for (macid = 1; macid < WFO_MACIDS; macid++) {
		if (wfo_peer_routed(r, macid))
			wfo_ni_route(r, macid, false);
	}
	if (READ_ONCE(r->tx_active))
		wfo_tx_pause(r);

	wfo_dma_pause(r);
	wfo_dma_wait_idle(r);

	/* Both engines and the shared IRQs go before any buffer is freed */
	wfo_rx_stop(r);
	wfo_tx_stop(r);
	wfo_irq_unregister(r);
	/* The event handler may have queued work until it was unregistered */
	wfo_cancel_all(r);
}

static void wfo_release_resources(struct wfo_radio *r)
{
	unsigned int macid;

	for (macid = 1; macid < WFO_MACIDS; macid++)
		if (wfo_peer_routed(r, macid))
			wfo_ni_route(r, macid, false);
	wfo_vifs_release(r);
	/* NI VP DMA must be drained before the RX and TX buffers go away */
	wfo_ni_release(r);

	wfo_tx_release_slots(r);
	wfo_dma_free(r);
	wfo_ul_free(r);
	r->rx.pool_ready = false;
}

static void wfo_reset_state(struct wfo_radio *r)
{
	struct wfo_tx *tx = &r->tx;

	tx->producer = 0;
	tx->consumer_cached = 0;
	tx->occupied = 0;
	tx->paused = false;
	tx->queues_stopped = false;
	WRITE_ONCE(tx->credit_wake, false);
	bitmap_zero(tx->pending, WFO_TX_ENTRIES);
	memset(tx->ring_producer, 0, sizeof(tx->ring_producer));
	memset(tx->slots, 0, sizeof(tx->slots));

	wfo_peers_reset(r);
	bitmap_zero(r->preload_peers, WFO_MACIDS);
	bitmap_zero(r->sp_peers, WFO_MACIDS);
	bitmap_zero(r->ps_peers, WFO_MACIDS);
	r->bfee_active = false;
	memset(&r->traffic.wmm, 0, sizeof(r->traffic.wmm));
	r->traffic.peer = 0;
	r->traffic.busy = false;
}

static void wfo_restore_host(struct wfo_radio *r, const unsigned long *preload,
			     const unsigned long *short_wd)
{
	unsigned int macid;

	r->host_ops->restore_irq(r->host_ctx);
	wfo_dma_resume(r);
	for_each_set_bit(macid, preload, WFO_MACIDS)
		wfo_preload_undo(r, macid, test_bit(macid, short_wd));
}

static void wfo_cleanup(struct wfo_radio *r, bool restore_host)
{
	DECLARE_BITMAP(preload, WFO_MACIDS);
	DECLARE_BITMAP(short_wd, WFO_MACIDS);
	unsigned int macid;

	wfo_stop_engines(r);
	wfo_release_resources(r);

	bitmap_copy(preload, r->preload_peers, WFO_MACIDS);
	bitmap_zero(short_wd, WFO_MACIDS);
	for_each_set_bit(macid, preload, WFO_MACIDS)
		if (READ_ONCE(r->peers[macid].short_wd))
			__set_bit(macid, short_wd);
	/* EDCA restore reads the WMM state that the reset clears */
	if (restore_host)
		wfo_traffic_restore(r);
	wfo_reset_state(r);

	if (restore_host)
		wfo_restore_host(r, preload, short_wd);
	r->host_ops->wake_queues(r->host_ctx);
}

static void wfo_fill_caps(struct wfo_radio *r, struct cortina_wfo_hw_caps *caps)
{
	bool is_5g = wfo_is_8852c(r);

	caps->rx_inline = true;
	caps->tx_status_no_ampdu_len = true;
	caps->tx_frag_list = true;
	caps->netdev_sg = true;
	caps->netdev_ip_csum = is_5g;
	caps->max_tx_fragments = is_5g ? WFO_TX_MAX_SEGS + 1 : WFO_TX_ADDRS - 1;
	caps->max_rx_agg_subframes = 0;
	caps->tx_sk_pacing_shift = is_5g ? 5 : 0;
}

static void wfo_cleanup(struct wfo_radio *r, bool restore_host);

static void wfo_recovery_work(struct work_struct *work)
{
	struct wfo_radio *r = container_of(work, struct wfo_radio,
					   recovery_work);

	if (!READ_ONCE(r->attached))
		return;
	dev_warn(r->host_dma_dev,
		 "WFO radio%u: falling back to host mode after PE fault\n",
		 r->slot);
	wfo_cleanup(r, true);
	wfo_engine_note_recovery(r->wfo, r->pe0.core);
	wfo_engine_note_recovery(r->wfo, r->pe1.core);
}

static void wfo_fault_fallback_cb(void *ctx)
{
	struct wfo_radio *r = ctx;

	if (READ_ONCE(r->attached))
		queue_work(system_wq, &r->recovery_work);
}

static void wfo_free_radio(void *wfo_ctx);

static void *wfo_probe_radio(const struct cortina_wfo_radio_info *info,
			     struct cortina_wfo_hw_caps *hw_caps)
{
	struct wfo_radio *r;
	int ret;

	if (!info || info->abi_version != CORTINA_WFO_ABI_VERSION ||
	    !info->wfo || !info->host_ops || !info->dev || info->slot >= WFO_SLOTS)
		return ERR_PTR(-EINVAL);

	r = kvzalloc(sizeof(*r), GFP_KERNEL);
	if (!r)
		return ERR_PTR(-ENOMEM);
	r->wfo = to_wfo_block(info->wfo);
	r->host_dma_dev = info->dev;
	r->host_ops = info->host_ops;
	r->host_ctx = info->host_ctx;
	r->chip = info->chip;
	r->rx.nbufs = r->chip == CORTINA_WFO_CHIP_8852C ? WFO_RX_BUFFERS_MAX : WFO_RX_BUFFERS_2G;
	r->rfe_type = info->rfe_type;
	r->slot = info->slot;

	spin_lock_init(&r->lock);
	mutex_init(&r->ul.lock);
	init_waitqueue_head(&r->wait);
	INIT_DELAYED_WORK(&r->work, wfo_rx_work);
	INIT_WORK(&r->ps_work, wfo_ps_work);
	INIT_WORK(&r->recovery_work, wfo_recovery_work);
	wfo_tx_init(r);
	wfo_traffic_init(r);

	r->tx.maps = mempool_create_kmalloc_pool(WFO_TX_ENTRIES +
						 num_possible_cpus(),
						 sizeof(struct wfo_tx_map));
	if (!r->tx.maps) {
		ret = -ENOMEM;
		goto err;
	}

	/* Without the NI the radio still offloads, just without uplink */
	ret = wfo_ni_get(r);
	if (ret && ret != -ENODEV)
		goto err;
	ret = wfo_engine_ctx_alloc(r->wfo, &r->pe1, r->slot, 1, WFO_CTX_TX_BYTES);
	if (ret)
		goto err;
	r->pe1.fault_cb = wfo_fault_fallback_cb;
	r->pe1.fault_ctx = r;
	r->dma_dev = r->pe1.dev;
	ret = wfo_engine_ctx_alloc(r->wfo, &r->pe0, r->slot, 0, WFO_CTX_RX_BYTES);
	if (ret)
		goto err;
	r->pe0.fault_cb = wfo_fault_fallback_cb;
	r->pe0.fault_ctx = r;

	if (hw_caps)
		wfo_fill_caps(r, hw_caps);

	dev_info(r->host_dma_dev, "WFO radio%u ready (ni=%s)\n", r->slot,
		 r->ni.dev ? dev_name(r->ni.dev) : "none");
	return r;
err:
	wfo_free_radio(r);
	return ERR_PTR(ret);
}

static void wfo_free_radio(void *wfo_ctx)
{
	struct wfo_radio *r = wfo_ctx;

	if (!r)
		return;
	if (READ_ONCE(r->attached))
		wfo_cleanup(r, true);
	wfo_cancel_all(r);
	wfo_engine_ctx_free(&r->pe0);
	wfo_engine_ctx_free(&r->pe1);
	cancel_work_sync(&r->recovery_work);
	wfo_ni_put(r);
	mempool_destroy(r->tx.maps);
	kvfree(r);
}

/* Hand the radio's DMA rings to the engines and start them */
static int wfo_take_hw(struct wfo_radio *r)
{
	int ret;

	ret = wfo_dma_configure(r);
	if (ret)
		return ret;
	wfo_ni_prepare(r);
	ret = wfo_tx_start(r);
	if (ret)
		return ret;
	ret = wfo_irq_register(r);
	if (ret)
		return ret;
	return wfo_rx_start(r);
}

static void wfo_chip_setup(struct wfo_radio *r)
{
	if (wfo_is_8852c(r)) {
		wfo_w32_mask(r, WFO_R_PRELD_CFG0, WFO_PRELD_G1_ENTRIES, 2);
		wfo_w32_mask(r, WFO_R_PRELD_CFG0, WFO_PRELD_G0_ENTRIES, 8);
		wfo_w32_mask(r, WFO_R_PREBKF_CFG1, WFO_PREBKF_TIME_MASK, 0x3e);
		wfo_w32_mask(r, WFO_R_CCA_CFG0, WFO_CCA_CFG0_MASK, 0x6a);
		wfo_bfee_init(r);
	} else {
		wfo_w32_mask(r, WFO_R_PREBKF_CFG1, WFO_PREBKF_TIME_MASK, 0x40);
	}
	wfo_w16(r, WFO_R_AGG_LEN_HT0, 0);
	wfo_w16(r, WFO_R_AGG_LEN_VHT0, 0);
	wfo_w16(r, WFO_R_AGG_LEN_HE0, 0);
	wfo_w32_mask(r, WFO_R_RLSRPT0_CFG1, WFO_RLSRPT0_TO_MASK, 0x20);
}

static void wfo_go_live(struct wfo_radio *r)
{
	if (!r->traffic.edca_be_valid) {
		r->traffic.edca_be_saved = wfo_r32(r, WFO_R_EDCA_BE);
		r->traffic.edca_be_valid = true;
	}
	r->traffic.wmm.sample_ns = ktime_get_ns();

	WRITE_ONCE(r->running, true);
	WRITE_ONCE(r->attached, true);
	wfo_sync_state(r);

	r->host_ops->restore_irq(r->host_ctx);
	if (r->host_ops->replay_state)
		r->host_ops->replay_state(r->host_ctx);

	wfo_tx_open(r);
	wfo_rx_open(r);
	wfo_kick(r);
	wfo_traffic_start(r);
}

static int wfo_attach(void *wfo_ctx)
{
	struct wfo_radio *r = wfo_ctx;
	int ret;

	if (!r || READ_ONCE(r->attached))
		return 0;

	ret = wfo_dma_alloc(r);
	if (!ret)
		ret = wfo_ul_alloc(r);
	if (ret) {
		dev_err(r->host_dma_dev,
			"WFO radio%u: DMA allocation failed: %d\n",
			r->slot, ret);
		wfo_ul_free(r);
		wfo_dma_free(r);
		return ret;
	}

	r->host_ops->quiesce_irq_napi(r->host_ctx);
	wfo_dma_pause(r);

	ret = wfo_take_hw(r);
	if (ret) {
		dev_err(r->host_dma_dev, "WFO radio%u: attach failed: %d\n",
			r->slot, ret);
		/* The host's rings were taken over: give them back */
		wfo_cleanup(r, true);
		return ret;
	}

	wfo_chip_setup(r);
	wfo_dma_resume(r);
	wfo_go_live(r);

	dev_info(r->host_dma_dev,
		 "WFO radio%u attached (ni=%u cpu=%u eq=%u vp=%u wifi_id=%u)\n",
		 r->slot, r->ni.active, r->ni.cpu, r->ni.eq, r->ni.vp,
		 r->ul.default_wifi_id);
	return 0;
}

static void wfo_detach(void *wfo_ctx, bool restore_host)
{
	struct wfo_radio *r = wfo_ctx;

	if (!r || !READ_ONCE(r->attached))
		return;
	wfo_cleanup(r, restore_host);
}

static const struct cortina_wfo_backend_ops cortina_wfo_backend_ops = {
	.owner			= THIS_MODULE,
	.abi_version		= CORTINA_WFO_ABI_VERSION,
	.probe_radio		= wfo_probe_radio,
	.free_radio		= wfo_free_radio,
	.attach			= wfo_attach,
	.detach			= wfo_detach,
	.wake_tx_queue		= wfo_wake_tx_queue,
	.tx_request		= wfo_tx_request,
	.rx_poll		= wfo_rx_poll,
	.rate_report		= wfo_rate_report,
	.ba_session		= wfo_ba_session,
	.peer_ssn		= wfo_peer_ssn,
	.peer_tx_kbits		= wfo_peer_tx_kbits,
	.peer_rx_kbits		= wfo_peer_rx_kbits,
	.peer_rx_cost		= wfo_peer_rx_cost,
	.can_aggregate_in_amsdu	= wfo_can_aggregate_in_amsdu,
	.key			= wfo_key,
	.flush_key		= wfo_flush_key,
	.flush			= wfo_flush,
	.sta_add		= wfo_sta_add,
	.sta_remove		= wfo_sta_remove,
	.sta_assoc		= wfo_sta_assoc,
	.sta_set_4addr		= wfo_sta_set_4addr,
	.sta_notify		= wfo_sta_notify,
	.release_buffered_frames = wfo_release_buffered_frames,
	.has_buffered_frames	= wfo_has_buffered_frames,
	.vif_up			= wfo_vif_up,
	.vif_down		= wfo_vif_down,
	.conf_tx		= wfo_conf_tx,
	.status_show		= wfo_status_show,
};

static int cortina_wfo_probe(struct platform_device *pdev)
{
	struct wfo_block *wfo;

	wfo = devm_kzalloc(&pdev->dev, sizeof(*wfo), GFP_KERNEL);
	if (!wfo)
		return -ENOMEM;

	wfo->pub.dev = &pdev->dev;
	wfo->pub.ops = &cortina_wfo_backend_ops;
	mutex_init(&wfo->lifecycle);
	mutex_init(&wfo->lock);
	spin_lock_init(&wfo->fault_lock);
	mutex_init(&wfo->irq_lock);
	platform_set_drvdata(pdev, &wfo->pub);
	return 0;
}

static const struct of_device_id cortina_wfo_of_match[] = {
	{ .compatible = "cortina,taurus-wfo" },
	{ }
};
MODULE_DEVICE_TABLE(of, cortina_wfo_of_match);

static struct platform_driver cortina_wfo_driver = {
	.probe = cortina_wfo_probe,
	.driver = {
		.name = "cortina-wfo",
		.of_match_table = cortina_wfo_of_match,
	},
};
module_platform_driver(cortina_wfo_driver);
MODULE_FIRMWARE("cortina/pe-rx.bin");
MODULE_FIRMWARE("cortina/pe-tx.bin");
MODULE_DESCRIPTION("Cortina Taurus packet engine Wi-Fi offload (WFO)");
MODULE_LICENSE("GPL");
