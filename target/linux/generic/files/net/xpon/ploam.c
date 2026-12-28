// SPDX-License-Identifier: GPL-2.0-only
/*
 * Activation of a GPON ONU, ITU-T G.984.3 clause 10
 *
 * The OLT activates the ONU with the PLOAM messages of clause 9. The MAC driver
 * passes them to xpon_ploam_rx() and carries out the result with the callbacks
 * of struct xpon_ploam_hw_ops.
 */

#include <linux/bob.h>
#include <linux/export.h>
#include <linux/jiffies.h>
#include <linux/random.h>
#include <linux/ratelimit.h>
#include <linux/string.h>
#include <linux/unaligned.h>
#include <linux/workqueue.h>
#include <net/xpon/diag.h>

#include "internal.h"

/* Time for the serial number and the ranging, and time for a Popup */
#define PLOAM_TO1_MS			10000
#define PLOAM_TO2_MS			100

/*
 * An OLT that has dropped the ONU does not always send Deactivate_ONU-ID. It
 * stops the grants, and the ONU would stay in O5 for good. An idle ONU still
 * gets grants for its OMCC. Each exit in a row doubles the timeout.
 */
#define PLOAM_GRANT_POLL_MS		1000
#define PLOAM_GRANT_TIMEOUT_MS		10000
#define PLOAM_GRANT_MAX_SHIFT		5

/*
 * Some OLTs keep refusing an ONU right after the ranging, and only accept it
 * again after it was silent for a while.
 */
#define PLOAM_QUICK_DEACTIVATE_MS	60000
#define PLOAM_BACKOFF_MS		60000

/*
 * An OLT can ban a serial number that it does not know. Wait for user space to
 * set the real one, but not forever.
 */
#define PLOAM_SERIAL_WAIT_MS		60000

#define PLOAM_ALL_STATES		GENMASK(GPON_O7_EMERGENCY_STOP, \
						GPON_O1_INITIAL)

/*
 * Translate the state of G.984.3 to the one that user space sees, which is the
 * same for GPON and EPON.
 */
static enum xpon_registration_state ploam_registration(enum gpon_state state)
{
	switch (state) {
	case GPON_O2_STANDBY:
	case GPON_O3_SERIAL_NUMBER:
		return XPON_REGISTRATION_DISCOVERY;
	case GPON_O4_RANGING:
		return XPON_REGISTRATION_RANGING;
	case GPON_O5_OPERATION:
		return XPON_REGISTRATION_OPERATIONAL;
	case GPON_O6_POPUP:
		return XPON_REGISTRATION_POPUP;
	case GPON_O7_EMERGENCY_STOP:
		return XPON_REGISTRATION_EMERGENCY_STOP;
	default:
		return XPON_REGISTRATION_DOWN;
	}
}

/*
 * Record a message that the OLT or the ONU has refused, see reject.c. A timeout
 * has no message.
 */
static void ploam_reject(struct xpon_device *xpon, u8 by,
			 const struct gpon_ploam_msg *msg, int err,
			 const char *reason)
{
	struct xpon_reject r = {
		.by = by,
		.layer = XPON_UAPI_REJECT_PLOAM,
		.detail = xpon->ploam.state,
		.err = err,
	};

	if (msg) {
		r.id = msg->msg_id;
		xpon_reject_set_msg(&r, msg, sizeof(*msg));
	}
	strscpy(r.reason, reason);
	xpon_report_reject(xpon, &r);
}

/*
 * Turn the transmitter on or off. The laser goes on before the MAC and off
 * after it, so that no burst of the MAC meets a laser that is still changing.
 *
 * With "transmit" off in the configuration, the ONU only listens.
 */
static void ploam_enable_tx(struct xpon_device *xpon, bool enable)
{
	struct bob_device *bob = xpon_active_bob(xpon);
	int ret;

	if (!enable) {
		if (xpon->phy)
			xpon_phy_set_tx_enable(xpon->phy, false);
		if (bob)
			bob_tx_enable(bob, false);
		return;
	}

	if (!READ_ONCE(xpon->cfg.transmit))
		return;

	if (bob)
		bob_tx_enable(bob, true);
	if (xpon->phy)
		xpon_phy_set_tx_enable(xpon->phy, true);
	if (!bob)
		return;

	/* A laser driver can take the disabled transmitter for a fault */
	ret = bob_tx_rearm(bob);
	if (ret && ret != -EOPNOTSUPP)
		dev_warn(xpon->parent, "pon%u: cannot rearm the laser: %d\n",
			 xpon->id, ret);
}

/* Each state has at most one timeout, so they share a timer. */
static void ploam_set_timer(struct xpon_ploam_state *p, unsigned int ms)
{
	p->expires = jiffies + msecs_to_jiffies(ms);
	mod_delayed_work(system_wq, &p->timer, msecs_to_jiffies(ms));
}

/*
 * An ONU that the OLT does not accept tries again every 10 seconds. Leave room
 * in the log for the other messages.
 */
static DEFINE_RATELIMIT_STATE(ploam_state_ratelimit, 10 * 60 * HZ, 30);

/*
 * Enter a state. This is the only place that changes it, so the transmitter,
 * the timer and the MAC always follow.
 *
 * The transmitter is off in O1 and O7 only. It stays on in O6, so that the ONU
 * can answer as soon as the signal is back. The MAC does not send without a
 * grant.
 */
static void ploam_set_state(struct xpon_device *xpon, enum gpon_state state)
{
	struct xpon_ploam_state *p = &xpon->ploam;
	enum gpon_state old = p->state;

	if (state == old)
		return;

	WRITE_ONCE(p->state, state);

	if (state == GPON_O1_INITIAL || state == GPON_O7_EMERGENCY_STOP)
		ploam_enable_tx(xpon, false);
	else if (old == GPON_O1_INITIAL || old == GPON_O7_EMERGENCY_STOP)
		ploam_enable_tx(xpon, true);

	xpon->ops->ploam_ops->state_changed(xpon, state);

	p->hold = PLOAM_HOLD_NONE;
	cancel_delayed_work(&p->timer);

	switch (state) {
	case GPON_O3_SERIAL_NUMBER:
	case GPON_O4_RANGING:
		ploam_set_timer(p, PLOAM_TO1_MS);
		break;
	case GPON_O5_OPERATION:
		p->o5_since = jiffies;
		p->grant_seen = jiffies;
		if (xpon->ops->ploam_ops->granted)
			ploam_set_timer(p, PLOAM_GRANT_POLL_MS);
		dev_info(xpon->parent,
			 "pon%u: GPON O5 operational (ONU-ID=%u)\n",
			 xpon->id, p->onu_id);
		break;
	case GPON_O6_POPUP:
		ploam_set_timer(p, PLOAM_TO2_MS);
		break;
	default:
		break;
	}

	if (old == GPON_O5_OPERATION &&
	    time_after_eq(jiffies, p->o5_since +
			  msecs_to_jiffies(PLOAM_QUICK_DEACTIVATE_MS)))
		p->quick_deactivates = 0;

	/* Log at the end, as a slow console must not delay the change */
	if (__ratelimit(&ploam_state_ratelimit))
		dev_info(xpon->parent, "pon%u: GPON O%u -> O%u\n",
			 xpon->id, old, state);

	xpon_diag_ploam_state(xpon, old, state, p->onu_id, p->eqd);
	xpon_report_registration(xpon, ploam_registration(state));
}

/* Without a downstream signal the ONU has to wait in O1. */
static void ploam_restart(struct xpon_device *xpon)
{
	bool signal;

	scoped_guard(spinlock_irqsave, &xpon->state_lock)
		signal = xpon->state.signal_detect;

	ploam_set_state(xpon, signal ? GPON_O2_STANDBY : GPON_O1_INITIAL);
}

/* Stay silent in O7 for a while, and then start over. */
static void ploam_hold(struct xpon_device *xpon, enum xpon_ploam_hold hold,
		       unsigned int ms)
{
	ploam_set_state(xpon, GPON_O7_EMERGENCY_STOP);
	xpon->ploam.hold = hold;
	ploam_set_timer(&xpon->ploam, ms);
}

/* Forget what the OLT has assigned. */
static void ploam_reset(struct xpon_device *xpon)
{
	struct xpon_ploam_state *p = &xpon->ploam;

	if (p->omcc_valid)
		xpon_report_omcc(xpon, p->onu_id, p->omcc_gem_port, false);

	WRITE_ONCE(p->onu_id, GPON_PLOAM_ONU_UNASSIGNED);
	p->omcc_valid = false;
	p->omcc_gem_port = 0;
	p->eqd = 0;
	p->key_index = 0;
	p->key_sent = false;
	p->key_switch_superframe = 0;
	p->copies = 0;
}

/*
 * Leave the PON and enter @state. The OLT assigns everything again after the
 * next ranging, so remove all services of this session, too.
 */
static void ploam_deactivate(struct xpon_device *xpon, enum gpon_state state)
{
	const struct xpon_ploam_hw_ops *hw = xpon->ops->ploam_ops;

	ploam_reset(xpon);
	hw->deactivate(xpon);
	hw->set_onu_id(xpon, GPON_PLOAM_ONU_UNASSIGNED);
	xpon_rules_clear_origin(xpon, XPON_UAPI_RULE_OMCI);
	xpon_status_clear_tables(xpon);
	ploam_set_state(xpon, state);
}

/* Watch over the grants in O5, see PLOAM_GRANT_TIMEOUT_MS. */
static void ploam_check_grants(struct xpon_device *xpon)
{
	struct xpon_ploam_state *p = &xpon->ploam;
	unsigned int timeout = PLOAM_GRANT_TIMEOUT_MS << p->ungranted;

	if (xpon->ops->ploam_ops->granted(xpon)) {
		p->grant_seen = jiffies;
		p->ungranted = 0;
	} else if (time_after(jiffies,
			      p->grant_seen + msecs_to_jiffies(timeout))) {
		if (p->ungranted < PLOAM_GRANT_MAX_SHIFT)
			p->ungranted++;
		ploam_reject(xpon, XPON_UAPI_REJECT_BY_OLT, NULL, -ETIMEDOUT,
			     "OLT grants no upstream time");
		dev_warn(xpon->parent,
			 "pon%u: no grant in O5 for %u s, ranging again\n",
			 xpon->id, timeout / 1000);
		ploam_deactivate(xpon, GPON_O2_STANDBY);
		return;
	}

	ploam_set_timer(p, PLOAM_GRANT_POLL_MS);
}

/*
 * Handle the timeout of the current state: TO1 in O3 and O4, TO2 in O6, the
 * check for grants in O5, and the end of a silence of the ONU itself in O7.
 */
static void ploam_timer(struct work_struct *work)
{
	struct xpon_ploam_state *p = container_of(work, struct xpon_ploam_state,
						  timer.work);
	struct xpon_device *xpon = container_of(p, struct xpon_device, ploam);

	guard(mutex)(&p->lock);

	/* The state can have changed while this waited for the lock */
	if (!p->active || time_before(jiffies, p->expires))
		return;

	switch (p->state) {
	case GPON_O3_SERIAL_NUMBER:
	case GPON_O4_RANGING:
		p->to1_failures++;
		ploam_reject(xpon, XPON_UAPI_REJECT_BY_OLT, NULL, -ETIMEDOUT,
			     p->state == GPON_O3_SERIAL_NUMBER ?
			     "OLT assigns no ONU-ID" :
			     "OLT does not finish the ranging");
		dev_info(xpon->parent, "pon%u: GPON TO1 expired in O%u\n",
			 xpon->id, p->state);
		ploam_deactivate(xpon, GPON_O2_STANDBY);
		break;
	case GPON_O5_OPERATION:
		ploam_check_grants(xpon);
		break;
	case GPON_O6_POPUP:
		ploam_reject(xpon, XPON_UAPI_REJECT_BY_OLT, NULL, -ETIMEDOUT,
			     "no Popup after the loss of signal");
		ploam_deactivate(xpon, GPON_O1_INITIAL);
		/* The signal can have come back in O6 */
		ploam_restart(xpon);
		break;
	case GPON_O7_EMERGENCY_STOP:
		if (p->hold != PLOAM_HOLD_NONE)
			ploam_restart(xpon);
		break;
	default:
		break;
	}
}

/* Send an upstream message @times times. The driver only queues it. */
static int ploam_send(struct xpon_device *xpon,
		      const struct gpon_ploam_msg *msg, int times)
{
	int ret;

	ret = xpon->ops->ploam_ops->send_upstream(xpon, msg, times);
	if (ret)
		return ret;

	xpon->ploam.tx_messages += times;
	xpon_diag_ploam_tx(xpon, msg, times);

	return 0;
}

/*
 * Acknowledge a message. The content is the identifier and the start of the
 * acknowledged message.
 *
 * The OLT sends such a message three times and gets an acknowledge for each
 * copy. ploam_is_copy() drops all but the first one, so send the three of them
 * here.
 */
static void ploam_ack(struct xpon_device *xpon,
		      const struct gpon_ploam_msg *msg)
{
	struct gpon_ploam_msg ack = {
		.onu_id = xpon->ploam.onu_id,
		.msg_id = GPON_PLOAM_UP_ACK,
	};

	ack.content[0] = msg->msg_id;
	memcpy(&ack.content[1], msg, GPON_PLOAM_CONTENT_LEN - 1);
	ploam_send(xpon, &ack, 3);
}

/* Alloc-IDs and Port-IDs are the upper 12 bits of two bytes. */
static u16 ploam_get_id(const u8 *data)
{
	return get_unaligned_be16(data) >> 4;
}

static bool ploam_is_own_serial(struct xpon_device *xpon, const u8 *serial)
{
	struct xpon_identity id;

	xpon_device_get_identity(xpon, &id);

	return !memcmp(serial, id.serial_number, XPON_SN_LEN);
}

/*
 * Upstream_Overhead: how a burst has to look like. The ONU may send from now
 * on, so it goes on to O3.
 */
static void ploam_upstream_overhead(struct xpon_device *xpon,
				    const struct gpon_ploam_msg *msg)
{
	const struct gpon_burst_overhead overhead = {
		.guard_bits = msg->content[0],
		.t1_bits = msg->content[1],
		.t2_bits = msg->content[2],
		.t3_pattern = msg->content[3],
		.delimiter = { msg->content[4], msg->content[5],
			       msg->content[6] },
		.delay_valid = msg->content[7] & BIT(5),
		.delay = get_unaligned_be16(&msg->content[8]),
	};

	ploam_set_state(xpon, GPON_O2_STANDBY);

	/* There is nothing to answer the OLT with */
	if (!READ_ONCE(xpon->cfg.transmit))
		return;

	if (xpon->ops->ploam_ops->set_overhead(xpon, &overhead)) {
		ploam_reject(xpon, XPON_UAPI_REJECT_BY_ONU, msg, -EIO,
			     "MAC refuses the burst overhead");
		return;
	}

	ploam_set_state(xpon, GPON_O3_SERIAL_NUMBER);
}

/*
 * Extended_Burst_Length: longer type 3 preambles, one for O3 and O4 and one for
 * O5.
 */
static void ploam_extended_burst_len(struct xpon_device *xpon,
				     const struct gpon_ploam_msg *msg)
{
	xpon->ops->ploam_ops->set_t3_preamble(xpon, msg->content[0],
					      msg->content[1]);
}

/*
 * Assign_ONU-ID: the OLT has found the serial number. The message is a
 * broadcast, so it also arrives for all other ONUs.
 */
static void ploam_assign_onu_id(struct xpon_device *xpon,
				const struct gpon_ploam_msg *msg)
{
	u8 onu_id = msg->content[0];

	if (!ploam_is_own_serial(xpon, &msg->content[1])) {
		/* The serial number of another subscriber is not for the log */
		dev_info_ratelimited(xpon->parent,
				     "pon%u: ONU-ID %u is for another ONU (vendor %4pE)\n",
				     xpon->id, onu_id, &msg->content[1]);
		return;
	}

	WRITE_ONCE(xpon->ploam.onu_id, onu_id);
	xpon->ops->ploam_ops->set_onu_id(xpon, onu_id);
	ploam_set_state(xpon, GPON_O4_RANGING);
}

/*
 * Change the equalization delay of an ONU that is in O5, without a new ranging.
 */
static void ploam_adjust_eqd(struct xpon_device *xpon, u32 eqd)
{
	struct xpon_ploam_state *p = &xpon->ploam;
	u32 old = p->eqd;

	p->eqd = eqd;
	xpon->ops->ploam_ops->adjust_eqd(xpon, eqd);
	/* A slow console must not delay the change */
	if (eqd != old)
		dev_info_ratelimited(xpon->parent,
				     "pon%u: equalization delay %u (%+d)\n",
				     xpon->id, eqd, (int)(eqd - old));
}

/*
 * Ranging_Time: the equalization delay. It ends the ranging in O4, and is a
 * correction in O5.
 */
static void ploam_ranging_time(struct xpon_device *xpon,
			       const struct gpon_ploam_msg *msg)
{
	struct xpon_ploam_state *p = &xpon->ploam;
	u32 eqd = get_unaligned_be32(&msg->content[1]);

	/* This is for the protection path */
	if (msg->content[0] & BIT(0))
		return;

	if (p->state == GPON_O5_OPERATION) {
		ploam_adjust_eqd(xpon, eqd);
		return;
	}

	p->eqd = eqd;
	xpon->ops->ploam_ops->set_eqd(xpon, eqd);
	ploam_set_state(xpon, GPON_O5_OPERATION);
}

/*
 * Ranging_Adjustment: a correction relative to the current delay. Bit 1 is the
 * sign. The result does not go below 0.
 */
static void ploam_ranging_adjustment(struct xpon_device *xpon,
				     const struct gpon_ploam_msg *msg)
{
	u32 delta = get_unaligned_be32(&msg->content[1]);
	u32 eqd = xpon->ploam.eqd;

	if (msg->content[0] & BIT(0))
		return;

	if (msg->content[0] & BIT(1))
		eqd -= min(eqd, delta);
	else
		eqd += delta;
	ploam_adjust_eqd(xpon, eqd);
}

/*
 * Deactivate_ONU-ID: the OLT does not want this ONU at the moment. It starts
 * over in O2, but see PLOAM_BACKOFF_MS.
 */
static void ploam_deactivate_onu_id(struct xpon_device *xpon,
				    const struct gpon_ploam_msg *msg)
{
	struct xpon_ploam_state *p = &xpon->ploam;

	ploam_reject(xpon, XPON_UAPI_REJECT_BY_OLT, msg, 0,
		     "OLT deactivates the ONU");
	dev_info(xpon->parent, "pon%u: OLT deactivates the ONU in O%u\n",
		 xpon->id, p->state);

	if (p->state == GPON_O5_OPERATION &&
	    time_before(jiffies, p->o5_since +
			msecs_to_jiffies(PLOAM_QUICK_DEACTIVATE_MS)) &&
	    ++p->quick_deactivates >= 2) {
		p->quick_deactivates = 0;
		dev_warn(xpon->parent,
			 "pon%u: deactivated twice right after O5, silent for %u s\n",
			 xpon->id, PLOAM_BACKOFF_MS / 1000);
		ploam_deactivate(xpon, GPON_O7_EMERGENCY_STOP);
		ploam_hold(xpon, PLOAM_HOLD_BACKOFF, PLOAM_BACKOFF_MS);
		return;
	}

	if (p->state >= GPON_O4_RANGING)
		ploam_deactivate(xpon, GPON_O2_STANDBY);
}

/*
 * Carry out both forms of Disable_Serial_Number. A disabled ONU has to stay in
 * O7, also after a power cycle. This is not done here: after a restart it
 * answers the OLT, which disables it again.
 */
static void ploam_disable_serial(struct xpon_device *xpon,
				 const struct gpon_ploam_msg *msg, bool disable)
{
	struct xpon_ploam_state *p = &xpon->ploam;

	if (!disable) {
		if (p->state == GPON_O7_EMERGENCY_STOP)
			ploam_set_state(xpon, GPON_O2_STANDBY);
		return;
	}

	ploam_reject(xpon, XPON_UAPI_REJECT_BY_OLT, msg, 0,
		     "OLT disables the serial number");
	dev_warn(xpon->parent, "pon%u: OLT disables the ONU\n", xpon->id);
	ploam_deactivate(xpon, GPON_O7_EMERGENCY_STOP);
	/* Only the OLT ends this, also if the ONU was silent on its own */
	p->hold = PLOAM_HOLD_NONE;
	cancel_delayed_work(&p->timer);
}

/* Disable_Serial_Number: for one ONU, or for all of them. */
static void ploam_disable_sn(struct xpon_device *xpon,
			     const struct gpon_ploam_msg *msg)
{
	bool own = ploam_is_own_serial(xpon, &msg->content[1]);

	switch (msg->content[0]) {
	case GPON_PLOAM_DISABLE_DENIED:
		if (!own)
			break;
		fallthrough;
	case GPON_PLOAM_DISABLE_DENIED_ALL:
		ploam_disable_serial(xpon, msg, true);
		break;
	case GPON_PLOAM_DISABLE_PARTICIPATE:
		if (!own)
			break;
		fallthrough;
	case GPON_PLOAM_DISABLE_PARTICIPATE_ALL:
		ploam_disable_serial(xpon, msg, false);
		break;
	}
}

/*
 * A form of the same message that some OLTs send with another identifier and
 * other codes.
 */
static void ploam_disable_sn_vendor(struct xpon_device *xpon,
				    const struct gpon_ploam_msg *msg)
{
	if (!ploam_is_own_serial(xpon, &msg->content[1]))
		return;

	switch (msg->content[0]) {
	case GPON_PLOAM_VENDOR_DENIED:
		ploam_disable_serial(xpon, msg, true);
		break;
	case GPON_PLOAM_VENDOR_PARTICIPATE:
	case GPON_PLOAM_VENDOR_PARTICIPATE_ALT:
		ploam_disable_serial(xpon, msg, false);
		break;
	}
}

/* Request_Password: the OLT can identify the subscriber by it. */
static void ploam_request_password(struct xpon_device *xpon,
				   const struct gpon_ploam_msg *msg)
{
	struct gpon_ploam_msg reply = {
		.onu_id = xpon->ploam.onu_id,
		.msg_id = GPON_PLOAM_UP_PASSWORD,
	};
	struct xpon_identity id;

	xpon_device_get_identity(xpon, &id);
	memcpy(reply.content, id.password, XPON_PASSWORD_LEN);
	ploam_send(xpon, &reply, 3);
}

/*
 * Configure_Port-ID: the GEM port of the OMCC. If the OLT moves it, the old
 * port becomes free for a service.
 */
static void ploam_configure_port_id(struct xpon_device *xpon,
				    const struct gpon_ploam_msg *msg)
{
	struct xpon_ploam_state *p = &xpon->ploam;
	bool activate = msg->content[0] & BIT(0);
	u16 port_id = ploam_get_id(&msg->content[1]);
	int ret = 0;

	if (xpon->ops->set_omcc)
		ret = xpon->ops->set_omcc(xpon, port_id, activate);
	if (ret) {
		ploam_reject(xpon, XPON_UAPI_REJECT_BY_ONU, msg, ret,
			     "MAC refuses the OMCC");
		return;
	}

	if (p->omcc_valid && (!activate || p->omcc_gem_port != port_id)) {
		struct xpon_gem_info old = { .gem_port_id = p->omcc_gem_port };

		xpon_gem_set(xpon, &old, false);
	}

	xpon_report_omcc(xpon, p->onu_id, port_id, activate);
	p->omcc_gem_port = activate ? port_id : 0;
	p->omcc_valid = activate;
	ploam_ack(xpon, msg);
}

/*
 * Assign_Alloc-ID: the OLT gives a T-CONT to the ONU, or takes it back. OMCI
 * tells later what it is used for.
 *
 * The message is acknowledged even if the MAC refuses the T-CONT. The OLT would
 * only repeat it, and the refusal is in the record.
 */
static void ploam_assign_alloc_id(struct xpon_device *xpon,
				  const struct gpon_ploam_msg *msg)
{
	u16 alloc_id = ploam_get_id(&msg->content[0]);
	int ret = 0;

	/* The Alloc-ID of the OMCC comes with the ONU-ID */
	if (alloc_id != xpon->ploam.onu_id) {
		switch (msg->content[2]) {
		case GPON_PLOAM_ALLOC_GEM:
			ret = xpon_tcont_set(xpon, alloc_id, 0, 0, true);
			break;
		case GPON_PLOAM_ALLOC_DEALLOCATE:
			ret = xpon_tcont_set(xpon, alloc_id, 0, 0, false);
			break;
		default:
			ret = -EOPNOTSUPP;
			break;
		}
	}
	if (ret)
		ploam_reject(xpon, XPON_UAPI_REJECT_BY_ONU, msg, ret,
			     "T-CONT not set up");
	ploam_ack(xpon, msg);
}

/* Encrypted_Port-ID: a GEM port whose downstream frames are encrypted. */
static void ploam_encrypted_port_id(struct xpon_device *xpon,
				    const struct gpon_ploam_msg *msg)
{
	struct xpon_ploam_state *p = &xpon->ploam;
	struct xpon_crypto_port_info port = {
		.port_id = ploam_get_id(&msg->content[1]),
		.port_type = XPON_ENDPOINT_GEM,
		.key_index = p->key_index,
	};
	bool encrypted = (msg->content[0] & 0x3) == 0x3;
	int ret = 0;

	/*
	 * An ALCL OLT also announces Port-ID 0 with its service ports. Leave it
	 * clear, unless it is the OMCC, as for ONU-ID 0. The OLT encrypts every
	 * OMCI message after the key switch, and without the key each one fails
	 * its CRC and goes unanswered.
	 */
	if (!port.port_id && (!p->omcc_valid || p->omcc_gem_port))
		encrypted = false;

	if (encrypted) {
		port.status = XPON_UAPI_CRYPTO_ACTIVE;
		port.mode = XPON_UAPI_CRYPTO_GPON_AES128_CTR;
		port.direction = XPON_UAPI_CRYPTO_DIR_DOWNSTREAM;
	}

	if (xpon->ops->set_port_crypto)
		ret = xpon->ops->set_port_crypto(xpon, &port);
	xpon_report_port_crypto(xpon, &port);
	if (ret)
		ploam_reject(xpon, XPON_UAPI_REJECT_BY_ONU, msg, ret,
			     "MAC refuses the encryption");
	ploam_ack(xpon, msg);
}

/*
 * Request_Key: send a new key in two parts of 8 bytes. It is not used before
 * the OLT sends Key_Switching_Time.
 */
static void ploam_request_key(struct xpon_device *xpon,
			      const struct gpon_ploam_msg *msg)
{
	struct xpon_ploam_state *p = &xpon->ploam;
	struct gpon_ploam_msg reply = {
		.onu_id = p->onu_id,
		.msg_id = GPON_PLOAM_UP_ENCRYPT_KEY,
	};
	u8 key[16];
	int i;

	if (xpon->ops->ploam_ops->generate_key(xpon, key))
		return;

	/*
	 * G.984.3 12.3: Key_Index is incremented for each key, so that the OLT
	 * can tell a new key from a repeated one.
	 */
	reply.content[0] = p->key_index++;
	p->key_exchanges++;
	p->key_sent = true;

	for (i = 0; i < 2; i++) {
		reply.content[1] = i;
		memcpy(&reply.content[2], &key[i * 8], 8);
		ploam_send(xpon, &reply, 3);
	}
	memzero_explicit(key, sizeof(key));

	scoped_guard(mutex, &xpon->prov_lock) {
		xpon->crypto.mode = XPON_UAPI_CRYPTO_GPON_AES128_CTR;
		xpon->crypto.state = XPON_UAPI_CRYPTO_PENDING;
		xpon->crypto.active_key_index = reply.content[0];
		xpon->crypto.key_exchanges = p->key_exchanges;
	}
	xpon_queue_event(xpon, XPON_EVENT_CRYPTO);
}

/* Key_Switching_Time: the superframe from which on the OLT uses the new key. */
static void ploam_key_switching_time(struct xpon_device *xpon,
				     const struct gpon_ploam_msg *msg)
{
	struct xpon_ploam_state *p = &xpon->ploam;
	u32 superframe = get_unaligned_be32(msg->content) & GENMASK(29, 0);

	if (!p->key_sent) {
		ploam_reject(xpon, XPON_UAPI_REJECT_BY_ONU, msg,
			     -ENOKEY, "no key to switch to");
		ploam_ack(xpon, msg);
		return;
	}

	p->key_switch_superframe = superframe;
	xpon->ops->ploam_ops->set_key_switch_time(xpon, superframe);

	scoped_guard(mutex, &xpon->prov_lock) {
		xpon->crypto.mode = XPON_UAPI_CRYPTO_GPON_AES128_CTR;
		xpon->crypto.state = XPON_UAPI_CRYPTO_ACTIVE;
		xpon->crypto.key_switch_superframe = superframe;
	}
	xpon_queue_event(xpon, XPON_EVENT_CRYPTO);
	ploam_ack(xpon, msg);
}

/*
 * Popup: the signal is back within TO2. A broadcast asks for a new ranging, a
 * message to this ONU lets it go on with the delay it has.
 */
static void ploam_popup(struct xpon_device *xpon,
			const struct gpon_ploam_msg *msg)
{
	ploam_set_state(xpon, msg->onu_id == GPON_PLOAM_ONU_BCAST ?
			      GPON_O4_RANGING : GPON_O5_OPERATION);
}

static void ploam_swift_popup(struct xpon_device *xpon,
			      const struct gpon_ploam_msg *msg)
{
	ploam_set_state(xpon, GPON_O5_OPERATION);
}

enum ploam_dest {
	PLOAM_TO_ANY,
	PLOAM_TO_ONU,
	PLOAM_TO_ALL,
};

/**
 * struct ploam_handler - what to do with a downstream message
 * @msg_id: identifier of the message
 * @dest: the ONU-ID this message is sent to
 * @states: bit mask of the states in which the ONU takes the message
 * @handle: carries out the message
 */
struct ploam_handler {
	u8 msg_id;
	u8 dest;
	u8 states;
	void (*handle)(struct xpon_device *xpon,
		       const struct gpon_ploam_msg *msg);
};

/* The messages with ploam_ack() ask for nothing that the ONU has to do. */
static const struct ploam_handler ploam_handlers[] = {
	{ GPON_PLOAM_DOWN_UPSTREAM_OVERHEAD, PLOAM_TO_ALL,
	  BIT(GPON_O1_INITIAL) | BIT(GPON_O2_STANDBY),
	  ploam_upstream_overhead },
	{ GPON_PLOAM_DOWN_ASSIGN_ONU_ID, PLOAM_TO_ALL,
	  BIT(GPON_O3_SERIAL_NUMBER), ploam_assign_onu_id },
	{ GPON_PLOAM_DOWN_RANGING_TIME, PLOAM_TO_ONU,
	  BIT(GPON_O4_RANGING) | BIT(GPON_O5_OPERATION), ploam_ranging_time },
	{ GPON_PLOAM_DOWN_DEACTIVATE_ONU_ID, PLOAM_TO_ANY,
	  PLOAM_ALL_STATES & ~BIT(GPON_O7_EMERGENCY_STOP),
	  ploam_deactivate_onu_id },
	{ GPON_PLOAM_DOWN_DISABLE_SN, PLOAM_TO_ANY, PLOAM_ALL_STATES,
	  ploam_disable_sn },
	{ GPON_PLOAM_DOWN_CONFIGURE_VP_VC, PLOAM_TO_ONU,
	  BIT(GPON_O5_OPERATION), ploam_ack },
	{ GPON_PLOAM_DOWN_ENCRYPTED_PORT_ID, PLOAM_TO_ONU,
	  BIT(GPON_O5_OPERATION), ploam_encrypted_port_id },
	{ GPON_PLOAM_DOWN_REQUEST_PASSWORD, PLOAM_TO_ANY,
	  BIT(GPON_O4_RANGING) | BIT(GPON_O5_OPERATION),
	  ploam_request_password },
	{ GPON_PLOAM_DOWN_ASSIGN_ALLOC_ID, PLOAM_TO_ONU,
	  BIT(GPON_O5_OPERATION), ploam_assign_alloc_id },
	{ GPON_PLOAM_DOWN_POPUP, PLOAM_TO_ANY, BIT(GPON_O6_POPUP),
	  ploam_popup },
	{ GPON_PLOAM_DOWN_REQUEST_KEY, PLOAM_TO_ONU, BIT(GPON_O5_OPERATION),
	  ploam_request_key },
	{ GPON_PLOAM_DOWN_CONFIGURE_PORT_ID, PLOAM_TO_ONU,
	  BIT(GPON_O5_OPERATION), ploam_configure_port_id },
	{ GPON_PLOAM_DOWN_PEE, PLOAM_TO_ONU, BIT(GPON_O5_OPERATION),
	  ploam_ack },
	{ GPON_PLOAM_DOWN_CHANGE_POWER_LEVEL, PLOAM_TO_ONU,
	  BIT(GPON_O5_OPERATION), ploam_ack },
	{ GPON_PLOAM_DOWN_PST, PLOAM_TO_ONU, BIT(GPON_O5_OPERATION),
	  ploam_ack },
	{ GPON_PLOAM_DOWN_BER_INTERVAL, PLOAM_TO_ONU, BIT(GPON_O5_OPERATION),
	  ploam_ack },
	{ GPON_PLOAM_DOWN_KEY_SWITCHING_TIME, PLOAM_TO_ANY,
	  BIT(GPON_O5_OPERATION), ploam_key_switching_time },
	{ GPON_PLOAM_DOWN_EXTENDED_BURST_LEN, PLOAM_TO_ALL,
	  BIT(GPON_O3_SERIAL_NUMBER), ploam_extended_burst_len },
	{ GPON_PLOAM_DOWN_PON_ID, PLOAM_TO_ONU, BIT(GPON_O5_OPERATION),
	  ploam_ack },
	{ GPON_PLOAM_DOWN_SWIFT_POPUP, PLOAM_TO_ANY, BIT(GPON_O6_POPUP),
	  ploam_swift_popup },
	{ GPON_PLOAM_DOWN_RANGING_ADJUSTMENT, PLOAM_TO_ONU,
	  BIT(GPON_O5_OPERATION), ploam_ranging_adjustment },
	{ GPON_PLOAM_DOWN_SLEEP_ALLOW, PLOAM_TO_ONU, BIT(GPON_O5_OPERATION),
	  ploam_ack },
	{ GPON_PLOAM_DOWN_DISABLE_SN_VENDOR, PLOAM_TO_ANY, PLOAM_ALL_STATES,
	  ploam_disable_sn_vendor },
};

static const struct ploam_handler *ploam_find_handler(u8 msg_id)
{
	unsigned int i;

	for (i = 0; i < ARRAY_SIZE(ploam_handlers); i++)
		if (ploam_handlers[i].msg_id == msg_id)
			return &ploam_handlers[i];

	return NULL;
}

/*
 * Tell if this is a copy of the message before. The OLT sends the important
 * messages three times in a row, because it gets no answer to some of them. The
 * fourth one in a row counts as a new message.
 *
 * The end of a Ranging_Time message is not defined, and it can differ in each
 * copy.
 */
static bool ploam_is_copy(struct xpon_ploam_state *p,
			  const struct gpon_ploam_msg *msg)
{
	size_t len = sizeof(*msg);
	bool same;

	if (msg->msg_id == GPON_PLOAM_DOWN_RANGING_TIME)
		len = offsetof(struct gpon_ploam_msg, content[5]);

	same = p->copies && !memcmp(msg, &p->last_msg, len);
	p->copies = same ? p->copies % 3 + 1 : 1;
	p->last_msg = *msg;

	return p->copies != 1;
}

static const char *ploam_hold_reason(enum xpon_ploam_hold hold)
{
	switch (hold) {
	case PLOAM_HOLD_SERIAL:
		return "serial number not set";
	case PLOAM_HOLD_BACKOFF:
		return "upstream held off";
	default:
		return "emergency stop";
	}
}

/**
 * xpon_ploam_rx() - handle a downstream PLOAM message
 * @xpon: the PON device
 * @msg: the message, with a correct CRC
 */
void xpon_ploam_rx(struct xpon_device *xpon, const struct gpon_ploam_msg *msg)
{
	struct xpon_ploam_state *p = &xpon->ploam;
	const struct ploam_handler *h;
	bool broadcast;

	guard(mutex)(&p->lock);

	if (!p->active) {
		p->rx_drops++;
		return;
	}
	p->rx_messages++;

	/* Fillers, and a mask that G.984.3 no longer uses */
	if (msg->msg_id == GPON_PLOAM_DOWN_NO_MESSAGE ||
	    msg->msg_id == GPON_PLOAM_DOWN_SERIAL_NUMBER_MASK)
		return;

	broadcast = msg->onu_id == GPON_PLOAM_ONU_BCAST;
	if ((!broadcast && msg->onu_id != p->onu_id) || ploam_is_copy(p, msg))
		return;

	xpon_diag_ploam_rx(xpon, p->state, msg);

	h = ploam_find_handler(msg->msg_id);
	if (p->state == GPON_O7_EMERGENCY_STOP &&
	    !(h && h->states & BIT(GPON_O7_EMERGENCY_STOP))) {
		p->rx_rejected++;
		ploam_reject(xpon, XPON_UAPI_REJECT_BY_ONU, msg, -EPERM,
			     ploam_hold_reason(p->hold));
		return;
	}
	if (!h) {
		p->rx_drops++;
		ploam_reject(xpon, XPON_UAPI_REJECT_BY_ONU, msg,
			     -EOPNOTSUPP, "unknown message type");
		return;
	}

	if ((h->dest == PLOAM_TO_ONU && broadcast) ||
	    (h->dest == PLOAM_TO_ALL && !broadcast))
		return;

	if (!(h->states & BIT(p->state))) {
		if (h->dest == PLOAM_TO_ONU)
			ploam_reject(xpon, XPON_UAPI_REJECT_BY_ONU, msg,
				     -EPROTO, "not valid in this state");
		return;
	}

	h->handle(xpon, msg);
}
EXPORT_SYMBOL_GPL(xpon_ploam_rx);

/*
 * Follow the signal of the receiver. A loss in O5 leads to O6, which keeps all
 * services for TO2, so that a short interruption costs no new ranging. An ONU
 * that was not yet in O5 starts over in O1.
 */
void xpon_ploam_notify_signal(struct xpon_device *xpon, bool signal)
{
	struct xpon_ploam_state *p = &xpon->ploam;

	guard(mutex)(&p->lock);

	if (!p->active)
		return;

	if (signal) {
		if (p->state == GPON_O1_INITIAL)
			ploam_set_state(xpon, GPON_O2_STANDBY);
		return;
	}

	switch (p->state) {
	case GPON_O2_STANDBY:
		ploam_set_state(xpon, GPON_O1_INITIAL);
		break;
	case GPON_O3_SERIAL_NUMBER:
	case GPON_O4_RANGING:
		ploam_deactivate(xpon, GPON_O1_INITIAL);
		break;
	case GPON_O5_OPERATION:
		/* A Popup from before must not hide the next one */
		p->copies = 0;
		ploam_set_state(xpon, GPON_O6_POPUP);
		break;
	default:
		break;
	}
}

/* Called in hard irq context, while the capacitors still hold the supply. */
void xpon_ploam_notify_dying_gasp(struct xpon_device *xpon)
{
	struct xpon_ploam_state *p = &xpon->ploam;
	struct gpon_ploam_msg msg = {
		.onu_id = READ_ONCE(p->onu_id),
		.msg_id = GPON_PLOAM_UP_DYING_GASP,
	};

	if (!READ_ONCE(p->active) || READ_ONCE(p->state) != GPON_O5_OPERATION)
		return;

	xpon->ops->ploam_ops->send_upstream(xpon, &msg, 3);
}

/* The real serial number ends the wait for it. */
void xpon_ploam_serial_set(struct xpon_device *xpon)
{
	struct xpon_ploam_state *p = &xpon->ploam;

	guard(mutex)(&p->lock);

	if (p->active && p->hold == PLOAM_HOLD_SERIAL)
		ploam_restart(xpon);
}

void xpon_ploam_init(struct xpon_device *xpon)
{
	struct xpon_ploam_state *p = &xpon->ploam;

	mutex_init(&p->lock);
	INIT_DELAYED_WORK(&p->timer, ploam_timer);
	p->state = GPON_O1_INITIAL;
	p->onu_id = GPON_PLOAM_ONU_UNASSIGNED;
}

/*
 * Start the activation, called when the MAC runs. An ONU that has only a
 * generated serial number waits in O7, see PLOAM_SERIAL_WAIT_MS.
 */
void xpon_ploam_start(struct xpon_device *xpon)
{
	struct xpon_ploam_state *p = &xpon->ploam;
	bool generated;

	guard(mutex)(&p->lock);

	WRITE_ONCE(p->active, true);
	p->quick_deactivates = 0;
	p->ungranted = 0;

	/* Under the PLOAM lock, or xpon_ploam_serial_set() can come too early */
	scoped_guard(mutex, &xpon->cfg_lock)
		generated = xpon->cfg.sn_src == XPON_CFG_SRC_DEFAULT;

	if (generated) {
		dev_info(xpon->parent,
			 "pon%u: no serial number yet, silent for at most %u s\n",
			 xpon->id, PLOAM_SERIAL_WAIT_MS / 1000);
		ploam_hold(xpon, PLOAM_HOLD_SERIAL, PLOAM_SERIAL_WAIT_MS);
	} else {
		ploam_set_state(xpon, GPON_O2_STANDBY);
	}
}

/*
 * Stop the activation. Cancel the timer without the lock, which the timer
 * takes.
 */
void xpon_ploam_stop(struct xpon_device *xpon)
{
	struct xpon_ploam_state *p = &xpon->ploam;

	scoped_guard(mutex, &p->lock) {
		if (!p->active)
			return;
		WRITE_ONCE(p->active, false);
		WRITE_ONCE(p->state, GPON_O1_INITIAL);
		p->hold = PLOAM_HOLD_NONE;
		ploam_reset(xpon);
	}

	cancel_delayed_work_sync(&p->timer);
	xpon_report_registration(xpon, XPON_REGISTRATION_DOWN);
}

void xpon_ploam_get_status(struct xpon_device *xpon,
			   struct xpon_ploam_status *status)
{
	struct xpon_ploam_state *p = &xpon->ploam;

	guard(mutex)(&p->lock);

	*status = (struct xpon_ploam_status) {
		.state = p->state,
		.onu_id = p->onu_id == GPON_PLOAM_ONU_UNASSIGNED ?
			  0xffff : p->onu_id,
		.eqd = p->eqd,
		.to1_failures = p->to1_failures,
		.rx_messages = p->rx_messages,
		.tx_messages = p->tx_messages,
		.rx_drops = p->rx_drops,
		.rx_rejected = p->rx_rejected,
		.key_exchanges = p->key_exchanges,
		.key_switch_superframe = p->key_switch_superframe,
		.active_key_index = p->key_index,
	};
}
