# SPDX-License-Identifier: GPL-2.0-only

include $(TOPDIR)/rules.mk

PKG_NAME:=luci-app-hw-offload
PKG_VERSION:=1.0.0
PKG_RELEASE:=1

LUCI_TITLE:=LuCI Cortina PPE, WFO, and Wireless Hardware Offload Control
LUCI_DEPENDS:=+luci-base +rpcd-mod-ucode +ucode +ucode-mod-fs +ucode-mod-uci
LUCI_PKGARCH:=all
PKG_LICENSE:=GPL-2.0-only

define Package/luci-app-hw-offload/conffiles
/etc/config/hw_offload
endef

include $(TOPDIR)/feeds/luci/luci.mk

# call BuildPackage - OpenWrt buildroot signature
