#!/usr/bin/env ucode
'use strict';

/*
 * The layout of a vendor ME follows the OLT profile. Run it in this folder:
 *   ucode -L '../files/usr/share/ucode/*.uc' layout-test.uc
 */

import { attributes, decode } from 'omci.mib';
import { vendor_of } from 'omci.g988';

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

/* The two tables of layouts have to agree. */
check('Cardholder pointer', filter(attributes(5, 1), (a) => a.name == 'protection_profile')[0]?.size, 1);
check('Huawei 350', sizes(350, 5), '1 1 1 1 2 4 1 4 4 2 2 1 2 4 6 1');
check('ZTE 350', sizes(350, 7), '1 1 1 1 2 4 1 4 4 1 1 1 1 4 8 1');
check('Huawei 65330', sizes(65330, 5), '1 1 1 1');
check('ZTE 65330', sizes(65330, 7), '1 2 2 1 2 2 1 2 4 4 4 4');
check('Nokia 65283', sizes(65283, 3), '4 4 4 4 4 4 4 4');
check('ZTE 65283', sizes(65283, 7), '1 1');
check('CTC 65321', sizes(65321, 1), '1 2 2 2 2 2');
check('vendor of 65321', join(' ', map([ 1, 5, 6, 7 ], (p) => vendor_of(65321, p))),
      'ctc huawei fiberhome zte');

/* a table has a number but no data */
let after_table = attributes(65397, 5)[7];

check('attribute after a table', `${after_table.name} at ${after_table.offset}`, 'attr_9 at 12');
check('value of ZTE 65283', decode({ class_id: 65283, data: '0102' }, 7).attr_2, 2);
exit(failed ? 1 : 0);
