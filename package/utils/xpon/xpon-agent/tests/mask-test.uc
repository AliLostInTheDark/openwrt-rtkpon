#!/usr/bin/env ucode
'use strict';

/*
 * What a masked trace may show. Run it in this folder:
 *   ucode -L '../files/usr/share/ucode/*.uc' mask-test.uc
 */

import { mask_trace, explain } from 'xpon.diag';

const zeros = '00000000000000000000000000000000';
let failed = 0;

function check(name, dir, pdu, shown) {
	let head = `[    1.000001] pon0 OMCI_${dir} gem=7 tid=0x7001 pdu=`;

	if (mask_trace(head + pdu + '\n') != head + shown + '\n') {
		warn(`FAIL ${name}\n`);
		failed++;
	}
}

let set_auth = '7001480a00940001' + '4000' + '736563726574' + zeros;
let set_bridge = '7001480a002d0001' + '8000' + '01' + zeros;
let get_onu_g = '7001490a01000000' + '4000' + zeros;
let onu_g_answer = '7001290a01000000' + '00' + '4000' + '5445535400000001' + zeros;
let set_answer = '7001280a00940001' + '00' + zeros;
let upload_onu_g = '70012e0a00020000' + '01000000' + '4000' + '5445535400000001' + zeros;
let upload_bridge = '70012e0a00020000' + '002d0001' + '8000' + '01' + zeros;
let get_extended = '7001290b01000000' + '000b' + '00' + '4000' + '5445535400000001';

check('Set of a password', 'RX', set_auth, '7001480a00940001<REDACTED>');
check('Set of the datapath', 'RX', set_bridge, set_bridge);
check('Get request', 'RX', get_onu_g, get_onu_g);
check('Get answer', 'TX', onu_g_answer, '7001290a01000000<REDACTED>');
check('Set answer', 'TX', set_answer, set_answer);
check('MIB upload of the ONU-G', 'TX', upload_onu_g, '70012e0a00020000<REDACTED>');
check('MIB upload of the datapath', 'TX', upload_bridge, upload_bridge);
check('extended format', 'TX', get_extended, '7001290b01000000000b<REDACTED>');
check('cut message', 'RX', '7001', '<REDACTED>');

let ploam = '[    1.000001] pon0 STATE O4 -> O5\n';

if (mask_trace(ploam) != ploam) {
	warn('FAIL other lines\n');
	failed++;
}

function check_reject(name, r, what, message) {
	let out = explain(r);

	if (out.what != what || out.message != message) {
		warn(`FAIL ${name}: ${out.what} ${out.message}\n`);
		failed++;
	}
}

let refused = { by: 'onu', layer: 'ploam', detail: 5, error: -1, error_text: 'x', reason: 'y' };

check_reject('PLOAM type 0', { ...refused, id: 0, message: '000000000000000000000000' },
	     'unknown 0x00, PLOAM state O5', '000000000000000000000000');
check_reject('PLOAM serial number', { ...refused, id: 3, message: 'ff0300544553540000000100' },
	     'Assign_ONU-ID, PLOAM state O5', 'ff03<REDACTED>');
check_reject('PLOAM timeout', { ...refused, id: 0 }, 'PLOAM state O5', null);
check_reject('refused Set of a password',
	     { ...refused, layer: 'omci', detail: 8, error: 3, id: (148 << 16) | 1, message: set_auth },
	     explain({ ...refused, layer: 'omci', detail: 8, error: 3, id: (148 << 16) | 1 }).what,
	     '7001480a00940001<REDACTED>');
exit(failed ? 1 : 0);
