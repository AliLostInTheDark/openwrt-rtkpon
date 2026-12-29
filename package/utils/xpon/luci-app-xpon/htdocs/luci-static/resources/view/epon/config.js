'use strict';
'require view';
'require form';
'require uci';
'require xpon.widgets as widgets';

/* Field limits follow epon-oamd's buffers (src/epon-oamd.c, struct oam). */
function limitLength(o, max) {
	var renderWidget = o.renderWidget;

	o.renderWidget = function() {
		var node = renderWidget.apply(this, arguments);
		var input = node.querySelector ? node.querySelector('input') : null;

		if (input)
			input.setAttribute('maxlength', max);
		return node;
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

function hexField(o, digits) {
	limitLength(o, digits);
	o.validate = function(section_id, value) {
		return !value || new RegExp('^[0-9a-fA-F]{' + digits + '}$').test(value) ||
			_('%d hexadecimal digits').format(digits);
	};
}

return view.extend({
	load: function() {
		return Promise.all([ uci.load('epon'), widgets.style() ]);
	},

	render: function() {
		var m, s, o;

		m = new form.Map('epon', _('EPON OAM Configuration'),
			_('IEEE 802.3ah OAM and China Telecom (CTC) extended OAM settings. Each option shows when a saved change takes effect.'));
		s = m.section(form.NamedSection, 'main', 'epon', _('Authentication'));
		o = s.option(form.Flag, 'enabled', _('Enable IEEE 802.3ah OAM'),
			_('Responds to the OAM discovery and provisioning of the OLT. Without OAM, the MPCP registration completes, but the service remains down.'));
		o.default = '1';
		o = s.option(form.Flag, 'active_discovery', _('Active OAM discovery'),
			_('Initiates the OAM discovery (active mode) instead of waiting for the OLT (passive mode). Enable it only if the discovery does not complete after the MPCP registration.'));
		o.default = '0';
		o = s.option(form.Value, 'onu_mac', _('ONU MAC address'),
			_('MAC address used in the MPCP registration of LLID 0. Leave empty to use the factory MAC address. Changes take effect at the next MPCP registration.'));
		o.datatype = 'macaddr';
		limitLength(o, 17);
		o = s.option(form.Value, 'loid', _('LOID'),
			_('Logical ONU ID as provisioned on the OLT. Up to 24 ASCII characters.'));
		asciiField(o, 24);
		o = s.option(form.Value, 'loid_password', _('LOID password'),
			_('Password of the logical ONU ID. Up to 12 ASCII characters.'));
		o.password = true;
		asciiField(o, 12);

		s = m.section(form.NamedSection, 'main', 'epon', _('LAN VLAN'));
		o = s.option(form.ListValue, 'vlan_mode', _('VLAN mode'),
			_('OLT managed: the CTC port VLAN mode set by the OLT applies. Transparent: frames are forwarded unmodified. Tagged: the VLAN tag below is added upstream and removed downstream.'));
		o.value('olt', _('OLT managed'));
		o.value('transparent', _('Transparent'));
		o.value('tag', _('Tagged'));
		o.default = 'olt';
		o = s.option(form.Value, 'vlan_id', _('VLAN ID'));
		o.datatype = 'range(1,4094)';
		o.depends('vlan_mode', 'tag');

		s = m.section(form.NamedSection, 'main', 'epon', _('ONU identification'),
			_('Reported to the OLT in the CTC attribute ONU Serial Number. Leave empty to use the default values.'));
		o = s.option(form.Value, 'vendor_id', _('Vendor ID'), _('Up to 4 ASCII characters.'));
		asciiField(o, 4);
		o = s.option(form.Value, 'model', _('Model'), _('Up to 4 ASCII characters.'));
		asciiField(o, 4);
		o = s.option(form.Value, 'hardware_version', _('Hardware version'), _('Up to 8 ASCII characters.'));
		asciiField(o, 8);
		o = s.option(form.Value, 'software_version', _('Software version'), _('Up to 16 ASCII characters.'));
		asciiField(o, 16);
		o = s.option(form.Value, 'extended_model', _('Extended model'),
			_('Reported with CTC OAM version 3.0. Up to 16 ASCII characters.'));
		asciiField(o, 16);

		s = m.section(form.NamedSection, 'main', 'epon', _('Emulated ONU identification'),
			_('OAM identifiers of the ONU that this device replaces. Leave empty to report the identifiers of this device.'));
		o = s.option(form.Value, 'oam_oui', _('OAM OUI'), _('6 hexadecimal digits, for example b48618.'));
		hexField(o, 6);
		o = s.option(form.Value, 'oam_vendor_info', _('OAM vendor-specific information'), _('8 hexadecimal digits.'));
		hexField(o, 8);
		o = s.option(form.Value, 'chipset_id', _('CTC Chipset ID'), _('16 hexadecimal digits.'));
		hexField(o, 16);

		s = m.section(form.NamedSection, 'main', 'epon', _('VSOL inter-authentication'),
			_('Shared secret from which VSOL OLTs derive the authentication key, together with the ONU MAC address. Leave empty unless the OLT requires it.'));
		o = s.option(form.Value, 'interauth_secret', _('Shared secret'), _('Up to 64 ASCII characters.'));
		o.password = true;
		asciiField(o, 64);

		s = m.section(form.NamedSection, 'main', 'epon', _('Logging'));
		o = s.option(form.ListValue, 'debug', _('Log level'),
			_('Normal: state transitions and errors. Debug: additionally unsupported requests of the OLT, churning key updates and VLAN changes.'));
		o.value('0', _('Normal'));
		o.value('1', _('Debug'));

		/*
		 * procd restarts epon-oamd when its command line changes, which every
		 * option but the ONU MAC is on; init writes that one to the MAC.
		 */
		m.children.forEach(function(section) {
			section.children.forEach(function(option) {
				widgets.annotate(option, option.option == 'onu_mac' ? 'next' : 'drop');
			});
		});

		return widgets.form(m, function(node) {
			widgets.legend(node, [ 'next', 'drop' ]);
		});
	}
});
