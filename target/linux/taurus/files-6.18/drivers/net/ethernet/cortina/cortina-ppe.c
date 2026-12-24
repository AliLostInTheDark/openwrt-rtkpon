// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (C) 2015 Cortina-Access Limited
 * Copyright (C) BRULE Herman <alpha_one_x86@first-world.info>
 *
 * nf_flow_table hardware offload for the L3FE main-hash flow engine of the
 * RTL9607DQ network engine. The flow_block layer follows mtk_ppe_offload.c.
 *
 * Only routed IPv4 TCP/UDP flows, with or without NAT, and routed IPv6 TCP/UDP
 * flows between the LAN, a bridge or a port of its own, and the PON WAN (IPoE
 * or PPPoE, optionally 802.1Q tagged) are offloaded from the flow table. Each
 * direction is one entry: the US (LAN->WAN) leg egresses to the data GEM's
 * T-CONT, the DS (WAN->LAN) leg to the LAN port the client's FDB entry points
 * at. Bridged host pairs are learned from the frames the CPU forwards instead,
 * towards a LAN port or the PON WAN.
 *
 * Engine: 64K entries in 8-way buckets at crc16 & ~7; a CRC32 key word and a
 * 32-byte action per entry in DDR; the SWO engine computes the key the same
 * way the lookup does; a 4-bit age per entry makes it live.
 */

#define pr_fmt(fmt) "cortina-ppe: " fmt

#include <linux/kernel.h>
#include <linux/bitfield.h>
#include <linux/bitmap.h>
#include <linux/bitops.h>
#include <linux/dma-mapping.h>
#include <linux/etherdevice.h>
#include <linux/if_arp.h>
#include <linux/if_bridge.h>
#include <linux/if_ether.h>
#include <linux/if_pppox.h>
#include <linux/if_vlan.h>
#include <linux/io.h>
#include <linux/ip.h>
#include <linux/jiffies.h>
#if IS_ENABLED(CONFIG_IP_MROUTE)
#include <linux/mroute.h>
#include <linux/rtnetlink.h>
#include <net/fib_notifier.h>
#endif
#include <linux/ppp_defs.h>
#include <linux/rhashtable.h>
#include <linux/skbuff.h>
#include <linux/slab.h>
#include <linux/tcp.h>
#include <linux/udp.h>
#include <linux/unaligned.h>
#include <linux/workqueue.h>
#include <net/dsa.h>
#include <net/flow_offload.h>
#include <net/ip.h>
#include <net/pkt_cls.h>

#include "cortina-ni.h"
#include "cortina-ppe.h"
#include "cortina-ppe-tables.h"

#define PPE_POLL_TRIES			1000
#define PPE_SWEEP_MS			5000
#define PPE_BRIDGE_IDLE_MS		30000
#define PPE_BRIDGE_MAX			1024

/*
 * Age codes: 0 frees a slot, anything else is live. A hardware hit re-arms
 * the slot to 6, so a slot above IDLE has seen traffic since the last sweep.
 */
#define PPE_AGE_FREE			0
#define PPE_AGE_IDLE			1
#define PPE_AGE_START			2
#define PPE_AGE_STATIC			3

/* engine setup values */
#define PPE_HASH_INI			0x0003007Du	/* 64K, 8-way, 32 B, def_reg */
#define PPE_DEFAULT_ACTION		0x0E4D0000u
#define PPE_CACHE_INI			0x00050304u
#define PPE_CACHE_MISC			0xA0000000u
#define PPE_CHK_FAIL_CTRL		0x0000D0D0u
#define PPE_AXIM2_CONFIG		0x000002FFu
#define PPE_AQM_TIMER			0x5000A2D0u
#define PPE_RSV0_PATCH			(BIT(31) | BIT(0))
#define PPE_RSV1_PATCH			BIT(0)
#define PPE_PPPOE_CFG			0x00000011u
#define PPE_PPPOE_PROT_CFG		(((u32)PPP_IPV6 << 16) | PPP_IP)
/*
 * With granularity 0 the ager never runs and a hit is not visible as a
 * re-arm; this slow cadence keeps idle entries far longer than any
 * flowtable timeout.
 */
#define PPE_AGING_GRAN_SLOW		0x08000000u

/* hash profiles: routed frames are stamped with profile 3 */
#define PPE_PROFILE_WAN			0
#define PPE_PROFILE_LAN			1
#define PPE_PROFILE_ROUTED		3
#define PPE_PROFILE_MAX			6

/* logical ports */
#define PPE_LDPID_L3_WAN		0x18
#define PPE_LDPID_L3_LAN		0x19
#define PPE_PDPID_L3_WAN		0x0a
#define PPE_LDPID_PON_US_0		0x20

/* egress encapsulation */
#define PPE_PON_DEEPQ_TCONT_MAX		7
#define PPE_WAN_EGR_MCGID(tcont)	(((PPE_LDPID_PON_US_0 + (tcont)) & 0x3f) << 3)
#define PPE_LAN_EGR_MCGID(ldpid)	((ldpid) & 0xff)
#define PPE_LAN_PORT_LDPID_MAX		6u
/* egress L3-IF entries: SMAC substitution (+ PPPoE header for idx 1) */
#define PPE_PPPOE_L3IF_IDX		1
#define PPE_IPOE_L3IF_IDX		2
#define PPE_LAN_L3IF_IDX		3
/* MAC-DA CAM entries and the an_sel that selects them */
#define PPE_AN_IDX_LAN			0
#define PPE_AN_IDX_WAN			1
#define PPE_LAN_AN_SEL			(PPE_AN_IDX_LAN + 1)
#define PPE_WAN_AN_SEL			(PPE_AN_IDX_WAN + 1)
#define PPE_TPID_SLOTS			4

struct cortina_ppe_act {
	DECLARE_BITMAP(bits, PPE_ACT_BITS);
};

#define ppe_act_set(act, field, val)					\
	bitmap_write((act)->bits, (val), PPE_ACT_##field##_SHIFT,		\
		     PPE_ACT_##field##_BITS)
#define ppe_hdri_set(hdri, field, val)					\
	bitmap_write((hdri), (val), HDRI_##field##_SHIFT, HDRI_##field##_BITS)

/* one device's binding to a flowtable block (the block callback's priv) */
struct cortina_ppe_bind {
	struct cortina_ppe	*ppe;
	struct net_device	*dev;
	struct flow_block	*block;
};

/* WAN encapsulation found by walking the forward path of a WAN device */
struct cortina_ppe_wan_encap {
	int	vid;
	__be16	vproto;
	int	sid;
	u8	ac_mac[ETH_ALEN];
	bool	ac_mac_vld;
	bool	walk_ok;
};

/*
 * The GPON driver is a separate module without a handle to the NI: its
 * calls, its netdev's setup_tc and the per-frame WAN check in the RX path
 * find the PPE here.
 */
static struct cortina_ppe *cortina_ppe_inst;

static const struct rhashtable_params cortina_ppe_ht_params = {
	.head_offset		= offsetof(struct cortina_ppe_flow, node),
	.key_offset		= offsetof(struct cortina_ppe_flow, cookie),
	.key_len		= sizeof(unsigned long),
	.automatic_shrinking	= true,
};

static int ppe_poll(void __iomem *reg, u32 busy)
{
	int i;

	for (i = 0; i < PPE_POLL_TRIES; i++) {
		if (!(readl(reg) & busy))
			return 0;
		cpu_relax();
	}
	return -ETIMEDOUT;
}

static int cortina_ppe_poll(struct cortina_ppe *ppe, u32 reg, u32 busy)
{
	return ppe_poll(ppe->base + reg, busy);
}

static int cortina_ppe_go(struct cortina_ppe *ppe, u32 reg, u32 val, u32 busy)
{
	writel(val, ppe->base + reg);
	return cortina_ppe_poll(ppe, reg, busy);
}

/* ---- engine setup ---- */

static int cortina_ppe_engine_init(struct cortina_ppe *ppe)
{
	dma_addr_t key_pa = ppe->carve_pa;
	dma_addr_t act_pa = ppe->carve_pa + PPE_KEY_TBL_BYTES;
	void __iomem *base = ppe->base;
	int ret, i;

	writel(HS_MEM_INI_REQ, base + REG_HS_MEM_INI);
	ret = cortina_ppe_poll(ppe, REG_HS_MEM_INI, HS_MEM_INI_REQ);
	if (ret)
		return ret;

	memset(ppe->carve, 0, PPE_KEY_TBL_BYTES + PPE_ACT_TBL_BYTES);
	/* the zeroed tables must reach DDR before the engine gets their bases */
	wmb();

	writel(lower_32_bits(key_pa), base + REG_HS_BA_MH0);
	writel(upper_32_bits(key_pa) & 0xff, base + REG_HS_BA_MH1);
	writel(lower_32_bits(act_pa), base + REG_HS_BA_MA0);
	writel(upper_32_bits(act_pa) & 0xff, base + REG_HS_BA_MA1);

	writel(PPE_HASH_INI, base + REG_HS_HASH_INI);
	writel(PPE_CACHE_INI, base + REG_HS_CACHE_INI);
	writel(PPE_CACHE_MISC, base + REG_HS_CACHE_MISC);

	/* patch bits: the engine can stall under DDR load without them */
	writel(readl(base + REG_HS_RSV0) | PPE_RSV0_PATCH, base + REG_HS_RSV0);
	writel(readl(base + REG_HS_RSV1) | PPE_RSV1_PATCH, base + REG_HS_RSV1);
	writel(PPE_AXIM2_CONFIG, base + REG_AXIM2_CONFIG);

	/* a recheck failure or miss punts, never drops */
	writel(PPE_CHK_FAIL_CTRL, base + REG_HS_CHK_FAIL_CTRL);
	for (i = 0; i < 4; i++)
		writel(PPE_DEFAULT_ACTION, base + REG_HS_DEFAULT_ACTION(i));

	writel(0, base + REG_HS_AGING_GRANULARITY);
	writel(PPE_AQM_TIMER, base + REG_AQM_TIMER);
	return 0;
}

static int cortina_ppe_mask_write(struct cortina_ppe *ppe, u32 idx,
				  const u32 lo[4], const u32 hi[4])
{
	u32 acc = HS_ACCESS_GO | HS_ACCESS_WRITE |
		  FIELD_PREP(HS_MASK_ACCESS_IDX, idx);
	int i, ret;

	for (i = 0; i < 4; i++)
		writel(lo[i], ppe->base + REG_HS_MASK_DATA(i));
	ret = cortina_ppe_go(ppe, REG_HS_MASK_ACCESS, acc, HS_ACCESS_GO);
	if (ret)
		return ret;

	for (i = 0; i < 4; i++)
		writel(hi[i], ppe->base + REG_HS_MASK_DATA(i));
	return cortina_ppe_go(ppe, REG_HS_MASK_ACCESS,
			      acc | HS_MASK_ACCESS_UPPER, HS_ACCESS_GO);
}

static int cortina_ppe_classify_setup(struct cortina_ppe *ppe)
{
	int i, ret;

	for (i = 0; i < ARRAY_SIZE(ppe_mask_lo); i++) {
		ret = cortina_ppe_mask_write(ppe, i, ppe_mask_lo[i],
					     ppe_mask_hi[i]);
		if (ret)
			return ret;
	}
	for (i = 0; i < ARRAY_SIZE(ppe_profile_regs); i++)
		writel(ppe_profile_regs[i][1], ppe->base + ppe_profile_regs[i][0]);
	return 0;
}

static int cls_fib_write(void __iomem *base, u16 idx,
			 const u32 w[CLS_FIB_WORDS])
{
	int i;

	for (i = 0; i < CLS_FIB_WORDS; i++)
		writel(w[i], base + REG_CLS_FIB_DATA0 - i * 4);
	writel(HS_ACCESS_GO | HS_ACCESS_WRITE | idx, base + REG_CLS_FIB_ACCESS);
	return ppe_poll(base + REG_CLS_FIB_ACCESS, HS_ACCESS_GO);
}

static int cls_key_write(void __iomem *base, u16 idx,
			 const u32 w[CLS_KEY_WORDS])
{
	int i;

	for (i = 0; i < CLS_KEY_WORDS; i++)
		writel(w[i], base + REG_CLS_KEY_ACCESS + (CLS_KEY_WORDS - i) * 4);
	writel(HS_ACCESS_GO | HS_ACCESS_WRITE |
	       FIELD_PREP(CLS_KEY_ACCESS_IDX, idx), base + REG_CLS_KEY_ACCESS);
	return ppe_poll(base + REG_CLS_KEY_ACCESS, HS_ACCESS_GO);
}

static int pp_cam_write(void __iomem *base, u8 sel, u8 idx,
			const u32 w[PP_CAM_WORDS])
{
	int i;

	for (i = 0; i < PP_CAM_WORDS; i++)
		writel(w[i], base + REG_PP_FIELD_CAM_DATA(i));
	writel(HS_ACCESS_GO | HS_ACCESS_WRITE |
	       FIELD_PREP(PP_FIELD_CAM_SEL, sel) | idx,
	       base + REG_PP_FIELD_CAM_ACCESS);
	return ppe_poll(base + REG_PP_FIELD_CAM_ACCESS, HS_ACCESS_GO);
}

/*
 * Load the fixed classifier rows and field CAMs. Runs from the RX
 * classifier init, before the PPE probe, so it takes the register window.
 */
int cortina_ppe_cls_stock_load(void __iomem *base)
{
	static const u32 zero[PP_CAM_WORDS];
	int sel, idx, i, ret;

	/* the MAC-DA CAM holds the router MACs and is left alone */
	for (sel = 0; sel <= PP_CAM_SEL_LAST; sel++) {
		if (sel == PP_CAM_SEL_MAC_DA)
			continue;
		for (idx = 0; idx < PP_CAM_ENTRIES; idx++) {
			ret = pp_cam_write(base, sel, idx, zero);
			if (ret)
				return ret;
		}
	}
	for (i = 0; i < ARRAY_SIZE(cam_stock); i++) {
		ret = pp_cam_write(base, cam_stock[i].sel, cam_stock[i].idx,
				   cam_stock[i].w);
		if (ret)
			return ret;
	}
	for (i = 0; i < ARRAY_SIZE(cls_fib_stock); i++) {
		ret = cls_fib_write(base, cls_fib_stock[i].idx,
				    cls_fib_stock[i].w);
		if (ret)
			return ret;
	}
	for (i = 0; i < ARRAY_SIZE(cls_key_stock); i++) {
		ret = cls_key_write(base, cls_key_stock[i].idx,
				    cls_key_stock[i].w);
		if (ret)
			return ret;
	}
	return 0;
}

static int cortina_ppe_mac_da_cam_set(struct cortina_ppe *ppe, u32 idx,
				      const u8 *mac)
{
	u32 w[PP_CAM_WORDS] = {
		get_unaligned_be32(mac + 2),
		PP_CAM_MAC_DA_VLD | get_unaligned_be16(mac),
	};

	if (idx >= PP_CAM_MAC_DA_ENTRIES)
		return -EINVAL;
	return pp_cam_write(ppe->base, PP_CAM_SEL_MAC_DA, idx, w);
}

static int cortina_ppe_fdb_static_add(struct cortina_ppe *ppe, const u8 *mac,
				      u32 ldpid)
{
	void __iomem *base = ppe->base;
	u32 d3 = (mac[0] >> 5) & 0x7;
	u32 d2 = ((u32)(mac[0] & 0x1f) << 27) | ((u32)mac[1] << 19) |
		 ((u32)mac[2] << 11) | ((u32)mac[3] << 3) | ((mac[4] >> 5) & 0x7);
	u32 d1 = (u32)(((mac[4] & 0x1f) << 8) | mac[5]) << 19;
	u32 d0 = FIELD_PREP(FDB_LPID, ldpid) | FDB_VALID | FDB_STATIC |
		 FDB_DA_PERMIT | FDB_SA_PERMIT;

	int ret;

	mutex_lock(ppe->l2_lock);
	writel(0, base + REG_FDB_CMD_RETURN);
	writel(d3, base + REG_FDB_DATA3);
	writel(d2, base + REG_FDB_DATA2);
	writel(d1, base + REG_FDB_DATA1);
	writel(d0, base + REG_FDB_DATA0);
	ret = cortina_ppe_go(ppe, REG_FDB_ACCESS,
			     HS_ACCESS_GO | FDB_OP_REPLACE, HS_ACCESS_GO);
	mutex_unlock(ppe->l2_lock);
	return ret;
}

/* the WAN MAC from the last upstream flow, LAN MAC + 1 until then */
static void cortina_ppe_wan_mac(struct cortina_ppe *ppe, const u8 *lan_mac,
				u8 *wan_mac)
{
	if (is_valid_ether_addr(ppe->wan_mac))
		ether_addr_copy(wan_mac, ppe->wan_mac);
	else
		u64_to_ether_addr(ether_addr_to_u64(lan_mac) + 1, wan_mac);
}

/*
 * The upstream egress SMAC is the WAN entry of the MAC-DA CAM. A PPPoE BRAS
 * only accepts the session's own MAC, so use the WAN device's MAC.
 */
static int cortina_ppe_wan_mac_set(struct cortina_ppe *ppe, const u8 *wan_mac)
{
	int ret;

	if (ether_addr_equal(wan_mac, ppe->wan_mac))
		return 0;
	ret = cortina_ppe_mac_da_cam_set(ppe, PPE_AN_IDX_WAN, wan_mac);
	if (!ret)
		ret = cortina_ppe_fdb_static_add(ppe, wan_mac, PPE_LDPID_L3_WAN);
	if (!ret)
		ether_addr_copy(ppe->wan_mac, wan_mac);
	return ret;
}

/* router MACs into the PP MAC-DA CAM; re-applied on link up */
int cortina_ppe_intf_add(struct cortina_ppe *ppe, const u8 *lan_mac)
{
	u8 wan_mac[ETH_ALEN];
	int ret;

	if (!ppe || !lan_mac)
		return -EINVAL;
	cortina_ppe_wan_mac(ppe, lan_mac, wan_mac);
	ret = cortina_ppe_mac_da_cam_set(ppe, PPE_AN_IDX_LAN, lan_mac);
	if (!ret)
		ret = cortina_ppe_mac_da_cam_set(ppe, PPE_AN_IDX_WAN, wan_mac);
	return ret;
}

/*
 * Route LAN and WAN frames through the main hash with a miss punted to the
 * CPU: miss actions, CLS default rows, PE config, WAN ingress admission and
 * the router MACs in the MAC-DA CAM and the FDB.
 */
static int cortina_ppe_l3_forward_enable(struct cortina_ppe *ppe)
{
	void __iomem *base = ppe->base;
	u8 wan_mac[ETH_ALEN];
	int i, ret;
	u32 v;

	for (i = 0; i < ARRAY_SIZE(ppe_def_reg); i++)
		writel(ppe_def_reg[i], base + REG_HS_DEF_REG(i));

	for (i = 0; i < ARRAY_SIZE(ppe_cls_default); i++) {
		ret = cls_fib_write(base, ppe_cls_default[i].idx,
				    ppe_cls_default[i].w);
		if (ret)
			return ret;
	}

	writel(PPE_MASK_5TUPLE, base + REG_HS_PROFILE_TUPLE0(PPE_PROFILE_WAN));
	writel(PPE_MASK_5TUPLE, base + REG_HS_PROFILE_TUPLE0(PPE_PROFILE_LAN));
	writel(PPE_MASK_5TUPLE, base + REG_HS_PROFILE_TUPLE0(PPE_PROFILE_ROUTED));
	/* a LAN-profile frame with no 5-tuple entry tries its host pair */
	writel(PPE_MASK_BRIDGE | FIELD_PREP(HS_TUPLE_PRI, 1),
	       base + REG_HS_PROFILE_TUPLE1(PPE_PROFILE_LAN));
	/* WAN/routed frames with no 5-tuple try routed multicast (SA, DA) */
	writel(PPE_MASK_MCAST | FIELD_PREP(HS_TUPLE_PRI, 1),
	       base + REG_HS_PROFILE_TUPLE1(PPE_PROFILE_WAN));
	writel(PPE_MASK_MCAST | FIELD_PREP(HS_TUPLE_PRI, 1),
	       base + REG_HS_PROFILE_TUPLE1(PPE_PROFILE_ROUTED));

	/* PON egress LDPIDs start at 0x20 + T-CONT, GEM id from the action */
	v = readl(base + REG_PE_CFG);
	v &= ~(PE_CFG_LDPID_BASE | PE_CFG_MTU_CHK_EN);
	v |= FIELD_PREP(PE_CFG_LDPID_BASE, PPE_LDPID_PON_US_0) |
	     PE_CFG_GEMID_MAP | PE_CFG_PAD_CTRL | PE_CFG_RSVD14;
	writel(v, base + REG_PE_CFG);

	writel(PPE_PPPOE_CFG, base + REG_PE_PPPOE_CFG);
	writel(PPE_PPPOE_PROT_CFG, base + REG_PE_PPPOE_PROT_CFG);
	writel(PPE_AGING_GRAN_SLOW, base + REG_HS_AGING_GRANULARITY);

	/* frames stamped L3_WAN by the PON PDC enter the L3FE WAN port */
	for (i = 0; i < 4; i++) {
		u32 idx = PPE_LDPID_L3_WAN |
			  ((i & 1) ? PDPID_IDX_DBUF : 0) |
			  ((i & 2) ? PDPID_IDX_MYMAC : 0);

		writel(PPE_PDPID_L3_WAN & 0xf, base + REG_PDPID_MAP_DATA);
		ret = cortina_ppe_go(ppe, REG_PDPID_MAP_ACCESS,
				     HS_ACCESS_GO | HS_ACCESS_WRITE | idx,
				     HS_ACCESS_GO);
		if (ret)
			return ret;
	}

	if (!ppe->router_mac_valid)
		return 0;

	/* router MACs: PP MAC-DA CAM, and FDB entries to the L3FE ports */
	ret = cortina_ppe_intf_add(ppe, ppe->router_mac);
	if (ret)
		return ret;
	cortina_ppe_wan_mac(ppe, ppe->router_mac, wan_mac);
	ret = cortina_ppe_fdb_static_add(ppe, wan_mac, PPE_LDPID_L3_WAN);
	if (ret)
		return ret;
	return cortina_ppe_fdb_static_add(ppe, ppe->router_mac,
					  PPE_LDPID_L3_LAN);
}

/*
 * Egress L3-IF entry @idx: substitute the SMAC selected by @an_sel and, for a
 * non-zero @session, add the PPPoE header. Caller holds reg_lock.
 */
static int cortina_ppe_l3if_set(struct cortina_ppe *ppe, u32 idx, u8 an_sel,
				u16 session)
{
	u32 entry = L3IF_MAC_SA_VLD | L3IF_PAD_CTRL | L3IF_PPPOE_SET |
		    FIELD_PREP(L3IF_MAC_SA_AN_SEL, an_sel);

	if (idx >= L3IF_ENTRIES)
		return -EINVAL;
	if (session)
		entry |= L3IF_PPPOE_VLD |
			 FIELD_PREP(L3IF_PPPOE_SESSION, session);

	writel(entry, ppe->base + REG_L3IF_DATA);
	return cortina_ppe_go(ppe, REG_L3IF_ACCESS,
			      HS_ACCESS_GO | HS_ACCESS_WRITE | idx,
			      HS_ACCESS_GO);
}

/* ---- hash entries ---- */

/* hash a tuple on the SWO engine, the same CRC the lookup computes */
static int cortina_ppe_key_hash(struct cortina_ppe *ppe,
				const struct cortina_ppe_tuple *t,
				u32 *crc32, u16 *crc16)
{
	DECLARE_BITMAP(hdri, HDRI_BITS) = {};
	u32 words[HDRI_BITS / 32];
	unsigned long flags;
	int i, ret;

	if (t->bridge) {
		ppe_hdri_set(hdri, MAC_DA, ether_addr_to_u64(t->dmac));
		ppe_hdri_set(hdri, MAC_SA, ether_addr_to_u64(t->smac));
	} else if (!t->mcast) {
		ppe_hdri_set(hdri, L4_DP, t->dport);
		ppe_hdri_set(hdri, L4_SP, t->sport);
	}
	if (t->ipv6) {
		for (i = 0; i < 4; i++) {
			bitmap_write(hdri, be32_to_cpu(t->dip6.s6_addr32[3 - i]),
				     HDRI_IP_DA_SHIFT + i * 32, 32);
			bitmap_write(hdri, be32_to_cpu(t->sip6.s6_addr32[3 - i]),
				     HDRI_IP_SA_SHIFT + i * 32, 32);
		}
		ppe_hdri_set(hdri, IP_VER, 1);
	} else {
		ppe_hdri_set(hdri, IP_DA, t->dip);
		ppe_hdri_set(hdri, IP_SA, t->sip);
	}
	ppe_hdri_set(hdri, IP_PROTO, t->proto);
	ppe_hdri_set(hdri, IP_VLD, 1);
	bitmap_to_arr32(words, hdri, HDRI_BITS);

	spin_lock_irqsave(&ppe->reg_lock, flags);
	writel(0, ppe->base + REG_HS_SWO_IDX);
	for (i = 0; i < ARRAY_SIZE(words); i++)
		writel(words[i], ppe->base + REG_HS_SWO_DAT);
	writel(HS_SWO_IDX_MASK_ID, ppe->base + REG_HS_SWO_IDX);
	writel(t->mcast ? PPE_MASK_MCAST :
	       t->bridge ? PPE_MASK_BRIDGE : PPE_MASK_5TUPLE,
	       ppe->base + REG_HS_SWO_DAT);

	ret = cortina_ppe_poll(ppe, REG_HS_SWO_CTRL, HS_SWO_CTRL_GO);
	if (!ret)
		ret = cortina_ppe_go(ppe, REG_HS_SWO_CTRL, HS_SWO_CTRL_GO,
				     HS_SWO_CTRL_GO);
	if (!ret) {
		writel(HS_SWO_IDX_CRC32, ppe->base + REG_HS_SWO_IDX);
		*crc32 = readl(ppe->base + REG_HS_SWO_DAT);
		writel(HS_SWO_IDX_CRC16, ppe->base + REG_HS_SWO_IDX);
		*crc16 = readl(ppe->base + REG_HS_SWO_DAT) & 0xffff;
	}
	spin_unlock_irqrestore(&ppe->reg_lock, flags);
	return ret;
}

/* read the row, change the slot's nibble, write the row back */
static int cortina_ppe_age_set(struct cortina_ppe *ppe, u32 idx, u32 age)
{
	u32 row = FIELD_PREP(HS_AGE_ACCESS_ROW, idx >> 5);
	u32 reg = REG_HS_AGE_DATA(idx);
	u32 shift = HS_AGE_SHIFT(idx);
	unsigned long flags;
	u32 w;
	int ret;

	spin_lock_irqsave(&ppe->reg_lock, flags);
	ret = cortina_ppe_go(ppe, REG_HS_AGE_ACCESS, row | HS_ACCESS_GO,
			     HS_ACCESS_GO);
	if (!ret) {
		w = readl(ppe->base + reg);
		w &= ~(HS_AGE_MASK << shift);
		w |= (age & HS_AGE_MASK) << shift;
		writel(w, ppe->base + reg);
		ret = cortina_ppe_go(ppe, REG_HS_AGE_ACCESS,
				     row | HS_ACCESS_WRITE | HS_ACCESS_GO,
				     HS_ACCESS_GO);
	}
	spin_unlock_irqrestore(&ppe->reg_lock, flags);
	if (ret)
		dev_err(ppe->dev, "age write idx %u failed (%d)\n", idx, ret);
	return ret;
}

/*
 * Read and clear one age row: returns a bitmap of the slots the hardware
 * re-armed since the last sweep and puts them back to IDLE.
 */
static int cortina_ppe_row_sweep(struct cortina_ppe *ppe, u32 row,
				 u32 *traffic)
{
	unsigned long flags;
	u32 trf = 0;
	int r, i, ret;

	spin_lock_irqsave(&ppe->reg_lock, flags);
	ret = cortina_ppe_go(ppe, REG_HS_AGE_ACCESS, row | HS_ACCESS_GO,
			     HS_ACCESS_GO);
	if (ret)
		goto out;

	for (r = 0; r < HS_AGE_WORDS; r++) {
		u32 slot0 = r * HS_AGE_PER_WORD;
		u32 w = readl(ppe->base + REG_HS_AGE_DATA(slot0));
		u32 n = 0;

		for (i = 0; i < HS_AGE_PER_WORD; i++) {
			u32 shift = HS_AGE_SHIFT(i);
			u32 age = (w >> shift) & HS_AGE_MASK;

			if (age > PPE_AGE_IDLE && age != PPE_AGE_STATIC) {
				trf |= BIT(slot0 + i);
				age = PPE_AGE_IDLE;
			}
			n |= age << shift;
		}
		writel(n, ppe->base + REG_HS_AGE_DATA(slot0));
	}

	ret = cortina_ppe_go(ppe, REG_HS_AGE_ACCESS,
			     row | HS_ACCESS_WRITE | HS_ACCESS_GO, HS_ACCESS_GO);
out:
	spin_unlock_irqrestore(&ppe->reg_lock, flags);
	*traffic = trf;
	return ret;
}

/* drop a deleted entry's action from the on-chip cache */
static int cortina_ppe_cache_invalidate(struct cortina_ppe *ppe, u32 idx,
					u16 crc16)
{
	unsigned long flags;
	int ret;

	spin_lock_irqsave(&ppe->reg_lock, flags);
	writel(FIELD_PREP(HS_CACHE_CTRL_SLOT, idx & (PPE_HASH_WAYS - 1)) |
	       FIELD_PREP(HS_CACHE_CTRL_CRC16, crc16) | HS_CACHE_CTRL_INVALIDATE,
	       ppe->base + REG_HS_CACHE_CTRL);
	ret = cortina_ppe_poll(ppe, REG_HS_CACHE_CTRL_REQ, HS_CACHE_CTRL_REQ_GO);
	if (!ret)
		ret = cortina_ppe_go(ppe, REG_HS_CACHE_CTRL_REQ,
				     readl(ppe->base + REG_HS_CACHE_CTRL_REQ) |
				     HS_CACHE_CTRL_REQ_GO, HS_CACHE_CTRL_REQ_GO);
	spin_unlock_irqrestore(&ppe->reg_lock, flags);
	if (ret)
		dev_err(ppe->dev, "cache invalidate idx %u failed (%d)\n",
			idx, ret);
	return ret;
}

/* the engine reads the action as little-endian 32-bit words */
static void cortina_ppe_act_store(struct cortina_ppe *ppe, u32 idx,
				  const struct cortina_ppe_act *act)
{
	__le32 *dst = ppe->act_tbl + (size_t)idx * PPE_ACT_BYTES;
	u32 w[PPE_ACT_BITS / 32];
	int i;

	bitmap_to_arr32(w, act->bits, PPE_ACT_BITS);
	for (i = 0; i < ARRAY_SIZE(w); i++)
		dst[i] = cpu_to_le32(w[i]);
}

static void cortina_ppe_entry_clear(struct cortina_ppe *ppe, u32 idx)
{
	ppe->key_tbl[idx] = 0;
	memset(ppe->act_tbl + (size_t)idx * PPE_ACT_BYTES, 0, PPE_ACT_BYTES);
	/* the engine must see the cleared entry before the slot is reused */
	wmb();
}

static int cortina_ppe_entry_add(struct cortina_ppe *ppe,
				 const struct cortina_ppe_tuple *t,
				 const struct cortina_ppe_act *act,
				 u32 *idx_out, u16 *crc16_out)
{
	u32 crc32, base, idx;
	u16 crc16;
	int way, ret;

	ret = cortina_ppe_key_hash(ppe, t, &crc32, &crc16);
	if (ret)
		return ret;

	base = crc16 & ~(u32)(PPE_HASH_WAYS - 1);
	for (way = 0; way < PPE_HASH_WAYS; way++)
		if (ppe->flow_by_idx[base + way] &&
		    ppe->shadow_crc32[base + way] == crc32)
			return -EEXIST;
	/*
	 * entry 0 stays free: its all-zero cache tag aliases an empty way.
	 * Free-slot test is on flow_by_idx, not shadow_crc32: a real flow's
	 * CRC32 can legitimately be 0, which would alias the "empty" value
	 * shadow_crc32 uses and let a later flow silently overwrite this
	 * one's hardware entry without ever freeing it.
	 */
	for (way = base ? 0 : 1; way < PPE_HASH_WAYS; way++)
		if (!ppe->flow_by_idx[base + way])
			break;
	if (way == PPE_HASH_WAYS)
		return -ENOSPC;
	idx = base + way;

	/* action, then key, then the age that makes the entry live */
	cortina_ppe_act_store(ppe, idx, act);
	ppe->key_tbl[idx] = crc32;
	/* both must be in DDR before the age write lets the engine match */
	wmb();

	ret = cortina_ppe_age_set(ppe, idx, PPE_AGE_START);
	if (ret) {
		cortina_ppe_entry_clear(ppe, idx);
		cortina_ppe_age_set(ppe, idx, PPE_AGE_FREE);
		cortina_ppe_cache_invalidate(ppe, idx, crc16);
		return ret;
	}
	/* step down to IDLE so the first sweep only counts real hits */
	cortina_ppe_age_set(ppe, idx, PPE_AGE_IDLE);

	ppe->shadow_crc32[idx] = crc32;
	ppe->shadow_crc16[idx] = crc16;
	*idx_out = idx;
	*crc16_out = crc16;
	return 0;
}

static int cortina_ppe_entry_del(struct cortina_ppe *ppe, u32 idx, u16 crc16)
{
	int age_ret, inv_ret;

	/* key first, so nothing new matches; run every step even on error */
	cortina_ppe_entry_clear(ppe, idx);
	ppe->shadow_crc32[idx] = 0;
	ppe->shadow_crc16[idx] = 0;

	age_ret = cortina_ppe_age_set(ppe, idx, PPE_AGE_FREE);
	inv_ret = cortina_ppe_cache_invalidate(ppe, idx, crc16);
	return age_ret ? age_ret : inv_ret;
}

/* ---- flows ---- */

static void cortina_ppe_flow_free(struct cortina_ppe *ppe,
				  struct cortina_ppe_flow *e)
{
	ppe->flow_by_idx[e->hash_idx] = NULL;
	ppe->row_occ[e->hash_idx / PPE_AGE_SLOTS]--;
	cortina_ppe_entry_del(ppe, e->hash_idx, e->crc16);
	if (e->tuple.mcast) {
		/* ownership stays with struct cortina_ppe_mcast */
	} else if (e->tuple.bridge) {
		list_del(&e->bridge_node);
		ppe->bridge_count--;
	} else {
		rhashtable_remove_fast(&ppe->flow_table, &e->node,
				       cortina_ppe_ht_params);
	}
	if (e->ds)
		atomic_dec(&ppe->stats.ds_installed);
	atomic_dec(&ppe->stats.installed);
	kfree(e);
}

/* remove the entries of @block, or all of them when @block is NULL */
static void cortina_ppe_flush(struct cortina_ppe *ppe, struct flow_block *block)
{
	u32 idx;

	for (idx = 0; idx < PPE_ENTRIES; idx++) {
		struct cortina_ppe_flow *e = ppe->flow_by_idx[idx];

		if (e && !e->tuple.mcast && (!block || e->block == block))
			cortina_ppe_flow_free(ppe, e);
	}
}

/*
 * Program the PPPoE egress L3-IF entry with @session (0 clears it). Flows
 * built for another session are flushed. Caller holds flow_lock.
 */
static int cortina_ppe_set_session(struct cortina_ppe *ppe, u16 session)
{
	unsigned long flags;
	int ret;

	if (session != READ_ONCE(ppe->pppoe_session) &&
	    atomic_read(&ppe->stats.installed))
		cortina_ppe_flush(ppe, NULL);

	spin_lock_irqsave(&ppe->reg_lock, flags);
	ret = cortina_ppe_l3if_set(ppe, PPE_PPPOE_L3IF_IDX, PPE_WAN_AN_SEL,
				   session);
	spin_unlock_irqrestore(&ppe->reg_lock, flags);
	if (!ret)
		WRITE_ONCE(ppe->pppoe_session, session);
	dev_dbg(ppe->dev, "PPPoE session %#x %s (%d)\n", session,
		session ? "armed" : "cleared", ret);
	return ret;
}

/* US: egress to the data GEM's T-CONT queue */
static void cortina_ppe_set_pon_port(struct cortina_ppe_act *act, u8 tcont)
{
	ppe_act_set(act, MRR_VLD, 1);
	ppe_act_set(act, MCGID, PPE_WAN_EGR_MCGID(tcont) & 0xff);
	ppe_act_set(act, MC, 1);
	ppe_act_set(act, DPID_VLD, 1);
	ppe_act_set(act, PERMIT, 1);
	ppe_act_set(act, DPID_PRI, 1);
	ppe_act_set(act, DEEPQ, tcont <= PPE_PON_DEEPQ_TCONT_MAX);
	ppe_act_set(act, T2_CTRL, tcont & 0xf);
	/* without the valid bit T2_CTRL is ignored and the frame leaves on GEM 0 */
	ppe_act_set(act, POP_L3_VLD, 1);
	ppe_act_set(act, CHK_MSK_PTR, PPE_MASK_5TUPLE);
	ppe_act_set(act, CACHE_CTRL, 1);
}

/* routed US: the data GEM, SMAC (+ PPPoE) via the L3-IF */
static int cortina_ppe_set_us_egress(struct cortina_ppe *ppe,
				     struct cortina_ppe_act *act, u16 pppoe)
{
	int ret;

	if (!READ_ONCE(ppe->data_gem))
		return -ENODEV;

	cortina_ppe_set_pon_port(act, READ_ONCE(ppe->data_tcont));
	ppe_act_set(act, IGR_L3_IF, PPE_LAN_L3IF_IDX);
	ppe_act_set(act, L3_IF_CNT_EN, 1);
	ppe_act_set(act, L3_IF_VLD, 1);

	if (pppoe) {
		if (pppoe != READ_ONCE(ppe->pppoe_session)) {
			ret = cortina_ppe_set_session(ppe, pppoe);
			if (ret)
				return ret;
		}
		ppe_act_set(act, PPPOE_SET, 1);
		ppe_act_set(act, PPPOE_VLD, 1);
		ppe_act_set(act, EGR_L3_IF, PPE_PPPOE_L3IF_IDX);
	} else {
		ppe_act_set(act, EGR_L3_IF, PPE_IPOE_L3IF_IDX);
	}
	return 0;
}

/*
 * The action's TPID encoding indexes the L3FE PP TPID slots (1-based).
 * Return the slot holding @tpid, enabling or registering it if needed.
 */
static int cortina_ppe_tpid_ensure(struct cortina_ppe *ppe, u16 tpid)
{
	void __iomem *base = ppe->base;
	u32 w[2], ctrl, mask;
	int i, free_slot = -1;

	w[0] = readl(base + CA_NI_L3FE_PP_TPID01);
	w[1] = readl(base + CA_NI_L3FE_PP_TPID23);
	ctrl = readl(base + CA_NI_L3FE_PP_TPID_CTRL);
	mask = FIELD_GET(CA_NI_L3FE_PP_TPID_TOP_MASK, ctrl);

	for (i = 0; i < PPE_TPID_SLOTS; i++) {
		u16 slot = (i & 1) ? (w[i >> 1] >> 16) : (w[i >> 1] & 0xffff);
		bool en = mask & BIT(i);

		if (slot == tpid) {
			if (!en) {
				ctrl |= FIELD_PREP(CA_NI_L3FE_PP_TPID_TOP_MASK,
						   BIT(i));
				writel(ctrl, base + CA_NI_L3FE_PP_TPID_CTRL);
			}
			return i;
		}
		if (!en && free_slot < 0)
			free_slot = i;
	}
	if (free_slot < 0)
		return -ENOSPC;

	if (free_slot & 1)
		w[free_slot >> 1] = (w[free_slot >> 1] & 0x0000ffff) |
				    ((u32)tpid << 16);
	else
		w[free_slot >> 1] = (w[free_slot >> 1] & 0xffff0000) | tpid;
	writel(w[free_slot >> 1], base + (free_slot < 2 ?
	       CA_NI_L3FE_PP_TPID01 : CA_NI_L3FE_PP_TPID23));
	ctrl |= FIELD_PREP(CA_NI_L3FE_PP_TPID_TOP_MASK, BIT(free_slot));
	writel(ctrl, base + CA_NI_L3FE_PP_TPID_CTRL);
	return free_slot;
}

static int cortina_ppe_set_us_wan_vlan(struct cortina_ppe *ppe,
				       struct cortina_ppe_act *act, u16 vid)
{
	int slot;

	if (!vid)
		return 0;
	slot = cortina_ppe_tpid_ensure(ppe, ETH_P_8021Q);
	if (slot < 0)
		return slot;
	ppe_act_set(act, VLAN_VLD, 1);
	ppe_act_set(act, VLAN_CNT, 1);
	ppe_act_set(act, TOP_VID, vid);
	ppe_act_set(act, TOP_TPID_ENC, slot + 1);
	return 0;
}

/* DS: LAN-MAC SMAC entry, every hash profile on the 5-tuple mask */
static int cortina_ppe_arm_ds(struct cortina_ppe *ppe)
{
	unsigned long flags;
	int p, ret;

	spin_lock_irqsave(&ppe->reg_lock, flags);
	ret = cortina_ppe_l3if_set(ppe, PPE_LAN_L3IF_IDX, PPE_LAN_AN_SEL, 0);
	if (!ret)
		for (p = 0; p <= PPE_PROFILE_MAX; p++)
			writel(PPE_MASK_5TUPLE,
			       ppe->base + REG_HS_PROFILE_TUPLE0(p));
	spin_unlock_irqrestore(&ppe->reg_lock, flags);
	if (!ret)
		ppe->ds_armed = true;
	return ret;
}

/*
 * DS: egress to the client's LAN port with the LAN router MAC as SMAC; on a
 * tagged WAN the tag is stripped (vlan_vld with zero tags).
 */
static void cortina_ppe_set_lan_port(struct cortina_ppe_act *act,
				     u32 lan_ldpid, bool deepq)
{
	ppe_act_set(act, MRR_VLD, 1);
	ppe_act_set(act, MCGID, PPE_LAN_EGR_MCGID(lan_ldpid));
	ppe_act_set(act, DPID_VLD, 1);
	ppe_act_set(act, PERMIT, 1);
	ppe_act_set(act, DPID_PRI, 1);
	ppe_act_set(act, DEEPQ, deepq);
	ppe_act_set(act, CHK_MSK_PTR, PPE_MASK_5TUPLE);
	ppe_act_set(act, CACHE_CTRL, 1);
}

static void cortina_ppe_set_ds_egress(struct cortina_ppe_act *act,
				      u32 lan_ldpid, u16 vid, bool deepq)
{
	cortina_ppe_set_lan_port(act, lan_ldpid, deepq);
	ppe_act_set(act, L3_IF_VLD, 1);
	ppe_act_set(act, EGR_L3_IF, PPE_LAN_L3IF_IDX);
	if (vid)
		ppe_act_set(act, VLAN_VLD, 1);
	/* the ingress L3-IF a DS frame is counted on; PPPoE is stripped */
	ppe_act_set(act, IGR_L3_IF, PPE_IPOE_L3IF_IDX);
	ppe_act_set(act, L3_IF_CNT_EN, 1);
}

/* ---- learned host pairs ---- */

/*
 * WAN frames with no 5-tuple entry have one more lookup: routed multicast, or
 * host pairs while the PON WAN is bridged. Caller holds flow_lock.
 */
static void cortina_ppe_wan_bridge_set(struct cortina_ppe *ppe, bool bridge)
{
	writel((bridge ? PPE_MASK_BRIDGE : PPE_MASK_MCAST) |
	       FIELD_PREP(HS_TUPLE_PRI, 1),
	       ppe->base + REG_HS_PROFILE_TUPLE1(PPE_PROFILE_WAN));
	ppe->wan_bridge = bridge;
}

/* may the bridge @br forward to LAN port @port? */
static bool cortina_ppe_lan_port_in_bridge(struct cortina_ppe *ppe, u32 port,
					   const struct net_device *br)
{
	struct dsa_port *dp;
	bool ret;

	if (!ppe->ni->ds || !(READ_ONCE(ppe->ni->stp_fwd) & BIT(port)))
		return false;
	dp = dsa_to_port(ppe->ni->ds, port);
	if (!dp || !dsa_port_is_user(dp) || !dp->user)
		return false;

	rcu_read_lock();
	ret = netdev_master_upper_dev_get_rcu(dp->user) == br;
	rcu_read_unlock();
	return ret;
}

static int cortina_ppe_bridge_ds(struct cortina_ppe *ppe,
				 const struct cortina_ppe_bridge_req *req,
				 struct cortina_ppe_act *act, u32 *ldpid)
{
	int ret;

	mutex_lock(ppe->l2_lock);
	ret = cortina_ni_l2fe_fdb_lookup_idx(ppe->base, req->tuple.dmac, ldpid);
	mutex_unlock(ppe->l2_lock);
	if (ret < 0 || *ldpid > PPE_LAN_PORT_LDPID_MAX)
		return -EOPNOTSUPP;
	if (req->wan_br &&
	    !cortina_ppe_lan_port_in_bridge(ppe, *ldpid, req->wan_br))
		return -EOPNOTSUPP;

	cortina_ppe_set_lan_port(act, *ldpid, true);
	if (req->vlan_pop)
		ppe_act_set(act, VLAN_VLD, 1);
	return 0;
}

/*
 * A LAN frame to a host on the PON is unknown to the L2FE, which traps it to
 * the CPU. Point the host's FDB entry at the L3FE, as for the router MAC. The
 * entry stays when the pair goes: a routed flow may use it as its next hop,
 * and without a pair the frame still reaches the CPU.
 */
static int cortina_ppe_bridge_us(struct cortina_ppe *ppe,
				 const struct cortina_ppe_bridge_req *req,
				 struct cortina_ppe_act *act, u32 *ldpid)
{
	const u8 *dmac = req->tuple.dmac;
	int ret;

	if (!READ_ONCE(ppe->data_gem))
		return -ENODEV;
	cortina_ppe_set_pon_port(act, READ_ONCE(ppe->data_tcont));
	ret = cortina_ppe_set_us_wan_vlan(ppe, act, req->vid);
	if (ret)
		return ret;

	mutex_lock(ppe->l2_lock);
	if (cortina_ni_l2fe_fdb_lookup_idx(ppe->base, dmac, ldpid) >= 0 &&
	    *ldpid <= PPE_LAN_PORT_LDPID_MAX)
		ret = -EOPNOTSUPP;
	else
		ret = cortina_ni_l2fe_fdb_replace(ppe->base, dmac,
						  CA_NI_RX_L3LAN_LDPID);
	mutex_unlock(ppe->l2_lock);
	*ldpid = CA_NI_RX_L3LAN_LDPID;
	return ret;
}

static int cortina_ppe_bridge_add(struct cortina_ppe *ppe,
				  const struct cortina_ppe_bridge_req *req)
{
	const struct cortina_ppe_tuple *t = &req->tuple;
	struct cortina_ppe_act act = {};
	struct cortina_ppe_flow *flow;
	u32 lan_ldpid = 0;
	int err;

	if (ppe->bridge_count >= PPE_BRIDGE_MAX)
		return -ENOSPC;
	list_for_each_entry(flow, &ppe->bridge_flows, bridge_node)
		if (!memcmp(&flow->tuple, t, sizeof(*t)))
			return -EEXIST;

	err = req->us ? cortina_ppe_bridge_us(ppe, req, &act, &lan_ldpid) :
			cortina_ppe_bridge_ds(ppe, req, &act, &lan_ldpid);
	if (err)
		return err;
	ppe_act_set(&act, CHK_MSK_PTR, PPE_MASK_BRIDGE);

	flow = kzalloc(sizeof(*flow), GFP_KERNEL);
	if (!flow)
		return -ENOMEM;
	err = cortina_ppe_entry_add(ppe, t, &act, &flow->hash_idx,
				    &flow->crc16);
	if (err) {
		kfree(flow);
		return err;
	}
	flow->tuple = *t;
	flow->last_hit = jiffies;
	flow->lan_ldpid = lan_ldpid;
	flow->wan_br = req->wan_br;
	if (flow->wan_br && !req->us && !ppe->wan_bridge)
		cortina_ppe_wan_bridge_set(ppe, true);
	list_add_tail(&flow->bridge_node, &ppe->bridge_flows);
	ppe->bridge_count++;
	ppe->flow_by_idx[flow->hash_idx] = flow;
	ppe->row_occ[flow->hash_idx / PPE_AGE_SLOTS]++;
	atomic_inc(&ppe->stats.installed);

	if (t->ipv6)
		dev_dbg(ppe->dev, "BR INSTALLED idx=%u %pM>%pM %pI6c->%pI6c proto %u port=%u\n",
			flow->hash_idx, t->smac, t->dmac, &t->sip6, &t->dip6,
			t->proto, lan_ldpid);
	else
		dev_dbg(ppe->dev, "BR INSTALLED idx=%u %pM>%pM %pI4h->%pI4h proto %u port=%u\n",
			flow->hash_idx, t->smac, t->dmac, &t->sip, &t->dip,
			t->proto, lan_ldpid);
	return 0;
}

static void cortina_ppe_bridge_work(struct work_struct *work)
{
	struct cortina_ppe *ppe = container_of(work, struct cortina_ppe,
					       bridge_work);
	struct cortina_ppe_bridge_req req[PPE_BRIDGE_PENDING];
	unsigned int i, n;
	bool added = false;

	mutex_lock(&ppe->flow_lock);
	spin_lock_bh(&ppe->bridge_req_lock);
	n = ppe->bridge_req_cnt;
	memcpy(req, ppe->bridge_req, n * sizeof(*req));
	ppe->bridge_req_cnt = 0;
	spin_unlock_bh(&ppe->bridge_req_lock);

	for (i = 0; i < n; i++)
		added |= !cortina_ppe_bridge_add(ppe, &req[i]);
	mutex_unlock(&ppe->flow_lock);

	/* frames of a pair that cannot be offloaded keep coming: back off */
	if (!added)
		WRITE_ONCE(ppe->bridge_hold, jiffies + msecs_to_jiffies(100));
}

/*
 * Drop the host pairs of the PON WAN's bridge @br, or of any when @br is NULL.
 * Those still in use are learned again. A frame that is being forwarded now
 * may carry the old state, so hold learning until it is gone.
 */
static void cortina_ppe_wan_bridge_flush(struct cortina_ppe *ppe,
					 const struct net_device *br)
{
	struct cortina_ppe_flow *e, *tmp;
	bool left = false;

	mutex_lock(&ppe->flow_lock);
	WRITE_ONCE(ppe->bridge_hold, jiffies + msecs_to_jiffies(100));
	spin_lock_bh(&ppe->bridge_req_lock);
	ppe->bridge_req_cnt = 0;
	spin_unlock_bh(&ppe->bridge_req_lock);

	list_for_each_entry_safe(e, tmp, &ppe->bridge_flows, bridge_node) {
		if (e->wan_br && (!br || e->wan_br == br))
			cortina_ppe_flow_free(ppe, e);
		else if (e->wan_br)
			left = true;
	}
	if (ppe->wan_bridge && !left)
		cortina_ppe_wan_bridge_set(ppe, false);
	mutex_unlock(&ppe->flow_lock);
}

/* a frame on the PON side may carry one 802.1Q tag and a PPPoE header */
static bool cortina_ppe_wan_l3_offset(const struct sk_buff *skb, __be16 *proto,
				      unsigned int *off)
{
	const __be16 *next;
	__be16 _next;

	if (*proto == htons(ETH_P_8021Q)) {
		/* the encapsulated protocol follows the TCI */
		next = skb_header_pointer(skb, *off + sizeof(__be16),
					  sizeof(_next), &_next);
		if (!next)
			return false;
		*proto = *next;
		*off += VLAN_HLEN;
	}
	if (*proto == htons(ETH_P_PPP_SES)) {
		next = skb_header_pointer(skb, *off + sizeof(struct pppoe_hdr),
					  sizeof(_next), &_next);
		if (!next)
			return false;
		if (*next == htons(PPP_IP))
			*proto = htons(ETH_P_IP);
		else if (*next == htons(PPP_IPV6))
			*proto = htons(ETH_P_IPV6);
		else
			return false;
		*off += PPPOE_SES_HLEN;
	}
	return true;
}

static void cortina_ppe_bridge_queue(struct cortina_ppe *ppe,
				     const struct sk_buff *skb,
				     struct cortina_ppe_bridge_req *req)
{
	struct cortina_ppe_tuple *t = &req->tuple;
	unsigned int off = ETH_HLEN;
	const struct ethhdr *eth;
	const struct iphdr *iph;
	struct ethhdr _eth;
	struct iphdr _iph;
	bool queued = false;
	unsigned int i;
	__be16 proto;

	if (!READ_ONCE(ppe->install_ok) ||
	    time_before(jiffies, READ_ONCE(ppe->bridge_hold)))
		return;

	eth = skb_header_pointer(skb, 0, sizeof(_eth), &_eth);
	if (!eth || !is_valid_ether_addr(eth->h_dest) ||
	    ether_addr_equal(eth->h_dest, ppe->router_mac))
		return;
	proto = eth->h_proto;
	if (req->wan_br && !cortina_ppe_wan_l3_offset(skb, &proto, &off))
		return;
	if (proto == htons(ETH_P_IP)) {
		iph = skb_header_pointer(skb, off, sizeof(_iph), &_iph);
		if (!iph || iph->version != 4)
			return;
		t->sip = ntohl(iph->saddr);
		t->dip = ntohl(iph->daddr);
		t->proto = iph->protocol;
	} else if (proto == htons(ETH_P_IPV6)) {
		struct ipv6hdr _ip6h;
		const struct ipv6hdr *ip6h;

		ip6h = skb_header_pointer(skb, off, sizeof(_ip6h), &_ip6h);
		if (!ip6h || ip6h->version != 6 ||
		    ipv6_addr_is_multicast(&ip6h->saddr) ||
		    ipv6_addr_is_multicast(&ip6h->daddr))
			return;
		t->ipv6 = true;
		t->sip6 = ip6h->saddr;
		t->dip6 = ip6h->daddr;
		t->proto = ip6h->nexthdr;
	} else {
		return;
	}
	ether_addr_copy(t->dmac, eth->h_dest);
	ether_addr_copy(t->smac, eth->h_source);

	spin_lock(&ppe->bridge_req_lock);
	for (i = 0; i < ppe->bridge_req_cnt; i++)
		if (!memcmp(&ppe->bridge_req[i].tuple, t, sizeof(*t)))
			break;
	if (i == ppe->bridge_req_cnt && i < PPE_BRIDGE_PENDING) {
		ppe->bridge_req[ppe->bridge_req_cnt++] = *req;
		queued = true;
	}
	spin_unlock(&ppe->bridge_req_lock);
	if (queued)
		schedule_work(&ppe->bridge_work);
}

/*
 * Wi-Fi uplink enters the L3FE, not the L2FE, so a bridged frame to a LAN
 * host misses the routed entries and is trapped to the CPU. LAN to Wi-Fi is
 * bridged by the L2FE without the CPU, so conntrack never sees a connection
 * to offload. Learn the host pair from the trapped frame instead, as the
 * L2FE learns addresses: an entry keyed on both MACs and IP addresses
 * that sends every frame of the pair unchanged to the LAN port of its
 * destination. Called from the receive softirq.
 */
void cortina_ppe_bridge_learn(struct cortina_ppe *ppe, const struct sk_buff *skb)
{
	struct cortina_ppe_bridge_req req = { .tuple.bridge = true };

	cortina_ppe_bridge_queue(ppe, skb, &req);
}

/* the VLAN device on the PON WAN @wan that takes the tag of @skb, or NULL */
static struct net_device *cortina_ppe_wan_vlan_rcu(struct net_device *wan,
						   const struct sk_buff *skb,
						   bool *tagged)
{
	const struct vlan_ethhdr *veth;
	struct vlan_ethhdr _veth;

	veth = skb_header_pointer(skb, 0, sizeof(_veth), &_veth);
	*tagged = veth && veth->h_vlan_proto == htons(ETH_P_8021Q);
	if (!*tagged)
		return NULL;
	return __vlan_find_dev_deep_rcu(wan, htons(ETH_P_8021Q),
					ntohs(veth->h_vlan_TCI) & VLAN_VID_MASK);
}

/* the bridge @port is in, or NULL; the entries know no VLAN filtering */
static struct net_device *cortina_ppe_port_bridge_rcu(struct net_device *port)
{
	struct net_device *br = netdev_master_upper_dev_get_rcu(port);

	return br && netif_is_bridge_master(br) && !br_vlan_enabled(br) ?
	       br : NULL;
}

/*
 * Downstream data frames enter the L3FE too. Learn those the PON WAN @wan, or
 * a VLAN device on it, hands to a bridge. The entry takes off the tag that the
 * bridge does not see: the VLAN device's, or the service tag when @popped.
 * A frame that had both stays in software, as does one whose tag no VLAN device
 * takes: the bridge passes that tag on to the client.
 */
void cortina_ppe_wan_bridge_learn(struct cortina_ppe *ppe,
				  struct net_device *wan,
				  const struct sk_buff *skb, bool popped)
{
	struct cortina_ppe_bridge_req req = { .tuple.bridge = true };
	struct net_device *vlan;
	bool tagged;

	rcu_read_lock();
	vlan = cortina_ppe_wan_vlan_rcu(wan, skb, &tagged);
	if (tagged && (!vlan || popped))
		goto out;
	req.wan_br = cortina_ppe_port_bridge_rcu(vlan ?: wan);
	req.vlan_pop = tagged || popped;
	if (req.wan_br)
		cortina_ppe_bridge_queue(ppe, skb, &req);
out:
	rcu_read_unlock();
}

/*
 * A routed or local frame did not come from a LAN port last: skb_iif is then
 * the bridge itself or 0.
 */
struct net_device *cortina_ppe_us_bridge(struct net_device *wan,
					 const struct sk_buff *skb)
{
	struct net_device *vlan, *br, *lan;
	bool tagged;

	if (!cortina_ppe_active())
		return NULL;

	rcu_read_lock();
	vlan = cortina_ppe_wan_vlan_rcu(wan, skb, &tagged);
	br = cortina_ppe_port_bridge_rcu(vlan ?: wan);
	if (br) {
		lan = dev_get_by_index_rcu(dev_net(wan), skb->skb_iif);
		if (!lan || !dsa_user_dev_check(lan) ||
		    netdev_master_upper_dev_get_rcu(lan) != br)
			br = NULL;
	}
	rcu_read_unlock();
	return br;
}
EXPORT_SYMBOL_GPL(cortina_ppe_us_bridge);

/*
 * The action replaces whatever tag the client sent with the one on @skb. It sets
 * priority 0, so a frame with a priority stays in software.
 */
void cortina_ppe_us_bridge_learn(struct net_device *br,
				 const struct sk_buff *skb)
{
	struct cortina_ppe_bridge_req req = {
		.tuple.bridge = true, .wan_br = br, .us = true,
	};
	struct cortina_ppe *ppe = READ_ONCE(cortina_ppe_inst);
	const struct vlan_ethhdr *veth;
	struct vlan_ethhdr _veth;

	veth = skb_header_pointer(skb, 0, sizeof(_veth), &_veth);
	if (!ppe || !veth)
		return;
	if (veth->h_vlan_proto == htons(ETH_P_8021Q)) {
		req.vid = ntohs(veth->h_vlan_TCI);
		if (!req.vid || req.vid & ~VLAN_VID_MASK)
			return;
	}
	cortina_ppe_bridge_queue(ppe, skb, &req);
}
EXPORT_SYMBOL_GPL(cortina_ppe_us_bridge_learn);

/* drop idle pairs and those whose destination moved; caller holds flow_lock */
static void cortina_ppe_bridge_sweep(struct cortina_ppe *ppe)
{
	unsigned long idle = msecs_to_jiffies(PPE_BRIDGE_IDLE_MS);
	struct cortina_ppe_flow *e, *tmp;
	u32 ldpid;

	list_for_each_entry_safe(e, tmp, &ppe->bridge_flows, bridge_node) {
		ldpid = U32_MAX;
		if (time_before(jiffies, e->last_hit + idle)) {
			mutex_lock(ppe->l2_lock);
			if (cortina_ni_l2fe_fdb_lookup_idx(ppe->base, e->tuple.dmac,
							   &ldpid) < 0)
				ldpid = U32_MAX;
			mutex_unlock(ppe->l2_lock);
		}
		if (ldpid != e->lan_ldpid)
			cortina_ppe_flow_free(ppe, e);
	}
}

/* feed FLOW_CLS_STATS lastused from the age re-arms */
static void cortina_ppe_sweep_work(struct work_struct *work)
{
	struct cortina_ppe *ppe = container_of(to_delayed_work(work),
					       struct cortina_ppe, sweep_work);
	unsigned long traffic;
	u32 row, trf;
	int slot;

	mutex_lock(&ppe->flow_lock);
	for (row = 0; row < PPE_AGE_ROWS; row++) {
		if (!ppe->row_occ[row])
			continue;
		if (cortina_ppe_row_sweep(ppe, row, &trf) || !trf)
			continue;

		traffic = trf;
		for_each_set_bit(slot, &traffic, PPE_AGE_SLOTS) {
			struct cortina_ppe_flow *e =
				ppe->flow_by_idx[row * PPE_AGE_SLOTS + slot];

			if (!e)
				continue;
			e->last_hit = jiffies;
			atomic_inc(e->ds ? &ppe->stats.ds_hits :
				   &ppe->stats.us_hits);
		}
		if (!(row & 0x3f))
			cond_resched();
	}
	cortina_ppe_bridge_sweep(ppe);
	mutex_unlock(&ppe->flow_lock);
	schedule_delayed_work(&ppe->sweep_work, msecs_to_jiffies(PPE_SWEEP_MS));
}

static void cortina_ppe_refused_account(struct cortina_ppe *ppe, int err)
{
	if (!err)
		return;
	atomic_inc(&ppe->stats.refused);
	switch (err) {
	case -EOPNOTSUPP:
		atomic_inc(&ppe->stats.refused_unsupp);
		break;
	case -ENOSPC:
		atomic_inc(&ppe->stats.refused_full);
		break;
	case -EEXIST:
		atomic_inc(&ppe->stats.refused_dup);
		break;
	default:
		atomic_inc(&ppe->stats.refused_err);
		break;
	}
}

static void cortina_ppe_wan_encap(struct net_device *dev,
				  struct cortina_ppe_wan_encap *e)
{
	struct net_device_path_ctx ctx = { .dev = dev };
	struct net_device_path_stack stack;
	int i;

	memset(e, 0, sizeof(*e));
	e->vid = -1;
	e->sid = -1;

	rcu_read_lock();
	if (dev_fill_forward_path(&ctx, &stack) >= 0) {
		e->walk_ok = true;
		for (i = 0; i < stack.num_paths; i++) {
			const struct net_device_path *p = &stack.path[i];

			if (p->type == DEV_PATH_VLAN && e->vid < 0) {
				e->vid = p->encap.id;
				e->vproto = p->encap.proto;
			} else if (p->type == DEV_PATH_PPPOE && e->sid < 0) {
				e->sid = p->encap.id;
				ether_addr_copy(e->ac_mac, p->encap.h_dest);
				e->ac_mac_vld = is_valid_ether_addr(p->encap.h_dest);
			}
		}
	}
	rcu_read_unlock();
}

static u16 cortina_ppe_wan_vid(struct net_device *dev)
{
	struct cortina_ppe_wan_encap e;

	if (!dev)
		return 0;
	if (is_vlan_dev(dev))
		return vlan_dev_vlan_id(dev);
	cortina_ppe_wan_encap(dev, &e);
	return e.vid > 0 ? e.vid : 0;
}

/*
 * A tagged WAN is offloadable when the device is the VLAN itself, or a PPPoE
 * device over a single 802.1Q tag whose session and peer MAC are known.
 */
static bool cortina_ppe_wan_vlan_ok(struct net_device *dev, u16 vid,
				    struct cortina_ppe_wan_encap *enc)
{
	if (is_vlan_dev(dev)) {
		memset(enc, 0, sizeof(*enc));
		enc->vid = vid;
		enc->sid = -1;
		return true;
	}
	cortina_ppe_wan_encap(dev, enc);
	return enc->walk_ok && enc->vid == vid &&
	       enc->vproto == htons(ETH_P_8021Q) &&
	       enc->sid >= 0 && enc->sid <= 0xffff && enc->ac_mac_vld;
}

/* is @dev the PON WAN, or a VLAN or PPPoE device on it? */
static bool cortina_ppe_dev_on_pon(const struct net_device *dev)
{
	struct net_device_path_ctx ctx = { .dev = dev };
	struct net_device_path_stack stack;
	bool ret;

	rcu_read_lock();
	ret = dev_fill_forward_path(&ctx, &stack) >= 0 &&
	      cortina_ni_is_pon_wan(ctx.dev);
	rcu_read_unlock();
	return ret;
}

/* what a flow rule asks for, collected before anything is programmed */
struct cortina_ppe_flow_data {
	struct cortina_ppe_tuple	tuple;
	struct net_device		*odev;
	bool				ds;

	bool				nat_addr;
	bool				nat_port;
	u32				nat_ip;
	u16				nat_l4_port;

	u8				dmac[ETH_ALEN];	/* next hop */
	u8				smac[ETH_ALEN];	/* egress device */
	bool				dmac_lo, dmac_hi;
	bool				smac_lo, smac_hi;

	u16				rule_vid;	/* VLAN_PUSH */
	bool				rule_vlan_pop;
	u16				pppoe_sid;	/* PPPOE_PUSH */
	u32				priority;	/* PRIORITY: egress cos */

	/* WAN encapsulation, from the rule or the forward path */
	struct cortina_ppe_wan_encap	wan;
	u16				wan_vid;
	bool				wan_pppoe;

	struct cortina_ppe_wifi_peer	*wifi_peer;
};

/* match keys: 5-tuple, and the direction from the ingress device */
static int cortina_ppe_flow_parse_match(struct flow_rule *rule,
					struct net_device *dev,
					struct cortina_ppe_flow_data *d)
{
	struct flow_match_control control;
	struct flow_match_basic basic;
	struct flow_match_ports ports;
	bool lan_ingress = false;

	if (!flow_rule_match_key(rule, FLOW_DISSECTOR_KEY_CONTROL))
		return -EOPNOTSUPP;
	flow_rule_match_control(rule, &control);
	if (control.key->addr_type != FLOW_DISSECTOR_KEY_IPV4_ADDRS &&
	    control.key->addr_type != FLOW_DISSECTOR_KEY_IPV6_ADDRS)
		return -EOPNOTSUPP;

	if (!flow_rule_match_key(rule, FLOW_DISSECTOR_KEY_BASIC))
		return -EOPNOTSUPP;
	flow_rule_match_basic(rule, &basic);
	if (basic.key->ip_proto != IPPROTO_TCP &&
	    basic.key->ip_proto != IPPROTO_UDP)
		return -EOPNOTSUPP;
	d->tuple.proto = basic.key->ip_proto;

	if (control.key->addr_type == FLOW_DISSECTOR_KEY_IPV6_ADDRS) {
		struct flow_match_ipv6_addrs addrs;

		if (!flow_rule_match_key(rule, FLOW_DISSECTOR_KEY_IPV6_ADDRS))
			return -EOPNOTSUPP;
		flow_rule_match_ipv6_addrs(rule, &addrs);
		d->tuple.sip6 = addrs.key->src;
		d->tuple.dip6 = addrs.key->dst;
		d->tuple.ipv6 = true;
	} else if (flow_rule_match_key(rule, FLOW_DISSECTOR_KEY_IPV4_ADDRS)) {
		struct flow_match_ipv4_addrs addrs;

		flow_rule_match_ipv4_addrs(rule, &addrs);
		d->tuple.sip = be32_to_cpu(addrs.key->src);
		d->tuple.dip = be32_to_cpu(addrs.key->dst);
	}

	if (!flow_rule_match_key(rule, FLOW_DISSECTOR_KEY_PORTS))
		return -EOPNOTSUPP;
	flow_rule_match_ports(rule, &ports);
	d->tuple.sport = be16_to_cpu(ports.key->src);
	d->tuple.dport = be16_to_cpu(ports.key->dst);

	if (flow_rule_match_key(rule, FLOW_DISSECTOR_KEY_META)) {
		struct net_device *idev;
		struct flow_match_meta meta;
		int ret = 0;

		flow_rule_match_meta(rule, &meta);
		idev = dev_get_by_index(dev_net(dev), meta.key->ingress_ifindex);
		if (idev) {
			lan_ingress = netif_is_any_bridge_port(idev) ||
				      netif_is_bridge_master(idev) ||
				      dsa_user_dev_check(idev);
			/* a downstream flow, maybe arriving on a tagged WAN */
			if (!lan_ingress && !cortina_ppe_dev_on_pon(idev)) {
				ret = -EOPNOTSUPP;
			} else if (!lan_ingress) {
				d->wan_vid = cortina_ppe_wan_vid(idev);
				if (d->wan_vid &&
				    !cortina_ppe_wan_vlan_ok(idev, d->wan_vid,
							     &d->wan))
					ret = -EOPNOTSUPP;
			}
			dev_put(idev);
		}
		if (ret)
			return ret;
	}
	d->ds = !lan_ingress;
	return 0;
}

static int cortina_ppe_flow_parse_mangle(const struct flow_action_entry *fa,
					 struct cortina_ppe_flow_data *d)
{
	u32 val = fa->mangle.val, mask = fa->mangle.mask;

	switch (fa->mangle.htype) {
	case FLOW_ACT_MANGLE_HDR_TYPE_IP4:
		/* SNAT upstream, DNAT downstream */
		if (fa->mangle.offset != (d->ds ? offsetof(struct iphdr, daddr) :
						  offsetof(struct iphdr, saddr)))
			return -EOPNOTSUPP;
		d->nat_ip = be32_to_cpu((__force __be32)val);
		d->nat_addr = true;
		return 0;
	case FLOW_ACT_MANGLE_HDR_TYPE_TCP:
	case FLOW_ACT_MANGLE_HDR_TYPE_UDP:
		/* the mangle covers the port word: dport masked in DS, sport in US */
		if (fa->mangle.offset != 0 ||
		    ((__force __be32)mask == ~htonl(0xffff)) != d->ds)
			return -EOPNOTSUPP;
		val = be32_to_cpu((__force __be32)val);
		d->nat_l4_port = d->ds ? val & 0xffff : val >> 16;
		d->nat_port = true;
		return 0;
	case FLOW_ACT_MANGLE_HDR_TYPE_ETH:
		/* next-hop DMAC, and the egress SMAC */
		if (fa->mangle.offset == 0) {
			put_unaligned_le32(val, d->dmac);
			d->dmac_lo = true;
		} else if (fa->mangle.offset == 4 && !(mask & 0xffff)) {
			put_unaligned_le16(val, d->dmac + 4);
			d->dmac_hi = true;
		} else if (fa->mangle.offset == 4 && !(mask & 0xffff0000)) {
			put_unaligned_le16(val >> 16, d->smac);
			d->smac_lo = true;
		} else if (fa->mangle.offset == 8) {
			put_unaligned_le32(val, d->smac + 2);
			d->smac_hi = true;
		}
		return 0;
	default:
		return -EOPNOTSUPP;
	}
}

static int cortina_ppe_flow_parse_actions(struct flow_rule *rule,
					  struct cortina_ppe_flow_data *d)
{
	struct flow_action_entry *fa;
	int i, ret;

	flow_action_for_each(i, fa, &rule->action) {
		switch (fa->id) {
		case FLOW_ACTION_REDIRECT:
			d->odev = fa->dev;
			break;
		case FLOW_ACTION_MANGLE:
			ret = cortina_ppe_flow_parse_mangle(fa, d);
			if (ret)
				return ret;
			break;
		case FLOW_ACTION_CSUM:
			break;
		case FLOW_ACTION_PPPOE_PUSH:
			d->pppoe_sid = fa->pppoe.sid;
			break;
		case FLOW_ACTION_VLAN_PUSH:
			if (fa->vlan.proto != htons(ETH_P_8021Q) || d->rule_vid)
				return -EOPNOTSUPP;
			d->rule_vid = fa->vlan.vid;
			break;
		case FLOW_ACTION_VLAN_POP:
			d->rule_vlan_pop = true;
			break;
		case FLOW_ACTION_PRIORITY:
			/* the 8 VOQs of the egress port, VOQ 7 served first */
			if (fa->priority > 7)
				return -EOPNOTSUPP;
			d->priority = fa->priority;
			break;
		default:
			return -EOPNOTSUPP;
		}
	}
	if (!d->odev)
		return -EOPNOTSUPP;
	/* from the LAN only the PON has an egress action, not another LAN */
	if (!d->ds && !cortina_ppe_dev_on_pon(d->odev))
		return -EOPNOTSUPP;
	if (d->nat_addr != d->nat_port || (d->tuple.ipv6 && d->nat_addr))
		return -EOPNOTSUPP;
	/* IPv4 without NAT: the entry rewrites the address and port it matched */
	if (!d->tuple.ipv6 && !d->nat_addr) {
		d->nat_ip = d->ds ? d->tuple.dip : d->tuple.sip;
		d->nat_l4_port = d->ds ? d->tuple.dport : d->tuple.sport;
	}
	return 0;
}

/*
 * The WAN tag comes from the rule (a VLAN push upstream, a pop with a VLAN
 * match downstream) or from walking the upstream egress device; a PPPoE
 * session from the rule or from a PPPoE device in the forward path.
 */
static int cortina_ppe_flow_wan_encap(struct cortina_ppe *ppe,
				      struct flow_rule *rule,
				      struct cortina_ppe_flow_data *d)
{
	struct cortina_ppe_wan_encap *wan = &d->wan;
	u16 armed_sid;

	if (d->rule_vid) {
		d->wan_vid = d->rule_vid;
		wan->vid = d->rule_vid;
		wan->vproto = htons(ETH_P_8021Q);
		wan->sid = d->pppoe_sid ? d->pppoe_sid : -1;
		wan->walk_ok = true;
	} else if (d->ds && d->rule_vlan_pop &&
		   flow_rule_match_key(rule, FLOW_DISSECTOR_KEY_VLAN)) {
		struct flow_match_vlan mv;

		flow_rule_match_vlan(rule, &mv);
		d->wan_vid = mv.key->vlan_id;
		wan->vid = mv.key->vlan_id;
		wan->vproto = htons(ETH_P_8021Q);
		wan->walk_ok = true;
		if (flow_rule_match_key(rule, FLOW_DISSECTOR_KEY_PPPOE)) {
			struct flow_match_pppoe mp;

			flow_rule_match_pppoe(rule, &mp);
			wan->sid = ntohs(mp.key->session_id);
		}
	}
	if (!d->ds && !d->wan_vid) {
		d->wan_vid = cortina_ppe_wan_vid(d->odev);
		if (d->wan_vid &&
		    !cortina_ppe_wan_vlan_ok(d->odev, d->wan_vid, wan))
			return -EOPNOTSUPP;
	}
	if ((d->rule_vid || d->rule_vlan_pop) &&
	    (!d->wan_vid || (d->rule_vid && d->rule_vid != d->wan_vid)))
		return -EOPNOTSUPP;
	/* a tag found only by walking the device needs the rule to edit it */
	if (d->wan_vid && wan->sid < 0 && !d->rule_vid && !d->rule_vlan_pop)
		return -EOPNOTSUPP;

	if (d->wan_vid && wan->sid >= 0) {
		d->wan_pppoe = true;
		if (d->pppoe_sid && d->pppoe_sid != wan->sid)
			return -EOPNOTSUPP;
		if (!d->ds && !d->pppoe_sid)
			d->pppoe_sid = wan->sid;
	}

	/*
	 * The PPPoE header is pushed upstream only; while a session is armed,
	 * an upstream flow without the push is left in software.
	 */
	armed_sid = d->wan_pppoe ? wan->sid : READ_ONCE(ppe->pppoe_session);
	if (d->ds && d->pppoe_sid)
		return -EOPNOTSUPP;
	if (!d->ds && !d->pppoe_sid && armed_sid)
		return -EOPNOTSUPP;
	return 0;
}

static struct cortina_ppe_wifi_peer *
cortina_ppe_wifi_peer_find(struct cortina_ppe *ppe, struct net_device *dev,
			   const u8 *addr)
{
	struct cortina_ppe_wifi_peer *peer;

	list_for_each_entry(peer, &ppe->wifi_peers, list)
		if (peer->dev == dev && ether_addr_equal(peer->addr, addr))
			return peer;
	return NULL;
}

/*
 * DS to a client of an offloaded radio: egress to the radio's QM CPU port,
 * with the Wi-Fi port number as metadata for the packet engine. Only for a
 * client whose route the packet engine has armed; the rest stay in software.
 */
static int cortina_ppe_set_wifi_egress(struct cortina_ppe *ppe,
				       struct cortina_ppe_act *act,
				       struct cortina_ppe_flow_data *d)
{
	struct cortina_ppe_wifi_peer *peer;
	int id, lut;

	id = cortina_ni_wifi_id(ppe->dev, d->odev);
	if (id <= 0)
		return -EOPNOTSUPP;
	peer = cortina_ppe_wifi_peer_find(ppe, d->odev, d->dmac);
	if (!peer)
		return -EOPNOTSUPP;

	mutex_lock(ppe->l2_lock);
	lut = cortina_ni_l2fe_fdb_lookup_idx(ppe->base, d->dmac, NULL);
	mutex_unlock(ppe->l2_lock);
	if (lut < 0)
		return -EOPNOTSUPP;

	cortina_ppe_set_ds_egress(act, peer->ldpid, d->wan_vid, false);
	ppe_act_set(act, MDATA_VLD, 1);
	ppe_act_set(act, MDATA, id);
	d->wifi_peer = peer;
	return lut;
}

/*
 * Set (@ldpid != 0) or clear the route of Wi-Fi client @addr of @dev, or of
 * every client of @dev when @addr is NULL. The flows to a client are removed
 * on any change: its next frames take the software path, which offloads the
 * flow again with the new route.
 *
 * A routed client's uplink enters the L2FE on lspid 0x12, a CPU lport whose
 * ldpid lands on a QM CPU port nobody polls. A static FDB entry on the radio's
 * port keeps the L2FE from learning the client there, and bridges LAN frames
 * to the client straight to the packet engine, which finds the peer by the
 * destination address.
 */
int cortina_ppe_wifi_peer_route(struct cortina_ppe *ppe, struct net_device *dev,
				const u8 *addr, unsigned int ldpid)
{
	struct cortina_ppe_wifi_peer *peer, *tmp;
	u32 idx;

	mutex_lock(&ppe->flow_lock);
	list_for_each_entry_safe(peer, tmp, &ppe->wifi_peers, list) {
		if (peer->dev != dev || (addr && !ether_addr_equal(peer->addr, addr)))
			continue;
		for (idx = 0; idx < PPE_ENTRIES; idx++) {
			struct cortina_ppe_flow *e = ppe->flow_by_idx[idx];

			if (e && e->wifi_peer == peer)
				cortina_ppe_flow_free(ppe, e);
		}
		mutex_lock(ppe->l2_lock);
		cortina_ni_l2fe_fdb_del(ppe->base, peer->addr);
		mutex_unlock(ppe->l2_lock);
		list_del(&peer->list);
		kfree(peer);
	}
	if (addr && ldpid) {
		peer = kzalloc(sizeof(*peer), GFP_KERNEL);
		if (!peer) {
			mutex_unlock(&ppe->flow_lock);
			return -ENOMEM;
		}
		peer->dev = dev;
		ether_addr_copy(peer->addr, addr);
		peer->ldpid = ldpid;
		list_add_tail(&peer->list, &ppe->wifi_peers);
		mutex_lock(ppe->l2_lock);
		if (cortina_ni_l2fe_fdb_replace(ppe->base, addr, ldpid))
			dev_warn(ppe->dev, "wifi: no FDB entry for %pM\n", addr);
		mutex_unlock(ppe->l2_lock);
	}
	mutex_unlock(&ppe->flow_lock);
	return 0;
}

/* the action entry, and the WAN MAC and FDB next hop it refers to */
static int cortina_ppe_flow_build(struct cortina_ppe *ppe,
				  struct cortina_ppe_flow_data *d,
				  struct cortina_ppe_act *act)
{
	int lut;

	if (!d->tuple.ipv6) {
		ppe_act_set(act, IP_ADDR_VLD, 1);
		ppe_act_set(act, IP_TYPE, d->ds);
		ppe_act_set(act, IP_ADDR, d->nat_ip);
		ppe_act_set(act, L4_PORT, d->nat_l4_port);
	}

	if (!d->ds) {
		if (d->smac_lo && d->smac_hi && is_valid_ether_addr(d->smac)) {
			unsigned long flags;
			int err;

			spin_lock_irqsave(&ppe->reg_lock, flags);
			err = cortina_ppe_wan_mac_set(ppe, d->smac);
			spin_unlock_irqrestore(&ppe->reg_lock, flags);
			if (err)
				return -EOPNOTSUPP;
		}
		if (cortina_ppe_set_us_egress(ppe, act, d->pppoe_sid) ||
		    cortina_ppe_set_us_wan_vlan(ppe, act, d->wan_vid))
			return -EOPNOTSUPP;
	}

	ppe_act_set(act, TTL_DEC, 1);
	if (d->ds)
		ppe_act_set(act, TTL_ZERO_DROP, 1);
	if (d->priority) {
		ppe_act_set(act, COS_UPDATE_EN, 1);
		ppe_act_set(act, COS, d->priority);
	}

	if (!d->dmac_lo || !d->dmac_hi)
		return -EOPNOTSUPP;
	/* tagged PPPoE upstream: a zero next hop means the session peer */
	if (d->wan_pppoe && d->wan.ac_mac_vld && is_zero_ether_addr(d->dmac)) {
		if (d->ds)
			return -EOPNOTSUPP;
		ether_addr_copy(d->dmac, d->wan.ac_mac);
	}
	if (!is_valid_ether_addr(d->dmac))
		return -EOPNOTSUPP;

	if (!d->ds) {
		mutex_lock(ppe->l2_lock);
		lut = cortina_ni_l2fe_fdb_add_idx(ppe->base, d->dmac,
						  CA_NI_RX_L3WAN_LDPID);
		mutex_unlock(ppe->l2_lock);
		if (lut < 0)
			return -EOPNOTSUPP;
	} else if (IS_ENABLED(CONFIG_CORTINA_NI_WIFI) && d->odev->ieee80211_ptr) {
		lut = cortina_ppe_set_wifi_egress(ppe, act, d);
		if (lut < 0)
			return lut;
	} else {
		u32 lan_ldpid = 0;

		mutex_lock(ppe->l2_lock);
		lut = cortina_ni_l2fe_fdb_lookup_idx(ppe->base, d->dmac,
						     &lan_ldpid);
		mutex_unlock(ppe->l2_lock);
		if (lut < 0 || lan_ldpid > PPE_LAN_PORT_LDPID_MAX)
			return -EOPNOTSUPP;
		cortina_ppe_set_ds_egress(act, lan_ldpid, d->wan_vid, true);
	}
	ppe_act_set(act, MAC_DA_IDX, lut);
	ppe_act_set(act, MAC_DA_IDX_VLD, 1);
	return 0;
}

static int cortina_ppe_flow_commit(struct cortina_ppe *ppe,
				   struct flow_cls_offload *f,
				   const struct cortina_ppe_bind *bind,
				   const struct cortina_ppe_flow_data *d,
				   const struct cortina_ppe_act *act)
{
	struct cortina_ppe_flow *flow;
	int err;

	flow = kzalloc(sizeof(*flow), GFP_KERNEL);
	if (!flow)
		return -ENOMEM;
	flow->cookie = f->cookie;
	flow->block = bind->block;
	flow->last_hit = jiffies;
	flow->tuple = d->tuple;
	flow->pppoe_sid = d->pppoe_sid;
	flow->ds = d->ds;
	flow->wifi_peer = d->wifi_peer;

	err = cortina_ppe_entry_add(ppe, &d->tuple, act, &flow->hash_idx,
				    &flow->crc16);
	if (err)
		goto free;

	err = rhashtable_insert_fast(&ppe->flow_table, &flow->node,
				     cortina_ppe_ht_params);
	if (err) {
		cortina_ppe_entry_del(ppe, flow->hash_idx, flow->crc16);
		goto free;
	}
	ppe->flow_by_idx[flow->hash_idx] = flow;
	ppe->row_occ[flow->hash_idx / PPE_AGE_SLOTS]++;
	atomic_inc(&ppe->stats.installed);
	if (d->ds)
		atomic_inc(&ppe->stats.ds_installed);

	if (d->tuple.ipv6)
		dev_dbg(ppe->dev,
			"%s INSTALLED idx=%u crc16=%04x [%pI6c]:%u->[%pI6c]:%u proto=%u pppoe=%#x\n",
			d->ds ? "DS" : "US", flow->hash_idx, flow->crc16,
			&d->tuple.sip6, d->tuple.sport,
			&d->tuple.dip6, d->tuple.dport,
			d->tuple.proto, d->pppoe_sid);
	else
		dev_dbg(ppe->dev,
			"%s INSTALLED idx=%u crc16=%04x %pI4h:%u->%pI4h:%u proto=%u pppoe=%#x\n",
			d->ds ? "DS" : "US", flow->hash_idx, flow->crc16,
			&d->tuple.sip, d->tuple.sport,
			&d->tuple.dip, d->tuple.dport,
			d->tuple.proto, d->pppoe_sid);
	return 0;

free:
	kfree(flow);
	return err;
}

static int cortina_ppe_flow_replace(struct cortina_ppe *ppe,
				    struct flow_cls_offload *f,
				    const struct cortina_ppe_bind *bind)
{
	struct flow_rule *rule = flow_cls_offload_flow_rule(f);
	struct cortina_ppe_flow_data d = {
		.wan = { .vid = -1, .sid = -1 },
	};
	struct cortina_ppe_act act = {};
	int err;

	if (!ppe->install_ok)
		return -EOPNOTSUPP;
	if (rhashtable_lookup_fast(&ppe->flow_table, &f->cookie,
				   cortina_ppe_ht_params))
		return -EEXIST;

	err = cortina_ppe_flow_parse_match(rule, bind->dev, &d);
	if (err)
		return err;
	if (d.ds && !ppe->ds_armed)
		return -EOPNOTSUPP;

	err = cortina_ppe_flow_parse_actions(rule, &d);
	if (!err)
		err = cortina_ppe_flow_wan_encap(ppe, rule, &d);
	if (!err)
		err = cortina_ppe_flow_build(ppe, &d, &act);
	if (err)
		return err;

	return cortina_ppe_flow_commit(ppe, f, bind, &d, &act);
}

static int cortina_ppe_flow_destroy(struct cortina_ppe *ppe,
				    struct flow_cls_offload *f)
{
	struct cortina_ppe_flow *entry;

	entry = rhashtable_lookup_fast(&ppe->flow_table, &f->cookie,
				       cortina_ppe_ht_params);
	if (!entry)
		return -ENOENT;
	cortina_ppe_flow_free(ppe, entry);
	return 0;
}

static int cortina_ppe_flow_stats(struct cortina_ppe *ppe,
				  struct flow_cls_offload *f)
{
	struct cortina_ppe_flow *entry;

	entry = rhashtable_lookup_fast(&ppe->flow_table, &f->cookie,
				       cortina_ppe_ht_params);
	if (!entry)
		return -ENOENT;
	f->stats.lastused = entry->last_hit;
	return 0;
}

static int cortina_ppe_block_cb(enum tc_setup_type type, void *type_data,
				void *cb_priv)
{
	const struct cortina_ppe_bind *bind = cb_priv;
	struct cortina_ppe *ppe = bind->ppe;
	struct flow_cls_offload *f = type_data;
	int err;

	if (type != TC_SETUP_CLSFLOWER)
		return -EOPNOTSUPP;

	mutex_lock(&ppe->flow_lock);
	switch (f->command) {
	case FLOW_CLS_REPLACE:
		err = cortina_ppe_flow_replace(ppe, f, bind);
		cortina_ppe_refused_account(ppe, err);
		break;
	case FLOW_CLS_DESTROY:
		err = cortina_ppe_flow_destroy(ppe, f);
		break;
	case FLOW_CLS_STATS:
		err = cortina_ppe_flow_stats(ppe, f);
		break;
	default:
		err = -EOPNOTSUPP;
		break;
	}
	mutex_unlock(&ppe->flow_lock);
	return err;
}

static void cortina_ppe_bind_release(void *cb_priv)
{
	kfree(cb_priv);
}

static bool cortina_ppe_block_bound(struct cortina_ppe *ppe,
				    const struct flow_block *block)
{
	struct flow_block_cb *block_cb;

	list_for_each_entry(block_cb, &ppe->block_cb_list, driver_list) {
		const struct cortina_ppe_bind *bind = block_cb->cb_priv;

		if (bind->block == block)
			return true;
	}
	return false;
}

static int cortina_ppe_setup_block(struct cortina_ppe *ppe,
				   struct net_device *dev,
				   struct flow_block_offload *f)
{
	flow_setup_cb_t *cb = cortina_ppe_block_cb;
	struct cortina_ppe_bind *bind;
	struct flow_block_cb *block_cb;

	if (f->binder_type != FLOW_BLOCK_BINDER_TYPE_CLSACT_INGRESS)
		return -EOPNOTSUPP;

	f->driver_block_list = &ppe->block_cb_list;

	switch (f->command) {
	case FLOW_BLOCK_BIND:
		block_cb = flow_block_cb_lookup(f->block, cb, dev);
		if (block_cb) {
			flow_block_cb_incref(block_cb);
			return 0;
		}
		bind = kzalloc(sizeof(*bind), GFP_KERNEL);
		if (!bind)
			return -ENOMEM;
		bind->ppe = ppe;
		bind->dev = dev;
		bind->block = f->block;
		block_cb = flow_block_cb_alloc(cb, dev, bind,
					       cortina_ppe_bind_release);
		if (IS_ERR(block_cb)) {
			kfree(bind);
			return PTR_ERR(block_cb);
		}
		flow_block_cb_incref(block_cb);
		flow_block_cb_add(block_cb, f);
		list_add_tail(&block_cb->driver_list, &ppe->block_cb_list);
		return 0;
	case FLOW_BLOCK_UNBIND:
		block_cb = flow_block_cb_lookup(f->block, cb, dev);
		if (!block_cb)
			return -ENOENT;
		if (!flow_block_cb_decref(block_cb)) {
			flow_block_cb_remove(block_cb, f);
			list_del(&block_cb->driver_list);
			/*
			 * nf_tables unbinds a flowtable before freeing its
			 * flows, so DESTROY never arrives: drop the block's
			 * entries when its last device goes.
			 */
			if (!cortina_ppe_block_bound(ppe, f->block)) {
				mutex_lock(&ppe->flow_lock);
				cortina_ppe_flush(ppe, f->block);
				mutex_unlock(&ppe->flow_lock);
			}
		}
		return 0;
	default:
		return -EOPNOTSUPP;
	}
}

/* The shaper follows the data T-CONT: L3 TE port 16 + T-CONT index */
static int cortina_ppe_wan_shaper_apply(struct cortina_ppe *ppe)
{
	u32 tcont = READ_ONCE(ppe->data_tcont);
	u32 port = tcont ? CA_NI_TE_SHP_WAN_PORT0 + tcont : 0;
	int ret = 0;

	lockdep_assert_held(&ppe->flow_lock);
	if (port >= CA_NI_TE_SHP_PORTS)
		port = 0;
	if (ppe->wan_shp_port && ppe->wan_shp_port != port)
		cortina_ni_shaper_set(ppe->base, true, ppe->wan_shp_port, 0);
	if (port)
		ret = cortina_ni_shaper_set(ppe->base, true, port, ppe->wan_rate);
	ppe->wan_shp_port = ret ? 0 : port;
	return ret;
}

static int cortina_ppe_wan_tbf(struct cortina_ppe *ppe, struct net_device *dev,
			       struct tc_tbf_qopt_offload *qopt)
{
	int ret;

	if (dev == ppe->ni_dev || qopt->parent != TC_H_ROOT)
		return -EOPNOTSUPP;
	if (qopt->command != TC_TBF_REPLACE && qopt->command != TC_TBF_DESTROY)
		return -EOPNOTSUPP;

	mutex_lock(&ppe->flow_lock);
	ppe->wan_rate = qopt->command == TC_TBF_REPLACE ?
			qopt->replace_params.rate.rate_bytes_ps : 0;
	ret = cortina_ppe_wan_shaper_apply(ppe);
	mutex_unlock(&ppe->flow_lock);
	return ret;
}

static int cortina_ppe_wan_wred_apply(struct cortina_ppe *ppe)
{
	u32 tcont = READ_ONCE(ppe->data_tcont);
	u32 port = tcont ? CA_NI_TE_SHP_WAN_PORT0 + tcont : 0;
	int ret = 0;

	lockdep_assert_held(&ppe->flow_lock);
	if (port >= CA_NI_TE_SHP_PORTS)
		port = 0;
	if (ppe->wan_wred_port && ppe->wan_wred_port != port)
		cortina_ni_wred_set(ppe->base, true, ppe->wan_wred_port, 0,
				    0, 0, 0);
	if (port)
		ret = cortina_ni_wred_set(ppe->base, true, port,
					  ppe->wan_wred_en ? 1 : 0,
					  ppe->wan_wred_min, ppe->wan_wred_max,
					  ppe->wan_wred_prob);
	ppe->wan_wred_port = (ret || !ppe->wan_wred_en) ? 0 : port;
	return ret;
}

static int cortina_ppe_wan_red(struct cortina_ppe *ppe, struct net_device *dev,
			       struct tc_red_qopt_offload *qopt)
{
	const struct tc_red_qopt_offload_params *p = &qopt->set;
	int ret;

	if (dev == ppe->ni_dev || qopt->parent != TC_H_ROOT)
		return -EOPNOTSUPP;
	if (qopt->command != TC_RED_REPLACE && qopt->command != TC_RED_DESTROY)
		return -EOPNOTSUPP;
	if (qopt->command == TC_RED_REPLACE && (p->is_ecn || p->is_nodrop))
		return -EOPNOTSUPP;

	mutex_lock(&ppe->flow_lock);
	if (qopt->command == TC_RED_REPLACE) {
		ppe->wan_wred_en = true;
		ppe->wan_wred_min = p->min;
		ppe->wan_wred_max = p->max;
		ppe->wan_wred_prob = p->probability;
	} else {
		ppe->wan_wred_en = false;
	}
	ret = cortina_ppe_wan_wred_apply(ppe);
	if (ret)
		ppe->wan_wred_en = false;
	mutex_unlock(&ppe->flow_lock);
	return ret;
}

/*
 * ndo_setup_tc of the NI netdev (which the DSA LAN ports forward to) and of
 * the GPON WAN netdev: both feed the one engine.
 */
int cortina_ppe_setup_tc(struct net_device *dev, enum tc_setup_type type,
			 void *type_data)
{
	struct cortina_ppe *ppe = READ_ONCE(cortina_ppe_inst);

	if (!ppe)
		return -EOPNOTSUPP;

	switch (type) {
	case TC_SETUP_BLOCK:
	case TC_SETUP_FT:
		return cortina_ppe_setup_block(ppe, dev, type_data);
	case TC_SETUP_QDISC_TBF:
		return cortina_ppe_wan_tbf(ppe, dev, type_data);
	case TC_SETUP_QDISC_RED:
		return cortina_ppe_wan_red(ppe, dev, type_data);
	default:
		return -EOPNOTSUPP;
	}
}
EXPORT_SYMBOL_GPL(cortina_ppe_setup_tc);

/* ---- NI and GPON interface ---- */

bool cortina_ppe_active(void)
{
	return !!READ_ONCE(cortina_ppe_inst);
}
EXPORT_SYMBOL_GPL(cortina_ppe_active);

void cortina_ppe_wan_bridge_reset(void)
{
	struct cortina_ppe *ppe = READ_ONCE(cortina_ppe_inst);

	if (ppe)
		cortina_ppe_wan_bridge_flush(ppe, NULL);
}
EXPORT_SYMBOL_GPL(cortina_ppe_wan_bridge_reset);

void cortina_ppe_wan_path_set(u16 gem_id, u8 tcont_idx)
{
	struct cortina_ppe *ppe = READ_ONCE(cortina_ppe_inst);

	if (!ppe)
		return;
	WRITE_ONCE(ppe->data_gem, gem_id);
	WRITE_ONCE(ppe->data_tcont, tcont_idx);
	cortina_ppe_wan_bridge_flush(ppe, NULL);
	if (!gem_id && READ_ONCE(ppe->pppoe_session)) {
		mutex_lock(&ppe->flow_lock);
		cortina_ppe_set_session(ppe, 0);
		mutex_unlock(&ppe->flow_lock);
	}
	if (READ_ONCE(ppe->wan_rate) || READ_ONCE(ppe->wan_wred_en)) {
		mutex_lock(&ppe->flow_lock);
		if (ppe->wan_rate)
			cortina_ppe_wan_shaper_apply(ppe);
		if (ppe->wan_wred_en)
			cortina_ppe_wan_wred_apply(ppe);
		mutex_unlock(&ppe->flow_lock);
	}
}
EXPORT_SYMBOL_GPL(cortina_ppe_wan_path_set);

void cortina_ppe_router_mac_set(struct cortina_ppe *ppe, const u8 *mac)
{
	if (!ppe || !mac)
		return;
	ether_addr_copy(ppe->router_mac, mac);
	ppe->router_mac_valid = true;
}

void cortina_ppe_stats(struct cortina_ppe *ppe, u64 out[CA_L3FE_STAT_COUNT])
{
	memset(out, 0, sizeof(u64) * CA_L3FE_STAT_COUNT);
	if (!ppe)
		return;
	out[CA_L3FE_FLOWS_RESIDENT] = atomic_read(&ppe->stats.installed);
	out[CA_L3FE_DS_FLOWS_RESIDENT] = atomic_read(&ppe->stats.ds_installed);
	out[CA_L3FE_US_HITS] = atomic_read(&ppe->stats.us_hits);
	out[CA_L3FE_DS_HITS] = atomic_read(&ppe->stats.ds_hits);
	out[CA_L3FE_FLOWS_REFUSED] = atomic_read(&ppe->stats.refused);
	out[CA_L3FE_REFUSED_UNSUPPORTED] = atomic_read(&ppe->stats.refused_unsupp);
	out[CA_L3FE_REFUSED_TABLE_FULL] = atomic_read(&ppe->stats.refused_full);
	out[CA_L3FE_REFUSED_DUPLICATE] = atomic_read(&ppe->stats.refused_dup);
	out[CA_L3FE_REFUSED_ERROR] = atomic_read(&ppe->stats.refused_err);
}

/*
 * A PPPoE session ends with its PPP device: clear it and its flows. Host pairs
 * of a bridged PON WAN go when a port leaves the bridge.
 */
static int cortina_ppe_netdev_event(struct notifier_block *nb,
				    unsigned long event, void *ptr)
{
	struct cortina_ppe *ppe = container_of(nb, struct cortina_ppe, ppp_nb);
	struct net_device *dev = netdev_notifier_info_to_dev(ptr);

	if (event == NETDEV_CHANGEUPPER) {
		struct netdev_notifier_changeupper_info *info = ptr;

		if (!info->linking && netif_is_bridge_master(info->upper_dev))
			cortina_ppe_wan_bridge_flush(ppe, info->upper_dev);
		return NOTIFY_DONE;
	}
	if (event != NETDEV_DOWN || dev->type != ARPHRD_PPP)
		return NOTIFY_DONE;
	if (READ_ONCE(ppe->pppoe_session)) {
		mutex_lock(&ppe->flow_lock);
		cortina_ppe_set_session(ppe, 0);
		mutex_unlock(&ppe->flow_lock);
	}
	return NOTIFY_DONE;
}

/* hardware forwarding: hash lookups, router MACs, the IPoE and DS L3-IFs */
static void cortina_ppe_hw_setup(struct cortina_ppe *ppe)
{
	unsigned long flags;
	int ret;

	if (cortina_ppe_classify_setup(ppe))
		dev_warn(ppe->dev, "classify setup timed out\n");

	ret = cortina_ppe_l3_forward_enable(ppe);
	if (!ret) {
		spin_lock_irqsave(&ppe->reg_lock, flags);
		ret = cortina_ppe_l3if_set(ppe, PPE_IPOE_L3IF_IDX,
					   PPE_WAN_AN_SEL, 0);
		spin_unlock_irqrestore(&ppe->reg_lock, flags);
	}
	if (ret) {
		dev_warn(ppe->dev, "forwarding setup failed (%d)\n", ret);
		return;
	}
	if (cortina_ppe_arm_ds(ppe))
		dev_warn(ppe->dev, "DS setup failed, upstream only\n");
	ppe->install_ok = true;
}

#if IS_ENABLED(CONFIG_IP_MROUTE)
static void cortina_ppe_mcast_uninstall(struct cortina_ppe *ppe,
					struct cortina_ppe_mcast *r)
{
	if (r->flow) {
		cortina_ppe_flow_free(ppe, r->flow);
		r->flow = NULL;
	}
	if (r->mce_slot >= 0) {
		mutex_lock(ppe->l2_lock);
		cortina_ni_mce_set(ppe->ni, CA_NI_MC_L3_BASE + r->mce_slot, 0);
		mutex_unlock(ppe->l2_lock);
		clear_bit(r->mce_slot, ppe->mcast_mce_used);
		r->mce_slot = -1;
	}
	r->wan_vid = 0;
}

static u8 cortina_ppe_mdb_port_mask(struct cortina_ni *ni, const u8 *mac)
{
	unsigned long flags;
	u8 mask = 0;
	int i;

	spin_lock_irqsave(&ni->mdb_lock, flags);
	for (i = 0; i < CA_NI_MC_DSA_GROUPS; i++) {
		if (ni->mdb[i].active &&
		    ether_addr_equal(ni->mdb[i].mac, mac)) {
			mask = ni->mdb[i].port_mask;
			break;
		}
	}
	spin_unlock_irqrestore(&ni->mdb_lock, flags);
	return mask;
}

static bool cortina_ppe_mcast_wan_iif(struct cortina_ppe *ppe, u16 parent,
				      u16 *wan_vid)
{
	struct net_device *iif_dev;
	bool ok;

	if (parent >= MAXVIFS || !ppe->mcast_vifs[parent])
		return false;

	iif_dev = dev_get_by_index(&init_net, ppe->mcast_vifs[parent]);
	if (!iif_dev)
		return false;

	ok = iif_dev != ppe->ni_dev && !netif_is_bridge_master(iif_dev) &&
	     !dsa_user_dev_check(iif_dev) && !iif_dev->ieee80211_ptr;
	*wan_vid = ok ? cortina_ppe_wan_vid(iif_dev) : 0;
	dev_put(iif_dev);
	return ok;
}

static u8 cortina_ppe_mcast_lan_mask(struct cortina_ppe *ppe,
				     const struct cortina_ppe_mcast *r,
				     bool *cpu_needed)
{
	struct cortina_ni *ni = ppe->ni;
	u8 lan_mask = 0;
	int vif;

	*cpu_needed = false;
	for (vif = 0; vif < MAXVIFS; vif++) {
		struct net_device *odev;

		if (r->ttls[vif] == 0 || r->ttls[vif] == 255 ||
		    !ppe->mcast_vifs[vif])
			continue;

		odev = dev_get_by_index(&init_net, ppe->mcast_vifs[vif]);
		if (!odev)
			continue;

		if (dsa_user_dev_check(odev)) {
			struct dsa_port *dp = dsa_port_from_netdev(odev);

			if (!IS_ERR(dp) && ni->ds && dp->ds == ni->ds &&
			    dp->index < CA_NI_DSA_USER_PORTS)
				lan_mask |= BIT(dp->index);
			else
				*cpu_needed = true;
		} else if (netif_is_bridge_master(odev)) {
			u8 mask = cortina_ppe_mdb_port_mask(ni, r->grp_mac);

			if (mask & BIT(CA_NI_DSA_CPU_PORT))
				*cpu_needed = true;
			lan_mask |= mask & GENMASK(CA_NI_DSA_USER_PORTS - 1, 0);
		} else {
			*cpu_needed = true;
		}
		dev_put(odev);
	}
	return lan_mask;
}

static void cortina_ppe_mcast_sync_route(struct cortina_ppe *ppe,
					 struct cortina_ppe_mcast *r)
{
	struct cortina_ppe_tuple tuple = {};
	struct cortina_ppe_act act = {};
	struct cortina_ppe_flow *flow;
	bool cpu_needed = false;
	u16 wan_vid = 0;
	u8 lan_mask;
	int slot, err;

	if (!ppe->install_ok || !ppe->ds_armed || !r->origin ||
	    !ipv4_is_multicast(htonl(r->group)) ||
	    !cortina_ppe_mcast_wan_iif(ppe, r->parent, &wan_vid)) {
		cortina_ppe_mcast_uninstall(ppe, r);
		return;
	}

	lan_mask = cortina_ppe_mcast_lan_mask(ppe, r, &cpu_needed);
	if (cpu_needed || !lan_mask) {
		cortina_ppe_mcast_uninstall(ppe, r);
		return;
	}

	if (r->mce_slot < 0) {
		slot = find_first_zero_bit(ppe->mcast_mce_used,
					   CA_NI_MC_L3_GROUPS);
		if (slot >= CA_NI_MC_L3_GROUPS)
			return;
		set_bit(slot, ppe->mcast_mce_used);
		r->mce_slot = slot;
	}

	mutex_lock(ppe->l2_lock);
	cortina_ni_mce_set(ppe->ni, CA_NI_MC_L3_BASE + r->mce_slot, lan_mask);
	mutex_unlock(ppe->l2_lock);

	if (r->flow) {
		if (r->wan_vid == wan_vid)
			return;
		cortina_ppe_flow_free(ppe, r->flow);
		r->flow = NULL;
	}

	tuple.sip = r->origin;
	tuple.dip = r->group;
	tuple.proto = IPPROTO_UDP;
	tuple.mcast = true;

	ppe_act_set(&act, MRR_VLD, 1);
	ppe_act_set(&act, MCGID, CA_NI_MC_L3_BASE + r->mce_slot);
	ppe_act_set(&act, MC, 1);
	ppe_act_set(&act, DPID_VLD, 1);
	ppe_act_set(&act, PERMIT, 1);
	ppe_act_set(&act, DPID_PRI, 1);
	ppe_act_set(&act, DEEPQ, 1);
	ppe_act_set(&act, L3_IF_VLD, 1);
	ppe_act_set(&act, EGR_L3_IF, PPE_LAN_L3IF_IDX);
	ppe_act_set(&act, IGR_L3_IF, PPE_IPOE_L3IF_IDX);
	ppe_act_set(&act, L3_IF_CNT_EN, 1);
	ppe_act_set(&act, TTL_DEC, 1);
	ppe_act_set(&act, TTL_ZERO_DROP, 1);
	if (wan_vid)
		ppe_act_set(&act, VLAN_VLD, 1);
	ppe_act_set(&act, CHK_MSK_PTR, PPE_MASK_MCAST);
	ppe_act_set(&act, CACHE_CTRL, 1);

	flow = kzalloc(sizeof(*flow), GFP_KERNEL);
	if (!flow)
		return;
	flow->tuple = tuple;
	flow->last_hit = jiffies;
	flow->ds = true;

	err = cortina_ppe_entry_add(ppe, &tuple, &act, &flow->hash_idx,
				    &flow->crc16);
	if (err) {
		kfree(flow);
		return;
	}
	err = cortina_ppe_age_set(ppe, flow->hash_idx, PPE_AGE_STATIC);
	if (err) {
		cortina_ppe_entry_del(ppe, flow->hash_idx, flow->crc16);
		kfree(flow);
		return;
	}

	ppe->flow_by_idx[flow->hash_idx] = flow;
	ppe->row_occ[flow->hash_idx / PPE_AGE_SLOTS]++;
	atomic_inc(&ppe->stats.installed);
	atomic_inc(&ppe->stats.ds_installed);
	r->flow = flow;
	r->wan_vid = wan_vid;
	dev_dbg(ppe->dev, "MC INSTALLED idx=%u %pI4h->%pI4h mask=%#x\n",
		flow->hash_idx, &r->origin, &r->group, lan_mask);
}

static struct cortina_ppe_mcast *
cortina_ppe_mcast_find(struct cortina_ppe *ppe, u32 origin, u32 group)
{
	struct cortina_ppe_mcast *r;

	list_for_each_entry(r, &ppe->mcast_routes, list)
		if (r->origin == origin && r->group == group)
			return r;
	return NULL;
}

static void cortina_ppe_mcast_handle_evt(struct cortina_ppe *ppe,
					 const struct cortina_ppe_mcast_evt *ev)
{
	struct cortina_ppe_mcast *r, *tmp;

	switch (ev->type) {
	case FIB_EVENT_VIF_ADD:
		if (ev->vif < MAXVIFS) {
			ppe->mcast_vifs[ev->vif] = ev->ifindex;
			list_for_each_entry(r, &ppe->mcast_routes, list)
				cortina_ppe_mcast_sync_route(ppe, r);
		}
		break;
	case FIB_EVENT_VIF_DEL:
		if (ev->vif < MAXVIFS) {
			ppe->mcast_vifs[ev->vif] = 0;
			list_for_each_entry_safe(r, tmp, &ppe->mcast_routes,
						 list) {
				if (r->parent == ev->vif) {
					cortina_ppe_mcast_uninstall(ppe, r);
					list_del(&r->list);
					kfree(r);
				} else {
					cortina_ppe_mcast_sync_route(ppe, r);
				}
			}
		}
		break;
	case FIB_EVENT_ENTRY_ADD:
	case FIB_EVENT_ENTRY_REPLACE:
		r = cortina_ppe_mcast_find(ppe, ev->origin, ev->group);
		if (!r) {
			r = kzalloc(sizeof(*r), GFP_KERNEL);
			if (!r)
				break;
			r->origin = ev->origin;
			r->group = ev->group;
			ip_eth_mc_map(htonl(ev->group), r->grp_mac);
			r->mce_slot = -1;
			list_add_tail(&r->list, &ppe->mcast_routes);
		}
		r->parent = ev->vif;
		memcpy(r->ttls, ev->ttls, sizeof(r->ttls));
		cortina_ppe_mcast_sync_route(ppe, r);
		break;
	case FIB_EVENT_ENTRY_DEL:
		r = cortina_ppe_mcast_find(ppe, ev->origin, ev->group);
		if (r) {
			cortina_ppe_mcast_uninstall(ppe, r);
			list_del(&r->list);
			kfree(r);
		}
		break;
	}
}

static void cortina_ppe_mcast_work(struct work_struct *work)
{
	struct cortina_ppe *ppe = container_of(work, struct cortina_ppe,
					       mcast_work);

	mutex_lock(&ppe->flow_lock);
	for (;;) {
		struct cortina_ppe_mcast_evt ev;
		unsigned long flags;
		bool empty;

		spin_lock_irqsave(&ppe->mcast_evt_lock, flags);
		empty = ppe->mcast_evt_head == ppe->mcast_evt_tail;
		if (!empty) {
			ev = ppe->mcast_evts[ppe->mcast_evt_tail];
			ppe->mcast_evt_tail = (ppe->mcast_evt_tail + 1) %
					      PPE_MCAST_EVT_QUEUE;
		}
		spin_unlock_irqrestore(&ppe->mcast_evt_lock, flags);
		if (empty)
			break;
		cortina_ppe_mcast_handle_evt(ppe, &ev);
	}
	mutex_unlock(&ppe->flow_lock);
}

static void cortina_ppe_mcast_flush(struct cortina_ppe *ppe)
{
	struct cortina_ppe_mcast *r, *tmp;

	list_for_each_entry_safe(r, tmp, &ppe->mcast_routes, list) {
		cortina_ppe_mcast_uninstall(ppe, r);
		list_del(&r->list);
		kfree(r);
	}
}

static void cortina_ppe_mcast_fib_abort(struct notifier_block *nb)
{
	struct cortina_ppe *ppe = container_of(nb, struct cortina_ppe, fib_nb);
	unsigned long flags;

	spin_lock_irqsave(&ppe->mcast_evt_lock, flags);
	ppe->mcast_evt_head = 0;
	ppe->mcast_evt_tail = 0;
	spin_unlock_irqrestore(&ppe->mcast_evt_lock, flags);
}

static int cortina_ppe_fib_event(struct notifier_block *nb,
				 unsigned long event, void *ptr)
{
	struct cortina_ppe *ppe = container_of(nb, struct cortina_ppe, fib_nb);
	struct fib_notifier_info *info = ptr;
	struct cortina_ppe_mcast_evt ev = { .type = event };
	unsigned long flags;
	unsigned int next;

	if (info->family != RTNL_FAMILY_IPMR)
		return NOTIFY_DONE;

	switch (event) {
	case FIB_EVENT_VIF_ADD:
	case FIB_EVENT_VIF_DEL: {
		struct vif_entry_notifier_info *vinfo = ptr;

		if (vinfo->vif_index >= MAXVIFS)
			return NOTIFY_DONE;
		ev.vif = vinfo->vif_index;
		ev.ifindex = vinfo->dev ? vinfo->dev->ifindex : 0;
		break;
	}
	case FIB_EVENT_ENTRY_ADD:
	case FIB_EVENT_ENTRY_REPLACE:
	case FIB_EVENT_ENTRY_DEL: {
		struct mfc_entry_notifier_info *minfo = ptr;
		struct mfc_cache *c = container_of(minfo->mfc,
						   struct mfc_cache, _c);

		ev.origin = ntohl(c->mfc_origin);
		ev.group = ntohl(c->mfc_mcastgrp);
		ev.vif = minfo->mfc->mfc_parent;
		memcpy(ev.ttls, minfo->mfc->mfc_un.res.ttls, sizeof(ev.ttls));
		break;
	}
	default:
		return NOTIFY_DONE;
	}

	spin_lock_irqsave(&ppe->mcast_evt_lock, flags);
	next = (ppe->mcast_evt_head + 1) % PPE_MCAST_EVT_QUEUE;
	if (next != ppe->mcast_evt_tail) {
		ppe->mcast_evts[ppe->mcast_evt_head] = ev;
		ppe->mcast_evt_head = next;
	}
	spin_unlock_irqrestore(&ppe->mcast_evt_lock, flags);

	schedule_work(&ppe->mcast_work);
	return NOTIFY_DONE;
}

void cortina_ppe_mcast_mdb_update(struct cortina_ppe *ppe, const u8 *mac,
				  u8 port_mask)
{
	struct cortina_ppe_mcast *r;

	if (!ppe || !mac)
		return;
	mutex_lock(&ppe->flow_lock);
	list_for_each_entry(r, &ppe->mcast_routes, list)
		if (ether_addr_equal(r->grp_mac, mac))
			cortina_ppe_mcast_sync_route(ppe, r);
	mutex_unlock(&ppe->flow_lock);
}
#else
void cortina_ppe_mcast_mdb_update(struct cortina_ppe *ppe, const u8 *mac,
				  u8 port_mask)
{
}
#endif

static void cortina_ppe_remove(void *data)
{
	struct cortina_ppe *ppe = data;

	WRITE_ONCE(cortina_ppe_inst, NULL);
#if IS_ENABLED(CONFIG_IP_MROUTE)
	unregister_fib_notifier(&init_net, &ppe->fib_nb);
	cancel_work_sync(&ppe->mcast_work);
#endif
	unregister_netdevice_notifier(&ppe->ppp_nb);
	cancel_delayed_work_sync(&ppe->sweep_work);
	cancel_work_sync(&ppe->bridge_work);
	mutex_lock(&ppe->flow_lock);
#if IS_ENABLED(CONFIG_IP_MROUTE)
	cortina_ppe_mcast_flush(ppe);
#endif
	cortina_ppe_flush(ppe, NULL);
	mutex_unlock(&ppe->flow_lock);
	rhashtable_destroy(&ppe->flow_table);
}

int cortina_ppe_probe(struct cortina_ni *ni)
{
	struct device *dev = ni->dev;
	struct cortina_ppe *ppe;
	int ret;

	if (!ni->win[CA_NI_WIN_NI])
		return -ENODEV;

	ppe = devm_kzalloc(dev, sizeof(*ppe), GFP_KERNEL);
	if (!ppe)
		return -ENOMEM;
	ppe->dev = dev;
	ppe->ni = ni;
	ppe->base = ni->win[CA_NI_WIN_NI];
	ppe->l2_lock = &ni->l2_lock;
	spin_lock_init(&ppe->reg_lock);
	mutex_init(&ppe->flow_lock);
	INIT_LIST_HEAD(&ppe->block_cb_list);
	INIT_LIST_HEAD(&ppe->wifi_peers);
	INIT_LIST_HEAD(&ppe->bridge_flows);
	spin_lock_init(&ppe->bridge_req_lock);
	INIT_WORK(&ppe->bridge_work, cortina_ppe_bridge_work);
	ppe->bridge_hold = jiffies;
	INIT_DELAYED_WORK(&ppe->sweep_work, cortina_ppe_sweep_work);
	ppe->ppp_nb.notifier_call = cortina_ppe_netdev_event;
#if IS_ENABLED(CONFIG_IP_MROUTE)
	INIT_LIST_HEAD(&ppe->mcast_routes);
	spin_lock_init(&ppe->mcast_evt_lock);
	INIT_WORK(&ppe->mcast_work, cortina_ppe_mcast_work);
	ppe->fib_nb.notifier_call = cortina_ppe_fib_event;
#endif
	if (ni->tx && ni->tx->netdev) {
		ppe->ni_dev = ni->tx->netdev;
		cortina_ppe_router_mac_set(ppe, ni->tx->netdev->dev_addr);
	}

	ppe->shadow_crc32 = devm_kcalloc(dev, PPE_ENTRIES, sizeof(u32),
					 GFP_KERNEL);
	ppe->shadow_crc16 = devm_kcalloc(dev, PPE_ENTRIES, sizeof(u16),
					 GFP_KERNEL);
	ppe->flow_by_idx = devm_kcalloc(dev, PPE_ENTRIES,
					sizeof(*ppe->flow_by_idx), GFP_KERNEL);
	ppe->row_occ = devm_kcalloc(dev, PPE_AGE_ROWS, sizeof(u8), GFP_KERNEL);
	if (!ppe->shadow_crc32 || !ppe->shadow_crc16 || !ppe->flow_by_idx ||
	    !ppe->row_occ)
		return -ENOMEM;

	/* the table base registers take 32-bit addresses */
	dma_set_coherent_mask(dev, DMA_BIT_MASK(32));
	ppe->carve = dmam_alloc_coherent(dev, PPE_KEY_TBL_BYTES +
					 PPE_ACT_TBL_BYTES, &ppe->carve_pa,
					 GFP_KERNEL);
	if (!ppe->carve)
		return -ENOMEM;
	ppe->key_tbl = ppe->carve;
	ppe->act_tbl = ppe->carve + PPE_KEY_TBL_BYTES;

	ret = rhashtable_init(&ppe->flow_table, &cortina_ppe_ht_params);
	if (ret)
		return ret;

	ret = cortina_ppe_engine_init(ppe);
	if (ret)
		goto err_ht;
	cortina_ppe_hw_setup(ppe);

	ret = register_netdevice_notifier(&ppe->ppp_nb);
	if (ret)
		goto err_ht;
#if IS_ENABLED(CONFIG_IP_MROUTE)
	ret = register_fib_notifier(&init_net, &ppe->fib_nb,
				    cortina_ppe_mcast_fib_abort, NULL);
	if (ret) {
		unregister_netdevice_notifier(&ppe->ppp_nb);
		goto err_ht;
	}
#endif
	schedule_delayed_work(&ppe->sweep_work, msecs_to_jiffies(PPE_SWEEP_MS));

	ni->ppe = ppe;
	WRITE_ONCE(cortina_ppe_inst, ppe);

	ret = devm_add_action_or_reset(dev, cortina_ppe_remove, ppe);
	if (ret) {
		ni->ppe = NULL;
		return ret;
	}
	return 0;

err_ht:
	rhashtable_destroy(&ppe->flow_table);
	return ret;
}
