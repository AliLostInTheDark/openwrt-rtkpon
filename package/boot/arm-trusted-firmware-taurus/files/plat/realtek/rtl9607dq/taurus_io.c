/* SPDX-License-Identifier: BSD-3-Clause */
/*
 * Copyright (C) 2026 Ifran Ali <khanu.i.i.k.2000@gmail.com>
 *
 * Image loading for BL2: upstream io_mtd + io_fip over spi-nand.
 * fip0 is the Active slot, fip1 the Standby slot.
 */

#include <errno.h>

#include <common/debug.h>
#include <drivers/io/io_driver.h>
#include <drivers/io/io_fip.h>
#include <drivers/io/io_mtd.h>
#include <drivers/io/io_storage.h>
#include <drivers/nand.h>
#include <drivers/spi_nand.h>
#include <tools_share/firmware_image_package.h>

#include <platform_def.h>

#include "taurus_private.h"

static const io_dev_connector_t *mtd_dev_con, *fip_dev_con;
static uintptr_t mtd_dev_handle, fip_dev_handle;

static io_mtd_dev_spec_t nand_dev_spec = {
	.ops = {
		.init = spi_nand_init,
		.read = nand_read,
		.seek = nand_seek_bb,
	},
};

static io_block_spec_t fip_spec = {
	.offset = TAURUS_FIP0_OFFSET,
	.length = TAURUS_FIP_SIZE,
};

static const io_uuid_spec_t bl31_uuid = { .uuid = UUID_EL3_RUNTIME_FIRMWARE_BL31 };
static const io_uuid_spec_t bl33_uuid = { .uuid = UUID_NON_TRUSTED_FIRMWARE_BL33 };

int plat_get_image_source(unsigned int image_id, uintptr_t *dev_handle,
			  uintptr_t *image_spec)
{
	switch (image_id) {
	case FIP_IMAGE_ID:
		*dev_handle = mtd_dev_handle;
		*image_spec = (uintptr_t)&fip_spec;
		return 0;
	case BL31_IMAGE_ID:
		*image_spec = (uintptr_t)&bl31_uuid;
		break;
	case BL33_IMAGE_ID:
		*image_spec = (uintptr_t)&bl33_uuid;
		break;
	default:
		return -ENOENT;
	}
	*dev_handle = fip_dev_handle;
	return io_dev_init(fip_dev_handle, FIP_IMAGE_ID);
}

int taurus_io_setup(bool standby)
{
	int ret;

	fip_spec.offset = standby ? TAURUS_FIP1_OFFSET : TAURUS_FIP0_OFFSET;
	if (mtd_dev_handle != 0U)
		return 0;

	ret = taurus_qspi_init();
	if (ret == 0)
		ret = register_io_dev_mtd(&mtd_dev_con);
	if (ret == 0)
		ret = io_dev_open(mtd_dev_con, (uintptr_t)&nand_dev_spec, &mtd_dev_handle);
	if (ret == 0)
		ret = register_io_dev_fip(&fip_dev_con);
	if (ret == 0)
		ret = io_dev_open(fip_dev_con, 0, &fip_dev_handle);
	if (ret != 0)
		ERROR("NAND/FIP I/O setup failed (%d)\n", ret);
	return ret;
}
