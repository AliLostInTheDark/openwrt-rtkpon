'use strict';
'require view';
'require poll';
'require dom';
'require ui';
'require omci.rpc as omci';
'require omci.mib as mib';
'require xpon.history as history';
'require xpon.ports as ports';
'require xpon.widgets as widgets';

function text(value, fallback) {
	return value == null || value === '' ? (fallback || '-') : String(value);
}

function yesno(value) {
	return value ? _('Yes') : _('No');
}

function hex(value, width) {
	if (value == null)
		return '-';
	return '0x' + Number(value).toString(16).toUpperCase().padStart(width || 2, '0');
}

function onuTypeText(name) {
	var map = {
		other: _('Other'), sfu: 'SFU', hgu: 'HGU',
		mdu: 'MDU', sbu: 'SBU', mtu: 'MTU', cbu: 'CBU'
	};
	if (name == null || name === '')
		return '-';
	return map[String(name).toLowerCase()] || String(name).toUpperCase();
}

function trafficMgmtText(value) {
	switch (Number(value)) {
	case 0: return _('Priority controlled');
	case 1: return _('Rate controlled');
	case 2: return _('Priority and rate controlled');
	default: return text(value);
	}
}

/* What each workaround of an OLT profile does. */
var quirkTexts = {
	'allow-set-create': _('A Set on an unknown managed entity creates it'),
	'fake-unsupported-success': _('Unsupported requests are acknowledged'),
	'ignore-unsupported-uni': _('Requests for unknown UNIs are ignored'),
	'sanitize-version': _('Invalid characters in the OLT version are removed'),
	'zte-vlan-tag-mode': _('VLAN tagging operations use the ZTE format'),
	'dasan-multicast-ani': _('Multicast uses the DASAN provisioning')
};

function loidStatusText(name) {
	if (name == null || name === '' || String(name).toLowerCase() == 'initial')
		return '-';
	return String(name);
}

function profileNameText(name) {
	var map = {
		auto: _('Auto'), generic: _('Generic'), 'nokia-alcl': _('Nokia / Alcatel-Lucent'),
		dasan: _('DASAN'), huawei: _('Huawei'), fiberhome: _('FiberHome'),
		zte: _('ZTE'), genexis: _('Genexis'), unspecified: _('Unspecified')
	};
	if (name == null || name === '')
		return '-';
	return map[String(name).toLowerCase()] || String(name);
}

/* The profile in use, and the setting if it is another one. */
function profileText(status) {
	var used = profileNameText(status.olt_profile_effective_name), set = profileNameText(status.olt_profile_configured_name);

	return used == set || set == '-' ? used : _('%s, set to %s').format(used, set);
}

/* enum omci_fec_status: 2 is active. */
function fec(value) {
	return value == 2 ? _('on') : _('off');
}

/* OPTICAL_FRONTEND_ALARM_* bits */
var opticalAlarms = [
	[ 0, _('low transmit optical power') ], [ 1, _('high transmit optical power') ],
	[ 2, _('low laser bias current') ], [ 3, _('high laser bias current') ],
	[ 4, _('low received optical power') ], [ 5, _('high received optical power') ],
	[ 6, _('low supply voltage') ], [ 7, _('high supply voltage') ],
	[ 8, _('low temperature') ], [ 9, _('high temperature') ]
];

function vlanText(vlan) {
	if (!vlan || !vlan.mode)
		return _('The service omci-vlan is not running.');

	if (vlan.mode == 'bridge')
		return _('Configured for each port in the VLAN table');

	var mode = { routed: _('Routed'), transparent: _('Transparent'), tagged: _('Tagged'), olt: _('OLT managed'), manual: _('Network configuration') }[vlan.mode] || vlan.mode;
	var detail;

	if (vlan.error)
		detail = _('error: %s').format(vlan.error);
	else if (vlan.source == 'pending')
		detail = _('waiting for the VLAN tagging operations of the OLT');
	else if (vlan.vid)
		detail = _('VLAN %d, priority %d').format(vlan.vid, vlan.prio || 0);
	else
		return mode;

	return '%s, %s'.format(mode, detail);
}

/* A row without a value is hidden until there is one. */
function row(label, value, id, help) {
	var node = widgets.row(label, text(value), help, 'omci-status-' + id);

	node.hidden = text(value) == '-';
	return node;
}

function updateRow(id, value) {
	var node = document.getElementById('omci-status-' + id);

	if (!node)
		return;
	dom.content(node, [ dom.elem(value) ? value : text(value) ]);
	node.parentNode.hidden = text(value) == '-';
}

function group(title, rows, lead) {
	return E('div', { 'class': 'xpon-group' }, [
		E('h4', {}, title), lead ? E('p', {}, lead) : '', widgets.rows(rows)
	]);
}

/* G.984.3 activation states. */
var activation = [
	[ 'O1', _('Initial') ], [ 'O2', _('Standby') ], [ 'O3', _('Serial number') ],
	[ 'O4', _('Ranging') ], [ 'O5', _('Operation') ]
];

function stateText(status) {
	var id = text(status.onu_id);

	switch (status.state) {
	case 1: return _('Initial state: waiting for the downstream optical signal and frame synchronization (LOS and LOF cleared).');
	case 2: return _('Standby state: downstream frame synchronization achieved. Waiting for the Upstream_Overhead message of the OLT.');
	case 3: return _('Serial number state: responding to the serial number requests of the OLT. No ONU-ID has been assigned yet. Check that the serial number is registered on the OLT.');
	case 4: return _('Ranging state: ONU-ID %s assigned. The OLT measures the equalization delay.').format(id);
	case 5: return status.agent_operational ?
		_('Operation state: ONU-ID %s, provisioned by the OLT. The service is available.').format(id) :
		_('Operation state: ONU-ID %s. OMCI provisioning is not completed.').format(id);
	case 6: return _('POPUP state: loss of signal or frame (LOS/LOF) detected. The ONU attempts to restore synchronization.');
	case 7: return _('Emergency stop state: the OLT has disabled this serial number (Disable_Serial_Number message). The ONU does not transmit until the OLT enables it again.');
	default: return _('The PON interface does not operate in GPON mode.');
	}
}

/* The optical module's warning and alarm levels, read once per page. */
var limits = {};

function steps(status) {
	var items = activation.slice(), current = status.state >= 1 && status.state <= 5 ? status.state - 1 : -1;

	if (status.state == 6 || status.state == 7) {
		items.push([ 'O' + status.state, status.state == 6 ? _('POPUP') : _('Emergency stop') ]);
		current = items.length - 1;
	}

	return widgets.stages(items, current, status.state == 1 || status.state >= 6);
}

/*
 * The limits of the module are not in its calibration: these are its ratings and
 * those of ITU-T G.984.2. The class B+ receiver works from -27 to -8 dBm, and with
 * FEC down to -30 dBm (Table V.1). Without FEC, the last 2 dB are the warning.
 */
function rxGauge(status) {
	var fec = status.fec_downstream == 2;

	return {
		title: _('Received optical power'), wavelength: '1490 nm', value: widgets.dbm(status.bosa_rx_power_nw), limits: limits.rx,
		unit: 'dBm', digits: 2, min: -35, max: -5, safe: [ fec ? -27 : -25, -10 ], hard: [ fec ? -30 : -27, -8 ],
		note: fec ? _('Class B+: sensitivity -27 dBm, -30 dBm with FEC, overload -8 dBm') : _('Class B+: sensitivity -27 dBm, overload -8 dBm'),
		empty: _('Loss of signal'), emptyBad: true
	};
}

/*
 * ITU-T G.984.2 class B+ launches 0.5 to 5 dBm. The next dB above that is the
 * warning, and below it the range down to the rating of the module, 0 dBm.
 */
function txGauge(status) {
	return {
		title: _('Transmitted optical power'), wavelength: '1310 nm', value: widgets.dbm(status.bosa_tx_power_nw), limits: limits.tx,
		unit: 'dBm', digits: 2, min: -2, max: 8, step: 1, safe: [ 0.5, 5 ], hard: [ 0, 6 ],
		note: _('Class B+: launch power 0.5 to 5 dBm'), empty: _('Transmitter off')
	};
}

function optics(status) {
	return widgets.optics(rxGauge(status), txGauge(status), widgets.reading(status.bosa_temperature_mc, 1e3),
		widgets.reading(status.bosa_bias_ua, 1e3), widgets.reading(status.bosa_voltage_uv, 1e6));
}

/* The fibre port in the picture of the sockets. */
function ponPort(status) {
	var rx = rxGauge(status), tx = txGauge(status), fault = widgets.lightFault(rx, tx);
	var detail = [ rx, tx ].map(function(g) {
		return g.value == null ? g.empty : '%s %s\u00a0dBm'.format(g == rx ? 'RX' : 'TX', g.value.toFixed(2));
	}).join(', ');

	if (rx.value == null || status.state == 1 || status.state == 6)
		return { detail: detail, tone: 'bad', state: _('Loss of signal') };
	if (status.state == 7)
		return { detail: detail, tone: 'bad', state: _('Disabled by the OLT') };
	if (status.state != 5 || !status.agent_operational)
		return { detail: detail, tone: 'warn', state: status.state >= 2 ? _('Activation in progress') : _('Off') };
	return { detail: detail, tone: fault ? 'warn' : 'ok', state: fault || _('Online') };
}

function mibLink(label, class_id, entity_id) {
	return E('a', { 'href': '%s#%d/%d'.format(L.url('admin/pon/omci/mib/read'), class_id, entity_id) }, [ label ]);
}

/* The services that the OLT has set up, one row for each GEM port. */
function provisioned(objects) {
	var vlans = mib.provisionedVlans(objects), paths = mib.dataPaths(objects);
	var multicast = mib.oltServices(objects).multicast_gems, rules = [];

	if (!(objects || []).some(mib.oltProvisioned))
		return E('p', {}, _('The OLT has not provisioned a service yet. The GEM ports are listed after the activation and the OMCI provisioning.'));
	if (!paths.length)
		return E('p', {}, _('The OLT has created managed entities, but no GEM port. No traffic can be forwarded.'));

	Object.keys(vlans).forEach(function(vid) {
		var rule = mib.oltPriority(objects, +vid);

		if (rule)
			rules.push(widgets.row(_('VLAN %d').format(vid), rule, _('VLAN tagging operation of the OLT for upstream frames of this VLAN.')));
	});

	return E([], [
		simpleTable([ _('VLAN'), _('Priority'), _('GEM port'), _('Direction'), _('Alloc-ID') ], paths.map(function(p) {
			var gem = objects.filter(function(o) {
				return o.class_id == 268 && mib.be16(mib.hexBytes(o.data), 0) == p.gem;
			})[0];

			return [
				p.filterVids.length ? p.filterVids.join(', ') : _('Any'),
				multicast.indexOf(p.gem) >= 0 ? _('Multicast') : !p.prios.length ? _('None') :
					p.prios.length == 8 ? _('All') : p.prios.join(', '),
				gem ? mibLink(p.gem, 268, gem.entity_id) : p.gem,
				p.direction,
				p.alloc == null ? _('None, no upstream traffic') : mibLink(p.alloc, 262, p.tcontEntity)
			];
		})),
		rules.length ? widgets.rows(rules) : ''
	]);
}

function oltVendorText(olt) {
	var id = olt && (olt.vendor_id || olt.vendor);
	if (olt && olt.vendor_name && id)
		return '%s (%s)'.format(olt.vendor_name, id);
	return text(id);
}

/* The state of the line as [ words, class, what it means and what to do ]. */
function verdict(status) {
	var alarms = 0, rx = widgets.dbm(status.bosa_rx_power_nw), detail = stateText(status);

	(status.omci_alarms || []).forEach(function(a) {
		/* A LAN port without a cable is no fault of the line */
		if (a['class'] == 263)
			alarms += (a.alarms || []).length;
	});

	if (status.state == 5 && status.agent_operational)
		return alarms ? [ _('Online, alarms active'), 'xpon-warn', detail ] : [ _('Online'), 'xpon-ok', detail ];
	if (status.state >= 3 && status.state <= 5)
		return [ _('Activation in progress'), 'xpon-warn', detail ];
	if (status.state == 7)
		return [ _('Disabled by the OLT'), 'xpon-bad', detail ];
	if (rx == null)
		return [ _('Loss of signal'), 'xpon-bad', detail + ' ' + _('Loss of signal (LOS). Check the fibre connector.') ];
	return [ _('Offline'), 'xpon-bad', detail ];
}

function registration(status) {
	var v = verdict(status);

	return E('div', {}, [
		E('div', { 'class': 'xpon-head' }, [ E('h4', {}, _('ONU activation')), E('strong', { 'class': 'xpon-tone ' + v[1] }, v[0]) ]),
		steps(status),
		E('p', { 'class': 'xpon-stage-text' }, [ v[2] ])
	]);
}

/* Every alarm the agent can raise, with the names of omcid: ANI-G (class 263) and PPTP Ethernet UNI 1 (class 11) */
var omciAlarms = [
	[ 263, 'low-rx-power', _('Low received optical power'), _('The received optical power is below the threshold. Check the connectors for contamination and the fibre for tight bends.') ],
	[ 263, 'high-rx-power', _('High received optical power'), _('The received optical power is above the threshold and can overload the receiver. Insert an optical attenuator.') ],
	[ 263, 'sf', _('Signal fail'), _('The downstream bit error rate exceeds the SF threshold.') ],
	[ 263, 'sd', _('Signal degrade'), _('The downstream bit error rate exceeds the SD threshold.') ],
	[ 263, 'low-tx-power', _('Low transmit optical power'), _('The transmit optical power is below the lower threshold.') ],
	[ 263, 'high-tx-power', _('High transmit optical power'), _('The transmit optical power is above the upper threshold.') ],
	[ 263, 'laser-bias', _('Laser bias current'), _('The laser bias current is above the threshold. Laser end of life is pending.') ],
	[ 11, 'lan-los', _('LAN-LOS, port 1'), _('No carrier at the Ethernet UNI.') ]
];

/* A LAN port without a cable is no fault: it gets the milder colour. */
function alarmPanel(status) {
	var list = Array.isArray(status.omci_alarms) && status.channel_up !== false ? status.omci_alarms : null;
	var module = opticalAlarms.filter(function(a) { return status.bosa_alarms & (1 << a[0]); });
	var active = 0, notes = [], cells = omciAlarms.map(function(alarm) {
		var tone = alarm[0] == 263 ? 'bad' : 'warn';
		var entry = (list || []).filter(function(a) {
			return a['class'] == alarm[0] && (alarm[0] == 263 || (parseInt(a.entity, 16) & 0xff) == 1) &&
			       (a.alarms || []).indexOf(alarm[1]) >= 0;
		})[0];

		if (entry) {
			active++;
			notes.push(E('p', { 'class': 'xpon-alarm-text xpon-' + tone }, [
				E('strong', {}, alarm[2]), ': ', alarm[3], ' ',
				entry.reported ? _('Reported to the OLT.') : _('Not reported, as alarm reporting control (ARC) is active.')
			]));
		}
		return E('li', { 'class': entry ? 'xpon-' + tone : '' }, [
			alarm[2], E('small', {}, entry ? _('Active') : list ? _('Clear') : _('Unknown'))
		]);
	});

	if (module.length)
		notes.push(E('p', { 'class': 'xpon-alarm-text xpon-warn' }, [
			E('strong', {}, _('Optical transceiver')), ': ', module.map(function(a) { return a[1]; }).join(', ')
		]));

	return E('div', {}, [
		E('div', { 'class': 'xpon-head' }, [ E('h4', {}, _('Alarms')),
			E('span', {}, !list ? _('Not available while the OMCC is not established') : active ? _('%d active').format(active) : _('None active')) ]),
		E('ul', { 'class': 'xpon-alarms' }, cells)
	].concat(notes));
}

/* Works without HTTPS too, where the browser offers no clipboard API. */
function copyText(ev) {
	var button = ev.currentTarget, text = button.textContent;
	var field = E('textarea', { 'readonly': '', 'style': 'position:fixed;opacity:0' }, [ text ]), copied;

	button.parentNode.appendChild(field);
	field.select();
	copied = document.execCommand('copy');
	field.remove();
	button.focus();
	if (!copied)
		return;
	button.textContent = _('Copied');
	window.setTimeout(function() { button.textContent = text; }, 1500);
}

/* Who talks to whom, in one line. */
function identityStrip(status) {
	var identity = status.identity || {}, serial = text(identity.serial);
	var item = function(name, value) {
		return value == '-' ? '' : E('div', {}, [ E('dt', {}, name), E('dd', {}, [ value ]) ]);
	};

	return E('div', { 'class': 'xpon-panel xpon-strip' }, [
		E('dl', {}, [
			item(_('ONU'), text(identity['equipment-id'])),
			serial == '-' ? '' : item(_('Serial number'), E('button', { 'type': 'button', 'title': _('Copy'), 'click': copyText }, [ serial ])),
			item(_('ONU-ID'), text(status.onu_id))
		]),
		E('dl', {}, [
			item(_('OLT'), oltVendorText(status.olt)),
			item(_('OLT profile'), profileText(status)),
			item(_('MIB data sync'), text(status.mib_sync))
		])
	]);
}

function fecText(status) {
	return _('FEC: downstream %s, upstream %s').format(fec(status.fec_downstream), fec(status.fec_upstream));
}

function values(status) {
	var identity = status.identity || {};
	var olt = status.olt || {};
	var v = {
		gem_port: status.gem_port == 0xffff ? _('Not assigned') : text(status.gem_port),
		channel_up: yesno(status.channel_up),
		agent_enabled: yesno(status.agent_enabled),
		agent_operational: yesno(status.agent_operational),
		permissive: yesno(status.permissive),
		fake_omci: yesno(status.fake_omci),
		reboot: status.reboot == null ? '-' : yesno(status.reboot),
		onu_type: onuTypeText(status.onu_type_name),
		uni_count: text(status.uni_count),
		traffic_management_option: status.traffic_management_option == null ? '-' : trafficMgmtText(status.traffic_management_option),
		uapi: '%s / client %s (%s)'.format(text(status.uapi_version), text(status.client_uapi_version), status.uapi_compatible ? _('Compatible') : _('Mismatch')),
		quirks: (status.olt_profile_quirk_names || []).map(function(q) { return quirkTexts[q] || q; }).join('; ') || _('None'),
		mib_objects: text(status.mib_objects),
		rx_packets: text(status.rx_packets), rx_bytes: text(status.rx_bytes), rx_dropped: text(status.rx_dropped),
		tx_packets: text(status.tx_packets), tx_bytes: text(status.tx_bytes), tx_errors: text(status.tx_errors),
		responses: text(status.responses), duplicates: text(status.duplicates), unsupported: text(status.unsupported),
		fake_responses: text(status.fake_responses),
		vendor_id: text(identity['vendor-id']),
		hardware_version: text(identity['hardware-version']), software_version_0: text(identity['software-version-0']),
		software_version_1: text(identity['software-version-1']),
		loid_status: loidStatusText(status.loid_status_name),
		omcc_version: identity['omcc-version'] == null ? '-' : '%s (%s)'.format(hex(identity['omcc-version'], 2), identity['omcc-version']),
		olt_equipment: text(olt.equipment_id || olt.model),
		olt_version: text(String(olt.version || '').trim())
	};

	return v;
}

/* Every part that follows the state of the line. */
function update(status, model, devices) {
	var v = values(status), part = function(id, node) {
		var root = document.getElementById(id);

		if (root)
			widgets.refresh(root, node);
	};

	Object.keys(v).forEach(function(key) { updateRow(key, v[key]); });
	part('omci-ports-root', ports.panel(model, fecText(status), ponPort(status), devices, 'gpon'));
	part('omci-optics-root', optics(status));
	part('omci-line-root', registration(status));
	part('omci-alarms-root', alarmPanel(status));
	part('omci-strip-root', identityStrip(status));
}

/* The MIB list is large: read it after rendering, and again only when the MIB changes. */
var cachedObjects = [], cachedEvents = [];

function renderEvents(events) {
	var rows = [];

	if (!events.length) {
		rows.push(E('tr', { 'class': 'tr placeholder' }, [
			E('td', { 'class': 'td', 'colspan': '3' }, E('em', {}, _('No events recorded.')))
		]));
	} else {
		rows = events.slice(0, 30).map(function(ev) {
			var ts = ev.time ? new Date(ev.time * 1000).toLocaleTimeString() : '-';
			return E('tr', { 'class': 'tr' }, [
				E('td', { 'class': 'td', 'data-title': _('Time (uptime)') }, [ '%s (%s)'.format(ts, ev.uptime || '-') ]),
				E('td', { 'class': 'td', 'data-title': _('Type') }, [ String(ev.kind || '-') ]),
				E('td', { 'class': 'td', 'data-title': _('Event') }, [ String(ev.message || '-') ])
			]);
		});
	}

	return E('div', { 'class': 'xpon-scroll' }, E('table', { 'class': 'table' }, [
		E('tr', { 'class': 'tr table-titles' }, [
			E('th', { 'class': 'th', 'width': '25%' }, _('Time (uptime)')),
			E('th', { 'class': 'th', 'width': '15%' }, _('Type')),
			E('th', { 'class': 'th' }, _('Event'))
		])
	].concat(rows)));
}

function fmtEnum(val) {
	if (val == null || val === '')
		return '-';
	return String(val).replace(/^\d+\s*\((.+)\)$/, '$1');
}

function simpleTable(titles, rows) {
	return E('div', { 'class': 'xpon-scroll' }, E('table', { 'class': 'table' }, [
		E('tr', { 'class': 'tr table-titles' }, titles.map(function(t) {
			return E('th', { 'class': 'th' }, t);
		}))
	].concat(rows.map(function(cols) {
		return E('tr', { 'class': 'tr' }, cols.map(function(c, i) {
			return E('td', { 'class': 'td', 'data-title': titles[i] }, [ dom.elem(c) ? c : text(c) ]);
		}));
	}))));
}

function renderOltDetails(objects) {
	var sections = [];
	var qos = mib.linkQos(objects);
	var ports = mib.uniPorts(objects);
	var svcs = mib.oltServices(objects);
	var imgs = mib.softwareImages(objects);

	if (qos.anig || qos.max_gem_payload != null || qos.tconts.length) {
		var qosRows = [];
		if (qos.anig) {
			qosRows.push([ _('DBA status reporting'), yesno(qos.anig.sr_indication), _('The ONU reports its queue occupancy to the OLT for dynamic bandwidth assignment.') ]);
			if (qos.anig.sf_threshold != null || qos.anig.sd_threshold != null)
				qosRows.push([ _('SF and SD thresholds'), '1e-%s / 1e-%s'.format(
					text(qos.anig.sf_threshold), text(qos.anig.sd_threshold)), _('Bit error rates at which signal fail and signal degrade are declared.') ]);
			if (qos.anig.gem_block_length != null)
				qosRows.push([ _('GEM block length'), '%d B'.format(qos.anig.gem_block_length), _('Granularity of the queue occupancy report.') ]);
			if (qos.anig.response_time != null)
				qosRows.push([ _('ONU response time'), '%d ns'.format(qos.anig.response_time), _('Processing time of the ONU before an upstream transmission.') ]);
			if (qos.anig.tconts != null)
				qosRows.push([ _('Total T-CONTs'), String(qos.anig.tconts), _('Number of T-CONTs supported by the ONU.') ]);
		}
		if (qos.max_gem_payload != null)
			qosRows.push([ _('Maximum GEM payload size'), '%d B'.format(qos.max_gem_payload), _('Set by the OLT in the GAL Ethernet profile.') ]);
		qos.tconts.forEach(function(t) {
			qosRows.push([ _('T-CONT %s').format(t.entity),
				_('Alloc-ID %d, %s').format(t.alloc_id, fmtEnum(t.policy)), _('T-CONT with an assigned Alloc-ID, and the scheduling policy of its queues.') ]);
		});
		sections.push(group(_('T-CONTs and ANI'), qosRows.map(function(r, i) {
			return row(r[0], r[1], 'qos_' + i, r[2]);
		})));
	}

	if (ports.length) {
		sections.push(E('div', { 'class': 'xpon-group' }, [
			E('h4', {}, _('User network interfaces (UNI)')),
			E('p', {}, _('UNIs as reported to the OLT. They depend on the ONU type and the configured number of ports, and can differ from the physical ports. A locked UNI does not forward traffic.')),
			simpleTable(
				[ _('Port'), _('Entity ID'), _('Type'), _('Administrative state'), _('Operational state'), _('Modified by the OLT'), _('Details') ],
				ports.map(function(p) {
					return [ p.kind, p.entity, fmtEnum(p.type), fmtEnum(p.admin), fmtEnum(p.oper), yesno(p.olt_written), p.details ];
				})
			)
		]));
	}

	if (svcs.multicast.length || svcs.multicast_gems.length || svcs.ip_hosts.length || svcs.tr069.length) {
		var svcRows = [];
		if (svcs.multicast_gems.length)
			svcRows.push([ _('Multicast GEM port'), svcs.multicast_gems.join(', ') ]);
		svcs.multicast.forEach(function(m) {
			svcRows.push(
				[ _('Multicast profile %s').format(m.entity), fmtEnum(m.igmp_version) ],
				[ _('Immediate leave'), yesno(m.immediate_leave) ],
				[ _('Upstream IGMP'), m.upstream_tci ]);
		});
		svcs.ip_hosts.forEach(function(h) {
			svcRows.push([ _('IP host %s').format(h.entity),
				h.configured ?
					_('IP %s, gateway %s, DNS %s').format(h.ip, h.gateway, h.dns) :
					_('Not provisioned by the OLT') ]);
		});
		svcs.tr069.forEach(function(t) {
			svcRows.push([ _('TR-069 server %s').format(t.entity),
				t.acs ? _('ACS %s (%s)').format(t.acs, fmtEnum(t.admin)) : _('Not configured (%s)').format(fmtEnum(t.admin)) ]);
		});
		sections.push(group(_('Multicast and TR-069 management'), svcRows.map(function(r, i) {
			return row(r[0], r[1], 'oltsvc_' + i);
		})));
	}

	if (imgs.length) {
		sections.push(E('div', { 'class': 'xpon-group' }, [
			E('h4', {}, _('Software images')),
			E('p', {}, _('Software image instances as reported to the OLT. The versions are configured under Settings and are not the OpenWrt version.')),
			simpleTable(
				[ _('Instance'), _('Version'), _('Active'), _('Committed'), _('Valid') ],
				imgs.map(function(im) {
					return [ _('Image %d').format(im.bank), im.version, yesno(im.active), yesno(im.committed), yesno(im.valid) ];
				})
			)
		]));
	}

	return E([], sections);
}

function maskSnapshot(status, vlan, events) {
	var copy = JSON.parse(JSON.stringify(status || {}));

	if (copy.serial) copy.serial = '[masked]';
	if (copy.identity) {
		if (copy.identity.serial) copy.identity.serial = '[masked]';
		if (copy.identity.password) copy.identity.password = '[masked]';
		if (copy.identity.loid) copy.identity.loid = '[masked]';
	}
	return {
		generated_at: new Date().toISOString(),
		status: copy,
		vlan: vlan || null,
		data_paths: mib.dataPaths(cachedObjects),
		provisioned_vlans: mib.provisionedVlans(cachedObjects),
		link_qos: mib.linkQos(cachedObjects),
		uni_ports: mib.uniPorts(cachedObjects),
		olt_services: mib.oltServices(cachedObjects),
		software_images: mib.softwareImages(cachedObjects),
		events: events
	};
}

function loadProvisioned() {
	var node = document.getElementById('omci-provisioned-root');
	var detailsNode = document.getElementById('omci-olt-details-root');

	if (!node)
		return Promise.resolve();
	return L.resolveDefault(omci.mibList(0, mib.classes), []).then(function(objects) {
		cachedObjects = objects || [];
		dom.content(node, provisioned(objects));
		if (detailsNode)
			dom.content(detailsNode, renderOltDetails(cachedObjects));
	});
}

function loadEvents() {
	var node = document.getElementById('omci-events-root');

	if (!node)
		return Promise.resolve();
	return L.resolveDefault(omci.events(0), []).then(function(data) {
		cachedEvents = data;
		dom.content(node, renderEvents(cachedEvents));
	});
}

return view.extend({
	load: function() {
		return Promise.all([
			omci.status(0),
			L.resolveDefault(omci.vlanStatus(), null),
			widgets.limits(),
			L.resolveDefault(omci.events(0), []),
			ports.devices(),
			ports.model(),
			widgets.style()
		]);
	},

	render: function(data) {
		var status = data[0] || {}, vlan = data[1], devices = data[4], model = data[5];
		var mibSync = status.mib_sync, v = values(status), redraw = function() { update(status, model, devices); };

		limits = data[2] || {};
		cachedEvents = data[3];

		poll.add(function() {
			/* A load during an apply finds no configuration, and OLT-G
			 * comes with provisioning: read it all until both are there. */
			return Promise.all([
				status.identity && status.olt ? omci.liveStatus(0) : omci.status(0),
				L.resolveDefault(omci.vlanStatus(), null),
				L.resolveDefault(omci.events(0), null),
				ports.devices()
			]).then(function(next) {
				var vlanNode = document.getElementById('omci-lan-vlan'), evNode = document.getElementById('omci-events-root');

				Object.assign(status, next[0]);
				vlan = next[1];
				devices = next[3];
				redraw();
				if (vlanNode)
					dom.content(vlanNode, [ vlanText(vlan) ]);
				if (next[2] && evNode) {
					cachedEvents = next[2];
					widgets.refresh(evNode, renderEvents(cachedEvents));
				}
				if (status.mib_sync != mibSync) {
					mibSync = status.mib_sync;
					return loadProvisioned();
				}
			});
		}, 10);
		window.setTimeout(loadProvisioned, 0);

		return widgets.page([
			E('div', { 'class': 'xpon-head' }, [
				E('h2', {}, _('GPON Overview')),
				E('div', { 'class': 'xpon-tools' }, [
					E('span', {}, _('Connector')),
					ports.selector(redraw),
					E('button', {
						'class': 'cbi-button cbi-button-reset',
						'type': 'button',
						'disabled': !L.hasViewPermission() || null,
						'click': ui.createHandlerFn(this, function() {
							if (!window.confirm(_('The ONU leaves the Operation state and restarts the activation. The service is interrupted for several seconds. Continue?')))
								return;
							return omci.reRegister(0).then(function() {
								ui.addNotification(null, E('p', _('The activation has been restarted.')), 'info');
								return Promise.all([ omci.status(0), loadEvents() ]).then(function(res) {
									Object.assign(status, res[0]);
									redraw();
								});
							}).catch(function(e) {
								ui.addNotification(null, E('p', _('Cannot restart the activation: %s').format(e.message || e)), 'error');
							});
						})
					}, _('Restart activation'))
				])
			]),
			E('div', { 'id': 'omci-ports-root' }, ports.panel(model, fecText(status), ponPort(status), devices, 'gpon')),
			E('div', { 'class': 'xpon-section' }, [
				E('h3', {}, _('Optical transceiver')),
				E('div', { 'id': 'omci-optics-root' }, optics(status))
			]),
			widgets.section(_('ONU activation and alarms'), [
				E('div', { 'id': 'omci-line-root', 'role': 'status' }, registration(status)),
				E('div', { 'id': 'omci-alarms-root' }, alarmPanel(status))
			]),
			history.section(function() { return [ rxGauge(status), txGauge(status) ]; }),
			widgets.section(_('Provisioned services'),
				E('div', { 'id': 'omci-provisioned-root' }, E('em', { 'class': 'spinning' }, _('Loading…'))),
				[ _('LAN VLAN mode:'), ' ', E('span', { 'id': 'omci-lan-vlan' }, [ vlanText(vlan) ]) ]),
			E('div', { 'id': 'omci-strip-root' }, identityStrip(status)),
			widgets.drawer(_('ONU and OLT'), _('Identification data exchanged over OMCI.'), E('div', { 'class': 'xpon-ends' }, [
				group(_('This ONU'), [
					row(_('Vendor ID'), v.vendor_id, 'vendor_id', _('Vendor of the ONU, 4 characters.')),
					row(_('Hardware version'), v.hardware_version, 'hardware_version'),
					row(_('Software version, image 0'), v.software_version_0, 'software_version_0', _('Software image instance reported to the OLT, not the OpenWrt version.')),
					row(_('Software version, image 1'), v.software_version_1, 'software_version_1'),
					row(_('ONU type'), v.onu_type, 'onu_type', _('SFU: single family unit. HGU: home gateway unit.')),
					row(_('Ethernet UNIs'), v.uni_count, 'uni_count', _('Number of UNIs reported to the OLT.')),
					row(_('LOID authentication'), v.loid_status, 'loid_status', _('Credentials status set by the OLT.'))
				], _('These values are configured on the Settings page.')),
				group(_('OLT'), [
					row(_('Equipment ID'), v.olt_equipment, 'olt_equipment', _('Type of the OLT.')),
					row(_('Version'), v.olt_version, 'olt_version'),
					row(_('Vendor adaptations'), v.quirks, 'quirks', _('Deviations from ITU-T G.988 for interworking with this OLT.'))
				], _('Attributes of the OLT-G managed entity.'))
			])),
			widgets.drawer(_('Event log'), _('State changes and alarms since start-up, most recent first.'),
				E('div', { 'id': 'omci-events-root' }, renderEvents(cachedEvents))),
			widgets.drawer(_('OMCI details'), _('State of the OMCC and message counters.'), [
				group(_('ONU management and control channel (OMCC)'), [
					row(_('OMCC Port-ID'), v.gem_port, 'gem_port', _('GEM port that carries the OMCI messages.')),
					row(_('OMCC established'), v.channel_up, 'channel_up', _('OMCI messages can be exchanged.')),
					row(_('OMCI processing'), v.agent_enabled, 'agent_enabled', _('The ONU responds to OMCI messages.')),
					row(_('Provisioning completed'), v.agent_operational, 'agent_operational', _('The OLT has completed the MIB upload and the provisioning.')),
					row(_('Permissive OMCI processing'), v.permissive, 'permissive'),
					row(_('Unsupported requests acknowledged'), v.fake_omci, 'fake_omci'),
					row(_('OMCI Reboot accepted'), v.reboot, 'reboot'),
					row(_('OMCC version'), v.omcc_version, 'omcc_version', _('Version of the OMCC protocol reported to the OLT.')),
					row(_('Upstream traffic management'), v.traffic_management_option, 'traffic_management_option'),
					row(_('Driver interface'), v.uapi, 'uapi', _('Versions of the interface between the kernel and the OMCI service. They have to match.'))
				]),
				group(_('Message counters'), [
					row(_('Managed entities'), v.mib_objects, 'mib_objects', _('Number of managed entities in the MIB. See the MIB Browser.')),
					row(_('Messages received'), v.rx_packets, 'rx_packets'), row(_('Bytes received'), v.rx_bytes, 'rx_bytes'),
					row(_('Messages dropped'), v.rx_dropped, 'rx_dropped', _('Discarded in the ONU. Normally 0.')),
					row(_('Messages transmitted'), v.tx_packets, 'tx_packets'), row(_('Bytes transmitted'), v.tx_bytes, 'tx_bytes'),
					row(_('Transmit errors'), v.tx_errors, 'tx_errors', _('Normally 0.')),
					row(_('Responses sent'), v.responses, 'responses'),
					row(_('Retransmitted requests'), v.duplicates, 'duplicates', _('Repeated by the OLT after a missing response.')),
					row(_('Unsupported requests'), v.unsupported, 'unsupported', _('Requests that the ONU does not support. See the Diagnostics page.')),
					row(_('Unsupported, acknowledged'), v.fake_responses, 'fake_responses', _('Unsupported requests answered with "command processed successfully".'))
				]),
				E('div', { 'id': 'omci-olt-details-root' }),
				E('div', { 'class': 'xpon-actions' }, E('button', {
					'class': 'cbi-button cbi-button-neutral',
					'type': 'button',
					'click': function() {
						widgets.download(JSON.stringify(maskSnapshot(status, vlan, cachedEvents), null, 2) + '\n',
							'gpon-snapshot-%s.json'.format(new Date().toISOString().replace(/[:.]/g, '-')), 'application/json');
					}
				}, _('Download GPON JSON snapshot')))
			])
		]);
	},

	handleSaveApply: null,
	handleSave: null,
	handleReset: null
});
