// SPDX-License-Identifier: GPL-2.0-only
/*
 * Link to the shared xPON core. The core knows T-CONTs by Alloc-ID and GEM
 * ports by Port-ID, and it knows nothing about OMCI entities. This file keeps
 * the relation between the two.
 */
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>
#include <linux/if_ether.h>
#include <linux/xpon.h>
#include "link.h"

#define TCONT_BASE	0x8000
#define TCONT_MAX	32
#define GEM_MAX		256
#define NO_ALLOC	0xffff

/* Word of a class 171 treatment, G.988 9.3.13 */
#define TREATMENT_PCP(x)	((x) >> 16 & 0xf)
#define TREATMENT_VID(x)	((x) >> 3 & 0x1fff)
#define TREATMENT_COPY_PCP	8	/* of the received C-tag */
#define TREATMENT_COPY_VID	4096
#define TREATMENT_NO_TAG	15

#define WANTED_EVENTS	(XPON_EVENT_OMCI | XPON_EVENT_REGISTRATION | XPON_EVENT_TCONT)

struct tcont {
	u16 olt_alloc;		/* as the OLT has set it over OMCI */
	u16 alloc_id;		/* in use */
	bool ready;		/* the OLT has assigned the Alloc-ID */
	u8 policy;		/* 0: the default of the driver */
	u8 weight[8];
};

struct gem {
	u16 entity, port, tcont;
	u8 direction;
	bool valid;
	bool installed;
};

/* The rate of a port arrives before the port itself. */
struct gem_rate {
	u16 port;
	u32 rate[2], burst[2];	/* downstream, upstream */
};

static struct {
	u32 generation;
	bool bound;		/* the T-CONTs have their Alloc-IDs */
	unsigned int max_tconts, max_gems;
	struct tcont tcont[TCONT_MAX];
	struct gem gem[GEM_MAX];
	struct gem_rate rate[GEM_MAX];
} map;

static void request_init(struct omcid *ctx, struct omcid_request *q, u8 command)
{
	omcid_request_init(q, ctx->transport.family, command);
	q->generic.version = XPON_GENL_VERSION;
	omcid_put(q, XPON_ATTR_DEV_ID, &ctx->transport.device, sizeof(ctx->transport.device));
}

static void put_u8(struct omcid_request *q, u16 type, u8 value)
{
	omcid_put(q, type, &value, sizeof(value));
}

static void put_u16(struct omcid_request *q, u16 type, u16 value)
{
	omcid_put(q, type, &value, sizeof(value));
}

static void put_u32(struct omcid_request *q, u16 type, u32 value)
{
	omcid_put(q, type, &value, sizeof(value));
}

/*
 * Every OMCI session of the core has its own generation. The core refuses a
 * request that names an old one, so that nothing decided for a session that has
 * ended reaches the next one.
 */
static void put_generation(struct omcid *ctx, struct omcid_request *q)
{
	put_u32(q, XPON_ATTR_GENERATION, ctx->transport.generation);
}

static int request(struct omcid *ctx, struct omcid_request *q)
{
	return omcid_rpc(&ctx->transport, q, false, NULL);
}

static int query(struct omcid *ctx, u8 command, struct omcid_message *reply,
		 const struct nlattr **tb)
{
	struct omcid_request q;
	int ret;

	request_init(ctx, &q, command);
	ret = omcid_rpc(&ctx->transport, &q, true, reply);
	return ret ? ret : omcid_parse((void *)reply->data, tb, XPON_ATTR_MAX);
}

static u8 get_u8(const struct nlattr *a)
{
	u8 value = 0;

	omcid_scalar(a, &value, sizeof(value));
	return value;
}

static u16 get_u16(const struct nlattr *a)
{
	u16 value = 0;

	omcid_scalar(a, &value, sizeof(value));
	return value;
}

static u32 get_u32(const struct nlattr *a)
{
	u32 value = 0;

	omcid_scalar(a, &value, sizeof(value));
	return value;
}

static u64 get_u64(const struct nlattr *a)
{
	u64 value = 0;

	omcid_scalar(a, &value, sizeof(value));
	return value;
}

/* Each service that omcid installs raises an event. */
static bool is_wanted(const struct nlmsghdr *n)
{
	const struct genlmsghdr *g = NLMSG_DATA(n);
	const struct nlattr *tb[XPON_ATTR_MAX + 1];

	if (n->nlmsg_len < NLMSG_HDRLEN + GENL_HDRLEN || g->cmd != XPON_CMD_EVENT ||
	    omcid_parse(n, tb, XPON_ATTR_MAX))
		return true;
	return get_u32(tb[XPON_ATTR_CHANGED]) & WANTED_EVENTS;
}

int omcid_link_open(struct omcid *ctx, u32 device)
{
	unsigned int i;
	const struct nlattr *tb[XPON_ATTR_MAX + 1];
	struct omcid_message reply;
	int ret = omcid_transport_open(&ctx->transport, device, XPON_GENL_NAME,
				       XPON_GENL_VERSION, XPON_MCGRP_EVENTS);

	if (ret)
		return ret;
	ctx->transport.wanted = is_wanted;
	for (i = 0; i < TCONT_MAX; i++)
		map.tcont[i].olt_alloc = map.tcont[i].alloc_id = NO_ALLOC;
	ret = query(ctx, XPON_CMD_DEV_GET, &reply, tb);
	if (ret)
		return ret;
	/* The first T-CONT of the hardware carries the OMCC. */
	map.max_tconts = min_t(unsigned int, get_u16(tb[XPON_ATTR_MAX_TCONTS]), TCONT_MAX);
	map.max_gems = min_t(unsigned int, get_u16(tb[XPON_ATTR_MAX_GEMS]), GEM_MAX);
	return map.max_tconts && map.max_gems ? 0 : -EOPNOTSUPP;
}

int omcid_link_status(struct omcid *ctx, struct omcid_status *status)
{
	const struct nlattr *tb[XPON_ATTR_MAX + 1];
	struct omcid_message reply;
	int ret = query(ctx, XPON_CMD_OMCI_GET, &reply, tb);

	if (ret)
		return ret;
	if (!tb[XPON_ATTR_GENERATION] || !tb[XPON_ATTR_CHANNEL_UP])
		return -EPROTO;
	*status = (struct omcid_status) {
		.generation = get_u32(tb[XPON_ATTR_GENERATION]),
		.channel_up = get_u8(tb[XPON_ATTR_CHANNEL_UP]),
		.onu_id = get_u16(tb[XPON_ATTR_ONU_ID]),
		.gem_port_id = get_u16(tb[XPON_ATTR_GEM_PORT_ID]),
		.ifindex = get_u32(tb[XPON_ATTR_IFINDEX]),
		.capabilities = OMCI_CAP_BACKEND | OMCI_CAP_TELEMETRY,
		.owner_portid = ctx->engine.owner_portid,
		/* The core does not remember a daemon that is gone. */
		.served = !access(ctx->checkpoint, F_OK),
		.enabled = true,
	};
	ret = query(ctx, XPON_CMD_PLOAM_GET, &reply, tb);
	if (!ret)
		status->state = get_u8(tb[XPON_ATTR_PLOAM_STATE]);
	return ret == -EOPNOTSUPP ? 0 : ret;
}

/*
 * Become the OMCI agent of the device. The core sends the OMCI messages to the
 * socket that made this request.
 */
int omcid_link_bind(struct omcid *ctx)
{
	struct omcid_request q;
	struct sockaddr_nl local;
	socklen_t len = sizeof(local);

	if (!getsockname(ctx->transport.fd, (void *)&local, &len))
		ctx->engine.owner_portid = local.nl_pid;
	request_init(ctx, &q, XPON_CMD_OMCI_BIND);
	return request(ctx, &q);
}

/* The core stores the identity. The rest has its defaults in the engine. */
int omcid_link_config(struct omcid *ctx, struct omcid_config *config)
{
	static const struct {
		u16 xpon, omci;
		u8 len;		/* of a fixed-size value */
	} keys[] = {
		{ XPON_CFG_SERIAL_NUMBER, OMCI_CONFIG_SERIAL_NUMBER, 8 },
		{ XPON_CFG_VENDOR_ID, OMCI_CONFIG_VENDOR_ID, 4 },
		{ XPON_CFG_PASSWORD, OMCI_CONFIG_PASSWORD, 10 },
		{ XPON_CFG_EQUIPMENT_ID, OMCI_CONFIG_EQUIPMENT_ID, 0 },
		{ XPON_CFG_HW_VERSION, OMCI_CONFIG_HARDWARE_VERSION, OMCI_HARDWARE_VERSION_LEN },
		{ XPON_CFG_LOID, OMCI_CONFIG_LOID, 24 },
		{ XPON_CFG_LOID_PASSWORD, OMCI_CONFIG_LOID_PASSWORD, 12 },
	};
	const struct nlattr *tb[XPON_ATTR_MAX + 1];
	struct omcid_message reply;
	unsigned int i;
	size_t len;
	u8 source;
	int ret;

	config->value[OMCI_CONFIG_ONU_TYPE][0] = OMCI_ONU_TYPE_HGU;
	config->value[OMCI_CONFIG_AGENT_ENABLED][0] = 1;
	ret = query(ctx, XPON_CMD_DEV_GET, &reply, tb);
	if (ret)
		return ret;
	/* The engine describes at least one port. */
	config->value[OMCI_CONFIG_UNI_COUNT][0] = get_u8(tb[XPON_ATTR_UNI_COUNT]) ?: 1;

	for (i = 0; i < ARRAY_SIZE(keys); i++) {
		struct omcid_request q;

		request_init(ctx, &q, XPON_CMD_CONFIG_GET);
		put_u16(&q, XPON_ATTR_CONFIG_KEY, keys[i].xpon);
		ret = omcid_rpc(&ctx->transport, &q, true, &reply);
		if (!ret)
			ret = omcid_parse((void *)reply.data, tb, XPON_ATTR_MAX);
		if (ret)
			return ret;
		source = get_u8(tb[XPON_ATTR_CONFIG_SOURCE]);
		if (source <= XPON_CFG_SRC_DEFAULT || !tb[XPON_ATTR_CONFIG_VALUE])
			continue;
		len = omcid_length(tb[XPON_ATTR_CONFIG_VALUE]);
		if (!len || len > (keys[i].len ? keys[i].len : OMCI_OLT_EQUIPMENT_ID_LEN))
			continue;
		memcpy(config->value[keys[i].omci], omcid_data(tb[XPON_ATTR_CONFIG_VALUE]), len);
		config->len[keys[i].omci] = keys[i].len ? keys[i].len : len;
		/* Both sides number the sources in the same order. */
		config->source[keys[i].omci] = source;
		config->present[keys[i].omci] = true;
	}
	return 0;
}

/*
 * Turn a message from the core into a record for the main loop. The Alloc-IDs
 * are matched with the T-CONTs again after a T-CONT event, because the OLT can
 * have assigned or withdrawn one.
 */
int omcid_link_decode(struct omcid *ctx, const struct nlmsghdr *n, struct omcid_record *r)
{
	const struct genlmsghdr *g = NLMSG_DATA(n);
	const struct nlattr *tb[XPON_ATTR_MAX + 1];
	u32 changed;
	int ret;

	*r = (struct omcid_record) {};
	if (n->nlmsg_type != ctx->transport.family || n->nlmsg_len < NLMSG_HDRLEN + GENL_HDRLEN)
		return -EPROTO;
	ret = omcid_parse(n, tb, XPON_ATTR_MAX);
	if (ret)
		return ret;
	if (get_u32(tb[XPON_ATTR_DEV_ID]) != ctx->transport.device)
		return 0;
	switch (g->cmd) {
	case XPON_CMD_EVENT:
		changed = get_u32(tb[XPON_ATTR_CHANGED]);
		if (!(changed & WANTED_EVENTS))
			return 0;
		r->type = OMCID_RECORD_STATUS;
		r->resources = changed & XPON_EVENT_TCONT;
		if (r->resources)
			map.bound = false;
		return omcid_link_status(ctx, &r->status);
	case XPON_CMD_OMCI_RX:
		r->type = OMCID_RECORD_PDU;
		if (!tb[XPON_ATTR_GENERATION] || !tb[XPON_ATTR_SEQUENCE] || !tb[XPON_ATTR_FRAME])
			return -EBADMSG;
		r->generation = get_u32(tb[XPON_ATTR_GENERATION]);
		r->sequence = get_u64(tb[XPON_ATTR_SEQUENCE]);
		r->flags = get_u32(tb[XPON_ATTR_FLAGS]);
		r->pdu = omcid_data(tb[XPON_ATTR_FRAME]);
		r->len = omcid_length(tb[XPON_ATTR_FRAME]);
		return 0;
	default:
		return 0;
	}
}

int omcid_link_send(struct omcid *ctx, const void *pdu, size_t len)
{
	struct omcid_request q;
	int ret;

	request_init(ctx, &q, XPON_CMD_OMCI_TX);
	put_generation(ctx, &q);
	put_u16(&q, XPON_ATTR_PORT_ID, ctx->engine.gem_port_id);
	ret = omcid_put(&q, XPON_ATTR_FRAME, pdu, len);
	return ret ? ret : request(ctx, &q);
}

/* The core drops the T-CONTs and the services with the session. */
static void check_session(struct omcid *ctx)
{
	unsigned int i;

	if (map.generation == ctx->transport.generation)
		return;
	map.generation = ctx->transport.generation;
	map.bound = false;
	for (i = 0; i < TCONT_MAX; i++)
		map.tcont[i].ready = false;
	for (i = 0; i < GEM_MAX; i++)
		map.gem[i].installed = false;
}

/*
 * What the OLT is told about the T-CONTs and the queues. The entity IDs start
 * at the same number for all three, as in the MIB.
 */
static int topology(struct omcid *ctx, struct omci_backend_topology *t)
{
	*t = (struct omci_backend_topology) {
		.tcont_base = TCONT_BASE,
		.scheduler_base = TCONT_BASE,
		.queue_base = TCONT_BASE,
		.maximum_queue_size = 3276,
		.allocated_queue_size = 3276,
		.tcont_count = map.max_tconts,
		/* Some OLTs put the internet service on queue 7. */
		.queues_per_tcont = 8,
		.queue_config_option = 1,
		.scheduler_policy = 2,
		.gem_port_count = map.max_gems,
		.qos_configuration = BIT(3) | BIT(4),
		.downstream_queues_per_uni = 8,
		.flags = OMCI_TOPOLOGY_F_FULL_UNI_ENTITY,
	};
	return 0;
}

static struct tcont *find_tcont(u32 entity)
{
	if (entity < TCONT_BASE || entity >= TCONT_BASE + map.max_tconts)
		return NULL;
	return &map.tcont[entity - TCONT_BASE];
}

static struct gem *find_gem(u32 port)
{
	unsigned int i;

	for (i = 0; i < map.max_gems; i++)
		if (map.gem[i].valid && map.gem[i].port == port)
			return &map.gem[i];
	return NULL;
}

/* A slot without any limit is free, so there is no flag for it */
static struct gem_rate *find_rate(u32 port)
{
	unsigned int i;

	for (i = 0; i < GEM_MAX; i++) {
		struct gem_rate *r = &map.rate[i];

		if (r->port == port && (r->rate[0] || r->rate[1] || r->burst[0] || r->burst[1]))
			return r;
	}
	return NULL;
}

static int remove_gem(struct omcid *ctx, struct gem *g)
{
	struct omcid_request q;

	if (!g->installed)
		return 0;
	g->installed = false;
	request_init(ctx, &q, XPON_CMD_GEM_SET);
	put_generation(ctx, &q);
	put_u16(&q, XPON_ATTR_GEM_PORT_ID, g->port);
	put_u8(&q, XPON_ATTR_ENABLED, 0);
	return request(ctx, &q);
}

/*
 * Install a GEM port, or take it out while its T-CONT has no Alloc-ID. A port
 * that only receives needs no T-CONT.
 */
static int apply_gem(struct omcid *ctx, struct gem *g)
{
	const struct tcont *t = find_tcont(g->tcont);
	const struct gem_rate *rate = find_rate(g->port);
	bool upstream = g->direction & OMCI_GEM_PORT_DIRECTION_UNI_TO_ANI;
	struct omcid_request q;
	int ret;

	/* The port follows when the OLT assigns the Alloc-ID. */
	if (upstream && (!t || !t->ready))
		return remove_gem(ctx, g);
	request_init(ctx, &q, XPON_CMD_GEM_SET);
	put_generation(ctx, &q);
	put_u16(&q, XPON_ATTR_GEM_PORT_ID, g->port);
	put_u16(&q, XPON_ATTR_ME_ID, g->entity);
	put_u8(&q, XPON_ATTR_GEM_DIR, g->direction);
	if (upstream) {
		put_u16(&q, XPON_ATTR_TCONT_ME_ID, g->tcont);
		put_u16(&q, XPON_ATTR_ALLOC_ID, t->alloc_id);
	}
	if (rate) {
		put_u32(&q, XPON_ATTR_DS_RATE, rate->rate[0]);
		put_u32(&q, XPON_ATTR_DS_BURST, rate->burst[0]);
		put_u32(&q, XPON_ATTR_US_RATE, rate->rate[1]);
		put_u32(&q, XPON_ATTR_US_BURST, rate->burst[1]);
	}
	ret = request(ctx, &q);
	g->installed = !ret;
	return ret;
}

static int send_tcont(struct omcid *ctx, u16 entity, const struct tcont *t, bool enabled)
{
	struct omcid_request q;

	request_init(ctx, &q, XPON_CMD_TCONT_SET);
	put_u16(&q, XPON_ATTR_ALLOC_ID, t->alloc_id);
	put_u8(&q, XPON_ATTR_ENABLED, enabled);
	if (enabled) {
		put_u16(&q, XPON_ATTR_ME_ID, entity);
		put_u8(&q, XPON_ATTR_POLICY, t->policy);
		omcid_put(&q, XPON_ATTR_WEIGHTS, t->weight, sizeof(t->weight));
	}
	return request(ctx, &q);
}

/*
 * Both values mean that the T-CONT has no Alloc-ID: 0xff in a GPON and 0xffff
 * in the later systems (G.988 9.2.2).
 */
static bool is_assignable(u16 alloc_id)
{
	return alloc_id != 0xff && alloc_id != NO_ALLOC;
}

/* Bring the GEM ports of a T-CONT in line with its state */
static int apply_gems(struct omcid *ctx, u16 entity)
{
	unsigned int i;
	int ret = 0;

	for (i = 0; i < map.max_gems && !ret; i++)
		if (map.gem[i].valid && map.gem[i].tcont == entity)
			ret = apply_gem(ctx, &map.gem[i]);
	return ret;
}

/* The GEM ports go before the T-CONT that carries them */
static int release_tcont(struct omcid *ctx, u16 entity, struct tcont *t)
{
	struct tcont old = *t;
	int ret;

	t->alloc_id = NO_ALLOC;
	t->ready = false;
	if (!old.ready)
		return 0;
	ret = apply_gems(ctx, entity);
	if (!ret)
		ret = send_tcont(ctx, entity, &old, false);
	/* The OLT may have withdrawn the Alloc-ID. */
	return ret == -EAGAIN ? 0 : ret;
}

/*
 * Give a T-CONT its Alloc-ID. -EAGAIN means that the OLT has not assigned it
 * over PLOAM yet. That is not an error: an event follows when it does.
 */
static int apply_tcont(struct omcid *ctx, u16 entity, struct tcont *t)
{
	bool was_ready = t->ready;
	int ret = send_tcont(ctx, entity, t, true);

	t->ready = !ret;
	if (ret && ret != -EAGAIN)
		return ret;
	return t->ready == was_ready ? 0 : apply_gems(ctx, entity);
}

struct alloc_list {
	unsigned int count;
	struct { u16 id, slot; } entry[TCONT_MAX];
};

/* The core gives the slots in the order in which the OLT assigns. */
static int add_alloc(const struct nlmsghdr *n, void *arg)
{
	const struct nlattr *tb[XPON_ATTR_MAX + 1];
	struct alloc_list *list = arg;
	unsigned int i;
	u16 slot;
	int ret = omcid_parse(n, tb, XPON_ATTR_MAX);

	if (ret || !tb[XPON_ATTR_ALLOC_ID] || !tb[XPON_ATTR_HW_SLOT] ||
	    list->count == TCONT_MAX)
		return ret;
	slot = get_u16(tb[XPON_ATTR_HW_SLOT]);
	for (i = list->count++; i && list->entry[i - 1].slot > slot; i--)
		list->entry[i] = list->entry[i - 1];
	list->entry[i].id = get_u16(tb[XPON_ATTR_ALLOC_ID]);
	list->entry[i].slot = slot;
	return 0;
}

static bool is_claimed(u16 alloc_id)
{
	unsigned int i;

	for (i = 0; i < map.max_tconts; i++)
		if (map.tcont[i].olt_alloc == alloc_id)
			return true;
	return false;
}

/*
 * Some OLTs assign the Alloc-IDs over PLOAM and never write them to the
 * T-CONTs. Such T-CONTs take the remaining Alloc-IDs in the order of the
 * assignment.
 */
static int bind_tconts(struct omcid *ctx)
{
	struct alloc_list assigned = {};
	u16 want[TCONT_MAX];
	struct omcid_request q;
	unsigned int i, next = 0;
	int ret;

	request_init(ctx, &q, XPON_CMD_TCONT_GET);
	ret = omcid_dump(&ctx->transport, &q, add_alloc, &assigned);
	if (ret)
		return ret;
	for (i = 0; i < map.max_tconts; i++) {
		want[i] = map.tcont[i].olt_alloc;
		if (is_assignable(want[i]))
			continue;
		while (next < assigned.count && is_claimed(assigned.entry[next].id))
			next++;
		want[i] = next < assigned.count ? assigned.entry[next++].id : NO_ALLOC;
	}
	for (i = 0; i < map.max_tconts; i++) {
		if (map.tcont[i].alloc_id == want[i])
			continue;
		ret = release_tcont(ctx, TCONT_BASE + i, &map.tcont[i]);
		if (ret)
			return ret;
		map.tcont[i].alloc_id = want[i];
	}
	for (i = 0; i < map.max_tconts; i++) {
		if (map.tcont[i].alloc_id == NO_ALLOC)
			continue;
		ret = apply_tcont(ctx, TCONT_BASE + i, &map.tcont[i]);
		if (ret)
			return ret;
	}
	map.bound = true;
	return 0;
}

/*
 * The Alloc-ID that the OLT writes also decides which ones are left for the
 * other T-CONTs, so a change matches all of them again.
 */
static int set_tcont(struct omcid *ctx, const struct omci_backend_tcont *q)
{
	u16 alloc_id = q->valid && is_assignable(q->alloc_id) ? q->alloc_id : NO_ALLOC;
	struct tcont *t = find_tcont(q->entity);

	if (!t)
		return -ERANGE;
	if (t->olt_alloc != alloc_id) {
		if (alloc_id != NO_ALLOC && is_claimed(alloc_id))
			return -EEXIST;
		t->olt_alloc = alloc_id;
		map.bound = false;
	}
	return map.bound ? 0 : bind_tconts(ctx);
}

/*
 * Remember the QoS of a T-CONT. It is sent now if the T-CONT is in use, and
 * otherwise together with the T-CONT.
 */
static int set_tcont_qos(struct omcid *ctx, const struct omci_backend_qos *q)
{
	struct tcont *t = find_tcont(q->entity);
	struct tcont old;

	if (!t)
		return -ERANGE;
	old = *t;
	t->policy = q->enabled ? q->policy : 0;
	if (q->enabled)
		memcpy(t->weight, q->weight, sizeof(t->weight));
	else
		memset(t->weight, 0, sizeof(t->weight));
	if (!t->ready || !memcmp(&old, t, sizeof(old)))
		return 0;
	return apply_tcont(ctx, q->entity, t);
}

/*
 * Add, change or remove a GEM port CTP. The core has no entity IDs, so a CTP
 * that gets another Port-ID is a new port for it and the old one must go first.
 */
static int set_gem(struct omcid *ctx, const struct omci_backend_gem *q)
{
	struct gem *g = NULL;
	unsigned int i;
	int ret;

	/* The OMCC belongs to PLOAM. */
	if (q->valid && q->gem_port == ctx->engine.gem_port_id)
		return -EBUSY;
	for (i = 0; i < map.max_gems; i++) {
		struct gem *entry = &map.gem[i];

		if (entry->valid && entry->entity == q->entity)
			g = entry;
		else if (entry->valid && q->valid && entry->port == q->gem_port)
			return -EEXIST;
	}
	if (g && (!q->valid || g->port != q->gem_port)) {
		g->valid = false;
		ret = remove_gem(ctx, g);
		if (ret)
			return ret;
	}
	if (!q->valid)
		return 0;
	for (i = 0; !g && i < map.max_gems; i++)
		if (!map.gem[i].valid)
			g = &map.gem[i];
	if (!g)
		return -ENOSPC;
	*g = (struct gem) {
		.entity = q->entity, .port = q->gem_port, .tcont = q->tcont,
		.direction = q->direction, .valid = true, .installed = g->installed,
	};
	ret = apply_gem(ctx, g);
	if (ret)
		g->valid = false;
	return ret;
}

/* Remember the rate of a GEM port and apply it if the port is installed */
static int set_gem_rate(struct omcid *ctx, const struct omci_backend_rate *q)
{
	struct gem_rate *r = find_rate(q->gem_port);
	struct gem *g = find_gem(q->gem_port);
	unsigned int i;

	if (!r && !q->rate && !q->burst)
		return 0;
	if (r && r->rate[q->upstream] == q->rate && r->burst[q->upstream] == q->burst)
		return 0;
	for (i = 0; !r && i < GEM_MAX; i++)
		if (!map.rate[i].rate[0] && !map.rate[i].rate[1] &&
		    !map.rate[i].burst[0] && !map.rate[i].burst[1])
			r = &map.rate[i];
	if (!r)
		return -ENOSPC;
	r->port = q->gem_port;
	r->rate[q->upstream] = q->rate;
	r->burst[q->upstream] = q->burst;
	return g && g->installed ? apply_gem(ctx, g) : 0;
}

/* The core numbers the Ethernet UNIs from 1. A VEIP has no port, and is 0. */
static u16 uni_id(struct omcid *ctx, u32 entity)
{
	unsigned long key = (unsigned long)OMCI_CLASS_PPTP_ETHERNET_UNI << 16 | entity;

	return xa_load(&ctx->engine.agent.mib, key) ? entity & 0xff : 0;
}

/*
 * The ONU can present more Ethernet UNIs to the OLT than it has ports. The
 * core does not know the others, and there is nothing to set on them.
 */
static int uni_request(struct omcid *ctx, struct omcid_request *r)
{
	int ret = request(ctx, r);

	return ret == -ENOENT ? 0 : ret;
}

static int set_uni(struct omcid *ctx, const struct omci_backend_uni *q)
{
	u16 id = uni_id(ctx, q->entity);
	struct omcid_request r;

	if (!id)
		return 0;
	request_init(ctx, &r, XPON_CMD_UNI_SET);
	put_u16(&r, XPON_ATTR_UNI_ID, id);
	put_u8(&r, XPON_ATTR_ENABLED, q->enabled);
	return uni_request(ctx, &r);
}

static int set_uni_attrs(struct omcid *ctx, const struct omci_backend_uni_attrs *q)
{
	u16 id = q->entity & 0xff;
	struct omcid_request r;

	request_init(ctx, &r, XPON_CMD_UNI_SET);
	put_u16(&r, XPON_ATTR_UNI_ID, id);
	put_u8(&r, XPON_ATTR_AUTONEG, q->auto_detection);
	put_u16(&r, XPON_ATTR_MAX_FRAME, q->max_frame_size);
	put_u16(&r, XPON_ATTR_PAUSE_QUANTA, q->pause_quanta);
	put_u16(&r, XPON_ATTR_LEARN_LIMIT, q->learn_limit);
	put_u32(&r, XPON_ATTR_AGEING, q->ageing_s);
	/* kbit/s to byte/s */
	put_u32(&r, XPON_ATTR_DS_RATE, q->down_kbps * 125);
	put_u32(&r, XPON_ATTR_US_RATE, q->up_kbps * 125);
	put_u32(&r, XPON_ATTR_FLOOD_RATE, q->flood_rate);
	put_u32(&r, XPON_ATTR_BROADCAST_RATE, q->broadcast_rate);
	put_u32(&r, XPON_ATTR_MULTICAST_RATE, q->multicast_rate);
	return uni_request(ctx, &r);
}

/* The most specific rule wins. */
static u16 rule_priority(const struct omci_backend_service *s)
{
	if (s->flags & OMCI_BACKEND_SVC_DEFAULT)
		return 0;
	if (s->uni_mode == OMCI_UNI_VLAN_NEVER_TAGGED)
		return 2;
	if (!(s->flags & OMCI_BACKEND_SVC_VLAN) && !s->pcp)
		return 1;
	return 1 + !!(s->flags & OMCI_BACKEND_SVC_PCP) + 2 * !!(s->flags & OMCI_BACKEND_SVC_VLAN);
}

/*
 * Translate a class 171 treatment that adds an S-tag. Its two words describe the
 * outer and the inner tag, and a lone tag is in the inner one. G.988 9.3.13
 */
static void put_stag(struct omcid_request *r, const struct omci_backend_service *s)
{
	u32 outer = get_unaligned_be32(s->treatment);
	u32 inner = get_unaligned_be32(s->treatment + 4);
	bool untagged = s->uni_mode == OMCI_UNI_VLAN_UNTAGGED;
	bool two = TREATMENT_PCP(outer) != TREATMENT_NO_TAG;

	if (!two)
		outer = inner;
	/* A C-tag that is removed and added again with its values stays */
	if (TREATMENT_PCP(inner) == TREATMENT_COPY_PCP &&
	    TREATMENT_VID(inner) == TREATMENT_COPY_VID)
		two = false;

	put_u8(r, XPON_ATTR_MATCH_TAG_COUNT, !untagged);
	if (!untagged && s->uni_vlan)
		put_u16(r, XPON_ATTR_MATCH_OUTER_VID, s->uni_vlan);
	if (!untagged && s->flags & OMCI_BACKEND_SVC_PCP)
		put_u8(r, XPON_ATTR_MATCH_OUTER_PCP, s->pcp);

	if (two && !untagged)
		put_u8(r, XPON_ATTR_ACT_POP_TAGS, 1);
	put_u8(r, XPON_ATTR_ACT_PUSH_OUTER, 1);
	put_u16(r, XPON_ATTR_ACT_OUTER_TPID, ETH_P_8021AD);
	put_u16(r, XPON_ATTR_ACT_OUTER_VID, TREATMENT_VID(outer));
	if (TREATMENT_PCP(outer) <= 7)
		put_u8(r, XPON_ATTR_ACT_OUTER_PCP, TREATMENT_PCP(outer));
	if (!two)
		return;
	put_u8(r, XPON_ATTR_ACT_PUSH_INNER, 1);
	put_u16(r, XPON_ATTR_ACT_INNER_TPID, ETH_P_8021Q);
	put_u16(r, XPON_ATTR_ACT_INNER_VID, TREATMENT_VID(inner));
	if (TREATMENT_PCP(inner) <= 7)
		put_u8(r, XPON_ATTR_ACT_INNER_PCP, TREATMENT_PCP(inner));
}

/*
 * Translate the VLAN handling of a service to a match and an action. Rules are
 * written as the upstream direction sees them: they match the frame of the LAN
 * and give it the tag of the network.
 */
static void put_vlan(struct omcid_request *r, const struct omci_backend_service *s)
{
	bool vlan = s->flags & OMCI_BACKEND_SVC_VLAN;
	bool pcp = s->flags & OMCI_BACKEND_SVC_PCP;
	u8 mode = vlan ? s->uni_mode : OMCI_UNI_VLAN_SAME;

	if (s->flags & OMCI_BACKEND_SVC_TREATMENT) {
		put_stag(r, s);
		return;
	}
	if (!vlan && s->uni_mode == OMCI_UNI_VLAN_NEVER_TAGGED) {
		put_u8(r, XPON_ATTR_MATCH_TAG_COUNT, 0);
		return;
	}
	if (!vlan && s->uni_mode == OMCI_UNI_VLAN_ANY_TAGGED) {
		put_u8(r, XPON_ATTR_MATCH_TAG_COUNT, 1);
		if (pcp)
			put_u8(r, XPON_ATTR_MATCH_OUTER_PCP, s->pcp);
		return;
	}
	if (mode == OMCI_UNI_VLAN_UNTAGGED) {
		put_u8(r, XPON_ATTR_MATCH_TAG_COUNT, 0);
		put_u8(r, XPON_ATTR_ACT_OUTER_PCP, pcp ? s->pcp : 0);
	} else {
		if (vlan)
			put_u16(r, XPON_ATTR_MATCH_OUTER_VID,
				mode == OMCI_UNI_VLAN_SAME ? s->vlan : s->uni_vlan);
		/* Untagged frames have priority 0: G.988 9.3.10, default P-bit. */
		if (pcp && (vlan || s->pcp))
			put_u8(r, XPON_ATTR_MATCH_OUTER_PCP, s->pcp);
	}
	if (mode == OMCI_UNI_VLAN_SAME)
		return;
	if (mode == OMCI_UNI_VLAN_TRANSLATE)
		put_u8(r, XPON_ATTR_ACT_POP_TAGS, 1);
	put_u8(r, XPON_ATTR_ACT_PUSH_OUTER, 1);
	put_u16(r, XPON_ATTR_ACT_OUTER_TPID, ETH_P_8021Q);
	put_u16(r, XPON_ATTR_ACT_OUTER_VID, s->vlan);
}

/*
 * The LAN side of a VLAN is up to the user, whatever the OLT asks for. This does
 * not go for an S-tag, which stays in the network.
 */
static void map_vlan(const struct omcid *ctx, struct omci_backend_service *s)
{
	unsigned int i;

	if (!(s->flags & OMCI_BACKEND_SVC_VLAN) ||
	    s->flags & OMCI_BACKEND_SVC_TREATMENT)
		return;
	for (i = 0; i < ctx->vlan_maps; i++) {
		if (ctx->vlan_map[i].wan != s->vlan)
			continue;
		s->uni_vlan = ctx->vlan_map[i].lan;
		s->uni_mode = OMCI_UNI_VLAN_TRANSLATE;
	}
}

/*
 * Install a service as a rule. It has to wait (-EAGAIN) for its GEM port and
 * its T-CONT. Both follow when the OLT assigns the Alloc-ID, and the resulting
 * event resolves the services again.
 */
static int set_service(struct omcid *ctx, const struct omci_backend_service *s)
{
	struct omci_backend_service mapped = *s;
	bool upstream = s->direction & OMCI_GEM_PORT_DIRECTION_UNI_TO_ANI;
	const struct tcont *t = find_tcont(s->tcont_entity);
	const struct gem *g = find_gem(s->gem_port);
	struct omcid_request r;

	if (!g || !g->installed)
		return -EAGAIN;
	if (s->flags & OMCI_BACKEND_SVC_MULTICAST)
		upstream = false;
	else if ((g->direction & s->direction) != s->direction)
		return -EINVAL;
	if (upstream && (!t || !t->ready))
		return -EAGAIN;

	request_init(ctx, &r, XPON_CMD_RULE_NEW);
	put_generation(ctx, &r);
	put_u32(&r, XPON_ATTR_ID, s->cookie);
	put_u8(&r, XPON_ATTR_RULE_DIR, s->flags & OMCI_BACKEND_SVC_MULTICAST ?
	       XPON_UAPI_RULE_DOWNSTREAM : s->direction);
	map_vlan(ctx, &mapped);
	put_u16(&r, XPON_ATTR_RULE_PRIORITY, rule_priority(&mapped));
	put_u8(&r, XPON_ATTR_RULE_MULTICAST, !!(s->flags & OMCI_BACKEND_SVC_MULTICAST));
	put_u16(&r, XPON_ATTR_UNI_ID, uni_id(ctx, s->uni_entity));
	put_u16(&r, XPON_ATTR_WIRE_ID, s->gem_port);
	put_u8(&r, XPON_ATTR_QUEUE, s->queue);
	if (upstream)
		put_u16(&r, XPON_ATTR_ALLOC_ID, t->alloc_id);
	put_vlan(&r, &mapped);
	return request(ctx, &r);
}

static int delete_service(struct omcid *ctx, const struct omci_backend_cookie *c)
{
	struct omcid_request q;
	int ret;

	request_init(ctx, &q, XPON_CMD_RULE_DEL);
	put_u32(&q, XPON_ATTR_ID, c->cookie);
	ret = request(ctx, &q);
	/* A service that was never installed, or that ended with its session. */
	return ret == -ENOENT ? 0 : ret;
}

static u32 fec_status(const struct nlattr *a)
{
	return get_u8(a) ? OMCI_FEC_STATUS_UP : OMCI_FEC_STATUS_DOWN;
}

/*
 * The counters come from the MAC and the optical values from the laser driver,
 * which may be missing. @valid tells which values can be used.
 */
static int get_telemetry(struct omcid *ctx, struct omci_backend_telemetry *t)
{
	static const struct {
		u32 xpon, omci;
	} optical[] = {
		{ XPON_TELEM_BOSA_TEMP, OMCI_TELEMETRY_F_BOSA_TEMPERATURE },
		{ XPON_TELEM_VOLTAGE, OMCI_TELEMETRY_F_BOSA_VOLTAGE },
		{ XPON_TELEM_BIAS, OMCI_TELEMETRY_F_BOSA_BIAS },
		{ XPON_TELEM_TX_POWER, OMCI_TELEMETRY_F_BOSA_TX_POWER },
		{ XPON_TELEM_RX_POWER, OMCI_TELEMETRY_F_BOSA_RX_POWER },
		{ XPON_TELEM_ALARMS, OMCI_TELEMETRY_F_BOSA_ALARMS },
	};
	const struct nlattr *tb[XPON_ATTR_MAX + 1];
	struct omcid_message reply;
	unsigned int i;
	u32 valid;
	int ret = query(ctx, XPON_CMD_HW_STATUS_GET, &reply, tb);

	if (ret)
		return ret;
	*t = (struct omci_backend_telemetry) {
		.valid = OMCI_TELEMETRY_F_FEC_DOWNSTREAM | OMCI_TELEMETRY_F_FEC_UPSTREAM |
			 OMCI_TELEMETRY_F_BIP_ERRORS | OMCI_TELEMETRY_F_FEC_COUNTERS,
		.downstream_fec = fec_status(tb[XPON_ATTR_FEC_DS]),
		.upstream_fec = fec_status(tb[XPON_ATTR_FEC_US]),
		.bip_errors = get_u64(tb[XPON_ATTR_BIP_ERRORS]),
		.fec = { get_u32(tb[XPON_ATTR_FEC_CORR_BYTES]),
			 get_u32(tb[XPON_ATTR_FEC_CORR_CW]),
			 get_u32(tb[XPON_ATTR_FEC_UNCORR_CW]),
			 get_u32(tb[XPON_ATTR_FEC_TOTAL_CW]),
			 get_u32(tb[XPON_ATTR_FEC_SECONDS]) },
	};
	ret = query(ctx, XPON_CMD_TELEMETRY_GET, &reply, tb);
	/* The laser driver may still start, or be absent. */
	if (ret == -ENODEV || ret == -EAGAIN || ret == -EOPNOTSUPP)
		return 0;
	if (ret)
		return ret;
	valid = get_u32(tb[XPON_ATTR_TELEM_VALID]);
	for (i = 0; i < ARRAY_SIZE(optical); i++)
		if (valid & optical[i].xpon)
			t->valid |= optical[i].omci;
	t->temperature_mc = get_u32(tb[XPON_ATTR_BOSA_TEMP_MC]);
	if (!(valid & XPON_TELEM_BOSA_TEMP) && (valid & XPON_TELEM_TEMP)) {
		t->valid |= OMCI_TELEMETRY_F_BOSA_TEMPERATURE;
		t->temperature_mc = get_u32(tb[XPON_ATTR_TEMP_MC]);
	}
	t->voltage_uv = get_u32(tb[XPON_ATTR_VOLTAGE_UV]);
	t->bias_ua = get_u32(tb[XPON_ATTR_BIAS_UA]);
	t->tx_power_nw = get_u32(tb[XPON_ATTR_TX_POWER_NW]);
	t->rx_power_nw = get_u32(tb[XPON_ATTR_RX_POWER_NW]);
	t->alarms = get_u32(tb[XPON_ATTR_OPTICAL_ALARMS]);
	return 0;
}

static int match_gem(const struct nlmsghdr *n, void *arg)
{
	const struct nlattr *tb[XPON_ATTR_MAX + 1];
	struct omci_backend_gem_stats *s = arg;
	int ret = omcid_parse(n, tb, XPON_ATTR_MAX);

	if (ret || !tb[XPON_ATTR_GEM_PORT_ID] ||
	    get_u16(tb[XPON_ATTR_GEM_PORT_ID]) != s->gem_port)
		return ret;
	s->rx_packets = get_u64(tb[XPON_ATTR_RX_PACKETS]);
	s->rx_bytes = get_u64(tb[XPON_ATTR_RX_BYTES]);
	s->tx_packets = get_u64(tb[XPON_ATTR_TX_PACKETS]);
	s->tx_bytes = get_u64(tb[XPON_ATTR_TX_BYTES]);
	return 0;
}

static int get_gem_stats(struct omcid *ctx, const struct omci_backend_gem_stats *q,
			 struct omci_backend_gem_stats *out)
{
	const struct gem *g = find_gem(q->gem_port);
	struct omcid_request r;

	if (!g || !g->installed)
		return -ENOENT;
	*out = (struct omci_backend_gem_stats) { .gem_port = q->gem_port };
	request_init(ctx, &r, XPON_CMD_GEM_GET);
	return omcid_dump(&ctx->transport, &r, match_gem, out);
}

struct uni_search {
	u16 id;
	bool found;
	u32 up;
};

static int match_uni(const struct nlmsghdr *n, void *arg)
{
	const struct nlattr *tb[XPON_ATTR_MAX + 1];
	struct uni_search *s = arg;
	int ret = omcid_parse(n, tb, XPON_ATTR_MAX);

	if (!ret && get_u16(tb[XPON_ATTR_UNI_ID]) == s->id && tb[XPON_ATTR_CARRIER]) {
		s->found = true;
		s->up = get_u8(tb[XPON_ATTR_CARRIER]);
	}
	return ret;
}

/* The core can only list the UNIs, so pick the right one out of the list */
static int get_uni_link(struct omcid *ctx, const struct omci_backend_link *q,
			struct omci_backend_link *out)
{
	struct uni_search search = { .id = uni_id(ctx, q->entity) };
	struct omcid_request r;
	int ret;

	if (!search.id)
		return -ENOENT;
	request_init(ctx, &r, XPON_CMD_UNI_GET);
	ret = omcid_dump(&ctx->transport, &r, match_uni, &search);
	if (ret)
		return ret;
	*out = (struct omci_backend_link) { q->entity, search.up };
	return search.found ? 0 : -ENOENT;
}

/* Tell the core whether the OLT has provisioned a working service */
static int set_operational(struct omcid *ctx, const struct omci_backend_operational *q)
{
	struct omcid_request r;

	request_init(ctx, &r, XPON_CMD_OMCI_SET);
	put_generation(ctx, &r);
	put_u8(&r, XPON_ATTR_OPERATIONAL, q->operational);
	return request(ctx, &r);
}

static int set_config(struct omcid *ctx, u16 key, const void *value, size_t len)
{
	struct omcid_request q;

	request_init(ctx, &q, XPON_CMD_CONFIG_SET);
	put_u16(&q, XPON_ATTR_CONFIG_KEY, key);
	omcid_put(&q, XPON_ATTR_CONFIG_VALUE, value, len);
	return request(ctx, &q);
}

static int set_identity(struct omcid *ctx, const struct omci_backend_identity *q)
{
	int ret = 0;

	/* The serial number starts the activation, so the password goes first. */
	if (q->valid & OMCI_BACKEND_ID_PASSWORD)
		ret = set_config(ctx, XPON_CFG_PASSWORD, q->password, sizeof(q->password));
	if (!ret && (q->valid & OMCI_BACKEND_ID_SERIAL))
		ret = set_config(ctx, XPON_CFG_SERIAL_NUMBER, q->serial, sizeof(q->serial));
	return ret;
}

/* Carry out a hardware request of the agent */
int omcid_link_backend(struct omcid *ctx, u16 op, const void *data, size_t len,
		       void *out, size_t out_len)
{
	check_session(ctx);
	switch (op) {
	case OMCI_BACKEND_TOPOLOGY:
		return topology(ctx, out);
	case OMCI_BACKEND_TCONT:
		return set_tcont(ctx, data);
	case OMCI_BACKEND_GEM:
		return set_gem(ctx, data);
	case OMCI_BACKEND_TCONT_QOS:
		return set_tcont_qos(ctx, data);
	case OMCI_BACKEND_GEM_RATE:
		return set_gem_rate(ctx, data);
	case OMCI_BACKEND_UNI:
		return set_uni(ctx, data);
	case OMCI_BACKEND_UNI_ATTRS:
		return set_uni_attrs(ctx, data);
	case OMCI_BACKEND_SERVICE:
		return set_service(ctx, data);
	case OMCI_BACKEND_SERVICE_DELETE:
		return delete_service(ctx, data);
	case OMCI_BACKEND_TELEMETRY:
		return get_telemetry(ctx, out);
	case OMCI_BACKEND_GEM_STATS:
		return get_gem_stats(ctx, data, out);
	case OMCI_BACKEND_UNI_LINK:
		return get_uni_link(ctx, data, out);
	case OMCI_BACKEND_OPERATIONAL:
		return set_operational(ctx, data);
	case OMCI_BACKEND_IDENTITY:
		return set_identity(ctx, data);
	default:
		return -EOPNOTSUPP;
	}
}

static int bracket(struct omcid *ctx, u8 command)
{
	struct omcid_request q;
	int ret;

	if (!ctx->engine.channel_up)
		return 0;
	request_init(ctx, &q, command);
	put_generation(ctx, &q);
	ret = request(ctx, &q);
	/* The session has ended, and its services with it. An event follows. */
	return ret == -ESTALE ? 0 : ret;
}

int omcid_link_begin(struct omcid *ctx)
{
	return bracket(ctx, XPON_CMD_OMCI_BEGIN);
}

int omcid_link_commit(struct omcid *ctx)
{
	return bracket(ctx, XPON_CMD_OMCI_COMMIT);
}

/* The ONU looks for the OLT once its network device is up. */
void omcid_link_set_transmit(struct omcid *ctx, bool on)
{
	u8 value = on;
	int ret;

	ret = set_config(ctx, XPON_CFG_TRANSMIT, &value, sizeof(value));
	if (ret)
		fprintf(stderr, "omcid: cannot turn the transmitter %s: %s\n",
			on ? "on" : "off", strerror(-ret));
}
