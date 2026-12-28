# SPDX-License-Identifier: GPL-2.0-only

define Build/append-rtl9601-uboot
	cat $(STAGING_DIR_IMAGE)/$(DEVICE_NAME)-$(1) >> $@
endef

define Device/vsol_v2802rh
  SOC := rtl9601d
  DEVICE_VENDOR := VSOL
  DEVICE_MODEL := V2802RH
  $(Device/kernel-lzma)
  IMAGE_SIZE := 3904k
  DEVICE_PACKAGES := omcid xpon-agent kmod-xpon-diag -ethtool -firewall4 -odhcp6c -urngd
  # The full bootloader, and the U-Boot image SPL receives over YMODEM.
  ARTIFACTS := u-boot-with-spl.bin u-boot.img
  ARTIFACT/u-boot-with-spl.bin := append-rtl9601-uboot u-boot-with-spl.bin | \
	check-size 172k
  ARTIFACT/u-boot.img := append-rtl9601-uboot u-boot.img
endef
TARGET_DEVICES += vsol_v2802rh
