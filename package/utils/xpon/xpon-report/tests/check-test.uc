#!/usr/bin/env ucode
'use strict';

/*
 * What xpon-check finds in small reports. Run it in this folder:
 *   ucode check-test.uc
 */

const fs = require('fs');
const file = fs.realpath(fs.mkdtemp('/tmp/check-test.XXXXXX')) + '/report.txt';

let failed = 0;

/* A working ONU that is Tagged 1760, whose OLT also changes 100 to 1760. */
function report(change) {
	let r = {
		mode: 'tagged', vid: '1760', rx_dbm: '-20', los: 'false', signal: 'true', registration: 'operational', o: 5,
		rules: [ [ 1760 ], [ 100, 1760 ] ], rx: [ 9000000, 9000 ], tx: [ 9000000, 9000 ],
		settings: [ { time: 100, text: 'mode tagged 1760', rx_bytes: 0, rx_packets: 0, tx_bytes: 0, tx_packets: 0 } ],
		frames: [], rejects: 'Nothing was refused.', log: 'fine', fec_seconds: 0, crc: 0, changes: {}, ...change
	};
	let rules = map(r.rules, (v) => `rules id=1 act_drop=false wire_id=280 offloaded=true match_tag_count=255 match_outer_vid=${v[0]} act_push_outer=${!!v[1]} act_outer_vid=${v[1] ?? 0}`);

	return `
===== Refused by the OLT or the ONU =====
--- xpon-diag rejects
${r.rejects}
--- xpon-diag state
state dev_id=0 registration=${r.registration} signal_detect=${r.signal} los=${r.los}
ploam dev_id=0 state=${r.o}
omci_status dev_id=0 operational=true channel_up=true
hw_status dev_id=0 fec_ds=false fec_uncorr_cw=9 bip_errors=0 fec_seconds=${r.fec_seconds}
telemetry dev_id=0 rx_dbm=${r.rx_dbm} tx_dbm=2.1 temp_c=40 tx_fault=false rogue_onu=false
gems gem_port_id=280 me_id=280 alloc_id=280 type=0 hw_active=true
${join('\n', rules)}

===== System state =====
--- /proc/uptime
4000.12 3000.00
--- /proc/meminfo
MemAvailable:       8000 kB

===== Record since start-up =====
--- ubus -S call xpon.agent history
${{ now: 4000, samples: [], changes: r.changes, settings: r.settings }}
--- /var/run/xpon-frames.json
${{ now: 4000, not_listed: 0, frames: r.frames }}

===== Network =====
--- bridge link show
3: lan1@eth0: <BROADCAST,UP,LOWER_UP> mtu 1500 master br-lan
--- /proc/net/dev
  lan1: 1 1 0 0 0 0 0 0 1 1 0 0 0 0 0 0
  pon0: ${r.rx[0]} ${r.rx[1]} 0 0 0 0 0 0 ${r.tx[0]} ${r.tx[1]} 0 0 0 0 0 0
--- port statistics lan1
rx_crc_errors ${r.crc}
rx_frame_errors 0

===== Settings =====
--- uci show omci
omci.vlan=vlan
omci.vlan.mode='${r.mode}'
omci.vlan.vid='${r.vid}'
--- uci show network
network.@device[0]=device
network.@device[0].name='br-lan'
network.@device[0].ports='lan1' 'lan2' 'pon0'

===== Kernel log (PON) =====
[   33.289378] pon0: O5 operational

===== Kernel log =====
${r.log}
`;
}

function find(change) {
	fs.writefile(file, report(change));

	let p = fs.popen(`ucode ../files/xpon-check -j ${file}`), out = p.read('all');

	p.close();
	try { return json(out); } catch (e) { return { findings: [ { what: `no result: ${out}`, fix: '' } ], passed: [] }; }
}

/* The first finding must have these texts; none if there is no fault. */
function check(name, change, what, fix) {
	let first = find(change).findings[0];

	if (what == null ? first != null : index(first?.what ?? '', what) < 0 || index(first?.fix ?? '', fix) < 0) {
		warn(`FAIL ${name}: ${first}\n`);
		failed++;
	}
}

const silent = { rx: [ 65000, 1000 ], tx: [ 110000, 1000 ] };
const frame = (vid) => ({ port: 'lan1', vid, kind: 'ARP request', broadcast: true, count: 40, first: 200, last: 3990 });

check('working', {}, null);
check('upload', { rx: [ 6500000, 100000 ], tx: [ 140000000, 100000 ] }, null);
check('silent', silent, 'the VLAN is correct', 'Check the connection type');
check('VLAN twice', { ...silent, frames: [ frame(100) ] }, 'The router adds a VLAN', 'Remove the VLAN');
check('unknown VLAN', { ...silent, vid: '55' }, 'does not accept VLAN 55', 'Tagged with VLAN 1760');
check('changed VLAN', { ...silent, vid: '100' }, 'VLAN 100 is the wrong side', 'Tagged 1760');
check('changed VLAN that works', { vid: '100' }, null);
check('router on a changed VLAN', { ...silent, mode: 'transparent', frames: [ frame(100) ] }, 'uses VLAN 100, which the OLT changes', 'VLAN 1760');
check('router without a VLAN', { ...silent, mode: 'transparent', frames: [ frame(-1) ] }, 'does not use a VLAN', 'VLAN 1760');
check('old frames', { ...silent, mode: 'transparent', frames: [ { ...frame(1760), last: 300 } ] }, 'does not use a VLAN', 'VLAN 1760');
check('router on the VLAN', { ...silent, mode: 'transparent', frames: [ frame(1760) ] }, 'the VLAN is correct', 'Check the connection type');
check('worked before', { rx: [ 9065000, 10000 ], tx: [ 9110000, 10000 ], settings: [
	{ time: 100, text: 'mode transparent', rx_bytes: 0, rx_packets: 0, tx_bytes: 0, tx_packets: 0 },
	{ time: 3000, text: 'mode tagged 1760', rx_bytes: 9000000, rx_packets: 9000, tx_bytes: 9000000, tx_packets: 9000 }
] }, 'since the last change', 'mode transparent');
check('no light', { los: 'true', signal: 'false', registration: 'inactive', o: 1 }, 'No light', 'fibre');
check('serial number', { registration: 'inactive', o: 3 }, 'does not answer the serial', 'serial number');
check('dark at start-up', { changes: { pon0: [ { time: 20, up: false, speed: 0, light: false }, { time: 40, up: true, speed: 2500, drops: 0 } ] } }, null);
check('light lost', { changes: { pon0: [ { time: 40, up: true, speed: 2500 }, { time: 900, up: false, speed: 0, drops: 1, light: false } ] } }, 'light on the fibre was lost', 'connector');
check('weak signal', { rx_dbm: '-28.1' }, 'too weak', 'Clean the connector');
check('no service', { rules: [] }, 'but no VLAN', '84 and 171');
check('fibre errors', { fec_seconds: 4 }, 'could not be corrected', 'Clean');
check('bad cable', { crc: 12 }, 'cable on LAN1', 'Replace');
check('kernel fault', { log: '[ 9.1] Unable to handle kernel paging request' }, 'kernel reported a fault', 'report');
check('empty message', { rejects: 'ONU: PLOAM unknown 0x00: not supported\n    12 time(s), last 9 s ago\n    message: 000000000000000000000000' },
      'Empty PLOAM', 'Nothing to do');
check('refused', { rejects: 'OLT: OMCI Set 171: failed\n    1 time(s), last 9 s ago\n    hint: Look here.' }, 'has refused', 'Look here.');

fs.unlink(file);
fs.rmdir(fs.dirname(file));
print(failed ? `${failed} failed\n` : 'All passed.\n');
exit(failed ? 1 : 0);
