// SPDX-License-Identifier: GPL-2.0-only
/*
 * Unified optical frontend bridge for net/xpon.
 *
 * Subscribes asynchronously to one or more BoB devices described by `bobs`
 * (or legacy `optical-frontends`).
 */

#include <linux/bob.h>
#include <linux/of.h>
#include <linux/property.h>
#include <linux/slab.h>

#include "internal.h"

/* The valid bits of the laser driver are passed on to user space. */
static_assert(BOB_TELEM_F_TEMP == XPON_TELEM_TEMP);
static_assert(BOB_TELEM_F_BOSA_TEMP == XPON_TELEM_BOSA_TEMP);
static_assert(BOB_TELEM_F_VOLTAGE == XPON_TELEM_VOLTAGE);
static_assert(BOB_TELEM_F_BIAS == XPON_TELEM_BIAS);
static_assert(BOB_TELEM_F_TX_POWER == XPON_TELEM_TX_POWER);
static_assert(BOB_TELEM_F_RX_POWER == XPON_TELEM_RX_POWER);
static_assert(BOB_TELEM_F_ALARMS == XPON_TELEM_ALARMS);

void xpon_mode_to_bob_mode(const struct xpon_link_mode *in,
			   struct bob_mode *out)
{
	memset(out, 0, sizeof(*out));
	out->rx_rate_mbps = in->rx_rate_mbps;
	out->tx_rate_mbps = in->tx_rate_mbps;
	out->flags = BOB_MODE_F_BURST_TX;

	switch (in->tech) {
	case XPON_TECH_GPON:
		out->protocol = BOB_PROTO_GPON;
		break;
	case XPON_TECH_EPON:
		out->protocol = BOB_PROTO_EPON;
		break;
	default:
		out->protocol = BOB_PROTO_UNSPEC;
		break;
	}
}

/*
 * The laser driver has probed, but it may still have to load its calibration.
 */
static void xpon_bob_attached(void *priv, struct bob_device *bob)
{
	struct xpon_bob_path *path = priv;
	struct xpon_device *xpon = path->xpon;

	mutex_lock(&xpon->mode_lock);
	if (!READ_ONCE(xpon->unregistering)) {
		path->bob = bob_get(bob);
	}
	mutex_unlock(&xpon->mode_lock);

	xpon_schedule_reconcile(xpon);
	xpon_queue_event(xpon, XPON_EVENT_OPTICAL | XPON_EVENT_READINESS);
}

/* The calibration is loaded, so the laser can be used. */
static void xpon_bob_ready(void *priv, struct bob_device *bob)
{
	struct xpon_bob_path *path = priv;
	struct xpon_device *xpon = path->xpon;

	mutex_lock(&xpon->mode_lock);
	if (!READ_ONCE(xpon->unregistering) && path->bob == bob)
		path->ready = true;
	mutex_unlock(&xpon->mode_lock);

	xpon_schedule_reconcile(xpon);
	xpon_queue_event(xpon, XPON_EVENT_OPTICAL | XPON_EVENT_READINESS);
}

static void xpon_bob_event(void *priv, struct bob_device *bob, u32 events)
{
	struct xpon_bob_path *path = priv;
	struct xpon_device *xpon = path->xpon;

	if (events & BOB_EVENT_LOS)
		xpon_refresh_optical_signal(xpon);
	if (events & (BOB_EVENT_LOS | BOB_EVENT_TX_FAULT | BOB_EVENT_ROGUE_ONU))
		xpon_schedule_reconcile(xpon);
	xpon_queue_event(xpon, XPON_EVENT_OPTICAL);
}

/*
 * The laser driver is about to be removed. It cannot be used after this
 * returns.
 */
static void xpon_bob_detaching(void *priv, struct bob_device *bob)
{
	struct xpon_bob_path *path = priv;
	struct xpon_device *xpon = path->xpon;
	struct bob_device *old = NULL;

	mutex_lock(&xpon->mode_lock);
	if (path->bob == bob) {
		old = path->bob;
		path->bob = NULL;
		path->ready = false;
		path->active = false;
	}
	mutex_unlock(&xpon->mode_lock);

	if (old)
		bob_put(old);

	xpon_schedule_reconcile(xpon);
	xpon_queue_event(xpon, XPON_EVENT_OPTICAL | XPON_EVENT_READINESS);
}

static const struct bob_consumer_ops xpon_bob_consumer_ops = {
	.attached = xpon_bob_attached,
	.ready = xpon_bob_ready,
	.event = xpon_bob_event,
	.detaching = xpon_bob_detaching,
};

static int xpon_count_fwnode_refs(struct fwnode_handle *fwnode,
				  const char *prop, const char *nargs_prop)
{
	struct fwnode_reference_args args;
	int count = 0;

	while (!fwnode_property_get_reference_args(fwnode, prop, nargs_prop,
						   0, count, &args)) {
		fwnode_handle_put(args.fwnode);
		count++;
	}
	return count;
}

/*
 * Subscribe to the laser drivers that the device tree names. There can be more
 * than one, for example for different modes.
 */
int xpon_optical_init(struct xpon_device *xpon)
{
	struct fwnode_handle *fwnode = xpon_fwnode(xpon);
	const char *prop = "bobs";
	const char *nargs_prop = "#bob-cells";
	int count, i;

	if (!fwnode)
		return 0;

	count = xpon_count_fwnode_refs(fwnode, prop, nargs_prop);
	if (count <= 0) {
		prop = "optical-frontends";
		nargs_prop = "#optical-frontend-cells";
		count = xpon_count_fwnode_refs(fwnode, prop, nargs_prop);
	}
	if (count <= 0)
		return 0;

	xpon->bobs = kcalloc(count, sizeof(*xpon->bobs), GFP_KERNEL);
	if (!xpon->bobs)
		return -ENOMEM;

	for (i = 0; i < count; i++) {
		struct fwnode_reference_args args;
		struct xpon_bob_path *path;
		int ret;

		ret = fwnode_property_get_reference_args(fwnode, prop,
							 nargs_prop, 0, i,
							 &args);
		if (ret)
			continue;

		path = kzalloc(sizeof(*path), GFP_KERNEL);
		if (!path) {
			fwnode_handle_put(args.fwnode);
			return -ENOMEM;
		}

		path->xpon = xpon;
		path->fwnode = args.fwnode;
		path->sub = bob_subscribe_fwnode(path->fwnode,
						 &xpon_bob_consumer_ops, path);
		xpon->bobs[xpon->num_bobs++] = path;
		if (IS_ERR(path->sub)) {
			ret = PTR_ERR(path->sub);
			path->sub = NULL;
			return ret;
		}
	}

	return 0;
}

void xpon_optical_cleanup(struct xpon_device *xpon)
{
	u16 i;

	for (i = 0; i < xpon->num_bobs; i++) {
		struct xpon_bob_path *path = xpon->bobs[i];

		if (path->sub) {
			bob_unsubscribe(path->sub);
			path->sub = NULL;
		}
		if (path->bob) {
			bob_put(path->bob);
			path->bob = NULL;
		}
		fwnode_handle_put(path->fwnode);
		kfree(path);
	}
	kfree(xpon->bobs);
	xpon->bobs = NULL;
	xpon->num_bobs = 0;
}

/*
 * Return the first laser driver that is ready and supports the mode, or NULL.
 */
struct bob_device *xpon_optical_select_bob(struct xpon_device *xpon,
					   const struct xpon_link_mode *mode)
{
	struct bob_mode bmode;
	u16 i;

	xpon_mode_to_bob_mode(mode, &bmode);
	for (i = 0; i < xpon->num_bobs; i++) {
		struct xpon_bob_path *path = xpon->bobs[i];

		if (path->bob && path->ready &&
		    bob_supports_mode(path->bob, &bmode))
			return path->bob;
	}
	return NULL;
}

/*
 * Read the optical levels. This is slow, as most laser drivers are on an I2C
 * bus.
 */
int xpon_optical_get_telemetry(struct xpon_device *xpon,
			       struct xpon_optical_telemetry *out)
{
	struct bob_device *bob;
	struct bob_telemetry bt;
	struct bob_state bs;
	int ret;

	memset(out, 0, sizeof(*out));
	bob = xpon_active_bob(xpon);
	if (bob) {
		ret = bob_get_telemetry(bob, &bt);
		if (!ret) {
			out->valid = bt.valid;
			out->temp_mc = bt.temp_mc;
			out->bosa_temp_mc = bt.bosa_temp_mc;
			out->voltage_uv = bt.voltage_uv;
			out->bias_ua = bt.bias_ua;
			out->tx_power_nw = bt.tx_power_nw;
			out->rx_power_nw = bt.rx_power_nw;
			out->alarms = bt.alarms;
		}
		if (!bob_get_state(bob, &bs)) {
			out->present = bs.present;
			out->ready = bs.ready;
			out->los = bs.rx_los;
			out->tx_fault = bs.tx_fault;
			out->rogue_onu = bs.rogue_onu;
			out->tx_enabled = bs.tx_enabled;
		}
		return ret;
	}

	return -ENODEV;
}
