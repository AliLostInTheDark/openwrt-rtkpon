// SPDX-License-Identifier: GPL-2.0-only
/*
 * Test the cable of an Ethernet port over the ethtool netlink family, and print
 * the result as JSON. The link goes down for the time of the test.
 */
#include <linux/ethtool_netlink.h>
#include <net/if.h>
#include <stdlib.h>
#include "nl_transport.h"

#define TEST_TIMEOUT_SEC	15
#define NUM_PAIRS		4

static const char *const results[] = {
	[ETHTOOL_A_CABLE_RESULT_CODE_UNSPEC]		= "unknown",
	[ETHTOOL_A_CABLE_RESULT_CODE_OK]		= "ok",
	[ETHTOOL_A_CABLE_RESULT_CODE_OPEN]		= "open",
	[ETHTOOL_A_CABLE_RESULT_CODE_SAME_SHORT]	= "short",
	[ETHTOOL_A_CABLE_RESULT_CODE_CROSS_SHORT]	= "cross-short",
};

struct pair {
	uint8_t code;
	int64_t cm;		/* distance to the fault, negative if not known */
};

static void parse_nested(struct nlattr **tb, unsigned int max, struct nlattr *attr)
{
	parse_attrs(tb, max, nla_data_ptr(attr), nla_payload_len(attr));
}

static struct nlattr *first_attr(struct nlmsghdr *nlh, int *remaining)
{
	*remaining = nlh->nlmsg_len - NLMSG_LENGTH(GENL_HDRLEN);
	return (struct nlattr *)((char *)NLMSG_DATA(nlh) + GENL_HDRLEN);
}

/* Join the group that has the results, and note the ID of the family. */
static int family_reply(struct nlmsghdr *nlh, void *arg)
{
	struct nlattr *tb[CTRL_ATTR_MAX + 1], *group[CTRL_ATTR_MCAST_GRP_MAX + 1], *attr;
	struct genl_client *ctx = arg;
	int remaining, id;

	attr = first_attr(nlh, &remaining);
	parse_attrs(tb, CTRL_ATTR_MAX, attr, remaining);
	if (!tb[CTRL_ATTR_FAMILY_ID] || !tb[CTRL_ATTR_MCAST_GROUPS])
		return -ENOENT;
	ctx->family_id = attr_u16(tb[CTRL_ATTR_FAMILY_ID]);

	remaining = nla_payload_len(tb[CTRL_ATTR_MCAST_GROUPS]);
	for (attr = nla_data_ptr(tb[CTRL_ATTR_MCAST_GROUPS]); attr_ok(attr, remaining);
	     attr = attr_next(attr, &remaining)) {
		parse_nested(group, CTRL_ATTR_MCAST_GRP_MAX, attr);
		if (!group[CTRL_ATTR_MCAST_GRP_NAME] || !group[CTRL_ATTR_MCAST_GRP_ID] ||
		    strcmp(nla_data_ptr(group[CTRL_ATTR_MCAST_GRP_NAME]),
			   ETHTOOL_MCGRP_MONITOR_NAME))
			continue;
		id = attr_u32(group[CTRL_ATTR_MCAST_GRP_ID]);
		return setsockopt(ctx->fd, SOL_NETLINK, NETLINK_ADD_MEMBERSHIP, &id,
				  sizeof(id)) ? -errno : 0;
	}
	return -ENOENT;
}

static int open_client(struct genl_client *ctx)
{
	struct timeval timeout = { .tv_sec = TEST_TIMEOUT_SEC };
	struct sockaddr_nl local = { .nl_family = AF_NETLINK };
	struct nl_request req;

	ctx->fd = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC, NETLINK_GENERIC);
	if (ctx->fd < 0 || bind(ctx->fd, (struct sockaddr *)&local, sizeof(local)) ||
	    setsockopt(ctx->fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)))
		return -errno;

	request_init(ctx, &req, GENL_ID_CTRL, CTRL_CMD_GETFAMILY, 1, 0);
	add_attr(&req, CTRL_ATTR_FAMILY_NAME, ETHTOOL_GENL_NAME, sizeof(ETHTOOL_GENL_NAME));
	return request_exec(ctx, &req, true, family_reply, ctx);
}

static int start_test(struct genl_client *ctx, unsigned int ifindex)
{
	struct { struct nlattr attr; uint32_t ifindex; } header = {
		{ sizeof(header), ETHTOOL_A_HEADER_DEV_INDEX }, ifindex,
	};
	struct nl_request req;

	request_init(ctx, &req, ctx->family_id, ETHTOOL_MSG_CABLE_TEST_ACT,
		     ETHTOOL_GENL_VERSION, 0);
	add_attr(&req, ETHTOOL_A_CABLE_TEST_HEADER | NLA_F_NESTED, &header, sizeof(header));
	return request_exec(ctx, &req, false, NULL, NULL);
}

static void parse_results(struct nlattr *nest, struct pair *pairs)
{
	struct nlattr *tb[ETHTOOL_A_CABLE_FAULT_LENGTH_MAX + 1], *attr;
	int remaining = nla_payload_len(nest);
	unsigned int pair;

	for (attr = nla_data_ptr(nest); attr_ok(attr, remaining);
	     attr = attr_next(attr, &remaining)) {
		switch (attr->nla_type & NLA_TYPE_MASK) {
		case ETHTOOL_A_CABLE_NEST_RESULT:
			parse_nested(tb, ETHTOOL_A_CABLE_RESULT_CODE, attr);
			pair = attr_u8(tb[ETHTOOL_A_CABLE_RESULT_PAIR]);
			if (pair < NUM_PAIRS)
				pairs[pair].code = attr_u8(tb[ETHTOOL_A_CABLE_RESULT_CODE]);
			break;
		case ETHTOOL_A_CABLE_NEST_FAULT_LENGTH:
			parse_nested(tb, ETHTOOL_A_CABLE_FAULT_LENGTH_CM, attr);
			pair = attr_u8(tb[ETHTOOL_A_CABLE_FAULT_LENGTH_PAIR]);
			if (pair < NUM_PAIRS)
				pairs[pair].cm = attr_u32(tb[ETHTOOL_A_CABLE_FAULT_LENGTH_CM]);
			break;
		}
	}
}

/* Read a notification. Return 1 if it has the results of the port. */
static int read_results(struct nlmsghdr *nlh, uint16_t family, unsigned int ifindex,
			struct pair *pairs)
{
	struct nlattr *tb[ETHTOOL_A_CABLE_TEST_NTF_MAX + 1], *header[ETHTOOL_A_HEADER_MAX + 1];
	struct nlattr *attr;
	int remaining;

	if (nlh->nlmsg_type != family || nlh->nlmsg_len < NLMSG_LENGTH(GENL_HDRLEN) ||
	    ((struct genlmsghdr *)NLMSG_DATA(nlh))->cmd != ETHTOOL_MSG_CABLE_TEST_NTF)
		return 0;

	attr = first_attr(nlh, &remaining);
	parse_attrs(tb, ETHTOOL_A_CABLE_TEST_NTF_MAX, attr, remaining);
	if (!tb[ETHTOOL_A_CABLE_TEST_NTF_HEADER] ||
	    attr_u8(tb[ETHTOOL_A_CABLE_TEST_NTF_STATUS]) !=
	    ETHTOOL_A_CABLE_TEST_NTF_STATUS_COMPLETED)
		return 0;
	parse_nested(header, ETHTOOL_A_HEADER_MAX, tb[ETHTOOL_A_CABLE_TEST_NTF_HEADER]);
	if (attr_u32(header[ETHTOOL_A_HEADER_DEV_INDEX]) != ifindex)
		return 0;

	if (tb[ETHTOOL_A_CABLE_TEST_NTF_NEST])
		parse_results(tb[ETHTOOL_A_CABLE_TEST_NTF_NEST], pairs);
	return 1;
}

static int wait_results(struct genl_client *ctx, unsigned int ifindex, struct pair *pairs)
{
	static unsigned char buf[XPON_NL_RX_SIZE];
	struct nlmsghdr *nlh;
	ssize_t len;

	for (;;) {
		len = recv(ctx->fd, buf, sizeof(buf), 0);
		if (len < 0 && errno == EINTR)
			continue;
		if (len < 0)
			return errno == EAGAIN ? -ETIMEDOUT : -errno;
		for (nlh = (struct nlmsghdr *)buf; NLMSG_OK(nlh, len);
		     nlh = NLMSG_NEXT(nlh, len))
			if (read_results(nlh, ctx->family_id, ifindex, pairs))
				return 0;
	}
}

static void print_results(const struct pair *pairs)
{
	/* The contacts of the pairs A to D on the socket */
	static const char *const contacts[NUM_PAIRS] = { "1-2", "3-6", "4-5", "7-8" };
	unsigned int i;

	printf("[");
	for (i = 0; i < NUM_PAIRS; i++) {
		uint8_t code = pairs[i].code;

		printf("%s{\"pair\":\"%s\",\"result\":\"%s\"", i ? "," : "", contacts[i],
		       code < sizeof(results) / sizeof(*results) ? results[code] :
								   "mismatch");
		if (pairs[i].cm >= 0)
			printf(",\"cm\":%lld", (long long)pairs[i].cm);
		printf("}");
	}
	printf("]\n");
}

int main(int argc, char **argv)
{
	struct pair pairs[NUM_PAIRS] = { { 0, -1 }, { 0, -1 }, { 0, -1 }, { 0, -1 } };
	struct genl_client ctx = {};
	unsigned int ifindex;
	int ret;

	if (argc != 2) {
		fprintf(stderr, "usage: %s PORT\n", argv[0]);
		return 2;
	}
	ifindex = if_nametoindex(argv[1]);
	ret = ifindex ? open_client(&ctx) : -errno;
	if (!ret)
		ret = start_test(&ctx, ifindex);
	if (!ret)
		ret = wait_results(&ctx, ifindex, pairs);
	if (ret) {
		fprintf(stderr, "%s: %s\n", argv[1],
			ret == -EOPNOTSUPP ? "this port has no cable test" : strerror(-ret));
		return 1;
	}
	print_results(pairs);
	return 0;
}
