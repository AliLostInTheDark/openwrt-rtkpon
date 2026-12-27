// SPDX-License-Identifier: GPL-2.0-only
/*
 * Semtech GN25L9x xPON laser driver / limiting amplifier.
 *
 * The GN25L95 and GN25L98 expose an SFF-8472-style host interface. The lower
 * A2 page carries the live DDMI measurements and status at the standard
 * 0x60..0x75 locations. The chips normally respond to the SFF A0/A2 addresses
 * 0x50 and 0x51; in external-MCU mode only the A2 page is exposed. This driver
 * binds to the A2 address and registers an independent generic
 * optical_frontend provider so MAC, PHY, OMCI and diagnostic consumers can
 * share the device.
 *
 * Register pointers are one byte wide.  Multi-byte DDMI values are stored
 * MSB-first as required by SFF-8472; this is independent of CPU endianness.
 */

#include <linux/bitops.h>
#include <linux/bob.h>
#include <linux/debugfs.h>
#include <linux/delay.h>
#include <linux/errno.h>
#include <linux/firmware.h>
#include <linux/gpio/consumer.h>
#include <linux/i2c.h>
#include <linux/jiffies.h>
#include <linux/math64.h>
#include <linux/mod_devicetable.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/nvmem-consumer.h>
#include <linux/property.h>
#include <linux/regmap.h>
#include <linux/seq_file.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/unaligned.h>
#include <linux/workqueue.h>

#define GN25L95_I2C_A0_ADDR		0x50
#define GN25L95_I2C_A2_ADDR		0x51

#define GN25L95_DDMI_TEMP		0x60
#define GN25L95_DDMI_VCC		0x62
#define GN25L95_DDMI_TX_BIAS		0x64
#define GN25L95_DDMI_TX_POWER		0x66
#define GN25L95_DDMI_RX_POWER		0x68
#define GN25L95_STATUS_CTRL		0x6e
#define   GN25L95_STATUS_TX_DISABLE		BIT(7)
#define   GN25L95_STATUS_SOFT_TX_DISABLE	BIT(6)
#define   GN25L95_STATUS_ROGUE_ONU		BIT(5)
#define   GN25L95_STATUS_TX_FAULT		BIT(2)
#define   GN25L95_STATUS_RX_LOS			BIT(1)
#define   GN25L95_STATUS_DATA_READY_BAR		BIT(0)
#define GN25L95_ALARM_FLAGS_1		0x70
#define   GN25L95_ALARM_TEMP_HIGH	BIT(7)
#define   GN25L95_ALARM_TEMP_LOW	BIT(6)
#define   GN25L95_ALARM_VCC_HIGH	BIT(5)
#define   GN25L95_ALARM_VCC_LOW		BIT(4)
#define   GN25L95_ALARM_TX_BIAS_HIGH	BIT(3)
#define   GN25L95_ALARM_TX_BIAS_LOW	BIT(2)
#define   GN25L95_ALARM_TX_POWER_HIGH	BIT(1)
#define   GN25L95_ALARM_TX_POWER_LOW	BIT(0)
#define GN25L95_ALARM_FLAGS_2		0x71
#define   GN25L95_ALARM_RX_POWER_HIGH	BIT(7)
#define   GN25L95_ALARM_RX_POWER_LOW	BIT(6)

#define GN25L95_PASSWORD_ENTRY		0x7b

/* Table 0/1 - User A2 Upper page
 * Table 2 - GN25L95 Control & Status page
 * Table 4 - Modulation Look-Up Table
 * Table 5 - Bias Look-Up Table
 * Table 6 - APCSET and APD DAC Look-Up Tables
 * Table B - State Machine Reset Function
 */
#define GN25L95_TABLE_SELECT		0x7f
#define   GN25L95_TABLE_0		0x00
#define   GN25L95_TABLE_1		0x01
#define   GN25L95_TABLE_2		0x02
#define   GN25L95_TABLE_4		0x04
#define   GN25L95_TABLE_5		0x05
#define   GN25L95_TABLE_6		0x06
#define   GN25L95_TABLE_STATE_RESET	0x0b

#define GN25L95_TABLE2_SAFE_MODE_STARTUP	0xa0
#define   GN25L95_SAFE_MODE_NORMAL		0x6a

#define GN25L98_TABLE2_SAFE_MODE_STARTUP	0x98

#define GN25L95_TABLE2_RX_LOS_CTRL	0xbb
#define   GN25L95_RX_LOS_POLARITY	BIT(0)
#define GN25L95_TABLE2_RX_LOS_LEVEL	0xbc

#define GN25L95_TABLE2_APD_DAC_CTRL		0xbd
#define   GN25L95_APD_DAC_LUT_EN		BIT(0)
#define GN25L95_TABLE2_APD_DAC			0xbe
#define GN25L95_TABLE2_STATUS_0			0xc0
#define   GN25L95_STATUS0_DDMI_READY		BIT(1)
#define   GN25L95_STATUS0_EEPROM_PRESENT	BIT(0)
#define GN25L95_TABLE2_EE_ACCESS	0xc4
#define GN25L95_TABLE2_EEPROM_CTRL	0xc7
#define GN25L95_TABLE2_CHIP_ID		0xd1
#define   GN25L95_CHIP_ID_MASK		GENMASK(7, 4)
#define   GN25L95_CHIP_ID		0xa0
#define   GN25L95_EEPROM_EE_TAB2_DIS	BIT(1)
#define   GN25L95_EEPROM_EE_UPDATE_DIS	BIT(0)

/* Vendor /bosa/hwconfig layout. */
#define GN25L95_HWCONFIG_SIZE		0x800
#define GN25L95_HWCONFIG_TABLE6		0x000
#define GN25L95_HWCONFIG_TABLE5		0x080
#define GN25L95_HWCONFIG_TABLE4		0x100
#define GN25L95_HWCONFIG_TABLE2		0x180
#define GN25L95_HWCONFIG_TABLE0		0x200

/* Image of the SFF-8472 memory map: A0h, lower A2h, then the tables */
#define GN25L95_SFF_SIZE		0x400
#define GN25L95_SFF_EXT_ID		64
#define GN25L95_SFF_CC_EXT		95
#define GN25L95_SFF_A2			0x100
#define GN25L95_SFF_TABLE1		0x180
#define GN25L95_SFF_TABLE2		0x200
#define GN25L95_SFF_TABLE4		0x280
#define GN25L95_SFF_TABLE5		0x300
#define GN25L95_SFF_TABLE6		0x380
#define GN25L95_DEFAULT_FW_NAME	"semtech/gn25l95-hwconfig.bin"
#define GN25L98_DEFAULT_FW_NAME	"semtech/gn25l98-hwconfig.bin"
#define GN25L98_HWCONFIG_SIZE		0x280
#define GN25L98_HWCONFIG_TABLE6		0x000
#define GN25L98_HWCONFIG_TABLE5		0x080
#define GN25L98_HWCONFIG_TABLE4		0x100
#define GN25L98_HWCONFIG_TABLE2		0x180
#define GN25L98_HWCONFIG_TABLE0		0x200
#define GN25L98_BOSA_RECORD_SIZE	0x80
#define GN25L95_VENDOR_WRITE_DELAY_MS	10
#define GN25L95_VENDOR_READ_DELAY_MS	1
#define GN25L95_RESET_DELAY_MS		150
#define GN25L95_READY_TIMEOUT_MS	250
#define GN25L95_READY_POLL_MS		20
#define GN25L95_SOFT_TX_DELAY_MS	110
#define GN25L98_TX_START_DELAY_MS	25

#define GN25L98_TABLE2_TX_CTRL	0xa2
#define GN25L98_TX_OPEN		BIT(5)

enum gn25l9x_variant {
	GN25L9X_VARIANT_95,
	GN25L9X_VARIANT_98,
};

struct gn25l95_chip_data {
	struct bob_desc bob;
	u8 default_i2c_addr;
	const char *default_fw_name;
	enum gn25l9x_variant variant;
};

struct gn25l95_priv {
	struct device *dev;
	struct i2c_client *client;
	const struct gn25l95_chip_data *data;
	struct bob_device *bob;
	struct regmap *regmap;
	struct i2c_client *a0;
	struct gpio_desc *tx_disable;
	struct mutex lock; /* serializes register access and calibration */
	struct delayed_work tick_work;
	struct dentry *debugfs;
	const char *fw_name;
	const char *cal_source;
	u32 alarm;
	u16 ddmi_temperature;
	u16 ddmi_voltage;
	u16 ddmi_current;
	u16 ddmi_tx_power;
	u16 ddmi_rx_power;
	bool native_a0;
	bool eeprom_present;
	bool calibrated;
	bool sff_image;
	bool rx_los_inverted;
};

static const struct regmap_config gn25l95_regmap_config = {
	.reg_bits = 8,
	.val_bits = 8,
	.max_register = 0xff,
	.cache_type = REGCACHE_NONE,
};

static const struct bob_thresholds gn25l95_thresholds = {
	.valid = BOB_TELEM_F_TEMP |
		 BOB_TELEM_F_VOLTAGE |
		 BOB_TELEM_F_BIAS |
		 BOB_TELEM_F_TX_POWER |
		 BOB_TELEM_F_RX_POWER,
	.temp_low_mc = -5000,
	.temp_high_mc = 85000,
	.voltage_low_uv = 2900000,
	.voltage_high_uv = 3700000,
	.bias_low_ua = 1000,
	.bias_high_ua = 100000,
	.tx_power_low_nw = 1000000,
	.tx_power_high_nw = 3548100,
	.rx_power_low_nw = 1000,
	.rx_power_high_nw = 251100,
};

static const struct bob_mode gn25l9x_modes[] = {
	{ .protocol = BOB_PROTO_GPON, .rx_rate_mbps = 2488, .tx_rate_mbps = 1244, .flags = BOB_MODE_F_BURST_TX },
	{ .protocol = BOB_PROTO_EPON, .rx_rate_mbps = 1250, .tx_rate_mbps = 1250, .flags = BOB_MODE_F_BURST_TX },
};

static const struct gn25l95_chip_data gn25l95_data = {
	.bob = {
		.name = "gn25l95",
		.type = "lddla",
		.vendor_name = "Semtech",
		.vendor_oui = { 0x00, 0x00, 0x00 },
		.part_number = "GN25L95",
		.serial = "UNKNOWN",
		.date_code = "000000",
		.flags = BOB_DESC_F_REGISTER_HWMON,
		.capabilities = BOB_CAP_TEMP | BOB_CAP_VOLTAGE | BOB_CAP_BIAS |
				BOB_CAP_TX_POWER | BOB_CAP_RX_POWER |
				BOB_CAP_ALARMS | BOB_CAP_TX_REARM |
				BOB_CAP_TX_DISABLE | BOB_CAP_TX_FAULT |
				BOB_CAP_RX_LOS | BOB_CAP_ROGUE_ONU |
				BOB_CAP_APD,
		.modes = gn25l9x_modes,
		.num_modes = ARRAY_SIZE(gn25l9x_modes),
		.thresholds = &gn25l95_thresholds,
		.telemetry_cache_ms = 100,
	},
	.default_i2c_addr = GN25L95_I2C_A2_ADDR,
	.default_fw_name = GN25L95_DEFAULT_FW_NAME,
	.variant = GN25L9X_VARIANT_95,
};

static const struct gn25l95_chip_data gn25l98_data = {
	.bob = {
		.name = "gn25l98",
		.type = "lddla",
		.vendor_name = "Semtech",
		.vendor_oui = { 0x00, 0x00, 0x00 },
		.part_number = "GN25L98",
		.serial = "UNKNOWN",
		.date_code = "000000",
		.flags = BOB_DESC_F_REGISTER_HWMON,
		.capabilities = BOB_CAP_TEMP | BOB_CAP_VOLTAGE | BOB_CAP_BIAS |
				BOB_CAP_TX_POWER | BOB_CAP_RX_POWER |
				BOB_CAP_ALARMS | BOB_CAP_TX_REARM |
				BOB_CAP_TX_DISABLE | BOB_CAP_TX_FAULT |
				BOB_CAP_RX_LOS | BOB_CAP_ROGUE_ONU |
				BOB_CAP_APD,
		.modes = gn25l9x_modes,
		.num_modes = ARRAY_SIZE(gn25l9x_modes),
		.thresholds = &gn25l95_thresholds,
		.telemetry_cache_ms = 100,
	},
	.default_i2c_addr = GN25L95_I2C_A2_ADDR,
	.default_fw_name = GN25L98_DEFAULT_FW_NAME,
	.variant = GN25L9X_VARIANT_98,
};

/* Write a register and wait as long as the vendor driver does. */
static int gn25l95_vendor_write_byte(struct gn25l95_priv *priv, u8 reg,
				     u8 val)
{
	int ret;

	ret = regmap_write(priv->regmap, reg, val);
	if (ret)
		return ret;

	/* The stock SIF_X_Write path waits after every transaction. */
	msleep(GN25L95_VENDOR_WRITE_DELAY_MS);

	return 0;
}

/*
 * Select the table that the registers from 0x80 on show. All below 0x80 is
 * always the lower A2 page.
 */
static int gn25l95_select_table(struct gn25l95_priv *priv, u8 table)
{
	return gn25l95_vendor_write_byte(priv, GN25L95_TABLE_SELECT, table);
}

/*
 * The vendor driver never sends the calibration image as one long I2C write.
 * It advances in naturally aligned 1/2/4-byte transactions and waits 10 ms
 * after each transaction.  Keep that ordering here: apart from matching the
 * known-good firmware, it also preserves the write-latch semantics of the
 * adjacent APCSET/BIAS/MOD DAC registers in table 2.
 */
static int gn25l95_vendor_write_range(struct gn25l95_priv *priv, u8 reg,
				      const u8 *buf, size_t len)
{
	size_t chunk;
	int ret;

	while (len) {
		if (!(reg & 3) && len >= 4)
			chunk = 4;
		else if (!(reg & 1) && len >= 2)
			chunk = 2;
		else
			chunk = 1;

		ret = regmap_bulk_write(priv->regmap, reg, buf, chunk);
		if (ret)
			return ret;

		/* The vendor repeats the A8/AA writes before advancing. */
		if ((reg == 0xa8 && chunk == 4) ||
		    (reg == 0xaa && chunk == 2)) {
			msleep(GN25L95_VENDOR_WRITE_DELAY_MS);
			ret = regmap_bulk_write(priv->regmap, reg, buf, chunk);
			if (ret)
				return ret;
		}

		msleep(GN25L95_VENDOR_WRITE_DELAY_MS);
		reg += chunk;
		buf += chunk;
		len -= chunk;
	}

	return 0;
}

/* Read registers one by one, with the delay of the vendor driver. */
static int gn25l95_vendor_read_range(struct gn25l95_priv *priv, u8 reg,
				     u8 *buf, size_t len)
{
	unsigned int val;
	size_t i;
	int ret;

	for (i = 0; i < len; i++) {
		ret = regmap_read(priv->regmap, reg + i, &val);
		if (ret)
			return ret;

		buf[i] = val;
		/* Stock __transceiver_read_range() delays between bytes. */
		msleep(GN25L95_VENDOR_READ_DELAY_MS);
	}

	return 0;
}

/*
 * Reset the state machine of the chip. The password unlocks the table that does
 * this.
 */
static int gn25l95_soft_reset(struct gn25l95_priv *priv)
{
	static const u8 reset_seq[] = { 0x5d, 0x2c, 0x6a, 0xc9 };
	int ret;

	ret = gn25l95_select_table(priv, GN25L95_TABLE_0);
	if (ret)
		return ret;

	ret = gn25l95_vendor_write_range(priv, GN25L95_PASSWORD_ENTRY, reset_seq,
					 sizeof(reset_seq));
	if (ret)
		return ret;

	ret = gn25l95_select_table(priv, GN25L95_TABLE_STATE_RESET);
	if (ret)
		return ret;

	/* Stock pon_transceiver.ko waits 0x96 ms before probing the chip. */
	msleep(GN25L95_RESET_DELAY_MS);
	return 0;
}

static int gn25l95_read_eeprom_status(struct gn25l95_priv *priv, u8 *status)
{
	int ret;

	ret = gn25l95_select_table(priv, GN25L95_TABLE_2);
	if (ret)
		return ret;

	return gn25l95_vendor_read_range(priv, GN25L95_TABLE2_STATUS_0,
					 status, 1);
}

/*
 * The calibration can invert the loss of signal, so ask the chip what it uses.
 */
static int gn25l95_read_los_polarity(struct gn25l95_priv *priv)
{
	u8 los_ctrl;
	int ret, restore;

	ret = gn25l95_select_table(priv, GN25L95_TABLE_2);
	if (ret)
		return ret;

	ret = gn25l95_vendor_read_range(priv, GN25L95_TABLE2_RX_LOS_CTRL,
					&los_ctrl, 1);
	if (!ret)
		priv->rx_los_inverted = !!(los_ctrl & GN25L95_RX_LOS_POLARITY);

	restore = gn25l95_select_table(priv, GN25L95_TABLE_0);
	return ret ? ret : restore;
}

static int gn25l95_program_hwconfig(struct gn25l95_priv *priv,
				    const u8 *data, size_t size)
{
	struct device *dev = priv->dev;
	int ret;

	if (size < GN25L95_HWCONFIG_SIZE)
		return -EINVAL;

	/*
	 * Reproduce bob_readfile_init() from the stock pon_transceiver.ko.
	 * Only the ranges used by the stock boot path are written.  In
	 * particular table 6 0x80..0xbf is not part of that start sequence;
	 * the calibrated APD DAC LUT is table 6 0xc0..0xff (file + 0x40).
	 */
	ret = gn25l95_select_table(priv, GN25L95_TABLE_2);
	if (ret) {
		dev_err(dev, "cannot select table 2");
		return ret;
	}

	ret = gn25l95_vendor_write_byte(priv, GN25L95_TABLE2_EEPROM_CTRL, 0);
	if (ret) {
		dev_err(dev, "error on set 0 for eeprom controller");
		return ret;
	}

	ret = gn25l95_vendor_write_byte(priv, GN25L95_TABLE2_EE_ACCESS, 0);
	if (ret) {
		dev_err(dev, "error on set 0 for eeprom access");
		return ret;
	}

	ret = gn25l95_vendor_write_byte(priv,
					GN25L95_TABLE2_SAFE_MODE_STARTUP, 0);
	if (ret) {
		dev_err(dev, "error on set safe startup mode");
		return ret;
	}

	ret = gn25l95_select_table(priv, GN25L95_TABLE_0);
	if (ret) {
		dev_err(dev, "error on select table 0");
		return ret;
	}
	
	/* Set alarm/warning thresholds (0x00~0x37), calibration constants (0x38~0x5f).
	 * Real Time Diagnostic Interface (0x60~0x77f) and Delay Timers (0x78~0x79)
	 * for ONU FAULT/TXOFF.
	 */
	ret = gn25l95_vendor_write_range(priv, 0x00,
					 data + GN25L95_HWCONFIG_TABLE0, 0x7b);
	if (ret) {
		dev_err(dev, "error on write range for table 0");
		return ret;
	}

	ret = gn25l95_select_table(priv, GN25L95_TABLE_2);
	if (ret) {
		dev_err(dev, "error on select table 2 for write range");
		return ret;
	}

	/* Set GN25L95 Factory Settings (0x80~0x9f) and Control Settings (0xa0~0xf6) */
	ret = gn25l95_vendor_write_range(priv, 0x80,
					 data + GN25L95_HWCONFIG_TABLE2, 0x80);
	if (ret) {
		dev_err(dev, "error on write range in table 2");
		return ret;
	}
	
	ret = gn25l95_vendor_write_byte(priv,
					GN25L95_TABLE2_SAFE_MODE_STARTUP,
					GN25L95_SAFE_MODE_NORMAL);
	if (ret) {
		dev_err(dev, "error on back to normal startup");
		return ret;
	}

	ret = gn25l95_select_table(priv, GN25L95_TABLE_4);
	if (ret) {
		dev_err(dev, "error on select table 4");
		return ret;
	}
	
	/* Set Modulation LUT bytes */
	ret = gn25l95_vendor_write_range(priv, 0x80,
					 data + GN25L95_HWCONFIG_TABLE4, 0x80);
	if (ret) {
		dev_err(dev, "error on write range for table 4");
		return ret;
	}

	ret = gn25l95_select_table(priv, GN25L95_TABLE_5);
	if (ret) {
		dev_err(dev, "error on select table 5");
		return ret;
	}

	/* Set Bias LUT Bytes */
	ret = gn25l95_vendor_write_range(priv, 0x80,
					 data + GN25L95_HWCONFIG_TABLE5, 0x80);
	if (ret) {
		dev_err(dev, "error on write range table 5");
		return ret;
	}

	ret = gn25l95_select_table(priv, GN25L95_TABLE_6);
	if (ret) {
		dev_err(dev, "error on select table 6");
		return ret;
	}

	/* Set APD DAC LUT bytes */
	ret = gn25l95_vendor_write_range(priv, 0xc0,
					 data + GN25L95_HWCONFIG_TABLE6 + 0x40,
					 0x40);
	if (ret) {
		dev_err(dev, "error on write to table 6");
		return ret;
	}

	/* Lower A2/DDMI does not depend on the upper-page selector. */
	return 0;
}

/* Write registers one by one, for an image of the SFF-8472 memory map. */
static int gn25l95_write_image(struct gn25l95_priv *priv, u8 reg,
			       const u8 *buf, size_t len)
{
	size_t i;
	int ret;

	for (i = 0; i < len; i++) {
		ret = regmap_write(priv->regmap, reg + i, buf[i]);
		if (ret)
			return ret;
	}

	return 0;
}

/* Write all 128 bytes of a table. */
static int gn25l95_write_table(struct gn25l95_priv *priv, u8 table,
			       const u8 *buf)
{
	int ret;

	ret = regmap_write(priv->regmap, GN25L95_TABLE_SELECT, table);
	if (ret)
		return ret;

	return gn25l95_write_image(priv, 0x80, buf, 0x80);
}

/* The lookup tables set the current of the laser, so check every byte */
static int gn25l95_write_lut(struct gn25l95_priv *priv, u8 table,
			     const u8 *buf)
{
	unsigned int val, i;
	int ret;

	ret = gn25l95_write_table(priv, table, buf);
	if (ret)
		return ret;

	for (i = 0; i < 0x80; i++) {
		ret = regmap_read(priv->regmap, 0x80 + i, &val);
		if (ret)
			return ret;
		if (val != buf[i])
			return dev_err_probe(priv->dev, -EIO,
					     "lookup table %u was not accepted at 0x%02x\n",
					     table, 0x80 + i);
	}

	return 0;
}

/*
 * Boards without an EEPROM may keep the calibration as an image of the
 * SFF-8472 memory map. The order matters: the lookup tables come first, and
 * the chip leaves its safe mode only when all of them are in place. The caller
 * holds TX_DISABLE.
 */
static int gn25l95_program_sff_image(struct gn25l95_priv *priv, const u8 *data)
{
	static const u8 password[] = { 0xff, 0xff, 0xff, 0xff };
	static const u8 a2_bytes[] = { 0x6f, 0x72, 0x78, 0x79 };
	const u8 *table2 = data + GN25L95_SFF_TABLE2 - 0x80;
	const u8 *table1 = data + GN25L95_SFF_TABLE1 - 0x80;
	const u8 *a2 = data + GN25L95_SFF_A2;
	struct regmap *map = priv->regmap;
	unsigned int val, i;
	int ret;

	ret = regmap_write(map, GN25L95_TABLE_SELECT, GN25L95_TABLE_2);
	if (!ret)
		ret = regmap_read(map, GN25L95_TABLE2_CHIP_ID, &val);
	if (ret)
		return ret;
	if ((val & GN25L95_CHIP_ID_MASK) != GN25L95_CHIP_ID)
		return dev_err_probe(priv->dev, -ENODEV,
				     "unexpected chip ID 0x%02x\n", val);

	ret = gn25l95_write_lut(priv, GN25L95_TABLE_4,
				data + GN25L95_SFF_TABLE4);
	if (!ret)
		ret = gn25l95_write_lut(priv, GN25L95_TABLE_5,
					data + GN25L95_SFF_TABLE5);
	if (!ret)
		ret = gn25l95_write_lut(priv, GN25L95_TABLE_6,
					data + GN25L95_SFF_TABLE6);
	if (!ret)
		ret = gn25l95_write_table(priv, GN25L95_TABLE_2,
					  data + GN25L95_SFF_TABLE2);
	if (ret)
		return ret;

	/* Keep the second write of 0xd2..0xe7, only this order is proven */
	ret = regmap_write(map, GN25L95_TABLE_SELECT, GN25L95_TABLE_2);
	if (!ret)
		ret = gn25l95_write_image(priv, 0xd2, &table2[0xd2], 0x16);
	if (!ret)
		ret = gn25l95_write_image(priv, 0x00, a2, 0x50);
	for (i = 0; !ret && i < ARRAY_SIZE(a2_bytes); i++)
		ret = regmap_write(map, a2_bytes[i], a2[a2_bytes[i]]);
	if (ret)
		return ret;

	ret = regmap_write(map, GN25L95_TABLE_SELECT, GN25L95_TABLE_1);
	if (!ret)
		ret = regmap_write(map, 0xf8, table1[0xf8]);
	if (!ret)
		ret = regmap_write_bits(map, 0xf9, 0xc0, 0xc0);
	if (!ret)
		ret = regmap_write(map, 0xfc, table1[0xfc]);
	if (!ret)
		ret = regmap_write_bits(map, 0xfd, 0xc0, 0xc0);
	if (ret)
		return ret;

	/* A pulse of the soft TX disable clears a latched fault */
	ret = regmap_read(map, GN25L95_STATUS_CTRL, &val);
	if (!ret)
		ret = regmap_write(map, GN25L95_STATUS_CTRL,
				   val | GN25L95_STATUS_SOFT_TX_DISABLE);
	if (!ret)
		ret = regmap_write(map, GN25L95_STATUS_CTRL,
				   val & ~GN25L95_STATUS_SOFT_TX_DISABLE);
	if (!ret)
		ret = regmap_write(map, GN25L95_TABLE_SELECT, GN25L95_TABLE_2);
	if (!ret)
		ret = regmap_write(map, GN25L95_TABLE2_SAFE_MODE_STARTUP,
				   GN25L95_SAFE_MODE_NORMAL);
	if (!ret)
		ret = gn25l95_write_image(priv, GN25L95_PASSWORD_ENTRY, password,
					  sizeof(password));
	if (ret)
		return ret;

	ret = regmap_write(map, GN25L95_TABLE_SELECT, GN25L95_TABLE_2);
	if (!ret)
		ret = regmap_write_bits(map, GN25L95_TABLE2_RX_LOS_CTRL,
					GN25L95_RX_LOS_POLARITY,
					GN25L95_RX_LOS_POLARITY);
	if (!ret)
		ret = regmap_read(map, GN25L95_TABLE2_RX_LOS_CTRL, &val);
	if (ret)
		return ret;
	if (val != (table2[GN25L95_TABLE2_RX_LOS_CTRL] | GN25L95_RX_LOS_POLARITY))
		return dev_err_probe(priv->dev, -EIO,
				     "calibration was not accepted\n");
	priv->rx_los_inverted = true;

	ret = regmap_write(map, GN25L95_TABLE_SELECT, GN25L95_TABLE_2);
	if (!ret)
		ret = regmap_write(map, GN25L95_TABLE2_EE_ACCESS, 0x7f);
	if (ret)
		return ret;

	return i2c_smbus_write_byte_data(priv->a0, GN25L95_TABLE_SELECT,
					 data[GN25L95_TABLE_SELECT]);
}

static int gn25l98_write_bytes(struct gn25l95_priv *priv, u8 reg,
			       const u8 *buf, size_t len)
{
	size_t i;
	int ret;

	for (i = 0; i < len; i++) {
		ret = regmap_write(priv->regmap, reg + i, buf[i]);
		if (ret)
			return ret;
	}

	return 0;
}

/* Write 16-bit registers, both bytes in one transfer. */
static int gn25l98_write_words(struct gn25l95_priv *priv, u8 reg,
			       const u8 *buf, size_t len)
{
	size_t i;
	int ret;

	if (len & 1)
		return -EINVAL;

	for (i = 0; i < len; i += 2) {
		ret = regmap_bulk_write(priv->regmap, reg + i, buf + i, 2);
		if (ret)
			return ret;
	}

	return 0;
}

static int gn25l98_select_table(struct gn25l95_priv *priv, u8 table)
{
	return regmap_write(priv->regmap, GN25L95_TABLE_SELECT, table);
}

/* Wait until the chip has started its measurements. */
static int gn25l98_wait_ddmi_ready(struct gn25l95_priv *priv)
{
	unsigned long deadline = jiffies +
		msecs_to_jiffies(GN25L95_READY_TIMEOUT_MS);
	unsigned int val;
	u8 status0;
	int ret;

	do {
		ret = gn25l98_select_table(priv, GN25L95_TABLE_2);
		if (ret)
			return ret;

		ret = regmap_read(priv->regmap, GN25L95_TABLE2_STATUS_0, &val);
		if (ret)
			return ret;
		status0 = val;
		if (status0 & GN25L95_STATUS0_DDMI_READY)
			return 0;

		msleep(GN25L95_READY_POLL_MS);
	} while (time_before(jiffies, deadline));

	return -ETIMEDOUT;
}

static int gn25l98_program_hwconfig(struct gn25l95_priv *priv,
				    const u8 *data, size_t size)
{
	struct device *dev = priv->dev;
	int ret;

	if (size < GN25L98_HWCONFIG_SIZE)
		return -EINVAL;

	/*
	 * The GN25L98 vendor driver waits for table 2 STATUS_0 bit 1 before
	 * touching the calibration tables. It then holds the transmitter in
	 * software-disable while tables 4, 5, 6, 0 and 2 are programmed.
	 */
	ret = gn25l98_wait_ddmi_ready(priv);
	if (ret)
		return dev_err_probe(dev, ret,
				     "GN25L98 DDMI interface did not become ready\n");

	ret = gn25l98_select_table(priv, GN25L95_TABLE_0);
	if (ret)
		return ret;

	ret = regmap_write(priv->regmap, GN25L95_STATUS_CTRL,
			   GN25L95_STATUS_SOFT_TX_DISABLE);
	if (ret)
		return ret;

	ret = gn25l98_select_table(priv, GN25L95_TABLE_4);
	if (ret)
		goto out_disable;

	ret = gn25l98_write_words(priv, 0x80,
				  data + GN25L98_HWCONFIG_TABLE4, 0x80);
	if (ret)
		goto out_disable;

	ret = gn25l98_select_table(priv, GN25L95_TABLE_5);
	if (ret)
		goto out_disable;

	ret = gn25l98_write_words(priv, 0x80,
				  data + GN25L98_HWCONFIG_TABLE5, 0x80);
	if (ret)
		goto out_disable;

	ret = gn25l95_select_table(priv, GN25L95_TABLE_6);
	if (ret)
		goto out_disable;

	/* The vendor image contains 32 16-bit APD LUT entries at +0x00. */
	ret = gn25l98_write_bytes(priv, 0xc0,
				  data + GN25L98_HWCONFIG_TABLE6, 0x40);
	if (ret)
		goto out_disable;

	ret = gn25l98_select_table(priv, GN25L95_TABLE_0);
	if (ret)
		goto out_disable;

	ret = gn25l98_write_bytes(priv, 0x00,
				  data + GN25L98_HWCONFIG_TABLE0, 0x80);
	if (ret)
		goto out_disable;

	/* Keep the vendor APD monitor windows used by the reference driver. */
	ret = regmap_write(priv->regmap, 0xf8, 0xff);
	if (ret)
		goto out_disable;
	ret = regmap_write(priv->regmap, 0xf9, 0xc0);
	if (ret)
		goto out_disable;
	ret = regmap_write(priv->regmap, 0xfc, 0xff);
	if (ret)
		goto out_disable;
	ret = regmap_write(priv->regmap, 0xfd, 0xc0);
	if (ret)
		goto out_disable;

	ret = gn25l98_select_table(priv, GN25L95_TABLE_2);
	if (ret)
		goto out_disable;

	ret = gn25l98_write_bytes(priv, 0x80,
				  data + GN25L98_HWCONFIG_TABLE2, 0x80);
	if (ret)
		goto out_disable;

	/* GN25L98 uses table 2 register 0x98 for the normal startup key. */
	ret = regmap_write(priv->regmap, GN25L98_TABLE2_SAFE_MODE_STARTUP,
			   GN25L95_SAFE_MODE_NORMAL);
	if (ret)
		goto out_disable;

	msleep(GN25L98_TX_START_DELAY_MS);

	ret = gn25l98_select_table(priv, GN25L95_TABLE_0);
	if (ret)
		goto out_disable;

	ret = regmap_write(priv->regmap, GN25L95_STATUS_CTRL, 0);
	if (!ret)
		return 0;

out_disable:
	/* Leave the transmitter disabled when calibration is incomplete. */
	gn25l98_select_table(priv, GN25L95_TABLE_0);
	regmap_write(priv->regmap, GN25L95_STATUS_CTRL,
		     GN25L95_STATUS_SOFT_TX_DISABLE);
	return ret;
}

/*
 * Read back the registers that decide on the receiver bias, and the first and
 * last entry of its lookup table.
 */
static int gn25l95_verify_hwconfig(struct gn25l95_priv *priv, const u8 *data)
{
	struct device *dev = priv->dev;
	u8 lut_first, lut_last, safe_mode;
	u8 apd[3];
	int ret;

	ret = gn25l95_select_table(priv, GN25L95_TABLE_2);
	if (ret) {
		dev_err(dev, "error on select table 2");
		return ret;
	}

	ret = gn25l95_vendor_read_range(priv, GN25L95_TABLE2_RX_LOS_LEVEL,
					apd, sizeof(apd));
	if (ret) {
		dev_err(dev, "error read apd");
		return ret;
	}

	ret = gn25l95_vendor_read_range(priv,
					GN25L95_TABLE2_SAFE_MODE_STARTUP,
					  &safe_mode, 1);
	if (ret) {
		dev_err(dev, "error on read startup mode");
		return ret;
	}


	/*
	 * APD_DAC is a live register when APD_DAC_LUT_EN is set.  Once the
	 * state machine is running it is replaced with the temperature-indexed
	 * value from table 6, so only compare it with the image in direct mode.
	 */
	if (apd[0] != data[GN25L95_HWCONFIG_TABLE2 + 0x3c] ||
	    apd[1] != data[GN25L95_HWCONFIG_TABLE2 + 0x3d] ||
	    (!(apd[1] & GN25L95_APD_DAC_LUT_EN) &&
	     apd[2] != data[GN25L95_HWCONFIG_TABLE2 + 0x3e]) ||
	    safe_mode != GN25L95_SAFE_MODE_NORMAL) {
		dev_err(dev,
			"invalid config table 2: mode 0x%02x, [%d %d %d] != [%d %d %d]",
			safe_mode, apd[0], apd[1], apd[2],
			data[GN25L95_HWCONFIG_TABLE2 + 0x3c],
			data[GN25L95_HWCONFIG_TABLE2 + 0x3d],
			data[GN25L95_HWCONFIG_TABLE2 + 0x3e]);
		return -EIO;
	}

	ret = gn25l95_select_table(priv, GN25L95_TABLE_6);
	if (ret) {
		dev_err(dev, "error on select table 6");
		return ret;
	}

	ret = gn25l95_vendor_read_range(priv, 0xc0, &lut_first, 1);
	if (ret) {
		dev_err(dev, "error on read first lut");
		return ret;
	}

	ret = gn25l95_vendor_read_range(priv, 0xff, &lut_last, 1);
	if (ret) {
		dev_err(dev, "error on read last lut");
		return ret;
	}


	if (lut_first != data[GN25L95_HWCONFIG_TABLE6 + 0x40] ||
	    lut_last != data[GN25L95_HWCONFIG_TABLE6 + 0x7f]) {
		dev_err(dev, "invalid table 6: luts [%d %d] != [%d %d]",
			lut_first, lut_last, data[GN25L95_HWCONFIG_TABLE6 + 0x40],
			data[GN25L95_HWCONFIG_TABLE6 + 0x7f]);
		return -EIO;
	}

	dev_info(priv->dev,
		 "calibration verified: RX_LOS=0x%02x APD_CTRL=0x%02x APD=0x%02x APD_LUT=0x%02x..0x%02x\n",
		 apd[0], apd[1], apd[2], lut_first, lut_last);
	return 0;
}

/* The same check for the GN25L98. */
static int gn25l98_verify_hwconfig(struct gn25l95_priv *priv, const u8 *data)
{
	u8 lut_first, lut_last, safe_mode;
	int ret;

	ret = gn25l95_select_table(priv, GN25L95_TABLE_2);
	if (ret)
		return ret;

	ret = gn25l95_vendor_read_range(priv,
					GN25L98_TABLE2_SAFE_MODE_STARTUP,
					 &safe_mode, 1);
	if (ret)
		return ret;

	if (safe_mode != GN25L95_SAFE_MODE_NORMAL) {
		dev_err(priv->dev, "invalid GN25L98 startup mode 0x%02x\n",
			safe_mode);
		return -EIO;
	}

	ret = gn25l98_select_table(priv, GN25L95_TABLE_6);
	if (ret)
		return ret;

	ret = gn25l95_vendor_read_range(priv, 0xc0, &lut_first, 1);
	if (ret)
		return ret;

	ret = gn25l95_vendor_read_range(priv, 0xff, &lut_last, 1);
	if (ret)
		return ret;

	if (lut_first != data[GN25L98_HWCONFIG_TABLE6] ||
	    lut_last != data[GN25L98_HWCONFIG_TABLE6 + 0x3f]) {
		dev_err(priv->dev,
			"invalid GN25L98 APD LUT: [0x%02x 0x%02x] != [0x%02x 0x%02x]\n",
			lut_first, lut_last, data[GN25L98_HWCONFIG_TABLE6],
			data[GN25L98_HWCONFIG_TABLE6 + 0x3f]);
		return -EIO;
	}

	dev_info(priv->dev,
		 "GN25L98 calibration verified: startup=0x%02x APD_LUT=0x%02x..0x%02x\n",
		 safe_mode, lut_first, lut_last);
	return 0;
}

/*
 * The Nokia factory record is a 128-byte BOSA parameter block. Its CRC is
 * CRC-16/Modbus, with initial value 0xffff and little-endian polynomial
 * 0xa001. The checksum itself is stored big-endian at offsets 0x7e..0x7f.
 */
static u16 gn25l98_bosa_crc(const u8 *data)
{
	u16 crc = 0xffff;
	int i, bit;

	for (i = 0; i < GN25L98_BOSA_RECORD_SIZE - 2; i++) {
		crc ^= data[i];
		for (bit = 0; bit < 8; bit++)
			crc = (crc >> 1) ^ ((crc & 1) ? 0xa001 : 0);
	}

	return crc;
}

/*
 * Transform the factory parameters into the five calibrated GN25L98 pages.
 * All scalar fields in the Nokia record and tables are big-endian, even when
 * the host CPU is little-endian. Preserve the vendor integer arithmetic and
 * program nothing if the parameters are inconsistent.
 */
static int gn25l98_prepare_bosa(const u8 *params, size_t size, u8 *config,
				 size_t config_size)
{
	s64 level, dac;
	s32 slope, mod_offset, bias_offset;
	u32 voltage, apd_current, denominator;
	u16 value;
	int i, table;

	if (size < GN25L98_BOSA_RECORD_SIZE ||
	    config_size < GN25L98_HWCONFIG_SIZE)
		return -EINVAL;

	if (get_unaligned_be16(params) != 0x55aa ||
	    gn25l98_bosa_crc(params) != get_unaligned_be16(params + 0x7e))
		return -EBADMSG;

	voltage = get_unaligned_be16(params + 0x74);
	apd_current = get_unaligned_be16(params + 0x76);
	denominator = voltage + apd_current;
	if (!voltage || !apd_current || !denominator)
		return -EINVAL;

	mod_offset = (s16)get_unaligned_be16(params + 0x4d);
	bias_offset = (s16)get_unaligned_be16(params + 0x4b);

	/* Vendor GN25L98_chip_init() applies offsets to each DAC word. */
	for (table = 0; table < 2; table++) {
		u8 *dest = config + (table ? GN25L98_HWCONFIG_TABLE4 :
					GN25L98_HWCONFIG_TABLE5);
		s32 offset = table ? mod_offset : bias_offset;

		for (i = 0; i < 0x80; i += 2) {
			s32 adjusted = get_unaligned_be16(dest + i) + offset;

			if (adjusted < 0 || adjusted > U16_MAX)
				return -ERANGE;
			put_unaligned_be16(adjusted, dest + i);
		}
	}

	/* The vendor writes these per-board overrides into table 2. */
	config[GN25L98_HWCONFIG_TABLE2 + 0x28] = params[0x1b];
	config[GN25L98_HWCONFIG_TABLE2 + 0x25] = params[0x1c] * 16 + 3;
	config[GN25L98_HWCONFIG_TABLE2 + 0x30] = params[0x35] & 0x3f;
	memcpy(config + GN25L98_HWCONFIG_TABLE2 + 0x5e,
	       params + 0x29, 10);
	value = get_unaligned_be16(params + 0x27) - 0x35b3;
	put_unaligned_be16(value, config + GN25L98_HWCONFIG_TABLE2 + 0x54);
	config[GN25L98_HWCONFIG_TABLE2 + 0x3c] = params[0x33] ^ 0x80;
	config[GN25L98_HWCONFIG_TABLE2 + 0x52] = params[0x36];
	config[GN25L98_HWCONFIG_TABLE2 + 0x53] = params[0x37];
	if (params[0x38])
		config[GN25L98_HWCONFIG_TABLE2 + 0x19] = params[0x38];

	/*
	 * Rebuild table 6 APD DAC lookup. The two temperature slopes are
	 * signed 32-bit parameters at offsets 0x1f and 0x23. The vendor uses
	 * a breakpoint at table index 13 (the 0x1a byte boundary).
	 */
	for (i = 0; i < 32; i++) {
		slope = (s32)get_unaligned_be32(params + (i < 13 ? 0x1f : 0x23));
		level = (s64)get_unaligned_be16(params + 0x1d) +
			(s64)(i - 13) * slope * 5 +
			(s16)get_unaligned_be16(params + 0x49);

		/* Bound intermediate arithmetic before applying fixed-point gain. */
		if (level < -100000 || level > 100000)
			return -ERANGE;
		dac = div_s64(level * 0x1ff * apd_current, 0x4ed);
		dac = div_s64(dac * 1000, denominator);
		dac = div_s64(dac, 100);
		dac = clamp_t(s64, dac, 0, 0x1ff);

		put_unaligned_be16((u16)(dac << 7),
				config + GN25L98_HWCONFIG_TABLE6 + i * 2);
	}

	return 0;
}

/*
 * A BOSA record contains board offsets, not complete Semtech tables. An
 * unambiguous packed image can carry the 128-byte record followed by the
 * 640-byte base image in the same NVMEM cell. Longer vendor containers need
 * an explicit byte offset; never infer the image position from size alone.
 */
static int gn25l98_validate_base_hwconfig(const u8 *data, size_t size)
{
	if (size < GN25L98_HWCONFIG_SIZE ||
	    get_unaligned_be16(data) == 0x55aa ||
	    !memchr_inv(data + GN25L98_HWCONFIG_TABLE6, 0x00, 0x40) ||
	    !memchr_inv(data + GN25L98_HWCONFIG_TABLE6, 0xff, 0x40) ||
	    !memchr_inv(data + GN25L98_HWCONFIG_TABLE5, 0x00, 0x80) ||
	    !memchr_inv(data + GN25L98_HWCONFIG_TABLE4, 0x00, 0x80))
		return -EINVAL;

	return 0;
}

/*
 * Get the tables to which the board record applies, from the same NVMEM cell or
 * from a firmware file.
 */
static int gn25l98_load_base_hwconfig(struct gn25l95_priv *priv,
				     const u8 *calibration,
				     size_t calibration_size, u8 **config)
{
	const struct firmware *fw;
	const char *fw_name;
	u32 offset = GN25L98_BOSA_RECORD_SIZE;
	bool embedded = false;
	int ret;

	if (device_property_present(priv->dev, "semtech,hwconfig-offset")) {
		ret = device_property_read_u32(priv->dev,
					       "semtech,hwconfig-offset", &offset);
		if (ret)
			return dev_err_probe(priv->dev, ret,
					     "invalid GN25L98 hwconfig offset\n");
		embedded = true;
	} else if (calibration_size == GN25L98_BOSA_RECORD_SIZE +
					GN25L98_HWCONFIG_SIZE) {
		/* This exact length identifies the simple record + image format. */
		embedded = true;
	}

	if (embedded) {
		if (offset < GN25L98_BOSA_RECORD_SIZE ||
		    offset > calibration_size ||
		    calibration_size - offset < GN25L98_HWCONFIG_SIZE)
			return dev_err_probe(priv->dev, -EINVAL,
					     "GN25L98 hwconfig exceeds calibration NVMEM bounds\n");

		ret = gn25l98_validate_base_hwconfig(calibration + offset,
							calibration_size - offset);
		if (ret)
			return dev_err_probe(priv->dev, ret,
					     "invalid GN25L98 hwconfig inside calibration NVMEM\n");

		*config = kmemdup(calibration + offset, GN25L98_HWCONFIG_SIZE,
				   GFP_KERNEL);
		if (!*config)
			return -ENOMEM;

		dev_info(priv->dev,
			 "GN25L98 base hwconfig loaded from calibration NVMEM at offset 0x%x\n",
			 offset);
		return 0;
	}

	/* The 128-byte record alone cannot reconstruct missing register tables. */
	ret = device_property_read_string(priv->dev,
					  "semtech,base-firmware-name", &fw_name);
	if (ret)
		return dev_err_probe(priv->dev, -ENODATA,
				     "Nokia BOSA parameters require packed hwconfig or external base firmware\n");

	ret = request_firmware_direct(&fw, fw_name, priv->dev);
	if (ret)
		return dev_err_probe(priv->dev, ret,
				     "GN25L98 base firmware '%s' not found\n", fw_name);

	ret = gn25l98_validate_base_hwconfig(fw->data, fw->size);
	if (ret) {
		dev_err(priv->dev, "invalid GN25L98 base firmware '%s'\n",
			fw_name);
		goto out_release;
	}

	*config = kmemdup(fw->data, GN25L98_HWCONFIG_SIZE, GFP_KERNEL);
	ret = *config ? 0 : -ENOMEM;

out_release:
	release_firmware(fw);
	return ret;
}

/* The image starts with the SFF-8472 A0h page and its CC_EXT checksum */
static bool gn25l95_sff_image_valid(const u8 *data)
{
	u8 sum = 0;
	int i;

	for (i = GN25L95_SFF_EXT_ID; i < GN25L95_SFF_CC_EXT; i++)
		sum += data[i];

	return sum == data[GN25L95_SFF_CC_EXT] &&
	       memchr_inv(data, 0x00, GN25L95_SFF_SIZE);
}

/*
 * Program the calibration of the board, from the NVMEM cell "calibration" or,
 * without one, from a firmware file.
 *
 * The tables set the current of the laser, so a wrong size, a bad checksum or
 * an empty table is an error, and the driver does not probe.
 */
static int gn25l95_load_hwconfig(struct gn25l95_priv *priv)
{
	const struct firmware *fw = NULL;
	struct nvmem_cell *cell;
	u8 *nvmem = NULL, *prepared = NULL;
	const u8 *data = NULL;
	const char *source = NULL;
	size_t expected_size, size;
	int ret;

	if (priv->sff_image)
		expected_size = GN25L95_SFF_SIZE;
	else
		expected_size = priv->data->variant == GN25L9X_VARIANT_98 ?
			GN25L98_HWCONFIG_SIZE : GN25L95_HWCONFIG_SIZE;

	/* Use NVMEM when available, including non-DT NVMEM lookups. */
	cell = nvmem_cell_get(priv->dev, "calibration");
	if (IS_ERR(cell)) {
		ret = PTR_ERR(cell);
		/* No calibration cell: use the firmware image instead. */
		if (ret != -ENOENT && ret != -ENODEV && ret != -EOPNOTSUPP)
			return dev_err_probe(priv->dev, ret,
					     "failed to get calibration NVMEM cell\n");
	} else {
		nvmem = nvmem_cell_read(cell, &size);
		nvmem_cell_put(cell);
		if (IS_ERR(nvmem))
			return dev_err_probe(priv->dev, PTR_ERR(nvmem),
					     "failed to read calibration NVMEM cell\n");

		data = nvmem;
		source = "NVMEM";

		/* Nokia BOSA parameters occupy the first 128 bytes. */
		if (priv->data->variant == GN25L9X_VARIANT_98 &&
		    size >= GN25L98_BOSA_RECORD_SIZE &&
		    get_unaligned_be16(data) == 0x55aa) {
			ret = gn25l98_load_base_hwconfig(priv, data, size,
							  &prepared);
			if (ret)
				goto out_release;
			ret = gn25l98_prepare_bosa(data, size, prepared,
						     expected_size);
			if (ret) {
				dev_err(priv->dev,
					"invalid Nokia BOSA record in NVMEM: %d\n", ret);
				goto out_release;
			}
			data = prepared;
			size = expected_size;
			source = "NVMEM BOSA + base hwconfig";
		}
	}

	if (!data) {
		ret = request_firmware_direct(&fw, priv->fw_name, priv->dev);
		if (ret)
			return dev_err_probe(priv->dev, ret,
					     "calibration '%s' not found\n", priv->fw_name);
		data = fw->data;
		size = fw->size;
		source = priv->fw_name;
	}

	if (size < expected_size || (priv->sff_image && size != expected_size)) {
		dev_err(priv->dev,
			"BOSA calibration from %s has size %zu (need %zu)\n",
			source, size, expected_size);
		ret = -EINVAL;
		goto out_release;
	}

	if (priv->sff_image && !gn25l95_sff_image_valid(data)) {
		dev_err(priv->dev, "BOSA calibration from %s is damaged\n",
			source);
		ret = -EINVAL;
		goto out_release;
	}

	if (get_unaligned_be16(data) == 0x55aa) {
		dev_err(priv->dev,
			"BOSA manufacturing record cannot be programmed directly\n");
		ret = -EINVAL;
		goto out_release;
	}

	if (priv->data->variant == GN25L9X_VARIANT_98 &&
	    (!memchr_inv(data + GN25L98_HWCONFIG_TABLE6, 0x00, 0x40) ||
	     !memchr_inv(data + GN25L98_HWCONFIG_TABLE6, 0xff, 0x40))) {
		dev_err(priv->dev, "GN25L98 APD LUT from %s is empty\n", source);
		ret = -EINVAL;
		goto out_release;
	}

	dev_info(priv->dev, "programming BOSA calibration from %s\n", source);
	if (priv->sff_image) {
		ret = gn25l95_program_sff_image(priv, data);
	} else if (priv->data->variant == GN25L9X_VARIANT_98) {
		ret = gn25l98_program_hwconfig(priv, data, size);
		if (!ret)
			ret = gn25l98_verify_hwconfig(priv, data);
	} else {
		ret = gn25l95_program_hwconfig(priv, data, size);
		if (!ret)
			ret = gn25l95_verify_hwconfig(priv, data);
	}
	if (!ret) {
		priv->calibrated = true;
		priv->cal_source = source;
	}

out_release:
	kfree(prepared);
	kfree(nvmem);
	if (fw)
		release_firmware(fw);
	return ret;
}

/* Read the identification page, which is at an address of its own. */
static int gn25l95_read_a0(struct gn25l95_priv *priv, u8 reg, u8 *buf,
			   size_t len)
{
	struct i2c_adapter *adap = priv->client->adapter;
	struct i2c_msg msgs[2] = {
		{
			.addr = GN25L95_I2C_A0_ADDR,
			.len = 1,
			.buf = &reg,
		}, {
			.addr = GN25L95_I2C_A0_ADDR,
			.flags = I2C_M_RD,
			.len = len,
			.buf = buf,
		},
	};
	int ret;

	ret = i2c_transfer(adap, msgs, ARRAY_SIZE(msgs));
	if (ret < 0)
		return ret;

	return ret == ARRAY_SIZE(msgs) ? 0 : -EIO;
}

/* Translate the alarm flags of the chip to those of the BoB core. */
static void gn25l95_decode_alarms(struct gn25l95_priv *priv, u8 alarm1,
				  u8 alarm2)
{
	u32 alarm = 0;

	if (alarm1 & GN25L95_ALARM_TEMP_HIGH)
		alarm |= BOB_ALARM_TEMP_HIGH;
	if (alarm1 & GN25L95_ALARM_TEMP_LOW)
		alarm |= BOB_ALARM_TEMP_LOW;
	if (alarm1 & GN25L95_ALARM_VCC_HIGH)
		alarm |= BOB_ALARM_VOLTAGE_HIGH;
	if (alarm1 & GN25L95_ALARM_VCC_LOW)
		alarm |= BOB_ALARM_VOLTAGE_LOW;
	if (alarm1 & GN25L95_ALARM_TX_BIAS_HIGH)
		alarm |= BOB_ALARM_TX_BIAS_HIGH;
	if (alarm1 & GN25L95_ALARM_TX_BIAS_LOW)
		alarm |= BOB_ALARM_TX_BIAS_LOW;
	if (alarm1 & GN25L95_ALARM_TX_POWER_HIGH)
		alarm |= BOB_ALARM_TX_POWER_HIGH;
	if (alarm1 & GN25L95_ALARM_TX_POWER_LOW)
		alarm |= BOB_ALARM_TX_POWER_LOW;
	if (alarm2 & GN25L95_ALARM_RX_POWER_HIGH)
		alarm |= BOB_ALARM_RX_POWER_HIGH;
	if (alarm2 & GN25L95_ALARM_RX_POWER_LOW)
		alarm |= BOB_ALARM_RX_POWER_LOW;

	priv->alarm = alarm;
}

/*
 * Read all measurements and alarms at once, so that they belong together. The
 * caller holds priv->lock.
 */
static int gn25l95_refresh_all(struct gn25l95_priv *priv)
{
	unsigned int status;
	u8 ddmi[10], alarms[2];
	int ret;

	ret = regmap_read(priv->regmap, GN25L95_STATUS_CTRL, &status);
	if (ret)
		return ret;
	if (status & GN25L95_STATUS_DATA_READY_BAR)
		return -EAGAIN;

	ret = regmap_bulk_read(priv->regmap, GN25L95_DDMI_TEMP,
			       ddmi, sizeof(ddmi));
	if (ret)
		return ret;

	priv->ddmi_temperature = get_unaligned_be16(&ddmi[0]);
	priv->ddmi_voltage = get_unaligned_be16(&ddmi[2]);
	priv->ddmi_current = get_unaligned_be16(&ddmi[4]);
	priv->ddmi_tx_power = get_unaligned_be16(&ddmi[6]);
	priv->ddmi_rx_power = get_unaligned_be16(&ddmi[8]);

	ret = regmap_bulk_read(priv->regmap, GN25L95_ALARM_FLAGS_1,
			       alarms, sizeof(alarms));
	if (!ret)
		gn25l95_decode_alarms(priv, alarms[0], alarms[1]);

	return 0;
}

/*
 * Convert the measurements from the units of SFF-8472: 1/256 degree, 100 uV, 2
 * uA and 0.1 uW.
 */
static int gn25l95_bob_get_telemetry(struct bob_device *bob,
				     struct bob_telemetry *telemetry)
{
	struct gn25l95_priv *priv = bob_get_drvdata(bob);
	int ret;

	mutex_lock(&priv->lock);
	ret = gn25l95_refresh_all(priv);
	if (!ret) {
		telemetry->temp_mc =
			(s16)priv->ddmi_temperature * 1000 / 256;
		telemetry->voltage_uv = priv->ddmi_voltage * 100U;
		telemetry->bias_ua = priv->ddmi_current * 2U;
		telemetry->tx_power_nw = priv->ddmi_tx_power * 100U;
		telemetry->rx_power_nw = priv->ddmi_rx_power * 100U;
		telemetry->valid = BOB_TELEM_F_TEMP |
				   BOB_TELEM_F_VOLTAGE |
				   BOB_TELEM_F_BIAS |
				   BOB_TELEM_F_TX_POWER |
				   BOB_TELEM_F_RX_POWER;
		/* An SFF-8472 image does not set the alarm limits of the chip */
		if (!priv->sff_image) {
			telemetry->alarms = priv->alarm;
			telemetry->valid |= BOB_TELEM_F_ALARMS;
		}
	}
	mutex_unlock(&priv->lock);

	return ret;
}

/* Undo the inverted polarity of the loss of signal. */
static unsigned int gn25l95_normalize_status(struct gn25l95_priv *priv,
					     unsigned int status)
{
	if (priv->rx_los_inverted)
		status ^= GN25L95_STATUS_RX_LOS;

	return status;
}

static int gn25l95_bob_get_state(struct bob_device *bob,
				 struct bob_state *state)
{
	struct gn25l95_priv *priv = bob_get_drvdata(bob);
	unsigned int status;
	int ret;

	mutex_lock(&priv->lock);
	ret = regmap_read(priv->regmap, GN25L95_STATUS_CTRL, &status);
	mutex_unlock(&priv->lock);
	if (ret)
		return ret;

	status = gn25l95_normalize_status(priv, status);

	state->present = true;
	state->ready = !(status & GN25L95_STATUS_DATA_READY_BAR);
	state->calibrated = priv->calibrated || priv->eeprom_present;
	state->rx_los = !!(status & GN25L95_STATUS_RX_LOS);
	state->tx_fault = !!(status & GN25L95_STATUS_TX_FAULT);
	state->rogue_onu = !!(status & GN25L95_STATUS_ROGUE_ONU);
	state->tx_enabled = !(status & (GN25L95_STATUS_TX_DISABLE |
				       GN25L95_STATUS_SOFT_TX_DISABLE));
	state->valid = BOB_STATE_F_PRESENT |
		       BOB_STATE_F_READY |
		       BOB_STATE_F_CALIBRATED |
		       BOB_STATE_F_RX_LOS |
		       BOB_STATE_F_TX_FAULT |
		       BOB_STATE_F_ROGUE_ONU |
		       BOB_STATE_F_TX_ENABLED;

	return 0;
}

/*
 * Clear a latched transmitter fault with a pulse of the soft TX disable, and
 * leave the transmitter enabled. The caller holds priv->lock.
 */
static int gn25l95_tx_rearm_locked(struct gn25l95_priv *priv)
{
	unsigned int status;
	int ret;

	ret = regmap_read(priv->regmap, GN25L95_STATUS_CTRL, &status);
	if (ret)
		return ret;

	if (status & GN25L95_STATUS_DATA_READY_BAR) {
		dev_warn_ratelimited(priv->dev,
				     "optical frontend is not configured/DDMI-ready\n");
		return -EAGAIN;
	}

	status = gn25l95_normalize_status(priv, status);
	if ((status & GN25L95_STATUS_TX_FAULT) &&
	    !(status & GN25L95_STATUS_SOFT_TX_DISABLE)) {
		ret = regmap_update_bits(priv->regmap, GN25L95_STATUS_CTRL,
				 GN25L95_STATUS_SOFT_TX_DISABLE,
				 GN25L95_STATUS_SOFT_TX_DISABLE);
		if (ret)
			return ret;
		msleep(GN25L95_SOFT_TX_DELAY_MS);
	}

	ret = regmap_update_bits(priv->regmap, GN25L95_STATUS_CTRL,
				 GN25L95_STATUS_SOFT_TX_DISABLE, 0);
	if (ret)
		return ret;

	msleep(GN25L95_SOFT_TX_DELAY_MS);
	return 0;
}

static int gn25l95_bob_tx_rearm(struct bob_device *bob)
{
	struct gn25l95_priv *priv = bob_get_drvdata(bob);
	int ret;

	mutex_lock(&priv->lock);
	ret = gn25l95_tx_rearm_locked(priv);
	mutex_unlock(&priv->lock);

	return ret;
}

/*
 * Switch the transmitter by a register. Restore the selected table afterwards.
 * The caller holds priv->lock.
 */
static int gn25l98_tx_enable_locked(struct gn25l95_priv *priv, bool enable)
{
	unsigned int old_table;
	int ret;

	ret = regmap_read(priv->regmap, GN25L95_TABLE_SELECT, &old_table);
	if (ret)
		return ret;

	ret = gn25l98_select_table(priv, GN25L95_TABLE_2);
	if (ret)
		return ret;

	ret = regmap_update_bits(priv->regmap,
				 GN25L98_TABLE2_TX_CTRL,
				 GN25L98_TX_OPEN,
				 enable ? GN25L98_TX_OPEN : 0);

	gn25l98_select_table(priv, old_table);

	return ret;
}

/*
 * Switch the laser, by the GPIO if the board has one. The GN25L98 has a
 * register for it, too.
 */
static int gn25l95_bob_tx_enable(struct bob_device *bob, bool enable)
{
	struct gn25l95_priv *priv = bob_get_drvdata(bob);
	int ret = 0;

	mutex_lock(&priv->lock);

	if (priv->tx_disable)
		gpiod_set_value_cansleep(priv->tx_disable, !enable);

	if (priv->data->variant == GN25L9X_VARIANT_98)
		ret = gn25l98_tx_enable_locked(priv, enable);

	mutex_unlock(&priv->lock);

	return ret;
}

static const struct bob_ops gn25l95_bob_ops = {
	.get_telemetry = gn25l95_bob_get_telemetry,
	.get_state = gn25l95_bob_get_state,
	.tx_enable = gn25l95_bob_tx_enable,
	.tx_rearm = gn25l95_bob_tx_rearm,
};

static int gn25l95_diag_show(struct seq_file *s, void *unused)
{
	struct gn25l95_priv *priv = s->private;
	unsigned int status = 0;
	u8 a0_id = 0;

	mutex_lock(&priv->lock);
	regmap_read(priv->regmap, GN25L95_STATUS_CTRL, &status);
	if (priv->native_a0)
		gn25l95_read_a0(priv, 0, &a0_id, 1);

	seq_printf(s, "chip:        %s\n", priv->data->bob.part_number);
	seq_printf(s, "native A0:   %s\n", priv->native_a0 ? "yes" : "no");
	seq_printf(s, "ext EEPROM:  %s\n",
		   priv->eeprom_present ? "yes" : "no");
	seq_printf(s, "calibrated:  %s\n", priv->calibrated ? "yes" : "no");
	if (priv->cal_source)
		seq_printf(s, "cal source:  %s\n", priv->cal_source);
	if (priv->native_a0)
		seq_printf(s, "A0 id:       0x%02x\n", a0_id);
	seq_printf(s, "status:      0x%02x\n", status & 0xff);
	status = gn25l95_normalize_status(priv, status);
	seq_printf(s, "tx_disable:  %u\n",
		   !!(status & GN25L95_STATUS_TX_DISABLE));
	seq_printf(s, "soft_tx_dis: %u\n",
		   !!(status & GN25L95_STATUS_SOFT_TX_DISABLE));
	seq_printf(s, "tx_fault:    %u\n",
		   !!(status & GN25L95_STATUS_TX_FAULT));
	seq_printf(s, "rx_los:      %u\n",
		   !!(status & GN25L95_STATUS_RX_LOS));
	seq_printf(s, "rx_los_inv:  %u\n", priv->rx_los_inverted);
	seq_printf(s, "rogue_onu:   %u\n",
		   !!(status & GN25L95_STATUS_ROGUE_ONU));
	seq_printf(s, "data_ready:  %u\n",
		   !(status & GN25L95_STATUS_DATA_READY_BAR));
	mutex_unlock(&priv->lock);

	return 0;
}
DEFINE_SHOW_ATTRIBUTE(gn25l95_diag);

static ssize_t gn25l95_tx_rearm_write(struct file *file,
				      const char __user *buf, size_t count,
				      loff_t *ppos)
{
	struct gn25l95_priv *priv = file->private_data;
	bool rearm;
	int ret;

	ret = kstrtobool_from_user(buf, count, &rearm);
	if (ret)
		return ret;
	if (!rearm)
		return -EINVAL;

	ret = bob_tx_rearm(priv->bob);
	return ret ? ret : count;
}

static const struct file_operations gn25l95_tx_rearm_fops = {
	.owner = THIS_MODULE,
	.open = simple_open,
	.write = gn25l95_tx_rearm_write,
	.llseek = noop_llseek,
};

static void gn25l95_debugfs_init(struct gn25l95_priv *priv)
{
	priv->debugfs = debugfs_create_dir(dev_name(priv->dev), NULL);
	debugfs_create_file("diag", 0444, priv->debugfs, priv,
			    &gn25l95_diag_fops);
	if (priv->data->bob.capabilities & BOB_CAP_TX_REARM)
		debugfs_create_file("tx_rearm", 0200, priv->debugfs, priv,
				    &gn25l95_tx_rearm_fops);
}

/* Wait until the chip answers on the bus. */
static int
gn25l95_wait_accessible(struct gn25l95_priv *priv, unsigned int *status)
{
	unsigned long deadline = jiffies +
		msecs_to_jiffies(GN25L95_READY_TIMEOUT_MS);
	int ret = -ETIMEDOUT;

	do {
		ret = regmap_read(priv->regmap, GN25L95_STATUS_CTRL, status);
		if (!ret)
			return 0;

		msleep(GN25L95_READY_POLL_MS);
	} while (time_before(jiffies, deadline));

	return ret;
}

/* Read the measurements once a second. */
static void gn25l95_tick_work(struct work_struct *work)
{
	struct gn25l95_priv *priv =
		container_of(to_delayed_work(work), struct gn25l95_priv, tick_work);

	mutex_lock(&priv->lock);
	if (!gn25l95_refresh_all(priv)) {
		mutex_unlock(&priv->lock);
		bob_invalidate_telemetry(priv->bob);
	} else {
		mutex_unlock(&priv->lock);
	}

	schedule_delayed_work(&priv->tick_work, HZ);
}

/*
 * The transmitter stays disabled by the GPIO during all of this, until the PON
 * core asks for it.
 */
static int gn25l95_probe(struct i2c_client *client)
{
	struct device *dev = &client->dev;
	struct gn25l95_priv *priv;
	const char *part_number;
	u8 a0_id, status0;
	unsigned int status;
	bool load_hwconfig;
	int ret;

	if (!i2c_check_functionality(client->adapter, I2C_FUNC_I2C) &&
	    !i2c_check_functionality(client->adapter, I2C_FUNC_SMBUS_BYTE_DATA))
		return -EOPNOTSUPP;

	priv = devm_kzalloc(dev, sizeof(*priv), GFP_KERNEL);
	if (!priv)
		return -ENOMEM;

	priv->client = client;
	priv->dev = dev;
	priv->data = i2c_get_match_data(client);
	if (!priv->data)
		priv->data = &gn25l95_data;
	part_number = priv->data->bob.part_number;

	/* Keep the laser off until the PON MAC driver asks for it */
	priv->tx_disable = devm_gpiod_get_optional(dev, "tx-disable",
						   GPIOD_OUT_HIGH);
	if (IS_ERR(priv->tx_disable))
		return dev_err_probe(dev, PTR_ERR(priv->tx_disable),
				     "failed to get the TX disable GPIO\n");

	mutex_init(&priv->lock);
	INIT_DELAYED_WORK(&priv->tick_work, gn25l95_tick_work);
	i2c_set_clientdata(client, priv);

	if (client->addr != priv->data->default_i2c_addr)
		dev_info(dev, "using non-default A2 address 0x%02x\n",
			 client->addr);

	priv->regmap = devm_regmap_init_i2c(client, &gn25l95_regmap_config);
	if (IS_ERR(priv->regmap))
		return dev_err_probe(dev, PTR_ERR(priv->regmap),
				     "failed to create register map\n");

	ret = gn25l95_wait_accessible(priv, &status);
	if (ret)
		return dev_err_probe(dev, ret,
				     "%s A2 interface did not respond\n",
				     part_number);

	ret = device_property_read_string(dev, "firmware-name", &priv->fw_name);
	if (ret)
		priv->fw_name = priv->data->default_fw_name;

	priv->sff_image = priv->data->variant == GN25L9X_VARIANT_95 &&
			  device_property_read_bool(dev, "semtech,sff-image");
	if (priv->sff_image) {
		priv->a0 = devm_i2c_new_dummy_device(dev, client->adapter,
						     GN25L95_I2C_A0_ADDR);
		if (IS_ERR(priv->a0))
			return dev_err_probe(dev, PTR_ERR(priv->a0),
					     "A0 address is not free\n");

		ret = gn25l95_load_hwconfig(priv);
		if (ret)
			return dev_err_probe(dev, ret,
					     "failed to load the calibration\n");
		goto register_frontend;
	}

	if (priv->data->variant == GN25L9X_VARIANT_95) {
		ret = gn25l95_soft_reset(priv);
		if (ret)
			return dev_err_probe(dev, ret,
					     "%s soft reset failed\n",
					     part_number);

		ret = gn25l95_wait_accessible(priv, &status);
		if (ret)
			return dev_err_probe(dev, ret,
					     "%s did not return after soft reset\n",
					     part_number);
	}

	ret = gn25l95_read_eeprom_status(priv, &status0);
	if (ret)
		return dev_err_probe(dev, ret,
				     "failed to read EEPROM status\n");

	priv->eeprom_present = !!(status0 & GN25L95_STATUS0_EEPROM_PRESENT);
	dev_info(dev,
		 "%s %s external EEPROM (STATUS_0=0x%02x, DDMI_READY=%u)\n",
		 part_number,
		 priv->eeprom_present ? "has" : "has no", status0,
		 !!(status0 & GN25L95_STATUS0_DDMI_READY));

	/* The reference GN25L98 driver always applies its BOSA table image. */
	load_hwconfig = !priv->eeprom_present ||
		priv->data->variant == GN25L9X_VARIANT_98;
	if (load_hwconfig) {
		ret = gn25l95_load_hwconfig(priv);
		if (ret)
			return dev_err_probe(dev, ret, "error on loading hwconfig error code %d",
					     ret);
		dev_info(dev, "board BOSA calibration programmed\n");
	}

	ret = gn25l95_read_los_polarity(priv);
	if (ret)
		return dev_err_probe(dev, ret, "failed to read RX LOS polarity\n");

	priv->native_a0 = !gn25l95_read_a0(priv, 0, &a0_id, 1);
	if (priv->native_a0)
		dev_info(dev, "native SFF A0/A2 interface detected (A0 id 0x%02x)\n",
			 a0_id);
	else
		dev_info(dev, "A2-only interface detected; host-calibrated mode\n");

register_frontend:
	ret = regmap_read(priv->regmap, GN25L95_STATUS_CTRL, &status);
	if (ret)
		return dev_err_probe(dev, ret, "failed to read frontend status\n");

	if (status & GN25L95_STATUS_DATA_READY_BAR) {
		dev_warn(dev,
			 "DDMI data is not ready; keeping transmitter disabled until configured\n");
	} else {
		mutex_lock(&priv->lock);
		ret = gn25l95_refresh_all(priv);
		mutex_unlock(&priv->lock);
		if (ret)
			return dev_err_probe(dev, ret, "failed to read DDMI data\n");
	}

	priv->bob = devm_bob_register(dev, &priv->data->bob, &gn25l95_bob_ops,
				      priv);
	if (IS_ERR(priv->bob))
		return dev_err_probe(dev, PTR_ERR(priv->bob),
				     "failed to register BoB device\n");


	gn25l95_debugfs_init(priv);
	schedule_delayed_work(&priv->tick_work, HZ);

	dev_info(dev,
		 "%s optical frontend ready at A2 address 0x%02x\n",
		 part_number, client->addr);
	return 0;
}

/* Turn the laser off first. Nobody could do so later. */
static void gn25l95_remove(struct i2c_client *client)
{
	struct gn25l95_priv *priv = i2c_get_clientdata(client);

	if (priv->tx_disable)
		gpiod_set_value_cansleep(priv->tx_disable, 1);
	cancel_delayed_work_sync(&priv->tick_work);
	debugfs_remove_recursive(priv->debugfs);
}

/* The PON MAC may stop at any time from now on, so leave the laser off. */
static void gn25l95_shutdown(struct i2c_client *client)
{
	struct gn25l95_priv *priv = i2c_get_clientdata(client);

	if (priv && priv->tx_disable)
		gpiod_set_value_cansleep(priv->tx_disable, 1);
}

static const struct of_device_id gn25l95_of_match[] = {
	{ .compatible = "semtech,gn25l95", .data = &gn25l95_data },
	{ .compatible = "semtech,gn25l98", .data = &gn25l98_data },
	{ }
};
MODULE_DEVICE_TABLE(of, gn25l95_of_match);

static const struct i2c_device_id gn25l95_i2c_ids[] = {
	{ "gn25l95", (kernel_ulong_t)&gn25l95_data },
	{ "gn25l98", (kernel_ulong_t)&gn25l98_data },
	{ }
};
MODULE_DEVICE_TABLE(i2c, gn25l95_i2c_ids);

static struct i2c_driver gn25l95_i2c_driver = {
	.driver = {
		.name = "gn25l95",
		.of_match_table = gn25l95_of_match,
	},
	.probe = gn25l95_probe,
	.remove = gn25l95_remove,
	.shutdown = gn25l95_shutdown,
	.id_table = gn25l95_i2c_ids,
};
module_i2c_driver(gn25l95_i2c_driver);

MODULE_FIRMWARE(GN25L95_DEFAULT_FW_NAME);
MODULE_FIRMWARE(GN25L98_DEFAULT_FW_NAME);
MODULE_DESCRIPTION("Semtech GN25L9x xPON optical frontend driver");
MODULE_LICENSE("GPL");
