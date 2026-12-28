// SPDX-License-Identifier: GPL-2.0-only
/*
 * Record of what the OLT or the ONU has refused.
 *
 * When a service does not come up, the message that was refused is usually
 * long gone from the log. Keep one entry for each kind of refusal, with a
 * count, the time of the first and the last one, and the last message. The
 * record is always on and survives a new registration, so that nothing has to
 * be reproduced.
 */

#include <linux/timekeeping.h>
#include <linux/string.h>
#include <linux/unaligned.h>

#include <net/xpon.h>
#include <net/xpon/diag.h>

#include "internal.h"

#define OMCI_MT_MASK		0x1f
#define OMCI_MT_SET		8
#define OMCI_MT_GET		9
#define OMCI_MT_MIB_RESET	15
#define OMCI_DEV_BASELINE	0x0a
#define OMCI_RC_ATTR_FAILED	9

/* Message types whose response carries a result code, G.988 11.2.2. */
#define OMCI_MT_WITH_RESULT						\
	(BIT(4) | BIT(6) | BIT(8) | BIT(9) | BIT(15) | GENMASK(26, 18) |	\
	 BIT(28) | BIT(29))

/* Only the same refusal for the same object is counted together. */
static bool xpon_reject_same(const struct xpon_reject *a,
			     const struct xpon_reject *b)
{
	return a->count && a->by == b->by && a->layer == b->layer &&
	       a->id == b->id && a->detail == b->detail && a->err == b->err &&
	       !strcmp(a->reason, b->reason);
}

/* Keep the refused message, or its start if it is an extended OMCI message. */
void xpon_reject_set_msg(struct xpon_reject *r, const void *msg, size_t len)
{
	r->msg_len = min_t(size_t, len, sizeof(r->msg));
	memcpy(r->msg, msg, r->msg_len);
}

/**
 * xpon_report_reject() - record a refusal
 * @xpon: the PON device
 * @in: what was refused; the count and the times are filled in here
 *
 * Context: any.
 */
void xpon_report_reject(struct xpon_device *xpon, const struct xpon_reject *in)
{
	struct xpon_reject *r, *slot = xpon->rejects;
	u64 now = ktime_get_boottime_ns();
	unsigned long flags;

	spin_lock_irqsave(&xpon->reject_lock, flags);
	for (r = xpon->rejects; r < xpon->rejects + XPON_MAX_REJECTS; r++) {
		if (xpon_reject_same(r, in)) {
			slot = r;
			goto found;
		}
		/* A free entry has a time of 0, so it goes before the oldest. */
		if (r->last_ns < slot->last_ns)
			slot = r;
	}
	*slot = *in;
	slot->count = 0;
	slot->first_ns = now;
found:
	slot->count++;
	slot->mask |= in->mask;
	slot->msg_len = in->msg_len;
	memcpy(slot->msg, in->msg, sizeof(slot->msg));
	slot->last_ns = now;
	spin_unlock_irqrestore(&xpon->reject_lock, flags);

	xpon_diag_reject(xpon, in);
	xpon_queue_event(xpon, XPON_EVENT_REJECT);
}
EXPORT_SYMBOL_GPL(xpon_report_reject);

/* Find the request for the answer @pdu, by the transaction identifier. */
static void xpon_reject_set_request(struct xpon_device *xpon,
				    struct xpon_reject *r, const u8 *pdu)
{
	unsigned long flags;

	spin_lock_irqsave(&xpon->reject_lock, flags);
	if (xpon->omci_request_len && !memcmp(xpon->omci_request, pdu, 2))
		xpon_reject_set_msg(r, xpon->omci_request,
				    xpon->omci_request_len);
	spin_unlock_irqrestore(&xpon->reject_lock, flags);
}

/* The ONU has answered a request of the OLT with a result other than success. */
void xpon_reject_check_omci_tx(struct xpon_device *xpon, const u8 *pdu,
			       size_t len)
{
	struct xpon_reject r = {
		.by = XPON_UAPI_REJECT_BY_ONU,
		.layer = XPON_UAPI_REJECT_OMCI,
		.reason = "result code",
	};
	unsigned int pos;

	if (len < 11)
		return;
	r.detail = pdu[2] & OMCI_MT_MASK;
	if (!(OMCI_MT_WITH_RESULT & BIT(r.detail)))
		return;

	/* The extended format has the length before the contents. */
	pos = pdu[3] == OMCI_DEV_BASELINE ? 8 : 10;
	r.err = pdu[pos];
	if (!r.err)
		return;
	r.id = get_unaligned_be32(&pdu[4]);

	/* Masks of the attributes that are not supported and that failed. */
	if (r.err == OMCI_RC_ATTR_FAILED) {
		if (r.detail == OMCI_MT_GET && pdu[3] == OMCI_DEV_BASELINE)
			pos += 28;
		else if (r.detail == OMCI_MT_GET)
			pos += 3;
		else if (r.detail == OMCI_MT_SET)
			pos += 1;
		else
			pos = len;
		if (pos + 4 <= len)
			r.mask = get_unaligned_be32(&pdu[pos]);
	}
	xpon_reject_set_request(xpon, &r, pdu);
	xpon_report_reject(xpon, &r);
}

/*
 * The OLT resets the MIB once when it takes the ONU into service. When it does
 * so again on the same OMCC, it does not agree with what it has read or set.
 */
void xpon_reject_check_omci_rx(struct xpon_device *xpon, const u8 *pdu,
			       size_t len)
{
	struct xpon_reject r = {
		.by = XPON_UAPI_REJECT_BY_OLT,
		.layer = XPON_UAPI_REJECT_OMCI,
		.id = 2 << 16,
		.detail = OMCI_MT_MIB_RESET,
		.reason = "MIB reset repeated",
	};
	struct xpon_omcc omcc;
	unsigned long flags;

	spin_lock_irqsave(&xpon->reject_lock, flags);
	xpon->omci_request_len = min_t(size_t, len, sizeof(xpon->omci_request));
	memcpy(xpon->omci_request, pdu, xpon->omci_request_len);
	spin_unlock_irqrestore(&xpon->reject_lock, flags);

	if (len < 8 || (pdu[2] & OMCI_MT_MASK) != OMCI_MT_MIB_RESET)
		return;
	xpon_omcc_get(xpon, &omcc);
	if (xchg(&xpon->mib_reset_session, omcc.generation) == omcc.generation) {
		xpon_reject_set_msg(&r, pdu, len);
		xpon_report_reject(xpon, &r);
	}
}

bool xpon_reject_get(struct xpon_device *xpon, unsigned int idx,
		     struct xpon_reject *out)
{
	unsigned long flags;

	spin_lock_irqsave(&xpon->reject_lock, flags);
	*out = xpon->rejects[idx];
	spin_unlock_irqrestore(&xpon->reject_lock, flags);
	return out->count;
}

void xpon_rejects_clear(struct xpon_device *xpon)
{
	unsigned long flags;

	spin_lock_irqsave(&xpon->reject_lock, flags);
	memset(xpon->rejects, 0, sizeof(xpon->rejects));
	spin_unlock_irqrestore(&xpon->reject_lock, flags);
}
