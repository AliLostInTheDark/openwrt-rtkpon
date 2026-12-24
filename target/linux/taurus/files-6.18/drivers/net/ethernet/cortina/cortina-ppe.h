/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * RTL9607DQ L3FE flow engine (PPE): state shared by cortina-ppe.c and
 * cortina-ppe-debugfs.c.
 */

#ifndef _CORTINA_PPE_H
#define _CORTINA_PPE_H

#include <linux/atomic.h>
#include <linux/bitmap.h>
#include <linux/etherdevice.h>
#include <linux/in6.h>
#if IS_ENABLED(CONFIG_IP_MROUTE)
#include <linux/mroute_base.h>
#endif
#include <linux/mutex.h>
#include <linux/notifier.h>
#include <linux/rhashtable.h>
#include <linux/spinlock.h>
#include <linux/types.h>
#include <linux/workqueue.h>
#include <net/flow_offload.h>

#include "cortina-ppe-regs.h"

#define PPE_ENTRIES			65536
#define PPE_HASH_WAYS			8
#define PPE_AGE_SLOTS			32
#define PPE_AGE_ROWS			(PPE_ENTRIES / PPE_AGE_SLOTS)
#define PPE_ACT_BYTES			(PPE_ACT_BITS / 8)
#define PPE_KEY_TBL_BYTES		(PPE_ENTRIES * sizeof(u32))
#define PPE_ACT_TBL_BYTES		(PPE_ENTRIES * PPE_ACT_BYTES)

struct cortina_ppe_tuple {
	union {
		u32		sip;
		struct in6_addr	sip6;
	};
	union {
		u32		dip;
		struct in6_addr	dip6;
	};
	u16	sport;
	u16	dport;
	u8	proto;
	bool	ipv6;

	/* a bridged host pair: both MACs and IP addresses, no ports */
	bool	bridge;
	bool	mcast;
	u8	dmac[ETH_ALEN];
	u8	smac[ETH_ALEN];
};

/* a host pair seen on the CPU, waiting for its bridge entry */
struct cortina_ppe_bridge_req {
	struct cortina_ppe_tuple tuple;
	struct net_device	*wan_br;	/* see struct cortina_ppe_flow */
	bool			us;		/* LAN to PON */
	bool			vlan_pop;	/* DS: tagged on the PON only */
	u16			vid;		/* US: tag on the PON, 0 = none */
};

/* one offloaded direction of a flowtable flow: one hash entry */
/* a Wi-Fi client the packet engines carry, and its radio's QM CPU port */
struct cortina_ppe_wifi_peer {
	struct list_head	list;
	struct net_device	*dev;		/* compared only */
	u8			addr[ETH_ALEN];
	u8			ldpid;
};

struct cortina_ppe_flow {
	struct rhash_head	node;
	unsigned long		cookie;
	struct cortina_ppe_tuple tuple;
	u32			hash_idx;
	u16			crc16;
	u16			pppoe_sid;	/* pushed upstream, 0 = none */
	unsigned long		last_hit;
	bool			ds;
	struct flow_block	*block;		/* compared only */
	struct cortina_ppe_wifi_peer *wifi_peer;	/* DS to a Wi-Fi client */

	/* a learned host pair (tuple.bridge), not in flow_table */
	struct list_head	bridge_node;
	u32			lan_ldpid;	/* FDB port of the destination */
	struct net_device	*wan_br;	/* bridge of a PON WAN, compared only */
};

#define PPE_BRIDGE_PENDING		16
#define PPE_MCAST_EVT_QUEUE		64

#if IS_ENABLED(CONFIG_IP_MROUTE)
struct cortina_ppe_mcast {
	struct list_head	list;
	u32			origin;
	u32			group;
	u8			grp_mac[ETH_ALEN];
	u16			parent;
	u16			wan_vid;
	u8			ttls[MAXVIFS];
	int			mce_slot;
	struct cortina_ppe_flow	*flow;
};

struct cortina_ppe_mcast_evt {
	unsigned long		type;
	u32			origin;
	u32			group;
	u16			vif;
	int			ifindex;
	u8			ttls[MAXVIFS];
};
#endif

struct cortina_ni;

struct cortina_ppe {
	struct device		*dev;
	struct cortina_ni	*ni;
	void __iomem		*base;
	spinlock_t		reg_lock;	/* indirect register access */
	struct mutex		flow_lock;	/* flows, sessions, the sweep */
	struct mutex		*l2_lock;	/* shared with DSA for FDB access */

	/* DDR tables the engine reads; the NE fabric is not coherent */
	void			*carve;
	dma_addr_t		carve_pa;
	u32			*key_tbl;	/* CRC32 per entry */
	void			*act_tbl;

	u32			*shadow_crc32;	/* per entry, 0 = free */
	u16			*shadow_crc16;	/* for the cache invalidate */
	struct cortina_ppe_flow	**flow_by_idx;
	u8			*row_occ;	/* entries per age row */

	struct rhashtable	flow_table;
	struct list_head	block_cb_list;
	struct list_head	wifi_peers;	/* under flow_lock */
	struct list_head	bridge_flows;	/* under flow_lock */
	unsigned int		bridge_count;
	spinlock_t		bridge_req_lock;
	struct cortina_ppe_bridge_req bridge_req[PPE_BRIDGE_PENDING];
	unsigned int		bridge_req_cnt;
	unsigned long		bridge_hold;	/* jiffies: no learning before */
	bool			wan_bridge;	/* WAN profile looks up host pairs */
	struct work_struct	bridge_work;
	struct delayed_work	sweep_work;
	struct notifier_block	ppp_nb;

#if IS_ENABLED(CONFIG_IP_MROUTE)
	struct notifier_block	fib_nb;
	struct list_head	mcast_routes;
	DECLARE_BITMAP(mcast_mce_used, CA_NI_MC_L3_GROUPS);
	int			mcast_vifs[MAXVIFS];
	spinlock_t		mcast_evt_lock;
	struct cortina_ppe_mcast_evt mcast_evts[PPE_MCAST_EVT_QUEUE];
	unsigned int		mcast_evt_head;
	unsigned int		mcast_evt_tail;
	struct work_struct	mcast_work;
#endif

	u8			router_mac[ETH_ALEN];
	bool			router_mac_valid;
	u8			wan_mac[ETH_ALEN];	/* from the last US flow */
	bool			install_ok;
	bool			ds_armed;

	/* WAN data path from the GPON driver; gem 0 = not armed */
	u16			data_gem;
	u8			data_tcont;
	u16			pppoe_session;	/* 0 = IPoE */

	/* GPON upstream shaper & WRED (root TBF/RED on the WAN netdev), under flow_lock */
	struct net_device	*ni_dev;	/* the NI conduit: no TBF/RED there */
	u64			wan_rate;	/* bytes/s, 0 = off */
	u32			wan_shp_port;	/* L3 TE port programmed, 0 = none */
	bool			wan_wred_en;
	u32			wan_wred_min;
	u32			wan_wred_max;
	u32			wan_wred_prob;
	u32			wan_wred_port;	/* L3 TE port programmed, 0 = none */

	struct {
		atomic_t installed;
		atomic_t ds_installed;
		atomic_t us_hits;
		atomic_t ds_hits;
		atomic_t refused;
		atomic_t refused_unsupp;
		atomic_t refused_full;
		atomic_t refused_dup;
		atomic_t refused_err;
	} stats;
};

#endif /* _CORTINA_PPE_H */
