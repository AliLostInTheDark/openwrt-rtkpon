'use strict';
'require baseclass';
'require dom';
'require omci.help as help';

var words = {
	id: 'ID', mac: 'MAC', tp: 'TP', td: 'TD', gem: 'GEM', iwtp: 'IWTP', omcc: 'OMCC',
	tcont: 'T-CONT', tconts: 'T-CONTs', sr: 'SR', sf: 'SF', sd: 'SD', me: 'ME',
	tpid: 'TPID', dscp: 'DSCP', igmp: 'IGMP', tci: 'TCI', arc: 'ARC', pppoe: 'PPPoE',
	dte: 'DTE', dce: 'DCE', tcp: 'TCP', udp: 'UDP', iana: 'IANA', ip: 'IP', lan: 'LAN',
	fcs: 'FCS', tm: 'TM', dba: 'DBA', mib: 'MIB', cir: 'CIR', pir: 'PIR', cbs: 'CBS',
	pbs: 'PBS', fec: 'FEC', voip: 'VoIP', sip: 'SIP', rtp: 'RTP', dtmf: 'DTMF',
	pots: 'POTS', pptp: 'PPTP', veip: 'VEIP', uni: 'UNI', ani: 'ANI', onu: 'ONU',
	olt: 'OLT', omci: 'OMCI', gpon: 'GPON', epon: 'EPON', vlan: 'VLAN', vlans: 'VLANs',
	loid: 'LOID', slid: 'SLID', sfu: 'SFU', hgu: 'HGU', mdu: 'MDU', sbu: 'SBU',
	mtu: 'MTU', cbu: 'CBU', qos: 'QoS', dhcp: 'DHCP', dns: 'DNS', ntp: 'NTP',
	sntp: 'SNTP', tr069: 'TR-069', acs: 'ACS', url: 'URL', uri: 'URI', ber: 'BER',
	los: 'LOS', lof: 'LOF', lom: 'LOM', ploam: 'PLOAM', dbru: 'DBRu', wrr: 'WRR',
	ctp: 'CTP', gal: 'GAL', ipv4: 'IPv4', ipv6: 'IPv6', nat: 'NAT', wan: 'WAN'
};

/*
 * Where a MIB instance came from. G.988 has the ONU create some instances
 * autonomously at start-up and the OLT create the rest; the OLT may also Set
 * attributes of an ONU-created instance. Ordered as the origin filter lists them.
 */
var origins = [
	[ 'olt', _('Created by the OLT'),
	  _('Created by an OMCI Create message of the OLT. It persists until the OLT deletes it or resets the MIB.') ],
	[ 'olt_written', _('Created by the ONU, modified by the OLT'),
	  _('Autonomously instantiated by the ONU at start-up. The OLT has since modified its attributes with an OMCI Set message.') ],
	[ 'default', _('Created by the ONU'),
	  _('Autonomously instantiated by the ONU at start-up. The OLT has not modified it.') ],
	[ 'local', _('Modified locally'),
	  _('Modified on this device in LuCI or with omcictl, not by the OLT.') ],
	[ 'hardware', _('Reported by the hardware'),
	  _('Attribute values are read from the hardware by the ONU.') ]
];

function label(name) {
	var attr = /^attr_(\d+)$/.exec(name), pbit = /^pbit(\d)_(.+)$/.exec(name);

	if (attr)
		return _('Attribute %s').format(attr[1]);
	if (pbit)
		name = 'priority_' + pbit[1] + '_' + pbit[2];

	var parts = name.split('_').map(function(word) { return words[word] || word; });

	parts[0] = parts[0].charAt(0).toUpperCase() + parts[0].slice(1);
	return parts.join(' ');
}

function value(v) {
	return v == null || v === '' ? '-' : String(v);
}

function entityText(id) {
	return '0x%04X (%d)'.format(id, id);
}

function originKey(o) {
	return o.origin_name == 'default' && o.olt_written ? 'olt_written' : o.origin_name;
}

function originEntry(o) {
	var key = originKey(o);

	return origins.filter(function(e) { return e[0] == key; })[0];
}

function originText(o) {
	var e = originEntry(o);

	return e ? e[1] : (o.origin_name || '-');
}

function originHelp(o) {
	var e = originEntry(o);

	return e ? e[2] : null;
}

function printable(code) {
	return code >= 0x20 && code < 0x7f ? String.fromCharCode(code) : '.';
}

/* Offset, hex and ASCII, without the zero padding after the last used row. */
function hexDump(data) {
	var bytes = (data || '').match(/../g) || [], last = bytes.length, lines = [], i;

	while (last > 0 && bytes[last - 1] == '00')
		last--;
	for (i = 0; i < last; i += 16) {
		var row = bytes.slice(i, i + 16);

		lines.push('%04x  %s  %s'.format(i, row.join(' ').padEnd(47),
			row.map(function(b) { return printable(parseInt(b, 16)); }).join('')));
	}
	return lines.length ? lines.join('\n') : _('All zero');
}

/*
 * What objects point to: usedBy lists the objects that name a class and entity.
 */
function indexObjects(objects) {
	var index = { byKey: {}, usedBy: {} };

	objects.forEach(function(o) { index.byKey[o.class_id + ':' + o.entity_id] = o; });
	objects.forEach(function(o) {
		Object.keys(o.fields || {}).forEach(function(name) {
			var to = pointee(index, o, name), key = to && to.class_id + ':' + to.entity_id;

			if (!to || to === o)
				return;
			index.usedBy[key] = index.usedBy[key] || [];
			if (index.usedBy[key].indexOf(o) < 0)
				index.usedBy[key].push(o);
		});
	});
	return index;
}

/* The object that attribute @name of @o points to, if the MIB holds it. */
function pointee(index, o, name) {
	var to = help.target(o, name), entity = to ? Number(o.fields[name]) : NaN;

	return Number.isInteger(entity) ? index.byKey[to + ':' + entity] : null;
}

function link(o) {
	return E('a', { 'class': 'omci-mib-link', 'href': '#%d/%d'.format(o.class_id, o.entity_id) },
		[ '%s 0x%04X'.format(o.name, o.entity_id) ]);
}

/* MIB text can come from the OLT: cells take it in an array, so E() adds it as
 * a text node and not as HTML. */
function rows(o) {
	var out = [], fields = o.fields || {};

	Object.keys(fields).forEach(function(key) {
		if (key == 'rules' || key == 'notes')
			return;
		if (Array.isArray(fields[key]))
			fields[key].forEach(function(line, i) {
				out.push({ name: key, label: _('%s %d').format(label(key).replace(/s$/, ''), i + 1), value: line });
			});
		else
			out.push({ name: key, label: label(key), value: value(fields[key]), note: (fields.notes || {})[key] });
	});
	return out;
}

function fieldTable(o, index) {
	return E('dl', { 'class': 'omci-mib-fields' }, rows(o).map(function(row) {
		var to = pointee(index, o, row.name), text = help.forField(o.class_id, row.name);

		return E('div', {}, [
			E('dt', {}, [ row.label, text ? E('small', {}, text) : '' ]),
			E('dd', {}, [
				to ? link(to) : row.value,
				to || !row.note ? '' : E('small', {}, [ row.note ])
			])
		]);
	}));
}

/* The attributes that tell the objects of a class apart. */
var gistFields = {
	7: [ 'version', 'active' ], 11: [ 'sensed_type', 'admin_state' ], 47: [ 'tp_type', 'tp' ],
	84: [ 'filters' ], 130: [ 'pbit0_iwtp' ], 171: [ 'association_type', 'associated_me' ],
	262: [ 'alloc_id' ], 266: [ 'gem_port', 'interworking' ], 268: [ 'port_id', 'tcont', 'direction' ],
	277: [ 'related_port' ], 278: [ 'tcont', 'policy' ], 329: [ 'interdomain_name', 'admin_state' ]
};

function gist(o) {
	var fields = o.fields || {}, names = gistFields[o.class_id];

	if (!names)
		names = Object.keys(fields).filter(function(name) { return name != 'notes' && name != 'rules'; }).slice(0, 2);
	return names.filter(function(name) { return fields[name] != null && fields[name] !== ''; }).map(function(name) {
		var note = (fields.notes || {})[name];

		return Array.isArray(fields[name]) ? fields[name].join('; ') :
			note && note != 'none' ? note : '%s %s'.format(label(name), fields[name]);
	}).join(' · ');
}

function rulesTable(rules) {
	var heads = [ _('Rule'), _('Filter outer'), _('Filter inner'), _('EtherType'), _('Action'),
		_('Add outer'), _('Add inner') ];

	return E('div', { 'class': 'xpon-scroll' }, E('table', { 'class': 'table omci-mib-table omci-mib-rules' }, [
		E('tr', { 'class': 'tr table-titles' }, heads.map(function(head) {
			return E('th', { 'class': 'th' }, head);
		}))
	].concat(rules.map(function(r) {
		var s = r.summary;

		return E('tr', { 'class': 'tr' }, [ r.index, s.filter_outer, s.filter_inner, s.ethertype,
			s.action, s.add_outer, s.add_inner ].map(function(cell, i) {
			return E('td', { 'class': 'td', 'data-title': heads[i] }, [ String(cell) ]);
		}));
	}))));
}

/* @actions are the buttons of the editor, if any. */
function object(o, index, open, actions) {
	var rules = ((o.extended_vlan || {}).rules || []).filter(function(r) { return r.summary; });
	var users = index.usedBy[o.class_id + ':' + o.entity_id] || [], body = E('div');
	var node = E('details', { 'class': 'xpon-panel omci-mib-object', 'open': open ? '' : null,
				  'data-entity': o.entity_id }, [
		E('summary', {}, [
			E('strong', {}, _('Entity %s').format(entityText(o.entity_id))),
			E('span', { 'class': 'omci-mib-gist' }, [ gist(o) ]),
			E('span', { 'class': 'xpon-pill omci-origin-' + originKey(o), 'title': originHelp(o) }, originText(o))
		]),
		body
	]);

	function populate() {
		if (body.firstChild)
			return;
		dom.append(body, [
			actions ? E('div', { 'class': 'omci-mib-actions' }, actions(o)) : '',
			E('p', { 'class': 'omci-mib-note' }, originHelp(o)),
			o.fields ? fieldTable(o, index) :
				E('p', {}, _('The attributes of this class are not documented. The raw data follows.')),
			rules.length ? E('h5', {}, _('VLAN tagging operations, first match applies')) : '',
			rules.length ? rulesTable(rules) : '',
			users.length ? E('p', { 'class': 'omci-mib-users' }, [ E('strong', {}, _('Referenced by')) ].concat(users.map(link))) : '',
			E('details', { 'class': 'omci-mib-raw', 'open': o.fields ? null : '' }, [
				E('summary', {}, _('Raw data, attribute mask %s').format('0x%04X'.format(o.attr_mask || 0))),
				E('pre', {}, [ hexDump(o.data) ])
			])
		]);
	}

	node.addEventListener('toggle', populate);
	if (open)
		populate();
	return node;
}

var sectionOrder = [
	'equipment', 'ani', 'uni', 'multicast', 'voice', 'performance', 'management', 'standard_other',
	'vendor_nokia', 'vendor_huawei', 'vendor_zte', 'vendor_fiberhome', 'vendor_ctc', 'vendor_genexis', 'vendor_other'
];

var sectionLabels = {
	equipment: _('Equipment'),
	ani: _('ANI and traffic management'),
	uni: _('UNIs, MAC bridges and VLANs'),
	multicast: _('Multicast (IPTV)'),
	voice: _('Voice'),
	performance: _('Performance monitoring'),
	management: _('General purpose'),
	standard_other: _('Other ITU-T G.988 classes'),
	vendor_nokia: _('Vendor: Nokia / ALCL'),
	vendor_huawei: _('Vendor: Huawei'),
	vendor_zte: _('Vendor: ZTE'),
	vendor_fiberhome: _('Vendor: FiberHome'),
	vendor_ctc: _('Vendor: CTC'),
	vendor_genexis: _('Vendor: Genexis'),
	vendor_other: _('Vendor: other')
};

function classifySection(o) {
	var id = Number(o.class_id || 0);
	var name = String(o.name || '').toLowerCase();

	/* the agent names the vendor of a class two OLTs share, by the OLT profile */
	if (o.vendor)
		return 'vendor_' + o.vendor;
	if (name.indexOf('genexis') >= 0)
		return 'vendor_genexis';
	if (name.indexOf('nokia') >= 0 || name.indexOf('alcl') >= 0)
		return 'vendor_nokia';
	if (name.indexOf('huawei') >= 0)
		return 'vendor_huawei';
	if (name.indexOf('zte') >= 0)
		return 'vendor_zte';
	if (name.indexOf('fiberhome') >= 0 || name.indexOf('fhtt') >= 0)
		return 'vendor_fiberhome';
	if (name.indexOf('ctc') >= 0)
		return 'vendor_ctc';

	if ((id >= 350 && id <= 373) || id == 65398 || (id >= 65414 && id <= 65454))
		return 'vendor_huawei';
	if (id >= 65295 && id <= 65306)
		return 'vendor_nokia';
	if (id == 255)
		return 'vendor_genexis';
	if (id == 242 || id == 243 || id == 247 || id == 65294 || id == 65314 || id == 65315)
		return 'vendor_zte';
	if ((id >= 65322 && id <= 65338) || id == 65363 || id == 65411)
		return 'vendor_fiberhome';
	if (id == 250 || id == 65282 || id == 65320 || id == 65321 || id == 65408 || id == 65527 || (id >= 65380 && id <= 65386) ||
	    id == 65523 || (id >= 65528 && id <= 65531))
		return 'vendor_ctc';
	if ((id >= 240 && id <= 255) || (id >= 350 && id <= 399) ||
	    (id >= 30000 && id <= 30999) || id >= 65280)
		return 'vendor_other';

	if (id == 2 || id == 5 || id == 6 || id == 7 || id == 133 || id == 159 || id == 160 ||
	    id == 256 || id == 257 || id == 297 || id == 331 || id == 336 || id == 441)
		return 'equipment';
	if (id == 281 || id == 309 || id == 310 || id == 311)
		return 'multicast';
	if (id == 53 || id == 58 || (id >= 138 && id <= 147) || (id >= 150 && id <= 153))
		return 'voice';
	if (id == 24 || id == 51 || id == 52 || id == 89 || id == 273 || id == 274 || id == 276 ||
	    id == 296 || id == 312 || id == 334 || id == 341 || id == 425 ||
	    name.indexOf('pm ') >= 0 || name.indexOf('performance') >= 0 || name.indexOf('threshold') >= 0)
		return 'performance';
	if (id == 11 || (id >= 45 && id <= 50) || id == 79 || id == 84 || id == 130 || id == 171 ||
	    id == 264 || id == 298 || id == 329)
		return 'uni';
	if (id == 262 || id == 263 || id == 266 || id == 268 || id == 272 || id == 277 || id == 278 || id == 280)
		return 'ani';
	if (id == 131 || id == 134 || id == 136 || id == 137 || id == 148 || id == 157 || id == 158 ||
	    id == 287 || id == 288 || id == 289 || id == 340)
		return 'management';
	return 'standard_other';
}

return baseclass.extend({
	label: label,
	origins: origins,
	originKey: originKey,
	index: indexObjects,
	object: object,
	sectionOrder: sectionOrder,
	sectionLabels: sectionLabels,
	classifySection: classifySection
});
