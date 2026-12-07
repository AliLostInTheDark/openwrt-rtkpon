# SPDX-License-Identifier: GPL-2.0-only
include $(TOPDIR)/rules.mk

PKG_VERSION:=2.14
PKG_RELEASE:=1

PKG_HASH:=14fb6101f2ef424ec84c0296c3cbdeb7f79b22f5fbb46529bea0e362d0fab0d5

PKG_LICENSE:=BSD-3-Clause Apache-2.0
PKG_LICENSE_FILES:=docs/license.rst

PKG_MAINTAINER:=Ifran Ali <khanu.i.i.k.2000@gmail.com>

include $(INCLUDE_DIR)/kernel.mk
include $(INCLUDE_DIR)/trusted-firmware-a.mk
include $(INCLUDE_DIR)/package.mk

define Trusted-Firmware-A/Default
  BUILD_TARGET:=taurus
  BUILD_SUBTARGET:=rtl9607dq
  PLAT:=rtl9607dq
  TFA_IMAGE:=bl31.bin
endef

define Trusted-Firmware-A/vsol_hg325ax30
  NAME:=VSOL HG325AX30 (RTL9607DQ)
  BUILD_DEVICES:=vsol_hg325ax30
  # BL33 (U-Boot) goes into the FIP we assemble below.
  DEPENDS:=+u-boot-vsol_hg325ax30_bl33
endef

TFA_TARGETS:=vsol_hg325ax30

TFA_MAKE_FLAGS += \
	DEBUG=0 \
	bl2 bl31

# The FIP carries the standard TBBR certificate chain, which BL31 behind the
# vendor BL2 checks on every boot. The SoC's root key hash is not burnt, so any
# consistent chain is accepted: the public development keys in files/keys keep
# the certificates stable. Never provision their root key hash in the OTP.
# Point TFA_KEY_DIR at a private directory with the same file names to sign
# with your own keys.
TFA_KEY_DIR ?= $(PKG_BUILD_DIR)/keys

define Build/Prepare
	$(call Build/Prepare/Default)
	$(CP) ./files/. $(PKG_BUILD_DIR)/
endef

# BL1 (mask ROM) faults on a BL2 that is not 8-byte sized and sizes BL2's free
# memory from it: round the image up to 8 bytes before the FIP's certificates
# hash it.
# BL33 is stored gzip-compressed; BL2, or BL31 behind the vendor BL2, unpacks
# it. Pad the FIP to a 2 KiB NAND page boundary rather than the full 768 KiB
# slot so bad blocks in fip0/fip1 do not cause mtd write to run out of space.
define Build/Compile
	$(call Build/Compile/Trusted-Firmware-A)
	cp $(PKG_BUILD_DIR)/build/$(PLAT)/release/bl2.bin $(PKG_BUILD_DIR)/bl2-padded.bin
	truncate -s %8 $(PKG_BUILD_DIR)/bl2-padded.bin
	$(STAGING_DIR_HOST)/bin/libdeflate-gzip -12 -c \
		$(STAGING_DIR_IMAGE)/$(BUILD_VARIANT)_bl33-u-boot.bin \
		> $(PKG_BUILD_DIR)/bl33.bin.gz
	+unset CC; $(MAKE) -C $(PKG_BUILD_DIR) \
		CROSS_COMPILE=$(TARGET_CROSS) \
		OPENSSL_DIR=$(STAGING_DIR_HOST) \
		PLAT=$(PLAT) \
		GENERATE_COT=1 CREATE_KEYS=0 \
		ROT_KEY=$(TFA_KEY_DIR)/rot.pem \
		TRUSTED_WORLD_KEY=$(TFA_KEY_DIR)/trusted-world.pem \
		NON_TRUSTED_WORLD_KEY=$(TFA_KEY_DIR)/non-trusted-world.pem \
		SCP_BL2_KEY=$(TFA_KEY_DIR)/scp-fw.pem \
		BL31_KEY=$(TFA_KEY_DIR)/soc-fw.pem \
		BL32_KEY=$(TFA_KEY_DIR)/tos-fw.pem \
		BL33_KEY=$(TFA_KEY_DIR)/nt-fw.pem \
		BL2=$(PKG_BUILD_DIR)/bl2-padded.bin \
		BL31=$(PKG_BUILD_DIR)/build/$(PLAT)/release/bl31.bin \
		BL33=$(PKG_BUILD_DIR)/bl33.bin.gz \
		fip
	truncate -s %2048 $(PKG_BUILD_DIR)/build/$(PLAT)/release/fip.bin
endef

define Package/trusted-firmware-a/install
	$(INSTALL_DIR) $(STAGING_DIR_IMAGE)
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/build/$(PLAT)/release/bl31.bin \
		$(STAGING_DIR_IMAGE)/$(BUILD_VARIANT)-bl31.bin
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/bl2-padded.bin \
		$(STAGING_DIR_IMAGE)/$(BUILD_VARIANT)-bl2.bin
	$(INSTALL_DATA) $(PKG_BUILD_DIR)/build/$(PLAT)/release/fip.bin \
		$(STAGING_DIR_IMAGE)/$(BUILD_VARIANT)-fip.bin
endef

$(eval $(call BuildPackage/Trusted-Firmware-A))
