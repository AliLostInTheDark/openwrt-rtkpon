'use strict';
'require view';
'require form';
'require rpc';
'require ui';
'require poll';

const callStatus = rpc.declare({
	object: 'luci.pppoe-halfbridge',
	method: 'status',
	expect: {}
});

const callClearLeases = rpc.declare({
	object: 'luci.pppoe-halfbridge',
	method: 'clear_leases',
	expect: {}
});

function formatDuration(sec) {
	if (!sec || sec <= 0)
		return _('Expired');
	const h = Math.floor(sec / 3600);
	const m = Math.floor((sec % 3600) / 60);
	const s = sec % 60;
	return '%dh %dm %ds'.format(h, m, s);
}

return view.extend({
	load: function() {
		return callStatus();
	},

	renderStatusTable: function(st) {
		const rows = [
			[_('State'), st.state || _('Unknown')],
			[_('PPPoE Address'), st.wan_ip || '-'],
			[_('ISP Gateway'), st.isp_gateway || '-'],
			[_('Gateway on %s').format(st.lan_iface || 'lan1'), st.gateway || '192.0.2.1'],
			[_('Routed Subnet'), st.routed_subnet || _('None (PPPoE address only)')],
			[_('IPv6 Prefix (PD)'), st.wan6_prefix || _('None')],
			[_('DHCPv4 Server (nbdhcpd)'), st.dhcp_running ? _('Running') : _('Stopped')],
			[_('DHCPv6-PD / RA (nbdhcp6d)'), st.dhcp6_running ? _('Running') : _('Stopped')]
		];

		return E('table', { 'class': 'table' },
			rows.map(function(row) {
				return E('tr', { 'class': 'tr' }, [
					E('td', { 'class': 'td left', 'width': '33%', 'data-title': _('Property') }, row[0]),
					E('td', { 'class': 'td left', 'data-title': row[0], 'style': 'overflow-wrap:anywhere;word-break:break-word;' }, row[1])
				]);
			})
		);
	},

	renderLeaseTable: function(leases) {
		const header = E('tr', { 'class': 'tr table-titles' }, [
			E('th', { 'class': 'th' }, _('Host Name')),
			E('th', { 'class': 'th' }, _('MAC Address')),
			E('th', { 'class': 'th' }, _('IP Address')),
			E('th', { 'class': 'th' }, _('Expires')),
			E('th', { 'class': 'th' }, _('Static'))
		]);

		const body = (leases && leases.length)
			? leases.map(function(l) {
				return E('tr', { 'class': 'tr' }, [
					E('td', { 'class': 'td', 'data-title': _('Host Name'), 'style': 'overflow-wrap:anywhere;word-break:break-word;' }, l.hostname || '*'),
					E('td', { 'class': 'td', 'data-title': _('MAC Address') }, (l.mac || '').toUpperCase()),
					E('td', { 'class': 'td', 'data-title': _('IP Address') }, l.ip || '-'),
					E('td', { 'class': 'td', 'data-title': _('Expires') }, formatDuration(l.expires)),
					E('td', { 'class': 'td', 'data-title': _('Static') }, l.pinned ? _('Yes') : _('No'))
				]);
			})
			: [E('tr', { 'class': 'tr placeholder' },
				E('td', { 'class': 'td', 'colspan': 5 }, _('No active IPv4 half-bridge leases.'))
			)];

		return E('table', { 'class': 'table' }, [header].concat(body));
	},

	renderLease6Table: function(leases6) {
		const header = E('tr', { 'class': 'tr table-titles' }, [
			E('th', { 'class': 'th' }, _('Delegated Prefix')),
			E('th', { 'class': 'th' }, _('Router Link-Local')),
			E('th', { 'class': 'th' }, _('DUID')),
			E('th', { 'class': 'th' }, _('Expires')),
			E('th', { 'class': 'th' }, _('Static'))
		]);

		const body = (leases6 && leases6.length)
			? leases6.map(function(l) {
				return E('tr', { 'class': 'tr' }, [
					E('td', { 'class': 'td', 'data-title': _('Delegated Prefix') }, l.prefix || '-'),
					E('td', { 'class': 'td', 'data-title': _('Router Link-Local'), 'style': 'overflow-wrap:anywhere;word-break:break-word;' }, l.link_local || '-'),
					E('td', { 'class': 'td', 'data-title': _('DUID'), 'style': 'overflow-wrap:anywhere;word-break:break-word;' }, l.duid || '-'),
					E('td', { 'class': 'td', 'data-title': _('Expires') }, formatDuration(l.expires)),
					E('td', { 'class': 'td', 'data-title': _('Static') }, l.pinned ? _('Yes') : _('No'))
				]);
			})
			: [E('tr', { 'class': 'tr placeholder' },
				E('td', { 'class': 'td', 'colspan': 5 }, _('No active IPv6-PD half-bridge leases.'))
			)];

		return E('table', { 'class': 'table' }, [header].concat(body));
	},

	render: function(st) {
		const self = this;
		const statusContainer = E('div', { 'id': 'hb-status' }, this.renderStatusTable(st));
		const leaseContainer = E('div', { 'id': 'hb-leases' }, this.renderLeaseTable(st.leases));
		const lease6Container = E('div', { 'id': 'hb-leases6' }, this.renderLease6Table(st.leases6));

		const m = new form.Map('pppoe_halfbridge', _('PPPoE Half-Bridge Configuration'),
			_('Terminates PPPoE on the ONT with hardware L3/PPPoE acceleration and leases the public /32 IPv4 address (and IPv6 prefix via DHCPv6-PD) to a downstream router using standalone nbdhcpd/nbdhcp6d daemons.'));

		const s = m.section(form.NamedSection, 'main', 'halfbridge', _('Settings'));
		s.anonymous = true;

		s.option(form.Flag, 'enabled', _('Enable PPPoE Half-Bridge'));

		let o = s.option(form.Value, 'wan_iface', _('WAN Interface'));
		o.default = 'wan';
		o.rmempty = false;

		o = s.option(form.Value, 'lan_iface', _('Downstream LAN Interface'));
		o.default = 'lan1';
		o.rmempty = false;

		o = s.option(form.Value, 'gateway', _('Point-to-Point Gateway'));
		o.datatype = 'ip4addr';
		o.default = '192.0.2.1';
		o.rmempty = false;

		o = s.option(form.ListValue, 'lease_time', _('Lease Time'));
		o.value('2m', _('2 minutes'));
		o.value('5m', _('5 minutes'));
		o.value('15m', _('15 minutes'));
		o.value('1h', _('1 hour'));
		o.default = '5m';

		o = s.option(form.Value, 'routed_subnet', _('Routed Subnet (optional)'),
			_('Optional ISP-routed IPv4 CIDR (e.g. 203.0.113.0/29) routed to the downstream LAN port.'));
		o.datatype = 'cidr4';
		o.rmempty = true;

		function updateAll(updated) {
			L.dom.content(statusContainer, self.renderStatusTable(updated));
			L.dom.content(leaseContainer, self.renderLeaseTable(updated.leases));
			L.dom.content(lease6Container, self.renderLease6Table(updated.leases6));
		}

		const clearBtn = E('button', {
			'class': 'btn cbi-button-reset',
			'click': ui.createHandlerFn(this, function() {
				return callClearLeases().then(function() {
					return callStatus().then(updateAll);
				});
			})
		}, _('Clear Leases & Pins'));

		poll.add(function() {
			return callStatus().then(updateAll);
		}, 5);

		return m.render().then(function(formEl) {
			return E('div', {}, [
				E('div', { 'class': 'cbi-section' }, [
					E('h3', {}, _('PPPoE Half-Bridge Status')),
					statusContainer
				]),
				E('div', { 'class': 'cbi-section' }, [
					E('h3', {}, _('IPv4 DHCP Lease Table (nbdhcpd)')),
					leaseContainer,
					E('div', { 'class': 'cbi-section-actions', 'style': 'margin-top:12px;text-align:right;' }, clearBtn)
				]),
				E('div', { 'class': 'cbi-section' }, [
					E('h3', {}, _('IPv6 Prefix Delegation Leases (nbdhcp6d)')),
					lease6Container
				]),
				formEl
			]);
		});
	}
});
