// SPDX-License-Identifier: GPL-2.0-only
/* Realtek RTL960X ethernet driver */

#include <linux/bitfield.h>
#include <linux/cleanup.h>
#include <linux/delay.h>
#include <linux/dma-mapping.h>
#include <linux/dsa/tag_rtl8_4ap.h>
#include <linux/etherdevice.h>
#include <linux/ethtool.h>
#include <linux/interrupt.h>
#include <linux/module.h>
#include <linux/netdevice.h>
#include <linux/of.h>
#include <linux/of_net.h>
#include <linux/platform_device.h>
#include <linux/regmap.h>
#include <linux/reset.h>
#include <linux/timer.h>
#include <net/dst_metadata.h>
#include <net/page_pool/helpers.h>

#include "rtl960x_gmac.h"

#define RTL960X_IO_CMD_CONFIG							\
	(IO_CMD_MAX_DMA_128B |						\
	 FIELD_PREP_CONST(IO_CMD_RX_INT_TRIG_L, IO_CMD_RX_INT_4PKTS) |	\
	 FIELD_PREP_CONST(IO_CMD_RX_FIFO_THRESH, IO_CMD_RX_FIFO_64B) |	\
	 FIELD_PREP_CONST(IO_CMD_RX_PKT_TMR_L, IO_CMD_RX_PKT_TMR_4TU) |	\
	 FIELD_PREP_CONST(IO_CMD_TX_INT_TRIG_L, IO_CMD_TX_INT_28PKTS) |	\
	 FIELD_PREP_CONST(IO_CMD_TX_FIFO_THRESH, IO_CMD_TX_FIFO_THRESH_1024B) | \
	 FIELD_PREP_CONST(IO_CMD_TX_PKT_TMR, IO_CMD_TX_PKT_TMR_7TU) |		\
	 FIELD_PREP_CONST(IO_CMD_INI_TMR_SEL, IO_CMD_INI_TMR_SEL_3) |		\
	 IO_CMD_SHORT_DES_FMT)

#define RTL960X_IO_CMD1_CONFIG							\
	(FIELD_PREP_CONST(IO_CMD1_DESC_FMT_EXTRA, IO_CMD1_DESC_FMT_APOLLO) | \
	 IO_CMD1_RX_RING1)

/* Datapath sizing */
#define RX_BUF_SIZE		1600
#define RX_SHIFT		2	/* HW writes the frame at buf + 2 bytes */
#define RX_MAX_FRAME_LEN	(RX_BUF_SIZE - RX_SHIFT)
#define RX_HEADROOM		NET_SKB_PAD
/* Two of these fit in a page of 4 KiB */
#define RX_TRUESIZE							\
	(SKB_DATA_ALIGN(RX_HEADROOM + RX_BUF_SIZE) +			\
	 SKB_DATA_ALIGN(sizeof(struct skb_shared_info)))
#define TX_MIN_LEN		ETH_ZLEN
/* SW failure backstop if a TX completion interrupt is missed. */
#define TX_TIMER_DELAY		msecs_to_jiffies(10)

#define RTL960X_GMAC_REGS_DUMP_LEN	0x100

/**
 * struct rtl960x_gmac_soc_data - differences between the SoCs
 * @rx_ring_size: RX descriptors, a power of two from 16 to 4096
 * @tx_ring_size: TX descriptors, a power of two
 * @io_cmd: GMAC_IO_CMD without the enable bits
 * @cputagcr: GMAC_CPUTAGCR, the format of the CPU tags in TX descriptors
 * @cputag1cr: GMAC_CPUTAG1CR
 * @has_pon: the switch has a PON port, whose OMCI messages are shorter than an
 *	Ethernet frame
 */
struct rtl960x_gmac_soc_data {
	u32 rx_ring_size;
	u32 tx_ring_size;
	u32 io_cmd;
	u32 cputagcr;
	u32 cputag1cr;
	bool has_pon;
};

struct rtl960x_gmac {
	const struct rtl960x_gmac_soc_data *soc;
	struct net_device *dev;
	struct device *dma_dev;
	struct regmap *map16;
	struct regmap *map32;
	int irq;
	struct napi_struct napi;
	struct reset_control *gmac_rst;

	/* RX ring */
	struct rtl960x_rx_desc *rx_ring;
	dma_addr_t rx_ring_dma;
	struct page_pool *rx_pool;
	void **rx_buf;
	u32 rx_head;

	/* TX ring */
	struct rtl960x_tx_desc *tx_ring;
	dma_addr_t tx_ring_dma;
	struct sk_buff **tx_skb;
	u32 tx_head;			/* next slot to fill */
	u32 tx_tail;			/* next slot to reclaim */
	spinlock_t tx_lock;		/* protects tx_head/tx_tail and the ring */
	struct timer_list tx_timer;	/* TX completion failure backstop */
};

/*
 * Standard MMIO accessors do not swap values on this target, so keep the
 * regmap-MMIO default to preserve the previous raw access semantics.
 */
static const struct regmap_config rtl960x_gmac_regmap16_config = {
	.name = "16-bit",
	.reg_bits = 32,
	.val_bits = 16,
	.reg_stride = 2,
};

static const struct regmap_config rtl960x_gmac_regmap32_config = {
	.name = "32-bit",
	.reg_bits = 32,
	.val_bits = 32,
	.reg_stride = 4,
};

static u32 rtl960x_gmac_rx_next(struct rtl960x_gmac *priv, u32 idx)
{
	return (idx + 1) & (priv->soc->rx_ring_size - 1);
}

static u32 rtl960x_gmac_tx_next(struct rtl960x_gmac *priv, u32 idx)
{
	return (idx + 1) & (priv->soc->tx_ring_size - 1);
}

static void rtl960x_gmac_stop_hw(struct rtl960x_gmac *priv)
{
	regmap_write(priv->map32, GMAC_IO_CMD, 0);
	regmap_write(priv->map32, GMAC_IO_CMD1, 0);
	regmap_write(priv->map16, GMAC_IMR, 0);
	regmap_write(priv->map32, GMAC_IMR0, 0);
	regmap_write(priv->map16, GMAC_ISR, 0xffff);
	regmap_write(priv->map32, GMAC_ISR1, 0xffffffff);
	usleep_range(10, 20);
}

static void rtl960x_gmac_set_hwaddr(struct rtl960x_gmac *priv)
{
	const u8 *a = priv->dev->dev_addr;

	regmap_write(priv->map32, GMAC_IDR0,
		     (a[0] << 24) | (a[1] << 16) | (a[2] << 8) | a[3]);
	regmap_write(priv->map32, GMAC_IDR4, (a[4] << 24) | (a[5] << 16));
}

static void rtl960x_gmac_set_rx_mode(struct net_device *dev)
{
	u32 rcr = RCR_ACCEPT_BROADCAST | RCR_ACCEPT_MYPHYS;
	struct rtl960x_gmac *priv = netdev_priv(dev);
	u32 mar = 0;

	/*
	 * The driver does not advertise IFF_UNICAST_FLT, so DSA keeps an
	 * attached conduit promiscuous while user ports may use other MACs.
	 */
	if (dev->flags & IFF_PROMISC)
		rcr |= RCR_ACCEPT_ALLPHYS;

	if (priv->soc->has_pon)
		rcr |= RCR_ACCEPT_RUNT;

	if ((dev->flags & (IFF_PROMISC | IFF_ALLMULTI)) ||
	    !netdev_mc_empty(dev)) {
		rcr |= RCR_ACCEPT_MULTICAST;
		mar = ~0U;
	}

	regmap_write(priv->map32, GMAC_MAR0, mar);
	regmap_write(priv->map32, GMAC_MAR4, mar);
	regmap_write(priv->map32, GMAC_RCR, rcr);
}

static void *rtl960x_gmac_get_rx_buf(struct rtl960x_gmac *priv, dma_addr_t *dma)
{
	unsigned int offset;
	struct page *page;

	page = page_pool_dev_alloc_frag(priv->rx_pool, &offset, RX_TRUESIZE);
	if (!page)
		return NULL;

	*dma = page_pool_get_dma_addr(page) + offset + RX_HEADROOM;

	return page_address(page) + offset;
}

static void rtl960x_gmac_put_rx_buf(struct rtl960x_gmac *priv, void *buf,
				    bool in_napi)
{
	page_pool_put_full_page(priv->rx_pool, virt_to_head_page(buf), in_napi);
}

static void rtl960x_gmac_free_rx(struct rtl960x_gmac *priv)
{
	int i;

	for (i = 0; i < priv->soc->rx_ring_size; i++) {
		if (!priv->rx_buf[i])
			continue;
		rtl960x_gmac_put_rx_buf(priv, priv->rx_buf[i], false);
		priv->rx_buf[i] = NULL;
	}

	page_pool_destroy(priv->rx_pool);
	priv->rx_pool = NULL;
}

static int rtl960x_gmac_create_rx_pool(struct rtl960x_gmac *priv)
{
	const struct page_pool_params params = {
		.flags = PP_FLAG_DMA_MAP | PP_FLAG_DMA_SYNC_DEV,
		.pool_size = priv->soc->rx_ring_size / 2,
		.nid = NUMA_NO_NODE,
		.dev = priv->dma_dev,
		.napi = &priv->napi,
		.netdev = priv->dev,
		.dma_dir = DMA_FROM_DEVICE,
		.max_len = PAGE_SIZE,
	};
	struct page_pool *pool = page_pool_create(&params);

	if (IS_ERR(pool))
		return PTR_ERR(pool);

	priv->rx_pool = pool;

	return 0;
}

static int rtl960x_gmac_init_rings(struct rtl960x_gmac *priv)
{
	int i, ret;

	ret = rtl960x_gmac_create_rx_pool(priv);
	if (ret)
		return ret;

	/* Populate RX ring with buffers; HW owns each filled descriptor. */
	for (i = 0; i < priv->soc->rx_ring_size; i++) {
		struct rtl960x_rx_desc *d = &priv->rx_ring[i];
		dma_addr_t dma;

		priv->rx_buf[i] = rtl960x_gmac_get_rx_buf(priv, &dma);
		if (!priv->rx_buf[i])
			goto err_free_rx_bufs;

		d->addr = dma;
		d->opts2 = 0;
		d->opts3 = 0;
		d->opts1 = DESC_OWN | FIELD_PREP(DESC_LEN_MASK, RX_BUF_SIZE);
	}
	priv->rx_ring[priv->soc->rx_ring_size - 1].opts1 |= DESC_EOR;

	/* TX ring starts idle (CPU-owned); only EOR is preset on the last. */
	for (i = 0; i < priv->soc->tx_ring_size; i++) {
		struct rtl960x_tx_desc *d = &priv->tx_ring[i];

		d->addr = 0;
		d->opts2 = 0;
		d->opts3 = 0;
		d->opts4 = 0;
		d->opts1 = 0;
	}
	priv->tx_ring[priv->soc->tx_ring_size - 1].opts1 |= DESC_EOR;

	priv->rx_head = 0;
	priv->tx_head = 0;
	priv->tx_tail = 0;
	dma_wmb();

	return 0;

err_free_rx_bufs:
	rtl960x_gmac_free_rx(priv);
	return -ENOMEM;
}

static void rtl960x_gmac_init_hw(struct rtl960x_gmac *priv)
{
	u32 rx_size_mask = priv->soc->rx_ring_size - 1;
	u16 rx_size_l, threshold_on_l, threshold_off_l;
	u8 rx_size_h, threshold_on_h, threshold_off_h;

	rtl960x_gmac_stop_hw(priv);

	/*
	 * Keep RXJUMBO set like the vendor driver always does; the accept
	 * cutoff with the bit cleared is unvalidated on this hardware, and
	 * oversize frames are dropped by the FS|LS + length check in the
	 * RX path anyway.
	 */
	regmap_write(priv->map32, GMAC_CMD, CMD_RXCHKSUM | CMD_RXJUMBO);
	regmap_write(priv->map32, GMAC_TCR, TCR_CONFIG);
	regmap_update_bits(priv->map32, GMAC_CFG, CFG_RFIFO_SIZE,
			   FIELD_PREP(CFG_RFIFO_SIZE, CFG_RFIFO_SIZE_2KB));

	/* CPUTAGCR_EN_RX bit of GMAC_CPUTAGCR register and TX_OPTS2_CPUTAG of
	 * TX field descriptor make the CPU NIC itself handle the cpu tag frames,
	 * from removing on switch->CPU and adding on CPU->switch respectively.
	 * That is not needed as the DSA tag driver handles it, except for the
	 * frames to a PON port, see linux/dsa/tag_rtl8_4ap.h.
	 */
	regmap_write(priv->map32, GMAC_CPUTAGCR, 0);
	if (priv->soc->cputagcr)
		regmap_write(priv->map32, GMAC_CPUTAGCR, priv->soc->cputagcr);
	regmap_write(priv->map32, GMAC_CPUTAG1CR, priv->soc->cputag1cr);

	/* Program the RX/TX ring bases. */
	regmap_write(priv->map32, GMAC_RXFDP, priv->rx_ring_dma);

	/* Very cursed but it is how the register is laid out for the 1st rx ring */
	rx_size_h = (rx_size_mask & 0xf00) >> 8;
	rx_size_l = rx_size_mask & 0xff;
	regmap_write(priv->map32, GMAC_RXCDO_AND_SIZE,
		     FIELD_PREP(GMAC_RX_SIZE_L_MASK, rx_size_l) |
		     FIELD_PREP(GMAC_RX_SIZE_H_MASK, rx_size_h));

	threshold_on_h = (RX_FC_ASSERT_THRES_VAL & 0xf00) >> 8;
	threshold_on_l = RX_FC_ASSERT_THRES_VAL & 0xff;
	threshold_off_h = (RX_FC_DEASSERT_THRES_VAL & 0xf00) >> 8;
	threshold_off_l = RX_FC_DEASSERT_THRES_VAL & 0xff;
	regmap_write(priv->map32, GMAC_RXCPU_DES_NUM,
		     FIELD_PREP(GMAC_RX_DESC_NUM_L_MASK, rx_size_l) |
		     FIELD_PREP(GMAC_FC_ASSERT_THRES_L_MASK, threshold_on_l) |
		     FIELD_PREP(GMAC_FC_DEASSERT_THRES_L_MASK, threshold_off_l) |
		     FIELD_PREP(GMAC_RX_DESC_NUM_H_MASK, rx_size_h) |
		     FIELD_PREP(GMAC_FC_ASSERT_THRES_H_MASK, threshold_on_h));

	regmap_update_bits(priv->map32, GMAC_RX_PSE_DES_THRES_H,
			   GMAC_FC_DEASSERT_THRES_H_MASK,
			   FIELD_PREP(GMAC_FC_DEASSERT_THRES_H_MASK, threshold_off_h));

	regmap_write(priv->map32, GMAC_TXFDP1, priv->tx_ring_dma);
	regmap_write(priv->map16, GMAC_TXCDO1, 0);

	rtl960x_gmac_set_hwaddr(priv);
	rtl960x_gmac_set_rx_mode(priv->dev);

	/* Enable the datapath. */
	regmap_write(priv->map32, GMAC_IO_CMD1, RTL960X_IO_CMD1_CONFIG);
	regmap_write(priv->map32, GMAC_IO_CMD, priv->soc->io_cmd |
		     IO_CMD_RX_ENABLE | IO_CMD_TX_ENABLE);

	/* Clear and unmask RX + TX-completion interrupts. */
	regmap_write(priv->map16, GMAC_ISR, 0xffff);
	regmap_write(priv->map32, GMAC_ISR1, 0xffffffff);
	regmap_write(priv->map16, GMAC_IMR, INTR_NAPI);
}

static void rtl960x_gmac_mask_irqs(struct rtl960x_gmac *priv)
{
	regmap_clear_bits(priv->map16, GMAC_IMR, INTR_NAPI);
}

static void rtl960x_gmac_unmask_irqs(struct rtl960x_gmac *priv)
{
	regmap_set_bits(priv->map16, GMAC_IMR, INTR_NAPI);
}

static int rtl960x_gmac_rx(struct rtl960x_gmac *priv, int budget)
{
	struct net_device *dev = priv->dev;
	int min_len, done = 0;

	min_len = priv->soc->has_pon ? ETH_HLEN : ETH_ZLEN;

	while (done < budget) {
		struct rtl960x_rx_desc *d = &priv->rx_ring[priv->rx_head];
		bool last = (priv->rx_head == priv->soc->rx_ring_size - 1);
		void *buf = priv->rx_buf[priv->rx_head];
		struct sk_buff *skb;
		dma_addr_t new_dma;
		void *new_buf;
		u32 opts1;
		int len;

		opts1 = d->opts1;
		if (opts1 & DESC_OWN)		/* still owned by HW */
			break;
		dma_rmb();

		/*
		 * This single-buffer datapath only handles whole frames: each
		 * descriptor must be both the first and last segment and carry a
		 * sane length. The bound applies to the raw descriptor length --
		 * that is what the hardware wrote at buf + RX_SHIFT -- before any
		 * FCS adjustment. Reject anything else and rearm the same buffer.
		 * Note no allocation happens on this error path -- a fresh buffer is
		 * taken only once the frame is known good, so runts, oversize and
		 * multi-segment descriptors reuse the existing buffer as-is.
		 */
		len = FIELD_GET(DESC_LEN_MASK, opts1);
		if ((opts1 & (DESC_FS | DESC_LS)) != (DESC_FS | DESC_LS) ||
		    len < min_len + ETH_FCS_LEN || len > RX_MAX_FRAME_LEN) {
			dev->stats.rx_errors++;
			goto rearm_same;
		}

		len -= ETH_FCS_LEN;

		new_buf = rtl960x_gmac_get_rx_buf(priv, &new_dma);
		if (!new_buf) {
			dev->stats.rx_dropped++;
			goto rearm_same;
		}

		skb = napi_build_skb(buf, RX_TRUESIZE);
		if (!skb) {
			rtl960x_gmac_put_rx_buf(priv, new_buf, true);
			dev->stats.rx_dropped++;
			goto rearm_same;
		}
		skb_mark_for_recycle(skb);

		/* Good frame: swap the filled buffer out for the fresh one. */
		dma_sync_single_for_cpu(priv->dma_dev, d->addr, RX_BUF_SIZE,
					DMA_FROM_DEVICE);

		/* HW wrote the frame at buf + 2 */
		skb_reserve(skb, RX_HEADROOM + RX_SHIFT);
		skb_put(skb, len);
		skb->protocol = eth_type_trans(skb, dev);
		dev->stats.rx_packets++;
		dev->stats.rx_bytes += len;
		napi_gro_receive(&priv->napi, skb);

		priv->rx_buf[priv->rx_head] = new_buf;
		d->addr = new_dma;

rearm_same:
		dma_wmb();
		d->opts1 = DESC_OWN | FIELD_PREP(DESC_LEN_MASK, RX_BUF_SIZE) |
			   (last ? DESC_EOR : 0);

		priv->rx_head = rtl960x_gmac_rx_next(priv, priv->rx_head);
		done++;
	}

	return done;
}

/* Reclaim TX descriptors the HW has finished with. Caller holds tx_lock. */
static void rtl960x_gmac_tx_reclaim(struct rtl960x_gmac *priv)
{
	while (priv->tx_tail != priv->tx_head) {
		struct rtl960x_tx_desc *d = &priv->tx_ring[priv->tx_tail];
		struct sk_buff *skb;

		if (d->opts1 & DESC_OWN)
			break;

		skb = priv->tx_skb[priv->tx_tail];
		if (skb) {
			dma_unmap_single(priv->dma_dev, d->addr, skb->len,
					 DMA_TO_DEVICE);
			priv->dev->stats.tx_packets++;
			priv->dev->stats.tx_bytes += skb->len;
			dev_consume_skb_any(skb);
			priv->tx_skb[priv->tx_tail] = NULL;
		}
		priv->tx_tail = rtl960x_gmac_tx_next(priv, priv->tx_tail);
	}
}

static int rtl960x_gmac_poll(struct napi_struct *napi, int budget)
{
	struct rtl960x_gmac *priv = container_of(napi, struct rtl960x_gmac, napi);
	int done;

	/* Reclaim finished TX descriptors and wake the queue if it had filled. */
	spin_lock(&priv->tx_lock);
	rtl960x_gmac_tx_reclaim(priv);
	if (priv->tx_tail != priv->tx_head)
		mod_timer(&priv->tx_timer, jiffies + TX_TIMER_DELAY);
	else
		timer_delete(&priv->tx_timer);
	if (netif_queue_stopped(priv->dev) &&
	    rtl960x_gmac_tx_next(priv, priv->tx_head) != priv->tx_tail)
		netif_wake_queue(priv->dev);
	spin_unlock(&priv->tx_lock);

	done = rtl960x_gmac_rx(priv, budget);

	if (done < budget && napi_complete_done(napi, done))
		rtl960x_gmac_unmask_irqs(priv);

	return done;
}

static irqreturn_t rtl960x_gmac_isr(int irq, void *dev_id)
{
	struct rtl960x_gmac *priv = dev_id;
	unsigned int status = 0;

	regmap_read(priv->map16, GMAC_ISR, &status);
	status &= INTR_NAPI;

	if (!status)
		return IRQ_NONE;

	regmap_write(priv->map16, GMAC_ISR, status);

	rtl960x_gmac_mask_irqs(priv);
	napi_schedule_irqoff(&priv->napi);

	return IRQ_HANDLED;
}

/*
 * Failure backstop for TX completions not reclaimed through the hardware TOK
 * path. Scheduling the combined NAPI is idempotent.
 */
static void rtl960x_gmac_tx_timer(struct timer_list *t)
{
	struct rtl960x_gmac *priv = timer_container_of(priv, t, tx_timer);

	napi_schedule(&priv->napi);
}

/* Let the GMAC insert the CPU tag of a frame to a stream of the PON port */
static void rtl960x_gmac_set_pon_tag(struct rtl960x_tx_desc *d, u32 *opts1,
				     u32 port_id)
{
	u32 port = FIELD_GET(RTL8_4AP_META_PORT, port_id);
	u32 stream = FIELD_GET(RTL8_4AP_META_STREAM, port_id);

	*opts1 |= RTL9601D_TX_OPTS1_KEEP | RTL9601D_TX_OPTS1_DISLRN |
		  RTL9601D_TX_OPTS1_PSEL;
	d->opts2 = TX_OPTS2_CPUTAG | RTL9601D_TX_OPTS2_EFID;
	d->opts3 = FIELD_PREP(RTL9601D_TX_OPTS3_PORTMASK, BIT(port)) |
		   FIELD_PREP(RTL9601D_TX_OPTS3_STREAM, stream);
}

static netdev_tx_t rtl960x_gmac_start_xmit(struct sk_buff *skb,
					   struct net_device *dev)
{
	struct metadata_dst *md_dst = skb_metadata_dst(skb);
	struct rtl960x_gmac *priv = netdev_priv(dev);
	struct rtl960x_tx_desc *d;
	bool tx_empty, last, pon;
	u32 opts1, next;
	dma_addr_t dma;
	int len;

	pon = priv->soc->has_pon && md_dst &&
	      md_dst->type == METADATA_HW_PORT_MUX;

	scoped_guard(spinlock, &priv->tx_lock) {
		rtl960x_gmac_tx_reclaim(priv);

		next = rtl960x_gmac_tx_next(priv, priv->tx_head);
		if (next == priv->tx_tail) {
			/*
			 * Ring full: stop the queue and ask the stack to requeue. The
			 * skb must stay pristine here -- it is retried as-is, so the DSA
			 * trailer (pulled off below) must not be removed before we know
			 * the frame is actually going on the ring.
			 */
			netif_stop_queue(dev);
			return NETDEV_TX_BUSY;
		}

		/* An OMCI message must keep its length */
		if (!pon && skb_put_padto(skb, TX_MIN_LEN))
			return NETDEV_TX_OK;	/* skb freed by skb_put_padto */
		len = skb->len;

		dma = dma_map_single(priv->dma_dev, skb->data, len, DMA_TO_DEVICE);
		if (dma_mapping_error(priv->dma_dev, dma)) {
			dev->stats.tx_dropped++;
			dev_kfree_skb_any(skb);
			return NETDEV_TX_OK;
		}

		tx_empty = priv->tx_tail == priv->tx_head;

		last = (priv->tx_head == priv->soc->tx_ring_size - 1);
		d = &priv->tx_ring[priv->tx_head];
		priv->tx_skb[priv->tx_head] = skb;
		d->addr = dma;
		d->opts2 = 0;
		d->opts3 = 0;
		d->opts4 = 0;
		opts1 = DESC_OWN | DESC_FS | DESC_LS | TX_DESC_CRC |
			FIELD_PREP(DESC_LEN_MASK, len) | (last ? DESC_EOR : 0);
		if (pon)
			rtl960x_gmac_set_pon_tag(d, &opts1,
						 md_dst->u.port_info.port_id);
		dma_wmb();
		d->opts1 = opts1;
		dma_wmb();

		priv->tx_head = next;
		if (tx_empty)
			mod_timer(&priv->tx_timer, jiffies + TX_TIMER_DELAY);

		/* No room for one more frame: stop now, NAPI wakes us on TX reclaim. */
		if (rtl960x_gmac_tx_next(priv, next) == priv->tx_tail)
			netif_stop_queue(dev);

		/* TX_POLL is a command bit; write it even if it already reads as set. */
		regmap_write_bits(priv->map32, GMAC_IO_CMD, IO_CMD_TX_POLL,
				  IO_CMD_TX_POLL);
	}

	return NETDEV_TX_OK;
}

static void rtl960x_gmac_free_tx(struct rtl960x_gmac *priv)
{
	int i;

	for (i = 0; i < priv->soc->tx_ring_size; i++) {
		struct rtl960x_tx_desc *d = &priv->tx_ring[i];

		if (!priv->tx_skb[i])
			continue;
		dma_unmap_single(priv->dma_dev, d->addr, priv->tx_skb[i]->len,
				 DMA_TO_DEVICE);
		dev_kfree_skb(priv->tx_skb[i]);
		priv->tx_skb[i] = NULL;
	}
}

static int rtl960x_gmac_open(struct net_device *dev)
{
	struct rtl960x_gmac *priv = netdev_priv(dev);
	int ret;

	ret = rtl960x_gmac_init_rings(priv);
	if (ret)
		return ret;

	napi_enable(&priv->napi);

	ret = request_irq(priv->irq, rtl960x_gmac_isr, 0, dev->name, priv);
	if (ret) {
		netdev_err(dev, "failed to request irq %d: %d\n", priv->irq, ret);
		goto err_disable_napi;
	}

	rtl960x_gmac_init_hw(priv);

	netif_start_queue(dev);
	/*
	 * The conduit is wired to the switch CPU port over a fixed link, so it
	 * has no link state of its own -- the user ports carry it. Force the
	 * carrier on so the stack will pass traffic.
	 */
	netif_carrier_on(dev);

	netdev_info(dev, "datapath up (RX ring %u, TX ring %u)\n",
		    priv->soc->rx_ring_size, priv->soc->tx_ring_size);

	return 0;

err_disable_napi:
	napi_disable(&priv->napi);
	rtl960x_gmac_free_rx(priv);
	return ret;
}

static int rtl960x_gmac_stop(struct net_device *dev)
{
	struct rtl960x_gmac *priv = netdev_priv(dev);

	netif_stop_queue(dev);
	netif_carrier_off(dev);

	rtl960x_gmac_stop_hw(priv);
	napi_disable(&priv->napi);
	/* Delete after napi_disable() so an in-flight poll cannot re-arm it. */
	timer_delete_sync(&priv->tx_timer);
	/* An in-flight poll may have unmasked IRQs in napi_complete_done(). */
	rtl960x_gmac_mask_irqs(priv);
	free_irq(priv->irq, priv);

	rtl960x_gmac_free_tx(priv);
	rtl960x_gmac_free_rx(priv);

	return 0;
}

static int rtl960x_gmac_set_mac_address(struct net_device *dev, void *p)
{
	struct rtl960x_gmac *priv = netdev_priv(dev);
	int ret;

	ret = eth_mac_addr(dev, p);
	if (ret)
		return ret;

	if (netif_running(dev))
		rtl960x_gmac_set_hwaddr(priv);

	return 0;
}

static const struct net_device_ops rtl960x_gmac_netdev_ops = {
	.ndo_open		= rtl960x_gmac_open,
	.ndo_stop		= rtl960x_gmac_stop,
	.ndo_start_xmit		= rtl960x_gmac_start_xmit,
	.ndo_validate_addr	= eth_validate_addr,
	.ndo_set_mac_address	= rtl960x_gmac_set_mac_address,
	.ndo_set_rx_mode	= rtl960x_gmac_set_rx_mode,
};

static int rtl960x_gmac_get_regs_len(struct net_device *dev)
{
	return RTL960X_GMAC_REGS_DUMP_LEN;
}

static void rtl960x_gmac_get_regs(struct net_device *dev,
				  struct ethtool_regs *regs, void *p)
{
	struct rtl960x_gmac *priv = netdev_priv(dev);
	u32 *buf = p;
	int i;

	regs->version = 1;
	memset(p, 0, RTL960X_GMAC_REGS_DUMP_LEN);

	for (i = 0; i < RTL960X_GMAC_REGS_DUMP_LEN / sizeof(u32); i++)
		regmap_read(priv->map32, i * sizeof(u32), &buf[i]);
}

static const struct ethtool_ops rtl960x_gmac_ethtool_ops = {
	.get_regs_len	= rtl960x_gmac_get_regs_len,
	.get_regs	= rtl960x_gmac_get_regs,
};

static void rtl960x_gmac_assert_reset(void *gmac_rst)
{
	reset_control_assert(gmac_rst);
}

static int rtl960x_gmac_probe(struct platform_device *pdev)
{
	struct rtl960x_gmac *priv;
	struct net_device *dev;
	struct resource *res;
	void __iomem *base;
	int irq;
	int ret;

	dev = devm_alloc_etherdev(&pdev->dev, sizeof(*priv));
	if (!dev)
		return -ENOMEM;

	SET_NETDEV_DEV(dev, &pdev->dev);
	dev->netdev_ops = &rtl960x_gmac_netdev_ops;
	dev->ethtool_ops = &rtl960x_gmac_ethtool_ops;
	dev->min_mtu = ETH_MIN_MTU;
	dev->max_mtu = RX_MAX_FRAME_LEN - ETH_HLEN - ETH_FCS_LEN;

	ret = of_get_ethdev_address(pdev->dev.of_node, dev);
	if (ret == -EPROBE_DEFER)
		return ret;
	if (ret)
		eth_hw_addr_random(dev);

	netif_carrier_off(dev);
	netif_keep_dst(dev);

	priv = netdev_priv(dev);
	priv->dev = dev;
	priv->dma_dev = &pdev->dev;
	priv->soc = of_device_get_match_data(&pdev->dev);
	if (!priv->soc)
		return -EINVAL;
	spin_lock_init(&priv->tx_lock);
	timer_setup(&priv->tx_timer, rtl960x_gmac_tx_timer, 0);

	base = devm_platform_get_and_ioremap_resource(pdev, 0, &res);
	if (IS_ERR(base))
		return PTR_ERR(base);
	priv->map16 = devm_regmap_init_mmio(&pdev->dev, base,
					    &rtl960x_gmac_regmap16_config);
	if (IS_ERR(priv->map16))
		return dev_err_probe(&pdev->dev, PTR_ERR(priv->map16),
				     "failed to initialize 16-bit regmap\n");
	priv->map32 = devm_regmap_init_mmio(&pdev->dev, base,
					    &rtl960x_gmac_regmap32_config);
	if (IS_ERR(priv->map32))
		return dev_err_probe(&pdev->dev, PTR_ERR(priv->map32),
				     "failed to initialize 32-bit regmap\n");

	ret = dma_set_mask_and_coherent(&pdev->dev, DMA_BIT_MASK(32));
	if (ret)
		return dev_err_probe(&pdev->dev, ret,
				     "failed to set DMA mask\n");
	priv->rx_ring = dmam_alloc_coherent(&pdev->dev,
					    priv->soc->rx_ring_size * sizeof(*priv->rx_ring),
					    &priv->rx_ring_dma, GFP_KERNEL);
	if (!priv->rx_ring)
		return -ENOMEM;
	priv->tx_ring = dmam_alloc_coherent(&pdev->dev,
					    priv->soc->tx_ring_size * sizeof(*priv->tx_ring),
					    &priv->tx_ring_dma, GFP_KERNEL);
	if (!priv->tx_ring)
		return -ENOMEM;

	priv->rx_buf = devm_kcalloc(&pdev->dev, priv->soc->rx_ring_size,
				    sizeof(*priv->rx_buf), GFP_KERNEL);
	priv->tx_skb = devm_kcalloc(&pdev->dev, priv->soc->tx_ring_size,
				    sizeof(*priv->tx_skb), GFP_KERNEL);
	if (!priv->rx_buf || !priv->tx_skb)
		return -ENOMEM;

	priv->gmac_rst = devm_reset_control_get_optional_exclusive(&pdev->dev,
								   NULL);
	if (IS_ERR(priv->gmac_rst))
		return dev_err_probe(&pdev->dev, PTR_ERR(priv->gmac_rst),
				     "failed to get gmac reset\n");
	ret = reset_control_assert(priv->gmac_rst);
	if (ret)
		return dev_err_probe(&pdev->dev, ret,
				     "failed to disable GMAC IP\n");
	fsleep(10 * USEC_PER_MSEC);
	ret = reset_control_deassert(priv->gmac_rst);
	if (ret)
		return dev_err_probe(&pdev->dev, ret,
				     "failed to enable GMAC IP\n");
	ret = devm_add_action_or_reset(&pdev->dev, rtl960x_gmac_assert_reset,
				       priv->gmac_rst);
	if (ret)
		return ret;

	irq = platform_get_irq(pdev, 0);
	if (irq < 0)
		return irq;
	priv->irq = irq;

	netif_napi_add(dev, &priv->napi, rtl960x_gmac_poll);

	ret = devm_register_netdev(&pdev->dev, dev);
	if (ret)
		return dev_err_probe(&pdev->dev, ret,
				     "failed to register netdev\n");

	netdev_info(dev, "RTL960X GMAC %pR irq %d\n", res, priv->irq);

	return 0;
}

static const struct rtl960x_gmac_soc_data rtl9607c_gmac_data = {
	.rx_ring_size = 1024,
	.tx_ring_size = 2048,
	.io_cmd = RTL960X_IO_CMD_CONFIG | IO_CMD_EN_EARLY_TX,
};

static const struct rtl960x_gmac_soc_data rtl9601d_gmac_data = {
	.rx_ring_size = 128,
	.tx_ring_size = 256,
	.io_cmd = RTL960X_IO_CMD_CONFIG,
	.cputagcr = FIELD_PREP_CONST(CPUTAGCR_TSIZE, CPUTAGCR_SIZE_8B) |
		    FIELD_PREP_CONST(CPUTAGCR_SWITCH, CPUTAGCR_FMT_9601D) |
		    FIELD_PREP_CONST(CPUTAGCR_RSIZE_L, CPUTAGCR_SIZE_8B) |
		    FIELD_PREP_CONST(CPUTAGCR_PROTOCOL_MASK,
				     CPUTAGCR_PROTO_MASK_8370) |
		    FIELD_PREP_CONST(CPUTAGCR_PROTOCOL_VAL,
				     CPUTAGCR_PROTO_8370),
	.cputag1cr = CPUTAG1CR_SID | CPUTAG1CR_9601D,
	.has_pon = true,
};

static const struct of_device_id rtl960x_gmac_of_match[] = {
	{ .compatible = "realtek,rtl9601d-gmac", .data = &rtl9601d_gmac_data },
	{ .compatible = "realtek,rtl9607c-gmac", .data = &rtl9607c_gmac_data },
	{ /* sentinel */ }
};
MODULE_DEVICE_TABLE(of, rtl960x_gmac_of_match);

static struct platform_driver rtl960x_gmac_driver = {
	.probe = rtl960x_gmac_probe,
	.driver = {
		.name = "rtl960x-gmac",
		.of_match_table = rtl960x_gmac_of_match,
	},
};
module_platform_driver(rtl960x_gmac_driver);

MODULE_DESCRIPTION("Realtek RTL960X Ethernet driver");
MODULE_AUTHOR("Taiga Ogawa <zectaiga@gmail.com>");
MODULE_LICENSE("GPL");
