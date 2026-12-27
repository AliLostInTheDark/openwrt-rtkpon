// SPDX-License-Identifier: GPL-2.0-only
/*
 * Forwarding database interface for the RTL960x switch core.
 *
 * The L2 table is a hash table plus a small CAM, keyed by
 * {MAC, CVID} for IVL entries and {MAC, FID} for SVL entries. The hardware
 * hashes the key itself, so adding and deleting an entry is a single
 * MAC-method write (a delete writes the same key back invalid), and a dump
 * walks a port's valid unicast entries with the ADDR_NEXT_UC_PORT method.
 *
 * Filtering databases follow the mv88e6xxx model: standalone ports learn in
 * FID 0, every VLAN-unaware bridge shares FID 1, and DSA FDB operations with
 * VID 0 map to SVL/FID 1 while non-zero VIDs map to IVL/CVID.
 */

#include <linux/bitfield.h>
#include <linux/etherdevice.h>
#include <linux/regmap.h>
#include <linux/soc/realtek/otto_table.h>

#include "rtl960x_l2.h"

#define RTL960X_L2_ENTRY_SIZE			3	/* 32-bit words */
#define RTL960X_L2_AGE_MAX			7

/*
 * MAC address of an L2 unicast entry, in data word 0 and the low half of word
 * 1 with mac_addr[0] in the most significant byte. The position of the other
 * fields depends on the SoC, see struct rtl960x_l2_layout.
 */
#define RTL960X_L2_UC_D0_MAC5_MSK		GENMASK(7, 0)
#define RTL960X_L2_UC_D0_MAC4_MSK		GENMASK(15, 8)
#define RTL960X_L2_UC_D0_MAC3_MSK		GENMASK(23, 16)
#define RTL960X_L2_UC_D0_MAC2_MSK		GENMASK(31, 24)
#define RTL960X_L2_UC_D1_MAC1_MSK		GENMASK(7, 0)
#define RTL960X_L2_UC_D1_MAC0_MSK		GENMASK(15, 8)

/*
 * L2 flush command registers. Writing the control register with a port mode
 * flush starts it for the ports set in the enable register; completion is
 * signalled when BUSY clears.
 */
#define RTL960X_L2_FLUSH_CTRL_BUSY_MSK		BIT(0)
#define RTL960X_L2_FLUSH_CTRL_MODE_MSK		GENMASK(2, 1)
#define   RTL960X_L2_FLUSH_CTRL_MODE_PORT	0
#define RTL960X_L2_FLUSH_CTRL_STATIC_MSK	BIT(3)
#define RTL960X_L2_FLUSH_CTRL_DYNAMIC_MSK	BIT(4)

struct rtl960x_l2_uc_key {
	u8 mac_addr[ETH_ALEN];
	u16 vid;	/* CVID, the key with IVL */
	u8 fid;		/* filtering database, the key with SVL */
	bool ivl;
};

struct rtl960x_l2_uc {
	struct rtl960x_l2_uc_key key;
	u8 port;
	u8 age;

	bool valid;
	bool is_static;
};

static u32 rtl960x_l2_field_get(const u32 *data, struct rtl960x_entry_field field)
{
	unsigned int word = field.lsb / 32;
	u64 val = data[word];

	if (word + 1 < RTL960X_L2_ENTRY_SIZE)
		val |= (u64)data[word + 1] << 32;

	return (val >> (field.lsb % 32)) & GENMASK(field.bits - 1, 0);
}

/* Set a field of a zero-initialized entry */
static void rtl960x_l2_field_set(u32 *data, struct rtl960x_entry_field field,
				 u32 val)
{
	unsigned int word = field.lsb / 32;
	u64 bits = (u64)(val & GENMASK(field.bits - 1, 0)) << (field.lsb % 32);

	data[word] |= lower_32_bits(bits);
	if (word + 1 < RTL960X_L2_ENTRY_SIZE)
		data[word + 1] |= upper_32_bits(bits);
}

static void rtl960x_l2_data_to_uc(const struct rtl960x_l2_layout *l,
				  const u32 *data, struct rtl960x_l2_uc *uc)
{
	uc->key.mac_addr[5] = FIELD_GET(RTL960X_L2_UC_D0_MAC5_MSK, data[0]);
	uc->key.mac_addr[4] = FIELD_GET(RTL960X_L2_UC_D0_MAC4_MSK, data[0]);
	uc->key.mac_addr[3] = FIELD_GET(RTL960X_L2_UC_D0_MAC3_MSK, data[0]);
	uc->key.mac_addr[2] = FIELD_GET(RTL960X_L2_UC_D0_MAC2_MSK, data[0]);
	uc->key.mac_addr[1] = FIELD_GET(RTL960X_L2_UC_D1_MAC1_MSK, data[1]);
	uc->key.mac_addr[0] = FIELD_GET(RTL960X_L2_UC_D1_MAC0_MSK, data[1]);
	uc->key.vid = rtl960x_l2_field_get(data, l->vid);
	uc->key.ivl = rtl960x_l2_field_get(data, l->ivl);
	uc->key.fid = rtl960x_l2_field_get(data, l->fid);

	uc->port = rtl960x_l2_field_get(data, l->port);
	uc->age = rtl960x_l2_field_get(data, l->age);
	uc->valid = rtl960x_l2_field_get(data, l->valid);
	uc->is_static = rtl960x_l2_field_get(data, l->is_static);
}

static void rtl960x_l2_uc_to_data(const struct rtl960x_l2_layout *l,
				  const struct rtl960x_l2_uc *uc, u32 *data)
{
	memset(data, 0, RTL960X_L2_ENTRY_SIZE * sizeof(*data));
	data[0] |= FIELD_PREP(RTL960X_L2_UC_D0_MAC5_MSK, uc->key.mac_addr[5]);
	data[0] |= FIELD_PREP(RTL960X_L2_UC_D0_MAC4_MSK, uc->key.mac_addr[4]);
	data[0] |= FIELD_PREP(RTL960X_L2_UC_D0_MAC3_MSK, uc->key.mac_addr[3]);
	data[0] |= FIELD_PREP(RTL960X_L2_UC_D0_MAC2_MSK, uc->key.mac_addr[2]);
	data[1] |= FIELD_PREP(RTL960X_L2_UC_D1_MAC1_MSK, uc->key.mac_addr[1]);
	data[1] |= FIELD_PREP(RTL960X_L2_UC_D1_MAC0_MSK, uc->key.mac_addr[0]);
	rtl960x_l2_field_set(data, l->vid, uc->key.vid);
	rtl960x_l2_field_set(data, l->ivl, uc->key.ivl);
	rtl960x_l2_field_set(data, l->fid, uc->key.fid);

	rtl960x_l2_field_set(data, l->port, uc->port);
	rtl960x_l2_field_set(data, l->age, uc->age);
	rtl960x_l2_field_set(data, l->valid, uc->valid);
	rtl960x_l2_field_set(data, l->is_static, uc->is_static);
}

/* DSA VID 0 is the VLAN-unaware database, shared by all bridges as FID 1. */
static void rtl960x_l2_uc_key_set(struct rtl960x_l2_uc_key *key,
				  const unsigned char mac_addr[static ETH_ALEN],
				  u16 vid)
{
	ether_addr_copy(key->mac_addr, mac_addr);
	key->ivl = !!vid;
	key->vid = vid;
	key->fid = vid ? 0 : 1;
}

/* An FDB entry as DSA sees it */
struct rtl960x_fdb_entry {
	u8 mac_addr[ETH_ALEN];
	u16 vid;
	bool is_static;
};

/**
 * rtl960x_l2_get_next_uc() - get the next unicast L2 entry of a port
 * @priv: driver context
 * @addr: as input, the table address to start the walk from;
 *        as output, the address of the found entry
 * @port: restrict the walk to entries learned on or installed for this port
 * @entry: the found entry
 *
 * Reads the next valid unicast entry of @port at or after @addr. Once the
 * walk reaches the end of the table the hardware wraps around to the first
 * entry, so the output @addr is then lower than the input; callers must
 * detect that to terminate.
 *
 * Context: Can sleep.
 * Return: 0 on success, %-ENOENT if the table holds no unicast entry for
 * @port, or a negative error code on failure.
 */
static int rtl960x_l2_get_next_uc(struct rtl960x_dsa *priv, int *addr, int port,
				  struct rtl960x_fdb_entry *entry)
{
	u32 data[RTL960X_L2_ENTRY_SIZE] = { 0 };
	struct rtl960x_l2_uc uc;
	int ret;

	ret = otto_table_l2_read(priv->soc->l2_table, *addr, &data, port,
				 OTTO_TABLE_L2_METHOD_ADDR_NEXT_UC_PORT);
	if (ret < 0)
		return ret;

	*addr = ret;
	rtl960x_l2_data_to_uc(&priv->soc->l2, data, &uc);

	ether_addr_copy(entry->mac_addr, uc.key.mac_addr);
	/*
	 * A hardware-learned SVL entry still records the CVID the frame was
	 * classified to, but its key is {MAC, FID}: report it in DSA's
	 * VLAN-unaware database, VID 0.
	 */
	entry->vid = uc.key.ivl ? uc.key.vid : 0;
	entry->is_static = uc.is_static;

	return 0;
}

/**
 * rtl960x_l2_add_uc() - add a static unicast entry
 * @priv: driver context
 * @port: destination port
 * @mac_addr: MAC address
 * @vid: DSA VID; 0 selects the VLAN-unaware database
 *
 * Context: Can sleep.
 * Return: 0 on success, %-ENOSPC if the table has no slot for the key, or a
 * negative error code on failure.
 */
static int rtl960x_l2_add_uc(struct rtl960x_dsa *priv, int port,
			     const unsigned char mac_addr[static ETH_ALEN],
			     u16 vid)
{
	u32 data[RTL960X_L2_ENTRY_SIZE];
	struct rtl960x_l2_uc uc = { 0 };
	int ret;

	rtl960x_l2_uc_key_set(&uc.key, mac_addr, vid);
	uc.port = port;
	/*
	 * Entries programmed by DSA (including those learned by the software
	 * bridge and installed through assisted learning) must be static: the
	 * NOT_SALEARN bit stops the hardware from moving them, and the age is
	 * kept at its maximum so the ageing timer never drops them.
	 */
	uc.is_static = true;
	uc.age = RTL960X_L2_AGE_MAX;
	uc.valid = true;
	rtl960x_l2_uc_to_data(&priv->soc->l2, &uc, data);

	ret = otto_table_l2_write(priv->soc->l2_table, 0, &data, 0,
				  OTTO_TABLE_L2_METHOD_MAC);

	return ret < 0 ? ret : 0;
}

/**
 * rtl960x_l2_del_uc() - delete a unicast entry
 * @priv: driver context
 * @mac_addr: MAC address
 * @vid: DSA VID; 0 selects the VLAN-unaware database
 *
 * A missing entry is not an error.
 *
 * Context: Can sleep.
 * Return: 0 on success, or a negative error code on failure.
 */
static int rtl960x_l2_del_uc(struct rtl960x_dsa *priv,
			     const unsigned char mac_addr[static ETH_ALEN],
			     u16 vid)
{
	u32 data[RTL960X_L2_ENTRY_SIZE];
	struct rtl960x_l2_uc uc = { 0 };
	int ret;

	rtl960x_l2_uc_key_set(&uc.key, mac_addr, vid);
	/*
	 * Unlike rtl8365mb, where age 0 deletes the entry, this table has a
	 * valid bit: writing the key back with it clear frees the slot.
	 */
	uc.valid = false;
	uc.age = 0;
	rtl960x_l2_uc_to_data(&priv->soc->l2, &uc, data);

	ret = otto_table_l2_write(priv->soc->l2_table, 0, &data, 0,
				  OTTO_TABLE_L2_METHOD_MAC);
	/* A write that hits no slot has nothing to delete */
	if (ret == -ENOSPC) {
		dev_dbg(priv->dev, "%s: %pM vid=%d missing\n", __func__,
			mac_addr, vid);
		return 0;
	}

	return ret < 0 ? ret : 0;
}

/**
 * rtl960x_l2_flush() - flush the dynamic entries of a port
 * @priv: driver context
 * @port: port whose learned entries are dropped
 *
 * Context: Can sleep. Takes and releases &priv->l2_lock.
 * Return: 0 on success, or a negative error code on failure.
 */
int rtl960x_l2_flush(struct rtl960x_dsa *priv, int port)
{
	const struct rtl960x_regs *regs = &priv->soc->regs;
	u32 val;
	int ret;

	mutex_lock(&priv->l2_lock);

	ret = regmap_write(priv->map, regs->l2_flush_ctrl,
			   FIELD_PREP(RTL960X_L2_FLUSH_CTRL_MODE_MSK,
				      RTL960X_L2_FLUSH_CTRL_MODE_PORT) |
			   FIELD_PREP(RTL960X_L2_FLUSH_CTRL_DYNAMIC_MSK, 1));
	if (ret)
		goto out;

	ret = regmap_write(priv->map, regs->l2_flush_en, BIT(port));
	if (ret)
		goto out;

	ret = regmap_read_poll_timeout(priv->map, regs->l2_flush_ctrl, val,
				       !FIELD_GET(RTL960X_L2_FLUSH_CTRL_BUSY_MSK, val),
				       10, 100000);

out:
	mutex_unlock(&priv->l2_lock);

	return ret;
}

/**
 * rtl960x_port_fdb_add() - add a static FDB entry to a port database
 * @ds: DSA switch instance
 * @port: port index
 * @addr: MAC address
 * @vid: VLAN ID, 0 for the VLAN-unaware database
 * @db: database the entry belongs to
 *
 * Context: Can sleep. Takes and releases &priv->l2_lock.
 * Return: 0 on success, or a negative error code on failure.
 */
int rtl960x_port_fdb_add(struct dsa_switch *ds, int port,
			 const unsigned char *addr, u16 vid,
			 const struct dsa_db db)
{
	struct rtl960x_dsa *priv = ds->priv;
	int ret;

	if (is_multicast_ether_addr(addr))
		return -EOPNOTSUPP;

	if (db.type != DSA_DB_PORT && db.type != DSA_DB_BRIDGE)
		return -EOPNOTSUPP;

	dev_dbg(priv->dev, "%s: port:%d addr:%pM vid:%d dbtype:%d\n",
		__func__, port, addr, vid, db.type);

	mutex_lock(&priv->l2_lock);
	ret = rtl960x_l2_add_uc(priv, port, addr, vid);
	mutex_unlock(&priv->l2_lock);

	if (ret)
		dev_err(priv->dev, "failed to add FDB entry: %pe\n",
			ERR_PTR(ret));

	return ret;
}

/**
 * rtl960x_port_fdb_del() - delete a static FDB entry from a port database
 * @ds: DSA switch instance
 * @port: port index
 * @addr: MAC address
 * @vid: VLAN ID, 0 for the VLAN-unaware database
 * @db: database the entry belongs to
 *
 * Context: Can sleep. Takes and releases &priv->l2_lock.
 * Return: 0 on success, or a negative error code on failure.
 */
int rtl960x_port_fdb_del(struct dsa_switch *ds, int port,
			 const unsigned char *addr, u16 vid,
			 const struct dsa_db db)
{
	struct rtl960x_dsa *priv = ds->priv;
	int ret;

	if (is_multicast_ether_addr(addr))
		return -EOPNOTSUPP;

	if (db.type != DSA_DB_PORT && db.type != DSA_DB_BRIDGE)
		return -EOPNOTSUPP;

	dev_dbg(priv->dev, "%s: port:%d addr:%pM vid:%d dbtype:%d\n",
		__func__, port, addr, vid, db.type);

	mutex_lock(&priv->l2_lock);
	ret = rtl960x_l2_del_uc(priv, addr, vid);
	mutex_unlock(&priv->l2_lock);

	if (ret)
		dev_err(priv->dev, "failed to delete FDB entry: %pe\n",
			ERR_PTR(ret));

	return ret;
}

/**
 * rtl960x_port_fdb_dump() - iterate over the FDB entries of a port
 * @ds: DSA switch instance
 * @port: port index
 * @cb: callback invoked for each entry
 * @data: opaque pointer passed to @cb
 *
 * Context: Can sleep. Takes and releases &priv->l2_lock for the whole walk.
 * Return: 0 on success, or a negative error code on failure.
 */
int rtl960x_port_fdb_dump(struct dsa_switch *ds, int port,
			  dsa_fdb_dump_cb_t *cb, void *data)
{
	struct rtl960x_fdb_entry entry = { 0 };
	struct rtl960x_dsa *priv = ds->priv;
	int start_addr, addr = 0;
	int ret = 0;

	mutex_lock(&priv->l2_lock);
	while (true) {
		start_addr = addr;

		ret = rtl960x_l2_get_next_uc(priv, &addr, port, &entry);
		dev_dbg(priv->dev, "%s addr:%d mac:%pM vid:%d static:%d ret:%d\n",
			__func__, addr, entry.mac_addr, entry.vid,
			entry.is_static, ret);

		if (ret == -ENOENT) {
			/* No entry for this port at all. */
			ret = 0;
			break;
		}

		if (ret)
			break;

		/*
		 * The walk wraps back to the first entry once it passes the
		 * end of the table; stop as soon as the address goes backwards.
		 */
		if (addr < start_addr)
			break;

		ret = cb(entry.mac_addr, entry.vid, entry.is_static, data);
		if (ret)
			break;

		addr++;
		if (addr >= otto_table_rows(priv->soc->l2_table))
			break;
	}
	mutex_unlock(&priv->l2_lock);

	return ret;
}

/*
 * Add a port to a multicast group, or remove it.
 *
 * The switch forwards IGMP and MLD reports like the data of the group, so the
 * CPU port and the PON port are members of every group. Without them, the
 * bridge and the multicast router would miss the reports of further members.
 */
static int rtl960x_l2_set_member(struct rtl960x_dsa *priv, int port,
				 const struct switchdev_obj_port_mdb *mdb,
				 bool join)
{
	u32 always = dsa_cpu_ports(priv->ds) | BIT(priv->soc->pon_port);
	const struct rtl960x_l2_layout *l = &priv->soc->l2;
	u32 data[RTL960X_L2_ENTRY_SIZE];
	struct rtl960x_l2_uc entry = {
		/* Unlike in a unicast entry, the FID is in the VID field */
		.key.vid = mdb->vid ?: RTL960X_FID_BRIDGED,
		.key.ivl = !!mdb->vid,
	};
	u32 member = 0;
	int ret;

	ether_addr_copy(entry.key.mac_addr, mdb->addr);
	rtl960x_l2_uc_to_data(l, &entry, data);
	ret = otto_table_l2_read(priv->soc->l2_table, 0, &data, 0,
				 OTTO_TABLE_L2_METHOD_MAC);
	if (ret >= 0)
		member = rtl960x_l2_field_get(data, l->member);
	else if (ret != -ENOENT)
		return ret;
	else if (!join)
		return 0;

	if (join)
		member |= BIT(port) | always;
	else
		member &= ~BIT(port) | always;

	if (join || member & ~always) {
		entry.is_static = true;
		entry.valid = true;
	}
	rtl960x_l2_uc_to_data(l, &entry, data);
	if (entry.valid) {
		rtl960x_l2_field_set(data, l->member, member);
		rtl960x_l2_field_set(data, l->member_cpu_ext, 1);
	}

	ret = otto_table_l2_write(priv->soc->l2_table, 0, &data, 0,
				  OTTO_TABLE_L2_METHOD_MAC);

	return ret < 0 ? ret : 0;
}

/**
 * rtl960x_port_mdb_add() - add a port to a multicast group
 * @ds: DSA switch instance
 * @port: port index
 * @mdb: address and VLAN ID of the group
 * @db: database the entry belongs to
 *
 * Context: Can sleep. Takes and releases &priv->l2_lock.
 * Return: 0 on success, or a negative error code on failure.
 */
int rtl960x_port_mdb_add(struct dsa_switch *ds, int port,
			 const struct switchdev_obj_port_mdb *mdb,
			 const struct dsa_db db)
{
	struct rtl960x_dsa *priv = ds->priv;

	if (!priv->soc->l2.member.bits)
		return -EOPNOTSUPP;

	guard(mutex)(&priv->l2_lock);

	return rtl960x_l2_set_member(priv, port, mdb, true);
}

/**
 * rtl960x_port_mdb_del() - remove a port from a multicast group
 * @ds: DSA switch instance
 * @port: port index
 * @mdb: address and VLAN ID of the group
 * @db: database the entry belongs to
 *
 * Context: Can sleep. Takes and releases &priv->l2_lock.
 * Return: 0 on success, or a negative error code on failure.
 */
int rtl960x_port_mdb_del(struct dsa_switch *ds, int port,
			 const struct switchdev_obj_port_mdb *mdb,
			 const struct dsa_db db)
{
	struct rtl960x_dsa *priv = ds->priv;

	if (!priv->soc->l2.member.bits)
		return -EOPNOTSUPP;

	guard(mutex)(&priv->l2_lock);

	return rtl960x_l2_set_member(priv, port, mdb, false);
}
