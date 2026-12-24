// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Copyright (C) AK Sharma <maskachoska@yahoo.com> (github.com/AKoo7)
 *
 * Taken from https://github.com/AKoo7/openwrt/tree/aot5221zy.
 *
 * DSA switch for the Cortina NI on the Realtek RTL9607DQ: exposes the LAN
 * jacks as DSA user ports behind the conduit netdev.
 *
 * The port is carried out of band: on RX in HEADER_A.lspid of the DMA
 * header, on TX in DESC1_DEST of the DMA descriptor. The driver turns it into
 * a 2-byte software tag (tail tag on RX, prefix on TX) that tag_cortina
 * strips. The switch forwards known unicast between the ports of a bridge;
 * lookup misses and frames to our own MAC are trapped to the CPU, never
 * flooded, so received frames carry no offload_fwd_mark and the bridge floods
 * them in software.
 *
 * The NI probe already brings up the GPHYs, per-port MACs and ARB map, so
 * .setup and most phylink MAC ops have little to do.
 */

#include <linux/kernel.h>
#include <linux/netdevice.h>
#include <linux/bitfield.h>
#include <linux/delay.h>
#include <linux/if_bridge.h>
#include <linux/if_vlan.h>
#include <linux/mdio.h>
#include <linux/phy.h>
#include <linux/phylink.h>
#include <linux/platform_device.h>
#include <linux/regmap.h>
#include <net/dsa.h>
#include <net/pkt_cls.h>

#include "cortina-ni.h"
#include "cortina-ni-regs.h"

static enum dsa_tag_protocol
cortina_dsa_get_tag_protocol(struct dsa_switch *ds, int port,
			     enum dsa_tag_protocol mprot)
{
	return DSA_TAG_PROTO_CORTINA;
}

static int cortina_dsa_setup(struct dsa_switch *ds)
{
	struct cortina_ni *ni = ds->priv;
	unsigned int port, i;

	/* Deassert NI-MCE RAM reset (clear only, never pulse) before MCE writes. */
	if (ni->glb)
		regmap_clear_bits(ni->glb, CA_NI_GLB_BLOCK_RESET_EXT,
				  CA_NI_GLB_BLOCK_RESET_EXT_MCE);

	mutex_lock(&ni->l2_lock);
	for (port = 0; port < CA_NI_DSA_USER_PORTS; port++)
		cortina_ni_mc_fib_set(ni, port, port);
	cortina_ni_mc_fib_set(ni, CA_NI_DSA_CPU_PORT, CA_NI_RX_CPU_LDPID);
	for (i = 0; i < CA_NI_MC_DSA_GROUPS; i++)
		cortina_ni_mce_set(ni, CA_NI_MC_DSA_BASE + i, 0);
	for (i = 0; i < CA_NI_L2FE_VLAN_FIB_MAX; i++)
		cortina_ni_vlan_fib_set(ni, i, 0, 0);
	for (i = 0; i < VLAN_N_VID; i++)
		cortina_ni_vlan_idx_set(ni, i, 0, false);
	for (i = 0; i < CA_NI_MIRE_SESSIONS; i++)
		writel(0, ni->win[CA_NI_WIN_NI] + CA_NI_L2FE_MIRE_RULE(i));
	mutex_unlock(&ni->l2_lock);
	return 0;
}

static void cortina_ni_rmw(void __iomem *reg, u32 clr, u32 set)
{
	writel((readl(reg) & ~clr) | set, reg);
}

/*
 * Port 4 SerDes lane setup: the 2.5G
 * lane block sits at +0x1400.  The PHY rate-matches the slower copper speeds
 * with pause frames, so the lane always runs at 2.5G.
 */
static void cortina_ni_sgmii_lane(void __iomem *lp)
{
	cortina_ni_rmw(lp + CA_NI_SGMII_LANE_2G5 + 0x04, GENMASK(5, 0), 0x10);
	cortina_ni_rmw(lp + CA_NI_SGMII_LANE_2G5 + 0x0c, GENMASK(5, 1), 0x38);
	cortina_ni_rmw(lp + CA_NI_SGMII_LANE_2G5 + 0x18, 0, 0x1f);
	cortina_ni_rmw(lp + CA_NI_SGMII_LANE_2G5 + 0x28, 0, 0x7000);
	writel(0x34aa, lp + CA_NI_SGMII_LANE_2G5 + 0x40);
	writel(0x88aa, lp + CA_NI_SGMII_LANE_2G5 + 0x44);
	writel(0x53, lp + CA_NI_SGMII_LANE_2G5 + 0x48);
	writel(0x8008, lp + CA_NI_SGMII_LANE_2G5 + 0x7c);
	cortina_ni_rmw(lp + CA_NI_SGMII_LANE_2G5 + 0x4c, GENMASK(15, 12), 0);
}

static void cortina_ni_sds_up(struct cortina_ni *ni)
{
	void __iomem *lp = ni->win[CA_NI_WIN_SGMII_PCS];

	/* resetting a running lane would drop the SerDes link of the PHY */
	if (ni->sds_up)
		return;
	ni->sds_up = true;

	regmap_clear_bits(ni->glb, CA_NI_GLB_PHY_CONTROL,
			  CA_NI_GLB_PHY_CONTROL_SDS_MODE);
	regmap_set_bits(ni->glb, CA_NI_GLB_DPHY_RESET, CA_NI_GLB_DPHY_RESET_SDS);
	udelay(10);
	regmap_clear_bits(ni->glb, CA_NI_GLB_DPHY_RESET, CA_NI_GLB_DPHY_RESET_SDS);
	udelay(10);

	cortina_ni_sgmii_lane(lp);
	regmap_set_bits(ni->glb, CA_NI_GLB_PHY_CONTROL,
			CA_NI_GLB_PHY_CONTROL_HSGMII);
	regmap_update_bits(ni->glb, CA_NI_GLB_SGMII_PCS_CONTROL,
			   (u32)~CA_NI_PCS_KEEP, CA_NI_PCS_HSGMII);

	/*
	 * The PCS reset above restores the default AN word. phylink runs the
	 * PHY with in-band AN off, so the PCS must not wait for AN words.
	 */
	writel(CA_NI_SGMII_LP_INBAND_DISABLE, lp + CA_NI_SGMII_LP_AUTONEG);
}

static struct cortina_ni *pcs_to_ni(struct phylink_pcs *pcs)
{
	return container_of(pcs, struct cortina_ni, sgmii_pcs);
}

/*
 * The SerDes runs 2500BASE-X with in-band signalling off; the PHY reports
 * the link, so phylink never asks the PCS for its state. No PCS status
 * register is known.
 */
static unsigned int cortina_pcs_inband_caps(struct phylink_pcs *pcs,
					    phy_interface_t interface)
{
	return LINK_INBAND_DISABLE;
}

static void cortina_pcs_get_state(struct phylink_pcs *pcs,
				  unsigned int neg_mode,
				  struct phylink_link_state *state)
{
	state->link = false;
}

static int cortina_pcs_config(struct phylink_pcs *pcs, unsigned int neg_mode,
			      phy_interface_t interface,
			      const unsigned long *advertising,
			      bool permit_pause_to_mac)
{
	/* the PHY waits for its SerDes partner as soon as it starts */
	cortina_ni_sds_up(pcs_to_ni(pcs));
	return 0;
}

static const struct phylink_pcs_ops cortina_pcs_ops = {
	.pcs_inband_caps	= cortina_pcs_inband_caps,
	.pcs_get_state		= cortina_pcs_get_state,
	.pcs_config		= cortina_pcs_config,
};

static void cortina_dsa_phylink_get_caps(struct dsa_switch *ds, int port,
					 struct phylink_config *config)
{
	config->mac_capabilities = MAC_SYM_PAUSE | MAC_ASYM_PAUSE |
				   MAC_10 | MAC_100 | MAC_1000FD;

	/*
	 * The 2.5G jack: an external PHY behind a SerDes that always runs at
	 * 2500BASE-X; the PHY rate-matches the slower copper speeds.
	 */
	if (port == CA_NI_SGMII_PORT) {
		config->mac_capabilities |= MAC_2500FD;
		__set_bit(PHY_INTERFACE_MODE_2500BASEX,
			  config->supported_interfaces);
		return;
	}

	/*
	 * The other jacks are internal GPHYs and the CPU port is an internal
	 * MAC. GMII must also be advertised or phylib's default interface makes
	 * phylink reject the internal PHYs.
	 */
	__set_bit(PHY_INTERFACE_MODE_INTERNAL, config->supported_interfaces);
	__set_bit(PHY_INTERFACE_MODE_GMII, config->supported_interfaces);
}

/*
 * Per-port MAC MIB counters, read through the indirect ACCESS/DATA pair; ~0
 * means the access never completed.
 */
static const struct {
	char	name[ETH_GSTRING_LEN];
	bool	tx;
	u32	id;
} cortina_dsa_mib[] = {
	{ "rx_unicast",		false,	CA_NI_MIB_RX_UC_PKT },
	{ "rx_multicast",	false,	CA_NI_MIB_RX_MC_PKT },
	{ "rx_broadcast",	false,	CA_NI_MIB_RX_BC_PKT },
	{ "tx_unicast",		true,	CA_NI_MIB_TX_UC_PKT },
	{ "tx_multicast",	true,	CA_NI_MIB_TX_MC_PKT },
	{ "tx_broadcast",	true,	CA_NI_MIB_TX_BC_PKT },
	{ "tx_frames_65_127",	true,	CA_NI_MIB_TX_FRM65_127 },
};

static void cortina_dsa_get_strings(struct dsa_switch *ds, int port,
				    u32 stringset, u8 *data)
{
	int i;

	if (stringset != ETH_SS_STATS)
		return;
	for (i = 0; i < ARRAY_SIZE(cortina_dsa_mib); i++)
		ethtool_puts(&data, cortina_dsa_mib[i].name);
}

static int cortina_dsa_get_sset_count(struct dsa_switch *ds, int port, int sset)
{
	return sset == ETH_SS_STATS ? ARRAY_SIZE(cortina_dsa_mib) : 0;
}

static void cortina_dsa_get_ethtool_stats(struct dsa_switch *ds, int port,
					  u64 *data)
{
	struct cortina_ni *ni = ds->priv;
	int i;

	for (i = 0; i < ARRAY_SIZE(cortina_dsa_mib); i++)
		data[i] = cortina_dsa_mib[i].tx ?
			  cortina_ni_tx_mib_read(ni, port, cortina_dsa_mib[i].id) :
			  cortina_ni_rx_mib_read(ni, port, cortina_dsa_mib[i].id);
}

/*
 * The MACs accept frames up to CA_NI_HV_PKT_LEN_MAX_VAL, set once at probe,
 * so there is nothing to program per port: the TX descriptor is the limit.
 */
static int cortina_dsa_port_change_mtu(struct dsa_switch *ds, int port,
				       int new_mtu)
{
	return 0;
}

static int cortina_dsa_port_max_mtu(struct dsa_switch *ds, int port)
{
	return CA_NI_MAX_MTU;
}

static int cortina_dsa_vlan_find(struct cortina_ni *ni, u16 vid, int *free)
{
	int i;

	*free = -1;
	for (i = 0; i < CA_NI_L2FE_VLAN_FIB_MAX; i++) {
		if (!ni->vlans[i].active) {
			if (*free < 0)
				*free = i;
			continue;
		}
		if (ni->vlans[i].vid == vid)
			return i;
	}
	return -1;
}

/* the entry of @vid, taking a free one if it has none; -ENOSPC when full */
static int cortina_dsa_vlan_get(struct cortina_ni *ni, u16 vid)
{
	int slot, free_slot;

	slot = cortina_dsa_vlan_find(ni, vid, &free_slot);
	if (slot >= 0)
		return slot;
	if (free_slot < 0)
		return -ENOSPC;

	ni->vlans[free_slot].active = true;
	ni->vlans[free_slot].vid = vid;
	ni->vlans[free_slot].member_mask = 0;
	ni->vlans[free_slot].untag_mask = 0;
	ni->vlans[free_slot].wan_mask = 0;
	return free_slot;
}

/* write an entry to the VLAN engine, or free it when no port uses it */
static void cortina_dsa_vlan_sync(struct cortina_ni *ni, int slot)
{
	u16 vid = ni->vlans[slot].vid;
	u8 wan = ni->vlans[slot].wan_mask;
	u16 ports = ni->vlans[slot].member_mask | wan;

	if (!ports) {
		cortina_ni_vlan_idx_set(ni, vid, 0, false);
		cortina_ni_vlan_fib_set(ni, slot, 0, 0);
		ni->vlans[slot].active = false;
		return;
	}
	if (wan)
		ports |= BIT(CA_NI_LSPID_PON);
	cortina_ni_vlan_fib_set(ni, slot, ports | CA_NI_L2FE_VLAN_CPU_MEM_BM,
				ni->vlans[slot].untag_mask | wan);
	cortina_ni_vlan_idx_set(ni, vid, slot, true);
}

/* LAN ports in the bridge of @dev; a VLAN-filtering bridge does its own tags */
static u8 cortina_dsa_bridge_ports(struct dsa_switch *ds,
				   struct net_device *dev)
{
	struct net_device *br = netdev_master_upper_dev_get_rcu(dev);
	struct cortina_ni *ni = ds->priv;
	struct dsa_port *dp;
	u8 mask = 0;

	if (!br || !netif_is_bridge_master(br))
		return 0;
	dsa_switch_for_each_user_port(dp, ds)
		if (dsa_port_bridge_dev_get(dp) == br)
			mask |= BIT(dp->index);
	return mask & ~ni->vlan_aware;
}

/*
 * The L2FE sends a downstream frame for a known LAN host straight to its port,
 * past the CPU and with the PON tag still on. While a VLAN device on the PON
 * WAN is in a bridge, the LAN ports of that bridge take the tag off on egress.
 */
static void cortina_dsa_update_wan_vlans(struct dsa_switch *ds)
{
	struct cortina_ni *ni = ds->priv;
	struct net_device *wan, *upper;
	struct list_head *iter;
	u8 mask, old, untag = 0;
	int i, slot;

	mutex_lock(&ni->l2_lock);
	for (i = 0; i < CA_NI_L2FE_VLAN_FIB_MAX; i++)
		ni->vlans[i].wan_mask = 0;

	rcu_read_lock();
	wan = cortina_ni_pon_wan_ndev_get();
	if (wan) {
		netdev_for_each_upper_dev_rcu(wan, upper, iter) {
			if (!is_vlan_dev(upper) ||
			    vlan_dev_vlan_proto(upper) != htons(ETH_P_8021Q))
				continue;
			mask = cortina_dsa_bridge_ports(ds, upper);
			if (!mask)
				continue;
			slot = cortina_dsa_vlan_get(ni, vlan_dev_vlan_id(upper));
			if (slot < 0) {
				dev_warn(ds->dev, "no VLAN entry left for %s\n",
					 upper->name);
				continue;
			}
			ni->vlans[slot].wan_mask = mask;
			untag |= mask;
		}
	}
	rcu_read_unlock();

	for (i = 0; i < CA_NI_L2FE_VLAN_FIB_MAX; i++)
		if (ni->vlans[i].active)
			cortina_dsa_vlan_sync(ni, i);

	old = ni->wan_untag;
	ni->wan_untag = untag;
	for (i = 0; i < CA_NI_LAN_PORT_COUNT; i++)
		if ((old ^ untag) & BIT(i))
			cortina_ni_l2fe_port_vlan_apply_locked(ni, i);
	mutex_unlock(&ni->l2_lock);
}

/*
 * Hardware forwarding between LAN ports follows the software bridge: a port
 * forwards only to the other ports of its bridge, and only while both are in
 * the forwarding state and agree on VLAN-filtering mode.  Everything else
 * (standalone ports, other bridges, blocked ports, lookup misses) reaches the
 * CPU and is bridged in software.
 */
static void cortina_dsa_update_fwd(struct dsa_switch *ds)
{
	struct cortina_ni *ni = ds->priv;
	struct dsa_port *dp, *other;

	mutex_lock(&ni->l2_lock);
	dsa_switch_for_each_user_port(dp, ds) {
		u8 mask = 0;

		if (dp->bridge && (ni->stp_fwd & BIT(dp->index)))
			dsa_switch_for_each_user_port(other, ds)
				if (other != dp &&
				    dsa_port_bridge_same(dp, other) &&
				    (ni->stp_fwd & BIT(other->index)) &&
				    !!(ni->vlan_aware & BIT(dp->index)) ==
				    !!(ni->vlan_aware & BIT(other->index)))
					mask |= BIT(other->index);
		ni->lan_fwd[dp->index] = mask;
		cortina_ni_l2fe_mmshp_set_locked(ni, dp->index);
	}
	mutex_unlock(&ni->l2_lock);

	cortina_dsa_update_wan_vlans(ds);
}

static int cortina_dsa_port_bridge_join(struct dsa_switch *ds, int port,
					struct dsa_bridge bridge,
					bool *tx_fwd_offload,
					struct netlink_ext_ack *extack)
{
	cortina_dsa_update_fwd(ds);
	return 0;
}

static void cortina_dsa_port_bridge_leave(struct dsa_switch *ds, int port,
					  struct dsa_bridge bridge)
{
	cortina_dsa_update_fwd(ds);
}

static void cortina_dsa_port_stp_state_set(struct dsa_switch *ds, int port,
					   u8 state)
{
	struct cortina_ni *ni = ds->priv;

	if (state == BR_STATE_FORWARDING)
		ni->stp_fwd |= BIT(port);
	else
		ni->stp_fwd &= ~BIT(port);
	cortina_dsa_update_fwd(ds);
}

static int cortina_dsa_port_vlan_filtering(struct dsa_switch *ds, int port,
					   bool vlan_filtering,
					   struct netlink_ext_ack *extack)
{
	struct cortina_ni *ni = ds->priv;

	mutex_lock(&ni->l2_lock);
	if (vlan_filtering)
		ni->vlan_aware |= BIT(port);
	else
		ni->vlan_aware &= ~BIT(port);
	cortina_ni_l2fe_port_vlan_apply_locked(ni, port);
	mutex_unlock(&ni->l2_lock);

	cortina_dsa_update_fwd(ds);
	return 0;
}

static int cortina_dsa_port_vlan_add(struct dsa_switch *ds, int port,
				     const struct switchdev_obj_port_vlan *vlan,
				     struct netlink_ext_ack *extack)
{
	struct cortina_ni *ni = ds->priv;
	int slot;

	if (port >= CA_NI_DSA_USER_PORTS)
		return 0;
	if (!vlan->vid || vlan->vid >= VLAN_N_VID)
		return -EINVAL;

	mutex_lock(&ni->l2_lock);
	slot = cortina_dsa_vlan_get(ni, vlan->vid);
	if (slot < 0) {
		mutex_unlock(&ni->l2_lock);
		return slot;
	}

	ni->vlans[slot].member_mask |= BIT(port);
	if (vlan->flags & BRIDGE_VLAN_INFO_UNTAGGED)
		ni->vlans[slot].untag_mask |= BIT(port);
	else
		ni->vlans[slot].untag_mask &= ~BIT(port);

	if (vlan->flags & BRIDGE_VLAN_INFO_PVID)
		ni->pvid[port] = vlan->vid;
	else if (ni->pvid[port] == vlan->vid)
		ni->pvid[port] = 0;

	cortina_dsa_vlan_sync(ni, slot);
	cortina_ni_l2fe_port_vlan_apply_locked(ni, port);
	mutex_unlock(&ni->l2_lock);
	return 0;
}

static int cortina_dsa_port_vlan_del(struct dsa_switch *ds, int port,
				     const struct switchdev_obj_port_vlan *vlan)
{
	struct cortina_ni *ni = ds->priv;
	int slot, free_slot;

	if (port >= CA_NI_DSA_USER_PORTS)
		return 0;

	mutex_lock(&ni->l2_lock);
	slot = cortina_dsa_vlan_find(ni, vlan->vid, &free_slot);
	if (slot < 0) {
		mutex_unlock(&ni->l2_lock);
		return 0;
	}

	ni->vlans[slot].member_mask &= ~BIT(port);
	ni->vlans[slot].untag_mask &= ~BIT(port);
	if (ni->pvid[port] == vlan->vid) {
		ni->pvid[port] = 0;
		cortina_ni_l2fe_port_vlan_apply_locked(ni, port);
	}

	cortina_dsa_vlan_sync(ni, slot);
	mutex_unlock(&ni->l2_lock);
	return 0;
}

/*
 * Static entries on user ports are programmed in SVL mode (L2FE FDB uses
 * key_vid = 0 so entries remain shared with L3FE/PPE/Wi-Fi). Entries on the
 * CPU port are not needed (lookup misses and the own MAC already reach CPU).
 */
static int cortina_dsa_port_fdb_add(struct dsa_switch *ds, int port,
				    const unsigned char *addr, u16 vid,
				    struct dsa_db db)
{
	struct cortina_ni *ni = ds->priv;
	int ret;

	if (dsa_is_cpu_port(ds, port))
		return 0;
	if (vid && !(ni->vlan_aware & BIT(port)))
		return 0;

	mutex_lock(&ni->l2_lock);
	ret = cortina_ni_l2fe_fdb_replace(ni->win[CA_NI_WIN_NI], addr, port);
	mutex_unlock(&ni->l2_lock);
	return ret;
}

static int cortina_dsa_port_fdb_del(struct dsa_switch *ds, int port,
				    const unsigned char *addr, u16 vid,
				    struct dsa_db db)
{
	struct cortina_ni *ni = ds->priv;
	void __iomem *base = ni->win[CA_NI_WIN_NI];
	u32 lpid = 0;
	int ret = 0;

	if (dsa_is_cpu_port(ds, port))
		return 0;
	if (vid && !(ni->vlan_aware & BIT(port)))
		return 0;

	mutex_lock(&ni->l2_lock);
	if (cortina_ni_l2fe_fdb_lookup_idx(base, addr, &lpid) >= 0 &&
	    lpid == port)
		ret = cortina_ni_l2fe_fdb_del(base, addr);
	mutex_unlock(&ni->l2_lock);
	return ret;
}

static int cortina_dsa_mdb_find(struct cortina_ni *ni, const u8 *mac, int *free)
{
	int i;

	*free = -1;
	for (i = 0; i < CA_NI_MC_DSA_GROUPS; i++) {
		if (!ni->mdb[i].active) {
			if (*free < 0)
				*free = i;
			continue;
		}
		if (ether_addr_equal(ni->mdb[i].mac, mac))
			return i;
	}
	return -1;
}

static int cortina_dsa_port_mdb_add(struct dsa_switch *ds, int port,
				    const struct switchdev_obj_port_mdb *mdb,
				    struct dsa_db db)
{
	struct cortina_ni *ni = ds->priv;
	u8 mask, old_mask;
	u16 mcgid;
	int slot, free_slot, ret = 0;
	bool was_active;

	if (port >= CA_NI_DSA_NUM_PORTS || mdb->vid ||
	    !is_multicast_ether_addr(mdb->addr))
		return 0;

	mutex_lock(&ni->l2_lock);
	slot = cortina_dsa_mdb_find(ni, mdb->addr, &free_slot);
	if (slot < 0) {
		if (free_slot < 0) {
			mutex_unlock(&ni->l2_lock);
			return -ENOSPC;
		}
		slot = free_slot;
		was_active = false;
		old_mask = 0;
	} else {
		was_active = true;
		old_mask = ni->mdb[slot].port_mask;
	}

	mask = old_mask | BIT(port);
	mcgid = CA_NI_MC_DSA_BASE + slot;

	cortina_ni_mce_set(ni, mcgid, mask);
	ret = cortina_ni_l2fe_fdb_mc_replace(ni->win[CA_NI_WIN_NI], mdb->addr,
					     mcgid);
	if (ret) {
		if (!was_active)
			cortina_ni_mce_set(ni, mcgid, 0);
		mutex_unlock(&ni->l2_lock);
		return ret;
	}

	spin_lock(&ni->mdb_lock);
	if (!was_active) {
		ether_addr_copy(ni->mdb[slot].mac, mdb->addr);
		ni->mdb[slot].active = true;
		ni->mdb_count++;
	}
	ni->mdb[slot].port_mask = mask;
	spin_unlock(&ni->mdb_lock);

	mutex_unlock(&ni->l2_lock);
	cortina_ppe_mcast_mdb_update(ni->ppe, mdb->addr, mask);
	return 0;
}

static int cortina_dsa_port_mdb_del(struct dsa_switch *ds, int port,
				    const struct switchdev_obj_port_mdb *mdb,
				    struct dsa_db db)
{
	struct cortina_ni *ni = ds->priv;
	void __iomem *base = ni->win[CA_NI_WIN_NI];
	u8 mask;
	u16 mcgid;
	int slot, free_slot, ret = 0;

	if (port >= CA_NI_DSA_NUM_PORTS || mdb->vid)
		return 0;

	mutex_lock(&ni->l2_lock);
	slot = cortina_dsa_mdb_find(ni, mdb->addr, &free_slot);
	if (slot < 0) {
		mutex_unlock(&ni->l2_lock);
		return 0;
	}

	mask = ni->mdb[slot].port_mask & ~BIT(port);
	mcgid = CA_NI_MC_DSA_BASE + slot;

	if (!mask) {
		ret = cortina_ni_l2fe_fdb_del(base, mdb->addr);
		cortina_ni_mce_set(ni, mcgid, 0);
		spin_lock(&ni->mdb_lock);
		ni->mdb[slot].port_mask = 0;
		ni->mdb[slot].active = false;
		ni->mdb_count--;
		spin_unlock(&ni->mdb_lock);
	} else {
		cortina_ni_mce_set(ni, mcgid, mask);
		spin_lock(&ni->mdb_lock);
		ni->mdb[slot].port_mask = mask;
		spin_unlock(&ni->mdb_lock);
	}
	mutex_unlock(&ni->l2_lock);
	cortina_ppe_mcast_mdb_update(ni->ppe, mdb->addr, mask);
	return ret;
}

/* Delete the dynamic entries learned on @port. */
static void cortina_dsa_port_fast_age(struct dsa_switch *ds, int port)
{
	struct cortina_ni *ni = ds->priv;
	void __iomem *base = ni->win[CA_NI_WIN_NI];
	u8 mac[ETH_ALEN];
	u32 idx, act;
	u16 vid;
	int ret;

	mutex_lock(&ni->l2_lock);
	for (idx = 0; idx < CA_NI_L2FE_FDB_ENTRIES; idx++) {
		u32 from = idx;

		ret = cortina_ni_l2fe_fdb_scan(base, &idx, mac, &vid, &act);
		if (ret || idx < from)
			break;
		if ((act & CA_NI_L2FE_FDB_VALID) &&
		    !(act & CA_NI_L2FE_FDB_STATIC) &&
		    FIELD_GET(CA_NI_L2FE_FDB_LPID, act) == port)
			cortina_ni_l2fe_fdb_del(base, mac);
	}
	mutex_unlock(&ni->l2_lock);
}

static int cortina_dsa_set_ageing_time(struct dsa_switch *ds,
				       unsigned int msecs)
{
	struct cortina_ni *ni = ds->priv;
	void __iomem *reg = ni->win[CA_NI_WIN_NI] + CA_NI_L2FE_FDB_CTRL_1;
	u32 val;

	mutex_lock(&ni->l2_lock);
	val = readl(reg);
	val &= ~CA_NI_L2FE_FDB_AGE;
	val |= FIELD_PREP(CA_NI_L2FE_FDB_AGE,
			  msecs / CA_NI_L2FE_FDB_AGE_UNIT_MS);
	writel(val, reg);
	mutex_unlock(&ni->l2_lock);
	return 0;
}

static int cortina_dsa_port_fdb_dump(struct dsa_switch *ds, int port,
				     dsa_fdb_dump_cb_t *cb, void *data)
{
	struct cortina_ni *ni = ds->priv;
	void __iomem *base = ni->win[CA_NI_WIN_NI];
	u8 mac[ETH_ALEN];
	u32 idx, act;
	u16 vid;
	int ret;

	ret = 0;
	mutex_lock(&ni->l2_lock);
	for (idx = 0; idx < CA_NI_L2FE_FDB_ENTRIES; idx++) {
		u32 from = idx;

		ret = cortina_ni_l2fe_fdb_scan(base, &idx, mac, &vid, &act);
		if (ret == -ENOENT || (!ret && idx < from)) {
			ret = 0;
			break;
		}
		if (ret)
			break;
		if (!(act & CA_NI_L2FE_FDB_VALID) ||
		    FIELD_GET(CA_NI_L2FE_FDB_LPID, act) != port)
			continue;
		ret = cb(mac, vid, act & CA_NI_L2FE_FDB_STATIC, data);
		if (ret)
			break;
	}
	mutex_unlock(&ni->l2_lock);
	return ret;
}

/*
 * ETS band b uses VOQ bands - 1 - b, so band 0 is the highest VOQ. Strict
 * bands come first in ETS and land on the top VOQs, as the scheduler
 * requires; unused VOQs above the bands stay strict and empty. CPU frames
 * follow the priomap, and PPE-routed flows with FLOW_ACTION_PRIORITY set CoS
 * in the action entry; default switched/routed frames use VOQ 0, the lowest
 * band. NULL restores 8 strict VOQs and cos 0.
 */
static int cortina_dsa_ets_set(struct cortina_ni *ni, int port,
			       const struct tc_ets_qopt_offload_replace_params *p)
{
	void __iomem *base = ni->win[CA_NI_WIN_NI];
	unsigned int band, prio, max_q = 0;
	u32 w[CA_NI_L2TM_VOQS / 4] = {};

	if (port >= CA_NI_DSA_USER_PORTS)
		return -EOPNOTSUPP;
	if (p) {
		if (p->bands > CA_NI_L2TM_VOQS)
			return -EOPNOTSUPP;
		for (band = 0; band < p->bands; band++)
			max_q = max(max_q, p->quanta[band]);
		for (band = 0; band < p->bands; band++) {
			unsigned int voq = p->bands - 1 - band;
			u64 wt;

			if (!p->quanta[band])
				continue;
			wt = DIV_ROUND_UP_ULL((u64)p->quanta[band] *
					      CA_NI_L2TM_ES_WEIGHT_MAX, max_q);
			w[voq / 4] |= wt << CA_NI_L2TM_ES_WEIGHT_SHIFT(voq);
		}
	}

	writel(w[0], base + CA_NI_L2TM_ES_WEIGHT(port, 0));
	writel(w[1], base + CA_NI_L2TM_ES_WEIGHT(port, 4));
	for (prio = 0; prio <= TC_PRIO_MAX; prio++)
		WRITE_ONCE(ni->tx->prio_cos[port][prio],
			   p ? p->bands - 1 - p->priomap[prio] : 0);
	return 0;
}

static int cortina_dsa_port_setup_ets(struct cortina_ni *ni, int port,
				      struct tc_ets_qopt_offload *qopt)
{
	if (qopt->parent != TC_H_ROOT)
		return -EOPNOTSUPP;

	switch (qopt->command) {
	case TC_ETS_REPLACE:
		return cortina_dsa_ets_set(ni, port, &qopt->replace_params);
	case TC_ETS_DESTROY:
		return cortina_dsa_ets_set(ni, port, NULL);
	default:
		return -EOPNOTSUPP;
	}
}

static int cortina_dsa_port_setup_red(struct cortina_ni *ni, int port,
				      struct tc_red_qopt_offload *qopt)
{
	const struct tc_red_qopt_offload_params *p = &qopt->set;

	if (port >= CA_NI_DSA_USER_PORTS || qopt->parent != TC_H_ROOT)
		return -EOPNOTSUPP;

	switch (qopt->command) {
	case TC_RED_REPLACE:
		if (p->is_ecn || p->is_nodrop)
			return -EOPNOTSUPP;
		return cortina_ni_wred_set(ni->win[CA_NI_WIN_NI], false, port,
					   1 + port, p->min, p->max,
					   p->probability);
	case TC_RED_DESTROY:
		return cortina_ni_wred_set(ni->win[CA_NI_WIN_NI], false, port,
					   0, 0, 0, 0);
	default:
		return -EOPNOTSUPP;
	}
}

/* A root TBF caps everything the port sends: switched, PPE-routed, CPU */
static int cortina_dsa_port_setup_tc(struct dsa_switch *ds, int port,
				     enum tc_setup_type type, void *type_data)
{
	struct tc_tbf_qopt_offload *qopt = type_data;
	struct cortina_ni *ni = ds->priv;
	u64 rate = 0;

	if (type == TC_SETUP_QDISC_ETS)
		return cortina_dsa_port_setup_ets(ni, port, type_data);
	if (type == TC_SETUP_QDISC_RED)
		return cortina_dsa_port_setup_red(ni, port, type_data);
	if (type != TC_SETUP_QDISC_TBF || qopt->parent != TC_H_ROOT)
		return -EOPNOTSUPP;

	switch (qopt->command) {
	case TC_TBF_REPLACE:
		rate = qopt->replace_params.rate.rate_bytes_ps;
		fallthrough;
	case TC_TBF_DESTROY:
		return cortina_ni_shaper_set(ni->win[CA_NI_WIN_NI], false, port,
					     rate);
	default:
		return -EOPNOTSUPP;
	}
}

static int cortina_dsa_port_policer_add(struct dsa_switch *ds, int port,
					const struct flow_action_police *pol,
					struct netlink_ext_ack *extack)
{
	struct cortina_ni *ni = ds->priv;

	if (port >= CA_NI_DSA_USER_PORTS)
		return -EOPNOTSUPP;
	if (pol->rate_pkt_ps) {
		NL_SET_ERR_MSG_MOD(extack, "Packet-rate policing not supported");
		return -EOPNOTSUPP;
	}
	return cortina_ni_policer_set(ni->win[CA_NI_WIN_NI], port,
				      pol->rate_bytes_ps,
				      pol->peakrate_bytes_ps, pol->burst);
}

static void cortina_dsa_port_policer_del(struct dsa_switch *ds, int port)
{
	struct cortina_ni *ni = ds->priv;

	if (port < CA_NI_DSA_USER_PORTS)
		cortina_ni_policer_set(ni->win[CA_NI_WIN_NI], port, 0, 0, 0);
}

static int cortina_dsa_port_mirror_add(struct dsa_switch *ds, int port,
				       struct dsa_mall_mirror_tc_entry *mirror,
				       bool ingress,
				       struct netlink_ext_ack *extack)
{
	struct cortina_ni *ni = ds->priv;
	void __iomem *base = ni->win[CA_NI_WIN_NI];
	u32 rule;
	int i, free_slot = -1;

	if (port >= CA_NI_DSA_USER_PORTS ||
	    mirror->to_local_port >= CA_NI_DSA_USER_PORTS)
		return -EOPNOTSUPP;
	if (port == mirror->to_local_port)
		return -EINVAL;

	mutex_lock(&ni->l2_lock);
	for (i = 0; i < CA_NI_MIRE_SESSIONS; i++) {
		if (!ni->mirror[i].active) {
			if (free_slot < 0)
				free_slot = i;
			continue;
		}
		if (ni->mirror[i].src_port == port &&
		    ni->mirror[i].ingress == ingress) {
			mutex_unlock(&ni->l2_lock);
			return -EEXIST;
		}
	}
	if (free_slot < 0) {
		mutex_unlock(&ni->l2_lock);
		NL_SET_ERR_MSG_MOD(extack, "no free mirror session");
		return -ENOSPC;
	}

	rule = FIELD_PREP(CA_NI_L2FE_MIRE_RULE_MODE,
			  ingress ? CA_NI_MIRE_MODE_INGRESS :
				    CA_NI_MIRE_MODE_EGRESS) |
	       (ingress ? FIELD_PREP(CA_NI_L2FE_MIRE_RULE_LSPID, port) :
			  FIELD_PREP(CA_NI_L2FE_MIRE_RULE_LDPID, port));

	writel(FIELD_PREP(CA_NI_L2FE_MIRE_ACT0_LDPID, mirror->to_local_port),
	       base + CA_NI_L2FE_MIRE_ACT0(free_slot));
	writel(ingress ? CA_NI_L2FE_MIRE_ACT1_RX_MIRROR : 0,
	       base + CA_NI_L2FE_MIRE_ACT1(free_slot));
	writel(rule, base + CA_NI_L2FE_MIRE_RULE(free_slot));

	ni->mirror[free_slot].src_port = port;
	ni->mirror[free_slot].to_port = mirror->to_local_port;
	ni->mirror[free_slot].ingress = ingress;
	ni->mirror[free_slot].active = true;
	mutex_unlock(&ni->l2_lock);
	return 0;
}

static void cortina_dsa_port_mirror_del(struct dsa_switch *ds, int port,
					struct dsa_mall_mirror_tc_entry *mirror)
{
	struct cortina_ni *ni = ds->priv;
	void __iomem *base = ni->win[CA_NI_WIN_NI];
	int i;

	mutex_lock(&ni->l2_lock);
	for (i = 0; i < CA_NI_MIRE_SESSIONS; i++) {
		if (!ni->mirror[i].active)
			continue;
		if (ni->mirror[i].src_port == port &&
		    ni->mirror[i].to_port == mirror->to_local_port &&
		    ni->mirror[i].ingress == mirror->ingress) {
			writel(0, base + CA_NI_L2FE_MIRE_RULE(i));
			ni->mirror[i].active = false;
			break;
		}
	}
	mutex_unlock(&ni->l2_lock);
}

static const struct dsa_switch_ops cortina_dsa_switch_ops = {
	.get_tag_protocol	= cortina_dsa_get_tag_protocol,
	.setup			= cortina_dsa_setup,
	.phylink_get_caps	= cortina_dsa_phylink_get_caps,
	.get_strings		= cortina_dsa_get_strings,
	.get_sset_count		= cortina_dsa_get_sset_count,
	.get_ethtool_stats	= cortina_dsa_get_ethtool_stats,
	.port_change_mtu	= cortina_dsa_port_change_mtu,
	.port_max_mtu		= cortina_dsa_port_max_mtu,
	.port_bridge_join	= cortina_dsa_port_bridge_join,
	.port_bridge_leave	= cortina_dsa_port_bridge_leave,
	.port_stp_state_set	= cortina_dsa_port_stp_state_set,
	.set_ageing_time	= cortina_dsa_set_ageing_time,
	.port_vlan_filtering	= cortina_dsa_port_vlan_filtering,
	.port_vlan_add		= cortina_dsa_port_vlan_add,
	.port_vlan_del		= cortina_dsa_port_vlan_del,
	.port_fdb_add		= cortina_dsa_port_fdb_add,
	.port_fdb_del		= cortina_dsa_port_fdb_del,
	.port_mdb_add		= cortina_dsa_port_mdb_add,
	.port_mdb_del		= cortina_dsa_port_mdb_del,
	.port_fast_age		= cortina_dsa_port_fast_age,
	.port_fdb_dump		= cortina_dsa_port_fdb_dump,
	.port_setup_tc		= cortina_dsa_port_setup_tc,
	.port_policer_add	= cortina_dsa_port_policer_add,
	.port_policer_del	= cortina_dsa_port_policer_del,
	.port_mirror_add	= cortina_dsa_port_mirror_add,
	.port_mirror_del	= cortina_dsa_port_mirror_del,
};

/*
 * phylink calls these for every port. The NI probe already enabled the
 * per-port MACs, and the 2.5G port's SerDes is the PCS above, so mac_config
 * has nothing to do.
 */
static void cortina_dsa_mac_config(struct phylink_config *config,
				   unsigned int mode,
				   const struct phylink_link_state *state)
{
}

static struct phylink_pcs *
cortina_dsa_mac_select_pcs(struct phylink_config *config,
			   phy_interface_t interface)
{
	struct dsa_port *dp = dsa_phylink_to_port(config);
	struct cortina_ni *ni = dp->ds->priv;

	if (dp->index == CA_NI_SGMII_PORT &&
	    interface == PHY_INTERFACE_MODE_2500BASEX)
		return &ni->sgmii_pcs;
	return NULL;
}

static void cortina_dsa_mac_link_up(struct phylink_config *config,
				    struct phy_device *phy, unsigned int mode,
				    phy_interface_t interface, int speed,
				    int duplex, bool tx_pause, bool rx_pause)
{
	struct dsa_port *dp = dsa_phylink_to_port(config);
	struct cortina_ni *ni = dp->ds->priv;
	u32 clr = CA_NI_PORT_GLB_PWR_DWN_TX, set = 0;
	void __iomem *reg;

	if (dp->index >= CA_NI_DSA_USER_PORTS)
		return;

	/*
	 * The pause-paced copper speed, not the SerDes speed phylink passes
	 * while the PHY rate-matches, is what the wire carries.
	 */
	if (ni->tx) {
		int wire = phy && phy->speed > 0 ? phy->speed : speed;

		ni->tx->wire_free[dp->index] = 0;
		WRITE_ONCE(ni->tx->wire_ps_per_byte[dp->index],
			   8000000 / wire);
	}

	/*
	 * MAC autosync follows the PHY in hardware; mirror speed and duplex
	 * into the port config.
	 */
	if (speed == SPEED_10)
		set |= CA_NI_PORT_GLB_SPEED_10M;
	else
		clr |= CA_NI_PORT_GLB_SPEED_10M;
	if (duplex == DUPLEX_HALF)
		set |= CA_NI_PORT_GLB_HALF_DUPLEX;
	else
		clr |= CA_NI_PORT_GLB_HALF_DUPLEX;

	reg = ni->win[CA_NI_WIN_NI] + CA_NI_PORT_GLB_CFG(dp->index);
	writel((readl(reg) & ~clr) | set, reg);

	/*
	 * The PHY of the 2.5G port paces the MAC with pause frames while it
	 * rate-matches the slower copper speeds.
	 */
	if (dp->index == CA_NI_SGMII_PORT) {
		reg = ni->win[CA_NI_WIN_NI] + CA_NI_PORT_RXMAC_CFG(dp->index);
		writel((readl(reg) & ~CA_NI_PORT_RXMAC_FLOW_DISABLE) |
		       (rx_pause ? 0 : CA_NI_PORT_RXMAC_FLOW_DISABLE), reg);
	}
}

static void cortina_dsa_mac_link_down(struct phylink_config *config,
				      unsigned int mode,
				      phy_interface_t interface)
{
	struct dsa_port *dp = dsa_phylink_to_port(config);
	struct cortina_ni *ni = dp->ds->priv;

	if (ni->tx && dp->index < CA_NI_DSA_USER_PORTS)
		WRITE_ONCE(ni->tx->wire_ps_per_byte[dp->index], 0);
}

static const struct phylink_mac_ops cortina_dsa_phylink_mac_ops = {
	.mac_select_pcs	= cortina_dsa_mac_select_pcs,
	.mac_config	= cortina_dsa_mac_config,
	.mac_link_up	= cortina_dsa_mac_link_up,
	.mac_link_down	= cortina_dsa_mac_link_down,
};

/*
 * Power on the sgmii-phy (PHY 7): SerDes analog control, SGMII mode and 2.5G PCS defaults.
 */
static void cortina_ni_sgmii_power_on(struct cortina_ni *ni)
{
	writel(CA_NI_GPHY_SDS_CTRL_VAL,
	       ni->win[CA_NI_WIN_GPHY] + CA_NI_GPHY_SDS_CTRL);
	regmap_update_bits(ni->glb, CA_NI_GLB_PHY_CONTROL,
			   CA_NI_GLB_PHY_CONTROL_SDS_MODE |
			   CA_NI_GLB_PHY_CONTROL_XFI0_10G |
			   CA_NI_GLB_PHY_CONTROL_XFI1_10G,
			   CA_NI_GLB_PHY_CONTROL_SGMII);
	regmap_write(ni->glb, CA_NI_GLB_PHY_SGMII_CTRL,
		     CA_NI_GLB_PHY_SGMII_CTRL_VAL);
	regmap_write(ni->glb, CA_NI_GLB_SGMII_PCS_CONTROL, CA_NI_PCS_HSGMII);
}

/* DSA reports its own ports; the PON VLAN devices need a notifier */
static int cortina_dsa_netdev_event(struct notifier_block *nb,
				    unsigned long event, void *ptr)
{
	struct cortina_ni *ni = container_of(nb, struct cortina_ni, wan_vlan_nb);
	struct net_device *dev = netdev_notifier_info_to_dev(ptr);

	if (event == NETDEV_CHANGEUPPER && is_vlan_dev(dev) &&
	    cortina_ni_is_pon_wan(vlan_dev_real_dev(dev)))
		cortina_dsa_update_wan_vlans(ni->ds);
	return NOTIFY_DONE;
}

/*
 * The switch is its own platform device on the NI node, so a probe deferral
 * (the tagger registers after this driver when both are built in) only
 * retries the switch, not the NI hardware bring-up.
 */
static int cortina_ni_switch_probe(struct platform_device *pdev)
{
	struct cortina_ni *ni = dev_get_drvdata(pdev->dev.parent);
	struct device *dev = &pdev->dev;
	struct dsa_switch *ds;
	int ret;

	ds = devm_kzalloc(dev, sizeof(*ds), GFP_KERNEL);
	if (!ds)
		return -ENOMEM;
	ds->dev = dev;
	ds->num_ports = CA_NI_DSA_NUM_PORTS;
	ds->ops = &cortina_dsa_switch_ops;
	ds->ageing_time_min = CA_NI_L2FE_FDB_AGE_UNIT_MS;
	ds->ageing_time_max = FIELD_MAX(CA_NI_L2FE_FDB_AGE) *
			      CA_NI_L2FE_FDB_AGE_UNIT_MS;
	ds->phylink_mac_ops = &cortina_dsa_phylink_mac_ops;
	ds->priv = ni;

	cortina_ni_sgmii_power_on(ni);
	ni->sgmii_pcs.ops = &cortina_pcs_ops;
	__set_bit(PHY_INTERFACE_MODE_2500BASEX, ni->sgmii_pcs.supported_interfaces);

	ni->ds = ds;
	ret = dsa_register_switch(ds);
	if (ret) {
		ni->ds = NULL;
		return dev_err_probe(dev, ret, "cannot register switch\n");
	}

	ni->wan_vlan_nb.notifier_call = cortina_dsa_netdev_event;
	ret = register_netdevice_notifier(&ni->wan_vlan_nb);
	if (ret) {
		dsa_unregister_switch(ds);
		ni->ds = NULL;
		return ret;
	}

	platform_set_drvdata(pdev, ni);
	return 0;
}

static void cortina_ni_switch_remove(struct platform_device *pdev)
{
	struct cortina_ni *ni = platform_get_drvdata(pdev);

	unregister_netdevice_notifier(&ni->wan_vlan_nb);
	dsa_unregister_switch(ni->ds);
	ni->ds = NULL;
}

struct platform_driver cortina_ni_switch_driver = {
	.probe = cortina_ni_switch_probe,
	.remove = cortina_ni_switch_remove,
	.driver = {
		.name = CA_NI_DRV_NAME "-switch",
	},
};

static void cortina_ni_switch_unregister(void *data)
{
	platform_device_unregister(data);
}

int cortina_ni_dsa_register(struct cortina_ni *ni)
{
	struct platform_device_info info = {
		.parent = ni->dev,
		.name = CA_NI_DRV_NAME "-switch",
		.id = PLATFORM_DEVID_AUTO,
		.fwnode = dev_fwnode(ni->dev),
		.of_node_reused = true,
	};
	struct platform_device *pdev;

	pdev = platform_device_register_full(&info);
	if (IS_ERR(pdev))
		return PTR_ERR(pdev);

	return devm_add_action_or_reset(ni->dev, cortina_ni_switch_unregister,
					pdev);
}
