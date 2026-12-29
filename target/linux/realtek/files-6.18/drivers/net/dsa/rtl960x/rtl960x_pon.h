/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef __RTL960X_PON_H
#define __RTL960X_PON_H

#include <linux/bitmap.h>
#include <linux/dsa/tag_rtl8_4ap.h>
#include <linux/mutex.h>
#include <linux/notifier.h>
#include <linux/regmap.h>
#include <linux/types.h>
#include <linux/workqueue.h>
#include <net/xpon.h>
#include <net/xpon/phy.h>
#include <net/xpon/ploam.h>

/* Switch ports the PON block works with */
#define RTL9601D_PORT_PON		2
#define RTL9601D_PORT_CPU		3

/*
 * A GEM port is mapped to a flow. The same number is the stream ID (SID) of
 * its frames in the packet buffer, the switch and the CPU tag.
 */
#define RTL960X_PON_NUM_FLOWS		128
#define RTL960X_PON_FLOW_OMCC		64
#define RTL960X_PON_FLOW_FIRST		1
#define RTL960X_PON_FLOW_LAST		63

#define RTL960X_PON_NUM_TCONTS		32

/* The OMCC has a T-CONT and an upstream queue of its own */
#define RTL960X_PON_TCONT_OMCC		16
#define RTL960X_PON_QUEUE_OMCC		64

/*
 * T-CONTs 8 to 15 share the 32 queues from queue 32, which gives each of them
 * four. The scheduler prefers the queue with the higher number.
 */
#define RTL960X_PON_TCONT_DATA		8
#define RTL960X_PON_NUM_DATA_TCONTS	8
#define RTL960X_PON_NUM_LEVELS		4
#define RTL960X_PON_QUEUE(tcont, level)	(32 + (tcont) + \
					 (level) * RTL960X_PON_NUM_DATA_TCONTS)
#define RTL960X_PON_QUEUE_NONE		0xff
#define RTL960X_PON_TCONT_NONE		0xff

#define GPON_NUM_GEM_PORTS		4096

#define RTL960X_PON_NUM_ROWS		96

/**
 * struct rtl960x_pon_row - row of the classifier
 * @rule_id: rule of the xPON core it belongs to
 * @match: value of the compared fields
 * @care: mask of the compared fields
 * @action: change of the C-tag
 * @stag: change of the S-tag
 * @priority: priority of the rule, a row with a higher one comes first
 * @gem_port: GEM port of an upstream frame
 * @shared_vid: VLAN whose stations are to be found in the bridge, or 0
 * @queue: priority of the upstream queue, 0 is the highest
 * @port_row: for the settings of one port, made from another row of the rule
 */
struct rtl960x_pon_row {
	u32 rule_id;
	u32 match;
	u32 care;
	u32 action;
	u32 stag;
	u16 priority;
	u16 gem_port;
	u16 shared_vid;
	u8 queue;
	bool port_row;
};

/**
 * struct rtl960x_pon_burst - upstream burst overhead the OLT asked for
 * @guard_bits: length of the guard time
 * @t1_bits: length of the type 1 preamble
 * @t2_bits: length of the type 2 preamble
 * @t3_pattern: type 3 preamble byte
 * @t3_o3_len: length of the type 3 preamble in bytes before the ONU is
 *	ranged, 0 if the OLT sent no Extended_Burst_Length
 * @t3_o5_len: same for the ranged ONU
 * @delimiter: burst delimiter
 * @delay: pre-assigned equalization delay in bits
 */
struct rtl960x_pon_burst {
	u8 guard_bits;
	u8 t1_bits;
	u8 t2_bits;
	u8 t3_pattern;
	u8 t3_o3_len;
	u8 t3_o5_len;
	u8 delimiter[3];
	u32 delay;
};

struct dsa_switch;

struct rtl960x_pon {
	struct device *dev;
	struct xpon_device *xpon;
	struct regmap *swcore;
	struct regmap *gpon;
	struct regmap *pbo;
	u32 pbo_us_base;
	u32 pbo_ds_base;
	int irq;

	/* Written with the RTNL lock held */
	struct net_device *netdev;
	struct xpon_netdev_link *link;
	struct notifier_block nb;
	struct rtl8_4ap_pon_handler rx_handler;
	struct metadata_dst *stream[RTL960X_PON_FLOW_OMCC + 1];

	/* Protects all fields below and the registers, except in the interrupt */
	struct mutex lock;

	/* Totals, because the counters of the MAC clear on read */
	struct xpon_phy_stats stats;
	u32 bip_untaken;
	u32 stats_superframe;
	bool stats_superframe_valid;

	struct delayed_work watchdog;
	unsigned int watchdog_ticks;
	enum gpon_state state;
	bool started;
	bool tx_enabled;
	u8 onu_id;
	u8 serial[XPON_SN_LEN];
	struct rtl960x_pon_burst burst;

	bool omcc_valid;
	u16 omcc_gem;
	u16 tcont_alloc[RTL960X_PON_NUM_DATA_TCONTS];
	bool tcont_valid[RTL960X_PON_NUM_DATA_TCONTS];
	u8 tcont_policy[RTL960X_PON_NUM_DATA_TCONTS];
	u8 tcont_weight[RTL960X_PON_NUM_DATA_TCONTS][8];
	u16 flow_gem[RTL960X_PON_FLOW_LAST + 1];
	u8 flow_tcont[RTL960X_PON_FLOW_LAST + 1];	/* or TCONT_NONE */
	u8 flow_queue[RTL960X_PON_FLOW_LAST + 1];	/* or QUEUE_NONE */
	u32 flow_rate[RTL960X_PON_FLOW_LAST + 1];	/* byte/s, 0: no limit */
	struct xpon_port_stats flow_stats[RTL960X_PON_FLOW_LAST + 1];
	DECLARE_BITMAP(flow_used, RTL960X_PON_FLOW_LAST + 1);
	DECLARE_BITMAP(gem_encrypted, GPON_NUM_GEM_PORTS);

	struct dsa_switch *ds;
	struct rtl960x_pon_row rows[RTL960X_PON_NUM_ROWS];
	u8 port_pcp[RTL9601D_PORT_PON];	/* or XPON_RULE_PCP_KEEP */
	unsigned int num_rows;
};

/* rtl960x_pon.c */
extern const struct xpon_link_mode rtl9601d_pon_mode;

int rtl960x_pon_tx_enable(struct rtl960x_pon *pon, bool enable);
int rtl960x_pon_get_line_status(struct rtl960x_pon *pon,
				struct xpon_phy_status *status);
void rtl960x_pon_get_line_stats(struct rtl960x_pon *pon,
				struct xpon_phy_stats *stats);
int rtl960x_pon_take_bip(struct rtl960x_pon *pon, u32 *count);
int rtl960x_pon_find_flow(struct rtl960x_pon *pon, u16 gem_port);
int rtl960x_pon_update_flow_queue(struct rtl960x_pon *pon, unsigned int flow);
void rtl960x_pon_update_rates(struct rtl960x_pon *pon);

/* rtl960x_pon_netdev.c */
int rtl960x_pon_netdev_init(struct rtl960x_pon *pon);
void rtl960x_pon_netdev_exit(struct rtl960x_pon *pon);

/* rtl960x_pon_pbo.c */
void rtl960x_pbo_init(struct rtl960x_pon *pon);
void rtl960x_pbo_us_restart(struct rtl960x_pon *pon);
void rtl960x_pbo_us_latch(struct rtl960x_pon *pon);
void rtl960x_pbo_ds_latch(struct rtl960x_pon *pon);
int rtl960x_pbo_flow_enable(struct rtl960x_pon *pon, unsigned int flow,
			    unsigned int queue);
void rtl960x_pbo_flow_disable(struct rtl960x_pon *pon, unsigned int flow);
void rtl960x_pbo_flows_reset(struct rtl960x_pon *pon);
int rtl960x_pbo_queue_enable(struct rtl960x_pon *pon, unsigned int tcont,
			     unsigned int queue);
void rtl960x_pbo_queue_disable(struct rtl960x_pon *pon, unsigned int tcont,
			       unsigned int queue);
void rtl960x_pbo_queue_set_weight(struct rtl960x_pon *pon, unsigned int queue,
				  unsigned int weight);
void rtl960x_pbo_queue_set_rate(struct rtl960x_pon *pon, unsigned int queue,
				u64 rate);
void rtl960x_pbo_tcont_enable(struct rtl960x_pon *pon, unsigned int tcont,
			      bool enable);

/* rtl960x_pon_rule.c */
int rtl960x_pon_init_rules(struct rtl960x_pon *pon);
int rtl960x_pon_update_rules(struct rtl960x_pon *pon, u16 gem_port);
unsigned int rtl960x_pon_gem_priority(struct rtl960x_pon *pon, u16 gem_port);
int rtl960x_pon_update_port_rows(struct rtl960x_pon *pon);
int rtl960x_pon_offload_rule(struct xpon_device *xpon,
			     const struct xpon_rule *rule, bool add);
int rtl960x_pon_set_uni(struct xpon_device *xpon, u16 uni_id,
			const struct xpon_uni_config *cfg);

/* rtl960x_pon_serdes.c */
void rtl960x_pon_serdes_relock_tx(struct rtl960x_pon *pon);
void rtl960x_pon_serdes_reset_tx(struct rtl960x_pon *pon);
void rtl960x_pon_serdes_reset_cdr(struct rtl960x_pon *pon);
void rtl960x_pon_serdes_restart_rx(struct rtl960x_pon *pon);
void rtl960x_pon_serdes_reset_framer(struct rtl960x_pon *pon);

extern struct platform_driver rtl960x_pon_serdes_driver;

#endif /* __RTL960X_PON_H */
