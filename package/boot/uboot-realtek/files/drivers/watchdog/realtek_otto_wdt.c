// SPDX-License-Identifier: GPL-2.0-only
/*
 * Realtek Otto and RTL9601D SoC watchdog
 *
 * The timer has two phases of up to 32 ticks each. A ping restarts the first
 * one, the SoC resets at the end of the second. This driver keeps the second
 * phase at its minimum of one tick.
 */
#include <clk.h>
#include <div64.h>
#include <dm.h>
#include <wdt.h>
#include <asm/io.h>
#include <linux/bitfield.h>
#include <linux/bitops.h>
#include <linux/delay.h>
#include <linux/kernel.h>

#define OTTO_WDT_CNTR		0x0
#define  CNTR_PING		BIT(31)
#define OTTO_WDT_INTR		0x4
#define  INTR_PHASE_1		BIT(31)
#define  INTR_PHASE_2		BIT(30)
#define OTTO_WDT_CTRL		0x8
#define  CTRL_ENABLE		BIT(31)
#define  CTRL_PRESCALE		GENMASK(30, 29)
#define  CTRL_PHASE1		GENMASK(26, 22)

#define PRESCALE_MAX		3
#define PHASE_TICKS_MAX		32
/* A tick is 2^(25 + prescale) bus clock cycles */
#define TICK_SHIFT		25

struct otto_wdt_priv {
	void __iomem *base;
	ulong clk_rate;
};

static int otto_wdt_start(struct udevice *dev, u64 timeout_ms, ulong flags)
{
	struct otto_wdt_priv *priv = dev_get_priv(dev);
	u64 cycles = lldiv(timeout_ms * priv->clk_rate, 1000);
	u64 ticks = cycles >> TICK_SHIFT;
	int prescale = 0;

	while (ticks >= PHASE_TICKS_MAX && prescale < PRESCALE_MAX)
		ticks = cycles >> (TICK_SHIFT + ++prescale);
	/* Subtract the fixed one-tick second phase, then round up via minus-one */
	ticks = ticks > 0 ? min_t(u64, ticks - 1, PHASE_TICKS_MAX - 1) : 0;

	writel(INTR_PHASE_1 | INTR_PHASE_2, priv->base + OTTO_WDT_INTR);
	writel(CNTR_PING, priv->base + OTTO_WDT_CNTR);
	/* CTRL_RST_MODE (bits 1:0) left at 0 selects full SoC reset */
	writel(CTRL_ENABLE | FIELD_PREP(CTRL_PRESCALE, prescale) |
	       FIELD_PREP(CTRL_PHASE1, (u32)ticks), priv->base + OTTO_WDT_CTRL);

	return 0;
}

static int otto_wdt_stop(struct udevice *dev)
{
	struct otto_wdt_priv *priv = dev_get_priv(dev);

	writel(0, priv->base + OTTO_WDT_CTRL);

	return 0;
}

static int otto_wdt_reset(struct udevice *dev)
{
	struct otto_wdt_priv *priv = dev_get_priv(dev);

	writel(CNTR_PING, priv->base + OTTO_WDT_CNTR);

	return 0;
}

static int otto_wdt_expire_now(struct udevice *dev, ulong flags)
{
	otto_wdt_start(dev, 0, flags);
	/* Both phases take a tick of 168 ms with a 200 MHz bus clock */
	mdelay(400);

	return -ETIMEDOUT;
}

static int otto_wdt_probe(struct udevice *dev)
{
	struct otto_wdt_priv *priv = dev_get_priv(dev);
	struct clk clk;
	int ret;

	priv->base = dev_remap_addr(dev);
	if (!priv->base)
		return -EINVAL;

	ret = clk_get_by_index(dev, 0, &clk);
	if (ret)
		return ret;
	priv->clk_rate = clk_get_rate(&clk);
	if (!priv->clk_rate || IS_ERR_VALUE(priv->clk_rate))
		return -EINVAL;

	return 0;
}

static const struct wdt_ops otto_wdt_ops = {
	.start		= otto_wdt_start,
	.stop		= otto_wdt_stop,
	.reset		= otto_wdt_reset,
	.expire_now	= otto_wdt_expire_now,
};

static const struct udevice_id otto_wdt_ids[] = {
	{ .compatible = "realtek,rtl9601d-wdt" },
	{ }
};

U_BOOT_DRIVER(realtek_otto_wdt) = {
	.name		= "realtek_otto_wdt",
	.id		= UCLASS_WDT,
	.of_match	= otto_wdt_ids,
	.probe		= otto_wdt_probe,
	.ops		= &otto_wdt_ops,
	.priv_auto	= sizeof(struct otto_wdt_priv),
};
