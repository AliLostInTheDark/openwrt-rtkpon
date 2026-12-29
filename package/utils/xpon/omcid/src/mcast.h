/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCID_MCAST_H
#define OMCID_MCAST_H
#include "native.h"

/* IPv4 group addresses in host order */
struct omci_mcast_range {
	u32 first, last;
};

/* What the OLT sets for the multicast of the LAN. Zero values are not set. */
struct omci_mcast_policy {
	bool active;		/* there is a multicast path with a subscriber profile */
	bool restricted;	/* only the groups of the lists may be joined */
	bool fast_leave;
	u8 igmp_version;
	u8 robustness;
	u16 max_groups;		/* of each port */
	u32 query_interval;	/* s */
	u32 response_interval;	/* 0.1 s */
	u32 last_member_interval;	/* 0.1 s */
	unsigned int num_dynamic, num_fixed;
	struct omci_mcast_range dynamic[OMCI_MCAST_TABLE_ROWS];
	struct omci_mcast_range fixed[OMCI_MCAST_TABLE_ROWS];
};

/* The downstream tag control of G.988 9.3.27 attribute 16 */
enum omci_mcast_tag_control {
	OMCI_MCAST_TAG_PASS,
	OMCI_MCAST_TAG_STRIP,
	OMCI_MCAST_TAG_ADD,
	OMCI_MCAST_TAG_REPLACE,
	OMCI_MCAST_TAG_REPLACE_VID,
};

const struct omci_mib_object *
omci_mcast_profile(const struct omci_agent *agent, u16 bridge_port_entity);
unsigned int omci_mcast_profile_vlans(const struct omci_mib_object *profile, u16 *vids);
void omci_mcast_get_policy(const struct omci_agent *agent,
			   struct omci_mcast_policy *policy);

struct omcid_mcast {
	struct omci_mcast_policy policy;	/* the one the bridge has */
	unsigned int bridge;	/* interface index, 0 if nothing is applied */
	int fd;			/* reports the joins, -1 without access list */
	bool snooping;		/* the setting of the bridge without the OLT */
};

int omcid_mcast_update(struct omcid_mcast *mcast, const struct omci_agent *agent);
void omcid_mcast_joined(struct omcid_mcast *mcast);
/* Call @fn for each IPv4 group that a port of the bridge of the PON has joined. */
int omcid_mcast_groups(void (*fn)(u16 vid, const u8 *group, const u8 *source, void *arg),
		       void *arg);
#endif
