// SPDX-License-Identifier: GPL-2.0-only
/*
 * Unified ANI/UNI VLAN and forwarding rule store backed by HW offload.
 *
 * User space installs the rules through Netlink. They are delegated to
 * MAC/Ethernet hardware offload.
 */

#include <linux/slab.h>

#include "internal.h"

/*
 * Pass a rule to the MAC driver, or to the driver of the port if this one has
 * the classifier.
 */
static int xpon_rule_hw_program(struct xpon_device *xpon,
				const struct xpon_rule *rule, bool add)
{
	struct xpon_netdev_link *link = READ_ONCE(xpon->netlink);

	if (xpon->ops->offload_rule)
		return xpon->ops->offload_rule(xpon, rule, add);
	if (link && link->ops->offload_rule)
		return link->ops->offload_rule(link->netdev, rule, add);
	return -EOPNOTSUPP;
}

/*
 * The header of this structure says which rule it is, the rest from @origin on
 * says what it does. Only the latter is compared.
 */
static bool xpon_rule_unchanged(const struct xpon_rule *old,
				const struct xpon_rule *new)
{
	const size_t skip = offsetof(struct xpon_rule, origin);

	/* The ID is the key, and a new session may confirm an old rule. */
	return !memcmp(&old->origin, &new->origin, sizeof(*new) - skip);
}

/*
 * Add a rule or replace the one with the same ID.
 *
 * If the hardware does not support a rule, it is kept without being offloaded,
 * which user space can see. For all other errors the old rule is restored.
 */
int xpon_rule_apply(struct xpon_device *xpon, const struct xpon_rule *in)
{
	struct xpon_rule *rule, *old;
	struct xpon_tcont_info *t;
	u32 id;
	int ret;

	if (!xpon || !in || in->dir < XPON_UAPI_RULE_UPSTREAM ||
	    in->dir > XPON_UAPI_RULE_BIDIR)
		return -EINVAL;

	/*
	 * Only manual/non-OMCI rules may auto-allocate a T-CONT slot; OMCI
	 * rules must bind to a T-CONT already assigned by the OLT (PLOAM
	 * Assign_Alloc-ID or OMCI SET on ME 262) so we never program an
	 * unassigned Alloc-ID into the GPON MAC on a shared PON port.
	 */
	if (in->tcont_alloc_id && in->tcont_alloc_id != 0xffff) {
		bool have_tcont;

		mutex_lock(&xpon->prov_lock);
		have_tcont = !!xa_load(&xpon->tconts, in->tcont_alloc_id);
		mutex_unlock(&xpon->prov_lock);
		if (!have_tcont) {
			if (in->origin == XPON_UAPI_RULE_OMCI)
				return -ENOENT;
			ret = xpon_tcont_set(xpon, in->tcont_alloc_id, 0, 0, true);
			if (ret)
				return ret;
		}
	}

	mutex_lock(&xpon->prov_lock);
	/* The rules of a session are cleared under this lock when it ends. */
	if (!xpon_omcc_is_current(xpon, in->session)) {
		ret = -ESTALE;
		goto unlock;
	}

	id = in->id ? in->id : ++xpon->next_rule_id;
	if (!id)
		id = ++xpon->next_rule_id;

	rule = kmemdup(in, sizeof(*in), GFP_KERNEL);
	if (!rule) {
		ret = -ENOMEM;
		goto unlock;
	}
	rule->id = id;
	if (rule->tcont_alloc_id) {
		t = xa_load(&xpon->tconts, rule->tcont_alloc_id);
		if (t)
			rule->tcont_hw_slot = t->hw_slot;
	}

	old = xa_load(&xpon->rules, id);
	rule->offloaded = true;
	if (old && xpon_rule_unchanged(old, rule)) {
		old->session = rule->session;
		xa_clear_mark(&xpon->rules, id, XPON_MARK_STALE);
		kfree(rule);
		ret = 0;
		goto unlock;
	}

	/* The classifier may have no room for both, so the old one goes first. */
	if (old && old->offloaded)
		xpon_rule_hw_program(xpon, old, false);

	ret = xpon_rule_hw_program(xpon, rule, true);
	rule->offloaded = !ret;
	if (ret && ret != -EOPNOTSUPP)
		goto restore;

	ret = xa_err(xa_store(&xpon->rules, id, rule, GFP_KERNEL));
	if (ret) {
		if (rule->offloaded)
			xpon_rule_hw_program(xpon, rule, false);
		goto restore;
	}
	xa_clear_mark(&xpon->rules, id, XPON_MARK_STALE);
	mutex_unlock(&xpon->prov_lock);
	kfree(old);

	xpon_queue_event(xpon, XPON_EVENT_RULE);
	return 0;

restore:
	if (old && old->offloaded)
		old->offloaded = !xpon_rule_hw_program(xpon, old, true);
	kfree(rule);
unlock:
	mutex_unlock(&xpon->prov_lock);
	return ret;
}
EXPORT_SYMBOL_GPL(xpon_rule_apply);

int xpon_rule_delete(struct xpon_device *xpon, u32 id)
{
	struct xpon_rule *rule;

	if (!xpon || !id)
		return -EINVAL;

	mutex_lock(&xpon->prov_lock);
	rule = xa_erase(&xpon->rules, id);
	if (!rule) {
		mutex_unlock(&xpon->prov_lock);
		return -ENOENT;
	}
	if (rule->offloaded)
		xpon_rule_hw_program(xpon, rule, false);
	kfree(rule);
	mutex_unlock(&xpon->prov_lock);

	xpon_queue_event(xpon, XPON_EVENT_RULE);
	return 0;
}
EXPORT_SYMBOL_GPL(xpon_rule_delete);

/*
 * Remove all rules of one origin. The rules of the user stay when the ones of
 * OMCI go away.
 */
int xpon_rules_clear_origin(struct xpon_device *xpon, u8 origin)
{
	struct xpon_rule *rule;
	unsigned long idx;

	mutex_lock(&xpon->prov_lock);
	xa_for_each(&xpon->rules, idx, rule) {
		if (rule->origin != origin)
			continue;
		if (rule->offloaded)
			xpon_rule_hw_program(xpon, rule, false);
		xa_erase(&xpon->rules, idx);
		kfree(rule);
	}
	mutex_unlock(&xpon->prov_lock);

	xpon_queue_event(xpon, XPON_EVENT_RULE);
	return 0;
}

void xpon_rules_cleanup(struct xpon_device *xpon)
{
	struct xpon_rule *rule;
	unsigned long idx;

	mutex_lock(&xpon->prov_lock);
	xa_for_each(&xpon->rules, idx, rule) {
		if (rule->offloaded)
			xpon_rule_hw_program(xpon, rule, false);
		xa_erase(&xpon->rules, idx);
		kfree(rule);
	}
	mutex_unlock(&xpon->prov_lock);
}

/*
 * A daemon that starts again, or an OLT that provisions the ONU again,
 * installs mostly the same services. Mark the present ones, let the daemon
 * confirm or replace them, and remove the rest at the end. Traffic of an
 * unchanged service is not interrupted.
 */
int xpon_services_begin(struct xpon_device *xpon, u32 session)
{
	struct xpon_gem_info *gem;
	struct xpon_rule *rule;
	unsigned long idx;
	int ret = 0;

	mutex_lock(&xpon->prov_lock);
	if (!xpon_omcc_is_current(xpon, session)) {
		ret = -ESTALE;
		goto unlock;
	}
	xa_for_each(&xpon->rules, idx, rule)
		if (rule->origin == XPON_UAPI_RULE_OMCI)
			xa_set_mark(&xpon->rules, idx, XPON_MARK_STALE);
	xa_for_each(&xpon->gems, idx, gem)
		if (gem->session)
			xa_set_mark(&xpon->gems, idx, XPON_MARK_STALE);
unlock:
	mutex_unlock(&xpon->prov_lock);
	return ret;
}

/*
 * End what xpon_services_begin() has started: remove the services that the
 * daemon has not confirmed.
 */
int xpon_services_commit(struct xpon_device *xpon, u32 session)
{
	struct xpon_gem_info *entry, gem;
	struct xpon_rule *rule;
	unsigned long idx;

	mutex_lock(&xpon->prov_lock);
	if (!xpon_omcc_is_current(xpon, session)) {
		mutex_unlock(&xpon->prov_lock);
		return -ESTALE;
	}
	/* The rules go first, as they refer to the GEM ports. */
	xa_for_each_marked(&xpon->rules, idx, rule, XPON_MARK_STALE) {
		if (rule->offloaded)
			xpon_rule_hw_program(xpon, rule, false);
		xa_erase(&xpon->rules, idx);
		kfree(rule);
	}
	xa_for_each_marked(&xpon->gems, idx, entry, XPON_MARK_STALE) {
		gem = *entry;
		gem.session = session;
		mutex_unlock(&xpon->prov_lock);
		xpon_gem_set(xpon, &gem, false);
		mutex_lock(&xpon->prov_lock);
	}
	mutex_unlock(&xpon->prov_lock);

	xpon_queue_event(xpon, XPON_EVENT_RULE);
	return 0;
}
