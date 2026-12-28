/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _NET_XPON_INTERNAL_H
#define _NET_XPON_INTERNAL_H

#include <linux/bob.h>
#include <linux/device.h>
#include <linux/kref.h>
#include <linux/leds.h>
#include <linux/list.h>
#include <linux/mutex.h>
#include <linux/netdevice.h>
#include <linux/netfilter.h>
#include <linux/notifier.h>
#include <linux/of.h>
#include <linux/skbuff.h>
#include <linux/spinlock.h>
#include <linux/workqueue.h>
#include <linux/xarray.h>
#include <net/net_namespace.h>
#include <net/xpon.h>
#include <net/xpon/omci.h>
#include <net/xpon/phy.h>
#include <net/xpon/ploam.h>

#define XPON_MAX_MODES			32
#define XPON_MAX_UNIS			16
#define XPON_MAX_TCONTS_SW		64
#define XPON_MAX_LLIDS_SW		32

struct xpon_device;

struct xpon_bob_path {
	struct xpon_device *xpon;
	struct fwnode_handle *fwnode;
	struct bob_sub *sub;
	struct bob_device *bob;
	bool ready;
	bool active;
};

struct xpon_uni {
	struct device_node *node;
	struct xpon_uni_config cfg;
	bool closed;		/* by the core, protected by the RTNL lock */
};

struct xpon_endpoint {
	struct xpon_device *xpon;
	struct net_device *netdev;
	struct xpon_endpoint_config config;
};

struct xpon_netdev_link {
	struct list_head list;
	struct kref ref;
	struct fwnode_handle *xpon_fwnode;
	struct net_device *netdev;
	const struct xpon_netdev_ops *ops;
	void *priv;
	struct xpon_device *xpon;
	struct nf_hook_ops guard;
	bool admin_up;
};

int xpon_guard_register(struct nf_hook_ops *ops, struct net_device *netdev);
void xpon_guard_unregister(struct nf_hook_ops *ops, struct net_device *netdev);

/**
 * struct xpon_ctrl_channel - pluggable control transport for OMCI or OAM
 *
 * The kernel has no OMCI or OAM engine. Received frames go to the
 * Generic Netlink socket that is bound, and are dropped without one.
 * The monitor group gets a copy of every frame.
 */
struct xpon_ctrl_channel {
	struct xpon_device *xpon;
	bool is_omci;

	spinlock_t owner_lock;
	struct net *nl_net;
	u32 nl_portid;

	atomic64_t sequence;
	atomic64_t rx_packets;
	atomic64_t rx_bytes;
	atomic64_t rx_dropped;
	atomic64_t tx_packets;
	atomic64_t tx_bytes;
	atomic64_t tx_errors;
};

/**
 * struct xpon_omcc - OMCC as the OLT assigned it
 * @onu_id: ONU-ID the channel belongs to
 * @gem_port_id: GEM or XGEM Port-ID that carries OMCI
 * @up: the channel is configured
 * @operational: the daemon has installed the services of the OLT
 * @generation: counts every change, so that a fast down and up is not missed
 */
struct xpon_omcc {
	u16 onu_id;
	u16 gem_port_id;
	bool up;
	bool operational;
	u32 generation;
};

/* Services that the daemon has not confirmed since XPON_CMD_OMCI_BEGIN */
#define XPON_MARK_STALE		XA_MARK_0

/* Why the ONU stays silent in O7 on its own */
enum xpon_ploam_hold {
	PLOAM_HOLD_NONE,
	PLOAM_HOLD_SERIAL,
	PLOAM_HOLD_BACKOFF,
};

struct xpon_ploam_state {
	/* Taken before prov_lock, held while the MAC callbacks run */
	struct mutex lock;
	struct delayed_work timer;
	unsigned long expires;
	bool active;
	u8 state;
	u8 hold;

	/* Assigned by the OLT */
	u8 onu_id;
	u32 eqd;
	bool omcc_valid;
	u16 omcc_gem_port;

	/* For the next key */
	u8 key_index;
	bool key_sent;
	u32 key_switch_superframe;

	struct gpon_ploam_msg last_msg;
	u8 copies;

	unsigned long o5_since;
	unsigned long grant_seen;
	u8 quick_deactivates;
	u8 ungranted;		/* exits from O5 for want of grants, in a row */

	u32 to1_failures;
	u32 rx_messages;
	u32 tx_messages;
	u32 rx_drops;
	u32 rx_rejected;
	u32 key_exchanges;
};

struct xpon_config {
	struct xpon_identity id;
	u8 sn_src;
	u8 vendor_src;
	u8 passwd_src;
	u8 reg_id_src;
	u8 loid_src;
	u8 loid_pw_src;
	u8 equip_src;
	u8 hw_ver_src;
	u8 sw_ver_src[2];
	bool dying_gasp;
	bool transmit;
};

#define XPON_MAX_REJECTS	48

struct xpon_device {
	struct list_head list;
	struct kref ref;
	u32 id;
	bool registered;
	bool unregistering;

	struct device *parent;
	struct fwnode_handle *fwnode;
	struct device *class_dev;
	const struct xpon_mac_desc *desc;
	const struct xpon_mac_ops *ops;
	void *priv;

	/* Asynchronously bound companions */
	struct xpon_netdev_link *netlink;
	struct fwnode_handle *phy_fwnode;
	struct xpon_phy_sub *phy_sub;
	struct xpon_phy *phy;
	struct xpon_bob_path **bobs;
	u16 num_bobs;

	/* Modes that the MAC, the PHY and a laser driver support */
	struct xpon_link_mode avail_modes[XPON_MAX_MODES];
	size_t num_avail_modes;
	struct xpon_mac_limits limits;

	/* Serializes mode transitions, readiness barrier and dependency attach */
	struct mutex mode_lock;
	struct work_struct reconcile_work;
	bool hw_started;
	bool mode_selected;

	/* 1:1 Config */
	struct mutex cfg_lock;
	struct xpon_config cfg;

	/* Provisioning & status tables */
	struct mutex prov_lock;
	struct xarray tconts;		/* key: alloc_id -> struct xpon_tcont_info* */
	struct xarray gems;		/* key: gem_port_id -> struct xpon_gem_info* */
	struct xarray rules;		/* key: rule id -> struct xpon_rule* */
	struct xarray endpoints;	/* key: endpoint id -> struct xpon_endpoint* */
	struct xarray rx_endpoints;	/* key: (type<<16)|wire_id -> endpoint* */
	struct xpon_llid_info llids[XPON_MAX_LLIDS_SW];
	struct xpon_crypto_status crypto;
	u32 next_rule_id;

	/* UNIs from DT (xpon-unis) */
	u8 uni_count;
	struct xpon_uni unis[XPON_MAX_UNIS];
	struct work_struct uni_work;
	struct notifier_block uni_nb;

	/* State & notifications */
	spinlock_t state_lock;
	struct xpon_state state;
	struct xpon_omcc omcc;
	u32 pending_events;
	struct work_struct notify_work;
	struct work_struct dying_gasp_work;
	struct blocking_notifier_head notifier;

	/* Registration watchdog: light present, no registration */
	struct delayed_work regwd_work;
	unsigned int regwd_stuck_s;
	unsigned int regwd_limit_s;
	u32 regwd_restarts;
	bool regwd_retry;	/* a restart failed to start again */

	/* LEDs */
	struct led_classdev *pon_led;
	struct led_classdev *los_led;
	struct led_classdev *fiber_led;
	bool pon_led_owned;
	bool los_led_owned;
	bool fiber_led_owned;
	u8 pon_led_mode;
	u8 los_led_mode;

	/* Protocol layers */
	struct xpon_ploam_state ploam;
	struct xpon_ctrl_channel omci_chan;
	struct xpon_ctrl_channel oam_chan;

	/* Refusals of the OLT and the ONU */
	spinlock_t reject_lock;
	struct xpon_reject rejects[XPON_MAX_REJECTS];
	u32 mib_reset_session;
	u8 omci_request[XPON_REJECT_MSG_LEN];	/* the last one */
	u8 omci_request_len;
};

extern struct class xpon_class;

static inline struct fwnode_handle *xpon_fwnode(struct xpon_device *xpon)
{
	return xpon->fwnode ? xpon->fwnode : dev_fwnode(xpon->parent);
}

/* core.c */
struct xpon_device *xpon_find_by_id(u32 id);
struct xpon_device *xpon_find_by_ifindex(u32 ifindex);
struct xpon_device *xpon_find_by_fwnode(struct fwnode_handle *fwnode);
int xpon_for_each_device(int (*fn)(struct xpon_device *xpon, void *arg),
			 void *arg);
void xpon_device_get(struct xpon_device *xpon);
void xpon_device_put(struct xpon_device *xpon);
void xpon_queue_event(struct xpon_device *xpon, u32 events);
void xpon_schedule_reconcile(struct xpon_device *xpon);
void xpon_restart(struct xpon_device *xpon);
int xpon_set_mode(struct xpon_device *xpon, const struct xpon_link_mode *mode);
void xpon_sync_netdev_state(struct xpon_device *xpon);
void xpon_refresh_optical_signal(struct xpon_device *xpon);
void xpon_omcc_get(struct xpon_device *xpon, struct xpon_omcc *omcc);
bool xpon_omcc_is_current(struct xpon_device *xpon, u32 session);
int xpon_omcc_set_operational(struct xpon_device *xpon, u32 generation,
			      bool operational);
struct bob_device *xpon_active_bob(struct xpon_device *xpon);
bool xpon_mode_is_itu(struct xpon_device *xpon);
bool xpon_mode_is_ieee(struct xpon_device *xpon);
const char *xpon_registration_name(enum xpon_registration_state s);

/* reject.c */
void xpon_reject_set_msg(struct xpon_reject *r, const void *msg, size_t len);
void xpon_reject_check_omci_rx(struct xpon_device *xpon, const u8 *pdu,
			       size_t len);
void xpon_reject_check_omci_tx(struct xpon_device *xpon, const u8 *pdu,
			       size_t len);
bool xpon_reject_get(struct xpon_device *xpon, unsigned int idx,
		     struct xpon_reject *out);
void xpon_rejects_clear(struct xpon_device *xpon);

/* netdev.c */
void xpon_netdev_bind_device(struct xpon_device *xpon);
void xpon_netdev_unbind_device(struct xpon_device *xpon);
void xpon_netdev_update_carrier(struct xpon_device *xpon);
int xpon_netdev_ctrl_xmit(struct xpon_device *xpon, struct sk_buff *skb,
			  u16 port_id, u8 channel, u32 flags);

/* optical.c */
int xpon_optical_init(struct xpon_device *xpon);
void xpon_optical_cleanup(struct xpon_device *xpon);
int xpon_optical_get_telemetry(struct xpon_device *xpon,
			       struct xpon_optical_telemetry *out);
struct bob_device *xpon_optical_select_bob(struct xpon_device *xpon,
					   const struct xpon_link_mode *mode);
void xpon_mode_to_bob_mode(const struct xpon_link_mode *in,
			   struct bob_mode *out);

/* config.c */
void xpon_config_init(struct xpon_device *xpon);
void xpon_config_load_fw(struct xpon_device *xpon);
void xpon_config_refresh_from_netdev(struct xpon_device *xpon);
int xpon_config_get(struct xpon_device *xpon, u16 key, void *buf,
		    size_t *len, u8 *src);
int xpon_config_set(struct xpon_device *xpon, u16 key, const void *val,
		    size_t len, u8 src);

/* status.c */
int xpon_status_get_hw(struct xpon_device *xpon, struct xpon_hw_status *hw,
		       struct xpon_phy_status *phy_st,
		       struct xpon_phy_stats *phy_pm);
int xpon_status_get_crypto(struct xpon_device *xpon,
			   struct xpon_crypto_status *st);
void xpon_status_clear_tables(struct xpon_device *xpon);

/* transport.c */
void xpon_ctrl_init(struct xpon_ctrl_channel *ch, struct xpon_device *xpon,
		    bool is_omci);
void xpon_ctrl_cleanup(struct xpon_ctrl_channel *ch);
u32 xpon_ctrl_get_owner(struct xpon_ctrl_channel *ch, struct net **net);
bool xpon_ctrl_is_owner(struct xpon_ctrl_channel *ch, struct net *net,
			u32 portid);
int xpon_ctrl_bind(struct xpon_ctrl_channel *ch, struct net *net, u32 portid);
int xpon_ctrl_unbind(struct xpon_ctrl_channel *ch, struct net *net, u32 portid);
void xpon_ctrl_rx(struct xpon_ctrl_channel *ch, struct sk_buff *skb,
		  u16 port_id, u32 flags);
int xpon_ctrl_tx(struct xpon_ctrl_channel *ch, const void *data, size_t len,
		 u16 port_id, u32 flags);

/* endpoint.c */
int xpon_endpoint_set(struct xpon_device *xpon,
		      const struct xpon_endpoint_config *cfg);
int xpon_endpoint_delete(struct xpon_device *xpon, u32 id);
void xpon_endpoints_cleanup(struct xpon_device *xpon);
void xpon_endpoints_update_carrier(struct xpon_device *xpon);
bool xpon_endpoint_deliver(struct xpon_device *xpon, u8 type, u16 wire_id,
			   struct sk_buff *skb);

/* rule.c */
void xpon_rules_cleanup(struct xpon_device *xpon);
int xpon_services_begin(struct xpon_device *xpon, u32 session);
int xpon_services_commit(struct xpon_device *xpon, u32 session);
int xpon_rules_clear_origin(struct xpon_device *xpon, u8 origin);

/* uni.c */
int xpon_tcont_configure(struct xpon_device *xpon,
			 const struct xpon_tcont_info *cfg);
int xpon_uni_get_config(struct xpon_device *xpon, u16 uni_id,
			struct xpon_uni_config *cfg);
int xpon_uni_set_config(struct xpon_device *xpon, u16 uni_id,
			const struct xpon_uni_config *cfg);
int xpon_unis_init(struct xpon_device *xpon);
void xpon_unis_cleanup(struct xpon_device *xpon);

/* leds.c */
void xpon_leds_try_bind(struct xpon_device *xpon);
void xpon_leds_cleanup(struct xpon_device *xpon);
void xpon_leds_update(struct xpon_device *xpon, const struct xpon_state *st);

/* ploam.c */
void xpon_ploam_init(struct xpon_device *xpon);
void xpon_ploam_start(struct xpon_device *xpon);
void xpon_ploam_stop(struct xpon_device *xpon);
void xpon_ploam_serial_set(struct xpon_device *xpon);
void xpon_ploam_get_status(struct xpon_device *xpon,
			   struct xpon_ploam_status *st);

/* genl.c */
int xpon_genl_init(void);
void xpon_genl_exit(void);
void xpon_genl_notify_event(struct xpon_device *xpon, u32 events);
int xpon_genl_deliver_ctrl(struct xpon_ctrl_channel *ch, struct sk_buff *skb,
			   u16 port_id, u32 flags);

#endif /* _NET_XPON_INTERNAL_H */
