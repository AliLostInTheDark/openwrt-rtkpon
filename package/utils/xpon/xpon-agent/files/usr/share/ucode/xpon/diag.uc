'use strict';

/*
 * Text for the diagnostics of the xPON core: its state, and the record of what
 * the OLT or the ONU has refused, with a hint at what to check.
 */

import * as g from 'omci.g988';

const errors = {
	'1': 'not permitted', '2': 'no such entry', '5': 'I/O error',
	'11': 'try again', '12': 'out of memory', '16': 'busy',
	'17': 'exists already', '22': 'invalid argument', '28': 'no space left',
	'34': 'out of range', '71': 'wrong state', '95': 'not supported',
	'107': 'not connected', '110': 'timed out', '126': 'no key'
};

const ploam_hints = {
	'OLT assigns no ONU-ID':
		'The OLT does not know this serial number, or does not receive the ONU. Check the serial number and the vendor ID, then the optical TX power.',
	'OLT does not finish the ranging':
		'The OLT has accepted the serial number but not the ranging. Check the optical levels, the burst overhead and the GPON password.',
	'OLT deactivates the ONU':
		'Look at the message before it in the trace. Right after O5, the password is often wrong. Later, the OLT may have lost the upstream signal or given up on OMCI.',
	'OLT disables the serial number':
		'The operator has blocked this serial number, or another ONU uses it too. Only the OLT can enable it again.',
	'no Popup after the loss of signal':
		'The fibre was interrupted for too long. Check the connector and the RX power.',
	'OLT grants no upstream time':
		'The OLT has dropped the ONU without a message. It may not receive the ONU any more: check the optical TX power and the connectors.',
	'no key to switch to':
		'The OLT changes the encryption key but has not asked for a new one since the activation. The ONU keeps the old key.',
	'emergency stop':
		'The OLT has disabled the serial number. The ONU ignores all messages until the OLT enables it.',
	'serial number not set':
		'The ONU waits for the serial number before it answers. Set it in the xpon configuration.',
	'upstream held off':
		'The OLT has deactivated the ONU twice right after O5, so the ONU stays silent for a minute.',
	'only valid in O5':
		'The OLT believes that the ONU is in service. It repeats the message after the next activation.',
	'unknown message type':
		'The OLT uses a message outside of G.984.3, or a vendor extension that the core does not know.',
	'T-CONT not set up':
		'The OLT assigns more T-CONTs than the hardware has, or an Alloc-ID type other than GEM.',
	'MAC refuses the OMCC':
		'The driver has not set up the OMCI channel. See the kernel log.',
	'MAC refuses the encryption':
		'The driver has not set up the key of this GEM port. See the kernel log.'
};

const omci_hints = {
	'1': 'The setting was valid but could not be applied. See the refusals of the T-CONT, GEM, rule and UNI layers from the same time, and "logread -e omcid".',
	'2': 'omcid does not implement this action for the class.',
	'3': 'omcid does not accept one of the values. See the request in the trace.',
	'4': 'omcid does not have this class. Many OLTs go on without it. If this one stops here, it may expect an ONU of another vendor: check the vendor ID, the equipment ID and the OLT profile.',
	'5': 'The OLT uses an instance that this ONU has not announced. Compare it with "omcictl mib list". For a UNI or a VEIP, the slot number may be wrong.',
	'6': 'omcid was busy. The OLT should try again.',
	'7': 'The OLT creates an instance that is there already. It may not have reset the MIB.',
	'9': 'Some attributes were not accepted.'
};

const layer_hints = {
	tcont: 'The Alloc-ID or its scheduling does not fit the hardware. Compare "tconts" with "max_tconts".',
	gem: 'The GEM port does not fit the hardware. Compare "gems" with "max_gems".',
	rule: 'The VLAN rule was refused. "no such entry" means that the OLT has not assigned its Alloc-ID.',
	uni: 'The LAN port does not take one of the settings of the OLT.'
};

function error_text(err) {
	return err < 0 ? (errors[`${-err}`] ?? `error ${-err}`) : '';
}

/* Add the readable text to an entry of xpon.rejects(). */
export function explain(r) {
	let out = { ...r }, id = r.id;

	switch (r.layer) {
	case 'ploam':
		out.what = sprintf('%sPLOAM state O%d', id ? g.ploam_name(true, id) + ', ' : '', r.detail);
		out.result = error_text(r.error);
		out.hint = ploam_hints[r.reason];
		break;
	case 'omci': {
		let class_id = id >> 16;

		if (!class_id) {
			out.what = 'message';
			out.result = error_text(r.error);
			out.hint = 'omcid does not run or is not bound to the channel. See "logread -e omcid".';
			break;
		}
		out.what = sprintf('%s %s 0x%04x', g.action_name(r.detail),
				   g.class_name(class_id), id & 0xffff);
		if (r.by == 'olt') {
			out.result = '';
			out.hint = 'The OLT does not agree with the MIB or with an answer, and starts again. See what comes before each reset in "xpon-diag report".';
			break;
		}
		out.result = g.result_name(r.error);
		if (r.mask >> 16)
			out.unsupported = g.mask_names(class_id, r.mask >> 16);
		if (r.mask & 0xffff)
			out.failed = g.mask_names(class_id, r.mask & 0xffff);
		out.hint = omci_hints[`${r.error}`];
		break;
	}
	case 'tcont':
		out.what = `Alloc-ID ${id}`;
		break;
	case 'gem':
		out.what = `GEM port ${id}`;
		break;
	default:
		out.what = sprintf('%s 0x%x', r.layer, id);
	}
	out.result ??= error_text(r.error);
	out.hint ??= layer_hints[r.layer] ?? '';
	out.why = r.layer == 'omci' && r.error > 0 ? out.result :
		  r.reason + (out.result ? ` (${out.result})` : '');
	return out;
}

/* Newest first. */
function explain_all(list) {
	return sort(map(list, explain), (a, b) => b.last_ns - a.last_ns);
}

export function rejects_json(list, now) {
	return sprintf('%J\n', map(explain_all(list), (r) => ({
		by: r.by, layer: r.layer, what: r.what, why: r.why, hint: r.hint,
		unsupported: r.unsupported, failed: r.failed, count: r.count,
		last_ago: now - r.last_ns / 1000000000, first: r.first_ns / 1000000000
	})));
}

export function rejects_text(list, now) {
	let out = '';

	for (let r in explain_all(list)) {
		let ago = now - r.last_ns / 1000000000;

		out += `${uc(r.by)}: ${r.what}: ${r.why}\n`;
		out += sprintf('    %d time(s), last %d s ago, first at %d s after boot\n',
			       r.count, ago, r.first_ns / 1000000000);
		if (r.unsupported)
			out += `    attributes not supported: ${r.unsupported}\n`;
		if (r.failed)
			out += `    attributes failed: ${r.failed}\n`;
		if (r.hint)
			out += `    hint: ${r.hint}\n`;
	}
	return out || 'Nothing was refused.\n';
}

/* G.988 actions whose request or response has no attribute values in it. */
const plain_requests = {
	'6': true, '9': true, '11': true, '12': true, '13': true, '14': true, '15': true,
	'24': true, '25': true, '26': true, '28': true
};
const plain_responses = {
	'4': true, '6': true, '8': true, '11': true, '12': true, '13': true, '15': true,
	'16': true, '24': true, '25': true, '29': true
};

function mask_pdu(hexdata, response) {
	let p = g.omci_pdu(hexdata);

	if (!p)
		return '<REDACTED>';

	/* A MIB upload answer has the header of ONU data, then the one of the instance. */
	let class_id = response && p.action == 14 && p.at + 2 <= p.end ?
		       (p.b[p.at] << 8) | p.b[p.at + 1] : p.class_id;

	if (exists(response ? plain_responses : plain_requests, `${p.action}`) ||
	    g.shareable(class_id))
		return hexdata;
	return substr(hexdata, 0, 2 * p.at) + '<REDACTED>';
}

/*
 * Hide the attribute values of a trace that may name the subscriber. The module
 * itself masks the PLOAM messages.
 */
export function mask_trace(text) {
	return join('\n', map(split(text, '\n'), (line) => {
		let m = match(line, /^(.* OMCI_(RX|TX) .* pdu=)([0-9a-fA-F]+)$/);

		return m ? m[1] + mask_pdu(m[3], m[2] == 'TX') : line;
	}));
}

/* enum xpon_config_key */
const config_names = [
	null, 'serial_number', 'vendor_id', 'password', 'reg_id', 'loid', 'loid_password',
	'equipment_id', 'hw_version', 'sw_version_0', 'sw_version_1', 'dying_gasp'
];
const readiness = [
	'no netdev', 'no PHY', 'no laser driver', 'calibrating', 'ready', 'active', 'faulted'
];
const registration = [
	'down', 'discovery', 'ranging', 'registering', 'operational', 'popup', 'emergency stop'
];
const secrets = { serial_number: true, password: true, reg_id: true, loid: true, loid_password: true };

/* The whole state of the core, one line for each object. */
export function state_text(xpon, unmasked) {
	let out = '';
	let line = (name, o) => {
		out += sprintf('%-10s %s\n', name, o == null ? xpon.error().message :
			       join(' ', map(keys(o), (k) => `${k}=${o[k]}`)));
	};

	line('device', xpon.dev_get());

	let state = xpon.state();

	if (state) {
		state.hw_readiness = readiness[state.hw_readiness] ?? state.hw_readiness;
		state.registration = registration[state.registration] ?? state.registration;
	}
	line('state', state);
	for (let q in [ 'ploam', 'omci_status', 'oam_status', 'crypto', 'hw_status', 'telemetry' ])
		line(q, xpon[q]());
	for (let q in [ 'tconts', 'gems', 'links', 'unis', 'endpoints', 'rules' ]) {
		let list = xpon[q]();

		if (list == null)
			line(q, null);
		for (let o in list ?? [])
			line(q, o);
	}
	for (let c in xpon.config_list() ?? []) {
		let name = config_names[c.key] ?? `key ${c.key}`;

		out += sprintf('%-10s %s=%s\n', 'config', name,
			       secrets[name] && !unmasked && c.value != '' ? '[masked]' : c.value);
	}
	return out;
}
