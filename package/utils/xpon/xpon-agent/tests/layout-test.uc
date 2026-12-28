#!/usr/bin/env ucode
'use strict';

/*
 * The layout of a vendor ME follows the OLT profile. Run it in this folder:
 *   ucode -L '../files/usr/share/ucode/*.uc' layout-test.uc
 */

import { attributes } from 'omci.mib';

let failed = 0;

function check(name, got, want) {
	if (`${got}` != `${want}`) {
		warn(`FAIL ${name}: ${got}\n`);
		failed++;
	}
}

function sizes(class_id, profile) {
	return join(' ', map(attributes(class_id, profile) ?? [], (a) => a.size));
}

check('Huawei 350', sizes(350, 5), '1 1 1 1 2 4 1 4 4 2 2 1 2 4 6 1');
check('CTC 65321', sizes(65321, 1), '1 2 2 2 2 2');
exit(failed ? 1 : 0);
