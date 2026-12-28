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
	_('SFU, for one home, works as a bridge'),
	_('HGU, for one home, works as a router'),
	_('MDU, for a building with several homes'),
	_('SBU, for one business'),
	_('MTU, for a building with several businesses'),
	_('CBU, for a mobile network site')
];

var profiles = [
	[ 'auto', _('Automatic') ], [ 'generic', _('Generic, no workarounds') ],
	[ 'nokia-alcl', _('Nokia / Alcatel-Lucent') ], [ 'dasan', _('DASAN') ], [ 'huawei', _('Huawei') ],
	[ 'fiberhome', _('FiberHome') ], [ 'zte', _('ZTE') ], [ 'genexis', _('Genexis') ]
];

var trafficOptions = [ _('Priority'), _('Rate'), _('Priority and rate') ];

return view.extend({
	load: function() {
		return Promise.all([ uci.load('omci'), L.resolveDefault(omci.status(0), {}), widgets.style() ]);
	},

	render: function(data) {
		var now = data[1] || {}, m, s, o;

		m = new form.Map('omci', _('GPON Settings'),
			_('How this ONU presents itself to the OLT, the device of your provider at the other end of the fibre. To replace the ONT of your provider, copy its values from the label or its web page. An empty field keeps the value in use now.'));

		s = m.section(form.NamedSection, 'main', 'agent');
		s.anonymous = true;
		s.addremove = false;
		s.tab('identity', _('Identity'),
			_('The serial number decides whether the OLT accepts the ONU. Many OLTs also compare the other values with those of the ONT that your provider has registered.'));
		s.tab('login', _('Login'),
			_('Only needed if your provider uses a password in addition to the serial number. The provider usually calls it SLID, PLOAM password, registration ID or LOID.'));
		s.tab('capabilities', _('Capabilities'),
			_('What the ONU says it can do. The OLT chooses the service configuration by these values. Change them only if the ONU registers but gets no service, and take the values of the ONT that you replace.'));
		s.tab('agent', _('Behaviour'),
			_('How the ONU answers the OLT. The defaults suit normal use.'));

		o = s.taboption('identity', form.Value, 'serial', _('GPON serial number'));
		o.placeholder = 'ABCD12345678';
		describe(o, _('The number that the OLT uses to recognise this ONU. Without the right one, the ONU stays in state O3 and gets no service. Enter 4 letters and 8 hexadecimal digits, or all 16 hexadecimal digits.'), now.serial);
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
		describe(o, _('The manufacturer as 4 letters, normally the first 4 letters of the serial number. Enter 4 characters or 8 hexadecimal digits.'), now.vendor_id);
		limitLength(o, asciiOrHexLength(4, 8));
		o.validate = function(section_id, value) {
			if (!value || /^[\x20-\x7e]{4}$/.test(value) || /^[0-9a-f]{8}$/i.test(value))
				return true;
			return _('Enter 4 characters or 8 hexadecimal digits');
		};

		o = s.taboption('identity', form.Value, 'equipment_id', _('Equipment ID'));
		describe(o, _('The model name of the ONT. Some OLTs give no service to an unknown model. Up to 20 characters.'), now.equipment_id);
		asciiField(o, 20);

		o = s.taboption('identity', form.Value, 'hardware_version', _('Hardware version'));
		describe(o, _('The hardware version of the ONT. Up to 14 characters.'), now.hardware_version);
		asciiField(o, 14);

		o = s.taboption('identity', form.Value, 'software_version_0', _('Software version, image 0'));
		describe(o, _('The firmware version in the first image. With an unexpected version, some OLTs try to update the firmware again and again. Up to 14 characters.'), now.software_version_0);
		asciiField(o, 14);

		o = s.taboption('identity', form.Value, 'software_version_1', _('Software version, image 1'));
		describe(o, _('The firmware version in the second image. Up to 14 characters.'), now.software_version_1);
		asciiField(o, 14);

		o = s.taboption('login', form.Value, 'password', _('GPON password (SLID)'));
		o.password = true;
		describe(o, _('The ONU sends it when the OLT asks for a password during registration. Enter up to 10 characters, or 20 hexadecimal digits. Put <code>hex:</code> in front of hexadecimal digits to be clear.'));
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
		describe(o, _('The logical ONU ID is a user name, mostly used in China. The OLT reads it over OMCI after the registration. Up to 24 characters.'));
		asciiField(o, 24);

		o = s.taboption('login', form.Value, 'loid_password', _('LOID password'));
		o.password = true;
		describe(o, _('The password for the LOID. Up to 12 characters.'));
		asciiField(o, 12);

		o = s.taboption('capabilities', form.ListValue, 'onu_type', _('ONU type'));
		o.value('', _('Keep the current value'));
		onuTypes.forEach(function(name, value) { o.value(String(value), name); });
		describe(o, _('The kind of device. With HGU, most OLTs attach the service to the virtual port (VEIP). With SFU, they attach it to the Ethernet ports. The wrong kind can leave the ONU without a service. This does not turn the ONU into a router.'), now.onu_type);

		o = s.taboption('capabilities', form.ListValue, 'uni_count', _('Ethernet ports'));
		numericList(o, _('Keep the current value'), Array.from({ length: 16 }, function(x, i) {
			return [ i + 1, String(i + 1) ];
		}));
		describe(o, _('How many LAN ports (UNIs) the OLT sees. This can be more than the ONU really has.'), now.uni_count);

		o = s.taboption('capabilities', form.ListValue, 'veip_slot', _('VEIP slot'));
		o.value('', _('Automatic'));
		o.value('3', _('Slot 3 (0x0301)'));
		o.value('6', _('Slot 6 (0x0601)'));
		o.value('10', _('Slot 10 (0x0A01)'));
		o.default = '';
		describe(o, _('The number of the virtual port that the OLT attaches router services to. Automatic starts with slot 6 and changes to the slot that the OLT uses. Set it only if the OLT provisions no service on the VEIP.'));

		/* ITU-T G.988 9.1.2, ONU2-G OMCC version (Amd. 2, 2025) */
		o = s.taboption('capabilities', form.ListValue, 'omcc_version', _('OMCI version'));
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
		describe(o, _('The edition of the OMCI standard that the ONU follows. Extended messages carry more data at once. Some OLTs give a service only to the version of the original ONT.'), now.omcc_version);

		/* ITU-T G.988 9.1.1, ONU-G traffic management option */
		o = s.taboption('capabilities', form.ListValue, 'traffic_management_option', _('Upstream traffic management'));
		numericList(o, _('Keep the current value'), trafficOptions.map(function(name, value) { return [ value, name ]; }));
		describe(o, _('How the ONU says it orders upstream traffic. Priority: a higher queue goes first. Rate: each connection has its own rate limit.'), now.traffic_management_option);

		o = s.taboption('capabilities', form.Flag, 'dba_status_reporting', _('Report the queue length'));
		o.default = o.enabled;
		o.rmempty = false;
		describe(o, _('The ONU tells the OLT how much data waits to be sent (DBRu reports), so that the OLT can grant upstream bandwidth on demand. When off, the OLT estimates the need from the traffic, and uploads can start more slowly.'));

		/* omci.agent applies only the options present in UCI, and a flag
		 * left at its default would be removed: write them all. */
		o = s.taboption('agent', form.Flag, 'enabled', _('Answer the OLT (OMCI agent)'));
		o.default = o.enabled;
		o.rmempty = false;
		describe(o, _('The OLT sets up the internet service over OMCI. When off, the ONU does not answer and gets no service.'));

		o = s.taboption('agent', form.Flag, 'transmit', _('Laser'));
		o.default = o.enabled;
		o.rmempty = false;
		describe(o, _('When off, the ONU only listens and cannot register. Use this to measure the received power without disturbing the line.'));

		o = s.taboption('agent', form.ListValue, 'olt_profile', _('OLT profile'));
		profiles.forEach(function(p) { o.value(p[0], p[1]); });
		describe(o, _('Turns on workarounds for the OLTs of one vendor. Automatic follows the vendor that the OLT reports. Select a vendor only if the detection is wrong.'), now.olt_profile_effective_name);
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

		o = s.taboption('agent', form.Flag, 'permissive', _('Tolerate deviations from the standard'));
		o.default = o.enabled;
		o.rmempty = false;
		describe(o, _('Accepts requests that G.988 does not allow but some OLTs send: a change to an object that does not exist creates it, and reading one returns zeros. When off, the ONU answers such requests with an error.'));

		o = s.taboption('agent', form.Flag, 'fake_omci', _('Confirm unsupported requests'));
		o.default = o.disabled;
		o.rmempty = false;
		describe(o, _('Answers "success" to requests that the ONU cannot carry out, except for those that carry traffic. Turn it on only if the OLT stops the setup after such an error, as it hides real problems. Some OLT profiles do this on their own.'));

		o = s.taboption('agent', form.Flag, 'reboot', _('Let the OLT restart the ONU'));
		o.default = o.disabled;
		o.rmempty = false;
		describe(o, _('When off, the ONU refuses a restart request from the OLT.'));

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
