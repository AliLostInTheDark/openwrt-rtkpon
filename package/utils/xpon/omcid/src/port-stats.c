// SPDX-License-Identifier: GPL-2.0-only
/*
 * The standard Ethernet counters of a port, read over the ethtool netlink
 * family. They have the names that the kernel gives them (IEEE 802.3 clause 30
 * and RFC 2819). A frame size bucket is "rx" or "tx" and its lowest size, 64 for
 * the first one.
 */
#include <errno.h>
#include <net/if.h>
#include <stdio.h>
#include <string.h>
#include <linux/ethtool_netlink.h>
#include "port-stats.h"
#include "transport.h"

static const struct {
	const char *name;
	uint8_t group, id;
} counters[] = {
	{ "SingleCollisionFrames", ETHTOOL_STATS_ETH_MAC, ETHTOOL_A_STATS_ETH_MAC_3_SINGLE_COL },
	{ "MultipleCollisionFrames", ETHTOOL_STATS_ETH_MAC, ETHTOOL_A_STATS_ETH_MAC_4_MULTI_COL },
	{ "AlignmentErrors", ETHTOOL_STATS_ETH_MAC, ETHTOOL_A_STATS_ETH_MAC_7_ALIGN_ERR },
	{ "FramesWithDeferredXmissions", ETHTOOL_STATS_ETH_MAC, ETHTOOL_A_STATS_ETH_MAC_9_TX_DEFER },
	{ "LateCollisions", ETHTOOL_STATS_ETH_MAC, ETHTOOL_A_STATS_ETH_MAC_10_LATE_COL },
	{ "FramesAbortedDueToXSColls", ETHTOOL_STATS_ETH_MAC, ETHTOOL_A_STATS_ETH_MAC_11_XS_COL },
	{ "FramesLostDueToIntMACXmitError", ETHTOOL_STATS_ETH_MAC,
	  ETHTOOL_A_STATS_ETH_MAC_12_TX_INT_ERR },
	{ "CarrierSenseErrors", ETHTOOL_STATS_ETH_MAC, ETHTOOL_A_STATS_ETH_MAC_13_CS_ERR },
	{ "FramesLostDueToIntMACRcvError", ETHTOOL_STATS_ETH_MAC,
	  ETHTOOL_A_STATS_ETH_MAC_15_RX_INT_ERR },
	{ "MulticastFramesXmittedOK", ETHTOOL_STATS_ETH_MAC, ETHTOOL_A_STATS_ETH_MAC_18_TX_MCAST },
	{ "BroadcastFramesXmittedOK", ETHTOOL_STATS_ETH_MAC, ETHTOOL_A_STATS_ETH_MAC_19_TX_BCAST },
	{ "MulticastFramesReceivedOK", ETHTOOL_STATS_ETH_MAC, ETHTOOL_A_STATS_ETH_MAC_21_RX_MCAST },
	{ "BroadcastFramesReceivedOK", ETHTOOL_STATS_ETH_MAC, ETHTOOL_A_STATS_ETH_MAC_22_RX_BCAST },
	{ "etherStatsUndersizePkts", ETHTOOL_STATS_RMON, ETHTOOL_A_STATS_RMON_UNDERSIZE },
	{ "etherStatsOversizePkts", ETHTOOL_STATS_RMON, ETHTOOL_A_STATS_RMON_OVERSIZE },
	{ "etherStatsFragments", ETHTOOL_STATS_RMON, ETHTOOL_A_STATS_RMON_FRAG },
	{ "etherStatsJabbers", ETHTOOL_STATS_RMON, ETHTOOL_A_STATS_RMON_JABBER },
};

static const struct nlattr *next_attr(const struct nlattr *nest, const struct nlattr *a)
{
	const char *end = (const char *)nest + nest->nla_len;
	const char *p = a ? (const char *)a + NLA_ALIGN(a->nla_len) : omcid_data(nest);

	a = (const void *)p;
	if (end - p < NLA_HDRLEN || a->nla_len < NLA_HDRLEN || a->nla_len > end - p)
		return NULL;
	return a;
}

#define for_each_attr(_a, _nest) \
	for (_a = next_attr(_nest, NULL); _a; _a = next_attr(_nest, _a))

static int attr_type(const struct nlattr *a)
{
	return a->nla_type & NLA_TYPE_MASK;
}

static void store(const char *const *names, unsigned int count, __u64 *value,
		  const char *name, __u64 v)
{
	unsigned int i;

	for (i = 0; i < count; i++)
		if (names[i] && !strcmp(names[i], name))
			value[i] = v;
}

static void read_counter(const struct nlattr *stat, uint32_t group,
			 const char *const *names, unsigned int count, __u64 *value)
{
	const struct nlattr *a;
	unsigned int i;
	__u64 v;

	for_each_attr(a, stat) {
		/* A 64-bit value can have a padding attribute before it. */
		if (omcid_scalar(a, &v, sizeof(v)))
			continue;
		for (i = 0; i < sizeof(counters) / sizeof(counters[0]); i++)
			if (counters[i].group == group && counters[i].id == attr_type(a))
				store(names, count, value, counters[i].name, v);
	}
}

static void read_bucket(const struct nlattr *bucket, const char *direction,
			const char *const *names, unsigned int count, __u64 *value)
{
	const struct nlattr *a;
	uint32_t low = 0;
	__u64 v = 0;
	char name[16];

	for_each_attr(a, bucket) {
		if (attr_type(a) == ETHTOOL_A_STATS_GRP_HIST_BKT_LOW)
			omcid_scalar(a, &low, sizeof(low));
		else if (attr_type(a) == ETHTOOL_A_STATS_GRP_HIST_VAL)
			omcid_scalar(a, &v, sizeof(v));
	}
	snprintf(name, sizeof(name), "%s%u", direction, low > 64 ? low : 64);
	store(names, count, value, name, v);
}

static void read_group(const struct nlattr *group, const char *const *names,
		       unsigned int count, __u64 *value)
{
	const struct nlattr *a;
	uint32_t id = UINT32_MAX;

	/* The kernel puts the ID of the group first. */
	for_each_attr(a, group) {
		switch (attr_type(a)) {
		case ETHTOOL_A_STATS_GRP_ID:
			omcid_scalar(a, &id, sizeof(id));
			break;
		case ETHTOOL_A_STATS_GRP_STAT:
			read_counter(a, id, names, count, value);
			break;
		case ETHTOOL_A_STATS_GRP_HIST_RX:
			read_bucket(a, "rx", names, count, value);
			break;
		case ETHTOOL_A_STATS_GRP_HIST_TX:
			read_bucket(a, "tx", names, count, value);
			break;
		}
	}
}

/* Set each counter of @names that the port has. The others keep their value. */
int omcid_port_stats(const char *ifname, const char *const *names, unsigned int count,
		     __u64 *value)
{
	static struct omcid_transport ethtool = { .fd = -1 };
	uint32_t groups = 1 << ETHTOOL_STATS_ETH_MAC | 1 << ETHTOOL_STATS_RMON;
	uint32_t ifindex = if_nametoindex(ifname), size = __ETHTOOL_STATS_CNT;
	struct {
		struct nlattr index;
		uint32_t ifindex;
	} header = {
		{ sizeof(header), ETHTOOL_A_HEADER_DEV_INDEX }, ifindex,
	};
	struct {
		struct nlattr nomask, size;
		uint32_t bits;
		struct nlattr value;
		uint32_t groups;
	} bitset = {
		{ NLA_HDRLEN, ETHTOOL_A_BITSET_NOMASK },
		{ NLA_HDRLEN + sizeof(size), ETHTOOL_A_BITSET_SIZE }, size,
		{ NLA_HDRLEN + sizeof(groups), ETHTOOL_A_BITSET_VALUE }, groups,
	};
	struct omcid_message reply;
	struct omcid_request q;
	const struct nlattr *a;
	struct nlattr *all;
	int ret;

	if (!ifindex)
		return -ENODEV;
	if (ethtool.fd < 0) {
		ret = omcid_transport_open(&ethtool, 0, ETHTOOL_GENL_NAME,
					   ETHTOOL_GENL_VERSION, NULL);
		if (ret)
			return ret;
		ethtool.reply = ETHTOOL_MSG_STATS_GET_REPLY;
	}
	omcid_request_init(&q, ethtool.family, ETHTOOL_MSG_STATS_GET);
	q.generic.version = ETHTOOL_GENL_VERSION;
	omcid_put(&q, ETHTOOL_A_STATS_HEADER | NLA_F_NESTED, &header, sizeof(header));
	omcid_put(&q, ETHTOOL_A_STATS_GROUPS | NLA_F_NESTED, &bitset, sizeof(bitset));
	ret = omcid_rpc(&ethtool, &q, true, &reply);
	if (ret) {
		/* The answer can still come, so do not use this socket again. */
		omcid_transport_close(&ethtool);
		return ret;
	}
	/* Treat the attributes of the message like those of a nest. */
	all = (void *)(reply.data + NLMSG_HDRLEN + GENL_HDRLEN - NLA_HDRLEN);
	all->nla_len = reply.len - NLMSG_HDRLEN - GENL_HDRLEN + NLA_HDRLEN;
	for_each_attr(a, all)
		if (attr_type(a) == ETHTOOL_A_STATS_GRP)
			read_group(a, names, count, value);
	return 0;
}
