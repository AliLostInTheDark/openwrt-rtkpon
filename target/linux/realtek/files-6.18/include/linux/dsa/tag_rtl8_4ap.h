/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _NET_DSA_TAG_RTL8_4AP_H
#define _NET_DSA_TAG_RTL8_4AP_H

#include <linux/bitfield.h>
#include <linux/skbuff.h>
#include <linux/types.h>

/*
 * The frames of a PON port belong to a stream, which is a GEM port or the
 * OMCC. The switch only takes the stream of a frame from the CPU when the GMAC
 * inserts the tag. The PON driver therefore sends these frames without a tag to
 * the conduit, and the port ID of their METADATA_HW_PORT_MUX has the port and
 * the stream.
 */
#define RTL8_4AP_META_PORT		GENMASK(11, 8)
#define RTL8_4AP_META_STREAM		GENMASK(6, 0)

/**
 * struct rtl8_4ap_pon_handler - receiver of the frames of a PON port
 * @port: number of the switch port
 * @rcv: called in softirq context for a frame of a stream other than 0 or an
 *	OMCI message. The tag is removed and skb->data is behind the Ethernet
 *	header. Returns true if the frame needs no more processing. The caller
 *	keeps its reference.
 */
struct rtl8_4ap_pon_handler {
	u8 port;
	bool (*rcv)(struct rtl8_4ap_pon_handler *handler, struct sk_buff *skb,
		    u8 stream, bool omci);
};

struct rtl8_4ap_tagger_data {
	struct rtl8_4ap_pon_handler __rcu *pon;
};

#endif /* _NET_DSA_TAG_RTL8_4AP_H */
