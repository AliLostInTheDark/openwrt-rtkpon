// SPDX-License-Identifier: GPL-2.0-only
/*
 * Keep the PON side away from the ONU itself.
 *
 * An ONU that is a bridge forwards the frames of the PON, but nobody on the PON
 * may reach its own services. Only frames that the bridge delivers locally are
 * dropped. Forwarding, packet sockets on the port and the endpoints of the PON
 * device are not affected, nor is a port that is not part of a bridge.
 */

#include <linux/if_vlan.h>
#include <linux/netfilter_bridge.h>

#include "internal.h"

static unsigned int xpon_guard_hook(void *priv, struct sk_buff *skb,
				    const struct nf_hook_state *state)
{
	const struct net_device *port = state->in;

	/* The bridge port may be a VLAN device on top of the PON port */
	if (is_vlan_dev(port))
		port = vlan_dev_real_dev(port);

	return port == priv ? NF_DROP : NF_ACCEPT;
}

int xpon_guard_register(struct nf_hook_ops *ops, struct net_device *netdev)
{
	ops->hook = xpon_guard_hook;
	ops->priv = netdev;
	ops->pf = NFPROTO_BRIDGE;
	ops->hooknum = NF_BR_LOCAL_IN;
	ops->priority = NF_BR_PRI_FIRST;

	return nf_register_net_hook(dev_net(netdev), ops);
}

void xpon_guard_unregister(struct nf_hook_ops *ops, struct net_device *netdev)
{
	nf_unregister_net_hook(dev_net(netdev), ops);
}
