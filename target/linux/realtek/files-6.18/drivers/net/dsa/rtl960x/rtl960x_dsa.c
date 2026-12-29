// SPDX-License-Identifier: GPL-2.0-only
/*
 * DSA switch driver for the switch core of the Realtek RTL9607C family and
 * RTL9601D SoCs.
 *
 * The RTL9607C family has an embedded 11 port switch controller, the RTL9601D
 * one with 4 ports. The phylink_get_caps callbacks describe the ports this
 * driver supports.
 */

#include <linux/bitfield.h>
#include <linux/if_bridge.h>
#include <linux/if_vlan.h>
#include <linux/mfd/syscon.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_mdio.h>
#include <linux/phy.h>
#include <linux/phylink.h>
#include <linux/platform_device.h>
#include <linux/regmap.h>
#include <linux/soc/realtek/otto_table.h>
#include <net/dsa.h>

#include "rtl960x_dsa.h"
#include "rtl960x_l2.h"
#include "rtl960x_vlan.h"

/* Family-specific data and limits */
#define RTL9607C_NUM_PHYREGS		32
#define RTL9607C_PHYREGMAX		(RTL9607C_NUM_PHYREGS - 1)

/* Forced MAC ability of a port, used to force the CPU ports' link up */
#define   RTL960X_FORCE_P_ABLTY_NWAY		BIT(7)
#define   RTL960X_FORCE_P_ABLTY_TXPAUSE		BIT(6)
#define   RTL960X_FORCE_P_ABLTY_RXPAUSE		BIT(5)
#define   RTL960X_FORCE_P_ABLTY_LINK		BIT(4)
#define   RTL960X_FORCE_P_ABLTY_DUPLEX		BIT(2)
#define   RTL960X_FORCE_P_ABLTY_SPEED_MASK	GENMASK(1, 0)
#define   RTL960X_FORCE_P_ABLTY_SPEED_1000	2

#define RTL9607C_CPU_TAG_INSERT_CTRL		(0x230f4)
#define RTL9607C_CPU_TAG_AWARE_CTRL		(0x230f8)

#define RTL9601D_SDS_MODE			0x214
#define   RTL9601D_SDS_MODE_MASK		GENMASK(4, 0)
#define   RTL9601D_SDS_MODE_HSGMII		0x12
#define   RTL9601D_SDS_MODE_OFF			0x1f
#define RTL9601D_SDS_RST			0x21500
#define RTL9601D_SDS_REG2			0x21808
#define   RTL9601D_SDS_FRC_AN			GENMASK(9, 8)
#define   RTL9601D_SDS_FRC_AN_FORCE_OFF		1
#define RTL9601D_SDS_LINE_RATE			0x2d8b8
#define   RTL9601D_SDS_LINE_RATE_2500M		BIT(19)
#define   RTL9601D_SDS_LINE_RATE_LIMIT		GENMASK(18, 0)	/* 16 kbit/s */
#define   RTL9601D_SDS_LINE_RATE_LIMIT_NONE	0x28000

/* Rate limits of a port, in 8 kbit/s */
#define RTL9601D_RX_RATE(x)			(0x20010 + (x) * 0x400)
#define   RTL9601D_RX_RATE_MASK			GENMASK(20, 2)
#define RTL9601D_TX_RATE(x)			(0x2d804 + (x) * 4)
#define   RTL9601D_TX_RATE_MASK			GENMASK(19, 1)
#define RTL9601D_RATE_UNIT			1000	/* byte/s */
#define RTL9601D_RATE_NONE			GENMASK(18, 0)

/* Received multicast without a table entry: two bits for the action of each port */
#define RTL9601D_MCAST_UNKNOWN_ACT		GENMASK(1, 0)
#define RTL9601D_MCAST_UNKNOWN_ACT_DROP	1
#define RTL9601D_MCAST_UNKNOWN_EXEMPT		GENMASK(4, 3)
#define RTL9601D_MCAST_UNKNOWN_EXEMPT_LOCAL	BIT(3)	/* 224.0.0.0/24 */

/* Storm control, each port selects a meter for a class of frames */
#define RTL9601D_STORM_UC_EN			0x17040
#define RTL9601D_STORM_MC_EN			0x17044
#define RTL9601D_STORM_BC_EN			0x17048
#define RTL9601D_STORM_UC_METER			0x17050
#define RTL9601D_STORM_MC_METER			0x17054
#define RTL9601D_STORM_BC_METER			0x17058
#define RTL9601D_STORM_DHCP_EN			0x17060
#define RTL9601D_STORM_DHCP_METER		0x1706c
#define   RTL9601D_STORM_METER_SHIFT(port)	((port) * 4)
#define RTL9601D_STORM_FIRST_METER		2
#define RTL9601D_STORM_RATE			256	/* packets/s */
#define RTL9601D_STORM_BURST			0x3fff
#define RTL9601D_STORM_FRAME_LEN		(ETH_ZLEN + ETH_FCS_LEN)
#define RTL9601D_NUM_USER_PORTS			3

#define RTL9601D_METER_TICK			0x25000
#define   RTL9601D_METER_TICK_VAL		0x12bbd
#define RTL9601D_METER_RATE(x)			(0x25004 + (x) * 8)
#define RTL9601D_METER_CFG(x)			(0x25008 + (x) * 8)
#define   RTL9601D_METER_RATE_MAX		GENMASK(18, 0)
#define   RTL9601D_METER_CFG_PACKETS		BIT(17)
#define   RTL9601D_METER_CFG_BURST		GENMASK(16, 1)

/* Loop detection, the switch reports the port on which a probe comes back */
#define RTL9601D_RLDP_CTRL			0x1a000
#define   RTL9601D_RLDP_CTRL_EN			BIT(0)
#define RTL9601D_RLDP_PORTS			0x1a01c
#define RTL9601D_RLDP_LOOP			0x1a028
#define RTL9601D_RLDP_PEER			0x1a02c
#define   RTL9601D_RLDP_PEER_MASK(port)		(GENMASK(2, 0) << ((port) * 3))

#define RTL9601D_LOOP_POLL_INTERVAL		HZ
#define RTL9601D_LOOP_HOLD_TIME			(30 * HZ)

#define RTL9601D_CPU_TAG_CTRL			0x23030
#define   RTL9601D_CPU_TAG_AWARE		BIT(9)
#define   RTL9601D_CPU_TAG_INSERT		BIT(8)
#define RTL9601D_CPU_TAG_LEN			8

#define RTL9601D_P_MISC(x)			(0x20004 + (x) * 0x400)
#define   RTL9601D_P_MISC_RX_SHORT		BIT(2)

/* What to do with frames to the PON that match no classification rule */
#define RTL9601D_CF_CFG				0x1600c
#define   RTL9601D_CF_CFG_PON			BIT(3)
#define   RTL9601D_CF_CFG_NO_MATCH		GENMASK(1, 0)
#define   RTL9601D_CF_CFG_NO_MATCH_NOT_PON	1

#define RTL9601D_UNHIOL_CFG			0x23040
#define   RTL9601D_UNHIOL_CFG_IPG_COMP		BIT(0)

#define RTL9601D_CHIP_INFO			0x10004
#define   RTL9601D_CHIP_INFO_EN			(0xaU << 28)
#define   RTL9601D_CHIP_INFO_ID			GENMASK(15, 0)
#define     RTL9601D_CHIP_ID_6485		0x6485

/* PHY indirect access registers */
#define RTL960X_GPHY_INDIRECT_WRITE_DATA_REG		0x0
#define RTL960X_GPHY_INDIRECT_COMMAND_REG		0x4
#define   RTL960X_INDIRECT_COMMAND_RW_MASK		BIT(22)
#define     RTL960X_INDIRECT_COMMAND_RW_READ		0
#define     RTL960X_INDIRECT_COMMAND_RW_WRITE		1
#define   RTL960X_INDIRECT_COMMAND_RUN			BIT(21)
#define   RTL960X_INDIRECT_COMMAND_PHYID_MASK		GENMASK(20, 16)
#define   RTL960X_INDIRECT_COMMAND_OCP_ADDR_MASK	GENMASK(15, 0)
#define RTL960X_GPHY_INDIRECT_READ_DATA_REG		0x8
#define   RTL960X_GPHY_STATUS_BUSY			BIT(16)
#define   RTL960X_GPHY_READ_DATA_MASK			GENMASK(15, 0)

/* Bit of the wrap_gphy_misc register */
#define RTL960X_PHY_PATCH_DONE			BIT(0)

/* The PHY OCP addresses of PHY registers 0~16, 24~31 start here */
#define RTL960X_PHY_OCP_ADDR_PHYREG_BASE	0xa400
#define RTL960X_PHY_PAGE_SELECT			31
#define   RTL960X_PHY_PAGE_MASK			GENMASK(11, 0)

/* MSTP port state registers - one per port, a 2-bit state per MSTI */
#define   RTL960X_MSTI_CTRL_PORT_STATE_OFFSET(_msti)	((_msti) << 1)
#define   RTL960X_MSTI_CTRL_PORT_STATE_MASK(_msti) \
		(0x3 << RTL960X_MSTI_CTRL_PORT_STATE_OFFSET(_msti))

/* What to do with a frame once the port's learning limit is reached */
#define RTL960X_LEARN_OVER_ACT_FORWARD	0	/* forward, do not learn */
#define RTL960X_LEARN_OVER_ACT_DROP	1

#define RTL960X_SUPPORTED_BRIDGE_FLAGS \
		(BR_LEARNING | BR_FLOOD | BR_MCAST_FLOOD | BR_BCAST_FLOOD)

/* Per port MIB statistics */
#define RTL960X_STAT_PORT_MIB_BASE		(0x32000)
#define RTL960X_STAT_PORT_MIB(x)		(RTL960X_STAT_PORT_MIB_BASE + (x) * 0x80)
/* Each define is an offset of RTL960X_STAT_PORT_MIB */
#define   RTL960X_IF_OUT_BROADCAST_PKTS		(0x64)
#define   RTL960X_IF_OUT_MULTICAST_PKTS		(0x60)
#define   RTL960X_IF_OUT_UCAST_PKTS		(0x5c)
#define   RTL960X_DOT1D_TP_PORT_IN_DISCARDS	(0x58)
#define   RTL960X_ETHER_STATS_TX_PKTS_1519_TO_MAX_OCTETS	(0x50)
#define   RTL960X_IF_OUT_DISCARDS		(0x4c)
#define   RTL960X_DOT3_OUT_PAUSE_FRAMES		(0x48)
#define   RTL960X_DOT3_STATS_EXCESSIVE_COLLISIONS	(0x44)
#define   RTL960X_ETHER_STATS_COLLISIONS	(0x40)
#define   RTL960X_DOT3_STATS_LATE_COLLISIONS	(0x3c)
#define   RTL960X_DOT3_STATS_DEFERRED_TRANSMISSIONS	(0x38)
#define   RTL960X_DOT3_STATS_MULTIPLE_COLLISION_FRAMES	(0x34)
#define   RTL960X_DOT3_STATS_SINGLE_COLLISION_FRAMES	(0x30)
#define   RTL960X_IF_OUT_OCTETS			(0x28) /* 64 bits */
#define   RTL960X_ETHER_STATS_TX_PKTS_1024_TO_1518_OCTETS	(0x24)
#define   RTL960X_ETHER_STATS_TX_PKTS_512_TO_1023_OCTETS	(0x20)
#define   RTL960X_ETHER_STATS_TX_PKTS_256_TO_511_OCTETS	(0x1c)
#define   RTL960X_ETHER_STATS_TX_PKTS_128_TO_255_OCTETS	(0x18)
#define   RTL960X_ETHER_STATS_TX_PKTS_65_TO_127_OCTETS	(0x14)
#define   RTL960X_ETHER_STATS_TX_PKTS_64_OCTETS	(0x10)
#define   RTL960X_ETHER_STATS_TX_OVERSIZE_PKTS	(0xc)
#define   RTL960X_ETHER_STATS_TX_UNDERSIZE_PKTS	(0x8)
#define   RTL960X_ETHER_STATS_TX_BROADCAST_PKTS	(0x4)
#define   RTL960X_ETHER_STATS_TX_MULTICAST_PKTS	(0x0)
#define STAT_RX_OFFSET	(0x600)
#define   RTL960X_ETHER_STATS_RX_PKTS_1024_TO_1518_OCTETS	(STAT_RX_OFFSET + 0x54)
#define   RTL960X_ETHER_STATS_RX_PKTS_512_TO_1023_OCTETS	(STAT_RX_OFFSET + 0x50)
#define   RTL960X_ETHER_STATS_RX_PKTS_256_TO_511_OCTETS	(STAT_RX_OFFSET + 0x4c)
#define   RTL960X_ETHER_STATS_RX_PKTS_128_TO_255_OCTETS	(STAT_RX_OFFSET + 0x48)
#define   RTL960X_ETHER_STATS_RX_PKTS_65_TO_127_OCTETS	(STAT_RX_OFFSET + 0x44)
#define   RTL960X_ETHER_STATS_RX_PKTS_64_OCTETS	(STAT_RX_OFFSET + 0x40)
#define   RTL960X_ETHER_STATS_RX_OVERSIZE_PKTS	(STAT_RX_OFFSET + 0x3c)
#define   RTL960X_ETHER_STATS_RX_UNDERSIZE_PKTS	(STAT_RX_OFFSET + 0x38)
#define   RTL960X_ETHER_STATS_RX_PKTS_1519_TO_MAX_OCTETS	(STAT_RX_OFFSET + 0x30)
#define   RTL960X_IF_IN_BROADCAST_PKTS		(STAT_RX_OFFSET + 0x2c)
#define   RTL960X_IF_IN_MULTICAST_PKTS		(STAT_RX_OFFSET + 0x28)
#define   RTL960X_ETHER_STATS_DROP_EVENTS	(STAT_RX_OFFSET + 0x24)
#define   RTL960X_IF_IN_UCAST_PKTS		(STAT_RX_OFFSET + 0x20)
#define   RTL960X_ETHER_STATS_JABBERS		(STAT_RX_OFFSET + 0x1c)
#define   RTL960X_ETHER_STATS_FRAGMENTS		(STAT_RX_OFFSET + 0x18)
#define   RTL960X_DOT3_CONTROL_IN_UNKNOWN_OPCODES	(STAT_RX_OFFSET + 0x14)
#define   RTL960X_DOT3_IN_PAUSE_FRAMES		(STAT_RX_OFFSET + 0x10)
#define   RTL960X_DOT3_STATS_SYMBOL_ERRORS	(STAT_RX_OFFSET + 0xc)
#define   RTL960X_ETHER_STATS_CRC_ALIGN_ERRORS	(STAT_RX_OFFSET + 0x8)
#define   RTL960X_IF_IN_OCTETS			(STAT_RX_OFFSET + 0x0) /* 64 bits */
#define RTL960X_STAT_PORT_OAM_MIB(x)		(RTL960X_STAT_PORT_MIB_BASE + (x) * 0x8)
#define STAT_OAM_OFFSET	(0xc00)
#define   RTL960X_OUT_OAM_PDU_PKTS	(STAT_OAM_OFFSET + 0x0)
#define   RTL960X_IN_OAM_PDU_PKTS	(STAT_OAM_OFFSET + 0x4)

#define RTL960X_STAT_CTRL		0x34000
#define STAT_RESET_STATUS		BIT(3)
#define STAT_RESET_CMD			BIT(5)

#define RTL9607C_ACCEPT_MAX_LEN(x)	(0x11028 + (x) * 4)
#define   RTL960X_ACCEPT_MAX_LEN_MASK	GENMASK(13, 0)
/* Selects one of two global limits, for link speeds below and at 1000 Mbit/s */
#define RTL9601D_ACCEPT_MAX_LEN_SEL(x)	(0x11008 + (x) * 4)
#define   RTL9601D_ACCEPT_MAX_LEN_CFG1	GENMASK(1, 0)
#define RTL9601D_MAX_LEN_CFG1		0x11018
#define RTL960X_MAX_PACKET_LENGTH	0x3fff
/* Ethernet header, two stacked VLAN tags (802.1ad QinQ) and FCS */
#define RTL960X_FRAME_OVERHEAD		(ETH_HLEN + 2 * VLAN_HLEN + ETH_FCS_LEN)

struct rtl960x_mib_counter {
	u32 offset;
	u32 length;
	const char *name;
};

#define MIB_DESC(_o, _l, _n)	\
	{			\
		.offset = (_o),	\
		.length = (_l),	\
		.name = (_n),	\
	}

static const struct rtl960x_mib_counter rtl960x_mib_counters[] = {
	MIB_DESC(RTL960X_ETHER_STATS_TX_MULTICAST_PKTS, 1, "etherStatsTxMulticastPkts"),
	MIB_DESC(RTL960X_ETHER_STATS_TX_BROADCAST_PKTS, 1, "etherStatsTxBroadcastPkts"),
	MIB_DESC(RTL960X_ETHER_STATS_TX_UNDERSIZE_PKTS, 1, "etherStatsTxUndersizePkts"),
	MIB_DESC(RTL960X_ETHER_STATS_TX_OVERSIZE_PKTS, 1, "etherStatsTxOversizePkts"),
	MIB_DESC(RTL960X_ETHER_STATS_COLLISIONS, 1, "etherStatsCollisions"),
	MIB_DESC(RTL960X_IF_OUT_DISCARDS, 1, "ifOutDiscards"),
	MIB_DESC(RTL960X_DOT1D_TP_PORT_IN_DISCARDS, 1, "dot1dTpPortInDiscards"),
	MIB_DESC(RTL960X_ETHER_STATS_DROP_EVENTS, 1, "etherStatsDropEvents"),
	MIB_DESC(RTL960X_ETHER_STATS_CRC_ALIGN_ERRORS, 1, "etherStatsCrcAlignErrors"),
};

enum rtl960x_stp_state {
	RTL960X_STP_STATE_DISABLED = 0,
	RTL960X_STP_STATE_BLOCKING = 1,
	RTL960X_STP_STATE_LEARNING = 2,
	RTL960X_STP_STATE_FORWARDING = 3,
};

static int rtl960x_port_field_update(struct rtl960x_dsa *priv,
				     const struct rtl960x_port_field *field,
				     int port, u32 mask, u32 val)
{
	unsigned int per_reg = 32 / field->bits;
	unsigned int shift = port % per_reg * field->bits;

	return regmap_update_bits(priv->map, field->reg + port / per_reg * 4,
				  mask << shift, val << shift);
}

static int rtl960x_port_field_write(struct rtl960x_dsa *priv,
				    const struct rtl960x_port_field *field,
				    int port, u32 val)
{
	return rtl960x_port_field_update(priv, field, port,
					 GENMASK(field->bits - 1, 0), val);
}

static int rtl960x_cpu_port_setup(struct rtl960x_dsa *priv, int port)
{
	const struct rtl960x_soc_data *soc = priv->soc;
	int ret;

	ret = soc->cpu_tag_enable(priv, port);
	if (ret)
		return ret;

	/* Force the link to the GMAC up at 1000/full */
	ret = regmap_write(priv->map, soc->regs.force_p_ablty + port * 4,
			   RTL960X_FORCE_P_ABLTY_NWAY |
			   RTL960X_FORCE_P_ABLTY_LINK |
			   RTL960X_FORCE_P_ABLTY_DUPLEX |
			   FIELD_PREP(RTL960X_FORCE_P_ABLTY_SPEED_MASK,
				      RTL960X_FORCE_P_ABLTY_SPEED_1000));
	if (ret)
		return ret;

	return regmap_write(priv->map, soc->regs.ablty_force_mode + port * 4,
			    soc->ablty_force_all);
}

static int rtl960x_port_set_isolation(struct rtl960x_dsa *priv, int port,
				      u32 mask)
{
	if (mask & dsa_cpu_ports(priv->ds))
		mask |= priv->soc->isolation_cpu_ext;

	return rtl960x_port_field_write(priv, &priv->soc->isolation, port,
					mask);
}

static int rtl960x_port_add_isolation(struct rtl960x_dsa *priv, int port,
				      u32 mask)
{
	return rtl960x_port_field_update(priv, &priv->soc->isolation, port,
					 mask, mask);
}

static int rtl960x_port_remove_isolation(struct rtl960x_dsa *priv, int port,
					 u32 mask)
{
	return rtl960x_port_field_update(priv, &priv->soc->isolation, port,
					 mask, 0);
}

static int rtl960x_phy_poll_busy(struct rtl960x_dsa *priv)
{
	u32 val;

	return regmap_read_poll_timeout(priv->map,
					RTL960X_GPHY_INDIRECT_READ_DATA_REG,
					val, !(val & RTL960X_GPHY_STATUS_BUSY),
					10, 1000);
}

static int rtl960x_phy_ocp_run_cmd(struct rtl960x_dsa *priv, int phy,
				   u32 ocp_addr, u32 cmd_type)
{
	u32 val;
	int ret;

	val = RTL960X_INDIRECT_COMMAND_RUN;
	val |= FIELD_PREP(RTL960X_INDIRECT_COMMAND_RW_MASK, cmd_type);
	val |= FIELD_PREP(RTL960X_INDIRECT_COMMAND_PHYID_MASK, phy);
	val |= FIELD_PREP(RTL960X_INDIRECT_COMMAND_OCP_ADDR_MASK, ocp_addr);
	ret = regmap_write(priv->map, RTL960X_GPHY_INDIRECT_COMMAND_REG, val);
	if (ret)
		return ret;

	return rtl960x_phy_poll_busy(priv);
}

static int rtl960x_phy_ocp_read(struct rtl960x_dsa *priv, int phy,
				  u32 ocp_addr, u16 *data)
{
	u32 val;
	int ret;

	mutex_lock(&priv->map_lock);

	ret = rtl960x_phy_poll_busy(priv);
	if (ret)
		goto out;

	ret = rtl960x_phy_ocp_run_cmd(priv, phy, ocp_addr,
				      RTL960X_INDIRECT_COMMAND_RW_READ);
	if (ret)
		goto out;

	/* Get PHY register data */
	ret = regmap_read(priv->map, RTL960X_GPHY_INDIRECT_READ_DATA_REG, &val);
	if (ret)
		goto out;

	*data = val & RTL960X_GPHY_READ_DATA_MASK;

out:
	mutex_unlock(&priv->map_lock);

	return ret;
}

static int rtl960x_phy_ocp_write(struct rtl960x_dsa *priv, int phy,
				 u32 ocp_addr, u16 data)
{
	int ret;

	mutex_lock(&priv->map_lock);

	ret = rtl960x_phy_poll_busy(priv);
	if (ret)
		goto out;

	/* Set PHY register data */
	ret = regmap_write(priv->map, RTL960X_GPHY_INDIRECT_WRITE_DATA_REG, data);
	if (ret)
		goto out;

	ret = rtl960x_phy_ocp_run_cmd(priv, phy, ocp_addr,
				      RTL960X_INDIRECT_COMMAND_RW_WRITE);
	if (ret)
		goto out;

	ret = rtl960x_phy_poll_busy(priv);
	if (ret)
		goto out;

out:
	mutex_unlock(&priv->map_lock);

	return ret;
}

/*
 * Register 31 selects a page of 8 registers, which are then at 16 to 23. The
 * registers of all pages are at fixed OCP addresses, so only keep the page and
 * use it for the address.
 */
static u32 rtl960x_phy_ocp_addr(struct rtl960x_dsa *priv, int phy, int regnum)
{
	u16 page = priv->phy_page[phy];

	if (page && regnum >= 16 && regnum < 24)
		return page * 16 + (regnum - 16) * 2;

	return RTL960X_PHY_OCP_ADDR_PHYREG_BASE + regnum * 2;
}

static int rtl960x_user_mdio_read(struct mii_bus *bus, int phy, int regnum)
{
	struct rtl960x_dsa *priv = bus->priv;
	u32 ocp_addr;
	u16 val;
	int ret;

	if (phy >= priv->soc->num_phys)
		return -EINVAL;

	if (regnum > RTL9607C_PHYREGMAX)
		return -EINVAL;

	if (regnum == RTL960X_PHY_PAGE_SELECT)
		return priv->phy_page[phy];

	ocp_addr = rtl960x_phy_ocp_addr(priv, phy, regnum);

	ret = rtl960x_phy_ocp_read(priv, phy, ocp_addr, &val);
	if (ret) {
		dev_err(priv->dev,
			"failed to read PHY%d reg %02x @ %04x, ret %pe\n", phy,
			regnum, ocp_addr, ERR_PTR(ret));
		return ret;
	}

	dev_dbg(priv->dev, "read PHY%d register 0x%02x @ %04x, val <- %04x\n",
		phy, regnum, ocp_addr, val);

	return val;
}

static int rtl960x_user_mdio_write(struct mii_bus *bus, int phy, int regnum,
				   u16 val)
{
	struct rtl960x_dsa *priv = bus->priv;
	u32 ocp_addr;
	int ret;

	if (phy >= priv->soc->num_phys)
		return -EINVAL;

	if (regnum > RTL9607C_PHYREGMAX)
		return -EINVAL;

	if (regnum == RTL960X_PHY_PAGE_SELECT) {
		priv->phy_page[phy] = val & RTL960X_PHY_PAGE_MASK;
		return 0;
	}

	ocp_addr = rtl960x_phy_ocp_addr(priv, phy, regnum);

	ret = rtl960x_phy_ocp_write(priv, phy, ocp_addr, val);
	if (ret) {
		dev_err(priv->dev,
			"failed to write PHY%d reg %02x @ %04x, ret %pe\n", phy,
			regnum, ocp_addr, ERR_PTR(ret));
		return ret;
	}

	dev_dbg(priv->dev, "write PHY%d register 0x%02x @ %04x, val -> %04x\n",
		phy, regnum, ocp_addr, val);

	return 0;
}

static int rtl960x_user_mdio_read_c45(struct mii_bus *bus, int phy, int devad,
				      int regnum)
{
	struct rtl960x_dsa *priv = bus->priv;
	u16 val;
	int ret;

	if (phy >= priv->soc->num_phys)
		return -EINVAL;

	if (devad != MDIO_MMD_VEND2 || regnum <= MDIO_STAT2)
		return 0;

	ret = rtl960x_phy_ocp_read(priv, phy, regnum, &val);
	if (ret) {
		dev_err(priv->dev, "failed to read PHY%d OCP %04x, ret %d\n",
			phy, regnum, ret);
		return ret;
	}

	return val;
}

static int rtl960x_user_mdio_write_c45(struct mii_bus *bus, int phy,
				       int devad, int regnum, u16 val)
{
	struct rtl960x_dsa *priv = bus->priv;
	int ret;

	if (phy >= priv->soc->num_phys)
		return -EINVAL;

	if (devad != MDIO_MMD_VEND2 || regnum <= MDIO_STAT2)
		return -ENODEV;

	ret = rtl960x_phy_ocp_write(priv, phy, regnum, val);
	if (ret) {
		dev_err(priv->dev, "failed to write PHY%d OCP %04x, ret %d\n",
			phy, regnum, ret);
		return ret;
	}

	return 0;
}

static int rtl960x_port_mib_reset(struct rtl960x_dsa *priv, u32 pmask)
{
	const struct rtl960x_regs *regs = &priv->soc->regs;
	u32 val;
	int ret;

	ret = regmap_set_bits(priv->map, regs->stat_port_reset, pmask);
	if (ret)
		return ret;

	ret = regmap_set_bits(priv->map, regs->stat_reset_config, STAT_RESET_CMD);
	if (ret)
		return ret;

	return regmap_read_poll_timeout(priv->map, regs->stat_reset, val,
					!FIELD_GET(STAT_RESET_STATUS, val),
					10, 10000);
}

static void rtl960x_mib_counter_read(struct rtl960x_dsa *priv, int port, u32 offset,
				     u32 length, u64 *mibvalue)
{
	u32 low, high, high1, reg;

	/* The offsets of the RX counters are those of the RTL9607C */
	if (offset >= STAT_RX_OFFSET && offset < STAT_OAM_OFFSET)
		offset = offset - STAT_RX_OFFSET + priv->soc->mib_rx_offset;
	reg = RTL960X_STAT_PORT_MIB(port) + offset;

	if (length == 2) {
		regmap_read(priv->map, reg + 4, &high);
		regmap_read(priv->map, reg, &low);
		*mibvalue = low;
		regmap_read(priv->map, reg + 4, &high1);
		if (high != high1) {
			regmap_read(priv->map, reg, &low);
			*mibvalue = low;
		}
		*mibvalue |= (u64)high1 << 32;
	} else {
		regmap_read(priv->map, reg, &low);
		*mibvalue = low;
	}
}

static void rtl960x_get_ethtool_stats(struct dsa_switch *ds, int port, u64 *data)
{
	struct rtl960x_dsa *priv = ds->priv;
	const struct rtl960x_mib_counter *mib;
	int i;

	for (i = 0; i < ARRAY_SIZE(rtl960x_mib_counters); i++) {
		mib = &rtl960x_mib_counters[i];

		rtl960x_mib_counter_read(priv, port, mib->offset, mib->length, data + i);
	}
}

static void rtl960x_get_strings(struct dsa_switch *ds, int port, u32 stringset, u8 *data)
{
	if (stringset != ETH_SS_STATS)
		return;

	for (int i = 0; i < ARRAY_SIZE(rtl960x_mib_counters); i++)
		ethtool_puts(&data, rtl960x_mib_counters[i].name);
}

static int rtl960x_get_sset_count(struct dsa_switch *ds, int port, int sset)
{
	if (sset != ETH_SS_STATS)
		return -EOPNOTSUPP;

	return ARRAY_SIZE(rtl960x_mib_counters);
}

static void rtl960x_get_phy_stats(struct dsa_switch *ds, int port,
				  struct ethtool_eth_phy_stats *phy_stats)
{
	struct rtl960x_dsa *priv = ds->priv;

	rtl960x_mib_counter_read(priv, port, RTL960X_DOT3_STATS_SYMBOL_ERRORS, 1,
				 &phy_stats->SymbolErrorDuringCarrier);
}

static void rtl960x_get_mac_stats(struct dsa_switch *ds, int port,
				  struct ethtool_eth_mac_stats *mac_stats)
{
	struct rtl960x_dsa *priv = ds->priv;
	u64 data;

	/* The RTL960X exposes MIB objects, which we have to translate into
	 * IEEE 802.3 Managed Objects. This is not always completely faithful,
	 * but we try out best. See RFC 3635 for a detailed treatment of the
	 * subject.
	 */

	rtl960x_mib_counter_read(priv, port, RTL960X_IF_OUT_UCAST_PKTS, 1,
				 &mac_stats->FramesTransmittedOK);

	rtl960x_mib_counter_read(priv, port, RTL960X_DOT3_STATS_SINGLE_COLLISION_FRAMES, 1,
				 &mac_stats->SingleCollisionFrames);

	rtl960x_mib_counter_read(priv, port, RTL960X_DOT3_STATS_MULTIPLE_COLLISION_FRAMES, 1,
				 &mac_stats->MultipleCollisionFrames);

	rtl960x_mib_counter_read(priv, port, RTL960X_IF_IN_UCAST_PKTS, 1,
				 &mac_stats->FramesReceivedOK);

	rtl960x_mib_counter_read(priv, port, RTL960X_IF_OUT_OCTETS, 2,
				 &mac_stats->OctetsTransmittedOK);

	rtl960x_mib_counter_read(priv, port, RTL960X_DOT3_STATS_DEFERRED_TRANSMISSIONS, 1,
				 &mac_stats->FramesWithDeferredXmissions);

	rtl960x_mib_counter_read(priv, port, RTL960X_DOT3_STATS_LATE_COLLISIONS, 1,
				 &mac_stats->LateCollisions);

	rtl960x_mib_counter_read(priv, port, RTL960X_DOT3_STATS_EXCESSIVE_COLLISIONS, 1,
				 &mac_stats->FramesAbortedDueToXSColls);

	rtl960x_mib_counter_read(priv, port, RTL960X_IF_IN_OCTETS, 2,
				 &mac_stats->OctetsReceivedOK);

	rtl960x_mib_counter_read(priv, port, RTL960X_IF_OUT_MULTICAST_PKTS, 1,
				 &mac_stats->MulticastFramesXmittedOK);
	mac_stats->FramesTransmittedOK += mac_stats->MulticastFramesXmittedOK;

	rtl960x_mib_counter_read(priv, port, RTL960X_IF_OUT_BROADCAST_PKTS, 1,
				 &mac_stats->BroadcastFramesXmittedOK);
	mac_stats->FramesTransmittedOK += mac_stats->BroadcastFramesXmittedOK;

	rtl960x_mib_counter_read(priv, port, RTL960X_DOT3_OUT_PAUSE_FRAMES, 1,
				 &data);
	mac_stats->FramesTransmittedOK += data;

	rtl960x_mib_counter_read(priv, port, RTL960X_IF_OUT_DISCARDS, 1, &data);
	mac_stats->FramesTransmittedOK -= data;

	mac_stats->OctetsTransmittedOK -= 18 * mac_stats->FramesTransmittedOK;

	rtl960x_mib_counter_read(priv, port, RTL960X_IF_IN_MULTICAST_PKTS, 1,
				 &mac_stats->MulticastFramesReceivedOK);
	mac_stats->FramesReceivedOK += mac_stats->MulticastFramesReceivedOK;

	rtl960x_mib_counter_read(priv, port, RTL960X_IF_IN_BROADCAST_PKTS, 1,
				 &mac_stats->BroadcastFramesReceivedOK);
	mac_stats->FramesReceivedOK += mac_stats->BroadcastFramesReceivedOK;

	rtl960x_mib_counter_read(priv, port, RTL960X_DOT3_IN_PAUSE_FRAMES, 1,
				 &data);
	mac_stats->FramesReceivedOK += data;

	mac_stats->OctetsReceivedOK -= 18 * mac_stats->FramesReceivedOK;
}

static void rtl960x_get_ctrl_stats(struct dsa_switch *ds, int port,
				   struct ethtool_eth_ctrl_stats *ctrl_stats)
{
	struct rtl960x_dsa *priv = ds->priv;

	rtl960x_mib_counter_read(priv, port, RTL960X_DOT3_CONTROL_IN_UNKNOWN_OPCODES, 1,
				   &ctrl_stats->UnsupportedOpcodesReceived);

	rtl960x_mib_counter_read(priv, port, RTL960X_DOT3_OUT_PAUSE_FRAMES, 1,
				   &ctrl_stats->MACControlFramesTransmitted);

	rtl960x_mib_counter_read(priv, port, RTL960X_DOT3_IN_PAUSE_FRAMES, 1,
				   &ctrl_stats->MACControlFramesReceived);
}

static const struct ethtool_rmon_hist_range rtl960x_rmon_ranges[] = {
	{ 0, 64 },
	{ 65, 127 },
	{ 128, 255 },
	{ 256, 511 },
	{ 512, 1023 },
	{ 1024, 1518 },
	{ 1519, RTL960X_MAX_PACKET_LENGTH },
	{ }
};

static void rtl960x_get_rmon_stats(struct dsa_switch *ds, int port,
				   struct ethtool_rmon_stats *rmon_stats,
				   const struct ethtool_rmon_hist_range **ranges)
{
	struct rtl960x_dsa *priv = ds->priv;

	rtl960x_mib_counter_read(priv, port, RTL960X_ETHER_STATS_RX_UNDERSIZE_PKTS, 1,
				 &rmon_stats->undersize_pkts);
	rtl960x_mib_counter_read(priv, port, RTL960X_ETHER_STATS_RX_OVERSIZE_PKTS, 1,
				 &rmon_stats->oversize_pkts);
	rtl960x_mib_counter_read(priv, port, RTL960X_ETHER_STATS_FRAGMENTS, 1,
				 &rmon_stats->fragments);
	rtl960x_mib_counter_read(priv, port, RTL960X_ETHER_STATS_JABBERS, 1,
				 &rmon_stats->jabbers);

	rtl960x_mib_counter_read(priv, port, RTL960X_ETHER_STATS_RX_PKTS_64_OCTETS, 1,
				 &rmon_stats->hist[0]);
	rtl960x_mib_counter_read(priv, port, RTL960X_ETHER_STATS_RX_PKTS_65_TO_127_OCTETS, 1,
				 &rmon_stats->hist[1]);
	rtl960x_mib_counter_read(priv, port, RTL960X_ETHER_STATS_RX_PKTS_128_TO_255_OCTETS, 1,
				 &rmon_stats->hist[2]);
	rtl960x_mib_counter_read(priv, port, RTL960X_ETHER_STATS_RX_PKTS_256_TO_511_OCTETS, 1,
				 &rmon_stats->hist[3]);
	rtl960x_mib_counter_read(priv, port, RTL960X_ETHER_STATS_RX_PKTS_512_TO_1023_OCTETS, 1,
				 &rmon_stats->hist[4]);
	rtl960x_mib_counter_read(priv, port, RTL960X_ETHER_STATS_RX_PKTS_1024_TO_1518_OCTETS, 1,
				 &rmon_stats->hist[5]);
	rtl960x_mib_counter_read(priv, port, RTL960X_ETHER_STATS_RX_PKTS_1519_TO_MAX_OCTETS, 1,
				 &rmon_stats->hist[6]);

	rtl960x_mib_counter_read(priv, port, RTL960X_ETHER_STATS_TX_PKTS_64_OCTETS, 1,
				 &rmon_stats->hist_tx[0]);
	rtl960x_mib_counter_read(priv, port, RTL960X_ETHER_STATS_TX_PKTS_65_TO_127_OCTETS, 1,
				 &rmon_stats->hist_tx[1]);
	rtl960x_mib_counter_read(priv, port, RTL960X_ETHER_STATS_TX_PKTS_128_TO_255_OCTETS, 1,
				 &rmon_stats->hist_tx[2]);
	rtl960x_mib_counter_read(priv, port, RTL960X_ETHER_STATS_TX_PKTS_256_TO_511_OCTETS, 1,
				 &rmon_stats->hist_tx[3]);
	rtl960x_mib_counter_read(priv, port, RTL960X_ETHER_STATS_TX_PKTS_512_TO_1023_OCTETS, 1,
				 &rmon_stats->hist_tx[4]);
	rtl960x_mib_counter_read(priv, port, RTL960X_ETHER_STATS_TX_PKTS_1024_TO_1518_OCTETS, 1,
				 &rmon_stats->hist_tx[5]);
	rtl960x_mib_counter_read(priv, port, RTL960X_ETHER_STATS_TX_PKTS_1519_TO_MAX_OCTETS, 1,
				 &rmon_stats->hist_tx[6]);

	*ranges = rtl960x_rmon_ranges;
}

static void rtl960x_get_pause_stats(struct dsa_switch *ds, int port,
				    struct ethtool_pause_stats *pause_stats)
{
	struct rtl960x_dsa *priv = ds->priv;

	rtl960x_mib_counter_read(priv, port, RTL960X_DOT3_OUT_PAUSE_FRAMES, 1,
				       &pause_stats->tx_pause_frames);

	rtl960x_mib_counter_read(priv, port, RTL960X_DOT3_IN_PAUSE_FRAMES, 1,
				       &pause_stats->rx_pause_frames);
}

static void rtl960x_get_stats64(struct dsa_switch *ds, int port,
				struct rtnl_link_stats64 *s)
{

	struct rtl960x_dsa *priv = ds->priv;
	u64 data;

	/* MIB counter doesn't provide a FramesTransmittedOK but instead
	 * provide stats for Unicast, Broadcast and Multicast frames separately.
	 * To simulate a global frame counter, read Unicast and addition Multicast
	 * and Broadcast later
	 */

	rtl960x_mib_counter_read(priv, port, RTL960X_IF_IN_UCAST_PKTS, 1,
				 &s->rx_packets);
	rtl960x_mib_counter_read(priv, port, RTL960X_IF_IN_MULTICAST_PKTS, 1,
				 &s->multicast);
	s->rx_packets += s->multicast;
	rtl960x_mib_counter_read(priv, port, RTL960X_IF_IN_BROADCAST_PKTS, 1,
				 &data);
	s->rx_packets += data;

	rtl960x_mib_counter_read(priv, port, RTL960X_IF_OUT_UCAST_PKTS, 1,
				 &s->tx_packets);
	rtl960x_mib_counter_read(priv, port, RTL960X_IF_OUT_MULTICAST_PKTS, 1,
				 &data);
	s->tx_packets += data;
	rtl960x_mib_counter_read(priv, port, RTL960X_IF_OUT_BROADCAST_PKTS, 1,
				 &data);
	s->tx_packets += data;

	rtl960x_mib_counter_read(priv, port, RTL960X_IF_IN_OCTETS, 2,
				 &s->rx_bytes);
	rtl960x_mib_counter_read(priv, port, RTL960X_IF_OUT_OCTETS, 2,
				 &s->tx_bytes);

	/* if{In,Out}Octets includes FCS - remove it */
	s->rx_bytes -= 4 * s->rx_packets;
	s->tx_bytes -= 4 * s->tx_packets;
	rtl960x_mib_counter_read(priv, port, RTL960X_ETHER_STATS_DROP_EVENTS, 1,
				 &s->rx_dropped);

	rtl960x_mib_counter_read(priv, port, RTL960X_IF_OUT_DISCARDS, 1,
				 &s->tx_dropped);

	rtl960x_mib_counter_read(priv, port, RTL960X_ETHER_STATS_COLLISIONS, 1,
				 &s->collisions);

	rtl960x_mib_counter_read(priv, port, RTL960X_ETHER_STATS_FRAGMENTS, 1,
				 &s->rx_length_errors);
	rtl960x_mib_counter_read(priv, port, RTL960X_ETHER_STATS_JABBERS, 1,
				 &data);
	s->rx_length_errors += data;

	rtl960x_mib_counter_read(priv, port, RTL960X_ETHER_STATS_CRC_ALIGN_ERRORS, 1,
				 &s->rx_crc_errors);

	s->rx_errors = s->rx_length_errors + s->rx_crc_errors;

	rtl960x_mib_counter_read(priv, port, RTL960X_DOT3_STATS_EXCESSIVE_COLLISIONS, 1,
				 &s->tx_aborted_errors);
	rtl960x_mib_counter_read(priv, port, RTL960X_DOT3_STATS_LATE_COLLISIONS, 1,
				 &s->tx_window_errors);

	s->tx_errors = s->tx_aborted_errors + s->tx_window_errors;
}

/*
 * A learn limit of 0 disables learning; the over-limit action is
 * forward-without-learning, so the port keeps forwarding. Only a limit on the
 * number of addresses has to keep the frames of further stations out.
 */
static int rtl960x_port_set_learning(struct rtl960x_dsa *priv, int port,
				     bool enable)
{
	u32 max = priv->max_addresses[port];
	int ret;

	ret = rtl960x_port_field_write(priv, &priv->soc->learn_over, port,
				       enable && max ?
				       RTL960X_LEARN_OVER_ACT_DROP :
				       RTL960X_LEARN_OVER_ACT_FORWARD);
	if (ret)
		return ret;

	return rtl960x_port_field_write(priv, &priv->soc->learn_limit, port,
					enable ? max ?: U32_MAX : 0);
}

static int rtl960x_port_set_ucast_flood(struct rtl960x_dsa *priv, int port,
					bool enable)
{
	/* Frames with unknown unicast DA will be flooded to a programmable
	 * port mask that by default includes all ports. Add or remove
	 * the specified port from this port mask accordingly.
	 */
	return regmap_assign_bits(priv->map, priv->soc->regs.ucast_flood,
				  BIT(port), enable);
}

/*
 * The flood mask also has the multicast that IPv6 needs to find its neighbours,
 * and there is no MLD snooping to tell the groups apart. Where the switch can
 * tell IPv4 groups from the rest, leave the mask alone. Drop unknown IPv4 groups
 * from the PON port instead, once no other port wants them. The groups of
 * 224.0.0.0/24 are exempt.
 */
static int rtl960x_port_set_ip4_mcast_flood(struct rtl960x_dsa *priv, int port,
					    bool enable)
{
	u32 lan = dsa_user_ports(priv->ds) & ~BIT(priv->soc->pon_port);
	unsigned int shift = priv->soc->pon_port * 2;
	int ret;

	if (!(lan & BIT(port)))
		return 0;

	__assign_bit(port, &priv->mcast_flood_ports, enable);

	ret = regmap_update_bits(priv->map, priv->soc->regs.mcast_unknown_cfg,
				 RTL9601D_MCAST_UNKNOWN_EXEMPT,
				 RTL9601D_MCAST_UNKNOWN_EXEMPT_LOCAL);
	if (ret)
		return ret;

	return regmap_update_bits(priv->map, priv->soc->regs.mcast_unknown_ip4,
				  RTL9601D_MCAST_UNKNOWN_ACT << shift,
				  priv->mcast_flood_ports ? 0 :
				  RTL9601D_MCAST_UNKNOWN_ACT_DROP << shift);
}

static int rtl960x_port_set_mcast_flood(struct rtl960x_dsa *priv, int port,
					bool enable)
{
	return regmap_assign_bits(priv->map, priv->soc->regs.mcast_flood,
				  BIT(port), enable);
}

static int rtl960x_port_set_bcast_flood(struct rtl960x_dsa *priv, int port,
					bool enable)
{
	return regmap_assign_bits(priv->map, priv->soc->regs.bcast_flood,
				  BIT(port), enable);
}

/**
 * rtl960x_setup_port_flood_control() - setup default flood control for a port
 * @priv: rtl960x_dsa pointer
 * @port: port index
 *
 * This function enables flooding for a given port.
 *
 * Context: Can sleep.
 * Return: 0 on success, negative value for failure.
 */
static int rtl960x_setup_port_flood_control(struct rtl960x_dsa *priv, int port)
{
	int ret;

	ret = rtl960x_port_set_ucast_flood(priv, port, true);
	if (ret)
		return ret;

	ret = rtl960x_port_set_mcast_flood(priv, port, true);
	if (ret)
		return ret;

	return rtl960x_port_set_bcast_flood(priv, port, true);
}

static void rtl960x_port_fast_age(struct dsa_switch *ds, int port)
{
	struct rtl960x_dsa *priv = ds->priv;
	int ret;

	ret = rtl960x_l2_flush(priv, port);
	if (ret)
		dev_err(priv->dev, "failed to fast age on port %d: %pe\n",
			port, ERR_PTR(ret));
}

static void rtl960x_port_apply_stp_state(struct rtl960x_dsa *priv, int port)
{
	u8 state = priv->stp_state[port];
	enum rtl960x_stp_state val;
	int msti;

	lockdep_assert_held(&priv->stp_lock);

	/* A port with a loop stays blocked, whatever state DSA has set */
	if ((priv->loop_blocked & BIT(port)) && state != BR_STATE_DISABLED)
		state = BR_STATE_BLOCKING;

	switch (state) {
	case BR_STATE_DISABLED:
		val = RTL960X_STP_STATE_DISABLED;
		break;
	case BR_STATE_BLOCKING:
	case BR_STATE_LISTENING:
		val = RTL960X_STP_STATE_BLOCKING;
		break;
	case BR_STATE_LEARNING:
		val = RTL960X_STP_STATE_LEARNING;
		break;
	case BR_STATE_FORWARDING:
		val = RTL960X_STP_STATE_FORWARDING;
		break;
	default:
		dev_err(priv->dev, "invalid STP state: %u\n", state);
		return;
	}

	/*
	 * A VLAN entry's FID field doubles as its MSTI: standalone ports and
	 * VLAN-aware bridges use FID 0, VLAN-unaware bridges FID 1. MST is not
	 * offloaded, so mirror the port's single STP state into every MSTI.
	 */
	for (msti = 0; msti < priv->soc->num_msti; msti++)
		regmap_update_bits(priv->map,
				   priv->soc->regs.msti_ctrl + port * 4,
				   RTL960X_MSTI_CTRL_PORT_STATE_MASK(msti),
				   field_prep(RTL960X_MSTI_CTRL_PORT_STATE_MASK(msti),
					      val));
}

static void rtl960x_port_stp_state_set(struct dsa_switch *ds, int port,
				       u8 state)
{
	struct rtl960x_dsa *priv = ds->priv;

	guard(mutex)(&priv->stp_lock);

	/* The port is disabled when it loses its link, which ends a loop */
	if (state == BR_STATE_DISABLED)
		priv->loop_blocked &= ~BIT(port);

	priv->stp_state[port] = state;
	rtl960x_port_apply_stp_state(priv, port);
}

static void rtl9601d_set_loop_blocked(struct rtl960x_dsa *priv, u32 ports)
{
	unsigned long changed = priv->loop_blocked ^ ports;
	int port;

	lockdep_assert_held(&priv->stp_lock);

	priv->loop_blocked = ports;

	for_each_set_bit(port, &changed, priv->soc->num_ports) {
		if (ports & BIT(port))
			dev_warn(priv->dev, "loop detected, blocking port %d\n",
				 port);
		else
			dev_info(priv->dev, "loop ended, unblocking port %d\n",
				 port);

		rtl960x_port_apply_stp_state(priv, port);
	}
}

static int rtl9601d_check_loops(struct rtl960x_dsa *priv)
{
	u32 val, peers, blocked;
	unsigned long loops;
	int port, peer, ret;

	guard(mutex)(&priv->stp_lock);

	ret = regmap_read(priv->map, RTL9601D_RLDP_LOOP, &val);
	if (ret)
		return ret;

	ret = regmap_read(priv->map, RTL9601D_RLDP_PEER, &peers);
	if (ret)
		return ret;

	loops = val & GENMASK(priv->soc->num_ports - 1, 0);
	blocked = priv->loop_blocked;

	for_each_set_bit(port, &loops, priv->soc->num_ports) {
		peer = field_get(RTL9601D_RLDP_PEER_MASK(port), peers);

		/* The report can be older than the loss of a link at either end */
		if (priv->stp_state[port] == BR_STATE_DISABLED ||
		    priv->stp_state[peer] == BR_STATE_DISABLED) {
			__clear_bit(port, &loops);
			continue;
		}

		/* It is enough to block one end of a loop between two ports */
		if (!(blocked & BIT(peer)))
			blocked |= BIT(port);
	}

	if (blocked != priv->loop_blocked) {
		rtl9601d_set_loop_blocked(priv, blocked);

		/* The loop moved addresses to the wrong port */
		for_each_set_bit(port, &loops, priv->soc->num_ports)
			rtl960x_port_fast_age(priv->ds, port);
	}

	/*
	 * It is not known if the probes pass a blocked port in all cases, so do
	 * not unblock it at once. A loop that still exists is detected again.
	 */
	if (loops)
		priv->loop_end = jiffies + RTL9601D_LOOP_HOLD_TIME;
	else if (blocked && time_after(jiffies, priv->loop_end))
		rtl9601d_set_loop_blocked(priv, 0);

	return 0;
}

static void rtl9601d_loop_work(struct work_struct *work)
{
	struct rtl960x_dsa *priv = container_of(to_delayed_work(work),
						struct rtl960x_dsa, loop_work);
	int ret;

	ret = rtl9601d_check_loops(priv);
	if (ret)
		dev_err_ratelimited(priv->dev, "failed to check for loops: %pe\n",
				    ERR_PTR(ret));

	schedule_delayed_work(&priv->loop_work, RTL9601D_LOOP_POLL_INTERVAL);
}

static int rtl9601d_start_loop_detect(struct rtl960x_dsa *priv)
{
	int ret;

	/* The probes must not reach the network of the operator */
	ret = regmap_write(priv->map, RTL9601D_RLDP_PORTS,
			   dsa_user_ports(priv->ds) & ~BIT(priv->soc->pon_port));
	if (ret)
		return ret;

	ret = regmap_write(priv->map, RTL9601D_RLDP_CTRL,
			   RTL9601D_RLDP_CTRL_EN);
	if (ret)
		return ret;

	schedule_delayed_work(&priv->loop_work, RTL9601D_LOOP_POLL_INTERVAL);

	return 0;
}

static enum dsa_tag_protocol rtl960x_dsa_get_tag_protocol(struct dsa_switch *ds,
							  int port,
							  enum dsa_tag_protocol mp)
{
	struct rtl960x_dsa *priv = ds->priv;

	return priv->soc->tag_protocol;
}

/**
 * rtl960x_setup_user_mdio() - register the user mii bus driver
 * @ds: DSA switch associated with this user_mii_bus
 *
 * Registers the MDIO bus for built-in Ethernet PHYs, and associates it with
 * the mandatory 'mdio' child OF node of the switch.
 *
 * Context: Can sleep.
 * Return: 0 on success, negative value for failure.
 */
static int rtl960x_setup_user_mdio(struct dsa_switch *ds)
{
	struct rtl960x_dsa *priv = ds->priv;
	struct device_node *mdio_np;
	struct mii_bus *bus;
	int ret = 0;

	mdio_np = of_get_child_by_name(priv->dev->of_node, "mdio");
	if (!mdio_np) {
		dev_err(priv->dev, "no MDIO bus node\n");
		return -ENODEV;
	}

	bus = devm_mdiobus_alloc(priv->dev);
	if (!bus) {
		ret = -ENOMEM;
		goto err_put_node;
	}

	bus->priv = priv;
	bus->name = "Realtek user MII";
	bus->read = rtl960x_user_mdio_read;
	bus->write = rtl960x_user_mdio_write;
	bus->read_c45 = rtl960x_user_mdio_read_c45;
	bus->write_c45 = rtl960x_user_mdio_write_c45;
	snprintf(bus->id, MII_BUS_ID_SIZE, "%s:user_mii", dev_name(priv->dev));
	bus->parent = priv->dev;

	ret = devm_of_mdiobus_register(priv->dev, bus, mdio_np);
	if (ret) {
		dev_err(priv->dev, "unable to register MDIO bus %s\n",
			bus->id);
		goto err_put_node;
	}

err_put_node:
	of_node_put(mdio_np);

	return ret;
}

static int rtl960x_dsa_setup(struct dsa_switch *ds)
{
	struct rtl960x_dsa *priv = ds->priv;
	u32 cpu_ports = 0, user_ports = 0;
	struct dsa_port *dp;
	int ret;

	/*
	 * Start with all ports completely isolated and not learning, the CPU
	 * and unused ports included, as rtl8365mb does. Learning is enabled
	 * per user port by the bridge's BR_LEARNING flag; a standalone port
	 * must not learn, or a destination it learned on another port would
	 * be blocked by isolation instead of reaching the CPU for the software
	 * bridge. Unknown destinations are flooded within the ingress port's
	 * isolation group, which is how CPU-bound traffic reaches the CPU.
	 */
	dsa_switch_for_each_port(dp, ds) {
		ret = rtl960x_port_set_isolation(priv, dp->index, 0);
		if (ret)
			return ret;

		ret = rtl960x_port_set_learning(priv, dp->index, false);
		if (ret)
			return ret;

		/* Enable all types of flooding */
		ret = rtl960x_setup_port_flood_control(priv, dp->index);
		if (ret)
			return ret;

		if (dsa_port_is_cpu(dp))
			cpu_ports |= BIT(dp->index);
	}

	/* User ports forward only to the CPU ports */
	dsa_switch_for_each_user_port(dp, ds) {
		ret = rtl960x_port_set_isolation(priv, dp->index, cpu_ports);
		if (ret)
			return ret;

		user_ports |= BIT(dp->index);
	}

	/* CPU ports forward to every user port */
	dsa_switch_for_each_cpu_port(dp, ds) {
		ret = rtl960x_cpu_port_setup(priv, dp->index);
		if (ret)
			return ret;

		ret = rtl960x_port_set_isolation(priv, dp->index, user_ports);
		if (ret)
			return ret;
	}

	/* One reserved VID per offloaded bridge; DSA numbers them for us. */
	ds->max_num_bridges = RTL960X_NUM_BRIDGE_VIDS;

	ds->assisted_learning_on_cpu_port = true;

	priv->mcast_flood_ports = user_ports & ~BIT(priv->soc->pon_port);

	ret = rtl960x_port_mib_reset(priv, user_ports | cpu_ports);
	if (ret)
		return ret;

	/* Every user port starts standalone (see rtl960x_vlan_setup). */
	ret = rtl960x_vlan_setup(ds);
	if (ret)
		return ret;

	/*
	 * PHY_PATCH_DONE enables PHY control via SoC. This is required for PHY
	 * access, including patching and must be set before the PHYs are probed.
	 */
	ret = regmap_set_bits(priv->map, priv->soc->regs.wrap_gphy_misc,
			      RTL960X_PHY_PATCH_DONE);
	if (ret)
		return ret;

	if (priv->soc->setup) {
		ret = priv->soc->setup(priv);
		if (ret)
			return ret;
	}

	ret = rtl960x_setup_user_mdio(ds);
	if (ret)
		return ret;

	if (priv->soc->has_loop_detect)
		return rtl9601d_start_loop_detect(priv);

	return 0;
}

static void rtl960x_dsa_teardown(struct dsa_switch *ds)
{
	struct rtl960x_dsa *priv = ds->priv;

	if (!priv->soc->has_loop_detect)
		return;

	cancel_delayed_work_sync(&priv->loop_work);
	regmap_write(priv->map, RTL9601D_RLDP_CTRL, 0);
}

static int rtl960x_port_bridge_join(struct dsa_switch *ds, int port,
				    struct dsa_bridge bridge,
				    bool *tx_fwd_offload,
				    struct netlink_ext_ack *extack)
{
	struct rtl960x_dsa *priv = ds->priv;
	struct dsa_port *dp;
	u32 mask = 0;
	int ret;

	dev_dbg(priv->dev, "bridge %d join port %d\n", bridge.num, port);

	/*
	 * The port forwards as standalone until here. Block it before the
	 * isolation groups are opened, so nothing crosses into the bridge
	 * before its VLANs are replayed; DSA then syncs the bridge port's STP
	 * state, and the bridge enables the port. A join DSA rolls back later
	 * is put back into forwarding by rtl960x_port_bridge_leave(); a
	 * failure below restores it here, as DSA does not call leave then.
	 */
	rtl960x_port_stp_state_set(ds, port, BR_STATE_BLOCKING);

	/*
	 * Add this port to the isolation group of every other port
	 * offloading this bridge.
	 */
	dsa_switch_for_each_bridge_member(dp, ds, bridge.dev) {
		if (dp->index == port)
			continue;

		ret = rtl960x_port_add_isolation(priv, dp->index, BIT(port));
		if (ret)
			goto undo_isolation;

		mask |= BIT(dp->index);
	}

	/* Add those ports to the isolation group of this port */
	ret = rtl960x_port_add_isolation(priv, port, mask);
	if (ret)
		goto undo_isolation;

	ret = rtl960x_vlan_port_bridge_join(ds, port, bridge, extack);
	if (ret)
		goto undo_self_isolation;

	return 0;

undo_self_isolation:
	rtl960x_port_remove_isolation(priv, port, mask);

undo_isolation:
	dsa_switch_for_each_user_port(dp, ds) {
		if (mask & BIT(dp->index))
			rtl960x_port_remove_isolation(priv, dp->index,
						      BIT(port));
	}
	rtl960x_port_stp_state_set(ds, port, BR_STATE_FORWARDING);

	return ret;
}

static void rtl960x_port_bridge_leave(struct dsa_switch *ds, int port,
				      struct dsa_bridge bridge)
{
	struct rtl960x_dsa *priv = ds->priv;
	struct dsa_port *dp;
	u32 mask = 0;
	int ret;

	dev_dbg(priv->dev, "bridge %d leave port %d\n", bridge.num, port);

	/*
	 * Remove this port from the isolation group of every other port
	 * offloading this bridge.
	 */
	dsa_switch_for_each_bridge_member(dp, ds, bridge.dev) {
		if (dp->index == port)
			continue;

		ret = rtl960x_port_remove_isolation(priv, dp->index, BIT(port));
		if (ret)
			dev_err(priv->dev,
				"failed to remove port %d from isolation group of port %d: %pe\n",
				port, dp->index, ERR_PTR(ret));

		mask |= BIT(dp->index);
	}

	/* Remove those ports from the isolation group of this port */
	ret = rtl960x_port_remove_isolation(priv, port, mask);
	if (ret)
		dev_err(priv->dev,
			"failed to remove isolation group of port %d: %pe\n",
			port, ERR_PTR(ret));

	/*
	 * On a normal leave the bridge disables the port, which fast-ages it,
	 * and DSA then clears BR_LEARNING and puts the port back into
	 * forwarding. A join that DSA rolls back after inheriting the bridge
	 * port's flags and (disabled) STP state leaves without any of that,
	 * so restore the standalone state here: learning off, the port's
	 * dynamic entries flushed, the standalone VLAN state, and forwarding
	 * last, once the port is standalone again.
	 */
	ret = rtl960x_port_set_learning(priv, port, false);
	if (ret)
		dev_err(priv->dev, "failed to disable learning on port %d: %pe\n",
			port, ERR_PTR(ret));
	rtl960x_port_fast_age(ds, port);
	rtl960x_vlan_port_bridge_leave(ds, port, bridge);
	rtl960x_port_stp_state_set(ds, port, BR_STATE_FORWARDING);
}

static int rtl960x_port_pre_bridge_flags(struct dsa_switch *ds, int port,
					 struct switchdev_brport_flags flags,
					 struct netlink_ext_ack *extack)
{
	struct rtl960x_dsa *priv = ds->priv;

	dev_dbg(priv->dev, "pre_bridge_flags port:%d flags:%lx supported:%lx\n",
		port, flags.mask, RTL960X_SUPPORTED_BRIDGE_FLAGS);

	if (flags.mask & ~RTL960X_SUPPORTED_BRIDGE_FLAGS)
		return -EINVAL;

	return 0;
}

static int rtl960x_port_bridge_flags(struct dsa_switch *ds, int port,
				     struct switchdev_brport_flags flags,
				     struct netlink_ext_ack *extack)
{
	struct rtl960x_dsa *priv = ds->priv;
	bool enable;
	int ret;

	if (flags.mask & BR_LEARNING) {
		enable = !!(flags.val & BR_LEARNING);
		ret = rtl960x_port_set_learning(priv, port, enable);
		if (ret)
			return ret;
	}

	if (flags.mask & BR_FLOOD) {
		enable = !!(flags.val & BR_FLOOD);
		ret = rtl960x_port_set_ucast_flood(priv, port, enable);
		if (ret)
			return ret;
	}

	if (flags.mask & BR_MCAST_FLOOD) {
		enable = !!(flags.val & BR_MCAST_FLOOD);
		if (priv->soc->regs.mcast_unknown_ip4)
			ret = rtl960x_port_set_ip4_mcast_flood(priv, port, enable);
		else
			ret = rtl960x_port_set_mcast_flood(priv, port, enable);
		if (ret)
			return ret;
	}

	if (flags.mask & BR_BCAST_FLOOD) {
		enable = !!(flags.val & BR_BCAST_FLOOD);
		ret = rtl960x_port_set_bcast_flood(priv, port, enable);
		if (ret)
			return ret;
	}

	return 0;
}

static void rtl960x_dsa_phylink_get_caps(struct dsa_switch *ds, int port,
					 struct phylink_config *config)
{
	struct rtl960x_dsa *priv = ds->priv;

	priv->soc->phylink_get_caps(ds, port, config);
}

static void rtl960x_phy_port_get_caps(struct phylink_config *config)
{
	__set_bit(PHY_INTERFACE_MODE_INTERNAL, config->supported_interfaces);
	/*
	 * GMII is the default interface mode for phylib, so we have
	 * to support it for ports with integrated PHY.
	 */
	__set_bit(PHY_INTERFACE_MODE_GMII, config->supported_interfaces);

	config->mac_capabilities = MAC_SYM_PAUSE | MAC_ASYM_PAUSE |
				   MAC_10 | MAC_100 | MAC_1000FD;
}

/* Forced to 1000/full without flow control in rtl960x_cpu_port_setup() */
static void rtl960x_cpu_port_get_caps(struct phylink_config *config)
{
	__set_bit(PHY_INTERFACE_MODE_INTERNAL, config->supported_interfaces);

	config->mac_capabilities = MAC_1000FD;
}

static void rtl9607c_phylink_get_caps(struct dsa_switch *ds, int port,
				      struct phylink_config *config)
{
	switch (port) {
	/* Ports connected to the integrated GPHYs. There is no MII pinout. */
	case 0 ... 3:
		rtl960x_phy_port_get_caps(config);
		break;

	/* CPU ports connected to GMAC0 and GMAC1 */
	case 9:
	case 10:
		rtl960x_cpu_port_get_caps(config);
		break;

	/*
	 * Port 5 (PON SerDes) and ports 6 and 7 (HSGMII SerDes) need SerDes
	 * configuration this driver does not implement; port 7 as the GMAC2
	 * CPU port is also not supported yet. Ports 4 and 8 are unused. Leave
	 * supported_interfaces empty so phylink rejects them rather than
	 * accepting a mode this driver never configures.
	 */
	default:
		break;
	}
}

static struct dsa_port *
rtl960x_dsa_preferred_default_local_cpu_port(struct dsa_switch *ds)
{
	struct rtl960x_dsa *priv = ds->priv;
	struct dsa_port *cpu_dp = dsa_to_port(ds, priv->soc->cpu_port);

	if (dsa_port_is_cpu(cpu_dp))
		return cpu_dp;

	return NULL;
}

static int rtl960x_port_change_mtu(struct dsa_switch *ds, int port,
				   int new_mtu)
{
	struct rtl960x_dsa *priv = ds->priv;
	int frame_size;

	frame_size = new_mtu + RTL960X_FRAME_OVERHEAD;

	dev_dbg(priv->dev, "port %d changing mtu to %d (frame size: %d)\n",
		port, new_mtu, frame_size);

	return priv->soc->set_max_len(priv, port, frame_size);
}

static int rtl960x_port_max_mtu(struct dsa_switch *ds, int port)
{
	return RTL960X_MAX_PACKET_LENGTH - RTL960X_FRAME_OVERHEAD;
}

static bool rtl960x_is_sds_port(struct rtl960x_dsa *priv, int port)
{
	return priv->soc->sds_pcs_ops && port == priv->soc->sds_port;
}

static struct phylink_pcs *
rtl960x_dsa_mac_select_pcs(struct phylink_config *config,
			   phy_interface_t interface)
{
	struct dsa_port *dp = dsa_phylink_to_port(config);
	struct rtl960x_dsa *priv = dp->ds->priv;

	return rtl960x_is_sds_port(priv, dp->index) ? &priv->pcs : NULL;
}

/*
 * The internal GPHYs and the switch MAC sync speed/duplex in hardware, so there
 * is nothing to program for them; phylink uses the PHY link state to drive the
 * per-port netdev carrier. The MAC of the SerDes does not know the state of the
 * external PHY.
 */
static void rtl960x_dsa_mac_config(struct phylink_config *config,
				   unsigned int mode,
				   const struct phylink_link_state *state)
{
	struct dsa_port *dp = dsa_phylink_to_port(config);
	struct rtl960x_dsa *priv = dp->ds->priv;
	const struct rtl960x_soc_data *soc = priv->soc;

	if (!rtl960x_is_sds_port(priv, dp->index))
		return;

	regmap_write(priv->map, soc->regs.force_p_ablty + dp->index * 4, 0);
	regmap_write(priv->map, soc->regs.ablty_force_mode + dp->index * 4,
		     soc->ablty_force_all);
}

static void rtl960x_dsa_mac_link_down(struct phylink_config *config,
				      unsigned int mode,
				      phy_interface_t interface)
{
	struct dsa_port *dp = dsa_phylink_to_port(config);
	struct rtl960x_dsa *priv = dp->ds->priv;

	if (!rtl960x_is_sds_port(priv, dp->index))
		return;

	regmap_write(priv->map, priv->soc->regs.force_p_ablty + dp->index * 4, 0);
}

static void rtl960x_dsa_mac_link_up(struct phylink_config *config,
				    struct phy_device *phydev,
				    unsigned int mode,
				    phy_interface_t interface,
				    int speed, int duplex,
				    bool tx_pause, bool rx_pause)
{
	struct dsa_port *dp = dsa_phylink_to_port(config);
	struct rtl960x_dsa *priv = dp->ds->priv;
	u32 val;

	if (!rtl960x_is_sds_port(priv, dp->index))
		return;

	/* 2500 Mbit/s is 1000 Mbit/s with a faster SerDes clock */
	val = RTL960X_FORCE_P_ABLTY_LINK | RTL960X_FORCE_P_ABLTY_DUPLEX |
	      FIELD_PREP(RTL960X_FORCE_P_ABLTY_SPEED_MASK,
			 RTL960X_FORCE_P_ABLTY_SPEED_1000);
	if (tx_pause)
		val |= RTL960X_FORCE_P_ABLTY_TXPAUSE;
	if (rx_pause)
		val |= RTL960X_FORCE_P_ABLTY_RXPAUSE;

	regmap_write(priv->map, priv->soc->regs.force_p_ablty + dp->index * 4,
		     val);
}

static void rtl960x_dsa_phylink_fixed_state(struct dsa_switch *ds, int port,
					    struct phylink_link_state *state)
{
	struct rtl960x_dsa *priv = ds->priv;

	/* Keep phylink from changing the carrier the PON driver has set */
	if (port == priv->soc->pon_port)
		state->link = netif_carrier_ok(dsa_to_port(ds, port)->user);
}

static const struct phylink_mac_ops rtl960x_dsa_phylink_mac_ops = {
	.mac_select_pcs	= rtl960x_dsa_mac_select_pcs,
	.mac_config	= rtl960x_dsa_mac_config,
	.mac_link_down	= rtl960x_dsa_mac_link_down,
	.mac_link_up	= rtl960x_dsa_mac_link_up,
};

static const struct dsa_switch_ops rtl960x_dsa_ops = {
	.get_tag_protocol	= rtl960x_dsa_get_tag_protocol,
	.setup			= rtl960x_dsa_setup,
	.teardown		= rtl960x_dsa_teardown,
	.preferred_default_local_cpu_port = rtl960x_dsa_preferred_default_local_cpu_port,
	.phylink_get_caps	= rtl960x_dsa_phylink_get_caps,
	.phylink_fixed_state	= rtl960x_dsa_phylink_fixed_state,
	.port_bridge_join	= rtl960x_port_bridge_join,
	.port_bridge_leave	= rtl960x_port_bridge_leave,
	.port_pre_bridge_flags	= rtl960x_port_pre_bridge_flags,
	.port_bridge_flags	= rtl960x_port_bridge_flags,
	.port_stp_state_set	= rtl960x_port_stp_state_set,
	.port_fast_age		= rtl960x_port_fast_age,
	.port_vlan_filtering	= rtl960x_port_vlan_filtering,
	.port_vlan_add		= rtl960x_port_vlan_add,
	.port_vlan_del		= rtl960x_port_vlan_del,
	.port_fdb_add		= rtl960x_port_fdb_add,
	.port_fdb_del		= rtl960x_port_fdb_del,
	.port_fdb_dump		= rtl960x_port_fdb_dump,
	.port_mdb_add		= rtl960x_port_mdb_add,
	.port_mdb_del		= rtl960x_port_mdb_del,
	.get_strings		= rtl960x_get_strings,
	.get_ethtool_stats	= rtl960x_get_ethtool_stats,
	.get_sset_count		= rtl960x_get_sset_count,
	.get_eth_phy_stats	= rtl960x_get_phy_stats,
	.get_eth_mac_stats	= rtl960x_get_mac_stats,
	.get_eth_ctrl_stats	= rtl960x_get_ctrl_stats,
	.get_rmon_stats		= rtl960x_get_rmon_stats,
	.get_stats64		= rtl960x_get_stats64,
	.get_pause_stats	= rtl960x_get_pause_stats,
	.port_change_mtu	= rtl960x_port_change_mtu,
	.port_max_mtu		= rtl960x_port_max_mtu,
};

static int rtl960x_dsa_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct rtl960x_dsa *priv;
	struct dsa_switch *ds;
	int ret;

	ret = otto_table_loaded();
	if (ret)
		return dev_err_probe(dev, ret, "table access not available\n");

	priv = devm_kzalloc(dev, sizeof(*priv), GFP_KERNEL);
	if (!priv)
		return -ENOMEM;

	ds = devm_kzalloc(dev, sizeof(*ds), GFP_KERNEL);
	if (!ds)
		return -ENOMEM;

	priv->soc = of_device_get_match_data(dev);
	if (!priv->soc)
		return -EINVAL;
	priv->dev = dev;
	priv->ds = ds;

	ret = devm_mutex_init(dev, &priv->l2_lock);
	if (ret)
		return ret;

	ret = devm_mutex_init(dev, &priv->vlan_lock);
	if (ret)
		return ret;

	ret = devm_mutex_init(dev, &priv->map_lock);
	if (ret)
		return ret;

	ret = devm_mutex_init(dev, &priv->stp_lock);
	if (ret)
		return ret;

	INIT_DELAYED_WORK(&priv->loop_work, rtl9601d_loop_work);

	priv->map = syscon_node_to_regmap(dev->of_node);
	if (IS_ERR(priv->map))
		return dev_err_probe(dev, PTR_ERR(priv->map),
				     "failed to get switch-core regmap\n");

	ds->dev = dev;
	ds->num_ports = priv->soc->num_ports;
	ds->ops = &rtl960x_dsa_ops;
	ds->phylink_mac_ops = &rtl960x_dsa_phylink_mac_ops;
	ds->priv = priv;
	priv->pcs.ops = priv->soc->sds_pcs_ops;

	platform_set_drvdata(pdev, priv);

	return dsa_register_switch(ds);
}

static void rtl960x_dsa_remove(struct platform_device *pdev)
{
	struct rtl960x_dsa *priv = platform_get_drvdata(pdev);

	if (priv)
		dsa_unregister_switch(priv->ds);
}

static void rtl960x_dsa_shutdown(struct platform_device *pdev)
{
	struct rtl960x_dsa *priv = platform_get_drvdata(pdev);

	if (priv)
		dsa_switch_shutdown(priv->ds);

	platform_set_drvdata(pdev, NULL);
}

static int rtl9607c_cpu_tag_enable(struct rtl960x_dsa *priv, int port)
{
	u32 gmac_id;
	int ret;

	switch (port) {
	case 9:
		gmac_id = 0;
		break;
	case 10:
		gmac_id = 1;
		break;
	case 7:
		gmac_id = 2;
		break;
	default:
		return -EINVAL;
	}

	ret = regmap_set_bits(priv->map, RTL9607C_CPU_TAG_INSERT_CTRL,
			      BIT(gmac_id));
	if (ret)
		return ret;

	return regmap_set_bits(priv->map, RTL9607C_CPU_TAG_AWARE_CTRL,
			       BIT(gmac_id));
}

static int rtl9607c_set_max_len(struct rtl960x_dsa *priv, int port, u32 len)
{
	return regmap_update_bits(priv->map, RTL9607C_ACCEPT_MAX_LEN(port),
				  RTL960X_ACCEPT_MAX_LEN_MASK,
				  FIELD_PREP(RTL960X_ACCEPT_MAX_LEN_MASK, len));
}

static const struct rtl960x_soc_data rtl9607c_soc_data = {
	.num_ports = 11,
	.num_phys = 4,
	.num_msti = 4,
	/*
	 * Port 7 can also be a CPU port (GMAC2) but is muxed with the second
	 * HSGMII SerDes, so keep GMAC0 on port 9 as the default.
	 */
	.cpu_port = 9,
	.tag_protocol = DSA_TAG_PROTO_RTL8_4AP,
	.l2_table = RTL9607C_TBL_L2_UC,
	.vlan_table = RTL9607C_TBL_VLAN,
	.regs = {
		.force_p_ablty = 0x1cc,
		.ablty_force_mode = 0x238,
		.wrap_gphy_misc = 0x114,
		.l2_flush_ctrl = 0x17044,
		.l2_flush_en = 0x17048,
		.msti_ctrl = 0x1704c,
		.bcast_flood = 0x1c028,
		.mcast_flood = 0x1c02c,
		.ucast_flood = 0x1c030,
		.stat_port_reset = 0x34014,
		.stat_reset = 0x34018,
		.stat_reset_config = 0x3401c,
	},
	.ablty_force_all = 0xffff,
	.mib_rx_offset = 0x600,
	/*
	 * Bits 28:11 are the extension ports of MAC7/9/10, which the driver
	 * leaves clear.
	 */
	.isolation = { 0x27000, 32 },
	.learn_limit = { 0x17008, 12 },
	.learn_over = { 0x1c010, 2 },
	.l2 = {
		.vid = { 48, 12 },
		.is_static = { 61, 1 },
		.ivl = { 62, 1 },
		.fid = { 63, 2 },
		.port = { 66, 4 },
		.age = { 70, 3 },
		.valid = { 79, 1 },
	},
	.vlan = {
		.member = GENMASK(10, 0),
		.untag = GENMASK(21, 11),
		.fid = GENMASK(23, 22),
		.ivl = BIT(25),
	},
	.cpu_tag_enable = rtl9607c_cpu_tag_enable,
	.set_max_len = rtl9607c_set_max_len,
	.phylink_get_caps = rtl9607c_phylink_get_caps,
	.pon_port = RTL960X_MAX_PORTS,
};

static unsigned int rtl9601d_pcs_inband_caps(struct phylink_pcs *pcs,
					     phy_interface_t interface)
{
	return LINK_INBAND_DISABLE;
}

static void rtl9601d_pcs_get_state(struct phylink_pcs *pcs,
				   unsigned int neg_mode,
				   struct phylink_link_state *state)
{
	state->link = false;
}

/*
 * HSGMII with a forced link has the same coding and rate as 2500BASE-X without
 * in-band signalling. The analog settings are undocumented.
 */
static int rtl9601d_pcs_config(struct phylink_pcs *pcs, unsigned int neg_mode,
			       phy_interface_t interface,
			       const unsigned long *advertising,
			       bool permit_pause_to_mac,
			       const struct phylink_media *media)
{
	struct rtl960x_dsa *priv = container_of(pcs, struct rtl960x_dsa, pcs);
	static const struct reg_sequence analog[] = {
		{ 0x21700, 0x1800 },
		{ 0x2170c, 0x7b01 },
		{ 0x21718, 0x0168 },
		{ 0x215b8, 0x98c5 },
		{ 0x215b4, 0x1564 },
		{ 0x215bc, 0x400f },
		{ 0x215e4, 0xfc00 },
	};
	static const struct reg_sequence start[] = {
		{ RTL9601D_SDS_RST, 0x10 },
		{ RTL9601D_SDS_RST, 0x30 },
		{ RTL9601D_SDS_RST, 0x00 },
		{ RTL9601D_SDS_LINE_RATE, RTL9601D_SDS_LINE_RATE_2500M |
		  FIELD_PREP_CONST(RTL9601D_SDS_LINE_RATE_LIMIT,
				   RTL9601D_SDS_LINE_RATE_LIMIT_NONE) },
	};
	int ret;

	/* Port 0 has an internal PHY as well, which the SerDes replaces */
	ret = rtl960x_phy_ocp_write(priv, 0, RTL960X_PHY_OCP_ADDR_PHYREG_BASE +
				    MII_BMCR * 2, BMCR_SPEED100 |
				    BMCR_ANENABLE | BMCR_PDOWN);
	if (ret)
		return ret;

	ret = regmap_update_bits(priv->map, RTL9601D_SDS_MODE,
				 RTL9601D_SDS_MODE_MASK, RTL9601D_SDS_MODE_OFF);
	if (ret)
		return ret;

	ret = regmap_multi_reg_write(priv->map, analog, ARRAY_SIZE(analog));
	if (ret)
		return ret;

	ret = regmap_update_bits(priv->map, RTL9601D_SDS_MODE,
				 RTL9601D_SDS_MODE_MASK,
				 RTL9601D_SDS_MODE_HSGMII);
	if (ret)
		return ret;

	/* By default, no data passes until the PHY has negotiated in-band */
	ret = regmap_update_bits(priv->map, RTL9601D_SDS_REG2,
				 RTL9601D_SDS_FRC_AN,
				 FIELD_PREP(RTL9601D_SDS_FRC_AN,
					    RTL9601D_SDS_FRC_AN_FORCE_OFF));
	if (ret)
		return ret;

	return regmap_multi_reg_write(priv->map, start, ARRAY_SIZE(start));
}

static const struct phylink_pcs_ops rtl9601d_pcs_ops = {
	.pcs_inband_caps	= rtl9601d_pcs_inband_caps,
	.pcs_get_state		= rtl9601d_pcs_get_state,
	.pcs_config		= rtl9601d_pcs_config,
};

static void rtl9601d_phylink_get_caps(struct dsa_switch *ds, int port,
				      struct phylink_config *config)
{
	switch (port) {
	case 0:
		__set_bit(PHY_INTERFACE_MODE_2500BASEX,
			  config->supported_interfaces);
		config->mac_capabilities = MAC_SYM_PAUSE | MAC_ASYM_PAUSE |
					   MAC_2500FD;
		break;
	case 1:
		rtl960x_phy_port_get_caps(config);
		break;
	case 3:
		rtl960x_cpu_port_get_caps(config);
		break;
	case 2:
		__set_bit(PHY_INTERFACE_MODE_INTERNAL,
			  config->supported_interfaces);
		config->mac_capabilities = MAC_2500FD;
		break;
	default:
		break;
	}
}

/*
 * Undocumented setting of the internal PHY, taken from the vendor firmware.
 * Without it, the link comes up but the port does not pass any packets.
 */
static int rtl9601d_phy_patch(struct rtl960x_dsa *priv)
{
	u16 sts;
	u32 id;
	int ret;

	ret = regmap_write(priv->map, RTL9601D_CHIP_INFO,
			   RTL9601D_CHIP_INFO_EN);
	if (ret)
		return ret;
	ret = regmap_read(priv->map, RTL9601D_CHIP_INFO, &id);
	if (ret)
		return ret;
	ret = regmap_write(priv->map, RTL9601D_CHIP_INFO, 0);
	if (ret)
		return ret;

	if (FIELD_GET(RTL9601D_CHIP_INFO_ID, id) != RTL9601D_CHIP_ID_6485)
		return 0;

	ret = rtl960x_phy_ocp_write(priv, 1, 0xb844, 0xfffb);
	if (ret)
		return ret;

	/* The sequence ends with two dummy reads of the status register */
	ret = rtl960x_phy_ocp_read(priv, 1, 0xb906, &sts);
	if (ret)
		return ret;

	return rtl960x_phy_ocp_read(priv, 1, 0xb906, &sts);
}

static int rtl9601d_meter_setup(struct rtl960x_dsa *priv, unsigned int meter,
				u32 rate)
{
	int ret;

	ret = regmap_write(priv->map, RTL9601D_METER_RATE(meter), rate);
	if (ret)
		return ret;

	return regmap_write(priv->map, RTL9601D_METER_CFG(meter),
			    RTL9601D_METER_CFG_PACKETS |
			    FIELD_PREP(RTL9601D_METER_CFG_BURST,
				       RTL9601D_STORM_BURST));
}

enum rtl9601d_storm_class {
	RTL9601D_STORM_UC,		/* unknown unicast */
	RTL9601D_STORM_MC,
	RTL9601D_STORM_BC,
	RTL9601D_STORM_DHCP,
	RTL9601D_STORM_NUM_CLASSES
};

/*
 * Limit a class of the frames that a port receives to @rate packets/s, or remove
 * the limit if @rate is 0. Each class of a port has a meter of its own, so that
 * a storm does not affect the other ports.
 */
static int rtl9601d_storm_set_rate(struct rtl960x_dsa *priv, int port,
				   enum rtl9601d_storm_class class, u32 rate)
{
	static const struct {
		u32 enable;
		u32 meter;
	} regs[RTL9601D_STORM_NUM_CLASSES] = {
		{ RTL9601D_STORM_UC_EN, RTL9601D_STORM_UC_METER },
		{ RTL9601D_STORM_MC_EN, RTL9601D_STORM_MC_METER },
		{ RTL9601D_STORM_BC_EN, RTL9601D_STORM_BC_METER },
		{ RTL9601D_STORM_DHCP_EN, RTL9601D_STORM_DHCP_METER },
	};
	unsigned int shift = RTL9601D_STORM_METER_SHIFT(port);
	unsigned int meter = RTL9601D_STORM_FIRST_METER +
			     class * RTL9601D_NUM_USER_PORTS + port;
	int ret;

	if (!rate)
		return regmap_clear_bits(priv->map, regs[class].enable, BIT(port));

	ret = rtl9601d_meter_setup(priv, meter,
				   min(rate, RTL9601D_METER_RATE_MAX));
	if (ret)
		return ret;

	ret = regmap_update_bits(priv->map, regs[class].meter, 0xf << shift,
				 meter << shift);
	if (ret)
		return ret;

	return regmap_set_bits(priv->map, regs[class].enable, BIT(port));
}

/* All ports share the limit. The frames of the CPU port also have a tag. */
static int rtl9601d_set_max_len(struct rtl960x_dsa *priv, int port, u32 len)
{
	if (!dsa_is_cpu_port(priv->ds, port))
		return 0;

	return regmap_write(priv->map, RTL9601D_MAX_LEN_CFG1,
			    min_t(u32, len + RTL9601D_CPU_TAG_LEN,
				  RTL960X_MAX_PACKET_LENGTH));
}

static int rtl9601d_storm_setup(struct rtl960x_dsa *priv)
{
	struct dsa_port *dp;
	int ret;

	ret = regmap_write(priv->map, RTL9601D_METER_TICK,
			   RTL9601D_METER_TICK_VAL);
	if (ret)
		return ret;

	dsa_switch_for_each_user_port(dp, priv->ds) {
		ret = rtl9601d_storm_set_rate(priv, dp->index,
					      RTL9601D_STORM_BC,
					      RTL9601D_STORM_RATE);
		if (ret)
			return ret;

		ret = rtl9601d_storm_set_rate(priv, dp->index,
					      RTL9601D_STORM_DHCP,
					      RTL9601D_STORM_RATE);
		if (ret)
			return ret;
	}

	return 0;
}

/*
 * Apply the storm limits of the OLT. They are in byte/s, but the meters only
 * count packets here, so take all of them for the shortest ones.
 */
static int rtl9601d_storm_set_limits(struct rtl960x_dsa *priv, int port,
				     const struct rtl960x_port_limits *limits)
{
	int ret;

	ret = rtl9601d_storm_set_rate(priv, port, RTL9601D_STORM_UC,
				      DIV_ROUND_UP(limits->flood_rate, RTL9601D_STORM_FRAME_LEN));
	if (ret)
		return ret;

	ret = rtl9601d_storm_set_rate(priv, port, RTL9601D_STORM_MC,
				      DIV_ROUND_UP(limits->multicast_rate, RTL9601D_STORM_FRAME_LEN));
	if (ret)
		return ret;

	return rtl9601d_storm_set_rate(priv, port, RTL9601D_STORM_BC,
				       DIV_ROUND_UP(limits->broadcast_rate, RTL9601D_STORM_FRAME_LEN) ?:
				       RTL9601D_STORM_RATE);
}

/* Prepare the switch for the PON port, before the PON driver probes. */
static int rtl9601d_pon_setup(struct rtl960x_dsa *priv)
{
	const u8 ports[] = { priv->soc->pon_port, priv->soc->cpu_port };
	int i, ret;

	/* An OMCI message is shorter than an Ethernet frame */
	for (i = 0; i < ARRAY_SIZE(ports); i++) {
		ret = regmap_set_bits(priv->map, RTL9601D_P_MISC(ports[i]),
				      RTL9601D_P_MISC_RX_SHORT);
		if (ret)
			return ret;
	}

	/* The vendor firmware sets this. It affects the trap of OMCI messages. */
	ret = regmap_set_bits(priv->map, RTL9601D_UNHIOL_CFG,
			      RTL9601D_UNHIOL_CFG_IPG_COMP);
	if (ret)
		return ret;

	/* Without a rule, a frame has no GEM port it could be sent to */
	return regmap_update_bits(priv->map, RTL9601D_CF_CFG,
				  RTL9601D_CF_CFG_PON |
				  RTL9601D_CF_CFG_NO_MATCH,
				  RTL9601D_CF_CFG_PON |
				  FIELD_PREP(RTL9601D_CF_CFG_NO_MATCH,
					     RTL9601D_CF_CFG_NO_MATCH_NOT_PON));
}

/* Convert a rate in byte/s to the unit of the registers. 0 is no limit. */
static u32 rtl9601d_rate(u32 rate)
{
	if (!rate)
		return RTL9601D_RATE_NONE;

	return clamp(rate / RTL9601D_RATE_UNIT, 1, RTL9601D_RATE_NONE);
}

/**
 * rtl9601d_port_set_limits() - limit what a subscriber may use of a port
 * @ds: DSA switch instance
 * @port: port index
 * @limits: the limits, which replace the earlier ones
 *
 * Context: Can sleep.
 * Return: 0 on success, or a negative error code on failure.
 */
int rtl9601d_port_set_limits(struct dsa_switch *ds, int port,
			     const struct rtl960x_port_limits *limits)
{
	struct rtl960x_dsa *priv = ds->priv;
	u32 tx = rtl9601d_rate(limits->tx_rate);
	int ret;

	ret = regmap_update_bits(priv->map, RTL9601D_RX_RATE(port),
				 RTL9601D_RX_RATE_MASK,
				 FIELD_PREP(RTL9601D_RX_RATE_MASK,
					    rtl9601d_rate(limits->rx_rate)));
	if (ret)
		return ret;

	ret = regmap_update_bits(priv->map, RTL9601D_TX_RATE(port),
				 RTL9601D_TX_RATE_MASK,
				 FIELD_PREP(RTL9601D_TX_RATE_MASK, tx));
	if (ret)
		return ret;

	/* The SerDes has a limit of its own, in steps twice as large */
	if (rtl960x_is_sds_port(priv, port)) {
		tx = limits->tx_rate ? max(tx / 2, 1) : U32_MAX;
		ret = regmap_update_bits(priv->map, RTL9601D_SDS_LINE_RATE,
					 RTL9601D_SDS_LINE_RATE_LIMIT,
					 min(tx, RTL9601D_SDS_LINE_RATE_LIMIT_NONE));
		if (ret)
			return ret;
	}

	ret = rtl9601d_storm_set_limits(priv, port, limits);
	if (ret)
		return ret;

	priv->max_addresses[port] = limits->addresses;

	return rtl960x_port_set_learning(priv, port,
					 dsa_to_port(ds, port)->learning);
}
EXPORT_SYMBOL_GPL(rtl9601d_port_set_limits);

static int rtl9601d_setup(struct rtl960x_dsa *priv)
{
	int port, ret;

	for (port = 0; port < priv->ds->num_ports; port++) {
		ret = regmap_write(priv->map, RTL9601D_ACCEPT_MAX_LEN_SEL(port),
				   RTL9601D_ACCEPT_MAX_LEN_CFG1);
		if (ret)
			return ret;
	}

	/* DSA only reports the MTU of the CPU port when it changes */
	ret = rtl9601d_set_max_len(priv, priv->soc->cpu_port,
				   ETH_DATA_LEN + RTL960X_FRAME_OVERHEAD);
	if (ret)
		return ret;

	ret = rtl9601d_storm_setup(priv);
	if (ret)
		return ret;

	ret = rtl9601d_pon_setup(priv);
	if (ret)
		return ret;

	return rtl9601d_phy_patch(priv);
}

static int rtl9601d_cpu_tag_enable(struct rtl960x_dsa *priv, int port)
{
	return regmap_set_bits(priv->map, RTL9601D_CPU_TAG_CTRL,
			       RTL9601D_CPU_TAG_AWARE | RTL9601D_CPU_TAG_INSERT);
}

/*
 * The port masks of the isolation and VLAN entries are followed by the mask of
 * the extension ports, which are behind the CPU port. The first one is the CPU
 * itself. The switch drops the frames for the CPU when it is not a member of
 * their VLAN.
 */
static const struct rtl960x_soc_data rtl9601d_soc_data = {
	.num_ports = 4,
	.num_phys = 2,
	.num_msti = 2,
	.cpu_port = 3,
	.tag_protocol = DSA_TAG_PROTO_RTL8_4AP_9601D,
	.l2_table = RTL9601D_TBL_L2_UC,
	.vlan_table = RTL9601D_TBL_VLAN,
	.regs = {
		.force_p_ablty = 0x180,
		.ablty_force_mode = 0x1b4,
		.wrap_gphy_misc = 0x110,
		.l2_flush_ctrl = 0x17024,
		.l2_flush_en = 0x17028,
		.msti_ctrl = 0x1702c,
		.bcast_flood = 0x1c020,
		.mcast_flood = 0x1c024,
		.mcast_unknown_cfg = 0x1c01c,
		.mcast_unknown_ip4 = 0x1c014,
		.ucast_flood = 0x1c028,
		.stat_port_reset = 0x34010,
		.stat_reset = 0x34014,
		.stat_reset_config = 0x34018,
	},
	.ablty_force_all = 0xfff,
	.mib_rx_offset = 0x200,
	.isolation = { 0x27000, 11 },
	.isolation_cpu_ext = BIT(4),
	.learn_limit = { 0x17008, 11 },
	.learn_over = { 0x1c00c, 2 },
	.l2 = {
		.vid = { 48, 12 },
		.fid = { 60, 1 },
		.is_static = { 62, 1 },
		.ivl = { 63, 1 },
		.port = { 65, 2 },
		.age = { 67, 3 },
		.member = { 66, 4 },
		.member_cpu_ext = { 70, 1 },
		.valid = { 77, 1 },
	},
	.vlan = {
		.member = GENMASK(3, 0),
		.untag = GENMASK(7, 4),
		.fid = BIT(8),
		.ivl = BIT(10),
		.cpu_ext = BIT(11),
	},
	.setup = rtl9601d_setup,
	.cpu_tag_enable = rtl9601d_cpu_tag_enable,
	.set_max_len = rtl9601d_set_max_len,
	.phylink_get_caps = rtl9601d_phylink_get_caps,
	.sds_pcs_ops = &rtl9601d_pcs_ops,
	.sds_port = 0,
	.pon_port = 2,
	.has_loop_detect = true,
};

static const struct of_device_id rtl960x_dsa_of_match[] = {
	{ .compatible = "realtek,rtl9601d-switch", .data = &rtl9601d_soc_data },
	{ .compatible = "realtek,rtl9607c-switch", .data = &rtl9607c_soc_data },
	{ /* sentinel */ }
};
MODULE_DEVICE_TABLE(of, rtl960x_dsa_of_match);

static struct platform_driver rtl960x_dsa_driver = {
	.probe = rtl960x_dsa_probe,
	.remove = rtl960x_dsa_remove,
	.shutdown = rtl960x_dsa_shutdown,
	.driver = {
		.name = "rtl960x-switch",
		.of_match_table = rtl960x_dsa_of_match,
	},
};
module_platform_driver(rtl960x_dsa_driver);

MODULE_DESCRIPTION("Realtek RTL9607C family and RTL9601D DSA switch driver");
MODULE_AUTHOR("Taiga Ogawa");
MODULE_LICENSE("GPL");
