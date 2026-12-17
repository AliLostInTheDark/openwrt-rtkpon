/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Cortina Taurus packet engine Wi-Fi offload (WFO) for rtw89.
 *
 * PE1 runs the TX path of a radio and PE0 its RX path. The host keeps one
 * struct wfo_radio per rtw89 device and talks to the engines through the
 * mailbox and tables described in wfo_mbox.h.
 */
#ifndef WFO_H
#define WFO_H

#include <linux/bitmap.h>
#include <linux/dma-mapping.h>
#include <linux/hrtimer.h>
#include <linux/if_ether.h>
#include <linux/interrupt.h>
#include <linux/mempool.h>
#include <linux/mutex.h>
#include <linux/scatterlist.h>
#include <linux/seq_file.h>
#include <linux/soc/cortina/cortina-wfo.h>
#include <linux/spinlock.h>
#include <linux/wait.h>
#include <linux/workqueue.h>

#include "wfo_mbox.h"
#include "wfo_regs.h"

#define WFO_MACIDS			CORTINA_WFO_MAX_MACIDS
#define WFO_TIDS			CORTINA_WFO_MAX_TIDS
#define WFO_ACS				4
#define WFO_AC_BE			2
/* wfo_traffic_peer.mode */
#define WFO_TRAFFIC_IDLE		0
#define WFO_TRAFFIC_TX			1
#define WFO_TRAFFIC_RX			2
#define WFO_TRAFFIC_BIDIR		3
#define WFO_AMSDU_MAX_SUBFRAMES		9
#define WFO_SLOTS			2
#define WFO_CORES			2

/* TX ring occupancy thresholds for mac80211 queue stop/wake */
#define WFO_TX_STOP			(WFO_TX_ENTRIES - 32)
#define WFO_TX_WAKE			(WFO_TX_ENTRIES - 128)
#define WFO_TX_REQ_STOP			(WFO_TX_REQ_ENTRIES - 32)
#define WFO_TX_REQ_WAKE			128
#define WFO_TX_FRAG_BYTES		2047
#define WFO_TX_ADDRS			10
/* A short WD frees 24 bytes: (128 - 32 - 8) / 6 addresses, one per header */
#define WFO_TX_SHORT_ADDRS		14
#define WFO_TX_MAX_SEGS			(WFO_TX_SHORT_ADDRS - 1)

/* txq_schedule bits */
#define WFO_TXQ_OWNED			BIT(0)
#define WFO_TXQ_RERUN			BIT(1)
#define WFO_TXQ_EXPEDITE		BIT(2)
#define WFO_TXQ_FLUSH			BIT(3)

/* HE160 BE batching for a single dominant peer */
#define WFO_BATCH_US			300
#define WFO_BATCH_RX_US			800
#define WFO_BATCH_BULK_RX_US		1600
#define WFO_BATCH_FRAMES		8
#define WFO_BATCH_BIDIR_FRAMES		6
#define WFO_BATCH_TAIL_BYTES		9500
#define WFO_BATCH_CPU			1
#define WFO_BATCH_ALT_CPU		3

#define WFO_PRELOAD_MAX			4
#define WFO_PS_TIMEOUT_SEC		10

/* Firmware rate words used before rate adaptation reports */
#define WFO_RATE_CCK1			0x00
#define WFO_RATE_OFDM6			0x04
/* Host-only marker in wfo_peer.rate: the cached rate word is valid */
#define WFO_PEER_RATE_VALID		BIT(31)

typedef void (*wfo_engine_fault_cb)(void *ctx);

struct wfo_engine;
struct wfo_radio;

/*
 * Private state of the offload block: the two packet engines, the soft interrupt lines they
 * raise and the radios attached to them. Bound to the "cortina,taurus-wfo"
 * node, which also supplies the DMA pool.
 */
struct wfo_block {
	struct cortina_wfo pub;

	/* Lock order: lifecycle, sysfs, lock, fault_lock */
	struct mutex lifecycle;	/* engine creation, boot, attach, teardown */
	struct mutex lock;	/* engine state and fault callbacks */
	spinlock_t fault_lock;	/* engines table seen by the fault interrupt */
	struct wfo_engine *engines[WFO_CORES];
	u32 fault_addr;

	struct mutex irq_lock;	/* soft interrupt setup and radio slots */
	void __iomem *soft;
	unsigned int event_irq;
	unsigned int fault_irq;
	struct wfo_radio *irq_radios[WFO_SLOTS];
	u64 event_irqs;
	u64 fault_irqs;
};

#define to_wfo_block(p)	container_of(p, struct wfo_block, pub)

struct wfo_engine_stats {
	bool configured;
	bool running;
	bool fault;
	u32 prid;
	u32 heartbeat;
	u32 uptime_ms;
	u32 window_cycles;
	u32 busy_cycles;
	u32 util_permille;
	u32 fault_count;
	u32 recovery_count;
};

/* One radio's context on one packet engine */
struct wfo_pe_ctx {
	struct wfo_block *wfo;
	struct device *dev;		/* engine platform device, owns DMA */
	void *memory;
	dma_addr_t dma;
	size_t bytes;
	unsigned int core;
	unsigned int slot;
	bool attached;
	wfo_engine_fault_cb fault_cb;
	void *fault_ctx;
};

struct wfo_tx_map {
	struct scatterlist sg[WFO_TX_MAX_SEGS + 1];
	unsigned int count;
	unsigned int dma_count;
};

struct wfo_tx_slot {
	struct sk_buff *skb;
	struct wfo_tx_map *map;
	dma_addr_t dma;
	unsigned int bytes;
	u8 ring;
	u8 key_index;
	u8 macid;
	u8 tid;			/* WFO_TIDS: management frame */
	bool encrypted;
	bool pe_sequence;
	bool firmware_rate;
	bool quota_counted;
};

struct wfo_rx_buf {
	u8 *data;
	dma_addr_t dma;
};

struct wfo_ul_seen {
	u32 frames;
	u32 bytes;
	u32 msdus;
};

struct wfo_bfee {
	u32 rrsc;
	u8 nc;
	u8 nr;
	u8 cb;
	bool he;
};

struct wfo_traffic_peer {
	u64 sample_ns;
	u32 tx_seen;
	u32 rx_seen;
	u32 ni_tx_bytes_seen;
	u32 ni_tx_pkts_seen;
	u32 tx_kbits;
	u32 rx_kbits;
	u32 rx_cost;
	u32 smooth_tx;
	u32 smooth_rx;
	u16 rate;
	u16 max_bytes;
	u16 amsdu_bytes;
	u8 max_num;
	u8 amsdu_num;
	u8 bandwidth;
	u8 nss;
	u8 mode;
	u8 smooth_mode;
	bool band5g;
	bool he;
	bool vht;
};

struct wfo_peer {
	u8 addr[ETH_ALEN];
	u8 bssid[ETH_ALEN];
	struct net_device *netdev;
	u32 wifi_id;

	bool is_sta;
	bool qos;
	bool client;		/* we are the station, the peer is the AP */
	bool use_4addr;		/* 4-address WDS/STA frame format */
	bool asleep;
	bool authorized;
	bool ap_isolate;
	bool preload;
	bool short_wd;
	bool has_key;
	u8 keyidx;
	u8 ampdu_density;
	u8 bw;
	u16 ra_rate;
	u32 rate;		/* request word 3 | WFO_PEER_RATE_VALID */
	u32 key_word;		/* request word 5 key fields */

	u16 tx_ba[WFO_TIDS];
	u16 rx_ba0;
	u32 ac_pending[WFO_ACS];
	u32 arm_rx_bytes;
	u32 arm_tx_bytes;
	u32 arm_tx_pkts;

	u16 route_tim;
	u32 tx_activity_seen[WFO_TIDS];

	/* a PS service period, served one PE grant per frame */
	u32 ps_gen;
	u16 sp_tids;
	u8 sp_left;
	u8 sp_tid;
	bool sp_uapsd;
	bool sp_more;
	bool sp_eosp;
	unsigned long ba_retry[WFO_TIDS];

	u8 ul_trigger_tids;
	u16 ul_pending_tids;
	struct wfo_ul_seen ul_seen[WFO_UL_TIDS];
	u64 ul_inval_ns[WFO_UL_TIDS];

	struct wfo_bfee bfee;
	struct wfo_traffic_peer traffic;
};

struct wfo_vif {
	bool valid;
	bool ap_isolate;
	enum cortina_wfo_iftype iftype;
	u8 mac_id;
	u8 addr[ETH_ALEN];
	struct net_device *netdev;	/* reference held */
	u32 wifi_id;
};

struct wfo_tx {
	u32 command;
	unsigned int producer;
	unsigned int consumer_cached;
	unsigned int ring_producer[WFO_TX_RINGS];
	unsigned int occupied;
	DECLARE_BITMAP(pending, WFO_TX_ENTRIES);
	struct wfo_tx_slot slots[WFO_TX_ENTRIES];
	mempool_t *maps;

	bool queues_stopped;
	bool paused;
	bool credit_wake;
	bool checksum;
	u32 wmm_quota;
	struct delayed_work credit_poll;

	atomic_t schedule;
	struct tasklet_struct tasklet;
	struct hrtimer batch_timer;
	struct work_struct batch_dispatch;
	ktime_t tail_deadline;
	unsigned int batch_cpu;
	unsigned int batch_us;
	unsigned int batch_frames;

	u8 *ring;
	u8 *wd_pages;
	u8 *headers;
	dma_addr_t ring_dma;
	dma_addr_t wd_pages_dma;
	dma_addr_t headers_dma;

	u64 submitted;
	u64 completed;
	u64 full;
	u64 scatter_packets;
	u64 scatter_segments;
	u64 amsdu_packets;
	u64 linearized;
	u64 short_wd_packets;
	u64 queue_stops;
	u64 queue_wakes;
	u64 status_count[8];
	u64 polluted;
	u64 ba_refreshes;
	unsigned int max_occupied;
	u32 last_fail_report;
	u16 last_fail_seq;
	u32 ps_buffered_seen;
	u32 ni_sent_seen;
};

struct wfo_rx {
	u32 command;
	bool pool_ready;
	struct wfo_rx_buf *bufs;
	unsigned int nbufs;
	u32 *addresses;
	dma_addr_t addresses_dma;
	u8 *rxbd;
	dma_addr_t rxbd_dma;
	u8 *rpqbd;
	dma_addr_t rpqbd_dma;
	u8 *rpq_bufs;
	dma_addr_t rpq_bufs_dma;
	u8 *forward;
	dma_addr_t forward_dma;
	u16 slot_ids[WFO_RX_ENTRIES];
	unsigned int consumer;
	unsigned int tag;
	unsigned int rpq_consumer;
	unsigned int rpq_tag;
	u32 dfs_epoch[2];
	u32 forward_epoch;
	u32 rdu_seen[2];
	u64 captured;
	u64 delivered;
	u64 malformed;
};

struct wfo_uplink {
	struct mutex lock;		/* states, peer ul_* fields, bfee */
	void *states;
	dma_addr_t states_dma;
	u32 default_wifi_id;
	u32 forwarded_seen;
	u32 inval_eps;
	u32 inval_hist[5];
	bool armed;
};

struct wfo_ni {
	struct device *dev;
	bool active;
	u32 cpu;
	u32 eq;
	u32 vp;
	u32 vp_read;
	dma_addr_t uplink_dma;
	u32 epp_base;
	u32 epp_cursor;
	u32 epp_shift;
	u32 epp_cursors[8];
};

struct wfo_wmm {
	u64 sample_ns;
	u32 ac_seen[WFO_ACS];
	u32 hold_ms;
	u8 streams;
	bool enabled;
};

struct wfo_traffic {
	struct delayed_work work;
	struct wfo_wmm wmm;
	unsigned int peer;		/* dominant macid, 0 = none */
	bool busy;
	u32 edca_be;			/* last value written by the sampler */
	u32 edca_wmm_saved[2];		/* BE, BK before WMM quota mode */
	u32 edca_be_saved;		/* BE before WFO attached */
	bool edca_be_valid;
};

struct wfo_radio {
	struct wfo_block *wfo;
	struct device *host_dma_dev;	/* PCIe device, maps TX skbs */
	struct device *dma_dev;		/* PE1 device, owns rings and buffers */
	const struct cortina_wfo_host_ops *host_ops;
	void *host_ctx;
	enum cortina_wfo_chip chip;
	u8 rfe_type;
	unsigned int slot;

	struct wfo_pe_ctx pe1;		/* TX */
	struct wfo_pe_ctx pe0;		/* RX */
	bool attached;
	bool running;
	bool tx_active;
	bool rx_owned;

	spinlock_t lock;		/* tx slots, peer TX tables, run state */
	wait_queue_head_t wait;
	struct delayed_work work;	/* RX drain */
	struct work_struct ps_work;
	struct work_struct recovery_work;

	struct wfo_tx tx;
	struct wfo_rx rx;
	struct wfo_uplink ul;
	struct wfo_ni ni;
	struct wfo_traffic traffic;

	struct wfo_vif vifs[CORTINA_WFO_MAX_VIFS];
	struct wfo_peer peers[WFO_MACIDS];
	DECLARE_BITMAP(preload_peers, WFO_MACIDS);
	DECLARE_BITMAP(sp_peers, WFO_MACIDS);	/* in a PS service period */
	DECLARE_BITMAP(ps_peers, WFO_MACIDS);	/* dozing */
	u16 bfee_default[2];
	bool bfee_active;
};

/* Host register access through rtw89 */
static inline u32 wfo_r32(struct wfo_radio *r, u32 reg)
{
	return r->host_ops->read32(r->host_ctx, reg);
}

static inline u16 wfo_r16(struct wfo_radio *r, u32 reg)
{
	return r->host_ops->read16(r->host_ctx, reg);
}

static inline void wfo_w32(struct wfo_radio *r, u32 reg, u32 val)
{
	r->host_ops->write32(r->host_ctx, reg, val);
}

static inline void wfo_w16(struct wfo_radio *r, u32 reg, u16 val)
{
	r->host_ops->write16(r->host_ctx, reg, val);
}

static inline void wfo_w8_clr(struct wfo_radio *r, u32 reg, u8 bits)
{
	r->host_ops->write8_clr(r->host_ctx, reg, bits);
}

static inline void wfo_w32_set(struct wfo_radio *r, u32 reg, u32 bits)
{
	wfo_w32(r, reg, wfo_r32(r, reg) | bits);
}

static inline void wfo_w32_clr(struct wfo_radio *r, u32 reg, u32 bits)
{
	wfo_w32(r, reg, wfo_r32(r, reg) & ~bits);
}

/* Write val into the field selected by mask */
static inline void wfo_w32_mask(struct wfo_radio *r, u32 reg, u32 mask, u32 val)
{
	u32 orig = wfo_r32(r, reg);

	wfo_w32(r, reg, (orig & ~mask) | ((val << __ffs(mask)) & mask));
}

/* PE context memory: mailbox and table pointers */
static inline struct wfo_tx_mbox *wfo_tx_mbox(struct wfo_radio *r)
{
	return r->pe1.memory + WFO_MBOX_OFFSET;
}

static inline struct wfo_rx_mbox *wfo_rx_mbox(struct wfo_radio *r)
{
	return r->pe0.memory + WFO_MBOX_OFFSET;
}

#define wfo_pe1_rd(r, field)		READ_ONCE(wfo_tx_mbox(r)->field)
#define wfo_pe1_wr(r, field, val)	WRITE_ONCE(wfo_tx_mbox(r)->field, val)
#define wfo_pe0_rd(r, field)		READ_ONCE(wfo_rx_mbox(r)->field)
#define wfo_pe0_wr(r, field, val)	WRITE_ONCE(wfo_rx_mbox(r)->field, val)

static inline void *wfo_pe1_tbl(struct wfo_radio *r, u32 offset)
{
	return r->pe1.memory + offset;
}

static inline void *wfo_pe0_tbl(struct wfo_radio *r, u32 offset)
{
	return r->pe0.memory + offset;
}

/* Word of a per-(macid, tid) or per-macid u32 table in the PE1 context */
static inline u32 *wfo_pe1_tid(struct wfo_radio *r, u32 table,
			       unsigned int macid, unsigned int tid)
{
	return wfo_pe1_tbl(r, table + (macid * WFO_TIDS + tid) * 4);
}

static inline u32 *wfo_pe1_peer(struct wfo_radio *r, u32 table,
				unsigned int macid)
{
	return wfo_pe1_tbl(r, table + macid * 4);
}

static inline u32 *wfo_tmpl(struct wfo_radio *r, unsigned int macid)
{
	return wfo_pe1_tbl(r, WFO_TX_PEER_TMPL + macid * WFO_REQ_HDR_WORDS * 4);
}

static inline u32 *wfo_ul_tid(struct wfo_radio *r, unsigned int macid,
			      unsigned int tid)
{
	return r->ul.states + (macid * WFO_UL_TIDS + tid) * WFO_UL_TID_BYTES;
}

static inline u32 *wfo_ul_config(struct wfo_radio *r, unsigned int macid)
{
	return r->ul.states + WFO_UL_PEER_CONFIG + macid * 4;
}

static inline void wfo_sync_state(struct wfo_radio *r)
{
	if (r->host_ops->set_state)
		r->host_ops->set_state(r->host_ctx, READ_ONCE(r->attached),
				       READ_ONCE(r->tx_active),
				       READ_ONCE(r->rx_owned));
}

/* CPU0 takes the WFO event interrupt; CPU2 polls the LAN receive NAPI */
static inline int wfo_work_cpu(void)
{
	return cpu_online(0) ? 0 : WORK_CPU_UNBOUND;
}

static inline bool wfo_is_8852c(const struct wfo_radio *r)
{
	return r->chip == CORTINA_WFO_CHIP_8852C;
}

extern const u8 wfo_tid_to_ac[WFO_TIDS];

/* PE1 queueing policy */
#define WFO_PS_QUEUE_LIMIT		512	/* NI frames queued per sleeping peer */
/* per TID of an awake peer: a quarter of the radio's NI pool (4096 and 1248 buffers) */
#define WFO_AWAKE_QUEUE_LIMIT(slot)	((slot) ? 312 : 1024)
#define WFO_NI_BURST			64	/* consecutive NI MPDUs per peer and TID */
#define WFO_AIRTIME_QUANTUM_NS		2000000	/* airtime deficit quantum */
#define WFO_AMSDU_TIMEOUT_US		300	/* A-MSDU aggregation flush timeout */
#define WFO_AMSDU_MIN_PKT		1	/* MSDUs queued before an early flush */

/* wfo_engine.c */
int wfo_engine_ctx_alloc(struct wfo_block *wfo, struct wfo_pe_ctx *ctx,
			 unsigned int slot, unsigned int core, size_t bytes);
void wfo_engine_ctx_free(struct wfo_pe_ctx *ctx);
int wfo_engine_ctx_start(struct wfo_pe_ctx *ctx);
int wfo_engine_ctx_stop(struct wfo_pe_ctx *ctx);
void wfo_engine_fault_notify(struct wfo_block *wfo, u32 address);
void wfo_engine_report_faults(struct wfo_block *wfo);
void wfo_engine_note_recovery(struct wfo_block *wfo, unsigned int core);
int wfo_engine_stats(struct wfo_block *wfo, unsigned int core,
		     struct wfo_engine_stats *st);

/* wfo_irq.c */
int wfo_irq_register(struct wfo_radio *r);
void wfo_irq_unregister(struct wfo_radio *r);
void wfo_kick(struct wfo_radio *r);

/* wfo_dma.c */
void wfo_dma_pause(struct wfo_radio *r);
void wfo_dma_resume(struct wfo_radio *r);
void wfo_dma_wait_idle(struct wfo_radio *r);
int wfo_dma_alloc(struct wfo_radio *r);
void wfo_dma_free(struct wfo_radio *r);
int wfo_dma_configure(struct wfo_radio *r);

/* wfo_ni.c */
int wfo_ni_get(struct wfo_radio *r);
void wfo_ni_put(struct wfo_radio *r);
void wfo_ni_prepare(struct wfo_radio *r);
void wfo_ni_release(struct wfo_radio *r);
void wfo_ni_sync_tuning(struct wfo_radio *r);
u32 wfo_ni_wifi_id(struct wfo_radio *r, struct net_device *netdev);
void wfo_ni_route(struct wfo_radio *r, unsigned int macid, bool add);
struct wfo_vif *wfo_vif_upsert(struct wfo_radio *r,
			       const struct cortina_wfo_vif_info *info);
struct wfo_vif *wfo_vif_upsert_peer(struct wfo_radio *r,
				    const struct cortina_wfo_sta_caps *caps);
struct wfo_vif *wfo_vif_find(struct wfo_radio *r, struct net_device *netdev,
			     const u8 *addr);
void wfo_vif_clear(struct wfo_radio *r, struct wfo_vif *vif);
void wfo_vif_refresh_default(struct wfo_radio *r);
struct wfo_vif *wfo_vif_primary(struct wfo_radio *r);
void wfo_vifs_release(struct wfo_radio *r);

/* wfo_tx.c */
void wfo_tx_init(struct wfo_radio *r);
int wfo_tx_start(struct wfo_radio *r);
void wfo_tx_stop(struct wfo_radio *r);
int wfo_tx_pause(struct wfo_radio *r);
void wfo_tx_open(struct wfo_radio *r);
void wfo_tx_cancel(struct wfo_radio *r);
void wfo_tx_release_slots(struct wfo_radio *r);
void wfo_tx_report(struct wfo_radio *r, const u8 *data, unsigned int len);
void wfo_tx_wake_check(struct wfo_radio *r);
bool wfo_tx_short_wd_ok(struct wfo_radio *r, unsigned int macid,
			unsigned int tid, unsigned int len);
int wfo_tx_flush_wait(struct wfo_radio *r, int key_index,
		      unsigned int timeout_ms);
int wfo_tx_request(void *wfo_ctx, struct sk_buff *skb,
		   const struct cortina_wfo_tx_info *tx_info);
bool wfo_wake_tx_queue(void *wfo_ctx, u8 macid, u8 ac, u8 tid, bool is_ap,
		       unsigned long depth_frames);
int wfo_flush_key(void *wfo_ctx, unsigned int hw_key_idx);
void wfo_flush(void *wfo_ctx, bool drop);

/* wfo_rx.c */
int wfo_rx_start(struct wfo_radio *r);
void wfo_rx_stop(struct wfo_radio *r);
void wfo_rx_open(struct wfo_radio *r);
void wfo_rx_work(struct work_struct *work);
int wfo_rx_poll(void *wfo_ctx, int budget);

/* wfo_uplink.c */
int wfo_ul_alloc(struct wfo_radio *r);
void wfo_ul_free(struct wfo_radio *r);
void wfo_ul_arm(struct wfo_radio *r);
void wfo_ul_activate_locked(struct wfo_radio *r, unsigned int macid);
void wfo_ul_deactivate(struct wfo_radio *r, unsigned int macid);
void wfo_ul_seed(struct wfo_radio *r, const struct cortina_wfo_rx_meta *meta);
void wfo_ul_sync(struct wfo_radio *r);

/* wfo_sta.c */
void wfo_peer_clear(struct wfo_radio *r, unsigned int macid);
void wfo_peer_ids(struct wfo_radio *r, unsigned int macid, u8 *addr,
		  u8 *bssid);
void wfo_peers_reset(struct wfo_radio *r);
void wfo_peer_set_vif(struct wfo_radio *r, unsigned int macid,
		      struct wfo_vif *vif);
void wfo_preload_undo(struct wfo_radio *r, unsigned int macid, bool short_wd);
void wfo_bfee_init(struct wfo_radio *r);
u64 wfo_tsf(struct wfo_radio *r);
void wfo_ps_work(struct work_struct *work);
void wfo_rate_report(void *wfo_ctx, u8 macid, u16 hw_rate, bool is_eht,
		     const struct cortina_wfo_sta_caps *caps);
void wfo_ba_session(void *wfo_ctx, u8 macid, enum cortina_wfo_ba_action action,
		    u16 tid, u16 buf_size);
int wfo_peer_ssn(void *wfo_ctx, u8 macid, u16 tid);
u32 wfo_peer_tx_kbits(void *wfo_ctx, u8 macid);
u32 wfo_peer_rx_kbits(void *wfo_ctx, u8 macid);
void wfo_peer_rx_cost(void *wfo_ctx, u8 macid, u32 cost);
bool wfo_can_aggregate_in_amsdu(void *wfo_ctx, u8 macid, u8 subframes,
				u8 segments, u16 total_len, u8 tid,
				bool has_tx_flags, bool is_ap_vif,
				bool smps_dynamic);
void wfo_key(void *wfo_ctx, u8 macid, u8 keyidx, u8 hw_key_idx, u64 tx_pn,
	     bool pairwise_ccmp, bool added);
void wfo_sta_add(void *wfo_ctx, const struct cortina_wfo_sta_caps *caps);
void wfo_sta_remove(void *wfo_ctx, u8 macid);
void wfo_sta_assoc(void *wfo_ctx, const struct cortina_wfo_sta_caps *caps,
		   bool associated);
void wfo_sta_set_4addr(void *wfo_ctx, u8 macid, bool enabled);
void wfo_sta_notify(void *wfo_ctx, u8 macid, bool asleep);
bool wfo_release_buffered_frames(void *wfo_ctx, u8 macid, u16 tids,
				 int num_frames, bool is_uapsd, bool more_data);
bool wfo_has_buffered_frames(void *wfo_ctx, u8 macid, u16 tids);

/* wfo_traffic.c */
void wfo_traffic_init(struct wfo_radio *r);
void wfo_traffic_start(struct wfo_radio *r);
void wfo_traffic_stop(struct wfo_radio *r);
void wfo_traffic_peer_init(struct wfo_radio *r, unsigned int macid,
			   const struct cortina_wfo_sta_caps *caps);
void wfo_traffic_restore(struct wfo_radio *r);
void wfo_conf_tx(void *wfo_ctx, u16 ac, u32 val);

/* wfo_main.c */
void wfo_vif_up(void *wfo_ctx, const struct cortina_wfo_vif_info *vif);
void wfo_vif_down(void *wfo_ctx, const struct cortina_wfo_vif_info *vif);

/* wfo_debugfs.c */
int wfo_status_show(void *wfo_ctx, struct seq_file *m);

#endif
