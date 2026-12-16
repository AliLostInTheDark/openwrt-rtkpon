# SPDX-License-Identifier: GPL-2.0-only
# Bare-metal MIPS32 (Taroko) WFO firmware for the Taurus PE0/PE1.

CLANG        ?= $(shell for c in clang-18 clang-19 clang-17 clang; do command -v $$c 2>/dev/null && break; done)
LLD          ?= $(shell for c in ld.lld-18 ld.lld-19 ld.lld-17 ld.lld; do command -v $$c 2>/dev/null && break; done)
LLVM_OBJCOPY ?= $(shell for c in llvm-objcopy-18 llvm-objcopy-19 llvm-objcopy-17 llvm-objcopy; do command -v $$c 2>/dev/null && break; done)
LLVM_READELF ?= $(shell for c in llvm-readelf-18 llvm-readelf-19 llvm-readelf-17 llvm-readelf; do command -v $$c 2>/dev/null && break; done)
PYTHON3      ?= $(shell command -v python3)

ifeq ($(CLANG),)
$(error clang is required to build PE firmware)
endif
ifeq ($(LLD),)
$(error ld.lld is required to build PE firmware)
endif
ifeq ($(LLVM_OBJCOPY),)
$(error llvm-objcopy is required to build PE firmware)
endif
ifeq ($(LLVM_READELF),)
$(error llvm-readelf is required to build PE firmware)
endif

TARGET  := --target=mipsel-none-elf -march=mips32 -msoft-float -mno-abicalls -fno-pic -G0
CFLAGS  := $(TARGET) -mno-check-zero-division -ffreestanding -fno-builtin \
	   -fno-stack-protector -fomit-frame-pointer -O2 -I../src \
	   -Wall -Wextra -Werror
ASFLAGS := $(TARGET) -I../src

OBJS_RX := start.o main-rx.o rx.o
OBJS_TX := start.o main-tx.o tx.o ni.o
HDRS    := hw.h pe.h ../src/wfo-pe-abi.h
BINS    := pe-rx.bin pe-tx.bin

all: $(BINS)

start.o: start.S ../src/wfo-pe-abi.h
	$(CLANG) $(ASFLAGS) -c $< -o $@

main-rx.o: main.c $(HDRS)
	$(CLANG) $(CFLAGS) -DWFO_PE_RX -c $< -o $@

main-tx.o: main.c $(HDRS)
	$(CLANG) $(CFLAGS) -DWFO_PE_TX -c $< -o $@

%.o: %.c $(HDRS)
	$(CLANG) $(CFLAGS) -c $< -o $@

pe-rx.elf: $(OBJS_RX) pe.ld
	$(LLD) -m elf32ltsmip -T pe.ld $(OBJS_RX) -o $@

pe-tx.elf: $(OBJS_TX) pe.ld
	$(LLD) -m elf32ltsmip -T pe.ld $(OBJS_TX) -o $@

%.bin: %.elf check_pe_isa.py pe_regions.py
	$(PYTHON3) check_pe_isa.py $<
	$(PYTHON3) pe_regions.py $<
	$(LLVM_OBJCOPY) -O binary $< $@
	@sz=$$(stat -c%s $@); echo "Built $@ ($${sz} bytes, max 32768 IMEM)"; \
		test "$${sz}" -gt 0 -a "$${sz}" -le 32768 -a $$((sz % 4)) -eq 0

clean:
	rm -f start.o main-rx.o main-tx.o rx.o tx.o ni.o \
		pe-rx.elf pe-rx.bin pe-tx.elf pe-tx.bin

.PHONY: all clean
