'use strict';

/*
 * The state and the optics of the first PON device, from the netlink interface
 * of the xPON core. Targets with their own core do not have this file and offer
 * the same values in sysfs. Load it with require().
 */

/* enum xpon_registration_state */
const registration = [
	'down', 'discovery', 'ranging', 'registering', 'operational', 'popup', 'emergency stop'
];

/* enum xpon_tech */
const techs = [ null, 'gpon', 'epon' ];

function core() {
	return require('xpon');
}

/* XPON_TELEM_*: which of the values the laser driver has measured. */
const TEMP = 1 << 0, BOSA_TEMP = 1 << 1, VOLTAGE = 1 << 2, BIAS = 1 << 3;
const TX_POWER = 1 << 4, RX_POWER = 1 << 5;

/* As in sysfs: strings in nW, uA, uV and thousandths of a degree. */
function ddm() {
	let t = core().telemetry(0), out = {};
	let add = (name, valid, value) => {
		if (t?.valid & valid)
			out[name] = `${value}`;
	};

	add('temp_mc', TEMP, t?.temp_mc);
	add('temp_mc', BOSA_TEMP, t?.bosa_temp_mc);
	add('vcc_uv', VOLTAGE, t?.voltage_uv);
	add('bias_ua', BIAS, t?.bias_ua);
	add('tx_nw', TX_POWER, t?.tx_power_nw);
	add('rx_nw', RX_POWER, t?.rx_power_nw);
	return out;
}

function status() {
	let xpon = core(), state = xpon.state(0);

	if (!state)
		return null;
	return {
		mode: techs[state.tech],
		modes_available: map(xpon.dev_get(0)?.available_modes ?? [], (m) => techs[m.tech]),
		registration: registration[state.registration],
		carrier: !!state.carrier,
		signal_detect: !!state.signal_detect
	};
}

/* Bytes that the FEC corrected, code words that it could not correct, BIP errors. */
function errors() {
	let hw = core().hw_status(0);

	return hw ? [ hw.fec_corr_bytes, hw.fec_uncorr_cw, hw.bip_errors ] : null;
}

/* Selecting the same mode again starts the registration from the beginning. */
function restart() {
	let xpon = core(), state = xpon.state(0);

	return state ? xpon.mode_set(0, {
		tech: state.tech, rx_rate_mbps: state.rx_rate_mbps, tx_rate_mbps: state.tx_rate_mbps
	}) : null;
}

return { registration, ddm, status, errors, restart };
