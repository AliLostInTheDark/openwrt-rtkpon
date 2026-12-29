'use strict';
'require baseclass';
'require dom';
'require ui';
'require omci.help as help';
'require omci.mib-view as mibView';
'require omci.rpc as omci';
'require xpon.widgets as widgets';

/* OMCI_MAX_ATTR_DATA */
var MAX_DATA = 384;

/* Classes whose table rows are not part of the data that an edit writes. */
var tableClasses = [ 171, 281, 309, 310 ];

function hex(n, width) {
	return '0x' + n.toString(16).toUpperCase().padStart(width, '0');
}

function parseUint(value, max) {
	value = String(value).trim();
	if (!/^(?:0x[0-9a-f]+|[0-9]+)$/i.test(value) || Number(value) > max)
		return null;
	return Number(value);
}

function toBytes(data) {
	return (String(data || '').match(/../g) || []).map(function(b) { return parseInt(b, 16); });
}

function toHex(bytes, separator) {
	return bytes.map(function(b) { return b.toString(16).padStart(2, '0'); }).join(separator || '');
}

/* The bytes of a text in hexadecimal, or null. */
function parseHex(value, max) {
	value = String(value).replace(/^0x/i, '').replace(/[\s:]/g, '');
	return /^(?:[0-9a-f]{2})*$/i.test(value) && value.length <= max * 2 ? toBytes(value) : null;
}

function ascii(bytes) {
	return String.fromCharCode.apply(null, bytes);
}

function isText(bytes) {
	return bytes.every(function(b) { return b >= 0x20 && b < 0x7f; });
}

/* An attribute as an editable text. */
function format(attr, bytes) {
	var number = bytes.reduce(function(n, b) { return n * 256 + b; }, 0), end = bytes.length;

	switch (attr.format) {
	case 'str':
		while (end > 0 && !bytes[end - 1])
			end--;
		return isText(bytes.slice(0, end)) ? ascii(bytes.slice(0, end)) : '0x' + toHex(bytes);
	case 'serial':
		return isText(bytes.slice(0, 4)) ? ascii(bytes.slice(0, 4)) + toHex(bytes.slice(4)).toUpperCase() : '0x' + toHex(bytes);
	case 'mac':
		return toHex(bytes, ':');
	case 'ip':
		return bytes.join('.');
	case 'raw':
	case 'vendor_serial':
		return '0x' + toHex(bytes);
	case 'ptr':
	case 'code':
	case 'port':
	case 'tci':
		return hex(number, attr.size * 2);
	default:
		return String(number);
	}
}

/* The bytes of what the user has typed for an attribute, or null. */
function parse(attr, value) {
	var bytes, number;

	/* Spaces at the end of a text are part of the attribute */
	if (attr.format != 'str')
		value = value.trim();
	switch (attr.format) {
	case 'str':
	case 'serial':
		if (/^0x/i.test(value))
			bytes = parseHex(value, attr.size);
		else if (attr.format == 'str' && /^[\x20-\x7e]*$/.test(value))
			bytes = value.split('').map(function(c) { return c.charCodeAt(0); });
		else if (/^[\x21-\x7e]{4}[0-9a-f]{8}$/i.test(value))
			bytes = value.slice(0, 4).split('').map(function(c) { return c.charCodeAt(0); }).concat(toBytes(value.slice(4)));
		break;
	case 'ip':
		bytes = value.split('.').map(function(part) { return parseUint(part, 255); });
		return bytes.length == attr.size && bytes.indexOf(null) < 0 ? bytes : null;
	case 'mac':
	case 'raw':
	case 'vendor_serial':
		bytes = parseHex(value, attr.size);
		return bytes && bytes.length == attr.size ? bytes : null;
	default:
		number = parseUint(value, Math.pow(256, attr.size) - 1);
		return number == null ? null : toBytes(number.toString(16).padStart(attr.size * 2, '0'));
	}

	if (!bytes || bytes.length > attr.size)
		return null;
	while (bytes.length < attr.size)
		bytes.push(0);
	return bytes;
}

function row(title, node, text) {
	return E('div', { 'class': 'cbi-value' }, [
		E('label', { 'class': 'cbi-value-title', 'for': node.id }, title),
		E('div', { 'class': 'cbi-value-field' }, [ node, text ? E('div', { 'class': 'cbi-value-description' }, text) : '' ])
	]);
}

function button(title, kind, handler) {
	return E('button', { 'type': 'button', 'class': 'cbi-button cbi-button-' + kind,
			     'click': ui.createHandlerFn(null, handler) }, title);
}

/*
 * The attributes of an object as a form. The fields and the raw data show the
 * same bytes: a change in one is seen in the other. getData() returns the
 * bytes, or null while a field is not valid.
 */
function attributeForm(attributes, data) {
	var bytes = toBytes(data), inputs = [], rawValid = true;
	var raw = E('textarea', { 'id': 'omci-edit-raw', 'class': 'cbi-input-text', 'rows': 5 });

	function mark(node, valid) {
		node.classList.toggle('cbi-input-invalid', !valid);
		node.setAttribute('aria-invalid', String(!valid));
	}

	function showRaw() {
		raw.value = toHex(bytes, ' ');
		rawValid = true;
		mark(raw, true);
	}

	function showField(input) {
		var part = bytes.slice(input.attr.offset, input.attr.offset + input.attr.size);

		while (part.length < input.attr.size)
			part.push(0);

		var text = format(input.attr, part);

		/* A list has no entry for a value that G.988 does not define */
		if (input.node.tagName == 'SELECT' && !input.node.querySelector('option[value="%s"]'.format(text)))
			input.node.appendChild(E('option', { 'value': text }, _('%s (not defined)').format(text)));
		input.node.value = text;
		input.valid = true;
		mark(input.node, true);
	}

	inputs = attributes.map(function(attr) {
		var id = 'omci-edit-' + attr.name, input = { attr: attr, valid: true };

		input.node = attr.format == 'enum' ?
			E('select', { 'id': id, 'class': 'cbi-input-select' }, Object.keys(attr.names).map(function(n) {
				return E('option', { 'value': n }, '%s (%s)'.format(n, attr.names[n]));
			})) :
			E('input', { 'id': id, 'class': 'cbi-input-text', 'type': 'text' });

		input.node.addEventListener(attr.format == 'enum' ? 'change' : 'input', function() {
			var part = parse(attr, input.node.value);

			input.valid = !!part;
			mark(input.node, input.valid);
			if (!part)
				return;
			while (bytes.length < attr.offset + attr.size)
				bytes.push(0);
			part.forEach(function(b, i) { bytes[attr.offset + i] = b; });
			showRaw();
		});
		return input;
	});

	raw.addEventListener('input', function() {
		var next = parseHex(raw.value, MAX_DATA);

		rawValid = !!next;
		mark(raw, rawValid);
		if (next) {
			bytes = next;
			inputs.forEach(showField);
		}
	});

	inputs.forEach(showField);
	showRaw();

	return {
		raw: raw,
		getData: function() {
			return rawValid && inputs.every(function(input) { return input.valid; }) ? toHex(bytes) : null;
		},
		rows: function(classId) {
			return inputs.map(function(input) {
				return row(mibView.label(input.attr.name), input.node, help.forField(classId, input.attr.name));
			});
		}
	};
}

function searchText(o) {
	return [ o.name, o.class_id, hex(o.entity_id, 4), o.entity_id, help.forClass(o.class_id) || '',
		 JSON.stringify(o.fields || {}) ].join(' ').toLowerCase();
}

/* @edit adds the buttons that change the MIB. */
function render(objects, edit) {
	var index, drawn, origin = 'all';
	var search = E('input', { 'class': 'cbi-input-text', 'type': 'search', 'aria-label': _('Search'),
				  'placeholder': _('Search by VLAN, name, number or value') });
	var filters = E('div', { 'class': 'xpon-segments', 'role': 'group', 'aria-label': _('Origin') });
	var nav = E('nav', { 'class': 'omci-mib-nav', 'aria-label': _('Classes') });
	var main = E('div', { 'class': 'omci-mib-main' });

	/* The class and the entity in the address, so that links and Back work. */
	function selected() {
		var match = /^#(\d+)(?:\/(\d+))?$/.exec(window.location.hash);

		return match ? { class_id: +match[1], entity_id: match[2] == null ? null : +match[2] } : {};
	}

	function matches(o) {
		var key = mibView.originKey(o), term = search.value.trim().toLowerCase();

		if (origin == 'olt' && key != 'olt' && key != 'olt_written')
			return false;
		if (origin == 'local' && key != 'local')
			return false;
		return !term || searchText(o).indexOf(term) >= 0;
	}

	function setObjects(next) {
		objects = next || [];
		index = mibView.index(objects);
	}

	function reload() {
		return omci.mibList(0).then(function(next) {
			setObjects(next);
			draw();
		}).catch(function(error) {
			ui.addNotification(null, E('p', {}, [ _('Cannot read the MIB: %s').format(error.message || error) ]), 'error');
		});
	}

	/* @hash is the managed entity to show afterwards, if any. */
	function submit(operation, errorNode, hash) {
		return operation.then(function() {
			ui.hideModal();
			return reload().then(function() {
				if (hash == window.location.hash)
					navigate();
				else if (hash)
					window.location.hash = hash;
			});
		}, function(error) {
			dom.content(errorNode, E('div', { 'class': 'alert-message error' },
				[ _('The ONU rejected the change: %s').format(error.message || error) ]));
		});
	}

	function dialog(title, content, action, kind, handler) {
		var errorNode = E('div', { 'role': 'alert' });

		ui.showModal(title, content.concat([
			errorNode,
			E('div', { 'class': 'omci-mib-actions' }, [
				button(_('Cancel'), 'neutral', ui.hideModal),
				button(action, kind, function() { return handler(errorNode); })
			])
		]), 'omci-mib-editor');
	}

	function invalid(errorNode, text) {
		dom.content(errorNode, E('div', { 'class': 'alert-message error' }, text));
	}

	/* What can go wrong with a change to this class. */
	function warnings(cls, item) {
		var out = [];

		if ((cls.flag_names || []).indexOf('datapath') >= 0)
			out.push(E('div', { 'class': 'alert-message warning' },
				_('This class carries traffic. An incorrect value can interrupt the service until the ONU is activated again.')));
		if (item && tableClasses.indexOf(cls.class_id) >= 0)
			out.push(E('div', { 'class': 'alert-message warning' },
				_('The table of this managed entity cannot be edited here. Saving removes its entries, such as VLAN tagging rules, and only the OLT can write them again.')));
		return out;
	}

	function advanced(form, mask) {
		return E('details', { 'class': 'omci-mib-raw' }, [
			E('summary', {}, _('Raw data')),
			row(_('Attribute mask'), mask, _('One bit for each attribute that has a value. The most significant bit represents attribute 1.')),
			row(_('Bytes'), form.raw, _('The same data as the fields above, in hexadecimal notation. Maximum length: %d bytes.').format(MAX_DATA))
		]);
	}

	function save(form, mask, classId, entityId, errorNode) {
		var data = form.getData(), bits = parseUint(mask.value, 0xffff);

		if (data == null || bits == null)
			return invalid(errorNode, _('Correct the highlighted fields first.'));
		return submit(omci.mibSet(0, classId, entityId, bits, data), errorNode, '#%d/%d'.format(classId, entityId));
	}

	function showEdit(o) {
		return Promise.all([ omci.classGet(0, o.class_id), omci.mibGet(0, o.class_id, o.entity_id) ]).then(function(res) {
			var cls = res[0], item = res[1], form = attributeForm(cls.attributes || [], item.data);
			var mask = E('input', { 'id': 'omci-edit-mask', 'class': 'cbi-input-text', 'value': hex(item.attr_mask, 4) });

			dialog(_('Edit %s %s').format(item.name, hex(item.entity_id, 4)), warnings(cls, item).concat([
				E('p', {}, _('The change takes effect immediately and is lost after a MIB reset or a restart. The OLT can overwrite it at any time.')),
				E('div', { 'class': 'omci-edit-fields' }, form.rows(item.class_id)),
				advanced(form, mask)
			]), _('Save'), 'positive', function(errorNode) {
				return save(form, mask, item.class_id, item.entity_id, errorNode);
			});
		}).catch(function(error) {
			ui.addNotification(null, E('p', {}, [ _('Cannot read the managed entity: %s').format(error.message || error) ]), 'error');
		});
	}

	function showCreate() {
		return omci.classList(0).then(function(list) {
			var current = selected().class_id, form, mask, cls;
			var entity = E('input', { 'id': 'omci-edit-entity', 'class': 'cbi-input-text', 'placeholder': '0x0000' });
			var body = E('div');
			var select = E('select', { 'id': 'omci-edit-class', 'class': 'cbi-input-select' },
				mibView.sectionOrder.map(function(section) {
					var options = list.filter(function(c) { return mibView.classifySection(c) == section; });

					return options.length ? E('optgroup', { 'label': mibView.sectionLabels[section] }, options.map(function(c) {
						return E('option', { 'value': c.class_id }, '%d, %s'.format(c.class_id, c.name));
					})) : '';
				}));

			function choose() {
				var id = +select.value;

				form = null;
				dom.content(body, E('em', { 'class': 'spinning' }, _('Loading…')));
				return omci.classGet(0, id).then(function(next) {
					var attributes = next.attributes || [];
					var size = attributes.reduce(function(n, a) { return Math.max(n, a.offset + a.size); }, 0);

					if (+select.value != id)
						return;
					cls = next;
					form = attributeForm(attributes, '00'.repeat(size));
					mask = E('input', { 'id': 'omci-edit-mask', 'class': 'cbi-input-text', 'value': '0xFFFF' });
					dom.content(body, warnings(cls).concat([
						E('p', {}, help.forClass(id) || _('No description is available for this class.')),
						E('div', { 'class': 'omci-edit-fields' }, form.rows(id)),
						advanced(form, mask)
					]));
				}).catch(function(error) {
					dom.content(body, [ _('Cannot read the class: %s').format(error.message || error) ]);
				});
			}

			select.value = current && list.some(function(c) { return c.class_id == current; }) ? current : 268;
			select.addEventListener('change', choose);
			choose();

			dialog(_('Create a managed entity'), [
				E('p', {}, _('Creates a managed entity in the MIB of this ONU, as an OMCI Create message of the OLT would. For test purposes only: a MIB reset or a restart removes it.')),
				row(_('Class'), select),
				row(_('Entity ID'), entity, _('Identifies the instance within its class. Related managed entities often share the same entity ID.')),
				body
			], _('Create'), 'positive', function(errorNode) {
				var id = parseUint(entity.value, 0xffff);

				if (id == null)
					return invalid(errorNode, _('Enter an entity ID from 0 to 65535, or 0x0000 to 0xFFFF.'));
				if (!form)
					return invalid(errorNode, _('The class is not loaded yet.'));
				if (index.byKey[cls.class_id + ':' + id])
					return invalid(errorNode, _('This managed entity already exists. Edit it instead.'));
				return save(form, mask, cls.class_id, id, errorNode);
			});
		});
	}

	function showDelete(o) {
		return omci.classGet(0, o.class_id).then(function(cls) {
			var users = index.usedBy[o.class_id + ':' + o.entity_id] || [];

			dialog(_('Delete %s %s').format(o.name, hex(o.entity_id, 4)), warnings(cls).concat([
				E('p', {}, _('Deletes the managed entity from the MIB of this ONU. The OLT is not notified, and creates it again only with its next provisioning.')),
				users.length ? E('p', {}, [ _('Referenced by: %s').format(users.map(function(u) {
					return '%s %s'.format(u.name, hex(u.entity_id, 4));
				}).join(', ')) ]) : ''
			]), _('Delete'), 'negative', function(errorNode) {
				return submit(omci.mibDelete(0, o.class_id, o.entity_id), errorNode);
			});
		}).catch(function(error) {
			ui.addNotification(null, E('p', {}, [ _('Cannot read the class: %s').format(error.message || error) ]), 'error');
		});
	}

	function showReset() {
		dialog(_('MIB reset'), [
			E('div', { 'class': 'alert-message warning' }, _('The service is interrupted until the OLT provisions the ONU again.')),
			E('p', {}, _('Deletes all managed entities created by the OLT and all local changes, and restores the MIB that the ONU creates at start-up. If the OLT does not provision the ONU again, restart the activation on the Overview page.'))
		], _('MIB reset'), 'negative', function(errorNode) {
			return submit(omci.mibReset(0), errorNode);
		});
	}

	function actions(o) {
		return [
			button(_('Edit'), 'action', function() { return showEdit(o); }),
			button(_('Delete'), 'negative', function() { return showDelete(o); })
		];
	}

	function count(test) {
		return objects.filter(test).length;
	}

	function drawFilters() {
		var olt = function(o) { return [ 'olt', 'olt_written' ].indexOf(mibView.originKey(o)) >= 0; };
		var local = function(o) { return mibView.originKey(o) == 'local'; };

		dom.content(filters, [
			[ 'all', _('All'), objects.length, _('All managed entities of the MIB') ],
			[ 'olt', _('From the OLT'), count(olt), _('Managed entities created or modified by the OLT') ],
			[ 'local', _('Local changes'), count(local), _('Managed entities modified on this ONU') ]
		].map(function(f) {
			return E('button', { 'type': 'button', 'title': f[3], 'aria-pressed': String(origin == f[0]),
					     'click': function() { origin = f[0]; draw(); } }, [ f[1], E('span', {}, String(f[2])) ]);
		}));
	}

	function drawNav(shown, current) {
		var sections = {}, top = nav.scrollTop, focused = nav.contains(document.activeElement), link;

		shown.forEach(function(o) {
			var key = mibView.classifySection(o), byId = sections[key] = sections[key] || {};

			(byId[o.class_id] = byId[o.class_id] || []).push(o);
		});

		dom.content(nav, mibView.sectionOrder.filter(function(key) { return sections[key]; }).map(function(key) {
			return E('div', {}, [
				E('h4', {}, mibView.sectionLabels[key]),
				E('ul', {}, Object.keys(sections[key]).map(function(id) {
					var list = sections[key][id];

					return E('li', {}, E('a', { 'href': '#' + id, 'aria-current': id == current ? 'true' : null }, [
						E('span', {}, [ list[0].name || _('Unknown class') ]),
						E('small', {}, String(list.length))
					]));
				}))
			]);
		}));

		/* The new links replace the ones that had the position and the focus */
		nav.scrollTop = top;
		link = nav.querySelector('[aria-current]');
		if (focused && link)
			link.focus({ preventScroll: true });
	}

	function intro() {
		return [
			E('h3', {}, _('About the MIB')),
			E('p', {}, _('The management information base (MIB) describes the ONU to the OLT as a set of managed entities (MEs). Each ME is an instance of a class, such as a GEM port or a VLAN tagging filter, with an entity ID and attributes. The OLT reads and writes the MEs over the ONT management and control interface (OMCI), as specified in ITU-T G.988.')),
			E('p', {}, _('Select a class on the left. Highlighted values are pointers to other managed entities.')),
			E('h4', {}, _('Data path of a service')),
			E('p', {}, [ [ 268, _('GEM port') ], [ 266, _('Interworking') ], [ 130, _('802.1p mapper') ],
				     [ 47, _('Bridge port') ], [ 84, _('VLAN filter') ], [ 262, _('T-CONT') ] ].reduce(function(out, step, i) {
				return out.concat(i ? ' → ' : '', E('a', { 'href': '#' + step[0] }, step[1]));
			}, []) ),
			E('h4', {}, _('Origin of a managed entity')),
			E('dl', { 'class': 'omci-mib-fields' }, mibView.origins.map(function(o) {
				return E('div', {}, [ E('dt', {}, E('span', { 'class': 'xpon-pill omci-origin-' + o[0] }, o[1])), E('dd', {}, o[2]) ]);
			}))
		];
	}

	function draw() {
		var shown = objects.filter(matches), at = selected(), list, text, expanded;

		drawFilters();
		if (shown.length && (search.value.trim() || origin != 'all') &&
		    !shown.some(function(o) { return o.class_id == at.class_id; }))
			at = { class_id: shown[0].class_id };
		drawNav(shown, at.class_id);

		if (!shown.length)
			return dom.content(main, E('p', {}, origin == 'local' && !search.value ?
				_('No managed entity has been modified on this ONU.') : _('No managed entity matches the search and the filter.')));
		if (at.class_id == null)
			return dom.content(main, intro());

		list = shown.filter(function(o) { return o.class_id == at.class_id; });
		if (!list.length)
			return dom.content(main, E('p', {}, _('The MIB contains no managed entity of class %d.').format(at.class_id)));

		/* Entities that the user has expanded stay so when the class is drawn again */
		expanded = drawn != at.class_id ? [] :
			Array.from(main.querySelectorAll('.omci-mib-object[open]'), function(node) { return +node.dataset.entity; });
		drawn = at.class_id;

		text = help.forClass(at.class_id);
		dom.content(main, [
			E('h3', {}, [ list[0].name || _('Unknown class') ]),
			E('p', { 'class': 'omci-mib-note' }, at.class_id >= 240 && at.class_id < 256 || at.class_id >= 65280 ?
				_('Class %d, vendor-specific').format(at.class_id) : _('Class %d of ITU-T G.988').format(at.class_id)),
			E('p', {}, text || _('No description is available for this class.'))
		].concat(list.map(function(o) {
			return mibView.object(o, index, list.length <= 3 || o.entity_id == at.entity_id ||
				expanded.indexOf(o.entity_id) >= 0, edit ? actions : null);
		})));
	}

	function navigate() {
		var at = selected(), node, top;

		/* A link can lead to an object that the filter hides */
		if (at.entity_id != null && !objects.some(function(o) {
			return o.class_id == at.class_id && o.entity_id == at.entity_id && matches(o);
		})) {
			origin = 'all';
			search.value = '';
		}
		draw();
		node = at.entity_id == null ? null : main.querySelector('[data-entity="%d"]'.format(at.entity_id));
		if (node) {
			node.classList.add('omci-mib-target');
			node.scrollIntoView({ block: 'nearest' });
			return;
		}

		/* The page stays where it is, unless the title of the class is out of sight */
		top = main.getBoundingClientRect().top;
		if (top < 48 || top > window.innerHeight)
			main.scrollIntoView();
	}

	setObjects(objects);
	search.addEventListener('input', draw);
	window.addEventListener('hashchange', navigate);
	navigate();

	return widgets.page([
		E('h2', {}, edit ? _('MIB Editor') : _('MIB Browser')),
		E('p', {}, edit ?
			_('Modifies the MIB of this ONU, for test purposes and to correct an incomplete provisioning. Changes take effect immediately and do not persist across a restart.') :
			_('Shows the managed entities that the OLT has provisioned on this ONU and those that the ONU reports to the OLT. Read-only.')),
		E('div', { 'class': 'omci-mib-toolbar' }, [
			search, filters,
			E('span', { 'class': 'omci-mib-buttons' }, [
				button(_('Refresh'), 'neutral', reload),
				edit ? button(_('Create a managed entity'), 'action', showCreate) : '',
				edit ? button(_('MIB reset'), 'negative', showReset) : ''
			])
		]),
		E('div', { 'class': 'omci-mib-explorer' }, [ nav, main ])
	]);
}

return baseclass.extend({
	load: function() {
		return Promise.all([ omci.mibList(0), widgets.style() ]);
	},

	render: function(data, edit) {
		return render(data[0], edit);
	}
});
