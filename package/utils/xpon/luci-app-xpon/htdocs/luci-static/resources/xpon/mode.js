'use strict';
'require baseclass';
'require uci';
'require rpc';
'require ui';

var callCommit = rpc.declare({
	object: 'uci',
	method: 'commit',
	params: [ 'config' ]
});

var callReboot = rpc.declare({
	object: 'system',
	method: 'reboot',
	expect: { result: 0 }
});

var names = { gpon: 'GPON', epon: 'EPON' };

return baseclass.extend({
	names: names,

	/* Resolves to 'gpon' or 'epon'. */
	current: function() {
		return uci.load('xpon').then(function() {
			return uci.get('xpon', 'main', 'mode') == 'epon' ? 'epon' : 'gpon';
		}, function() {
			return 'gpon';
		});
	},

	/* Store the mode and reboot: the PON MAC is chosen at boot. */
	switchTo: function(mode) {
		return uci.load('xpon').then(function() {
			uci.set('xpon', 'main', 'mode', mode);
			return uci.save();
		}).then(function() {
			return callCommit('xpon');
		}).then(function() {
			return callReboot();
		}).then(function() {
			ui.showModal(_('Restarting…'), [
				E('p', { 'class': 'spinning' },
					_('The device restarts in %s mode. This page reconnects when the device is available again.').format(names[mode]))
			]);
			ui.awaitReconnect();
		}).catch(function(e) {
			ui.addNotification(null, E('p', _('Cannot change the mode to %s: %s').format(names[mode], e.message)), 'error');
		});
	},

	confirmSwitch: function(mode) {
		ui.showModal(_('Change the PON mode to %s?').format(names[mode]), [
			E('p', _('The device stores the PON mode and restarts. The ONU can be activated only in the mode of the connected OLT. If the mode does not match, no service is available.')),
			E('div', { 'class': 'right' }, [
				E('button', { 'class': 'btn', 'click': ui.hideModal }, _('Cancel')),
				' ',
				E('button', {
					'class': 'btn cbi-button-action important',
					'click': L.bind(function() { this.switchTo(mode); }, this)
				}, _('Save and reboot'))
			])
		]);
	},

	/* What an inactive mode's pages show instead of their content. */
	inactiveNotice: function(mode) {
		return [
			E('h2', {}, names[mode]),
			E('div', { 'class': 'cbi-map-descr' },
				_('The PON interface operates in %s mode. %s is not active.').format(names[mode == 'gpon' ? 'epon' : 'gpon'], names[mode])),
			E('div', { 'class': 'xpon-actions' }, [
				E('button', {
					'class': 'btn cbi-button-action important',
					'click': L.bind(function() { this.confirmSwitch(mode); }, this)
				}, _('Change to %s').format(names[mode]))
			])
		];
	}
});
