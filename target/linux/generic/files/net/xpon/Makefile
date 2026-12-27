# SPDX-License-Identifier: GPL-2.0-only

obj-$(CONFIG_XPON) += xpon.o

xpon-y := \
	core.o \
	netdev.o \
	optical.o \
	config.o \
	status.o \
	transport.o \
	endpoint.o \
	guard.o \
	reject.o \
	rule.o \
	uni.o \
	leds.o \
	genl.o \
	ploam.o

obj-$(CONFIG_XPON_DIAG) += xpon-diag.o
xpon-diag-y := diag.o
