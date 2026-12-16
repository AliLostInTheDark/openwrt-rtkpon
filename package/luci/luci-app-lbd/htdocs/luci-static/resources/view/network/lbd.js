'use strict';
'require view';
'require form';
'require rpc';
'require poll';

const callStatus = rpc.declare({
	object: 'luci.lbd',
	method: 'status',
	expect: {}
});

return view.extend({
	load: function() {
		return callStatus();
	},

	renderPortTable: function(st) {
		const header = E('tr', { 'class': 'tr table-titles' }, [
			E('th', { 'class': 'th' }, _('Port')),
			E('th', { 'class': 'th' }, _('Status')),
			E('th', { 'class': 'th' }, _('Loop Origin')),
			E('th', { 'class': 'th' }, _('Recovery In')),
			E('th', { 'class': 'th' }, _('Loop Events'))
		]);

		const ports = (st && st.ports) ? st.ports : [];
		const rows = ports.length
			? ports.map(function(p) {
				return E('tr', { 'class': 'tr' }, [
					E('td', { 'class': 'td', 'data-title': _('Port') }, p.name || '-'),
					E('td', { 'class': 'td', 'data-title': _('Status') }, p.looped ? _('Loop Detected (Disabled)') : _('Normal')),
					E('td', { 'class': 'td', 'data-title': _('Loop Origin') }, p.origin || '-'),
					E('td', { 'class': 'td', 'data-title': _('Recovery In') }, p.looped ? (p.recover_in > 0 ? '%ds'.format(p.recover_in) : _('Manual')) : '-'),
					E('td', { 'class': 'td', 'data-title': _('Loop Events') }, String(p.loop_count || 0))
				]);
			})
			: [E('tr', { 'class': 'tr placeholder' },
				E('td', { 'class': 'td', 'colspan': 5 },
					st && st.enabled ? _('Waiting for daemon status...') : _('Loopback detection is disabled.'))
			)];

		return E('table', { 'class': 'table' }, [header].concat(rows));
	},

	render: function(st) {
		const self = this;
		const statusContainer = E('div', { 'id': 'lbd-status' }, this.renderPortTable(st));

		const m = new form.Map('lbd', _('L2 Loopback Detection'),
			_('Sends periodic Layer 2 probe frames on monitored LAN ports and temporarily disables any port where a loop is detected.'));

		const s = m.section(form.NamedSection, 'main', 'lbd', _('Settings'));
		s.anonymous = true;

		s.option(form.Flag, 'enabled', _('Enable Loopback Detection'));

		let o = s.option(form.DynamicList, 'interface', _('Monitored Ports'));
		o.default = ['lan1', 'lan2', 'lan3', 'lan4'];
		o.rmempty = false;

		o = s.option(form.Value, 'interval', _('Probe Interval (seconds)'));
		o.datatype = 'range(1,300)';
		o.default = '5';

		o = s.option(form.Value, 'recovery_time', _('Auto-Recovery Time (seconds)'),
			_('Time before a disabled port is re-enabled automatically. Set to 0 to keep the port disabled until the lbd service is restarted.'));
		o.datatype = 'range(0,86400)';
		o.default = '60';

		o = s.option(form.Value, 'ethertype', _('Probe EtherType'));
		o.datatype = 'and(hex,range(0x600,0xffff))';
		o.default = '0x9000';

		poll.add(function() {
			return callStatus().then(function(updated) {
				L.dom.content(statusContainer, self.renderPortTable(updated));
			});
		}, 5);

		return m.render().then(function(formEl) {
			return E('div', {}, [
				E('div', { 'class': 'cbi-section' }, [
					E('h3', {}, _('Port Status')),
					statusContainer
				]),
				formEl
			]);
		});
	}
});
