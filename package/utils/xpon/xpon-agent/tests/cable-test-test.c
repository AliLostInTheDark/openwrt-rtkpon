// SPDX-License-Identifier: GPL-2.0-only
/* Read a notification as the kernel sends it: one good pair and one open. */
#include <assert.h>
#define main cable_test_main
#include "../src/cable-test.c"
#undef main

static struct nl_request req;

static struct nlattr *nest_start(uint16_t type)
{
	struct nlattr *nest = (void *)(req.buf + req.nlh->nlmsg_len);

	add_attr(&req, type | NLA_F_NESTED, NULL, 0);
	return nest;
}

static void nest_end(struct nlattr *nest)
{
	nest->nla_len = req.buf + req.nlh->nlmsg_len - (unsigned char *)nest;
}

static void add_result(uint8_t pair, uint8_t code)
{
	struct nlattr *nest = nest_start(ETHTOOL_A_CABLE_NEST_RESULT);

	add_u8(&req, ETHTOOL_A_CABLE_RESULT_PAIR, pair);
	add_u8(&req, ETHTOOL_A_CABLE_RESULT_CODE, code);
	nest_end(nest);
}

int main(void)
{
	struct pair pairs[NUM_PAIRS] = { { 0, -1 }, { 0, -1 }, { 0, -1 }, { 0, -1 } };
	struct genl_client ctx = {};
	struct nlattr *nest, *length;

	request_init(&ctx, &req, 21, ETHTOOL_MSG_CABLE_TEST_NTF, 1, 0);
	nest = nest_start(ETHTOOL_A_CABLE_TEST_NTF_HEADER);
	add_u32(&req, ETHTOOL_A_HEADER_DEV_INDEX, 3);
	nest_end(nest);
	add_u8(&req, ETHTOOL_A_CABLE_TEST_NTF_STATUS,
	       ETHTOOL_A_CABLE_TEST_NTF_STATUS_COMPLETED);
	nest = nest_start(ETHTOOL_A_CABLE_TEST_NTF_NEST);
	add_result(0, ETHTOOL_A_CABLE_RESULT_CODE_OK);
	add_result(1, ETHTOOL_A_CABLE_RESULT_CODE_OPEN);
	length = nest_start(ETHTOOL_A_CABLE_NEST_FAULT_LENGTH);
	add_u8(&req, ETHTOOL_A_CABLE_FAULT_LENGTH_PAIR, 1);
	add_u32(&req, ETHTOOL_A_CABLE_FAULT_LENGTH_CM, 1250);
	nest_end(length);
	nest_end(nest);

	assert(!read_results(req.nlh, 21, 4, pairs));
	assert(!read_results(req.nlh, 22, 3, pairs));
	assert(read_results(req.nlh, 21, 3, pairs) == 1);
	assert(pairs[0].code == ETHTOOL_A_CABLE_RESULT_CODE_OK && pairs[0].cm < 0);
	assert(pairs[1].code == ETHTOOL_A_CABLE_RESULT_CODE_OPEN && pairs[1].cm == 1250);
	print_results(pairs);
	return 0;
}
