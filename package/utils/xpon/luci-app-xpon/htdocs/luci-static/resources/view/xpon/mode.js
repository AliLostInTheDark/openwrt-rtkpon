'use strict';
'require view';
'require form';
'require uci';
'require ui';
'require xpon.mode as ponmode';
'require xpon.widgets as widgets';

/* A mode in a box: its name and whether it runs, then what sets the two apart. */
function card(name, active, facts) {
	return E('span', {}, [
		E('div', { 'class': 'xpon-bar' }, [
			E('strong', {}, name),
			active ? E('span', { 'class': 'xpon-led xpon-ok' }, _('Active')) :
				E('span', { 'class': 'xpon-led xpon-warn' }, _('Active after restart'))
		]),
		widgets.rows([ _('Standard'), _('Management'), _('Line rate'), _('Authentication') ].map(function(title, i) {
			return widgets.row(title, facts[i]);
		}))
	]);
}

return view.extend({
	load: function() {
		return Promise.all([ uci.load('xpon'), widgets.style() ]);
	},

	render: function() {
		var epon = uci.get('xpon', 'main', 'mode') == 'epon', m, s, o;

		m = new form.Map('xpon', _('PON Mode'),
			_('Selects the access technology of the PON interface. It has to match the OLT of the service provider and takes effect after a restart.'));
		s = m.section(form.NamedSection, 'main', 'xpon');
		o = s.option(form.ListValue, 'mode', _('Access mode'));
		o.widget = 'radio';
		o.orientation = 'vertical';
		o.value('gpon', card(_('GPON'), !epon,
			[ 'ITU-T G.984, G.988', 'OMCI', _('2.488 Gbit/s downstream, 1.244 Gbit/s upstream'), _('Serial number, PLOAM password, LOID') ]));
		o.value('epon', card(_('EPON'), epon,
			[ 'IEEE 802.3ah, CTC', 'OAM', _('1.25 Gbit/s downstream and upstream'), _('MAC address, LOID') ]));
		o.default = 'gpon';
		this.map = m;
		return widgets.form(m, function(node) { node.classList.add('xpon-modes'); });
	},

	handleSave: null,
	handleReset: null,

	handleSaveApply: function() {
		var map = this.map;

		return map.parse().then(function() {
			var mode = map.data.get('xpon', 'main', 'mode') == 'epon' ? 'epon' : 'gpon';

			ponmode.confirmSwitch(mode);
		});
	},

	addFooter: function() {
		/* One action: store the mode and reboot. */
		return E('div', { 'class': 'xpon-page' }, E('div', { 'class': 'xpon-panel xpon-strip' }, [
			E('p', {}, _('Changing the mode restarts the device. If the mode does not match the OLT, no service is available.')),
			E('button', {
				'class': 'btn cbi-button-action important',
				'click': ui.createHandlerFn(this, 'handleSaveApply')
			}, _('Save and reboot'))
		]));
	}
});
