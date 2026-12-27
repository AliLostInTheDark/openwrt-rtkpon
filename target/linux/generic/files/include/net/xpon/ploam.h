/* SPDX-License-Identifier: GPL-2.0-only */
/* Copyright (C) 2026 John Crispin <john@phrozen.org> */

#ifndef _NET_XPON_PLOAM_H
#define _NET_XPON_PLOAM_H

#include <linux/bits.h>
#include <linux/types.h>

/* PLOAM messages of GPON, ITU-T G.984.3 clause 9 */
#define GPON_PLOAM_CONTENT_LEN		10
#define GPON_PLOAM_ONU_BCAST		0xff
#define GPON_PLOAM_ONU_UNASSIGNED	0xff

/* Downstream PLOAM message type IDs */
#define GPON_PLOAM_DOWN_UPSTREAM_OVERHEAD	0x01
#define GPON_PLOAM_DOWN_SERIAL_NUMBER_MASK	0x02
#define GPON_PLOAM_DOWN_ASSIGN_ONU_ID		0x03
#define GPON_PLOAM_DOWN_RANGING_TIME		0x04
#define GPON_PLOAM_DOWN_DEACTIVATE_ONU_ID	0x05
#define GPON_PLOAM_DOWN_DISABLE_SN		0x06
#define GPON_PLOAM_DOWN_CONFIGURE_VP_VC		0x07
#define GPON_PLOAM_DOWN_ENCRYPTED_PORT_ID	0x08
#define GPON_PLOAM_DOWN_REQUEST_PASSWORD	0x09
#define GPON_PLOAM_DOWN_ASSIGN_ALLOC_ID		0x0A
#define GPON_PLOAM_DOWN_NO_MESSAGE		0x0B
#define GPON_PLOAM_DOWN_POPUP			0x0C
#define GPON_PLOAM_DOWN_REQUEST_KEY		0x0D
#define GPON_PLOAM_DOWN_CONFIGURE_PORT_ID	0x0E
#define GPON_PLOAM_DOWN_PEE			0x0F
#define GPON_PLOAM_DOWN_CHANGE_POWER_LEVEL	0x10
#define GPON_PLOAM_DOWN_PST			0x11
#define GPON_PLOAM_DOWN_BER_INTERVAL		0x12
#define GPON_PLOAM_DOWN_KEY_SWITCHING_TIME	0x13
#define GPON_PLOAM_DOWN_EXTENDED_BURST_LEN	0x14
#define GPON_PLOAM_DOWN_PON_ID			0x15
#define GPON_PLOAM_DOWN_SWIFT_POPUP		0x16
#define GPON_PLOAM_DOWN_RANGING_ADJUSTMENT	0x17
#define GPON_PLOAM_DOWN_SLEEP_ALLOW		0x18
/* Vendor form of Disable_SN with its own mode values, not in G.984.3 */
#define GPON_PLOAM_DOWN_DISABLE_SN_VENDOR	0x81

/* Disable_SN mode byte values */
#define GPON_PLOAM_DISABLE_DENIED		0xFF	/* unicast SN to go to O7  */
#define GPON_PLOAM_DISABLE_DENIED_ALL		0xF0	/* all ONUs to O7          */
#define GPON_PLOAM_DISABLE_PARTICIPATE		0x00	/* unicast SN to O2        */
#define GPON_PLOAM_DISABLE_PARTICIPATE_ALL	0x0F	/* all O7 ONUs to O2       */

/* Disable_SN_VENDOR mode byte values, always for one serial number */
#define GPON_PLOAM_VENDOR_PARTICIPATE_ALT	0x0F
#define GPON_PLOAM_VENDOR_PARTICIPATE		0x10
#define GPON_PLOAM_VENDOR_DENIED		0x11

/* Upstream PLOAM message type IDs */
#define GPON_PLOAM_UP_SERIAL_NUMBER_ONU		0x01
#define GPON_PLOAM_UP_PASSWORD			0x02
#define GPON_PLOAM_UP_DYING_GASP		0x03
#define GPON_PLOAM_UP_NO_MESSAGE		0x04
#define GPON_PLOAM_UP_ENCRYPT_KEY		0x05
#define GPON_PLOAM_UP_PEE			0x06
#define GPON_PLOAM_UP_PST			0x07
#define GPON_PLOAM_UP_REI			0x08
#define GPON_PLOAM_UP_ACK			0x09
#define GPON_PLOAM_UP_SLEEP_REQUEST		0x0A

/* Type of an Alloc-ID in Assign_Alloc-ID */
#define GPON_PLOAM_ALLOC_GEM			0x01
#define GPON_PLOAM_ALLOC_DEALLOCATE		0xff

/**
 * enum gpon_state - ONU activation states per ITU-T G.984.3
 * @GPON_O1_INITIAL: initial state
 * @GPON_O2_STANDBY: standby, waiting for upstream overhead
 * @GPON_O3_SERIAL_NUMBER: serial-number exchange
 * @GPON_O4_RANGING: ranging and equalization delay assignment
 * @GPON_O5_OPERATION: operational state
 * @GPON_O6_POPUP: recovery after loss of signal
 * @GPON_O7_EMERGENCY_STOP: upstream access disabled by the OLT
 */
enum gpon_state {
	GPON_O1_INITIAL		= 1,
	GPON_O2_STANDBY,
	GPON_O3_SERIAL_NUMBER,
	GPON_O4_RANGING,
	GPON_O5_OPERATION,
	GPON_O6_POPUP,
	GPON_O7_EMERGENCY_STOP,
};

struct xpon_device;

/**
 * struct gpon_ploam_msg - PLOAM message without its CRC
 * @onu_id: source or destination
 * @msg_id: GPON_PLOAM_DOWN_* or GPON_PLOAM_UP_*
 * @content: depends on the message
 */
struct gpon_ploam_msg {
	u8 onu_id;
	u8 msg_id;
	u8 content[GPON_PLOAM_CONTENT_LEN];
};

/**
 * struct gpon_burst_overhead - start of an upstream burst
 * @guard_bits: length of the guard time
 * @t1_bits: length of the type 1 preamble
 * @t2_bits: length of the type 2 preamble
 * @t3_pattern: pattern of the type 3 preamble
 * @delimiter: pattern of the delimiter
 * @delay_valid: @delay is set
 * @delay: pre-assigned equalization delay in units of 32 bytes
 */
struct gpon_burst_overhead {
	u8 guard_bits;
	u8 t1_bits;
	u8 t2_bits;
	u8 t3_pattern;
	u8 delimiter[3];
	bool delay_valid;
	u16 delay;
};

struct xpon_ploam_status {
	u8 state;		/* enum gpon_state */
	u16 onu_id;		/* 0xffff if not assigned */
	u32 eqd;
	u32 to1_failures;
	u32 rx_messages;
	u32 tx_messages;
	u32 rx_drops;
	u32 rx_rejected;
	u32 key_exchanges;
	u32 key_switch_superframe;
	u8 active_key_index;
};

/**
 * struct xpon_ploam_hw_ops - what a GPON MAC does during the activation
 * @send_upstream: send a message the given number of times. For a Dying_Gasp
 *	it is called in hard irq context.
 * @set_onu_id: use this ONU-ID, or none with GPON_PLOAM_ONU_UNASSIGNED
 * @set_eqd: set the equalization delay in bits. The ONU enters O5 next.
 * @adjust_eqd: change the equalization delay in O5
 * @set_overhead: set the start of the upstream bursts
 * @set_t3_preamble: set the length of the type 3 preamble in bytes, for O3 and
 *	O4 and for O5
 * @set_key_switch_time: use the last key from this superframe on
 * @generate_key: create a key and load it
 * @state_changed: the ONU has entered this state
 * @deactivate: remove all T-CONTs and GEM ports
 * @granted: optional, true if the OLT has granted upstream time to this ONU
 *	since the last call. With it, the ONU leaves O5 when the grants stop.
 *
 * The callbacks run with the PLOAM lock held, except for a Dying_Gasp, and must
 * not call xpon_ploam_*() functions.
 */
struct xpon_ploam_hw_ops {
	int (*send_upstream)(struct xpon_device *xpon,
			     const struct gpon_ploam_msg *msg, int times);
	void (*set_onu_id)(struct xpon_device *xpon, u8 onu_id);
	void (*set_eqd)(struct xpon_device *xpon, u32 eqd);
	void (*adjust_eqd)(struct xpon_device *xpon, u32 eqd);
	int (*set_overhead)(struct xpon_device *xpon,
			    const struct gpon_burst_overhead *overhead);
	void (*set_t3_preamble)(struct xpon_device *xpon, u8 o3_len, u8 o5_len);
	void (*set_key_switch_time)(struct xpon_device *xpon, u32 superframe);
	int (*generate_key)(struct xpon_device *xpon, u8 key[16]);
	void (*state_changed)(struct xpon_device *xpon, enum gpon_state state);
	void (*deactivate)(struct xpon_device *xpon);
	bool (*granted)(struct xpon_device *xpon);
};

void xpon_ploam_rx(struct xpon_device *xpon, const struct gpon_ploam_msg *msg);
void xpon_ploam_notify_signal(struct xpon_device *xpon, bool signal);
void xpon_ploam_notify_dying_gasp(struct xpon_device *xpon);

#endif /* _NET_XPON_PLOAM_H */
