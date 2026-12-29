'use strict';
'require baseclass';
'require form';

return baseclass.extend({
	title: _('PON Optical Transceiver Plugin Configuration'),
	description: _('The xpon plugin collects the diagnostic values of the optical transceiver (SFF-8472): received and transmitted optical power, temperature, laser bias current and supply voltage. The source is the hwmon device of the PON interface (/sys/class/net/<device>/device/hwmon).'),

	addFormOptions(s) {
		let o;

		o = s.option(form.Flag, 'enable', _('Enable this plugin'));
		o.default = '0';

		o = s.option(form.Value, 'Device', _('PON interface'));
		o.default = 'pon0';
		o.placeholder = 'pon0';
		o.optional = true;
		o.depends('enable', '1');
	},

	configSummary(section) {
		return _('Monitoring the optical transceiver of %s').format(section.Device || 'pon0');
	}
});
