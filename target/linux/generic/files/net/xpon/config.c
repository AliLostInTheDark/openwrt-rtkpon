// SPDX-License-Identifier: GPL-2.0-only
/*
 * ONU identity, from the device tree, NVMEM or user space.
 */

#include <linux/ctype.h>
#include <linux/etherdevice.h>
#include <linux/netdevice.h>
#include <linux/nvmem-consumer.h>
#include <linux/of.h>
#include <linux/of_net.h>
#include <linux/property.h>
#include <linux/random.h>
#include <linux/string.h>

#include "internal.h"

/*
 * Start with a random serial number. The activation waits for a real one,
 * because an OLT can ban one that it does not know.
 */
static void xpon_default_identity(struct xpon_config *cfg)
{
	u32 rnd;

	memset(&cfg->id, 0, sizeof(cfg->id));
	memcpy(cfg->id.vendor_id, "OWRT", 4);
	memcpy(cfg->id.serial_number, "OWRT", 4);
	get_random_bytes(&rnd, sizeof(rnd));
	cfg->id.serial_number[4] = (rnd >> 24) & 0xff;
	cfg->id.serial_number[5] = (rnd >> 16) & 0xff;
	cfg->id.serial_number[6] = (rnd >> 8) & 0xff;
	cfg->id.serial_number[7] = rnd & 0xff;
	strscpy(cfg->id.equipment_id, "XPON-ONU", sizeof(cfg->id.equipment_id));
	strscpy(cfg->id.hw_version, "1.0", sizeof(cfg->id.hw_version));
	strscpy(cfg->id.sw_version[0], "1.0.0", sizeof(cfg->id.sw_version[0]));
	strscpy(cfg->id.sw_version[1], "1.0.0", sizeof(cfg->id.sw_version[1]));
	cfg->id.valid = XPON_ID_F_SN | XPON_ID_F_VENDOR | XPON_ID_F_EQUIP_ID |
			XPON_ID_F_HW_VER | XPON_ID_F_SW_VER_0 | XPON_ID_F_SW_VER_1;

	cfg->sn_src = XPON_CFG_SRC_DEFAULT;
	cfg->vendor_src = XPON_CFG_SRC_DEFAULT;
	cfg->passwd_src = XPON_CFG_SRC_DEFAULT;
	cfg->reg_id_src = XPON_CFG_SRC_DEFAULT;
	cfg->equip_src = XPON_CFG_SRC_DEFAULT;
	cfg->hw_ver_src = XPON_CFG_SRC_DEFAULT;
	cfg->sw_ver_src[0] = XPON_CFG_SRC_DEFAULT;
	cfg->sw_ver_src[1] = XPON_CFG_SRC_DEFAULT;
	WRITE_ONCE(cfg->dying_gasp, true);
	WRITE_ONCE(cfg->transmit, true);
}

/*
 * Accept the usual ways to write a serial number: 8 raw bytes, the vendor ID
 * with 8 hexadecimal digits as on the label, or 16 hexadecimal digits.
 */
static bool xpon_parse_sn_ascii(const char *s, size_t len, u8 out[XPON_SN_LEN])
{
	if (len == 8) {
		memcpy(out, s, 8);
		return true;
	}
	if (len == 12 && isalnum(s[0]) && isalnum(s[1]) &&
	    isalnum(s[2]) && isalnum(s[3])) {
		memcpy(out, s, 4);
		return hex2bin(out + 4, s + 4, 4) == 0;
	}
	if (len == 16)
		return hex2bin(out, s, 8) == 0;
	return false;
}

void xpon_config_init(struct xpon_device *xpon)
{
	mutex_init(&xpon->cfg_lock);
	xpon_default_identity(&xpon->cfg);
}

/*
 * Make a serial number of the vendor ID and the last four bytes of the MAC
 * address.
 */
static bool xpon_derive_serial_from_mac_locked(struct xpon_device *xpon,
					       const u8 *mac)
{
	if (!mac || !is_valid_ether_addr(mac))
		return false;

	memcpy(xpon->cfg.id.serial_number, xpon->cfg.id.vendor_id,
	       XPON_VENDOR_ID_LEN);
	memcpy(xpon->cfg.id.serial_number + XPON_VENDOR_ID_LEN, mac + 2, 4);
	xpon->cfg.id.valid |= XPON_ID_F_SN | XPON_ID_F_VENDOR;
	xpon->cfg.sn_src = XPON_CFG_SRC_DT;
	dev_info(xpon->parent, "pon%u: derived GPON serial %8phN from MAC %pM\n",
		 xpon->id, xpon->cfg.id.serial_number, mac);
	return true;
}

/*
 * Read the identity from the device tree and NVMEM. A serial number in the
 * device tree replaces that of NVMEM, and user space replaces both later.
 */
void xpon_config_load_fw(struct xpon_device *xpon)
{
	struct fwnode_handle *fwnode = xpon_fwnode(xpon);
	struct device_node *np = to_of_node(fwnode);
	struct nvmem_cell *cell = ERR_PTR(-ENOENT);
	const char *str;
	u8 mac[ETH_ALEN];

	if (!fwnode)
		return;

	mutex_lock(&xpon->cfg_lock);

	/* Vendor ID from DT (e.g., omci-vendor-id = "TPLG") */
	if (!fwnode_property_read_string(fwnode, "xpon-vendor-id", &str) ||
	    !fwnode_property_read_string(fwnode, "omci-vendor-id", &str)) {
		if (strlen(str) >= XPON_VENDOR_ID_LEN) {
			memcpy(xpon->cfg.id.vendor_id, str, XPON_VENDOR_ID_LEN);
			xpon->cfg.id.valid |= XPON_ID_F_VENDOR;
			xpon->cfg.vendor_src = XPON_CFG_SRC_DT;
		}
	}

	if (!fwnode_property_read_string(fwnode, "xpon-equipment-id", &str) ||
	    !fwnode_property_read_string(fwnode, "omci-equipment-id", &str)) {
		strscpy(xpon->cfg.id.equipment_id, str,
			sizeof(xpon->cfg.id.equipment_id));
		xpon->cfg.id.valid |= XPON_ID_F_EQUIP_ID;
		xpon->cfg.equip_src = XPON_CFG_SRC_DT;
	}

	if (!fwnode_property_read_string(fwnode, "xpon-hw-version", &str) ||
	    !fwnode_property_read_string(fwnode, "omci-hw-version", &str)) {
		strscpy(xpon->cfg.id.hw_version, str,
			sizeof(xpon->cfg.id.hw_version));
		xpon->cfg.id.valid |= XPON_ID_F_HW_VER;
		xpon->cfg.hw_ver_src = XPON_CFG_SRC_DT;
	}

	if (!fwnode_property_read_string(fwnode, "xpon-sw-version", &str) ||
	    !fwnode_property_read_string(fwnode, "omci-sw-version", &str)) {
		strscpy(xpon->cfg.id.sw_version[0], str,
			sizeof(xpon->cfg.id.sw_version[0]));
		strscpy(xpon->cfg.id.sw_version[1], str,
			sizeof(xpon->cfg.id.sw_version[1]));
		xpon->cfg.id.valid |= XPON_ID_F_SW_VER_0 | XPON_ID_F_SW_VER_1;
		xpon->cfg.sw_ver_src[0] = XPON_CFG_SRC_DT;
		xpon->cfg.sw_ver_src[1] = XPON_CFG_SRC_DT;
	}

	if (np) {
		cell = of_nvmem_cell_get(np, "gpon-serial");
		if (IS_ERR(cell))
			cell = of_nvmem_cell_get(np, "gpon-serial-number");
	}
	if (IS_ERR(cell) && xpon->parent) {
		cell = nvmem_cell_get(xpon->parent, "gpon-serial");
		if (IS_ERR(cell))
			cell = nvmem_cell_get(xpon->parent, "gpon-serial-number");
	}
	if (!IS_ERR(cell)) {
		size_t len;
		u8 *buf = nvmem_cell_read(cell, &len);

		nvmem_cell_put(cell);
		if (!IS_ERR(buf)) {
			if (xpon_parse_sn_ascii((const char *)buf, len,
						xpon->cfg.id.serial_number)) {
				memcpy(xpon->cfg.id.vendor_id,
				       xpon->cfg.id.serial_number, 4);
				xpon->cfg.sn_src = XPON_CFG_SRC_NVMEM;
				xpon->cfg.vendor_src = XPON_CFG_SRC_NVMEM;
			}
			kfree(buf);
		}
	}

	if (!fwnode_property_read_string(fwnode, "xpon-serial-number", &str) ||
	    !fwnode_property_read_string(fwnode, "gpon-serial-number", &str)) {
		if (xpon_parse_sn_ascii(str, strlen(str),
					xpon->cfg.id.serial_number)) {
			memcpy(xpon->cfg.id.vendor_id,
			       xpon->cfg.id.serial_number, 4);
			xpon->cfg.sn_src = XPON_CFG_SRC_DT;
			xpon->cfg.vendor_src = XPON_CFG_SRC_DT;
		}
	}

	if (xpon->cfg.sn_src == XPON_CFG_SRC_DEFAULT &&
	    fwnode_property_read_bool(fwnode, "xpon-serial-from-mac")) {
		if (np && !of_get_mac_address(np, mac))
			xpon_derive_serial_from_mac_locked(xpon, mac);
	}

	mutex_unlock(&xpon->cfg_lock);
}

/* The MAC address may be known only when the port has been registered. */
void xpon_config_refresh_from_netdev(struct xpon_device *xpon)
{
	struct fwnode_handle *fwnode = xpon_fwnode(xpon);
	struct net_device *ndev = xpon_device_netdev(xpon);
	struct xpon_identity id_copy;
	bool updated = false;

	if (!fwnode || !ndev)
		return;
	if (!fwnode_property_read_bool(fwnode, "xpon-serial-from-mac"))
		return;

	mutex_lock(&xpon->cfg_lock);
	if (xpon->cfg.sn_src == XPON_CFG_SRC_DEFAULT) {
		updated = xpon_derive_serial_from_mac_locked(xpon,
							     ndev->dev_addr);
		id_copy = xpon->cfg.id;
	}
	mutex_unlock(&xpon->cfg_lock);

	if (updated && xpon->ops->set_identity)
		xpon->ops->set_identity(xpon, &id_copy);
	if (updated)
		xpon_ploam_serial_set(xpon);
}

int xpon_config_get(struct xpon_device *xpon, u16 key, void *buf,
		    size_t *len, u8 *src)
{
	struct xpon_config *c = &xpon->cfg;
	size_t out_len = 0;
	u8 source = XPON_CFG_SRC_DEFAULT;
	u8 tmp_u8;
	const void *ptr = NULL;

	if (!xpon || !buf || !len)
		return -EINVAL;

	mutex_lock(&xpon->cfg_lock);
	switch (key) {
	case XPON_CFG_SERIAL_NUMBER:
		ptr = c->id.serial_number;
		out_len = XPON_SN_LEN;
		source = c->sn_src;
		break;
	case XPON_CFG_VENDOR_ID:
		ptr = c->id.vendor_id;
		out_len = XPON_VENDOR_ID_LEN;
		source = c->vendor_src;
		break;
	case XPON_CFG_PASSWORD:
		ptr = c->id.password;
		out_len = XPON_PASSWORD_LEN;
		source = c->passwd_src;
		break;
	case XPON_CFG_REG_ID:
		ptr = c->id.reg_id;
		out_len = XPON_REG_ID_LEN;
		source = c->reg_id_src;
		break;
	case XPON_CFG_LOID:
		ptr = c->id.loid;
		out_len = strlen(c->id.loid);
		source = c->loid_src;
		break;
	case XPON_CFG_LOID_PASSWORD:
		ptr = c->id.loid_password;
		out_len = strlen(c->id.loid_password);
		source = c->loid_pw_src;
		break;
	case XPON_CFG_EQUIPMENT_ID:
		ptr = c->id.equipment_id;
		out_len = strlen(c->id.equipment_id);
		source = c->equip_src;
		break;
	case XPON_CFG_HW_VERSION:
		ptr = c->id.hw_version;
		out_len = strlen(c->id.hw_version);
		source = c->hw_ver_src;
		break;
	case XPON_CFG_SW_VERSION_0:
		ptr = c->id.sw_version[0];
		out_len = strlen(c->id.sw_version[0]);
		source = c->sw_ver_src[0];
		break;
	case XPON_CFG_SW_VERSION_1:
		ptr = c->id.sw_version[1];
		out_len = strlen(c->id.sw_version[1]);
		source = c->sw_ver_src[1];
		break;
	case XPON_CFG_DYING_GASP:
		tmp_u8 = c->dying_gasp;
		ptr = &tmp_u8;
		out_len = 1;
		break;
	case XPON_CFG_TRANSMIT:
		tmp_u8 = c->transmit;
		ptr = &tmp_u8;
		out_len = 1;
		break;
	default:
		mutex_unlock(&xpon->cfg_lock);
		return -ENOENT;
	}

	if (*len < out_len) {
		*len = out_len;
		mutex_unlock(&xpon->cfg_lock);
		return -EMSGSIZE;
	}
	if (out_len && ptr)
		memcpy(buf, ptr, out_len);
	*len = out_len;
	if (src)
		*src = source;
	mutex_unlock(&xpon->cfg_lock);
	return 0;
}

int xpon_config_set(struct xpon_device *xpon, u16 key, const void *val,
		    size_t len, u8 src)
{
	struct xpon_config *c = &xpon->cfg;
	struct xpon_identity id_copy;
	bool notify_hw = false, restart = false;
	const u8 *b = val;
	int ret = 0;

	if (!xpon || (!val && len))
		return -EINVAL;

	mutex_lock(&xpon->cfg_lock);
	switch (key) {
	case XPON_CFG_SERIAL_NUMBER: {
		u8 sn[XPON_SN_LEN];

		if (!xpon_parse_sn_ascii(val, len, sn)) {
			ret = -EINVAL;
			break;
		}
		memcpy(c->id.serial_number, sn, XPON_SN_LEN);
		memcpy(c->id.vendor_id, sn, XPON_VENDOR_ID_LEN);
		c->id.valid |= XPON_ID_F_SN | XPON_ID_F_VENDOR;
		c->sn_src = src;
		c->vendor_src = src;
		notify_hw = true;
		break;
	}
	case XPON_CFG_VENDOR_ID:
		if (len != XPON_VENDOR_ID_LEN) {
			ret = -EINVAL;
			break;
		}
		memcpy(c->id.vendor_id, b, XPON_VENDOR_ID_LEN);
		c->id.valid |= XPON_ID_F_VENDOR;
		c->vendor_src = src;
		notify_hw = true;
		break;
	case XPON_CFG_PASSWORD:
		if (len > XPON_PASSWORD_LEN) {
			ret = -EINVAL;
			break;
		}
		memset(c->id.password, 0, sizeof(c->id.password));
		memcpy(c->id.password, b, len);
		c->id.valid |= XPON_ID_F_PASSWORD;
		c->passwd_src = src;
		notify_hw = true;
		break;
	case XPON_CFG_REG_ID:
		if (len > XPON_REG_ID_LEN) {
			ret = -EINVAL;
			break;
		}
		memset(c->id.reg_id, 0, sizeof(c->id.reg_id));
		memcpy(c->id.reg_id, b, len);
		c->id.valid |= XPON_ID_F_REG_ID;
		c->reg_id_src = src;
		notify_hw = true;
		break;
	case XPON_CFG_LOID:
		if (len > XPON_LOID_LEN) {
			ret = -EINVAL;
			break;
		}
		memcpy(c->id.loid, b, len);
		c->id.loid[len] = '\0';
		c->id.valid |= XPON_ID_F_LOID;
		c->loid_src = src;
		break;
	case XPON_CFG_LOID_PASSWORD:
		if (len > XPON_LOID_PW_LEN) {
			ret = -EINVAL;
			break;
		}
		memcpy(c->id.loid_password, b, len);
		c->id.loid_password[len] = '\0';
		c->id.valid |= XPON_ID_F_LOID_PW;
		c->loid_pw_src = src;
		break;
	case XPON_CFG_EQUIPMENT_ID:
		if (len > XPON_EQUIP_ID_LEN) {
			ret = -EINVAL;
			break;
		}
		memcpy(c->id.equipment_id, b, len);
		c->id.equipment_id[len] = '\0';
		c->id.valid |= XPON_ID_F_EQUIP_ID;
		c->equip_src = src;
		break;
	case XPON_CFG_HW_VERSION:
		if (len > XPON_VERSION_LEN) {
			ret = -EINVAL;
			break;
		}
		memcpy(c->id.hw_version, b, len);
		c->id.hw_version[len] = '\0';
		c->id.valid |= XPON_ID_F_HW_VER;
		c->hw_ver_src = src;
		break;
	case XPON_CFG_SW_VERSION_0:
	case XPON_CFG_SW_VERSION_1: {
		int idx = key == XPON_CFG_SW_VERSION_1 ? 1 : 0;

		if (len > XPON_VERSION_LEN) {
			ret = -EINVAL;
			break;
		}
		memcpy(c->id.sw_version[idx], b, len);
		c->id.sw_version[idx][len] = '\0';
		c->id.valid |= idx ? XPON_ID_F_SW_VER_1 : XPON_ID_F_SW_VER_0;
		c->sw_ver_src[idx] = src;
		break;
	}
	case XPON_CFG_DYING_GASP:
		if (len != 1) {
			ret = -EINVAL;
			break;
		}
		WRITE_ONCE(c->dying_gasp, !!b[0]);
		break;
	case XPON_CFG_TRANSMIT:
		if (len != 1) {
			ret = -EINVAL;
			break;
		}
		restart = c->transmit != !!b[0];
		WRITE_ONCE(c->transmit, !!b[0]);
		break;
	default:
		ret = -ENOENT;
		break;
	}
	id_copy = c->id;
	mutex_unlock(&xpon->cfg_lock);

	if (ret)
		return ret;

	if (notify_hw && xpon->ops->set_identity)
		xpon->ops->set_identity(xpon, &id_copy);

	if (key == XPON_CFG_SERIAL_NUMBER)
		xpon_ploam_serial_set(xpon);
	if (restart)
		xpon_restart(xpon);

	xpon_queue_event(xpon, XPON_EVENT_CONFIG);
	return 0;
}
