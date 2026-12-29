# SPDX-License-Identifier: GPL-2.0-only
include $(TOPDIR)/rules.mk

PKG_NAME:=omcid
PKG_RELEASE:=67
PKG_LICENSE:=GPL-2.0-only LGPL-2.1-or-later
PKG_BUILD_DEPENDS:=libomci-protocol
PKG_FLAGS:=nonshared
PKG_FILE_DEPENDS:=$(TOPDIR)/target/linux/generic/files/include/uapi/linux/xpon.h

include $(INCLUDE_DIR)/package.mk
include $(INCLUDE_DIR)/kernel.mk

# The other targets still have their own PON core.
ifdef CONFIG_TARGET_realtek_rtl9601
  OMCID_LINK:=./src/link-xpon.c -isystem $(LINUX_DIR)/user_headers/include
else
  OMCID_LINK:=./src/link-omci.c
endif

define Package/omcid
  SECTION:=utils
  CATEGORY:=Utilities
  SUBMENU:=xPON
  TITLE:=Userspace GPON OMCI responder
  DEPENDS:=@(TARGET_realtek_rtl9601||TARGET_taurus) +libomci-protocol
endef

define Package/omcid/description
 The existing OMCI engine running in a single userspace event loop, with
 live MIB administration, OLT profiles and exclusive typed kernel hardware
 operations. Started at boot in GPON mode; the kernel has no OMCI engine
 of its own.
endef

define Build/Compile
	$(TARGET_CC) $(TARGET_CFLAGS) $(TARGET_CPPFLAGS) \
		-std=gnu11 -Wall -Wextra -Werror \
		-Wno-unused-parameter -Wno-pointer-sign -Wno-sign-compare \
		-I./src -I$(STAGING_DIR)/usr/include/omci \
		-o $(PKG_BUILD_DIR)/omcid ./src/main.c ./src/transport.c ./src/port-stats.c ./src/mcast.c $(OMCID_LINK) \
		./src/backend-client.c ./src/checkpoint.c ./src/control.c ./src/metadata.c \
		./src/agent.c ./src/me-kernel.c ./src/native-platform.c \
		./src/identity-native.c ./src/int-log-native.c ./src/olt-watch.c \
		$(TARGET_LDFLAGS) -lomci-protocol
endef

define Package/omcid/conffiles
/etc/omci/olt-profiles.conf
/etc/omci/veip
endef

define Package/omcid/install
	$(INSTALL_DIR) $(1)/usr/sbin
	$(INSTALL_BIN) $(PKG_BUILD_DIR)/omcid $(1)/usr/sbin/
	$(INSTALL_DIR) $(1)/etc/omci
	$(INSTALL_DIR) $(1)/etc/init.d
	$(INSTALL_BIN) ./files/etc/init.d/omcid $(1)/etc/init.d/
endef

$(eval $(call BuildPackage,omcid))
