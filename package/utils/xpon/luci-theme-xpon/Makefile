# SPDX-License-Identifier: Apache-2.0

include $(TOPDIR)/rules.mk

PKG_VERSION:=1.0.0
PKG_RELEASE:=1
LUCI_TITLE:=xPON Theme, in the style of the PON pages
LUCI_PKGARCH:=all
PKG_MAINTAINER:=Ifran Ali <khanu.i.i.k.2000@gmail.com>
PKG_LICENSE:=Apache-2.0
LUCI_DEPENDS:=+luci-base +luci-theme-bootstrap
# csstidy does not know :has() and color-mix()
LUCI_MINIFY_CSS:=0

define Package/luci-theme-xpon/postrm
#!/bin/sh
[ -n "$${IPKG_INSTROOT}" ] || {
	uci -q delete luci.themes.XPON
	uci -q delete luci.themes.XPONDark
	uci -q delete luci.themes.XPONLight
	uci set luci.main.mediaurlbase=/luci-static/bootstrap
	uci commit luci
}
endef

include $(TOPDIR)/feeds/luci/luci.mk

# call BuildPackage - OpenWrt buildroot signature
