// SPDX-License-Identifier: GPL-2.0+
/*
 * USB 2.0 and USB 3.0 PHYs of the Realtek RTL9607DQ (Cortina Access "Taurus")
 *
 * The DWC3 host has two USB 2.0 ports and one USB 3.0 port. The USB 3.0 port
 * runs on SerDes S2, which is muxed and powered from the global (GLB) block.
 * Port of the Linux driver phy-rtl9607dq-usb.c of OpenWrt's taurus target:
 * same sequence and tables, for chip revision B.
 *
 * Copyright (C) 2026 Ifran Ali <khanu.i.i.k.2000@gmail.com>
 */

#include <dm.h>
#include <generic-phy.h>
#include <regmap.h>
#include <reset.h>
#include <syscon.h>
#include <asm/io.h>
#include <dm/device_compat.h>
#include <linux/bitfield.h>
#include <linux/bitops.h>
#include <linux/delay.h>
#include <power/regulator.h>

/* GLB block */
#define GLB_PHY_CONTROL			0x0c4
#define  GLB_S2_USB3_SEL		(BIT(19) | BIT(20))
#define  GLB_S2_PCIE_USB3_SGMII_SEL	(BIT(21) | BIT(22))
#define GLB_PHY_ISO_POWER_CTRL		0x36c
#define  GLB_S2_USB3_POWER_ON		0x30040800	/* POW_USB3, ISO_ANA_B, lane enables */
#define  GLB_S2_USB3_POWER_CLR		0x00001010	/* POW_PCIE2, CPHY_ISOLATE */

/* USBCFG block */
#define USB_U3_CONTROL			0x00
#define  USB_U3_CONTROL_EN		0x80000300
#define USB_U2PHY_PORT_CONFIG(p)	(0x20 + (p) * 0x08)
#define  USB_U2PHY_DATA			GENMASK(31, 24)
#define  USB_U2PHY_ADDR_NIBBLE		GENMASK(23, 20)
#define  USB_U2PHY_STROBE		BIT(19)
#define  USB_U2PHY_IDLE			0x00000064
#define USB_U2PHY_PORT0_FORCE_MODE	0x30
#define USB_U2PHY_PORT1_FORCE_MODE	0x34
#define USB_U3_EXT_CONTROL0		0x4c
#define  USB_U3_EXT_HOLD		BIT(28)

#define USB2_NUM_PORTS			2

enum { RTL9607DQ_PHY_USB2, RTL9607DQ_PHY_USB3, RTL9607DQ_NUM_PHYS };

struct rtl9607dq_reg_val {
	u8 addr;
	u16 val;
};

/* USB 2.0 PHY "revB v1.3 (2024.03.06)"; 0xf4 is the page register. */
static const u8 usb2_addr[] = { 0xe0, 0xe2, 0xe4, 0xe7, 0xf4, 0xe7, 0xf4, 0xe0, 0xe0, 0xe0 };
static const u8 usb2_val[USB2_NUM_PORTS][ARRAY_SIZE(usb2_addr)] = {
	{ 0x1f, 0xf9, 0x3b, 0x71, 0xdb, 0x73, 0xbb, 0x26, 0x22, 0x26 },
	{ 0x1f, 0xf9, 0x3b, 0x71, 0xdb, 0x53, 0xbb, 0x26, 0x22, 0x26 },
};

/* USB 3.0 PHY on SerDes S2, "revB v1.0 (2022.02.24)". */
static const struct rtl9607dq_reg_val usb3_table[] = {
	{ 0x01, 0xaccc }, { 0x04, 0x7000 }, { 0x05, 0x6313 }, { 0x08, 0x30d1 },
	{ 0x09, 0x424c }, { 0x0a, 0xc610 }, { 0x0b, 0xa905 }, { 0x0d, 0xef2e },
	{ 0x0e, 0x1000 }, { 0x20, 0x705e }, { 0x21, 0xf8e8 }, { 0x22, 0x0003 },
	{ 0x23, 0x0b66 }, { 0x27, 0x0241 }, { 0x2b, 0x0038 }, { 0x33, 0x0001 },
	{ 0x09, 0x424c }, { 0x09, 0x404c }, { 0x09, 0x424c },
};

struct rtl9607dq_usb_phy {
	void __iomem *usb;
	void __iomem *serdes;
	struct regmap *glb;
	struct reset_ctl rst_usb;
	struct reset_ctl rst_port1;
	struct udevice *vbus;
};

static void rtl9607dq_rmw(void __iomem *reg, u32 clr, u32 set)
{
	writel((readl(reg) & ~clr) | set, reg);
}

static void rtl9607dq_usb2_write_nibble(void __iomem *reg, u8 val, u8 nibble)
{
	u32 cmd = FIELD_PREP(USB_U2PHY_DATA, val) |
		  FIELD_PREP(USB_U2PHY_ADDR_NIBBLE, nibble) | USB_U2PHY_IDLE;

	writel(cmd | USB_U2PHY_STROBE, reg);
	writel(cmd, reg);
	writel(cmd | USB_U2PHY_STROBE, reg);
}

static void rtl9607dq_usb2_write(struct rtl9607dq_usb_phy *priv, int port,
				 u8 addr, u8 val)
{
	void __iomem *reg = priv->usb + USB_U2PHY_PORT_CONFIG(port);

	rtl9607dq_usb2_write_nibble(reg, val, addr & 0xf);
	rtl9607dq_usb2_write_nibble(reg, val, addr >> 4);
}

static int rtl9607dq_usb2_init(struct rtl9607dq_usb_phy *priv)
{
	int port, i;

	for (port = 0; port < USB2_NUM_PORTS; port++)
		for (i = 0; i < ARRAY_SIZE(usb2_addr); i++)
			rtl9607dq_usb2_write(priv, port, usb2_addr[i],
					     usb2_val[port][i]);

	rtl9607dq_rmw(priv->usb + USB_U2PHY_PORT0_FORCE_MODE, BIT(9), BIT(7));
	rtl9607dq_rmw(priv->usb + USB_U2PHY_PORT1_FORCE_MODE, BIT(25), 0);

	return 0;
}

static int rtl9607dq_usb3_init(struct rtl9607dq_usb_phy *priv)
{
	int i, ret;

	for (i = 0; i < ARRAY_SIZE(usb3_table); i++)
		writel(usb3_table[i].val, priv->serdes + (usb3_table[i].addr << 2));

	rtl9607dq_rmw(priv->usb + USB_U3_EXT_CONTROL0, USB_U3_EXT_HOLD, 0);

	if (priv->vbus) {
		ret = regulator_set_enable_if_allowed(priv->vbus, true);
		if (ret && ret != -ENOSYS)
			return ret;
	}

	mdelay(100);
	return 0;
}

static int rtl9607dq_usb_phy_init(struct phy *phy)
{
	struct rtl9607dq_usb_phy *priv = dev_get_priv(phy->dev);

	switch (phy->id) {
	case RTL9607DQ_PHY_USB2:
		return rtl9607dq_usb2_init(priv);
	case RTL9607DQ_PHY_USB3:
		return rtl9607dq_usb3_init(priv);
	default:
		return -EINVAL;
	}
}

static int rtl9607dq_usb_phy_exit(struct phy *phy)
{
	struct rtl9607dq_usb_phy *priv = dev_get_priv(phy->dev);

	if (phy->id != RTL9607DQ_PHY_USB3 || !priv->vbus)
		return 0;

	return regulator_set_enable_if_allowed(priv->vbus, false);
}

static int rtl9607dq_usb_phy_of_xlate(struct phy *phy,
				      struct ofnode_phandle_args *args)
{
	if (args->args_count != 1 || args->args[0] >= RTL9607DQ_NUM_PHYS)
		return -EINVAL;

	phy->id = args->args[0];
	return 0;
}

static const struct phy_ops rtl9607dq_usb_phy_ops = {
	.of_xlate	= rtl9607dq_usb_phy_of_xlate,
	.init		= rtl9607dq_usb_phy_init,
	.exit		= rtl9607dq_usb_phy_exit,
};

/*
 * Take the USB block out of reset, enable both USB 2.0 ports and hand SerDes
 * S2 to USB 3.0. The DWC3 host reads its registers before it gets its PHYs,
 * so this runs when the PHY device probes, right after it is bound.
 */
static void rtl9607dq_usb_hw_init(struct rtl9607dq_usb_phy *priv)
{
	reset_assert(&priv->rst_usb);
	mdelay(20);
	reset_deassert(&priv->rst_usb);
	mdelay(20);
	reset_deassert(&priv->rst_port1);

	rtl9607dq_rmw(priv->usb + USB_U2PHY_PORT_CONFIG(0), 0,
		      USB_U2PHY_STROBE | USB_U2PHY_IDLE);
	rtl9607dq_rmw(priv->usb + USB_U2PHY_PORT_CONFIG(1), 0,
		      USB_U2PHY_STROBE | USB_U2PHY_IDLE);

	regmap_update_bits(priv->glb, GLB_PHY_CONTROL,
			   GLB_S2_PCIE_USB3_SGMII_SEL | GLB_S2_USB3_SEL, GLB_S2_USB3_SEL);
	regmap_update_bits(priv->glb, GLB_PHY_ISO_POWER_CTRL,
			   GLB_S2_USB3_POWER_CLR | GLB_S2_USB3_POWER_ON,
			   GLB_S2_USB3_POWER_ON);
	mdelay(20);

	rtl9607dq_rmw(priv->usb + USB_U3_CONTROL, 0, USB_U3_CONTROL_EN);
}

static int rtl9607dq_usb_phy_probe(struct udevice *dev)
{
	struct rtl9607dq_usb_phy *priv = dev_get_priv(dev);
	int ret;

	priv->usb = dev_remap_addr_name(dev, "usbcfg");
	priv->serdes = dev_remap_addr_name(dev, "serdes");
	if (!priv->usb || !priv->serdes)
		return -EINVAL;

	priv->glb = syscon_regmap_lookup_by_phandle(dev, "realtek,glb");
	if (IS_ERR(priv->glb)) {
		dev_err(dev, "missing GLB syscon\n");
		return PTR_ERR(priv->glb);
	}

	ret = reset_get_by_name(dev, "usb", &priv->rst_usb);
	if (ret) {
		dev_err(dev, "missing USB reset\n");
		return ret;
	}

	ret = reset_get_by_name(dev, "usb2-port1", &priv->rst_port1);
	if (ret) {
		dev_err(dev, "missing USB 2.0 port 1 reset\n");
		return ret;
	}

	ret = device_get_supply_regulator(dev, "vbus-supply", &priv->vbus);
	if (ret && ret != -ENOENT) {
		dev_err(dev, "failed to get VBUS\n");
		return ret;
	}

	rtl9607dq_usb_hw_init(priv);

	return 0;
}

static int rtl9607dq_usb_phy_bind(struct udevice *dev)
{
	dev_or_flags(dev, DM_FLAG_PROBE_AFTER_BIND);

	return 0;
}

static const struct udevice_id rtl9607dq_usb_phy_ids[] = {
	{ .compatible = "realtek,rtl9607dq-usb-phy" },
	{ }
};

U_BOOT_DRIVER(rtl9607dq_usb_phy) = {
	.name		= "rtl9607dq-usb-phy",
	.id		= UCLASS_PHY,
	.of_match	= rtl9607dq_usb_phy_ids,
	.bind		= rtl9607dq_usb_phy_bind,
	.probe		= rtl9607dq_usb_phy_probe,
	.priv_auto	= sizeof(struct rtl9607dq_usb_phy),
	.ops		= &rtl9607dq_usb_phy_ops,
};
