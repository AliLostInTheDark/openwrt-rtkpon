# SPDX-License-Identifier: GPL-2.0-only

include $(TOPDIR)/rules.mk

PKG_NAME:=lbd
PKG_VERSION:=1.0.0
PKG_RELEASE:=1
PKG_LICENSE:=GPL-2.0-only

include $(INCLUDE_DIR)/package.mk

define Package/lbd
  SECTION:=net
  CATEGORY:=Network
  TITLE:=L2 Loopback Detection daemon
endef

define Package/lbd/description
  Lightweight Layer 2 loopback detection daemon that sends periodic probe
  frames on configured LAN ports and temporarily disables looped ports.
endef

define Package/lbd/conffiles
/etc/config/lbd
endef

define Build/Compile
	$(TARGET_CC) $(TARGET_CFLAGS) $(TARGET_LDFLAGS) -Wall -Wextra \
		-o $(PKG_BUILD_DIR)/lbd $(PKG_BUILD_DIR)/lbd.c
endef

define Package/lbd/install
	$(INSTALL_DIR) $(1)/usr/sbin $(1)/etc/config $(1)/etc/init.d
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/lbd $(1)/usr/sbin/lbd
	$(INSTALL_CONF) ./files/lbd.config $(1)/etc/config/lbd
	$(INSTALL_BIN) ./files/lbd.init $(1)/etc/init.d/lbd
endef

$(eval $(call BuildPackage,lbd))
