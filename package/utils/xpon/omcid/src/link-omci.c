// SPDX-License-Identifier: GPL-2.0-only
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "link.h"

int omcid_link_open(struct omcid *ctx, u32 device)
{
	return omcid_transport_open(&ctx->transport, device, OMCI_GENL_NAME,
				    OMCI_GENL_VERSION, NULL);
}

static void request_init(struct omcid *ctx, struct omcid_request *q, u8 command)
{
	omcid_request_init(q, ctx->transport.family, command);
	omcid_put(q, OMCI_ATTR_DEV_ID, &ctx->transport.device, sizeof(ctx->transport.device));
}

/* An event carries only what has changed. */
static int parse_status(struct omcid *ctx, const struct nlattr **tb, struct omcid_status *s)
{
	const struct omci_device *d = &ctx->engine;
	u32 flags;
	u8 mode;

	*s = (struct omcid_status) {
		.capabilities = d->capabilities, .owner_portid = d->owner_portid,
		.ifindex = d->ifindex, .onu_id = d->onu_id, .gem_port_id = d->gem_port_id,
		.state = d->state,
	};
	if (omcid_scalar(tb[OMCI_ATTR_GENERATION], &s->generation, sizeof(s->generation)) ||
	    omcid_scalar(tb[OMCI_ATTR_FLAGS], &flags, sizeof(flags)))
		return -EBADMSG;
	s->channel_up = !!(flags & OMCI_F_CHANNEL_UP);
#define READ_STATUS(attr, field) do { \
	if (tb[OMCI_ATTR_##attr] && omcid_scalar(tb[OMCI_ATTR_##attr], &s->field, sizeof(s->field))) \
		return -EBADMSG; \
} while (0)
	READ_STATUS(IFINDEX, ifindex);
	READ_STATUS(ONU_ID, onu_id);
	READ_STATUS(GEM_PORT_ID, gem_port_id);
	READ_STATUS(STATE, state);
	READ_STATUS(CAPABILITIES, capabilities);
	READ_STATUS(OWNER_PORTID, owner_portid);
	READ_STATUS(AGENT_ENABLED, enabled);
#undef READ_STATUS
	if (tb[OMCI_ATTR_RESPONDER_MODE]) {
		if (omcid_scalar(tb[OMCI_ATTR_RESPONDER_MODE], &mode, sizeof(mode)))
			return -EBADMSG;
		s->served = mode != OMCI_RESPONDER_NONE;
	}
	return 0;
}

int omcid_link_status(struct omcid *ctx, struct omcid_status *status)
{
	const struct nlattr *tb[OMCI_ATTR_MAX + 1];
	struct omcid_message reply;
	struct omcid_request q;
	int ret;

	request_init(ctx, &q, OMCI_CMD_GET);
	ret = omcid_rpc(&ctx->transport, &q, true, &reply);
	if (!ret)
		ret = omcid_parse((void *)reply.data, tb, OMCI_ATTR_MAX);
	if (ret)
		return ret;
	if (!tb[OMCI_ATTR_RESPONDER_MODE] || !tb[OMCI_ATTR_AGENT_ENABLED])
		return -EPROTO;
	return parse_status(ctx, tb, status);
}

int omcid_link_bind(struct omcid *ctx)
{
	u32 flags = OMCI_BIND_F_AGENT;
	struct omcid_request q;

	request_init(ctx, &q, OMCI_CMD_BIND);
	omcid_put(&q, OMCI_ATTR_BIND_FLAGS, &flags, sizeof(flags));
	omcid_put(&q, OMCI_ATTR_GENERATION, &ctx->transport.generation,
		  sizeof(ctx->transport.generation));
	return omcid_rpc(&ctx->transport, &q, false, NULL);
}

int omcid_link_config(struct omcid *ctx, struct omcid_config *config)
{
	u16 key;

	for (key = 1; key <= OMCI_CONFIG_MAX; key++) {
		const struct nlattr *tb[OMCI_ATTR_MAX + 1];
		struct omcid_message reply;
		struct omcid_request q;
		int ret;

		if (key == OMCI_CONFIG_AGENT_DYING_GASP)
			continue;
		request_init(ctx, &q, OMCI_CMD_CONFIG_GET);
		omcid_put(&q, OMCI_ATTR_CONFIG_KEY, &key, sizeof(key));
		ret = omcid_rpc(&ctx->transport, &q, true, &reply);
		if (ret)
			return ret;
		ret = omcid_parse((void *)reply.data, tb, OMCI_ATTR_MAX);
		if (ret || !tb[OMCI_ATTR_CONFIG_VALUE] ||
		    omcid_length(tb[OMCI_ATTR_CONFIG_VALUE]) > OMCI_MAX_CONFIG_VALUE ||
		    omcid_scalar(tb[OMCI_ATTR_CONFIG_SOURCE], &config->source[key], 1))
			return ret ? ret : -EBADMSG;
		config->len[key] = omcid_length(tb[OMCI_ATTR_CONFIG_VALUE]);
		memcpy(config->value[key], omcid_data(tb[OMCI_ATTR_CONFIG_VALUE]), config->len[key]);
		config->present[key] = true;
	}
	return 0;
}

/* Turn a message from the kernel into a record for the main loop */
int omcid_link_decode(struct omcid *ctx, const struct nlmsghdr *n, struct omcid_record *r)
{
	const struct genlmsghdr *g = NLMSG_DATA(n);
	const struct nlattr *tb[OMCI_ATTR_MAX + 1];
	u8 event;
	int ret;

	*r = (struct omcid_record) {};
	if (n->nlmsg_type != ctx->transport.family || n->nlmsg_len < NLMSG_HDRLEN + GENL_HDRLEN ||
	    g->version != OMCI_GENL_VERSION)
		return -EPROTO;
	ret = omcid_parse(n, tb, OMCI_ATTR_MAX);
	if (ret || omcid_scalar(tb[OMCI_ATTR_GENERATION], &r->generation, sizeof(r->generation)))
		return ret ? ret : -EBADMSG;
	switch (g->cmd) {
	case OMCI_CMD_EVENT:
		if ((s32)(r->generation - ctx->transport.generation) < 0)
			return 0;
		if (omcid_scalar(tb[OMCI_ATTR_EVENT], &event, sizeof(event)))
			return -EBADMSG;
		r->type = OMCID_RECORD_STATUS;
		r->resources = event == OMCI_EVENT_RESOURCE_CHANGE;
		return parse_status(ctx, tb, &r->status);
	case OMCI_CMD_RX:
		r->type = OMCID_RECORD_PDU;
		if (omcid_scalar(tb[OMCI_ATTR_SEQUENCE], &r->sequence, sizeof(r->sequence)) ||
		    !tb[OMCI_ATTR_PDU] ||
		    (tb[OMCI_ATTR_FLAGS] &&
		     omcid_scalar(tb[OMCI_ATTR_FLAGS], &r->flags, sizeof(r->flags))))
			return -EBADMSG;
		r->pdu = omcid_data(tb[OMCI_ATTR_PDU]);
		r->len = omcid_length(tb[OMCI_ATTR_PDU]);
		return 0;
	default:
		return -EPROTO;
	}
}

int omcid_link_send(struct omcid *ctx, const void *pdu, size_t len)
{
	struct omcid_request q;
	int ret;

	request_init(ctx, &q, OMCI_CMD_TX);
	omcid_put(&q, OMCI_ATTR_GENERATION, &ctx->transport.generation,
		  sizeof(ctx->transport.generation));
	ret = omcid_put(&q, OMCI_ATTR_PDU, pdu, len);
	return ret ? ret : omcid_rpc(&ctx->transport, &q, false, NULL);
}

/*
 * Pass a hardware request of the agent on. The kernel resolves the OMCI
 * entities itself here.
 */
int omcid_link_backend(struct omcid *ctx, u16 op, const void *data, size_t len,
		       void *out, size_t out_len)
{
	const struct nlattr *tb[OMCI_ATTR_MAX + 1];
	struct omcid_message reply;
	struct omcid_request q;
	u32 generation;
	u16 returned_op;
	int ret;

	/* These drivers need the Alloc-ID that the OLT writes to the T-CONT. */
	if (op == OMCI_BACKEND_SERVICE &&
	    ((const struct omci_backend_service *)data)->alloc_id == 0xffff)
		return -EAGAIN;
	request_init(ctx, &q, OMCI_CMD_BACKEND);
	omcid_put(&q, OMCI_ATTR_GENERATION, &ctx->transport.generation,
		  sizeof(ctx->transport.generation));
	omcid_put(&q, OMCI_ATTR_BACKEND_OP, &op, sizeof(op));
	if (len && omcid_put(&q, OMCI_ATTR_BACKEND_DATA, data, len))
		return -EMSGSIZE;
	ret = omcid_rpc(&ctx->transport, &q, true, &reply);
	if (!ret)
		ret = omcid_parse((void *)reply.data, tb, OMCI_ATTR_MAX);
	if (ret)
		return ret;
	if (omcid_scalar(tb[OMCI_ATTR_GENERATION], &generation, sizeof(generation)) ||
	    omcid_scalar(tb[OMCI_ATTR_BACKEND_OP], &returned_op, sizeof(returned_op)))
		return -EBADMSG;
	if (generation != ctx->transport.generation || returned_op != op)
		return -EPROTO;
	if (!out_len)
		return tb[OMCI_ATTR_BACKEND_DATA] ? -EPROTO : 0;
	if (!tb[OMCI_ATTR_BACKEND_DATA] || omcid_length(tb[OMCI_ATTR_BACKEND_DATA]) != out_len)
		return -EPROTO;
	memcpy(out, omcid_data(tb[OMCI_ATTR_BACKEND_DATA]), out_len);
	return 0;
}

int omcid_link_begin(struct omcid *ctx)
{
	return omcid_backend(ctx, OMCI_BACKEND_RESET, NULL, 0, NULL, 0);
}

/* The reset has removed the old services. */
int omcid_link_commit(struct omcid *ctx)
{
	return 0;
}

/* A missing attribute (another PON driver) is not an error. */
void omcid_link_set_transmit(struct omcid *ctx, bool on)
{
	const char *path = "/sys/class/net/pon0/device/allow_tx";
	int fd;

	/* The driver starts with the transmitter off */
	if (!on)
		return;
	fd = open(path, O_WRONLY | O_CLOEXEC);
	if (fd < 0)
		return;
	if (write(fd, "1", 1) < 0)
		fprintf(stderr, "omcid: cannot write 1 to %s\n", path);
	close(fd);
}
