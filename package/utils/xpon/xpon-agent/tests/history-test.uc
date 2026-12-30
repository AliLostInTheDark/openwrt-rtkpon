#!/usr/bin/env ucode
'use strict';

/*
 * What the history of the line keeps. Run it in this folder:
 *   ucode -L '../files/usr/share/ucode/*.uc' history-test.uc
 */

const fs = require('fs');
const dir = fs.mkdtemp('/tmp/history-test.XXXXXX');
const file = `${dir}/copy.json`;

let failed = 0, light = true, ddm = { rx_nw: '2500', temp_mc: '50000', tx_nw: '1400000' };
let errors = [ 10, 0, 1 ];

function check(name, got, want) {
	if (`${got}` != `${want}`) {
		warn(`FAIL ${name}: ${got}, not ${want}\n`);
		failed++;
	}
}

function port(name, count, up, speed) {
	fs.mkdir(`${dir}/${name}`);
	fs.writefile(`${dir}/${name}/carrier_changes`, `${count}\n`);
	fs.writefile(`${dir}/${name}/carrier`, `${up}\n`);
	fs.writefile(`${dir}/${name}/speed`, `${speed}\n`);
}

let open = () => require('xpon.history').open(dir, file, () => ddm, () => light, () => errors);
let log = open();
let last = (name) => log.report(0, 0).changes[name][-1];

port('pon0', 1, 1, 2500);
port('lan1', 3, 1, 1000);
port('eth0', 1, 1, 1000);
log.link(100);
check('ports', join(' ', sort(keys(log.report(0, 0).changes))), 'lan1 pon0');
check('first state', last('pon0'), { time: 100, up: true, speed: 2500 });

log.link(102);
check('nothing new', length(log.report(0, 0).changes.pon0), 1);

light = false;
port('pon0', 2, 0, -1);
log.link(104);
check('fibre out', last('pon0'), { time: 104, up: false, speed: 0, drops: 1, light: false });

port('pon0', 3, 1, 2500);
log.link(134);
check('fibre back', last('pon0'), { time: 134, up: true, speed: 2500, drops: 0 });

port('lan1', 5, 1, 100);
log.link(136);
check('short drop to a lower speed', last('lan1'), { time: 136, up: true, speed: 100, drops: 1 });

/* rpcd starts anew, and the link drops meanwhile. */
log = open();
port('pon0', 5, 1, 2500);
log.link(200);
check('after a restart', length(log.report(0, 0).changes.pon0), 4);
check('drop during a restart', last('pon0').drops, 1);

for (let i = 0; i < 100; i++) {
	port('lan1', 6 + i, i % 2, 100);
	log.link(300 + 2 * i);
}
check('bad cable', length(log.report(0, 0).changes.lan1), 64);
check('fibre stays', length(log.report(0, 0).changes.pon0), 4);

function traffic(rx, tx) {
	fs.mkdir(`${dir}/pon0/statistics`);
	fs.writefile(`${dir}/pon0/statistics/rx_bytes`, `${rx}\n`);
	fs.writefile(`${dir}/pon0/statistics/tx_bytes`, `${tx}\n`);
}

traffic(5000000000, 100);
log.sample(600);
traffic(5000000700, 150);
ddm = { rx_nw: '2000', temp_mc: '51000', tx_nw: '1500000' };
errors = [ 14, 2, 1 ];
log.sample(660);
traffic(300, 150);
ddm = { rx_nw: '0', temp_mc: '49000', tx_nw: '1300000', bias_ua: '13000' };
log.sample(720);
check('one step', log.report(1000, 5000), {
	now: 6000, step: 300, samples: [ [ 5600, 2000, 51000, 1300000, 13000, null, 1000, 50, 4, 2, 0 ] ],
	changes: log.report(1000, 5000).changes, settings: []
});

log.setting(730, 'mode tagged 100');
log.setting(740, 'mode tagged 100');
traffic(900, 150);
log.setting(750, 'mode tagged 1760');
check('settings', map(log.report(0, 0).settings, (s) => [ s.time, s.text, s.rx_bytes ]),
      [ [ 730, 'mode tagged 100', 300 ], [ 750, 'mode tagged 1760', 900 ] ]);
traffic(300, 150);

ddm = {};
log.sample(900);
check('no light', log.report(0, 0).samples[1], [ 900, null, null, null, null, null, 0, 0, 0, 0, 0 ]);
errors = null;

for (let t = 1200; t < 200000; t += 60)
	log.sample(t);
check('24 hours', length(log.report(0, 0).samples), 288);

port('pon0', 6, 0, -1);
log.link(200000);
check('state at the start', length(log.report(0, 0).changes.pon0), 2);
port('pon0', 7, 1, 2500);
log.link(200000 + 100000);
port('pon0', 8, 0, -1);
log.link(200000 + 100010);
check('old changes', length(log.report(0, 0).changes.pon0), 3);

/* A record of the version that kept two readings, without the counters. */
fs.writefile(file, '{ "samples": [ [ 600, 2000, 51000 ] ], "changes": {}, "ports": {} }');
log = open();
ddm = { rx_nw: '1900' };
log.sample(720);
check('old record', log.report(0, 0).samples, [ [ 600, 1900, 51000 ] ]);

/* rpcd starts for the first time when the device has been up for days. */
fs.unlink(file);
log = open();
log.link(500000);
check('first state after days', length(log.report(0, 0).changes.pon0), 1);

system([ 'rm', '-r', dir ]);
exit(failed ? 1 : 0);
