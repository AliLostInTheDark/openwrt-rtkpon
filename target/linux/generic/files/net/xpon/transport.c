// SPDX-License-Identifier: GPL-2.0-only
/*
 * Transport for OMCI and OAM frames.
 *
 * Both protocols are handled by a user space daemon, which binds to the
 * channel through Generic Netlink. Without a daemon, received frames are
 * dropped. When its socket closes, the services that it has installed stay
 * in place, so it can be restarted without interrupting traffic.
 */

#include <linux/etherdevice.h>
#include <linux/skbuff.h>
#include <linux/string.h>

#include <net/xpon/diag.h>

#include "internal.h"

void xpon_ctrl_init(struct xpon_ctrl_channel *ch, struct xpon_device *xpon,
		    bool is_omci)
{
	ch->xpon = xpon;
	ch->is_omci = is_omci;
	spin_lock_init(&ch->owner_lock);
}

void xpon_ctrl_cleanup(struct xpon_ctrl_channel *ch)
{
	unsigned long flags;

	spin_lock_irqsave(&ch->owner_lock, flags);
	ch->nl_net = NULL;
	ch->nl_portid = 0;
	spin_unlock_irqrestore(&ch->owner_lock, flags);
}

/*
 * The network namespace outlives the socket of the owner by at least one RCU
 * grace period. Hold rcu_read_lock() while using @net.
 */
u32 xpon_ctrl_get_owner(struct xpon_ctrl_channel *ch, struct net **net)
{
	unsigned long flags;
	u32 portid;

	spin_lock_irqsave(&ch->owner_lock, flags);
	*net = ch->nl_net;
	portid = ch->nl_portid;
	spin_unlock_irqrestore(&ch->owner_lock, flags);
	return portid;
}

bool xpon_ctrl_is_owner(struct xpon_ctrl_channel *ch, struct net *net,
			u32 portid)
{
	struct net *owner_net;

	return xpon_ctrl_get_owner(ch, &owner_net) == portid &&
	       owner_net == net;
}

/*
 * Make a socket the owner of the channel. There is only one, because two
 * daemons would both answer the OLT.
 */
int xpon_ctrl_bind(struct xpon_ctrl_channel *ch, struct net *net, u32 portid)
{
	unsigned long flags;
	int ret = 0;

	spin_lock_irqsave(&ch->owner_lock, flags);
	if (!ch->nl_portid) {
		ch->nl_net = net;
		ch->nl_portid = portid;
	} else if (ch->nl_net != net || ch->nl_portid != portid) {
		ret = -EBUSY;
	}
	spin_unlock_irqrestore(&ch->owner_lock, flags);
	return ret;
}

int xpon_ctrl_unbind(struct xpon_ctrl_channel *ch, struct net *net, u32 portid)
{
	unsigned long flags;
	int ret = -EPERM;

	spin_lock_irqsave(&ch->owner_lock, flags);
	if (ch->nl_net == net && ch->nl_portid == portid) {
		ch->nl_net = NULL;
		ch->nl_portid = 0;
		ret = 0;
	}
	spin_unlock_irqrestore(&ch->owner_lock, flags);

	if (!ret)
		xpon_queue_event(ch->xpon, ch->is_omci ? XPON_EVENT_OMCI :
							 XPON_EVENT_OAM);
	return ret;
}

/* Pass a received frame to the owner of the channel. Takes over the frame. */
void xpon_ctrl_rx(struct xpon_ctrl_channel *ch, struct sk_buff *skb,
		  u16 port_id, u32 flags)
{
	int ret;

	if (ch->is_omci) {
		xpon_diag_frame(ch->xpon, false, XPON_DIAG_FRAME_OMCI,
				port_id, NULL, skb->len, skb);
		if (skb_headlen(skb) >= 10)
			xpon_diag_omci_rx(ch->xpon, port_id, skb->data,
					  skb_headlen(skb));
	} else {
		xpon_diag_frame(ch->xpon, false, XPON_DIAG_FRAME_EPON_OAM,
				port_id, NULL, skb->len, skb);
	}

	atomic64_inc(&ch->rx_packets);
	atomic64_add(skb->len, &ch->rx_bytes);
	if (ch->is_omci)
		xpon_reject_check_omci_rx(ch->xpon, skb->data,
					  skb_headlen(skb));

	ret = xpon_genl_deliver_ctrl(ch, skb, port_id, flags);
	if (ret) {
		atomic64_inc(&ch->rx_dropped);
		if (ch->is_omci) {
			struct xpon_reject r = {
				.by = XPON_UAPI_REJECT_BY_ONU,
				.layer = XPON_UAPI_REJECT_OMCI,
				.err = ret,
				.reason = "no daemon takes the message",
			};

			xpon_reject_set_msg(&r, skb->data, skb_headlen(skb));
			xpon_report_reject(ch->xpon, &r);
		}
	}
	dev_kfree_skb_any(skb);
}

/*
 * Send a frame of the owner. An OAM frame gets the padding of an Ethernet
 * frame, an OMCI message keeps its length.
 */
int xpon_ctrl_tx(struct xpon_ctrl_channel *ch, const void *data, size_t len,
		 u16 port_id, u32 flags)
{
	struct sk_buff *skb;
	size_t max_len;
	size_t alloc_len;
	int ret;

	if (!len)
		return -EINVAL;

	max_len = ch->is_omci ? XPON_OMCI_PDU_MAX : XPON_OAM_FRAME_MAX;
	if (len > max_len)
		return -EMSGSIZE;

	if (!ch->is_omci && len < ETH_ZLEN)
		alloc_len = ETH_ZLEN;
	else
		alloc_len = len;
	skb = alloc_skb(alloc_len + NET_IP_ALIGN + 16, GFP_KERNEL);
	if (!skb) {
		atomic64_inc(&ch->tx_errors);
		return -ENOMEM;
	}
	skb_reserve(skb, 16);
	skb_put_data(skb, data, len);
	if (alloc_len > len)
		skb_put_zero(skb, alloc_len - len);

	flags |= ch->is_omci ? XPON_CTRL_F_OMCI : XPON_CTRL_F_OAM;
	ret = xpon_netdev_ctrl_xmit(ch->xpon, skb, port_id, 0, flags);
	if (ret) {
		atomic64_inc(&ch->tx_errors);
		return ret;
	}

	if (ch->is_omci) {
		xpon_diag_frame(ch->xpon, true, XPON_DIAG_FRAME_OMCI,
				port_id, data, len, NULL);
		xpon_diag_omci_tx(ch->xpon, port_id, data, len, false, 0);
		xpon_reject_check_omci_tx(ch->xpon, data, len);
	} else {
		xpon_diag_frame(ch->xpon, true, XPON_DIAG_FRAME_EPON_OAM,
				port_id, data, len, NULL);
	}

	atomic64_inc(&ch->tx_packets);
	atomic64_add(len, &ch->tx_bytes);
	return 0;
}
