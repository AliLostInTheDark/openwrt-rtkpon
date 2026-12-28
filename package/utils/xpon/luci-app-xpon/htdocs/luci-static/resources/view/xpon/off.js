'use strict';
'require view';
'require xpon.mode as ponmode';
'require xpon.widgets as widgets';

/* The page of the inactive mode: only a way to switch to it. */
return view.extend({
	load: function() {
		return Promise.all([ ponmode.current(), widgets.style() ]);
	},

	render: function(data) {
		return widgets.page(ponmode.inactiveNotice(data[0] == 'gpon' ? 'epon' : 'gpon'));
	},

	handleSave: null,
	handleSaveApply: null,
	handleReset: null
});
