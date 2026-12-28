'use strict';
'require view';
'require omci.mib-explorer as explorer';

return view.extend({
	load: function() {
		return explorer.load();
	},

	render: function(data) {
		return explorer.render(data, L.hasViewPermission());
	},

	handleSaveApply: null,
	handleSave: null,
	handleReset: null
});
