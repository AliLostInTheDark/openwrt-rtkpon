'use strict';
'require view';
'require poll';
'require dom';
'require fs';
'require rpc';
'require ui';
'require xpon.widgets as widgets';

var tool = '/usr/sbin/xpon-diag';

var layers = {
	ploam: 'PLOAM', omci: 'OMCI', tcont: 'T-CONT', gem: 'GEM', rule: 'VLAN', uni: 'LAN'
};

/* The names are the ones of IEEE 802.3 clause 30, where there is one. */
var counters = [
	[ 'rx_packets', _('Received frames') ],
	[ 'tx_packets', _('Transmitted frames') ],
	[ 'multicast', _('Received multicast frames') ],
	[ 'rx_crc_errors', _('Frame check sequence errors') ],
	[ 'rx_frame_errors', _('Alignment errors') ],
	[ 'rx_length_errors', _('Frame length errors') ],
	[ 'rx_dropped', _('Received frames discarded') ],
	[ 'tx_dropped', _('Transmitted frames discarded') ],
	[ 'collisions', _('Collisions') ]
];
var ports = [ 'lan1', 'lan2', 'pon0' ];

var levels = {
	problem: [ _('Problem'), 'xpon-bad' ],
	warning: [ _('Warning'), 'xpon-warn' ],
	note: [ _('Note'), '' ]
};

var deviceStatus = rpc.declare({
	object: 'network.device', method: 'status', params: [ 'name' ], expect: { statistics: {} }
});

/* The rows with full numbers on a narrow page, by counter: a refresh keeps them. */
var fullRows = {};

/* A narrow page has no room for a large number: it shows "1.2 M" until one taps it. */
function counterCell(key, value) {
	if (value < 1e5)
		return String(value);
	return E('div', {}, [
		E('span', {}, String(value)),
		E('button', {
			'type': 'button', 'aria-expanded': String(!!fullRows[key]),
			'click': function(ev) {
				fullRows[key] = !fullRows[key];
				ev.currentTarget.closest('.tr').querySelectorAll('button').forEach(function(b) {
					b.setAttribute('aria-expanded', String(fullRows[key]));
				});
			}
		}, [ E('span', {}, '%1000.1m'.format(value).trim()), E('span', {}, String(value)) ])
	]);
}

function counterRow(stats, counter) {
	return [ counter[1] ].concat(stats.map(function(s) {
		return s[counter[0]] == null ? '–' : counterCell(counter[0], s[counter[0]]);
	}));
}

/* What the viewer can show: the title and the arguments of xpon-diag. */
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
		run([ 'status' ]).then(parseStatus).catch(function(e) { return e; }),
		Promise.all(ports.map(function(port) { return L.resolveDefault(deviceStatus(port), {}); }))
	]);
}

var cableResults = {
	'ok': [ _('No fault'), 'xpon-ok' ],
	'open': [ _('Open circuit'), 'xpon-bad' ],
	'short': [ _('Short circuit within the pair'), 'xpon-bad' ],
	'cross-short': [ _('Short circuit to another pair'), 'xpon-bad' ],
	'mismatch': [ _('Impedance mismatch'), 'xpon-warn' ],
	'unknown': [ _('No result'), '' ]
};

function cableRow(r) {
	var result = cableResults[r.result] || cableResults.unknown;

	return [
		r.pair,
		E('span', { 'class': 'xpon-pill ' + result[1] }, [ result[0] ]),
		r.cm == null ? '–' : _('%.1f m').format(r.cm / 100)
	];
}

function findingRow(f) {
	var level = levels[f.level] || levels.note;

	return [
		E('span', { 'class': 'xpon-pill ' + level[1] }, [ level[0] ]),
		E('div', {}, [ f.what ]),
		E('div', {}, [ f.evidence ]),
		E('div', {}, [ f.fix ])
	];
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
		var table = E('table', { 'class': 'table xpon-rejects' }, [
			E('tr', { 'class': 'tr table-titles' }, [
				E('th', { 'class': 'th', 'width': '10%' }, [ _('Rejected by') ]),
				E('th', { 'class': 'th', 'width': '12%' }, [ _('Layer') ]),
				E('th', { 'class': 'th', 'width': '24%' }, [ _('Message') ]),
				E('th', { 'class': 'th', 'width': '30%' }, [ _('Reason') ]),
				E('th', { 'class': 'th', 'width': '10%' }, [ _('Count') ]),
				E('th', { 'class': 'th', 'width': '14%' }, [ _('Last occurrence') ])
			])
		]);
		var findings = E('table', { 'class': 'table xpon-findings' }, [
			E('tr', { 'class': 'tr table-titles' }, [
				E('th', { 'class': 'th', 'width': '12%' }, [ _('Severity') ]),
				E('th', { 'class': 'th', 'width': '24%' }, [ _('Problem') ]),
				E('th', { 'class': 'th', 'width': '30%' }, [ _('Evidence') ]),
				E('th', { 'class': 'th', 'width': '34%' }, [ _('What to do') ])
			])
		]);
		var passed = E('p', { 'class': 'xpon-note', 'role': 'status' });
		var cable = E('table', { 'class': 'table' }, [
			E('tr', { 'class': 'tr table-titles' }, [
				E('th', { 'class': 'th' }, [ _('Contacts') ]),
				E('th', { 'class': 'th' }, [ _('Result') ]),
				E('th', { 'class': 'th' }, [ _('Distance to the fault') ])
			])
		]);
		var counts = E('table', { 'class': 'table xpon-counts' }, [
			E('tr', { 'class': 'tr table-titles' }, [ _('Counter'), 'LAN1', 'LAN2', 'PON' ].map(function(title) {
				return E('th', { 'class': 'th' }, [ title ]);
			}))
		]);
		var tracer = E('div');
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
			cbi_update_table(counts, counters.map(counterRow.bind(null, next[2])));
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

		/* The check takes about seven seconds of the CPU, too much for each refresh. */
		var check = function() {
			dom.content(passed, [ _('Checking…') ]);
			return fs.exec('/usr/sbin/xpon-report', [ '-j' ]).then(function(res) {
				if (res.code)
					throw new Error((res.stderr || '').trim() || _('exit code %d').format(res.code));

				var result = JSON.parse(res.stdout);

				cbi_update_table(findings, result.findings.map(findingRow), E('em', {}, [ _('No problems found.') ]));
				dom.content(passed, [ _('Checked, no fault: %s').format(result.passed.join('; ')) ]);
			}).catch(function(e) {
				dom.content(passed, [ _('Cannot check the device: %s').format(e.message || e) ]);
			});
		};

		var testCable = function() {
			return fs.exec('/usr/sbin/cable-test', [ 'lan1' ]).then(function(res) {
				if (res.code)
					throw new Error((res.stderr || '').trim() || _('exit code %d').format(res.code));
				cbi_update_table(cable, JSON.parse(res.stdout).map(cableRow));
			}).catch(notifyError);
		};

		update(data[0]);
		cbi_update_table(cable, [], E('em', {}, [ _('Not tested.') ]));
		poll.add(refresh, 10);
		check();

		return widgets.page([
			E('h2', {}, [ _('PON diagnostics') ]),
			widgets.section(_('Problems'), [
				E('p', {}, [ _('Checks the fibre, the services of the OLT, the VLANs, the traffic, the LAN ports and the system.') ]),
				E('div', { 'class': 'xpon-scroll' }, findings),
				passed,
				E('div', { 'class': 'xpon-actions' }, [
					E('button', {
						'class': 'btn cbi-button cbi-button-action',
						'type': 'button',
						'click': ui.createHandlerFn(this, check)
					}, [ _('Check again') ])
				])
			]),
			widgets.section(_('Rejected messages'), [
				E('p', {}, [ _('Messages and attributes rejected by the OLT or by this ONU since start-up, most recent first.') ]),
				E('div', { 'class': 'xpon-scroll' }, table),
				E('div', { 'class': 'xpon-actions' }, [
					action(_('Clear'), [ 'rejects', 'clear' ], 'neutral')
				])
			]),
			widgets.section(_('Port counters'), [
				E('p', {}, [ _('Totals since start-up. Frame check sequence or alignment errors that increase indicate a faulty cable or connector.') ]),
				E('div', { 'class': 'xpon-scroll' }, counts)
			]),
			widgets.section(_('LAN1 cable'), [
				E('p', {}, [ _('Tests the four wire pairs of the cable on LAN1. The link is down for some seconds during the test. LAN2 does not have this function.') ]),
				E('div', { 'class': 'xpon-scroll' }, cable),
				E('div', { 'class': 'xpon-actions' }, [
					E('button', {
						'class': 'btn cbi-button cbi-button-action',
						'type': 'button',
						'disabled': readonly,
						'click': ui.createHandlerFn(this, testCable)
					}, [ _('Test the cable') ])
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
