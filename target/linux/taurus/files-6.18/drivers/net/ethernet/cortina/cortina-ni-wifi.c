// SPDX-License-Identifier: GPL-2.0-only
/*
 * Wi-Fi offload support of the network engine, for cortina-wfo.
 *
 * Radio n gets QM CPU port 4 + n and DMA-LSO VP 9 + n. Frames the L3FE sends
 * to that CPU port land in an empty-buffer pool and CPU-EPP rings of the
 * radio's own, which the TX packet engine drains and recycles. The RX packet
 * engine queues uplink frames on the VP's descriptor ring; they enter the
 * forwarding engine with source port CA_NI_LSPID_WIFI and their Wi-Fi port
 * number as metadata, and a lookup miss reaches CPU port 0 with both, to be
 * delivered to that port's netdev.
 */
#include <linux/bitfield.h>
#include <linux/dma-mapping.h>
#include <linux/etherdevice.h>
#include <linux/export.h>
#include <linux/iopoll.h>
#include <linux/netdevice.h>
#include <linux/rcupdate.h>

#include "cortina-ni.h"

#define CA_NI_WIFI_CPU_BASE		4	/* QM CPU port of radio 0 */
#define CA_NI_WIFI_VP_BASE		9	/* DMA-LSO VP of radio 0 */
#define CA_NI_WIFI_VOQS			8
#define CA_NI_WIFI_BUF_SIZE		2048
#define CA_NI_WIFI_BUF_SIZE_IDX		5	/* CFG2 buffer-size index of 2048 */
#define CA_NI_WIFI_CHUNK_BUFS		256
#define CA_NI_WIFI_EPP_SHIFT		15	/* 32 KiB CPU-EPP ring per VOQ */
#define CA_NI_WIFI_EPP_BYTES		BIT(CA_NI_WIFI_EPP_SHIFT)
#define CA_NI_WIFI_UPLINK_DEPTH		10	/* log2 of the uplink ring entries */
#define CA_NI_WIFI_UPLINK_ENTRIES	BIT(CA_NI_WIFI_UPLINK_DEPTH)
#define CA_NI_WIFI_UPLINK_BYTES		(CA_NI_WIFI_UPLINK_ENTRIES * 8)
#define CA_NI_WIFI_CREDIT_PROFILE	1	/* TE CB port threshold profile */
#define CA_NI_WIFI_CPU_PDPID		9	/* AAL_PPORT_CPU */
#define CA_NI_WIFI_ELPB_D0		0x2	/* egr_port_stp forward only */

/*
 * The pools must not overlap the BIDs or profiles of the pools the RX path
 * owns: EQ4/EQ5 (BIDs 0-1023, EQ profiles 4 and 5), EQ12 (1200-1455,
 * profile 3) and EQ0 (3584-3826, profile 0). The EQ profile also indexes
 * the EPP FIFO and the TE CB EQ threshold profiles, which have 8 entries.
 */
static const struct cortina_ni_wifi_cfg {
	u8 eq;
	u8 eq_prof;
	u8 voq_prof;	/* TE CB VOQ threshold profile */
	u16 bid_base;
	u16 bufs;
} cortina_ni_wifi_cfgs[CA_NI_WIFI_RADIOS] = {
	{ .eq = 3,  .eq_prof = 2, .voq_prof = 1, .bid_base = 4096, .bufs = 4096 },
	{ .eq = 14, .eq_prof = 7, .voq_prof = 2, .bid_base = 2048, .bufs = 1248 },
};

static_assert(DIV_ROUND_UP(4096, CA_NI_WIFI_CHUNK_BUFS) <= CA_NI_WIFI_CHUNKS);

static inline void __iomem *wifi_ni(struct cortina_ni *ni)
{
	return ni->win[CA_NI_WIN_NI];
}

static inline void __iomem *wifi_dma(struct cortina_ni *ni)
{
	return ni->win[CA_NI_WIN_DMA];
}

static void wifi_rmw(struct cortina_ni *ni, u32 off, u32 clr, u32 set)
{
	writel((readl(wifi_ni(ni) + off) & ~clr) | set, wifi_ni(ni) + off);
}

static unsigned int wifi_chunk_bufs(const struct cortina_ni_wifi_cfg *cfg,
				    unsigned int chunk)
{
	unsigned int start = chunk * CA_NI_WIFI_CHUNK_BUFS;

	return start < cfg->bufs ?
	       min(cfg->bufs - start, CA_NI_WIFI_CHUNK_BUFS) : 0;
}

static void cortina_ni_wifi_free(struct cortina_ni *ni, unsigned int slot)
{
	const struct cortina_ni_wifi_cfg *cfg = &cortina_ni_wifi_cfgs[slot];
	struct cortina_ni_wifi_radio *radio = &ni->wifi_radio[slot];
	unsigned int c;

	for (c = 0; c < CA_NI_WIFI_CHUNKS; c++) {
		if (radio->chunk[c])
			dma_free_coherent(ni->dev, wifi_chunk_bufs(cfg, c) *
					  CA_NI_WIFI_BUF_SIZE, radio->chunk[c],
					  radio->chunk_dma[c]);
		radio->chunk[c] = NULL;
	}
	if (radio->epp)
		dma_free_coherent(ni->dev, CA_NI_WIFI_VOQS * CA_NI_WIFI_EPP_BYTES,
				  radio->epp, radio->epp_dma);
	radio->epp = NULL;
	if (radio->uplink)
		dma_free_coherent(ni->dev, CA_NI_WIFI_UPLINK_BYTES,
				  radio->uplink, radio->uplink_dma);
	radio->uplink = NULL;
}

/* the QM and DMA-LSO take 32-bit addresses; pool buffers 128-byte aligned */
static void *wifi_alloc(struct cortina_ni *ni, size_t size, dma_addr_t *dma)
{
	void *va = dma_alloc_coherent(ni->dev, size, dma, GFP_KERNEL);

	if (va && (upper_32_bits(*dma + size - 1) || (*dma & 0x7f))) {
		dma_free_coherent(ni->dev, size, va, *dma);
		return NULL;
	}
	return va;
}

static int cortina_ni_wifi_alloc(struct cortina_ni *ni, unsigned int slot)
{
	const struct cortina_ni_wifi_cfg *cfg = &cortina_ni_wifi_cfgs[slot];
	struct cortina_ni_wifi_radio *radio = &ni->wifi_radio[slot];
	unsigned int c, n;

	for (c = 0; (n = wifi_chunk_bufs(cfg, c)); c++) {
		radio->chunk[c] = wifi_alloc(ni, n * CA_NI_WIFI_BUF_SIZE,
					     &radio->chunk_dma[c]);
		if (!radio->chunk[c])
			goto err;
	}
	radio->epp = wifi_alloc(ni, CA_NI_WIFI_VOQS * CA_NI_WIFI_EPP_BYTES,
				&radio->epp_dma);
	if (!radio->epp)
		goto err;
	radio->uplink = wifi_alloc(ni, CA_NI_WIFI_UPLINK_BYTES,
				   &radio->uplink_dma);
	if (!radio->uplink)
		goto err;
	return 0;

err:
	cortina_ni_wifi_free(ni, slot);
	return -ENOMEM;
}

static void cortina_ni_wifi_eq_program(struct cortina_ni *ni, unsigned int slot)
{
	const struct cortina_ni_wifi_cfg *cfg = &cortina_ni_wifi_cfgs[slot];
	unsigned int cpu = CA_NI_WIFI_CPU_BASE + slot;
	void __iomem *base = wifi_ni(ni);

	writel(CA_NI_QM_CFG0_EQ_EN, base + CA_NI_QM_CFG0_EQ(cfg->eq));
	writel(FIELD_PREP(CA_NI_QM_CFG1_BID_START, cfg->bid_base) |
	       FIELD_PREP(CA_NI_QM_CFG1_TOTAL_BUF_NUM, cfg->bufs),
	       base + CA_NI_QM_CFG1_EQ(cfg->eq));
	writel(FIELD_PREP(CA_NI_QM_CFG2_BUF_SIZE, CA_NI_WIFI_BUF_SIZE_IDX) |
	       CA_NI_QM_CFG2_CPU_EQ | FIELD_PREP(CA_NI_QM_CFG2_REFILL_THS, 24),
	       base + CA_NI_QM_CFG2_EQ(cfg->eq));
	writel(CA_NI_QM_CFG3_CPU_POOL_VAL, base + CA_NI_QM_CFG3_EQ(cfg->eq));
	writel(0, base + CA_NI_QM_CFG4_EQ(cfg->eq));

	writel(FIELD_PREP(CA_NI_QM_EQ_PROF_EQP0, cfg->eq) |
	       FIELD_PREP(CA_NI_QM_EQ_PROF_EQP1, 0xf),
	       base + CA_NI_QM_EQ_PROFILE(cfg->eq_prof));
	writel(cfg->eq_prof, base + CA_NI_QM_DEST_PORT_EQ_CFG(cpu));

	/* commit this pool only: a LOAD_ALL would reset the live RX pools */
	writel(CA_NI_QM_HDM_UNLOCK, base + CA_NI_QM_HDM_WRITE_PROT);
	writel(BIT(cfg->eq), base + CA_NI_QM_EQ_CFG_LOAD);
	udelay(50);
	writel(0, base + CA_NI_QM_EQ_CFG_LOAD);
	writel(0, base + CA_NI_QM_HDM_WRITE_PROT);

	cortina_ni_rx_set_axi_attrib(ni, CA_NI_QM_AXI_ATTR_EQ_BASE + cfg->eq,
				     CA_NI_QM_AXI_ATTR_DDR_POOL);
}

static void cortina_ni_wifi_epp_program(struct cortina_ni *ni,
					unsigned int slot)
{
	const struct cortina_ni_wifi_cfg *cfg = &cortina_ni_wifi_cfgs[slot];
	struct cortina_ni_wifi_radio *radio = &ni->wifi_radio[slot];
	unsigned int cpu = CA_NI_WIFI_CPU_BASE + slot;
	void __iomem *base = wifi_ni(ni);
	unsigned int q;

	/* the packet engine polls the rings: no ARM interrupt for this port */
	wifi_rmw(ni, CA_NI_QM_EPP64_INT_EN1, CA_NI_QM_EPP64_INT_PORT0 << (slot * 8),
		 0);
	writel(FIELD_PREP(CA_NI_QM_EPP_PROF_SIZE, CA_NI_WIFI_EPP_BYTES / 16) |
	       FIELD_PREP(CA_NI_QM_EPP_PROF_TIMER_THS, 15) |
	       FIELD_PREP(CA_NI_QM_EPP_PROF_HIGH_THS, 2),
	       base + CA_NI_QM_CPU_EPP_FIFO_PROF(cfg->eq_prof));
	writel(0, base + CA_NI_QM_CPU_EPP_CFG(cpu));

	for (q = 0; q < CA_NI_WIFI_VOQS; q++) {
		writel(cfg->eq_prof, base + CA_NI_QM_CPU_EPP_FIFO_CFG(cpu, q));
		writel(lower_32_bits(radio->epp_dma) + q * CA_NI_WIFI_EPP_BYTES,
		       base + CA_NI_QM_EPP64_PADDR_START(cpu, q));
	}
}

/* L2FE egress to the CPU port, and the TE CB credits of its pool */
static void cortina_ni_wifi_port_program(struct cortina_ni *ni,
					 unsigned int slot)
{
	const struct cortina_ni_wifi_cfg *cfg = &cortina_ni_wifi_cfgs[slot];
	unsigned int cpu = CA_NI_WIFI_CPU_BASE + slot;
	unsigned int ldpid = CA_NI_LDPID_CPU0 + cpu;
	unsigned int push = cfg->bufs - 4;
	unsigned int port_prof = CA_NI_WIFI_CREDIT_PROFILE + slot;
	void __iomem *base = wifi_ni(ni);
	unsigned int i;

	/* every {MY_MAC, POL, ...} flag combination of the ldpid */
	for (i = 0; i < 8; i++) {
		writel(FIELD_PREP(CA_NI_L2FE_PDPID_MAP_PDPID, CA_NI_WIFI_CPU_PDPID),
		       base + CA_NI_L2FE_PDPID_MAP_DATA);
		cortina_ni_rx_ind_store(ni, CA_NI_L2FE_PDPID_MAP_ACCESS,
					i * 64 | ldpid);
	}
	writel(0, base + CA_NI_L2FE_ELPB_DATA1);
	writel(CA_NI_WIFI_ELPB_D0, base + CA_NI_L2FE_ELPB_DATA0);
	cortina_ni_rx_ind_store(ni, CA_NI_L2FE_ELPB_ACCESS, ldpid);

	writel(FIELD_PREP(CA_NI_TE_CB_PORT_HTH, push / 8) |
	       FIELD_PREP(CA_NI_TE_CB_PORT_LTH, push / 64),
	       base + CA_NI_TE_CB_PORT_THRSH_PROFILE(port_prof));
	writel(FIELD_PREP(CA_NI_TE_CB_PORT_GRPHTH, 0x3fff) |
	       FIELD_PREP(CA_NI_TE_CB_PORT_GRPLTH, 0x3fff),
	       base + CA_NI_TE_CB_PORT_GRPTHRSH_PROFILE(port_prof));
	writel(0, base + CA_NI_TE_CB_VOQ_THRSH_PROFILE_DATA2);
	writel(FIELD_PREP(CA_NI_TE_CB_VOQ_D1_PRVT, 12),
	       base + CA_NI_TE_CB_VOQ_THRSH_PROFILE_DATA1);
	writel(FIELD_PREP(CA_NI_TE_CB_VOQ_D0_HTH, push * 7 / 8) |
	       FIELD_PREP(CA_NI_TE_CB_VOQ_D0_LTH, push * 6 / 8),
	       base + CA_NI_TE_CB_VOQ_THRSH_PROFILE_DATA0);
	cortina_ni_rx_ind_store(ni, CA_NI_TE_CB_VOQ_THRSH_PROFILE_ACCESS,
				cfg->voq_prof);

	writel(FIELD_PREP(CA_NI_TE_CB_FREECNT_CNT0, push) |
	       CA_NI_TE_CB_FREECNT_CNT0_MSB | CA_NI_TE_CB_FREECNT_CNT1_MSB,
	       base + CA_NI_TE_CB_PORT_FREECNT_DATA);
	cortina_ni_rx_ind_store(ni, CA_NI_TE_CB_PORT_FREECNT_ACCESS, cpu);
	wifi_rmw(ni, CA_NI_TE_CB_PORT_THRSH_SELECT0, 3U << (cpu * 2),
		 port_prof << (cpu * 2));
	writel(FIELD_PREP(CA_NI_TE_CB_EQ_TH0, 12) |
	       FIELD_PREP(CA_NI_TE_CB_EQ_TH1, 12),
	       base + CA_NI_TE_CB_EQ_PROFILE_THRSH(cfg->eq_prof));
	for (i = 0; i < CA_NI_WIFI_VOQS; i++) {
		writel(cfg->voq_prof, base + CA_NI_TE_CB_VOQ_THRSH_SELECT_DATA);
		cortina_ni_rx_ind_store(ni, CA_NI_TE_CB_VOQ_THRSH_SELECT_ACCESS,
					cpu * CA_NI_WIFI_VOQS + i);
	}
}

static int cortina_ni_wifi_pool_init(struct cortina_ni *ni, unsigned int slot)
{
	const struct cortina_ni_wifi_cfg *cfg = &cortina_ni_wifi_cfgs[slot];
	struct cortina_ni_wifi_radio *radio = &ni->wifi_radio[slot];
	unsigned int i;
	int ret;

	ret = cortina_ni_wifi_alloc(ni, slot);
	if (ret)
		return ret;

	writel(0, wifi_ni(ni) + CA_NI_QM_VOQ_EN(CA_NI_WIFI_CPU_BASE + slot));
	cortina_ni_wifi_eq_program(ni, slot);
	cortina_ni_wifi_epp_program(ni, slot);

	/* the last few are left out, as the RX path does for its pools */
	for (i = 0; i < cfg->bufs - 4; i++) {
		u32 pa = lower_32_bits(radio->chunk_dma[i / CA_NI_WIFI_CHUNK_BUFS]) +
			 i % CA_NI_WIFI_CHUNK_BUFS * CA_NI_WIFI_BUF_SIZE;

		ret = cortina_ni_rx_pool_push(ni, cfg->eq, pa);
		if (ret) {
			/* the pool now owns some buffers: keep the memory */
			dev_err(ni->dev, "wifi%u pool push %u failed: %d\n",
				slot, i, ret);
			return ret;
		}
	}

	cortina_ni_wifi_port_program(ni, slot);
	radio->pool_ready = true;
	dev_info(ni->dev, "wifi%u pool: cpu %u eq %u bids %u-%u epp %pad\n",
		 slot, CA_NI_WIFI_CPU_BASE + slot, cfg->eq, cfg->bid_base,
		 cfg->bid_base + cfg->bufs - 1, &radio->epp_dma);
	return 0;
}

static void *cortina_ni_wifi_pa_to_va(struct cortina_ni *ni, unsigned int slot,
				      u32 pa)
{
	const struct cortina_ni_wifi_cfg *cfg = &cortina_ni_wifi_cfgs[slot];
	struct cortina_ni_wifi_radio *radio = &ni->wifi_radio[slot];
	unsigned int c, n;

	if (!pa || !radio->pool_ready)
		return NULL;
	for (c = 0; (n = wifi_chunk_bufs(cfg, c)); c++) {
		u32 start = lower_32_bits(radio->chunk_dma[c]);
		u32 bytes = n * CA_NI_WIFI_BUF_SIZE;

		if (pa >= start && pa - start < bytes &&
		    IS_ALIGNED(pa - start, CA_NI_WIFI_BUF_SIZE))
			return (u8 *)radio->chunk[c] + (pa - start);
	}
	return NULL;
}

static void cortina_ni_wifi_epp_drain(struct cortina_ni *ni, unsigned int slot)
{
	const struct cortina_ni_wifi_cfg *cfg = &cortina_ni_wifi_cfgs[slot];
	struct cortina_ni_wifi_radio *radio = &ni->wifi_radio[slot];
	unsigned int cpu = CA_NI_WIFI_CPU_BASE + slot;
	unsigned int entries = CA_NI_WIFI_EPP_BYTES / 8;
	unsigned int reclaimed = 0, failed = 0, q;
	void __iomem *base = wifi_ni(ni);

	if (!radio->epp || !radio->pool_ready)
		return;

	dma_rmb();
	for (q = 0; q < CA_NI_WIFI_VOQS; q++) {
		const __le64 *ring = radio->epp + q * CA_NI_WIFI_EPP_BYTES;
		u32 rdptr = readl(base + CA_NI_QM_EPP64_RDPTR(cpu, q)) &
			    (CA_NI_WIFI_EPP_BYTES - 1) & ~7u;
		u32 wrptr = readl(base + CA_NI_QM_EPP64_WRPTR(cpu, q)) &
			    (CA_NI_WIFI_EPP_BYTES - 1) & ~7u;
		u32 idx = rdptr;
		unsigned int steps = 0;

		while (idx != wrptr && steps++ < entries) {
			u64 desc = le64_to_cpu(READ_ONCE(ring[idx / 8]));
			u32 pa = lower_32_bits(desc) & CA_NI_RX_DESC_PA;

			if (cortina_ni_wifi_pa_to_va(ni, slot, pa)) {
				if (cortina_ni_rx_pool_push(ni, cfg->eq, pa))
					failed++;
				else
					reclaimed++;
			}
			idx = (idx + 8) & (CA_NI_WIFI_EPP_BYTES - 1);
		}
		writel(wrptr, base + CA_NI_QM_EPP64_RDPTR(cpu, q));
	}
	if (reclaimed || failed)
		dev_dbg(ni->dev, "wifi%u epp drain: reclaimed=%u failed=%u\n",
			slot, reclaimed, failed);
}

static void cortina_ni_wifi_port_enable(struct cortina_ni *ni,
					unsigned int slot, bool enable)
{
	unsigned int cpu = CA_NI_WIFI_CPU_BASE + slot;
	void __iomem *base = wifi_ni(ni);

	if (!enable) {
		wifi_rmw(ni, CA_NI_QM_ES_CTRL, BIT(cpu), 0);
		writel(0, base + CA_NI_QM_VOQ_EN(cpu));
		usleep_range(500, 1000);
		cortina_ni_wifi_epp_drain(ni, slot);
		return;
	}
	cortina_ni_wifi_epp_drain(ni, slot);
	writel(CA_NI_QM_VOQ_EN_ALL, base + CA_NI_QM_VOQ_EN(cpu));
	wifi_rmw(ni, CA_NI_QM_ES_CTRL, 0, BIT(cpu));
}

static u32 cortina_ni_wifi_vp_rptr(struct cortina_ni *ni, unsigned int vp)
{
	return readl(wifi_dma(ni) + CA_DMA_LSO_VP_TXQ_RPTR(vp, 0)) &
	       (CA_NI_WIFI_UPLINK_ENTRIES - 1);
}

static int cortina_ni_wifi_vp_start(struct cortina_ni *ni, unsigned int slot)
{
	struct cortina_ni_wifi_radio *radio = &ni->wifi_radio[slot];
	unsigned int vp = CA_NI_WIFI_VP_BASE + slot;
	void __iomem *dma = wifi_dma(ni);
	u32 val;
	int ret;

	writel(0, dma + CA_DMA_LSO_VP_CONTROL(vp));
	writel(0, dma + CA_DMA_LSO_VP_INT_EN(vp));
	memset(radio->uplink, 0, CA_NI_WIFI_UPLINK_BYTES);
	writel(lower_32_bits(radio->uplink_dma) |
	       FIELD_PREP(CA_DMA_LSO_BD_DATA0_DEPTH, CA_NI_WIFI_UPLINK_DEPTH),
	       dma + CA_DMA_LSO_VP_BD_DATA0(vp));
	writel(0, dma + CA_DMA_LSO_VP_BD_DATA1(vp));
	writel(CA_DMA_LSO_BD_ACCESS_GO | CA_DMA_LSO_BD_ACCESS_WRITE |
	       FIELD_PREP(CA_DMA_LSO_BD_ACCESS_TXQ, 0),
	       dma + CA_DMA_LSO_VP_BD_ACCESS(vp));
	ret = readl_poll_timeout(dma + CA_DMA_LSO_VP_BD_ACCESS(vp), val,
				 !(val & CA_DMA_LSO_BD_ACCESS_GO),
				 CA_NI_TX_POLL_US, CA_NI_TX_POLL_TIMEOUT_US);
	if (ret)
		return ret;

	/* uplink frames are looked up: no FE bypass, unlike the CPU VPs */
	writel(0, dma + CA_DMA_LSO_VP_HDRA_CFG(vp));
	writel(CA_DMA_LSO_VP_TXQ_EN(0), dma + CA_DMA_LSO_VP_CONTROL(vp));
	return 0;
}

static void cortina_ni_wifi_vp_stop(struct cortina_ni *ni, unsigned int slot)
{
	unsigned int vp = CA_NI_WIFI_VP_BASE + slot;
	void __iomem *dma = wifi_dma(ni);
	u32 wptr, rptr;

	/*
	 * Let the engine finish what the packet engine queued, and the last
	 * prefetched payload reads retire, before its buffers are freed.
	 */
	wptr = readl(dma + CA_DMA_LSO_VP_TXQ_WPTR(vp, 0)) &
	       (CA_NI_WIFI_UPLINK_ENTRIES - 1);
	if (readl_poll_timeout(dma + CA_DMA_LSO_VP_TXQ_RPTR(vp, 0), rptr,
			       (rptr & (CA_NI_WIFI_UPLINK_ENTRIES - 1)) == wptr,
			       10, 100000))
		dev_warn(ni->dev, "wifi%u uplink drain timed out\n", slot);
	usleep_range(1000, 2000);

	writel(0, dma + CA_DMA_LSO_VP_CONTROL(vp));
	writel(CA_DMA_LSO_HDRA_FEBYPASS, dma + CA_DMA_LSO_VP_HDRA_CFG(vp));
}

int cortina_ni_wifi_radio_attach(struct device *dev, unsigned int slot,
				 struct cortina_wifi_radio_info *info)
{
	struct cortina_ni *ni = dev_get_drvdata(dev);
	unsigned int cpu = CA_NI_WIFI_CPU_BASE + slot;
	struct cortina_ni_wifi_radio *radio;
	unsigned int q;
	int ret;

	if (slot >= CA_NI_WIFI_RADIOS)
		return -EINVAL;

	mutex_lock(&ni->wifi_lock);
	radio = &ni->wifi_radio[slot];
	if (radio->active) {
		ret = -EBUSY;
		goto unlock;
	}
	if (!radio->pool_ready) {
		ret = cortina_ni_wifi_pool_init(ni, slot);
		if (ret)
			goto unlock;
	}
	ret = cortina_ni_wifi_vp_start(ni, slot);
	if (ret)
		goto unlock;
	cortina_ni_wifi_port_enable(ni, slot, true);
	radio->active = true;

	memset(info, 0, sizeof(*info));
	info->cpu = cpu;
	info->eq = cortina_ni_wifi_cfgs[slot].eq;
	info->vp = CA_NI_WIFI_VP_BASE + slot;
	info->vp_read = cortina_ni_wifi_vp_rptr(ni, info->vp);
	info->uplink_dma = radio->uplink_dma;
	info->epp_shift = CA_NI_WIFI_EPP_SHIFT;
	info->epp_base = readl(wifi_ni(ni) + CA_NI_QM_EPP64_PADDR_START(cpu, 0));
	for (q = 0; q < CA_NI_WIFI_VOQS; q++)
		info->epp_cursors[q] = readl(wifi_ni(ni) +
					     CA_NI_QM_EPP64_RDPTR(cpu, q));
	info->epp_cursor = info->epp_cursors[0];
unlock:
	mutex_unlock(&ni->wifi_lock);
	return ret;
}
EXPORT_SYMBOL_GPL(cortina_ni_wifi_radio_attach);

void cortina_ni_wifi_radio_detach(struct device *dev, unsigned int slot)
{
	struct cortina_ni *ni = dev_get_drvdata(dev);
	struct cortina_ni_wifi_radio *radio;

	if (slot >= CA_NI_WIFI_RADIOS)
		return;

	mutex_lock(&ni->wifi_lock);
	radio = &ni->wifi_radio[slot];
	if (radio->active) {
		cortina_ni_wifi_vp_stop(ni, slot);
		cortina_ni_wifi_port_enable(ni, slot, false);
		radio->active = false;
	}
	mutex_unlock(&ni->wifi_lock);
}
EXPORT_SYMBOL_GPL(cortina_ni_wifi_radio_detach);

int cortina_ni_wifi_bid_chain_return(struct device *dev, unsigned int slot,
				     u32 head_pa)
{
	struct cortina_ni *ni = dev_get_drvdata(dev);
	const struct cortina_ni_wifi_cfg *cfg;
	unsigned int reclaimed = 0, limit;
	u32 pa = head_pa;

	if (slot >= CA_NI_WIFI_RADIOS || !head_pa)
		return 0;

	cfg = &cortina_ni_wifi_cfgs[slot];
	limit = cfg->bufs;

	mutex_lock(&ni->wifi_lock);
	while (pa && limit--) {
		void *va = cortina_ni_wifi_pa_to_va(ni, slot, pa);
		u32 next_pa;

		if (!va)
			break;
		/* Read next link before pushing pa back to QM HW */
		next_pa = READ_ONCE(*(u32 *)va);
		if (cortina_ni_rx_pool_push(ni, cfg->eq, pa))
			break;
		reclaimed++;
		pa = next_pa;
	}
	mutex_unlock(&ni->wifi_lock);
	return reclaimed;
}
EXPORT_SYMBOL_GPL(cortina_ni_wifi_bid_chain_return);

u32 cortina_ni_wifi_vp_read(struct device *dev, unsigned int slot)
{
	struct cortina_ni *ni = dev_get_drvdata(dev);

	if (slot >= CA_NI_WIFI_RADIOS || !ni->wifi_radio[slot].active)
		return 0;
	return cortina_ni_wifi_vp_rptr(ni, CA_NI_WIFI_VP_BASE + slot);
}
EXPORT_SYMBOL_GPL(cortina_ni_wifi_vp_read);

int cortina_ni_wifi_register_reset(struct device *dev, unsigned int slot,
				   const struct cortina_ni_dma_reset_ops *ops,
				   void *ctx)
{
	struct cortina_ni *ni = dev_get_drvdata(dev);

	if (slot >= CA_NI_WIFI_RADIOS || !ops)
		return -EINVAL;
	mutex_lock(&ni->reset_lock);
	ni->wifi_radio[slot].reset_ops = ops;
	ni->wifi_radio[slot].reset_ctx = ctx;
	mutex_unlock(&ni->reset_lock);
	return 0;
}
EXPORT_SYMBOL_GPL(cortina_ni_wifi_register_reset);

void cortina_ni_wifi_unregister_reset(struct device *dev, unsigned int slot)
{
	struct cortina_ni *ni = dev_get_drvdata(dev);

	if (slot >= CA_NI_WIFI_RADIOS)
		return;
	mutex_lock(&ni->reset_lock);
	ni->wifi_radio[slot].reset_ops = NULL;
	ni->wifi_radio[slot].reset_ctx = NULL;
	mutex_unlock(&ni->reset_lock);
}
EXPORT_SYMBOL_GPL(cortina_ni_wifi_unregister_reset);

/* Both run with ni->reset_lock held by the DMA-LSO reset. */
void cortina_ni_wifi_pre_dma_reset(struct cortina_ni *ni)
{
	unsigned int slot;

	for (slot = 0; slot < CA_NI_WIFI_RADIOS; slot++) {
		struct cortina_ni_wifi_radio *radio = &ni->wifi_radio[slot];

		if (radio->reset_ops && radio->reset_ops->pre_reset)
			radio->reset_ops->pre_reset(radio->reset_ctx);
	}
}

void cortina_ni_wifi_post_dma_reset(struct cortina_ni *ni)
{
	unsigned int slot;

	mutex_lock(&ni->wifi_lock);
	for (slot = 0; slot < CA_NI_WIFI_RADIOS; slot++) {
		if (ni->wifi_radio[slot].active &&
		    cortina_ni_wifi_vp_start(ni, slot))
			dev_err(ni->dev, "wifi%u uplink VP re-arm failed\n",
				slot);
	}
	mutex_unlock(&ni->wifi_lock);

	for (slot = 0; slot < CA_NI_WIFI_RADIOS; slot++) {
		struct cortina_ni_wifi_radio *radio = &ni->wifi_radio[slot];

		if (radio->reset_ops && radio->reset_ops->post_reset)
			radio->reset_ops->post_reset(radio->reset_ctx);
	}
}

static int cortina_ni_wifi_find(struct cortina_ni *ni,
				struct net_device *netdev)
{
	unsigned int id;

	for (id = 1; id <= CORTINA_WIFI_IDS; id++)
		if (rcu_access_pointer(ni->wifi_dev[id]) == netdev)
			return id;
	return 0;
}

/* the Wi-Fi port number of @netdev, allocated on its first attach */
int cortina_ni_wifi_attach(struct device *dev, struct net_device *netdev)
{
	struct cortina_ni *ni = dev_get_drvdata(dev);
	int id;

	mutex_lock(&ni->wifi_lock);
	id = cortina_ni_wifi_find(ni, netdev);
	if (!id) {
		id = cortina_ni_wifi_find(ni, NULL);
		if (id) {
			dev_hold(netdev);
			rcu_assign_pointer(ni->wifi_dev[id], netdev);
		} else {
			id = -ENOSPC;
		}
	}
	mutex_unlock(&ni->wifi_lock);
	return id;
}
EXPORT_SYMBOL_GPL(cortina_ni_wifi_attach);

void cortina_ni_wifi_detach(struct device *dev, struct net_device *netdev)
{
	struct cortina_ni *ni = dev_get_drvdata(dev);
	int id;

	mutex_lock(&ni->wifi_lock);
	id = cortina_ni_wifi_find(ni, netdev);
	if (id)
		RCU_INIT_POINTER(ni->wifi_dev[id], NULL);
	mutex_unlock(&ni->wifi_lock);
	if (!id)
		return;
	if (ni->ppe)
		cortina_ppe_wifi_peer_route(ni->ppe, netdev, NULL, 0);
	/* no NAPI poll still delivers to it */
	synchronize_net();
	dev_put(netdev);
}
EXPORT_SYMBOL_GPL(cortina_ni_wifi_detach);

int cortina_ni_wifi_id(struct device *dev, struct net_device *netdev)
{
	struct cortina_ni *ni = dev_get_drvdata(dev);
	int id = netdev ? cortina_ni_wifi_find(ni, netdev) : 0;

	return id ?: -ENODEV;
}
EXPORT_SYMBOL_GPL(cortina_ni_wifi_id);

/* @destination is the radio's QM CPU port ldpid, 0 to remove the route */
int cortina_ni_wifi_peer_route(struct device *dev, struct net_device *netdev,
			       const u8 *addr, unsigned int destination)
{
	struct cortina_ni *ni = dev_get_drvdata(dev);

	if (!ni->ppe)
		return destination ? -EOPNOTSUPP : 0;
	return cortina_ppe_wifi_peer_route(ni->ppe, netdev, addr, destination);
}
EXPORT_SYMBOL_GPL(cortina_ni_wifi_peer_route);

int cortina_wifi_setup_tc(struct net_device *dev, enum tc_setup_type type,
			  void *type_data)
{
	return cortina_ppe_setup_tc(dev, type, type_data);
}
EXPORT_SYMBOL_GPL(cortina_wifi_setup_tc);

void cortina_ni_wifi_rx(struct cortina_ni *ni, struct napi_struct *napi,
			struct sk_buff *skb, u32 meta)
{
	unsigned int id = FIELD_GET(CA_NI_HDRC_W1_MDATA, meta);
	struct net_device *dev = NULL;

	rcu_read_lock();
	if (FIELD_GET(CA_NI_HDRC_W1_MDATA_SEL, meta) != CA_NI_HDRC_W1_MDATA_NONE &&
	    id && id <= CORTINA_WIFI_IDS)
		dev = rcu_dereference(ni->wifi_dev[id]);
	if (dev && netif_running(dev)) {
		ni->rx->wifi_frames++;
		if (ni->ppe)
			cortina_ppe_bridge_learn(ni->ppe, skb);
		skb->protocol = eth_type_trans(skb, dev);
		napi_gro_receive(napi, skb);
	} else {
		ni->rx->wifi_drops++;
		dev_kfree_skb_any(skb);
	}
	rcu_read_unlock();
}

void cortina_ni_wifi_init(struct cortina_ni *ni)
{
	mutex_init(&ni->wifi_lock);
}
