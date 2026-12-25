// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Realtek RTL9601D Ethernet MAC and switch
 *
 * The MAC is behind the CPU port of the internal switch, which forwards
 * between all its ports. Port 1 has an internal Gigabit PHY, port 0 a SerDes
 * to an external 2.5G PHY.
 */
#include <cpu_func.h>
#include <dm.h>
#include <malloc.h>
#include <miiphy.h>
#include <net.h>
#include <phy.h>
#include <regmap.h>
#include <syscon.h>
#include <asm/addrspace.h>
#include <asm/io.h>
#include <dm/device_compat.h>
#include <linux/bitfield.h>
#include <linux/bitops.h>
#include <linux/delay.h>
#include <linux/iopoll.h>
#include <linux/mii.h>

/* MAC */
#define GMAC_IDR0			0x0000
#define GMAC_IDR4			0x0004
#define GMAC_CR				0x003b	/* 8 bits */
#define  CR_RST				BIT(0)
#define GMAC_IMR			0x003c	/* 16 bits */
#define GMAC_ISR			0x003e	/* 16 bits */
#define GMAC_TCR			0x0040
#define  TCR_IFG			GENMASK(11, 10)
#define GMAC_RCR			0x0044
#define  RCR_AB				BIT(3)	/* accept broadcast */
#define  RCR_AM				BIT(2)	/* accept multicast */
#define  RCR_APM			BIT(1)	/* accept own address */
#define GMAC_CPUTAGCR			0x0048
#define  CPUTAGCR_RX_EN			BIT(31)
#define  CPUTAGCR_TX_SIZE		GENMASK(30, 27)
#define  CPUTAGCR_APPLO			GENMASK(20, 18)
#define  CPUTAGCR_RX_SIZE		GENMASK(17, 16)
#define  CPUTAGCR_PROTO_MASK		GENMASK(15, 8)
#define  CPUTAGCR_PROTO			GENMASK(7, 0)
#define GMAC_CPUTAG1CR			0x0050
#define GMAC_MSR			0x0058	/* 8 bits */
#define  MSR_TXFCE			BIT(7)
#define  MSR_RXFCE			BIT(6)
#define GMAC_TXFDP1			0x1300
#define GMAC_TXCDO1			0x1304	/* 16 bits */
#define GMAC_RXFDP			0x13f0
#define GMAC_RXCDO			0x13f4	/* 16 bits */
#define GMAC_RXRINGSIZE			0x13f6	/* 8 bits */
#define GMAC_RX_CPU_DES_NUM		0x1430	/* 8 bits */
#define GMAC_RX_PSE_DES_THRES		0x1432	/* 8 bits */
#define GMAC_IO_CMD			0x1434
#define  IO_CMD_TX_POLL1		BIT(0)
#define  IO_CMD_TX_EN			BIT(4)
#define  IO_CMD_RX_EN			BIT(5)
#define  IO_CMD_RX_MIT			GENMASK(10, 8)
#define  IO_CMD_RX_FIFO			GENMASK(12, 11)
#define  IO_CMD_RX_TIMER		GENMASK(15, 13)
#define  IO_CMD_TX_MIT			GENMASK(18, 16)
#define  IO_CMD_TX_FIFO			GENMASK(20, 19)
#define  IO_CMD_PP_DIS			BIT(30)	/* no packet processor */
#define GMAC_IO_CMD1			0x1438
#define  IO_CMD1_DESC_FORMAT		GENMASK(29, 28)
#define  IO_CMD1_RXRING1		BIT(16)

/* Switch */
#define SW_GPHY_IND_WD			0x00000
#define SW_GPHY_IND_CMD			0x00004
#define  GPHY_IND_WREN			BIT(22)
#define  GPHY_IND_EN			BIT(21)
#define  GPHY_IND_PHY			GENMASK(20, 16)
#define  GPHY_IND_REG			GENMASK(15, 0)
#define  GPHY_REG_MII(reg)		(0xa400 + 2 * (reg))
#define  GPHY_REG_PATCH			0xb844
#define  GPHY_REG_PATCH_STS		0xb906
#define SW_GPHY_IND_RD			0x00008
#define  GPHY_IND_BUSY			BIT(16)
#define SW_WRAP_GPHY_MISC		0x00110
#define  GPHY_MISC_PATCH_PHY_DONE	BIT(0)
#define SW_FORCE_P_ABLTY(port)		(0x00180 + 4 * (port))
#define  P_ABLTY_FC			GENMASK(6, 5)
#define  P_ABLTY_LINK			BIT(4)
#define  P_ABLTY_DUPLEX			BIT(2)
#define  P_ABLTY_SPEED			GENMASK(1, 0)
#define  P_ABLTY_SPEED_1000		2
#define SW_ABLTY_FORCE_MODE(port)	(0x001b4 + 4 * (port))
#define  ABLTY_FORCE_ALL		GENMASK(11, 0)
#define SW_SDS_MODE			0x00214
#define  SDS_MODE_HSGMII		0x12
#define  SDS_MODE_OFF			0x1f
#define SW_CHIP_INFO			0x10004
#define  CHIP_INFO_EN			(0xa << 28)
#define  CHIP_INFO_ID			GENMASK(15, 0)
#define  CHIP_ID_6485			0x6485
#define SW_VLAN_CTRL			0x13008
#define SW_SDS_RST			0x21500
#define SW_MAC_CPU_TAG_CTRL		0x23030
#define SW_SVLAN_UPLINK_PMSK		0x230c4
#define SW_METER_TB_CTRL		0x25000
#define  METER_TB_TICK_TOKEN		0x12bbd	/* period 74, token 151 */
#define SW_PISO_PORT(n)			(0x27000 + 4 * (n))
#define  PISO_PORT_ALL			GENMASK(21, 0)
#define SW_VLAN_EGRESS_TAG(port)	(0x2a000 + 4 * (port))
#define  VLAN_EGRESS_KEEP		1
#define SW_SDS_EGR_RATE			0x2d8b8
#define  SDS_EGR_RATE_2500		0xa8000

#define SW_NUM_PORTS			4
#define SW_SDS_PORT			0
#define SW_CPU_PORT			3

/* System controller */
#define SYSC_SYSTEM_STATUS		0x44
#define  SYSTEM_STATUS_RDY_FOR_PATCH	BIT(1)
#define  SYSTEM_STATUS_PATCH_DONE	BIT(0)

/* Descriptors */
#define DESC_OWN			BIT(31)
#define DESC_EOR			BIT(30)
#define DESC_FS				BIT(29)
#define DESC_LS				BIT(28)
#define TXD_CRC				BIT(23)
#define RXD_CRC_ERR			BIT(27)
#define DESC_LEN			GENMASK(11, 0)

#define TX_RING_SIZE			16
#define RX_RING_SIZE			PKTBUFSRX
#define RX_FC_THRESHOLD			8
/* The MAC aligns the IP header */
#define RX_OFFSET			2

#define POLL_TIMEOUT_US			10000
#define PATCH_TIMEOUT_MS		200
#define GPHY_SETTLE_MS			500
#define GPHY_PDOWN_MS			10
#define CPU_PORT_SETTLE_MS		10
#define LINK_TIMEOUT_MS			4000

struct rtl9601d_rx_desc {
	u32 sts_len;
	u32 addr;
	u32 vlan;
	u32 reserved;
};

struct rtl9601d_tx_desc {
	u32 sts_len;
	u32 addr;
	u32 vlan;
	u32 reserved[2];
};

struct rtl9601d_priv {
	void __iomem *mac;
	void __iomem *sw;
	struct regmap *sysc;
	struct phy_device *phy;
	ulong gphy_time;
	bool switch_ready;

	/* Uncached */
	struct rtl9601d_rx_desc *rx_ring;
	struct rtl9601d_tx_desc *tx_ring;
	unsigned int rx_idx;
	unsigned int tx_idx;
};

static int rtl9601d_gphy_cmd(struct rtl9601d_priv *priv, int phy, int reg,
			     u32 op)
{
	u32 sts;

	writel(op | GPHY_IND_EN | FIELD_PREP(GPHY_IND_PHY, phy) |
	       FIELD_PREP(GPHY_IND_REG, reg), priv->sw + SW_GPHY_IND_CMD);

	return readl_poll_timeout(priv->sw + SW_GPHY_IND_RD, sts,
				  !(sts & GPHY_IND_BUSY), POLL_TIMEOUT_US);
}

static int rtl9601d_gphy_write(struct rtl9601d_priv *priv, int phy, int reg,
			       u16 val)
{
	writel(val, priv->sw + SW_GPHY_IND_WD);

	return rtl9601d_gphy_cmd(priv, phy, reg, GPHY_IND_WREN);
}

static bool rtl9601d_gphy_link(struct rtl9601d_priv *priv, int phy)
{
	return !rtl9601d_gphy_cmd(priv, phy, GPHY_REG_MII(MII_BMSR), 0) &&
	       readl(priv->sw + SW_GPHY_IND_RD) & BMSR_LSTATUS;
}

static bool rtl9601d_phy_link(struct phy_device *phy)
{
	int bmsr = phy ? phy_read(phy, MDIO_DEVAD_NONE, MII_BMSR) : 0;

	return bmsr > 0 && bmsr & BMSR_LSTATUS;
}

/*
 * Undocumented setting of the internal PHY, taken from the vendor firmware.
 * Without it, the link comes up but the port does not pass any packets.
 */
static int rtl9601d_gphy_patch(struct rtl9601d_priv *priv)
{
	u32 id;
	int ret;

	writel(CHIP_INFO_EN, priv->sw + SW_CHIP_INFO);
	id = FIELD_GET(CHIP_INFO_ID, readl(priv->sw + SW_CHIP_INFO));
	writel(0, priv->sw + SW_CHIP_INFO);
	if (id != CHIP_ID_6485)
		return 0;

	ret = rtl9601d_gphy_write(priv, 1, GPHY_REG_PATCH, 0xfffb);
	if (ret)
		return ret;

	/* The sequence ends with two dummy reads of the status register */
	ret = rtl9601d_gphy_cmd(priv, 1, GPHY_REG_PATCH_STS, 0);
	if (ret)
		return ret;

	return rtl9601d_gphy_cmd(priv, 1, GPHY_REG_PATCH_STS, 0);
}

static void rtl9601d_port_force(struct rtl9601d_priv *priv, int port, u32 fc,
				bool link)
{
	writel(fc | (link ? P_ABLTY_LINK : 0) | P_ABLTY_DUPLEX |
	       FIELD_PREP(P_ABLTY_SPEED, P_ABLTY_SPEED_1000),
	       priv->sw + SW_FORCE_P_ABLTY(port));
	writel(ABLTY_FORCE_ALL, priv->sw + SW_ABLTY_FORCE_MODE(port));
}

static int rtl9601d_gphy_power(struct rtl9601d_priv *priv, bool on)
{
	return rtl9601d_gphy_write(priv, 1, GPHY_REG_MII(MII_BMCR),
				   BMCR_ANENABLE | BMCR_FULLDPLX |
				   BMCR_SPEED1000 | (on ? 0 : BMCR_PDOWN));
}

/* One port is enough. Without a link, the first packets would be lost. */
static bool rtl9601d_wait_link(struct rtl9601d_priv *priv)
{
	ulong start = get_timer(0);

	while (!rtl9601d_gphy_link(priv, 1) && !rtl9601d_phy_link(priv->phy)) {
		if (get_timer(start) > LINK_TIMEOUT_MS)
			return false;
		mdelay(10);
	}

	return true;
}

static int rtl9601d_gphy_init(struct rtl9601d_priv *priv)
{
	u32 sts;
	int ret;

	ret = regmap_read_poll_timeout(priv->sysc, SYSC_SYSTEM_STATUS, sts,
				       sts & SYSTEM_STATUS_RDY_FOR_PATCH, 0,
				       PATCH_TIMEOUT_MS);
	if (ret)
		return ret;

	ret = rtl9601d_gphy_patch(priv);
	if (ret)
		return ret;

	writel(GPHY_MISC_PATCH_PHY_DONE, priv->sw + SW_WRAP_GPHY_MISC);

	/* Port 0 has an internal PHY as well, which the SerDes replaces */
	ret = rtl9601d_gphy_write(priv, 0, GPHY_REG_MII(MII_BMCR),
				  BMCR_SPEED100 | BMCR_ANENABLE | BMCR_PDOWN);
	if (ret)
		return ret;

	ret = rtl9601d_gphy_power(priv, true);
	if (ret)
		return ret;
	priv->gphy_time = get_timer(0);

	return 0;
}

/*
 * 2.5 Gbit/s SGMII. The switch knows this speed as 1000 Mbit/s. The external
 * PHY adapts the speed of the cable with pause frames, so the link to it can
 * stay up.
 */
static void rtl9601d_serdes_init(struct rtl9601d_priv *priv)
{
	/* Undocumented analog front end tuning for 2.5 Gbit/s */
	static const struct {
		u32 reg;
		u32 val;
	} analog[] = {
		{ 0x21700, 0x1800 }, { 0x2170c, 0x7b01 }, { 0x21718, 0x0168 },
		{ 0x215b8, 0x98c5 }, { 0x215b4, 0x1564 }, { 0x215bc, 0x400f },
		{ 0x215e4, 0xfc00 },
	};
	int i;

	writel(SDS_MODE_OFF, priv->sw + SW_SDS_MODE);
	for (i = 0; i < ARRAY_SIZE(analog); i++)
		writel(analog[i].val, priv->sw + analog[i].reg);
	writel(SDS_MODE_HSGMII, priv->sw + SW_SDS_MODE);

	rtl9601d_port_force(priv, SW_SDS_PORT, P_ABLTY_FC, true);

	writel(0x10, priv->sw + SW_SDS_RST);
	writel(0x30, priv->sw + SW_SDS_RST);
	writel(0, priv->sw + SW_SDS_RST);
	writel(SDS_EGR_RATE_2500, priv->sw + SW_SDS_EGR_RATE);
}

/* All ports forward to each other, without VLANs and CPU tags */
static int rtl9601d_switch_init(struct rtl9601d_priv *priv)
{
	ulong elapsed = get_timer(priv->gphy_time);
	int i;

	if (elapsed < GPHY_SETTLE_MS)
		mdelay(GPHY_SETTLE_MS - elapsed);

	writel(0, priv->sw + SW_SVLAN_UPLINK_PMSK);
	writel(PISO_PORT_ALL, priv->sw + SW_PISO_PORT(0));
	writel(PISO_PORT_ALL, priv->sw + SW_PISO_PORT(1));
	writel(METER_TB_TICK_TOKEN, priv->sw + SW_METER_TB_CTRL);
	writel(0, priv->sw + SW_VLAN_CTRL);
	for (i = 0; i < SW_NUM_PORTS; i++)
		writel(VLAN_EGRESS_KEEP, priv->sw + SW_VLAN_EGRESS_TAG(i));
	writel(0, priv->sw + SW_MAC_CPU_TAG_CTRL);

	return regmap_update_bits(priv->sysc, SYSC_SYSTEM_STATUS,
				  SYSTEM_STATUS_PATCH_DONE,
				  SYSTEM_STATUS_PATCH_DONE);
}

static int rtl9601d_mac_reset(struct rtl9601d_priv *priv)
{
	u32 cr;
	int ret;

	writeb(CR_RST, priv->mac + GMAC_CR);
	ret = readb_poll_timeout(priv->mac + GMAC_CR, cr, !(cr & CR_RST),
				 POLL_TIMEOUT_US);
	if (ret)
		return ret;

	writel(0, priv->mac + GMAC_IO_CMD);
	writel(0, priv->mac + GMAC_IO_CMD1);
	writew(0, priv->mac + GMAC_IMR);
	writew(0xffff, priv->mac + GMAC_ISR);

	return 0;
}

static void rtl9601d_rx_give(struct rtl9601d_priv *priv, unsigned int idx)
{
	ulong buf = (ulong)net_rx_packets[idx];

	invalidate_dcache_range(buf, buf + PKTSIZE_ALIGN);
	priv->rx_ring[idx].addr = virt_to_phys(net_rx_packets[idx]);
	priv->rx_ring[idx].vlan = 0;
	priv->rx_ring[idx].sts_len = DESC_OWN | PKTSIZE_ALIGN |
		(idx == RX_RING_SIZE - 1 ? DESC_EOR : 0);
}

static void rtl9601d_rings_init(struct rtl9601d_priv *priv)
{
	unsigned int i;

	for (i = 0; i < RX_RING_SIZE; i++)
		rtl9601d_rx_give(priv, i);

	memset(priv->tx_ring, 0, TX_RING_SIZE * sizeof(*priv->tx_ring));
	priv->tx_ring[TX_RING_SIZE - 1].sts_len = DESC_EOR;

	priv->rx_idx = 0;
	priv->tx_idx = 0;

	writel(virt_to_phys(priv->rx_ring), priv->mac + GMAC_RXFDP);
	writew(0, priv->mac + GMAC_RXCDO);
	writel(virt_to_phys(priv->tx_ring), priv->mac + GMAC_TXFDP1);
	writew(0, priv->mac + GMAC_TXCDO1);
	writeb(RX_FC_THRESHOLD, priv->mac + GMAC_RX_PSE_DES_THRES);
	writeb(RX_RING_SIZE - 1, priv->mac + GMAC_RX_CPU_DES_NUM);
	writeb(RX_RING_SIZE - 1, priv->mac + GMAC_RXRINGSIZE);
}

static int rtl9601d_eth_write_hwaddr(struct udevice *dev)
{
	struct eth_pdata *pdata = dev_get_plat(dev);
	struct rtl9601d_priv *priv = dev_get_priv(dev);
	const u8 *mac = pdata->enetaddr;

	writel(mac[0] << 24 | mac[1] << 16 | mac[2] << 8 | mac[3],
	       priv->mac + GMAC_IDR0);
	writel(mac[4] << 24 | mac[5] << 16, priv->mac + GMAC_IDR4);

	return 0;
}

static int rtl9601d_eth_start(struct udevice *dev)
{
	struct rtl9601d_priv *priv = dev_get_priv(dev);
	int ret;

	ret = rtl9601d_mac_reset(priv);
	if (ret)
		return ret;

	rtl9601d_eth_write_hwaddr(dev);
	rtl9601d_rings_init(priv);

	writel(RCR_AB | RCR_AM | RCR_APM, priv->mac + GMAC_RCR);
	writel(TCR_IFG, priv->mac + GMAC_TCR);
	clrbits_8(priv->mac + GMAC_MSR, MSR_TXFCE | MSR_RXFCE);
	writel(CPUTAGCR_RX_EN | FIELD_PREP(CPUTAGCR_TX_SIZE, 3) |
	       FIELD_PREP(CPUTAGCR_APPLO, 6) | FIELD_PREP(CPUTAGCR_RX_SIZE, 2) |
	       CPUTAGCR_PROTO_MASK | FIELD_PREP(CPUTAGCR_PROTO, 4),
	       priv->mac + GMAC_CPUTAGCR);
	writel(0, priv->mac + GMAC_CPUTAG1CR);

	writel(FIELD_PREP(IO_CMD1_DESC_FORMAT, 3) | IO_CMD1_RXRING1,
	       priv->mac + GMAC_IO_CMD1);
	writel(IO_CMD_PP_DIS | FIELD_PREP(IO_CMD_TX_FIFO, 1) |
	       FIELD_PREP(IO_CMD_TX_MIT, 7) | FIELD_PREP(IO_CMD_RX_TIMER, 1) |
	       FIELD_PREP(IO_CMD_RX_FIFO, 2) | FIELD_PREP(IO_CMD_RX_MIT, 3) |
	       IO_CMD_RX_EN | IO_CMD_TX_EN, priv->mac + GMAC_IO_CMD);

	/* The switch keeps its setup, so do this on the first start only */
	if (!priv->switch_ready) {
		ret = rtl9601d_switch_init(priv);
		if (ret) {
			dev_err(dev, "switch setup failed: %d\n", ret);
			return ret;
		}
		priv->switch_ready = true;
	}
	rtl9601d_port_force(priv, SW_CPU_PORT, 0, true);
	mdelay(CPU_PORT_SETTLE_MS);

	if (!rtl9601d_wait_link(priv)) {
		/* The internal PHY may have missed its power-up */
		rtl9601d_gphy_power(priv, false);
		mdelay(GPHY_PDOWN_MS);
		rtl9601d_gphy_power(priv, true);
		if (!rtl9601d_wait_link(priv))
			printf("%s: no link\n", dev->name);
	}

	return 0;
}

static void rtl9601d_eth_stop(struct udevice *dev)
{
	struct rtl9601d_priv *priv = dev_get_priv(dev);

	rtl9601d_port_force(priv, SW_CPU_PORT, 0, false);
	if (rtl9601d_mac_reset(priv))
		dev_err(dev, "MAC reset timed out\n");
}

static int rtl9601d_eth_send(struct udevice *dev, void *packet, int length)
{
	struct rtl9601d_priv *priv = dev_get_priv(dev);
	struct rtl9601d_tx_desc *desc = &priv->tx_ring[priv->tx_idx];
	ulong start = rounddown((ulong)packet, ARCH_DMA_MINALIGN);
	u32 eor = priv->tx_idx == TX_RING_SIZE - 1 ? DESC_EOR : 0;
	u32 sts;

	/* The network stack's buffers have room for the padding */
	if (length < ETH_ZLEN) {
		memset((u8 *)packet + length, 0, ETH_ZLEN - length);
		length = ETH_ZLEN;
	}
	flush_dcache_range(start, roundup((ulong)packet + length,
					  ARCH_DMA_MINALIGN));

	desc->addr = virt_to_phys(packet);
	desc->vlan = 0;
	writel(DESC_OWN | DESC_FS | DESC_LS | TXD_CRC | eor | length,
	       &desc->sts_len);
	priv->tx_idx = (priv->tx_idx + 1) % TX_RING_SIZE;

	setbits_32(priv->mac + GMAC_IO_CMD, IO_CMD_TX_POLL1);

	return readl_poll_timeout(&desc->sts_len, sts, !(sts & DESC_OWN),
				  POLL_TIMEOUT_US);
}

static int rtl9601d_eth_recv(struct udevice *dev, int flags, uchar **packetp)
{
	struct rtl9601d_priv *priv = dev_get_priv(dev);
	u32 sts = readl(&priv->rx_ring[priv->rx_idx].sts_len);
	uchar *buf = net_rx_packets[priv->rx_idx];
	int len = FIELD_GET(DESC_LEN, sts);

	/* Reception stops when the ring runs full, until this is cleared */
	writew(0xffff, priv->mac + GMAC_ISR);

	if (sts & DESC_OWN)
		return -EAGAIN;

	/* Return 0 for a bad frame, the network stack then only calls free_pkt() */
	if (sts & RXD_CRC_ERR || len <= RX_OFFSET + ETH_FCS_LEN ||
	    len > PKTSIZE_ALIGN - RX_OFFSET)
		return 0;

	invalidate_dcache_range((ulong)buf,
				(ulong)buf + roundup(RX_OFFSET + len,
						     ARCH_DMA_MINALIGN));
	*packetp = buf + RX_OFFSET;

	return len - ETH_FCS_LEN;
}

static int rtl9601d_eth_free_pkt(struct udevice *dev, uchar *packet, int length)
{
	struct rtl9601d_priv *priv = dev_get_priv(dev);

	rtl9601d_rx_give(priv, priv->rx_idx);
	writeb(priv->rx_idx, priv->mac + GMAC_RX_CPU_DES_NUM);
	priv->rx_idx = (priv->rx_idx + 1) % RX_RING_SIZE;

	return 0;
}

static void *rtl9601d_alloc_ring(size_t size)
{
	size_t aligned = roundup(size, ARCH_DMA_MINALIGN);
	void *ring = memalign(ARCH_DMA_MINALIGN, aligned);

	if (!ring)
		return NULL;

	invalidate_dcache_range((ulong)ring, (ulong)ring + aligned);

	return (void *)CKSEG1ADDR(ring);
}

static void rtl9601d_free_rings(struct rtl9601d_priv *priv)
{
	if (priv->rx_ring)
		free((void *)CKSEG0ADDR(priv->rx_ring));
	if (priv->tx_ring)
		free((void *)CKSEG0ADDR(priv->tx_ring));
}

static int rtl9601d_eth_probe(struct udevice *dev)
{
	struct rtl9601d_priv *priv = dev_get_priv(dev);
	int ret;

	priv->mac = dev_remap_addr_name(dev, "mac");
	priv->sw = dev_remap_addr_name(dev, "switch");
	if (!priv->mac || !priv->sw)
		return -EINVAL;

	priv->sysc = syscon_regmap_lookup_by_phandle(dev, "realtek,sysc");
	if (IS_ERR(priv->sysc))
		return PTR_ERR(priv->sysc);

	/* Set up both ports early, so the links are up once they are needed */
	ret = rtl9601d_gphy_init(priv);
	if (ret) {
		dev_err(dev, "internal PHY setup failed: %d\n", ret);
		return ret;
	}

	/* Not fatal, port 1 works without the external PHY */
	if (phy_gpio_reset(dev))
		dev_warn(dev, "PHY reset failed\n");
	priv->phy = dm_eth_phy_connect(dev);
	if (!priv->phy || phy_config(priv->phy))
		dev_warn(dev, "no PHY on port 0\n");
	rtl9601d_serdes_init(priv);

	priv->rx_ring = rtl9601d_alloc_ring(RX_RING_SIZE *
					    sizeof(*priv->rx_ring));
	priv->tx_ring = rtl9601d_alloc_ring(TX_RING_SIZE *
					    sizeof(*priv->tx_ring));
	if (!priv->rx_ring || !priv->tx_ring) {
		rtl9601d_free_rings(priv);
		return -ENOMEM;
	}

	return 0;
}

static int rtl9601d_eth_remove(struct udevice *dev)
{
	rtl9601d_free_rings(dev_get_priv(dev));

	return 0;
}

static const struct eth_ops rtl9601d_eth_ops = {
	.start		= rtl9601d_eth_start,
	.send		= rtl9601d_eth_send,
	.recv		= rtl9601d_eth_recv,
	.free_pkt	= rtl9601d_eth_free_pkt,
	.stop		= rtl9601d_eth_stop,
	.write_hwaddr	= rtl9601d_eth_write_hwaddr,
};

static const struct udevice_id rtl9601d_eth_ids[] = {
	{ .compatible = "realtek,rtl9601d-nic" },
	{ }
};

U_BOOT_DRIVER(rtl9601d_eth) = {
	.name		= "rtl9601d_eth",
	.id		= UCLASS_ETH,
	.of_match	= rtl9601d_eth_ids,
	.probe		= rtl9601d_eth_probe,
	.remove		= rtl9601d_eth_remove,
	.ops		= &rtl9601d_eth_ops,
	.priv_auto	= sizeof(struct rtl9601d_priv),
	.plat_auto	= sizeof(struct eth_pdata),
};
