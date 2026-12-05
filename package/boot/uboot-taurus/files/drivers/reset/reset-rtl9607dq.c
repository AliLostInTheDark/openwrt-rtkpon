// SPDX-License-Identifier: GPL-2.0+
/*
 * Reset lines of the Realtek RTL9607DQ GLB block
 *
 * A reset id is bank * 32 + bit. The banks are the consecutive registers
 * PON_RESET, BLOCK_RESET, BLOCK_RESET_EXT and DPHY_RESET; a set bit holds
 * the block in reset. The pin controller is a child node of the GLB block.
 *
 * Copyright (C) 2026 Ifran Ali <khanu.i.i.k.2000@gmail.com>
 */

#include <dm.h>
#include <reset-uclass.h>
#include <linux/bitops.h>
#include <linux/io.h>

#define GLB_PON_RESET		0x094
#define GLB_RESET_BANKS		4

struct rtl9607dq_reset_priv {
	void __iomem *base;
};

static void __iomem *rtl9607dq_reset_reg(struct reset_ctl *reset_ctl)
{
	struct rtl9607dq_reset_priv *priv = dev_get_priv(reset_ctl->dev);

	return priv->base + GLB_PON_RESET + reset_ctl->id / 32 * 4;
}

static int rtl9607dq_reset_request(struct reset_ctl *reset_ctl)
{
	return reset_ctl->id < GLB_RESET_BANKS * 32 ? 0 : -EINVAL;
}

static int rtl9607dq_reset_assert(struct reset_ctl *reset_ctl)
{
	setbits_32(rtl9607dq_reset_reg(reset_ctl), BIT(reset_ctl->id % 32));

	return 0;
}

static int rtl9607dq_reset_deassert(struct reset_ctl *reset_ctl)
{
	clrbits_32(rtl9607dq_reset_reg(reset_ctl), BIT(reset_ctl->id % 32));

	return 0;
}

static const struct reset_ops rtl9607dq_reset_ops = {
	.request	= rtl9607dq_reset_request,
	.rst_assert	= rtl9607dq_reset_assert,
	.rst_deassert	= rtl9607dq_reset_deassert,
};

static int rtl9607dq_reset_of_to_plat(struct udevice *dev)
{
	struct rtl9607dq_reset_priv *priv = dev_get_priv(dev);

	priv->base = dev_remap_addr(dev);

	return priv->base ? 0 : -EINVAL;
}

static const struct udevice_id rtl9607dq_reset_ids[] = {
	{ .compatible = "realtek,rtl9607dq-glb" },
	{ }
};

U_BOOT_DRIVER(rtl9607dq_reset) = {
	.name		= "rtl9607dq-reset",
	.id		= UCLASS_RESET,
	.of_match	= rtl9607dq_reset_ids,
	.bind		= dm_scan_fdt_dev,
	.of_to_plat	= rtl9607dq_reset_of_to_plat,
	.priv_auto	= sizeof(struct rtl9607dq_reset_priv),
	.ops		= &rtl9607dq_reset_ops,
};
