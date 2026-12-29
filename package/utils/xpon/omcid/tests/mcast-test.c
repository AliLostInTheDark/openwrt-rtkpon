// SPDX-License-Identifier: GPL-2.0-only
/*
 * The multicast policy from the MIB and, with the argument "bridge", what it does
 * to a bridge with the ports pon0 and lan1, where lan1-peer is the other end of
 * lan1. mcast-test.sh makes that bridge in a network namespace of its own.
 */
#undef NDEBUG
#include <arpa/inet.h>
#include <net/if.h>
#include <sys/socket.h>
#include <unistd.h>
#include "mcast.h"

static struct omci_agent agent;
static struct omci_mib_object iwtp = { .class_id = OMCI_CLASS_MULTICAST_GEM_IWTP };
static struct omci_mib_object profile = {
	.class_id = OMCI_CLASS_MULTICAST_OPERATIONS_PROFILE, .entity_id = 7 };
static struct omci_mib_object subscriber = {
	.class_id = OMCI_CLASS_MULTICAST_SUBSCRIBER_CONFIG, .entity_id = 1 };

static void add(struct omci_mib_object *object)
{
	xa_store(&agent.mib, (unsigned long)object->class_id << 16 | object->entity_id,
		 object, 0);
}

static void acl_row(unsigned int i, u8 attr, u8 part, u8 key, u16 vid, u32 first, u32 last)
{
	struct omci_mcast_table_row *r = &profile.mcast_rows[i];

	r->attr = attr;
	r->len = 24;
	r->data[0] = 0x40 | part << 3;
	r->data[1] = key;
	put_unaligned_be16(vid, r->data + 4);
	put_unaligned_be32(first, r->data + 10);
	put_unaligned_be32(last, r->data + 14);
}

static void test_policy(void)
{
	struct omci_mcast_policy p;
	u16 vids[OMCI_MCAST_TABLE_ROWS];

	profile.data[0] = 3;
	profile.data[2] = 1;
	profile.data[10] = 2;
	put_unaligned_be32(125, profile.data + 15);
	put_unaligned_be16(7, subscriber.data + 1);
	put_unaligned_be16(4, subscriber.data + 3);
	acl_row(0, 7, 0, 1, 100, 0xe8000001, 0xe80000ff);
	acl_row(1, 8, 0, 1, 100, 0xef010101, 0xef010102);
	/* An IPv6 row: its first part must not be taken for IPv4 */
	acl_row(2, 7, 0, 2, 200, 0xe9000001, 0xe9000001);
	acl_row(3, 7, 2, 2, 0, 0, 0);

	add(&profile);
	add(&subscriber);
	omci_mcast_get_policy(&agent, &p);
	assert(!p.active);	/* no multicast path */
	add(&iwtp);
	omci_mcast_get_policy(&agent, &p);
	assert(p.active && p.restricted && p.fast_leave && p.igmp_version == 3);
	assert(p.max_groups == 4 && p.query_interval == 125 && p.robustness == 2);
	assert(p.num_dynamic == 1 && p.dynamic[0].first == 0xe8000001);
	assert(p.num_fixed == 1 && p.fixed[0].last == 0xef010102);

	assert(omci_mcast_profile(&agent, 1) == &profile && !omci_mcast_profile(&agent, 2));
	assert(omci_mcast_profile_vlans(&profile, vids) == 2 && vids[0] == 100);

	profile.mcast_rows_lost = true;
	omci_mcast_get_policy(&agent, &p);
	assert(!p.restricted);
	profile.mcast_rows_lost = false;
}

static unsigned int groups;
static u32 last_group;

static void count_group(u16 vid, const u8 *group, const u8 *source, void *arg)
{
	groups++;
	last_group = get_unaligned_be32(group);
}

static bool has_group(const char *group)
{
	char command[128];

	snprintf(command, sizeof(command), "bridge mdb show dev br-lan | grep -q 'port lan1 grp %s '",
		 group);
	return !system(command);
}

static int setting(const char *path)
{
	FILE *f = fopen(path, "r");
	int value = -1;

	assert(f && fscanf(f, "%d", &value) == 1);
	fclose(f);
	return value;
}

static void join(const char *group)
{
	struct ip_mreqn request = { .imr_ifindex = if_nametoindex("lan1-peer") };
	int fd = socket(AF_INET, SOCK_DGRAM, 0);

	inet_pton(AF_INET, group, &request.imr_multiaddr);
	assert(!setsockopt(fd, IPPROTO_IP, IP_ADD_MEMBERSHIP, &request, sizeof(request)));
	usleep(300000);
	/* The socket stays open: its end would leave the group. */
}

static void test_bridge(void)
{
	struct omcid_mcast mcast = { .fd = -1 };

	assert(!omcid_mcast_update(&mcast, &agent));
	assert(mcast.bridge && mcast.fd >= 0);
	assert(setting("/sys/class/net/br-lan/bridge/multicast_snooping") == 1);
	assert(setting("/sys/class/net/br-lan/bridge/multicast_igmp_version") == 3);
	assert(setting("/sys/class/net/lan1/brport/multicast_fast_leave") == 1);
	assert(setting("/sys/class/net/lan1/brport/multicast_flood") == 0);
	assert(setting("/sys/class/net/pon0/brport/multicast_router") == 2);
	assert(!system("bridge -d link show dev lan1 | grep -q 'mcast_max_groups 6'"));
	assert(has_group("239.1.1.1") && has_group("239.1.1.2"));

	join("232.0.0.5");
	join("225.9.9.9");
	assert(has_group("232.0.0.5") && has_group("225.9.9.9"));
	omcid_mcast_joined(&mcast);
	assert(has_group("232.0.0.5") && !has_group("225.9.9.9"));

	assert(!omcid_mcast_groups(count_group, NULL));
	assert(groups == 3 && last_group);

	/* The OLT takes the path away */
	iwtp.pending_delete = true;
	assert(!omcid_mcast_update(&mcast, &agent));
	assert(!mcast.bridge && mcast.fd < 0);
	assert(setting("/sys/class/net/br-lan/bridge/multicast_snooping") == 0);
	assert(setting("/sys/class/net/lan1/brport/multicast_flood") == 1);
	assert(setting("/sys/class/net/lan1/brport/multicast_fast_leave") == 0);
	assert(!has_group("239.1.1.1"));
}

int main(int argc, char **argv)
{
	test_policy();
	if (argc > 1)
		test_bridge();
	printf("mcast-test: %s passed\n", argc > 1 ? "policy and bridge" : "policy");
	return 0;
}
