// SPDX-License-Identifier: GPL-2.0-only
/* WFO state dump for the rtw89 pe_status debugfs file */
#include <linux/netdevice.h>
#include <linux/seq_file.h>

#include "wfo.h"

/* The firmware buckets hole fill times into words 2-5; word 6 is never set */

static void wfo_show_state(struct wfo_radio *r, struct seq_file *m)
{
	struct wfo_vif *primary = wfo_vif_primary(r);
	unsigned int i, vifs = 0;

	for (i = 0; i < ARRAY_SIZE(r->vifs); i++)
		if (r->vifs[i].valid)
			vifs++;

	seq_printf(m, "slot: %u attached=%u running=%u tx_active=%u rx_owned=%u\n",
		   r->slot, READ_ONCE(r->attached), READ_ONCE(r->running),
		   READ_ONCE(r->tx_active), READ_ONCE(r->rx_owned));
	seq_printf(m, "ni: active=%u cpu=%u eq=%u vp=%u uplink_armed=%u wifi_id=%u route_dev=%s vifs=%u\n",
		   r->ni.active, r->ni.cpu, r->ni.eq, r->ni.vp, r->ul.armed,
		   primary ? primary->wifi_id : r->ul.default_wifi_id,
		   primary && primary->netdev ? primary->netdev->name : "none",
		   vifs);
	seq_printf(m, "irqs: event=%llu fault=%llu\n",
		   READ_ONCE(r->wfo->event_irqs), READ_ONCE(r->wfo->fault_irqs));
}

static void wfo_show_engines(struct wfo_radio *r, struct seq_file *m)
{
	struct wfo_engine_stats st;
	unsigned int core;

	for (core = 0; core < 2; core++) {
		if (wfo_engine_stats(r->wfo, core, &st))
			continue;
		seq_printf(m, "pe%u_util: util_permille=%u busy_cyc=%u win_cyc=%u uptime_ms=%u hb=%u prid=%08x fault=%u faults=%u rec=%u\n",
			   core, st.util_permille, st.busy_cycles,
			   st.window_cycles, st.uptime_ms, st.heartbeat,
			   st.prid, st.fault, st.fault_count,
			   st.recovery_count);
	}
}

static void wfo_show_host(struct wfo_radio *r, struct seq_file *m)
{
	struct wfo_tx *tx = &r->tx;
	struct wfo_rx *rx = &r->rx;

	seq_printf(m, "tx: submitted=%llu completed=%llu occupied=%u full=%llu prod=%u ba_refreshes=%llu stops=%llu wakes=%llu\n",
		   tx->submitted, tx->completed, tx->occupied, tx->full,
		   tx->producer, tx->ba_refreshes, tx->queue_stops,
		   tx->queue_wakes);
	seq_printf(m, "tx_sg: scatter=%llu segs=%llu amsdu=%llu lin=%llu short_wd=%llu batch_us=%u batch_fr=%u\n",
		   tx->scatter_packets, tx->scatter_segments,
		   tx->amsdu_packets, tx->linearized, tx->short_wd_packets,
		   READ_ONCE(tx->batch_us), READ_ONCE(tx->batch_frames));
	seq_printf(m, "tx_rpt: s0=%llu s1=%llu s2=%llu s3=%llu s4=%llu s5=%llu s6=%llu s7=%llu pol=%llu max_occ=%u last_fail=%08x seq=%u\n",
		   tx->status_count[0], tx->status_count[1],
		   tx->status_count[2], tx->status_count[3],
		   tx->status_count[4], tx->status_count[5],
		   tx->status_count[6], tx->status_count[7],
		   tx->polluted, tx->max_occupied, tx->last_fail_report,
		   tx->last_fail_seq);
	seq_printf(m, "rx: captured=%llu delivered=%llu malformed=%llu rdu=%u/%u\n",
		   rx->captured, rx->delivered, rx->malformed,
		   rx->rdu_seen[0], rx->rdu_seen[1]);
}

static void wfo_show_rpq_faults(struct wfo_radio *r, struct seq_file *m,
				u32 count)
{
	unsigned int i, n = min_t(u32, count, 4);

	for (i = 0; i < n; i++) {
		u32 seq = count - i;
		u32 slot = (seq - 1) & (WFO_RPQ_FAULT_SLOTS - 1);
		u32 *e = wfo_pe1_tbl(r, WFO_TX_RPQ_FAULT_TRACE + 4 +
				     slot * WFO_RPQ_FAULT_WORDS * 4);

		seq_printf(m, "pe1_rpq_err[%u]: reason=%u info=%08x wd=%08x rep=%08x own=%08x det=%08x slot=%u\n",
			   seq, READ_ONCE(e[1]), READ_ONCE(e[2]),
			   READ_ONCE(e[3]), READ_ONCE(e[4]), READ_ONCE(e[5]),
			   READ_ONCE(e[6]), READ_ONCE(e[7]));
	}
}

static void wfo_show_pe1(struct wfo_radio *r, struct seq_file *m)
{
	u32 *quota = wfo_pe1_tbl(r, WFO_TX_WMM_QUOTA);
	u32 trace = READ_ONCE(*(u32 *)wfo_pe1_tbl(r, WFO_TX_RPQ_FAULT_TRACE));

	seq_printf(m, "pe1_tx_mb: magic=%08x cmd=%u ack=%u prod=%u cons=%u ni_en=%u ni_sent=%u ni_rec=%u ni_pend=%u fwd=%u/%u rpq=%u/%u\n",
		   wfo_pe1_rd(r, magic), wfo_pe1_rd(r, cmd),
		   wfo_pe1_rd(r, cmd_ack),
		   wfo_pe1_rd(r, req_prod),
		   wfo_pe1_rd(r, req_cons),
		   wfo_pe1_rd(r, ni_enable),
		   wfo_pe1_rd(r, ni_sent),
		   wfo_pe1_rd(r, ni_recycled),
		   wfo_pe1_rd(r, ni_inflight),
		   wfo_pe1_rd(r, fwd_prod),
		   wfo_pe1_rd(r, fwd_cons),
		   wfo_pe1_rd(r, rpq_cons),
		   wfo_pe1_rd(r, rpq_tag));
	seq_printf(m, "pe1_ni: mpdu=%u amsdu=%u queued=%u inv_epp=%u ret_epp=%u rpq_fault=%u rpq_trace=%u comp=%u/%u drop=%u wmm_q=%u wmm_drop=%u ni_rep=%u ni_fail=%u\n",
		   wfo_pe1_rd(r, ni_mpdus),
		   wfo_pe1_rd(r, ni_amsdus),
		   wfo_pe1_rd(r, ni_queued),
		   wfo_pe1_rd(r, ni_no_dest),
		   wfo_pe1_rd(r, ni_ps_discards),
		   wfo_pe1_rd(r, rpq_faults), trace,
		   wfo_pe1_rd(r, ni_compl_write),
		   wfo_pe1_rd(r, ni_compl_read),
		   wfo_pe1_rd(r, ni_discard),
		   READ_ONCE(quota[0]), READ_ONCE(quota[1]),
		   wfo_pe1_rd(r, ni_reported),
		   wfo_pe1_rd(r, ni_failed));
	seq_printf(m, "pe1_tune: ps_limit=%u awake_limit=%u ni_burst=%u airtime_quantum=%u amsdu_to=%u amsdu_min=%u\n",
		   wfo_pe1_rd(r, ps_queue_limit),
		   wfo_pe1_rd(r, awake_queue_limit),
		   wfo_pe1_rd(r, ni_burst),
		   wfo_pe1_rd(r, airtime_quantum),
		   wfo_pe1_rd(r, amsdu_timeout_us),
		   wfo_pe1_rd(r, amsdu_min_pkt));
	if (trace)
		wfo_show_rpq_faults(r, m, trace);
}

static u32 wfo_reorder_rd(struct wfo_radio *r, unsigned int word)
{
	return wfo_pe0_rd(r, reorder[word]);
}

static void wfo_show_pe0(struct wfo_radio *r, struct seq_file *m)
{
	u32 timeout = wfo_reorder_rd(r, WFO_REORDER_TIMEOUT);
	u32 abort = wfo_reorder_rd(r, WFO_REORDER_ABORT);
	unsigned int i;

	seq_printf(m, "pe0_rx_mb: magic=%08x cmd=%u ack=%u cons=%u tag=%u hw_prod=%u arm=%u/%u cap=%u ul_fwd=%u vp=%08x ul_en=%u\n",
		   wfo_pe0_rd(r, magic), wfo_pe0_rd(r, cmd),
		   wfo_pe0_rd(r, cmd_ack),
		   wfo_pe0_rd(r, rxq_cons),
		   wfo_pe0_rd(r, rxq_tag),
		   wfo_pe0_rd(r, hw_prod),
		   wfo_pe0_rd(r, arm_prod),
		   wfo_pe0_rd(r, arm_cons),
		   wfo_pe0_rd(r, captured),
		   wfo_pe0_rd(r, ul_msdus),
		   wfo_pe0_rd(r, vp_reg),
		   wfo_pe0_rd(r, ul_enable));
	seq_printf(m, "pe0_ul: fail=%u no_ba=%u ooo=%u replay=%u ni_busy=%u amsdu=%u ps=%u\n",
		   wfo_pe0_rd(r, ul_fail),
		   wfo_pe0_rd(r, ul_no_ba),
		   wfo_pe0_rd(r, ul_ooo),
		   wfo_pe0_rd(r, ul_replay),
		   wfo_pe0_rd(r, ul_ni_busy),
		   wfo_pe0_rd(r, ul_amsdu),
		   wfo_pe0_rd(r, ul_ps));
	seq_printf(m, "pe0_reorder: holes=%u filled=%u (<1ms %u, <4ms %u, <16ms %u, >=16ms %u) to_host=%u (timeout %u, other %u)\n",
		   wfo_reorder_rd(r, WFO_REORDER_HOLES),
		   wfo_reorder_rd(r, WFO_REORDER_FILLED),
		   wfo_reorder_rd(r, WFO_REORDER_WAIT_1MS),
		   wfo_reorder_rd(r, WFO_REORDER_WAIT_4MS),
		   wfo_reorder_rd(r, WFO_REORDER_WAIT_16MS),
		   wfo_reorder_rd(r, WFO_REORDER_WAIT_LONG),
		   timeout + abort, timeout, abort);
	seq_printf(m, "pe0_stall: idle=%u work=%u arm=%u idle_now=%u hole_skipped=%u\n",
		   wfo_pe0_rd(r, stall_idle),
		   wfo_pe0_rd(r, stall_work),
		   wfo_pe0_rd(r, stall_arm),
		   wfo_pe0_rd(r, idle_count),
		   wfo_pe0_rd(r, hole_skipped));
	seq_printf(m, "ul_inval: eps=%u (<1ms %u, <5ms %u, <20ms %u, <100ms %u, >=100ms %u)\n",
		   r->ul.inval_eps, r->ul.inval_hist[0], r->ul.inval_hist[1],
		   r->ul.inval_hist[2], r->ul.inval_hist[3], r->ul.inval_hist[4]);
	seq_puts(m, "pe0_rej:");
	for (i = 0; i < WFO_RXM_REJECT_COUNT; i++)
		seq_printf(m, " %u", wfo_pe0_rd(r, reject[i]));
	seq_puts(m, "\n");
}

static void wfo_show_regs(struct wfo_radio *r, struct seq_file *m)
{
	seq_printf(m, "hw_idx: rxq=%08x rpq=%08x cfg1=%08x exp=%08x rx_desa=%08x rpq_desa=%08x edca_be=%08x preld=%08x bfee=%08x/%08x\n",
		   wfo_r32(r, WFO_R_RXQ_RXBD_IDX),
		   wfo_r32(r, WFO_R_RPQ_RXBD_IDX),
		   wfo_r32(r, WFO_R_HAXI_INIT_CFG1),
		   wfo_r32(r, WFO_R_HAXI_EXP_CTRL),
		   wfo_r32(r, WFO_R_RXQ_RXBD_DESA_L),
		   wfo_r32(r, WFO_R_RPQ_RXBD_DESA_L),
		   wfo_r32(r, WFO_R_EDCA_BE),
		   wfo_r32(r, WFO_R_PRELD_CFG0),
		   wfo_r32(r, WFO_R_RESP_CSI_CTRL0),
		   wfo_r32(r, WFO_R_RESP_CSI_CTRL1));
}

static void wfo_show_vifs(struct wfo_radio *r, struct seq_file *m)
{
	unsigned int i;

	for (i = 0; i < ARRAY_SIZE(r->vifs); i++) {
		struct wfo_vif *v = &r->vifs[i];

		if (!v->valid)
			continue;
		seq_printf(m, "vif[%u]: %s type=%u mac_id=%u bssid=%pM wifi_id=%u\n",
			   i, v->netdev ? v->netdev->name : "none", v->iftype,
			   v->mac_id, v->addr, v->wifi_id);
	}
}

static void wfo_show_peer(struct wfo_radio *r, struct seq_file *m,
			  unsigned int macid)
{
	struct wfo_peer *p = &r->peers[macid];
	u32 *tmpl = wfo_tmpl(r, macid);

	const u32 *tx_stats = wfo_pe1_tbl(r, WFO_TX_PEER_STATS + macid * 8);

	seq_printf(m, "peer[%u]: %pM vif=%s wid=%u ni=%u ul=%08x rate=%08x ra=%03x bw=%u asleep=%u ba0=%u preload=%u swd=%u caps=%08x w3=%08x w4=%08x w5=%08x amsdu=%08x tx_mbps=%u rx_mbps=%u tx_pkts=%u air=%u/%d aql=%u drops=%u\n",
		   macid, wfo_pe1_tbl(r, WFO_TX_PEER_ADDR + macid * 8),
		   p->netdev ? p->netdev->name : "none", p->wifi_id,
		   READ_ONCE(*wfo_pe1_peer(r, WFO_TX_PEER_ROUTE, macid)),
		   r->ul.states ? READ_ONCE(*wfo_ul_config(r, macid)) : 0,
		   p->rate, p->ra_rate, p->bw, p->asleep,
		   READ_ONCE(*wfo_pe1_tid(r, WFO_TX_BA_SIZE, macid, 0)),
		   p->preload, READ_ONCE(p->short_wd),
		   READ_ONCE(*wfo_pe1_peer(r, WFO_TX_PEER_CAPS, macid)),
		   READ_ONCE(tmpl[3]), READ_ONCE(tmpl[4]), READ_ONCE(tmpl[5]),
		   READ_ONCE(*wfo_pe1_peer(r, WFO_TX_PEER_AMSDU, macid)),
		   p->traffic.tx_kbits >> 10, p->traffic.rx_kbits >> 10,
		   READ_ONCE(tx_stats[1]),
		   READ_ONCE(*wfo_pe1_peer(r, WFO_TX_PEER_AIRTIME, macid)),
		   (int)READ_ONCE(*wfo_pe1_peer(r, WFO_TX_PEER_DEFICIT, macid)),
		   READ_ONCE(*wfo_pe1_peer(r, WFO_TX_PEER_AQL, macid)),
		   READ_ONCE(*wfo_pe1_peer(r, WFO_TX_PEER_DROPS, macid)));
}

int wfo_status_show(void *wfo_ctx, struct seq_file *m)
{
	struct wfo_radio *r = wfo_ctx;
	unsigned int macid;

	if (!r) {
		seq_puts(m, "inactive\n");
		return 0;
	}

	wfo_show_state(r, m);
	wfo_show_engines(r, m);
	wfo_show_host(r, m);
	wfo_show_pe1(r, m);
	wfo_show_pe0(r, m);
	if (!READ_ONCE(r->attached))
		return 0;

	wfo_show_regs(r, m);
	wfo_show_vifs(r, m);
	for (macid = 1; macid < WFO_MACIDS; macid++)
		if (r->peers[macid].authorized)
			wfo_show_peer(r, m, macid);
	return 0;
}
