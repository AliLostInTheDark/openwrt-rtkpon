// SPDX-License-Identifier: GPL-2.0-only
/*
 * QoS the hardware cannot do must not fail the OLT's write: the backend gets
 * what it can apply, and the service stays up.
 */
#include <unistd.h>
#include "native.h"
#include "attributes.h"

static unsigned int checks, qos_calls;
static u32 up_rate, up_burst;
static struct omci_tcont_qos last_qos;
#define CHECK(v) do { assert(v); checks++; } while (0)

static int tx(struct omci_device *odev, struct sk_buff *skb, u16 gem)
{
	kfree_skb(skb);
	return 0;
}

static int topology(struct omci_device *odev, struct omci_ani_topology *t)
{
	*t = (struct omci_ani_topology) { .tcont_base = 0x8000, .scheduler_base = 0x8000,
		.queue_base = 0x8000, .tcont_count = 8, .queues_per_tcont = 8,
		.maximum_queue_size = 3276, .allocated_queue_size = 3276,
		.queue_config_option = 1, .scheduler_policy = 2,
		.gem_port_count = 256, .qos_configuration = BIT(3) | BIT(4),
		.downstream_queues_per_uni = 8 };
	return 0;
}

static int tcont(struct omci_device *odev, u16 entity, u16 alloc, bool valid) { return 0; }

static int gem(struct omci_device *odev, u16 entity, u16 port, u16 tcont_entity,
	       u8 direction, bool valid, bool encrypted) { return 0; }

static int rate(struct omci_device *odev, u16 port, bool upstream, u32 value, u32 burst)
{
	if (upstream) {
		up_rate = value;
		up_burst = burst;
	}
	return 0;
}

static int qos(struct omci_device *odev, u16 entity, const struct omci_tcont_qos *q)
{
	if (entity == 0x8000) {
		qos_calls++;
		last_qos = *q;
	}
	return 0;
}

static void notify(struct omci_device *odev, u8 event) { }
static void reboot_request(struct omci_device *odev) { }

static int set(struct omci_device *odev, u16 class_id, u16 entity, const u8 *data, size_t len)
{
	struct omci_mib_object object = { .class_id = class_id, .entity_id = entity,
		.attr_mask = 0xffff, .data_len = len };

	memcpy(object.data, data, len);
	return omci_agent_mib_set(odev, &object);
}

static struct omci_uni_attrs last_attrs;

static int uni_attrs(struct omci_device *odev, u16 entity, const struct omci_uni_attrs *attrs)
{
	last_attrs = *attrs;
	return 0;
}

/* A dot1 rate limiter limits the LAN port of its bridge. */
static void storm_limits(struct omci_device *odev)
{
	u8 bridge[17] = { 0 }, port[24] = { 0 }, uni[12] = { 0 }, td[20] = { 0 };
	u8 limiter[9] = { 0 };

	put_unaligned_be16(1, port);
	port[3] = 1;
	put_unaligned_be16(0x0101, port + 4);
	put_unaligned_be32(64000, td);
	put_unaligned_be16(1, limiter);
	limiter[2] = 1;
	put_unaligned_be16(9, limiter + 7);
	CHECK(!set(odev, OMCI_CLASS_PPTP_ETHERNET_UNI, 0x0101, uni, sizeof(uni)));
	CHECK(!set(odev, OMCI_CLASS_MAC_BRIDGE_SERVICE_PROFILE, 1, bridge, sizeof(bridge)));
	CHECK(!set(odev, OMCI_CLASS_MAC_BRIDGE_PORT_CONFIG_DATA, 1, port, sizeof(port)));
	CHECK(!set(odev, OMCI_CLASS_TRAFFIC_DESCRIPTOR, 9, td, sizeof(td)));
	CHECK(!last_attrs.multicast_rate);
	CHECK(!set(odev, OMCI_CLASS_DOT1_RATE_LIMITER, 1, limiter, sizeof(limiter)));
	CHECK(last_attrs.multicast_rate == 64000);
	CHECK(!last_attrs.broadcast_rate && !last_attrs.flood_rate);

	/* The one of another bridge does not */
	put_unaligned_be16(2, limiter);
	CHECK(!set(odev, OMCI_CLASS_DOT1_RATE_LIMITER, 1, limiter, sizeof(limiter)));
	CHECK(!last_attrs.multicast_rate);
}

static struct omci_service_config last_service, treated_service, multicast_service;

static int service(struct omci_device *odev, const struct omci_service_config *config)
{
	last_service = *config;
	if (config->vlan_treatment_valid)
		treated_service = *config;
	if (config->multicast)
		multicast_service = *config;
	return 0;
}

static int service_delete(struct omci_device *odev, u32 cookie)
{
	return 0;
}

/* A class 171 rule that pushes 802.1ad VLAN 200 in front of C-VLAN 10 */
static void stag_service(struct omci_device *odev)
{
	u8 iwtp[14] = { 0 }, port[24] = { 0 };
	struct omci_mib_object vlan = { .class_id = OMCI_CLASS_EXTENDED_VLAN,
		.entity_id = 1, .data_len = 26 };
	struct omci_extended_vlan *ext;
	u8 rule[16] = { 0 };

	put_unaligned_be16(256, iwtp);		/* GEM port CTP */
	iwtp[2] = 1;
	put_unaligned_be16(1, iwtp + 3);
	CHECK(!set(odev, OMCI_CLASS_GEM_IWTP, 256, iwtp, sizeof(iwtp)));
	put_unaligned_be16(1, port);
	port[3] = 5;
	put_unaligned_be16(256, port + 4);
	CHECK(!set(odev, OMCI_CLASS_MAC_BRIDGE_PORT_CONFIG_DATA, 2, port, sizeof(port)));
	CHECK(last_service.gem_port_id && !last_service.vlan_treatment_valid);

	vlan.data[0] = 2;			/* PPTP Ethernet UNI */
	put_unaligned_be16(0x0101, vlan.data + 24);
	CHECK(!omci_agent_mib_set(odev, &vlan));
	ext = &((struct omci_mib_object *)xa_load(&odev->agent.mib,
			OMCI_CLASS_EXTENDED_VLAN << 16 | 1))->extended_vlan;
	ext->output_tpid = ETH_P_8021AD;
	put_unaligned_be32(15U << 28 | 4096 << 15, rule);
	put_unaligned_be32(8U << 28 | 10 << 15, rule + 4);
	put_unaligned_be32(15 << 16, rule + 8);
	put_unaligned_be32(8 << 16 | 200 << 3 | 6, rule + 12);
	CHECK(!omci_attr_vlan_rule_update(ext, rule, sizeof(rule)));
	CHECK(!omci_device_reconcile_services(odev));
	CHECK(treated_service.vlan_id == 200);
	CHECK(treated_service.uni_vlan_mode == OMCI_UNI_VLAN_STACKED &&
	      treated_service.uni_vlan_id == 10);
}

/* A multicast profile that strips the tag of the VLAN in its access list */
static void multicast_strip(struct omci_device *odev)
{
	u8 iwtp[12] = { 0 }, port[24] = { 0 }, profile[31] = { 0 }, subscriber[10] = { 0 };
	struct omci_mcast_table_row *row;

	put_unaligned_be16(256, iwtp);
	CHECK(!set(odev, OMCI_CLASS_MULTICAST_GEM_IWTP, 256, iwtp, sizeof(iwtp)));
	profile[28] = 1;
	CHECK(!set(odev, OMCI_CLASS_MULTICAST_OPERATIONS_PROFILE, 9, profile, sizeof(profile)));
	put_unaligned_be16(9, subscriber + 1);
	CHECK(!set(odev, OMCI_CLASS_MULTICAST_SUBSCRIBER_CONFIG, 1, subscriber,
		   sizeof(subscriber)));
	row = ((struct omci_mib_object *)xa_load(&odev->agent.mib,
			OMCI_CLASS_MULTICAST_OPERATIONS_PROFILE << 16 | 9))->mcast_rows;
	row->attr = 7;
	row->data[0] = 0x40;
	put_unaligned_be16(500, row->data + 4);

	put_unaligned_be16(1, port);
	port[3] = 6;
	put_unaligned_be16(256, port + 4);
	CHECK(!set(odev, OMCI_CLASS_MAC_BRIDGE_PORT_CONFIG_DATA, 3, port, sizeof(port)));
	CHECK(multicast_service.vlan_id == 500);
	CHECK(multicast_service.uni_vlan_mode == OMCI_UNI_VLAN_UNTAGGED &&
	      !multicast_service.pcp_valid);
}

int main(void)
{
	struct omci_identity identity = { .valid = OMCI_IDENTITY_F_SERIAL_NUMBER |
		OMCI_IDENTITY_F_VENDOR_ID, .serial_number = "TEST0001", .vendor_id = "TEST" };
	struct device parent = { .identity = &identity, .onu_type = OMCI_ONU_TYPE_SFU,
		.uni_count = 1, .notify = notify, .reboot = reboot_request };
	struct omci_device_ops ops = { .xmit = tx, .get_ani_topology = topology,
		.set_tcont = tcont, .set_gem_port = gem, .set_gem_rate = rate,
		.set_tcont_qos = qos, .set_uni_attrs = uni_attrs,
		.replace_service = service, .delete_service = service_delete };
	struct omci_device odev = { .parent = &parent, .ops = &ops, .started = true,
		.channel_up = true };
	u8 ctp[15] = { 0x01, 0x00, 0x80, 0x00, 3 }, td[20] = { 0 }, ts[6] = { 0x80, 0x00 };
	u8 pq[24] = { 0 };
	char err_buf[256] = { 0 };
	int saved_stderr, pfd[2];

	CHECK(!omci_agent_init(&odev));

	/* A GEM may name its descriptor before the OLT creates it. */
	put_unaligned_be16(5, ctp + 7);
	CHECK(!set(&odev, OMCI_CLASS_GEM_PORT_CTP, 256, ctp, sizeof(ctp)));
	CHECK(!up_rate);

	/* A plain peak limiter is applied, with its burst. */
	put_unaligned_be32(125000, td + 4);
	put_unaligned_be32(4000, td + 12);
	CHECK(!set(&odev, OMCI_CLASS_TRAFFIC_DESCRIPTOR, 5, td, sizeof(td)));
	CHECK(up_rate == 125000 && up_burst == 4000);

	/* CIR and colour cannot be: the write stands and the peak still applies. */
	put_unaligned_be32(1000, td);
	put_unaligned_be32(250000, td + 4);
	td[16] = 1;
	CHECK(!set(&odev, OMCI_CLASS_TRAFFIC_DESCRIPTOR, 5, td, sizeof(td)));
	CHECK(up_rate == 250000);

	/*
	 * Airtel/Nokia: GEM pointed straight at priority queue 0x8007 with
	 * scheduler pointer 0 and T-CONT policy null (0) uses one queue quietly.
	 */
	CHECK(!pipe(pfd));
	fflush(stderr);
	saved_stderr = dup(STDERR_FILENO);
	CHECK(saved_stderr >= 0);
	CHECK(dup2(pfd[1], STDERR_FILENO) >= 0);
	close(pfd[1]);
	put_unaligned_be16(0x8007, ctp + 5);
	CHECK(!set(&odev, OMCI_CLASS_GEM_PORT_CTP, 256, ctp, sizeof(ctp)));
	put_unaligned_be32(0x80000000, pq + 9);
	pq[15] = 1;
	CHECK(!set(&odev, OMCI_CLASS_PRIORITY_QUEUE, 0x8007, pq, sizeof(pq)));
	fflush(stderr);
	CHECK(dup2(saved_stderr, STDERR_FILENO) >= 0);
	close(saved_stderr);
	CHECK(read(pfd[0], err_buf, sizeof(err_buf) - 1) == 0);
	close(pfd[0]);
	CHECK(qos_calls && !last_qos.enabled);

	/* Restore scheduler pointer on 0x8007 so a supported scheduler reaches the backend. */
	ts[4] = 2;
	CHECK(!set(&odev, OMCI_CLASS_TRAFFIC_SCHEDULER, 0x8000, ts, sizeof(ts)));
	put_unaligned_be16(0x8000, pq + 13);
	CHECK(!set(&odev, OMCI_CLASS_PRIORITY_QUEUE, 0x8007, pq, sizeof(pq)));
	CHECK(qos_calls && last_qos.enabled && last_qos.policy == 2);

	/* One the hardware lacks falls back to no scheduling, without an error. */
	put_unaligned_be16(0x8001, ts + 2);
	CHECK(!set(&odev, OMCI_CLASS_TRAFFIC_SCHEDULER, 0x8000, ts, sizeof(ts)));
	CHECK(!last_qos.enabled);

	storm_limits(&odev);
	stag_service(&odev);
	multicast_strip(&odev);

	printf("%u QoS compatibility checks passed\n", checks);
	return 0;
}
