'use strict';
'require baseclass';
'require poll';
'require rpc';
'require xpon.widgets as widgets';

/*
 * The last 24 hours of the line: the optics, the traffic, the bit errors, and when
 * the fibre and the LAN ports had a link. All rows share one time axis.
 */

var callHistory = rpc.declare({ object: 'xpon.agent', method: 'history' });

var DAY = 24 * 60 * 60;
var SVG = 'http://www.w3.org/2000/svg';


/* A dot for each sample would touch the next one. */
var DOT_INTERVAL = 15 * 60;

/* A full hour: "18:00", or the shorter "6 PM" where the clock has 12 hours. */
function clockHour(hour) {
	var short = new Intl.DateTimeFormat([], { hour: 'numeric' });

	return short.resolvedOptions().hour12 ? short.format(hour) :
		hour.toLocaleTimeString([], { hour: '2-digit', minute: '2-digit' });
}

function dateTime(time, coarse) {
	return new Date(time * 1000).toLocaleString([], {
		day: 'numeric', month: 'short', hour: '2-digit', minute: '2-digit', second: coarse ? undefined : '2-digit'
	});
}

/* Where @time stands between the left end of the graph (0) and the right one (100). */
function percent(now, time) {
	return Math.max(0, Math.min(100, 100 - (now - time) * 100 / DAY));
}

function svg(name, attrs) {
	var node = document.createElementNS(SVG, name);

	Object.keys(attrs).forEach(function(key) { node.setAttribute(key, attrs[key]); });
	return node;
}

/* "0h 2m 5s" without the leading zeros */
function duration(seconds) {
	return '%t'.format(seconds).replace(/^(0h )?(0m )?/, '');
}

function row(title, note, plot, scale) {
	return E('div', { 'class': 'xpon-history-row' }, [
		E('div', {}, [ E('strong', {}, title), E('small', { 'class': 'xpon-note' }, note) ]),
		plot,
		E('div', { 'class': 'xpon-history-scale' }, scale || '')
	]);
}

/* The full hours of the clock with a label on the axis. */
function hours(now) {
	var list = [], hour = new Date(now * 1000);

	hour.setMinutes(0, 0, 0);
	for (var i = 0; i < 24; i++) {
		if (hour.getHours() % 3 == 0)
			list.push(new Date(hour));
		hour.setHours(hour.getHours() - 1);
	}
	return list;
}

/* A power in nW as dBm. Below @floor there is no signal, only noise. */
function power(nw, floor) {
	var dbm = widgets.dbm(nw);

	return dbm != null && dbm > floor ? dbm : null;
}

/* The average of a full step in Mbit/s. The last step is still running. */
function rate(sample, counter, h) {
	return sample[counter] == null || sample[0] + h.step > h.now ? null : sample[counter] * 8 / h.step / 1e6;
}

/*
 * The graphs. Each line has a name and takes its value from a sample, whose order
 * is that of xpon/history.uc. @span: the least height of the scale, in its unit.
 * @step: what the ends of the scale are rounded to. The first five are in the
 * order of widgets.gauges(), which knows their limits.
 */
var graphs = [
	{
		title: _('Received optical power'), unit: 'dBm', digits: 1, span: 4, step: 1,
		lines: [ { value: function(s) { return power(s[1], -35); }, none: _('Loss of signal') } ]
	},
	{
		title: _('Transmitted optical power'), unit: 'dBm', digits: 1, span: 4, step: 1,
		lines: [ { value: function(s) { return power(s[3], -10); }, none: _('Transmitter off') } ]
	},
	{
		title: _('Temperature'), unit: '°C', digits: 0, span: 8, step: 1,
		lines: [ { value: function(s) { return s[2] ? s[2] / 1000 : null; } } ]
	},
	{
		title: _('Laser bias current'), unit: 'mA', digits: 1, span: 4, step: 1,
		lines: [ { value: function(s) { return s[4] ? s[4] / 1000 : null; } } ]
	},
	{
		title: _('Supply voltage'), unit: 'V', digits: 2, span: 0.2, step: 0.1,
		lines: [ { value: function(s) { return s[5] ? s[5] / 1e6 : null; } } ]
	},
	{
		title: _('PON traffic'), unit: 'Mbit/s', digits: 1, span: 4, step: 1, zero: true,
		lines: [
			{ name: _('Received'), label: _('Traffic received'), value: function(s, h) { return rate(s, 6, h); } },
			{ name: _('Transmitted'), label: _('Traffic transmitted'), value: function(s, h) { return rate(s, 7, h); } }
		]
	}
];

function withUnit(graph, value, more) {
	return '%s %s'.format(value.toFixed(graph.digits + (more ? 1 : 0)), graph.unit);
}

/* Returns the row, and mark() to point out the values of one sample. */
function curve(graph, h, gauge) {
	var values = [], paths = [], points = [], notes = [], grid = '';
	var now = h.now, zones = [], chart, least, most, low, high, y, bottom, top, half;

	var lines = graph.lines.map(function(line) {
		return h.samples.map(function(s) {
			var v = line.value(s, h);

			if (v != null)
				values.push(v);
			return [ s[0], v ];
		});
	});

	if (!values.length)
		return { row: row(graph.title, _('No measurement available'), E('div', { 'class': 'xpon-history-plot' })), mark: function() {} };

	least = low = Math.min.apply(null, values);
	most = high = Math.max.apply(null, values);
	/* A limit that is near is worth a look at how near. */
	if (gauge)
		widgets.zones(gauge, low - graph.span / 2, high + graph.span / 2).forEach(function(z, i, all) {
			if (i > 0)
				low = Math.min(low, z[1]);
			if (i < all.length - 1)
				high = Math.max(high, z[2]);
		});
	bottom = graph.zero ? 0 : Math.floor((low - graph.span / 4) / graph.step);
	top = Math.max(Math.ceil((high + graph.span / 4) / graph.step), bottom + Math.round(graph.span / graph.step));
	half = Math.ceil((top - bottom) / 2);
	top = bottom + 2 * half;
	y = function(v) { return 100 - (v / graph.step - bottom) * 50 / half; };
	if (gauge)
		zones = widgets.zones(gauge, bottom * graph.step, top * graph.step);

	lines.forEach(function(line) {
		var path = '', dots = '', last = null;

		line.forEach(function(p) {
			var x = percent(now, p[0]), command = last != null && p[0] - last <= 2 * h.step ? 'L' : 'M';

			if (p[1] == null) {
				last = null;
				return;
			}
			/* A line needs two points: the first one lasts until the next step. */
			path += command + x.toFixed(2) + ' ' + y(p[1]).toFixed(2);
			if (command == 'M')
				path += 'H' + percent(now, Math.min(now, p[0] + h.step / 2)).toFixed(2);
			if (p[0] % DOT_INTERVAL < h.step)
				dots += 'M%.2f %.2fh0'.format(x, y(p[1]));
			last = p[0];
		});
		paths.push([ path, dots ]);
		points.push(E('span', { 'class': 'xpon-history-point' }));
	});
	hours(now).forEach(function(hour) { grid += 'M%.2f 0V100'.format(percent(now, hour / 1000)); });
	for (var level = 25; level < 100; level += 25)
		grid += 'M0 %dH100'.format(level);

	chart = svg('svg', { viewBox: '0 0 100 100', preserveAspectRatio: 'none', 'aria-hidden': 'true' });
	chart.appendChild(svg('path', { 'class': 'xpon-history-grid', d: grid }));
	paths.forEach(function(path) {
		var group = svg('g', {});

		group.appendChild(svg('path', { 'class': 'xpon-history-line', d: path[0] }));
		group.appendChild(svg('path', { 'class': 'xpon-history-dots', d: path[1] }));
		chart.appendChild(group);
	});

	if (lines.length > 1)
		notes = lines.map(function(line, i) {
			var peak = Math.max.apply(null, line.map(function(p) { return p[1] || 0; }));

			return E('span', { 'class': 'xpon-history-name' }, [
				key(i), _('%s, up to %s').format(graph.lines[i].name, withUnit(graph, peak))
			]);
		});
	else
		notes = least.toFixed(graph.digits) == most.toFixed(graph.digits) ? withUnit(graph, least) :
			_('%s to %s').format(least.toFixed(graph.digits), withUnit(graph, most));

	return {
		row: row(graph.title, notes, E('div', { 'class': 'xpon-history-plot' }, zones.map(function(z) {
			return E('div', { 'class': 'xpon-zone xpon-' + z[0], 'style': 'top:%.2f%%;height:%.2f%%'.format(y(z[2]), y(z[1]) - y(z[2])) });
		}).concat(chart, points)), [ [ 'top:0', top ], [ 'top:calc(50% - 8px)', bottom + half ], [ 'bottom:0', bottom ] ].map(function(end) {
			return E('span', { 'style': end[0] }, (end[1] * graph.step).toFixed(graph.step < 1 ? 1 : 0));
		})),
		mark: function(sample) {
			points.forEach(function(point, i) {
				var v = sample ? graph.lines[i].value(sample, h) : null;

				point.style.display = v == null ? 'none' : '';
				if (v != null)
					point.style.top = y(v) + '%';
			});
		}
	};
}

/* The dot that tells the lines of a graph apart, or the colour of a state. */
function key(line, tone) {
	return E('span', { 'class': 'xpon-history-key' + (line ? ' xpon-history-second' : '') + (tone ? ' xpon-' + tone : '') });
}

/* What the FEC corrected is no loss: the frames are complete. */
function errorTone(s) {
	return s[8] == null ? null : s[9] || s[10] ? 'bad' : s[8] ? 'warn' : 'ok';
}

function errorStrip(h) {
	var runs = [], tones;

	h.samples.forEach(function(s) {
		var tone = errorTone(s), last = runs[runs.length - 1], end = Math.min(h.now, s[0] + h.step);

		if (last && last.tone == tone && last.end == s[0])
			last.end = end;
		else if (tone)
			runs.push({ tone: tone, start: s[0], end: end });
	});
	tones = runs.map(function(run) { return run.tone; });

	return !runs.length ? '' : row(_('Bit errors'),
		tones.includes('bad') ? _('Uncorrected errors') : tones.includes('warn') ? _('Corrected by FEC') : _('None'),
		E('div', { 'class': 'xpon-history-strip' }, runs.map(function(run) {
			var left = percent(h.now, run.start);

			return E('span', { 'class': 'xpon-' + run.tone, 'style': 'left:%.3f%%;width:%.3f%%'.format(left, percent(h.now, run.end) - left) });
		})));
}

function errorRows(s) {
	var tone = s && errorTone(s);

	if (!tone)
		return [];
	if (tone == 'ok')
		return [ [ key(0, tone), _('Bit errors'), _('None') ] ];
	return [
		[ _('FEC corrected bytes'), s[8], 'warn' ], [ _('FEC uncorrectable code words'), s[9], 'bad' ], [ _('BIP errors'), s[10], 'bad' ]
	].filter(function(e) { return e[1]; }).map(function(e) { return [ key(0, e[2]), e[0], String(e[1]) ]; });
}

/* The times without a link that began within the record, the oldest first. */
function outages(port, changes) {
	var list = [], open = null, speed = 0;

	changes.forEach(function(c, i) {
		if (!c.up) {
			if (i && !open)
				list.push(open = { port: port, from: c.time, light: c.light });
			return;
		}
		if (open) {
			open.to = c.time;
			open.speed = c.speed;
			open.before = speed;
		} else if (c.drops) {
			list.push({ port: port, from: c.time, to: c.time, drops: c.drops, speed: c.speed, before: speed });
		}
		open = null;
		speed = c.speed;
	});
	return list;
}

function strip(port, changes, now) {
	var fibre = /^pon/.test(port), current = changes[changes.length - 1];
	var marks = [];

	changes.forEach(function(c, i) {
		var left = percent(now, c.time), right = percent(now, i + 1 < changes.length ? changes[i + 1].time : now);
		var tone = c.up ? (fibre ? 'ok' : widgets.speedTone(c.speed)) : fibre ? 'bad' : 'off';

		marks.push(E('span', { 'class': 'xpon-' + tone, 'style': 'left:%.3f%%;width:%.3f%%'.format(left, right - left) }));
	});
	/* On top of the rest, so that the shortest drop shows too. */
	outages(port, changes).forEach(function(o) {
		marks.push(E('span', { 'class': 'xpon-history-drop', 'style': 'left:%.3f%%'.format(percent(now, o.from)) }));
	});

	return row(fibre ? 'PON' : port.toUpperCase(),
		!current.up ? _('No link') : fibre || !(current.speed > 0) ? _('Connected') : widgets.speedText(current.speed),
		E('div', { 'class': 'xpon-history-strip' }, marks));
}

function detail(o) {
	if (o.drops > 1)
		return _('%d interruptions of less than 2 s').format(o.drops);
	if (o.light === false)
		return _('Loss of signal (LOS)');
	if (o.light)
		return _('Optical signal present, ONU not in service');
	if (o.speed > 0 && o.before > 0 && o.speed != o.before)
		return _('%s after the interruption, %s before').format(widgets.speedText(o.speed), widgets.speedText(o.before));
	return '-';
}

function table(list, now) {
	return E('div', { 'class': 'xpon-scroll' }, E('table', { 'class': 'table' }, [
		E('tr', { 'class': 'tr table-titles' }, [
			[ _('Port'), '10%' ], [ _('Link down'), '20%' ], [ _('Link up'), '20%' ], [ _('Duration'), '15%' ], [ _('Details') ]
		].map(function(column) {
			return E('th', { 'class': 'th', 'width': column[1] }, column[0]);
		}))
	].concat(list.length ? list.map(function(o) {
		return E('tr', { 'class': 'tr' }, [
			[ _('Port'), /^pon/.test(o.port) ? 'PON' : o.port.toUpperCase() ],
			[ _('Link down'), dateTime(o.from) ],
			[ _('Link up'), o.to ? dateTime(o.to) : _('Still down') ],
			[ _('Duration'), o.drops ? _('Less than 2 s') : duration((o.to || now) - o.from) ],
			[ _('Details'), detail(o) ]
		].map(function(cell) {
			return E('td', { 'class': 'td', 'data-title': cell[0] }, [ cell[1] ]);
		}));
	}) : E('tr', { 'class': 'tr placeholder' }, E('td', { 'class': 'td', 'colspan': '5' }, E('em', {}, _('No link interruption recorded.')))))));
}

function axis(now) {
	return E('div', { 'class': 'xpon-history-axis' }, hours(now).map(function(hour) {
		return E('span', {
			'class': hour.getHours() % 6 ? 'xpon-history-minor' : null,
			'style': '--at:%.2f'.format(percent(now, hour / 1000))
		}, clockHour(hour));
	}));
}

/* The link of a port from @from to @to. A drop in that time comes first, however short. */
function linkState(h, list, port, from, to) {
	var drop = list.filter(function(o) { return o.port == port && o.from < to && (o.to || h.now) >= from; })[0];
	var state = h.changes[port].filter(function(c) { return c.time < to; }).pop();

	if (drop)
		return [ 'bad', drop.drops ? _('Link down, less than 2 s') : _('Link down, %s').format(duration((drop.to || h.now) - drop.from)) ];
	if (!state)
		return [ 'off', '-' ];
	if (!state.up)
		return [ 'off', _('No link') ];
	if (/^pon/.test(port) || !(state.speed > 0))
		return [ 'ok', _('Connected') ];
	return [ widgets.speedTone(state.speed), widgets.speedText(state.speed) ];
}

/*
 * How long the PON link has been up, and what interrupted it. The state that the
 * record began with has no count of drops: the link can be older than that.
 */
function summary(h, port, list) {
	var last = h.changes[port][h.changes[port].length - 1];
	var count = function(of) {
		return list.filter(of).reduce(function(n, o) { return n + (o.drops || 1); }, 0);
	};
	var time = duration(h.now - last.time);
	var lost = count(function(o) { return o.light === false; }), other = count(function(o) { return o.light !== false; });
	var down = list.reduce(function(sum, o) { return sum + (o.to || h.now) - o.from; }, 0);

	return E('div', { 'class': 'xpon-history-summary' }, [
		[ last.up ? _('Online time') : _('Offline time'), last.up && last.drops == null ? _('More than %s').format(time) : time,
		  last.up ? (last.drops == null ? _('Recorded since %s') : _('Since %s')).format(dateTime(last.time)) : last.light === false ? _('Loss of signal') : _('Optical signal present'), last.up ? 'ok' : 'bad' ],
		[ _('Loss of signal (LOS)'), lost, _('No light on the fibre'), lost ? 'bad' : 'ok' ],
		[ _('Other interruptions'), other, _('Optical signal present, or less than 2 s'), other ? 'warn' : 'ok' ],
		[ _('Total downtime'), down ? duration(down) : _('None'), _('In the last 24 hours'), down ? 'warn' : 'ok' ]
	].map(function(cell) {
		return E('div', { 'class': 'xpon-' + cell[3] }, [
			E('span', {}, cell[0]), E('strong', {}, String(cell[1])), E('small', { 'class': 'xpon-note' }, cell[2])
		]);
	}));
}

/* All values of the interval under the pointer, in a box beside it. */
function readout(ev, body, h, curves, ports, list, gauges) {
	var plot = body.querySelector('.xpon-history-axis').getBoundingClientRect(), box = body.getBoundingClientRect();
	var x = (ev.clientX - plot.left) / plot.width, tip = body.querySelector('.xpon-history-tip');
	var time = h.now - (1 - x) * DAY, rows = [], sample, left;

	if (x < 0 || x > 1) {
		body.classList.remove('xpon-history-on');
		return;
	}
	sample = h.samples.filter(function(s) { return s[0] <= time && time < s[0] + h.step; })[0];
	time = sample ? sample[0] : time - time % h.step;
	x = percent(h.now, time) / 100;

	graphs.forEach(function(graph, i) {
		curves[i].mark(sample);
		graph.lines.forEach(function(line, n) {
			var v = sample ? line.value(sample, h) : null;

			rows.push([ key(n), line.label || graph.title, v != null ? withUnit(graph, v, graph.digits < 2) : sample && line.none || '-',
				v != null && gauges[i] ? widgets.level(Object.assign({}, gauges[i], { value: v }))[1] : '' ]);
		});
	});
	rows = rows.concat(errorRows(sample), ports.map(function(port) {
		var link = linkState(h, list, port, time, time + h.step);

		return [ key(0, link[0]), /^pon/.test(port) ? 'PON' : port.toUpperCase(), link[1] ];
	}));
	L.dom.content(tip, [ E('strong', {}, dateTime(time, true)) ].concat(rows.map(function(r) {
		return E('div', {}, [ r[0], r[1], E('b', { 'class': r[3] || '' }, r[2]) ]);
	})));
	body.classList.add('xpon-history-on');
	body.style.setProperty('--x', x);

	left = plot.left - box.left + x * plot.width;
	left = x > 0.5 ? left - tip.offsetWidth - 12 : left + 12;
	tip.style.left = Math.max(0, Math.min(left, box.width - tip.offsetWidth)) + 'px';
	tip.style.top = Math.max(0, Math.min(ev.clientY - box.top - 24, box.height - tip.offsetHeight)) + 'px';
}

function draw(h, gauges) {
	var ports = Object.keys(h.changes || {}).sort(function(a, b) {
		return /^pon/.test(b) - /^pon/.test(a) || (a < b ? -1 : 1);
	});
	var list = [], body, curves, pon = ports.filter(function(port) { return /^pon/.test(port); })[0];

	ports.forEach(function(port) { list = list.concat(outages(port, h.changes[port])); });
	list.sort(function(a, b) { return b.from - a.from; });

	curves = graphs.map(function(graph, i) { return curve(graph, h, gauges[i]); });
	body = E('div', { 'class': 'xpon-history' }, curves.map(function(c) { return c.row; }).concat(errorStrip(h), ports.map(function(port) { return strip(port, h.changes[port], h.now); }), [
		row('', '', axis(h.now)),
		E('div', { 'class': 'xpon-history-tip' })
	]));
	body.addEventListener('pointermove', function(ev) { readout(ev, body, h, curves, ports, list, gauges); });
	body.addEventListener('pointerleave', function() { body.classList.remove('xpon-history-on'); });

	return E('div', {}, [
		pon ? summary(h, pon, list.filter(function(o) { return o.port == pon; })) : '',
		body,
		E('div', { 'class': 'xpon-gauge-legend' }, [
			[ 'ok', _('Normal') ], [ 'warn', _('Warning') ], [ 'bad', _('Alarm') ]
		].map(function(zone) {
			return E('span', {}, [ E('i', { 'class': 'xpon-zone xpon-' + zone[0] }), zone[1] ]);
		})),
		E('p', { 'class': 'xpon-note' }, _('Each point covers %d minutes: the minimum of the optical power and the voltage, the maximum of the temperature and the bias current, and the average of the traffic. The data is held in memory and is cleared by a restart of the ONU.').format(h.step / 60)),
		table(list, h.now)
	]);
}

return baseclass.extend({
	/*
	 * The section for a status page. It keeps itself up to date. @light: returns
	 * the gauges of the received and the transmitted power.
	 */
	section: function(light) {
		var node = E('div', {}, E('em', { 'class': 'spinning' }, _('Loading…')));
		var update = function() {
			return L.resolveDefault(callHistory(), {}).then(function(h) {
				/* Not under the pointer of somebody who reads a value. */
				if (node.querySelector('.xpon-history-on'))
					return;
				widgets.refresh(node, h.samples ? draw(h, widgets.gauges.apply(widgets, light())) : E('em', {}, _('No data available.')));
			});
		};

		poll.add(update, 60);
		update();
		return widgets.section(_('Last 24 hours'), node);
	}
});
