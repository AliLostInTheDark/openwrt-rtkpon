'use strict';
'require baseclass';
'require rpc';

var object = 'omci.agent';

function declare(method, params, expect) {
	return rpc.declare({
		object: object,
		method: method,
		params: params || [],
		expect: expect || {}
	});
}

return baseclass.extend({
	status: declare('status', [ 'device' ], { status: {} }),
	liveStatus: declare('status_live', [ 'device' ], { status: {} }),
	classList: declare('class_list', [ 'device' ], { classes: [] }),
	classGet: declare('class_get', [ 'device', 'class_id' ], { class: {} }),
	mibList: declare('mib_list', [ 'device', 'classes' ], { objects: [] }),
	mibGet: declare('mib_get', [ 'device', 'class_id', 'entity_id' ], { object: {} }),
	mibSet: declare('mib_set', [ 'device', 'class_id', 'entity_id', 'attr_mask', 'data' ], {}),
	mibDelete: declare('mib_delete', [ 'device', 'class_id', 'entity_id' ], {}),
	mibReset: declare('mib_reset', [ 'device' ], {}),
	events: declare('events', [ 'device' ], { events: [] }),
	reRegister: declare('re_register', [ 'device' ], {}),
	vlanStatus: rpc.declare({ object: 'omci.vlan', method: 'status', expect: { '': {} } })
});
