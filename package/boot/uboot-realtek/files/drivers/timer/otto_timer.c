// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Realtek Otto and RTL9601D SoC timer
 *
 * The 28-bit counters run up to their DATA value and wrap. This uses the
 * second one, like the clocksource in Linux.
 */
#include <dm.h>
#include <timer.h>
#include <asm/io.h>
#include <linux/bitops.h>

#define RTTM_DATA		0x0
#define RTTM_CNT		0x4
#define RTTM_CTRL		0x8
#define RTTM_INT		0xc

#define RTTM_CTRL_TIMER		BIT(24)	/* restart at DATA */
#define RTTM_CTRL_ENABLE	BIT(28)
#define RTTM_MAX_COUNT		GENMASK(27, 0)
#define RTTM_TICKS_PER_SEC	3125000

struct otto_timer_priv {
	void __iomem *base;
	u32 last;
	u64 ticks;
};

static u64 otto_timer_get_count(struct udevice *dev)
{
	struct otto_timer_priv *priv = dev_get_priv(dev);
	u32 now = readl(priv->base + RTTM_CNT) & RTTM_MAX_COUNT;

	/* The counter wraps every 86 s */
	priv->ticks += (now - priv->last) & RTTM_MAX_COUNT;
	priv->last = now;
	return priv->ticks;
}

static int otto_timer_probe(struct udevice *dev)
{
	struct timer_dev_priv *uc_priv = dev_get_uclass_priv(dev);
	struct otto_timer_priv *priv = dev_get_priv(dev);
	u32 div;

	priv->base = dev_remap_addr_index(dev, 1);
	if (!priv->base || !uc_priv->clock_rate)
		return -EINVAL;

	div = uc_priv->clock_rate / RTTM_TICKS_PER_SEC;
	writel(0, priv->base + RTTM_CTRL);
	writel(0, priv->base + RTTM_INT);
	writel(RTTM_MAX_COUNT, priv->base + RTTM_DATA);
	writel(RTTM_CTRL_ENABLE | RTTM_CTRL_TIMER | div,
	       priv->base + RTTM_CTRL);
	uc_priv->clock_rate /= div;

	return 0;
}

static const struct timer_ops otto_timer_ops = {
	.get_count = otto_timer_get_count,
};

static const struct udevice_id otto_timer_ids[] = {
	{ .compatible = "realtek,otto-timer" },
	{ }
};

U_BOOT_DRIVER(otto_timer) = {
	.name		= "otto_timer",
	.id		= UCLASS_TIMER,
	.of_match	= otto_timer_ids,
	.probe		= otto_timer_probe,
	.ops		= &otto_timer_ops,
	.priv_auto	= sizeof(struct otto_timer_priv),
};
