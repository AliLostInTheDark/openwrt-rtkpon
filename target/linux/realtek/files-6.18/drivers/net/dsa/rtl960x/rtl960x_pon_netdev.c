// SPDX-License-Identifier: GPL-2.0-only
/*
 * Connection between the PON and the network device of the PON port
 *
 * The switch driver registers the device of port 2 like that of any other
 * port. This file attaches it to the xPON core, and moves the OMCI messages and
 * the frames of the GEM ports between the core and the CPU port of the switch.
 */

#include <linux/crc32.h>
#include <linux/dsa/tag_rtl8_4ap.h>
#include <linux/etherdevice.h>
#include <linux/mfd/syscon.h>
#include <linux/netdevice.h>
#include <linux/unaligned.h>
#include <net/dsa.h>
#include <net/dst_metadata.h>

#include "rtl960x_pon.h"
#include "rtl960x_vlan.h"

/* ITU-T G.988, 11.2: the message without the MIC */
#define OMCI_DEVICE_ID			3
#define   OMCI_DEVICE_ID_EXTENDED	0x0b
#define OMCI_BASELINE_LEN		44
#define OMCI_EXTENDED_LEN		8
#define OMCI_EXTENDED_HLEN		10
#define OMCI_MIC_LEN			4

/*
 * The tagger and the switch driver share this data. It holds the handler that
 * gets the frames of the PON port.
 */
static struct rtl8_4ap_tagger_data *
rtl960x_pon_tagger_data(struct net_device *netdev)
{
	return dsa_port_from_netdev(netdev)->ds->tagger_data;
}

/* Only valid while the device is attached to the xPON core */
static struct rtl960x_pon *rtl960x_pon_from_netdev(struct net_device *netdev)
{
	return container_of(rcu_dereference_raw(rtl960x_pon_tagger_data(netdev)->pon),
			    struct rtl960x_pon, rx_handler);
}

/*
 * The MIC of an OMCI message in GPON is a CRC-32, G.988 Annex A. The MAC
 * neither adds nor checks it.
 */
static u32 rtl960x_omci_mic(const struct sk_buff *skb, unsigned int len)
{
	return ~crc32_be(~0, skb->data, len);
}

/*
 * Send a frame to a stream of the PON port. Takes over the frame.
 *
 * The metadata tells the Ethernet driver which stream ID to write into the CPU
 * tag. The frame bypasses the port device, whose own frames go through the
 * classifier of the switch instead.
 */
static int rtl960x_pon_xmit(struct rtl960x_pon *pon, struct net_device *netdev,
			    struct sk_buff *skb, unsigned int flow)
{
	struct dst_entry *dst = &pon->stream[flow]->dst;
	int ret;

	skb_dst_drop(skb);
	dst_hold(dst);
	skb_dst_set(skb, dst);
	skb->dev = dsa_port_to_conduit(dsa_port_from_netdev(netdev));

	ret = dev_queue_xmit(skb);

	return net_xmit_eval(ret);
}

/* Send an OMCI message from user space on the OMCC. */
static int rtl960x_pon_ctrl_xmit(struct net_device *netdev, struct sk_buff *skb,
				 u16 port_id, u8 channel, u32 flags)
{
	struct rtl960x_pon *pon = rtl960x_pon_from_netdev(netdev);
	int ret = -EOPNOTSUPP;
	u32 mic;

	if (!(flags & XPON_CTRL_F_OMCI))
		goto err_free;

	if (!READ_ONCE(pon->omcc_valid)) {
		ret = -ENOTCONN;
		goto err_free;
	}

	if (skb_tailroom(skb) < OMCI_MIC_LEN) {
		ret = pskb_expand_head(skb, 0, OMCI_MIC_LEN, GFP_ATOMIC);
		if (ret)
			goto err_free;
	}

	mic = rtl960x_omci_mic(skb, skb->len);
	put_unaligned_be32(mic, skb_put(skb, OMCI_MIC_LEN));

	return rtl960x_pon_xmit(pon, netdev, skb, RTL960X_PON_FLOW_OMCC);

err_free:
	dev_kfree_skb_any(skb);
	return ret;
}

/*
 * Send a frame of an endpoint to its GEM port. A frame for a port that is not
 * set up is dropped, as on any other link that is down.
 */
static netdev_tx_t rtl960x_pon_data_xmit(struct net_device *netdev,
					 struct sk_buff *skb,
					 const struct xpon_endpoint_config *ep)
{
	struct rtl960x_pon *pon = rtl960x_pon_from_netdev(netdev);
	unsigned int flow;

	for_each_set_bit(flow, pon->flow_used, RTL960X_PON_FLOW_LAST + 1) {
		if (READ_ONCE(pon->flow_gem[flow]) != ep->wire_id)
			continue;

		/* The switch does not pad the frame */
		if (!eth_skb_pad(skb))
			rtl960x_pon_xmit(pon, netdev, skb, flow);
		return NETDEV_TX_OK;
	}

	dev_kfree_skb_any(skb);
	return NETDEV_TX_OK;
}

static const struct xpon_netdev_ops rtl960x_pon_netdev_ops = {
	.ctrl_xmit	= rtl960x_pon_ctrl_xmit,
	.data_xmit	= rtl960x_pon_data_xmit,
};

/* Remove the MIC and the padding of an OMCI message */
static bool rtl960x_pon_check_omci(struct sk_buff *skb)
{
	unsigned int len = OMCI_BASELINE_LEN;

	if (skb_linearize(skb) || skb->len < OMCI_BASELINE_LEN + OMCI_MIC_LEN)
		return false;

	if (skb->data[OMCI_DEVICE_ID] == OMCI_DEVICE_ID_EXTENDED)
		len = OMCI_EXTENDED_HLEN +
		      get_unaligned_be16(skb->data + OMCI_EXTENDED_LEN);

	if (skb->len < len + OMCI_MIC_LEN ||
	    get_unaligned_be32(skb->data + len) != rtl960x_omci_mic(skb, len))
		return false;

	skb_trim(skb, len);

	return true;
}

/*
 * Take a frame of the PON port from the tagger, called in softirq.
 *
 * Returns true if the frame was used up. All others are frames of the bridge
 * and go on to the port device.
 */
static bool rtl960x_pon_rcv(struct rtl8_4ap_pon_handler *handler,
			    struct sk_buff *skb, u8 stream, bool omci)
{
	struct rtl960x_pon *pon = container_of(handler, struct rtl960x_pon,
					       rx_handler);
	struct xpon_netdev_link *link = READ_ONCE(pon->link);
	bool taken;

	if (!omci && (stream > RTL960X_PON_FLOW_LAST ||
		      !test_bit(stream, pon->flow_used)))
		return false;

	skb_push(skb, ETH_HLEN);

	if (omci && !rtl960x_pon_check_omci(skb)) {
		dev_warn_ratelimited(pon->dev,
				     "dropped a bad OMCI message of %u bytes\n",
				     skb->len);
		return true;
	}

	/* The xPON core frees the frames it takes, and so does the caller */
	skb_get(skb);
	if (omci)
		taken = xpon_netdev_rx_ctrl(link, skb,
					    READ_ONCE(pon->omcc_gem), 0,
					    XPON_CTRL_F_OMCI);
	else
		taken = xpon_netdev_rx_data(link, skb,
					    READ_ONCE(pon->flow_gem[stream]), 0);
	if (taken)
		return true;

	kfree_skb(skb);
	/* The port device is no user of OMCI messages */
	if (omci)
		return true;

	skb_pull(skb, ETH_HLEN);

	return false;
}

/*
 * Tell if this is the device of the PON port of the switch this MAC belongs to.
 */
static bool rtl960x_pon_is_port(struct rtl960x_pon *pon,
				struct net_device *netdev)
{
	struct dsa_port *dp;

	if (!dsa_user_dev_check(netdev))
		return false;

	dp = dsa_port_from_netdev(netdev);

	return dp->index == RTL9601D_PORT_PON &&
	       dp->cpu_dp->tag_ops->proto == DSA_TAG_PROTO_RTL8_4AP_9601D &&
	       syscon_node_to_regmap(dp->ds->dev->of_node) == pon->swcore;
}

/* The rows for untagged frames depend on the PVIDs of the LAN ports. */
static void rtl960x_pon_pvid_changed(void *data)
{
	struct rtl960x_pon *pon = data;
	int ret;

	guard(mutex)(&pon->lock);

	ret = rtl960x_pon_update_port_rows(pon);
	if (ret)
		dev_err(pon->dev, "failed to update the rules for the PVIDs: %pe\n",
			ERR_PTR(ret));
}

/*
 * Connect the network device with the core. The handler has to be there first,
 * because the core can send and receive as soon as it has the link.
 */
static int rtl960x_pon_attach(struct rtl960x_pon *pon,
			      struct net_device *netdev)
{
	struct rtl8_4ap_tagger_data *data = rtl960x_pon_tagger_data(netdev);
	struct xpon_netdev_link *link;

	rcu_assign_pointer(data->pon, &pon->rx_handler);

	link = xpon_netdev_attach_fwnode(dev_fwnode(pon->dev), netdev,
					 &rtl960x_pon_netdev_ops, pon);
	if (IS_ERR(link)) {
		RCU_INIT_POINTER(data->pon, NULL);
		synchronize_net();
		return PTR_ERR(link);
	}

	pon->netdev = netdev;
	WRITE_ONCE(pon->link, link);
	scoped_guard(mutex, &pon->lock)
		pon->ds = dsa_port_from_netdev(netdev)->ds;

	rtl960x_vlan_set_pvid_handler(pon->ds, rtl960x_pon_pvid_changed, pon);
	rtl960x_pon_pvid_changed(pon);

	return 0;
}

/*
 * Undo rtl960x_pon_attach() in the reverse order. The receive path runs without
 * a lock, so wait for it before each part goes away.
 */
static void rtl960x_pon_detach(struct rtl960x_pon *pon)
{
	struct rtl8_4ap_tagger_data *data = rtl960x_pon_tagger_data(pon->netdev);
	struct xpon_netdev_link *link = pon->link;

	rtl960x_vlan_set_pvid_handler(pon->ds, NULL, NULL);
	scoped_guard(mutex, &pon->lock)
		pon->ds = NULL;

	/* The receive path uses the link, and the core uses the handler */
	WRITE_ONCE(pon->link, NULL);
	synchronize_net();
	xpon_netdev_detach(link);

	RCU_INIT_POINTER(data->pon, NULL);
	synchronize_net();
	pon->netdev = NULL;
}

/*
 * Follow the device of the PON port. The switch driver creates it and can probe
 * before or after this one, so use the notifier for both cases.
 */
static int rtl960x_pon_netdev_event(struct notifier_block *nb,
				    unsigned long event, void *ptr)
{
	struct rtl960x_pon *pon = container_of(nb, struct rtl960x_pon, nb);
	struct net_device *netdev = netdev_notifier_info_to_dev(ptr);

	if (event == NETDEV_REGISTER && !pon->netdev &&
	    rtl960x_pon_is_port(pon, netdev))
		return notifier_from_errno(rtl960x_pon_attach(pon, netdev));

	if (netdev != pon->netdev)
		return NOTIFY_DONE;

	switch (event) {
	case NETDEV_UP:
		xpon_netdev_open(pon->link);
		break;
	case NETDEV_DOWN:
		xpon_netdev_stop(pon->link);
		break;
	case NETDEV_UNREGISTER:
		rtl960x_pon_detach(pon);
		break;
	}

	return NOTIFY_DONE;
}

static void rtl960x_pon_free_streams(struct rtl960x_pon *pon)
{
	unsigned int i;

	/* Frames in a queue have their own reference */
	for (i = 0; i < ARRAY_SIZE(pon->stream); i++)
		if (pon->stream[i])
			dst_release(&pon->stream[i]->dst);
}

/*
 * Prepare a destination for each stream, so that sending a frame does not
 * allocate memory.
 */
int rtl960x_pon_netdev_init(struct rtl960x_pon *pon)
{
	struct metadata_dst *md;
	unsigned int i;
	int ret;

	for (i = RTL960X_PON_FLOW_FIRST; i < ARRAY_SIZE(pon->stream); i++) {
		md = metadata_dst_alloc(0, METADATA_HW_PORT_MUX, GFP_KERNEL);
		if (!md) {
			ret = -ENOMEM;
			goto err_free;
		}
		md->u.port_info.port_id =
			FIELD_PREP(RTL8_4AP_META_PORT, RTL9601D_PORT_PON) |
			FIELD_PREP(RTL8_4AP_META_STREAM, i);
		pon->stream[i] = md;
	}

	pon->rx_handler.port = RTL9601D_PORT_PON;
	pon->rx_handler.rcv = rtl960x_pon_rcv;

	/* This also reports the devices that exist already */
	pon->nb.notifier_call = rtl960x_pon_netdev_event;
	ret = register_netdevice_notifier(&pon->nb);
	if (ret)
		goto err_free;

	return 0;

err_free:
	rtl960x_pon_free_streams(pon);
	return ret;
}

void rtl960x_pon_netdev_exit(struct rtl960x_pon *pon)
{
	/* This also reports that the devices go away */
	unregister_netdevice_notifier(&pon->nb);
	rtl960x_pon_free_streams(pon);
}
