'use strict';

/*
 * The last 24 hours of the line, for the graphs in LuCI: the optics, the traffic
 * and the bit errors in steps of five minutes, and each change of the link of the
 * PON and the LAN ports.
 *
 * It also has each change of the VLAN settings with the counters of the PON at that
 * time. The difference to the next entry is the traffic with these settings, which
 * tells the ones that work from the ones that do not.
 *
 * The record is in memory only, with a copy on the tmpfs, as rpcd starts anew
 * when a package is installed. Times are those of the monotonic clock, since the
 * real one may be set at any moment. A restart of the device clears both.
 */

const fs = require('fs');

const DAY = 24 * 60 * 60;
const STEP = 5 * 60;

/* For each port, so that a bad LAN cable cannot push out the drops of the fibre. */
const MAX_CHANGES = 64;

/*
 * A sample is the time, these readings of the optics, and the increase of these
 * counters: bytes received and transmitted, bytes corrected by the FEC, code
 * words that it could not correct, and BIP errors. The worst reading counts.
 */
const OPTICS = [
	[ 'rx_nw', min ], [ 'temp_mc', max ], [ 'tx_nw', min ], [ 'bias_ua', max ], [ 'vcc_uv', min ]
];
const FIRST_COUNTER = 1 + length(OPTICS);

/*
 * @net: the network devices in sysfs, @file: the copy, @optics: returns the
 * readings as in sysfs, @light: tells if there is a signal on the fibre,
 * @errors: returns the last three counters, or null.
 */
function open(net, file, optics, light, errors) {
	let log;

	try { log = json(fs.readfile(file)); } catch (e) {}
	log ??= { samples: [], changes: {}, ports: {} };

	let read = (port, attr) => int(trim(fs.readfile(`${net}/${port}/${attr}`) ?? '')) || 0;

	/* LuCI must never see half a file, nor must rpcd after a crash. */
	let save = () => {
		if (fs.writefile(`${file}.new`, `${log}`) != null)
			fs.rename(`${file}.new`, file);
	};

	/*
	 * The kernel counts each change of a link. A count that has moved while the
	 * link looks the same shows a drop that was shorter than the time between
	 * two calls.
	 */
	let link = (now) => {
		let changed = false;

		for (let port in filter(fs.lsdir(net) ?? [], (name) => match(name, /^(pon|lan)[0-9]+$/))) {
			let count = read(port, 'carrier_changes'), prev = log.ports[port];

			if (prev?.count == count)
				continue;

			let up = read(port, 'carrier') == 1;
			let next = { count, up, speed: up ? read(port, 'speed') : 0 };
			let change = { time: now, up, speed: next.speed };

			log.ports[port] = next;
			if (prev) {
				change.drops = (count - prev.count + (prev.up ? 1 : 0)) >> 1;
				if (up == prev.up && !change.drops)
					continue;
			}
			if (!up && match(port, /^pon/))
				change.light = light();

			let list = log.changes[port] ??= [];

			push(list, change);
			/* The change before the 24 hours tells the state at their start. */
			while (length(list) > MAX_CHANGES || (length(list) > 1 && list[1].time < now - DAY))
				shift(list);
			changed = true;
		}
		if (changed)
			save();
	};

	/* @text: the settings that apply from @now on. */
	let setting = (now, text) => {
		let list = log.settings ??= [];

		if (list[-1]?.text == text)
			return;

		push(list, {
			time: now, text,
			rx_packets: read('pon0', 'statistics/rx_packets'),
			rx_bytes: read('pon0', 'statistics/rx_bytes'),
			tx_packets: read('pon0', 'statistics/tx_packets'),
			tx_bytes: read('pon0', 'statistics/tx_bytes')
		});
		if (length(list) > MAX_CHANGES)
			shift(list);
		save();
	};

	let sample = (now) => {
		let ddm = optics();
		let totals = [
			read('pon0', 'statistics/rx_bytes'), read('pon0', 'statistics/tx_bytes'), ...(errors() ?? [])
		];
		let start = now - now % STEP, last = log.samples[-1];

		if (last?.[0] != start) {
			if (last)
				save();
			last = [ start ];
			push(log.samples, last);
		}
		for (let i, reading in OPTICS) {
			let value = +(ddm[reading[0]] ?? 0);

			if (value)
				last[1 + i] = last[1 + i] ? reading[1](last[1 + i], value) : value;
		}
		/* A counter that went back has started again from 0. */
		for (let i, total in totals) {
			let prev = log.totals?.[i], n = FIRST_COUNTER + i;

			if (prev != null)
				last[n] = (last[n] ?? 0) + (total < prev ? total : total - prev);
		}
		log.totals = totals;
		while (log.samples[0][0] < now - DAY)
			shift(log.samples);
	};

	/* @boot: the real time at which the monotonic clock was 0. */
	let report = (now, boot) => {
		let changes = {};

		for (let port, list in log.changes)
			changes[port] = map(list, (c) => ({ ...c, time: boot + c.time }));

		return {
			now: boot + now,
			step: STEP,
			samples: map(log.samples, (s) => [ boot + s[0], ...slice(s, 1) ]),
			changes,
			settings: map(log.settings ?? [], (s) => ({ ...s, time: boot + s.time }))
		};
	};

	return { link, setting, sample, report };
}

return { open };
