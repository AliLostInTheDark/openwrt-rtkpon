'use strict';
'require view';
'require form';
'require rpc';
'require poll';
'require uci';

const callInfo = rpc.declare({
	object: 'luci.cpufreq',
	method: 'info',
	expect: {}
});

const callTelemetry = rpc.declare({
	object: 'luci.cpufreq',
	method: 'telemetry',
	expect: {}
});

const HISTORY_MAX = 60;
const SERIES_COLORS = [
	'var(--primary-color-high, #0069d6)',
	'var(--success-color-high, #2e8b57)',
	'var(--warn-color-high, #d97706)',
	'var(--error-color-high, #dc2626)',
	'#7c3aed',
	'#0891b2'
];

function fmtMHz(khz) {
	if (khz == null || isNaN(khz))
		return '-';
	return (khz / 1000).toFixed(khz % 1000 ? 1 : 0) + ' MHz';
}

function fmtTemp(mc) {
	if (mc == null || isNaN(mc))
		return '-';
	return (mc / 1000).toFixed(1) + ' \u00B0C';
}

function progressBar(pct, label) {
	const clamped = Math.max(0, Math.min(100, Math.round(pct)));
	return E('div', { 'class': 'cbi-progressbar', 'title': label },
		E('div', { 'style': 'width:%d%%'.format(clamped) })
	);
}

function renderChart(title, unit, seriesList, yMin, yMax) {
	const w = 420, h = 136;
	const padL = 56, padR = 10, padT = 10, padB = 18;
	const plotW = w - padL - padR;
	const plotH = h - padT - padB;
	const span = Math.max(1, yMax - yMin);

	const svgNS = 'http://www.w3.org/2000/svg';
	const svg = document.createElementNS(svgNS, 'svg');
	svg.setAttribute('viewBox', '0 0 ' + w + ' ' + h);
	svg.setAttribute('style', 'width:100%;height:auto;display:block;font-family:inherit;font-size:10px;');

	const gridSteps = 4;
	for (let i = 0; i <= gridSteps; i++) {
		const frac = i / gridSteps;
		const y = padT + plotH * frac;
		const val = yMax - span * frac;

		const line = document.createElementNS(svgNS, 'line');
		line.setAttribute('x1', padL);
		line.setAttribute('x2', w - padR);
		line.setAttribute('y1', y.toFixed(1));
		line.setAttribute('y2', y.toFixed(1));
		line.setAttribute('stroke', 'var(--border-color-medium, currentColor)');
		line.setAttribute('stroke-opacity', '0.35');
		line.setAttribute('stroke-width', '1');
		svg.appendChild(line);

		const lbl = document.createElementNS(svgNS, 'text');
		lbl.setAttribute('x', '4');
		lbl.setAttribute('y', (y + 3.5).toFixed(1));
		lbl.setAttribute('text-anchor', 'start');
		lbl.setAttribute('fill', 'var(--text-color-medium, currentColor)');
		lbl.textContent = Math.round(val) + unit;
		svg.appendChild(lbl);
	}

	const legendItems = [];

	seriesList.forEach(function(s, idx) {
		const color = SERIES_COLORS[idx % SERIES_COLORS.length];
		const pts = s.values || [];
		const lastVal = pts.length ? pts[pts.length - 1] : null;

		legendItems.push(E('span', {
			'style': 'display:inline-flex;align-items:center;gap:5px;margin-right:12px;font-size:0.9em;'
		}, [
			E('span', {
				'style': 'display:inline-block;width:10px;height:3px;background:' + color + ';'
			}),
			E('span', {}, s.label + (lastVal != null ? ': ' + lastVal.toFixed(s.decimals || 0) + unit : ''))
		]));

		if (pts.length < 2)
			return;

		const coords = pts.map(function(v, i) {
			const x = padL + (i / (HISTORY_MAX - 1)) * plotW;
			const clamped = Math.max(yMin, Math.min(yMax, v));
			const y = padT + (1 - (clamped - yMin) / span) * plotH;
			return x.toFixed(1) + ',' + y.toFixed(1);
		}).join(' ');

		const poly = document.createElementNS(svgNS, 'polyline');
		poly.setAttribute('fill', 'none');
		poly.setAttribute('stroke', color);
		poly.setAttribute('stroke-width', '2');
		poly.setAttribute('points', coords);
		svg.appendChild(poly);
	});

	return E('div', {
		'style': 'min-width:0;padding:10px 12px;border:1px solid var(--border-color-medium, rgba(127,127,127,0.3));border-radius:4px;background:var(--background-color-medium, transparent);'
	}, [
		E('div', { 'style': 'font-weight:bold;margin-bottom:6px;' }, title),
		svg,
		E('div', { 'style': 'margin-top:6px;display:flex;flex-wrap:wrap;gap:4px;' }, legendItems)
	]);
}

return view.extend({
	prevStat: null,
	freqHistory: {},
	tempHistory: {},

	load: function() {
		return Promise.all([
			callInfo(),
			callTelemetry(),
			uci.load('cpufreq')
		]);
	},

	computeUsage: function(statList) {
		const result = [];
		const nextMap = {};

		(statList || []).forEach(function(item) {
			nextMap[item.name] = item;
		});

		if (this.prevStat) {
			(statList || []).forEach(function(cur) {
				const prev = this.prevStat[cur.name];
				let pct = 0;
				if (prev) {
					const dTotal = cur.total - prev.total;
					const dIdle = cur.idle - prev.idle;
					if (dTotal > 0)
						pct = ((dTotal - dIdle) / dTotal) * 100;
				}
				result.push({ name: cur.name, pct: pct });
			}, this);
		} else {
			(statList || []).forEach(function(cur) {
				const pct = cur.total > 0 ? ((cur.total - cur.idle) / cur.total) * 100 : 0;
				result.push({ name: cur.name, pct: pct });
			});
		}

		this.prevStat = nextMap;
		return result;
	},

	recordHistory: function(tel) {
		const cpus = tel.cpus || [];
		if (cpus.length) {
			cpus.forEach(function(c) {
				if (!this.freqHistory[c.id])
					this.freqHistory[c.id] = [];
				const val = (c.online && c.cur_freq != null) ? (c.cur_freq / 1000) : 0;
				this.freqHistory[c.id].push(val);
				if (this.freqHistory[c.id].length > HISTORY_MAX)
					this.freqHistory[c.id].shift();
			}, this);
		} else {
			(tel.policies || []).forEach(function(p) {
				if (!this.freqHistory[p.id])
					this.freqHistory[p.id] = [];
				if (p.cur_freq != null) {
					this.freqHistory[p.id].push(p.cur_freq / 1000);
					if (this.freqHistory[p.id].length > HISTORY_MAX)
						this.freqHistory[p.id].shift();
				}
			}, this);
		}

		(tel.thermals || []).forEach(function(z) {
			const key = z.type || z.id;
			if (!this.tempHistory[key])
				this.tempHistory[key] = [];
			if (z.temp != null) {
				this.tempHistory[key].push(z.temp / 1000);
				if (this.tempHistory[key].length > HISTORY_MAX)
					this.tempHistory[key].shift();
			}
		}, this);
	},

	renderHardware: function(info) {
		const cpu = info.cpu || {};
		const policies = info.policies || [];
		const caches = info.caches || [];
		const firstPol = policies[0] || {};

		const revStr = (cpu.variant != null && cpu.revision != null)
			? ('r' + parseInt(cpu.variant, 16) + 'p' + parseInt(cpu.revision, 10))
			: '-';
		const implNames = { '0x41': 'ARM', '0x42': 'Broadcom', '0x43': 'Cavium', '0x51': 'Qualcomm', '0x61': 'Apple' };
		const partNames = {
			'0xd03': 'Cortex-A53', '0xd04': 'Cortex-A35', '0xd05': 'Cortex-A55',
			'0xd07': 'Cortex-A57', '0xd08': 'Cortex-A72', '0xd09': 'Cortex-A73',
			'0xd0a': 'Cortex-A75', '0xd0b': 'Cortex-A76', '0xd0c': 'Neoverse-N1'
		};
		const implLbl = implNames[cpu.implementer] ? (implNames[cpu.implementer] + ' (' + cpu.implementer + ')') : (cpu.implementer || '-');
		const partLbl = partNames[cpu.part] ? (partNames[cpu.part] + ' (' + cpu.part + ')') : (cpu.part || '-');
		const idStr = [implLbl, partLbl, revStr !== '-' ? revStr : null].filter(Boolean).join(' / ') || '-';
		const latencyStr = firstPol.transition_latency != null
			? (firstPol.transition_latency >= 1000
				? (firstPol.transition_latency / 1000).toFixed(1) + ' \u00B5s'
				: firstPol.transition_latency + ' ns')
			: '-';
		const physCores = cpu.physical_cores || cpu.cores || 0;
		const logCpus = cpu.logical_cpus || cpu.cores || 0;
		const tpc = cpu.threads_per_core || 1;
		const sock = cpu.sockets || 1;

		const hwRows = [
			[_('Board / Model'), cpu.board || cpu.hardware || cpu.model || '-'],
			[_('Architecture / ISA'), (cpu.uname_m ? cpu.uname_m + ' (' : '') + (cpu.cpu_compatible || cpu.model || '-') + (cpu.uname_m ? ')' : '')],
			[_('Vendor / Core / Rev'), idStr],
			[_('Physical Cores / Threads'), '%d physical cores, %d logical threads (%d thread/core, %d socket)'.format(physCores, logCpus, tpc, sock)],
			[_('Online / Present CPUs'), '%s / %s'.format(cpu.online || '-', cpu.present || '-')],
			[_('Scaling Driver'), firstPol.driver || _('Unavailable')],
			[_('Transition Latency'), latencyStr],
			[_('Clock Policies'), policies.length === 1
				? '%s (%s: %s)'.format(firstPol.id, _('shared CPUs'), firstPol.related_cpus || '-')
				: String(policies.length)],
			[_('Turbo Boost'), info.boost_supported
				? (info.boost ? _('Supported (Enabled)') : _('Supported (Disabled)'))
				: _('Not exposed by kernel')],
			[_('BogoMIPS'), cpu.bogomips || '-'],
			[_('ISA & Crypto Extensions'), cpu.features || '-']
		];

		const hwTable = E('table', { 'class': 'table' },
			hwRows.map(function(r) {
				return E('tr', { 'class': 'tr' }, [
					E('td', { 'class': 'td left', 'width': '33%', 'data-title': _('Property') }, r[0]),
					E('td', { 'class': 'td left', 'data-title': r[0], 'style': 'overflow-wrap:anywhere;word-break:break-word;' }, r[1])
				]);
			})
		);

		const cacheHeader = E('tr', { 'class': 'tr table-titles' }, [
			E('th', { 'class': 'th' }, _('Level')),
			E('th', { 'class': 'th' }, _('Type')),
			E('th', { 'class': 'th' }, _('Size')),
			E('th', { 'class': 'th' }, _('Associativity')),
			E('th', { 'class': 'th' }, _('Line Size')),
			E('th', { 'class': 'th' }, _('Shared CPUs'))
		]);

		const cacheRows = caches.length
			? caches.map(function(c) {
				return E('tr', { 'class': 'tr' }, [
					E('td', { 'class': 'td', 'data-title': _('Level') }, c.level != null ? 'L' + c.level : '-'),
					E('td', { 'class': 'td', 'data-title': _('Type') }, c.type || '-'),
					E('td', { 'class': 'td', 'data-title': _('Size') }, c.size || '-'),
					E('td', { 'class': 'td', 'data-title': _('Associativity') }, c.ways != null ? c.ways + '-way' : '-'),
					E('td', { 'class': 'td', 'data-title': _('Line Size') }, c.line_size != null ? c.line_size + ' B' : '-'),
					E('td', { 'class': 'td', 'data-title': _('Shared CPUs') }, c.shared_cpus || '-')
				]);
			})
			: [E('tr', { 'class': 'tr placeholder' },
				E('td', { 'class': 'td', 'colspan': 6 }, _('No cache topology exposed in sysfs.'))
			)];

		const vulns = cpu.vulnerabilities || [];
		const vulnHeader = E('tr', { 'class': 'tr table-titles' }, [
			E('th', { 'class': 'th', 'width': '33%' }, _('Vulnerability')),
			E('th', { 'class': 'th' }, _('Mitigation Status'))
		]);
		const vulnRows = vulns.map(function(v) {
			return E('tr', { 'class': 'tr' }, [
				E('td', { 'class': 'td', 'data-title': _('Vulnerability') }, v.name),
				E('td', { 'class': 'td', 'data-title': _('Mitigation Status'), 'style': 'overflow-wrap:anywhere;word-break:break-word;' }, v.status)
			]);
		});

		const blocks = [
			hwTable,
			E('h4', { 'style': 'margin-top:12px;' }, _('Cache Hierarchy')),
			E('table', { 'class': 'table' }, [cacheHeader].concat(cacheRows))
		];
		if (vulnRows.length) {
			blocks.push(E('h4', { 'style': 'margin-top:12px;' }, _('CPU Vulnerabilities')));
			blocks.push(E('table', { 'class': 'table' }, [vulnHeader].concat(vulnRows)));
		}
		return E('div', {}, blocks);
	},

	renderUsageAndThermal: function(tel, usage) {
		const usageHeader = E('tr', { 'class': 'tr table-titles' }, [
			E('th', { 'class': 'th', 'width': '20%' }, _('CPU')),
			E('th', { 'class': 'th' }, _('Utilization'))
		]);

		const usageRows = usage.map(function(u) {
			const label = u.name === 'cpu' ? _('All Cores') : u.name.toUpperCase();
			return E('tr', { 'class': 'tr' }, [
				E('td', { 'class': 'td', 'data-title': _('CPU') }, label),
				E('td', { 'class': 'td', 'data-title': _('Utilization') }, progressBar(u.pct, '%.1f%%'.format(u.pct)))
			]);
		});

		const polHeader = E('tr', { 'class': 'tr table-titles' }, [
			E('th', { 'class': 'th' }, _('Policy')),
			E('th', { 'class': 'th' }, _('Governor')),
			E('th', { 'class': 'th' }, _('Current')),
			E('th', { 'class': 'th' }, _('Min / Max')),
			E('th', { 'class': 'th' }, _('Load Average'))
		]);

		const polRows = (tel.policies || []).map(function(p, idx) {
			return E('tr', { 'class': 'tr' }, [
				E('td', { 'class': 'td', 'data-title': _('Policy') }, p.id),
				E('td', { 'class': 'td', 'data-title': _('Governor') }, p.governor || '-'),
				E('td', { 'class': 'td', 'data-title': _('Current') }, fmtMHz(p.cur_freq)),
				E('td', { 'class': 'td', 'data-title': _('Min / Max') }, fmtMHz(p.min_freq) + ' / ' + fmtMHz(p.max_freq)),
				E('td', { 'class': 'td', 'data-title': _('Load Average') }, idx === 0 ? (tel.loadavg || '-') : '')
			]);
		});

		const thermHeader = E('tr', { 'class': 'tr table-titles' }, [
			E('th', { 'class': 'th', 'width': '25%' }, _('Thermal Zone')),
			E('th', { 'class': 'th', 'width': '15%' }, _('Temperature')),
			E('th', { 'class': 'th' }, _('Thermal Headroom')),
			E('th', { 'class': 'th', 'width': '20%' }, _('Passive / Critical'))
		]);

		const thermRows = (tel.thermals || []).length
			? tel.thermals.map(function(z) {
				const maxRef = z.critical || 110000;
				const pct = (z.temp / maxRef) * 100;
				const trips = (z.passive ? fmtTemp(z.passive) : '-') + ' / ' + (z.critical ? fmtTemp(z.critical) : '-');
				return E('tr', { 'class': 'tr' }, [
					E('td', { 'class': 'td', 'data-title': _('Thermal Zone') }, z.type || z.id),
					E('td', { 'class': 'td', 'data-title': _('Temperature') }, fmtTemp(z.temp)),
					E('td', { 'class': 'td', 'data-title': _('Thermal Headroom') }, progressBar(pct, fmtTemp(z.temp))),
					E('td', { 'class': 'td', 'data-title': _('Passive / Critical') }, trips)
				]);
			})
			: [E('tr', { 'class': 'tr placeholder' },
				E('td', { 'class': 'td', 'colspan': 4 }, _('No thermal sensors reported.'))
			)];

		return E('div', {}, [
			E('table', { 'class': 'table' }, [polHeader].concat(polRows)),
			E('h4', { 'style': 'margin-top:12px;' }, _('CPU Usage')),
			E('table', { 'class': 'table' }, [usageHeader].concat(usageRows)),
			E('h4', { 'style': 'margin-top:12px;' }, _('Thermal Sensors')),
			E('table', { 'class': 'table' }, [thermHeader].concat(thermRows))
		]);
	},

	renderCharts: function(info) {
		let maxFreqMHz = 1200;
		(info.policies || []).forEach(function(p) {
			const allF = (p.available_frequencies || []).concat(p.boost_frequencies || []);
			allF.forEach(function(f) {
				if (f / 1000 > maxFreqMHz)
					maxFreqMHz = Math.ceil(f / 100000) * 100;
			});
		});

		const freqCharts = Object.keys(this.freqHistory).sort().map(function(k) {
			const label = k.toUpperCase();
			return renderChart(label + ' ' + _('Frequency'), ' MHz', [{
				label: label,
				values: this.freqHistory[k],
				decimals: 0
			}], 0, maxFreqMHz);
		}, this);

		const tempCharts = Object.keys(this.tempHistory).sort().map(function(k) {
			return renderChart(k + ' ' + _('Temperature'), ' \u00B0C', [{
				label: k,
				values: this.tempHistory[k],
				decimals: 1
			}], 20, 120);
		}, this);

		const gridStyle = 'display:grid;grid-template-columns:repeat(auto-fit,minmax(min(100%,max(320px,46%)),1fr));gap:12px;';

		return E('div', {}, [
			E('h4', { 'style': 'margin:0 0 8px;' }, _('Per-Core Frequency History')),
			E('div', { 'style': gridStyle + 'margin-bottom:14px;' }, freqCharts),
			E('h4', { 'style': 'margin:0 0 8px;' }, _('Thermal History (CPU & Optical BOSA)')),
			E('div', { 'style': gridStyle }, tempCharts)
		]);
	},

	populateFreqOptions: function(opt, pol, includeEmpty, emptyLabel) {
		if (includeEmpty)
			opt.value('', emptyLabel || _('Default'));
		const freqs = [];
		const seen = {};
		const base = pol.available_frequencies || [];
		const boost = pol.boost_frequencies || [];

		base.forEach(function(f) {
			if (!seen[f]) {
				seen[f] = true;
				freqs.push({ f: f, turbo: false });
			}
		});
		boost.forEach(function(f) {
			if (!seen[f]) {
				seen[f] = true;
				freqs.push({ f: f, turbo: true });
			}
		});
		freqs.sort(function(a, b) { return a.f - b.f; });

		freqs.forEach(function(item) {
			opt.value(String(item.f), fmtMHz(item.f) + (item.turbo ? ' (' + _('Turbo') + ')' : ''));
		});
	},

	render: function(data) {
		const self = this;
		const info = data[0] || {};
		const tel = data[1] || {};
		const policies = info.policies || [];
		const firstPol = policies[0] || {};

		this.recordHistory(tel);
		const initialUsage = this.computeUsage(tel.stat);

		const liveContainer = E('div', { 'id': 'cpufreq-live' }, this.renderUsageAndThermal(tel, initialUsage));
		const chartContainer = E('div', { 'id': 'cpufreq-charts' }, this.renderCharts(info));

		const m = new form.Map('cpufreq', _('CPU Frequency Scaling & Telemetry'),
			_('Native Linux kernel cpufreq control and hardware telemetry. Settings apply immediately and persist across reboots when enabled.'));

		const s = m.section(form.NamedSection, 'main', 'global', _('Scaling Policy'));
		s.anonymous = true;

		s.option(form.Flag, 'enabled', _('Enable CPU Scaling Settings'));

		if (info.boost_supported) {
			const boostOpt = s.option(form.Flag, 'boost', _('Enable Turbo Boost'),
				_('Unlocks turbo-mode OPPs (e.g. 1100/1200 MHz on RTL9607DQ) via /sys/devices/system/cpu/cpufreq/boost.'));
			boostOpt.default = '0';
		}

		let modeOpt = s.option(form.ListValue, 'mode', _('Control Scope'));
		modeOpt.value('all', _('All Cores / Shared Cluster'));
		modeOpt.value('per_cpu', _('Per-CPU Frequency Control'));
		modeOpt.default = 'all';

		let govOpt = s.option(form.ListValue, 'governor', _('Governor / Scheduler'),
			_('Kernel cpufreq governor controlling how clock frequency scales with load.'));
		govOpt.value('', _('Keep Kernel Default'));
		(firstPol.available_governors || []).forEach(function(g) {
			govOpt.value(g, g);
		});
		govOpt.depends('mode', 'all');

		let lockOpt = s.option(form.ListValue, 'lock_freq', _('Frequency Lock (Fixed)'),
			_('Locks min and max frequency to a single OPP. Leave unlocked for dynamic scaling.'));
		this.populateFreqOptions(lockOpt, firstPol, true, _('Unlocked (Dynamic)'));
		lockOpt.depends('mode', 'all');

		let minOpt = s.option(form.ListValue, 'min_freq', _('Minimum Frequency'),
			_('Lower frequency floor when dynamic scaling is active.'));
		this.populateFreqOptions(minOpt, firstPol, true, _('Hardware Minimum'));
		minOpt.depends({ mode: 'all', lock_freq: '' });

		let maxOpt = s.option(form.ListValue, 'max_freq', _('Maximum Frequency'),
			_('Upper frequency ceiling when dynamic scaling is active.'));
		this.populateFreqOptions(maxOpt, firstPol, true, _('Hardware Maximum'));
		maxOpt.depends({ mode: 'all', lock_freq: '' });

		const cpuCount = (info.cpu && info.cpu.cores) ? info.cpu.cores : (tel.cpus ? tel.cpus.length : 0);
		if (cpuCount > 0) {
			const sharedNote = policies.length === 1
				? _('Note: All cores share clock domain %s (%s); changing one core updates the shared cluster clock.').format(firstPol.id, firstPol.related_cpus || '-')
				: _('Configure independent governor, fixed lock, and min/max frequencies per CPU core.');

			for (let c = 0; c < cpuCount; c++) {
				const cid = 'cpu' + c;
				if (!uci.get('cpufreq', cid))
					uci.add('cpufreq', 'cpu', cid);

				const cs = m.section(form.NamedSection, cid, 'cpu',
					_('CPU%d Frequency Control').format(c),
					c === 0 ? sharedNote : null);
				cs.anonymous = true;

				let cGov = cs.option(form.ListValue, 'governor', _('Governor / Policy'),
					_('Kernel cpufreq governor applied to CPU%d.').format(c));
				cGov.value('', _('Keep Kernel Default'));
				(firstPol.available_governors || []).forEach(function(g) {
					cGov.value(g, g);
				});

				let cLock = cs.option(form.ListValue, 'lock_freq', _('Frequency Lock (Fixed)'),
					_('Locks CPU%d min and max frequency to a single OPP.').format(c));
				self.populateFreqOptions(cLock, firstPol, true, _('Unlocked (Dynamic)'));

				let cMin = cs.option(form.ListValue, 'min_freq', _('Minimum Frequency'),
					_('Lower frequency floor for CPU%d during dynamic scaling.').format(c));
				self.populateFreqOptions(cMin, firstPol, true, _('Hardware Minimum'));
				cMin.depends('lock_freq', '');

				let cMax = cs.option(form.ListValue, 'max_freq', _('Maximum Frequency'),
					_('Upper frequency ceiling for CPU%d during dynamic scaling.').format(c));
				self.populateFreqOptions(cMax, firstPol, true, _('Hardware Maximum'));
				cMax.depends('lock_freq', '');
			}
		}

		poll.add(function() {
			return callTelemetry().then(function(t) {
				self.recordHistory(t);
				const usage = self.computeUsage(t.stat);
				L.dom.content(liveContainer, self.renderUsageAndThermal(t, usage));
				L.dom.content(chartContainer, self.renderCharts(info));
			});
		}, 2);

		return m.render().then(function(formEl) {
			return E('div', {}, [
				E('div', { 'class': 'cbi-section' }, [
					E('h3', {}, _('Live Telemetry')),
					liveContainer
				]),
				E('div', { 'class': 'cbi-section' }, [
					E('h3', {}, _('Frequency & Temperature History')),
					chartContainer
				]),
				E('div', { 'class': 'cbi-section' }, [
					E('h3', {}, _('Hardware CPU Details')),
					self.renderHardware(info)
				]),
				formEl
			]);
		});
	}
});
