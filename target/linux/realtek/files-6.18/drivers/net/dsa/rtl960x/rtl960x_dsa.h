/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef __RTL960X_DSA_H
#define __RTL960X_DSA_H

#include <linux/mutex.h>
#include <linux/regmap.h>
#include <linux/soc/realtek/otto_table.h>
#include <net/dsa.h>

/*
 * RTL9607C family switch-core port map (11 ports, 0..10):
 *   0..3  internal GPHY ports
 *   4     reserved / unused
 *   5     SGMII or PON                          (WAN-capable)
 *   6     HSGMII, muxed with USB 3.0            (WAN-capable)
 *   7     2nd HSGMII, muxed with PCIE1 or GMAC2
 *   8     reserved / unused
 *   9,10  CPU ports (GMAC0 / GMAC1)
 *
 * RTL9601D port map (4 ports, 0..3):
 *   0     SGMII or HSGMII
 *   1     internal GPHY port
 *   2     PON
 *   3     CPU port (GMAC0)
 */

#define RTL960X_MAX_PORTS	11
#define RTL960X_NUM_VLANS	4096

/*
 * Driver-internal VIDs. VID 0 is the standalone VLAN shared by every user
 * port outside a bridge and the CPU port (the special VLAN 0 of the rtl83xx
 * and rtl8365mb drivers, ocelot's OCELOT_STANDALONE_PVID). One VID per
 * offloaded bridge is reserved at the top of the table, indexed by DSA's
 * 1-based bridge number, for the VLAN-unaware PVID (ocelot's per-bridge
 * unaware PVID). VID 4095 stays unused as 802.1Q reserves it.
 */
#define RTL960X_STANDALONE_VID	0
#define RTL960X_NUM_BRIDGE_VIDS	RTL960X_MAX_PORTS
#define RTL960X_BRIDGE_VID(num)	(RTL960X_NUM_VLANS - 1 - (num))
#define RTL960X_BRIDGE_VID_MIN	RTL960X_BRIDGE_VID(RTL960X_NUM_BRIDGE_VIDS)

/* Filtering database of all VLAN-unaware bridges */
#define RTL960X_FID_BRIDGED	1

struct rtl960x_dsa;

/**
 * struct rtl960x_port_field - array of per-port fields
 * @reg: first register of the array
 * @bits: width of a field
 *
 * A register holds as many whole fields as fit, port 0 in the lowest bits.
 */
struct rtl960x_port_field {
	u32 reg;
	u8 bits;
};

/**
 * struct rtl960x_entry_field - field of a table entry
 * @lsb: lowest bit, counted from bit 0 of the first word
 * @bits: width of the field, may cross into the next word
 */
struct rtl960x_entry_field {
	u8 lsb;
	u8 bits;
};

/* Register addresses that differ between the SoCs */
struct rtl960x_regs {
	u32 force_p_ablty;
	u32 ablty_force_mode;
	u32 wrap_gphy_misc;
	u32 l2_flush_ctrl;
	u32 l2_flush_en;
	u32 msti_ctrl;
	u32 bcast_flood;
	u32 mcast_flood;
	u32 mcast_unknown_cfg;
	u32 mcast_unknown_ip4;
	u32 ucast_flood;
	u32 stat_port_reset;
	u32 stat_reset;
	u32 stat_reset_config;
};

/*
 * L2 table entry. The MAC address is in bits 47:0 on all SoCs. A multicast
 * entry has the member ports in place of @port and @age.
 */
struct rtl960x_l2_layout {
	struct rtl960x_entry_field vid;
	struct rtl960x_entry_field is_static;
	struct rtl960x_entry_field ivl;
	struct rtl960x_entry_field fid;
	struct rtl960x_entry_field port;
	struct rtl960x_entry_field age;
	struct rtl960x_entry_field member;
	struct rtl960x_entry_field member_cpu_ext;
	struct rtl960x_entry_field valid;
};

/*
 * VLAN entry, as masks of its only word. @cpu_ext is set in entries that have
 * a CPU port as member.
 */
struct rtl960x_vlan_layout {
	u32 member;
	u32 untag;
	u32 fid;
	u32 ivl;
	u32 cpu_ext;
};

/**
 * struct rtl960x_soc_data - differences between the SoCs
 * @num_ports: number of switch ports, the CPU ports included
 * @num_phys: number of internal PHYs, which have the addresses from 0
 * @num_msti: number of spanning tree instances
 * @cpu_port: preferred CPU port when the device tree describes more than one
 * @tag_protocol: format of the CPU tag
 * @l2_table: table of the L2 unicast entries
 * @vlan_table: table of the VLAN entries
 * @regs: register addresses
 * @ablty_force_all: value of ablty_force_mode that forces every ability
 * @mib_rx_offset: offset of the RX counters from the TX counters
 * @isolation: egress port mask of each port
 * @isolation_cpu_ext: added to a mask that has a CPU port
 * @learn_limit: number of addresses a port may learn, all ones for no limit
 * @learn_over: what to do with a frame of a port that is at its limit
 * @l2: layout of an L2 unicast entry
 * @vlan: layout of a VLAN entry
 * @setup: optional, SoC specific setup before the PHYs are used
 * @cpu_tag_enable: use CPU tags on a CPU port
 * @set_max_len: set the length of the longest frame a port accepts
 * @phylink_get_caps: see &struct dsa_switch_ops
 * @sds_pcs_ops: PCS of the SerDes, NULL if not supported
 * @sds_port: port with the SerDes, its link state is set by the driver
 * @pon_port: PON port, or RTL960X_MAX_PORTS if not supported. The PON driver
 *	sets the link state of the port and the carrier of its network device.
 * @has_loop_detect: the switch can send probes to detect loops
 */
struct rtl960x_soc_data {
	u8 num_ports;
	u8 num_phys;
	u8 num_msti;
	u8 cpu_port;
	enum dsa_tag_protocol tag_protocol;
	enum otto_table_id l2_table;
	enum otto_table_id vlan_table;

	struct rtl960x_regs regs;
	u32 ablty_force_all;
	u32 mib_rx_offset;
	struct rtl960x_port_field isolation;
	u32 isolation_cpu_ext;
	struct rtl960x_port_field learn_limit;
	struct rtl960x_port_field learn_over;
	struct rtl960x_l2_layout l2;
	struct rtl960x_vlan_layout vlan;

	int (*setup)(struct rtl960x_dsa *priv);
	int (*cpu_tag_enable)(struct rtl960x_dsa *priv, int port);
	int (*set_max_len)(struct rtl960x_dsa *priv, int port, u32 len);
	void (*phylink_get_caps)(struct dsa_switch *ds, int port,
				 struct phylink_config *config);

	const struct phylink_pcs_ops *sds_pcs_ops;
	u8 sds_port;
	u8 pon_port;
	bool has_loop_detect;
};

/**
 * struct rtl960x_port_limits - what a subscriber may use of a port
 * @addresses: number of addresses that are learned
 * @rx_rate: rate of the frames the port receives, in byte/s
 * @tx_rate: rate of the frames the port sends, in byte/s
 * @flood_rate: rate of the received unicast frames with an unknown destination
 * @broadcast_rate: rate of the received broadcast frames
 * @multicast_rate: rate of the received multicast frames
 *
 * There is no limit if a value is 0, except for broadcast frames, which keep the
 * default limit of the storm control.
 */
struct rtl960x_port_limits {
	u16 addresses;
	u32 rx_rate;
	u32 tx_rate;
	u32 flood_rate;
	u32 broadcast_rate;
	u32 multicast_rate;
};

struct rtl960x_dsa {
	const struct rtl960x_soc_data *soc;
	struct dsa_switch *ds;
	struct device *dev;
	struct regmap *map;
	/*
	 * l2_lock keeps a whole FDB dump walk atomic against the FDB add/del
	 * work items, which run from DSA's deferred workqueue, and serialises
	 * the L2 flush engine.
	 */
	struct mutex l2_lock;
	struct mutex map_lock;
	struct mutex vlan_lock;	/* protects the entries of the regular VIDs */
	struct mutex stp_lock;		/* protects stp_state and loop_* */
	struct delayed_work loop_work;
	unsigned long loop_end;		/* when to unblock the ports */
	u32 loop_blocked;		/* ports blocked because of a loop */
	u8 stp_state[RTL960X_MAX_PORTS];	/* state set by DSA */
	struct phylink_pcs pcs;
	u16 phy_page[RTL960X_MAX_PORTS];	/* page selected in each PHY */
	u16 pvid[RTL960X_MAX_PORTS];	/* shadow of each port's PVID */
	u16 bridge_pvid[RTL960X_MAX_PORTS]; /* PVID set by the bridge, 0 if none */
	unsigned long mcast_flood_ports; /* LAN ports that get unknown IPv4 groups */
	void (*pvid_changed)(void *data); /* called with the RTNL lock held */
	void *pvid_changed_data;
	u8 vlan_owner[RTL960X_BRIDGE_VID_MIN]; /* bridge.num using the VID */
	/*
	 * Membership and untagged egress DSA configured per VID. The table
	 * entry also carries the transparent ports: user ports that are not
	 * VLAN-filtering, which are members of every VID and keep the ingress
	 * tag format on egress. A transparent bridge port is also a member of
	 * its bridge's reserved VID and uses it as PVID.
	 */
	u16 vlan_member[RTL960X_BRIDGE_VID_MIN];
	u16 vlan_untag[RTL960X_BRIDGE_VID_MIN];
	u16 transparent;
	u16 max_addresses[RTL960X_MAX_PORTS];	/* 0 if not limited */
	/* VIDs that learn in the FID of the VLAN-unaware bridges */
	DECLARE_BITMAP(vlan_shared, RTL960X_BRIDGE_VID_MIN);
};

int rtl9601d_port_set_limits(struct dsa_switch *ds, int port,
			     const struct rtl960x_port_limits *limits);

#endif /* __RTL960X_DSA_H */
