'use strict';
'require view';
'require rpc';
'require ui';

const callBenchStatus = rpc.declare({
	object: 'luci.cpufreq',
	method: 'bench_status',
	expect: {}
});

const callBenchmark = rpc.declare({
	object: 'luci.cpufreq',
	method: 'benchmark',
	params: [ 'suite' ],
	expect: {}
});

const callBenchResult = rpc.declare({
	object: 'luci.cpufreq',
	method: 'bench_result',
	expect: {}
});

const callInstallBench = rpc.declare({
	object: 'luci.cpufreq',
	method: 'install_bench',
	params: [ 'pkg' ],
	expect: {}
});

// the jobs run in the background on the device: start one, then poll for its result
function runJob(start) {
	return start().then(function(res) {
		if (!res || !res.started)
			return { ok: false, message: res && res.busy ? _('Another benchmark is still running.') : _('Failed to start the job.'),
			         error: res && res.busy ? _('Another benchmark is still running.') : _('Failed to start the job.') };

		return new Promise(function(resolve) {
			const poll = function() {
				callBenchResult().then(function(r) {
					if (r && r.pending)
						window.setTimeout(poll, 2000);
					else
						resolve(r);
				}).catch(function() {
					window.setTimeout(poll, 2000);
				});
			};
			window.setTimeout(poll, 2000);
		});
	});
}

return view.extend({
	running: false,

	load: function() {
		return callBenchStatus();
	},

	renderStatus: function(st) {
		const t = st.tools || {};
		const rows = [
			[_('CPU Cores / Clock'), '%d cores @ %s MHz'.format(st.cores || 0, st.freq_mhz || 0)],
			[_('CPU Temperature'), st.temp_c != null ? st.temp_c + ' \u00B0C' : '-'],
			[_('CoreMark (DMIPS equivalent)'), t.coremark ? _('Installed') : _('Not installed')],
			[_('OpenSSL (ARMv8 CE / NEON)'), t.openssl ? _('Installed') : _('Not installed')],
			[_('stress-ng (CPU / Cache / RAM)'), t.stress_ng ? _('Installed') : _('Not installed (optional via apk)')]
		];

		return E('table', { 'class': 'table' }, rows.map(function(r) {
			return E('tr', { 'class': 'tr' }, [
				E('td', { 'class': 'td left', 'width': '33%', 'data-title': _('Component') }, r[0]),
				E('td', { 'class': 'td left', 'data-title': r[0], 'style': 'overflow-wrap:anywhere;word-break:break-word;' }, r[1])
			]);
		}));
	},

	renderSuiteResult: function(title, res) {
		if (!res)
			return E('div', {});

		const statusText = res.ok
			? _('Completed (exit 0) — %s MHz, Temp: %s \u2192 %s \u00B0C').format(
				res.freq_mhz || '-',
				res.temp_start != null ? res.temp_start : '-',
				res.temp_end != null ? res.temp_end : '-')
			: _('Failed%s: %s').format(
				res.exit_code != null ? ' (exit ' + res.exit_code + ')' : '',
				res.error || _('Unknown error'));

		const nodes = [
			E('h4', { 'style': 'margin:12px 0 6px;' }, title),
			E('div', { 'class': res.ok ? 'alert-message notice' : 'alert-message warning' }, statusText)
		];

		if (res.rows && res.rows.length) {
			const hdr = E('tr', { 'class': 'tr table-titles' }, [
				E('th', { 'class': 'th', 'width': '35%' }, _('Metric')),
				E('th', { 'class': 'th', 'width': '30%' }, _('Measured')),
				E('th', { 'class': 'th' }, _('Details'))
			]);
			const rows = res.rows.map(function(r) {
				return E('tr', { 'class': 'tr' }, [
					E('td', { 'class': 'td', 'data-title': _('Metric') }, r.metric),
					E('td', { 'class': 'td', 'data-title': _('Measured') }, r.value),
					E('td', { 'class': 'td', 'data-title': _('Details'), 'style': 'overflow-wrap:anywhere;word-break:break-word;' }, r.detail || '-')
				]);
			});
			nodes.push(E('table', { 'class': 'table' }, [hdr].concat(rows)));
		}

		if (res.log) {
			nodes.push(E('details', { 'style': 'margin:12px 0 24px;' }, [
				E('summary', { 'style': 'cursor:pointer;margin-bottom:6px;' }, _('Raw output / stderr')),
				E('pre', { 'style': 'white-space:pre-wrap;overflow:auto;max-height:240px;word-break:break-word;max-width:100%;box-sizing:border-box;font-size:0.85em;' }, res.log)
			]));
		}

		return E('div', {}, nodes);
	},

	render: function(st) {
		const self = this;
		const statusBox = E('div', {}, this.renderStatus(st || {}));
		const bannerBox = E('div', {});
		const resultsBox = E('div', {},
			E('p', {}, _('Select a benchmark below to measure CPU compute (CoreMark), ARMv8 Crypto/NEON throughput, or stress-ng CPU/Cache/RAM performance.'))
		);

		const buttons = [];
		function setBusy(busy) {
			self.running = busy;
			buttons.forEach(function(b) { b.disabled = busy; });
		}

		function refreshStatus() {
			return callBenchStatus().then(function(updated) {
				L.dom.content(statusBox, self.renderStatus(updated || {}));
				return updated;
			});
		}

		function runOne(suite, label) {
			setBusy(true);
			L.dom.content(bannerBox, E('div', { 'class': 'alert-message notice' }, _('Running %s...').format(label)));
			return runJob(function() { return callBenchmark(suite); }).then(function(res) {
				L.dom.content(bannerBox, E('div', {}));
				L.dom.content(resultsBox, self.renderSuiteResult(label, res));
				return refreshStatus();
			}).catch(function(err) {
				L.dom.content(bannerBox, E('div', { 'class': 'alert-message warning' },
					_('%s failed: %s').format(label, err && err.message ? err.message : String(err))));
			}).finally(function() {
				setBusy(false);
			});
		}

		const btnCoremark = E('button', {
			'class': 'btn cbi-button-action',
			'style': 'margin:0;',
			'click': ui.createHandlerFn(this, function() {
				return runOne('coremark', _('CoreMark 1.0'));
			})
		}, _('Run CoreMark'));

		const btnCrypto = E('button', {
			'class': 'btn cbi-button-action',
			'style': 'margin:0;',
			'click': ui.createHandlerFn(this, function() {
				return runOne('crypto', _('ARMv8 Crypto & NEON (OpenSSL)'));
			})
		}, _('Run Crypto'));

		const btnStress = E('button', {
			'class': 'btn cbi-button-action',
			'style': 'margin:0;',
			'click': ui.createHandlerFn(this, function() {
				return runOne('stress', _('stress-ng (CPU / Cache / RAM)'));
			})
		}, _('Run stress-ng'));

		const btnAll = E('button', {
			'class': 'btn cbi-button-apply',
			'style': 'margin:0;',
			'click': ui.createHandlerFn(this, function() {
				setBusy(true);
				const outNodes = [];
				L.dom.content(resultsBox, E('div', {}));
				const suites = [
					['coremark', _('CoreMark 1.0')],
					['crypto', _('ARMv8 Crypto & NEON (OpenSSL)')],
					['stress', _('stress-ng (CPU / Cache / RAM)')]
				];
				let chain = Promise.resolve();
				suites.forEach(function(item) {
					chain = chain.then(function() {
						L.dom.content(bannerBox, E('div', { 'class': 'alert-message notice' }, _('Running %s...').format(item[1])));
						return runJob(function() { return callBenchmark(item[0]); }).then(function(res) {
							outNodes.push(self.renderSuiteResult(item[1], res));
							L.dom.content(resultsBox, outNodes);
						});
					});
				});
				return chain.then(function() {
					L.dom.content(bannerBox, E('div', {}));
					return refreshStatus();
				}).finally(function() {
					setBusy(false);
				});
			})
		}, _('Run All'));

		const btnInstall = E('button', {
			'class': 'btn cbi-button-neutral',
			'style': 'margin:0;',
			'click': ui.createHandlerFn(this, function() {
				setBusy(true);
				L.dom.content(bannerBox, E('div', { 'class': 'alert-message notice' }, _('Checking internet reachability and installing missing packages via apk...')));
				return runJob(function() { return callInstallBench('all'); }).then(function(res) {
					const ok = res && res.ok;
					const msg = (res && res.message) ? res.message : _('Package installation failed.');
					const prefix = (res && res.offline) ? '\u26A0 ' : '';
					L.dom.content(bannerBox, E('div', { 'class': ok ? 'alert-message notice' : 'alert-message warning' }, prefix + msg));
					if (res && res.log) {
						L.dom.content(resultsBox, E('details', { 'open': !ok }, [
							E('summary', {}, _('apk output')),
							E('pre', { 'style': 'white-space:pre-wrap;overflow-x:auto;word-break:break-word;max-width:100%;box-sizing:border-box;font-size:0.85em;' }, res.log)
						]));
					}
					return refreshStatus();
				}).finally(function() {
					setBusy(false);
				});
			})
		}, _('Install Missing Packages (apk)'));

		buttons.push(btnCoremark, btnCrypto, btnStress, btnAll, btnInstall);

		return E('div', {}, [
			E('h2', {}, _('CPU & Crypto Benchmarks')),
			E('div', { 'class': 'cbi-section' }, [
				E('h3', {}, _('Environment & Installed Tools')),
				statusBox
			]),
			E('div', { 'class': 'cbi-section' }, [
				E('h3', {}, _('Run Benchmarks')),
				E('div', { 'style': 'display:flex;flex-wrap:wrap;gap:8px;margin-bottom:10px;' }, buttons),
				bannerBox,
				resultsBox
			])
		]);
	},

	handleSaveApply: null,
	handleSave: null,
	handleReset: null
});
