'use strict';
'require view';
'require poll';
'require rpc';
'require dom';
'require ui';
'require omci.rpc as omci';
'require omci.mib as mib';
'require xpon.widgets as widgets';

var callDevices = rpc.declare({ object: 'luci-rpc', method: 'getNetworkDevices', expect: { '': {} } });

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
	case 0: return _('Priority');
	case 1: return _('Rate');
	case 2: return _('Priority and rate');
	default: return text(value);
	}
}

/* What each workaround of an OLT profile does. */
var quirkTexts = {
	'allow-set-create': _('A change to an object that does not exist creates it'),
	'fake-unsupported-success': _('Unsupported requests are confirmed'),
	'ignore-unsupported-uni': _('Unknown LAN ports are ignored'),
	'sanitize-version': _('Unreadable OLT version texts are cleaned up'),
	'zte-vlan-tag-mode': _('VLAN rules are read the way ZTE writes them'),
	'dasan-multicast-ani': _('Multicast is set up the way DASAN does it')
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

/* enum omci_fec_status: show On when active (2), otherwise Off. */
function fec(value) {
	return value == 2 ? _('On') : _('Off');
}

/* OPTICAL_FRONTEND_ALARM_* bits */
var opticalAlarms = [
	[ 0, _('transmitted power low') ], [ 1, _('transmitted power high') ],
	[ 2, _('Bias low') ], [ 3, _('Bias high') ],
	[ 4, _('received power low') ], [ 5, _('received power high') ],
	[ 6, _('Voltage low') ], [ 7, _('Voltage high') ],
	[ 8, _('Temperature low') ], [ 9, _('Temperature high') ]
];

function alarms(value) {
	if (value == null)
		return '-';
	var set = opticalAlarms.filter(function(a) { return value & (1 << a[0]); });
	return set.length ? set.map(function(a) { return a[1]; }).join(', ') : _('None');
}

function reading(value, div) {
	return value == null || value === '' ? null : Number(value) / div;
}

function scaled(value, div, digits, unit) {
	return value == null ? '-' : '%s %s'.format((Number(value) / div).toFixed(digits), unit);
}

function vlanText(vlan) {
	if (!vlan || !vlan.mode)
		return _('The omci-vlan service is not running.');

	if (vlan.mode == 'bridge')
		return _('Set for each port in the VLAN table');

	var mode = { routed: _('Routed'), transparent: _('Transparent'), tagged: _('Tagged'), olt: _('Control by OLT') }[vlan.mode] || vlan.mode;
	var detail;

	if (vlan.error)
		detail = _('error: %s').format(vlan.error);
	else if (vlan.source == 'pending')
		detail = _('waiting for the OLT VLAN rule');
	else if (vlan.vid)
		detail = _('VLAN %d, priority %d').format(vlan.vid, vlan.prio || 0);
	else
		return mode;

	return '%s, %s'.format(mode, detail);
}

/* The outlines of the three devices in the picture of the line. */
var icons = {
	home: 'M4 11.5 12 5l8 6.5M6.5 10v9h11v-9M10 19v-5h4v5',
	onu: 'M3.5 9h17v8h-17zM7 13h.01M10 13h.01M13.5 13H17M6 17v2M18 17v2M12 9V5',
	olt: 'M5 4h14v5H5zM5 9.5h14v5H5zM5 15h14v5H5zM8 6.5h.01M8 12h.01M8 17.5h.01M12 6.5h4M12 12h4M12 17.5h4'
};

function device(icon, name, detail) {
	return E('div', { 'class': 'xpon-device' }, [
		E('<svg viewBox="0 0 24 24" aria-hidden="true"><path d="%s"/></svg>'.format(icons[icon])),
		E('strong', {}, name),
		detail && detail != '-' ? E('small', { 'class': 'xpon-note' }, [ detail ]) : ''
	]);
}

/* @tone: ok, warn, bad or off. */
function cable(label, tone) {
	return E('span', { 'class': 'xpon-cable xpon-' + tone }, label);
}

function lanCable(name, link) {
	name = name.toUpperCase();
	if (!link || !link.carrier)
		return cable(_('%s not connected').format(name), 'off');
	if (!(link.speed > 0))
		return cable(name, 'ok');
	if (link.speed < 1000)
		return cable(_('%s %d Mbps, check the cable').format(name, link.speed), 'warn');
	return cable('%s %s Gbps'.format(name, link.speed / 1000), 'ok');
}

/* The way from the home to the OLT, so that a fault shows on which side it is. */
function linkPicture(status, vlan, devices) {
	var ports = (vlan || {}).lan_ports || [], synced = status.state >= 2 && status.state != 6;
	var online = status.state == 5 && status.agent_operational, registering = status.state >= 3 && status.state <= 5;

	return E('div', { 'class': 'xpon-link' }, [
		device('home', _('Your network')),
		E('div', { 'class': 'xpon-cables' }, ports.length ? ports.map(function(name) {
			return lanCable(name, (devices[name] || {}).link);
		}) : cable(_('LAN'), 'off')),
		device('onu', _('This ONU'), text(status.equipment_id)),
		E('div', { 'class': 'xpon-cables' }, [
			synced ? cable(_('2.5 Gbps down'), 'ok') : cable(_('No signal from the OLT'), 'bad'),
			online ? cable(_('1.25 Gbps up'), 'ok') : registering ? cable(_('Registering'), 'warn') : cable(_('Not sending'), 'off')
		]),
		device('olt', _('OLT'), oltVendorText(status.olt))
	]);
}

function updateLink(status, vlan, devices) {
	var node = document.getElementById('omci-link-root');

	if (node)
		dom.content(node, linkPicture(status, vlan, devices));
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

function section(title, rows, lead) {
	return E('div', { 'class': 'cbi-section' }, [
		E('h3', {}, title), lead ? E('p', {}, lead) : '', widgets.rows(rows)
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
	case 1: return _('Waiting for light and downstream frame sync from the OLT.');
	case 2: return _('In sync with the OLT; waiting for its upstream overhead message.');
	case 3: return _('Answering the OLT\'s serial number requests. It has not assigned an ONU ID yet: check that the OLT has this serial number authorised.');
	case 4: return _('The OLT assigned ONU ID %s and is measuring the fibre distance.').format(id);
	case 5: return status.agent_operational ?
		_('Registered as ONU %s and provisioned: the line carries traffic.').format(id) :
		_('Registered as ONU %s; the OLT has not finished OMCI provisioning.').format(id);
	case 6: return _('The downstream signal was lost; waiting for it to return before starting over.');
	case 7: return _('The OLT switched this ONU off (Disable_serial_number). It stays silent until the OLT enables it again.');
	default: return _('The PON port is not running in GPON mode.');
	}
}

/* The optical module's warning and alarm levels, read once per page. */
var limits = {};

function steps(status) {
	var items = activation.slice(), current = status.state >= 1 && status.state <= 5 ? status.state - 1 : -1;

	if (status.state == 6 || status.state == 7) {
		items.push([ 'O' + status.state, status.state == 6 ? _('Signal lost') : _('Emergency stop') ]);
		current = items.length - 1;
	}

	return widgets.stages(items, current, status.state >= 6);
}

function optics(status) {
	/*
	 * The limits of the module are not in its calibration: these are its ratings.
	 * With FEC, G.984.2 Appendix V expects -30 dBm from a class B+ receiver.
	 */
	var corrected = status.fec_downstream == 2;

	return E('div', { 'class': 'xpon-grid' }, [
		widgets.panel(widgets.gauge({
			title: _('Received power'), wavelength: '1490 nm', value: widgets.dbm(status.bosa_rx_power_nw), limits: limits.rx,
			min: -35, max: -5, lo: -27, hi: -8, near: 2, floor: corrected ? -30 : null, loName: _('rated sensitivity'), hiName: _('overload'),
			note: corrected ? _('Rated -27 to -8 dBm, works to about -30 dBm with error correction') : _('Rated receive window, -27 to -8 dBm'), empty: _('No light'), emptyBad: true
		})),
		widgets.panel(widgets.gauge({
			title: _('Transmitted power'), wavelength: '1310 nm', value: widgets.dbm(status.bosa_tx_power_nw), limits: limits.tx,
			min: -2, max: 6, lo: 0, hi: 4, near: 0.5, loName: _('minimum'), hiName: _('maximum'),
			note: _('Rated launch power, 0 to 4 dBm'), empty: _('Laser off')
		})),
		widgets.panel(widgets.gauge({
			title: _('Optics temperature'), value: reading(status.bosa_temperature_mc, 1e3), unit: '°C', digits: 1,
			min: -50, max: 100, lo: -40, hi: 95, near: 10, loName: _('minimum'), hiName: _('maximum'),
			note: _('Operating range, -40 to 95 °C'), empty: _('No reading')
		})),
		widgets.panel(widgets.gauge({
			title: _('Optics voltage'), value: reading(status.bosa_voltage_uv, 1e6), unit: 'V',
			min: 2.8, max: 3.8, lo: 2.97, hi: 3.63, near: 0.1, loName: _('minimum'), hiName: _('maximum'),
			note: _('Operating range, 2.97 to 3.63 V'), empty: _('No reading')
		}))
	]);
}

function mibLink(label, class_id, entity_id) {
	return E('a', { 'href': '%s#%d/%d'.format(L.url('admin/pon/omci/mib/read'), class_id, entity_id) }, [ label ]);
}

/* The services that the OLT has set up, each as its way from the LAN to the OLT. */
function provisioned(objects, vlan) {
	var vlans = mib.provisionedVlans(objects), paths = mib.dataPaths(objects);
	var multicast = mib.oltServices(objects).multicast_gems, settings = [], lead;

	if (!(objects || []).some(mib.oltProvisioned))
		lead = _('The OLT has not set up anything yet. The services appear here once the ONU is registered and the OLT has sent its configuration.');
	else if (!paths.length)
		lead = _('The OLT has set up objects, but no GEM port. No traffic can pass.');
	else
		lead = _('The way of each service between your network and the OLT.');

	Object.keys(vlans).forEach(function(vid) {
		var rule = mib.oltPriority(objects, +vid);

		if (rule)
			settings.push(widgets.row(_('Rule for VLAN %d').format(vid), rule, _('What the OLT accepts from the LAN in this VLAN, and what it does with the priority.')));
	});

	settings.push(row(_('LAN VLAN mode'), vlanText(vlan), 'lan_vlan',
		_('Who adds the VLAN tag of the provider: your router or this ONU. Set on the LAN VLANs page.')));

	return E([], [ E('p', { 'class': 'xpon-lead' }, lead) ].concat(paths.map(function(p) {
		var gem = (objects || []).filter(function(o) {
			return o.class_id == 268 && mib.be16(mib.hexBytes(o.data), 0) == p.gem;
		})[0];
		var isMulticast = multicast.indexOf(p.gem) >= 0;
		var steps = [ [ _('LAN'), vlanText(vlan) ] ];

		steps.push([ p.filterVids.length ? _('VLAN %s').format(p.filterVids.join(', ')) : _('No VLAN filter'),
			     isMulticast ? _('Multicast, such as IPTV') :
			     !p.prios.length ? _('No priority is sent here') :
			     p.prios.length == 8 ? _('All priorities') : _('Priority %s').format(p.prios.join(', ')) ]);
		steps.push([ gem ? mibLink(_('GEM port %d').format(p.gem), 268, gem.entity_id) : _('GEM port %d').format(p.gem),
			     _('The channel on the fibre, %s').format(p.direction.toLowerCase()) ]);
		steps.push([ p.alloc == null ? _('No Alloc-ID') : mibLink(_('Alloc-ID %d').format(p.alloc), 262, p.tcontEntity),
			     p.alloc == null ? _('Cannot send upstream') : _('The OLT grants upstream bandwidth to it') ]);
		steps.push([ _('OLT'), _('Your provider') ]);
		return widgets.path(steps);
	})).concat(widgets.rows(settings)));
}

function oltVendorText(olt) {
	var id = olt && (olt.vendor_id || olt.vendor);
	if (olt && olt.vendor_name && id)
		return '%s (%s)'.format(olt.vendor_name, id);
	return text(id);
}

/* The state of the line in one sentence, and what to do about it. */
function verdict(status) {
	var alarms = 0, rx = widgets.dbm(status.bosa_rx_power_nw), cls = 'xpon-bad', title, detail = stateText(status);

	(status.omci_alarms || []).forEach(function(a) {
		/* A LAN port without a cable is no fault of the line */
		if (a['class'] == 263)
			alarms += (a.alarms || []).length;
	});

	if (status.state == 5 && status.agent_operational) {
		title = alarms ? _('Online, with alarms') : _('Online');
		cls = alarms ? 'xpon-warn' : 'xpon-ok';
		if (alarms)
			detail += ' ' + _('The ONU reports a problem with the optical line. See Alarms below.');
	} else if (status.state == 5 || status.state == 4 || status.state == 3) {
		title = _('Registering');
		cls = 'xpon-warn';
	} else if (status.state == 7) {
		title = _('Blocked by the OLT');
	} else {
		title = rx == null ? _('No signal') : _('Offline');
		if (rx == null)
			detail += ' ' + _('Check the fibre connector: no light arrives.');
	}

	return E('div', { 'class': 'xpon-verdict ' + cls }, [ E('strong', {}, title), E('p', {}, [ detail ]) ]);
}

/* Alarm names from omcid's status */
var omciAlarmNames = {
	'low-rx-power': [ _('Low received power'), _('Too little light arrives. Common causes are a dirty or loose connector or a bent fibre.') ],
	'high-rx-power': [ _('High received power'), _('Too much light arrives and can overload the receiver. An attenuator helps.') ],
	'sf': [ _('Signal fail'), _('So many bit errors that the line is not usable.') ],
	'sd': [ _('Signal degrade'), _('More bit errors than normal. The line still works.') ],
	'low-tx-power': [ _('Low transmitted power'), _('The laser is too weak. The OLT may lose the ONU.') ],
	'high-tx-power': [ _('High transmitted power'), _('The laser is too strong and can disturb the line.') ],
	'laser-bias': [ _('Laser bias'), _('The laser needs more current than it should, which happens when it ages.') ],
	'lan-los': [ _('No link on LAN port 1'), _('No device is connected to the first LAN port, or it is off.') ]
};

/* Every alarm the agent can raise: ANI-G (class 263) and PPTP Ethernet UNI 1 (class 11) */
var omciAlarmRows = [
	[ 263, 'low-rx-power' ], [ 263, 'high-rx-power' ], [ 263, 'sf' ], [ 263, 'sd' ],
	[ 263, 'low-tx-power' ], [ 263, 'high-tx-power' ], [ 263, 'laser-bias' ],
	[ 11, 'lan-los' ]
];

function omciAlarmState(list, row, channelUp) {
	var entry;

	if (channelUp != null && !channelUp)
		return _('Unavailable (channel down)');
	if (!Array.isArray(list))
		return '-';
	entry = list.filter(function(a) {
		return a['class'] == row[0] && (row[0] == 263 || (parseInt(a.entity, 16) & 0xff) == 1) &&
		       (a.alarms || []).indexOf(row[1]) >= 0;
	})[0];
	if (!entry)
		return E('span', { 'class': 'xpon-pill xpon-ok' }, _('Clear'));

	return E('span', { 'class': 'xpon-pill xpon-bad' },
		entry.reported ? _('Active, the OLT was told') : _('Active, held back by the OLT'));
}

function values(status) {
	var identity = status.identity || {};
	var olt = status.olt || {};
	var v = {
		onu_id: text(status.onu_id),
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
		profile: profileText(status),
		quirks: (status.olt_profile_quirk_names || []).map(function(q) { return quirkTexts[q] || q; }).join('; ') || _('None'),
		mib_sync: text(status.mib_sync),
		mib_objects: text(status.mib_objects),
		rx_packets: text(status.rx_packets), rx_bytes: text(status.rx_bytes), rx_dropped: text(status.rx_dropped),
		tx_packets: text(status.tx_packets), tx_bytes: text(status.tx_bytes), tx_errors: text(status.tx_errors),
		responses: text(status.responses), duplicates: text(status.duplicates), unsupported: text(status.unsupported),
		fake_responses: text(status.fake_responses),
		serial: text(identity.serial), vendor_id: text(identity['vendor-id']),
		hardware_version: text(identity['hardware-version']), software_version_0: text(identity['software-version-0']),
		software_version_1: text(identity['software-version-1']), equipment_id: text(identity['equipment-id']),
		loid_status: loidStatusText(status.loid_status_name),
		omcc_version: identity['omcc-version'] == null ? '-' : '%s (%s)'.format(hex(identity['omcc-version'], 2), identity['omcc-version']),
		olt_vendor: oltVendorText(olt), olt_equipment: text(olt.equipment_id || olt.model),
		olt_version: text(String(olt.version || '').trim()),
		fec_downstream: fec(status.fec_downstream), fec_upstream: fec(status.fec_upstream),
		bosa_bias: scaled(status.bosa_bias_ua, 1e3, 1, 'mA'),
		bosa_alarms: alarms(status.bosa_alarms)
	};

	omciAlarmRows.forEach(function(row, i) {
		v['omci_alarm_' + i] = omciAlarmState(status.omci_alarms, row, status.channel_up);
	});

	return v;
}

function update(status) {
	var v = values(status);
	Object.keys(v).forEach(function(key) { updateRow(key, v[key]); });

	/* A screen reader reads the verdict out each time that it is replaced. */
	var verdictNode = document.getElementById('omci-verdict-root'), next = verdict(status);
	if (verdictNode && !next.isEqualNode(verdictNode.firstChild))
		dom.content(verdictNode, next);

	var stepsNode = document.getElementById('omci-steps-root'), opticsNode = document.getElementById('omci-optics-root');
	if (stepsNode) {
		dom.content(stepsNode, steps(status));
		dom.content(opticsNode, optics(status));
	}
}

/* The MIB list is large: read it after rendering, and again only when the MIB changes. */
var cachedObjects = [], cachedEvents = [];

function renderEvents(events) {
	var rows = [];

	if (!events.length) {
		rows.push(E('tr', { 'class': 'tr placeholder' }, [
			E('td', { 'class': 'td left', 'colspan': '3' }, E('em', {}, _('Nothing has happened yet.')))
		]));
	} else {
		rows = events.slice(0, 30).map(function(ev) {
			var ts = ev.time ? new Date(ev.time * 1000).toLocaleTimeString() : '-';
			return E('tr', { 'class': 'tr' }, [
				E('td', { 'class': 'td left', 'data-title': _('Time (since start)') }, [ '%s (%s)'.format(ts, ev.uptime || '-') ]),
				E('td', { 'class': 'td left', 'data-title': _('Type') }, [ String(ev.kind || '-') ]),
				E('td', { 'class': 'td left', 'data-title': _('Event') }, [ String(ev.message || '-') ])
			]);
		});
	}

	return E('table', { 'class': 'table' }, [
		E('tr', { 'class': 'tr table-titles' }, [
			E('th', { 'class': 'th left', 'width': '20%' }, _('Time (since start)')),
			E('th', { 'class': 'th left', 'width': '12%' }, _('Type')),
			E('th', { 'class': 'th left' }, _('Event'))
		])
	].concat(rows));
}

function fmtEnum(val) {
	if (val == null || val === '')
		return '-';
	return String(val).replace(/^\d+\s*\((.+)\)$/, '$1');
}

function simpleTable(titles, rows) {
	return E('div', { 'class': 'xpon-scroll' }, E('table', { 'class': 'table' }, [
		E('tr', { 'class': 'tr table-titles' }, titles.map(function(t) {
			return E('th', { 'class': 'th left' }, t);
		}))
	].concat(rows.map(function(cols) {
		return E('tr', { 'class': 'tr' }, cols.map(function(c, i) {
			return E('td', { 'class': 'td left', 'data-title': titles[i] }, [ text(c) ]);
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
			qosRows.push([ _('Queue length reports'), yesno(qos.anig.sr_indication), _('Whether the ONU tells the OLT how much data waits, so that the OLT grants bandwidth on demand.') ]);
			if (qos.anig.sf_threshold != null || qos.anig.sd_threshold != null)
				qosRows.push([ _('Bit error limits'), '1e-%s / 1e-%s'.format(
					text(qos.anig.sf_threshold), text(qos.anig.sd_threshold)), _('From these error rates on, the ONU reports signal fail and signal degrade.') ]);
			if (qos.anig.gem_block_length != null)
				qosRows.push([ _('Report unit'), '%d B'.format(qos.anig.gem_block_length), _('The ONU counts the waiting data in blocks of this size.') ]);
			if (qos.anig.response_time != null)
				qosRows.push([ _('Response time'), '%d ns'.format(qos.anig.response_time), _('How long the ONU needs to answer the OLT.') ]);
			if (qos.anig.tconts != null)
				qosRows.push([ _('T-CONTs available'), String(qos.anig.tconts), _('How many upstream containers the OLT can use.') ]);
		}
		if (qos.max_gem_payload != null)
			qosRows.push([ _('GEM payload'), '%d B'.format(qos.max_gem_payload), _('The largest piece of a frame on the fibre, as the OLT has set it.') ]);
		qos.tconts.forEach(function(t) {
			qosRows.push([ _('T-CONT %s').format(t.entity),
				_('Alloc-ID %d, %s').format(t.alloc_id, fmtEnum(t.policy)), _('An upstream container in use, and how its queues share the bandwidth.') ]);
		});
		sections.push(section(_('Bandwidth and line settings'), qosRows.map(function(r, i) {
			return row(r[0], r[1], 'qos_' + i, r[2]);
		})));
	}

	if (ports.length) {
		sections.push(E('div', { 'class': 'cbi-section' }, [
			E('h3', {}, _('Ports as the OLT sees them')),
			E('p', {}, _('Follows the ONU type and the number of ports in the settings, and can differ from the real ports. A locked port carries no traffic.')),
			simpleTable(
				[ _('Port'), _('Entity'), _('Type'), _('Set to'), _('State'), _('Changed by the OLT'), _('Details') ],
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
			svcRows.push([ _('Multicast profile %s').format(m.entity),
				_('%s, immediate leave: %s, upstream IGMP: %s').format(
					fmtEnum(m.igmp_version), yesno(m.immediate_leave), m.upstream_tci) ]);
		});
		svcs.ip_hosts.forEach(function(h) {
			svcRows.push([ _('IP host %s').format(h.entity),
				h.configured ?
					_('IP %s, gateway %s, DNS %s').format(h.ip, h.gateway, h.dns) :
					_('Not configured by OLT') ]);
		});
		svcs.tr069.forEach(function(t) {
			svcRows.push([ _('TR-069 server %s').format(t.entity),
				t.acs ? _('ACS %s (%s)').format(t.acs, fmtEnum(t.admin)) : _('Not configured (%s)').format(fmtEnum(t.admin)) ]);
		});
		sections.push(section(_('Multicast and remote management'), svcRows.map(function(r, i) {
			return row(r[0], r[1], 'oltsvc_' + i);
		})));
	}

	if (imgs.length) {
		sections.push(E('div', { 'class': 'cbi-section' }, [
			E('h3', {}, _('Firmware images as the OLT sees them')),
			E('p', {}, _('The versions come from the settings, and are not the version of OpenWrt.')),
			simpleTable(
				[ _('Bank'), _('Version'), _('Active'), _('Committed'), _('Valid') ],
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

function loadProvisioned(vlan) {
	var node = document.getElementById('omci-provisioned-root');
	var detailsNode = document.getElementById('omci-olt-details-root');

	if (!node)
		return Promise.resolve();
	return L.resolveDefault(omci.mibList(0, mib.classes), []).then(function(objects) {
		cachedObjects = objects || [];
		dom.content(node, provisioned(objects, vlan));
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
			L.resolveDefault(callDevices(), {}),
			widgets.style()
		]);
	},

	render: function(data) {
		var status = data[0] || {};
		var v;

		limits = data[2] || {};
		cachedEvents = data[3];
		v = values(status);
		var mibSync = status.mib_sync, vlan = data[1];

		poll.add(function() {
			/* A load during an apply finds no configuration, and OLT-G
			 * comes with provisioning: read it all until both are there. */
			return Promise.all([
				status.identity && status.olt ? omci.liveStatus(0) : omci.status(0),
				L.resolveDefault(omci.vlanStatus(), null),
				L.resolveDefault(omci.events(0), null),
				L.resolveDefault(callDevices(), {})
			]).then(function(next) {
				if (next[0]) {
					Object.assign(status, next[0]);
					update(status);
				}
				vlan = next[1];
				updateRow('lan_vlan', vlanText(vlan));
				updateLink(status, vlan, next[3]);
				if (next[2]) {
					cachedEvents = next[2];
					var evNode = document.getElementById('omci-events-root');
					if (evNode)
						dom.content(evNode, renderEvents(cachedEvents));
				}
				if (status.mib_sync != mibSync) {
					mibSync = status.mib_sync;
					return loadProvisioned(vlan);
				}
			});
		}, 10);
		window.setTimeout(function() { loadProvisioned(vlan); }, 0);

		return widgets.page([
			E('div', { 'class': 'xpon-head' }, [
				E('h2', {}, _('GPON Overview')),
				E('button', {
					'class': 'cbi-button cbi-button-reset',
					'type': 'button',
					'click': ui.createHandlerFn(this, function() {
						if (!window.confirm(_('The ONU logs off and registers with the OLT again. The internet service stops for some seconds. Continue?')))
							return;
						return omci.reRegister(0).then(function() {
							ui.addNotification(null, E('p', _('The ONU registers again.')), 'info');
							return Promise.all([ omci.status(0), loadEvents() ]).then(function(res) {
								if (res[0]) {
									Object.assign(status, res[0]);
									update(status);
								}
							});
						}).catch(function(e) {
							ui.addNotification(null, E('p', _('Cannot register again: %s').format(e.message || e)), 'error');
						});
					})
				}, _('Register again'))
			]),
			E('p', {}, _('The state of the fibre line and of the services that the OLT, the device of your provider, has set up. Updated every 10 seconds.')),
			E('div', { 'class': 'xpon-panel xpon-state' }, [
				E('div', { 'id': 'omci-verdict-root', 'role': 'status' }, verdict(status)),
				E('div', { 'id': 'omci-link-root' }, linkPicture(status, vlan, data[4])),
				E('div', { 'id': 'omci-steps-root' }, steps(status))
			]),
			E('div', { 'id': 'omci-optics-root' }, optics(status)),
			E('div', { 'class': 'cbi-section' }, [
				E('h3', {}, _('Services')),
				E('div', { 'id': 'omci-provisioned-root' }, E('em', { 'class': 'spinning' }, _('Loading…')))
			]),
			E('div', { 'class': 'cbi-section xpon-lamps' }, [
				E('h3', {}, _('Alarms')),
				widgets.rows(omciAlarmRows.map(function(alarm, i) {
					return widgets.row(omciAlarmNames[alarm[1]][0], v['omci_alarm_' + i], omciAlarmNames[alarm[1]][1], 'omci-status-omci_alarm_' + i);
				}).concat(status.bosa_alarms == null ? [] : [
					row(_('Warnings of the optics'), v.bosa_alarms, 'bosa_alarms', _('What the optical module itself reports.'))
				]))
			]),
			E('div', { 'class': 'xpon-ends' }, [
				section(_('This ONU'), [
					row(_('Serial number'), v.serial, 'serial', _('The OLT recognises the ONU by it.')),
					row(_('Vendor ID'), v.vendor_id, 'vendor_id', _('The manufacturer as 4 letters.')),
					row(_('Equipment ID'), v.equipment_id, 'equipment_id', _('The model name.')),
					row(_('Hardware version'), v.hardware_version, 'hardware_version'),
					row(_('Software version, image 0'), v.software_version_0, 'software_version_0', _('The version that the OLT sees, not the version of OpenWrt.')),
					row(_('Software version, image 1'), v.software_version_1, 'software_version_1'),
					row(_('ONU type'), v.onu_type, 'onu_type', _('The kind of device. SFU: a bridge. HGU: a router.')),
					row(_('Ethernet ports'), v.uni_count, 'uni_count', _('How many LAN ports the OLT sees.')),
					row(_('LOID login'), v.loid_status, 'loid_status', _('The answer of the OLT to the LOID.'))
				], _('How the ONU presents itself to the OLT. Change it on the Settings page.')),
				E('div', {}, [
					section(_('OLT'), [
						row(_('Vendor'), v.olt_vendor, 'olt_vendor', _('The manufacturer of the OLT, as the OLT reports it.')),
						row(_('Equipment ID'), v.olt_equipment, 'olt_equipment', _('The model.')),
						row(_('Version'), v.olt_version, 'olt_version'),
						row(_('Profile'), v.profile, 'profile', _('The set of workarounds for this OLT.')),
						row(_('Workarounds'), v.quirks, 'quirks', _('Deviations from the standard that help with this OLT.'))
					], _('What the OLT reports, and how the ONU adapts to it.')),
					section(_('Optics'), [
						row(_('Laser current'), v.bosa_bias, 'bosa_bias', _('The current through the laser. It rises slowly as the laser ages.')),
						row(_('Error correction, downstream'), v.fec_downstream, 'fec_downstream', _('Forward error correction (FEC) repairs bit errors from the OLT to the ONU. The OLT decides whether it is on.')),
						row(_('Error correction, upstream'), v.fec_upstream, 'fec_upstream', _('The same from the ONU to the OLT.'))
					])
				])
			]),
			E('div', { 'class': 'cbi-section' }, [
				E('h3', {}, _('Recent events')),
				E('div', { 'id': 'omci-events-root' }, renderEvents(cachedEvents))
			]),
			E('details', { 'class': 'cbi-section' }, [
				E('summary', {}, [
					E('h3', {}, _('Protocol details')),
					E('span', { 'class': 'xpon-note' }, _('The management channel to the OLT and its message counters, to find faults.'))
				]),
				section(_('Management channel (OMCI)'), [
					row(_('ONU ID'), v.onu_id, 'onu_id', _('The number that the OLT has given to this ONU on the fibre.')),
					row(_('Management GEM port'), v.gem_port, 'gem_port', _('The channel on the fibre that carries the OMCI messages.')),
					row(_('Channel open'), v.channel_up, 'channel_up', _('Whether OMCI messages can pass.')),
					row(_('Agent enabled'), v.agent_enabled, 'agent_enabled', _('Whether this ONU answers OMCI messages.')),
					row(_('Service set up'), v.agent_operational, 'agent_operational', _('Whether the OLT has finished the setup.')),
					row(_('Deviations tolerated'), v.permissive, 'permissive'),
					row(_('Unsupported requests confirmed'), v.fake_omci, 'fake_omci'),
					row(_('Restart by the OLT allowed'), v.reboot, 'reboot'),
					row(_('OMCI version'), v.omcc_version, 'omcc_version', _('The edition of the standard that the ONU reports.')),
					row(_('Upstream traffic management'), v.traffic_management_option, 'traffic_management_option'),
					row(_('Driver interface'), v.uapi, 'uapi', _('The versions of the interface between the kernel and the OMCI service. They have to match.'))
				]),
				section(_('Message counters'), [
					row(_('MIB data sync'), v.mib_sync, 'mib_sync', _('Goes up with each change by the OLT. The OLT compares it with its own count to find differences.')),
					row(_('MIB objects'), v.mib_objects, 'mib_objects', _('How many settings the OLT and the ONU share. See the MIB Browser.')),
					row(_('Messages received'), v.rx_packets, 'rx_packets'), row(_('Bytes received'), v.rx_bytes, 'rx_bytes'),
					row(_('Messages dropped'), v.rx_dropped, 'rx_dropped', _('Lost inside the ONU. Normally 0.')),
					row(_('Messages sent'), v.tx_packets, 'tx_packets'), row(_('Bytes sent'), v.tx_bytes, 'tx_bytes'),
					row(_('Send errors'), v.tx_errors, 'tx_errors', _('Normally 0.')),
					row(_('Requests answered'), v.responses, 'responses'),
					row(_('Repeated requests'), v.duplicates, 'duplicates', _('The OLT asks again when it gets no answer in time.')),
					row(_('Unsupported requests'), v.unsupported, 'unsupported', _('Requests that this ONU cannot carry out. The Diagnostics page shows them.')),
					row(_('Unsupported but confirmed'), v.fake_responses, 'fake_responses', _('Those that were still answered with "success".'))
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
