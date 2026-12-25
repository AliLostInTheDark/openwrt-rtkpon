// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Realtek RTL9601D GPIO
 *
 * There are 64 lines in two banks. A pad is connected to the GPIO block when
 * its bit in the switch's IO_GPIO_EN registers is set, which happens when the
 * line is requested.
 */
#include <dm.h>
#include <asm/gpio.h>
#include <asm/io.h>
#include <linux/bitops.h>

#define GPIO_DIR_ABCD		0x08
#define GPIO_DATA_ABCD		0x0c
#define GPIO_DIR_EFGH		0x24
#define GPIO_DATA_EFGH		0x28
#define GPIO_COUNT		64

struct rtl9601d_gpio_priv {
	void __iomem *base;
	void __iomem *pad_en;
};

static void __iomem *rtl9601d_gpio_dir(struct rtl9601d_gpio_priv *priv,
				       uint pin)
{
	return priv->base + (pin < 32 ? GPIO_DIR_ABCD : GPIO_DIR_EFGH);
}

static void __iomem *rtl9601d_gpio_data(struct rtl9601d_gpio_priv *priv,
					uint pin)
{
	return priv->base + (pin < 32 ? GPIO_DATA_ABCD : GPIO_DATA_EFGH);
}

static void rtl9601d_gpio_rmw(void __iomem *reg, u32 bit, bool set)
{
	clrsetbits_32(reg, bit, set ? bit : 0);
}

static int rtl9601d_gpio_request(struct udevice *dev, uint pin,
				 const char *label)
{
	struct rtl9601d_gpio_priv *priv = dev_get_priv(dev);

	rtl9601d_gpio_rmw(priv->pad_en + 4 * (pin / 32), BIT(pin % 32), true);
	return 0;
}

static int rtl9601d_gpio_get_function(struct udevice *dev, uint pin)
{
	struct rtl9601d_gpio_priv *priv = dev_get_priv(dev);

	if (readl(rtl9601d_gpio_dir(priv, pin)) & BIT(pin % 32))
		return GPIOF_OUTPUT;
	return GPIOF_INPUT;
}

static int rtl9601d_gpio_get_value(struct udevice *dev, uint pin)
{
	struct rtl9601d_gpio_priv *priv = dev_get_priv(dev);

	return !!(readl(rtl9601d_gpio_data(priv, pin)) & BIT(pin % 32));
}

static int rtl9601d_gpio_set_value(struct udevice *dev, uint pin, int value)
{
	struct rtl9601d_gpio_priv *priv = dev_get_priv(dev);

	rtl9601d_gpio_rmw(rtl9601d_gpio_data(priv, pin), BIT(pin % 32), value);
	return 0;
}

static int rtl9601d_gpio_direction_input(struct udevice *dev, uint pin)
{
	struct rtl9601d_gpio_priv *priv = dev_get_priv(dev);

	rtl9601d_gpio_rmw(rtl9601d_gpio_dir(priv, pin), BIT(pin % 32), false);
	return 0;
}

/* Set the level first, so the pad never drives a stale one */
static int rtl9601d_gpio_direction_output(struct udevice *dev, uint pin,
					  int value)
{
	struct rtl9601d_gpio_priv *priv = dev_get_priv(dev);

	rtl9601d_gpio_rmw(rtl9601d_gpio_data(priv, pin), BIT(pin % 32), value);
	rtl9601d_gpio_rmw(rtl9601d_gpio_dir(priv, pin), BIT(pin % 32), true);
	return 0;
}

static const struct dm_gpio_ops rtl9601d_gpio_ops = {
	.request		= rtl9601d_gpio_request,
	.direction_input	= rtl9601d_gpio_direction_input,
	.direction_output	= rtl9601d_gpio_direction_output,
	.get_value		= rtl9601d_gpio_get_value,
	.set_value		= rtl9601d_gpio_set_value,
	.get_function		= rtl9601d_gpio_get_function,
};

static int rtl9601d_gpio_probe(struct udevice *dev)
{
	struct gpio_dev_priv *uc_priv = dev_get_uclass_priv(dev);
	struct rtl9601d_gpio_priv *priv = dev_get_priv(dev);

	priv->base = dev_remap_addr_index(dev, 0);
	priv->pad_en = dev_remap_addr_index(dev, 1);
	if (!priv->base || !priv->pad_en)
		return -EINVAL;

	uc_priv->gpio_count = GPIO_COUNT;
	uc_priv->bank_name = "gpio";
	return 0;
}

static const struct udevice_id rtl9601d_gpio_ids[] = {
	{ .compatible = "realtek,rtl9601d-gpio" },
	{ }
};

U_BOOT_DRIVER(rtl9601d_gpio) = {
	.name		= "rtl9601d_gpio",
	.id		= UCLASS_GPIO,
	.of_match	= rtl9601d_gpio_ids,
	.ops		= &rtl9601d_gpio_ops,
	.probe		= rtl9601d_gpio_probe,
	.priv_auto	= sizeof(struct rtl9601d_gpio_priv),
};
