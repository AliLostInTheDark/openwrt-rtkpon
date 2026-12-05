/* SPDX-License-Identifier: BSD-3-Clause */
/*
 * Copyright (C) 2026 Ifran Ali <khanu.i.i.k.2000@gmail.com>
 */

#ifndef TAURUS_PRIVATE_H
#define TAURUS_PRIVATE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <drivers/console.h>

int console_taurus_register(uintptr_t base_addr, uint32_t clock, uint32_t baud,
			    console_t *console);

void taurus_timer_init(void);
void taurus_otp_init(void);
int taurus_otp_read64(uint32_t offset, uint64_t *val);
int taurus_otp_chip_mode(uint32_t *mode);
int taurus_qspi_init(void);
int taurus_io_setup(bool standby);

/* gzip-compressed BL33, see taurus_bl33.c */
struct image_info;
void taurus_bl33_load_begin(struct image_info *info);
int taurus_bl33_load_end(struct image_info *info);

#endif /* TAURUS_PRIVATE_H */
