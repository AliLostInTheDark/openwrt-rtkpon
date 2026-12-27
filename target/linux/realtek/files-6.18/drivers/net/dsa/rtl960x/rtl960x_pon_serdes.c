// SPDX-License-Identifier: GPL-2.0-only
/*
 * PON SerDes of the Realtek RTL9601D
 *
 * The SerDes is configured through the switch core registers. Its line status
 * and error counters are in the registers of the GPON MAC, which shares them
 * through its regmap.
 */

#include <linux/bitfield.h>
#include <linux/bits.h>
#include <linux/delay.h>
#include <linux/mod_devicetable.h>
#include <linux/platform_device.h>

#include "rtl960x_pon.h"
#include "rtl960x_pon_regs.h"

#define SDS_READY_POLL_US		200
#define SDS_READY_TIMEOUT_US		200000

/* Analog front end, clock recovery and transmit PLL for the GPON line rates */
static const struct reg_sequence rtl9601d_sds_analog[] = {
	{ SW_WSDS_ANA(0), 0x0805 },
	{ SW_WSDS_ANA(2), 0xffff },
	{ SW_WSDS_ANA(7), 0xffff },
	{ SW_WSDS_ANA(8), 0xffff },
	{ SW_WSDS_DIG(0x02), 0x00000900 },
	{ SW_WSDS_DIG(0x06), 0x000000ff },
	{ SW_WSDS_DIG(0x08), 0x00022300 },
	{ SW_WSDS_DIG(0x09), 0x00022310 },
	{ SW_WSDS_DIG(0x0a), 0x083d0100 },
	{ SW_WSDS_DIG(0x0c), 0x00000fff },
	{ SW_WSDS_DIG(0x0d), 0x0000cf45 },
	{ SW_WSDS_DIG(0x0e), 0x00000f45 },
	{ SW_SDS_MISC(0), 0x0030 },
	{ SW_SDS_MISC(1), 0x0030 },
	{ SW_SDS_MISC(2), 0x3000 },
	{ SW_SDS_COM(0), 0x3400 },
	{ SW_SDS_COM(1), 0x73a4 },
	{ SW_SDS_COM(2), 0x6df8 },
	{ SW_SDS_COM(3), 0x8941 },
	{ SW_SDS_COM(4), 0x8884 },
	{ SW_SDS_COM(5), 0x413f },
	{ SW_SDS_COM(6), 0x4fc0 },
	{ SW_SDS_COM(7), 0x5682 },
	{ SW_SDS_COM(8), 0x0713 },
	{ SW_SDS_COM(9), 0x02f5 },
	{ SW_SDS_COM(10), 0x2793 },
	{ SW_SDS_COM(11), 0xb000 },
	{ SW_SDS_COM(12), 0x4848 },
	{ SW_SDS_COM(13), 0x00c8 },
	{ SW_SDS_COM(15), 0x08f2 },
	{ SW_SDS_COM(16), 0x1042 },
	{ SW_SDS_COM(17), 0xc391 },
	{ SW_SDS_COM(18), 0x6a00 },
	{ SW_SDS_COM(19), 0x6600 },
	{ SW_SDS_COM(20), 0xc000 },
	{ SW_SDS_COM(23), 0x0418 },
	{ SW_SDS_COM(24), 0x8001 },
	{ SW_SDS_COM(25), 0x001f },
	{ SW_SDS_COM(26), 0x11e4 },
	{ SW_SDS_COM(27), 0x9422 },
	{ SW_SDS_COM(28), 0x8502 },
	{ SW_SDS_COM(29), 0x0ff0 },
	{ SW_SDS_COM(30), 0x000a },
	{ SW_SDS_GPON(34), 0x0f00 },
	{ SW_SDS_GPON(35), 0xb8c6 },
	{ SW_SDS_GPON(36), 0xa112 },
	{ SW_SDS_GPON(37), 0x4280 },
	{ SW_SDS_GPON(38), 0xf53f },
	{ SW_SDS_GPON(39), 0x4fdf },
	{ SW_SDS_GPON(40), 0x0001 },
	{ SW_SDS_GPON(41), 0x309b },
	{ SW_SDS_GPON(42), 0x225c },
	{ SW_SDS_GPON(43), 0x1061 },
	{ SW_SDS_GPON(44), 0x110d },
	{ SW_SDS_GPON(45), 0x4854 },
	{ SW_SDS_GPON(46), 0x80c5 },
	{ SW_SDS_GPON(47), 0x121e },
	{ SW_SDS_GPON(48), 0x307b },
	{ SW_SDS_GPON(49), 0x0271 },
	{ SW_SDS_GPON(50), 0x0271 },
	{ SW_SDS_GPON(51), 0x1012 },
	{ SW_SDS_GPON(52), 0xf162 },
	{ SW_SDS_GPON(53), 0x3026 },
	{ SW_SDS_GPON(54), 0xa780 },
	{ SW_SDS_GPON(55), 0xf000 },
};

/*
 * Give the SerDes the supply voltage it needs. The LDO is set through a command
 * register with a data register for each direction. The thermal limit at the
 * end is the one of the vendor driver.
 */
static void rtl9601d_sds_supply_init(struct regmap *map)
{
	u32 val;

	regmap_write(map, SW_SC_CMD, SW_SC_CMD_READ | SW_SC_REG_LDO);
	fsleep(1000);
	regmap_read(map, SW_SC_DATA, &val);
	regmap_write(map, SW_SC_WDATA, val & ~SW_SC_LDO_DRAM_MASK);
	fsleep(1000);
	regmap_write(map, SW_SC_CMD,
		     SW_SC_CMD_READ | SW_SC_CMD_WRITE | SW_SC_REG_LDO);
	regmap_write(map, SW_SC_CMD, SW_SC_CMD_READ | SW_SC_REG_LDO);
	fsleep(1000);

	regmap_set_bits(map, SW_THERMAL_CTRL_0, BIT(23));
	regmap_update_bits(map, SW_THERMAL_CTRL_0, GENMASK(22, 16),
			   FIELD_PREP(GENMASK(22, 16), 0x6c));
}

/*
 * Turn on all banks. The vendor driver does this before and after the reset of
 * the interface.
 */
static void rtl9601d_sds_fiber_power_up(struct regmap *map)
{
	unsigned int i;

	for (i = 0; i < SW_SDS_FIB_BANKS; i++)
		regmap_clear_bits(map, SW_SDS_FIB(i, 0), SW_SDS_FIB0_PDOWN);
}

/*
 * Bring up the lane for GPON, 2.488 Gbit/s down and 1.244 Gbit/s up.
 *
 * There is no documentation of these registers. The order, the delays and the
 * values are those of the vendor driver. The transmitter is configured here,
 * but the laser stays off until the GPON MAC gates a burst.
 */
static int rtl9601d_sds_init(struct xpon_phy *phy)
{
	struct rtl960x_pon *pon = xpon_phy_get_drvdata(phy);
	struct regmap *map = pon->swcore;
	u32 val;
	int ret;

	rtl9601d_sds_supply_init(map);

	/* Turn the lane off and reset it */
	regmap_update_bits(map, SW_SDS_CFG, SW_SDS_CFG_MODE,
			   SW_SDS_CFG_MODE_OFF);
	regmap_write(map, SW_WSDS_DIG(0x01), 0);
	regmap_clear_bits(map, SW_WSDS_DIG(0x00), SW_WSDS_STOP_CLK);
	regmap_set_bits(map, SW_SOFTWARE_RST, SW_SOFTWARE_RST_SDS);
	fsleep(10000);

	/* The reset clears the analog settings, so they come after it */
	regmap_multi_reg_write(map, rtl9601d_sds_analog,
			       ARRAY_SIZE(rtl9601d_sds_analog));
	rtl9601d_sds_fiber_power_up(map);

	/* Force the 125 MHz reference and reset both interface FIFOs */
	regmap_write(map, SW_WSDS_DIG(0x00), SW_WSDS_DIG00_RUN);
	regmap_clear_bits(map, SW_WSDS_DIG(0x1d), SW_WSDS_RX_RST_N);
	regmap_clear_bits(map, SW_WSDS_DIG(0x1d), SW_WSDS_TX_RST_N);
	regmap_set_bits(map, SW_WSDS_DIG(0x1d), SW_WSDS_INF_RST_N);
	regmap_set_bits(map, SW_WSDS_DIG(0x1d), SW_WSDS_RX_RST_N);
	regmap_set_bits(map, SW_WSDS_DIG(0x1d), SW_WSDS_TX_RST_N);
	fsleep(10000);
	rtl9601d_sds_fiber_power_up(map);

	/* Drive the burst enable pin, take the loss of signal from the pin */
	regmap_set_bits(map, SW_WSDS_DIG(0x18), SW_WSDS_BEN_OE);
	regmap_clear_bits(map, SW_WSDS_DIG(0x18), SW_WSDS_OPTIC_LOS_EPON);
	regmap_clear_bits(map, SW_WSDS_DIG(0x18), SW_WSDS_OPTIC_LOS_FORCE);
	regmap_clear_bits(map, SW_WSDS_DIG(0x18), SW_WSDS_OPTIC_LOS_FORCE_VAL);

	/* Start the clock recovery at the downstream rate */
	regmap_set_bits(map, SW_SDS_COM(12), SW_SDS_COM12_CDR_AFEN);
	fsleep(10000);
	regmap_update_bits(map, SW_SDS_MISC(1), SW_SDS_MISC1_SPEED,
			   SW_SDS_MISC1_SPEED_GPON);
	regmap_set_bits(map, SW_SDS_MISC(1), SW_SDS_MISC1_SPEED_FORCE);
	regmap_set_bits(map, SW_SDS_MISC(0), SW_SDS_MISC0_RX_EN_FORCE);
	regmap_clear_bits(map, SW_SDS_MISC(0), SW_SDS_MISC0_RX_EN);
	regmap_set_bits(map, SW_SDS_MISC(0), SW_SDS_MISC0_RX_EN);
	fsleep(50000);

	/* Let the GPON MAC gate the bursts */
	regmap_clear_bits(map, SW_WSDS_DIG(0x02), SW_WSDS_PDOWN_BEN);
	regmap_clear_bits(map, SW_WSDS_DIG(0x03), SW_WSDS_TXDIS_DELAY);
	regmap_clear_bits(map, SW_WSDS_DIG(0x03), SW_WSDS_D2A_SEL);
	regmap_clear_bits(map, SW_WSDS_DIG(0x2d), SW_WSDS_BEN_FORCE);

	/* Transmitter */
	regmap_clear_bits(map, SW_WSDS_DIG(0x1e), SW_WSDS_D2A_DELAY);
	regmap_clear_bits(map, SW_SDS_REG(7), SW_SDS_REG7_NEG_CLKWR);
	regmap_clear_bits(map, SW_SDS_EXT(12), SW_SDS_EXT12_NEG_CLKRD);
	regmap_update_bits(map, SW_SDS_COM(22), SW_SDS_COM22_TX_AMP,
			   FIELD_PREP(SW_SDS_COM22_TX_AMP, 5));
	regmap_update_bits(map, SW_SDS_COM(22), SW_SDS_COM22_TX_EMP,
			   FIELD_PREP(SW_SDS_COM22_TX_EMP, 1));

	regmap_set_bits(map, SW_SDS_COM(1), BIT(14));
	regmap_clear_bits(map, SW_SDS_COM(1), BIT(0));
	regmap_clear_bits(map, SW_SDS_COM(11), SW_SDS_COM11_RX_FILTER);

	/* The laser driver reports a lost signal, not the lane */
	regmap_set_bits(map, SW_SDS_MISC(2), SW_SDS_MISC2_SD);
	regmap_set_bits(map, SW_SDS_MISC(2), SW_SDS_MISC2_SD_FORCE);
	fsleep(10000);

	regmap_update_bits(map, SW_SDS_CFG, SW_SDS_CFG_MODE,
			   SW_SDS_CFG_MODE_GPON);
	fsleep(50000);
	regmap_clear_bits(map, SW_WSDS_DIG(0x00), SW_WSDS_STOP_CLK);

	/* Without a signal the lane may stay not ready, that is not fatal */
	ret = regmap_read_poll_timeout(map, SW_SDS_FIB_EXT(21), val,
				       val & SW_SDS_FIB_EXT21_READY,
				       SDS_READY_POLL_US, SDS_READY_TIMEOUT_US);
	if (ret)
		dev_warn(pon->dev, "PON SerDes is not ready: 0x%04x\n", val);

	return 0;
}

/*
 * Lock the transmit PLL again and restart the FIFO behind it. The upstream
 * clock is derived from the received one, which may have been away since the
 * last activation.
 */
void rtl960x_pon_serdes_relock_tx(struct rtl960x_pon *pon)
{
	struct regmap *map = pon->swcore;

	if (regmap_test_bits(map, SW_SDS_COM(27), SW_SDS_COM27_CMU_EN) > 0) {
		regmap_clear_bits(map, SW_SDS_COM(27), SW_SDS_COM27_CMU_EN);
		fsleep(100);
		regmap_set_bits(map, SW_SDS_COM(27), SW_SDS_COM27_CMU_EN);
		fsleep(100);
	}

	regmap_clear_bits(map, SW_WSDS_DIG(0x1d), SW_WSDS_INF_RST_N);
	regmap_set_bits(map, SW_WSDS_DIG(0x1d), SW_WSDS_INF_RST_N);
}

/* Reset the transmit interface only, the receiver stays locked */
void rtl960x_pon_serdes_reset_tx(struct rtl960x_pon *pon)
{
	regmap_clear_bits(pon->swcore, SW_WSDS_DIG(0x1d), SW_WSDS_TX_RST_N);
	fsleep(500);
	regmap_set_bits(pon->swcore, SW_WSDS_DIG(0x1d), SW_WSDS_TX_RST_N);
}

/*
 * The GPON MAC runs on the recovered clock, its registers must not be read
 * during the reset. The caller makes sure of that.
 */
void rtl960x_pon_serdes_reset_cdr(struct rtl960x_pon *pon)
{
	u32 val;

	regmap_read(pon->swcore, SW_SDS_COM(12), &val);
	regmap_write(pon->swcore, SW_SDS_COM(12), val ^ SW_SDS_COM12_CDR_RST);
	fsleep(10000);
	regmap_write(pon->swcore, SW_SDS_COM(12), val);
}

/*
 * Turn the receiver off and on again. The watchdog does this while the
 * recovered clock is stopped.
 */
void rtl960x_pon_serdes_restart_rx(struct rtl960x_pon *pon)
{
	regmap_clear_bits(pon->swcore, SW_SDS_REG(0), SW_SDS_REG0_EN_RX);
	fsleep(10000);
	regmap_set_bits(pon->swcore, SW_SDS_REG(0), SW_SDS_REG0_EN_RX);
}

/* Reset the logic between the GPON MAC and the lane */
void rtl960x_pon_serdes_reset_framer(struct rtl960x_pon *pon)
{
	regmap_clear_bits(pon->swcore, SW_WSDS_DIG(0x00), SW_WSDS_GPON_RST_N);
	regmap_set_bits(pon->swcore, SW_WSDS_DIG(0x00), SW_WSDS_GPON_RST_N);
}

static int rtl9601d_sds_set_tx_enable(struct xpon_phy *phy, bool enable)
{
	return rtl960x_pon_tx_enable(xpon_phy_get_drvdata(phy), enable);
}

static int rtl9601d_sds_get_status(struct xpon_phy *phy,
				   struct xpon_phy_status *status)
{
	struct rtl960x_pon *pon = xpon_phy_get_drvdata(phy);

	return rtl960x_pon_get_line_status(pon, status);
}

static int rtl9601d_sds_get_stats(struct xpon_phy *phy,
				  struct xpon_phy_stats *stats, u32 mask)
{
	rtl960x_pon_get_line_stats(xpon_phy_get_drvdata(phy), stats);

	return 0;
}

static int rtl9601d_sds_take_bip(struct xpon_phy *phy, u32 *count)
{
	return rtl960x_pon_take_bip(xpon_phy_get_drvdata(phy), count);
}

static const struct xpon_phy_ops rtl9601d_sds_ops = {
	.init		= rtl9601d_sds_init,
	.set_tx_enable	= rtl9601d_sds_set_tx_enable,
	.get_status	= rtl9601d_sds_get_status,
	.get_stats	= rtl9601d_sds_get_stats,
	.take_bip	= rtl9601d_sds_take_bip,
};

static const struct xpon_phy_desc rtl9601d_sds_desc = {
	.name		= "rtl9601d-pon-serdes",
	.capabilities	= XPON_PHY_CAP_BIP_COUNTER | XPON_PHY_CAP_FEC_COUNTERS,
	.modes		= &rtl9601d_pon_mode,
	.num_modes	= 1,
	.poll_interval_ms = 100,
};

static int rtl960x_pon_serdes_probe(struct platform_device *pdev)
{
	struct rtl960x_pon *pon = dev_get_drvdata(pdev->dev.parent);

	return PTR_ERR_OR_ZERO(devm_xpon_phy_register(&pdev->dev,
						      &rtl9601d_sds_desc,
						      &rtl9601d_sds_ops, pon));
}

static const struct of_device_id rtl960x_pon_serdes_of_match[] = {
	{ .compatible = "realtek,rtl9601d-pon-serdes" },
	{ /* sentinel */ }
};

struct platform_driver rtl960x_pon_serdes_driver = {
	.probe	= rtl960x_pon_serdes_probe,
	.driver	= {
		.name		= "rtl960x-pon-serdes",
		.of_match_table	= rtl960x_pon_serdes_of_match,
		/* The parent creates and removes the device */
		.suppress_bind_attrs = true,
	},
};
