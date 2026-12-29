// SPDX-License-Identifier: GPL-2.0-only
/* Physical subscriber UNI inventory (DT `xpon-unis`) and admin control. */

#include <linux/netdevice.h>
#include <linux/of.h>
#include <linux/rtnetlink.h>

#include "internal.h"

/**
 * xpon_uni_get_netdev() - look up the network device of a UNI
 * @xpon: PON device
 * @uni_id: number of the UNI, from 1
 *
 * Return: the device, to be released with dev_put(), or NULL.
 */
struct net_device *xpon_uni_get_netdev(struct xpon_device *xpon, u16 uni_id)
{
	struct device_node *np;
	struct net_device *dev;

	if (!xpon || !uni_id || uni_id > xpon->uni_count)
		return NULL;

	np = xpon->unis[uni_id - 1].node;
	if (!np)
		return NULL;

	rcu_read_lock();
	for_each_netdev_rcu(&init_net, dev) {
		if (dev->dev.of_node == np) {
			dev_hold(dev);
			rcu_read_unlock();
			return dev;
		}
	}
	rcu_read_unlock();
	return NULL;
}
EXPORT_SYMBOL_GPL(xpon_uni_get_netdev);

/*
 * The administrative state of a UNI is that of its network device. It is set
 * from a work item, because the RTNL lock is taken before prov_lock.
 */
static void xpon_uni_work(struct work_struct *work)
{
	struct xpon_device *xpon = container_of(work, struct xpon_device,
						uni_work);
	struct xpon_uni *uni;
	struct net_device *dev;
	unsigned int i;

	rtnl_lock();
	for (i = 0; i < xpon->uni_count; i++) {
		uni = &xpon->unis[i];
		if (READ_ONCE(uni->cfg.locked) == uni->closed)
			continue;
		dev = xpon_uni_get_netdev(xpon, i + 1);
		if (!dev)
			continue;

		if (!uni->closed) {
			if (netif_running(dev)) {
				dev_close(dev);
				uni->closed = true;
			}
		} else {
			uni->closed = false;
			if (dev_open(dev, NULL))
				netdev_warn(dev, "cannot open the unlocked UNI\n");
		}
		dev_put(dev);
	}
	rtnl_unlock();
}

/* Keep the user from opening a UNI that the OLT has locked. */
static int xpon_uni_netdev_event(struct notifier_block *nb,
				 unsigned long event, void *ptr)
{
	struct xpon_device *xpon = container_of(nb, struct xpon_device, uni_nb);
	struct net_device *dev = netdev_notifier_info_to_dev(ptr);
	unsigned int i;

	if (event != NETDEV_PRE_UP || !dev->dev.of_node)
		return NOTIFY_DONE;

	for (i = 0; i < xpon->uni_count; i++) {
		if (xpon->unis[i].node != dev->dev.of_node ||
		    !READ_ONCE(xpon->unis[i].cfg.locked))
			continue;
		/* Open it once the OLT unlocks the UNI */
		xpon->unis[i].closed = true;
		return notifier_from_errno(-EPERM);
	}

	return NOTIFY_DONE;
}

/*
 * Read the UNIs from the device tree. Their order there gives the number that
 * OMCI uses.
 */
int xpon_unis_init(struct xpon_device *xpon)
{
	struct device_node *np = to_of_node(xpon_fwnode(xpon));
	const char *prop = "xpon-unis";
	int count, i, ret;

	INIT_WORK(&xpon->uni_work, xpon_uni_work);

	if (!np)
		return 0;

	count = of_count_phandle_with_args(np, prop, NULL);
	if (count <= 0) {
		prop = "omci-ethernets";
		count = of_count_phandle_with_args(np, prop, NULL);
	}
	if (count <= 0)
		return 0;

	if (count > XPON_MAX_UNIS)
		count = XPON_MAX_UNIS;

	for (i = 0; i < count; i++) {
		struct device_node *uni_np = of_parse_phandle(np, prop, i);

		if (!uni_np || !of_device_is_available(uni_np)) {
			of_node_put(uni_np);
			continue;
		}
		xpon->unis[xpon->uni_count].node = uni_np;
		xpon->unis[xpon->uni_count].cfg.pcp = XPON_RULE_PCP_KEEP;
		xpon->uni_count++;
	}

	xpon->uni_nb.notifier_call = xpon_uni_netdev_event;
	ret = register_netdevice_notifier(&xpon->uni_nb);
	if (ret) {
		xpon->uni_nb.notifier_call = NULL;
		xpon_unis_cleanup(xpon);
	}

	return ret;
}

void xpon_unis_cleanup(struct xpon_device *xpon)
{
	u8 i;

	if (xpon->uni_nb.notifier_call)
		unregister_netdevice_notifier(&xpon->uni_nb);
	xpon->uni_nb.notifier_call = NULL;
	cancel_work_sync(&xpon->uni_work);

	for (i = 0; i < xpon->uni_count; i++) {
		of_node_put(xpon->unis[i].node);
		xpon->unis[i].node = NULL;
	}
	xpon->uni_count = 0;
}

int xpon_uni_get_config(struct xpon_device *xpon, u16 uni_id,
			struct xpon_uni_config *cfg)
{
	if (!uni_id || uni_id > xpon->uni_count)
		return -ENOENT;

	mutex_lock(&xpon->prov_lock);
	*cfg = xpon->unis[uni_id - 1].cfg;
	mutex_unlock(&xpon->prov_lock);
	return 0;
}

/*
 * Set what the OLT or the user wants for a UNI. A driver without set_uni() can
 * only lock it.
 */
int xpon_uni_set_config(struct xpon_device *xpon, u16 uni_id,
			const struct xpon_uni_config *cfg)
{
	int ret = 0;

	if (!uni_id || uni_id > xpon->uni_count)
		return -ENOENT;

	/* The core can only lock the UNI */
	if (!xpon->ops->set_uni &&
	    (cfg->us_rate || cfg->ds_rate || cfg->flood_rate ||
	     cfg->broadcast_rate || cfg->multicast_rate ||
	     cfg->learn_limit || cfg->ageing ||
	     cfg->pcp != XPON_RULE_PCP_KEEP))
		return -EOPNOTSUPP;

	mutex_lock(&xpon->prov_lock);
	if (xpon->ops->set_uni)
		ret = xpon->ops->set_uni(xpon, uni_id, cfg);
	if (!ret)
		xpon->unis[uni_id - 1].cfg = *cfg;
	mutex_unlock(&xpon->prov_lock);
	if (!ret)
		schedule_work(&xpon->uni_work);
	return ret;
}

unsigned int xpon_uni_count(struct xpon_device *xpon)
{
	return xpon ? xpon->uni_count : 0;
}
EXPORT_SYMBOL_GPL(xpon_uni_count);
