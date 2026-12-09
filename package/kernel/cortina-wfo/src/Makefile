# SPDX-License-Identifier: GPL-2.0-only
obj-m += cortina-wfo.o
cortina-wfo-y := wfo_main.o wfo_engine.o wfo_irq.o wfo_dma.o wfo_ni.o \
		 wfo_tx.o wfo_rx.o wfo_uplink.o wfo_sta.o wfo_traffic.o \
		 wfo_debugfs.o wfo_layout_check.o
ccflags-y += -I$(src)
