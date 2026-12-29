'use strict';
'require view';
'require poll';
'require dom';
'require fs';
'require ui';
'require xpon.widgets as widgets';

var tool = '/usr/sbin/xpon-diag';

var layers = {
	ploam: 'PLOAM', omci: 'OMCI', tcont: 'T-CONT', gem: 'GEM', rule: 'VLAN', uni: 'LAN'
};

var texts = [
	{ title: _('OMCI and PLOAM messages, decoded'), args: [ 'report' ], name: 'decoded', trace: true },
	{ title: _('Message trace'), args: [ 'trace' ], name: 'trace', trace: true },
	{ title: _('PON state'), args: [ 'state' ], name: 'state' }
];

/* The output of the tool; its error message rejects the promise. */
function run(args) {
	return fs.exec(tool, args).then(function(res) {
		if (res.code)
			throw new Error((res.stderr || '').trim() || _('exit code %d').format(res.code));
		return res.stdout || '';
	});
}

function parseStatus(raw) {
	var out = {};

	raw.split('\n').forEach(function(line) {
		if (line.indexOf('omci_err ') == 0)
			return;
		line.split(/\s+/).forEach(function(word) {
			var i = word.indexOf('=');

			/* The counters at the end repeat the name of a parameter. */
			if (i > 0 && !(word.slice(0, i) in out))
				out[word.slice(0, i)] = word.slice(i + 1);
		});
	});
	return out;
}

/* Each part shows its own error, so that one failure leaves the rest of the page. */
function load() {
	return Promise.all([
		run([ 'rejects', '--json' ]).then(JSON.parse).catch(function(e) { return e; }),
		run([ 'status' ]).then(parseStatus).catch(function(e) { return e; })
	]);
}

return view.extend({
	load: function() {
		return Promise.all([ load(), widgets.style() ]);
	},

	render: function(data) {
		var readonly = !L.hasViewPermission() || null;
		var table = E('table', { 'class': 'table' }, [
			E('tr', { 'class': 'tr table-titles' }, [
				E('th', { 'class': 'th', 'width': '10%' }, [ _('Rejected by') ]),
				E('th', { 'class': 'th', 'width': '12%' }, [ _('Layer') ]),
				E('th', { 'class': 'th', 'width': '24%' }, [ _('Message') ]),
				E('th', { 'class': 'th', 'width': '30%' }, [ _('Reason') ]),
				E('th', { 'class': 'th', 'width': '10%' }, [ _('Count') ]),
				E('th', { 'class': 'th', 'width': '14%' }, [ _('Last occurrence') ])
			])
		]);
		var output = E('pre', { 'class': 'xpon-output', 'tabindex': 0,
					'aria-label': _('Output') },
			[ _('Select an output.') ]);
		var shown = null, loaded = false;

		var refresh = function() {
			return load().then(update);
		};

		/* A button that runs the tool and then reads the state again. */
		var action = function(label, args, style, disabled) {
			return E('button', {
				'class': 'btn cbi-button cbi-button-' + style,
				'type': 'button',
				'disabled': readonly || disabled || null,
				'click': ui.createHandlerFn(this, function() {
					return run(args).then(refresh).catch(notifyError);
				})
			}, [ label ]);
		};

		var show = function(text) {
			save.disabled = true;
			dom.content(output, [ _('Loading…') ]);
			return fs.exec_direct(tool, text.args).then(function(out) {
				shown = { name: text.name, out: out };
				save.disabled = !out;
				dom.content(output, [ out || _('No output.') ]);
			}).catch(function(e) {
				dom.content(output, [ e.message || String(e) ]);
			});
		};

		var update = function(next) {
			var status = next[1];
			var refused = next[0] instanceof Error ? [] : next[0];
			var state, cls = '';

			loaded = status.state == 'loaded';
			cbi_update_table(table, refused.map(rejectRow), E('em', {}, [
				refused == next[0] ? _('No rejected messages.') : _('Cannot read the list: %s').format(next[0].message)
			]));

			if (status instanceof Error)
				state = _('Unknown');
			else if (status.available != '1')
				state = _('Not installed');
			else if (loaded) {
				state = _('Recording');
				cls = ' xpon-ok';
			} else
				state = _('Off');

			dom.content(tracer, [
				E('p', { 'class': 'xpon-lead' }, [
					E('span', { 'class': 'xpon-pill' + cls }, [ state ]), ' ',
					loaded ? _('PLOAM: %d received, %d transmitted. OMCI: %d received, %d transmitted. %1024.0mB of %1024.0mB used').format(
						status.ploam_rx || 0, status.ploam_tx || 0, status.omci_rx || 0,
						status.omci_tx || 0, status.trace_bytes || 0, status.trace_cap || 0) :
					status instanceof Error ? _('Cannot read the state: %s').format(status.message) :
					status.available == '1' ? '' : _('The package kmod-xpon-diag is required to record the messages.')
				]),
				status.available != '1' ? '' : E('div', { 'class': 'xpon-actions' }, [
					loaded ? action(_('Stop'), [ 'stop' ], 'negative')
					       : action(_('Start'), [ 'start' ], 'action'),
					action(_('Clear'), [ 'clear' ], 'neutral', !loaded),
					status.boot == '1' ? action(_('Do not start at boot'), [ 'boot', 'off' ], 'neutral')
							   : action(_('Start at boot'), [ 'boot', 'on' ], 'neutral'),
					status.monitor == 'Y' ? action(_('Remove the capture interface'), [ 'set', 'monitor', '0' ], 'neutral')
							      : action(_('Add a capture interface'), [ 'set', 'monitor', '1' ], 'neutral', !loaded),
					E('button', {
						'class': 'btn cbi-button cbi-button-neutral',
						'type': 'button',
						'disabled': readonly || !loaded || null,
						'click': ui.createHandlerFn(this, function() {
							return fs.exec_direct(tool, [ 'pcap', '-' ], 'blob').then(function(blob) {
								widgets.download(blob, 'xpon-omci-%s.pcap'.format(stamp()), 'application/vnd.tcpdump.pcap');
							}).catch(notifyError);
						})
					}, [ _('Download OMCI as pcap') ])
				])
			]);
			buttons.forEach(function(b, i) {
				if (texts[i].trace)
					b.disabled = !loaded;
			});
		};

		var buttons = texts.map(function(text) {
			return E('button', {
				'class': 'btn cbi-button cbi-button-neutral',
				'type': 'button',
				'click': ui.createHandlerFn(this, show, text)
			}, [ text.title ]);
		}, this);

		var save = E('button', {
			'class': 'btn cbi-button cbi-button-action',
			'type': 'button',
			'disabled': true,
			'click': function() {
				widgets.download(shown.out, 'xpon-%s-%s.txt'.format(shown.name, stamp()), 'text/plain');
			}
		}, [ _('Download as text') ]);

		poll.add(refresh, 10);

		return widgets.page([
			E('h2', {}, [ _('PON diagnostics') ]),
			widgets.section(_('Rejected messages'), [
				E('p', {}, [ _('Messages and attributes rejected by the OLT or by this ONU since start-up, most recent first.') ]),
				E('div', { 'class': 'xpon-scroll' }, table),
				E('div', { 'class': 'xpon-actions' }, [
					action(_('Clear'), [ 'rejects', 'clear' ], 'neutral')
				])
			]),
			widgets.section(_('Message trace'), [
				E('p', {}, [ _('Records all PLOAM and OMCI messages in memory. To record the activation, enable the recording at boot and restart the device. The pcap file and the capture interface xponmon0 contain the complete messages, which can include passwords. Do not publish them.') ]),
				tracer
			]),
			widgets.section(_('Details'), [
				E('p', {}, [ _('Serial numbers, passwords and other subscriber-related values are masked.') ]),
				E('div', { 'class': 'xpon-actions' }, buttons.concat(save)),
				output
			]),
			widgets.report()
		]);
	},

	handleSaveApply: null,
	handleSave: null,
	handleReset: null
});
