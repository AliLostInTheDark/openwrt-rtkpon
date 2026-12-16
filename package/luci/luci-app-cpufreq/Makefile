# SPDX-License-Identifier: GPL-2.0-only

include $(TOPDIR)/rules.mk

PKG_NAME:=luci-app-cpufreq
PKG_VERSION:=1.0.0
PKG_RELEASE:=1

LUCI_TITLE:=LuCI native kernel CPU frequency scaling and hardware telemetry
LUCI_DEPENDS:=+luci-base +rpcd-mod-ucode +ucode +ucode-mod-fs
LUCI_PKGARCH:=all
PKG_LICENSE:=GPL-2.0-only

define Package/luci-app-cpufreq/conffiles
/etc/config/cpufreq
endef

include $(TOPDIR)/feeds/luci/luci.mk

# call BuildPackage - OpenWrt buildroot signature
