// SPDX-License-Identifier: GPL-2.0-only
/*
 * RX path: PE0 owns the RXQ ring and hands finished buffers to the host
 * through the ARM work ring; PE1 forwards RPQ entries (TX reports, DFS and
 * other short frames) through the forward ring.
 */
#include <linux/bitfield.h>
#include <linux/iopoll.h>

#include "wfo.h"

#define WFO_RX_RING_MASK		(WFO_RX_ENTRIES - 1)
/* Info word plus a short RX WD */
#define WFO_RX_MIN_BYTES		20
#define WFO_RX_FWD_BUDGET		WFO_RX_ENTRIES
#define WFO_RX_WORK_BUDGET		64
#define WFO_RX_DRAIN_TRIES		8
#define WFO_RX_REORDER_WORDS		(WFO_REORDER_ABORT + 1)
#define WFO_RX_REORDER_SEARCH_BYTES	12
#define WFO_RX_SHORT_WD_BYTES		16
#define WFO_RX_LONG_WD_BYTES		32
#define WFO_RX_DRV_INFO_BYTES		16
#define WFO_RX_MAC_INFO_BYTES		4

/* Sequence a is before b in the 31-bit NI sequence space */
static bool wfo_ni_seq_before(u32 a, u32 b)
{
	return (s32)((a - b) << 1) < 0;
}

/* The NI may read a buffer queued at seq until its cursor passes seq + 1 */
static bool wfo_ni_holds(u32 read, u32 seq)
{
	return wfo_ni_seq_before(read, seq + 2);
}

static bool wfo_rx_info_valid(u32 info, unsigned int max)
{
	unsigned int written = FIELD_GET(WFO_RXI_LEN, info);

	return (info & WFO_RXI_VALID) == WFO_RXI_VALID &&
	       written <= max && written >= WFO_RX_MIN_BYTES;
}

static void wfo_rx_seed_pool(struct wfo_radio *r, const bool *mapped)
{
	u32 *idle_ids = wfo_pe0_tbl(r, WFO_RX_IDLE_IDS);
	unsigned int i, idle = 0;

	memset(wfo_pe0_tbl(r, WFO_RX_NI_TAIL), 0, WFO_RX_NI_TAILS * 8);
	for (i = 0; i < WFO_RX_BUFFERS; i++)
		if (!mapped[i])
			idle_ids[idle++] = i;
	wfo_pe0_wr(r, WFO_RXM_IDLE_COUNT, idle);
	r->rx.pool_ready = true;
}

static void wfo_rx_reset_pe0(struct wfo_radio *r)
{
	u32 *mb = wfo_mb(&r->pe0);
	unsigned int i;

	memset(wfo_pe0_tbl(r, WFO_RX_WORK_STATUS), 0,
	       WFO_RX_WORK_STATUS_BYTES);
	memset(wfo_pe0_tbl(r, WFO_RX_REORDER_SEARCH), 0,
	       WFO_RX_REORDER_SEARCH_BYTES);
	memset(&mb[WFO_RXM_REORDER], 0, WFO_RX_REORDER_WORDS * 4);
	memset(&mb[WFO_RXM_REJECT], 0, WFO_RXM_REJECT_COUNT * 4);
	for (i = WFO_RXM_WORK_WRITE; i <= WFO_RXM_WORK_READ; i++)
		wfo_pe0_wr(r, i, 0);
	for (i = 0; i < 2; i++) {
		wfo_pe0_wr(r, WFO_MB_DFS_EPOCH_RXQ + i, r->rx.dfs_epoch[i]);
		wfo_pe0_wr(r, WFO_RXM_RDU_RXQ + i, 0);
		r->rx.rdu_seen[i] = 0;
	}
	r->rx.forward_epoch = 0;
	wfo_pe0_wr(r, WFO_RXM_ARM_BARRIER, 0);
	wfo_pe0_wr(r, WFO_RXM_RXBD_DMA, lower_32_bits(r->rx.rxbd_dma));
	wfo_pe0_wr(r, WFO_RXM_RXQ_CONS, r->rx.consumer);
	wfo_pe0_wr(r, WFO_RXM_RXQ_TAG, r->rx.tag);
	wfo_pe0_wr(r, WFO_RXM_RXBD_IDX, r->rx.consumer);
	wfo_pe0_wr(r, WFO_RXM_ARM_RELEASE, r->rx.consumer);
	wfo_pe0_wr(r, WFO_RXM_HW_PROD, r->rx.consumer);
	wfo_pe0_wr(r, WFO_RXM_ARM_PROD, 0);
	wfo_pe0_wr(r, WFO_RXM_ARM_CONS, 0);
}

/* Point PE1's RPQ forward ring and PE0's shared words at each other. */
static void wfo_rx_link(struct wfo_radio *r)
{
	u32 count;

	wfo_pe1_wr(r, WFO_TXM_RPQ_CONS, r->rx.rpq_consumer);
	wfo_pe1_wr(r, WFO_TXM_RPQ_TAG, r->rx.rpq_tag);
	wfo_pe1_wr(r, WFO_TXM_FWD_DMA, lower_32_bits(r->rx.forward_dma));
	wfo_pe1_wr(r, WFO_TXM_FWD_PROD, 0);
	wfo_pe1_wr(r, WFO_TXM_FWD_CONS, 0);

	wfo_pe0_wr(r, WFO_MB_BAR, wfo_pe1_rd(r, WFO_MB_BAR));
	wfo_pe0_wr(r, WFO_RXM_PE1_CTX, lower_32_bits(r->pe1.dma));
	wfo_pe0_wr(r, WFO_MB_CMD, 0);
	count = wfo_pe0_rd(r, WFO_MB_EVENT_COUNT);
	wfo_pe0_wr(r, WFO_MB_EVENT_ADDR, wfo_pe1_rd(r, WFO_MB_EVENT_ADDR));
	wfo_pe0_wr(r, WFO_MB_EVENT_ACK, count);
	wfo_pe0_wr(r, WFO_MB_EVENT_GEN, count);
	wfo_pe1_wr(r, WFO_MB_DFS_EPOCH_RPQ, r->rx.dfs_epoch[1]);
	wfo_pe0_wr(r, WFO_RXM_UL_STATE_DMA, lower_32_bits(r->ul.states_dma));
	wfo_pe0_wr(r, WFO_RXM_VP_REG, 0);
	wfo_pe0_wr(r, WFO_RXM_UL_ENABLE, 0);
	dma_wmb();

	wfo_pe1_wr(r, WFO_TXM_RPQ_DMA, lower_32_bits(r->rx.rpq_bufs_dma));
	wfo_pe1_wr(r, WFO_TXM_RX_ADDR_DMA, 0);
	wfo_pe0_wr(r, WFO_RXM_ADDR_DMA, lower_32_bits(r->rx.addresses_dma));
	dma_wmb();
}

int wfo_rx_start(struct wfo_radio *r)
{
	u32 *slot_map = wfo_pe0_tbl(r, WFO_RX_SLOT_MAP);
	bool mapped[WFO_RX_BUFFERS] = {};
	unsigned int i;
	u32 magic;
	int ret;

	r->rx.command = 0;
	wfo_pe0_wr(r, WFO_MB_MAGIC, 0);
	for (i = 0; i < WFO_RX_ENTRIES; i++) {
		slot_map[i] = r->rx.slot_ids[i];
		mapped[r->rx.slot_ids[i]] = true;
	}
	if (!r->rx.pool_ready)
		wfo_rx_seed_pool(r, mapped);
	wfo_rx_reset_pe0(r);
	wfo_rx_link(r);

	ret = wfo_engine_ctx_start(&r->pe0);
	if (ret)
		return ret;
	ret = read_poll_timeout(wfo_pe0_rd, magic, magic == WFO_MBOX_MAGIC,
				10, 100000, false, r, WFO_MB_MAGIC);
	if (ret) {
		wfo_engine_ctx_stop(&r->pe0);
		return ret;
	}
	WRITE_ONCE(r->rx_owned, true);
	wfo_sync_state(r);
	wfo_pe1_wr(r, WFO_TXM_PE0_MBOX,
		   lower_32_bits(r->pe0.dma) + WFO_MBOX_OFFSET);
	dma_wmb();
	if (r->ni.active)
		wfo_ul_arm(r);
	return 0;
}

void wfo_rx_open(struct wfo_radio *r)
{
	if (!READ_ONCE(r->rx_owned))
		return;
	r->rx.command += 2;
	wfo_pe0_wr(r, WFO_MB_CMD, r->rx.command | WFO_CMD_RUN);
	dma_wmb();
}

static void wfo_rx_pause(struct wfo_radio *r)
{
	u32 command, ack;

	if (!READ_ONCE(r->rx_owned) || !r->pe0.memory)
		return;
	command = r->rx.command + 2;
	wfo_pe0_wr(r, WFO_MB_CMD, command);
	dma_wmb();
	if (!read_poll_timeout(wfo_pe0_rd, ack, ack == command, 10, 100000,
			       false, r, WFO_MB_CMD_ACK))
		r->rx.command = command;
}

static void wfo_rx_idle_put(struct wfo_radio *r, u32 id)
{
	struct wfo_rx_buf *buf = &r->rx.bufs[id];
	u32 *idle_ids = wfo_pe0_tbl(r, WFO_RX_IDLE_IDS);
	u32 count = wfo_pe0_rd(r, WFO_RXM_IDLE_COUNT);

	WRITE_ONCE(*(u32 *)buf->data, 0);
	dma_sync_single_for_device(r->dma_dev, buf->dma, WFO_RX_BUFFER_BYTES,
				   DMA_BIDIRECTIONAL);
	WRITE_ONCE(idle_ids[count], id);
	wfo_pe0_wr(r, WFO_RXM_IDLE_COUNT, count + 1);
}

/* Each NI tail entry is {buffer id + 1, NI sequence}, 0 when free. */
static void wfo_rx_tail_recycle(struct wfo_radio *r)
{
	u32 *tail = wfo_pe0_tbl(r, WFO_RX_NI_TAIL);
	u32 read = wfo_pe0_rd(r, WFO_RXM_VP_READ);
	unsigned int i;

	for (i = 0; i < WFO_RX_NI_TAILS; i++) {
		u32 id = READ_ONCE(tail[i * 2]);

		if (!id || wfo_ni_holds(read, READ_ONCE(tail[i * 2 + 1])))
			continue;
		wfo_rx_idle_put(r, id - 1);
		WRITE_ONCE(tail[i * 2], 0);
	}
}

/*
 * Park a buffer the NI still reads in a tail slot. With both slots taken,
 * give the older one back to the pool: the NI consumes in order, so it is
 * the buffer it finishes first, and dropping it instead would shrink the
 * pool for good.
 */
static void wfo_rx_tail_hold(struct wfo_radio *r, u32 id, u32 seq)
{
	u32 *tail = wfo_pe0_tbl(r, WFO_RX_NI_TAIL);
	unsigned int i = READ_ONCE(tail[0]) ? 1 : 0;

	if (i && READ_ONCE(tail[2])) {
		i = wfo_ni_seq_before(READ_ONCE(tail[1]),
				      READ_ONCE(tail[3])) ? 0 : 1;
		wfo_rx_idle_put(r, READ_ONCE(tail[i * 2]) - 1);
	}
	WRITE_ONCE(tail[i * 2], id + 1);
	WRITE_ONCE(tail[i * 2 + 1], seq);
}

/* Only safe with PE0 stopped. */
static void wfo_rx_work_recycle(struct wfo_radio *r)
{
	u32 *status = wfo_pe0_tbl(r, WFO_RX_WORK_STATUS);
	u32 *work_ids = wfo_pe0_tbl(r, WFO_RX_WORK_IDS);
	u32 read = wfo_pe0_rd(r, WFO_RXM_WORK_READ);
	u32 process = wfo_pe0_rd(r, WFO_RXM_WORK_PROCESS);

	wfo_rx_tail_recycle(r);
	while (read != process) {
		u32 owner = READ_ONCE(status[read]);
		u32 id = READ_ONCE(work_ids[read]) & ~WFO_WORK_ID_OLD;
		u32 seq = FIELD_GET(WFO_WORK_NI_SEQ, owner);

		if ((owner & WFO_WORK_NI_PENDING) &&
		    wfo_ni_holds(wfo_pe0_rd(r, WFO_RXM_VP_READ), seq))
			wfo_rx_tail_hold(r, id, seq);
		else if (id < WFO_RX_BUFFERS)
			wfo_rx_idle_put(r, id);
		WRITE_ONCE(status[read], 0);
		read = (read + 1) & WFO_RX_RING_MASK;
	}
	wfo_pe0_wr(r, WFO_RXM_WORK_READ, read);
}

static void wfo_rx_hand_up(struct wfo_radio *r, struct wfo_rx_buf *buf)
{
	struct cortina_wfo_rx_meta meta = {};
	unsigned int align = dma_get_cache_alignment();
	unsigned int synced = align;
	u32 info, written;

	dma_sync_single_for_cpu(r->dma_dev, buf->dma, synced,
				DMA_BIDIRECTIONAL);
	info = READ_ONCE(*(u32 *)buf->data);
	written = FIELD_GET(WFO_RXI_LEN, info);
	if (!wfo_rx_info_valid(info, WFO_RX_BUFFER_BYTES)) {
		r->rx.malformed++;
		goto resync;
	}
	if (ALIGN(written, align) > synced) {
		dma_sync_single_range_for_cpu(r->dma_dev, buf->dma, synced,
					      ALIGN(written, align) - synced,
					      DMA_BIDIRECTIONAL);
		synced = ALIGN(written, align);
	}
	if (r->host_ops->deliver_rx(r->host_ctx, buf->data, written, &meta)) {
		r->rx.malformed++;
		goto resync;
	}
	if (meta.is_wifi) {
		if (meta.macid && meta.macid < WFO_MACIDS &&
		    meta.is_data_present)
			r->peers[meta.macid].arm_rx_bytes += meta.pkt_size;
		wfo_ul_seed(r, &meta);
	}
	r->rx.delivered++;
resync:
	dma_sync_single_for_device(r->dma_dev, buf->dma, synced,
				   DMA_BIDIRECTIONAL);
}

static void wfo_rx_deliver(struct wfo_radio *r, unsigned int work)
{
	u32 *work_ids = wfo_pe0_tbl(r, WFO_RX_WORK_IDS);
	u32 *status = wfo_pe0_tbl(r, WFO_RX_WORK_STATUS);
	u32 id;

	wfo_ul_sync(r);
	id = READ_ONCE(work_ids[work]) & ~WFO_WORK_ID_OLD;
	if (id < WFO_RX_BUFFERS)
		wfo_rx_hand_up(r, &r->rx.bufs[id]);
	else
		r->rx.malformed++;
	dma_wmb();
	WRITE_ONCE(status[work], WFO_WORK_ARM_DONE);
}

static void wfo_rx_work_drain(struct wfo_radio *r)
{
	u32 *ring = wfo_pe0_tbl(r, WFO_RX_ARM_RING);
	u32 cons = wfo_pe0_rd(r, WFO_RXM_ARM_CONS) & WFO_RX_RING_MASK;
	unsigned int budget = WFO_RX_WORK_BUDGET;

	while (budget-- &&
	       cons != (wfo_pe0_rd(r, WFO_RXM_ARM_PROD) & WFO_RX_RING_MASK)) {
		u32 work;

		dma_rmb();
		work = READ_ONCE(ring[cons]);
		if (work < WFO_RX_ENTRIES)
			wfo_rx_deliver(r, work);
		cons = (cons + 1) & WFO_RX_RING_MASK;
		dma_wmb();
		wfo_pe0_wr(r, WFO_RXM_ARM_CONS, cons);
	}
}

/* Entries before an armed DFS epoch boundary belong to the old channel. */
static bool wfo_rx_epoch_old(u32 *epoch, unsigned int slot)
{
	u32 boundary = *epoch;

	if (!(boundary & WFO_DFS_EPOCH_ARMED))
		return false;
	if (slot == FIELD_GET(WFO_DFS_EPOCH_SLOT, boundary)) {
		*epoch = 0;
		return false;
	}
	return true;
}

static void wfo_rx_forward_report(struct wfo_radio *r, const u8 *buf,
				  u32 info, u32 wd)
{
	unsigned int written = FIELD_GET(WFO_RXI_LEN, info);
	unsigned int bytes = FIELD_GET(WFO_RXWD0_LEN, wd);
	unsigned int offset;

	offset = 4 + (wd & WFO_RXWD0_LONG ? WFO_RX_LONG_WD_BYTES :
					    WFO_RX_SHORT_WD_BYTES) +
		 FIELD_GET(WFO_RXWD0_SHIFT, wd) * 2 +
		 FIELD_GET(WFO_RXWD0_DRV_INFO, wd) * WFO_RX_DRV_INFO_BYTES;
	if (wd & WFO_RXWD0_MAC_INFO)
		offset += WFO_RX_MAC_INFO_BYTES;
	if ((info & WFO_RXI_VALID) == WFO_RXI_VALID &&
	    written <= WFO_RPQ_BUFFER_BYTES &&
	    offset <= written && bytes <= written - offset)
		wfo_tx_report(r, buf + offset, bytes);
}

static void wfo_rx_forward_one(struct wfo_radio *r, unsigned int cons)
{
	struct cortina_wfo_rx_meta meta = {};
	const u8 *buf = r->rx.forward + cons * WFO_RPQ_BUFFER_BYTES;
	u32 info = READ_ONCE(*(const u32 *)buf);
	u32 wd = READ_ONCE(*(const u32 *)(buf + 4));
	unsigned int type = FIELD_GET(WFO_RXWD0_TYPE, wd);
	bool old = wfo_rx_epoch_old(&r->rx.forward_epoch, cons);

	if (type == WFO_RX_TYPE_DFS && old)
		return;
	if (type == WFO_RX_TYPE_TX_REPORT) {
		wfo_rx_forward_report(r, buf, info, wd);
		return;
	}
	if (!wfo_rx_info_valid(info, WFO_RPQ_BUFFER_BYTES) ||
	    r->host_ops->deliver_rx(r->host_ctx, buf,
				    FIELD_GET(WFO_RXI_LEN, info), &meta))
		r->rx.malformed++;
	else
		r->rx.delivered++;
}

static void wfo_rx_forward_drain(struct wfo_radio *r)
{
	u32 cons = wfo_pe1_rd(r, WFO_TXM_FWD_CONS) & WFO_RX_RING_MASK;
	unsigned int budget = WFO_RX_FWD_BUDGET;

	while (budget-- &&
	       cons != (wfo_pe1_rd(r, WFO_TXM_FWD_PROD) & WFO_RX_RING_MASK)) {
		dma_rmb();
		wfo_rx_forward_one(r, cons);
		cons = (cons + 1) & WFO_RX_RING_MASK;
		dma_mb();
		wfo_pe1_wr(r, WFO_TXM_FWD_CONS, cons);
	}
}

static void wfo_rx_rdu_sync(struct wfo_radio *r)
{
	unsigned long flags;
	unsigned int i;

	if (!r->pe0.memory)
		return;
	spin_lock_irqsave(&r->lock, flags);
	for (i = 0; i < 2; i++)
		r->rx.rdu_seen[i] = wfo_pe0_rd(r, WFO_RXM_RDU_RXQ + i);
	r->rx.captured = wfo_pe0_rd(r, WFO_RXM_CAPTURED);
	spin_unlock_irqrestore(&r->lock, flags);
}

static void wfo_rx_drain(struct wfo_radio *r)
{
	wfo_rx_forward_drain(r);
	wfo_rx_work_drain(r);
	wfo_rx_forward_drain(r);
	wfo_ul_sync(r);
	wfo_rx_rdu_sync(r);
}

static bool wfo_rx_pending(struct wfo_radio *r)
{
	return (wfo_pe0_rd(r, WFO_RXM_ARM_PROD) & WFO_RX_RING_MASK) !=
	       (wfo_pe0_rd(r, WFO_RXM_ARM_CONS) & WFO_RX_RING_MASK) ||
	       (wfo_pe1_rd(r, WFO_TXM_FWD_PROD) & WFO_RX_RING_MASK) !=
	       (wfo_pe1_rd(r, WFO_TXM_FWD_CONS) & WFO_RX_RING_MASK);
}

void wfo_rx_work(struct work_struct *work)
{
	struct wfo_radio *r = container_of(to_delayed_work(work),
					   struct wfo_radio, work);

	if (!READ_ONCE(r->running) || !READ_ONCE(r->rx_owned))
		return;
	wfo_rx_drain(r);
	if (wfo_rx_pending(r) && READ_ONCE(r->running))
		mod_delayed_work_on(wfo_work_cpu(), system_wq, &r->work, 0);
}

void wfo_rx_stop(struct wfo_radio *r)
{
	u32 *slot_map = wfo_pe0_tbl(r, WFO_RX_SLOT_MAP);
	unsigned int i;

	if (!READ_ONCE(r->rx_owned))
		return;
	wfo_rx_pause(r);
	wfo_engine_ctx_stop(&r->pe0);
	WRITE_ONCE(r->rx_owned, false);
	wfo_sync_state(r);

	cancel_delayed_work_sync(&r->work);
	for (i = 0; i < WFO_RX_DRAIN_TRIES &&
	     wfo_pe1_rd(r, WFO_TXM_FWD_CONS) != wfo_pe1_rd(r, WFO_TXM_FWD_PROD);
	     i++)
		wfo_rx_forward_drain(r);
	for (i = 0; i < WFO_RX_DRAIN_TRIES &&
	     wfo_pe0_rd(r, WFO_RXM_ARM_CONS) != wfo_pe0_rd(r, WFO_RXM_ARM_PROD);
	     i++)
		wfo_rx_work_drain(r);
	wfo_ul_sync(r);
	wfo_rx_work_recycle(r);

	for (i = 0; i < WFO_RX_ENTRIES; i++)
		r->rx.slot_ids[i] = READ_ONCE(slot_map[i]);
	r->rx.consumer = wfo_pe0_rd(r, WFO_RXM_RXQ_CONS);
	r->rx.tag = wfo_pe0_rd(r, WFO_RXM_RXQ_TAG);
	r->rx.rpq_consumer = wfo_pe1_rd(r, WFO_TXM_RPQ_CONS);
	r->rx.rpq_tag = wfo_pe1_rd(r, WFO_TXM_RPQ_TAG);
	wfo_pe1_wr(r, WFO_TXM_RPQ_DMA, 0);
	wfo_pe1_wr(r, WFO_TXM_PE0_MBOX, 0);
	wfo_pe0_wr(r, WFO_RXM_ADDR_DMA, 0);
	dma_wmb();
	r->rx.dfs_epoch[0] = wfo_pe0_rd(r, WFO_MB_DFS_EPOCH_RXQ);
	r->rx.dfs_epoch[1] = wfo_pe1_rd(r, WFO_MB_DFS_EPOCH_RPQ);
}

int wfo_rx_poll(void *wfo_ctx, int budget)
{
	struct wfo_radio *r = wfo_ctx;

	if (r && READ_ONCE(r->attached) && READ_ONCE(r->rx_owned))
		wfo_kick(r);
	return 0;
}
