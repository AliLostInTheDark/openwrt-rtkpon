'use strict';
'require view';
'require form';
'require uci';
'require fs';
'require ui';
'require dom';
'require omci.rpc as omci';
'require omci.mib as mib';
'require xpon.widgets as widgets';

var perPort = false, vlanMap;

/*
 * The modes of the service VLAN: name, what it is for, and what the router, the
 * ONU and the OLT do with the tag. Automatic is stored as no mode at all.
 */
var modes = [
	[ 'auto', _('Automatic'),
	  _('Transparent, or Routed if a network interface of this device uses the PON. Suits most installations.') ],
	[ 'transparent', _('Transparent'),
	  _('For a router that can set the VLAN of the provider itself. Several services, such as internet and voice, can use different VLANs.'),
	  [ _('Sends frames with the VLAN tag'), _('Passes them on unchanged'), _('Receives the tag of the router') ] ],
	[ 'tagged', _('Tagged'),
	  _('For a router or PC that cannot set a VLAN. Everything uses the one VLAN that you enter below.'),
	  [ _('Sends plain frames'), _('Adds the VLAN tag, and removes it on the way back'), _('Receives the tag of the ONU') ] ],
	[ 'olt', _('Control by OLT'),
	  _('The ONU applies the VLAN rules of the OLT, including changes of the VLAN number. The rules decide whether your router has to send a tag.'),
	  [ _('Sends what the rules of the OLT ask for'), _('Applies the rules of the OLT'), _('Receives the VLAN that it expects') ] ],
	[ 'routed', _('Routed'),
	  _('This device is the router and the PON is its WAN. The LAN ports are not connected to the fibre directly.'),
	  [ _('Not needed'), _('Routes between LAN and PON'), _('Receives the traffic of the ONU') ] ]
];

/* IEEE 802.1Q traffic types */
var priorities = [
	_('0, best effort (default)'), _('1, background (lowest)'), _('2, excellent effort'),
	_('3, critical applications'), _('4, video'), _('5, voice'),
	_('6, internetwork control'), _('7, network control (highest)')
];

function tagPath(steps) {
	return widgets.path([ [ _('Your router'), steps[0] ], [ _('This ONU'), steps[1] ], [ _('OLT'), steps[2] ] ]);
}

function choice(title, text) {
	return E('span', {}, [ E('strong', {}, title), E('small', { 'class': 'xpon-note' }, text) ]);
}

function vlanList(vids) {
	return vids.length == 1 ? _('VLAN %s').format(vids[0]) : _('VLANs %s').format(vids.join(', '));
}

/* What applies now, what the router has to do, and whether it fits the OLT. */
function currentState(status, objects, ports) {
	var vids = Object.keys(mib.provisionedVlans(objects)).map(Number).sort(function(a, b) { return a - b; });
	var mode = modes.filter(function(m) { return m[0] == status.mode; })[0], out = [], text, wrong = false;

	if (!status.mode)
		return E('p', {}, _('The service that applies the VLAN settings (omci-vlan) is not running.'));

	if (status.mode == 'bridge') {
		text = _('Each port follows the VLAN table below.');
		out.push(widgets.rows(ports.concat([ 'pon0' ]).map(function(port) {
			var tagged = [], plain = [];

			vlanRows().forEach(function(row) {
				var how = portMode(row['.name'], port);

				if (how != '-')
					(how.charAt(0) == 't' ? tagged : plain).push(row.vlan);
			});
			return widgets.row(port == 'pon0' ? _('PON') : port.toUpperCase(), [
				tagged.length ? _('%s with a tag').format(vlanList(tagged)) : '',
				plain.length ? _('%s without a tag').format(vlanList(plain)) : ''
			].filter(function(t) { return t; }).join('; ') || _('No VLAN'));
		})));
	} else {
		out.push(tagPath(mode[3]));
		if (status.error) {
			wrong = true;
			text = _('The setting cannot be applied: %s.').format(status.error);
		} else if (status.source == 'pending') {
			wrong = true;
			text = _('Waiting for the OLT to send its VLAN rules.');
		} else if (status.mode == 'transparent' || (status.mode == 'olt' && !status.vid)) {
			text = vids.length ? (vids.length == 1 ?
				_('Set your router to %s, which the OLT has set up for this ONU.') :
				_('The OLT has set up %s. Set your router to the one that your provider uses for the internet; the others usually carry voice, IPTV or management.')
			).format(vlanList(vids)) :
				_('The OLT has not named a VLAN. Your router probably needs none.');
		} else if (status.vid) {
			wrong = vids.length > 0 && vids.indexOf(status.vid) < 0;
			text = wrong ?
				_('The ONU uses VLAN %d, but the OLT has set up %s. The service probably does not work.').format(status.vid, vlanList(vids)) :
				_('Your router needs no VLAN. The ONU adds VLAN %d with priority %d.').format(status.vid, status.prio || 0);
		} else {
			text = _('The service uses no VLAN.');
		}
	}

	return E([], [
		E('div', { 'class': 'xpon-verdict ' + (wrong ? 'xpon-warn' : 'xpon-ok') }, [
			E('strong', {}, status.mode == 'bridge' ? _('VLAN table') : mode[1]), E('p', {}, [ text ])
		])
	].concat(out));
}

/* Untagged, OLT-provisioned VLANs and the extra or full range. */
function scanCandidates(objects, extra, all) {
	var candidates = { '0:0': true }, vlans = mib.provisionedVlans(objects), v;

	if (all)
		for (v = 1; v <= 4094; v++)
			candidates[v + ':0'] = true;

	Object.keys(vlans).forEach(function(id) {
		candidates[id + ':0'] = true;
		vlans[id].priorities.forEach(function(prio) {
			candidates[id + ':' + prio] = true;
		});
	});

	String(extra || '').split(/[\s,]+/).forEach(function(id) {
		if (/^\d+$/.test(id) && +id >= 1 && +id <= 4094)
			candidates[+id + ':0'] = true;
	});

	return Object.keys(candidates).map(function(id) {
		var parts = id.split(':');
		return { vid: +parts[0], prio: +parts[1] };
	}).sort(function(a, b) { return a.vid - b.vid || a.prio - b.prio; });
}

function applyScanResult(result) {
	if (perPort)
		return;

	return vlanMap.save().then(function() {
		uci.set('omci', 'vlan', 'mode', result.vid ? 'tagged' : 'transparent');
		if (result.vid) {
			uci.set('omci', 'vlan', 'vid', String(result.vid));
			uci.set('omci', 'vlan', 'prio', String(result.prio || 0));
		}
		return uci.save();
	}).then(function() {
		return ui.changes.apply(true);
	});
}

function priorityText(objects, vid, answers, route) {
	var parts = [], olt = vid ? mib.oltPriority(objects, vid) || mib.mapperPriority(route) : '';

	if (olt)
		parts.push(olt);
	answers.forEach(function(r) {
		parts.push(_('%s probe PCP %d, reply PCP %d').format(
			r.type == 'dhcp' ? 'DHCP' : 'BRAS', r.prio, r.reply_prio));
	});

	return parts.length ? parts.join('; ') : '-';
}

function answerText(answers) {
	if (!answers.length)
		return _('No reply. The VLAN can still be in use, for example for IPv6, voice, IPTV or a static address.');

	return answers.map(function(r) {
		return (r.type == 'dhcp' ? _('DHCPv4: ') : _('PPPoE BRAS: ')) + r.detail;
	}).join('; ');
}

function scanResults(results, count, vlans, objects, scanned) {
	var vids = Object.keys(vlans).map(Number);

	results.forEach(function(r) {
		if (vids.indexOf(r.vid) < 0)
			vids.push(r.vid);
	});
	vids.sort(function(a, b) { return a - b; });

	if (!vids.length)
		return E('p', {}, scanned ?
			_('No reply to %d probes, and the OLT has not set up any VLAN.').format(count) :
			_('The OLT has not set up any VLAN yet.'));

	var titles = [ _('VLAN'), _('Found in'), _('Path on the fibre'), _('Priority'), _('Reply to the scan') ];

	return E('table', { 'class': 'table' }, [
		E('tr', { 'class': 'tr table-titles' }, titles.concat('').map(function(t) { return E('th', { 'class': 'th left' }, t); }))
	].concat(vids.map(function(vid) {
		var answers = results.filter(function(r) { return r.vid == vid; });
		var entry = vlans[vid], route = entry && entry.route;

		return E('tr', { 'class': 'tr' }, [
			E('td', { 'class': 'td left', 'data-title': titles[0] }, vid ? String(vid) : _('untagged')),
			E('td', { 'class': 'td left', 'data-title': titles[1] }, entry ? entry.sources.join(', ') : _('Scan only')),
			E('td', { 'class': 'td left', 'data-title': titles[2] }, entry ? mib.routeText(route) : '-'),
			E('td', { 'class': 'td left', 'data-title': titles[3] }, priorityText(objects, vid, answers, route)),
			/* A reply's text comes from whichever server answered the probe. */
			E('td', { 'class': 'td left', 'data-title': titles[4] }, [ answers.length ?
				_('Answered: %s').format(answerText(answers)) :
				scanned ? answerText(answers) : _('Not scanned yet') ]),
			E('td', { 'class': 'td right' }, answers.length ? E('button', {
				'class': 'cbi-button cbi-button-apply',
				'data-vlan-apply': '',
				'disabled': perPort,
				'click': ui.createHandlerFn(this, applyScanResult, answers[0])
			}, vid ? _('Use this VLAN') : _('Use no VLAN')) : '')
		]);
	})));
}

function runScan(section_id) {
	var root = document.getElementById('omci-vlanscan-results');
	var extra = uci.get('omci', section_id, 'scan_vids');
	var all = uci.get('omci', section_id, 'scan_all') == '1';

	dom.content(root, E('em', { 'class': 'spinning' }, _('Scanning...')));

	return L.resolveDefault(omci.mibList(0, mib.pathClasses), []).then(function(objects) {
		var candidates = scanCandidates(objects, extra, all);

		return fs.exec_direct('/usr/sbin/omci-vlanscan',
			[ '-j', '-w', '4' ].concat(candidates.map(function(c) {
				return c.vid + ':' + c.prio;
			})), 'json').then(function(results) {
			dom.content(root, scanResults(results || [], candidates.length,
						      mib.provisionedVlans(objects), objects, true));
		});
	}).catch(function(err) {
		dom.content(root, E('p', {}, [ _('VLAN scan failed: %s').format(err.message || err) ]));
	});
}

function portSpec(ports, name) {
	return (ports || []).find(function(p) { return p.split(':')[0] == name; });
}

function portMode(id, port) {
	var spec = portSpec(uci.get('network', id, 'ports'), port);

	return spec ? (spec.split(':')[1] || 'u*') : '-';
}

function vlanRows() {
	return uci.sections('network', 'bridge-vlan').filter(function(row) { return row.device == 'br-lan'; });
}

/*
 * br-mgmt holds the address of the ONU and joins the VLANs that have ONU (CPU)
 * ticked. Its ports are isolated, so it never forwards between these VLANs.
 */
function updateManagement(ports) {
	var device = uci.get('network', 'lan', 'device') || '', members = {};

	if (!/^br-(mgmt|lan(\.[0-9]+)?)$/.test(device))
		return;

	/* omci-vlan takes care of the VLAN it made for the simple mode */
	if (!perPort && uci.get('network', 'omci_vlan'))
		return;

	if (perPort) {
		uci.remove('network', 'omci_vlan');
		/* Without any VLAN, the bridge drops all frames */
		if (!vlanRows().length) {
			var id = uci.add('network', 'bridge-vlan');
			uci.set('network', id, 'device', 'br-lan');
			uci.set('network', id, 'vlan', '1');
			uci.set('network', id, 'ports', ports.map(function(port) { return port + ':u*'; }));
		}

		vlanRows().forEach(function(row) {
			if (row.local != '0')
				members['br_lan_' + row.vlan] = 'br-lan.' + row.vlan;
		});
		if (!Object.keys(members).length)
			throw new Error(_('Tick ONU (CPU) on at least one VLAN, or the ONU can no longer be reached.'));
	}

	uci.sections('network', 'device').forEach(function(dev) {
		if (/^br_lan_[0-9]+$/.test(dev['.name']) && !members[dev['.name']])
			uci.remove('network', dev['.name']);
	});

	if (!perPort) {
		uci.remove('network', 'br_mgmt');
		uci.set('network', 'lan', 'device', 'br-lan');
		return;
	}

	Object.keys(members).forEach(function(id) {
		if (!uci.get('network', id))
			uci.add('network', 'device', id);
		uci.set('network', id, 'name', members[id]);
		uci.set('network', id, 'isolate', '1');
	});
	if (!uci.get('network', 'br_mgmt'))
		uci.add('network', 'device', 'br_mgmt');
	uci.set('network', 'br_mgmt', 'name', 'br-mgmt');
	uci.set('network', 'br_mgmt', 'type', 'bridge');
	if (String(uci.get('network', 'br_mgmt', 'ports')) != String(Object.values(members)))
		uci.set('network', 'br_mgmt', 'ports', Object.values(members));
	uci.set('network', 'lan', 'device', 'br-mgmt');
}

return view.extend({
	load: function() {
		return Promise.all([ uci.load('omci'), L.resolveDefault(uci.load('network'), null),
			L.resolveDefault(omci.vlanStatus(), {}), widgets.style() ]);
	},

	render: function(data) {
		var status = data[2], ports = status.lan_ports || [];
		var bridge = uci.sections('network', 'device').find(function(s) { return s.name == 'br-lan'; });
		var supported = !!(bridge && status.port_vlan && ports.length);
		var reserved = status.reserved_vids || [];
		var m = new form.Map('network', _('LAN VLANs'),
			_('Internet providers often carry the service in a VLAN, which marks each frame with a number (a tag). This page decides who adds that tag: your router or this ONU.'));
		var s, o, root;

		vlanMap = m;
		m.parse = function() {
			return form.Map.prototype.parse.apply(this, arguments).then(function() {
				if (supported)
					updateManagement(ports);
			});
		};
		m.chain('omci');
		function readControl() {
			perPort = supported && uci.get('network', bridge['.name'], 'vlan_filtering') == '1' &&
				!uci.get('network', 'omci_vlan');
		}

		m.reset = function() {
			readControl();
			return form.Map.prototype.reset.apply(this, arguments);
		};
		readControl();

		function policySection(section, advanced) {
			var render = section.render, parse = section.parse;
			section.render = function() {
				return Promise.resolve(render.apply(this, arguments)).then(function(node) {
					node.setAttribute('data-vlan-policy', advanced ? 'ports' : 'global');
					node.hidden = perPort != advanced;
					return node;
				});
			};
			section.parse = function() {
				return perPort == advanced ? parse.apply(this, arguments) : Promise.resolve();
			};
			return section;
		}

		if (supported) {
			s = m.section(form.NamedSection, bridge['.name'], 'device', _('Who controls the VLANs'));
			s.uciconfig = 'network';
			s.addremove = false;
			o = s.option(form.ListValue, 'vlan_filtering', _('Control'));
			o.widget = 'radio';
			o.orientation = 'vertical';
			o.value('0', choice(_('One mode for all LAN ports'), _('Simple. Right for one router behind the ONU.')));
			o.value('1', choice(_('VLAN table'), _('Choose for each LAN port which VLANs it carries, for example internet on LAN1 and IPTV on LAN2.')));
			o.default = '0';
			o.rmempty = false;
			o.forcewrite = true;
			o.cfgvalue = function() { return perPort ? '1' : '0'; };
			o.write = function(section_id, value) {
				/* The simple mode can use a VLAN of the bridge as well */
				if (value == '1' || !uci.get('network', 'omci_vlan'))
					uci.set('network', section_id, 'vlan_filtering', value);
			};
			o.description = _('Only the selected one applies. Saving the mode Tagged replaces the VLANs of the table.');
			o.onchange = function(ev, section_id, value) {
				perPort = value == '1';
				root.querySelectorAll('[data-vlan-policy]').forEach(function(node) {
					node.hidden = perPort != (node.getAttribute('data-vlan-policy') == 'ports');
				});
				root.querySelectorAll('[data-vlan-apply]').forEach(function(button) { button.disabled = perPort; });
			};
			(status.port_priority ? ports : []).forEach(function(port) {
				o = s.option(form.ListValue, 'omci_pcp_' + port, _('%s priority to the OLT').format(port.toUpperCase()));
				o.value('-1', _('Keep the priority of the frame'));
				priorities.forEach(function(name, p) { o.value(String(p), name); });
				o.default = '-1';
				o.rmempty = false;
				o.retain = true;
				o.depends('vlan_filtering', '1');
				o.description = _('Gives everything from this port the same 802.1p priority in the upstream direction. The OLT may use it to prefer voice or video.');
			});
		}

		s = policySection(m.section(form.NamedSection, 'vlan', 'vlan', _('Service VLAN')), false);
		s.uciconfig = 'omci';
		s.addremove = false;
		o = s.option(form.ListValue, 'mode', _('Mode'));
		o.widget = 'radio';
		o.orientation = 'vertical';
		modes.forEach(function(mode) { o.value(mode[0], choice(mode[1], mode[2])); });
		o.rmempty = false;
		o.cfgvalue = function(id) { return uci.get('omci', id, 'mode') || 'auto'; };
		o.write = function(id, value) {
			if (value == 'auto')
				uci.unset('omci', id, 'mode');
			else
				uci.set('omci', id, 'mode', value);
		};

		o = s.option(form.Value, 'vid', _('VLAN ID'));
		o.datatype = 'range(1,4094)';
		o.depends('mode', 'tagged');
		o.rmempty = false;
		o.description = _('The VLAN of your internet service, from 1 to 4094. The table under VLAN scan shows the VLANs that the OLT has set up.');

		o = s.option(form.ListValue, 'prio', _('VLAN priority'));
		priorities.forEach(function(name, value) { o.value(String(value), name); });
		o.description = _('The 802.1p priority in the tag. Leave it at 0 unless your provider names another one: some OLTs accept only one priority.');
		o.default = '0';
		o.depends('mode', 'tagged');

		if (supported) {
			s = policySection(m.section(form.GridSection, 'bridge-vlan', _('VLAN table')), true);
			s.uciconfig = 'network';
			s.description = _('Each row is a VLAN, and the columns say how each port takes part in it. A LAN port can be Transparent on several VLANs, where the router sends the tag. It can be Tagged on one VLAN only, where the router sends plain frames and the ONU adds the tag. PON carries the VLAN over the fibre to the OLT. ONU (CPU) makes this web page reachable in the VLAN, from the LAN side only.');
			s.anonymous = true;
			s.addremove = true;
			s.sortable = true;
			s.filter = function(id) { return id != 'omci_vlan' && uci.get('network', id, 'device') == 'br-lan'; };
			s.handleAdd = function(ev, name) {
				var id = this.map.data.add('network', 'bridge-vlan', name);
				uci.set('network', id, 'device', 'br-lan');
				uci.set('network', id, 'ports', [ 'pon0:t' ]);
				this.map.addedSection = id;
				return this.renderMoreOptionsModal(id, ev);
			};

			o = s.option(form.Value, 'vlan', _('VLAN ID'));
			o.datatype = 'range(1,4094)';
			o.editable = true;
			o.rmempty = false;
			o.validate = function(id, value) {
				var vid = Number(value);
				if (reserved.indexOf(vid) >= 0)
					return _('VLAN %d is reserved by this device.').format(vid);
				var duplicate = uci.sections('network', 'bridge-vlan').some(function(row) {
					return row['.name'] != id && row.device == 'br-lan' &&
						Number(this.formvalue(row['.name'])) == vid;
				}, this);
				return duplicate ? _('Each VLAN may appear only once.') : true;
			};

			o = s.option(form.Flag, 'local', _('ONU (CPU)'));
			o.editable = true;
			o.default = '1';
			o.rmempty = false;

			ports.concat([ 'pon0' ]).forEach(function(port) {
				var option = s.option(form.ListValue, '_port_' + port,
					port == 'pon0' ? _('PON') : port.toUpperCase());
				var modes = uci.sections('network', 'bridge-vlan').map(function(row) {
					return portMode(row['.name'], port);
				});

				option.value('-', port == 'pon0' ? _('Not carried') : _('Not a member'));
				option.value('t', port == 'pon0' ? _('Carried') : _('Transparent (router tags)'));
				if (port != 'pon0') {
					option.value('u*', _('Tagged (ONU tags)'));
					/* Asymmetric modes: offered only to keep an existing configuration. */
					if (modes.indexOf('t*') >= 0)
						option.value('t*', _('Transparent; plain frames also join'));
					if (modes.indexOf('u') >= 0)
						option.value('u', _('Tag removed towards LAN only'));
				}
				option.rmempty = false;
				option.editable = true;
				option.cfgvalue = function(id) { return portMode(id, port); };
				option.write = function(id, value) {
					var list = (uci.get('network', id, 'ports') || []).filter(function(p) {
						return p.split(':')[0] != port;
					});
					if (value != '-')
						list.push(port + ':' + value);
					uci.set('network', id, 'ports', list);
				};
				option.validate = function(id, value) {
					if (value.indexOf('*') < 0)
						return true;
					var duplicate = uci.sections('network', 'bridge-vlan').some(function(row) {
						return row['.name'] != id && row.device == 'br-lan' &&
							(this.formvalue(row['.name']) || '').indexOf('*') >= 0;
					}, this);
					return duplicate ? _('A LAN port can be Tagged on one VLAN only. Set the other VLAN to Transparent or Not a member first.') : true;
				};
			});

		}

		s = m.section(form.NamedSection, 'main', 'agent', _('VLAN translation'), _('Only needed if the VLAN of the provider is already in use in your own network.'));
		s.uciconfig = 'omci';
		s.addremove = false;
		o = s.option(form.DynamicList, 'vlan_translate', _('Provider VLAN:LAN VLAN'));
		o.placeholder = '100:10';
		o.description = _('Changes the VLAN number between the fibre and the LAN, in both directions. With 100:10, VLAN 100 of the provider appears as VLAN 10 on the LAN.');
		o.validate = function(id, value) {
			var match = /^([0-9]+):([0-9]+)$/.exec(value);
			return !value || (match && [ match[1], match[2] ].every(function(vid) { return +vid >= 1 && +vid <= 4094; })) ?
				true : _('Expecting two VLAN IDs from 1 to 4094, for example 100:10');
		};

		s = m.section(form.NamedSection, 'main', 'agent', _('VLAN scan'));
		s.uciconfig = 'omci';
		s.addremove = false;
		s.description = _('Finds out which VLAN carries your internet service. The table lists the VLANs that the OLT has set up. The scan also asks for a DHCP or PPPoE server in each of them.');
		o = s.option(form.Value, 'scan_vids', _('Extra VLAN IDs to scan'));
		o.placeholder = '100 200';
		o.description = _('VLANs to try in addition to those that the OLT has set up. Separate them with spaces, and save before the scan.');

		o = s.option(form.Flag, 'scan_all', _('Scan all VLANs'));
		o.description = _('Tries all VLANs from 1 to 4094 with more than 8000 broadcast frames. This rarely finds more, because the OLT drops VLANs that it has not set up.');

		o = s.option(form.Button, '_scan', _('Scan'));
		o.inputtitle = _('Start the scan');
		o.inputstyle = 'action';
		o.description = _('Can interrupt the LAN traffic while it runs. With the VLAN table, add the VLAN that you have found to the table yourself.');
		o.onclick = function(ev, section_id) {
			return runScan('vlan');
		};

		o = s.option(form.DummyValue, '_scan_results', ' ');
		o.rawhtml = true;
		o.cfgvalue = function() {
			return '<div id="omci-vlanscan-results"></div>';
		};

		s.children.forEach(function(option) { option.ucisection = 'vlan'; });

		return widgets.form(m, function(node) {
			var state = E('div', { 'class': 'cbi-section' }, E('em', { 'class': 'spinning' }, _('Loading…')));
			var scan = node.querySelector('#omci-vlanscan-results'), bridged = [];

			root = node;
			node.classList.add('omci-vlan-page');
			node.insertBefore(state, node.querySelector('.cbi-map-descr').nextSibling);
			node.querySelectorAll('.cbi-section-table').forEach(function(table) {
				var scroll = E('div', { 'class': 'xpon-scroll', 'tabindex': '0',
					'role': 'region', 'aria-label': _('VLAN table') });
				table.parentNode.insertBefore(scroll, table);
				scroll.appendChild(table);
			});
			/* The table needs the width of the page, not of a form field. */
			scan.closest('.cbi-value').replaceWith(scan);

			uci.sections('network', 'device', function(dev) {
				L.toArray(dev.ports).forEach(function(port) {
					if (/^pon0\.[0-9]+$/.test(port))
						bridged.push(port + ' (' + (dev.name || dev['.name']) + ')');
				});
			});
			if (bridged.length)
				node.insertBefore(E('div', { 'class': 'alert-message warning' }, [
					E('h4', {}, _('PON VLAN device used as bridge port')),
					E('p', {}, _('The bridge port %h tags traffic that the ONU already tags, so frames leave with two VLAN tags and the service stops working. Use <em>pon0</em> as bridge port and configure its service VLAN on this page instead.').format(bridged.join(', ')))
				]), node.firstChild);

			L.resolveDefault(omci.mibList(0, mib.pathClasses), []).then(function(objects) {
				dom.content(state, [ E('h3', {}, _('In use now')), currentState(status, objects, ports) ]);
				dom.content(scan, scanResults([], 0, mib.provisionedVlans(objects), objects, false));
			});
		});
	}
});
