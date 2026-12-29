'use strict';
'require view';
'require poll';
'require fs';
'require uci';
'require ui';
'require xpon.history as history';
'require xpon.ports as ports';
'require xpon.widgets as widgets';

var DEV = '/sys/class/net/pon0/device/';
var ROGUE = '/etc/xpon-rogue';

var authReasons = {
	1: _('LOID does not exist on the OLT'),
	2: _('LOID password incorrect'),
	3: _('LOID already in use (conflict)')
};

function text(value) {
	return value == null || value === '' ? '-' : String(value);
}

/* epon_state is "key=value" words over a few lines. */
function parseState(raw) {
	var state = {};

	String(raw || '').split(/\s+/).forEach(function(word) {
		var i = word.indexOf('=');
		if (i > 0)
			state[word.substring(0, i)] = word.substring(i + 1);
	});
	return state;
}

function oamText(s) {
	switch (s.oam) {
	case 'send_any': return _('Up');
	case 'send_local_remote': return _('Discovery in progress');
	default: return s.registered ? _('Waiting for the OLT') : _('Down');
	}
}

function authText(s) {
	switch (s.auth) {
	case 'ok': return _('Accepted');
	case 'sent': return _('Sent, waiting for the OLT');
	case 'failed': return _('Rejected: %s').format(authReasons[s.auth_fail_reason] || _('unknown reason'));
	default: return _('Not requested by the OLT');
	}
}

function vlanText(s) {
	var modes = [ _('Transparent'), _('Tagged'), _('Translation'), _('N:1 aggregation'), _('Trunk') ];
	var olt = (modes[s.vlan_mode] || '-') + (s.vlan_mode ? ', VLAN %d'.format(s.vlan_default) : '');

	if (s.vlan_override && s.vlan_override != 'olt')
		return _('%s (requested by the OLT: %s)').format(s.vlan_override == 'tag' ? _('Tagged, set locally') : _('Transparent, set locally'), olt);
	return olt;
}

/* Bring-up order: light, MPCP registration, OAM discovery, LOID check, service. */
var bringUp = [
	[ _('Signal'), _('Optical signal') ], [ _('MPCP'), _('Registration') ],
	[ _('OAM'), _('Discovery') ], [ _('Authentication'), _('LOID') ], [ _('Service'), _('Up') ]
];

function stage(s, hw) {
	if (hw.signal != '1')
		return [ 0, true, _('Loss of signal (LOS): no optical signal from the OLT. Check the fibre and the connectors.') ];
	if (!(+hw.registered & 1))
		return hw.nack_silent == '1' ?
			[ 1, true, _('Registration rejected by the OLT (REGISTER with NACK). The ONU retries after 60 s.') ] :
			[ 1, false, _('Optical signal present. MPCP registration in progress.') ];
	if (s.oam != 'send_any')
		return [ 2, false, _('MPCP registration completed. OAM discovery in progress.') ];
	if (s.auth == 'failed')
		return [ 3, true, _('LOID authentication rejected by the OLT: %s.').format(authReasons[s.auth_fail_reason] || _('unknown reason')) ];
	if (s.auth == 'sent')
		return [ 3, false, _('LOID sent. Waiting for the authentication result of the OLT.') ];
	return [ 4, false, _('OAM link established with OLT %s. The service is up.').format(text(s.olt_mac)) ];
}

/* bosa_ddm: SFF-8472 values in nW, uA, uV and m°C. */
function gauges(ddm, limits) {
	return [ {
		title: _('Received optical power'), wavelength: '1490 nm', value: widgets.dbm(ddm.rx_nw), limits: limits.rx,
		unit: 'dBm', digits: 2, min: -30, max: 0, safe: [ -25, -5 ], hard: [ -27, -3 ],
		note: _('Receiver: -27 to -3 dBm (1000BASE-PX20+)'), empty: _('Loss of signal'), emptyBad: true
	}, {
		title: _('Transmitted optical power'), wavelength: '1310 nm', value: widgets.dbm(ddm.tx_nw), limits: limits.tx,
		unit: 'dBm', digits: 2, min: -4, max: 6, safe: [ -0.5, 3.5 ], hard: [ -1, 4 ],
		note: _('Average launch power: -1 to 4 dBm (1000BASE-PX20)'), empty: _('Transmitter off')
	} ];
}

function ponPort(st, light) {
	var level = widgets.level(light[0]);
	var detail = light.map(function(g, i) {
		return g.value == null ? g.empty : '%s %s dBm'.format(i ? 'TX' : 'RX', g.value.toFixed(2));
	}).join(', ');

	if (st[1])
		return { detail: detail, tone: 'bad', state: st[0] == 0 ? _('Loss of signal') : _('Registration rejected') };
	if (st[0] < 4)
		return { detail: detail, tone: 'warn', state: _('Registration in progress') };
	return level[1] == 'xpon-ok' ? { detail: detail, tone: 'ok', state: _('Online') } :
		{ detail: detail, tone: 'warn', state: level[0] };
}

return view.extend({
	load: function() {
		return Promise.all([
			uci.load('xpon'),
			L.resolveDefault(fs.read('/var/run/epon-oamd.json'), null),
			L.resolveDefault(fs.read('/sys/class/net/pon0/device/epon_state'), null),
			L.resolveDefault(fs.read('/sys/class/net/pon0/device/bosa_ddm'), null),
			L.resolveDefault(fs.read(DEV + 'allow_tx'), null),
			L.resolveDefault(fs.read(DEV + 'tx_hold'), null),	/* 5 */
			L.resolveDefault(fs.stat(ROGUE), null),
			widgets.limits(),
			ports.devices(),
			ports.model(),
			widgets.style()
		]);
	},

	/* The OLT's CTC TX power control (0x00A1) can hold the laser off. */
	handleRelease: function(ev) {
		return L.resolveDefault(fs.remove(ROGUE), null).then(function() {
			return fs.write(DEV + 'tx_hold', '0');
		}).then(function() {
			ui.addNotification(null, E('p', _('The transmitter has been enabled.')), 'info');
		}).catch(function(e) {
			ui.addNotification(null, E('p', _('Cannot enable the transmitter: %s').format(e.message)), 'error');
		});
	},

	/* The parts of the page: sockets, optics, and the bring-up with its details. */
	parts: function(data) {
		var s = {}, hw = parseState(data[2]), ddm = parseState(data[3]);
		var tx, st, light = gauges(ddm, data[7]);

		try { s = JSON.parse(data[1] || '{}'); } catch (e) { s = {}; }
		st = stage(s, hw);

		if (text(data[5]).trim() == '1')
			tx = E('span', {}, [
				data[6] ? _('Permanently disabled by the OLT (%s)').format(ROGUE) : _('Temporarily disabled by the OLT'),
				' ',
				E('button', {
					'class': 'btn cbi-button cbi-button-negative',
					'disabled': !L.hasViewPermission() || null,
					'click': ui.createHandlerFn(this, 'handleRelease')
				}, _('Enable'))
			]);
		else
			tx = data[4] == null ? '-' : text(data[4]).trim() == '1' ? _('Enabled') : _('Disabled');

		return [
			ports.panel(data[9], _('EPON'), ponPort(st, light), data[8], 'epon'),
			widgets.optics(light[0], light[1], widgets.reading(ddm.temp_mc, 1e3),
				widgets.reading(ddm.bias_ua, 1e3), widgets.reading(ddm.vcc_uv, 1e6)),
			E('div', {}, [
				widgets.stages(bringUp, st[0], st[1], st[2]),
				widgets.rows([
					[ _('Optical transmitter'), tx ],
					[ _('Holdover'), +hw.holdover_ms > 0 ? _('%d ms').format(hw.holdover_ms) : _('Disabled') ],
					[ _('Silence time after a registration NACK'), hw.nack_silent == '1' ? _('Active') : _('Inactive') ],
					[ _('Optical signal'), hw.signal == '1' ? _('Present') : _('Loss of signal') ],
					[ _('Downstream synchronization'), hw.sync == '1' ? _('Synchronized') : _('Not synchronized') ],
					[ _('MPCP registration'), (+hw.registered & 1) ? _('Registered') : _('Not registered') ],
					[ _('IEEE 802.3ah OAM link'), oamText(s) ],
					[ _('CTC extended OAM'), s.ctc == 'ok' ? _('Version 0x%02X').format(s.ctc_version) : text(s.ctc) ],
					[ _('LOID authentication'), authText(s) ],
					[ _('VSOL inter-authentication'), {
						'off': _('Disabled'), 'not-asked': _('Not requested by the OLT'),
						'ok': _('Accepted'), 'mismatch': _('Key mismatch. Check the shared secret and the ONU MAC address.')
					}[s.interauth] || '-' ],
					[ _('OLT MAC address'), s.oam == 'send_any' ? text(s.olt_mac) : '-' ],
					[ _('ONU MAC address'), text(s.onu_mac || hw.mac) ],
					[ _('LAN VLAN'), vlanText(s) ],
					[ _('OAMPDUs received / transmitted'), '%s / %s'.format(text(s.rx_pdus), text(s.tx_pdus)) ],
					[ _('Unsupported attributes requested'), text(s.unknown_leaves) ]
				].map(function(r) { return widgets.row(r[0], r[1]); }))
			])
		];
	},

	render: function(data) {
		var descr = E('div', { 'class': 'cbi-map-descr' }, _('The ONU registers with the OLT by MPCP (IEEE 802.3ah). OAM discovery and LOID authentication (CTC) follow before the service is up.'));
		var nodes, draw;

		if (uci.get('xpon', 'main', 'mode') != 'epon')
			return widgets.page([ E('h2', {}, _('EPON Status')), descr, E('div', { 'class': 'alert-message warning' },
				_('The PON interface operates in GPON mode. The mode is selected under PON → PON Mode.')) ]);

		nodes = [ E('div'), E('div'), E('div') ];
		draw = L.bind(function() {
			this.parts(data).forEach(function(part, i) { widgets.refresh(nodes[i], part); });
		}, this);
		draw();

		poll.add(L.bind(function() {
			return this.load().then(function(fresh) {
				data = fresh;
				draw();
			});
		}, this), 10);

		return widgets.page([
			E('div', { 'class': 'xpon-head' }, [
				E('h2', {}, _('EPON Status')),
				E('div', { 'class': 'xpon-tools' }, [ E('span', {}, _('Connector')), ports.selector(draw) ])
			]),
			descr,
			nodes[0],
			E('div', { 'class': 'xpon-section' }, [ E('h3', {}, _('Optical transceiver')), nodes[1] ]),
			widgets.section(_('Registration and OAM'), nodes[2]),
			history.section(function() { return gauges({}, data[7]); })
		]);
	},

	handleSave: null,
	handleSaveApply: null,
	handleReset: null
});
