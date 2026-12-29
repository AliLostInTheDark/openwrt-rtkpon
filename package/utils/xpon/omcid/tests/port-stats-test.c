// SPDX-License-Identifier: GPL-2.0-only
/* Reads the counters out of a group as the kernel sends it on a 32-bit machine. */
#include <assert.h>
#include "../src/port-stats.c"

static struct {
	size_t len;
	unsigned char data[512] __attribute__((aligned(8)));
} group;

static struct nlattr *put(uint16_t type, const void *value, size_t len)
{
	struct nlattr *a = (void *)(group.data + group.len);

	a->nla_type = type;
	a->nla_len = NLA_HDRLEN + len;
	if (len)
		memcpy(a + 1, value, len);
	group.len += NLA_ALIGN(a->nla_len);
	return a;
}

static void end(struct nlattr *nest)
{
	nest->nla_len = group.data + group.len - (unsigned char *)nest;
}

static void put_stat(uint16_t type, __u64 value)
{
	struct nlattr *nest = put(ETHTOOL_A_STATS_GRP_STAT, NULL, 0);

	put(-1, NULL, 0);
	put(type, &value, sizeof(value));
	end(nest);
}

static void put_bucket(uint16_t direction, uint32_t low, uint32_t high, __u64 value)
{
	struct nlattr *nest = put(direction, NULL, 0);

	put(ETHTOOL_A_STATS_GRP_HIST_BKT_LOW, &low, sizeof(low));
	put(ETHTOOL_A_STATS_GRP_HIST_BKT_HI, &high, sizeof(high));
	put(ETHTOOL_A_STATS_GRP_HIST_VAL, &value, sizeof(value));
	end(nest);
}

int main(void)
{
	static const char *const names[] = {
		"rx64", "rx1024", "tx1024", "etherStatsJabbers", NULL,
		"SingleCollisionFrames", "etherStatsFragments",
	};
	__u64 value[7] = { [6] = 99 };
	uint32_t id = ETHTOOL_STATS_RMON;
	struct nlattr *all = put(ETHTOOL_A_STATS_GRP, NULL, 0);

	put(ETHTOOL_A_STATS_GRP_ID, &id, sizeof(id));
	put_stat(ETHTOOL_A_STATS_RMON_JABBER, 7);
	put_bucket(ETHTOOL_A_STATS_GRP_HIST_RX, 0, 64, 1);
	put_bucket(ETHTOOL_A_STATS_GRP_HIST_RX, 1024, 1518, 2);
	put_bucket(ETHTOOL_A_STATS_GRP_HIST_TX, 1024, 1518, 1ULL << 40);
	end(all);
	read_group(all, names, 7, value);
	assert(value[0] == 1 && value[1] == 2 && value[2] == 1ULL << 40 && value[3] == 7);
	/* no such counter in this group, and one the port does not have */
	assert(!value[5] && value[6] == 99);

	/* a value cut off at the end is not read */
	all->nla_len -= 8;
	memset(value, 0, sizeof(value));
	read_group(all, names, 7, value);
	assert(value[1] == 2 && !value[2]);
	puts("port-stats-test: passed");
	return 0;
}
