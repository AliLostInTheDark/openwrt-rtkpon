/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * The kernel side of omcid. link-xpon.c speaks to the shared xPON core and
 * link-omci.c to the older OMCI interface of the targets that still have
 * their own PON core. The build takes one of them.
 */
#ifndef OMCID_LINK_H
#define OMCID_LINK_H
#include "daemon.h"

struct omcid_config {
	u8 value[OMCI_CONFIG_MAX + 1][OMCI_MAX_CONFIG_VALUE];
	u8 len[OMCI_CONFIG_MAX + 1], source[OMCI_CONFIG_MAX + 1];
	bool present[OMCI_CONFIG_MAX + 1];
};

/**
 * struct omcid_status - state of the OMCC
 * @generation: changes with each new OMCC
 * @served: a daemon has served this device before
 * @enabled: the responder is enabled in the kernel configuration
 */
struct omcid_status {
	u32 generation, capabilities, owner_portid;
	int ifindex;
	u16 onu_id, gem_port_id;
	u8 state;
	bool channel_up, served, enabled;
};

enum omcid_record_type {
	OMCID_RECORD_IGNORE,
	OMCID_RECORD_PDU,
	OMCID_RECORD_STATUS,
};

/**
 * struct omcid_record - message of the kernel that is not a reply
 * @resources: the OLT has changed the T-CONTs, so waiting services may fit
 */
struct omcid_record {
	enum omcid_record_type type;
	u32 generation, flags;
	u64 sequence;
	const void *pdu;
	size_t len;
	struct omcid_status status;
	bool resources;
};

int omcid_link_open(struct omcid *ctx, u32 device);
int omcid_link_status(struct omcid *ctx, struct omcid_status *status);
int omcid_link_bind(struct omcid *ctx);
int omcid_link_config(struct omcid *ctx, struct omcid_config *config);
int omcid_link_decode(struct omcid *ctx, const struct nlmsghdr *n, struct omcid_record *record);
int omcid_link_send(struct omcid *ctx, const void *pdu, size_t len);
/* @op: enum omci_backend_op */
int omcid_link_backend(struct omcid *ctx, u16 op, const void *data, size_t len,
		       void *out, size_t out_len);
/* Between the two, the services that are not installed again are stale. */
int omcid_link_begin(struct omcid *ctx);
int omcid_link_commit(struct omcid *ctx);
/* With the transmitter off, the ONU does not answer the OLT. */
void omcid_link_set_transmit(struct omcid *ctx, bool on);
#endif
