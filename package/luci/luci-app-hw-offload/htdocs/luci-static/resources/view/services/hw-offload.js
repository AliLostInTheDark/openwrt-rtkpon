'use strict';
'require view';
'require rpc';
'require poll';

const callStatus = rpc.declare({
	object: 'luci.hw-offload',
	method: 'status',
	expect: {}
});

function progressBar(pct, label) {
	const clamped = Math.max(0, Math.min(100, Math.round(pct)));
	return E('div', { 'class': 'cbi-progressbar', 'title': label },
		E('div', { 'style': 'width:%d%%'.format(clamped) })
	);
}

return view.extend({
	load: function() {
		return callStatus();
	},

	renderEngines: function(st) {
		const eth = st.ethernet || {};
		const ppe = eth.ppe || {};
		const c = ppe.counts || {};
		const wfo = st.wfo || {};
		const engines = wfo.engines || [];

		const header = E('tr', { 'class': 'tr table-titles' }, [
			E('th', { 'class': 'th' }, _('Hardware Engine')),
			E('th', { 'class': 'th' }, _('Architecture / Clock')),
			E('th', { 'class': 'th' }, _('Offloaded Hardware & Subsystems')),
			E('th', { 'class': 'th' }, _('State')),
			E('th', { 'class': 'th' }, _('Live Usage / Telemetry'))
		]);

		const ppeActive = eth.flow_offloading && eth.flow_offloading_hw;
		const ppeState = ppeActive ? _('Active (HW)') : (eth.flow_offloading ? _('Software Only') : _('Disabled'));
		const ppeUsage = ppe.available
			? '%d flows (DS %d / US %d) — IPv4: %d, IPv6: %d, PPPoE: %d, Bridge: %d, Mcast: %d%s'.format(
				ppe.installed || 0,
				ppe.ds_installed || 0,
				Math.max(0, (ppe.installed || 0) - (ppe.ds_installed || 0)),
				c.ipv4 || 0, c.ipv6 || 0, c.pppoe || 0, c.bridge || 0, c.mcast || 0,
				ppe.data_gem != null ? ' | GEM %d / T-CONT %d'.format(ppe.data_gem, ppe.data_tcont || 0) : '')
			: _('PPE debugfs unavailable');

		const rows = [
			E('tr', { 'class': 'tr' }, [
				E('td', { 'class': 'td', 'data-title': _('Hardware Engine') }, _('Cortina L2/L3 PPE')),
				E('td', { 'class': 'td', 'data-title': _('Architecture / Clock') }, _('ASIC Forwarding Engine (Line-Rate)')),
				E('td', { 'class': 'td', 'data-title': _('Offloaded Hardware & Subsystems'), 'style': 'overflow-wrap:anywhere;word-break:break-word;' },
					_('Ethernet (lan1-lan4) & GPON/xPON (pon0): IPv4/IPv6 NAT, Routing, PPPoE, L2 Bridge, Multicast')),
				E('td', { 'class': 'td', 'data-title': _('State') }, ppeState),
				E('td', { 'class': 'td', 'data-title': _('Live Usage / Telemetry'), 'style': 'overflow-wrap:anywhere;word-break:break-word;' }, ppeUsage)
			]),
			E('tr', { 'class': 'tr' }, [
				E('td', { 'class': 'td', 'data-title': _('Hardware Engine') }, _('Cortina L2/L3 Traffic Engine')),
				E('td', { 'class': 'td', 'data-title': _('Architecture / Clock') }, _('ASIC QoS / Policer Pipeline')),
				E('td', { 'class': 'td', 'data-title': _('Offloaded Hardware & Subsystems'), 'style': 'overflow-wrap:anywhere;word-break:break-word;' },
					_('GPON WAN (pon0) WRED AQM & LAN (lan1-lan4) L2 Ingress Rate Policer')),
				E('td', { 'class': 'td', 'data-title': _('State') }, _('Hardware Ready')),
				E('td', { 'class': 'td', 'data-title': _('Live Usage / Telemetry') },
					_('Configured via Ethernet & xPON tab (tc red / matchall police)'))
			])
		];

		engines.forEach(function(e) {
			const archClk = '%s%s%s'.format(
				e.arch || 'MIPS32',
				e.cp0_prid ? ' (' + e.cp0_prid + ')' : '',
				e.clk_mhz != null ? ' @ ' + e.clk_mhz + ' MHz' : '');
			const usageEl = E('div', {}, [
				progressBar(e.util_pct || 0, '%.1f%%'.format(e.util_pct || 0)),
				E('div', { 'style': 'font-size:0.85em;margin-top:3px;' },
					_('Uptime: %ds | HB: %d | Faults/Rec: %d/%d').format(
						Math.floor((e.uptime_ms || 0) / 1000),
						e.heartbeat || 0,
						e.faults || 0,
						e.recoveries || 0))
			]);

			rows.push(E('tr', { 'class': 'tr' }, [
				E('td', { 'class': 'td', 'data-title': _('Hardware Engine') }, 'Taurus ' + e.name),
				E('td', { 'class': 'td', 'data-title': _('Architecture / Clock'), 'style': 'overflow-wrap:anywhere;word-break:break-word;' }, archClk),
				E('td', { 'class': 'td', 'data-title': _('Offloaded Hardware & Subsystems'), 'style': 'overflow-wrap:anywhere;word-break:break-word;' },
					(e.role || '-') + ' — ' + (e.attached_hw || '-')),
				E('td', { 'class': 'td', 'data-title': _('State') }, e.state + (e.mode && e.mode !== '-' ? ' (' + e.mode + ')' : '')),
				E('td', { 'class': 'td', 'data-title': _('Live Usage / Telemetry') }, usageEl)
			]));
		});

		const nodes = [];
		if (st.reboot_required) {
			nodes.push(E('div', {
				'class': 'alert-message warning',
				'style': 'margin-bottom:10px;'
			}, _('A boot-only kernel module parameter (rtw89 fw_tx_mode) has changed. Use "Save, Apply & Reboot" in the Wireless tab to activate it.')));
		}
		nodes.push(E('table', { 'class': 'table' }, [header].concat(rows)));
		return E('div', {}, nodes);
	},

	renderRadios: function(st) {
		const wifi = st.wireless || {};
		const radios = wifi.radios || [];

		const radHeader = E('tr', { 'class': 'tr table-titles' }, [
			E('th', { 'class': 'th' }, _('Radio / Interface')),
			E('th', { 'class': 'th' }, _('PE Binding')),
			E('th', { 'class': 'th' }, _('State')),
			E('th', { 'class': 'th' }, _('OFDMA (DL / UL)')),
			E('th', { 'class': 'th' }, _('Offloaded (TX / RX)'))
		]);

		const radRows = radios.length
			? radios.map(function(r) {
				const iface = r.route_dev ? (r.phy + ' (' + r.route_dev + ')') : r.phy;
				const peParts = [];
				if (r.rx_owned)
					peParts.push('PE0 RX');
				if (r.tx_active)
					peParts.push('PE1 TX');
				const niMeta = [];
				if (r.slot != null)
					niMeta.push('Slot ' + r.slot);
				if (r.ni_vp != null)
					niMeta.push('VP ' + r.ni_vp);
				if (r.ni_cpu != null)
					niMeta.push('CPU ' + r.ni_cpu);
				const peBind = (peParts.length ? peParts.join(' + ') : _('Host Only'))
					+ (niMeta.length ? ' (' + niMeta.join(', ') + ')' : '');
				const stateLbl = r.attached
					? (r.running ? _('Attached / Running') : _('Attached (Stopped)'))
					: _('Detached');
				const ofdmaLbl = '%s / %s'.format(
					r.dl_ofdma != null ? r.dl_ofdma : '-',
					r.ul_ofdma != null ? r.ul_ofdma : '-');
				const pktLbl = 'TX: %s (A-MSDU %s) | RX: %s (UL Fwd %s)'.format(
					r.tx_ni_sent != null ? r.tx_ni_sent : '-',
					r.tx_amsdu != null ? r.tx_amsdu : '-',
					r.rx_cap != null ? r.rx_cap : '-',
					r.rx_ul_fwd != null ? r.rx_ul_fwd : '-');

				return E('tr', { 'class': 'tr' }, [
					E('td', { 'class': 'td', 'data-title': _('Radio / Interface') }, iface),
					E('td', { 'class': 'td', 'data-title': _('PE Binding'), 'style': 'overflow-wrap:anywhere;word-break:break-word;' }, peBind),
					E('td', { 'class': 'td', 'data-title': _('State') }, stateLbl),
					E('td', { 'class': 'td', 'data-title': _('OFDMA (DL / UL)') }, ofdmaLbl),
					E('td', { 'class': 'td', 'data-title': _('Offloaded (TX / RX)'), 'style': 'overflow-wrap:anywhere;word-break:break-word;' }, pktLbl)
				]);
			})
			: [E('tr', { 'class': 'tr placeholder' },
				E('td', { 'class': 'td', 'colspan': 5 }, _('No rtw89 wireless radios detected.'))
			)];

		return E('table', { 'class': 'table' }, [radHeader].concat(radRows));
	},

	renderFlows: function(st) {
		const ppe = (st.ethernet && st.ethernet.ppe) ? st.ethernet.ppe : {};
		const entries = ppe.entries || [];

		const header = E('tr', { 'class': 'tr table-titles' }, [
			E('th', { 'class': 'th' }, _('Index')),
			E('th', { 'class': 'th' }, _('Type / Dir')),
			E('th', { 'class': 'th' }, _('Protocol')),
			E('th', { 'class': 'th' }, _('Flow Tuple')),
			E('th', { 'class': 'th' }, _('PPPoE SID')),
			E('th', { 'class': 'th' }, _('Idle'))
		]);

		const rows = entries.length
			? entries.map(function(e) {
				return E('tr', { 'class': 'tr' }, [
					E('td', { 'class': 'td', 'data-title': _('Index') }, e.idx),
					E('td', { 'class': 'td', 'data-title': _('Type / Dir') }, e.dir),
					E('td', { 'class': 'td', 'data-title': _('Protocol') }, e.proto),
					E('td', { 'class': 'td', 'data-title': _('Flow Tuple'), 'style': 'overflow-wrap:anywhere;word-break:break-word;' }, e.tuple),
					E('td', { 'class': 'td', 'data-title': _('PPPoE SID') }, e.pppoe || '-'),
					E('td', { 'class': 'td', 'data-title': _('Idle') }, e.idle || '-')
				]);
			})
			: [E('tr', { 'class': 'tr placeholder' },
				E('td', { 'class': 'td', 'colspan': 6 }, _('No active hardware-offloaded PPE flows.'))
			)];

		return E('table', { 'class': 'table' }, [header].concat(rows));
	},

	render: function(st) {
		const self = this;
		const enginesBox = E('div', { 'id': 'hwo-engines' }, this.renderEngines(st));
		const radiosBox = E('div', { 'id': 'hwo-radios' }, this.renderRadios(st));
		const flowsBox = E('div', { 'id': 'hwo-flows' }, this.renderFlows(st));

		poll.add(function() {
			return callStatus().then(function(updated) {
				L.dom.content(enginesBox, self.renderEngines(updated));
				L.dom.content(radiosBox, self.renderRadios(updated));
				L.dom.content(flowsBox, self.renderFlows(updated));
			});
		}, 3);

		return E('div', {}, [
			E('h2', {}, _('Hardware Offload Status')),
			E('div', { 'class': 'cbi-section' }, [
				E('h3', {}, _('Hardware Offload Engines & Architecture')),
				enginesBox
			]),
			E('div', { 'class': 'cbi-section' }, [
				E('h3', {}, _('Wireless Radios & PE Binding (rtw89)')),
				radiosBox
			]),
			E('div', { 'class': 'cbi-section' }, [
				E('h3', {}, _('Active PPE Offloaded Flows (First 100)')),
				flowsBox
			])
		]);
	},

	handleSaveApply: null,
	handleSave: null,
	handleReset: null
});
