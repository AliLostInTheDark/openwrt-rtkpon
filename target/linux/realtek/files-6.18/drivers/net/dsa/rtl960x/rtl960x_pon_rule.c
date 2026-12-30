// SPDX-License-Identifier: GPL-2.0-only
/*
 * VLAN services of the GEM ports, and settings of the UNIs
 *
 * The classifier of the switch gives an upstream frame the stream ID of its
 * GEM port, and the tag the OLT expects. The first row that matches a frame
 * wins, and a frame that matches none is not sent to the PON. Downstream, the
 * switch forwards the frames like those of any other port, and a row is only
 * needed to change the tag.
 *
 * The classifier compares the tag a frame arrives with. The untagged frames of
 * a port that has a PVID need rows of their own to get to the GEM port of this
 * VLAN. The VLAN table of the switch adds and removes the tag.
 */

#include <linux/bitfield.h>
#include <linux/if_ether.h>
#include <linux/if_vlan.h>
#include <linux/soc/realtek/otto_table.h>

#include "rtl960x_pon.h"
#include "rtl960x_vlan.h"

#define SW_L2_CFG			0x17000
#define   SW_L2_CFG_AGEING		GENMASK(20, 0)	/* 100 ms */
#define   SW_L2_CFG_AGEING_DEFAULT	3000

/* Rows from 32 to 127 compare the fields below, the others may not */
#define CF_FIRST_ROW			32
#define CF_TABLE_ROWS			256

/* One bit for each row selects which of the two templates it uses */
#define SW_CF_TEMPLATE_SEL(row)		(0x16010 + (row) / 32 * 4)
#define SW_CF_TEMPLATE(x)		(0x16030 + (x) * 4)
#define   SW_CF_TEMPLATE_STAG		0x55	/* VID and PCP of the S-tag */

#define SW_CF_ACTION_EN(row)		(0x16038 + (row) * 4)
#define   SW_CF_ACTION_EN_ALL		GENMASK(5, 0)
#define   SW_CF_ACTION_EN_STREAM	BIT(5)

#define SW_SVLAN_UPLINK			0x230c4
#define SW_SVLAN_TPID			0x230cc
#define   SW_SVLAN_TPID_FIRST		GENMASK(15, 0)

/* First word of a rule, and of its mask */
#define CF_MATCH_DS			BIT(31)
#define CF_MATCH_VID			GENMASK(22, 11)
#define CF_MATCH_PCP			GENMASK(10, 8)
#define CF_MATCH_STAG			BIT(4)
#define CF_MATCH_CTAG			BIT(3)
#define CF_MATCH_PORT			GENMASK(2, 0)
/* Second word of a rule */
#define CF_RULE_VALID			BIT(16)

/* First word of an upstream action */
#define CF_ACTION_STREAM		GENMASK(30, 24)
#define CF_ACTION_STREAM_EN		BIT(23)
#define CF_ACTION_US_SVID_SRC		GENMASK(22, 21)
#define CF_ACTION_SPCP_SRC		GENMASK(20, 18)
#define CF_ACTION_SPCP			GENMASK(17, 15)
#define CF_ACTION_SVID			GENMASK(14, 3)
#define CF_ACTION_STAG			GENMASK(2, 0)
#define   CF_ACTION_STAG_SET		1	/* add or replace */
#define   CF_ACTION_STAG_REMOVE		3
/* Second word of an action */
#define CF_ACTION_PCP_SRC		GENMASK(23, 21)
#define CF_ACTION_VID_SRC		GENMASK(20, 18)
#define   CF_ACTION_SRC_VALUE		1
#define   CF_ACTION_SRC_FRAME		2
#define CF_ACTION_PCP			GENMASK(17, 15)
#define CF_ACTION_VID			GENMASK(14, 3)
#define CF_ACTION_CTAG			GENMASK(2, 1)
#define   CF_ACTION_CTAG_SET		1	/* add or replace */
#define   CF_ACTION_CTAG_REMOVE		2
#define   CF_ACTION_CTAG_KEEP		3

/* Untagged and priority-tagged upstream frames, and the downstream frames */
#define MAX_ROWS_PER_RULE		3

/* For the rows of one port, which come before those of the OLT */
#define PORT_PRIORITY			BIT(15)
#define MAX_PORT_ROWS			(3 * RTL9601D_PORT_PON)

/*
 * Select the tag whose VID a row compares. The switch knows an S-tag by its TPID
 * and only on the ports of the provider network.
 */
static int rtl960x_pon_select_tag(struct rtl960x_pon *pon, unsigned int idx,
				  bool stag)
{
	int ret;

	if (stag) {
		ret = regmap_write(pon->swcore, SW_CF_TEMPLATE(1),
				   SW_CF_TEMPLATE_STAG);
		if (!ret)
			ret = regmap_update_bits(pon->swcore, SW_SVLAN_TPID,
						 SW_SVLAN_TPID_FIRST,
						 ETH_P_8021AD);
		if (!ret)
			ret = regmap_set_bits(pon->swcore, SW_SVLAN_UPLINK,
					      BIT(RTL9601D_PORT_PON));
		if (ret)
			return ret;
	}

	return regmap_assign_bits(pon->swcore, SW_CF_TEMPLATE_SEL(idx),
				  BIT(idx % 32), stag);
}

/*
 * Tell if the PVID of a LAN port makes a downstream row useless.
 *
 * An OLT can offer a service both on its own VLAN and, by translation, on
 * another one. Both use the same VLAN on the PON, so a downstream frame does not
 * tell which of the two the subscriber uses. The classifier comes before the VLAN
 * table and changes the tag in either case.
 *
 * A LAN port whose PVID is the VLAN of the PON shows that the subscriber uses it
 * without the translation. The VLAN table then finds the port by this VLAN and
 * removes the tag, for which the tag has to stay as it is.
 */
static bool rtl960x_pon_row_is_unused(struct rtl960x_pon *pon,
				      const struct rtl960x_pon_row *row)
{
	u16 vid = FIELD_GET(CF_MATCH_VID, row->match);
	int port;

	if (!pon->ds || !(row->match & CF_MATCH_DS) ||
	    !(row->match & CF_MATCH_CTAG))
		return false;

	for (port = 0; port < RTL9601D_PORT_PON; port++)
		if (rtl960x_vlan_get_pvid(pon->ds, port) == vid)
			return true;

	return false;
}

/*
 * Write a row of the software table to the classifier, or clear it if the
 * software table has no such row.
 */
static int rtl960x_pon_write_row(struct rtl960x_pon *pon, unsigned int i)
{
	const struct rtl960x_pon_row *row = &pon->rows[i];
	unsigned int idx = CF_FIRST_ROW + i;
	u32 action[3] = {}, mask[2] = {}, rule[2] = {};
	int flow, ret;

	/* A row that is being changed must not match */
	ret = otto_table_write(RTL9601D_TBL_CF_RULE, idx, &rule);
	if (ret || i >= pon->num_rows || rtl960x_pon_row_is_unused(pon, row))
		return ret;

	if (!(row->match & CF_MATCH_DS)) {
		/* The GEM port may come later */
		flow = rtl960x_pon_find_flow(pon, row->gem_port);
		if (flow < 0)
			return 0;
		action[0] = FIELD_PREP(CF_ACTION_STREAM, flow) |
			    CF_ACTION_STREAM_EN;
	}
	action[0] |= row->stag;
	action[1] = row->action;
	mask[0] = row->care & ~row->match;
	rule[0] = row->match;
	rule[1] = CF_RULE_VALID;

	ret = rtl960x_pon_select_tag(pon, idx, row->match & CF_MATCH_STAG);
	/* The VLAN table decides about the tag, unless the row changes it */
	if (!ret)
		ret = regmap_write(pon->swcore, SW_CF_ACTION_EN(idx),
				   row->action ? SW_CF_ACTION_EN_ALL :
						 SW_CF_ACTION_EN_STREAM);
	if (!ret)
		ret = otto_table_write(RTL9601D_TBL_CF_MASK, idx, &mask);
	if (!ret)
		ret = otto_table_write(RTL9601D_TBL_CF_ACTION, idx, &action);
	if (!ret)
		ret = otto_table_write(RTL9601D_TBL_CF_RULE, idx, &rule);

	return ret;
}

/*
 * A frame has to find its stations whichever tag it has at the time, so the
 * VLANs of a service that changes the tag share the addresses of the bridge.
 */
static int rtl960x_pon_share_vid(struct rtl960x_pon *pon, u16 vid)
{
	bool shared = false;
	unsigned int i;

	if (!vid || !pon->ds)
		return 0;

	for (i = 0; i < pon->num_rows; i++)
		shared |= pon->rows[i].shared_vid == vid;

	return rtl960x_vlan_set_shared(pon->ds, vid, shared);
}

/*
 * Update the shared VLANs after a rule was added or removed. Only a rule that
 * changes the VLAN needs them.
 */
static int rtl960x_pon_share_rule(struct rtl960x_pon *pon,
				  const struct xpon_rule *rule)
{
	int ret;

	if (!rule->action.push_outer)
		return 0;

	ret = rtl960x_pon_share_vid(pon, rule->action.new_outer_vid);
	if (!ret && rule->action.push_inner)
		ret = rtl960x_pon_share_vid(pon, rule->action.new_inner_vid);
	if (ret || rule->match.outer_vid == 0xffff)
		return ret;

	return rtl960x_pon_share_vid(pon, rule->match.outer_vid);
}

/* No TPID stands for the usual one. */
static bool rtl960x_pon_is_8021q(__be16 tpid)
{
	return !tpid || tpid == htons(ETH_P_8021Q);
}

/* Action that adds a tag or replaces the one that is there. */
static u32 rtl960x_pon_set_tag(u16 vid, u8 pcp)
{
	bool keep = pcp == XPON_RULE_PCP_KEEP;

	return FIELD_PREP(CF_ACTION_CTAG, CF_ACTION_CTAG_SET) |
	       FIELD_PREP(CF_ACTION_VID_SRC, CF_ACTION_SRC_VALUE) |
	       FIELD_PREP(CF_ACTION_VID, vid) |
	       FIELD_PREP(CF_ACTION_PCP_SRC, keep ? CF_ACTION_SRC_FRAME :
						    CF_ACTION_SRC_VALUE) |
	       FIELD_PREP(CF_ACTION_PCP, keep ? 0 : pcp);
}

/* Action that adds an S-tag. It cannot take the priority of another tag. */
static u32 rtl960x_pon_set_stag(u16 vid, u8 pcp)
{
	return FIELD_PREP(CF_ACTION_STAG, CF_ACTION_STAG_SET) |
	       FIELD_PREP(CF_ACTION_US_SVID_SRC, CF_ACTION_SRC_VALUE) |
	       FIELD_PREP(CF_ACTION_SVID, vid) |
	       FIELD_PREP(CF_ACTION_SPCP_SRC, CF_ACTION_SRC_VALUE) |
	       FIELD_PREP(CF_ACTION_SPCP, pcp);
}

/**
 * struct rtl960x_pon_tag - tag that a rule adds or replaces
 * @set: the rule has such a tag
 */
struct rtl960x_pon_tag {
	bool set;
	__be16 tpid;
	u16 vid;
	u8 pcp;
};

/* Sort the tags that a rule adds by their kind. The S-tag is the outer one. */
static void rtl960x_pon_get_tags(const struct xpon_vlan_action *action,
				 struct rtl960x_pon_tag *stag,
				 struct rtl960x_pon_tag *ctag)
{
	const struct rtl960x_pon_tag outer = {
		.set = action->push_outer,
		.tpid = action->new_outer_tpid,
		.vid = action->new_outer_vid,
		.pcp = action->new_outer_pcp,
	};
	const struct rtl960x_pon_tag inner = {
		.set = action->push_inner,
		.tpid = action->new_inner_tpid,
		.vid = action->new_inner_vid,
		.pcp = action->new_inner_pcp,
	};

	if (outer.set && outer.tpid == htons(ETH_P_8021AD)) {
		*stag = outer;
		*ctag = inner;
	} else {
		*stag = (struct rtl960x_pon_tag) {};
		*ctag = outer;
	}
}

static bool rtl960x_pon_tag_is_supported(const struct rtl960x_pon_tag *tag)
{
	return !tag->set || (tag->vid && tag->vid < RTL960X_BRIDGE_VID_MIN &&
			     (tag->pcp <= 7 || tag->pcp == XPON_RULE_PCP_KEEP));
}

/*
 * The classifier compares one 802.1Q tag. It can change this tag, and add an
 * 802.1ad tag before it. The match and the action of a rule describe the
 * upstream frame, also if the rule is a downstream one.
 */
static bool rtl960x_pon_rule_is_supported(const struct xpon_rule *rule)
{
	const struct xpon_vlan_match *match = &rule->match;
	const struct xpon_vlan_action *action = &rule->action;
	bool untagged = match->tag_count == 0;
	struct rtl960x_pon_tag stag, ctag;

	if ((match->tag_count > 1 && match->tag_count != 0xff) ||
	    !rtl960x_pon_is_8021q(match->outer_tpid) ||
	    match->inner_tpid || match->inner_vid != 0xffff ||
	    match->inner_pcp != 0xff || match->ethertype)
		return false;

	if (untagged && (match->outer_vid != 0xffff || match->outer_pcp != 0xff))
		return false;

	rtl960x_pon_get_tags(action, &stag, &ctag);
	if (action->drop || (action->push_inner && !stag.set))
		return false;

	if (!ctag.set)
		return !action->pop_tags && rtl960x_pon_tag_is_supported(&stag);

	/* Undoing a new VLAN ID takes the old one */
	if (action->pop_tags != !untagged ||
	    (!untagged && match->outer_vid >= RTL960X_BRIDGE_VID_MIN))
		return false;

	return rtl960x_pon_is_8021q(ctag.tpid) &&
	       rtl960x_pon_tag_is_supported(&ctag) &&
	       rtl960x_pon_tag_is_supported(&stag);
}

/*
 * Return the switch port of a UNI. A UNI without a port of this switch, such as
 * the VEIP, is an error for the callers.
 */
static int rtl960x_pon_uni_port(struct rtl960x_pon *pon, u16 uni_id)
{
	struct net_device *netdev = xpon_uni_get_netdev(pon->xpon, uni_id);
	int port = -ENODEV;

	if (!netdev)
		return port;

	if (dsa_user_dev_check(netdev))
		port = dsa_port_from_netdev(netdev)->index;
	dev_put(netdev);

	return port;
}

/*
 * Make the rows for untagged frames. A frame with a priority tag, which is a
 * tag with VLAN 0, has no VLAN either.
 */
static unsigned int rtl960x_pon_untagged_rows(const struct rtl960x_pon_row *row,
					      struct rtl960x_pon_row *rows)
{
	rows[0] = *row;
	rows[0].care |= CF_MATCH_STAG | CF_MATCH_CTAG;

	rows[1] = *row;
	rows[1].care |= CF_MATCH_CTAG | CF_MATCH_VID;
	rows[1].match |= CF_MATCH_CTAG;

	return 2;
}

/*
 * Translate a rule of the core to rows of the classifier. Upstream, the row
 * selects the GEM port and changes the tag. Downstream, it undoes this change.
 *
 * Returns the number of rows, 0 if the switch forwards these frames right
 * without one, or a negative error code. The core keeps a refused rule and
 * reports it.
 */
static int rtl960x_pon_rule_to_rows(struct rtl960x_pon *pon,
				    const struct xpon_rule *rule,
				    struct rtl960x_pon_row *rows)
{
	const struct xpon_vlan_match *match = &rule->match;
	bool untagged = match->tag_count == 0;
	struct rtl960x_pon_tag stag, ctag;
	struct rtl960x_pon_row row = {
		.rule_id = rule->id,
		.priority = rule->priority,
		.gem_port = rule->wire_id,
		.queue = rule->queue,
		.care = CF_MATCH_DS,
	};
	unsigned int n = 0;
	u8 pcp;
	int port;

	if (!rtl960x_pon_rule_is_supported(rule))
		return -EOPNOTSUPP;

	rtl960x_pon_get_tags(&rule->action, &stag, &ctag);

	if ((rule->dir & XPON_UAPI_RULE_DOWNSTREAM) && (stag.set || ctag.set)) {
		u32 flag = stag.set ? CF_MATCH_STAG : CF_MATCH_CTAG;
		u16 vid = stag.set ? stag.vid : ctag.vid;

		if (rule->ds_mode != XPON_UAPI_DS_INVERSE)
			return -EOPNOTSUPP;

		rows[n] = row;
		rows[n].care |= flag | CF_MATCH_VID;
		rows[n].match = CF_MATCH_DS | flag |
				FIELD_PREP(CF_MATCH_VID, vid);
		if (stag.set)
			rows[n].stag = FIELD_PREP(CF_ACTION_STAG,
						  CF_ACTION_STAG_REMOVE);
		if (!ctag.set)
			rows[n].action = FIELD_PREP(CF_ACTION_CTAG,
						    CF_ACTION_CTAG_KEEP);
		else if (untagged)
			rows[n].action = FIELD_PREP(CF_ACTION_CTAG,
						    CF_ACTION_CTAG_REMOVE);
		else
			rows[n].action = rtl960x_pon_set_tag(match->outer_vid,
							     XPON_RULE_PCP_KEEP);
		rows[n].shared_vid = vid;
		n++;
	}

	if (!(rule->dir & XPON_UAPI_RULE_UPSTREAM))
		return n;

	if (rule->uni_id) {
		port = rtl960x_pon_uni_port(pon, rule->uni_id);
		if (port < 0)
			return port;
		row.care |= CF_MATCH_PORT;
		row.match |= FIELD_PREP(CF_MATCH_PORT, port);
	}

	if (ctag.set) {
		pcp = ctag.pcp;
		if (untagged && pcp == XPON_RULE_PCP_KEEP)
			pcp = 0;
		row.action = rtl960x_pon_set_tag(ctag.vid, pcp);
	}
	if (stag.set) {
		pcp = stag.pcp;
		if (pcp == XPON_RULE_PCP_KEEP)
			pcp = match->outer_pcp <= 7 ? match->outer_pcp : 0;
		row.stag = rtl960x_pon_set_stag(stag.vid, pcp);
		if (!ctag.set)
			row.action = FIELD_PREP(CF_ACTION_CTAG,
						CF_ACTION_CTAG_KEEP);
	}

	if (untagged)
		return n + rtl960x_pon_untagged_rows(&row, &rows[n]);

	if (match->tag_count == 1) {
		row.care |= CF_MATCH_STAG | CF_MATCH_CTAG;
		row.match |= CF_MATCH_CTAG;
	}
	if (match->outer_vid != 0xffff) {
		row.care |= CF_MATCH_CTAG | CF_MATCH_VID;
		row.match |= CF_MATCH_CTAG |
			     FIELD_PREP(CF_MATCH_VID, match->outer_vid);
		if (rule->action.push_outer)
			row.shared_vid = match->outer_vid;
	}
	if (match->outer_pcp != 0xff) {
		row.care |= CF_MATCH_CTAG | CF_MATCH_PCP;
		row.match |= CF_MATCH_CTAG |
			     FIELD_PREP(CF_MATCH_PCP, match->outer_pcp);
	}
	rows[n++] = row;

	return n;
}

/* Remove all rows that @match selects and close the gaps. */
static int rtl960x_pon_remove_rows(struct rtl960x_pon *pon,
				   bool (*match)(const struct rtl960x_pon_row *row,
						 u32 rule_id),
				   u32 rule_id)
{
	unsigned int i, old = pon->num_rows, first = old, n = 0;
	int err, ret = 0;

	for (i = 0; i < old; i++) {
		if (match(&pon->rows[i], rule_id))
			first = min(first, i);
		else
			pon->rows[n++] = pon->rows[i];
	}
	pon->num_rows = n;

	/* From the first row on, so that a row is copied before it goes away */
	for (i = first; i < old; i++) {
		err = rtl960x_pon_write_row(pon, i);
		ret = ret ?: err;
	}

	return ret;
}

static bool rtl960x_pon_row_has_rule(const struct rtl960x_pon_row *row,
				     u32 rule_id)
{
	return row->rule_id == rule_id;
}

static bool rtl960x_pon_row_is_port_row(const struct rtl960x_pon_row *row,
					u32 rule_id)
{
	return row->port_row;
}

/*
 * Insert the rows of a rule behind those with the same or a higher priority.
 * The first match wins, so the order in the table is the priority.
 */
static int rtl960x_pon_insert_rows(struct rtl960x_pon *pon,
				   const struct rtl960x_pon_row *rows,
				   unsigned int n)
{
	unsigned int i, pos;
	int ret;

	if (pon->num_rows + n > RTL960X_PON_NUM_ROWS)
		return -ENOSPC;

	for (pos = 0; pos < pon->num_rows; pos++)
		if (pon->rows[pos].priority < rows->priority)
			break;

	memmove(&pon->rows[pos + n], &pon->rows[pos],
		(pon->num_rows - pos) * sizeof(*rows));
	memcpy(&pon->rows[pos], rows, n * sizeof(*rows));
	pon->num_rows += n;

	/* From the last row on, for the same reason */
	for (i = pon->num_rows; i-- > pos; ) {
		ret = rtl960x_pon_write_row(pon, i);
		if (ret)
			return ret;
	}

	return 0;
}

/*
 * Rows for the settings of a port that a rule of the OLT does not know:
 *
 * - The PVID, if it is the VLAN of @row. The switch gives priority 0 to
 *   untagged frames, so a row for another priority does not apply to them.
 * - The 802.1p priority the user wants for the frames of this port. It needs a
 *   VLAN tag, and the VID is only known if the row compares or sets it. The
 *   port gets a copy of the other rows as well, which keeps their order.
 */
static unsigned int rtl960x_pon_port_rows(struct rtl960x_pon *pon,
					  const struct rtl960x_pon_row *row,
					  int port,
					  struct rtl960x_pon_row *rows)
{
	u16 vid = FIELD_GET(CF_MATCH_VID, row->match);
	u8 pcp = pon->port_pcp[port];
	struct rtl960x_pon_row new = *row;
	unsigned int n = 0;

	new.priority |= PORT_PRIORITY;
	new.care |= CF_MATCH_PORT;
	new.match &= ~CF_MATCH_PORT;
	new.match |= FIELD_PREP(CF_MATCH_PORT, port);
	new.shared_vid = 0;
	new.port_row = true;

	if ((row->match & CF_MATCH_DS) ||
	    ((row->match ^ new.match) & row->care & CF_MATCH_PORT))
		return 0;

	if (vid && !row->action && !(row->match & CF_MATCH_PCP) &&
	    rtl960x_vlan_get_pvid(pon->ds, port) == vid) {
		struct rtl960x_pon_row untagged = new;

		untagged.care = CF_MATCH_DS | CF_MATCH_PORT;
		untagged.match &= CF_MATCH_PORT;
		if (pcp != XPON_RULE_PCP_KEEP)
			untagged.action = rtl960x_pon_set_tag(vid, pcp);
		n += rtl960x_pon_untagged_rows(&untagged, rows);
	}

	if (row->action)
		vid = FIELD_GET(CF_ACTION_VID, row->action);
	if (pcp != XPON_RULE_PCP_KEEP) {
		if (vid)
			new.action = rtl960x_pon_set_tag(vid, pcp);
		rows[n++] = new;
	}

	return n;
}

/*
 * Insert the rows that the settings of the LAN ports need in addition to @row.
 */
static int rtl960x_pon_insert_port_rows(struct rtl960x_pon *pon,
					const struct rtl960x_pon_row *row)
{
	struct rtl960x_pon_row rows[MAX_PORT_ROWS];
	unsigned int n = 0;
	int port;

	if (!pon->ds)
		return 0;

	for (port = 0; port < RTL9601D_PORT_PON; port++)
		n += rtl960x_pon_port_rows(pon, row, port, &rows[n]);

	return n ? rtl960x_pon_insert_rows(pon, rows, n) : 0;
}

/* Replace the rows that depend on the settings of the ports */
int rtl960x_pon_update_port_rows(struct rtl960x_pon *pon)
{
	unsigned int i, old;
	int ret;

	ret = rtl960x_pon_remove_rows(pon, rtl960x_pon_row_is_port_row, 0);
	if (ret)
		return ret;

	for (i = 0; i < pon->num_rows; i++) {
		if (pon->rows[i].port_row)
			continue;
		old = pon->num_rows;
		ret = rtl960x_pon_insert_port_rows(pon, &pon->rows[i]);
		if (ret)
			return ret;
		/* The new rows are before this one */
		i += pon->num_rows - old;
	}

	/* A new PVID can turn a downstream row on or off, so write them all again */
	for (i = 0; i < pon->num_rows; i++) {
		if (!(pon->rows[i].match & CF_MATCH_DS))
			continue;
		ret = rtl960x_pon_write_row(pon, i);
		if (ret)
			return ret;
	}

	return 0;
}

/*
 * Add or remove a rule of the core. A rule that does not fit leaves nothing
 * behind.
 */
int rtl960x_pon_offload_rule(struct xpon_device *xpon,
			     const struct xpon_rule *rule, bool add)
{
	struct rtl960x_pon *pon = xpon_device_priv(xpon);
	struct rtl960x_pon_row rows[MAX_ROWS_PER_RULE] = {};
	int flow, i, n, ret;

	guard(mutex)(&pon->lock);

	if (!add) {
		ret = rtl960x_pon_remove_rows(pon, rtl960x_pon_row_has_rule,
					      rule->id);
		return rtl960x_pon_share_rule(pon, rule) ?: ret;
	}

	n = rtl960x_pon_rule_to_rows(pon, rule, rows);
	if (n <= 0)
		return n;

	ret = rtl960x_pon_insert_rows(pon, rows, n);
	for (i = 0; !ret && i < n; i++)
		ret = rtl960x_pon_insert_port_rows(pon, &rows[i]);
	if (!ret)
		ret = rtl960x_pon_share_rule(pon, rule);
	flow = rtl960x_pon_find_flow(pon, rule->wire_id);
	if (!ret && flow >= 0) {
		ret = rtl960x_pon_update_flow_queue(pon, flow);
		rtl960x_pon_update_rates(pon);
	}
	if (ret) {
		rtl960x_pon_remove_rows(pon, rtl960x_pon_row_has_rule,
					rule->id);
		rtl960x_pon_share_rule(pon, rule);
	}

	return ret;
}

/*
 * The flow of a GEM port has changed. A row holds the flow, not the GEM port,
 * so write the rows of this port again.
 */
int rtl960x_pon_update_rules(struct rtl960x_pon *pon, u16 gem_port)
{
	unsigned int i;
	int ret;

	for (i = 0; i < pon->num_rows; i++) {
		if (pon->rows[i].gem_port != gem_port)
			continue;
		ret = rtl960x_pon_write_row(pon, i);
		if (ret)
			return ret;
	}

	return 0;
}

/* Return the priority of the upstream queue the OLT wants for a GEM port. */
unsigned int rtl960x_pon_gem_priority(struct rtl960x_pon *pon, u16 gem_port)
{
	unsigned int i, priority = 7;

	for (i = 0; i < pon->num_rows; i++)
		if (pon->rows[i].gem_port == gem_port &&
		    !(pon->rows[i].match & CF_MATCH_DS))
			priority = min_t(unsigned int, priority,
					 pon->rows[i].queue);

	return priority;
}

/* Start with an empty table, and write the rules that are already known */
int rtl960x_pon_init_rules(struct rtl960x_pon *pon)
{
	const u32 none[2] = {};
	unsigned int i;
	int ret;

	for (i = 0; i < CF_TABLE_ROWS; i++) {
		ret = otto_table_write(RTL9601D_TBL_CF_RULE, i, &none);
		if (ret)
			return ret;
	}

	for (i = 0; i < pon->num_rows; i++) {
		ret = rtl960x_pon_write_row(pon, i);
		if (!ret)
			ret = rtl960x_pon_share_vid(pon,
						    pon->rows[i].shared_vid);
		if (ret)
			return ret;
	}

	return 0;
}

/*
 * The core locks the UNI. The switch negotiates all modes, accepts frames of
 * any usual length and does not repeat pause frames, so there is nothing to
 * set for these. Refusing them would also refuse the rest.
 */
int rtl960x_pon_set_uni(struct xpon_device *xpon, u16 uni_id,
			const struct xpon_uni_config *cfg)
{
	struct rtl960x_pon *pon = xpon_device_priv(xpon);
	struct rtl960x_port_limits limits = {
		.addresses = cfg->learn_limit,
		.rx_rate = cfg->us_rate,
		.tx_rate = cfg->ds_rate,
		.flood_rate = cfg->flood_rate,
		.broadcast_rate = cfg->broadcast_rate,
		.multicast_rate = cfg->multicast_rate,
	};
	u32 ageing = SW_L2_CFG_AGEING_DEFAULT;
	int port, ret;

	guard(mutex)(&pon->lock);

	port = rtl960x_pon_uni_port(pon, uni_id);
	if (port < 0)
		return port;
	if (!pon->ds)
		return -ENODEV;

	ret = rtl9601d_port_set_limits(pon->ds, port, &limits);
	if (ret)
		return ret;

	if (pon->port_pcp[port] != cfg->pcp) {
		pon->port_pcp[port] = cfg->pcp;
		ret = rtl960x_pon_update_port_rows(pon);
		if (ret)
			return ret;
	}

	/* All ports share this one */
	if (cfg->ageing)
		ageing = min(cfg->ageing, SW_L2_CFG_AGEING / 10) * 10;

	return regmap_update_bits(pon->swcore, SW_L2_CFG, SW_L2_CFG_AGEING,
				  ageing);
}
