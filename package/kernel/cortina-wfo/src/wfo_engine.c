// SPDX-License-Identifier: GPL-2.0-only
/*
 * Packet engine ownership: claims PE0/PE1 from the SoC, loads pe-rx.bin
 * onto PE0 and pe-tx.bin onto PE1, programs the address translation windows
 * and attaches per-radio contexts.
 *
 * Each core runs one firmware image from its own 128 KiB engine memory. A
 * radio context is attached to a core slot by writing its mailbox address
 * into the engine mailbox and bumping that slot's generation word.
 */
#include <linux/bitfield.h>
#include <linux/delay.h>
#include <linux/firmware.h>
#include <linux/io.h>
#include <linux/iopoll.h>
#include <linux/mfd/syscon.h>
#include <linux/of.h>
#include <linux/of_reserved_mem.h>
#include <linux/platform_device.h>
#include <linux/regmap.h>
#include <linux/slab.h>

#include "wfo.h"

#define WFO_ENGINE_BYTES		SZ_128K
#define WFO_KSEG0			0x80000000
#define WFO_KSEG1			0xa0000000

static const char * const wfo_fw_names[WFO_CORES] = {
	[0] = "cortina/pe-rx.bin",
	[1] = "cortina/pe-tx.bin",
};

#define WFO_FW_MIN_BYTES		0x388
#define WFO_FW_MAX_BYTES		0x8000

/* Global control block, through the syscon or mapped directly */
#define WFO_GLB_PHYS			0xf4320000
#define WFO_GLB_SIZE			0x244
#define WFO_GLB_BIST			0x004
#define  WFO_GLB_BIST_PE		BIT(18)
#define WFO_GLB_RST			0x098
#define  WFO_GLB_RST_AUX(core)		BIT(18 + (core))
#define  WFO_GLB_RST_CORE(core)		BIT(20 + (core))
#define  WFO_GLB_RST_CORES		(WFO_GLB_RST_CORE(0) | \
					 WFO_GLB_RST_CORE(1))
#define WFO_GLB_PEDIV			0x210
#define  WFO_PEDIV_FPLL_DIV		GENMASK(5, 0)
#define  WFO_PEDIV_FPLL_DIV_DEF		4
#define  WFO_PEDIV_OFFLOAD_SEL		BIT(6)
#define WFO_GLB_FPLL0			0x240
#define  WFO_FPLL0_RSTB			GENMASK(11, 10)

/* Per-core address translation unit */
#define WFO_ATU_PHYS(core)		(0x90300000 + (core) * 0x100)
#define WFO_ATU_SIZE			0x20
#define WFO_ATU_CMD			0x00
#define  WFO_ATU_CMD_KEEP		GENMASK(7, 0)
#define  WFO_ATU_CMD_ENABLE		GENMASK(5, 0)
#define  WFO_ATU_CMD_IN_USE		GENMASK(3, 1)
#define  WFO_ATU_CMD_INDEX		GENMASK(27, 24)
#define  WFO_ATU_CMD_READ		BIT(30)
#define  WFO_ATU_CMD_WRITE		BIT(31)
#define WFO_ATU_ENTRY(i)		(0x04 + (i) * 4)
#define  WFO_ATU_ENTRY_IN		0
#define  WFO_ATU_ENTRY_MASK		1
#define  WFO_ATU_ENTRY_OUT		2
#define  WFO_ATU_ENTRY_ATTR		3	/* words 3-6 */
#define WFO_ATU_ENTRY_WORDS		7
#define WFO_ATU_REGS			8	/* command plus one entry */
#define WFO_ATU_WINDOWS			6
#define  WFO_ATU_MASK_64K		0xffff
#define  WFO_ATU_MASK_1M		0xfff0

#define WFO_RAM_PHYS(core)		(0x9030306c + (core) * 8)
#define  WFO_RAM_HOLD			BIT(5)
#define WFO_DEBUG_PHYS			0x90303050
#define WFO_DEBUG_SIZE			8
#define  WFO_DEBUG_AXI_CTRL		0x0
#define  WFO_DEBUG_AXI_STATUS		0x4

#define WFO_WD_INTERVAL		HZ
#define WFO_WD_MISS_LIMIT	3

struct wfo_engine {
	struct wfo_block *wfo;
	struct platform_device *pdev;
	struct regmap *glb;
	void __iomem *glb_base;		/* only without the syscon */
	void __iomem *atu;
	void __iomem *ram;
	void __iomem *debug;
	void *memory;
	dma_addr_t dma;
	unsigned int core;
	unsigned int users;
	u32 reset_mask;
	u32 reset_saved;
	u32 ram_saved;
	u32 staging[WFO_ATU_REGS];
	u32 atu_saved[WFO_ATU_WINDOWS][WFO_ATU_ENTRY_WORDS];
	bool staging_saved;
	bool programmed;		/* ATU rewritten, core ours to reset */
	bool configured;		/* firmware started */
	bool fault_reported;
	bool stats_file;
	bool pool;
	struct delayed_work watchdog;
	u32 last_heartbeat;
	unsigned int wd_misses;
	u32 fault_count;
	u32 recovery_count;
	struct {
		wfo_engine_fault_cb cb;
		void *ctx;
	} fault_cbs[WFO_SLOTS];
};

/* Physical windows of the core, in units of 64 KiB; out 0: engine memory */
static const struct {
	u16 in;
	u16 mask;
	u16 out;
} wfo_atu_windows[WFO_ATU_WINDOWS] = {
	{ 0x1fc0, WFO_ATU_MASK_64K, 0 },	/* boot vector */
	{ 0x1000, WFO_ATU_MASK_1M, 0xf430 },	/* NI, QM, peripherals */
	{ 0x1100, WFO_ATU_MASK_1M, 0xa040 },	/* radio slot 0 BAR */
	{ 0x1200, WFO_ATU_MASK_1M, 0xb040 },	/* radio slot 1 BAR */
	{ 0x1300, WFO_ATU_MASK_1M, 0xf700 },	/* DMA LSO */
	{ 0x0fc0, WFO_ATU_MASK_64K, 0 },	/* instruction fill alias */
};

/* stats_show() takes wfo->lock, so the stats file is never removed while holding it */

static u32 wfo_eng_rd(struct wfo_engine *e, unsigned int word)
{
	u32 *mb = e->memory + WFO_MBOX_OFFSET;

	return READ_ONCE(mb[word]);
}

static void wfo_eng_wr(struct wfo_engine *e, unsigned int word, u32 val)
{
	u32 *mb = e->memory + WFO_MBOX_OFFSET;

	WRITE_ONCE(mb[word], val);
}

static u32 wfo_ctx_magic(struct wfo_pe_ctx *ctx)
{
	return READ_ONCE(((struct wfo_mbox_hdr *)(ctx->memory + WFO_MBOX_OFFSET))->magic);
}

static u32 wfo_glb_read(struct wfo_engine *e, unsigned int reg)
{
	u32 val = 0;

	if (e->glb)
		regmap_read(e->glb, reg, &val);
	else
		val = readl(e->glb_base + reg);
	return val;
}

/* The read back flushes the write before any following delay */
static void wfo_glb_update(struct wfo_engine *e, unsigned int reg, u32 mask,
			   u32 val)
{
	if (e->glb)
		regmap_update_bits(e->glb, reg, mask, val);
	else
		writel((readl(e->glb_base + reg) & ~mask) | val,
		       e->glb_base + reg);
	wfo_glb_read(e, reg);
}

static u32 wfo_atu_cmd(struct wfo_engine *e, unsigned int window, u32 op)
{
	return (e->staging[0] & WFO_ATU_CMD_KEEP) |
	       FIELD_PREP(WFO_ATU_CMD_INDEX, window) | op;
}

static int wfo_atu_exec(struct wfo_engine *e, u32 cmd)
{
	u32 state;

	writel(cmd, e->atu + WFO_ATU_CMD);
	return readl_poll_timeout(e->atu + WFO_ATU_CMD, state,
				  !(state & (WFO_ATU_CMD_READ |
					     WFO_ATU_CMD_WRITE)), 1, 10000);
}

static void wfo_engine_hold(struct wfo_engine *e)
{
	if (!e->programmed)
		return;
	wfo_glb_update(e, WFO_GLB_RST, e->reset_mask, e->reset_mask);
	writel(readl(e->ram) | WFO_RAM_HOLD, e->ram);
	usleep_range(1000, 1100);
}

/* The PE clock mux is shared: leave the CPLL only while both cores are reset */
static void wfo_engine_select_fpll(struct wfo_engine *e)
{
	struct device *dev = &e->pdev->dev;
	u32 pediv, fpll0, rst, mask, val = 0;

	pediv = wfo_glb_read(e, WFO_GLB_PEDIV);
	if (!(pediv & WFO_PEDIV_OFFLOAD_SEL))
		return;

	fpll0 = wfo_glb_read(e, WFO_GLB_FPLL0);
	rst = wfo_glb_read(e, WFO_GLB_RST);
	if (!(fpll0 & WFO_FPLL0_RSTB) ||
	    (rst & WFO_GLB_RST_CORES) != WFO_GLB_RST_CORES) {
		dev_warn(dev, "PE%u: staying on CPLL (fpll0 0x%08x rst 0x%08x)\n",
			 e->core, fpll0, rst);
		return;
	}

	mask = WFO_PEDIV_OFFLOAD_SEL;
	if (!(pediv & WFO_PEDIV_FPLL_DIV)) {
		mask |= WFO_PEDIV_FPLL_DIV;
		val = WFO_PEDIV_FPLL_DIV_DEF;
	}
	wfo_glb_update(e, WFO_GLB_PEDIV, mask, val);
	usleep_range(20, 40);
	dev_info(dev, "PE%u: clock moved to FPLL (pediv 0x%08x)\n", e->core,
		 wfo_glb_read(e, WFO_GLB_PEDIV));
}

static int wfo_engine_core_start(struct wfo_engine *e)
{
	unsigned int w, i;
	int ret;

	e->programmed = true;
	wfo_engine_hold(e);
	wfo_engine_select_fpll(e);
	wfo_glb_update(e, WFO_GLB_BIST, WFO_GLB_BIST_PE, 0);

	for (w = 0; w < WFO_ATU_WINDOWS; w++) {
		u32 out = wfo_atu_windows[w].out ?: e->dma >> 16;

		writel(wfo_atu_windows[w].in,
		       e->atu + WFO_ATU_ENTRY(WFO_ATU_ENTRY_IN));
		writel(wfo_atu_windows[w].mask,
		       e->atu + WFO_ATU_ENTRY(WFO_ATU_ENTRY_MASK));
		writel(out, e->atu + WFO_ATU_ENTRY(WFO_ATU_ENTRY_OUT));
		for (i = WFO_ATU_ENTRY_ATTR; i < WFO_ATU_ENTRY_WORDS; i++)
			writel(e->atu_saved[0][i], e->atu + WFO_ATU_ENTRY(i));
		ret = wfo_atu_exec(e, wfo_atu_cmd(e, w, WFO_ATU_CMD_ENABLE |
						     WFO_ATU_CMD_WRITE));
		if (ret)
			return ret;
	}

	writel(readl(e->ram) & ~WFO_RAM_HOLD, e->ram);
	wfo_glb_update(e, WFO_GLB_RST, e->reset_mask,
		       WFO_GLB_RST_CORE(e->core));
	usleep_range(1000, 1100);
	wfo_glb_update(e, WFO_GLB_RST, e->reset_mask, 0);
	return 0;
}

static void wfo_engine_read_stats(struct wfo_engine *e,
				  struct wfo_engine_stats *st)
{
	st->configured = e->configured;
	st->fault_count = e->fault_count;
	st->recovery_count = e->recovery_count;
	if (!e->configured)
		return;
	dma_rmb();
	st->fault = wfo_eng_rd(e, WFO_ENG_FAULT) != 0;
	st->running = wfo_eng_rd(e, WFO_ENG_MAGIC) == WFO_MBOX_MAGIC &&
		      !st->fault;
	st->prid = wfo_eng_rd(e, WFO_ENG_PRID);
	st->heartbeat = wfo_eng_rd(e, WFO_ENG_HEARTBEAT);
	st->uptime_ms = wfo_eng_rd(e, WFO_ENG_UPTIME_MS);
	st->window_cycles = wfo_eng_rd(e, WFO_ENG_WINDOW_CYCLES);
	st->busy_cycles = wfo_eng_rd(e, WFO_ENG_BUSY_CYCLES);
	st->util_permille = min(wfo_eng_rd(e, WFO_ENG_UTIL_PERMILLE), 1000U);
}

int wfo_engine_stats(struct wfo_block *wfo, unsigned int core,
		     struct wfo_engine_stats *st)
{
	struct wfo_engine *e;

	if (core >= WFO_CORES)
		return -EINVAL;

	memset(st, 0, sizeof(*st));
	mutex_lock(&wfo->lock);
	e = wfo->engines[core];
	if (e)
		wfo_engine_read_stats(e, st);
	mutex_unlock(&wfo->lock);
	return e ? 0 : -ENODEV;
}

static ssize_t stats_show(struct device *dev, struct device_attribute *attr,
			  char *buf)
{
	struct platform_device *pdev = to_platform_device(dev);
	struct wfo_block *wfo = to_wfo_block(dev_get_drvdata(dev->parent));
	struct wfo_engine_stats st;
	const char *state;

	if (pdev->id < 0 || pdev->id >= WFO_CORES)
		return -ENODEV;

	wfo_engine_stats(wfo, pdev->id, &st);
	state = st.fault ? "fault" : st.running ? "running" : "stopped";
	return sysfs_emit(buf,
			  "state=%s\nmode=wifi_wfo\ncp0_prid=0x%08x\n"
			  "heartbeat=%u\nuptime_ms=%u\nwindow_cycles=%u\n"
			  "busy_cycles=%u\nutil_permille=%u\n"
			  "fault_count=%u\nrecovery_count=%u\n",
			  state, st.prid, st.heartbeat, st.uptime_ms,
			  st.window_cycles, st.busy_cycles, st.util_permille,
			  st.fault_count, st.recovery_count);
}
static DEVICE_ATTR_RO(stats);

static void wfo_engine_restore(struct wfo_engine *e)
{
	unsigned int w, i;

	if (e->programmed) {
		wfo_engine_hold(e);
		for (w = 0; w < WFO_ATU_WINDOWS; w++) {
			for (i = 0; i < WFO_ATU_ENTRY_WORDS; i++)
				writel(e->atu_saved[w][i],
				       e->atu + WFO_ATU_ENTRY(i));
			wfo_atu_exec(e, wfo_atu_cmd(e, w, WFO_ATU_CMD_WRITE));
		}
		writel(e->ram_saved, e->ram);
		/* Back in reset: the engine memory is freed next */
		wfo_engine_hold(e);
	}
	if (e->staging_saved) {
		for (i = 1; i < WFO_ATU_REGS; i++)
			writel(e->staging[i], e->atu + WFO_ATU_CMD + i * 4);
		writel(e->staging[0] & ~(WFO_ATU_CMD_READ | WFO_ATU_CMD_WRITE),
		       e->atu + WFO_ATU_CMD);
	}
}

/* Called without wfo->lock: removing the stats file waits for readers */
static void wfo_engine_destroy(struct wfo_engine *e)
{
	wfo_engine_restore(e);
	if (e->memory)
		dma_free_coherent(&e->pdev->dev, WFO_ENGINE_BYTES, e->memory,
				  e->dma);
	if (e->stats_file)
		device_remove_file(&e->pdev->dev, &dev_attr_stats);
	if (e->pool)
		of_reserved_mem_device_release(&e->pdev->dev);
	if (e->pdev)
		platform_device_unregister(e->pdev);
	if (e->ram)
		iounmap(e->ram);
	if (e->debug)
		iounmap(e->debug);
	if (e->atu)
		iounmap(e->atu);
	if (e->glb_base)
		iounmap(e->glb_base);
	kfree(e);
}

static int wfo_engine_map(struct wfo_engine *e)
{
	struct regmap *glb;

	glb = syscon_regmap_lookup_by_compatible("realtek,rtl9607dq-glb");
	if (!IS_ERR(glb))
		e->glb = glb;
	else
		e->glb_base = ioremap(WFO_GLB_PHYS, WFO_GLB_SIZE);
	e->atu = ioremap(WFO_ATU_PHYS(e->core), WFO_ATU_SIZE);
	e->ram = ioremap(WFO_RAM_PHYS(e->core), 4);
	e->debug = ioremap(WFO_DEBUG_PHYS, WFO_DEBUG_SIZE);
	if ((!e->glb && !e->glb_base) || !e->atu || !e->ram || !e->debug)
		return -ENOMEM;
	return 0;
}

static int wfo_engine_claim(struct wfo_engine *e)
{
	unsigned int w, i;
	int ret;

	e->reset_mask = WFO_GLB_RST_AUX(e->core) | WFO_GLB_RST_CORE(e->core);
	e->reset_saved = wfo_glb_read(e, WFO_GLB_RST);
	e->ram_saved = readl(e->ram);
	for (i = 0; i < WFO_ATU_REGS; i++)
		e->staging[i] = readl(e->atu + WFO_ATU_CMD + i * 4);
	e->staging_saved = true;

	/* Running core or busy ATU: someone else (boot loader) owns it */
	if (!(e->reset_saved & WFO_GLB_RST_CORE(e->core)) ||
	    (e->staging[0] & WFO_ATU_CMD_IN_USE))
		return -EBUSY;

	for (w = 0; w < WFO_ATU_WINDOWS; w++) {
		ret = wfo_atu_exec(e, wfo_atu_cmd(e, w, WFO_ATU_CMD_READ));
		if (ret)
			return ret;
		for (i = 0; i < WFO_ATU_ENTRY_WORDS; i++)
			e->atu_saved[w][i] = readl(e->atu + WFO_ATU_ENTRY(i));
	}
	return 0;
}

static int wfo_engine_register(struct wfo_engine *e)
{
	struct platform_device_info info = {
		.parent = e->wfo->pub.dev,
		.name = "cortina-pe-radio",
		.id = e->core,
	};
	struct device *dev;
	int ret;

	e->pdev = platform_device_register_full(&info);
	if (IS_ERR(e->pdev)) {
		ret = PTR_ERR(e->pdev);
		e->pdev = NULL;
		return ret;
	}
	dev = &e->pdev->dev;
	e->stats_file = !device_create_file(dev, &dev_attr_stats);

	/*
	 * The PEs reach only the first 256 MiB DRAM bank and read 0xdeadbeef
	 * above it, so everything they touch comes from a reserved pool there.
	 */
	ret = of_reserved_mem_device_init_by_idx(dev, e->wfo->pub.dev->of_node, 0);
	if (ret)
		return ret;
	e->pool = true;

	ret = dma_coerce_mask_and_coherent(dev, DMA_BIT_MASK(32));
	if (ret)
		return ret;
	e->memory = dma_alloc_coherent(dev, WFO_ENGINE_BYTES, &e->dma,
				       GFP_KERNEL);
	if (!e->memory)
		return -ENOMEM;
	/* The boot window translates the upper address bits only */
	if (!IS_ALIGNED(e->dma, WFO_ENGINE_BYTES))
		return -EINVAL;
	return 0;
}

static void wfo_engine_watchdog_work(struct work_struct *work)
{
	struct wfo_engine *e = container_of(to_delayed_work(work),
					    struct wfo_engine, watchdog);
	struct wfo_block *wfo = e->wfo;
	struct {
		wfo_engine_fault_cb cb;
		void *ctx;
	} cbs[WFO_SLOTS] = {};
	u32 fault = 0, hb = 0, axi_ctrl = 0, axi_stat = 0;
	unsigned int slot;
	bool active = false;

	mutex_lock(&wfo->lock);
	if (!e->configured || !e->users) {
		mutex_unlock(&wfo->lock);
		return;
	}
	for (slot = 0; slot < WFO_SLOTS; slot++) {
		if (e->fault_cbs[slot].cb)
			active = true;
	}
	if (!active) {
		mutex_unlock(&wfo->lock);
		return;
	}

	dma_rmb();
	fault = wfo_eng_rd(e, WFO_ENG_FAULT);
	hb = wfo_eng_rd(e, WFO_ENG_HEARTBEAT);
	if (!fault && hb != e->last_heartbeat) {
		e->last_heartbeat = hb;
		e->wd_misses = 0;
		schedule_delayed_work(&e->watchdog, WFO_WD_INTERVAL);
		mutex_unlock(&wfo->lock);
		return;
	}
	if (!fault && ++e->wd_misses < WFO_WD_MISS_LIMIT) {
		schedule_delayed_work(&e->watchdog, WFO_WD_INTERVAL);
		mutex_unlock(&wfo->lock);
		return;
	}

	e->fault_count++;
	memcpy(cbs, e->fault_cbs, sizeof(cbs));
	axi_ctrl = readl(e->debug + WFO_DEBUG_AXI_CTRL);
	axi_stat = readl(e->debug + WFO_DEBUG_AXI_STATUS);
	mutex_unlock(&wfo->lock);

	if (fault)
		wfo_engine_report_faults(wfo);
	else
		dev_err(&e->pdev->dev,
			"PE%u watchdog stall (hb %u, axi %08x/%08x)\n",
			e->core, hb, axi_ctrl, axi_stat);

	mutex_lock(&wfo->lock);
	e->configured = false;
	wfo_engine_hold(e);
	mutex_unlock(&wfo->lock);

	for (slot = 0; slot < WFO_SLOTS; slot++) {
		if (cbs[slot].cb)
			cbs[slot].cb(cbs[slot].ctx);
	}
}

static struct wfo_engine *wfo_engine_create(struct wfo_block *wfo,
					    unsigned int core)
{
	struct wfo_engine *e;
	int ret;

	e = kzalloc(sizeof(*e), GFP_KERNEL);
	if (!e)
		return ERR_PTR(-ENOMEM);

	e->wfo = wfo;
	e->core = core;
	INIT_DELAYED_WORK(&e->watchdog, wfo_engine_watchdog_work);
	ret = wfo_engine_map(e);
	if (!ret)
		ret = wfo_engine_claim(e);
	if (!ret)
		ret = wfo_engine_register(e);
	if (ret) {
		wfo_engine_destroy(e);
		return ERR_PTR(ret);
	}
	return e;
}

int wfo_engine_ctx_alloc(struct wfo_block *wfo, struct wfo_pe_ctx *ctx,
			 unsigned int slot, unsigned int core, size_t bytes)
{
	struct wfo_engine *e;
	unsigned long flags;
	bool created = false;
	int ret = 0;

	if (core >= WFO_CORES || slot >= WFO_SLOTS)
		return -EINVAL;

	memset(ctx, 0, sizeof(*ctx));
	mutex_lock(&wfo->lifecycle);
	e = wfo->engines[core];
	if (!e) {
		e = wfo_engine_create(wfo, core);
		if (IS_ERR(e)) {
			ret = PTR_ERR(e);
			goto out;
		}
		created = true;
	}

	ctx->memory = dma_alloc_coherent(&e->pdev->dev, bytes, &ctx->dma,
					 GFP_KERNEL);
	if (!ctx->memory) {
		if (created)
			wfo_engine_destroy(e);
		ret = -ENOMEM;
		goto out;
	}
	ctx->wfo = wfo;
	ctx->dev = &e->pdev->dev;
	ctx->bytes = bytes;
	ctx->core = core;
	ctx->slot = slot;

	mutex_lock(&wfo->lock);
	spin_lock_irqsave(&wfo->fault_lock, flags);
	wfo->engines[core] = e;
	spin_unlock_irqrestore(&wfo->fault_lock, flags);
	e->users++;
	mutex_unlock(&wfo->lock);
out:
	mutex_unlock(&wfo->lifecycle);
	return ret;
}

/* Immediate fields of the patched instructions are the low 16 bits */
static void wfo_fw_patch(struct wfo_engine *e, unsigned int word, u32 bits)
{
	__le32 *image = e->memory;

	image[word] |= cpu_to_le32(bits);
}

static int wfo_engine_load(struct wfo_engine *e)
{
	struct wfo_block *wfo = e->wfo;
	struct device *dev = &e->pdev->dev;
	const char *fw_name = wfo_fw_names[e->core];
	const struct firmware *fw;
	u32 mbox, base;
	int ret;

	ret = request_firmware(&fw, fw_name, dev);
	if (ret) {
		dev_err(dev, "PE%u: cannot load %s: %d\n", e->core,
			fw_name, ret);
		return ret;
	}
	if (fw->size < WFO_FW_MIN_BYTES || fw->size > WFO_FW_MAX_BYTES ||
	    !IS_ALIGNED(fw->size, 4)) {
		dev_err(dev, "PE%u: bad firmware size %zu\n", e->core,
			fw->size);
		release_firmware(fw);
		return -EINVAL;
	}

	mbox = (u32)(e->dma + WFO_MBOX_OFFSET) | WFO_KSEG1;
	base = (u32)e->dma | WFO_KSEG0;

	mutex_lock(&wfo->lock);
	memset(e->memory, 0, WFO_ENGINE_BYTES);
	memcpy(e->memory, fw->data, fw->size);
	release_firmware(fw);
	wfo_eng_wr(e, WFO_ENG_FAULT_ADDR, wfo->fault_addr);
	wfo_fw_patch(e, WFO_FW_MBOX_HI, mbox >> 16);
	wfo_fw_patch(e, WFO_FW_MBOX_LO, mbox & 0xffff);
	wfo_fw_patch(e, WFO_FW_BASE_HI, base >> 16);
	wfo_fw_patch(e, WFO_FW_EXC_MBOX_HI, mbox >> 16);
	wfo_fw_patch(e, WFO_FW_EXC_MBOX_LO, mbox & 0xffff);
	dma_wmb();

	e->fault_reported = false;
	ret = wfo_engine_core_start(e);
	if (!ret)
		e->configured = true;
	mutex_unlock(&wfo->lock);
	return ret;
}

static int wfo_engine_boot(struct wfo_engine *e)
{
	struct wfo_block *wfo = e->wfo;
	struct device *dev = &e->pdev->dev;
	u32 magic = 0;
	int ret;

	ret = wfo_engine_load(e);
	if (ret)
		goto fail;

	ret = read_poll_timeout(wfo_eng_rd, magic,
				magic == WFO_MBOX_MAGIC ||
				wfo_eng_rd(e, WFO_ENG_FAULT),
				10, 100000, false, e, WFO_ENG_MAGIC);
	if (wfo_eng_rd(e, WFO_ENG_FAULT)) {
		wfo_engine_report_faults(wfo);
		ret = -EIO;
	}
	if (ret) {
		dev_err(dev, "PE%u: firmware did not start (magic 0x%08x)\n",
			e->core, magic);
		goto fail;
	}
	dev_info(dev, "PE%u: %s running, image at %pad\n", e->core,
		 wfo_fw_names[e->core], &e->dma);
	return 0;

fail:
	/* Reload from scratch on the next start */
	mutex_lock(&wfo->lock);
	e->configured = false;
	wfo_engine_hold(e);
	mutex_unlock(&wfo->lock);
	return ret;
}

static int wfo_engine_attach(struct wfo_engine *e, struct wfo_pe_ctx *ctx)
{
	struct wfo_block *wfo = e->wfo;
	u32 gen, magic;
	int ret;

	gen = wfo_eng_rd(e, WFO_ENG_CTX_GEN(ctx->slot)) + 1;
	wfo_eng_wr(e, WFO_ENG_CTX(ctx->slot),
		   (u32)(ctx->dma + WFO_MBOX_OFFSET) | WFO_KSEG1);
	dma_wmb();
	wfo_eng_wr(e, WFO_ENG_CTX_GEN(ctx->slot), gen);
	ctx->attached = true;

	ret = read_poll_timeout(wfo_ctx_magic, magic, magic == WFO_MBOX_MAGIC,
				10, 100000, false, ctx);
	if (ret) {
		wfo_engine_report_faults(wfo);
		dev_err(ctx->dev, "PE%u: slot %u did not attach (magic 0x%08x)\n",
			ctx->core, ctx->slot, magic);
		return ret;
	}

	mutex_lock(&wfo->lock);
	e->fault_cbs[ctx->slot].cb = ctx->fault_cb;
	e->fault_cbs[ctx->slot].ctx = ctx->fault_ctx;
	e->last_heartbeat = wfo_eng_rd(e, WFO_ENG_HEARTBEAT);
	e->wd_misses = 0;
	mutex_unlock(&wfo->lock);
	if (ctx->fault_cb)
		mod_delayed_work(system_wq, &e->watchdog, WFO_WD_INTERVAL);
	return 0;
}

int wfo_engine_ctx_start(struct wfo_pe_ctx *ctx)
{
	struct wfo_block *wfo = ctx->wfo;
	struct wfo_engine *e;
	int ret = 0;

	if (!ctx->memory)
		return -EINVAL;

	mutex_lock(&wfo->lifecycle);
	e = wfo->engines[ctx->core];
	if (!e)
		ret = -ENODEV;
	else if (!e->configured)
		ret = wfo_engine_boot(e);
	if (!ret)
		ret = wfo_engine_attach(e, ctx);
	mutex_unlock(&wfo->lifecycle);
	return ret;
}

/* Caller holds wfo->lifecycle */
static void wfo_engine_clear_cb(struct wfo_engine *e, unsigned int slot)
{
	struct wfo_block *wfo;
	unsigned int i;
	bool any = false;

	if (!e)
		return;
	wfo = e->wfo;
	mutex_lock(&wfo->lock);
	e->fault_cbs[slot].cb = NULL;
	e->fault_cbs[slot].ctx = NULL;
	for (i = 0; i < WFO_SLOTS; i++)
		if (e->fault_cbs[i].cb)
			any = true;
	mutex_unlock(&wfo->lock);
	if (!any)
		cancel_delayed_work_sync(&e->watchdog);
}

/* Caller holds wfo->lifecycle */
static int wfo_engine_detach(struct wfo_pe_ctx *ctx)
{
	struct wfo_block *wfo = ctx->wfo;
	struct wfo_engine *e = wfo->engines[ctx->core];
	u32 gen, ack;
	int ret;

	if (!ctx->attached)
		return 0;
	wfo_engine_clear_cb(e, ctx->slot);
	if (!e) {
		ctx->attached = false;
		return 0;
	}
	if (!READ_ONCE(e->configured)) {
		ctx->attached = false;
		return -EIO;
	}

	gen = wfo_eng_rd(e, WFO_ENG_CTX_GEN(ctx->slot)) + 1;
	wfo_eng_wr(e, WFO_ENG_CTX(ctx->slot), 0);
	dma_wmb();
	wfo_eng_wr(e, WFO_ENG_CTX_GEN(ctx->slot), gen);
	ret = read_poll_timeout(wfo_eng_rd, ack,
				ack == gen || wfo_eng_rd(e, WFO_ENG_FAULT),
				10, 100000, false, e,
				WFO_ENG_CTX_ACK(ctx->slot));
	if (wfo_eng_rd(e, WFO_ENG_FAULT)) {
		wfo_engine_report_faults(wfo);
		ret = -EIO;
	}
	if (!ret)
		ctx->attached = false;
	return ret;
}

int wfo_engine_ctx_stop(struct wfo_pe_ctx *ctx)
{
	struct wfo_block *wfo = ctx->wfo;
	int ret;

	if (!ctx->attached)
		return 0;

	mutex_lock(&wfo->lifecycle);
	ret = wfo_engine_detach(ctx);
	mutex_unlock(&wfo->lifecycle);
	return ret;
}

void wfo_engine_ctx_free(struct wfo_pe_ctx *ctx)
{
	struct wfo_block *wfo = ctx->wfo;
	struct wfo_engine *e, *last = NULL;
	unsigned long flags;
	int ret;

	if (!ctx->memory)
		return;

	mutex_lock(&wfo->lifecycle);
	e = wfo->engines[ctx->core];
	wfo_engine_clear_cb(e, ctx->slot);
	ret = wfo_engine_detach(ctx);
	if (ret && e) {
		/* The core may still run this context: stop it first */
		dev_warn(ctx->dev, "PE%u: slot %u detach failed (%d), resetting the core\n",
			 ctx->core, ctx->slot, ret);
		ctx->attached = false;
		mutex_lock(&wfo->lock);
		e->configured = false;
		wfo_engine_hold(e);
		mutex_unlock(&wfo->lock);
	}

	mutex_lock(&wfo->lock);
	if (e && e->users && !--e->users) {
		spin_lock_irqsave(&wfo->fault_lock, flags);
		wfo->engines[ctx->core] = NULL;
		spin_unlock_irqrestore(&wfo->fault_lock, flags);
		last = e;
	}
	mutex_unlock(&wfo->lock);

	if (last) {
		cancel_delayed_work_sync(&last->watchdog);
		wfo_engine_hold(last);
	}
	dma_free_coherent(ctx->dev, ctx->bytes, ctx->memory, ctx->dma);
	ctx->memory = NULL;
	ctx->dev = NULL;
	if (last)
		wfo_engine_destroy(last);
	mutex_unlock(&wfo->lifecycle);
}

void wfo_engine_note_recovery(struct wfo_block *wfo, unsigned int core)
{
	struct wfo_engine *e;

	if (core >= WFO_CORES)
		return;
	mutex_lock(&wfo->lock);
	e = wfo->engines[core];
	if (e && !e->configured)
		e->recovery_count++;
	mutex_unlock(&wfo->lock);
}

void wfo_engine_fault_notify(struct wfo_block *wfo, u32 address)
{
	unsigned int core;

	mutex_lock(&wfo->lock);
	wfo->fault_addr = address;
	for (core = 0; core < WFO_CORES; core++)
		if (wfo->engines[core])
			wfo_eng_wr(wfo->engines[core], WFO_ENG_FAULT_ADDR,
				   address);
	dma_wmb();
	mutex_unlock(&wfo->lock);
}

void wfo_engine_report_faults(struct wfo_block *wfo)
{
	unsigned long flags;
	unsigned int core;

	spin_lock_irqsave(&wfo->fault_lock, flags);
	for (core = 0; core < WFO_CORES; core++) {
		struct wfo_engine *e = wfo->engines[core];

		if (!e || !e->configured || e->fault_reported ||
		    !wfo_eng_rd(e, WFO_ENG_FAULT))
			continue;
		dma_rmb();
		e->fault_reported = true;
		dev_err(&e->pdev->dev,
			"PE%u exception: cause %08x epc %08x badvaddr %08x status %08x axi %08x/%08x\n",
			core, wfo_eng_rd(e, WFO_ENG_CAUSE),
			wfo_eng_rd(e, WFO_ENG_EPC),
			wfo_eng_rd(e, WFO_ENG_BADVADDR),
			wfo_eng_rd(e, WFO_ENG_STATUS),
			readl(e->debug + WFO_DEBUG_AXI_CTRL),
			readl(e->debug + WFO_DEBUG_AXI_STATUS));
	}
	spin_unlock_irqrestore(&wfo->fault_lock, flags);
}
