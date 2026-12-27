'use strict';
'require view';
'require omci.mib-editor as mib';

return view.extend({
	load: mib.load,
	render: mib.render,
	handleSaveApply: null,
	handleSave: null,
	handleReset: null
});
