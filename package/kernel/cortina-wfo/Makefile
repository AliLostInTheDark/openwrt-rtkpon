# SPDX-License-Identifier: GPL-2.0-only

include $(TOPDIR)/rules.mk
include $(INCLUDE_DIR)/kernel.mk

PKG_NAME:=cortina-wfo
PKG_RELEASE:=1
PKG_LICENSE:=GPL-2.0-only
PKG_LICENSE_FILES:=LICENSE
PKG_BUILD_DEPENDS:=mac80211

include $(INCLUDE_DIR)/package.mk

define Package/cortina-wfo-firmware
  SECTION:=firmware
  CATEGORY:=Firmware
  TITLE:=Taurus PE Wi-Fi offload firmware
  DEPENDS:=@TARGET_taurus
endef

define Package/cortina-wfo-firmware/description
  Bare-metal MIPS32 firmware for the Taurus packet engines PE0 (Wi-Fi RX)
  and PE1 (Wi-Fi TX), built from source with clang and ld.lld.
endef

define KernelPackage/cortina-wfo
  SUBMENU:=Wireless Drivers
  TITLE:=Taurus packet engine Wi-Fi offload (WFO) for rtw89
  DEPENDS:=@TARGET_taurus +kmod-rtw89 +cortina-wfo-firmware
  FILES:=$(PKG_BUILD_DIR)/src/cortina-wfo.ko
  AUTOLOAD:=$(call AutoLoad,65,cortina-wfo)
endef

define KernelPackage/cortina-wfo/description
  Moves the TX/RX DMA rings of RTL8852CE and RTL8192XBE radios to the
  Taurus packet engines, through the rtw89 WFO hooks.
endef

define Build/Prepare
	$(CP) ./src ./firmware $(PKG_BUILD_DIR)/
endef

define Build/Compile
	+$(KERNEL_MAKE) M="$(PKG_BUILD_DIR)/src" modules
	env -u CFLAGS -u ASFLAGS -u LDFLAGS -u CPPFLAGS -u MAKEFLAGS \
		$(MAKE) -C $(PKG_BUILD_DIR)/firmware clean all
endef

define Package/cortina-wfo-firmware/install
	$(INSTALL_DIR) $(1)/lib/firmware/cortina
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/firmware/pe-rx.bin $(1)/lib/firmware/cortina/
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/firmware/pe-tx.bin $(1)/lib/firmware/cortina/
endef

$(eval $(call BuildPackage,cortina-wfo-firmware))
$(eval $(call KernelPackage,cortina-wfo))
