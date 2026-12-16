/* SPDX-License-Identifier: GPL-2.0+ */
/*
 * BL31 enters BL33 with x1 = the FIP slot it came from (set by our BL2).
 * Save it before anything clobbers the register.
 */

#include <linux/linkage.h>

ENTRY(save_boot_params)
	adr	x9, hg325ax30_boot_arg1
	str	x1, [x9]
	b	save_boot_params_ret
ENDPROC(save_boot_params)
