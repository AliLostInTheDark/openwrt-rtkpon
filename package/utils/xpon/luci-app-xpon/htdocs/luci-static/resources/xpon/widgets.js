'use strict';
'require baseclass';
'require fs';
'require rpc';
'require ui';

/*
 * Shared GPON/EPON widgets: optical readings against the module's own warning
 * and alarm levels (its rated window when it has none), the activation stages,
 * and what saving a setting costs. xpon/style.css holds their look.
 */

var costs = {
	live: [ _('Applies at once'), _('takes effect when saved, without an interruption') ],
	next: [ _('At next registration'), _('saved now; the OLT reads it when the ONU registers again') ],
	drop: [ _('Interrupts service'), _('the service stops for some seconds, until the ONU has registered again') ]
};

var callPublic = rpc.declare({
	object: 'xpon.public',
	method: 'status',
	expect: { '': {} }
});

var limitsCache;

/* bosa_thresholds in nW, as xpon.public passes them, to dBm levels. */
function levels(t, dir) {
	var dbm = function(key) {
		var n = Number(t['%s_%s_nw'.format(dir, key)]);
		return Number.isFinite(n) && n > 0 ? 10 * Math.log10(n / 1e6) : null;
	};
	var l = { alarmLo: dbm('alarm_low'), warnLo: dbm('warn_low'), warnHi: dbm('warn_high'), alarmHi: dbm('alarm_high') };

	/* Only a complete, ordered set describes the module. */
	return l.alarmLo != null && l.alarmLo <= l.warnLo && l.warnLo < l.warnHi && l.warnHi <= l.alarmHi ? l : null;
}

function clamp(v, lo, hi) {
	return Math.min(hi, Math.max(lo, v));
}

return baseclass.extend({
	/* Loads the stylesheet; views wait for it so that no bare page shows. */
	style: function() {
		if (document.getElementById('xpon-style'))
			return Promise.resolve();
		return new Promise(function(resolve) {
			document.head.appendChild(E('link', {
				'id': 'xpon-style', 'rel': 'stylesheet',
				/* The version keeps the browser from using the file of an older image */
				'href': L.resource('xpon/style.css') + (L.env.resource_version ? '?v=' + L.env.resource_version : ''),
				'load': resolve, 'error': resolve
			}));
		});
	},

	page: function(children) {
		return E('div', { 'class': 'xpon-page' }, children);
	},

	/*
	 * A form as a page. The map draws its content anew after a save and a
	 * reset, so @decorate runs each time.
	 */
	form: function(map, decorate) {
		var draw = map.renderContents;

		map.renderContents = function() {
			return draw.apply(this, arguments).then(function(node) {
				node.classList.add('xpon-page');
				if (decorate)
					decorate(node);
				return node;
			});
		};
		return map.render();
	},

	/* SFF-8472 power in nW to dBm; null without light. */
	dbm: function(nw) {
		var n = Number(nw);
		return Number.isFinite(n) && n > 0 ? 10 * Math.log10(n / 1e6) : null;
	},

	/* The module's RX and TX levels, read once per page; null fields without them. */
	limits: function() {
		if (!limitsCache)
			limitsCache = L.resolveDefault(callPublic(), {}).then(function(p) {
				var t = (p && p.thresholds) || {};
				return { rx: levels(t, 'rx'), tx: levels(t, 'tx') };
			});
		return limitsCache;
	},

	panel: function(title, children) {
		return E('div', { 'class': 'xpon-panel' }, [ title ? E('h4', {}, title) : '' ].concat(children));
	},

	/*
	 * @g: title, value (or null), unit (dBm by default), wavelength, digits, scale
	 * min/max, the rated window lo/hi with the names of its edges, how close
	 * to an edge is worth a warning (near), note, the text for no reading, and
	 * the module's levels (limits), which replace the rated window when known.
	 */
	gauge: function(g) {
		var span = g.max - g.min, pct = function(v) { return clamp((v - g.min) / span * 100, 0, 100); };
		var v = g.value, m = g.limits, pill, cls, margin = '', ticks = [], note = g.note, i;
		var lo = m ? m.warnLo : g.lo, hi = m ? m.warnHi : g.hi;
		var unit = g.unit || 'dBm', digits = g.digits == null ? 2 : g.digits;
		var distance = function(d) { return '%s %s'.format(d.toFixed(g.unit ? digits : 1), g.unit || 'dB'); };
		var loName = m ? _('the low warning') : g.loName, hiName = m ? _('the high warning') : g.hiName;

		if (v == null) {
			pill = g.empty;
			cls = g.emptyBad ? 'xpon-bad' : '';
		} else if (m && (v < m.alarmLo || v > m.alarmHi)) {
			pill = _('Alarm');
			cls = 'xpon-bad';
		} else if (v < lo || v > hi) {
			pill = m ? _('Warning') : v < lo ? _('Below window') : _('Above window');
			cls = m ? 'xpon-warn' : 'xpon-bad';
		} else if (!m && Math.min(v - lo, hi - v) < g.near) {
			pill = _('Near limit');
			cls = 'xpon-warn';
		} else {
			pill = m ? _('In range') : _('In window');
			cls = 'xpon-ok';
		}

		if (v != null)
			margin = (v >= lo ? _('%s above %s').format(distance(v - lo), loName) : _('%s below %s').format(distance(lo - v), loName)) +
				' · ' +
				(v <= hi ? _('%s below %s').format(distance(hi - v), hiName) : _('%s above %s').format(distance(v - hi), hiName));
		if (m)
			note = _('Module: warning %.1f to %.1f dBm, alarm %.1f / %.1f dBm').format(m.warnLo, m.warnHi, m.alarmLo, m.alarmHi);

		/* Round steps; scales are chosen so that the step divides them. */
		var step = [ 0.2, 1, 2, 5, 10, 25 ].filter(function(s) { return span / s <= 6; })[0];
		for (i = 0; i <= Math.round(span / step); i++)
			ticks.push(E('span', { 'style': 'left:%.2f%%'.format(i * step / span * 100) }, String(+(g.min + i * step).toFixed(1))));

		return E('div', { 'class': 'xpon-gauge' }, [
			E('div', { 'class': 'xpon-gauge-head' }, [
				E('span', { 'class': 'xpon-gauge-title' }, g.title),
				E('span', { 'class': 'xpon-pill ' + cls }, pill)
			]),
			E('div', { 'class': 'xpon-gauge-value' }, v == null ? '–' : [ v.toFixed(digits), E('small', {}, g.wavelength ? '%s, %s'.format(unit, g.wavelength) : unit) ]),
			E('div', { 'class': 'xpon-gauge-bar', 'role': 'img',
				   'aria-label': '%s: %s'.format(g.title, v == null ? pill : '%s %s'.format(v.toFixed(digits), unit)) }, [
				E('div', { 'class': 'xpon-gauge-window', 'style': 'left:%.2f%%;width:%.2f%%'.format(pct(lo), pct(hi) - pct(lo)) }),
				m ? E('div', { 'class': 'xpon-gauge-alarm', 'style': 'left:%.2f%%'.format(pct(m.alarmLo)) }) : '',
				m ? E('div', { 'class': 'xpon-gauge-alarm', 'style': 'left:%.2f%%'.format(pct(m.alarmHi)) }) : '',
				v == null ? '' : E('div', { 'class': 'xpon-gauge-mark', 'style': 'left:%.2f%%'.format(pct(v)) })
			]),
			E('div', { 'class': 'xpon-gauge-scale' }, ticks),
			E('div', { 'class': 'xpon-note' }, margin ? [ margin, E('br'), note ] : note)
		]);
	},

	/* @items: [ label, title ] pairs; stages before @current are done, and so is the last one. */
	stages: function(items, current, failed, text) {
		return E([], [
			E('div', { 'class': 'xpon-stages' }, items.map(function(item, i) {
				var cls = i < current ? ' done' : i == current ? (failed ? ' fail' : i == items.length - 1 ? ' current done' : ' current') : '';

				return E('div', { 'class': 'xpon-stage' + cls, 'title': item[1],
						  'aria-current': i == current ? 'step' : null }, [ item[0], E('span', {}, item[1]) ]);
			})),
			text ? E('p', { 'class': 'xpon-stage-text' }, [ text ]) : ''
		]);
	},

	/* Under the description of a form option: what saving it costs, and the value in use. */
	annotate: function(option, kind, now) {
		option.description = (option.description || '') +
			'<div class="xpon-meta"><span class="xpon-cost xpon-cost-%s">%s</span>%s</div>'.format(kind, costs[kind][0],
				now == null || now === '' ? '' : '<span>%s <strong>%h</strong></span>'.format(_('In use now:'), now));
	},

	/* The meaning of the badges, below the description of the form. */
	legend: function(node, kinds) {
		var descr = node.querySelector('.cbi-map-descr');

		node.insertBefore(E('div', { 'class': 'xpon-legend' }, kinds.reduce(function(out, kind) {
			return out.concat([ E('span', { 'class': 'xpon-cost xpon-cost-' + kind }, costs[kind][0]), E('span', {}, costs[kind][1]) ]);
		}, [])), descr ? descr.nextSibling : node.firstChild);
	},

	/* Let the browser save @data, a string or a Blob. */
	download: function(data, name, mime) {
		var url = URL.createObjectURL(new Blob([ data ], { type: mime }));
		var link = E('a', { 'href': url, 'download': name });

		document.body.appendChild(link);
		link.click();
		link.remove();
		window.setTimeout(function() { URL.revokeObjectURL(url); }, 1000);
	},

	/* xpon-report masks serial numbers, passwords and LOIDs by default. */
	report: function(opts) {
		var downloadFile = this.download;
		var ts = function() {
			return new Date().toISOString().replace(/[:.]/g, '-');
		};
		var buttons = [
			E('button', {
				'class': 'cbi-button cbi-button-action',
				'type': 'button',
				'click': ui.createHandlerFn(this, function() {
					return fs.exec_direct('/usr/sbin/xpon-report', [ '-o', '-' ]).then(function(text) {
						downloadFile(text, 'xpon-report-%s.txt'.format(ts()), 'text/plain');
					}).catch(function(e) {
						ui.addNotification(null, E('p', _('Could not collect the report: %s').format(e.message || e)), 'error');
					});
				})
			}, _('Download diagnostic report'))
		];

		if (opts && typeof(opts.onSnapshot) == 'function') {
			buttons.push(E('button', {
				'class': 'cbi-button cbi-button-neutral',
				'type': 'button',
				'click': ui.createHandlerFn(this, function() {
					return Promise.resolve(opts.onSnapshot()).then(function(payload) {
						downloadFile(JSON.stringify(payload, null, 2) + '\n',
							'gpon-snapshot-%s.json'.format(ts()), 'application/json');
					}).catch(function(e) {
						ui.addNotification(null, E('p', _('Could not export snapshot: %s').format(e.message || e)), 'error');
					});
				})
			}, _('Download GPON JSON snapshot')));
		}

		return E('div', { 'class': 'cbi-section' }, [
			E('h3', {}, _('Diagnostics')),
			E('p', {}, _('Collects the PON state, settings and the kernel log into one text file to attach to a bug report. Serial numbers, passwords and LOIDs are masked.')),
			E('div', { 'class': 'xpon-actions' }, buttons)
		]);
	},

	/* A list of rows from row(). */
	rows: function(rows) {
		return E('dl', { 'class': 'xpon-rows' }, rows);
	},

	/* @value can come from the OLT, so it stays a text node. @id: to update it later. */
	row: function(title, value, text, id) {
		return E('div', { 'class': 'xpon-row' }, [
			E('dt', {}, [ title, text ? E('small', {}, text) : '' ]),
			E('dd', { 'id': id || null }, [ value ])
		]);
	},

	/* The way of a service in steps: [ title, text ], where the title can be a node. */
	path: function(steps) {
		return E('ol', { 'class': 'xpon-path' }, steps.map(function(step) {
			return E('li', {}, [ E('strong', {}, [ step[0] ]), E('small', { 'class': 'xpon-note' }, [ step[1] ]) ]);
		}));
	}
});
