define Build/append-fip
	cat $(STAGING_DIR_IMAGE)/$(DEVICE_NAME)-fip.bin >> $@
endef

define Device/vsol_hg325ax30
  DEVICE_VENDOR := VSOL
  DEVICE_MODEL := HG325AX30
  DEVICE_DTS := rtl9607dq-vsol-hg325ax30
  SOC := rtl9607dq
  DEVICE_PACKAGES := dxs-firmware xpon-agent kmod-rtw89-8852ce kmod-rtw89-8192xbe \
	rtw89-vsol-hg325ax30 wpad-mbedtls \
	kmod-usb3 kmod-usb-dwc3 kmod-usb-ledtrig-usbport \
	lbd luci-app-lbd luci-app-halfbridge halfbridge halfbridge-c \
	luci-app-cpufreq luci-app-hw-offload lscpu
  DEVICE_PACKAGES += fitblk
  DEVICE_COMPAT_VERSION := 2.0
  DEVICE_COMPAT_MESSAGE := The kernel and rootfs moved into one "fit" UBI \
	volume next to a "recovery" volume. Install factory.ubi or the \
	sysupgrade.itb from the U-Boot menu; settings are not kept.
  KERNEL := kernel-bin | lz4
  KERNEL_INITRAMFS := kernel-bin | lz4 | \
	fit lz4 $$(KDIR)/image-$$(firstword $$(DEVICE_DTS)).dtb with-initrd | pad-to 128k
  KERNEL_INITRAMFS_SUFFIX := -recovery.itb
  KERNEL_IN_UBI := 1
  UBOOTENV_IN_UBI := 1
  BLOCKSIZE := 128k
  PAGESIZE := 2048
  UBINIZE_OPTS := -E 5
  UBINIZE_PARTS := recovery=:$(KDIR)/tmp/$$(KERNEL_INITRAMFS_IMAGE)
  IMAGES := sysupgrade.itb
  IMAGE/sysupgrade.itb := append-kernel | \
	fit lz4 $$(KDIR)/image-$$(firstword $$(DEVICE_DTS)).dtb external-with-rootfs | \
	pad-rootfs | append-metadata
  ARTIFACTS := fip.bin factory.ubi
  ARTIFACT/fip.bin := append-fip
  ARTIFACT/factory.ubi := ubinize-image fit erofs-sysupgrade.itb
endef
TARGET_DEVICES += vsol_hg325ax30
