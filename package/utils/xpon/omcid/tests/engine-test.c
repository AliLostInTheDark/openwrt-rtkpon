// SPDX-License-Identifier: GPL-2.0-only
#include "native.h"

static unsigned int checks, transmissions, writes, notifications, reboots;
static u8 response[OMCI_MAX_PDU_LEN];
static size_t response_len;
static int hardware_error;
#define CHECK(v) do { assert(v); checks++; } while (0)

static int tx(struct omci_device *odev, struct sk_buff *skb, u16 gem)
{
	CHECK(skb->len <= sizeof(response));
	memcpy(response, skb->data, skb->len);
	response_len = skb->len;
	transmissions++;
	kfree_skb(skb);
	return 0;
}

static int tcont(struct omci_device *odev, u16 entity, u16 alloc, bool valid)
{
	writes++;
	return hardware_error;
}

static int topology(struct omci_device *odev, struct omci_ani_topology *t)
{
	*t = (struct omci_ani_topology) { .tcont_base = 0x8000, .scheduler_base = 0x8000,
		.queue_base = 0x8000, .tcont_count = 15, .queues_per_tcont = 8,
		.maximum_queue_size = 65535, .allocated_queue_size = 4,
		.queue_config_option = 1, .scheduler_policy = 1,
		.gem_port_count = 256, .qos_configuration = BIT(3) | BIT(4),
		.downstream_queues_per_uni = 8,
		.flags = OMCI_TOPOLOGY_F_PROFILE_SERVICES };
	return 0;
}

static void notify(struct omci_device *odev, u8 event) { notifications++; }
static void reboot_request(struct omci_device *odev) { reboots++; }

static time_t clock_set;
static void set_time(struct omci_device *odev, time_t time) { clock_set = time; }

static struct omci_gem_stats gem_total;

static int gem_stats(struct omci_device *odev, u16 port, struct omci_gem_stats *s)
{
	if (port != 0x155)
		return -ENOENT;
	*s = gem_total;
	return 0;
}

static void storage_tests(void)
{
	struct xarray a;
	unsigned long key;
	void *value;
	unsigned int i, seen = 0;
	int item;
	char text[PAGE_SIZE];

	CHECK(omci_native_emit(text, PAGE_SIZE, "ignored") == 0);
	CHECK(omci_native_emit(text, -1, "ignored") == 0);
	CHECK(omci_native_emit(text, PAGE_SIZE - 2, "long string") == 1);
	CHECK(!text[PAGE_SIZE - 1]);
	xa_init(&a);
	CHECK(!xa_reserve(&a, 1, 0) && xa_empty(&a));
	CHECK(!xa_store(&a, ULONG_MAX, &item, 0));
	CHECK(!xa_store(&a, 0, &item, 0));
	xa_for_each(&a, key, value) {
		CHECK(value == &item);
		seen++;
	}
	CHECK(seen == 2 && !xa_find_after(&a, &key, ULONG_MAX, 0));
	xa_release(&a, 1);
	CHECK(a.count == 2);
	CHECK(xa_erase(&a, ULONG_MAX) == &item);
	CHECK(xa_erase(&a, 0) == &item && xa_empty(&a));
	for (i = 0; i < 1024; i++)
		CHECK(!xa_store(&a, i, &item, 0));
	CHECK(xa_err(xa_store(&a, 1024, &item, 0)) == -ENOSPC);
	CHECK(xa_store(&a, 511, &item, 0) == &item);
	xa_destroy(&a);
}

static void request(struct omci_device *odev, u16 tci, u8 action, u16 class_id,
		    u16 entity, const void *data, size_t len)
{
	u8 pdu[44] = { 0 };

	CHECK(len <= 32);
	put_unaligned_be16(tci, pdu);
	pdu[2] = action | 0x40;
	pdu[3] = 0x0a;
	put_unaligned_be16(class_id, pdu + 4);
	put_unaligned_be16(entity, pdu + 6);
	if (len)
		memcpy(pdu + 8, data, len);
	CHECK(!omci_native_receive(odev, pdu, sizeof(pdu)));
	CHECK(response_len == sizeof(pdu) && response[2] == (action | 0x20));
}

int main(void)
{
	struct omci_identity identity = { .valid = OMCI_IDENTITY_F_SERIAL_NUMBER |
		OMCI_IDENTITY_F_VENDOR_ID, .serial_number = "TEST0001", .vendor_id = "TEST" };
	struct device parent = { .identity = &identity, .onu_type = OMCI_ONU_TYPE_SFU,
		.uni_count = 1, .notify = notify, .reboot = reboot_request,
		.set_time = set_time };
	struct omci_device_ops ops = { .xmit = tx, .set_tcont = tcont,
		.get_ani_topology = topology, .get_gem_stats = gem_stats };
	struct omci_device odev = { .parent = &parent, .ops = &ops,
		.started = true, .channel_up = true, .gem_port_id = 0 };
	struct omci_mib_object object;
	u8 data[32] = { 0 }, first[44];
	unsigned int before;

	storage_tests();
	CHECK(!omci_agent_init(&odev));
	CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_ONU_G, 0, &object));
	CHECK(!memcmp(object.data, "TEST", 4));
	CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_PRIORITY_QUEUE, 0x8077, &object));
	CHECK(omci_agent_mib_get(&odev, OMCI_CLASS_PPTP_ETHERNET_UNI, 0x0102, &object) == -ENOENT);
	{
		/* ANI-G SR indication: on by default, follows the config key. */
		u8 sr = 0;

		CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_ANI_G, 0x8001, &object) && object.data[0] == 1);
		CHECK(!omci_agent_config_set(&odev, OMCI_CONFIG_DBA_STATUS_REPORTING, &sr, 1));
		CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_ANI_G, 0x8001, &object) && !object.data[0]);
		sr = 2;
		CHECK(omci_agent_config_set(&odev, OMCI_CONFIG_DBA_STATUS_REPORTING, &sr, 1) == -EINVAL);
		sr = 1;
		CHECK(!omci_agent_config_set(&odev, OMCI_CONFIG_DBA_STATUS_REPORTING, &sr, 1));
		CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_ANI_G, 0x8001, &object) && object.data[0] == 1);
	}
	/* G.988 9.2.10: 8 downstream queues for the UNI, then 8 for the VEIP. */
	CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_PRIORITY_QUEUE, 0x0000, &object));
	CHECK(get_unaligned_be32(object.data + 9) == 0x01010000);
	CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_PRIORITY_QUEUE, 0x0007, &object));
	CHECK(get_unaligned_be32(object.data + 9) == 0x01010007);
	CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_PRIORITY_QUEUE, 0x0008, &object));
	CHECK(get_unaligned_be16(object.data + 9) == 0x0601 && get_unaligned_be16(object.data + 11) == 0);
	CHECK(omci_agent_mib_get(&odev, OMCI_CLASS_PRIORITY_QUEUE, 0x0010, &object) == -ENOENT);
	put_unaligned_be16(0x8000, data);
	put_unaligned_be16(256, data + 2);
	request(&odev, 1, 8, OMCI_CLASS_TCONT, 0x8000, data, 4);
	CHECK(response[8] == 0);
	CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_TCONT, 0x8000, &object));
	CHECK(get_unaligned_be16(object.data) == 256);
	before = writes;
	memcpy(first, response, sizeof(first));
	request(&odev, 1, 8, OMCI_CLASS_TCONT, 0x8000, data, 4);
	CHECK(writes == before && odev.agent.duplicates == 1 && !memcmp(first, response, 44));
	put_unaligned_be16(257, data + 2);
	hardware_error = -EIO;
	request(&odev, 2, 8, OMCI_CLASS_TCONT, 0x8000, data, 4);
	CHECK(response[8] != 0);
	CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_TCONT, 0x8000, &object));
	CHECK(get_unaligned_be16(object.data) == 256);
	hardware_error = 0;
	memset(data, 0, sizeof(data));
	data[0] = 1;
	request(&odev, 3, 4, OMCI_CLASS_GAL_ETHERNET_PROFILE, 0x1234, data, 1);
	CHECK(response[8] == 0);
	request(&odev, 4, 4, OMCI_CLASS_GAL_ETHERNET_PROFILE, 0x1234, data, 1);
	CHECK(response[8] == 7);
	request(&odev, 5, 6, OMCI_CLASS_GAL_ETHERNET_PROFILE, 0x1234, data, 0);
	CHECK(response[8] == 0);
	CHECK(omci_agent_mib_get(&odev, OMCI_CLASS_GAL_ETHERNET_PROFILE, 0x1234, &object) == -ENOENT);
	request(&odev, 6, 13, OMCI_CLASS_ONU_DATA, 0, data, 0);
	CHECK(get_unaligned_be16(response + 8) > 100);
	memset(data, 0, sizeof(data));
	request(&odev, 7, 14, OMCI_CLASS_ONU_DATA, 0, data, 2);
	CHECK(get_unaligned_be16(response + 8) != 0);
	{
		/*
		 * G.988 A.3.16: walk the whole upload. ONU-G and ONU2-G do not fit
		 * one message, so their attributes continue, whole, in the next;
		 * the ME 171 rule table is never uploaded.
		 */
		u16 total, seq, onu_g_mask = 0, onu2_g_mask = 0;
		unsigned int onu2_g_parts = 0;
		u8 next[2];

		request(&odev, 0x1000, 13, OMCI_CLASS_ONU_DATA, 0, data, 0);
		total = get_unaligned_be16(response + 8);
		for (seq = 0; seq < total; seq++) {
			u16 class_id, mask;

			put_unaligned_be16(seq, next);
			request(&odev, 0x1001 + seq, 14, OMCI_CLASS_ONU_DATA, 0, next, 2);
			class_id = get_unaligned_be16(response + 8);
			mask = get_unaligned_be16(response + 12);
			CHECK(class_id);
			if (class_id == OMCI_CLASS_ONU_G) {
				CHECK(!(onu_g_mask & mask));
				onu_g_mask |= mask;
			} else if (class_id == OMCI_CLASS_ONU2_G) {
				CHECK(!(onu2_g_mask & mask));
				onu2_g_mask |= mask;
				onu2_g_parts++;
			} else if (class_id == OMCI_CLASS_EXTENDED_VLAN) {
				CHECK(!(mask & BIT(10)));
			}
		}
		CHECK(onu_g_mask == GENMASK(15, 3));
		/* ONU2-G reports the connectivity capability and queue scale it stores. */
		put_unaligned_be16(BIT(5) | BIT(2), next);
		request(&odev, 0x2000, 9, OMCI_CLASS_ONU2_G, 0, next, 2);
		CHECK(response[8] == 0 && get_unaligned_be16(response + 9) == (BIT(5) | BIT(2)));
		CHECK(get_unaligned_be16(response + 11) == OMCI_ONU2G_CONNECTIVITY_CAPABILITY);
		CHECK(get_unaligned_be16(response + 13) == 1);
		put_unaligned_be16(BIT(7), next);
		request(&odev, 0x2001, 9, OMCI_CLASS_ONU2_G, 0, next, 2);
		CHECK(response[8] == 0 && get_unaligned_be16(response + 11) == 256);
		CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_TCONT, 0x8005, &object));
		CHECK(get_unaligned_be16(object.data) == 0xffff && object.data[2] == 1);
		/* G.988 9.5.1: sensed type 47, then an AVC when locking disables it. */
		CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_PPTP_ETHERNET_UNI, 0x101, &object));
		CHECK(object.data[1] == 47 && object.data[5] == 0 && object.data[12] == 2);
		u8 lock[3] = { 0x08, 0x00, 1 };
		request(&odev, 0x2002, 8, OMCI_CLASS_PPTP_ETHERNET_UNI, 0x101, lock, 3);
		CHECK(response[8] == 0);
		odev.agent.alarm_work.work.fn(&odev.agent.alarm_work.work);
		CHECK((response[2] & 0x1f) == 17 && get_unaligned_be16(response + 4) ==
		      OMCI_CLASS_PPTP_ETHERNET_UNI && get_unaligned_be16(response + 6) == 0x101);
		CHECK(get_unaligned_be16(response + 8) == BIT(10) && response[10] == 1);
		lock[2] = 0;
		request(&odev, 0x2003, 8, OMCI_CLASS_PPTP_ETHERNET_UNI, 0x101, lock, 3);
		odev.agent.alarm_work.work.fn(&odev.agent.alarm_work.work);
		CHECK(get_unaligned_be16(response + 8) == BIT(10) && response[10] == 0);
		CHECK(onu2_g_mask == GENMASK(15, 2) && onu2_g_parts == 2);
		put_unaligned_be16(total, next);
		request(&odev, 0x1001 + total, 14, OMCI_CLASS_ONU_DATA, 0, next, 2);
		CHECK(!get_unaligned_be16(response + 8) && !get_unaligned_be16(response + 12));
	}
	put_unaligned_be16(0x8000, data);
	request(&odev, 8, 9, OMCI_CLASS_OMCI, 0, data, 2);
	CHECK(response[8] == 0 && odev.agent.table_snapshot_len > 0);
	memset(data + 2, 0, 2);
	request(&odev, 9, 26, OMCI_CLASS_OMCI, 0, data, 4);
	CHECK(response[8] == 0);
	{
		/* G.988 A.2.33: at 10:07:30 the interval has 450 s to the quarter-hour. */
		const u8 now[7] = { 0x07, 0xea, 10, 17, 10, 7, 30 };
		unsigned long before = jiffies;

		request(&odev, 11, 24, OMCI_CLASS_ONU_G, 0, now, sizeof(now));
		CHECK(response[8] == 0 && odev.agent.pm_work.pending);
		CHECK(odev.agent.pm_work.due - before >= 450 * HZ &&
		      odev.agent.pm_work.due - jiffies <= 450 * HZ);
		/* All-zero content is midnight: a full interval. */
		request(&odev, 12, 24, OMCI_CLASS_ONU_G, 0, NULL, 0);
		CHECK(odev.agent.pm_work.due - jiffies > 899 * HZ);
	}
	{
		u8 profile = OMCI_OLT_PROFILE_NOKIA_ALCL;
		u8 create[8];
		u8 slot;

		/* The generic profile reports only 0x0601 */
		CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_VEIP, 0x0601, &object));
		CHECK(omci_agent_mib_get(&odev, OMCI_CLASS_VEIP, 0x0301, &object) == -ENOENT);
		CHECK(omci_agent_mib_get(&odev, OMCI_CLASS_VEIP, 0x0a01, &object) == -ENOENT);

		/* So does the Nokia ALCL profile */
		CHECK(!omci_agent_config_set(&odev, OMCI_CONFIG_OLT_PROFILE_FORCE, &profile, 1));
		CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_VEIP, 0x0601, &object));
		CHECK(omci_agent_mib_get(&odev, OMCI_CLASS_VEIP, 0x0301, &object) == -ENOENT);
		CHECK(omci_agent_mib_get(&odev, OMCI_CLASS_VEIP, 0x0a01, &object) == -ENOENT);

		/* The equipment ID is padded with spaces wherever the OLT reads it */
		CHECK(!omci_agent_config_set(&odev, OMCI_CONFIG_EQUIPMENT_ID, "ABC", 3));
		CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_ONU2_G, 0, &object) &&
		      !memcmp(object.data, "ABC                 ", 20));
		CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_CARDHOLDER, 0x0101, &object) &&
		      !memcmp(object.data + 3, "ABC                 ABC                 ", 40));
		CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_CIRCUIT_PACK, 0x0101, &object) &&
		      !memcmp(object.data + 31, "ABC                 ", 20));

		/* G.988 9.1.16: what the ONU does not know is reported as such */
		put_unaligned_be16(BIT(14), create);
		request(&odev, 40, 9, OMCI_CLASS_ONU_MANUFACTURING_DATA, 0, create, 2);
		CHECK(response[8] == 0 && get_unaligned_be16(response + 9) == BIT(14));
		CHECK(!memcmp(response + 11, "TEST30303031\0", 13));
		put_unaligned_be16(BIT(12), create);
		request(&odev, 41, 9, OMCI_CLASS_ONU_MANUFACTURING_DATA, 0, create, 2);
		CHECK(response[8] == 0 && !memcmp(response + 11, "ABC\0", 4));
		put_unaligned_be16(BIT(15), create);
		request(&odev, 42, 9, OMCI_CLASS_ONU_MANUFACTURING_DATA, 0, create, 2);
		CHECK(response[8] == 9 && !get_unaligned_be16(response + 9));
		CHECK(get_unaligned_be16(response + 36) == BIT(15));
		request(&odev, 43, 9, OMCI_CLASS_ONU_MANUFACTURING_DATA, 1, create, 2);
		CHECK(response[8] == 5);

		/* G.988 9.4.4: the counters behind the 16-bit ones keep their place */
		memset(create, 0, sizeof(create));
		request(&odev, 44, 4, OMCI_CLASS_IP_HOST_PM, 1, create, 2);
		CHECK(response[8] == 0);
		put_unaligned_be16(BIT(13) | BIT(8), create);
		request(&odev, 45, 9, OMCI_CLASS_IP_HOST_PM, 1, create, 2);
		CHECK(response[8] == 0 && get_unaligned_be16(response + 9) == (BIT(13) | BIT(8)));

		/* A new general purpose buffer is empty */
		memset(create, 0, sizeof(create));
		request(&odev, 48, 4, OMCI_CLASS_GENERAL_PURPOSE_BUFFER, 1, create, 4);
		CHECK(response[8] == 0);
		put_unaligned_be16(BIT(14), create);
		request(&odev, 49, 9, OMCI_CLASS_GENERAL_PURPOSE_BUFFER, 1, create, 2);
		CHECK(response[8] == 0 && get_unaligned_be16(response + 9) == BIT(14) &&
		      !get_unaligned_be32(response + 11));

		/* The ONU has no snapshots: no instance, and the OLT cannot create one */
		put_unaligned_be16(BIT(14), create);
		request(&odev, 46, 9, OMCI_CLASS_ONU3_G, 0, create, 2);
		CHECK(response[8] == 5);
		request(&odev, 47, 4, OMCI_CLASS_ONU3_G, 0, create, 2);
		CHECK(response[8] == 2);

		/* The OLT can set the expected type of an Ethernet UNI */
		memset(create, 0, sizeof(create));
		create[0] = 0x80;
		create[2] = 24;
		request(&odev, 29, 8, OMCI_CLASS_PPTP_ETHERNET_UNI, 0x0101, create, 3);
		CHECK(response[8] == 0);
		CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_PPTP_ETHERNET_UNI, 0x0101, &object) &&
		      object.data[0] == 24);

		/* A cloned vendor does not pick the slot. */
		CHECK(!omci_agent_config_set(&odev, OMCI_CONFIG_VENDOR_ID, "ZYOT", 4));
		CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_VEIP, 0x0601, &object));

		/* Explicit override to slot 3, then back to auto */
		slot = 3;
		CHECK(!omci_agent_config_set(&odev, OMCI_CONFIG_VEIP_SLOT, &slot, 1));
		CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_VEIP, 0x0301, &object));
		CHECK(omci_agent_mib_get(&odev, OMCI_CLASS_VEIP, 0x0601, &object) == -ENOENT);
		slot = 0;
		CHECK(!omci_agent_config_set(&odev, OMCI_CONFIG_VEIP_SLOT, &slot, 1));
		CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_VEIP, 0x0601, &object));

		/* Reading another slot's VEIP does not move it */
		request(&odev, 13, 9, OMCI_CLASS_VEIP, 0x0301, NULL, 0);
		CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_VEIP, 0x0601, &object));

		/* A bridge port created on the slot 3 VEIP moves it there */
		memset(create, 0, sizeof(create));
		create[3] = 11;
		put_unaligned_be16(0x0301, create + 4);
		request(&odev, 14, 4, OMCI_CLASS_MAC_BRIDGE_PORT_CONFIG_DATA, 0x0301,
			create, 6);
		CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_VEIP, 0x0301, &object));
		CHECK(omci_agent_mib_get(&odev, OMCI_CLASS_VEIP, 0x0601, &object) == -ENOENT);
		CHECK(odev.agent.veip_learned == 0x0301);

		/* So does a class 171 rule on a VEIP (association type 10) */
		memset(create, 0, sizeof(create));
		create[0] = 10;
		put_unaligned_be16(0x0601, create + 1);
		request(&odev, 15, 4, OMCI_CLASS_EXTENDED_VLAN, 0x0601, create, 3);
		CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_VEIP, 0x0601, &object));
		CHECK(omci_agent_mib_get(&odev, OMCI_CLASS_VEIP, 0x0301, &object) == -ENOENT);
		CHECK(odev.agent.veip_learned == 0x0601);

		/* A Set on a VEIP the MIB lacks moves it, whatever its low byte */
		memset(create, 0, sizeof(create));
		create[0] = 0x80;
		request(&odev, 16, 8, OMCI_CLASS_VEIP, 0x0702, create, 3);
		CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_VEIP, 0x0702, &object));
		CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_UNI_G, 0x0702, &object));
		CHECK(omci_agent_mib_get(&odev, OMCI_CLASS_VEIP, 0x0601, &object) == -ENOENT);
		CHECK(odev.agent.veip_learned == 0x0702);

		/* A MIB reset keeps it */
		request(&odev, 17, 15, OMCI_CLASS_ONU_DATA, 0, NULL, 0);
		CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_VEIP, 0x0702, &object));

		memset(create, 0, sizeof(create));
		create[0] = 10;
		put_unaligned_be16(0x0601, create + 1);
		request(&odev, 18, 4, OMCI_CLASS_EXTENDED_VLAN, 0x0601, create, 3);
		CHECK(odev.agent.veip_learned == 0x0601);

		/* A Set can also give a bridge port or a mapper its VEIP */
		request(&odev, 28, 4, OMCI_CLASS_MAC_BRIDGE_PORT_CONFIG_DATA, 0x0301,
			NULL, 0);
		CHECK(response[8] == 0 && odev.agent.veip_learned == 0x0601);
		memset(create, 0, sizeof(create));
		create[0] = 0x30;
		create[2] = 11;
		put_unaligned_be16(0x0401, create + 3);
		request(&odev, 19, 8, OMCI_CLASS_MAC_BRIDGE_PORT_CONFIG_DATA, 0x0301,
			create, 5);
		CHECK(response[8] == 0 && odev.agent.veip_learned == 0x0401);
		CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_VEIP, 0x0401, &object));
		request(&odev, 20, 4, OMCI_CLASS_8021P_MAPPER, 0x0009, NULL, 0);
		CHECK(response[8] == 0 && odev.agent.veip_learned == 0x0401);
		memset(create, 0, sizeof(create));
		create[0] = 0x80;
		create[1] = 0x08;
		put_unaligned_be16(0x0501, create + 2);
		create[4] = 7;
		request(&odev, 21, 8, OMCI_CLASS_8021P_MAPPER, 0x0009, create, 5);
		CHECK(response[8] == 0 && odev.agent.veip_learned == 0x0501);
		request(&odev, 22, 6, OMCI_CLASS_8021P_MAPPER, 0x0009, NULL, 0);

		/* Slot 0 has no equipment */
		memset(create, 0, sizeof(create));
		create[0] = 0x80;
		request(&odev, 23, 8, OMCI_CLASS_VEIP, 0x0001, create, 3);
		CHECK(odev.agent.veip_learned == 0x0001);
		CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_VEIP, 0x0001, &object));
		CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_UNI_G, 0x0001, &object));
		CHECK(omci_agent_mib_get(&odev, OMCI_CLASS_CARDHOLDER, 0x0100, &object) == -ENOENT);
		request(&odev, 24, 15, OMCI_CLASS_ONU_DATA, 0, NULL, 0);
		CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_VEIP, 0x0001, &object));

		/* The VEIP and Ethernet UNI 1 can have the same ME ID */
		request(&odev, 25, 8, OMCI_CLASS_VEIP, 0x0101, create, 3);
		CHECK(odev.agent.veip_learned == 0x0101);
		CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_VEIP, 0x0101, &object));
		CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_PPTP_ETHERNET_UNI, 0x0101, &object));
		CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_CARDHOLDER, 0x0101, &object) &&
		      object.data[0] != 48);
		request(&odev, 26, 15, OMCI_CLASS_ONU_DATA, 0, NULL, 0);
		put_unaligned_be16(0x0601, create);
		memmove(create + 1, create, 2);
		create[0] = 10;
		request(&odev, 27, 4, OMCI_CLASS_EXTENDED_VLAN, 0x0601, create, 3);
		CHECK(odev.agent.veip_learned == 0x0601);
		CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_UNI_G, 0x0101, &object));
		CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_CARDHOLDER, 0x0101, &object));
		CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_PRIORITY_QUEUE, 0, &object) &&
		      get_unaligned_be16(object.data + 9) == 0x0101);
		odev.agent.veip_learned = 0;

		/* Back to generic profile */
		profile = OMCI_OLT_PROFILE_GENERIC;
		CHECK(!omci_agent_config_set(&odev, OMCI_CONFIG_OLT_PROFILE_FORCE, &profile, 1));
		request(&odev, 97, 15, OMCI_CLASS_ONU_DATA, 0, NULL, 0);
		CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_VEIP, 0x0601, &object));
		CHECK(omci_agent_mib_get(&odev, OMCI_CLASS_VEIP, 0x0301, &object) == -ENOENT);
		CHECK(omci_agent_mib_get(&odev, OMCI_CLASS_VEIP, 0x0a01, &object) == -ENOENT);
	}
	omci_agent_channel_changed(&odev, false);
	CHECK(!odev.agent.last_request && !odev.agent.table_snapshot);
	CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_TCONT, 0x8000, &object));
	request(&odev, 10, 15, OMCI_CLASS_ONU_DATA, 0, data, 0);
	CHECK(response[8] == 0 && !odev.agent.mib_sync);
	CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_ONU_G, 0, &object));
	CHECK(omci_native_receive(&odev, data, 3) == -EINVAL);
	CHECK(transmissions >= 10);
	/* A multicast ACL row must not land over the profile's attributes. */
	{
		static const u8 create[] = { 3, 0, 1, 0x03, 0xf7, 2, 0, 0, 0, 0 };
		struct omci_mib_object mcast;
		u8 set[26] = { 0x02, 0x00, 0x40, 0x00, 0x07, 0xff, 0x03, 0xf7 };

		request(&odev, 90, 4, 309, 0x401, create, sizeof(create));
		request(&odev, 91, 8, 309, 0x401, set, sizeof(set));
		CHECK(!omci_agent_mib_get(&odev, 309, 0x401, &mcast));
		CHECK(mcast.data[0] == 3 && mcast.data[2] == 1);
		CHECK(get_unaligned_be16(mcast.data + 3) == 0x03f7);
		CHECK(mcast.mcast_rows[0].attr == 7 && mcast.mcast_rows[0].len == 24);
		CHECK(mcast.mcast_rows[0].data[2] == 0x07 && mcast.mcast_rows[0].data[3] == 0xff);

		/* Rewriting a key replaces its row; a delete operation frees it. */
		set[9] = 0x01;
		request(&odev, 92, 8, 309, 0x401, set, sizeof(set));
		CHECK(!omci_agent_mib_get(&odev, 309, 0x401, &mcast));
		CHECK(mcast.mcast_rows[0].data[5] == 0xf7 && !mcast.mcast_rows[1].attr);
		set[2] = 0x80;
		request(&odev, 93, 8, 309, 0x401, set, sizeof(set));
		CHECK(!omci_agent_mib_get(&odev, 309, 0x401, &mcast));
		CHECK(!mcast.mcast_rows[0].attr);
	}
	/* OLT provisioning on an ONU-created VEIP wins over learning another. */
	{
		struct omci_mib_object *o;
		unsigned long i;
		u8 set[3] = { 0x80, 0, 0 };
		u8 create[3] = { 10 };
		u16 veip = 0, other;

		xa_for_each(&odev.agent.mib, i, o)
			if (o->class_id == OMCI_CLASS_VEIP)
				veip = o->entity_id;
		CHECK(veip);
		other = veip == 0x0a01 ? 0x0301 : 0x0a01;
		request(&odev, 94, 8, OMCI_CLASS_VEIP, veip, set, sizeof(set));
		CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_VEIP, veip, &object) &&
		      object.olt_written);
		put_unaligned_be16(other, create + 1);
		request(&odev, 95, 4, OMCI_CLASS_EXTENDED_VLAN, 0x0123, create, sizeof(create));
		CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_VEIP, veip, &object) &&
		      object.olt_written);
		CHECK(omci_agent_mib_get(&odev, OMCI_CLASS_VEIP, other, &object) == -ENOENT);

		/* A MIB reset returns it to its ONU-created state. */
		request(&odev, 96, 15, OMCI_CLASS_ONU_DATA, 0, NULL, 0);
		xa_for_each(&odev.agent.mib, i, o)
			CHECK(!o->olt_written);
	}
	{
		/*
		 * In permissive mode, an OLT Get on OMCI_CLASS_VEIP for a
		 * different slot must move the default VEIP, UNI-G
		 * and TR-069 MEs before creating an OLT ghost instance, so
		 * later Set/MIB reset sees only the learned slot.
		 */
		u8 profile = OMCI_OLT_PROFILE_NOKIA_ALCL;
		u8 permissive = 1;
		u8 get_mask[2] = { 0x80, 0x00 };
		u8 set_veip[3] = { 0x80, 0x00, 0x00 };

		CHECK(!omci_agent_config_set(&odev, OMCI_CONFIG_OLT_PROFILE_FORCE, &profile, 1));
		CHECK(!omci_agent_config_set(&odev, OMCI_CONFIG_AGENT_PERMISSIVE,
					     &permissive, 1));
		CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_VEIP, 0x0601, &object));
		CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_TR069_MANAGEMENT_SERVER,
					 0x0601, &object));

		request(&odev, 96, 9, OMCI_CLASS_VEIP, 0x0a01, get_mask, sizeof(get_mask));
		CHECK(response[8] == 0);
		request(&odev, 96, 8, OMCI_CLASS_VEIP, 0x0a01, set_veip, sizeof(set_veip));
		CHECK(response[8] == 0);
		CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_VEIP, 0x0a01, &object) &&
		      object.olt_written);
		CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_UNI_G, 0x0a01, &object));
		CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_TR069_MANAGEMENT_SERVER,
					 0x0a01, &object));
		CHECK(omci_agent_mib_get(&odev, OMCI_CLASS_VEIP, 0x0601, &object) == -ENOENT);
		CHECK(omci_agent_mib_get(&odev, OMCI_CLASS_UNI_G, 0x0601, &object) == -ENOENT);
		CHECK(omci_agent_mib_get(&odev, OMCI_CLASS_TR069_MANAGEMENT_SERVER,
					 0x0601, &object) == -ENOENT);
		CHECK(odev.agent.veip_learned == 0x0a01);

		/* Subsequent MIB reset preserves the learned slot without duplicating 0x0601 */
		request(&odev, 96, 15, OMCI_CLASS_ONU_DATA, 0, NULL, 0);
		CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_VEIP, 0x0a01, &object) &&
		      object.origin == OMCI_MIB_ORIGIN_DEFAULT && !object.olt_written);
		CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_TR069_MANAGEMENT_SERVER,
					 0x0a01, &object));
		CHECK(omci_agent_mib_get(&odev, OMCI_CLASS_VEIP, 0x0601, &object) == -ENOENT);
		CHECK(omci_agent_mib_get(&odev, OMCI_CLASS_TR069_MANAGEMENT_SERVER,
					 0x0601, &object) == -ENOENT);

		odev.agent.veip_learned = 0;
		permissive = 0;
		CHECK(!omci_agent_config_set(&odev, OMCI_CONFIG_AGENT_PERMISSIVE,
					     &permissive, 1));
		profile = OMCI_OLT_PROFILE_GENERIC;
		CHECK(!omci_agent_config_set(&odev, OMCI_CONFIG_OLT_PROFILE_FORCE, &profile, 1));
	}
	{
		/* G.988 9.9: an analogue port brings its POTS MEs after a MIB reset */
		u8 pots = 1, create[32] = { 0 };

		CHECK(omci_agent_mib_get(&odev, OMCI_CLASS_PPTP_POTS_UNI, 0x0201, &object) == -ENOENT);
		CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_ONU_POWER_SHEDDING, 0, &object));
		CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_ONU_REMOTE_DEBUG, 0, &object));
		CHECK(!omci_agent_config_set(&odev, OMCI_CONFIG_POTS_COUNT, &pots, 1));
		request(&odev, 97, 15, OMCI_CLASS_ONU_DATA, 0, NULL, 0);
		CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_CIRCUIT_PACK, 0x0102, &object));
		CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_PPTP_POTS_UNI, 0x0201, &object));
		CHECK(get_unaligned_be16(object.data + 1) == 0xffff);
		CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_VOIP_LINE_STATUS, 0x0201, &object));
		CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_VOIP_CONFIG_DATA, 0, &object));
		CHECK(object.data[0] == 1 && object.data[1] == 1);
		CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_IP_HOST_CONFIG_DATA, 0, &object));
		CHECK(omci_agent_mib_get(&odev, OMCI_CLASS_PPTP_POTS_UNI, 0x0202, &object) == -ENOENT);

		/* ONU state comes in as hardware: read-only attributes only, AVC for op state */
		{
			struct omci_mib_object report = { .class_id = OMCI_CLASS_PPTP_POTS_UNI,
				.entity_id = 0x0201, .origin = OMCI_MIB_ORIGIN_HARDWARE,
				.attr_mask = BIT(15) | BIT(7) | BIT(6) };
			unsigned int sent = transmissions;

			report.data[0] = 1;	/* administrative state: OLT-writable, ignored */
			report.data[9] = 1;	/* operational state: disabled */
			report.data[10] = 1;	/* hook state: off hook */
			CHECK(!omci_agent_mib_status(&odev, &report));
			CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_PPTP_POTS_UNI, 0x0201, &object));
			CHECK(!object.data[0] && object.data[9] == 1 && object.data[10] == 1);
			CHECK(object.origin == OMCI_MIB_ORIGIN_DEFAULT);
			CHECK(transmissions == sent + 1 && response[2] == 17);
			CHECK(get_unaligned_be16(response + 8) == BIT(7) && response[10] == 1);
			CHECK(!omci_agent_mib_status(&odev, &report) && transmissions == sent + 1);
		}

		/* G.988 9.3.6-9.3.8: a bridge port brings its tables, and takes them along */
		create[3] = 1;
		put_unaligned_be16(0x0101, create + 4);
		request(&odev, 98, 4, OMCI_CLASS_MAC_BRIDGE_PORT_CONFIG_DATA, 0x0110, create, 6);
		CHECK(response[8] == 0);
		CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_MAC_BRIDGE_PORT_FILTER_TABLE, 0x0110, &object));
		CHECK(object.origin == OMCI_MIB_ORIGIN_DEFAULT);
		CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_MAC_BRIDGE_PORT_BRIDGE_TABLE, 0x0110, &object));
		CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_MAC_BRIDGE_PORT_FILTER_PREASSIGN, 0x0110, &object));
		request(&odev, 99, 6, OMCI_CLASS_MAC_BRIDGE_PORT_CONFIG_DATA, 0x0110, NULL, 0);
		CHECK(response[8] == 0);
		CHECK(omci_agent_mib_get(&odev, OMCI_CLASS_MAC_BRIDGE_PORT_FILTER_TABLE, 0x0110, &object) == -ENOENT);
		CHECK(omci_agent_mib_get(&odev, OMCI_CLASS_MAC_BRIDGE_PORT_FILTER_PREASSIGN, 0x0110, &object) == -ENOENT);
	}
	{
		/* PM history data: every class runs on the 15-minute intervals */
		static const u16 pm[] = { OMCI_CLASS_ETHERNET_PM, OMCI_CLASS_GEM_PORT_CTP_PM,
					  OMCI_CLASS_ETHERNET_FRAME_EXT_PM,
					  OMCI_CLASS_ETHERNET_FRAME_PM_DS,
					  OMCI_CLASS_ETHERNET_FRAME_PM_US };
		u8 create[32] = { 0 }, sync[7] = { 0, 0, 0, 0, 10, 7, 30 };
		unsigned int k;

		for (k = 0; k < ARRAY_SIZE(pm); k++) {
			memset(create, 0, sizeof(create));
			request(&odev, 110 + k, 4, pm[k], 0x0101, create,
				pm[k] == OMCI_CLASS_ETHERNET_FRAME_EXT_PM ? 16 : 2);
			CHECK(response[8] == 0);
		}
		request(&odev, 120, 24, OMCI_CLASS_ONU_G, 0, sync, sizeof(sync));
		CHECK(odev.agent.pm_running && !odev.agent.pm_interval);
		for (k = 0; k < ARRAY_SIZE(pm); k++) {
			u8 mask[2] = { 0x20, 0x00 };	/* attribute 3: the first counter */

			request(&odev, 121 + k, 28, pm[k], 0x0101, mask, 2);
			CHECK(response[8] == 0);
			CHECK(!omci_agent_mib_get(&odev, pm[k], 0x0101, &object) && !object.data[0]);
		}
	}
	{
		/* The counters of one GEM port, also after they start again */
		u8 ctp[8] = { 0x01, 0x55, 0xff, 0xff, OMCI_GEM_PORT_DIRECTION_ANI_TO_UNI };
		u8 create[2] = { 0 }, mask[2] = { 0x18, 0x00 };	/* received frames, bytes */

		gem_total = (struct omci_gem_stats) { .rx_packets = 100, .rx_bytes = 1000 };
		request(&odev, 126, 4, OMCI_CLASS_GEM_PORT_CTP, 0x0155, ctp, sizeof(ctp));
		CHECK(response[8] == 0);
		request(&odev, 127, 4, OMCI_CLASS_GEM_PORT_CTP_PM, 0x0155, create, sizeof(create));
		CHECK(response[8] == 0);
		gem_total = (struct omci_gem_stats) { .rx_packets = 107, .rx_bytes = 1700 };
		request(&odev, 128, 28, OMCI_CLASS_GEM_PORT_CTP_PM, 0x0155, mask, 2);
		CHECK(response[8] == 0 && get_unaligned_be32(response + 11) == 7);
		CHECK(get_unaligned_be32(response + 19) == 700);
		gem_total = (struct omci_gem_stats) { .rx_packets = 3, .rx_bytes = 30 };
		request(&odev, 129, 28, OMCI_CLASS_GEM_PORT_CTP_PM, 0x0155, mask, 2);
		CHECK(response[8] == 0 && get_unaligned_be32(response + 11) == 3);
		CHECK(get_unaligned_be32(response + 19) == 30);
	}
	{
		/* A vendor ME longer than a baseline Create, and one of the ONU */
		u8 create[32] = { 1 }, name[18] = { 0x20, 0x00, 'w', 'a', 'n' };
		u8 area[10] = { 0x04, 0x00, 1, 2, 3, 4, 5, 6, 7, 8 };
		u8 mask[2] = { 0x40, 0x00 };

		memcpy(create + 1, "internet", 8);
		request(&odev, 130, 4, OMCI_CLASS_VSOL_WAN_CONFIG, 1, create, sizeof(create));
		CHECK(response[8] == 0);
		CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_VSOL_WAN_CONFIG, 1, &object));
		CHECK(object.attr_mask == 0xc000 && !memcmp(object.data + 1, "internet", 8));
		request(&odev, 131, 8, OMCI_CLASS_VSOL_WAN_CONFIG, 1, name, sizeof(name));
		CHECK(response[8] == 0);
		CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_VSOL_WAN_CONFIG, 1, &object));
		CHECK(!memcmp(object.data + 17, "wan", 3));
		request(&odev, 132, 9, OMCI_CLASS_VSOL_WAN_CONFIG, 1, mask, 2);
		CHECK(response[8] == 0 && !memcmp(response + 11, "internet", 8));
		CHECK(!omci_me_active_profile(OMCI_OLT_PROFILE_NOKIA_ALCL, OMCI_CLASS_VSOL_WAN_CONFIG));

		request(&odev, 133, 4, OMCI_CLASS_CTC_WAN_PROFILE, 1, create, sizeof(create));
		CHECK(response[8] == 0);
		CHECK(!omci_agent_config_set(&odev, OMCI_CONFIG_AGENT_PERMISSIVE,
					     &(u8){ 1 }, 1));
		request(&odev, 134, 8, OMCI_CLASS_CTC_OLT_LOCATION, 0, area, sizeof(area));
		CHECK(response[8] == 0);
		CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_CTC_OLT_LOCATION, 0, &object));
		CHECK(!memcmp(object.data + 14, area + 2, 8));
	}
	{
		/* Result 9 names the refused attributes, and the others are done */
		u8 get[2] = { 0xff, 0xff }, bfs[3] = { 0xc0, 0x00, 1 };
		u8 onu[7] = { 0x82, 0x00, 'E', 'V', 'I', 'L', 1 };
		u8 sync[3] = { 0x80, 0x00, 7 };
		u8 ext[12] = { 0x12, 0x34, 0x49, 0x0b, 0x01, 0x00, 0, 0, 0, 2, 0xf0, 0 };
		u8 permissive = 0, value;
		unsigned int n, duplicates;

		CHECK(!omci_agent_config_set(&odev, OMCI_CONFIG_AGENT_PERMISSIVE, &permissive, 1));
		request(&odev, 200, 9, OMCI_CLASS_ONU_DATA, 0, get, 2);
		CHECK(response[8] == 9 && get_unaligned_be16(response + 9) == 0x8000);
		CHECK(get_unaligned_be16(response + 36) == 0x7fff && !response[38] && !response[39]);

		/* What does not fit into 25 bytes is left out without an error */
		put_unaligned_be16(0xffc0, get);
		request(&odev, 201, 9, OMCI_CLASS_ONU_G, 0, get, 2);
		CHECK(!response[8] && get_unaligned_be16(response + 9) == 0xdf80);
		CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_ONU_G, 0, &object));
		CHECK(!memcmp(response + 11, object.data, 18) && !get_unaligned_be32(response + 36));
		value = object.data[29];
		request(&odev, 202, 8, OMCI_CLASS_ONU_G, 0, onu, sizeof(onu));
		CHECK(response[8] == 9 && !get_unaligned_be16(response + 9));
		CHECK(get_unaligned_be16(response + 11) == 0x8000);
		CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_ONU_G, 0, &object));
		CHECK(memcmp(object.data, "EVIL", 4) && object.data[29] == 1 && value != 1);

		/* The Set of the counter counts as a change, and 1 follows 255 */
		request(&odev, 204, 8, OMCI_CLASS_ONU_DATA, 0, sync, sizeof(sync));
		CHECK(!response[8] && odev.agent.mib_sync == 8);
		sync[2] = 254;
		request(&odev, 205, 8, OMCI_CLASS_ONU_DATA, 0, sync, sizeof(sync));
		CHECK(!response[8] && odev.agent.mib_sync == 255);
		request(&odev, 206, 4, OMCI_CLASS_GAL_ETHERNET_PROFILE, 0x78, sync + 1, 2);
		CHECK(!response[8] && odev.agent.mib_sync == 1);
		request(&odev, 207, 9, OMCI_CLASS_ONU_DATA, 0, sync, 2);
		CHECK(!response[8] && response[11] == 1);

		/* Nothing left to write: no MIB change */
		before = odev.agent.mib_sync;
		put_unaligned_be16(0x0001, bfs);
		request(&odev, 203, 8, OMCI_CLASS_PRIORITY_QUEUE, 0x8000, bfs, sizeof(bfs));
		CHECK(response[8] == 9 && get_unaligned_be16(response + 9) == 0x0001);
		CHECK(odev.agent.mib_sync == before);

		/* The extended response has the masks before the values */
		CHECK(!omci_native_receive(&odev, ext, sizeof(ext)));
		CHECK(response[3] == 0x0b && !response[10]);
		n = get_unaligned_be16(response + 8);
		CHECK(response_len == 10 + n && n == 7 + 27 && !get_unaligned_be32(response + 13));
		CHECK(get_unaligned_be16(response + 11) == 0xf000);

		/* A late repeat of an old request is answered, not executed again */
		request(&odev, 210, 4, OMCI_CLASS_GAL_ETHERNET_PROFILE, 0x77, sync + 1, 2);
		CHECK(!response[8]);
		memcpy(first, response, sizeof(first));
		for (n = 0; n < 5; n++)
			request(&odev, 211 + n, 9, OMCI_CLASS_ONU_DATA, 0, sync, 2);
		before = odev.agent.mib_sync;
		duplicates = atomic64_read(&odev.agent.duplicates);
		request(&odev, 210, 4, OMCI_CLASS_GAL_ETHERNET_PROFILE, 0x77, sync + 1, 2);
		CHECK(!memcmp(first, response, sizeof(first)) && odev.agent.mib_sync == before);
		request(&odev, 211, 9, OMCI_CLASS_ONU_DATA, 0, sync, 2);
		CHECK(atomic64_read(&odev.agent.duplicates) == duplicates + 2);
	}
	{
		/* Synchronize Time: 2027-02-28 12:34:56, then a day that does not exist */
		u8 when[7] = { 0x07, 0xeb, 2, 28, 12, 34, 56 };

		setenv("TZ", "UTC0", 1);
		request(&odev, 220, 24, OMCI_CLASS_ONU_G, 0, when, sizeof(when));
		CHECK(!response[8] && clock_set == 1803818096);
		clock_set = 0;
		when[3] = 29;
		request(&odev, 221, 24, OMCI_CLASS_ONU_G, 0, when, sizeof(when));
		CHECK(!response[8] && !clock_set);
		memset(when, 0, sizeof(when));
		request(&odev, 222, 24, OMCI_CLASS_ONU_G, 0, when, sizeof(when));
		CHECK(!response[8] && !clock_set);
	}
	{
		/* A software download succeeds, but only changes the flags of the images */
		u8 start[5] = { 31, 0, 1, 0, 0 }, section[32] = { 7 }, end[8] = { 0 };
		u8 both[10] = { 15, 0, 1, 0, 0, 2, 0, 0, 0, 1 }, pdu[44] = { 0 };

		request(&odev, 230, 19, OMCI_CLASS_SOFTWARE_IMAGE, 1, start, sizeof(start));
		CHECK(!response[8] && response[9] == 31 && !response[10]);
		CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_SOFTWARE_IMAGE, 1, &object) &&
		      !object.data[16]);
		before = transmissions;
		put_unaligned_be16(231, pdu);
		pdu[2] = 20;
		pdu[3] = 0x0a;
		pdu[5] = OMCI_CLASS_SOFTWARE_IMAGE;
		pdu[7] = 1;
		CHECK(!omci_native_receive(&odev, pdu, sizeof(pdu)) && transmissions == before);
		request(&odev, 232, 20, OMCI_CLASS_SOFTWARE_IMAGE, 1, section, sizeof(section));
		CHECK(!response[8] && response[9] == 7);
		request(&odev, 233, 21, OMCI_CLASS_SOFTWARE_IMAGE, 1, end, sizeof(end));
		CHECK(!response[8] && !response[9]);
		before = reboots;
		request(&odev, 234, 22, OMCI_CLASS_SOFTWARE_IMAGE, 1, NULL, 0);
		CHECK(!response[8] && !odev.agent.reboot_work.pending && reboots == before);
		request(&odev, 235, 23, OMCI_CLASS_SOFTWARE_IMAGE, 1, NULL, 0);
		CHECK(!response[8]);
		request(&odev, 236, 15, OMCI_CLASS_ONU_DATA, 0, NULL, 0);
		CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_SOFTWARE_IMAGE, 1, &object) &&
		      object.data[14] == 1 && object.data[15] == 1 && object.data[16] == 1);
		CHECK(!omci_agent_mib_get(&odev, OMCI_CLASS_SOFTWARE_IMAGE, 0, &object) &&
		      !object.data[14] && !object.data[15] && object.data[16] == 1);
		request(&odev, 237, 19, OMCI_CLASS_SOFTWARE_IMAGE, 0xffff, both, sizeof(both));
		CHECK(!response[8] && response[9] == 15 && response[10] == 2 &&
		      response[15] == 1 && !response[16]);
	}
	omci_agent_cleanup(&odev);
	CHECK(!odev.agent.mib.count && !odev.agent.services.count);
	printf("%u native MIB/transaction/rollback/table tests passed\n", checks);
	return 0;
}
