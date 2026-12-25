# SPDX-License-Identifier: GPL-2.0-only
ARCH:=mips
SUBTARGET:=rtl9601
CPU_TYPE:=rlx5281
BOARD:=realtek
BOARDNAME:=Realtek MIPS RTL9601
DEVICE_TYPE:=router
FEATURES+=low_mem small_flash source-only

define Target/Description
	Build firmware images for Realtek RTL9601 based boards.
endef
