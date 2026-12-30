'use strict';
'require baseclass';
'require fs';
'require rpc';
'require ui';
'require dom';

/*
 * Shared GPON/EPON widgets: optical readings against the module's own warning
 * and alarm levels (its rated window when it has none), the activation stages,
 * and what saving a setting costs. xpon/style.css holds their look.
 */

var costs = {
	live: [ _('Immediate'), _('takes effect when saved, without service interruption') ],
	next: [ _('Next activation'), _('takes effect at the next activation of the ONU') ],
	drop: [ _('Service-affecting'), _('interrupts the service for several seconds until the ONU is activated again') ]
};

var callPublic = rpc.declare({
	object: 'xpon.public',
	method: 'status',
	expect: { '': {} }
});

var limitsCache;

/* The gauges whose limits are open on a narrow page, by title: a redraw keeps them. */
var openLimits = {};

var zoneNames = { ok: _('Normal'), warn: _('Warning'), bad: _('Alarm') };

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

	/* The speed of a LAN port in Mbit/s, as a colour and in words. */
	speedTone: function(speed) {
		return { 10: 'bad', 100: 'warn', 2500: 'info' }[speed] || 'ok';
	},

	speedText: function(speed) {
		return speed < 1000 ? _('%d Mbit/s').format(speed) : _('%s Gbit/s').format(speed / 1000);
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

	panel: function(children) {
		return E('div', { 'class': 'xpon-panel' }, children);
	},

	/* A titled part of a page. @aside stands opposite the title. */
	section: function(title, children, aside) {
		return E('div', { 'class': 'xpon-section' }, [
			E('div', { 'class': 'xpon-head' }, [ E('h3', {}, title), aside ? E('span', {}, aside) : '' ]),
			this.panel(children)
		]);
	},

	/* A part that is closed until one needs it. */
	drawer: function(title, text, children) {
		return E('details', { 'class': 'xpon-panel xpon-drawer' }, [
			E('summary', {}, [ E('strong', {}, title), E('span', { 'class': 'xpon-note' }, text) ]),
			E('div', {}, children)
		]);
	},

	/* Replaces the content of @node only if it differs: this keeps the selection and the focus. */
	refresh: function(node, next) {
		if (!node.firstChild || !next.isEqualNode(node.firstChild))
			dom.content(node, next);
	},

	/*
	 * The zones of a gauge from @min to @max, as [ tone, from, to ]. Between the
	 * two values of @g.safe a reading is normal, beyond those of @g.hard it is an
	 * alarm. The levels of the module (limits) replace both when they are known.
	 */
	zones: function(g, min, max) {
		var m = g.limits, safe = m ? [ m.warnLo, m.warnHi ] : g.safe, hard = m ? [ m.alarmLo, m.alarmHi ] : g.hard;

		return [
			[ 'bad', -Infinity, hard[0] ], [ 'warn', hard[0], safe[0] ], [ 'ok', safe[0], safe[1] ],
			[ 'warn', safe[1], hard[1] ], [ 'bad', hard[1], Infinity ]
		].map(function(z) {
			return [ z[0], Math.max(min, z[1]), Math.min(max, z[2]) ];
		}).filter(function(z) { return z[1] < z[2]; });
	},

	/* Where a reading stands, as [ words, class ]. */
	level: function(g) {
		var v = g.value, tone;

		if (v == null)
			return [ g.empty, g.emptyBad ? 'xpon-bad' : 'xpon-off' ];
		/* A value on a limit is still in the better zone. */
		tone = [ 'ok', 'warn', 'bad' ].filter(function(t) {
			return this.zones(g, -Infinity, Infinity).some(function(z) { return z[0] == t && v >= z[1] && v <= z[2]; });
		}, this)[0];
		return [ zoneNames[tone], 'xpon-' + tone ];
	},

	/* The worse of the two levels of the light in words, or null if both are normal. */
	lightFault: function(rx, tx) {
		var levels = [ [ 'RX', this.level(rx) ], [ 'TX', this.level(tx) ] ];
		var worst = [ 'xpon-bad', 'xpon-warn' ].map(function(tone) {
			return levels.filter(function(l) { return l[1][1] == tone; })[0];
		}).filter(Boolean)[0];

		return worst ? '%s: %s'.format(worst[0], worst[1][0]) : null;
	},

	/*
	 * A reading on a ruled scale with its zones and their legend. @g as for
	 * zones(), and: value (or null), title, unit, wavelength, digits, scale
	 * min/max and optionally its step, the text for no reading (empty) and the
	 * source of the limits (note).
	 */
	gauge: function(g) {
		var span = g.max - g.min, pct = function(v) { return clamp((v - g.min) / span * 100, 0, 100); };
		var v = g.value, level = this.level(g), zones = this.zones(g, g.min, g.max), ticks = [], i;
		var number = function(n) { return String(+n.toFixed(3)); };

		/* Round steps; scales are chosen so that the step divides them. */
		var step = g.step || [ 0.2, 1, 2, 5, 10, 20, 25 ].filter(function(s) { return span / s <= 6; })[0];
		for (i = 0; i <= Math.round(span / step); i++)
			ticks.push(E('span', { 'style': 'left:%.2f%%'.format(i * step / span * 100) }, String(+(g.min + i * step).toFixed(1))));

		var toggle = E('button', {
			'type': 'button', 'class': 'xpon-gauge-more', 'aria-expanded': String(!!openLimits[g.title]),
			'aria-label': _('Limits: %s').format(g.title),
			'click': function(ev) {
				openLimits[g.title] = !openLimits[g.title];
				ev.currentTarget.setAttribute('aria-expanded', String(openLimits[g.title]));
			}
		}, _('Limits'));

		return E('div', { 'class': 'xpon-panel xpon-gauge ' + level[1] }, [
			E('div', { 'class': 'xpon-gauge-head' }, [
				E('strong', {}, g.title), g.wavelength ? E('span', { 'class': 'xpon-note' }, g.wavelength) : ''
			]),
			E('div', { 'class': 'xpon-gauge-value' }, (v == null ? [ g.empty ] : [
				v.toFixed(g.digits), E('small', {}, g.unit), E('span', { 'class': 'xpon-gauge-state' }, level[0])
			]).concat(toggle)),
			E('div', { 'class': 'xpon-gauge-bar', 'role': 'img',
				   'aria-label': '%s: %s'.format(g.title, v == null ? g.empty : '%s %s, %s'.format(v.toFixed(g.digits), g.unit, level[0])) },
				zones.map(function(z) {
					return E('div', { 'class': 'xpon-zone xpon-' + z[0], 'style': 'left:%.2f%%;width:%.2f%%'.format(pct(z[1]), pct(z[2]) - pct(z[1])) });
				}).concat(v == null ? [] : E('div', { 'class': 'xpon-gauge-mark', 'style': 'left:%.2f%%'.format(pct(v)) }))),
			E('div', { 'class': 'xpon-gauge-scale' }, ticks),
			E('dl', { 'class': 'xpon-gauge-limits' }, [ 'ok', 'warn', 'bad' ].map(function(tone) {
				var ranges = zones.filter(function(z) { return z[0] == tone; }).map(function(z) {
					return z[0] != 'bad' ? _('%s to %s').format(number(z[1]), number(z[2])) :
						z[1] == g.min ? _('below %s').format(number(z[2])) : _('above %s').format(number(z[1]));
				});

				return E('div', {}, [
					E('dt', {}, [ E('i', { 'class': 'xpon-zone xpon-' + tone }), zoneNames[tone] ])
				].concat(ranges.map(function(range) { return E('dd', {}, '%s %s'.format(range, g.unit)); })));
			})),
			E('p', { 'class': 'xpon-note' }, g.limits ? _('Limits: thresholds of the transceiver') : g.note)
		]);
	},

	/*
	 * The readings of the optical module: the gauges for the light, then its
	 * temperature, laser current and supply. The hard limits of these three are
	 * the operating conditions of the GN25L95 laser driver.
	 */
	gauges: function(rx, tx, temperature, current, voltage) {
		return [ rx, tx, {
			title: _('Temperature'), value: temperature, unit: '°C', digits: 1, min: -50, max: 100,
			safe: [ 0, 70 ], hard: [ -40, 95 ], empty: _('No measurement'),
			note: _('Normal: commercial temperature range. Alarm: limits of the laser driver')
		}, {
			title: _('Laser bias current'), value: tx.value == null ? null : current, unit: 'mA', digits: 1, min: 0, max: 120,
			safe: [ 1, 80 ], hard: [ 1, 100 ], empty: _('Transmitter off'),
			note: _('Alarm: limits of the laser driver. Warning: last 20 mA. Increases as the laser ages')
		}, {
			title: _('Supply voltage'), value: voltage, unit: 'V', digits: 2, min: 2.8, max: 3.8,
			safe: [ 3.135, 3.465 ], hard: [ 2.97, 3.63 ], empty: _('No measurement'),
			note: _('Normal: 3.3 V ± 5 %. Alarm: beyond ± 10 %, limits of the laser driver')
		} ];
	},

	optics: function(rx, tx, temperature, current, voltage) {
		return E('div', { 'class': 'xpon-gauges' }, this.gauges(rx, tx, temperature, current, voltage).map(this.gauge, this));
	},

	/* A number from the driver in thousandths or millionths; null without one. */
	reading: function(value, div) {
		return value == null || value === '' ? null : Number(value) / div;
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

	/* Under the description of a form option: what saving it costs, and the value in use if the field shows another. */
	annotate: function(option, kind, now) {
		option.description = (option.description || '') +
			'<div class="xpon-meta"><span class="xpon-cost xpon-cost-%s">%s</span>%s</div>'.format(kind, costs[kind][0],
				now == null || now === '' ? '' : '<span>%s <strong>%h</strong></span>'.format(_('Currently in use:'), now));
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
	report: function() {
		var downloadFile = this.download;

		return this.section(_('Diagnostic report'), [
			E('p', {}, _('Collects the PON state, the settings, the record since start-up and the logs in a text file for a fault report. It starts with the problems found and how to repair them. Serial numbers, passwords and LOIDs are masked.')),
			E('div', { 'class': 'xpon-actions' }, E('button', {
				'class': 'cbi-button cbi-button-action',
				'type': 'button',
				'click': ui.createHandlerFn(this, function() {
					return fs.exec_direct('/usr/sbin/xpon-report', [ '-o', '-' ]).then(function(text) {
						downloadFile(text, 'xpon-report-%s.txt'.format(new Date().toISOString().replace(/[:.]/g, '-')), 'text/plain');
					}).catch(function(e) {
						ui.addNotification(null, E('p', _('Cannot create the report: %s').format(e.message || e)), 'error');
					});
				})
			}, _('Download diagnostic report')))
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
