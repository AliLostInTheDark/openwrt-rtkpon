// SPDX-License-Identifier: GPL-2.0-only
/*
 * Unified Generic Netlink interface ("pon") for the entire xPON stack.
 *
 * Covers device discovery, mode switching, 1:1 config, global HW/SW state,
 * superframe/EqD/ToD/FEC/PM counters, optical DDMI, global & per-port crypto,
 * ITU-T PLOAM/T-CONT/GEM, IEEE EPON LLID/REPORT, UNIs, logical endpoints,
 * ANI/UNI offload rules, OMCI (status/MIB/bind/tx/rx), and OAM (status/bind/tx/rx).
 */

#include <linux/kernel.h>
#include <linux/netlink.h>
#include <linux/skbuff.h>
#include <net/genetlink.h>
#include <net/netlink.h>

#include "internal.h"

enum xpon_mcgrp_idx {
	XPON_MCGRP_IDX_EVENTS = 0,
	XPON_MCGRP_IDX_MONITOR,
};

static const struct genl_multicast_group xpon_mcgrps[] = {
	[XPON_MCGRP_IDX_EVENTS]  = { .name = XPON_MCGRP_EVENTS },
	[XPON_MCGRP_IDX_MONITOR] = {
		.name = XPON_MCGRP_MONITOR,
		.flags = GENL_MCAST_CAP_NET_ADMIN,
	},
};

static const struct nla_policy xpon_genl_policy[XPON_ATTR_MAX + 1] = {
	[XPON_ATTR_DEV_ID]		= { .type = NLA_U32 },
	[XPON_ATTR_IFINDEX]		= { .type = NLA_U32 },
	[XPON_ATTR_NAME]		= { .type = NLA_NUL_STRING, .len = IFNAMSIZ },
	[XPON_ATTR_TECH]		= { .type = NLA_U8 },
	[XPON_ATTR_RX_RATE_MBPS]	= { .type = NLA_U32 },
	[XPON_ATTR_TX_RATE_MBPS]	= { .type = NLA_U32 },
	[XPON_ATTR_MODE_FLAGS]		= { .type = NLA_U32 },
	[XPON_ATTR_CONFIG_KEY]		= { .type = NLA_U16 },
	[XPON_ATTR_CONFIG_VALUE]	= { .type = NLA_BINARY, .len = XPON_MAX_CONFIG_LEN },
	[XPON_ATTR_CONFIG_SOURCE]	= { .type = NLA_U8 },
	[XPON_ATTR_PORT_ID]		= { .type = NLA_U16 },
	[XPON_ATTR_PORT_TYPE]		= { .type = NLA_U8 },
	[XPON_ATTR_ALLOC_ID]		= { .type = NLA_U16 },
	[XPON_ATTR_ME_ID]		= { .type = NLA_U16 },
	[XPON_ATTR_TCONT_ME_ID]		= { .type = NLA_U16 },
	[XPON_ATTR_POLICY]		= { .type = NLA_U8 },
	[XPON_ATTR_GEM_PORT_ID]		= { .type = NLA_U16 },
	[XPON_ATTR_GEM_DIR]		= { .type = NLA_U8 },
	[XPON_ATTR_GEM_TYPE]		= { .type = NLA_U8 },
	[XPON_ATTR_WEIGHTS]		= NLA_POLICY_EXACT_LEN(8),
	[XPON_ATTR_US_RATE]		= { .type = NLA_U32 },
	[XPON_ATTR_US_BURST]		= { .type = NLA_U32 },
	[XPON_ATTR_DS_RATE]		= { .type = NLA_U32 },
	[XPON_ATTR_UNI_PCP]		= { .type = NLA_U8 },
	[XPON_ATTR_DS_BURST]		= { .type = NLA_U32 },
	[XPON_ATTR_ID]			= { .type = NLA_U32 },
	[XPON_ATTR_TYPE]		= { .type = NLA_U8 },
	[XPON_ATTR_WIRE_ID]		= { .type = NLA_U16 },
	[XPON_ATTR_SCHEDULER_ID]	= { .type = NLA_U16 },
	[XPON_ATTR_LINK_ID]		= { .type = NLA_U32 },
	[XPON_ATTR_QUEUE]		= { .type = NLA_U8 },
	[XPON_ATTR_ENABLED]		= { .type = NLA_U8 },
	[XPON_ATTR_REPORT_SET]		= { .type = NLA_U8 },
	[XPON_ATTR_REPORT_SETS]		= { .type = NLA_U8 },
	[XPON_ATTR_THRESHOLD_TQ]	= { .type = NLA_U32 },
	[XPON_ATTR_RULE_ORIGIN]		= { .type = NLA_U8 },
	[XPON_ATTR_RULE_DIR]		= { .type = NLA_U8 },
	[XPON_ATTR_RULE_PRIORITY]	= { .type = NLA_U16 },
	[XPON_ATTR_RULE_DS_MODE]	= NLA_POLICY_MAX(NLA_U8, XPON_UAPI_DS_DROP),
	[XPON_ATTR_RULE_MULTICAST]	= NLA_POLICY_MAX(NLA_U8, 1),
	[XPON_ATTR_DSCP_MAP]		= NLA_POLICY_EXACT_LEN(XPON_DSCP_MAP_LEN),
	[XPON_ATTR_UNI_ID]		= { .type = NLA_U16 },
	[XPON_ATTR_AUTONEG]		= { .type = NLA_U8 },
	[XPON_ATTR_MAX_FRAME]		= { .type = NLA_U16 },
	[XPON_ATTR_PAUSE_QUANTA]	= { .type = NLA_U16 },
	[XPON_ATTR_AGEING]		= { .type = NLA_U32 },
	[XPON_ATTR_LEARN_LIMIT]		= { .type = NLA_U16 },
	[XPON_ATTR_FLOOD_RATE]		= { .type = NLA_U32 },
	[XPON_ATTR_BROADCAST_RATE]	= { .type = NLA_U32 },
	[XPON_ATTR_MULTICAST_RATE]	= { .type = NLA_U32 },
	[XPON_ATTR_MATCH_TAG_COUNT]	= { .type = NLA_U8 },
	[XPON_ATTR_MATCH_OUTER_TPID]	= { .type = NLA_U16 },
	[XPON_ATTR_MATCH_OUTER_VID]	= { .type = NLA_U16 },
	[XPON_ATTR_MATCH_OUTER_PCP]	= { .type = NLA_U8 },
	[XPON_ATTR_MATCH_INNER_TPID]	= { .type = NLA_U16 },
	[XPON_ATTR_MATCH_INNER_VID]	= { .type = NLA_U16 },
	[XPON_ATTR_MATCH_INNER_PCP]	= { .type = NLA_U8 },
	[XPON_ATTR_MATCH_ETHERTYPE]	= { .type = NLA_U16 },
	[XPON_ATTR_ACT_DROP]		= { .type = NLA_U8 },
	[XPON_ATTR_ACT_POP_TAGS]	= { .type = NLA_U8 },
	[XPON_ATTR_ACT_PUSH_OUTER]	= { .type = NLA_U8 },
	[XPON_ATTR_ACT_OUTER_TPID]	= { .type = NLA_U16 },
	[XPON_ATTR_ACT_OUTER_VID]	= NLA_POLICY_MAX(NLA_U16, XPON_RULE_VID_COPY_OUTER),
	[XPON_ATTR_ACT_OUTER_PCP]	= { .type = NLA_U8 },
	[XPON_ATTR_ACT_PUSH_INNER]	= { .type = NLA_U8 },
	[XPON_ATTR_ACT_INNER_TPID]	= { .type = NLA_U16 },
	[XPON_ATTR_ACT_INNER_VID]	= NLA_POLICY_MAX(NLA_U16, XPON_RULE_VID_COPY_OUTER),
	[XPON_ATTR_ACT_INNER_PCP]	= { .type = NLA_U8 },
	[XPON_ATTR_OPERATIONAL]		= NLA_POLICY_MAX(NLA_U8, 1),
	[XPON_ATTR_FLAGS]		= { .type = NLA_U32 },
	[XPON_ATTR_GENERATION]		= { .type = NLA_U32 },
	[XPON_ATTR_FRAME]		= { .type = NLA_BINARY, .len = XPON_OMCI_PDU_MAX },
};

static struct genl_family xpon_genl_family;

/* Find the device by its number or by its port. */
static struct xpon_device *genl_resolve_dev(struct nlattr **attrs)
{
	if (attrs[XPON_ATTR_DEV_ID])
		return xpon_find_by_id(nla_get_u32(attrs[XPON_ATTR_DEV_ID]));
	if (attrs[XPON_ATTR_IFINDEX])
		return xpon_find_by_ifindex(nla_get_u32(attrs[XPON_ATTR_IFINDEX]));
	/* Default to device 0 if single-device system omits ID */
	return xpon_find_by_id(0);
}

static int put_dev_ident(struct sk_buff *msg, struct xpon_device *xpon)
{
	struct net_device *ndev = xpon_device_netdev(xpon);

	if (nla_put_u32(msg, XPON_ATTR_DEV_ID, xpon->id))
		return -EMSGSIZE;
	if (ndev && nla_put_u32(msg, XPON_ATTR_IFINDEX, ndev->ifindex))
		return -EMSGSIZE;
	if (xpon->desc && xpon->desc->name &&
	    nla_put_string(msg, XPON_ATTR_NAME, xpon->desc->name))
		return -EMSGSIZE;
	return 0;
}

static int fill_dev_msg(struct sk_buff *msg, struct xpon_device *xpon,
			u32 portid, u32 seq, int flags, u8 cmd)
{
	struct xpon_mac_limits limits = {};
	void *hdr;
	struct nlattr *modes_nest;
	size_t i;

	hdr = genlmsg_put(msg, portid, seq, &xpon_genl_family, flags, cmd);
	if (!hdr)
		return -EMSGSIZE;

	if (put_dev_ident(msg, xpon))
		goto err;

	mutex_lock(&xpon->mode_lock);
	/* A daemon asks before the PON starts, when xpon->limits is not set. */
	if (xpon->desc->get_limits)
		xpon->desc->get_limits(xpon, &xpon->state.mode, &limits);
	if (nla_put_u8(msg, XPON_ATTR_TECH, xpon->state.mode.tech) ||
	    nla_put_u32(msg, XPON_ATTR_RX_RATE_MBPS, xpon->state.mode.rx_rate_mbps) ||
	    nla_put_u32(msg, XPON_ATTR_TX_RATE_MBPS, xpon->state.mode.tx_rate_mbps) ||
	    nla_put_u32(msg, XPON_ATTR_MODE_FLAGS, xpon->state.mode.flags) ||
	    nla_put_u32(msg, XPON_ATTR_CAPABILITIES, limits.capabilities) ||
	    nla_put_u16(msg, XPON_ATTR_MAX_TCONTS, limits.max_tconts) ||
	    nla_put_u16(msg, XPON_ATTR_MAX_GEMS, limits.max_gems) ||
	    nla_put_u16(msg, XPON_ATTR_MAX_LINKS, limits.max_llids) ||
	    nla_put_u16(msg, XPON_ATTR_MAX_ENDPOINTS, limits.max_endpoints) ||
	    nla_put_u8(msg, XPON_ATTR_MAX_QUEUES, limits.max_queues) ||
	    nla_put_u8(msg, XPON_ATTR_MAX_REPORT_SETS, limits.max_report_sets) ||
	    nla_put_u8(msg, XPON_ATTR_UNI_COUNT, xpon->uni_count)) {
		mutex_unlock(&xpon->mode_lock);
		goto err;
	}

	modes_nest = nla_nest_start(msg, XPON_ATTR_AVAILABLE_MODES);
	if (!modes_nest) {
		mutex_unlock(&xpon->mode_lock);
		goto err;
	}
	for (i = 0; i < xpon->num_avail_modes; i++) {
		struct nlattr *m = nla_nest_start(msg, i + 1);

		if (!m) {
			mutex_unlock(&xpon->mode_lock);
			goto err;
		}
		if (nla_put_u8(msg, XPON_MODE_ATTR_TECH, xpon->avail_modes[i].tech) ||
		    nla_put_u32(msg, XPON_MODE_ATTR_RX_RATE_MBPS,
				xpon->avail_modes[i].rx_rate_mbps) ||
		    nla_put_u32(msg, XPON_MODE_ATTR_TX_RATE_MBPS,
				xpon->avail_modes[i].tx_rate_mbps) ||
		    nla_put_u32(msg, XPON_MODE_ATTR_FLAGS,
				xpon->avail_modes[i].flags)) {
			mutex_unlock(&xpon->mode_lock);
			goto err;
		}
		nla_nest_end(msg, m);
	}
	nla_nest_end(msg, modes_nest);
	mutex_unlock(&xpon->mode_lock);

	genlmsg_end(msg, hdr);
	return 0;

err:
	genlmsg_cancel(msg, hdr);
	return -EMSGSIZE;
}

static int xpon_nl_dev_get(struct sk_buff *skb, struct genl_info *info)
{
	struct xpon_device *xpon = info->user_ptr[0];
	struct sk_buff *msg;
	int ret;

	msg = nlmsg_new(NLMSG_DEFAULT_SIZE, GFP_KERNEL);
	if (!msg)
		return -ENOMEM;

	ret = fill_dev_msg(msg, xpon, info->snd_portid, info->snd_seq, 0,
			   XPON_CMD_DEV_GET);
	if (ret) {
		nlmsg_free(msg);
		return ret;
	}
	return genlmsg_reply(msg, info);
}

struct dev_dump_ctx {
	struct sk_buff *skb;
	struct netlink_callback *cb;
	int idx;
	int start;
};

static int dev_dump_cb(struct xpon_device *xpon, void *arg)
{
	struct dev_dump_ctx *d = arg;
	int ret;

	if (d->idx < d->start) {
		d->idx++;
		return 0;
	}
	ret = fill_dev_msg(d->skb, xpon, NETLINK_CB(d->cb->skb).portid,
			   d->cb->nlh->nlmsg_seq, NLM_F_MULTI,
			   XPON_CMD_DEV_GET);
	if (ret)
		return ret;
	d->idx++;
	return 0;
}

static int xpon_nl_dev_dump(struct sk_buff *skb, struct netlink_callback *cb)
{
	struct dev_dump_ctx d = {
		.skb = skb,
		.cb = cb,
		.start = cb->args[0],
	};

	xpon_for_each_device(dev_dump_cb, &d);
	cb->args[0] = d.idx;
	return skb->len;
}

static int xpon_nl_mode_set(struct sk_buff *skb, struct genl_info *info)
{
	struct xpon_device *xpon = info->user_ptr[0];
	struct xpon_link_mode mode = {};

	if (!info->attrs[XPON_ATTR_TECH])
		return -EINVAL;

	mode.tech = nla_get_u8(info->attrs[XPON_ATTR_TECH]);
	if (info->attrs[XPON_ATTR_RX_RATE_MBPS])
		mode.rx_rate_mbps = nla_get_u32(info->attrs[XPON_ATTR_RX_RATE_MBPS]);
	if (info->attrs[XPON_ATTR_TX_RATE_MBPS])
		mode.tx_rate_mbps = nla_get_u32(info->attrs[XPON_ATTR_TX_RATE_MBPS]);
	if (info->attrs[XPON_ATTR_MODE_FLAGS])
		mode.flags = nla_get_u32(info->attrs[XPON_ATTR_MODE_FLAGS]);

	return xpon_set_mode(xpon, &mode);
}

/* This can return the password of the subscriber, so it needs CAP_NET_ADMIN. */
static int xpon_nl_config_get(struct sk_buff *skb, struct genl_info *info)
{
	struct xpon_device *xpon = info->user_ptr[0];
	struct sk_buff *msg;
	void *hdr;
	u8 val[XPON_MAX_CONFIG_LEN];
	size_t len = sizeof(val);
	u8 src = 0;
	u16 key;
	int ret;

	if (!info->attrs[XPON_ATTR_CONFIG_KEY])
		return -EINVAL;
	key = nla_get_u16(info->attrs[XPON_ATTR_CONFIG_KEY]);
	ret = xpon_config_get(xpon, key, val, &len, &src);
	if (ret)
		return ret;

	msg = nlmsg_new(NLMSG_DEFAULT_SIZE, GFP_KERNEL);
	if (!msg)
		return -ENOMEM;
	hdr = genlmsg_put_reply(msg, info, &xpon_genl_family, 0,
				XPON_CMD_CONFIG_GET);
	if (!hdr || put_dev_ident(msg, xpon) ||
	    nla_put_u16(msg, XPON_ATTR_CONFIG_KEY, key) ||
	    nla_put(msg, XPON_ATTR_CONFIG_VALUE, len, val) ||
	    nla_put_u8(msg, XPON_ATTR_CONFIG_SOURCE, src)) {
		nlmsg_free(msg);
		return -EMSGSIZE;
	}
	genlmsg_end(msg, hdr);
	return genlmsg_reply(msg, info);
}

static int xpon_nl_config_set(struct sk_buff *skb, struct genl_info *info)
{
	struct xpon_device *xpon = info->user_ptr[0];

	if (!info->attrs[XPON_ATTR_CONFIG_KEY] ||
	    !info->attrs[XPON_ATTR_CONFIG_VALUE])
		return -EINVAL;

	return xpon_config_set(xpon,
			       nla_get_u16(info->attrs[XPON_ATTR_CONFIG_KEY]),
			       nla_data(info->attrs[XPON_ATTR_CONFIG_VALUE]),
			       nla_len(info->attrs[XPON_ATTR_CONFIG_VALUE]),
			       XPON_CFG_SRC_NETLINK);
}

static int fill_state_msg(struct sk_buff *msg, struct xpon_device *xpon,
			  u32 portid, u32 seq, int flags, u8 cmd, u32 changed)
{
	struct xpon_state st;
	unsigned long irqflags;
	void *hdr;

	spin_lock_irqsave(&xpon->state_lock, irqflags);
	st = xpon->state;
	spin_unlock_irqrestore(&xpon->state_lock, irqflags);

	hdr = genlmsg_put(msg, portid, seq, &xpon_genl_family, flags, cmd);
	if (!hdr)
		return -EMSGSIZE;

	if (put_dev_ident(msg, xpon) ||
	    nla_put_u8(msg, XPON_ATTR_HW_READINESS, st.readiness) ||
	    nla_put_u8(msg, XPON_ATTR_TECH, st.mode.tech) ||
	    nla_put_u32(msg, XPON_ATTR_RX_RATE_MBPS, st.mode.rx_rate_mbps) ||
	    nla_put_u32(msg, XPON_ATTR_TX_RATE_MBPS, st.mode.tx_rate_mbps) ||
	    nla_put_u8(msg, XPON_ATTR_REGISTRATION, st.registration) ||
	    nla_put_u8(msg, XPON_ATTR_ADMIN_UP, st.admin_up) ||
	    nla_put_u8(msg, XPON_ATTR_CARRIER, st.carrier) ||
	    nla_put_u8(msg, XPON_ATTR_SIGNAL_DETECT, st.signal_detect) ||
	    nla_put_u8(msg, XPON_ATTR_LOS, st.los))
		goto err;

	if (changed && nla_put_u32(msg, XPON_ATTR_CHANGED, changed))
		goto err;

	genlmsg_end(msg, hdr);
	return 0;

err:
	genlmsg_cancel(msg, hdr);
	return -EMSGSIZE;
}

static int xpon_nl_state_get(struct sk_buff *skb, struct genl_info *info)
{
	struct xpon_device *xpon = info->user_ptr[0];
	struct sk_buff *msg;
	int ret;

	msg = nlmsg_new(NLMSG_DEFAULT_SIZE, GFP_KERNEL);
	if (!msg)
		return -ENOMEM;
	ret = fill_state_msg(msg, xpon, info->snd_portid, info->snd_seq, 0,
			     XPON_CMD_STATE_GET, 0);
	if (ret) {
		nlmsg_free(msg);
		return ret;
	}
	return genlmsg_reply(msg, info);
}

static int xpon_nl_hw_status_get(struct sk_buff *skb, struct genl_info *info)
{
	struct xpon_device *xpon = info->user_ptr[0];
	struct xpon_hw_status hw = {};
	struct xpon_phy_status pst = {};
	struct xpon_phy_stats pm = {};
	struct sk_buff *msg;
	void *hdr;

	xpon_status_get_hw(xpon, &hw, &pst, &pm);
	msg = nlmsg_new(NLMSG_DEFAULT_SIZE, GFP_KERNEL);
	if (!msg)
		return -ENOMEM;
	hdr = genlmsg_put_reply(msg, info, &xpon_genl_family, 0,
				XPON_CMD_HW_STATUS_GET);
	if (!hdr || put_dev_ident(msg, xpon) ||
	    nla_put_u32(msg, XPON_ATTR_HW_VALID, hw.valid) ||
	    nla_put_u64_64bit(msg, XPON_ATTR_SUPERFRAME, hw.superframe, XPON_ATTR_PAD) ||
	    nla_put_u16(msg, XPON_ATTR_ONU_ID, hw.onu_id) ||
	    nla_put_u32(msg, XPON_ATTR_EQD, hw.eqd) ||
	    nla_put_u8(msg, XPON_ATTR_TOD_SYNCED, hw.tod_synced) ||
	    nla_put_u32(msg, XPON_ATTR_TOD_SUPERFRAME, hw.tod.superframe) ||
	    nla_put_u64_64bit(msg, XPON_ATTR_TOD_SEC, hw.tod.seconds, XPON_ATTR_PAD) ||
	    nla_put_u32(msg, XPON_ATTR_TOD_NSEC, hw.tod.nanoseconds) ||
	    nla_put_u8(msg, XPON_ATTR_FEC_DS, pst.fec_ds) ||
	    nla_put_u8(msg, XPON_ATTR_FEC_US, pst.fec_us) ||
	    nla_put_u64_64bit(msg, XPON_ATTR_BIP_ERRORS, pm.bip_errors, XPON_ATTR_PAD) ||
	    nla_put_u32(msg, XPON_ATTR_FEC_CORR_BYTES, pm.fec_corrected_bytes) ||
	    nla_put_u32(msg, XPON_ATTR_FEC_CORR_CW, pm.fec_corrected_cw) ||
	    nla_put_u32(msg, XPON_ATTR_FEC_UNCORR_CW, pm.fec_uncorrectable_cw) ||
	    nla_put_u32(msg, XPON_ATTR_FEC_TOTAL_CW, pm.fec_total_cw) ||
	    nla_put_u32(msg, XPON_ATTR_FEC_SECONDS, pm.fec_seconds) ||
	    nla_put_u64_64bit(msg, XPON_ATTR_RX_FRAMES, hw.rx_frames ? hw.rx_frames : pm.rx_frames, XPON_ATTR_PAD) ||
	    nla_put_u64_64bit(msg, XPON_ATTR_TX_FRAMES, hw.tx_frames ? hw.tx_frames : pm.tx_frames, XPON_ATTR_PAD) ||
	    nla_put_u64_64bit(msg, XPON_ATTR_RX_CRC_ERRORS, hw.rx_crc_errors, XPON_ATTR_PAD) ||
	    nla_put_u64_64bit(msg, XPON_ATTR_RX_HEC_ERRORS, hw.rx_hec_errors, XPON_ATTR_PAD) ||
	    nla_put_u32(msg, XPON_ATTR_RX_LOF, pm.rx_lof) ||
	    nla_put_u32(msg, XPON_ATTR_FIFO_ERRORS, hw.fifo_errors)) {
		nlmsg_free(msg);
		return -EMSGSIZE;
	}
	genlmsg_end(msg, hdr);
	return genlmsg_reply(msg, info);
}

static int xpon_nl_telemetry_get(struct sk_buff *skb, struct genl_info *info)
{
	struct xpon_device *xpon = info->user_ptr[0];
	struct xpon_optical_telemetry t = {};
	struct sk_buff *msg;
	void *hdr;
	int ret;

	ret = xpon_optical_get_telemetry(xpon, &t);
	if (ret)
		return ret;

	msg = nlmsg_new(NLMSG_DEFAULT_SIZE, GFP_KERNEL);
	if (!msg)
		return -ENOMEM;
	hdr = genlmsg_put_reply(msg, info, &xpon_genl_family, 0,
				XPON_CMD_TELEMETRY_GET);
	if (!hdr || put_dev_ident(msg, xpon) ||
	    nla_put_u32(msg, XPON_ATTR_TELEM_VALID, t.valid) ||
	    nla_put_s32(msg, XPON_ATTR_TEMP_MC, t.temp_mc) ||
	    nla_put_s32(msg, XPON_ATTR_BOSA_TEMP_MC, t.bosa_temp_mc) ||
	    nla_put_u32(msg, XPON_ATTR_VOLTAGE_UV, t.voltage_uv) ||
	    nla_put_u32(msg, XPON_ATTR_BIAS_UA, t.bias_ua) ||
	    nla_put_u32(msg, XPON_ATTR_TX_POWER_NW, t.tx_power_nw) ||
	    nla_put_u32(msg, XPON_ATTR_RX_POWER_NW, t.rx_power_nw) ||
	    nla_put_u32(msg, XPON_ATTR_OPTICAL_ALARMS, t.alarms) ||
	    nla_put_u8(msg, XPON_ATTR_LOS, t.los) ||
	    nla_put_u8(msg, XPON_ATTR_TX_FAULT, t.tx_fault) ||
	    nla_put_u8(msg, XPON_ATTR_ROGUE_ONU, t.rogue_onu)) {
		nlmsg_free(msg);
		return -EMSGSIZE;
	}
	genlmsg_end(msg, hdr);
	return genlmsg_reply(msg, info);
}

static int xpon_nl_crypto_get(struct sk_buff *skb, struct genl_info *info)
{
	struct xpon_device *xpon = info->user_ptr[0];
	struct xpon_crypto_status cs = {};
	struct sk_buff *msg;
	void *hdr;

	xpon_status_get_crypto(xpon, &cs);

	msg = nlmsg_new(NLMSG_DEFAULT_SIZE, GFP_KERNEL);
	if (!msg)
		return -ENOMEM;
	hdr = genlmsg_put_reply(msg, info, &xpon_genl_family, 0,
				XPON_CMD_CRYPTO_GET);
	if (!hdr || put_dev_ident(msg, xpon) ||
	    nla_put_u8(msg, XPON_ATTR_CRYPTO_MODE, cs.mode) ||
	    nla_put_u8(msg, XPON_ATTR_CRYPTO_STATE, cs.state) ||
	    nla_put_u8(msg, XPON_ATTR_CRYPTO_KEY_IDX, cs.active_key_index) ||
	    nla_put_u32(msg, XPON_ATTR_CRYPTO_SWITCH_SF, cs.key_switch_superframe) ||
	    nla_put_u32(msg, XPON_ATTR_CRYPTO_EXCHANGES, cs.key_exchanges)) {
		nlmsg_free(msg);
		return -EMSGSIZE;
	}
	genlmsg_end(msg, hdr);
	return genlmsg_reply(msg, info);
}

static int xpon_nl_ploam_get(struct sk_buff *skb, struct genl_info *info)
{
	struct xpon_device *xpon = info->user_ptr[0];
	struct xpon_ploam_status ps = {};
	struct sk_buff *msg;
	void *hdr;

	xpon_ploam_get_status(xpon, &ps);

	msg = nlmsg_new(NLMSG_DEFAULT_SIZE, GFP_KERNEL);
	if (!msg)
		return -ENOMEM;
	hdr = genlmsg_put_reply(msg, info, &xpon_genl_family, 0,
				XPON_CMD_PLOAM_GET);
	if (!hdr || put_dev_ident(msg, xpon) ||
	    nla_put_u8(msg, XPON_ATTR_PLOAM_STATE, ps.state) ||
	    nla_put_u16(msg, XPON_ATTR_ONU_ID, ps.onu_id) ||
	    nla_put_u32(msg, XPON_ATTR_EQD, ps.eqd) ||
	    nla_put_u32(msg, XPON_ATTR_PLOAM_TO1_FAILS, ps.to1_failures) ||
	    nla_put_u32(msg, XPON_ATTR_PLOAM_RX_MSGS, ps.rx_messages) ||
	    nla_put_u32(msg, XPON_ATTR_PLOAM_TX_MSGS, ps.tx_messages) ||
	    nla_put_u32(msg, XPON_ATTR_PLOAM_DROPS, ps.rx_drops) ||
	    nla_put_u32(msg, XPON_ATTR_CRYPTO_EXCHANGES, ps.key_exchanges) ||
	    nla_put_u32(msg, XPON_ATTR_CRYPTO_SWITCH_SF, ps.key_switch_superframe) ||
	    nla_put_u8(msg, XPON_ATTR_CRYPTO_KEY_IDX, ps.active_key_index)) {
		nlmsg_free(msg);
		return -EMSGSIZE;
	}
	genlmsg_end(msg, hdr);
	return genlmsg_reply(msg, info);
}

static int xpon_nl_tcont_dump(struct sk_buff *skb, struct netlink_callback *cb)
{
	struct xpon_device *xpon = genl_resolve_dev(genl_info_dump(cb)->attrs);
	struct xpon_tcont_info *tc;
	unsigned long idx = cb->args[0];

	if (!xpon)
		return 0;

	mutex_lock(&xpon->prov_lock);
	xa_for_each_start(&xpon->tconts, idx, tc, idx) {
		void *hdr = genlmsg_put(skb, NETLINK_CB(cb->skb).portid,
					cb->nlh->nlmsg_seq, &xpon_genl_family,
					NLM_F_MULTI, XPON_CMD_TCONT_GET);
		if (!hdr)
			break;
		if (put_dev_ident(skb, xpon) ||
		    nla_put_u16(skb, XPON_ATTR_ALLOC_ID, tc->alloc_id) ||
		    nla_put_u16(skb, XPON_ATTR_ME_ID, tc->me_id) ||
		    nla_put_u16(skb, XPON_ATTR_HW_SLOT, tc->hw_slot) ||
		    nla_put_u8(skb, XPON_ATTR_POLICY, tc->policy) ||
		    nla_put(skb, XPON_ATTR_WEIGHTS, sizeof(tc->weight), tc->weight) ||
		    nla_put_u8(skb, XPON_ATTR_HW_ACTIVE, tc->hw_active) ||
		    nla_put_u16(skb, XPON_ATTR_GEM_COUNT, tc->gem_count)) {
			genlmsg_cancel(skb, hdr);
			break;
		}
		genlmsg_end(skb, hdr);
		cb->args[0] = idx + 1;
	}
	mutex_unlock(&xpon->prov_lock);
	xpon_device_put(xpon);
	return skb->len;
}

/* The daemon retries after -ESTALE and -EAGAIN, so these refuse nothing. */
static int xpon_nl_result(struct xpon_device *xpon, u8 layer, u32 id, int err,
			  const char *reason)
{
	struct xpon_reject r = {
		.by = XPON_UAPI_REJECT_BY_ONU,
		.layer = layer,
		.id = id,
		.err = err,
	};

	if (err && err != -ESTALE && err != -EAGAIN) {
		strscpy(r.reason, reason);
		xpon_report_reject(xpon, &r);
	}
	return err;
}

/*
 * The OMCI daemon only sets the scheduling of a T-CONT, which the OLT assigns
 * over PLOAM. Anyone else can add one by hand.
 */
static int xpon_nl_tcont_set(struct sk_buff *skb, struct genl_info *info)
{
	struct xpon_device *xpon = info->user_ptr[0];
	u16 alloc_id, me_id = 0;
	u8 policy = 0;
	bool valid = true;

	if (!info->attrs[XPON_ATTR_ALLOC_ID])
		return -EINVAL;
	alloc_id = nla_get_u16(info->attrs[XPON_ATTR_ALLOC_ID]);
	if (info->attrs[XPON_ATTR_ME_ID])
		me_id = nla_get_u16(info->attrs[XPON_ATTR_ME_ID]);
	if (info->attrs[XPON_ATTR_POLICY])
		policy = nla_get_u8(info->attrs[XPON_ATTR_POLICY]);
	if (info->attrs[XPON_ATTR_ENABLED])
		valid = !!nla_get_u8(info->attrs[XPON_ATTR_ENABLED]);

	if (xpon_ctrl_is_owner(&xpon->omci_chan, genl_info_net(info),
			       info->snd_portid)) {
		struct xpon_tcont_info tcont = { .alloc_id = alloc_id };

		if (valid) {
			tcont.me_id = me_id;
			tcont.policy = policy;
			if (info->attrs[XPON_ATTR_WEIGHTS])
				nla_memcpy(tcont.weight,
					   info->attrs[XPON_ATTR_WEIGHTS],
					   sizeof(tcont.weight));
		}
		return xpon_nl_result(xpon, XPON_UAPI_REJECT_TCONT, alloc_id,
				      xpon_tcont_configure(xpon, &tcont),
				      "scheduling not set");
	}

	return xpon_nl_result(xpon, XPON_UAPI_REJECT_TCONT, alloc_id,
			      xpon_tcont_set(xpon, alloc_id, me_id, policy,
					     valid),
			      "T-CONT not set up");
}

static int xpon_nl_gem_dump(struct sk_buff *skb, struct netlink_callback *cb)
{
	struct xpon_device *xpon = genl_resolve_dev(genl_info_dump(cb)->attrs);
	struct xpon_gem_info *g;
	unsigned long idx = cb->args[0];

	if (!xpon)
		return 0;

	mutex_lock(&xpon->prov_lock);
	xa_for_each_start(&xpon->gems, idx, g, idx) {
		struct xpon_port_stats st = g->stats;
		void *hdr = genlmsg_put(skb, NETLINK_CB(cb->skb).portid,
					cb->nlh->nlmsg_seq, &xpon_genl_family,
					NLM_F_MULTI, XPON_CMD_GEM_GET);
		if (!hdr)
			break;
		if (xpon->ops->get_gem_stats)
			xpon->ops->get_gem_stats(xpon, g->gem_port_id, &st);
		if (put_dev_ident(skb, xpon) ||
		    nla_put_u16(skb, XPON_ATTR_GEM_PORT_ID, g->gem_port_id) ||
		    nla_put_u16(skb, XPON_ATTR_ME_ID, g->me_id) ||
		    nla_put_u16(skb, XPON_ATTR_ALLOC_ID, g->tcont_alloc_id) ||
		    nla_put_u16(skb, XPON_ATTR_TCONT_ME_ID, g->tcont_me_id) ||
		    nla_put_u8(skb, XPON_ATTR_GEM_DIR, g->direction) ||
		    nla_put_u8(skb, XPON_ATTR_GEM_TYPE, g->type) ||
		    nla_put_u8(skb, XPON_ATTR_CRYPTO_STATE, g->crypto.status) ||
		    nla_put_u8(skb, XPON_ATTR_CRYPTO_MODE, g->crypto.mode) ||
		    nla_put_u8(skb, XPON_ATTR_CRYPTO_DIR, g->crypto.direction) ||
		    nla_put_u8(skb, XPON_ATTR_CRYPTO_KEY_IDX, g->crypto.key_index) ||
		    nla_put_u8(skb, XPON_ATTR_HW_ACTIVE, g->hw_active) ||
		    nla_put_u32(skb, XPON_ATTR_US_RATE, g->us_rate) ||
		    nla_put_u32(skb, XPON_ATTR_US_BURST, g->us_burst) ||
		    nla_put_u32(skb, XPON_ATTR_DS_RATE, g->ds_rate) ||
		    nla_put_u32(skb, XPON_ATTR_DS_BURST, g->ds_burst) ||
		    nla_put_u32(skb, XPON_ATTR_NETDEV_IFINDEX, g->endpoint_ifindex) ||
		    nla_put_u64_64bit(skb, XPON_ATTR_RX_PACKETS, st.rx_packets, XPON_ATTR_PAD) ||
		    nla_put_u64_64bit(skb, XPON_ATTR_RX_BYTES, st.rx_bytes, XPON_ATTR_PAD) ||
		    nla_put_u64_64bit(skb, XPON_ATTR_TX_PACKETS, st.tx_packets, XPON_ATTR_PAD) ||
		    nla_put_u64_64bit(skb, XPON_ATTR_TX_BYTES, st.tx_bytes, XPON_ATTR_PAD)) {
			genlmsg_cancel(skb, hdr);
			break;
		}
		genlmsg_end(skb, hdr);
		cb->args[0] = idx + 1;
	}
	mutex_unlock(&xpon->prov_lock);
	xpon_device_put(xpon);
	return skb->len;
}

static int xpon_nl_gem_set(struct sk_buff *skb, struct genl_info *info)
{
	struct xpon_device *xpon = info->user_ptr[0];
	struct xpon_gem_info g = {};
	bool valid = true;

	if (!info->attrs[XPON_ATTR_GEM_PORT_ID])
		return -EINVAL;
	g.gem_port_id = nla_get_u16(info->attrs[XPON_ATTR_GEM_PORT_ID]);
	if (info->attrs[XPON_ATTR_ME_ID])
		g.me_id = nla_get_u16(info->attrs[XPON_ATTR_ME_ID]);
	if (info->attrs[XPON_ATTR_TCONT_ME_ID])
		g.tcont_me_id = nla_get_u16(info->attrs[XPON_ATTR_TCONT_ME_ID]);
	if (info->attrs[XPON_ATTR_GENERATION])
		g.session = nla_get_u32(info->attrs[XPON_ATTR_GENERATION]);
	if (info->attrs[XPON_ATTR_ALLOC_ID])
		g.tcont_alloc_id = nla_get_u16(info->attrs[XPON_ATTR_ALLOC_ID]);
	if (info->attrs[XPON_ATTR_GEM_DIR])
		g.direction = nla_get_u8(info->attrs[XPON_ATTR_GEM_DIR]);
	else
		g.direction = XPON_UAPI_GEM_DIR_BIDIR;
	if (info->attrs[XPON_ATTR_GEM_TYPE])
		g.type = nla_get_u8(info->attrs[XPON_ATTR_GEM_TYPE]);
	g.us_rate = nla_get_u32_default(info->attrs[XPON_ATTR_US_RATE], 0);
	g.us_burst = nla_get_u32_default(info->attrs[XPON_ATTR_US_BURST], 0);
	g.ds_rate = nla_get_u32_default(info->attrs[XPON_ATTR_DS_RATE], 0);
	g.ds_burst = nla_get_u32_default(info->attrs[XPON_ATTR_DS_BURST], 0);
	if (info->attrs[XPON_ATTR_ENABLED])
		valid = !!nla_get_u8(info->attrs[XPON_ATTR_ENABLED]);

	return xpon_nl_result(xpon, XPON_UAPI_REJECT_GEM, g.gem_port_id,
			      xpon_gem_set(xpon, &g, valid),
			      "GEM port not set up");
}

static int xpon_nl_link_dump(struct sk_buff *skb, struct netlink_callback *cb)
{
	struct xpon_device *xpon = genl_resolve_dev(genl_info_dump(cb)->attrs);
	int i;

	if (!xpon)
		return 0;

	mutex_lock(&xpon->prov_lock);
	for (i = cb->args[0]; i < XPON_MAX_LLIDS_SW; i++) {
		struct xpon_llid_info *l = &xpon->llids[i];
		void *hdr;

		if (!l->link_id)
			continue;
		hdr = genlmsg_put(skb, NETLINK_CB(cb->skb).portid,
				  cb->nlh->nlmsg_seq, &xpon_genl_family,
				  NLM_F_MULTI, XPON_CMD_LINK_GET);
		if (!hdr)
			break;
		if (put_dev_ident(skb, xpon) ||
		    nla_put_u32(skb, XPON_ATTR_LINK_ID, l->link_id) ||
		    nla_put_u16(skb, XPON_ATTR_WIRE_ID, l->llid) ||
		    nla_put(skb, XPON_ATTR_MAC_ADDR, ETH_ALEN, l->mac_addr) ||
		    nla_put_u8(skb, XPON_ATTR_LINK_STATE, l->state) ||
		    nla_put_u8(skb, XPON_ATTR_ENABLED, l->admin_enabled) ||
		    nla_put_u32(skb, XPON_ATTR_RTT_TQ, l->rtt_tq) ||
		    nla_put_u32(skb, XPON_ATTR_TIME_DRIFT, l->time_drift) ||
		    nla_put_u8(skb, XPON_ATTR_CRYPTO_STATE, l->crypto.status) ||
		    nla_put_u8(skb, XPON_ATTR_CRYPTO_MODE, l->crypto.mode)) {
			genlmsg_cancel(skb, hdr);
			break;
		}
		genlmsg_end(skb, hdr);
		cb->args[0] = i + 1;
	}
	mutex_unlock(&xpon->prov_lock);
	xpon_device_put(xpon);
	return skb->len;
}

static int xpon_nl_link_set(struct sk_buff *skb, struct genl_info *info)
{
	struct xpon_device *xpon = info->user_ptr[0];
	int ret = -EOPNOTSUPP;

	if (!info->attrs[XPON_ATTR_LINK_ID] || !info->attrs[XPON_ATTR_ENABLED])
		return -EINVAL;
	if (xpon->ops->set_llid_admin)
		ret = xpon->ops->set_llid_admin(xpon,
				nla_get_u32(info->attrs[XPON_ATTR_LINK_ID]),
				!!nla_get_u8(info->attrs[XPON_ATTR_ENABLED]));
	return ret;
}

static int xpon_nl_report_get(struct sk_buff *skb, struct genl_info *info)
{
	struct xpon_device *xpon = info->user_ptr[0];
	struct xpon_report_config cfg = {};
	struct sk_buff *msg;
	void *hdr;
	u16 link_id;
	int ret;

	if (!xpon->ops->get_report)
		return -EOPNOTSUPP;
	link_id = info->attrs[XPON_ATTR_LINK_ID] ?
		  nla_get_u32(info->attrs[XPON_ATTR_LINK_ID]) : 1;
	if (info->attrs[XPON_ATTR_REPORT_SET])
		cfg.set = nla_get_u8(info->attrs[XPON_ATTR_REPORT_SET]);
	if (info->attrs[XPON_ATTR_QUEUE])
		cfg.queue = nla_get_u8(info->attrs[XPON_ATTR_QUEUE]);

	ret = xpon->ops->get_report(xpon, link_id, &cfg);
	if (ret)
		return ret;
	msg = nlmsg_new(NLMSG_DEFAULT_SIZE, GFP_KERNEL);
	if (!msg)
		return -ENOMEM;
	hdr = genlmsg_put_reply(msg, info, &xpon_genl_family, 0,
				XPON_CMD_REPORT_GET);
	if (!hdr || put_dev_ident(msg, xpon) ||
	    nla_put_u32(msg, XPON_ATTR_LINK_ID, link_id) ||
	    nla_put_u8(msg, XPON_ATTR_REPORT_SETS, cfg.sets) ||
	    nla_put_u8(msg, XPON_ATTR_REPORT_SET, cfg.set) ||
	    nla_put_u8(msg, XPON_ATTR_QUEUE, cfg.queue) ||
	    nla_put_u32(msg, XPON_ATTR_THRESHOLD_TQ, cfg.threshold_tq)) {
		nlmsg_free(msg);
		return -EMSGSIZE;
	}
	genlmsg_end(msg, hdr);
	return genlmsg_reply(msg, info);
}

static int xpon_nl_report_set(struct sk_buff *skb, struct genl_info *info)
{
	struct xpon_device *xpon = info->user_ptr[0];
	struct xpon_report_config cfg = {};
	u16 link_id;

	if (!xpon->ops->set_report)
		return -EOPNOTSUPP;
	link_id = info->attrs[XPON_ATTR_LINK_ID] ?
		  nla_get_u32(info->attrs[XPON_ATTR_LINK_ID]) : 1;
	if (info->attrs[XPON_ATTR_REPORT_SETS])
		cfg.sets = nla_get_u8(info->attrs[XPON_ATTR_REPORT_SETS]);
	if (info->attrs[XPON_ATTR_REPORT_SET])
		cfg.set = nla_get_u8(info->attrs[XPON_ATTR_REPORT_SET]);
	if (info->attrs[XPON_ATTR_QUEUE])
		cfg.queue = nla_get_u8(info->attrs[XPON_ATTR_QUEUE]);
	if (info->attrs[XPON_ATTR_THRESHOLD_TQ])
		cfg.threshold_tq = nla_get_u32(info->attrs[XPON_ATTR_THRESHOLD_TQ]);

	return xpon->ops->set_report(xpon, link_id, &cfg);
}

static int xpon_nl_uni_dump(struct sk_buff *skb, struct netlink_callback *cb)
{
	struct xpon_device *xpon = genl_resolve_dev(genl_info_dump(cb)->attrs);
	int i;

	if (!xpon)
		return 0;

	for (i = cb->args[0]; i < xpon->uni_count; i++) {
		struct net_device *ndev = xpon_uni_get_netdev(xpon, i + 1);
		const struct xpon_uni_config *cfg = &xpon->unis[i].cfg;
		void *hdr = genlmsg_put(skb, NETLINK_CB(cb->skb).portid,
					cb->nlh->nlmsg_seq, &xpon_genl_family,
					NLM_F_MULTI, XPON_CMD_UNI_GET);
		if (!hdr) {
			dev_put(ndev);
			break;
		}
		/* The name is that of the port, so leave the PON device out */
		if (nla_put_u32(skb, XPON_ATTR_DEV_ID, xpon->id) ||
		    nla_put_u16(skb, XPON_ATTR_UNI_ID, i + 1) ||
		    nla_put_u8(skb, XPON_ATTR_ENABLED, !cfg->locked) ||
		    nla_put_u8(skb, XPON_ATTR_AUTONEG, cfg->autoneg) ||
		    nla_put_u16(skb, XPON_ATTR_MAX_FRAME, cfg->max_frame) ||
		    nla_put_u16(skb, XPON_ATTR_PAUSE_QUANTA, cfg->pause_quanta) ||
		    nla_put_u16(skb, XPON_ATTR_LEARN_LIMIT, cfg->learn_limit) ||
		    nla_put_u32(skb, XPON_ATTR_AGEING, cfg->ageing) ||
		    nla_put_u32(skb, XPON_ATTR_US_RATE, cfg->us_rate) ||
		    nla_put_u32(skb, XPON_ATTR_DS_RATE, cfg->ds_rate) ||
		    nla_put_u32(skb, XPON_ATTR_FLOOD_RATE, cfg->flood_rate) ||
		    nla_put_u32(skb, XPON_ATTR_BROADCAST_RATE, cfg->broadcast_rate) ||
		    nla_put_u32(skb, XPON_ATTR_MULTICAST_RATE, cfg->multicast_rate) ||
		    nla_put_u8(skb, XPON_ATTR_UNI_PCP, cfg->pcp) ||
		    (ndev && nla_put_u8(skb, XPON_ATTR_CARRIER, netif_carrier_ok(ndev))) ||
		    (ndev && nla_put_u32(skb, XPON_ATTR_NETDEV_IFINDEX, ndev->ifindex)) ||
		    (ndev && nla_put_string(skb, XPON_ATTR_NAME, ndev->name))) {
			dev_put(ndev);
			genlmsg_cancel(skb, hdr);
			break;
		}
		dev_put(ndev);
		genlmsg_end(skb, hdr);
		cb->args[0] = i + 1;
	}
	xpon_device_put(xpon);
	return skb->len;
}

static int xpon_nl_uni_set(struct sk_buff *skb, struct genl_info *info)
{
	struct xpon_device *xpon = info->user_ptr[0];
	struct nlattr **a = info->attrs;
	struct xpon_uni_config cfg;
	u16 uni_id;
	int ret;

	if (!a[XPON_ATTR_UNI_ID])
		return -EINVAL;
	uni_id = nla_get_u16(a[XPON_ATTR_UNI_ID]);
	ret = xpon_uni_get_config(xpon, uni_id, &cfg);
	if (ret)
		return ret;

	/* Attributes that are absent keep their value. */
	cfg.locked = !nla_get_u8_default(a[XPON_ATTR_ENABLED], !cfg.locked);
	cfg.autoneg = nla_get_u8_default(a[XPON_ATTR_AUTONEG], cfg.autoneg);
	cfg.max_frame = nla_get_u16_default(a[XPON_ATTR_MAX_FRAME],
					    cfg.max_frame);
	cfg.pause_quanta = nla_get_u16_default(a[XPON_ATTR_PAUSE_QUANTA],
					       cfg.pause_quanta);
	cfg.learn_limit = nla_get_u16_default(a[XPON_ATTR_LEARN_LIMIT],
					      cfg.learn_limit);
	cfg.ageing = nla_get_u32_default(a[XPON_ATTR_AGEING], cfg.ageing);
	cfg.us_rate = nla_get_u32_default(a[XPON_ATTR_US_RATE], cfg.us_rate);
	cfg.ds_rate = nla_get_u32_default(a[XPON_ATTR_DS_RATE], cfg.ds_rate);
	cfg.flood_rate = nla_get_u32_default(a[XPON_ATTR_FLOOD_RATE],
					     cfg.flood_rate);
	cfg.broadcast_rate = nla_get_u32_default(a[XPON_ATTR_BROADCAST_RATE],
						 cfg.broadcast_rate);
	cfg.multicast_rate = nla_get_u32_default(a[XPON_ATTR_MULTICAST_RATE],
						 cfg.multicast_rate);
	cfg.pcp = nla_get_u8_default(a[XPON_ATTR_UNI_PCP], cfg.pcp);
	if (cfg.pcp > 7 && cfg.pcp != XPON_RULE_PCP_KEEP)
		return -EINVAL;

	return xpon_nl_result(xpon, XPON_UAPI_REJECT_UNI, uni_id,
			      xpon_uni_set_config(xpon, uni_id, &cfg),
			      "UNI settings not applied");
}

static int xpon_nl_endpoint_set(struct sk_buff *skb, struct genl_info *info)
{
	struct xpon_device *xpon = info->user_ptr[0];
	struct xpon_endpoint_config cfg = {};

	if (!info->attrs[XPON_ATTR_ID])
		return -EINVAL;
	cfg.id = nla_get_u32(info->attrs[XPON_ATTR_ID]);
	if (info->attrs[XPON_ATTR_TYPE])
		cfg.type = nla_get_u8(info->attrs[XPON_ATTR_TYPE]);
	if (cfg.type == XPON_ENDPOINT_LLID) {
		if (!info->attrs[XPON_ATTR_LINK_ID])
			return -EINVAL;
		if (info->attrs[XPON_ATTR_WIRE_ID])
			cfg.wire_id = nla_get_u16(info->attrs[XPON_ATTR_WIRE_ID]);
	} else {
		if (!info->attrs[XPON_ATTR_WIRE_ID])
			return -EINVAL;
		cfg.wire_id = nla_get_u16(info->attrs[XPON_ATTR_WIRE_ID]);
	}
	if (info->attrs[XPON_ATTR_SCHEDULER_ID])
		cfg.scheduler_id = nla_get_u16(info->attrs[XPON_ATTR_SCHEDULER_ID]);
	if (info->attrs[XPON_ATTR_LINK_ID])
		cfg.link_id = nla_get_u32(info->attrs[XPON_ATTR_LINK_ID]);
	if (info->attrs[XPON_ATTR_QUEUE])
		cfg.queue = nla_get_u8(info->attrs[XPON_ATTR_QUEUE]);
	cfg.enabled = info->attrs[XPON_ATTR_ENABLED] ?
		      !!nla_get_u8(info->attrs[XPON_ATTR_ENABLED]) : true;

	return xpon_endpoint_set(xpon, &cfg);
}

static int xpon_nl_endpoint_del(struct sk_buff *skb, struct genl_info *info)
{
	struct xpon_device *xpon = info->user_ptr[0];

	if (!info->attrs[XPON_ATTR_ID])
		return -EINVAL;
	return xpon_endpoint_delete(xpon, nla_get_u32(info->attrs[XPON_ATTR_ID]));
}

static int xpon_nl_endpoint_dump(struct sk_buff *skb, struct netlink_callback *cb)
{
	struct xpon_device *xpon = genl_resolve_dev(genl_info_dump(cb)->attrs);
	struct xpon_endpoint *ep;
	unsigned long idx = cb->args[0];

	if (!xpon)
		return 0;

	mutex_lock(&xpon->prov_lock);
	xa_for_each_start(&xpon->endpoints, idx, ep, idx) {
		void *hdr = genlmsg_put(skb, NETLINK_CB(cb->skb).portid,
					cb->nlh->nlmsg_seq, &xpon_genl_family,
					NLM_F_MULTI, XPON_CMD_ENDPOINT_GET);
		if (!hdr)
			break;
		if (put_dev_ident(skb, xpon) ||
		    nla_put_u32(skb, XPON_ATTR_ID, ep->config.id) ||
		    nla_put_u8(skb, XPON_ATTR_TYPE, ep->config.type) ||
		    nla_put_u16(skb, XPON_ATTR_WIRE_ID, ep->config.wire_id) ||
		    nla_put_u16(skb, XPON_ATTR_SCHEDULER_ID, ep->config.scheduler_id) ||
		    nla_put_u32(skb, XPON_ATTR_LINK_ID, ep->config.link_id) ||
		    nla_put_u8(skb, XPON_ATTR_QUEUE, ep->config.queue) ||
		    nla_put_u8(skb, XPON_ATTR_ENABLED, ep->config.enabled) ||
		    (ep->netdev && nla_put_u32(skb, XPON_ATTR_NETDEV_IFINDEX,
					       ep->netdev->ifindex))) {
			genlmsg_cancel(skb, hdr);
			break;
		}
		genlmsg_end(skb, hdr);
		cb->args[0] = idx + 1;
	}
	mutex_unlock(&xpon->prov_lock);
	xpon_device_put(xpon);
	return skb->len;
}

static int xpon_nl_rule_new(struct sk_buff *skb, struct genl_info *info)
{
	struct xpon_device *xpon = info->user_ptr[0];
	struct xpon_rule r;

	/* xpon_rule_apply() compares rules as a whole, padding included. */
	memset(&r, 0, sizeof(r));
	r.origin = xpon_ctrl_is_owner(&xpon->omci_chan, genl_info_net(info),
				      info->snd_portid) ?
		   XPON_UAPI_RULE_OMCI : XPON_UAPI_RULE_USER;
	r.dir = info->attrs[XPON_ATTR_RULE_DIR] ?
		nla_get_u8(info->attrs[XPON_ATTR_RULE_DIR]) : XPON_UAPI_RULE_BIDIR;
	r.match.tag_count = 0xff;
	r.match.outer_vid = 0xffff;
	r.match.outer_pcp = 0xff;
	r.match.inner_vid = 0xffff;
	r.match.inner_pcp = 0xff;
	r.action.new_outer_pcp = XPON_RULE_PCP_KEEP;
	r.action.new_inner_pcp = XPON_RULE_PCP_KEEP;

	if (info->attrs[XPON_ATTR_ID])
		r.id = nla_get_u32(info->attrs[XPON_ATTR_ID]);
	if (info->attrs[XPON_ATTR_GENERATION])
		r.session = nla_get_u32(info->attrs[XPON_ATTR_GENERATION]);
	if (info->attrs[XPON_ATTR_RULE_DS_MODE])
		r.ds_mode = nla_get_u8(info->attrs[XPON_ATTR_RULE_DS_MODE]);
	if (info->attrs[XPON_ATTR_RULE_MULTICAST])
		r.multicast = nla_get_u8(info->attrs[XPON_ATTR_RULE_MULTICAST]);
	if (info->attrs[XPON_ATTR_RULE_PRIORITY])
		r.priority = nla_get_u16(info->attrs[XPON_ATTR_RULE_PRIORITY]);
	if (info->attrs[XPON_ATTR_UNI_ID])
		r.uni_id = nla_get_u16(info->attrs[XPON_ATTR_UNI_ID]);
	if (info->attrs[XPON_ATTR_WIRE_ID])
		r.wire_id = nla_get_u16(info->attrs[XPON_ATTR_WIRE_ID]);
	if (info->attrs[XPON_ATTR_ALLOC_ID])
		r.tcont_alloc_id = nla_get_u16(info->attrs[XPON_ATTR_ALLOC_ID]);
	if (info->attrs[XPON_ATTR_QUEUE])
		r.queue = nla_get_u8(info->attrs[XPON_ATTR_QUEUE]);

	if (info->attrs[XPON_ATTR_MATCH_TAG_COUNT])
		r.match.tag_count = nla_get_u8(info->attrs[XPON_ATTR_MATCH_TAG_COUNT]);
	if (info->attrs[XPON_ATTR_MATCH_OUTER_TPID])
		r.match.outer_tpid = cpu_to_be16(nla_get_u16(info->attrs[XPON_ATTR_MATCH_OUTER_TPID]));
	if (info->attrs[XPON_ATTR_MATCH_OUTER_VID])
		r.match.outer_vid = nla_get_u16(info->attrs[XPON_ATTR_MATCH_OUTER_VID]);
	if (info->attrs[XPON_ATTR_MATCH_OUTER_PCP])
		r.match.outer_pcp = nla_get_u8(info->attrs[XPON_ATTR_MATCH_OUTER_PCP]);
	if (info->attrs[XPON_ATTR_MATCH_INNER_TPID])
		r.match.inner_tpid = cpu_to_be16(nla_get_u16(info->attrs[XPON_ATTR_MATCH_INNER_TPID]));
	if (info->attrs[XPON_ATTR_MATCH_INNER_VID])
		r.match.inner_vid = nla_get_u16(info->attrs[XPON_ATTR_MATCH_INNER_VID]);
	if (info->attrs[XPON_ATTR_MATCH_INNER_PCP])
		r.match.inner_pcp = nla_get_u8(info->attrs[XPON_ATTR_MATCH_INNER_PCP]);
	if (info->attrs[XPON_ATTR_MATCH_ETHERTYPE])
		r.match.ethertype = cpu_to_be16(nla_get_u16(info->attrs[XPON_ATTR_MATCH_ETHERTYPE]));

	if (info->attrs[XPON_ATTR_ACT_DROP])
		r.action.drop = !!nla_get_u8(info->attrs[XPON_ATTR_ACT_DROP]);
	if (info->attrs[XPON_ATTR_ACT_POP_TAGS])
		r.action.pop_tags = nla_get_u8(info->attrs[XPON_ATTR_ACT_POP_TAGS]);
	if (info->attrs[XPON_ATTR_ACT_PUSH_OUTER])
		r.action.push_outer = !!nla_get_u8(info->attrs[XPON_ATTR_ACT_PUSH_OUTER]);
	if (info->attrs[XPON_ATTR_ACT_OUTER_TPID])
		r.action.new_outer_tpid = cpu_to_be16(nla_get_u16(info->attrs[XPON_ATTR_ACT_OUTER_TPID]));
	if (info->attrs[XPON_ATTR_ACT_OUTER_VID])
		r.action.new_outer_vid = nla_get_u16(info->attrs[XPON_ATTR_ACT_OUTER_VID]);
	if (info->attrs[XPON_ATTR_ACT_OUTER_PCP])
		r.action.new_outer_pcp = nla_get_u8(info->attrs[XPON_ATTR_ACT_OUTER_PCP]);
	if (info->attrs[XPON_ATTR_ACT_PUSH_INNER])
		r.action.push_inner = !!nla_get_u8(info->attrs[XPON_ATTR_ACT_PUSH_INNER]);
	if (info->attrs[XPON_ATTR_ACT_INNER_TPID])
		r.action.new_inner_tpid = cpu_to_be16(nla_get_u16(info->attrs[XPON_ATTR_ACT_INNER_TPID]));
	if (info->attrs[XPON_ATTR_ACT_INNER_VID])
		r.action.new_inner_vid = nla_get_u16(info->attrs[XPON_ATTR_ACT_INNER_VID]);
	if (info->attrs[XPON_ATTR_ACT_INNER_PCP])
		r.action.new_inner_pcp = nla_get_u8(info->attrs[XPON_ATTR_ACT_INNER_PCP]);
	if (info->attrs[XPON_ATTR_DSCP_MAP])
		nla_memcpy(r.action.dscp_map, info->attrs[XPON_ATTR_DSCP_MAP],
			   sizeof(r.action.dscp_map));

	return xpon_nl_result(xpon, XPON_UAPI_REJECT_RULE, r.id,
			      xpon_rule_apply(xpon, &r),
			      "VLAN rule not installed");
}

static int xpon_nl_rule_del(struct sk_buff *skb, struct genl_info *info)
{
	struct xpon_device *xpon = info->user_ptr[0];

	if (!info->attrs[XPON_ATTR_ID])
		return -EINVAL;
	return xpon_rule_delete(xpon, nla_get_u32(info->attrs[XPON_ATTR_ID]));
}

static int put_rule_match(struct sk_buff *skb, const struct xpon_vlan_match *m)
{
	if (nla_put_u8(skb, XPON_ATTR_MATCH_TAG_COUNT, m->tag_count) ||
	    nla_put_u16(skb, XPON_ATTR_MATCH_OUTER_TPID,
			be16_to_cpu(m->outer_tpid)) ||
	    nla_put_u16(skb, XPON_ATTR_MATCH_OUTER_VID, m->outer_vid) ||
	    nla_put_u8(skb, XPON_ATTR_MATCH_OUTER_PCP, m->outer_pcp) ||
	    nla_put_u16(skb, XPON_ATTR_MATCH_INNER_TPID,
			be16_to_cpu(m->inner_tpid)) ||
	    nla_put_u16(skb, XPON_ATTR_MATCH_INNER_VID, m->inner_vid) ||
	    nla_put_u8(skb, XPON_ATTR_MATCH_INNER_PCP, m->inner_pcp) ||
	    nla_put_u16(skb, XPON_ATTR_MATCH_ETHERTYPE,
			be16_to_cpu(m->ethertype)))
		return -EMSGSIZE;
	return 0;
}

static int put_rule_action(struct sk_buff *skb,
			   const struct xpon_vlan_action *a)
{
	if (nla_put_u8(skb, XPON_ATTR_ACT_DROP, a->drop) ||
	    nla_put_u8(skb, XPON_ATTR_ACT_POP_TAGS, a->pop_tags) ||
	    nla_put_u8(skb, XPON_ATTR_ACT_PUSH_OUTER, a->push_outer) ||
	    nla_put_u16(skb, XPON_ATTR_ACT_OUTER_TPID,
			be16_to_cpu(a->new_outer_tpid)) ||
	    nla_put_u16(skb, XPON_ATTR_ACT_OUTER_VID, a->new_outer_vid) ||
	    nla_put_u8(skb, XPON_ATTR_ACT_OUTER_PCP, a->new_outer_pcp) ||
	    nla_put_u8(skb, XPON_ATTR_ACT_PUSH_INNER, a->push_inner) ||
	    nla_put_u16(skb, XPON_ATTR_ACT_INNER_TPID,
			be16_to_cpu(a->new_inner_tpid)) ||
	    nla_put_u16(skb, XPON_ATTR_ACT_INNER_VID, a->new_inner_vid) ||
	    nla_put_u8(skb, XPON_ATTR_ACT_INNER_PCP, a->new_inner_pcp) ||
	    nla_put(skb, XPON_ATTR_DSCP_MAP, sizeof(a->dscp_map), a->dscp_map))
		return -EMSGSIZE;
	return 0;
}

static int xpon_nl_rule_dump(struct sk_buff *skb, struct netlink_callback *cb)
{
	struct xpon_device *xpon = genl_resolve_dev(genl_info_dump(cb)->attrs);
	struct xpon_rule *r;
	unsigned long idx = cb->args[0];

	if (!xpon)
		return 0;

	mutex_lock(&xpon->prov_lock);
	xa_for_each_start(&xpon->rules, idx, r, idx) {
		void *hdr = genlmsg_put(skb, NETLINK_CB(cb->skb).portid,
					cb->nlh->nlmsg_seq, &xpon_genl_family,
					NLM_F_MULTI, XPON_CMD_RULE_GET);
		if (!hdr)
			break;
		if (put_dev_ident(skb, xpon) ||
		    nla_put_u32(skb, XPON_ATTR_ID, r->id) ||
		    nla_put_u8(skb, XPON_ATTR_RULE_ORIGIN, r->origin) ||
		    nla_put_u8(skb, XPON_ATTR_RULE_DIR, r->dir) ||
		    nla_put_u16(skb, XPON_ATTR_RULE_PRIORITY, r->priority) ||
		    nla_put_u16(skb, XPON_ATTR_UNI_ID, r->uni_id) ||
		    nla_put_u16(skb, XPON_ATTR_WIRE_ID, r->wire_id) ||
		    nla_put_u16(skb, XPON_ATTR_ALLOC_ID, r->tcont_alloc_id) ||
		    nla_put_u8(skb, XPON_ATTR_QUEUE, r->queue) ||
		    nla_put_u8(skb, XPON_ATTR_OFFLOADED, r->offloaded) ||
		    nla_put_u8(skb, XPON_ATTR_RULE_DS_MODE, r->ds_mode) ||
		    nla_put_u8(skb, XPON_ATTR_RULE_MULTICAST, r->multicast) ||
		    put_rule_match(skb, &r->match) ||
		    put_rule_action(skb, &r->action)) {
			genlmsg_cancel(skb, hdr);
			break;
		}
		genlmsg_end(skb, hdr);
		cb->args[0] = idx + 1;
	}
	mutex_unlock(&xpon->prov_lock);
	xpon_device_put(xpon);
	return skb->len;
}

/* ---------------- OMCI & OAM Commands + Pluggable Transport ---------------- */

static int put_ctrl_stats(struct sk_buff *msg, struct xpon_ctrl_channel *ch)
{
	return nla_put_u8(msg, XPON_ATTR_BOUND, !!READ_ONCE(ch->nl_portid)) ||
	       nla_put_u64_64bit(msg, XPON_ATTR_RX_PACKETS,
				 atomic64_read(&ch->rx_packets), XPON_ATTR_PAD) ||
	       nla_put_u64_64bit(msg, XPON_ATTR_RX_BYTES,
				 atomic64_read(&ch->rx_bytes), XPON_ATTR_PAD) ||
	       nla_put_u64_64bit(msg, XPON_ATTR_RX_DROPPED,
				 atomic64_read(&ch->rx_dropped), XPON_ATTR_PAD) ||
	       nla_put_u64_64bit(msg, XPON_ATTR_TX_PACKETS,
				 atomic64_read(&ch->tx_packets), XPON_ATTR_PAD) ||
	       nla_put_u64_64bit(msg, XPON_ATTR_TX_BYTES,
				 atomic64_read(&ch->tx_bytes), XPON_ATTR_PAD) ||
	       nla_put_u64_64bit(msg, XPON_ATTR_TX_ERRORS,
				 atomic64_read(&ch->tx_errors), XPON_ATTR_PAD);
}

static int xpon_nl_omci_get(struct sk_buff *skb, struct genl_info *info)
{
	struct xpon_device *xpon = info->user_ptr[0];
	struct xpon_omcc omcc;
	struct sk_buff *msg;
	void *hdr;

	xpon_omcc_get(xpon, &omcc);

	msg = nlmsg_new(NLMSG_DEFAULT_SIZE, GFP_KERNEL);
	if (!msg)
		return -ENOMEM;
	hdr = genlmsg_put_reply(msg, info, &xpon_genl_family, 0,
				XPON_CMD_OMCI_GET);
	if (!hdr || put_dev_ident(msg, xpon) ||
	    nla_put_u8(msg, XPON_ATTR_CHANNEL_UP, omcc.up) ||
	    nla_put_u8(msg, XPON_ATTR_OPERATIONAL, omcc.operational) ||
	    nla_put_u16(msg, XPON_ATTR_ONU_ID, omcc.onu_id) ||
	    nla_put_u16(msg, XPON_ATTR_GEM_PORT_ID, omcc.gem_port_id) ||
	    nla_put_u32(msg, XPON_ATTR_GENERATION, omcc.generation) ||
	    put_ctrl_stats(msg, &xpon->omci_chan)) {
		nlmsg_free(msg);
		return -EMSGSIZE;
	}
	genlmsg_end(msg, hdr);
	return genlmsg_reply(msg, info);
}

static int xpon_nl_ctrl_bind(struct genl_info *info, bool is_omci)
{
	struct xpon_device *xpon = info->user_ptr[0];

	return xpon_ctrl_bind(is_omci ? &xpon->omci_chan : &xpon->oam_chan,
			      genl_info_net(info), info->snd_portid);
}

static int xpon_nl_ctrl_unbind(struct genl_info *info, bool is_omci)
{
	struct xpon_device *xpon = info->user_ptr[0];

	return xpon_ctrl_unbind(is_omci ? &xpon->omci_chan : &xpon->oam_chan,
				genl_info_net(info), info->snd_portid);
}

/* Send a frame, for the owner of the channel only. */
static int xpon_nl_ctrl_tx(struct genl_info *info, bool is_omci)
{
	struct xpon_device *xpon = info->user_ptr[0];
	struct xpon_ctrl_channel *ch;
	u16 port_id = 0;
	u32 flags = 0;

	ch = is_omci ? &xpon->omci_chan : &xpon->oam_chan;
	if (!xpon_ctrl_is_owner(ch, genl_info_net(info), info->snd_portid))
		return -EPERM;
	if (!info->attrs[XPON_ATTR_FRAME])
		return -EINVAL;
	if (info->attrs[XPON_ATTR_PORT_ID])
		port_id = nla_get_u16(info->attrs[XPON_ATTR_PORT_ID]);
	else if (info->attrs[XPON_ATTR_LINK_ID])
		port_id = nla_get_u32(info->attrs[XPON_ATTR_LINK_ID]);
	if (info->attrs[XPON_ATTR_FLAGS])
		flags = nla_get_u32(info->attrs[XPON_ATTR_FLAGS]);
	/* Do not answer the OLT with a response from an earlier session. */
	if (info->attrs[XPON_ATTR_GENERATION] &&
	    !xpon_omcc_is_current(xpon,
			nla_get_u32(info->attrs[XPON_ATTR_GENERATION])))
		return -ESTALE;

	return xpon_ctrl_tx(ch, nla_data(info->attrs[XPON_ATTR_FRAME]),
			    nla_len(info->attrs[XPON_ATTR_FRAME]),
			    port_id, flags);
}

/* The daemon has set up the services, or takes this back. */
static int xpon_nl_omci_set(struct sk_buff *skb, struct genl_info *info)
{
	struct xpon_device *xpon = info->user_ptr[0];

	if (!xpon_ctrl_is_owner(&xpon->omci_chan, genl_info_net(info),
				info->snd_portid))
		return -EPERM;
	if (!info->attrs[XPON_ATTR_GENERATION] ||
	    !info->attrs[XPON_ATTR_OPERATIONAL])
		return -EINVAL;

	return xpon_omcc_set_operational(xpon,
			nla_get_u32(info->attrs[XPON_ATTR_GENERATION]),
			nla_get_u8(info->attrs[XPON_ATTR_OPERATIONAL]));
}

static int xpon_nl_omci_begin(struct sk_buff *skb, struct genl_info *info)
{
	struct xpon_device *xpon = info->user_ptr[0];

	if (!xpon_ctrl_is_owner(&xpon->omci_chan, genl_info_net(info),
				info->snd_portid))
		return -EPERM;

	return xpon_services_begin(xpon,
			nla_get_u32_default(info->attrs[XPON_ATTR_GENERATION], 0));
}

static int xpon_nl_omci_commit(struct sk_buff *skb, struct genl_info *info)
{
	struct xpon_device *xpon = info->user_ptr[0];

	if (!xpon_ctrl_is_owner(&xpon->omci_chan, genl_info_net(info),
				info->snd_portid))
		return -EPERM;

	return xpon_services_commit(xpon,
			nla_get_u32_default(info->attrs[XPON_ATTR_GENERATION], 0));
}

static int xpon_nl_omci_bind(struct sk_buff *skb, struct genl_info *info)
{
	return xpon_nl_ctrl_bind(info, true);
}

static int xpon_nl_omci_unbind(struct sk_buff *skb, struct genl_info *info)
{
	return xpon_nl_ctrl_unbind(info, true);
}

static int xpon_nl_omci_tx(struct sk_buff *skb, struct genl_info *info)
{
	return xpon_nl_ctrl_tx(info, true);
}

static int xpon_nl_oam_get(struct sk_buff *skb, struct genl_info *info)
{
	struct xpon_device *xpon = info->user_ptr[0];
	struct sk_buff *msg;
	void *hdr;

	msg = nlmsg_new(NLMSG_DEFAULT_SIZE, GFP_KERNEL);
	if (!msg)
		return -ENOMEM;
	hdr = genlmsg_put_reply(msg, info, &xpon_genl_family, 0,
				XPON_CMD_OAM_GET);
	if (!hdr || put_dev_ident(msg, xpon) ||
	    put_ctrl_stats(msg, &xpon->oam_chan)) {
		nlmsg_free(msg);
		return -EMSGSIZE;
	}
	genlmsg_end(msg, hdr);
	return genlmsg_reply(msg, info);
}

static int xpon_nl_oam_bind(struct sk_buff *skb, struct genl_info *info)
{
	return xpon_nl_ctrl_bind(info, false);
}

static int xpon_nl_oam_unbind(struct sk_buff *skb, struct genl_info *info)
{
	return xpon_nl_ctrl_unbind(info, false);
}

static int xpon_nl_oam_tx(struct sk_buff *skb, struct genl_info *info)
{
	return xpon_nl_ctrl_tx(info, false);
}

static int xpon_nl_reject_dump(struct sk_buff *skb, struct netlink_callback *cb)
{
	struct xpon_device *xpon = genl_resolve_dev(genl_info_dump(cb)->attrs);
	struct xpon_reject r;
	unsigned int i;
	void *hdr;

	if (!xpon)
		return 0;

	for (i = cb->args[0]; i < XPON_MAX_REJECTS; i++) {
		if (!xpon_reject_get(xpon, i, &r))
			continue;
		hdr = genlmsg_put(skb, NETLINK_CB(cb->skb).portid,
				  cb->nlh->nlmsg_seq, &xpon_genl_family,
				  NLM_F_MULTI, XPON_CMD_REJECT_GET);
		if (!hdr)
			break;
		if (put_dev_ident(skb, xpon) ||
		    nla_put_u8(skb, XPON_ATTR_REJECT_BY, r.by) ||
		    nla_put_u8(skb, XPON_ATTR_REJECT_LAYER, r.layer) ||
		    nla_put_u32(skb, XPON_ATTR_REJECT_ID, r.id) ||
		    nla_put_u8(skb, XPON_ATTR_REJECT_DETAIL, r.detail) ||
		    nla_put_s32(skb, XPON_ATTR_REJECT_ERROR, r.err) ||
		    nla_put_u32(skb, XPON_ATTR_REJECT_MASK, r.mask) ||
		    nla_put_string(skb, XPON_ATTR_REJECT_REASON, r.reason) ||
		    nla_put_u32(skb, XPON_ATTR_REJECT_COUNT, r.count) ||
		    (r.msg_len && nla_put(skb, XPON_ATTR_REJECT_MESSAGE,
					  r.msg_len, r.msg)) ||
		    nla_put_u64_64bit(skb, XPON_ATTR_REJECT_FIRST, r.first_ns,
				      XPON_ATTR_PAD) ||
		    nla_put_u64_64bit(skb, XPON_ATTR_REJECT_LAST, r.last_ns,
				      XPON_ATTR_PAD)) {
			genlmsg_cancel(skb, hdr);
			break;
		}
		genlmsg_end(skb, hdr);
	}
	cb->args[0] = i;
	xpon_device_put(xpon);
	return skb->len;
}

static int xpon_nl_reject_clear(struct sk_buff *skb, struct genl_info *info)
{
	xpon_rejects_clear(info->user_ptr[0]);
	return 0;
}

/* The device lookup is common to all requests that are not dumps. */
static int xpon_nl_pre_doit(const struct genl_split_ops *ops,
			    struct sk_buff *skb, struct genl_info *info)
{
	info->user_ptr[0] = genl_resolve_dev(info->attrs);
	return info->user_ptr[0] ? 0 : -ENODEV;
}

static void xpon_nl_post_doit(const struct genl_split_ops *ops,
			      struct sk_buff *skb, struct genl_info *info)
{
	xpon_device_put(info->user_ptr[0]);
}

static const struct genl_ops xpon_genl_ops[] = {
	{ .cmd = XPON_CMD_DEV_GET, .doit = xpon_nl_dev_get, .dumpit = xpon_nl_dev_dump },
	{ .cmd = XPON_CMD_MODE_SET, .doit = xpon_nl_mode_set, .flags = GENL_ADMIN_PERM },
	{ .cmd = XPON_CMD_CONFIG_GET, .doit = xpon_nl_config_get, .flags = GENL_ADMIN_PERM },
	{ .cmd = XPON_CMD_CONFIG_SET, .doit = xpon_nl_config_set, .flags = GENL_ADMIN_PERM },
	{ .cmd = XPON_CMD_STATE_GET, .doit = xpon_nl_state_get },
	{ .cmd = XPON_CMD_HW_STATUS_GET, .doit = xpon_nl_hw_status_get },
	{ .cmd = XPON_CMD_TELEMETRY_GET, .doit = xpon_nl_telemetry_get },
	{ .cmd = XPON_CMD_CRYPTO_GET, .doit = xpon_nl_crypto_get },
	{ .cmd = XPON_CMD_PLOAM_GET, .doit = xpon_nl_ploam_get },
	{ .cmd = XPON_CMD_TCONT_GET, .dumpit = xpon_nl_tcont_dump },
	{ .cmd = XPON_CMD_TCONT_SET, .doit = xpon_nl_tcont_set, .flags = GENL_ADMIN_PERM },
	{ .cmd = XPON_CMD_GEM_GET, .dumpit = xpon_nl_gem_dump },
	{ .cmd = XPON_CMD_GEM_SET, .doit = xpon_nl_gem_set, .flags = GENL_ADMIN_PERM },
	{ .cmd = XPON_CMD_LINK_GET, .dumpit = xpon_nl_link_dump },
	{ .cmd = XPON_CMD_LINK_SET, .doit = xpon_nl_link_set, .flags = GENL_ADMIN_PERM },
	{ .cmd = XPON_CMD_REPORT_GET, .doit = xpon_nl_report_get },
	{ .cmd = XPON_CMD_REPORT_SET, .doit = xpon_nl_report_set, .flags = GENL_ADMIN_PERM },
	{ .cmd = XPON_CMD_UNI_GET, .dumpit = xpon_nl_uni_dump },
	{ .cmd = XPON_CMD_UNI_SET, .doit = xpon_nl_uni_set, .flags = GENL_ADMIN_PERM },
	{ .cmd = XPON_CMD_ENDPOINT_NEW, .doit = xpon_nl_endpoint_set, .flags = GENL_ADMIN_PERM },
	{ .cmd = XPON_CMD_ENDPOINT_GET, .dumpit = xpon_nl_endpoint_dump },
	{ .cmd = XPON_CMD_ENDPOINT_SET, .doit = xpon_nl_endpoint_set, .flags = GENL_ADMIN_PERM },
	{ .cmd = XPON_CMD_ENDPOINT_DEL, .doit = xpon_nl_endpoint_del, .flags = GENL_ADMIN_PERM },
	{ .cmd = XPON_CMD_RULE_NEW, .doit = xpon_nl_rule_new, .flags = GENL_ADMIN_PERM },
	{ .cmd = XPON_CMD_RULE_GET, .dumpit = xpon_nl_rule_dump },
	{ .cmd = XPON_CMD_RULE_DEL, .doit = xpon_nl_rule_del, .flags = GENL_ADMIN_PERM },
	{ .cmd = XPON_CMD_OMCI_GET, .doit = xpon_nl_omci_get },
	{ .cmd = XPON_CMD_OMCI_SET, .doit = xpon_nl_omci_set, .flags = GENL_ADMIN_PERM },
	{ .cmd = XPON_CMD_OMCI_BEGIN, .doit = xpon_nl_omci_begin, .flags = GENL_ADMIN_PERM },
	{ .cmd = XPON_CMD_OMCI_COMMIT, .doit = xpon_nl_omci_commit, .flags = GENL_ADMIN_PERM },
	{ .cmd = XPON_CMD_OMCI_BIND, .doit = xpon_nl_omci_bind, .flags = GENL_ADMIN_PERM },
	{ .cmd = XPON_CMD_OMCI_UNBIND, .doit = xpon_nl_omci_unbind, .flags = GENL_ADMIN_PERM },
	{ .cmd = XPON_CMD_OMCI_TX, .doit = xpon_nl_omci_tx, .flags = GENL_ADMIN_PERM },
	{ .cmd = XPON_CMD_OAM_GET, .doit = xpon_nl_oam_get },
	{ .cmd = XPON_CMD_OAM_BIND, .doit = xpon_nl_oam_bind, .flags = GENL_ADMIN_PERM },
	{ .cmd = XPON_CMD_OAM_UNBIND, .doit = xpon_nl_oam_unbind, .flags = GENL_ADMIN_PERM },
	{ .cmd = XPON_CMD_OAM_TX, .doit = xpon_nl_oam_tx, .flags = GENL_ADMIN_PERM },
	{ .cmd = XPON_CMD_REJECT_GET, .dumpit = xpon_nl_reject_dump },
	{ .cmd = XPON_CMD_REJECT_CLEAR, .doit = xpon_nl_reject_clear, .flags = GENL_ADMIN_PERM },
};

static struct genl_family xpon_genl_family = {
	.name = XPON_GENL_NAME,
	.version = XPON_GENL_VERSION,
	.maxattr = XPON_ATTR_MAX,
	.policy = xpon_genl_policy,
	.module = THIS_MODULE,
	.pre_doit = xpon_nl_pre_doit,
	.post_doit = xpon_nl_post_doit,
	.ops = xpon_genl_ops,
	.n_ops = ARRAY_SIZE(xpon_genl_ops),
	.mcgrps = xpon_mcgrps,
	.n_mcgrps = ARRAY_SIZE(xpon_mcgrps),
};

/* Tell all listeners about a change, together with the present state. */
void xpon_genl_notify_event(struct xpon_device *xpon, u32 events)
{
	struct sk_buff *msg;

	msg = nlmsg_new(NLMSG_DEFAULT_SIZE, GFP_KERNEL);
	if (!msg)
		return;
	if (fill_state_msg(msg, xpon, 0, 0, 0, XPON_CMD_EVENT, events)) {
		nlmsg_free(msg);
		return;
	}
	genlmsg_multicast_allns(&xpon_genl_family, msg, 0,
				XPON_MCGRP_IDX_EVENTS);
}

/*
 * Pass a frame to the daemon and to those that only listen. Returns 0 if the
 * daemon got it.
 */
int xpon_genl_deliver_ctrl(struct xpon_ctrl_channel *ch, struct sk_buff *skb,
			   u16 port_id, u32 flags)
{
	u8 cmd = ch->is_omci ? XPON_CMD_OMCI_RX : XPON_CMD_OAM_RX;
	struct sk_buff *msg, *copy;
	int ret = -ENOTCONN;
	struct net *net;
	struct xpon_omcc omcc;
	void *hdr;
	u32 portid;

	xpon_omcc_get(ch->xpon, &omcc);
	msg = nlmsg_new(skb->len + 128, GFP_ATOMIC);
	if (!msg)
		return -ENOMEM;

	hdr = genlmsg_put(msg, 0, 0, &xpon_genl_family, 0, cmd);
	if (!hdr || put_dev_ident(msg, ch->xpon) ||
	    nla_put_u16(msg, XPON_ATTR_PORT_ID, port_id) ||
	    nla_put_u64_64bit(msg, XPON_ATTR_SEQUENCE,
			      atomic64_inc_return(&ch->sequence),
			      XPON_ATTR_PAD) ||
	    nla_put_u32(msg, XPON_ATTR_FLAGS, flags) ||
	    (ch->is_omci &&
	     nla_put_u32(msg, XPON_ATTR_GENERATION, omcc.generation)) ||
	    nla_put(msg, XPON_ATTR_FRAME, skb->len, skb->data)) {
		nlmsg_free(msg);
		return -EMSGSIZE;
	}
	genlmsg_end(msg, hdr);

	rcu_read_lock();
	portid = xpon_ctrl_get_owner(ch, &net);
	if (portid) {
		copy = skb_clone(msg, GFP_ATOMIC);
		ret = copy ? genlmsg_unicast(net, copy, portid) : -ENOMEM;
	}
	rcu_read_unlock();

	genlmsg_multicast_allns(&xpon_genl_family, msg, 0,
				XPON_MCGRP_IDX_MONITOR);
	return ret;
}

struct nl_release_arg {
	struct net *net;
	u32 portid;
};

static int nl_release_cb(struct xpon_device *xpon, void *arg)
{
	struct nl_release_arg *r = arg;

	xpon_ctrl_unbind(&xpon->omci_chan, r->net, r->portid);
	xpon_ctrl_unbind(&xpon->oam_chan, r->net, r->portid);
	return 0;
}

/*
 * Release the channels when the socket of the daemon closes, which also happens
 * when it crashes.
 */
static int xpon_nl_notifier_call(struct notifier_block *nb,
				 unsigned long event, void *ptr)
{
	struct netlink_notify *n = ptr;
	struct nl_release_arg arg;

	if (event != NETLINK_URELEASE || n->protocol != NETLINK_GENERIC)
		return NOTIFY_DONE;

	arg.net = n->net;
	arg.portid = n->portid;
	xpon_for_each_device(nl_release_cb, &arg);
	return NOTIFY_DONE;
}

static struct notifier_block xpon_nl_notifier = {
	.notifier_call = xpon_nl_notifier_call,
};

int xpon_genl_init(void)
{
	int ret;

	ret = genl_register_family(&xpon_genl_family);
	if (ret)
		return ret;

	ret = netlink_register_notifier(&xpon_nl_notifier);
	if (ret) {
		genl_unregister_family(&xpon_genl_family);
		return ret;
	}
	return 0;
}

void xpon_genl_exit(void)
{
	netlink_unregister_notifier(&xpon_nl_notifier);
	genl_unregister_family(&xpon_genl_family);
}
