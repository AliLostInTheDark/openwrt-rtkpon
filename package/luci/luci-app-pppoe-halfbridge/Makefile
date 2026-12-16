# SPDX-License-Identifier: GPL-2.0-only

include $(TOPDIR)/rules.mk

PKG_NAME:=luci-app-pppoe-halfbridge
PKG_VERSION:=1.1.0
PKG_RELEASE:=1

LUCI_TITLE:=LuCI support for PPPoE Half-Bridge (IPv4/IPv6 Passthrough)
LUCI_DEPENDS:=+luci-base +rpcd-mod-ucode +ucode +ucode-mod-fs +ucode-mod-ubus +ucode-mod-uci +nftables
PKG_LICENSE:=GPL-2.0-only

define Package/luci-app-pppoe-halfbridge/conffiles
/etc/config/pppoe_halfbridge
endef

include $(TOPDIR)/feeds/luci/luci.mk

# call BuildPackage - OpenWrt buildroot signature
