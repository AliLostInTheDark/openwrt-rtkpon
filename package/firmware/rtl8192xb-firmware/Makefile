# SPDX-License-Identifier: GPL-2.0-only

include $(TOPDIR)/rules.mk

PKG_NAME:=rtl8192xb-firmware
PKG_VERSION:=0.27.109.0
PKG_RELEASE:=3

BPI_RT2_PATH:=rtk_openwrt/package/kernel/realtek/rtk_wifi6_ap/src/phl/hal_g6/mac/fw_ax/rtl8192xb
PKG_SOURCE_URL:=https://raw.githubusercontent.com/BPI-SINOVOIP/BPI-RT2/c24c6c03c6466cfb1b9e4eacadab8225a457a771/$(BPI_RT2_PATH)
PKG_SOURCE_URL_FILE:=multiFW.bin
PKG_SOURCE:=rtw8192xb_fw-$(PKG_VERSION).bin
PKG_HASH:=8889425189e6f400b5a59eee564a761c4f0be7d3d34b1ec5cd65bfd50e5314cf

PKG_LICENSE:=Proprietary

PKG_MAINTAINER:=Ifran Ali <khanu.i.i.k.2000@gmail.com>

PKG_FLAGS:=nonshared

include $(INCLUDE_DIR)/package.mk

define Package/rtl8192xb-firmware
  SECTION:=firmware
  CATEGORY:=Firmware
  TITLE:=RealTek RTL8192XB firmware
  PKGARCH:=all
endef

define Package/rtl8192xb-firmware/description
  Firmware 0.27.109.0 for the RealTek RTL8192XB 2.4 GHz 802.11ax PCIe
  chip: the NIC and WoWLAN images for both chip cuts, in the rtw89
  multi-firmware format. It is multiFW.bin of Realtek's GPL rtk_wifi6_ap
  driver as published in github.com/BPI-SINOVOIP/BPI-RT2 (c24c6c0).
endef

define Build/Prepare
	mkdir -p $(PKG_BUILD_DIR)
	$(CP) $(DL_DIR)/$(PKG_SOURCE) $(PKG_BUILD_DIR)/rtw8192xb_fw.bin
endef

define Build/Compile
endef

define Build/InstallDev
	$(INSTALL_DIR) $(1)/lib/firmware/rtw89
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/rtw8192xb_fw.bin $(1)/lib/firmware/rtw89
endef

define Package/rtl8192xb-firmware/install
	$(INSTALL_DIR) $(1)/lib/firmware/rtw89
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/rtw8192xb_fw.bin $(1)/lib/firmware/rtw89
endef

$(eval $(call BuildPackage,rtl8192xb-firmware))
