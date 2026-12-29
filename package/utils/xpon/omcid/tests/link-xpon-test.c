// SPDX-License-Identifier: GPL-2.0-only
/* T-CONTs, GEM ports and services on a stand-in for the xPON core. */
#define _GNU_SOURCE
#include <assert.h>

#define omcid_rpc transport_rpc
#define omcid_dump transport_dump
#include "../src/transport.c"
#undef omcid_rpc
#undef omcid_dump
int omcid_rpc(struct omcid_transport *t, struct omcid_request *q, bool reply,
	      struct omcid_message *out);
int omcid_dump(struct omcid_transport *t, struct omcid_request *q,
	       int (*fn)(const struct nlmsghdr *n, void *arg), void *arg);
#include "../src/link-xpon.c"

#define CHECK(v) do { assert(v); checks++; } while (0)

static unsigned int checks, writes;
/* As in the core: sorted by Alloc-ID, the slot tells the order of assignment. */
static struct { u16 id, slot, entity; } assigned[8];
static unsigned int assigned_count;
static struct { u16 port, alloc_id; } gems[8];
static u16 service_alloc, match_vid, new_vid;
static int transmit = -1;
static u16 new_tpid, inner_vid;
static u8 pop_tags;

int omcid_rpc(struct omcid_transport *t, struct omcid_request *q, bool reply,
	      struct omcid_message *out)
{
	const struct nlattr *tb[XPON_ATTR_MAX + 1];
	unsigned int i, slot = 0;
	u16 alloc_id, port;

	if (q->generic.cmd == XPON_CMD_HW_STATUS_GET) {
		struct omcid_request r;

		omcid_request_init(&r, 1, XPON_CMD_HW_STATUS_GET);
		put_u8(&r, XPON_ATTR_FEC_DS, 1);
		put_u8(&r, XPON_ATTR_FEC_US, 0);
		memcpy(out->data, &r.header, r.header.nlmsg_len);
		return 0;
	}
	if (q->generic.cmd == XPON_CMD_TELEMETRY_GET)
		return -ENODEV;

	assert(!reply && !omcid_parse(&q->header, tb, XPON_ATTR_MAX));
	alloc_id = tb[XPON_ATTR_ALLOC_ID] ? get_u16(tb[XPON_ATTR_ALLOC_ID]) : NO_ALLOC;
	writes++;
	switch (q->generic.cmd) {
	case XPON_CMD_TCONT_SET:
		for (i = 0; i < assigned_count; i++) {
			if (assigned[i].id != alloc_id)
				continue;
			assigned[i].entity = get_u16(tb[XPON_ATTR_ME_ID]);
			return 0;
		}
		return -EAGAIN;
	case XPON_CMD_GEM_SET:
		port = get_u16(tb[XPON_ATTR_GEM_PORT_ID]);
		for (i = 0; i < ARRAY_SIZE(gems); i++)
			if (gems[i].port == port || !gems[i].port)
				slot = i;
		gems[slot].port = tb[XPON_ATTR_ENABLED] ? 0 : port;
		gems[slot].alloc_id = alloc_id;
		return 0;
	case XPON_CMD_RULE_NEW:
		service_alloc = alloc_id;
		match_vid = tb[XPON_ATTR_MATCH_OUTER_VID] ?
			get_u16(tb[XPON_ATTR_MATCH_OUTER_VID]) : 0;
		new_vid = tb[XPON_ATTR_ACT_OUTER_VID] ?
			get_u16(tb[XPON_ATTR_ACT_OUTER_VID]) : 0;
		new_tpid = tb[XPON_ATTR_ACT_OUTER_TPID] ?
			get_u16(tb[XPON_ATTR_ACT_OUTER_TPID]) : 0;
		inner_vid = tb[XPON_ATTR_ACT_INNER_VID] ?
			get_u16(tb[XPON_ATTR_ACT_INNER_VID]) : 0;
		pop_tags = tb[XPON_ATTR_ACT_POP_TAGS] ?
			get_u8(tb[XPON_ATTR_ACT_POP_TAGS]) : 0;
		return 0;
	case XPON_CMD_CONFIG_SET:
		assert(get_u16(tb[XPON_ATTR_CONFIG_KEY]) == XPON_CFG_TRANSMIT);
		transmit = get_u8(tb[XPON_ATTR_CONFIG_VALUE]);
		return 0;
	case XPON_CMD_UNI_SET:
		return get_u16(tb[XPON_ATTR_UNI_ID]) > 2 ? -ENOENT : 0;
	default:
		return -EOPNOTSUPP;
	}
}

int omcid_dump(struct omcid_transport *t, struct omcid_request *q,
	       int (*fn)(const struct nlmsghdr *n, void *arg), void *arg)
{
	unsigned int i;
	int ret = 0;

	if (q->generic.cmd == XPON_CMD_GEM_GET) {
		for (i = 0; i < ARRAY_SIZE(gems) && !ret; i++) {
			struct omcid_request r;
			u64 bytes = gems[i].port * 100ULL;

			omcid_request_init(&r, 1, XPON_CMD_GEM_GET);
			put_u16(&r, XPON_ATTR_GEM_PORT_ID, gems[i].port);
			omcid_put(&r, XPON_ATTR_RX_BYTES, &bytes, sizeof(bytes));
			ret = fn(&r.header, arg);
		}
		return ret;
	}
	assert(q->generic.cmd == XPON_CMD_TCONT_GET);
	for (i = 0; i < assigned_count && !ret; i++) {
		struct omcid_request r;

		omcid_request_init(&r, 1, XPON_CMD_TCONT_GET);
		put_u16(&r, XPON_ATTR_ALLOC_ID, assigned[i].id);
		put_u16(&r, XPON_ATTR_HW_SLOT, assigned[i].slot);
		ret = fn(&r.header, arg);
	}
	return ret;
}

static u16 gem_alloc(u16 port)
{
	unsigned int i;

	for (i = 0; i < ARRAY_SIZE(gems); i++)
		if (gems[i].port == port)
			return gems[i].alloc_id;
	return 0;
}

static int tcont(struct omcid *ctx, u16 entity, u16 alloc_id)
{
	struct omci_backend_tcont q = { .entity = entity, .alloc_id = alloc_id, .valid = 1 };

	return omcid_link_backend(ctx, OMCI_BACKEND_TCONT, &q, sizeof(q), NULL, 0);
}

static int gem(struct omcid *ctx, u16 entity, u16 port, u16 tcont_entity)
{
	struct omci_backend_gem q = { .entity = entity, .gem_port = port,
		.tcont = tcont_entity, .direction = 3, .valid = 1 };

	return omcid_link_backend(ctx, OMCI_BACKEND_GEM, &q, sizeof(q), NULL, 0);
}

static bool keeps(u32 changed)
{
	struct omcid_request q;

	omcid_request_init(&q, 1, XPON_CMD_EVENT);
	put_u32(&q, XPON_ATTR_CHANGED, changed);
	return is_wanted(&q.header);
}

int main(void)
{
	struct omci_backend_telemetry telemetry;
	struct omci_backend_gem_stats stats = {};
	static struct omcid ctx;
	struct omci_backend_service service = { .cookie = 1, .gem_port = 100,
		.tcont_entity = TCONT_BASE, .alloc_id = NO_ALLOC, .direction = 3 };
	struct omci_backend_uni_attrs attrs = { .entity = 0x0102 };
	unsigned int i;

	ctx.transport.generation = 1;
	map.max_tconts = 4;
	map.max_gems = 8;
	for (i = 0; i < TCONT_MAX; i++)
		map.tcont[i].olt_alloc = map.tcont[i].alloc_id = NO_ALLOC;

	/* Nothing is assigned yet: the port and the service wait. */
	CHECK(!tcont(&ctx, TCONT_BASE, 0xff));
	CHECK(!gem(&ctx, 1, 100, TCONT_BASE) && !gem_alloc(100));
	CHECK(!gem(&ctx, 2, 200, TCONT_BASE + 1) && !gem_alloc(200));
	CHECK(omcid_link_backend(&ctx, OMCI_BACKEND_SERVICE, &service, sizeof(service),
				 NULL, 0) == -EAGAIN);

	/* An OLT that writes no Alloc-ID gets the order of its assignment. */
	assigned[0].id = 282, assigned[0].slot = 2;
	assigned[1].id = 794, assigned[1].slot = 1;
	assigned_count = 2;
	map.bound = false;
	CHECK(!tcont(&ctx, TCONT_BASE, 0xff));
	CHECK(gem_alloc(100) == 794 && gem_alloc(200) == 282);
	CHECK(assigned[1].entity == TCONT_BASE && assigned[0].entity == TCONT_BASE + 1);
	CHECK(!omcid_link_backend(&ctx, OMCI_BACKEND_SERVICE, &service, sizeof(service),
				  NULL, 0) && service_alloc == 794);

	/* The user's VLAN on the LAN wins over that of the OLT. */
	service.flags = OMCI_BACKEND_SVC_VLAN;
	service.vlan = 100;
	service.uni_mode = OMCI_UNI_VLAN_SAME;
	CHECK(!omcid_link_backend(&ctx, OMCI_BACKEND_SERVICE, &service, sizeof(service),
				  NULL, 0) && match_vid == 100 && !new_vid);
	ctx.vlan_map[0] = (struct omcid_vlan_map) { .wan = 100, .lan = 10 };
	ctx.vlan_maps = 1;
	CHECK(!omcid_link_backend(&ctx, OMCI_BACKEND_SERVICE, &service, sizeof(service),
				  NULL, 0) && match_vid == 10 && new_vid == 100);
	service.vlan = 101;
	CHECK(!omcid_link_backend(&ctx, OMCI_BACKEND_SERVICE, &service, sizeof(service),
				  NULL, 0) && match_vid == 101 && !new_vid);
	ctx.vlan_maps = 0;

	/* An S-tag before the C-tag, which stays */
	service.vlan = 200;
	service.uni_vlan = 10;
	service.uni_mode = OMCI_UNI_VLAN_STACKED;
	service.flags |= OMCI_BACKEND_SVC_TREATMENT;
	put_unaligned_be32(15 << 16, service.treatment);
	put_unaligned_be32(3 << 16 | 200 << 3 | 6, service.treatment + 4);
	CHECK(!omcid_link_backend(&ctx, OMCI_BACKEND_SERVICE, &service, sizeof(service),
				  NULL, 0) && match_vid == 10 && new_vid == 200);
	CHECK(new_tpid == ETH_P_8021AD && !inner_vid && !pop_tags);

	/* The C-tag is replaced as well */
	put_unaligned_be32(1U << 30 | 3 << 16 | 200 << 3 | 6, service.treatment);
	put_unaligned_be32(0 << 16 | 30 << 3 | 4, service.treatment + 4);
	CHECK(!omcid_link_backend(&ctx, OMCI_BACKEND_SERVICE, &service, sizeof(service),
				  NULL, 0) && match_vid == 10 && new_vid == 200);
	CHECK(new_tpid == ETH_P_8021AD && inner_vid == 30 && pop_tags == 1);
	service.flags &= ~OMCI_BACKEND_SVC_TREATMENT;

	/* What the OLT writes comes first. */
	CHECK(!tcont(&ctx, TCONT_BASE + 1, 794));
	CHECK(gem_alloc(200) == 794 && gem_alloc(100) == 282);
	CHECK(tcont(&ctx, TCONT_BASE + 2, 794) == -EEXIST);

	/* A repeated value writes nothing. */
	writes = 0;
	CHECK(!tcont(&ctx, TCONT_BASE + 1, 794) && !writes);

	stats.gem_port = map.gem[0].port;
	CHECK(!omcid_link_backend(&ctx, OMCI_BACKEND_GEM_STATS, &stats, sizeof(stats),
				  &stats, sizeof(stats)));
	CHECK(stats.rx_bytes == map.gem[0].port * 100ULL && !stats.tx_bytes);
	stats.gem_port = 4000;
	CHECK(omcid_link_backend(&ctx, OMCI_BACKEND_GEM_STATS, &stats, sizeof(stats),
				 &stats, sizeof(stats)) == -ENOENT);

	CHECK(!omcid_link_backend(&ctx, OMCI_BACKEND_TELEMETRY, NULL, 0, &telemetry,
				  sizeof(telemetry)));
	CHECK(telemetry.downstream_fec == OMCI_FEC_STATUS_UP);
	CHECK(telemetry.upstream_fec == OMCI_FEC_STATUS_DOWN);

	/* A new session starts without T-CONTs. */
	assigned_count = 0;
	ctx.transport.generation = 2;
	CHECK(!tcont(&ctx, TCONT_BASE + 1, 794) && !map.tcont[1].ready);

	/* Two of the four UNIs that the OLT sees have a port. */
	CHECK(!omcid_link_backend(&ctx, OMCI_BACKEND_UNI_ATTRS, &attrs, sizeof(attrs), NULL, 0));
	attrs.entity = 0x0103;
	CHECK(!omcid_link_backend(&ctx, OMCI_BACKEND_UNI_ATTRS, &attrs, sizeof(attrs), NULL, 0));

	/* The OMCC is not a data port. */
	ctx.engine.gem_port_id = 7;
	CHECK(gem(&ctx, 3, 7, TCONT_BASE) == -EBUSY);

	/* 100 installed services must not fill the queue with their events. */
	CHECK(!keeps(XPON_EVENT_RULE | XPON_EVENT_GEM));
	CHECK(keeps(XPON_EVENT_RULE | XPON_EVENT_TCONT));
	CHECK(keeps(XPON_EVENT_OMCI));

	omcid_link_set_transmit(&ctx, true);
	CHECK(transmit == 1);
	omcid_link_set_transmit(&ctx, false);
	CHECK(!transmit);

	printf("%u T-CONT, GEM and service checks passed\n", checks);
	return 0;
}
