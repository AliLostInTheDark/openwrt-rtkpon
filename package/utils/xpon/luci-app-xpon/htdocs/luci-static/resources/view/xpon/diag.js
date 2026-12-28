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

/* What the viewer can show: the title and the arguments of xpon-diag. */
var texts = [
	{ title: _('OMCI and PLOAM, decoded'), args: [ 'report' ], name: 'decoded', trace: true },
	{ title: _('Trace'), args: [ 'trace' ], name: 'trace', trace: true },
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

/* For file names. */
function stamp() {
	return new Date().toISOString().replace(/[:.]/g, '-');
}

function notifyError(e) {
	ui.addNotification(null, E('p', {}, [ e.message || String(e) ]), 'error');
}

function rejectRow(r) {
	var why = [ E('div', {}, [ r.why ]) ];

	if (r.message)
		why.push(E('div', {}, [ _('Message: %s').format(r.message) ]));
	if (r.unsupported)
		why.push(E('div', {}, [ _('Attributes not supported: %s').format(r.unsupported) ]));
	if (r.failed)
		why.push(E('div', {}, [ _('Attributes failed: %s').format(r.failed) ]));
	if (r.hint)
		why.push(E('div', { 'class': 'xpon-note' }, [ r.hint ]));

	return [
		E('span', { 'class': 'xpon-pill ' + (r.by == 'olt' ? 'xpon-bad' : 'xpon-warn') },
			[ r.by == 'olt' ? _('OLT') : _('ONU') ]),
		E('span', {}, [ layers[r.layer] || r.layer ]),
		E('span', {}, [ r.what ]),
		E('div', {}, why),
		E('span', {}, [ String(r.count) ]),
		E('span', {}, [ _('%t ago').format(r.last_ago) ])
	];
}

return view.extend({
	load: function() {
		return Promise.all([ load(), widgets.style() ]);
	},

	render: function(data) {
		var readonly = !L.hasViewPermission() || null;
		var table = E('table', { 'class': 'table' }, [
			E('tr', { 'class': 'tr table-titles' }, [
				E('th', { 'class': 'th' }, [ _('By') ]),
				E('th', { 'class': 'th' }, [ _('Layer') ]),
				E('th', { 'class': 'th' }, [ _('What') ]),
				E('th', { 'class': 'th' }, [ _('Why') ]),
				E('th', { 'class': 'th' }, [ _('Times') ]),
				E('th', { 'class': 'th' }, [ _('Last') ])
			])
		]);
		var tracer = E('div');
		var output = E('pre', { 'class': 'xpon-output', 'tabindex': 0,
					'aria-label': _('Output') },
			[ _('Choose what to show.') ]);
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
				dom.content(output, [ out || _('Empty.') ]);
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
				refused == next[0] ? _('Nothing was refused.') : _('Cannot read the list: %s').format(next[0].message)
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
					loaded ? _('PLOAM %d received, %d sent; OMCI %d received, %d sent; %1024.0mB of %1024.0mB used').format(
						status.ploam_rx || 0, status.ploam_tx || 0, status.omci_rx || 0,
						status.omci_tx || 0, status.trace_bytes || 0, status.trace_cap || 0) :
					status instanceof Error ? _('Cannot read the state: %s').format(status.message) :
					status.available == '1' ? '' : _('Install the package kmod-xpon-diag to record the messages.')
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

		update(data[0]);
		poll.add(refresh, 10);

		return widgets.page([
			E('h2', {}, [ _('PON diagnostics') ]),
			E('div', { 'class': 'cbi-section' }, [
				E('h3', {}, [ _('Refused messages and settings') ]),
				E('p', {}, [ _('What the OLT did not accept from this ONU, and what this ONU did not accept from the OLT, since the start of the device. The newest comes first.') ]),
				table,
				E('div', { 'class': 'xpon-actions' }, [
					action(_('Clear'), [ 'rejects', 'clear' ], 'neutral')
				])
			]),
			E('div', { 'class': 'cbi-section' }, [
				E('h3', {}, [ _('Message trace') ]),
				E('p', {}, [ _('Records every PLOAM and OMCI message in memory. To see the registration, start it at boot and restart the device. The pcap file and the capture interface xponmon0 contain the full messages, which may include passwords: do not publish them.') ]),
				tracer
			]),
			E('div', { 'class': 'cbi-section' }, [
				E('h3', {}, [ _('Details') ]),
				E('p', {}, [ _('Serial numbers, passwords and other values that may name the subscriber are masked.') ]),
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
