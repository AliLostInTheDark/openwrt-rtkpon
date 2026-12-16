/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Network engine services for the Cortina Taurus Wi-Fi offload (cortina-wfo):
 * a Wi-Fi port number per offloaded netdev and a QM CPU port plus DMA-LSO
 * uplink ring per radio, so the packet engines exchange frames with the NI
 * directly.
 */
#ifndef _LINUX_CORTINA_WIFI_H
#define _LINUX_CORTINA_WIFI_H

#include <linux/netdevice.h>
#include <linux/types.h>

struct device;

/* Wi-Fi port numbers run 1..CORTINA_WIFI_IDS, 0 means none */
#define CORTINA_WIFI_IDS	60

struct cortina_wifi_radio_info {
	u32 cpu;		/* QM CPU port the radio's downlink lands on */
	u32 eq;			/* empty-buffer pool of that port */
	u32 vp;			/* DMA-LSO VP the packet engine feeds */
	u32 vp_read;		/* uplink ring read index at attach */
	dma_addr_t uplink_dma;	/* uplink descriptor ring */
	u32 epp_base;		/* CPU-EPP ring of VOQ 0 */
	u32 epp_cursor;
	u32 epp_shift;		/* log2 of one VOQ's CPU-EPP ring bytes */
	u32 epp_cursors[8];	/* CPU-EPP read pointer per VOQ */
};

/*
 * The NI resets its DMA-LSO engine when a TX wedge is detected. pre_reset runs
 * before it and must stop the radio's uplink; post_reset runs once the radio's
 * uplink VP is re-armed and must restart it. Both may sleep.
 */
struct cortina_ni_dma_reset_ops {
	void (*pre_reset)(void *ctx);
	void (*post_reset)(void *ctx);
};

int cortina_ni_wifi_register_reset(struct device *ni, unsigned int slot,
				   const struct cortina_ni_dma_reset_ops *ops,
				   void *ctx);
void cortina_ni_wifi_unregister_reset(struct device *ni, unsigned int slot);
int cortina_ni_wifi_attach(struct device *ni, struct net_device *netdev);
void cortina_ni_wifi_detach(struct device *ni, struct net_device *netdev);
int cortina_ni_wifi_id(struct device *ni, struct net_device *netdev);
int cortina_ni_wifi_peer_route(struct device *ni, struct net_device *netdev,
			       const u8 *addr, unsigned int destination);
int cortina_ni_wifi_radio_attach(struct device *ni, unsigned int slot,
				 struct cortina_wifi_radio_info *info);
void cortina_ni_wifi_radio_detach(struct device *ni, unsigned int slot);
int cortina_ni_wifi_bid_chain_return(struct device *ni, unsigned int slot,
				     u32 head_pa);
u32 cortina_ni_wifi_vp_read(struct device *ni, unsigned int slot);

/* ndo_setup_tc of an offloaded Wi-Fi netdev: flowtable hardware offload */
int cortina_wifi_setup_tc(struct net_device *dev, enum tc_setup_type type,
			  void *type_data);

#endif /* _LINUX_CORTINA_WIFI_H */
