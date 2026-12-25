# SPDX-License-Identifier: GPL-2.0-only
include $(TOPDIR)/rules.mk

PKG_VERSION:=2026.10
PKG_RELEASE:=1
PKG_HASH:=3f856da3cbbc93af51ff95fde18588a348b4a26723b01d9841e999d988481015

PKG_MAINTAINER:=Ifran Ali <khanu.i.i.k.2000@gmail.com>

include $(INCLUDE_DIR)/u-boot.mk
include $(INCLUDE_DIR)/package.mk

define U-Boot/Default
  BUILD_TARGET:=realtek
  BUILD_SUBTARGET:=rtl9601
  UBOOT_IMAGE:=u-boot-with-spl.bin u-boot.img
endef

define U-Boot/vsol_v2802rh
  NAME:=VSOL V2802RH
  BUILD_DEVICES:=vsol_v2802rh
endef

UBOOT_TARGETS:=vsol_v2802rh

# U-Boot passes xz options to $(LZMA), which the host lzma tool does not take
UBOOT_MAKE_FLAGS += \
	LZMA="$(STAGING_DIR_HOST)/bin/xz --format=lzma"

define Build/Prepare
	$(call Build/Prepare/Default)
	$(CP) ./files/. $(PKG_BUILD_DIR)/
endef

# u-boot-with-spl.bin is the whole bootloader, for the start of the flash.
# u-boot.img is what SPL receives over YMODEM.
define Build/InstallDev
	$(INSTALL_DIR) $(STAGING_DIR_IMAGE)
	$(foreach img,$(UBOOT_IMAGE), \
		$(INSTALL_DATA) $(PKG_BUILD_DIR)/$(img) \
			$(STAGING_DIR_IMAGE)/$(BUILD_VARIANT)-$(img) &&) true
endef

$(eval $(call BuildPackage/U-Boot))
