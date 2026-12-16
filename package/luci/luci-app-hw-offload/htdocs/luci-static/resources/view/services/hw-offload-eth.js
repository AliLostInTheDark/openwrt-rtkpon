'use strict';
'require view';
'require form';
'require rpc';
'require poll';

const callStatus = rpc.declare({
	object: 'luci.hw-offload',
	method: 'status',
	expect: {}
});

return view.extend({
	load: function() {
		return callStatus();
	},

	renderSummary: function(st) {
		const eth = st.ethernet || {};
		const ppe = eth.ppe || {};
		const c = ppe.counts || {};
		const rows = [
			[_('PPE Hardware Offload'), (eth.flow_offloading && eth.flow_offloading_hw) ? _('Active (HW)') : (eth.flow_offloading ? _('Software Only') : _('Disabled'))],
			[_('Packet Steering (RPS / XPS)'), eth.packet_steering ? _('Enabled') : _('Disabled')],
			[_('Installed Flows'), ppe.available ? '%d total (DS %d / US %d)'.format(ppe.installed || 0, ppe.ds_installed || 0, Math.max(0, (ppe.installed || 0) - (ppe.ds_installed || 0))) : _('Unavailable')],
			[_('Protocol Breakdown'), ppe.available ? 'IPv4: %d | IPv6: %d | PPPoE: %d | L2 Bridge: %d | Multicast: %d'.format(c.ipv4 || 0, c.ipv6 || 0, c.pppoe || 0, c.bridge || 0, c.mcast || 0) : '-'],
			[_('GPON Data GEM / T-CONT'), ppe.data_gem != null ? 'GEM %d / T-CONT %d'.format(ppe.data_gem, ppe.data_tcont || 0) : '-']
		];
		return E('table', { 'class': 'table' }, rows.map(function(r) {
			return E('tr', { 'class': 'tr' }, [
				E('td', { 'class': 'td left', 'width': '33%', 'data-title': _('Property') }, r[0]),
				E('td', { 'class': 'td left', 'data-title': r[0], 'style': 'overflow-wrap:anywhere;word-break:break-word;' }, r[1])
			]);
		}));
	},

	render: function(st) {
		const summaryBox = E('div', { 'id': 'hwo-eth-summary' }, this.renderSummary(st));

		const m = new form.Map('hw_offload', _('Ethernet & xPON Hardware Offload'),
			_('Controls Cortina L2/L3 PPE flow offloading, CPU packet steering, GPON WAN Hardware WRED (L3 TE), and LAN ingress policing (L2 TE).'));

		const s = m.section(form.NamedSection, 'main', 'offload', _('PPE & Steering'));
		s.anonymous = true;

		s.option(form.Flag, 'eth_ppe_hw', _('Ethernet / PON Hardware PPE Offload'),
			_('Toggles firewall4 hardware flow offloading (IPv4/IPv6 routing, NAT, PPPoE, L2TP/PPTP, DS-Lite/6rd, L2 bridge). Applied immediately.'));

		s.option(form.Flag, 'packet_steering', _('Packet Steering (RPS / XPS)'),
			_('Spreads non-offloaded RX/TX packets across all Cortex-A55 cores.'));

		const q = m.section(form.NamedSection, 'main', 'offload', _('Hardware QoS (Cortina L2/L3 Traffic Engine)'));
		q.anonymous = true;

		q.option(form.Flag, 'wan_wred_enable', _('GPON WAN Hardware WRED (pon0)'),
			_('Offloads RED active queue management to Cortina L3 TE while keeping PPE flow offload active.'));

		let o = q.option(form.Value, 'wan_wred_min', _('WRED Min Threshold (bytes)'));
		o.datatype = 'uinteger';
		o.placeholder = '8192';
		o.depends('wan_wred_enable', '1');

		o = q.option(form.Value, 'wan_wred_max', _('WRED Max Threshold (bytes)'));
		o.datatype = 'uinteger';
		o.placeholder = '32768';
		o.depends('wan_wred_enable', '1');

		o = q.option(form.Value, 'wan_wred_prob', _('WRED Drop Probability (0.01 - 1.0)'));
		o.placeholder = '0.1';
		o.datatype = 'and(ufloat,range(0.01,1))';
		o.depends('wan_wred_enable', '1');

		o = q.option(form.ListValue, 'lan_policer_port', _('LAN Ingress Hardware Policer Port'),
			_('Offloads ingress rate policing to Cortina L2 TE on the selected LAN port.'));
		o.value('', _('Disabled'));
		o.value('lan1', 'lan1');
		o.value('lan2', 'lan2');
		o.value('lan3', 'lan3');
		o.value('lan4', 'lan4 (2.5G)');

		o = q.option(form.Value, 'lan_policer_rate', _('LAN Policer Rate (Mbit/s)'));
		o.datatype = 'uinteger';
		o.placeholder = '100';
		o.depends({ lan_policer_port: '', '!reverse': true });

		o = q.option(form.Value, 'lan_policer_burst', _('LAN Policer Burst (KB)'));
		o.datatype = 'uinteger';
		o.placeholder = '32';
		o.depends({ lan_policer_port: '', '!reverse': true });

		poll.add(L.bind(function() {
			return callStatus().then(L.bind(function(updated) {
				L.dom.content(summaryBox, this.renderSummary(updated));
			}, this));
		}, this), 3);

		return m.render().then(function(formEl) {
			return E('div', {}, [
				E('div', { 'class': 'cbi-section' }, [
					E('h3', {}, _('Live Ethernet & xPON Offload Status')),
					summaryBox
				]),
				formEl
			]);
		});
	}
});
