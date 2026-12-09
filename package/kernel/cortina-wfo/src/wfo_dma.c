// SPDX-License-Identifier: GPL-2.0-only
/*
 * The radio's PCIe host DMA while the PE drives it: pausing and resuming the
 * engine, pointing the TX and RX buffer descriptor rings at PE-owned memory,
 * and allocating those rings and the RX buffers.
 */
#include <linux/bitfield.h>
#include <linux/delay.h>
#include <linux/iopoll.h>
#include <linux/netdevice.h>
#include <linux/skbuff.h>
#include <linux/slab.h>
#include <linux/unaligned.h>

#include "wfo.h"

#define WFO_BD_BYTES		8
#define WFO_TX_RING_BYTES	(WFO_TX_RINGS * WFO_TX_ENTRIES * WFO_BD_BYTES)
#define WFO_TX_WD_AREA_BYTES	(WFO_TX_WD_PAGES * WFO_TX_WD_BYTES)
#define WFO_TX_HDR_AREA_BYTES	(WFO_TX_HDR_IDS * WFO_TX_HDR_BYTES)
#define WFO_RX_BD_AREA_BYTES	(WFO_RX_ENTRIES * WFO_BD_BYTES)
#define WFO_RX_ADDR_BYTES	(WFO_RX_BUFFERS * sizeof(u32))
/* RPQ buffers and the PE forward area: one RPQ buffer per RX entry */
#define WFO_RPQ_AREA_BYTES	(WFO_RX_ENTRIES * WFO_RPQ_BUFFER_BYTES)

#define WFO_DMA_STOP_ALL	(WFO_DMA_STOP_TX | WFO_DMA_STOP_RXQ | \
				 WFO_DMA_STOP_RPQ)
#define WFO_HAXI_HCI_EN		(WFO_HAXI_TXHCI_EN | WFO_HAXI_RXHCI_EN)

/* TX BD RAM: prefetch slice of a channel */
#define WFO_BDRAM_START		GENMASK(7, 0)
#define WFO_BDRAM_MAX		GENMASK(15, 8)
#define WFO_BDRAM_MIN		GENMASK(23, 16)
#define WFO_BDRAM_PER_CH	5

/* Host TX channels handed to the PE, in PE ring order */
static const struct wfo_tx_ch {
	u8 ch;
	u16 idx;		/* host/hardware index register */
	u16 num;		/* ring size register */
	u16 desa;		/* ring address, low word; high word follows */
	u16 bdram;
} wfo_tx_chs[WFO_TX_RINGS] = {
	{ 0, 0x1058, 0x1024, 0x1230, 0x1300 },	/* ACH0 */
	{ 1, 0x105c, 0x1026, 0x1238, 0x1304 },	/* ACH1 */
	{ 2, 0x1060, 0x1028, 0x1240, 0x1308 },	/* ACH2 */
	{ 3, 0x1064, 0x102a, 0x1248, 0x130c },	/* ACH3 */
	{ 8, 0x1078, 0x1034, 0x1270, 0x1320 },	/* CH8 */
	{ 9, 0x107c, 0x1036, 0x1278, 0x1324 },	/* CH9 */
};

void wfo_dma_pause(struct wfo_radio *r)
{
	wfo_w32_set(r, WFO_R_HAXI_DMA_STOP1, WFO_DMA_STOP_ALL);
	wfo_w32_set(r, WFO_R_HAXI_DMA_STOP2, WFO_DMA_STOP2_ALL);
	wfo_w32_clr(r, WFO_R_HAXI_INIT_CFG1, WFO_HAXI_HCI_EN);
	wfo_w32_set(r, WFO_R_HAXI_INIT_CFG1, WFO_HAXI_STOP_AXI_MST);
}

void wfo_dma_resume(struct wfo_radio *r)
{
	wfo_w32_clr(r, WFO_R_HAXI_DMA_STOP1, WFO_DMA_STOP_ALL);
	wfo_w32_clr(r, WFO_R_HAXI_DMA_STOP2, WFO_DMA_STOP2_ALL);
	wfo_w32_clr(r, WFO_R_HAXI_INIT_CFG1, WFO_HAXI_STOP_AXI_MST);
	wfo_w32_set(r, WFO_R_HAXI_INIT_CFG1, WFO_HAXI_HCI_EN);
}

static int wfo_dma_poll_clear(struct wfo_radio *r, u32 reg, u32 mask,
			      u32 *val)
{
	return read_poll_timeout(wfo_r32, *val, !(*val & mask), 10, 100000,
				 false, r, reg);
}

/* The BUSY1 bits sit at the same positions as the channel stop bits */
void wfo_dma_wait_idle(struct wfo_radio *r)
{
	u32 val;

	if (wfo_dma_poll_clear(r, WFO_R_HAXI_DMA_BUSY1, WFO_DMA_STOP_TX,
			       &val)) {
		dev_warn(r->dma_dev, "radio%u: TX DMA still busy (0x%08x)\n",
			 r->slot, val);
		usleep_range(1000, 2000);
	}
	if (wfo_dma_poll_clear(r, WFO_R_HAXI_DMA_BUSY3, WFO_DMA_BUSY3_RX,
			       &val)) {
		dev_warn(r->dma_dev, "radio%u: RX DMA still busy (0x%08x)\n",
			 r->slot, val);
		usleep_range(1000, 2000);
	}
}

static int wfo_dma_setup_tx(struct wfo_radio *r)
{
	unsigned int i;
	u32 val;
	int ret;

	wfo_w32_set(r, WFO_R_HAXI_DMA_STOP1, WFO_DMA_STOP_TX);
	ret = wfo_dma_poll_clear(r, WFO_R_HAXI_DMA_BUSY1, WFO_DMA_STOP_TX,
				 &val);
	if (ret)
		return ret;
	wfo_w32(r, WFO_R_TXBD_RWPTR_CLR1, WFO_TXBD_CLR_ALL);

	for (i = 0; i < WFO_TX_RINGS; i++) {
		const struct wfo_tx_ch *ch = &wfo_tx_chs[i];
		dma_addr_t bd = r->tx.ring_dma +
				i * WFO_TX_ENTRIES * WFO_BD_BYTES;

		ret = wfo_dma_poll_clear(r, ch->idx, WFO_BD_IDX_MASK, &val);
		if (ret)
			return ret;
		wfo_w32(r, ch->desa, lower_32_bits(bd) | WFO_BD_DESA_VALID);
		wfo_w32(r, ch->desa + 4, 0);
		wfo_w16(r, ch->num, WFO_TX_ENTRIES);
		wfo_w32(r, ch->bdram,
			FIELD_PREP(WFO_BDRAM_START, ch->ch * WFO_BDRAM_PER_CH) |
			FIELD_PREP(WFO_BDRAM_MAX, WFO_BDRAM_PER_CH) |
			FIELD_PREP(WFO_BDRAM_MIN, ch->ch < 8 ? 2 : 1));
		r->tx.ring_producer[i] = 0;
	}
	return 0;
}

static int wfo_dma_setup_rx_ring(struct wfo_radio *r, u32 idx, u32 num,
				 u32 desa, dma_addr_t bd)
{
	u32 val;
	int ret;

	ret = wfo_dma_poll_clear(r, idx, WFO_BD_IDX_MASK, &val);
	if (ret)
		return ret;
	wfo_w16(r, num, WFO_RX_ENTRIES);
	wfo_w32(r, desa, lower_32_bits(bd) | WFO_BD_DESA_VALID);
	wfo_w32(r, desa + 4, 0);
	return 0;
}

static int wfo_dma_setup_rx(struct wfo_radio *r)
{
	u32 val;
	int ret;

	ret = wfo_dma_poll_clear(r, WFO_R_HAXI_DMA_BUSY3, WFO_DMA_BUSY3_RX,
				 &val);
	if (ret)
		return ret;
	wfo_w32(r, WFO_R_RXBD_RWPTR_CLR, WFO_RXBD_CLR_ALL);
	ret = wfo_dma_setup_rx_ring(r, WFO_R_RXQ_RXBD_IDX, WFO_R_RXQ_RXBD_NUM,
				    WFO_R_RXQ_RXBD_DESA_L, r->rx.rxbd_dma);
	if (ret)
		return ret;
	ret = wfo_dma_setup_rx_ring(r, WFO_R_RPQ_RXBD_IDX, WFO_R_RPQ_RXBD_NUM,
				    WFO_R_RPQ_RXBD_DESA_L, r->rx.rpqbd_dma);
	if (ret)
		return ret;

	wfo_w32_set(r, WFO_R_HAXI_INIT_CFG1, WFO_HAXI_RST_BDRAM);
	ret = read_poll_timeout(wfo_r32, val, !(val & WFO_HAXI_RST_BDRAM),
				50, 500000, false, r, WFO_R_HAXI_INIT_CFG1);
	if (ret)
		return ret;

	r->rx.consumer = 0;
	r->rx.tag = 0;
	r->rx.rpq_consumer = 0;
	r->rx.rpq_tag = 0;
	return 0;
}

int wfo_dma_configure(struct wfo_radio *r)
{
	int ret;

	ret = wfo_dma_setup_tx(r);
	if (ret)
		return ret;
	return wfo_dma_setup_rx(r);
}

static int wfo_dma_rx_buf(struct wfo_radio *r, struct wfo_rx_buf *buf)
{
	struct sk_buff *skb;
	dma_addr_t dma;

	skb = alloc_skb(WFO_RX_BUFFER_BYTES + NET_SKB_PAD, GFP_KERNEL);
	if (!skb)
		return -ENOMEM;
	skb_reserve(skb, NET_SKB_PAD);
	/* Info word: nothing received yet */
	put_unaligned_le32(0, skb->data);
	dma = dma_map_single(r->dma_dev, skb->data, WFO_RX_BUFFER_BYTES,
			     DMA_BIDIRECTIONAL);
	if (dma_mapping_error(r->dma_dev, dma)) {
		kfree_skb(skb);
		return -EIO;
	}
	buf->data = skb->data;
	buf->dma = dma;
	buf->skb = skb;
	return 0;
}

static void wfo_dma_fill_rx_bds(struct wfo_radio *r)
{
	unsigned int id;

	for (id = 0; id < WFO_RX_ENTRIES; id++) {
		__le32 *rxq = (__le32 *)(r->rx.rxbd + id * WFO_BD_BYTES);
		__le32 *rpq = (__le32 *)(r->rx.rpqbd + id * WFO_BD_BYTES);
		dma_addr_t rpq_buf = r->rx.rpq_bufs_dma +
				     id * WFO_RPQ_BUFFER_BYTES;

		rxq[0] = cpu_to_le32(WFO_RX_BUFFER_BYTES);
		rxq[1] = cpu_to_le32(lower_32_bits(r->rx.bufs[id].dma));
		r->rx.slot_ids[id] = id;
		rpq[0] = cpu_to_le32(WFO_RPQ_BUFFER_BYTES);
		rpq[1] = cpu_to_le32(lower_32_bits(rpq_buf));
	}
	dma_wmb();
}

static int wfo_dma_alloc_rx(struct wfo_radio *r)
{
	struct device *dev = r->dma_dev;
	unsigned int id;
	int ret;

	r->rx.bufs = kcalloc(WFO_RX_BUFFERS, sizeof(*r->rx.bufs), GFP_KERNEL);
	if (!r->rx.bufs)
		return -ENOMEM;
	r->rx.addresses = dma_alloc_coherent(dev, WFO_RX_ADDR_BYTES,
					     &r->rx.addresses_dma, GFP_KERNEL);
	r->rx.rxbd = dma_alloc_coherent(dev, WFO_RX_BD_AREA_BYTES,
					&r->rx.rxbd_dma, GFP_KERNEL);
	r->rx.rpqbd = dma_alloc_coherent(dev, WFO_RX_BD_AREA_BYTES,
					 &r->rx.rpqbd_dma, GFP_KERNEL);
	r->rx.rpq_bufs = dma_alloc_coherent(dev, WFO_RPQ_AREA_BYTES,
					    &r->rx.rpq_bufs_dma, GFP_KERNEL);
	if (!r->rx.addresses || !r->rx.rxbd || !r->rx.rpqbd ||
	    !r->rx.rpq_bufs)
		return -ENOMEM;

	for (id = 0; id < WFO_RX_BUFFERS; id++) {
		ret = wfo_dma_rx_buf(r, &r->rx.bufs[id]);
		if (ret)
			return ret;
		r->rx.addresses[id] = lower_32_bits(r->rx.bufs[id].dma);
	}
	wfo_dma_fill_rx_bds(r);
	return 0;
}

static int wfo_dma_alloc_tx(struct wfo_radio *r)
{
	struct device *dev = r->dma_dev;

	r->tx.ring = dma_alloc_coherent(dev, WFO_TX_RING_BYTES,
					&r->tx.ring_dma, GFP_KERNEL);
	r->tx.wd_pages = dma_alloc_coherent(dev, WFO_TX_WD_AREA_BYTES,
					    &r->tx.wd_pages_dma, GFP_KERNEL);
	r->tx.headers = dma_alloc_coherent(dev, WFO_TX_HDR_AREA_BYTES,
					   &r->tx.headers_dma, GFP_KERNEL);
	if (!r->tx.ring || !r->tx.wd_pages || !r->tx.headers)
		return -ENOMEM;
	return 0;
}

int wfo_dma_alloc(struct wfo_radio *r)
{
	int ret;

	ret = wfo_dma_alloc_tx(r);
	if (!ret)
		ret = wfo_dma_alloc_rx(r);
	if (!ret) {
		r->rx.forward = dma_alloc_coherent(r->dma_dev,
						   WFO_RPQ_AREA_BYTES,
						   &r->rx.forward_dma,
						   GFP_KERNEL);
		if (!r->rx.forward)
			ret = -ENOMEM;
	}
	if (ret)
		wfo_dma_free(r);
	return ret;
}

static void wfo_dma_release(struct wfo_radio *r, size_t bytes, void *cpu,
			    dma_addr_t dma)
{
	if (cpu)
		dma_free_coherent(r->dma_dev, bytes, cpu, dma);
}

static void wfo_dma_free_rx_bufs(struct wfo_radio *r)
{
	unsigned int id;

	if (!r->rx.bufs)
		return;
	for (id = 0; id < WFO_RX_BUFFERS; id++) {
		struct wfo_rx_buf *buf = &r->rx.bufs[id];

		if (!buf->skb)
			continue;
		dma_unmap_single(r->dma_dev, buf->dma, WFO_RX_BUFFER_BYTES,
				 DMA_BIDIRECTIONAL);
		dev_kfree_skb_any(buf->skb);
	}
	kfree(r->rx.bufs);
	r->rx.bufs = NULL;
}

void wfo_dma_free(struct wfo_radio *r)
{
	wfo_dma_release(r, WFO_TX_HDR_AREA_BYTES, r->tx.headers,
			r->tx.headers_dma);
	wfo_dma_release(r, WFO_TX_WD_AREA_BYTES, r->tx.wd_pages,
			r->tx.wd_pages_dma);
	wfo_dma_release(r, WFO_TX_RING_BYTES, r->tx.ring, r->tx.ring_dma);
	r->tx.headers = NULL;
	r->tx.wd_pages = NULL;
	r->tx.ring = NULL;

	wfo_dma_free_rx_bufs(r);
	wfo_dma_release(r, WFO_RX_ADDR_BYTES, r->rx.addresses,
			r->rx.addresses_dma);
	wfo_dma_release(r, WFO_RX_BD_AREA_BYTES, r->rx.rxbd, r->rx.rxbd_dma);
	wfo_dma_release(r, WFO_RX_BD_AREA_BYTES, r->rx.rpqbd,
			r->rx.rpqbd_dma);
	wfo_dma_release(r, WFO_RPQ_AREA_BYTES, r->rx.rpq_bufs,
			r->rx.rpq_bufs_dma);
	wfo_dma_release(r, WFO_RPQ_AREA_BYTES, r->rx.forward,
			r->rx.forward_dma);
	r->rx.addresses = NULL;
	r->rx.rxbd = NULL;
	r->rx.rpqbd = NULL;
	r->rx.rpq_bufs = NULL;
	r->rx.forward = NULL;
}
