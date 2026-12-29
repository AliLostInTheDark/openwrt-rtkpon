// SPDX-License-Identifier: GPL-2.0-only
/*
 * Multicast as the OLT sets it up with the multicast MEs of G.988 (9.3.27 to
 * 9.3.31), done by the IGMP snooping of the Linux bridge that has the PON.
 *
 * The bridge forwards a group to the ports that joined it, and has the limit of
 * groups, the immediate leave and the timers. For an access list, omcid gets a
 * message for each join and removes the ones that are not allowed.
 *
 * shortcut: the first subscriber that has a profile sets the rules for all LAN
 * ports, until an OLT gives the ports different ones. Source addresses, preview
 * and bandwidth limits, MLD and the proxy functions are not supported.
 */
#include <arpa/inet.h>
#include <dirent.h>
#include <errno.h>
#include <libgen.h>
#include <limits.h>
#include <linux/if_bridge.h>
#include <linux/if_ether.h>
#include <linux/rtnetlink.h>
#include <net/if.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#include "mcast.h"

#define PON_INTERFACE		"pon0"
#define NETLINK_BUFFER_SIZE	8192

/* Attributes of the multicast operations profile and their place in the data */
#define PROFILE_ACL_DYNAMIC	7
#define PROFILE_ACL_STATIC	8
#define PROFILE_IGMP_VERSION	0
#define PROFILE_IMMEDIATE_LEAVE	2
#define PROFILE_ROBUSTNESS	10
#define PROFILE_QUERY_INTERVAL	15
#define PROFILE_MAX_RESPONSE	19
#define PROFILE_LAST_MEMBER	23

#define SUBSCRIBER_PROFILE	1
#define SUBSCRIBER_MAX_GROUPS	3

/* A row of an access list: the parts 1 and 2 make it one for IPv6. */
#define ROW_PART(row)		((row)[0] >> 3 & 7)
#define ROW_VLAN		4
#define ROW_FIRST		10
#define ROW_LAST		14

#define MAX_FIXED_GROUPS	64

struct bridge_port {
	char name[IF_NAMESIZE];
	unsigned int ifindex;
};

struct bridge_request {
	struct nlmsghdr header;
	char data[256];
};

static const struct omci_mib_object *mcast_object(const struct omci_agent *agent,
						  u16 class_id, u16 entity_id)
{
	const struct omci_mib_object *object;

	object = xa_load(&agent->mib, (unsigned long)class_id << 16 | entity_id);
	return object && !object->pending_delete ? object : NULL;
}

static const struct omci_mib_object *
subscriber_profile(const struct omci_agent *agent, const struct omci_mib_object *subscriber)
{
	return mcast_object(agent, OMCI_CLASS_MULTICAST_OPERATIONS_PROFILE,
			    get_unaligned_be16(subscriber->data + SUBSCRIBER_PROFILE));
}

/* The profile of the subscriber behind a bridge port, or NULL */
const struct omci_mib_object *
omci_mcast_profile(const struct omci_agent *agent, u16 bridge_port_entity)
{
	const struct omci_mib_object *subscriber;

	subscriber = mcast_object(agent, OMCI_CLASS_MULTICAST_SUBSCRIBER_CONFIG,
				  bridge_port_entity);
	return subscriber ? subscriber_profile(agent, subscriber) : NULL;
}

/* The VLANs that the access lists of a profile name, each one once */
unsigned int omci_mcast_profile_vlans(const struct omci_mib_object *profile, u16 *vids)
{
	unsigned int i, j, count = 0;

	for (i = 0; i < OMCI_MCAST_TABLE_ROWS; i++) {
		const struct omci_mcast_table_row *r = &profile->mcast_rows[i];
		u16 vid = get_unaligned_be16(r->data + ROW_VLAN);

		if ((r->attr != PROFILE_ACL_DYNAMIC && r->attr != PROFILE_ACL_STATIC) ||
		    ROW_PART(r->data) || !vid || vid >= 4095)
			continue;
		for (j = 0; j < count && vids[j] != vid; j++)
			;
		if (j == count)
			vids[count++] = vid;
	}
	return count;
}

static bool row_is_ipv6(const struct omci_mib_object *profile,
			const struct omci_mcast_table_row *row)
{
	unsigned int i;

	for (i = 0; i < OMCI_MCAST_TABLE_ROWS; i++) {
		const struct omci_mcast_table_row *r = &profile->mcast_rows[i];

		if (r->attr == row->attr && ROW_PART(r->data) == 2 &&
		    (r->data[0] & 3) == (row->data[0] & 3) && r->data[1] == row->data[1])
			return true;
	}
	return false;
}

static unsigned int read_ranges(const struct omci_mib_object *profile, u8 attr,
				struct omci_mcast_range *ranges)
{
	unsigned int i, count = 0;

	for (i = 0; i < OMCI_MCAST_TABLE_ROWS; i++) {
		const struct omci_mcast_table_row *r = &profile->mcast_rows[i];
		u32 first = get_unaligned_be32(r->data + ROW_FIRST);
		u32 last = get_unaligned_be32(r->data + ROW_LAST);

		if (r->attr != attr || ROW_PART(r->data) || row_is_ipv6(profile, r) ||
		    !IN_MULTICAST(first))
			continue;
		ranges[count].first = first;
		ranges[count++].last = last > first ? last : first;
	}
	return count;
}

static bool has_multicast_path(const struct omci_agent *agent)
{
	const struct omci_mib_object *object;
	unsigned long index;

	xa_for_each(&agent->mib, index, object)
		if (object->class_id == OMCI_CLASS_MULTICAST_GEM_IWTP &&
		    !object->pending_delete)
			return true;
	return false;
}

void omci_mcast_get_policy(const struct omci_agent *agent,
			   struct omci_mcast_policy *policy)
{
	const struct omci_mib_object *subscriber, *profile = NULL;
	const u8 *data;
	unsigned long index;

	/* Policies are compared as memory */
	memset(policy, 0, sizeof(*policy));
	if (!has_multicast_path(agent))
		return;

	xa_for_each(&agent->mib, index, subscriber) {
		if (subscriber->class_id != OMCI_CLASS_MULTICAST_SUBSCRIBER_CONFIG ||
		    subscriber->pending_delete)
			continue;
		profile = subscriber_profile(agent, subscriber);
		if (profile)
			break;
	}
	if (!profile)
		return;

	data = profile->data;
	policy->active = true;
	/* The values from 16 up are versions of MLD. */
	if (data[PROFILE_IGMP_VERSION] == 2 || data[PROFILE_IGMP_VERSION] == 3)
		policy->igmp_version = data[PROFILE_IGMP_VERSION];
	policy->fast_leave = data[PROFILE_IMMEDIATE_LEAVE] == 1;
	policy->robustness = data[PROFILE_ROBUSTNESS];
	policy->query_interval = get_unaligned_be32(data + PROFILE_QUERY_INTERVAL);
	policy->response_interval = get_unaligned_be32(data + PROFILE_MAX_RESPONSE);
	policy->last_member_interval = get_unaligned_be32(data + PROFILE_LAST_MEMBER);
	policy->max_groups = get_unaligned_be16(subscriber->data + SUBSCRIBER_MAX_GROUPS);
	policy->num_dynamic = read_ranges(profile, PROFILE_ACL_DYNAMIC, policy->dynamic);
	policy->num_fixed = read_ranges(profile, PROFILE_ACL_STATIC, policy->fixed);
	/* A list that lost a row would refuse groups that the OLT allows. */
	policy->restricted = policy->num_dynamic && !profile->mcast_rows_lost;
}

static bool in_ranges(const struct omci_mcast_range *ranges, unsigned int count, u32 group)
{
	while (count--)
		if (group >= ranges[count].first && group <= ranges[count].last)
			return true;
	return false;
}

static bool group_allowed(const struct omci_mcast_policy *policy, u32 group)
{
	return !policy->restricted ||
	       in_ranges(policy->dynamic, policy->num_dynamic, group) ||
	       in_ranges(policy->fixed, policy->num_fixed, group);
}

static int netlink_open(unsigned int group, int flags)
{
	struct sockaddr_nl local = { .nl_family = AF_NETLINK };
	struct timeval timeout = { .tv_sec = 2 };
	int fd;

	fd = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC | flags, NETLINK_ROUTE);
	if (fd < 0)
		return -errno;
	if (bind(fd, (struct sockaddr *)&local, sizeof(local)) ||
	    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) ||
	    (group && setsockopt(fd, SOL_NETLINK, NETLINK_ADD_MEMBERSHIP, &group,
				 sizeof(group)))) {
		int ret = -errno;

		close(fd);
		return ret;
	}
	return fd;
}

typedef void (*mdb_fn)(const struct br_port_msg *bridge, const struct br_mdb_entry *entry,
		       const struct rtattr *source, void *arg);

/* Call @fn for each entry of a message with groups of a bridge. */
static void walk_entries(const struct nlmsghdr *n, mdb_fn fn, void *arg)
{
	const struct br_port_msg *bridge = NLMSG_DATA(n);
	const struct rtattr *mdb, *entry, *info, *a, *source;
	int len = n->nlmsg_len - NLMSG_LENGTH(sizeof(*bridge)), entries, infos, attrs;

	for (mdb = (const void *)((const char *)bridge + NLMSG_ALIGN(sizeof(*bridge)));
	     RTA_OK(mdb, len); mdb = RTA_NEXT(mdb, len)) {
		if ((mdb->rta_type & NLA_TYPE_MASK) != MDBA_MDB)
			continue;
		entries = RTA_PAYLOAD(mdb);
		for (entry = RTA_DATA(mdb); RTA_OK(entry, entries);
		     entry = RTA_NEXT(entry, entries)) {
			infos = RTA_PAYLOAD(entry);
			for (info = RTA_DATA(entry); RTA_OK(info, infos);
			     info = RTA_NEXT(info, infos)) {
				if (RTA_PAYLOAD(info) < sizeof(struct br_mdb_entry))
					continue;
				source = NULL;
				attrs = RTA_PAYLOAD(info) -
					RTA_ALIGN(sizeof(struct br_mdb_entry));
				for (a = (const void *)((const char *)RTA_DATA(info) +
						RTA_ALIGN(sizeof(struct br_mdb_entry)));
				     RTA_OK(a, attrs); a = RTA_NEXT(a, attrs))
					if (a->rta_type == MDBA_MDB_EATTR_SOURCE)
						source = a;
				fn(bridge, RTA_DATA(info), source, arg);
			}
		}
	}
}

/* Send a request and read its answer, which is a dump if @fn is given. */
static int netlink_request(struct nlmsghdr *q, mdb_fn fn, void *arg)
{
	char buf[NETLINK_BUFFER_SIZE] __attribute__((aligned(8)));
	const struct nlmsghdr *n;
	ssize_t len;
	int fd, ret;

	fd = netlink_open(0, 0);
	if (fd < 0)
		return fd;
	q->nlmsg_flags |= NLM_F_REQUEST | (fn ? NLM_F_DUMP : NLM_F_ACK);
	if (send(fd, q, q->nlmsg_len, 0) < 0) {
		ret = -errno;
		goto out;
	}
	for (;;) {
		len = recv(fd, buf, sizeof(buf), 0);
		if (len < 0 && errno == EINTR)
			continue;
		if (len <= 0) {
			ret = len ? -errno : -EIO;
			goto out;
		}
		for (n = (const void *)buf; NLMSG_OK(n, len); n = NLMSG_NEXT(n, len)) {
			if (n->nlmsg_type == NLMSG_DONE) {
				ret = 0;
				goto out;
			}
			if (n->nlmsg_type == NLMSG_ERROR) {
				ret = ((const struct nlmsgerr *)NLMSG_DATA(n))->error;
				goto out;
			}
			if (fn)
				walk_entries(n, fn, arg);
		}
	}
out:
	close(fd);
	return ret;
}

static struct rtattr *put_attr(struct nlmsghdr *n, u16 type, const void *data, size_t len)
{
	struct rtattr *a = (void *)((char *)n + NLMSG_ALIGN(n->nlmsg_len));

	a->rta_type = type;
	a->rta_len = RTA_LENGTH(len);
	if (len)
		memcpy(RTA_DATA(a), data, len);
	n->nlmsg_len = NLMSG_ALIGN(n->nlmsg_len) + RTA_ALIGN(a->rta_len);
	return a;
}

static int dump_groups(mdb_fn fn, void *arg)
{
	struct bridge_request q = { .header = { .nlmsg_type = RTM_GETMDB,
		.nlmsg_len = NLMSG_LENGTH(sizeof(struct br_port_msg)) } };

	((struct br_port_msg *)NLMSG_DATA(&q.header))->family = AF_BRIDGE;
	return netlink_request(&q.header, fn, arg);
}

/* Add a port to a group, or remove it. @source may be NULL. */
static int set_member(unsigned int bridge, const struct br_mdb_entry *entry,
		      const struct rtattr *source, bool add)
{
	struct bridge_request q = { .header = {
		.nlmsg_type = add ? RTM_NEWMDB : RTM_DELMDB,
		.nlmsg_flags = add ? NLM_F_CREATE : 0,
		.nlmsg_len = NLMSG_LENGTH(sizeof(struct br_port_msg)) } };
	struct br_port_msg *msg = NLMSG_DATA(&q.header);
	struct br_mdb_entry e = *entry;
	struct rtattr *nest;

	msg->family = AF_BRIDGE;
	msg->ifindex = bridge;
	e.flags = 0;
	put_attr(&q.header, MDBA_SET_ENTRY, &e, sizeof(e));
	if (source && RTA_PAYLOAD(source) == sizeof(struct in_addr)) {
		nest = put_attr(&q.header, MDBA_SET_ENTRY_ATTRS | NLA_F_NESTED, NULL, 0);
		put_attr(&q.header, MDBE_ATTR_SOURCE, RTA_DATA(source),
			 sizeof(struct in_addr));
		nest->rta_len = (char *)&q.header + q.header.nlmsg_len - (char *)nest;
	}
	return netlink_request(&q.header, NULL, NULL);
}

static int set_max_groups(unsigned int port, u32 limit)
{
	struct bridge_request q = { .header = { .nlmsg_type = RTM_SETLINK,
		.nlmsg_len = NLMSG_LENGTH(sizeof(struct ifinfomsg)) } };
	struct ifinfomsg *msg = NLMSG_DATA(&q.header);
	struct rtattr *nest;

	msg->ifi_family = AF_BRIDGE;
	msg->ifi_index = port;
	nest = put_attr(&q.header, IFLA_PROTINFO | NLA_F_NESTED, NULL, 0);
	put_attr(&q.header, IFLA_BRPORT_MCAST_MAX_GROUPS, &limit, sizeof(limit));
	nest->rta_len = (char *)&q.header + q.header.nlmsg_len - (char *)nest;
	return netlink_request(&q.header, NULL, NULL);
}

static int write_setting(const char *interface, const char *name, u32 value)
{
	char path[128];
	FILE *f;
	int ret;

	snprintf(path, sizeof(path), "/sys/class/net/%s/%s", interface, name);
	f = fopen(path, "w");
	if (!f)
		return -errno;
	ret = fprintf(f, "%u\n", value) < 0 ? -EIO : 0;
	if (fclose(f) && !ret)
		ret = -errno;
	return ret;
}

static bool read_snooping(const char *bridge)
{
	char path[128];
	unsigned int value = 0;
	FILE *f;

	snprintf(path, sizeof(path), "/sys/class/net/%s/bridge/multicast_snooping", bridge);
	f = fopen(path, "r");
	if (!f)
		return false;
	if (fscanf(f, "%u", &value) != 1)
		value = 0;
	fclose(f);
	return value;
}

/* Find the bridge that has the PON interface. Return its index, or 0. */
static unsigned int find_bridge(char *name)
{
	char target[PATH_MAX];
	ssize_t len;

	len = readlink("/sys/class/net/" PON_INTERFACE "/master", target, sizeof(target) - 1);
	if (len < 0)
		return 0;
	target[len] = '\0';
	snprintf(name, IF_NAMESIZE, "%.*s", IF_NAMESIZE - 1, basename(target));
	return if_nametoindex(name);
}

static unsigned int find_lan_ports(const char *bridge, struct bridge_port *ports,
				   unsigned int max)
{
	unsigned int count = 0;
	struct dirent *d;
	char path[64];
	DIR *dir;

	snprintf(path, sizeof(path), "/sys/class/net/%s/brif", bridge);
	dir = opendir(path);
	if (!dir)
		return 0;
	while (count < max && (d = readdir(dir))) {
		if (d->d_name[0] == '.' || !strcmp(d->d_name, PON_INTERFACE))
			continue;
		snprintf(ports[count].name, IF_NAMESIZE, "%.*s", IF_NAMESIZE - 1, d->d_name);
		ports[count].ifindex = if_nametoindex(ports[count].name);
		count += ports[count].ifindex != 0;
	}
	closedir(dir);
	return count;
}

/*
 * Add the groups of the static list to a port, which gets them without a join.
 * Return how many there are.
 */
static unsigned int set_fixed_groups(const struct omci_mcast_policy *policy, unsigned int bridge,
				     unsigned int port, bool add)
{
	struct br_mdb_entry entry = { .ifindex = port, .state = MDB_PERMANENT,
		.addr.proto = htons(ETH_P_IP) };
	unsigned int i, count = 0;
	u32 group;

	for (i = 0; i < policy->num_fixed; i++) {
		for (group = policy->fixed[i].first; group <= policy->fixed[i].last; group++) {
			/* shortcut: longer lists are cut, until an OLT needs one */
			if (count == MAX_FIXED_GROUPS)
				return count;
			count++;
			entry.addr.u.ip4 = htonl(group);
			set_member(bridge, &entry, NULL, add);
		}
	}
	return count;
}

static void check_join(const struct br_port_msg *bridge, const struct br_mdb_entry *entry,
		       const struct rtattr *source, void *arg)
{
	const struct omcid_mcast *mcast = arg;

	if (bridge->ifindex != mcast->bridge || entry->ifindex == mcast->bridge ||
	    entry->ifindex == if_nametoindex(PON_INTERFACE) ||
	    entry->state != MDB_TEMPORARY || entry->addr.proto != htons(ETH_P_IP) ||
	    group_allowed(&mcast->policy, ntohl(entry->addr.u.ip4)))
		return;
	set_member(mcast->bridge, entry, source, false);
}

/* Read the messages of the socket and remove the joins that are not allowed. */
void omcid_mcast_joined(struct omcid_mcast *mcast)
{
	char buf[NETLINK_BUFFER_SIZE] __attribute__((aligned(8)));
	const struct nlmsghdr *n;
	ssize_t len;

	while ((len = recv(mcast->fd, buf, sizeof(buf), 0)) > 0)
		for (n = (const void *)buf; NLMSG_OK(n, len); n = NLMSG_NEXT(n, len))
			if (n->nlmsg_type == RTM_NEWMDB)
				walk_entries(n, check_join, mcast);
	/* Messages were lost */
	if (len < 0 && errno == ENOBUFS)
		dump_groups(check_join, mcast);
}

static void set_timers(const char *bridge, const struct omci_mcast_policy *policy)
{
	/* The defaults of the bridge and of RFC 2236 */
	u32 robustness = policy->robustness ?: 2;
	u32 response = policy->response_interval ?: 100;
	u64 membership;

	if (policy->igmp_version)
		write_setting(bridge, "bridge/multicast_igmp_version", policy->igmp_version);
	if (policy->robustness)
		write_setting(bridge, "bridge/multicast_last_member_count", robustness);
	if (policy->last_member_interval)
		write_setting(bridge, "bridge/multicast_last_member_interval",
			      min_t(u64, policy->last_member_interval * 10ULL, U32_MAX));
	/* The OLT sends the queries. The bridge only needs to know when a group ends. */
	if (policy->query_interval) {
		membership = policy->query_interval * 100ULL * robustness + response * 10ULL;
		write_setting(bridge, "bridge/multicast_membership_interval",
			      min_t(u64, membership, U32_MAX));
	}
}

static int apply_policy(struct omcid_mcast *mcast, const struct omci_mcast_policy *policy,
			const char *bridge, unsigned int ifindex)
{
	struct bridge_port ports[8];
	unsigned int i, fixed, count = find_lan_ports(bridge, ports, ARRAY_SIZE(ports));
	int ret;

	if (ifindex != mcast->bridge)
		mcast->snooping = read_snooping(bridge);

	for (i = 0; i < count && ifindex == mcast->bridge; i++)
		set_fixed_groups(&mcast->policy, ifindex, ports[i].ifindex, false);

	if (mcast->fd >= 0)
		close(mcast->fd);
	mcast->fd = -1;

	ret = write_setting(bridge, "bridge/multicast_snooping",
			    policy->active || mcast->snooping);
	if (ret)
		return ret;
	set_timers(bridge, policy);
	/* The reports always go to the OLT */
	write_setting(PON_INTERFACE, "brport/multicast_router", policy->active ? 2 : 1);

	mcast->policy = *policy;
	mcast->bridge = policy->active ? ifindex : 0;

	if (policy->restricted) {
		mcast->fd = netlink_open(RTNLGRP_MDB, SOCK_NONBLOCK);
		if (mcast->fd < 0)
			fprintf(stderr, "omcid: multicast access list is not in use: %s\n",
				strerror(-mcast->fd));
	}
	for (i = 0; i < count; i++) {
		write_setting(ports[i].name, "brport/multicast_fast_leave", policy->fast_leave);
		write_setting(ports[i].name, "brport/multicast_flood", mcast->fd < 0);
		set_max_groups(ports[i].ifindex, 0);
		fixed = set_fixed_groups(policy, ifindex, ports[i].ifindex, true);
		/* The bridge counts the static groups too, the OLT only the joins. */
		if (policy->max_groups)
			set_max_groups(ports[i].ifindex, policy->max_groups + fixed);
	}
	if (mcast->fd >= 0)
		dump_groups(check_join, mcast);

	fprintf(stderr, "omcid: multicast %s: %u group ranges, %u static, limit %u, fast leave %s\n",
		policy->active ? "set up by the OLT" : "back to the local settings",
		policy->num_dynamic, policy->num_fixed, policy->max_groups,
		policy->fast_leave ? "on" : "off");
	return 0;
}

/*
 * Bring the bridge to what the MIB says. It only does something after a change,
 * or if the network scripts made a new bridge. Return -EAGAIN if there is no
 * bridge yet.
 */
int omcid_mcast_update(struct omcid_mcast *mcast, const struct omci_agent *agent)
{
	struct omci_mcast_policy policy;
	char bridge[IF_NAMESIZE];
	unsigned int ifindex;

	omci_mcast_get_policy(agent, &policy);
	if (!policy.active && !mcast->bridge)
		return 0;

	ifindex = find_bridge(bridge);
	if (!ifindex)
		return -EAGAIN;
	if (ifindex == mcast->bridge && !memcmp(&policy, &mcast->policy, sizeof(policy)))
		return 0;
	return apply_policy(mcast, &policy, bridge, ifindex);
}

struct group_walk {
	unsigned int bridge, pon;
	void (*fn)(u16 vid, const u8 *group, const u8 *source, void *arg);
	void *arg;
};

static void report_group(const struct br_port_msg *bridge, const struct br_mdb_entry *entry,
			 const struct rtattr *source, void *arg)
{
	static const u8 any[sizeof(struct in_addr)];
	const struct group_walk *w = arg;

	if (bridge->ifindex != w->bridge || entry->ifindex == w->bridge ||
	    entry->ifindex == w->pon || entry->addr.proto != htons(ETH_P_IP))
		return;
	w->fn(entry->vid, (const u8 *)&entry->addr.u.ip4,
	      source && RTA_PAYLOAD(source) == sizeof(any) ? RTA_DATA(source) : any, w->arg);
}

int omcid_mcast_groups(void (*fn)(u16 vid, const u8 *group, const u8 *source, void *arg),
		       void *arg)
{
	struct group_walk w = { .fn = fn, .arg = arg };
	char bridge[IF_NAMESIZE];

	w.bridge = find_bridge(bridge);
	if (!w.bridge)
		return 0;
	w.pon = if_nametoindex(PON_INTERFACE);
	return dump_groups(report_group, &w);
}
