// SPDX-License-Identifier: GPL-2.0-only
/*
 * WFO TX path: requests to the PE1 ring, TX reports, credit based queue
 * flow control and the mac80211 TXQ scheduling hooks.
 */
#include <linux/bitfield.h>
#include <linux/etherdevice.h>
#include <linux/ieee80211.h>
#include <linux/iopoll.h>
#include <linux/netdevice.h>
#include <linux/skbuff.h>
#include <linux/unaligned.h>
#include <net/dst.h>

#include "wfo.h"

/* rtw89 TX DMA channels and the report queue selectors of CH8/CH9 */
#define WFO_TXCH_ACH4			4
#define WFO_TXCH_CH8			8
#define WFO_TXCH_CH9			9
#define WFO_QSEL_B0_HI			0x11
#define WFO_QSEL_B0_MGMT		0x12
#define WFO_RING_CH8			4
#define WFO_RING_CH9			5

/* mac80211 AC numbering, as passed through the TXQ hooks */
#define WFO_AC_BE			2
/* wfo_traffic_peer.mode of a TX dominated peer */

#define WFO_TX_SHORT_WD_MIN_LEN		2300
#define WFO_TX_AGG_MAX			128
#define WFO_LLC_SNAP_LEN		8
#define WFO_TX_SAVED_BYTES		128

static const u8 wfo_tid_ind[WFO_TIDS] = { 0, 0, 1, 1, 0, 1, 0, 1 };

/* One frame on its way into the request ring */
struct wfo_tx_frame {
	const struct cortina_wfo_tx_info *info;
	struct sk_buff *skb;
	struct wfo_tx_slot slot;
	unsigned int macid;
	unsigned int ring;
	unsigned int tid;
	unsigned int hdr_len;
	unsigned int pkt_len;
	unsigned int saved_len;
	unsigned int frames;
	unsigned int addrs;
	unsigned int max_addrs;
	u32 rate;
	u32 key;
	u32 flags;
	bool is_peer;
	bool encap;
	bool data;
	bool mcast;
	bool pe_seq;
	bool amsdu;
	bool inline_head;
	bool linearized;
	bool short_wd;
	u8 saved[WFO_TX_SAVED_BYTES];
};

static void wfo_tx_batch_kick(struct wfo_radio *r);

static u32 *wfo_tx_ac_word(struct wfo_radio *r, u32 table,
			   unsigned int macid, unsigned int ac)
{
	return wfo_pe1_tbl(r, table + (macid * WFO_ACS + ac) * 4);
}

static u8 *wfo_tx_peer_addr(struct wfo_radio *r, unsigned int macid)
{
	return wfo_pe1_tbl(r, WFO_TX_PEER_ADDR + macid * 8);
}

static void wfo_tx_ownership_init(struct wfo_radio *r)
{
	unsigned int requests = r->slot ? WFO_TX_NI_REQUESTS / 2 :
					  WFO_TX_NI_REQUESTS;
	u16 *ni_free = wfo_pe1_tbl(r, WFO_TX_NI_FREE);
	u16 *wp_free = wfo_pe1_tbl(r, WFO_TX_WP_FREE);
	u32 *state = wfo_pe1_tbl(r, WFO_TX_OWNER_STATE);
	unsigned int i;

	for (i = 0; i < requests; i++)
		ni_free[i] = i;
	for (i = 0; i < WFO_TX_WP_TAGS; i++)
		wp_free[i] = i;
	/* NI free list read/write, WD tag free list read/write, ring cursors */
	state[0] = 0;
	state[1] = requests;
	state[2] = 0;
	state[3] = 0;
	for (i = 0; i < WFO_TX_RINGS; i++)
		state[4 + i] = 1;
}

int wfo_tx_start(struct wfo_radio *r)
{
	u32 magic;
	int ret;

	r->tx.command = 0;
	r->tx.producer = 0;
	wfo_pe1_wr(r, magic, 0);
	wfo_pe1_wr(r, bar,
		   r->slot ? WFO_PE_BAR_SLOT1 : WFO_PE_BAR_SLOT0);
	wfo_pe1_wr(r, cmd, 0);
	wfo_pe1_wr(r, req_prod, 0);
	wfo_pe1_wr(r, req_cons, 0);
	wfo_pe1_wr(r, ring_dma, lower_32_bits(r->tx.ring_dma));
	wfo_pe1_wr(r, wd_dma, lower_32_bits(r->tx.wd_pages_dma));
	wfo_pe1_wr(r, hdr_dma, lower_32_bits(r->tx.headers_dma));
	wfo_tx_ownership_init(r);
	dma_wmb();

	ret = wfo_engine_ctx_start(&r->pe1);
	if (ret)
		return ret;
	ret = read_poll_timeout(wfo_pe1_rd, magic, magic == WFO_MBOX_MAGIC,
				10, 100000, false, r, magic);
	if (ret) {
		wfo_engine_ctx_stop(&r->pe1);
		return ret;
	}
	WRITE_ONCE(r->tx_active, true);
	wfo_sync_state(r);
	r->tx.checksum = wfo_r32(r, WFO_R_CSUM_OFFLOAD) & WFO_CSUM_OFFLOAD_EN;
	return 0;
}

void wfo_tx_stop(struct wfo_radio *r)
{
	if (!READ_ONCE(r->tx_active))
		return;
	WRITE_ONCE(r->tx_active, false);
	wfo_sync_state(r);
	wfo_engine_ctx_stop(&r->pe1);
}

int wfo_tx_pause(struct wfo_radio *r)
{
	u32 val, cmd;
	int ret;

	if (!READ_ONCE(r->tx_active))
		return 0;
	ret = read_poll_timeout(wfo_pe1_rd, val, val == r->tx.producer,
				10, 100000, false, r, req_cons);
	if (ret)
		return ret;
	cmd = r->tx.command + 2;
	wfo_pe1_wr(r, cmd, cmd);
	dma_wmb();
	ret = read_poll_timeout(wfo_pe1_rd, val, val == cmd,
				10, 100000, false, r, cmd_ack);
	if (!ret)
		r->tx.command = cmd;
	return ret;
}

void wfo_tx_open(struct wfo_radio *r)
{
	unsigned long flags;

	if (!READ_ONCE(r->tx_active))
		return;
	spin_lock_irqsave(&r->lock, flags);
	r->tx.command += 2;
	wfo_pe1_wr(r, cmd, r->tx.command | WFO_CMD_RUN);
	dma_wmb();
	r->tx.paused = false;
	wfo_tx_wake_check(r);
	if (r->tx.queues_stopped && r->tx_active)
		schedule_delayed_work(&r->tx.credit_poll, 1);
	spin_unlock_irqrestore(&r->lock, flags);
}

void wfo_tx_cancel(struct wfo_radio *r)
{
	cancel_delayed_work_sync(&r->tx.credit_poll);
	/* A running tasklet can re-arm the timer: kill it before and after. */
	tasklet_kill(&r->tx.tasklet);
	hrtimer_cancel(&r->tx.batch_timer);
	cancel_work_sync(&r->tx.batch_dispatch);
	tasklet_kill(&r->tx.tasklet);
	atomic_set(&r->tx.schedule, 0);
	r->tx.tail_deadline = 0;
}

/* Credit and queue flow control, all under r->lock */

static unsigned int wfo_tx_req_used(struct wfo_radio *r, bool refresh)
{
	unsigned int used = (r->tx.producer - r->tx.consumer_cached) &
			    (WFO_TX_REQ_ENTRIES - 1);

	if (refresh || used >= WFO_TX_REQ_STOP - 1) {
		r->tx.consumer_cached = wfo_pe1_rd(r, req_cons);
		used = (r->tx.producer - r->tx.consumer_cached) &
		       (WFO_TX_REQ_ENTRIES - 1);
	}
	return used;
}

void wfo_tx_wake_check(struct wfo_radio *r)
{
	unsigned int prev;

	if (!r->tx.queues_stopped || !r->running || r->tx.paused ||
	    r->tx.occupied > WFO_TX_WAKE ||
	    (r->tx_active && wfo_tx_req_used(r, true) > WFO_TX_REQ_WAKE))
		return;
	r->tx.queues_stopped = false;
	r->tx.queue_wakes++;
	WRITE_ONCE(r->tx.credit_wake, true);
	r->host_ops->wake_queues(r->host_ctx);
	prev = atomic_fetch_or(WFO_TXQ_OWNED | WFO_TXQ_RERUN | WFO_TXQ_FLUSH,
			       &r->tx.schedule);
	if (!(prev & WFO_TXQ_OWNED) ||
	    hrtimer_try_to_cancel(&r->tx.batch_timer) > 0)
		wfo_tx_batch_kick(r);
}

static void wfo_tx_credit_poll(struct work_struct *work)
{
	struct wfo_radio *r = container_of(to_delayed_work(work),
					   struct wfo_radio, tx.credit_poll);
	unsigned long flags;

	spin_lock_irqsave(&r->lock, flags);
	wfo_tx_wake_check(r);
	if (r->tx.queues_stopped && r->running && !r->tx.paused)
		schedule_delayed_work(&r->tx.credit_poll, 1);
	spin_unlock_irqrestore(&r->lock, flags);
}

static void wfo_tx_stop_for_credit(struct wfo_radio *r)
{
	if (r->tx.queues_stopped)
		return;
	r->tx.queues_stopped = true;
	r->tx.queue_stops++;
	r->host_ops->stop_queues(r->host_ctx);
	if (r->tx_active)
		schedule_delayed_work(&r->tx.credit_poll, 1);
}

static bool wfo_tx_take_credit_wake(struct wfo_radio *r)
{
	return xchg(&r->tx.credit_wake, false);
}

/* DMA mapping */

static void wfo_tx_unmap(struct wfo_radio *r, const struct wfo_tx_slot *slot)
{
	struct device *dev = r->host_dma_dev;

	if (slot->map) {
		dma_unmap_sg(dev, slot->map->sg, slot->map->count,
			     DMA_TO_DEVICE);
		mempool_free(slot->map, r->tx.maps);
	} else {
		dma_unmap_single(dev, slot->dma, slot->bytes, DMA_TO_DEVICE);
	}
}

static int wfo_tx_sgvec(struct sk_buff *skb, struct scatterlist *sg,
			bool skip_head)
{
	const struct sk_buff *part = skb;
	unsigned int n = 0;

	do {
		const struct skb_shared_info *sh = skb_shinfo(part);
		unsigned int head = part == skb && skip_head ?
				    0 : skb_headlen(part);
		unsigned int i;

		if ((part != skb && sh->frag_list) ||
		    n + !!head + sh->nr_frags > WFO_TX_MAX_SEGS) {
			if (!skip_head && !skb_has_frag_list(skb) &&
			    skb_shinfo(skb)->nr_frags <= WFO_TX_MAX_SEGS)
				return skb_to_sgvec(skb, sg, 0, skb->len);
			return -EMSGSIZE;
		}
		if (head)
			sg_set_buf(&sg[n++], part->data, head);
		for (i = 0; i < sh->nr_frags; i++) {
			const skb_frag_t *frag = &sh->frags[i];

			if (skb_frag_size(frag))
				sg_set_page(&sg[n++], skb_frag_page(frag),
					    skb_frag_size(frag),
					    skb_frag_off(frag));
		}
		part = part == skb ? sh->frag_list : part->next;
	} while (part);

	if (!n)
		return -EMSGSIZE;
	sg_mark_end(&sg[n - 1]);
	return n;
}

/* Returns the WD address count, 0 when the frame must be linearized */
static int wfo_tx_map_sg(struct wfo_radio *r, struct wfo_tx_frame *f)
{
	struct device *dev = r->host_dma_dev;
	struct scatterlist *sg;
	struct wfo_tx_map *map;
	unsigned int i, addrs = 0;
	int count;

	map = mempool_alloc_preallocated(r->tx.maps);
	if (!map)
		return -ENOMEM;
	sg_init_table(map->sg, WFO_TX_MAX_SEGS + 1);
	count = wfo_tx_sgvec(f->skb, map->sg, f->inline_head);
	if (count <= 0 || count > f->max_addrs) {
		mempool_free(map, r->tx.maps);
		return 0;
	}
	map->count = count;
	map->dma_count = dma_map_sg(dev, map->sg, count, DMA_TO_DEVICE);
	if (!map->dma_count) {
		mempool_free(map, r->tx.maps);
		return -ENOMEM;
	}
	for_each_sg(map->sg, sg, map->dma_count, i)
		addrs += DIV_ROUND_UP(sg_dma_len(sg), WFO_TX_FRAG_BYTES);
	if (map->dma_count <= WFO_TX_MAX_SEGS && addrs <= f->max_addrs) {
		f->slot.map = map;
		return addrs;
	}
	dma_unmap_sg(dev, map->sg, map->count, DMA_TO_DEVICE);
	mempool_free(map, r->tx.maps);
	return 0;
}

static int wfo_tx_map(struct wfo_radio *r, struct wfo_tx_frame *f)
{
	struct device *dev = r->host_dma_dev;
	struct sk_buff *skb = f->skb;
	int ret;

	if (skb_is_nonlinear(skb)) {
		ret = wfo_tx_map_sg(r, f);
		if (ret)
			return ret;
		f->inline_head = false;
		ret = skb_linearize(skb);
		if (ret)
			return ret;
		f->linearized = true;
	}
	f->inline_head = false;
	f->slot.dma = dma_map_single(dev, skb->data, skb->len, DMA_TO_DEVICE);
	if (dma_mapping_error(dev, f->slot.dma))
		return -ENOMEM;
	return DIV_ROUND_UP(skb->len, WFO_TX_FRAG_BYTES);
}

/* Deferred skb release after complete_tx */

static bool wfo_skb_recyclable(struct sk_buff *skb)
{
	return refcount_read(&skb->users) == 1 && !skb_cloned(skb) &&
	       skb->fclone == SKB_FCLONE_UNAVAILABLE &&
	       !skb_shinfo(skb)->nr_frags;
}

static void wfo_skb_consume(struct sk_buff *skb)
{
	skb_dst_drop(skb);
	skb_orphan(skb);
	nf_reset_ct(skb);
	skb_ext_reset(skb);
	dev_consume_skb_any(skb);
}

static void wfo_tx_free_part(struct sk_buff *skb)
{
	if (wfo_skb_recyclable(skb) && !skb_has_frag_list(skb))
		wfo_skb_consume(skb);
	else
		dev_kfree_skb(skb);
}

static void wfo_tx_free_deferred(struct list_head *list)
{
	struct sk_buff *skb, *tmp, *sub, *next;

	list_for_each_entry_safe(skb, tmp, list, list) {
		list_del_init(&skb->list);
		if (!wfo_skb_recyclable(skb)) {
			dev_kfree_skb(skb);
			continue;
		}
		sub = skb_shinfo(skb)->frag_list;
		skb_shinfo(skb)->frag_list = NULL;
		for (; sub; sub = next) {
			next = sub->next;
			sub->next = NULL;
			wfo_tx_free_part(sub);
		}
		wfo_skb_consume(skb);
	}
}

/* TX reports */

static unsigned int wfo_tx_report_ring(unsigned int qsel)
{
	if (qsel < 8)
		return qsel & 3;
	if (qsel == WFO_QSEL_B0_MGMT)
		return WFO_RING_CH8;
	if (qsel == WFO_QSEL_B0_HI)
		return WFO_RING_CH9;
	return WFO_TX_RINGS;
}

static void wfo_tx_quota_release(struct wfo_radio *r,
				 const struct wfo_tx_slot *slot)
{
	u32 *pending = &r->peers[slot->macid].ac_pending[slot->ring];

	if (*pending)
		(*pending)--;
	WRITE_ONCE(*wfo_tx_ac_word(r, WFO_TX_ARM_AC_PENDING, slot->macid,
				   slot->ring), *pending);
	dma_wmb();
}

static void wfo_tx_account(struct wfo_radio *r, u32 rpt, __le16 seq)
{
	unsigned int status = FIELD_GET(WFO_RPT_STATUS, rpt);
	bool polluted = rpt & WFO_RPT_POLLUTED;

	if (r->tx.occupied)
		r->tx.occupied--;
	r->tx.completed++;
	r->tx.status_count[status]++;
	if (polluted)
		r->tx.polluted++;
	if (status || polluted) {
		r->tx.last_fail_report = rpt;
		r->tx.last_fail_seq = le16_to_cpu(seq) >> 4;
	}
}

static bool wfo_tx_complete(struct wfo_radio *r, u32 rpt,
			    struct list_head *free_list)
{
	unsigned int id = FIELD_GET(WFO_RPT_ID, rpt);
	unsigned int ring = wfo_tx_report_ring(FIELD_GET(WFO_RPT_QSEL, rpt));
	u8 addr[ETH_ALEN], bssid[ETH_ALEN];
	struct wfo_tx_slot slot;
	unsigned long flags;
	__le16 seq = 0;
	bool peer;

	if (id >= WFO_TX_ENTRIES || ring >= WFO_TX_RINGS)
		return false;
	spin_lock_irqsave(&r->lock, flags);
	if (!test_bit(id, r->tx.pending) || r->tx.slots[id].ring != ring ||
	    !r->tx.slots[id].skb) {
		spin_unlock_irqrestore(&r->lock, flags);
		return false;
	}
	slot = r->tx.slots[id];
	if (slot.pe_sequence)
		seq = get_unaligned((__le16 *)(r->tx.headers +
				    id * WFO_TX_HDR_BYTES +
				    offsetof(struct ieee80211_hdr, seq_ctrl)));
	r->tx.slots[id].skb = NULL;
	r->tx.slots[id].map = NULL;
	if (slot.quota_counted)
		wfo_tx_quota_release(r, &slot);
	__clear_bit(id, r->tx.pending);
	wfo_tx_account(r, rpt, seq);
	peer = slot.macid && slot.macid < WFO_MACIDS;
	if (peer) {
		memcpy(addr, r->peers[slot.macid].addr, ETH_ALEN);
		memcpy(bssid, r->peers[slot.macid].bssid, ETH_ALEN);
	}
	wfo_tx_wake_check(r);
	spin_unlock_irqrestore(&r->lock, flags);

	wfo_tx_unmap(r, &slot);
	r->host_ops->complete_tx(r->host_ctx, slot.skb,
				 FIELD_GET(WFO_RPT_STATUS, rpt),
				 rpt & WFO_RPT_POLLUTED, slot.firmware_rate,
				 slot.macid, peer ? addr : NULL,
				 peer ? bssid : NULL, seq, slot.pe_sequence,
				 free_list);
	return true;
}

void wfo_tx_report(struct wfo_radio *r, const u8 *data, unsigned int len)
{
	LIST_HEAD(free_list);
	unsigned int off;
	bool done = false;

	local_bh_disable();
	for (off = 0; off + 4 <= len; off += 4)
		done |= wfo_tx_complete(r, get_unaligned_le32(data + off),
					&free_list);
	if (!list_empty(&free_list))
		wfo_tx_free_deferred(&free_list);
	local_bh_enable();
	if (done && wq_has_sleeper(&r->wait))
		wake_up_all(&r->wait);
}

void wfo_tx_release_slots(struct wfo_radio *r)
{
	struct wfo_tx_slot slot;
	unsigned long flags;
	unsigned int id;

	for (id = 0; id < WFO_TX_ENTRIES; id++) {
		spin_lock_irqsave(&r->lock, flags);
		if (!r->tx.slots[id].skb) {
			spin_unlock_irqrestore(&r->lock, flags);
			continue;
		}
		slot = r->tx.slots[id];
		r->tx.slots[id].skb = NULL;
		r->tx.slots[id].map = NULL;
		__clear_bit(id, r->tx.pending);
		spin_unlock_irqrestore(&r->lock, flags);

		wfo_tx_unmap(r, &slot);
		r->host_ops->free_tx_skb(r->host_ctx, slot.skb);
	}
}

/* Flush */

static bool wfo_tx_busy(struct wfo_radio *r, int key_index)
{
	const struct wfo_tx_slot *slot;
	unsigned long flags;
	unsigned int id;
	bool busy = false;

	spin_lock_irqsave(&r->lock, flags);
	for_each_set_bit(id, r->tx.pending, WFO_TX_ENTRIES) {
		slot = &r->tx.slots[id];
		if (key_index < 0 ||
		    (slot->encrypted && slot->key_index == key_index)) {
			busy = true;
			break;
		}
	}
	spin_unlock_irqrestore(&r->lock, flags);
	return busy;
}

/* Waiters make the PE raise an event for every TX report */
static void wfo_tx_waiters_add(struct wfo_radio *r, int delta)
{
	unsigned long flags;

	spin_lock_irqsave(&r->lock, flags);
	wfo_pe1_wr(r, waiters, wfo_pe1_rd(r, waiters) + delta);
	dma_wmb();
	spin_unlock_irqrestore(&r->lock, flags);
}

int wfo_tx_flush_wait(struct wfo_radio *r, int key_index,
		      unsigned int timeout_ms)
{
	long left;

	wfo_tx_waiters_add(r, 1);
	left = wait_event_timeout(r->wait, !wfo_tx_busy(r, key_index),
				  msecs_to_jiffies(timeout_ms));
	wfo_tx_waiters_add(r, -1);
	return left ? 0 : -ETIMEDOUT;
}

int wfo_flush_key(void *wfo_ctx, unsigned int hw_key_idx)
{
	struct wfo_radio *r = wfo_ctx;

	if (!r || !READ_ONCE(r->tx_active))
		return 0;
	return wfo_tx_flush_wait(r, hw_key_idx, 1000);
}

void wfo_flush(void *wfo_ctx, bool drop)
{
	struct wfo_radio *r = wfo_ctx;

	if (!r || !READ_ONCE(r->tx_active) || drop)
		return;
	wfo_tx_flush_wait(r, -1, 500);
}

/* Request building */

static int wfo_tx_checksum_finish(struct sk_buff *skb)
{
	struct sk_buff *frags = skb_shinfo(skb)->frag_list, *part;
	unsigned int frag_bytes = 0;
	int ret;

	if (skb->ip_summed == CHECKSUM_PARTIAL) {
		/* Checksum only the head skb, not the A-MSDU frag_list */
		skb_walk_frags(skb, part)
			frag_bytes += part->len;
		skb_shinfo(skb)->frag_list = NULL;
		skb->len -= frag_bytes;
		skb->data_len -= frag_bytes;
		ret = skb_checksum_help(skb);
		skb->len += frag_bytes;
		skb->data_len += frag_bytes;
		skb_shinfo(skb)->frag_list = frags;
		if (ret)
			return ret;
	}
	for (part = frags; part; part = part->next) {
		if (part->ip_summed == CHECKSUM_PARTIAL) {
			ret = skb_checksum_help(part);
			if (ret)
				return ret;
		}
	}
	return 0;
}

/*
 * cfg80211 has ieee80211_hdrlen() with the same results, but it is not in
 * <linux/ieee80211.h> and this module must not depend on (backports)
 * cfg80211.
 */
static unsigned int wfo_ieee80211_hdrlen(__le16 fc)
{
	unsigned int len = 24;

	if (ieee80211_is_ext(fc))
		return 4;
	if (ieee80211_is_data(fc)) {
		if (ieee80211_has_a4(fc))
			len = 30;
		if (ieee80211_is_data_qos(fc)) {
			len += IEEE80211_QOS_CTL_LEN;
			if (ieee80211_has_order(fc))
				len += IEEE80211_HT_CTL_LEN;
		}
		return len;
	}
	if (ieee80211_is_mgmt(fc)) {
		if (ieee80211_has_order(fc))
			len += IEEE80211_HT_CTL_LEN;
		return len;
	}
	if (ieee80211_is_ctl(fc))
		/* ACK and CTS are 10 bytes, other control frames 16 */
		return (fc & cpu_to_le16(0x00e0)) == cpu_to_le16(0x00c0) ?
		       10 : 16;
	return len;
}

static int wfo_tx_pick_ring(struct wfo_tx_frame *f,
			    struct ieee80211_hdr *hdr)
{
	u8 ch = f->info->ch_dma;

	f->tid = 0;
	if (ch < WFO_TXCH_ACH4) {
		f->ring = ch;
		if (f->encap)
			f->tid = f->info->tid & (WFO_TIDS - 1);
		else if (ieee80211_is_data_qos(hdr->frame_control))
			f->tid = *ieee80211_get_qos_ctl(hdr) & (WFO_TIDS - 1);
	} else if (ch == WFO_TXCH_CH8) {
		f->ring = WFO_RING_CH8;
	} else if (ch == WFO_TXCH_CH9) {
		f->ring = WFO_RING_CH9;
	} else {
		return -EOPNOTSUPP;
	}
	return 0;
}

static int wfo_tx_classify(struct wfo_radio *r, struct wfo_tx_frame *f)
{
	struct wfo_peer *peer = &r->peers[f->macid];
	struct sk_buff *skb = f->skb;
	struct ieee80211_hdr *hdr = (void *)skb->data;
	struct sk_buff *part;
	__le16 fc;
	int ret;

	f->is_peer = f->macid && READ_ONCE(peer->is_sta);
	f->encap = f->info->encap;
	if (f->encap)
		f->hdr_len = peer->use_4addr ?
			     (peer->qos ? WFO_HDR_LEN_4ADDR_QOS : WFO_HDR_LEN_4ADDR) :
			     (peer->qos ? sizeof(struct ieee80211_qos_hdr) :
					  sizeof(struct ieee80211_hdr_3addr));
	else
		f->hdr_len = wfo_ieee80211_hdrlen(hdr->frame_control);
	f->pkt_len = f->encap ?
		     skb->len + f->hdr_len + WFO_LLC_SNAP_LEN - ETH_HLEN :
		     skb->len;
	if (f->pkt_len > FIELD_MAX(WFO_REQ2_LEN))
		return -EMSGSIZE;

	ret = wfo_tx_checksum_finish(skb);
	if (ret)
		return ret;

	hdr = (void *)skb->data;
	fc = hdr->frame_control;
	f->data = f->encap || ieee80211_is_data_present(fc);
	if (f->encap && f->is_peer && (peer->client || peer->use_4addr))
		f->mcast = false;
	else
		f->mcast = is_multicast_ether_addr(f->encap ? skb->data :
						   hdr->addr1);
	f->pe_seq = !f->encap && f->is_peer && ieee80211_is_data_qos(fc) &&
		    ieee80211_is_data_present(fc) &&
		    !ieee80211_has_morefrags(fc) &&
		    !(le16_to_cpu(hdr->seq_ctrl) & IEEE80211_SCTL_FRAG);
	f->amsdu = !f->encap && ieee80211_is_data_qos(fc) &&
		   (*ieee80211_get_qos_ctl(hdr) &
		    IEEE80211_QOS_CTL_A_MSDU_PRESENT);
	if (f->amsdu)
		skb_walk_frags(skb, part)
			f->frames++;
	return wfo_tx_pick_ring(f, hdr);
}

static u32 wfo_tx_rate_word(struct wfo_radio *r, const struct wfo_tx_frame *f)
{
	const struct cortina_wfo_tx_info *info = f->info;
	u32 cached, rate;

	if (info->use_rate || !f->is_peer || f->mcast || !f->data)
		return FIELD_PREP(WFO_REQ3_RATE, info->data_rate) |
		       FIELD_PREP(WFO_REQ3_GI_LTF, info->gi_ltf) |
		       FIELD_PREP(WFO_REQ3_BW, info->data_bw);
	cached = READ_ONCE(r->peers[f->macid].rate);
	if (cached & WFO_PEER_RATE_VALID)
		rate = cached & ~WFO_REQ3_INLINE_LEN;
	else
		rate = r->slot ? WFO_RATE_CCK1 : WFO_RATE_OFDM6;
	return rate | WFO_REQ3_FW_RATE;
}

/*
 * Short WD eligibility shared with A-MSDU aggregation: a large BE frame to
 * an 8852C peer that negotiated the short WD layout.
 */
bool wfo_tx_short_wd_ok(struct wfo_radio *r, unsigned int macid,
			unsigned int tid, unsigned int len)
{
	return wfo_is_8852c(r) && macid && macid < WFO_MACIDS && !tid &&
	       len > WFO_TX_SHORT_WD_MIN_LEN &&
	       READ_ONCE(r->peers[macid].short_wd);
}

static void wfo_tx_addr_budget(struct wfo_radio *r, struct wfo_tx_frame *f)
{
	const struct cortina_wfo_tx_info *info = f->info;

	f->max_addrs = WFO_TX_ADDRS - (f->encap || f->pe_seq);
	if (!r->tx.checksum && f->pe_seq && info->agg_en &&
	    (f->rate & WFO_REQ3_FW_RATE) && !(f->rate & WFO_REQ3_SMPS_DYN) &&
	    (!info->sec_en || !info->has_hw_key ||
	     (info->sec_pairwise_ccmp && !f->mcast)) &&
	    wfo_tx_short_wd_ok(r, f->macid, f->tid, f->pkt_len))
		f->max_addrs = WFO_TX_MAX_SEGS;
}

static int wfo_tx_prepare(struct wfo_radio *r, struct wfo_tx_frame *f)
{
	struct sk_buff *skb = f->skb;
	unsigned int head = skb_headlen(skb);
	int ret;

	/* PE sequenced frames carry their 802.11 header in the header page */
	f->inline_head = f->pe_seq && skb_is_nonlinear(skb) &&
			 head > f->hdr_len && head <= sizeof(f->saved) &&
			 (skb_shinfo(skb)->nr_frags || skb_has_frag_list(skb));
	if (f->encap)
		f->saved_len = ETH_HLEN;
	else if (f->inline_head)
		f->saved_len = head;
	else if (f->pe_seq)
		f->saved_len = f->hdr_len;

	f->rate = wfo_tx_rate_word(r, f);
	wfo_tx_addr_budget(r, f);
	memcpy(f->saved, skb->data, f->saved_len);
	ret = wfo_tx_map(r, f);
	if (ret < 0)
		return ret;
	f->addrs = ret;
	if (!f->inline_head && f->pe_seq)
		f->saved_len = f->hdr_len;
	return 0;
}

static u32 wfo_tx_word4(struct wfo_radio *r, const struct wfo_tx_frame *f)
{
	const struct cortina_wfo_tx_info *info = f->info;
	const struct ieee80211_hdr *hdr = (void *)f->skb->data;
	u32 seq, flags;

	if (f->encap || f->pe_seq)
		seq = f->tid;
	else if (ieee80211_is_ctl(hdr->frame_control))
		seq = 0;
	else
		seq = le16_to_cpu(hdr->seq_ctrl) >> 4;

	flags = FIELD_PREP(WFO_REQ4_SEQ, seq) |
		FIELD_PREP(WFO_REQ4_MACID, f->macid);
	if (wfo_tid_ind[f->tid])
		flags |= WFO_REQ4_TID_IND;
	if (info->no_ack)
		flags |= WFO_REQ4_NO_ACK;
	if (f->mcast)
		flags |= WFO_REQ4_MCAST;
	if (r->tx.checksum)
		flags |= WFO_REQ4_CSUM;
	if (f->encap)
		flags |= WFO_REQ4_ENCAP;
	if (r->peers[f->macid].client)
		flags |= WFO_REQ4_STA;
	if (r->peers[f->macid].use_4addr)
		flags |= WFO_REQ4_4ADDR;
	if (f->pe_seq)
		flags |= WFO_REQ4_PE_SEQ;
	return flags;
}

static void wfo_tx_key(struct wfo_tx_frame *f, u32 *req)
{
	const struct cortina_wfo_tx_info *info = f->info;

	if (!info->sec_en || !info->has_hw_key)
		return;
	f->key = FIELD_PREP(WFO_REQ5_SEC_CAM, info->sec_cam_idx) |
		 FIELD_PREP(WFO_REQ5_KEYID, info->sec_keyid);
	if (info->sec_pairwise_ccmp && f->data && !f->mcast) {
		f->flags |= WFO_REQ4_HW_PN;
		return;
	}
	f->flags |= WFO_REQ4_SW_PN;
	req[6] = get_unaligned_le32(info->sec_seq);
	req[7] = get_unaligned_le16(info->sec_seq + 4);
}

static u32 wfo_tx_word5(struct wfo_radio *r, const struct wfo_tx_frame *f)
{
	const struct cortina_wfo_tx_info *info = f->info;
	const struct wfo_peer *peer = &r->peers[f->macid];
	u32 agg = 0;

	if (info->agg_en)
		agg = peer->tx_ba[f->tid] ?:
		      min_t(unsigned int, info->ampdu_num + 1, WFO_TX_AGG_MAX);
	return FIELD_PREP(WFO_REQ5_AGG, agg) |
	       FIELD_PREP(WFO_REQ5_DENSITY, info->ampdu_density) | f->key |
	       (peer->preload ? WFO_REQ5_PRELOAD : 0);
}

static void wfo_tx_fill_segs(struct wfo_radio *r, struct wfo_tx_frame *f,
			     u32 *req, unsigned int segs)
{
	struct scatterlist *sg;
	unsigned int i, w;

	if (!f->slot.map) {
		req[WFO_REQ_HDR_WORDS] = lower_32_bits(f->slot.dma);
		req[WFO_REQ_HDR_WORDS + 1] = f->skb->len;
		return;
	}
	for_each_sg(f->slot.map->sg, sg, segs, i) {
		w = i == WFO_REQ_INLINE_SEGS ? WFO_REQ_SEG13_WORD :
		    WFO_REQ_HDR_WORDS + 2 * i;
		req[w] = lower_32_bits(sg_dma_address(sg));
		req[w + 1] = sg_dma_len(sg);
	}
	r->tx.scatter_packets++;
	r->tx.scatter_segments += segs;
}

static unsigned int wfo_tx_build(struct wfo_radio *r, struct wfo_tx_frame *f,
				 unsigned int id, unsigned int next, u32 *req)
{
	unsigned int segs = f->slot.map ? f->slot.map->dma_count : 1;
	u32 rate = f->rate;

	f->flags = wfo_tx_word4(r, f);
	wfo_tx_key(f, req);
	if (f->inline_head)
		rate |= FIELD_PREP(WFO_REQ3_INLINE_LEN, f->saved_len);
	if (f->addrs + (f->encap || f->pe_seq) > WFO_TX_ADDRS) {
		f->flags |= WFO_REQ4_SHORT_WD;
		f->short_wd = true;
	}

	req[0] = id;
	req[1] = FIELD_PREP(WFO_REQ1_RING, f->ring) |
		 FIELD_PREP(WFO_REQ1_SLOT, r->tx.ring_producer[f->ring]) |
		 FIELD_PREP(WFO_REQ1_NEXT, next);
	req[2] = FIELD_PREP(WFO_REQ2_LEN, f->pkt_len) |
		 FIELD_PREP(WFO_REQ2_HDR_LEN, f->hdr_len) |
		 FIELD_PREP(WFO_REQ2_SEGS, segs);
	req[3] = rate;
	req[4] = f->flags;
	req[5] = wfo_tx_word5(r, f);
	wfo_tx_fill_segs(r, f, req, segs);
	return segs;
}

/* PE sequenced unicast data the PE may also send from the NI path */
static bool wfo_tx_native_template(struct wfo_radio *r,
				   const struct wfo_tx_frame *f)
{
	const struct cortina_wfo_tx_info *info = f->info;
	const struct ieee80211_hdr *hdr = (void *)f->skb->data;
	const struct wfo_peer *peer = &r->peers[f->macid];
	bool fromds = ieee80211_has_fromds(hdr->frame_control);
	bool tods = ieee80211_has_tods(hdr->frame_control);
	bool dir_ok;

	if (peer->use_4addr)
		dir_ok = fromds && tods;
	else if (peer->client)
		dir_ok = tods && !fromds;
	else
		dir_ok = info->is_ap_vif && fromds && !tods;

	return f->pe_seq && (f->flags & WFO_REQ4_HW_PN) &&
	       READ_ONCE(peer->authorized) && dir_ok &&
	       !info->no_ack && !info->no_ps_buffer && !info->ps_response;
}

/*
 * The NI downlink path builds its requests from this per-peer template. The
 * firmware sets words 0-1 itself and takes words 2-7 as they are.
 */
static void wfo_tx_peer_template(struct wfo_radio *r,
				 const struct wfo_tx_frame *f, const u32 *req)
{
	const struct wfo_peer *peer = &r->peers[f->macid];
	const struct ieee80211_hdr *hdr = (void *)f->skb->data;
	u32 tmpl[WFO_REQ_HDR_WORDS] = {};
	const u8 *da;

	if (!f->is_peer || f->tid)
		return;
	if (f->encap) {
		memcpy(&tmpl[2], &req[2], (WFO_REQ_HDR_WORDS - 2) * 4);
		if (peer->rate & WFO_PEER_RATE_VALID)
			tmpl[3] = peer->rate & ~WFO_PEER_RATE_VALID;
		da = (peer->client || peer->use_4addr) ? NULL : f->skb->data;
	} else if (wfo_tx_native_template(r, f)) {
		tmpl[2] = FIELD_PREP(WFO_REQ2_HDR_LEN,
				     peer->use_4addr ? WFO_HDR_LEN_4ADDR_QOS :
						       sizeof(struct ieee80211_qos_hdr));
		tmpl[3] = (peer->rate & ~WFO_PEER_RATE_VALID) |
			  WFO_REQ3_FW_RATE;
		tmpl[4] = FIELD_PREP(WFO_REQ4_MACID, f->macid) |
			  WFO_REQ4_ENCAP | WFO_REQ4_HW_PN |
			  (r->tx.checksum ? WFO_REQ4_CSUM : 0) |
			  (peer->client ? WFO_REQ4_STA : 0) |
			  (peer->use_4addr ? WFO_REQ4_4ADDR : 0);
		tmpl[5] = req[5];
		da = hdr->addr1;
	} else {
		return;
	}
	memcpy(wfo_tmpl(r, f->macid), tmpl, sizeof(tmpl));
	if (da)
		memcpy(wfo_tx_peer_addr(r, f->macid), da, ETH_ALEN);
}

static bool wfo_tx_over_quota(struct wfo_radio *r,
			      const struct wfo_tx_frame *f)
{
	u32 quota = r->tx.wmm_quota;

	if (!quota || !f->is_peer || !f->data || f->ring >= WFO_ACS)
		return false;
	return r->peers[f->macid].ac_pending[f->ring] +
	       READ_ONCE(*wfo_tx_ac_word(r, WFO_TX_NI_AC_PENDING, f->macid,
					 f->ring)) >= quota;
}

static void wfo_tx_fill_slot(struct wfo_tx_frame *f)
{
	const struct cortina_wfo_tx_info *info = f->info;
	const struct ieee80211_hdr *hdr = (void *)f->skb->data;
	struct wfo_tx_slot *slot = &f->slot;

	slot->ring = f->ring;
	slot->pe_sequence = f->pe_seq;
	slot->macid = f->macid;
	slot->tid = f->encap || ieee80211_is_data_qos(hdr->frame_control) ?
		    f->tid : WFO_TIDS;
	slot->encrypted = info->sec_en && info->has_hw_key;
	slot->key_index = slot->encrypted ? info->sec_cam_idx : 0;
	slot->firmware_rate = f->rate & WFO_REQ3_FW_RATE;
	slot->quota_counted = f->is_peer && f->data && f->ring < WFO_ACS;
}

static void wfo_tx_commit(struct wfo_radio *r, struct wfo_tx_frame *f,
			  unsigned int id, unsigned int next,
			  unsigned int used)
{
	struct wfo_peer *peer = &r->peers[f->macid];
	struct sk_buff *skb = f->skb;

	wfo_tx_fill_slot(f);
	if (f->slot.quota_counted) {
		peer->ac_pending[f->ring]++;
		WRITE_ONCE(*wfo_tx_ac_word(r, WFO_TX_ARM_AC_PENDING, f->macid,
					   f->ring), peer->ac_pending[f->ring]);
	}
	r->tx.slots[id] = f->slot;
	__set_bit(id, r->tx.pending);
	if (f->is_peer && f->data) {
		peer->arm_tx_bytes += skb->len;
		peer->arm_tx_pkts += f->frames;
	}
	r->tx.linearized += f->linearized;
	r->tx.amsdu_packets += f->amsdu;
	r->tx.short_wd_packets += f->short_wd;
	if (++r->tx.occupied > r->tx.max_occupied)
		r->tx.max_occupied = r->tx.occupied;
	r->tx.ring_producer[f->ring] = next;
	r->tx.submitted++;
	skb_tx_timestamp(skb);
	dma_wmb();
	r->tx.producer = (r->tx.producer + 1) & (WFO_TX_REQ_ENTRIES - 1);
	wfo_pe1_wr(r, req_prod, r->tx.producer);
	dma_wmb();
	if (r->tx.occupied >= WFO_TX_STOP || used + 1 >= WFO_TX_REQ_STOP)
		wfo_tx_stop_for_credit(r);
}

/* Called with r->lock held */
static int wfo_tx_submit(struct wfo_radio *r, struct wfo_tx_frame *f)
{
	u32 req[WFO_REQ_MAX_WORDS] = {};
	unsigned int id, next, used, segs, words;

	if (!READ_ONCE(r->running))
		return -ENETDOWN;
	if (wfo_tx_over_quota(r, f)) {
		/* wake_check restarts the queues once credit returns */
		wfo_tx_stop_for_credit(r);
		return -ENOSPC;
	}
	id = find_first_zero_bit(r->tx.pending, WFO_TX_ENTRIES);
	used = wfo_tx_req_used(r, false);
	if (id == WFO_TX_ENTRIES || used == WFO_TX_REQ_ENTRIES - 1) {
		wfo_tx_stop_for_credit(r);
		r->tx.full++;
		return -ENOSPC;
	}
	next = (r->tx.ring_producer[f->ring] + 1) & (WFO_TX_ENTRIES - 1);
	segs = wfo_tx_build(r, f, id, next, req);

	if (f->saved_len)
		memcpy(r->tx.headers + id * WFO_TX_HDR_BYTES, f->saved,
		       f->saved_len);
	wfo_tx_peer_template(r, f, req);
	words = segs < WFO_REQ_INLINE_SEGS ?
		WFO_REQ_HDR_WORDS + 2 * segs : WFO_REQ_MAX_WORDS;
	memcpy(wfo_pe1_tbl(r, WFO_TX_REQ_RING +
			   r->tx.producer * WFO_TX_REQ_BYTES),
	       req, words * sizeof(*req));
	wfo_tx_commit(r, f, id, next, used);
	return 0;
}

int wfo_tx_request(void *wfo_ctx, struct sk_buff *skb,
		   const struct cortina_wfo_tx_info *tx_info)
{
	struct wfo_radio *r = wfo_ctx;
	struct wfo_tx_frame f = {
		.info = tx_info,
		.skb = skb,
		.slot = { .skb = skb, .bytes = skb->len },
		.macid = tx_info->macid,
		.frames = 1,
	};
	unsigned long flags;
	int ret;

	if (!r || !READ_ONCE(r->tx_active))
		return -EOPNOTSUPP;
	if (f.macid >= WFO_MACIDS)
		return -EINVAL;
	ret = wfo_tx_classify(r, &f);
	if (ret)
		return ret;
	ret = wfo_tx_prepare(r, &f);
	if (ret)
		return ret;

	spin_lock_irqsave(&r->lock, flags);
	ret = wfo_tx_submit(r, &f);
	spin_unlock_irqrestore(&r->lock, flags);
	if (ret)
		wfo_tx_unmap(r, &f.slot);
	return ret;
}

/* TXQ scheduling and HE160 BE batching */

static unsigned int wfo_tx_pick_cpu(struct wfo_radio *r, unsigned int macid)
{
	if (macid && READ_ONCE(r->traffic.peer) == macid &&
	    READ_ONCE(r->peers[macid].traffic.mode) == WFO_TRAFFIC_TX &&
	    cpu_online(WFO_BATCH_ALT_CPU))
		return WFO_BATCH_ALT_CPU;
	return WFO_BATCH_CPU;
}

/* BE traffic of a single HE160 station is held back to build batches */
static bool wfo_txq_should_hold(void *wfo_ctx, u8 macid, u8 ac, u8 tid)
{
	struct wfo_radio *r = wfo_ctx;
	const struct wfo_peer *peer;

	if (!macid || macid >= WFO_MACIDS || tid || ac != WFO_AC_BE ||
	    r->slot)
		return false;
	peer = &r->peers[macid];
	return READ_ONCE(peer->is_sta) &&
	       READ_ONCE(peer->bw) == CORTINA_WFO_BW_160 &&
	       READ_ONCE(peer->tx_ba[0]);
}

static void wfo_tx_arm_tail(struct wfo_radio *r, bool rearm)
{
	ktime_t left;

	if (!rearm) {
		r->tx.tail_deadline = 0;
		return;
	}
	if (!r->tx.tail_deadline)
		r->tx.tail_deadline =
			ktime_add_us(ktime_get(),
				     READ_ONCE(r->tx.batch_us) ?: WFO_BATCH_US);
	if (!READ_ONCE(r->running) ||
	    (atomic_read(&r->tx.schedule) &
	     (WFO_TXQ_EXPEDITE | WFO_TXQ_FLUSH)) ||
	    hrtimer_active(&r->tx.batch_timer))
		return;

	left = ktime_sub(r->tx.tail_deadline, ktime_get());
	if (left <= 0) {
		atomic_or(WFO_TXQ_RERUN | WFO_TXQ_EXPEDITE, &r->tx.schedule);
		return;
	}
	WRITE_ONCE(r->tx.batch_cpu,
		   wfo_tx_pick_cpu(r, READ_ONCE(r->traffic.peer)));
	hrtimer_start(&r->tx.batch_timer, left, HRTIMER_MODE_REL_PINNED_SOFT);
}

static void wfo_tx_queues(struct tasklet_struct *t)
{
	struct wfo_radio *r = from_tasklet(r, t, tx.tasklet);
	bool flush_tail, rearm = false;
	unsigned int req;

	req = atomic_fetch_andnot(WFO_TXQ_RERUN | WFO_TXQ_EXPEDITE |
				  WFO_TXQ_FLUSH, &r->tx.schedule);
	if (READ_ONCE(r->running) && READ_ONCE(r->tx_active)) {
		flush_tail = !(req & WFO_TXQ_EXPEDITE) ||
			     (req & WFO_TXQ_FLUSH);
		if (wfo_tx_take_credit_wake(r) ||
		    (r->tx.tail_deadline &&
		     ktime_compare(ktime_get(), r->tx.tail_deadline) >= 0))
			flush_tail = true;
		if (flush_tail)
			r->tx.tail_deadline = 0;

		r->host_ops->drain_txqs(r->host_ctx, flush_tail,
					WFO_BATCH_TAIL_BYTES,
					wfo_txq_should_hold, r, &rearm);
		wfo_tx_arm_tail(r, rearm);
	}

	/* Drop ownership, then take it back if a rerun was requested */
	smp_mb__before_atomic();
	if ((atomic_fetch_andnot(WFO_TXQ_OWNED, &r->tx.schedule) &
	     WFO_TXQ_RERUN) &&
	    READ_ONCE(r->running) && READ_ONCE(r->tx_active) &&
	    !READ_ONCE(r->tx.queues_stopped) &&
	    !(atomic_fetch_or(WFO_TXQ_OWNED, &r->tx.schedule) &
	      WFO_TXQ_OWNED))
		tasklet_schedule(&r->tx.tasklet);
}

static void wfo_tx_batch_dispatch(struct work_struct *work)
{
	struct wfo_radio *r = container_of(work, struct wfo_radio,
					   tx.batch_dispatch);

	if (READ_ONCE(r->running) && READ_ONCE(r->tx_active))
		tasklet_schedule(&r->tx.tasklet);
}

static void wfo_tx_batch_kick(struct wfo_radio *r)
{
	unsigned int cpu = READ_ONCE(r->tx.batch_cpu);

	if (cpu >= nr_cpu_ids || !cpu_online(cpu))
		cpu = WFO_BATCH_CPU;
	if (smp_processor_id() == cpu || !cpu_online(cpu))
		tasklet_schedule(&r->tx.tasklet);
	else
		queue_work_on(cpu, system_bh_highpri_wq,
			      &r->tx.batch_dispatch);
}

static enum hrtimer_restart wfo_tx_batch_timer(struct hrtimer *timer)
{
	struct wfo_radio *r = container_of(timer, struct wfo_radio,
					   tx.batch_timer);

	if (READ_ONCE(r->running) && READ_ONCE(r->tx_active))
		wfo_tx_batch_kick(r);
	return HRTIMER_NORESTART;
}

/* Returns true when the batch was dispatched right away */
static bool wfo_tx_batch_start(struct wfo_radio *r, u8 macid)
{
	unsigned int us = READ_ONCE(r->tx.batch_us) ?: WFO_BATCH_US;

	WRITE_ONCE(r->tx.batch_cpu, wfo_tx_pick_cpu(r, macid));
	if (wfo_tx_take_credit_wake(r) ||
	    (atomic_read(&r->tx.schedule) & WFO_TXQ_EXPEDITE)) {
		wfo_tx_batch_kick(r);
		return true;
	}
	hrtimer_start(&r->tx.batch_timer, ns_to_ktime(us * NSEC_PER_USEC),
		      HRTIMER_MODE_REL_PINNED_SOFT);
	/* Arm the timer before the caller rereads EXPEDITE, so a concurrent
	 * expedite request either sees the timer or is seen by the caller.
	 */
	smp_mb();
	return false;
}

bool wfo_wake_tx_queue(void *wfo_ctx, u8 macid, u8 ac, u8 tid, bool is_ap,
		       unsigned long depth_frames)
{
	struct wfo_radio *r = wfo_ctx;
	unsigned int req = WFO_TXQ_OWNED | WFO_TXQ_RERUN;
	bool batch;

	if (!r || !READ_ONCE(r->running) || !READ_ONCE(r->tx_active))
		return false;

	batch = is_ap && wfo_txq_should_hold(r, macid, ac, tid);
	if (!batch)
		req |= WFO_TXQ_EXPEDITE | WFO_TXQ_FLUSH;
	else if (depth_frames >= (READ_ONCE(r->tx.batch_frames) ?:
				  WFO_BATCH_FRAMES))
		req |= WFO_TXQ_EXPEDITE;

	if (!(atomic_fetch_or(req, &r->tx.schedule) & WFO_TXQ_OWNED)) {
		if (!batch) {
			tasklet_schedule(&r->tx.tasklet);
			return true;
		}
		if (wfo_tx_batch_start(r, macid))
			return true;
	}
	if (((atomic_read(&r->tx.schedule) & WFO_TXQ_EXPEDITE) ||
	     READ_ONCE(r->tx.credit_wake)) &&
	    hrtimer_try_to_cancel(&r->tx.batch_timer) > 0)
		wfo_tx_batch_kick(r);
	return true;
}

void wfo_tx_init(struct wfo_radio *r)
{
	INIT_DELAYED_WORK(&r->tx.credit_poll, wfo_tx_credit_poll);
	INIT_WORK(&r->tx.batch_dispatch, wfo_tx_batch_dispatch);
	tasklet_setup(&r->tx.tasklet, wfo_tx_queues);
	hrtimer_setup(&r->tx.batch_timer, wfo_tx_batch_timer,
		      CLOCK_MONOTONIC, HRTIMER_MODE_REL_PINNED_SOFT);
	r->tx.batch_us = WFO_BATCH_US;
	r->tx.batch_frames = WFO_BATCH_FRAMES;
	r->tx.batch_cpu = WFO_BATCH_CPU;
}
