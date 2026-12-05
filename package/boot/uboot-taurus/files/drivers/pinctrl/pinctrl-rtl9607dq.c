// SPDX-License-Identifier: GPL-2.0+
/*
 * GPIO muxing of the Realtek RTL9607DQ (Cortina Access "Taurus")
 *
 * Every pin of the five GPIO banks is either a GPIO or its peripheral
 * function, one bit per pin in GLB GPIOx_MUX. The pins come up as their
 * peripheral function, so a GPIO reads 0 and drives nothing until it is
 * routed here. Port of the GPIO part of the Linux driver pinctrl-rtl9607dq.c
 * of OpenWrt's taurus target.
 *
 * Copyright (C) 2026 Ifran Ali <khanu.i.i.k.2000@gmail.com>
 */

#include <dm.h>
#include <regmap.h>
#include <syscon.h>
#include <dm/pinctrl.h>
#include <linux/bitops.h>
#include <linux/err.h>

#define GLB_GPIO_MUX		0x100	/* bank n at 0x100 + 4 * n, 1 = GPIO */

#define GPIO_BANKS		5
#define PINS_PER_BANK		32
#define GPIO_PINS		(GPIO_BANKS * PINS_PER_BANK)

struct rtl9607dq_pinctrl {
	struct regmap *glb;
};

/* bank 1 has no pins 4-9 and 11-14 */
static bool rtl9607dq_gpio_pin_valid(unsigned int pin)
{
	return pin < GPIO_PINS && !(pin >= 36 && pin <= 41) &&
	       !(pin >= 43 && pin <= 46);
}

/*
 * Route a pin to the GPIO block. It stays routed when the line is freed, as
 * the stock firmware leaves it.
 */
static int rtl9607dq_gpio_request_enable(struct udevice *dev,
					 unsigned int selector)
{
	struct rtl9607dq_pinctrl *priv = dev_get_priv(dev);
	u32 bit = BIT(selector % PINS_PER_BANK);

	if (!rtl9607dq_gpio_pin_valid(selector))
		return -EINVAL;

	return regmap_update_bits(priv->glb,
				  GLB_GPIO_MUX + selector / PINS_PER_BANK * 4,
				  bit, bit);
}

static const struct pinctrl_ops rtl9607dq_pinctrl_ops = {
	.gpio_request_enable	= rtl9607dq_gpio_request_enable,
};

static int rtl9607dq_pinctrl_probe(struct udevice *dev)
{
	struct rtl9607dq_pinctrl *priv = dev_get_priv(dev);

	priv->glb = syscon_node_to_regmap(dev_ofnode(dev_get_parent(dev)));

	return PTR_ERR_OR_ZERO(priv->glb);
}

static const struct udevice_id rtl9607dq_pinctrl_ids[] = {
	{ .compatible = "realtek,rtl9607dq-pinctrl" },
	{ }
};

U_BOOT_DRIVER(rtl9607dq_pinctrl) = {
	.name		= "rtl9607dq-pinctrl",
	.id		= UCLASS_PINCTRL,
	.of_match	= rtl9607dq_pinctrl_ids,
	.probe		= rtl9607dq_pinctrl_probe,
	.priv_auto	= sizeof(struct rtl9607dq_pinctrl),
	.ops		= &rtl9607dq_pinctrl_ops,
};
