'use strict';
'require view';
'require form';
'require uci';
'require omci.rpc as omci';
'require xpon.widgets as widgets';

/*
 * Field limits follow the identity parser of omcid (identity.c):
 * fixed-size OMCI string attributes, ASCII only.
 */
/* @max is a length, or a function of the current value for dual-format fields. */
function limitLength(o, max) {
	var renderWidget = o.renderWidget;

	o.renderWidget = function() {
		var node = renderWidget.apply(this, arguments);
		var input = node.querySelector ? node.querySelector('input') : null;
		var update = function() {
			input.setAttribute('maxlength', typeof(max) == 'function' ? max(input.value) : max);
		};

		if (input) {
			update();
			input.addEventListener('input', update);
		}
		return node;
	};
}

/*
 * Identity fields take ASCII or the same bytes in hexadecimal. Any character
 * that is not a hex digit means ASCII, so the shorter limit applies.
 */
function asciiOrHexLength(ascii, hex) {
	return function(value) {
		return /[^0-9a-f]/i.test(value) ? ascii : hex;
	};
}

function asciiField(o, max) {
	limitLength(o, max);
	o.validate = function(section_id, value) {
		if (!/^[\x20-\x7e]*$/.test(value))
			return _('Only printable ASCII characters are allowed');
		if (value.length > max)
			return _('At most %d characters').format(max);
		return true;
	};
}

function hexDigits(value) {
	return value.replace(/^(hex:|0x)/i, '').replace(/[:\-._\s]/g, '');
}

/*
 * A select for a numeric option. Values are stored in decimal; an existing
 * hexadecimal or unlisted value is shown as-is instead of being replaced.
 */
function numericList(o, keepLabel, choices) {
	o.value('', keepLabel);
	choices.forEach(function(c) { o.value(String(c[0]), c[1]); });

	o.cfgvalue = function(section_id) {
		var value = uci.get('omci', section_id, this.option), n;

		if (value == null || value === '')
			return value;
		n = Number(value);
		if (!Number.isInteger(n))
			return value;
		if (this.keylist.indexOf(String(n)) < 0)
			this.value(String(n), _('%d (custom)').format(n));
		return String(n);
	};
}

function hexLabel(value, text) {
	return '0x%02X — %s'.format(value, text.replace(/\s*\(.*$/, ''));
}

/* The text under an option. @now is the value in use, as UCI holds it. */
function describe(o, text, now) {
	o.description = text;
	o.now = now;
}

/* The value in use as the field would show it, or null if the field shows it already. */
function otherValue(option) {
	var choice = (option.keylist || []).indexOf(String(option.now));

	if (option.now == null || uci.get('omci', 'main', option.option) == option.now)
		return null;
	return choice < 0 ? option.now : option.vallist[choice];
}

/*
 * What saving costs. A new serial number or vendor ID ranges the ONU again;
 * the password and every attribute the OLT reads from the MIB count from the
 * next registration; the agent and the PON driver take the rest at once.
 */
var applyCost = {
	enabled: 'drop', serial: 'drop', vendor_id: 'drop',
	permissive: 'live', fake_omci: 'live', reboot: 'live', transmit: 'drop',
	olt_profile: 'live', veip_slot: 'next',
	password: 'next', loid: 'next', loid_password: 'next',
	hardware_version: 'next', software_version_0: 'next', software_version_1: 'next',
	equipment_id: 'next', omcc_version: 'next', traffic_management_option: 'next',
	dba_status_reporting: 'next', onu_type: 'next', uni_count: 'next'
};

var onuTypes = [
	_('Other'),
	_('SFU, single family unit'),
	_('HGU, home gateway unit'),
	_('MDU, multi-dwelling unit'),
	_('SBU, single business unit'),
	_('MTU, multi-tenant unit'),
	_('CBU, cellular backhaul unit')
];

var profiles = [
	[ 'auto', _('Automatic') ], [ 'generic', _('ITU-T G.988, no vendor adaptations') ],
	[ 'nokia-alcl', _('Nokia / Alcatel-Lucent') ], [ 'dasan', _('DASAN') ], [ 'huawei', _('Huawei') ],
	[ 'fiberhome', _('FiberHome') ], [ 'zte', _('ZTE') ], [ 'genexis', _('Genexis') ]
];

var trafficOptions = [ _('Priority controlled'), _('Rate controlled'), _('Priority and rate controlled') ];

return view.extend({
	load: function() {
		return Promise.all([ uci.load('omci'), L.resolveDefault(omci.status(0), {}), widgets.style() ]);
	},

	render: function(data) {
		var now = data[1] || {}, m, s, o;

		m = new form.Map('omci', _('GPON Settings'),
			_('ONU identification, authentication and capabilities, as reported to the OLT of the service provider. To replace an existing ONU, copy the values from its label or web page. An empty field keeps the value currently in use.'));

		s = m.section(form.NamedSection, 'main', 'agent');
		s.anonymous = true;
		s.addremove = false;
		s.tab('identity', _('Identification'),
			_('The OLT identifies the ONU by its serial number during the activation. Many OLTs also verify the other attributes against those of the registered ONU.'));
		s.tab('login', _('Authentication'),
			_('Required only if the service provider authenticates the ONU by a password in addition to the serial number. The password is also known as SLID, PLOAM password or registration ID.'));
		s.tab('capabilities', _('Capabilities'),
			_('Capabilities that the ONU reports over OMCI. The OLT selects the service configuration accordingly. Change them only if the ONU reaches state O5 but receives no service.'));
		s.tab('agent', _('OMCI behaviour'),
			_('Processing of OMCI messages. The default values are suitable for normal operation.'));

		o = s.taboption('identity', form.Value, 'serial', _('GPON serial number'));
		o.placeholder = 'ABCD12345678';
		describe(o, _('Serial number used in the activation (ITU-T G.984.3). With an unknown serial number, the ONU remains in the Serial number state (O3). Enter the 4-character vendor ID and 8 hexadecimal digits, or 16 hexadecimal digits.'), now.serial);
		/* Only the vendor part can hold non-hex characters. */
		limitLength(o, function(value) {
			return /[^0-9a-f]/i.test(value.substr(0, 4)) ? 12 : 16;
		});
		o.validate = function(section_id, value) {
			if (!value || /^[\x21-\x7e]{4}[0-9a-f]{8}$/i.test(value) || /^[0-9a-f]{16}$/i.test(value))
				return true;
			return _('Enter 4 characters and 8 hexadecimal digits, or 16 hexadecimal digits');
		};

		o = s.taboption('identity', form.Value, 'vendor_id', _('Vendor ID'));
		o.placeholder = 'ABCD';
		describe(o, _('Identifies the vendor of the ONU, normally by the first 4 characters of the serial number. Enter 4 characters or 8 hexadecimal digits.'), now.vendor_id);
		limitLength(o, asciiOrHexLength(4, 8));
		o.validate = function(section_id, value) {
			if (!value || /^[\x20-\x7e]{4}$/.test(value) || /^[0-9a-f]{8}$/i.test(value))
				return true;
			return _('Enter 4 characters or 8 hexadecimal digits');
		};

		o = s.taboption('identity', form.Value, 'equipment_id', _('Equipment ID'));
		describe(o, _('Identifies the specific type of the ONU. Some OLTs do not provision an unknown type. Up to 20 characters.'), now.equipment_id);
		asciiField(o, 20);

		o = s.taboption('identity', form.Value, 'hardware_version', _('Hardware version'));
		describe(o, _('Version attribute of the ONU-G managed entity. Up to 14 characters.'), now.hardware_version);
		asciiField(o, 14);

		o = s.taboption('identity', form.Value, 'software_version_0', _('Software version, image 0'));
		describe(o, _('Version of software image instance 0. With an unexpected version, some OLTs repeatedly start a software download. Up to 14 characters.'), now.software_version_0);
		asciiField(o, 14);

		o = s.taboption('identity', form.Value, 'software_version_1', _('Software version, image 1'));
		describe(o, _('Version of software image instance 1. Up to 14 characters.'), now.software_version_1);
		asciiField(o, 14);

		o = s.taboption('login', form.Value, 'password', _('PLOAM password'));
		o.password = true;
		describe(o, _('Sent in the Password message on request of the OLT (ITU-T G.984.3). Enter up to 10 characters or 20 hexadecimal digits. The prefix <code>hex:</code> marks hexadecimal input.'));
		limitLength(o, function(value) {
			return /^hex:/i.test(value) ? 24 : asciiOrHexLength(10, 20)(value);
		});
		o.validate = function(section_id, value) {
			if (!value || (/^[\x20-\x7e]{1,10}$/.test(value) && !/^hex:/i.test(value)) ||
			    /^[0-9a-f]{20}$/i.test(hexDigits(value)))
				return true;
			return _('Enter up to 10 characters or 20 hexadecimal digits');
		};

		o = s.taboption('login', form.Value, 'loid', _('LOID'));
		describe(o, _('Logical ONU ID attribute of the ONU-G managed entity, read by the OLT over OMCI. Up to 24 characters.'));
		asciiField(o, 24);

		o = s.taboption('login', form.Value, 'loid_password', _('LOID password'));
		o.password = true;
		describe(o, _('Logical password attribute of the ONU-G managed entity. Up to 12 characters.'));
		asciiField(o, 12);

		o = s.taboption('capabilities', form.ListValue, 'onu_type', _('ONU type'));
		o.value('', _('Keep the current value'));
		onuTypes.forEach(function(name, value) { o.value(String(value), name); });
		describe(o, _('ONU type reported to the OLT. For an HGU, most OLTs provision the service on the virtual Ethernet interface point (VEIP); for an SFU, on the Ethernet UNIs. The setting does not enable routing on this device.'), now.onu_type);

		o = s.taboption('capabilities', form.ListValue, 'uni_count', _('Number of Ethernet UNIs'));
		numericList(o, _('Keep the current value'), Array.from({ length: 16 }, function(x, i) {
			return [ i + 1, String(i + 1) ];
		}));
		describe(o, _('Number of Ethernet UNIs reported to the OLT. It can exceed the number of physical ports.'), now.uni_count);

		o = s.taboption('capabilities', form.ListValue, 'veip_slot', _('VEIP slot'));
		o.value('', _('Automatic'));
		o.value('3', _('Slot 3 (0x0301)'));
		o.value('6', _('Slot 6 (0x0601)'));
		o.value('10', _('Slot 10 (0x0A01)'));
		o.default = '';
		describe(o, _('Entity ID of the virtual Ethernet interface point (VEIP). Automatic starts with slot 6 and follows the slot that the OLT provisions. Set it only if the OLT provisions no service on the VEIP.'));

		/* ITU-T G.988 9.1.2, ONU2-G OMCC version (Amd. 2, 2025) */
		o = s.taboption('capabilities', form.ListValue, 'omcc_version', _('OMCC version'));
		numericList(o, _('Keep the current value'), [
			[ 0x80, _('G.984.4 (06/04)') ],
			[ 0x81, _('G.984.4 Amd.1 (06/05)') ],
			[ 0x82, _('G.984.4 Amd.2 (03/06)') ],
			[ 0x83, _('G.984.4 Amd.3 (12/06)') ],
			[ 0x84, _('G.984.4 (02/08)') ],
			[ 0x85, _('G.984.4 Amd.1 (06/09)') ],
			[ 0x86, _('G.984.4 Amd.2 (2009), baseline messages only') ],
			[ 0x96, _('G.984.4 Amd.2 (2009), baseline and extended messages') ],
			[ 0xA0, _('G.988 (2010), baseline messages only') ],
			[ 0xA1, _('G.988 Amd.1 (2011), baseline messages only') ],
			[ 0xA2, _('G.988 Amd.2 (2012), baseline messages only') ],
			[ 0xA3, _('G.988 (2012), baseline messages only') ],
			[ 0xA4, _('G.988 Amd.1 (2014), baseline messages only') ],
			[ 0xB0, _('G.988 (2010), baseline and extended messages') ],
			[ 0xB1, _('G.988 Amd.1 (2011), baseline and extended messages') ],
			[ 0xB2, _('G.988 Amd.2 (2012), baseline and extended messages') ],
			[ 0xB3, _('G.988 (2012), baseline and extended messages') ],
			[ 0xB4, _('G.988 Amd.1 (2014), baseline and extended messages') ]
		].map(function(c) { return [ c[0], hexLabel(c[0], c[1]) ]; }));
		describe(o, _('Version of the OMCC protocol reported to the OLT. The extended message set supports longer messages. Some OLTs require the version of the registered ONU.'), now.omcc_version);

		/* ITU-T G.988 9.1.1, ONU-G traffic management option */
		o = s.taboption('capabilities', form.ListValue, 'traffic_management_option', _('Upstream traffic management'));
		numericList(o, _('Keep the current value'), trafficOptions.map(function(name, value) { return [ value, name ]; }));
		describe(o, _('Traffic management option of the ONU-G managed entity. Priority controlled: strict priority or WRR scheduling of the queues. Rate controlled: rate limits for each GEM port.'), now.traffic_management_option);

		o = s.taboption('capabilities', form.Flag, 'dba_status_reporting', _('Status reporting DBA'));
		o.default = o.enabled;
		o.rmempty = false;
		describe(o, _('The ONU reports its queue occupancy in the dynamic bandwidth report (DBRu), and the OLT assigns upstream bandwidth accordingly. If disabled, the OLT uses traffic-monitoring DBA.'));

		/* omci.agent applies only the options present in UCI, and a flag
		 * left at its default would be removed: write them all. */
		o = s.taboption('agent', form.Flag, 'enabled', _('OMCI processing'));
		o.default = o.enabled;
		o.rmempty = false;
		describe(o, _('The OLT provisions the ONU over OMCI. If disabled, the ONU does not respond and receives no service.'));

		o = s.taboption('agent', form.Flag, 'transmit', _('Optical transmitter'));
		o.default = o.enabled;
		o.rmempty = false;
		describe(o, _('If disabled, the ONU does not transmit and cannot be activated. The received optical power can still be measured.'));

		o = s.taboption('agent', form.ListValue, 'olt_profile', _('OLT profile'));
		profiles.forEach(function(p) { o.value(p[0], p[1]); });
		describe(o, _('Selects the adaptations for the OLTs of a vendor. Automatic follows the vendor ID in the OLT-G managed entity. Select a vendor only if the detection is incorrect.'), now.olt_profile_effective_name);
		o.default = 'auto';
		o.rmempty = false;
		/* olt_profile_force wins over olt_profile: show it, and leave one setting behind. */
		o.cfgvalue = function(section_id) {
			var forced = uci.get('omci', section_id, 'olt_profile_force');

			return forced && forced != 'unspecified' ? forced : uci.get('omci', section_id, 'olt_profile');
		};
		o.write = function(section_id, value) {
			uci.set('omci', section_id, 'olt_profile', value);
			uci.set('omci', section_id, 'olt_profile_force', 'unspecified');
		};

		o = s.taboption('agent', form.Flag, 'permissive', _('Permissive OMCI processing'));
		o.default = o.enabled;
		o.rmempty = false;
		describe(o, _('Accepts requests outside of ITU-T G.988: a Set on an unknown managed entity creates it, and a Get returns zeros. If disabled, the ONU responds with an error code.'));

		o = s.taboption('agent', form.Flag, 'fake_omci', _('Acknowledge unsupported requests'));
		o.default = o.disabled;
		o.rmempty = false;
		describe(o, _('Responds with "command processed successfully" to requests that the ONU does not support, except for managed entities that carry traffic. Enable it only if the OLT aborts the provisioning after such an error. Some OLT profiles enable it implicitly.'));

		o = s.taboption('agent', form.Flag, 'reboot', _('Accept OMCI Reboot'));
		o.default = o.disabled;
		o.rmempty = false;
		describe(o, _('If disabled, the ONU rejects the Reboot message of the OLT.'));

		m.children.forEach(function(section) {
			section.children.forEach(function(option) {
				/* Empty choices clear an override: keep current or learn from the OLT. */
				if (option.keylist && option.keylist.indexOf('') >= 0) {
					option.optional = true;
					option.rmempty = true;
				}
				if (applyCost[option.option])
					widgets.annotate(option, applyCost[option.option], otherValue(option));
			});
		});

		return widgets.form(m, function(node) {
			widgets.legend(node, [ 'live', 'next', 'drop' ]);
		});
	}
});
