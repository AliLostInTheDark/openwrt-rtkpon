'use strict';
'require view';
'require form';
'require rpc';
'require ui';
'require poll';

const callStatus = rpc.declare({
	object: 'luci.hw-offload',
	method: 'status',
	expect: {}
});

const callApplyReboot = rpc.declare({
	object: 'luci.hw-offload',
	method: 'apply_reboot',
	expect: {}
});

const callCommit = rpc.declare({
	object: 'uci',
	method: 'commit',
	params: [ 'config' ]
});

function yn(v) {
	if (v === true)
		return _('Enabled');
	if (v === false)
		return _('Disabled');
	return '-';
}

return view.extend({
	load: function() {
		return callStatus();
	},

	renderSummary: function(st) {
		const wfo = st.wfo || {};
		const wifi = st.wireless || {};
		const rows = [
			[_('WFO Packet Engine (cortina-wfo)'), wfo.loaded ? _('Active (PE0 RX + PE1 TX)') : _('Module Not Loaded')],
			[_('rtw89 AP Scheduler'), wifi.loaded ? (wifi.fw_tx_mode ? _('FW TX Mode') : _('Host TX Mode')) : _('Module Not Loaded')],
			[_('rtw89 Flags'), wifi.loaded ? 'TX Power Limit Bypass: %s | PS Mode Disabled: %s'.format(yn(wifi.disable_txpwr_lmt), yn(wifi.disable_ps_mode)) : '-']
		];

		const parts = [];
		if (st.reboot_required) {
			parts.push(E('div', {
				'class': 'alert-message warning',
				'style': 'margin-bottom:10px;'
			}, _('The boot-only rtw89 parameter fw_tx_mode has changed. Use "Save, Apply & Reboot" below to activate it.')));
		}
		parts.push(E('table', { 'class': 'table' }, rows.map(function(r) {
			return E('tr', { 'class': 'tr' }, [
				E('td', { 'class': 'td left', 'width': '33%', 'data-title': _('Property') }, r[0]),
				E('td', { 'class': 'td left', 'data-title': r[0], 'style': 'overflow-wrap:anywhere;word-break:break-word;' }, r[1])
			]);
		})));
		return E('div', {}, parts);
	},

	render: function(st) {
		const summaryBox = E('div', { 'id': 'hwo-wifi-summary' }, this.renderSummary(st));

		const m = new form.Map('hw_offload', _('Wireless Offload (WFO & rtw89)'),
			_('Shows the Taurus PE0/PE1 Wi-Fi Packet Offload (cortina-wfo) and controls the rtw89 firmware TX and OFDMA parameters.'));

		const r = m.section(form.NamedSection, 'main', 'offload', _('rtw89 Wireless Driver'));
		r.anonymous = true;

		r.option(form.Flag, 'rtw89_fw_tx_mode', _('rtw89 Firmware TX Mode (fw_tx_mode)'),
			_('Boot-time module parameter for rtw89_core. Required for AP scheduler/OFDMA. Requires reboot to take effect.'));
		r.option(form.Flag, 'rtw89_disable_txpwr_lmt', _('Disable Regulatory TX Power Cap (disable_txpwr_lmt)'));
		r.option(form.Flag, 'rtw89_disable_ps_mode', _('Disable Power-Save Mode (disable_ps_mode)'));

		let o = r.option(form.ListValue, 'rtw89_dl_ofdma', _('Downlink OFDMA (DL OFDMA)'),
			_('Controls rtw89 downlink OFDMA scheduling at runtime.'));
		o.value('', _('Unchanged'));
		o.value('0', _('Disabled'));
		o.value('1', _('Enabled'));

		o = r.option(form.ListValue, 'rtw89_ul_ofdma', _('Uplink OFDMA (UL OFDMA)'),
			_('Controls rtw89 uplink OFDMA scheduling at runtime.'));
		o.value('', _('Unchanged'));
		o.value('0', _('Disabled'));
		o.value('1', _('Enabled'));

		const applyRebootBtn = E('button', {
			'class': 'btn cbi-button-apply',
			'click': ui.createHandlerFn(this, function() {
				return m.save().then(function() {
					return callCommit('hw_offload');
				}).then(function() {
					return callApplyReboot();
				}).then(function() {
					ui.addNotification(null, E('p', _('Settings saved. Rebooting device...')), 'info');
				});
			})
		}, _('Save, Apply & Reboot'));

		poll.add(L.bind(function() {
			return callStatus().then(L.bind(function(updated) {
				L.dom.content(summaryBox, this.renderSummary(updated));
			}, this));
		}, this), 3);

		return m.render().then(function(formEl) {
			return E('div', {}, [
				E('div', { 'class': 'cbi-section' }, [
					E('h3', {}, _('Live Wireless Offload Status')),
					summaryBox
				]),
				formEl,
				E('div', { 'class': 'cbi-section', 'style': 'text-align:right;margin:12px 0 24px;' }, applyRebootBtn)
			]);
		});
	}
});
