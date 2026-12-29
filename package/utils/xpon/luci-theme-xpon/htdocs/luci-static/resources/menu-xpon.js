'use strict';
'require baseclass';
'require ui';

return baseclass.extend({
	__init__() {
		this.bindButtons();
		ui.menu.load().then((tree) => this.render(tree));
	},

	bindButtons() {
		const menu = document.querySelector('.bar-menu');
		const dark = document.querySelector('#dark-switch');
		const root = document.documentElement;
		const show = (open) => {
			document.body.classList.toggle('side-open', open);
			menu.setAttribute('aria-expanded', String(open));
		};

		menu.addEventListener('click', () => show(!document.body.classList.contains('side-open')));
		document.querySelector('.side-shade').addEventListener('click', () => show(false));
		document.addEventListener('keydown', (ev) => {
			if (ev.key == 'Escape')
				show(false);
		});

		if (!dark)
			return;

		/* The button names the look that it switches to. */
		const label = () => {
			dark.textContent = root.getAttribute('data-darkmode') == 'true' ? _('Light') : _('Dark');
		};

		new MutationObserver(label).observe(root, { attributeFilter: [ 'data-darkmode' ] });
		label();
		dark.addEventListener('click', () => {
			const next = String(root.getAttribute('data-darkmode') != 'true');

			window.localStorage.setItem('luci-theme-xpon.dark', next);
			root.setAttribute('data-darkmode', next);
		});
	},

	render(tree) {
		const path = L.env.dispatchpath, modes = ui.menu.getChildren(tree);
		const mode = modes.find((m) => m.name == path[0]) ?? modes[0];
		const titles = [];
		let node = tree;

		if (!mode)
			return;

		this.renderModes(modes, mode);
		this.renderSide(mode);

		path.forEach((name, i) => {
			node = node?.children?.[name];
			if (!node)
				return;
			if (i > 0 && node.title)
				titles.push(_(node.title));
			if (i >= 2)
				this.renderTabs(node, path.slice(0, i + 1).join('/'), path[i + 1]);
		});

		document.querySelector('#path').append(...titles.map((title, i) =>
			E(i == titles.length - 1 ? 'strong' : 'span', {}, [ title ])));
	},

	renderModes(modes, active) {
		const list = document.querySelector('#modemenu');

		if (modes.length < 2)
			return;

		list.append(...modes.map((mode) => E('li', {}, [ this.link(mode, mode.name, mode == active) ])));
		list.style.display = '';
	},

	renderSide(mode) {
		const nav = document.querySelector('#mainmenu'), path = L.env.dispatchpath;

		ui.menu.getChildren(mode).forEach((group) => {
			const url = `${mode.name}/${group.name}`, items = ui.menu.getChildren(group);

			if (!items.length)
				return nav.append(E('ul', {}, [ E('li', {}, [ this.link(group, url, path[1] == group.name) ]) ]));

			nav.append(
				E('h2', {}, [ _(group.title) ]),
				E('ul', {}, items.map((item) => E('li', {}, [
					this.link(item, `${url}/${item.name}`, path[1] == group.name && path[2] == item.name)
				])))
			);
		});
	},

	renderTabs(node, url, active) {
		const items = ui.menu.getChildren(node), menu = document.querySelector('#tabmenu');

		if (!items.length)
			return;

		menu.append(E('ul', { 'class': 'tabs' }, items.map((item) =>
			E('li', { 'class': item.name == active ? 'active' : '' }, [ this.link(item, `${url}/${item.name}`, item.name == active) ]))));
		menu.style.display = '';
	},

	link(node, url, active) {
		return E('a', { 'href': L.url(url), 'aria-current': active ? 'page' : null }, [ _(node.title) ]);
	}
});
