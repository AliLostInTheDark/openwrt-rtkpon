'use strict';
'require baseclass';
'require rpc';
'require xpon.ports as ports';
'require xpon.widgets as widgets';

/* The sockets of the device on the status overview, in place of LuCI's own list of ports. */

const callStatus = rpc.declare({
	object: 'xpon.public',
	method: 'status',
	expect: { '': {} }
});

function ponPort(ddm, up) {
	var rx = widgets.dbm(ddm.rx_nw), tx = widgets.dbm(ddm.tx_nw);

	return {
		detail: [
			rx == null ? _('Loss of signal') : 'RX %.2f dBm'.format(rx),
			tx == null ? _('Transmitter off') : 'TX %.2f dBm'.format(tx)
		].join(', '),
		tone: up ? 'ok' : rx == null ? 'bad' : 'warn',
		state: up ? _('Online') : rx == null ? _('Loss of signal') : _('Offline')
	};
}

return baseclass.extend({
	title: _('Ports'),

	load: function() {
		return Promise.all([
			L.resolveDefault(callStatus(), {}),
			ports.devices(),
			widgets.style()
		]);
	},

	render: function(data) {
		var status = data[0], devices = data[1];

		if (!devices.pon0)
			return null;

		return E('div', { 'class': 'xpon-page xpon-overview' },
			ports.tiles(ponPort(status.ddm || {}, devices.pon0.carrier), devices, status.mode == 'epon' ? 'epon' : 'gpon'));
	}
});
