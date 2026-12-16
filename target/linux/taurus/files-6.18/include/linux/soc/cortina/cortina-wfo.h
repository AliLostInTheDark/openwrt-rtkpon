/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Pure Linux kernel ABI between Wi-Fi host drivers (e.g. rtw89) and the
 * standalone Cortina Taurus Packet Engine WFO module (cortina-wfo.ko).
 *
 * Neither side leaks backports/mac80211 internal headers or PE ring
 * internals across this boundary.
 */
#ifndef _LINUX_CORTINA_WFO_H
#define _LINUX_CORTINA_WFO_H

#include <linux/err.h>
#include <linux/if_ether.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_platform.h>
#include <linux/platform_device.h>
#include <linux/types.h>

struct dentry;
struct device;
struct list_head;
struct module;
struct net_device;
struct seq_file;
struct sk_buff;

#define CORTINA_WFO_ABI_VERSION	0x00010001U
#define CORTINA_WFO_MAX_MACIDS		128U
#define CORTINA_WFO_MAX_TIDS		8U
#define CORTINA_WFO_MAX_VIFS		16U

enum cortina_wfo_chip {
	CORTINA_WFO_CHIP_8852C = 0,
	CORTINA_WFO_CHIP_8192XB = 1,
};

enum cortina_wfo_iftype {
	CORTINA_WFO_IFTYPE_UNSPEC = 0,
	CORTINA_WFO_IFTYPE_AP = 1,
	CORTINA_WFO_IFTYPE_STA = 2,
};

enum cortina_wfo_bw {
	CORTINA_WFO_BW_20 = 0,
	CORTINA_WFO_BW_40 = 1,
	CORTINA_WFO_BW_80 = 2,
	CORTINA_WFO_BW_160 = 3,
};

enum cortina_wfo_ba_action {
	CORTINA_WFO_BA_TX_START = 0,
	CORTINA_WFO_BA_TX_OPERATIONAL = 1,
	CORTINA_WFO_BA_TX_STOP = 2,
	CORTINA_WFO_BA_RX_START = 3,
	CORTINA_WFO_BA_RX_STOP = 4,
};

struct cortina_wfo_hw_caps {
	bool rx_inline;
	bool tx_status_no_ampdu_len;
	bool tx_frag_list;
	bool netdev_sg;
	bool netdev_ip_csum;
	u16 max_tx_fragments;
	u16 max_rx_agg_subframes;
	u8 tx_sk_pacing_shift;
};

struct cortina_wfo_vif_info {
	enum cortina_wfo_iftype iftype;
	u8 mac_id;
	bool ap_isolate;
	bool use_4addr;
	u8 addr[ETH_ALEN];
	struct net_device *netdev;
};

struct cortina_wfo_sta_caps {
	u8 macid;
	enum cortina_wfo_iftype iftype;
	u8 addr[ETH_ALEN];
	u8 bssid[ETH_ALEN];
	struct net_device *netdev;
	bool wme;
	bool use_4addr;
	bool has_ht;
	bool has_vht;
	bool has_he;
	bool smps_static;
	bool smps_dynamic;
	bool ldpc;
	bool sgi;
	bool bfee_capable;
	bool bfee_he;
	bool bfee_cb;
	u8 bfee_dimensions;
	u8 rx_nss;
	u8 bw;
	u8 ampdu_density;
	u8 max_amsdu_subframes;
	u8 uapsd_queues;
	u16 max_amsdu_len;
	u16 ht_mcs_mask;
};

struct cortina_wfo_tx_info {
	u8 macid;
	u8 ch_dma;
	u8 tid;
	u8 ampdu_num;
	u8 ampdu_density;
	u8 gi_ltf;
	u8 data_bw;
	u8 sec_cam_idx;
	u8 sec_keyid;
	u8 sec_seq[6];
	u16 data_rate;
	bool use_rate;
	bool agg_en;
	bool encap;
	bool no_ack;
	bool no_ps_buffer;
	bool ps_response;
	bool is_ap_vif;
	bool sec_en;
	bool sec_pairwise_ccmp;
	bool has_hw_key;
};

struct cortina_wfo_rx_meta {
	bool is_wifi;
	bool is_data_present;
	u8 macid;
	u8 tid;
	u16 fc;
	u16 seq_ctrl;
	u32 pkt_size;
	u8 ta[ETH_ALEN];
	u8 bssid[ETH_ALEN];
};

typedef bool (*cortina_wfo_txq_hold_fn)(void *wfo_ctx, u8 macid, u8 ac,
					 u8 tid);

/**
 * struct cortina_wfo_host_ops - services the Wi-Fi driver gives the engine
 * @read16: read a 16-bit register of the radio
 * @read32: read a 32-bit register of the radio
 * @write16: write a 16-bit register of the radio
 * @write32: write a 32-bit register of the radio
 * @write8_clr: clear the bits of @mask in an 8-bit register
 * @set_state: tell the host driver which paths the engines own: @attached
 *	the rings were handed over, @tx_active the engines transmit,
 *	@rx_owned the engines receive
 * @quiesce_irq_napi: mask the radio interrupt and wait for a running
 *	interrupt thread or NAPI poll, before the rings change hands
 * @restore_irq: unmask the radio interrupt; the host rings are restored
 *	first when the engines own neither path
 * @stop_queues: stop all mac80211 queues of the radio
 * @wake_queues: wake all mac80211 queues of the radio
 * @drain_txqs: move frames from the mac80211 queues to the transmit path.
 *	@hold_fn lets the engine keep the last frame of a queue to build a
 *	batch, unless @flush_tail is set or less than @tail_bytes remain.
 *	@rearm_tail is set when a frame was held back.
 * @complete_tx: report the fate of a transmitted frame to mac80211.
 *	@tx_status is 0 when it was acknowledged, @polluted drops the status,
 *	@firmware_rate marks the rate as unknown, @restore_seq puts
 *	@seq_ctrl back into the header and @free_list collects frames for
 *	a batched free.
 * @free_tx_skb: free a frame without reporting a status
 * @deliver_rx: parse the RX descriptor in @buf (@written bytes), fill
 *	@meta and pass the frame to the host receive path; 0 or -errno
 * @rx_shortcut_snapshot: read the receive state of a station for @tid
 *	(next sequence number, packet number) before the engine handles its
 *	uplink frames; false when the station or its key is unknown
 * @rx_shortcut_sync: store the state back after the engine handled
 *	@frames frames, @msdus MSDUs and @bytes bytes of the station
 * @rx_shortcut_rate: report the receive rate in descriptor word @rx_wd1
 *	of a station
 * @sta_set_buffered: set the TIDs of @tid_mask as having buffered frames
 *	in mac80211
 * @sta_tx_ba_activity: start a transmit block ack session of a station
 *	(@start) or refresh the timer of its running session
 * @get_sta_caps: fill @out for the station with this address; false when
 *	it is unknown
 * @set_sta_rc_amsdu: set the A-MSDU length limit of rate control
 * @get_channel_busy: share of airtime the channel is busy, 0 to 100
 * @send_h2c_cmac_ext: update CMAC table words of a station, five
 *	value and mask word pairs
 * @send_h2c_dctl_key_pn: update the packet number of the key of a station
 * @replay_state: announce every interface again through vif_up
 * @sta_eosp: end a service period, with a QoS Null frame of @tid for U-APSD
 * @tx_shortcut_account: add @packets and @bytes to the transmit statistics
 *	of a station
 *
 * Every callback gets the @host_ctx the Wi-Fi driver put in
 * &struct cortina_wfo_radio_info. Stations are named by @sta_addr and @bssid.
 */
struct cortina_wfo_host_ops {
	/* Register access (PCI BAR2 mapped by Wi-Fi host driver) */
	u16 (*read16)(void *host_ctx, u32 addr);
	u32 (*read32)(void *host_ctx, u32 addr);
	void (*write16)(void *host_ctx, u32 addr, u16 val);
	void (*write32)(void *host_ctx, u32 addr, u32 val);
	void (*write8_clr)(void *host_ctx, u32 addr, u8 mask);

	/* Fast-path state synchronization back into host adapter */
	void (*set_state)(void *host_ctx, bool attached, bool tx_active,
			  bool rx_owned);

	/* PCI IRQ / NAPI handoff */
	void (*quiesce_irq_napi)(void *host_ctx);
	void (*restore_irq)(void *host_ctx);

	/* Host queue & TX/RX data path */
	void (*stop_queues)(void *host_ctx);
	void (*wake_queues)(void *host_ctx);
	void (*drain_txqs)(void *host_ctx, bool flush_tail, u32 tail_bytes,
			   cortina_wfo_txq_hold_fn hold_fn, void *wfo_ctx,
			   bool *rearm_tail);
	void (*complete_tx)(void *host_ctx, struct sk_buff *skb, u8 tx_status,
			    bool polluted, bool firmware_rate, u8 macid,
			    const u8 *peer_addr, const u8 *bssid,
			    __le16 seq_ctrl, bool restore_seq,
			    struct list_head *free_list);
	void (*free_tx_skb)(void *host_ctx, struct sk_buff *skb);
	int (*deliver_rx)(void *host_ctx, const u8 *buf, u32 written,
			  struct cortina_wfo_rx_meta *meta);

	/* Uplink BA/PN shortcut state sync */
	bool (*rx_shortcut_snapshot)(void *host_ctx, const u8 *sta_addr,
				     const u8 *bssid, u8 macid, u8 tid,
				     u16 *sn, u8 pn[6]);
	void (*rx_shortcut_sync)(void *host_ctx, const u8 *sta_addr,
				 const u8 *bssid, u8 macid, u8 tid, u16 sn,
				 const u8 pn[6], u32 frames, u32 msdus,
				 u32 bytes);

	/* STA feedback & H2C control */
	void (*sta_set_buffered)(void *host_ctx, const u8 *sta_addr,
				 const u8 *bssid, u16 tid_mask);
	void (*sta_tx_ba_activity)(void *host_ctx, const u8 *sta_addr,
				   const u8 *bssid, u8 tid, bool start);
	bool (*get_sta_caps)(void *host_ctx, const u8 *sta_addr,
			     const u8 *bssid,
			     struct cortina_wfo_sta_caps *out);
	void (*set_sta_rc_amsdu)(void *host_ctx, const u8 *sta_addr,
				 const u8 *bssid, u16 limit);
	u8 (*get_channel_busy)(void *host_ctx);
	int (*send_h2c_cmac_ext)(void *host_ctx, u8 macid, u32 w1, u32 m1,
				 u32 w2, u32 m2, u32 w3, u32 m3,
				 u32 w4, u32 m4, u32 w5, u32 m5);
	int (*send_h2c_dctl_key_pn)(void *host_ctx, u8 macid, u8 keyidx,
				    u64 pn);
	void (*replay_state)(void *host_ctx);
	void (*rx_shortcut_rate)(void *host_ctx, const u8 *sta_addr,
				 const u8 *bssid, u8 macid, u32 rx_wd1);
	/* end the PS service period, with a QoS Null for U-APSD */
	void (*sta_eosp)(void *host_ctx, const u8 *sta_addr,
			 const u8 *bssid, bool send_nullfunc, u8 tid);
	void (*tx_shortcut_account)(void *host_ctx, const u8 *sta_addr,
				    const u8 *bssid, u32 packets, u32 bytes);
};

struct cortina_wfo;

/**
 * struct cortina_wfo_radio_info - what the block learns about a radio
 * @abi_version: CORTINA_WFO_ABI_VERSION the Wi-Fi driver was built for
 * @wfo: the block that serves the radio
 * @dev: PCI device of the radio, used to map transmit frames
 * @slot: 0 for the RTL8852C, 1 for the RTL8192XB
 * @chip: radio chip
 * @is_ap_fw: the radio runs access point firmware
 * @rfe_type: RF front end type of the board
 * @hw_queues: number of mac80211 queues
 * @host_ops: services of the Wi-Fi driver
 * @host_ctx: first argument of every @host_ops callback
 */
struct cortina_wfo_radio_info {
	u32 abi_version;
	struct cortina_wfo *wfo;
	struct device *dev;
	u32 slot;
	enum cortina_wfo_chip chip;
	bool is_ap_fw;
	u8 rfe_type;
	u8 hw_queues;
	const struct cortina_wfo_host_ops *host_ops;
	void *host_ctx;
};

/**
 * struct cortina_wfo_backend_ops - what the Wi-Fi driver asks of the engine
 * @owner: module that provides the operations
 * @abi_version: CORTINA_WFO_ABI_VERSION of the block
 * @probe_radio: set up a radio and fill @hw_caps; returns its context or an
 *	ERR_PTR
 * @free_radio: release a radio context
 * @attach: take over the rings of the radio and start the engines
 * @detach: stop the engines; the host rings are restored when
 *	@restore_host is set
 * @wake_tx_queue: a mac80211 queue has frames; true when the engine
 *	schedules it, false to let the host path run. @depth_frames is the
 *	queue depth.
 * @tx_request: transmit @skb with @tx_info; 0 when taken, a negative errno
 *	when the host must send it
 * @rx_poll: host receive poll; frames come back through deliver_rx
 * @rate_report: the rate of a station changed (@hw_rate, @is_eht)
 * @ba_session: a block ack session of @macid and @tid changed, with window
 *	@buf_size
 * @peer_ssn: next transmit sequence number of a station and TID, -1 when
 *	unknown
 * @peer_tx_kbits: transmit rate to a station over the last sample, kbit/s
 * @peer_rx_kbits: receive rate from a station over the last sample, kbit/s
 * @peer_rx_cost: airtime cost of the uplink of a station, charged to its
 *	downlink share
 * @can_aggregate_in_amsdu: may another subframe join an A-MSDU
 * @key: a pairwise CCMP key was @added or removed, with its transmit packet
 *	number
 * @flush_key: wait until no queued frame uses the hardware key; 0 or
 *	-ETIMEDOUT
 * @flush: wait until the engine has sent its queued frames unless @drop
 * @sta_add: a station was added
 * @sta_remove: a station was removed
 * @sta_assoc: a station became (@associated) or stopped being authorized
 * @sta_set_4addr: a station switched 4-address mode
 * @sta_notify: a station went to sleep or woke up
 * @vif_up: an interface came up
 * @vif_down: an interface went down
 * @conf_tx: EDCA parameter register value @val of access category @ac
 * @status_show: print the state of the radio to a debugfs file
 * @release_buffered_frames: a PS-Poll or U-APSD trigger arrived; true when
 *	a service period started for the frames the engine holds
 * @has_buffered_frames: the engine holds frames of the station and TIDs
 *
 * Every operation but @probe_radio gets the context @probe_radio returned.
 */
struct cortina_wfo_backend_ops {
	struct module *owner;
	u32 abi_version;

	void *(*probe_radio)(const struct cortina_wfo_radio_info *info,
			     struct cortina_wfo_hw_caps *hw_caps);
	void (*free_radio)(void *wfo_ctx);
	int (*attach)(void *wfo_ctx);
	void (*detach)(void *wfo_ctx, bool restore_host);

	bool (*wake_tx_queue)(void *wfo_ctx, u8 macid, u8 ac, u8 tid,
			      bool is_ap, unsigned long depth_frames);
	int (*tx_request)(void *wfo_ctx, struct sk_buff *skb,
			  const struct cortina_wfo_tx_info *tx_info);
	int (*rx_poll)(void *wfo_ctx, int budget);
	void (*rate_report)(void *wfo_ctx, u8 macid, u16 hw_rate, bool is_eht,
			    const struct cortina_wfo_sta_caps *caps);
	void (*ba_session)(void *wfo_ctx, u8 macid,
			   enum cortina_wfo_ba_action action, u16 tid,
			   u16 buf_size);
	int (*peer_ssn)(void *wfo_ctx, u8 macid, u16 tid);
	u32 (*peer_tx_kbits)(void *wfo_ctx, u8 macid);
	u32 (*peer_rx_kbits)(void *wfo_ctx, u8 macid);
	void (*peer_rx_cost)(void *wfo_ctx, u8 macid, u32 cost);
	bool (*can_aggregate_in_amsdu)(void *wfo_ctx, u8 macid, u8 subframes,
				       u8 segments, u16 total_len, u8 tid,
				       bool has_tx_flags, bool is_ap_vif,
				       bool smps_dynamic);
	void (*key)(void *wfo_ctx, u8 macid, u8 keyidx, u8 hw_key_idx,
		    u64 tx_pn, bool pairwise_ccmp, bool added);
	int (*flush_key)(void *wfo_ctx, unsigned int hw_key_idx);
	void (*flush)(void *wfo_ctx, bool drop);
	void (*sta_add)(void *wfo_ctx, const struct cortina_wfo_sta_caps *caps);
	void (*sta_remove)(void *wfo_ctx, u8 macid);
	void (*sta_assoc)(void *wfo_ctx,
			  const struct cortina_wfo_sta_caps *caps,
			  bool associated);
	void (*sta_set_4addr)(void *wfo_ctx, u8 macid, bool enabled);
	void (*sta_notify)(void *wfo_ctx, u8 macid, bool asleep);
	void (*vif_up)(void *wfo_ctx, const struct cortina_wfo_vif_info *vif);
	void (*vif_down)(void *wfo_ctx,
			 const struct cortina_wfo_vif_info *vif);
	void (*conf_tx)(void *wfo_ctx, u16 ac, u32 val);
	int (*status_show)(void *wfo_ctx, struct seq_file *m);
	bool (*release_buffered_frames)(void *wfo_ctx, u8 macid, u16 tids,
					int num_frames, bool is_uapsd,
					bool more_data);
	bool (*has_buffered_frames)(void *wfo_ctx, u8 macid, u16 tids);
};

/**
 * struct cortina_wfo - the packet engine Wi-Fi offload block
 * @dev: platform device of the block
 * @ops: operations the Wi-Fi driver calls
 *
 * Drvdata of the platform device bound to the "cortina,taurus-wfo" node.
 */
struct cortina_wfo {
	struct device *dev;
	const struct cortina_wfo_backend_ops *ops;
};

/**
 * cortina_wfo_get() - find the offload block of a Wi-Fi device
 * @dev: Wi-Fi device whose node has a "cortina,wfo" phandle
 *
 * Return: the block with a reference on its module, ERR_PTR(-ENODEV) when
 * the node names none, or ERR_PTR(-EPROBE_DEFER) when its driver is not
 * bound yet. Release it with cortina_wfo_put().
 */
static inline struct cortina_wfo *cortina_wfo_get(struct device *dev)
{
	struct device_node *np;
	struct platform_device *pdev;
	struct cortina_wfo *wfo;

	np = of_parse_phandle(dev->of_node, "cortina,wfo", 0);
	if (!np)
		return ERR_PTR(-ENODEV);
	pdev = of_find_device_by_node(np);
	of_node_put(np);
	if (!pdev)
		return ERR_PTR(-ENODEV);

	wfo = platform_get_drvdata(pdev);
	if (!wfo || !try_module_get(wfo->ops->owner)) {
		put_device(&pdev->dev);
		return ERR_PTR(-EPROBE_DEFER);
	}
	return wfo;
}

static inline void cortina_wfo_put(struct cortina_wfo *wfo)
{
	module_put(wfo->ops->owner);
	put_device(wfo->dev);
}

#endif /* _LINUX_CORTINA_WFO_H */
