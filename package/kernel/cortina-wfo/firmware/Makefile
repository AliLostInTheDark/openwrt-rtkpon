# SPDX-License-Identifier: GPL-2.0-only
# Bare-metal MIPS32 (Taroko) WFO firmware for the Taurus PE0/PE1, built from source.

CLANG        ?= $(shell for c in clang-18 clang-19 clang-17 clang; do command -v $$c 2>/dev/null && break; done)
LLD          ?= $(shell for c in ld.lld-18 ld.lld-19 ld.lld-17 ld.lld; do command -v $$c 2>/dev/null && break; done)
LLVM_OBJCOPY ?= $(shell for c in llvm-objcopy-18 llvm-objcopy-19 llvm-objcopy-17 llvm-objcopy; do command -v $$c 2>/dev/null && break; done)
PYTHON3      ?= $(shell command -v python3)

ifeq ($(CLANG),)
$(error clang is required to build pe-radio.bin)
endif
ifeq ($(LLD),)
$(error ld.lld is required to build pe-radio.bin)
endif
ifeq ($(LLVM_OBJCOPY),)
$(error llvm-objcopy is required to build pe-radio.bin)
endif

SRC_INC := ../src

CFLAGS := --target=mipsel-none-elf -march=mips32 -msoft-float \
          -mno-abicalls -fno-pic -G0 -mno-check-zero-division \
          -ffreestanding -fno-builtin -fno-stack-protector \
          -fomit-frame-pointer -O2 -DPE_UPLINK \
          -I$(SRC_INC)/pe -I$(SRC_INC) \
          -Wall -Wextra -Werror

ASFLAGS := --target=mipsel-none-elf -march=mips32 -msoft-float \
           -mno-abicalls -fno-pic -G0

all: pe-radio.bin

pe-entry.o: radio-wd-entry.S
	$(CLANG) $(ASFLAGS) -c $< -o $@

pe-wd.o: radio-wd.c radio-downlink.h radio-uplink.h $(SRC_INC)/qm-layout.h \
         $(wildcard $(SRC_INC)/pe/*.h)
	$(CLANG) $(CFLAGS) -c $< -o $@

pe-radio.elf: pe-entry.o pe-wd.o radio-wd.ld
	$(LLD) -m elf32ltsmip -T radio-wd.ld pe-entry.o pe-wd.o -o $@

pe-radio.bin: pe-radio.elf check_pe_isa.py
	$(PYTHON3) check_pe_isa.py $<
	$(LLVM_OBJCOPY) -O binary $< $@
	@sz=$$(stat -c%s $@); echo "Built $@ ($${sz} bytes, max 32768 IMEM)"; \
		test "$${sz}" -gt 0 -a "$${sz}" -le 32768 -a $$((sz % 4)) -eq 0

clean:
	rm -f pe-entry.o pe-wd.o pe-radio.elf pe-radio.bin

.PHONY: all clean
