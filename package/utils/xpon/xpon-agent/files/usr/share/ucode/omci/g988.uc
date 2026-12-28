'use strict';

/*
 * Offline decoding of the OLT's conversation: OMCI PDUs (G.988 baseline and
 * extended) and GPON PLOAM messages (G.984.3), as omcid's trace and the PON
 * driver's /proc/ploamcap record them. Only the attribute layouts below are
 * needed to split a Create, Set, Get response or MIB upload record into
 * named values; an ME missing here is still shown, as raw hex.
 *
 * An attribute is [ name, size, flags, format ]: flags 'c' set-by-create,
 * 't' a table (size is one row); format 'str', 'mac', 'sn', 'ip', 'hex' or
 * an enum object. Adding an OLT's vendor ME is one more entry.
 */

const admin = { '0': 'unlocked', '1': 'locked' };
const oper = { '0': 'enabled', '1': 'disabled' };
const tp_types = {
	'1': 'PPTP Eth UNI', '2': 'IW VCC', '3': '802.1p mapper', '4': 'IP host',
	'5': 'GEM IWTP', '6': 'mcast GEM IWTP', '7': 'PPTP xDSL', '8': 'PPTP VDSL',
	'9': 'Eth flow TP', '11': 'VEIP', '12': 'PPTP MoCA'
};
const assoc_types = {
	'0': 'MAC bridge port', '1': '802.1p mapper', '2': 'PPTP Eth UNI',
	'3': 'IP host', '4': 'PPTP xDSL', '5': 'GEM IWTP', '6': 'mcast GEM IWTP',
	'7': 'PPTP MoCA', '9': 'Eth flow TP', '10': 'VEIP', '11': 'MPLS PW TP',
	'12': 'EFM bonding group'
};
const iw_options = {
	'0': 'unstructured TDM', '1': 'MAC bridged LAN', '3': 'IP data',
	'4': 'video return', '5': '802.1p mapper', '6': 'ds broadcast',
	'7': 'MPLS PW TDM'
};
const directions = { '1': 'UNI->ANI', '2': 'ANI->UNI', '3': 'bidirectional' };
const policies = { '0': 'null', '1': 'strict priority', '2': 'WRR' };
/* G.988 9.9.3 SIP status, 9.9.11 VoIP voice server status and line state */
const sip_status = {
	'0': 'ok/initial', '1': 'connected', '2': 'failed (ICMP)',
	'3': 'failed (malformed response)', '4': 'failed (inadequate info)',
	'5': 'failed (timeout)', '6': 'redundant, offline'
};
const voice_server_status = {
	'0': 'none/initial', '1': 'registered', '2': 'in session',
	'3': 'failed registration (ICMP)', '4': 'failed registration (TCP)',
	'5': 'failed registration (authentication)', '6': 'failed registration (timeout)',
	'7': 'failed registration (server error)', '8': 'failed invite (ICMP)',
	'9': 'failed invite (TCP)', '10': 'failed invite (authentication)',
	'11': 'failed invite (timeout)', '12': 'failed invite (server error)',
	'13': 'port not configured', '14': 'configuration done'
};
const voip_line_state = {
	'0': 'idle, on hook', '1': 'off hook, dial tone', '2': 'dialling',
	'3': 'ringing', '4': 'audible ringback', '5': 'connecting', '6': 'connected',
	'7': 'disconnecting', '8': 'receiver off hook, no tone',
	'9': 'receiver off hook with tone', '10': 'unknown or error'
};

function counters(names, size) {
	return map(names, (n) => [ n, size ]);
}

function pm(rest) {
	return [ [ 'interval_end_time', 1 ], [ 'threshold_data', 2, 'c', 'hex' ], ...rest ];
}

const eth_frame_counters = counters([
	'drop_events', 'octets', 'packets', 'broadcast', 'multicast',
	'crc_errored', 'undersize', 'oversize', 'p64', 'p65_127', 'p128_255',
	'p256_511', 'p512_1023', 'p1024_1518'
], 4);

/* Vendor MEs have no published names: attr_N with the sizes me.c uses. */
function numbered(sizes) {
	let out = [];

	for (let i, n in sizes)
		push(out, [ `attr_${i + 1}`, n, 'c' ]);
	return out;
}

export const classes = {
	'2': [ 'ONU data', [ [ 'mib_data_sync', 1 ] ] ],
	'5': [ 'Cardholder', [
		[ 'actual_type', 1 ], [ 'expected_type', 1 ],
		[ 'expected_port_count', 1 ], [ 'expected_equipment_id', 20, '', 'str' ],
		[ 'actual_equipment_id', 20, '', 'str' ], [ 'protection_profile', 1 ],
		[ 'invoke_protection_switch', 1 ], [ 'arc', 1 ], [ 'arc_interval', 1 ]
	] ],
	'6': [ 'Circuit pack', [
		[ 'type', 1, 'c' ], [ 'ports', 1 ], [ 'serial', 8, '', 'sn' ],
		[ 'version', 14, '', 'str' ], [ 'vendor_id', 4, '', 'str' ],
		[ 'admin_state', 1, 'c', admin ], [ 'oper_state', 1, '', oper ],
		[ 'bridged_or_ip', 1 ], [ 'equipment_id', 20, '', 'str' ],
		[ 'card_configuration', 1, 'c' ], [ 'tcont_buffers', 1 ],
		[ 'priority_queues', 1 ], [ 'traffic_schedulers', 1 ],
		[ 'power_shed_override', 4, '', 'hex' ]
	] ],
	'7': [ 'Software image', [
		[ 'version', 14, '', 'str' ], [ 'committed', 1 ], [ 'active', 1 ],
		[ 'valid', 1 ], [ 'product_code', 25, '', 'str' ], [ 'image_hash', 16 ]
	] ],
	'11': [ 'PPTP Ethernet UNI', [
		[ 'expected_type', 1 ], [ 'sensed_type', 1 ], [ 'auto_detection', 1 ],
		[ 'loopback', 1 ], [ 'admin_state', 1, '', admin ],
		[ 'oper_state', 1, '', oper ], [ 'config_ind', 1, '', 'hex' ],
		[ 'max_frame_size', 2 ], [ 'dte_or_dce', 1 ], [ 'pause_time', 2 ],
		[ 'bridged_or_ip', 1 ], [ 'arc', 1 ], [ 'arc_interval', 1 ],
		[ 'pppoe_filter', 1 ], [ 'power_control', 1 ]
	] ],
	'24': [ 'Ethernet PM history data', pm(counters([
		'fcs_errors', 'excessive_collisions', 'late_collisions',
		'frames_too_long', 'rx_buffer_overflows', 'tx_buffer_overflows',
		'single_collisions', 'multiple_collisions', 'sqe_test',
		'deferred_tx', 'tx_mac_errors', 'carrier_sense_errors',
		'alignment_errors', 'rx_mac_errors'
	], 4)) ],
	'45': [ 'MAC bridge service profile', [
		[ 'spanning_tree', 1, 'c' ], [ 'learning', 1, 'c' ],
		[ 'port_bridging', 1, 'c' ], [ 'priority', 2, 'c' ],
		[ 'max_age', 2, 'c' ], [ 'hello_time', 2, 'c' ],
		[ 'forward_delay', 2, 'c' ], [ 'unknown_mac_discard', 1, 'c' ],
		[ 'mac_learning_depth', 1, 'c' ], [ 'ageing_time', 4, 'c' ]
	] ],
	'46': [ 'MAC bridge configuration data', [
		[ 'bridge_mac', 6, '', 'mac' ], [ 'priority', 2 ],
		[ 'designated_root', 8 ], [ 'root_path_cost', 4 ],
		[ 'bridge_ports', 1 ], [ 'root_port', 2 ], [ 'hello_time', 2 ],
		[ 'forward_delay', 2 ]
	] ],
	'47': [ 'MAC bridge port configuration data', [
		[ 'bridge', 2, 'c', 'hex' ], [ 'port_number', 1, 'c' ],
		[ 'tp_type', 1, 'c', tp_types ], [ 'tp', 2, 'c', 'hex' ],
		[ 'priority', 2, 'c' ], [ 'path_cost', 2, 'c' ],
		[ 'spanning_tree', 1, 'c' ], [ 'encapsulation', 1, 'c' ],
		[ 'lan_fcs', 1, 'c' ], [ 'mac', 6, '', 'mac' ],
		[ 'outbound_td', 2, '', 'hex' ], [ 'inbound_td', 2, '', 'hex' ],
		[ 'mac_learning_depth', 1, 'c' ], [ 'lasp', 2, '', 'hex' ]
	] ],
	'48': [ 'MAC bridge port designation data', [
		[ 'designated_root_cost_port', 24 ], [ 'port_state', 1 ]
	] ],
	'49': [ 'MAC bridge port filter table data', [ [ 'mac_filter_table', 8, 't' ] ] ],
	'50': [ 'MAC bridge port bridge table data', [ [ 'bridge_table', 8, 't' ] ] ],
	'51': [ 'MAC bridge PM history data', pm([ [ 'learning_discards', 4 ] ]) ],
	'52': [ 'MAC bridge port PM history data', pm(counters([
		'forwarded', 'delay_exceeded_discards', 'mtu_exceeded_discards',
		'received', 'received_discarded'
	], 4)) ],
	'78': [ 'VLAN tagging operation configuration data', [
		[ 'us_mode', 1, 'c' ], [ 'us_tci', 2, 'c', 'hex' ], [ 'ds_mode', 1, 'c' ],
		[ 'association_type', 1, 'c' ], [ 'associated_me', 2, 'c', 'hex' ]
	] ],
	'79': [ 'MAC bridge port filter preassign table', counters([
		'ipv4_mcast', 'ipv6_mcast', 'ipv4_bcast', 'rarp', 'ipx', 'netbeui',
		'appletalk', 'bpdu', 'arp', 'pppoe_bcast'
	], 1) ],
	'84': [ 'VLAN tagging filter data', [
		[ 'filter_list', 24, 'c' ], [ 'forward_operation', 1, 'c', 'hex' ],
		[ 'entries', 1, 'c' ]
	] ],
	'89': [ 'Ethernet PM history data 2', pm([ [ 'pppoe_filtered', 4 ] ]) ],
	'130': [ '802.1p mapper service profile', [
		[ 'tp', 2, 'c', 'hex' ],
		...map([ 0, 1, 2, 3, 4, 5, 6, 7 ], (p) => [ `pbit${p}_iwtp`, 2, 'c', 'hex' ]),
		[ 'unmarked_frame_option', 1, 'c' ], [ 'dscp_to_pbit', 24 ],
		[ 'default_pbit', 1, 'c' ], [ 'tp_type', 1, 'c' ]
	] ],
	'131': [ 'OLT-G', [
		[ 'vendor_id', 4, '', 'str' ], [ 'equipment_id', 20, '', 'str' ],
		[ 'version', 14, '', 'str' ], [ 'time_of_day', 14 ]
	] ],
	'133': [ 'ONU power shedding', counters([
		'restore_power_interval', 'data_interval', 'voice_interval',
		'video_overlay_interval', 'video_return_interval', 'dsl_interval',
		'atm_interval', 'ces_interval', 'frame_interval', 'sdh_interval',
		'shedding_status'
	], 2) ],
	'134': [ 'IP host config data', [
		[ 'ip_options', 1, '', 'hex' ], [ 'mac', 6, '', 'mac' ],
		[ 'onu_identifier', 25, '', 'str' ], [ 'ip', 4, '', 'ip' ],
		[ 'mask', 4, '', 'ip' ], [ 'gateway', 4, '', 'ip' ],
		[ 'primary_dns', 4, '', 'ip' ], [ 'secondary_dns', 4, '', 'ip' ],
		[ 'current_ip', 4, '', 'ip' ], [ 'current_mask', 4, '', 'ip' ],
		[ 'current_gateway', 4, '', 'ip' ], [ 'current_primary_dns', 4, '', 'ip' ],
		[ 'current_secondary_dns', 4, '', 'ip' ], [ 'domain_name', 25, '', 'str' ],
		[ 'host_name', 25, '', 'str' ], [ 'relay_agent_options', 2 ]
	] ],
	'136': [ 'TCP/UDP config data', [
		[ 'port', 2, 'c' ], [ 'protocol', 1, 'c' ], [ 'tos', 1, 'c' ],
		[ 'ip_host', 2, 'c', 'hex' ]
	] ],
	'137': [ 'Network address', [
		[ 'security', 2, 'c', 'hex' ], [ 'address', 2, 'c', 'hex' ]
	] ],
	'148': [ 'Authentication security method', [
		[ 'validation_scheme', 1 ], [ 'username1', 25, '', 'secret' ],
		[ 'password', 25, '', 'secret' ], [ 'realm', 25, '', 'str' ],
		[ 'username2', 25, '', 'secret' ]
	] ],
	'157': [ 'Large string', [
		[ 'parts', 1 ],
		...map([ 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 ],
		       (n) => [ `part${n}`, 25, '', 'str' ])
	] ],
	'158': [ 'ONU remote debug', [
		[ 'command_format', 1 ], [ 'command', 25, '', 'str' ],
		[ 'reply_table', 25, 't' ]
	] ],
	'171': [ 'Extended VLAN tagging operation configuration data', [
		[ 'association_type', 1, 'c', assoc_types ], [ 'max_table_size', 2 ],
		[ 'input_tpid', 2, '', 'hex' ], [ 'output_tpid', 2, '', 'hex' ],
		[ 'downstream_mode', 1 ], [ 'rule', 16, 't' ],
		[ 'associated_me', 2, 'c', 'hex' ], [ 'dscp_to_pbit', 24 ]
	] ],
	'256': [ 'ONU-G', [
		[ 'vendor_id', 4, '', 'str' ], [ 'version', 14, '', 'str' ],
		[ 'serial', 8, '', 'sn' ], [ 'traffic_management', 1 ],
		[ 'deprecated', 1 ], [ 'battery_backup', 1 ],
		[ 'admin_state', 1, '', admin ], [ 'oper_state', 1, '', oper ],
		[ 'survival_time', 1 ], [ 'logical_onu_id', 24, '', 'secret' ],
		[ 'logical_password', 12, '', 'secret' ], [ 'credentials_status', 1 ],
		[ 'extended_tc_options', 2, '', 'hex' ]
	] ],
	'257': [ 'ONU2-G', [
		[ 'equipment_id', 20, '', 'str' ], [ 'omcc_version', 1, '', 'hex' ],
		[ 'vendor_product_code', 2 ], [ 'security_capability', 1 ],
		[ 'security_mode', 1 ], [ 'priority_queues', 2 ],
		[ 'traffic_schedulers', 1 ], [ 'deprecated', 1 ], [ 'gem_ports', 2 ],
		[ 'sys_up_time', 4 ], [ 'connectivity_capability', 2, '', 'hex' ],
		[ 'connectivity_mode', 1 ], [ 'qos_flexibility', 2, '', 'hex' ],
		[ 'pq_scale_factor', 2 ]
	] ],
	'262': [ 'T-CONT', [
		[ 'alloc_id', 2 ], [ 'deprecated', 1 ], [ 'policy', 1, '', policies ]
	] ],
	'263': [ 'ANI-G', [
		[ 'sr_indication', 1 ], [ 'tconts', 2 ], [ 'gem_block_length', 2 ],
		[ 'piggyback_dba', 1 ], [ 'deprecated', 1 ], [ 'sf_threshold', 1 ],
		[ 'sd_threshold', 1 ], [ 'arc', 1 ], [ 'arc_interval', 1 ],
		[ 'rx_level', 2, '', 'hex' ], [ 'lower_rx_threshold', 1 ],
		[ 'upper_rx_threshold', 1 ], [ 'response_time', 2 ],
		[ 'tx_level', 2, '', 'hex' ], [ 'lower_tx_threshold', 1 ],
		[ 'upper_tx_threshold', 1 ]
	] ],
	'264': [ 'UNI-G', [
		[ 'deprecated', 2 ], [ 'admin_state', 1, '', admin ],
		[ 'management_capability', 1 ], [ 'non_omci_management', 2, '', 'hex' ],
		[ 'relay_agent_options', 2, '', 'hex' ]
	] ],
	'266': [ 'GEM interworking termination point', [
		[ 'gem_ctp', 2, 'c', 'hex' ], [ 'interworking', 1, 'c', iw_options ],
		[ 'service_profile', 2, 'c', 'hex' ], [ 'interworking_tp', 2, 'c', 'hex' ],
		[ 'pptp_counter', 1 ], [ 'oper_state', 1, '', oper ],
		[ 'gal_profile', 2, 'c', 'hex' ], [ 'gal_loopback', 1 ]
	] ],
	'268': [ 'GEM port network CTP', [
		[ 'port_id', 2, 'c' ], [ 'tcont', 2, 'c', 'hex' ],
		[ 'direction', 1, 'c', directions ], [ 'us_queue', 2, 'c', 'hex' ],
		[ 'us_td', 2, 'c', 'hex' ], [ 'uni_counter', 1 ],
		[ 'ds_queue', 2, 'c', 'hex' ], [ 'encryption', 1 ],
		[ 'ds_td', 2, 'c', 'hex' ], [ 'key_ring', 1, 'c' ]
	] ],
	'272': [ 'GAL Ethernet profile', [ [ 'max_gem_payload', 2, 'c' ] ] ],
	'273': [ 'Threshold data 1', counters([ 't1', 't2', 't3', 't4', 't5', 't6', 't7' ], 4) ],
	'274': [ 'Threshold data 2', counters([ 't8', 't9', 't10', 't11', 't12', 't13', 't14' ], 4) ],
	'277': [ 'Priority queue', [
		[ 'queue_configuration', 1 ], [ 'max_size', 2 ], [ 'allocated_size', 2 ],
		[ 'discard_reset_interval', 2 ], [ 'discard_threshold', 2 ],
		[ 'related_port', 4, '', 'hex' ], [ 'scheduler', 2, '', 'hex' ],
		[ 'weight', 1 ], [ 'back_pressure', 2 ], [ 'back_pressure_time', 4 ],
		[ 'back_pressure_occur', 2 ], [ 'back_pressure_clear', 2 ],
		[ 'drop_thresholds', 8, '', 'hex' ], [ 'drop_max_p', 2 ],
		[ 'drop_w_q', 1 ], [ 'colour_marking', 1 ]
	] ],
	'278': [ 'Traffic scheduler', [
		[ 'tcont', 2, '', 'hex' ], [ 'parent', 2, '', 'hex' ],
		[ 'policy', 1, '', policies ], [ 'priority_weight', 1 ]
	] ],
	'280': [ 'Traffic descriptor', [
		[ 'cir', 4, 'c' ], [ 'pir', 4, 'c' ], [ 'cbs', 4, 'c' ], [ 'pbs', 4, 'c' ],
		[ 'colour_mode', 1, 'c' ], [ 'ingress_colour', 1, 'c' ],
		[ 'egress_colour', 1, 'c' ], [ 'meter_type', 1, 'c' ]
	] ],
	'281': [ 'Multicast GEM interworking termination point', [
		[ 'gem_ctp', 2, 'c', 'hex' ], [ 'interworking', 1, 'c', iw_options ],
		[ 'service_profile', 2, 'c', 'hex' ], [ 'not_used', 2, 'c' ],
		[ 'pptp_counter', 1 ], [ 'oper_state', 1, '', oper ],
		[ 'gal_profile', 2, 'c', 'hex' ], [ 'not_used2', 1, 'c' ],
		[ 'ipv4_table', 12, 't' ], [ 'ipv6_table', 24, 't' ]
	] ],
	'287': [ 'OMCI', [ [ 'me_types', 2, 't' ], [ 'message_types', 1, 't' ] ] ],
	'296': [ 'Ethernet PM history data 3', pm(counters([
		'drop_events', 'octets', 'packets', 'broadcast', 'multicast',
		'undersize', 'fragments', 'jabbers', 'p64', 'p65_127', 'p128_255',
		'p256_511', 'p512_1023', 'p1024_1518'
	], 4)) ],
	'309': [ 'Multicast operations profile', [
		[ 'igmp_version', 1, 'c' ], [ 'igmp_function', 1, 'c' ],
		[ 'immediate_leave', 1, 'c' ], [ 'us_igmp_tci', 2, 'c', 'hex' ],
		[ 'us_igmp_tag_control', 1, 'c' ], [ 'us_igmp_rate', 4, 'c' ],
		[ 'dynamic_acl', 24, 't' ], [ 'static_acl', 24, 't' ],
		[ 'lost_groups', 10, 't' ], [ 'robustness', 1, 'c' ],
		[ 'querier_ip', 4, 'c', 'ip' ], [ 'query_interval', 4, 'c' ],
		[ 'query_max_response', 4, 'c' ], [ 'last_member_query', 4 ],
		[ 'unauthorized_join', 1 ], [ 'ds_igmp_tci', 3, 'c', 'hex' ]
	] ],
	'310': [ 'Multicast subscriber config info', [
		[ 'me_type', 1, 'c' ], [ 'operations_profile', 2, 'c', 'hex' ],
		[ 'max_groups', 2, 'c' ], [ 'max_bandwidth', 4, 'c' ],
		[ 'bandwidth_enforcement', 1, 'c' ], [ 'service_packages', 20, 't' ],
		[ 'preview_groups', 22, 't' ]
	] ],
	'311': [ 'Multicast subscriber monitor', [
		[ 'me_type', 1, 'c' ], [ 'current_bandwidth', 4 ], [ 'joins', 4 ],
		[ 'bandwidth_exceeded', 4 ], [ 'ipv4_groups', 24, 't' ],
		[ 'ipv6_groups', 58, 't' ]
	] ],
	'312': [ 'FEC PM history data', pm([
		[ 'corrected_bytes', 4 ], [ 'corrected_codewords', 4 ],
		[ 'uncorrectable_codewords', 4 ], [ 'total_codewords', 4 ],
		[ 'fec_seconds', 2 ]
	]) ],
	'321': [ 'Ethernet frame PM history data downstream', pm(eth_frame_counters) ],
	'322': [ 'Ethernet frame PM history data upstream', pm(eth_frame_counters) ],
	'329': [ 'Virtual Ethernet interface point', [
		[ 'admin_state', 1, '', admin ], [ 'oper_state', 1, '', oper ],
		[ 'interdomain_name', 25, '', 'str' ], [ 'tcp_udp', 2, '', 'hex' ],
		[ 'iana_port', 2 ]
	] ],
	'334': [ 'Ethernet frame extended PM', [
		[ 'interval_end_time', 1 ], [ 'control_block', 16, 'c', 'hex' ],
		...eth_frame_counters
	] ],
	'340': [ 'BBF TR-069 management server', [
		[ 'admin_state', 1, '', admin ], [ 'acs_address', 2, '', 'hex' ],
		[ 'associated_tag', 2, '', 'hex' ]
	] ],
	'341': [ 'GEM port network CTP PM history data', pm([
		[ 'tx_frames', 4 ], [ 'rx_frames', 4 ], [ 'rx_bytes', 8 ],
		[ 'tx_bytes', 8 ], [ 'key_errors', 4 ]
	]) ],
	'425': [ 'Ethernet frame extended PM 64-bit', [
		[ 'interval_end_time', 1 ], [ 'control_block', 16, 'c', 'hex' ],
		...map(eth_frame_counters, (a) => [ a[0], 8 ])
	] ],
	'135': [ 'IP host performance monitoring history data', pm([
		[ 'icmp_errors', 4 ], [ 'dns_errors', 4 ], [ 'dhcp_timeouts', 2 ],
		[ 'ip_address_conflicts', 2 ], [ 'out_of_memory', 2 ],
		[ 'internal_errors', 2 ]
	]) ],
	'290': [ 'Dot1X port extension package', [
		[ 'dot1x_enable', 1 ], [ 'action_register', 1 ],
		[ 'authenticator_pae_state', 1 ], [ 'backend_authentication_state', 1 ],
		[ 'admin_controlled_directions', 1 ],
		[ 'operational_controlled_directions', 1 ],
		[ 'authenticator_controlled_port_status', 1 ], [ 'quiet_period', 2 ],
		[ 'server_timeout_period', 2 ], [ 'reauthentication_period', 2 ],
		[ 'reauthentication_enabled', 1 ], [ 'key_transmission_enabled', 1 ]
	] ],
	'291': [ 'Dot1X configuration profile', [
		[ 'circuit_id_prefix', 2, '', 'hex' ], [ 'fallback_policy', 1 ],
		[ 'auth_server_1', 2 ], [ 'shared_secret_1', 25, '', 'secret' ],
		[ 'auth_server_2', 2 ], [ 'shared_secret_2', 25, '', 'secret' ],
		[ 'auth_server_3', 2 ], [ 'shared_secret_3', 25, '', 'secret' ],
		[ 'olt_proxy_address', 4, '', 'ip' ], [ 'calling_station_id_format', 2 ]
	] ],
	'292': [ 'Dot1X performance monitoring history data', pm([
		[ 'eapol_frames_received', 4 ], [ 'eapol_frames_transmitted', 4 ],
		[ 'eapol_start_frames_received', 4 ],
		[ 'eapol_logoff_frames_received', 4 ],
		[ 'invalid_eapol_frames_received', 4 ],
		[ 'eap_response_id_frames_received', 4 ],
		[ 'eap_response_frames_received', 4 ],
		[ 'eap_initial_request_frames_transmitted', 4 ],
		[ 'eap_request_frames_transmitted', 4 ],
		[ 'eap_length_error_frames_received', 4 ],
		[ 'eap_success_frames_generated', 4 ],
		[ 'eap_failure_frames_generated', 4 ]
	]) ],
	'293': [ 'Radius performance monitoring history data', pm([
		[ 'access_request_packets_transmitted', 4 ],
		[ 'access_request_retransmissions', 4 ],
		[ 'access_challenge_packets_received', 4 ],
		[ 'access_accept_packets_received', 4 ],
		[ 'access_reject_packets_received', 4 ],
		[ 'invalid_radius_packets_received', 4 ]
	]) ],
	'299': [ 'Dot1ag maintenance domain', [
		[ 'md_level', 1, 'c' ], [ 'md_name_format', 1, 'c' ],
		[ 'md_name_1', 25, '', 'str' ], [ 'md_name_2', 25, '', 'str' ],
		[ 'mhf_creation', 1, 'c' ], [ 'sender_id_permission', 1, 'c' ]
	] ],
	'300': [ 'Dot1ag maintenance association', [
		[ 'md_pointer', 2, 'c', 'hex' ], [ 'short_ma_name_format', 1, 'c' ],
		[ 'short_ma_name_1', 25, '', 'str' ],
		[ 'short_ma_name_2', 25, '', 'str' ], [ 'ccm_interval', 1, 'c' ],
		[ 'associated_vlans', 24, '', 'hex' ], [ 'mhf_creation', 1, 'c' ]
	] ],
	'301': [ 'Dot1ag default MD level', [
		[ 'layer_2_type', 1 ], [ 'catchall_level', 1 ],
		[ 'catchall_mhf_creation', 1 ], [ 'catchall_sender_id_permission', 1 ],
		[ 'default_md_level_table', 29, 't', 'hex' ]
	] ],
	'302': [ 'Dot1ag MEP', [
		[ 'layer_2_entity_pointer', 2, 'c', 'hex' ], [ 'layer_2_type', 1, 'c' ],
		[ 'ma_pointer', 2, 'c', 'hex' ], [ 'mep_id', 2, 'c' ],
		[ 'mep_control', 1, 'c' ], [ 'primary_vlan', 2, 'c' ],
		[ 'administrative_state', 1, 'c' ], [ 'ccm_and_ltm_priority', 1, 'c' ],
		[ 'egress_identifier', 8, 'c', 'hex' ],
		[ 'peer_mep_ids', 24, '', 'hex' ], [ 'eth_ais_control', 1, 'c' ],
		[ 'fault_alarm_threshold', 1, 'c' ],
		[ 'alarm_declaration_soak_time', 2 ], [ 'alarm_clear_soak_time', 2 ]
	] ],
	'305': [ 'Dot1ag CFM stack', [
		[ 'layer_2_type', 1 ], [ 'mp_status_table', 18, 't', 'hex' ],
		[ 'configuration_error_list_table', 5, 't', 'hex' ]
	] ],
	'306': [ 'Dot1ag chassis - management info', [
		[ 'chassis_id_length', 1 ], [ 'chassis_id_subtype', 1 ],
		[ 'chassis_id_part_1', 25, '', 'str' ],
		[ 'chassis_id_part_2', 25, '', 'str' ],
		[ 'management_address_domain_length', 1 ],
		[ 'management_address_domain_1', 25, '', 'str' ],
		[ 'management_address_domain_2', 25, '', 'str' ],
		[ 'management_address_length', 1 ],
		[ 'management_address_1', 25, '', 'str' ],
		[ 'management_address_2', 25, '', 'str' ]
	] ],
	'307': [ 'Octet string', [
		[ 'length', 2 ],
		...map([ 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 ],
		       (n) => [ `part${n}`, 25, '', 'str' ])
	] ],
	'308': [ 'General purpose buffer', [
		[ 'maximum_size', 4, 'c' ], [ 'buffer_table', 1, 't' ]
	] ],
	'332': [ 'Enhanced security control', [
		[ 'olt_crypto_capabilities', 16, '', 'hex' ],
		[ 'olt_random_challenge_table', 17, 't', 'secret' ],
		[ 'olt_challenge_status', 1 ], [ 'onu_selected_crypto_capabilities', 1 ],
		[ 'onu_random_challenge_table', 16, 't', 'secret' ],
		[ 'onu_authentication_result_table', 16, 't', 'secret' ],
		[ 'olt_authentication_result_table', 17, 't', 'secret' ],
		[ 'olt_result_status', 1 ], [ 'onu_authentication_status', 1 ],
		[ 'master_session_key_name', 16, '', 'secret' ],
		[ 'broadcast_key_table', 18, 't', 'secret' ], [ 'effective_key_length', 2 ]
	] ],
	'335': [ 'Simple network management protocol (SNMP) configuration data', [
		[ 'snmp_version', 2, 'c' ], [ 'snmp_agent_address', 2, 'c' ],
		[ 'snmp_server_address', 4, 'c', 'ip' ], [ 'snmp_server_port', 2, 'c' ],
		[ 'security_name_pointer', 2, 'c', 'hex' ],
		[ 'community_for_read', 2, 'c', 'hex' ],
		[ 'community_for_write', 2, 'c', 'hex' ],
		[ 'sys_name_pointer', 2, 'c', 'hex' ]
	] ],
	'342': [ 'TCP/UDP performance monitoring history data', pm([
		[ 'socket_failed', 2 ], [ 'listen_failed', 2 ], [ 'bind_failed', 2 ],
		[ 'accept_failed', 2 ], [ 'select_failed', 2 ]
	]) ],
	'343': [ 'Energy consumption performance monitoring history data', pm([
		[ 'doze_time', 4 ], [ 'cyclic_sleep_time', 4 ],
		[ 'watchful_sleep_time', 4 ]
	]) ],
	'347': [ 'IPv6 host config data', [
		[ 'ip_options', 1 ], [ 'mac_address', 6, '', 'mac' ],
		[ 'onu_identifier', 25, '', 'str' ],
		[ 'ipv6_link_local_address', 16, '', 'hex' ],
		[ 'ipv6_address', 16, '', 'hex' ], [ 'default_router', 16, '', 'hex' ],
		[ 'primary_dns', 16, '', 'hex' ], [ 'secondary_dns', 16, '', 'hex' ],
		[ 'current_address_table', 24, 't' ],
		[ 'current_default_router_table', 16, 't' ],
		[ 'current_dns_table', 16, 't' ], [ 'duid', 25, '', 'hex' ],
		[ 'on_link_prefix', 17, '', 'hex' ],
		[ 'current_on_link_prefix_table', 26, 't' ],
		[ 'relay_agent_options', 2 ]
	] ],
	'348': [ 'MAC bridge port ICMPv6 process pre-assign table', [
		[ 'icmpv6_error_messages', 1 ], [ 'icmpv6_informational_messages', 1 ],
		[ 'router_solicitation', 1 ], [ 'router_advertisement', 1 ],
		[ 'neighbour_solicitation', 1 ], [ 'neighbour_advertisement', 1 ],
		[ 'redirect', 1 ], [ 'multicast_listener_query', 1 ],
		[ 'unknown_icmpv6', 1 ]
	] ],
	'426': [ 'Threshold data 64-bit', counters([
		't1', 't2', 't3', 't4', 't5', 't6', 't7', 't8', 't9', 't10', 't11', 't12', 't13', 't14'
	], 8) ],
	'440': [ 'Time Status Message', [
		[ 'domain_number', 1 ], [ 'flag_field', 1 ],
		[ 'current_utc_offset', 2 ], [ 'priority_1', 1 ], [ 'clock_class', 1 ],
		[ 'accuracy', 1 ], [ 'offset_scaled_log_variance', 2 ],
		[ 'priority_2', 1 ], [ 'grandmaster_id', 8, '', 'hex' ],
		[ 'steps_removed', 2 ], [ 'time_source', 1 ]
	] ],
	'441': [ 'ONU3-G', [
		[ 'flash_memory_performance_value', 1 ], [ 'latest_restart_reason', 1 ],
		[ 'total_number_of_status_snapshots', 2 ],
		[ 'number_of_valid_status_snapshots', 2 ],
		[ 'next_status_snapshot_index', 2 ],
		[ 'status_snapshot_record_table', 1, 't' ], [ 'snap_action', 1 ],
		[ 'most_recent_status_snapshot', 1, 't' ], [ 'reset_action', 1 ],
		[ 'enhanced_mode', 1 ]
	] ],
	'456': [ 'ONU manufacturing data', [
		[ 'manufacturer_name', 25, '', 'str' ],
		[ 'serial_number_1', 25, '', 'str' ],
		[ 'serial_number_2', 25, '', 'str' ], [ 'model_name', 25, '', 'str' ],
		[ 'manufacturing_date', 25, '', 'str' ],
		[ 'hardware_revision', 25, '', 'str' ],
		[ 'firmware_revision', 25, '', 'str' ]
	] ],
	'457': [ 'ONU time configuration', [
		[ 'current_local_onu_time', 7 ], [ 'time_qualification_block', 2 ]
	] ],
	'458': [ 'IP host performance monitoring history data part 2', pm([
		[ 'dhcp_attempts', 4 ], [ 'dhcp_acks_received', 4 ],
		[ 'dhcp_nacks', 4 ], [ 'dhcp_response_errors', 2 ],
		[ 'dhcp_responses_incomplete', 2 ]
	]) ],
	'460': [ 'ONU4-G', [
		[ 'sustained_downstream_mac_client_rate', 2 ],
		[ 'downstream_rab_size', 2 ],
		[ 'sustained_upstream_mac_client_rate', 2 ], [ 'upstream_rab_size', 2 ]
	] ],
	'83': [ 'Physical path termination point LCT UNI', [ [ 'administrative_state', 1, '', admin ] ] ],
	'160': [ 'Equipment extension package', [
		[ 'environmental_sense', 2, '', 'hex' ],
		[ 'contact_closure_output', 2, '', 'hex' ]
	] ],
	'297': [ 'Port-mapping package', [
		[ 'max_ports', 1 ],
		...map([ 1, 2, 3, 4, 5, 6, 7, 8 ], (n) => [ `port_list_${n}`, 16, '', 'hex' ])
	] ],
	'303': [ 'Dot1ag MEP status', [
		[ 'mep_mac_address', 6, '', 'mac' ],
		[ 'fault_notification_generator_state', 1 ],
		[ 'highest_priority_defect_observed', 1 ],
		[ 'current_defects', 1, '', 'hex' ],
		[ 'last_received_errored_ccm_table', 1, 't', 'hex' ],
		[ 'last_received_xcon_ccm_table', 1, 't', 'hex' ],
		[ 'out_of_sequence_ccms', 4 ], [ 'ccms_transmitted', 4 ],
		[ 'unexpected_ltrs', 4 ], [ 'lbrs_transmitted', 4 ],
		[ 'next_loopback_transaction_id', 4 ],
		[ 'next_link_trace_transaction_id', 4 ]
	] ],
	'349': [ 'Power over Ethernet (PoE) control', [
		[ 'poe_capabilities', 2, '', 'hex' ], [ 'power_pair_pinout_control', 1 ],
		[ 'operational_state', 1, '', oper ], [ 'power_detection_status', 1 ],
		[ 'power_classification_status', 1 ], [ 'power_priority', 1 ],
		[ 'invalid_signature_counter', 2 ], [ 'power_denied_counter', 2 ],
		[ 'overload_counter', 2 ], [ 'short_counter', 2 ],
		[ 'mps_absent_counter', 2 ], [ 'pse_class_control', 1 ]
	] ],
	'304': [ 'Dot1ag MEP CCM database', [
		...map([ 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12 ],
		       (n) => [ `rmep_${n}_table`, 17, 't', 'hex' ])
	] ],

	'53': [ 'Physical path termination point POTS UNI', [
		[ 'administrative_state', 1, '', admin ],
		[ 'interworking_tp_pointer', 2, '', 'hex' ],
		[ 'arc', 1 ],
		[ 'arc_interval', 1 ],
		[ 'impedance', 1 ],
		[ 'transmission_path', 1 ],
		[ 'rx_gain', 1 ],
		[ 'tx_gain', 1 ],
		[ 'operational_state', 1, '', oper ],
		[ 'hook_state', 1, '', { '0': 'on hook', '1': 'off hook' } ],
		[ 'pots_holdover_time', 2 ],
		[ 'nominal_feed_voltage', 1 ],
		[ 'loss_of_softswitch', 1 ]
	] ],
	'58': [ 'Voice service profile', [
		[ 'announcement_type', 1, 'c' ],
		[ 'jitter_target', 2, 'c' ],
		[ 'jitter_buffer_max', 2, 'c' ],
		[ 'echo_cancel_ind', 1, 'c' ],
		[ 'pstn_protocol_variant', 2, 'c' ],
		[ 'dtmf_digit_levels', 2, 'c' ],
		[ 'dtmf_digit_duration', 2, 'c' ],
		[ 'hook_flash_minimum_time', 2, 'c' ],
		[ 'hook_flash_maximum_time', 2, 'c' ],
		[ 'tone_pattern_table', 20, 't' ],
		[ 'tone_event_table', 7, 't' ],
		[ 'ringing_pattern_table', 5, 't' ],
		[ 'ringing_event_table', 7, 't' ],
		[ 'network_specific_extensions_pointer', 2, 'c', 'hex' ]
	] ],
	'138': [ 'VoIP config data', [
		[ 'available_signalling_protocols', 1 ],
		[ 'signalling_protocol_used', 1, '', { '0': 'none', '1': 'SIP', '2': 'H.248', '3': 'MGCP', '255': 'not used' } ],
		[ 'available_voip_configuration_methods', 4 ],
		[ 'voip_configuration_method_used', 1 ],
		[ 'voip_configuration_address_pointer', 2, '', 'hex' ],
		[ 'voip_configuration_state', 1, '', { '0': 'inactive', '1': 'active', '2': 'initializing', '3': 'fault' } ],
		[ 'retrieve_profile', 1 ],
		[ 'profile_version', 25, '', 'str' ]
	] ],
	'139': [ 'VoIP voice CTP', [
		[ 'user_protocol_pointer', 2, 'c', 'hex' ],
		[ 'pptp_pointer', 2, 'c', 'hex' ],
		[ 'voip_media_profile_pointer', 2, 'c', 'hex' ],
		[ 'signalling_code', 1, 'c' ]
	] ],
	'140': [ 'Call control performance monitoring history data', pm([
		[ 'call_setup_failures', 4 ],
		[ 'call_setup_timer', 4 ],
		[ 'call_terminate_failures', 4 ],
		[ 'analog_port_releases', 4 ],
		[ 'analog_port_off_hook_timer', 4 ]
	]) ],
	'141': [ 'VoIP line status', [
		[ 'voip_codec_used', 2 ],
		[ 'voip_voice_server_status', 1, '', voice_server_status ],
		[ 'voip_port_session_type', 1 ],
		[ 'voip_call_1_packet_period', 2 ],
		[ 'voip_call_2_packet_period', 2 ],
		[ 'voip_call_1_dest_addr', 25, '', 'str' ],
		[ 'voip_call_2_dest_addr', 25, '', 'str' ],
		[ 'voip_line_state', 1, '', voip_line_state ],
		[ 'emergency_call_status', 1 ]
	] ],
	'142': [ 'VoIP media profile', [
		[ 'fax_mode', 1, 'c' ],
		[ 'voice_service_profile_pointer', 2, 'c', 'hex' ],
		[ 'codec_selection_1st_order', 1, 'c' ],
		[ 'packet_period_selection_1st_order', 1, 'c' ],
		[ 'silence_suppression_1st_order', 1, 'c' ],
		[ 'codec_selection_2nd_order', 1, 'c' ],
		[ 'packet_period_selection_2nd_order', 1, 'c' ],
		[ 'silence_suppression_2nd_order', 1, 'c' ],
		[ 'codec_selection_3rd_order', 1, 'c' ],
		[ 'packet_period_selection_3rd_order', 1, 'c' ],
		[ 'silence_suppression_3rd_order', 1, 'c' ],
		[ 'codec_selection_4th_order', 1, 'c' ],
		[ 'packet_period_selection_4th_order', 1, 'c' ],
		[ 'silence_suppression_4th_order', 1, 'c' ],
		[ 'oob_dtmf', 1, 'c' ],
		[ 'rtp_profile_pointer', 2, 'c', 'hex' ]
	] ],
	'143': [ 'RTP profile data', [
		[ 'local_port_min', 2, 'c' ],
		[ 'local_port_max', 2, 'c' ],
		[ 'dscp_mark', 1, 'c' ],
		[ 'piggyback_events', 1, 'c' ],
		[ 'tone_events', 1, 'c' ],
		[ 'dtmf_events', 1, 'c' ],
		[ 'cas_events', 1, 'c' ],
		[ 'ip_host_config_pointer', 2, '', 'hex' ]
	] ],
	'144': [ 'RTP performance monitoring history data', pm([
		[ 'rtp_errors', 4 ],
		[ 'packet_loss', 4 ],
		[ 'maximum_jitter', 4 ],
		[ 'maximum_time_between_rtcp_packets', 4 ],
		[ 'buffer_underflows', 4 ],
		[ 'buffer_overflows', 4 ]
	]) ],
	'145': [ 'Network dial plan table', [
		[ 'dial_plan_number', 2 ],
		[ 'dial_plan_table_max_size', 2, 'c' ],
		[ 'critical_dial_timeout', 2, 'c' ],
		[ 'partial_dial_timeout', 2, 'c' ],
		[ 'dial_plan_format', 1, 'c' ],
		[ 'dial_plan_table', 30, 't' ]
	] ],
	'146': [ 'VoIP application service profile', [
		[ 'cid_features', 1, 'c' ],
		[ 'call_waiting_features', 1, 'c' ],
		[ 'call_progress_or_transfer_features', 2, 'c' ],
		[ 'call_presentation_features', 2, 'c' ],
		[ 'direct_connect_feature', 1, 'c' ],
		[ 'direct_connect_uri_pointer', 2, 'c', 'hex' ],
		[ 'bridged_line_agent_uri_pointer', 2, 'c', 'hex' ],
		[ 'conference_factory_uri_pointer', 2, 'c', 'hex' ],
		[ 'dial_tone_feature_delay_warmline_timer', 2 ]
	] ],
	'147': [ 'VoIP feature access codes', [
		[ 'cancel_call_waiting', 5 ],
		[ 'call_hold', 5 ],
		[ 'call_park', 5 ],
		[ 'caller_id_activate', 5 ],
		[ 'caller_id_deactivate', 5 ],
		[ 'do_not_disturb_activation', 5 ],
		[ 'do_not_disturb_deactivation', 5 ],
		[ 'do_not_disturb_pin_change', 5 ],
		[ 'emergency_service_number', 5 ],
		[ 'intercom_service', 5 ],
		[ 'unattended_blind_call_transfer', 5 ],
		[ 'attended_call_transfer', 5 ]
	] ],
	'150': [ 'SIP agent config data', [
		[ 'proxy_server_address_pointer', 2, 'c', 'hex' ],
		[ 'outbound_proxy_address_pointer', 2, 'c', 'hex' ],
		[ 'primary_sip_dns', 4, 'c' ],
		[ 'secondary_sip_dns', 4, 'c' ],
		[ 'tcp_udp_pointer', 2, '', 'hex' ],
		[ 'sip_reg_exp_time', 4 ],
		[ 'sip_rereg_head_start_time', 4 ],
		[ 'host_part_uri', 2, 'c' ],
		[ 'sip_status', 1, '', sip_status ],
		[ 'sip_registrar', 2, 'c' ],
		[ 'softswitch', 4, 'c' ],
		[ 'sip_response_table', 5, 't' ],
		[ 'sip_option_transmit_control', 1, 'c' ],
		[ 'sip_uri_format', 1 ],
		[ 'redundant_sip_agent_pointer', 2, 'c', 'hex' ]
	] ],
	'151': [ 'SIP agent performance monitoring history data', pm([
		[ 'transactions', 4 ],
		[ 'rx_invite_reqs', 4 ],
		[ 'rx_invite_retrans', 4 ],
		[ 'rx_noninvite_reqs', 4 ],
		[ 'rx_noninvite_retrans', 4 ],
		[ 'rx_response', 4 ],
		[ 'rx_response_retransmissions', 4 ],
		[ 'tx_invite_reqs', 4 ],
		[ 'tx_invite_retrans', 4 ],
		[ 'tx_noninvite_reqs', 4 ],
		[ 'tx_noninvite_retrans', 4 ],
		[ 'tx_response', 4 ],
		[ 'tx_response_retransmissions', 4 ]
	]) ],
	'152': [ 'SIP call initiation performance monitoring history data', pm([
		[ 'failed_to_connect_counter', 4 ],
		[ 'failed_to_validate_counter', 4 ],
		[ 'timeout_counter', 4 ],
		[ 'failure_received_counter', 4 ],
		[ 'failed_to_authenticate_counter', 4 ]
	]) ],
	'153': [ 'SIP user data', [
		[ 'sip_agent_pointer', 2, 'c', 'hex' ],
		[ 'user_part_aor', 2, 'c' ],
		[ 'sip_display_name', 25, '', 'str' ],
		[ 'username_password', 2, 'c' ],
		[ 'voicemail_server_sip_uri', 2, 'c' ],
		[ 'voicemail_subscription_expiration_time', 4, 'c' ],
		[ 'network_dial_plan_pointer', 2, 'c', 'hex' ],
		[ 'application_services_profile_pointer', 2, 'c', 'hex' ],
		[ 'feature_code_pointer', 2, 'c', 'hex' ],
		[ 'pptp_pointer', 2, 'c', 'hex' ],
		[ 'release_timer', 1 ],
		[ 'roh_timer', 1 ]
	] ],
	'276': [ 'GAL Ethernet performance monitoring history data', pm([
		[ 'discarded_frames', 4 ]
	]) ],
	'298': [ 'Dot1 rate limiter', [
		[ 'parent_me_pointer', 2, 'c', 'hex' ],
		[ 'tp_type', 1, 'c' ],
		[ 'upstream_unicast_flood_rate_pointer', 2, 'c', 'hex' ],
		[ 'upstream_broadcast_rate_pointer', 2, 'c', 'hex' ],
		[ 'upstream_multicast_payload_rate_pointer', 2, 'c', 'hex' ]
	] ],
	'336': [ 'ONU dynamic power management control', [
		[ 'power_reduction_management_capability', 1 ],
		[ 'power_reduction_management_mode', 1 ],
		[ 'itransinit', 2 ],
		[ 'itxinit', 2 ],
		[ 'maximum_sleep_interval', 4 ],
		[ 'maximum_receiver_off_interval', 4 ],
		[ 'minimum_aware_interval', 4 ],
		[ 'minimum_active_held_interval', 2 ],
		[ 'maximum_sleep_interval_extension', 8 ],
		[ 'ethernet_passive_optical_network_capability_extension', 1 ],
		[ 'ethernet_passive_optical_network_setup_extension', 1 ],
		[ 'missing_consecutive_bursts_threshold', 4 ]
	] ],
	'13': [ 'Logical N x 64 kbit/s CTP', [
		[ 'physical_path_ptr', 2, 'c', 'hex' ], [ 'slot_list', 12, 'c', 'hex' ]
	] ],
	'21': [ 'CES service profile', [
		[ 'cdv_tolerance', 2, 'c' ], [ 'channel_associated_signalling', 1, 'c' ]
	] ],
	'68': [ 'IP router service profile', numbered([ 1, 1, 1, 1, 1 ]) ],
	'155': [ 'MGC config data', [
		[ 'primary_mgc_ptr', 2, 'c', 'hex' ], [ 'secondary_mgc_ptr', 2, 'c', 'hex' ],
		[ 'tcp_udp_ptr', 2, 'c', 'hex' ], [ 'version', 1, 'c' ],
		[ 'message_format', 1, 'c' ], [ 'max_retry_time', 2 ],
		[ 'max_retry_attempts', 2, 'c' ], [ 'service_change_delay', 2 ],
		[ 'termination_id_base', 25, '', 'str' ], [ 'softswitch', 4, 'c' ],
		[ 'message_id_ptr', 2, 'c', 'hex' ]
	] ],
	'156': [ 'MGC PM history data', [
		[ 'interval_end_time', 1 ], [ 'threshold_id', 2, 'c', 'hex' ],
		[ 'received_messages', 4 ], [ 'received_octets', 4 ],
		[ 'sent_messages', 4 ], [ 'sent_octets', 4 ],
		[ 'protocol_errors', 4 ], [ 'transport_losses', 4 ],
		[ 'last_event', 1 ], [ 'last_event_time', 4 ], [ 'last_reset_time', 4 ]
	] ],
	'159': [ 'Equipment protection profile', [
		[ 'protect_slot_1', 1, 'c' ], [ 'protect_slot_2', 1, 'c' ],
		[ 'working_slot_1', 1, 'c' ], [ 'working_slot_2', 1, 'c' ],
		[ 'working_slot_3', 1, 'c' ], [ 'working_slot_4', 1, 'c' ],
		[ 'working_slot_5', 1, 'c' ], [ 'working_slot_6', 1, 'c' ],
		[ 'working_slot_7', 1, 'c' ], [ 'working_slot_8', 1, 'c' ],
		[ 'protect_status_1', 1 ], [ 'protect_status_2', 1 ],
		[ 'revertive', 1, 'c' ], [ 'wait_to_restore', 1, 'c' ]
	] ],
	'163': [ 'MoCA Ethernet PM history data', [
		[ 'interval_end_time', 1 ], [ 'threshold_id', 2, 'c', 'hex' ],
		[ 'in_unicast', 4 ], [ 'in_discards', 4 ], [ 'in_errors', 4 ],
		[ 'in_unknown', 4 ], [ 'in_multicast', 4 ], [ 'in_broadcast', 4 ],
		[ 'in_octets', 4 ], [ 'out_unicast', 4 ], [ 'out_discards', 4 ],
		[ 'out_errors', 4 ], [ 'out_unknown', 4 ], [ 'out_multicast', 4 ],
		[ 'out_broadcast', 4 ], [ 'out_octets', 4 ]
	] ],
	'164': [ 'MoCA interface PM history data', [
		[ 'interval_end_time', 1 ], [ 'threshold_id', 2, 'c', 'hex' ],
		[ 'phy_tx_broadcast_rate', 4 ]
	] ],
	'267': [ 'GEM port PM history data', [
		[ 'interval_end_time', 1 ], [ 'threshold_id', 2, 'c', 'hex' ],
		[ 'lost_packets', 4 ], [ 'misinserted_packets', 4 ],
		[ 'received_packets', 5 ], [ 'received_blocks', 5 ],
		[ 'transmitted_blocks', 5 ], [ 'impaired_blocks', 4 ]
	] ],
	'282': [ 'Pseudowire termination point', [
		[ 'underlying_transport', 1, 'c' ], [ 'service_type', 1, 'c' ],
		[ 'signalling', 1, 'c' ], [ 'tdm_uni_ptr', 2, 'c', 'hex' ],
		[ 'north_side_ptr', 2, 'c', 'hex' ], [ 'far_end_ip_ptr', 2, 'c', 'hex' ],
		[ 'payload_size', 2, 'c' ], [ 'encapsulation_delay', 1, 'c' ],
		[ 'timing_mode', 1 ], [ 'transmit_circuit_id', 8, '', 'hex' ],
		[ 'expected_circuit_id', 8, '', 'hex' ], [ 'received_circuit_id', 8, '', 'hex' ],
		[ 'exception_policy', 2, '', 'hex' ], [ 'arc', 1 ], [ 'arc_interval', 1 ]
	] ],
	'283': [ 'RTP pseudowire parameters', [
		[ 'clock_reference', 2, 'c' ], [ 'timestamp_mode', 1, 'c' ],
		[ 'payload_type', 2, 'c', 'hex' ], [ 'ssrc', 8, 'c', 'hex' ],
		[ 'expected_payload_type', 2, 'c', 'hex' ], [ 'expected_ssrc', 8, 'c', 'hex' ]
	] ],
	'284': [ 'Pseudowire maintenance profile', [
		[ 'jitter_buffer_max', 2, 'c' ], [ 'jitter_buffer_desired', 2, 'c' ],
		[ 'fill_policy', 1, 'c' ], [ 'misconnected_declare', 1, 'c' ],
		[ 'misconnected_clear', 1, 'c' ], [ 'loss_declare', 1, 'c' ],
		[ 'loss_clear', 1, 'c' ], [ 'buffer_declare', 1, 'c' ],
		[ 'buffer_clear', 1, 'c' ], [ 'malformed_declare', 1, 'c' ],
		[ 'malformed_clear', 1, 'c' ], [ 'r_bit_transmit_set', 1, 'c' ],
		[ 'r_bit_transmit_clear', 1, 'c' ], [ 'r_bit_receive', 1, 'c' ],
		[ 'l_bit_receive', 1, 'c' ], [ 'ses_threshold', 2, 'c' ]
	] ],
	'285': [ 'Pseudowire PM history data', [
		[ 'interval_end_time', 1 ], [ 'threshold_id', 2, 'c', 'hex' ],
		[ 'received_packets', 4 ], [ 'transmitted_packets', 4 ],
		[ 'missing_packets', 4 ], [ 'misordered_usable', 4 ],
		[ 'misordered_dropped', 4 ], [ 'buffer_underruns_overruns', 4 ],
		[ 'malformed_packets', 4 ], [ 'stray_packets', 4 ],
		[ 'remote_packet_loss', 4 ], [ 'l_bit_packets_transmitted', 4 ],
		[ 'es', 4 ], [ 'ses', 4 ], [ 'uas', 4 ]
	] ],
	'286': [ 'Ethernet flow termination point', [
		[ 'destination_mac', 6, 'c', 'mac' ], [ 'source_mac', 6, '', 'mac' ],
		[ 'tag_policy', 1, 'c' ], [ 'tci', 2 ], [ 'loopback', 1 ]
	] ],
	/* Huawei */
	'350': [ 'Huawei ONU management', numbered([ 1, 1, 1, 1, 2, 4, 1, 4, 4, 2, 2, 1, 2, 4, 6, 1 ]) ],
	'351': [ 'Huawei ME 351 PM history data', numbered([ 1, 2, 4, 4, 4, 4, 4, 4, 8, 8, 8, 8, 1, 4, 8, 8 ]) ],
	'352': [ 'Huawei VLAN mapping', numbered([ 2, 2, 2, 1, 4, 4, 1 ]) ],
	'353': [ 'Huawei VoIP image', [
		[ 'version', 14, '', 'str' ], [ 'committed', 1 ],
		[ 'active', 1 ], [ 'valid', 1 ], [ 'crc32', 4, '', 'hex' ],
		[ 'attr_6', 4 ], [ 'attr_7', 25, '', 'hex' ]
	] ],
	'370': [ 'Huawei ME 370', numbered([ 1, 1, 8, 1, 1, 4, 1, 1, 0, 9 ]) ],
	'373': [ 'Huawei ME 373', numbered([ 1, 1, 1, 1, 1, 1, 1, 1, 2, 2, 2, 2, 1 ]) ],
	'375': [ 'Huawei Ethernet bundle', numbered([ 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2 ]) ],
	'377': [ 'Huawei product identification', [
		[ 'part_count', 1 ],
		[ 'part_1', 25, '', 'str' ],
		[ 'part_2', 25, '', 'str' ],
		[ 'part_3', 25, '', 'str' ],
		[ 'part_4', 25, '', 'str' ],
		[ 'part_5', 25, '', 'str' ],
		[ 'part_6', 25, '', 'str' ],
		[ 'part_7', 25, '', 'str' ],
		[ 'part_8', 25, '', 'str' ],
		[ 'part_9', 25, '', 'str' ],
		[ 'part_10', 25, '', 'str' ],
		[ 'part_11', 25, '', 'str' ],
		[ 'part_12', 25, '', 'str' ],
		[ 'part_13', 25, '', 'str' ],
		[ 'part_14', 25, '', 'str' ],
		[ 'part_15', 25, '', 'str' ]
	] ],
	'65398': [ 'Huawei extended ONT-G2', [
		...numbered([ 1, 1, 1, 1, 1, 1, 1, 2, 2, 2, 1, 1, 1 ]),
		[ 'vendor_info', 25, '', 'str' ], [ 'attr_15', 1 ], [ 'attr_16', 1 ]
	] ],
	'65408': [ 'CTC extended ONU-G', [ [ 'reset_default', 1 ] ] ],
	'65414': [ 'Huawei optical data', [
		[ 'attr_1', 1 ], [ 'attr_2', 1 ], [ 'attr_3', 1 ], [ 'attr_4', 1 ], [ 'attr_5', 1 ],
		[ 'transceiver_info', 16, '', 'str' ], [ 'attr_7', 2 ], [ 'attr_8', 2 ],
		[ 'attr_9', 4 ], [ 'attr_10', 4 ], [ 'attr_11', 2 ], [ 'attr_12', 2 ], [ 'attr_13', 8, '', 'hex' ]
	] ],
	'65415': [ 'Huawei extended WAN info', numbered([ 1, 1, 1 ]) ],
	'65417': [ 'Huawei extended PPP', [
		[ 'attr_1', 1 ], [ 'attr_2', 25, '', 'secret' ], [ 'attr_3', 25, '', 'secret' ],
		[ 'attr_4', 25, '', 'secret' ], [ 'attr_5', 25, '', 'secret' ],
		[ 'attr_6', 25, '', 'secret' ], [ 'attr_7', 25, '', 'secret' ], [ 'attr_8', 1 ]
	] ],
	'65423': [ 'Huawei extended ONT3 ability', [
		[ 'attr_1', 1 ], [ 'attr_2', 1 ], [ 'attr_3', 1 ], [ 'attr_4', 1 ],
		[ 'attr_5', 4, '', 'hex' ], [ 'attr_6', 8, '', 'hex' ], [ 'attr_7', 1 ],
		[ 'capability_str', 25, '', 'str' ], [ 'attr_9', 6, '', 'hex' ],
		[ 'attr_10', 4, '', 'hex' ], [ 'attr_11', 1 ], [ 'attr_12', 1 ],
		[ 'attr_13', 1 ], [ 'attr_14', 1 ], [ 'attr_15', 1 ], [ 'attr_16', 2 ]
	] ],
	'65425': [ 'Huawei extended CPU', numbered([ 1, 4, 4, 4, 4, 2, 1 ]) ],
	'65426': [ 'Huawei maintenance', numbered([ 2, 2 ]) ],
	'65427': [ 'Huawei ME 65427', numbered([ 2, 16 ]) ],
	'65430': [ 'Huawei extended type', numbered([ 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1 ]) ],
	'65431': [ 'Huawei extended OLT', [ [ 'flags', 4, '', 'hex' ] ] ],
	'65444': [ 'Huawei extended 802.11', [ [ 'config', 8, '', 'hex' ] ] ],
	'65447': [ 'Huawei extended MAC', [ [ 'mode', 1 ] ] ],
	'65450': [ 'Huawei extended 802.11 interface', numbered([ 1, 1, 1, 1, 1 ]) ],
	'65451': [ 'Huawei extended WAN config', numbered([ 1, 1, 2 ]) ],
	'65453': [ 'Huawei extended WAN data 3', [
		[ 'attr_1', 1, 'c' ], [ 'attr_2', 1, 'c' ], [ 'data', 12, 'c', 'hex' ]
	] ],
	'65452': [ 'Huawei ME 65452', numbered([ 2 ]) ],
	'65454': [ 'Huawei extended 802.11 management', [
		[ 'attr_1', 2 ], [ 'attr_2', 2 ], [ 'attr_3', 2 ], [ 'attr_4', 4 ],
		[ 'attr_5', 8, '', 'hex' ], [ 'attr_6', 6, '', 'hex' ], [ 'attr_7', 6, '', 'hex' ]
	] ],

	/* ZTE */
	'242': [ 'ZTE PPTP schedule pointer', [
		[ 'policy', 1, 'c', policies ], [ 'sched_ptr', 2, 'c', 'hex' ]
	] ],
	'243': [ 'ZTE UNI schedule configuration', [
		[ 'num_queues', 1, 'c' ], [ 'queue_map', 8, 'c', 'hex' ], [ 'queue_weight', 8, 'c', 'hex' ]
	] ],
	'247': [ 'ZTE extended ONU-G', [
		[ 'attr_1', 1 ], [ 'attr_2', 1 ], [ 'version', 14, '', 'str' ],
		[ 'attr_4', 4 ], [ 'attr_5', 1 ], [ 'attr_6', 4 ], [ 'attr_7', 4 ],
		[ 'attr_8', 4 ], [ 'attr_9', 4 ], [ 'attr_10', 10, '', 'hex' ], [ 'attr_11', 4 ],
		[ 'attr_12', 4 ], [ 'attr_13', 1 ], [ 'attr_14', 1 ], [ 'attr_15', 2 ],
		[ 'reset_default', 1 ]
	] ],
	'65294': [ 'ZTE SNTP configuration', [
		[ 'time_zone', 2 ], [ 'master_server', 4, '', 'ip' ],
		[ 'slave_server', 4, '', 'ip' ], [ 'interval', 4 ],
		[ 'attr_5', 1 ], [ 'attr_6', 1 ]
	] ],
	'65314': [ 'ZTE SSID control', [
		[ 'bssid_mac', 6, '', 'mac' ], [ 'ssid_name_ptr', 2, '', 'hex' ],
		[ 'ssid_hide', 1 ], [ 'user_isolation', 1 ], [ 'max_users', 2 ],
		[ 'current_users', 2 ], [ 'acl', 8, '', 'hex' ], [ 'assoc_devices', 10, '', 'hex' ]
	] ],
	'65315': [ 'ZTE SSID authentication and encryption', [
		[ 'auth_algo', 1 ], [ 'wep_encry_level', 1 ], [ 'wep_default_key_id', 1 ],
		[ 'key_value_ptr', 2, '', 'hex' ], [ 'wpa_rekey_interval', 2 ], [ 'wpa_encry_algo', 1 ]
	] ],

	/* FiberHome */
	'65322': [ 'FiberHome WAN configuration', [
		[ 'wan_index', 1, 'c' ], [ 'wan_name_1', 16, 'c', 'str' ],
		[ 'wan_name_2', 16, '', 'str' ], [ 'wan_name_3', 16, '', 'str' ],
		[ 'wan_name_4', 16, '', 'str' ], [ 'connection_mode', 1, 'c' ],
		[ 'connection_type', 1, 'c' ], [ 'vlan_id', 2, 'c' ], [ 'priority', 2, 'c' ],
		[ 'nat_enable', 1, 'c' ], [ 'address_mode', 1, 'c' ], [ 'qos_enable', 1 ],
		[ 'connection_status', 1 ], [ 'gem_tp_ptr', 2, 'c', 'hex' ],
		[ 'dhcp_remote_id', 10, '', 'str' ]
	] ],
	'65323': [ 'FiberHome PPPoE configuration', [
		[ 'pppoe_proxy_enable', 1, 'c' ], [ 'username_1', 16, 'c', 'str' ],
		[ 'username_2', 16, '', 'str' ], [ 'password_1', 16, 'c', 'secret' ],
		[ 'password_2', 16, '', 'secret' ], [ 'service_name_1', 16, '', 'str' ],
		[ 'service_name_2', 16, '', 'str' ], [ 'dial_pattern', 1 ]
	] ],
	'65324': [ 'FiberHome WAN port binding', [
		[ 'fe_bind_mask', 1, 'c', 'hex' ], [ 'ssid_bind_mask', 1, 'c', 'hex' ]
	] ],
	'65325': [ 'FiberHome device message', [
		[ 'equipment_id', 16, '', 'str' ], [ 'manufacturer_oui', 8, '', 'str' ],
		[ 'hardware_version1', 16, '', 'str' ],
		[ 'hardware_version2', 16, '', 'str' ],
		[ 'software_version1', 16, '', 'str' ],
		[ 'software_version2', 16, '', 'str' ],
		[ 'serial_number1', 16, '', 'str' ], [ 'serial_number2', 16, '', 'str' ]
	] ],
	'65326': [ 'FiberHome WiFi station management 1', [
		[ 'ssid_enable', 1 ], [ 'wifi_standard', 1 ], [ 'ssid_hide', 1 ],
		[ 'auth_mode', 1 ], [ 'encry_type', 1 ], [ 'psk_1', 16, '', 'secret' ],
		[ 'psk_2', 16, '', 'secret' ], [ 'psk_3', 16, '', 'secret' ],
		[ 'psk_4', 16, '', 'secret' ], [ 'wpa_rekey_interval', 4 ],
		[ 'ssid_index', 2 ], [ 'ssid_1', 16, '', 'str' ],
		[ 'ssid_2', 16, '', 'str' ], [ 'wifi_switch', 1 ], [ 'ssid_count', 2 ]
	] ],
	'65327': [ 'FiberHome WiFi station management 2', [
		[ 'wep_encry_level', 1 ], [ 'wep_key1_1', 16, '', 'secret' ],
		[ 'wep_key1_2', 16, '', 'secret' ], [ 'wep_key2_1', 16, '', 'secret' ],
		[ 'wep_key2_2', 16, '', 'secret' ], [ 'wep_key3_1', 16, '', 'secret' ],
		[ 'wep_key3_2', 16, '', 'secret' ], [ 'wep_key4_1', 16, '', 'secret' ],
		[ 'wep_key4_2', 16, '', 'secret' ], [ 'wep_key_index', 1 ],
		[ 'channel', 1 ], [ 'power', 1 ], [ 'country', 1 ],
		[ 'frequency', 2 ], [ 'sta_num', 2 ], [ 'bandwidth', 2 ]
	] ],
	'65328': [ 'FiberHome WiFi station management 3', [
		[ 'radius_service_len', 2 ], [ 'rad_addr_1', 16, '', 'str' ],
		[ 'rad_addr_2', 16, '', 'str' ], [ 'rad_addr_3', 16, '', 'str' ],
		[ 'rad_addr_4', 16, '', 'str' ], [ 'rad_addr_5', 16, '', 'str' ],
		[ 'rad_addr_6', 16, '', 'str' ], [ 'rad_addr_7', 16, '', 'str' ],
		[ 'rad_addr_8', 16, '', 'str' ], [ 'radius_port', 2 ],
		[ 'radius_pwd_1', 16, '', 'secret' ], [ 'radius_pwd_2', 16, '', 'secret' ],
		[ 'wapi_as_ip', 4, '', 'ip' ], [ 'wapi_as_port', 2 ]
	] ],
	'65329': [ 'FiberHome WAN IP host configuration', [
		[ 'ip_address', 4, 'c', 'ip' ], [ 'netmask', 4, 'c', 'ip' ],
		[ 'gateway', 4, 'c', 'ip' ], [ 'primary_dns', 4, 'c', 'ip' ],
		[ 'secondary_dns', 4, 'c', 'ip' ], [ 'static_ipv6_addr', 19, '', 'str' ],
		[ 'ipv6_gateway', 19, '', 'str' ], [ 'ipv6_primary_dns', 19, '', 'str' ],
		[ 'ipv6_secondary_dns', 19, '', 'str' ], [ 'protocol_type', 1 ],
		[ 'static_prefix', 19, '', 'str' ]
	] ],
	'65333': [ 'FiberHome PON switchport rate limit', [
		[ 'us_limit_speed', 4 ], [ 'ds_limit_speed', 4 ]
	] ],
	'65338': [ 'FiberHome WAN extended VLAN', [
		[ 'vlan_model', 1, 'c' ], [ 'translation_enable', 1, 'c' ],
		[ 'translation_vid', 2, 'c' ], [ 'cos', 2, 'c' ],
		[ 'qinq_enable', 1 ], [ 'tpid', 2, '', 'hex' ],
		[ 'svlan_id', 2 ], [ 'svlan_cos', 2 ]
	] ],
	'65363': [ 'FiberHome OMCI mode', [
		[ 'standard_omci_flag', 1 ], [ 'cfg_file_ver', 12, '', 'str' ],
		[ 'olt_no', 2 ], [ 'pon_no', 2 ], [ 'onu_no', 2 ],
		[ 'config_mac', 6, '', 'mac' ], [ 'sub_software_version', 2, '', 'hex' ],
		[ 'voip_mode', 1 ], [ 'tcont_mode', 1 ], [ 'upgrade_mode', 1 ],
		[ 'sub_equipment_id', 20, '', 'str' ], [ 'special_ability', 4, '', 'hex' ]
	] ],
	'65411': [ 'FiberHome WiFi status', [
		[ 'conversation', 2 ], [ 'overlap', 1 ], [ 'wireless_enable', 1 ]
	] ],

	/* China Telecom (CTC) */
	'250': [ 'CTC PPPoE WAN configuration', [
		[ 'nat_enable', 1, 'c' ], [ 'pppoe_mode', 1, 'c' ],
		[ 'conn_trigger', 1, 'c' ], [ 'release_timer', 2, 'c' ],
		[ 'username', 25, '', 'str' ], [ 'password', 25, '', 'secret' ],
		[ 'status', 1 ], [ 'online_duration', 4 ],
		[ 'proxy', 2, '', 'hex' ], [ 'username_2_ptr', 2, '', 'hex' ]
	] ],
	'65282': [ 'CTC extended VLAN translation', [
		[ 'tag_control_mode', 1, 'c' ], [ 'entries_num', 1, 'c' ],
		[ 'translation_vlan', 24, 'c', 'hex' ]
	] ],
	'65320': [ 'CTC optical transceiver info', [
		[ 'identifier', 1 ], [ 'vendor_name', 16, '', 'str' ],
		[ 'vendor_oui', 3, '', 'hex' ], [ 'vendor_pn', 16, '', 'str' ],
		[ 'vendor_rev', 4, '', 'str' ], [ 'vendor_sn', 16, '', 'str' ],
		[ 'date_code', 8, '', 'str' ], [ 'diagnostic_type', 1, '', 'hex' ]
	] ],
	'65321': [ 'CTC WAN service binding', [
		[ 'service', 1, 'c' ], [ 'ip_host_instance', 2, 'c', 'hex' ],
		[ 'lan_port_mask', 2, 'c', 'hex' ], [ 'attr_4', 2 ],
		[ 'mvlan', 2, 'c' ], [ 'mtu', 2, 'c' ]
	] ],
	'65380': [ 'CTC WAN connection configuration', [
		[ 'connect_mode', 1, 'c' ], [ 'connect_type', 1, 'c' ],
		[ 'vlan', 2, 'c' ], [ 'priority', 1, 'c' ],
		[ 'vlan_mode', 1, 'c' ], [ 'igmp_proxy', 1, 'c' ], [ 'mvlan', 2, 'c' ],
		[ 'mtu', 2, 'c' ]
	] ],
	'65381': [ 'CTC WAN IP/PPPoE profile', [
		[ 'wan_dsp_mode', 1, 'c' ], [ 'pppoe_username', 30, 'c', 'str' ],
		[ 'pppoe_password', 30, 'c', 'secret' ], [ 'bind_lan_mask', 1, 'c', 'hex' ],
		[ 'bind_ssid_mask', 1, 'c', 'hex' ], [ 'bind_ssid5g_mask', 1, 'c', 'hex' ],
		[ 'static_ip', 4, 'c', 'ip' ], [ 'static_netmask', 4, 'c', 'ip' ],
		[ 'static_gateway', 4, 'c', 'ip' ], [ 'static_dns', 4, 'c', 'ip' ],
		[ 'static_dns2', 4, 'c', 'ip' ], [ 'bridge_mode', 1, 'c' ], [ 'enable', 1, 'c' ],
		[ 'pppoe_service_name', 30, 'c', 'str' ]
	] ],
	'65385': [ 'CTC WiFi interface configuration', [
		[ 'wifi_mode', 1, 'c' ], [ 'channel', 1, 'c' ],
		[ 'ssid_name', 24, 'c', 'str' ], [ 'bandwidth', 1, 'c' ],
		[ 'rate', 1, 'c' ], [ 'guard_interval', 2, 'c' ],
		[ 'beacon_interval', 2, 'c' ], [ 'dtim_interval', 2, 'c' ],
		[ 'ap_isolation', 1, 'c' ], [ 'broadcast_cancel', 1, 'c' ],
		[ 'ssid_enable', 1, 'c' ], [ 'wifi_enable', 1, 'c' ]
	] ],
	'65386': [ 'CTC WiFi security configuration', [
		[ 'security_mode', 1, 'c' ], [ 'share_key', 24, 'c', 'secret' ],
		[ 'wep_auth', 1, 'c' ], [ 'wep_key_bit', 1, 'c' ],
		[ 'key_index', 1, 'c' ], [ 'key_1', 26, 'c', 'secret' ],
		[ 'key_2', 26, 'c', 'secret' ], [ 'key_3', 26, 'c', 'secret' ],
		[ 'key_4', 26, 'c', 'secret' ], [ 'wpa_encrypt', 1, 'c' ]
	] ],
	'65523': [ 'CTC loop detection control', [
		[ 'enable', 1 ], [ 'loop_detection', 1 ]
	] ],
	'65527': [ 'CTC OLT location configuration data', [
		[ 'longitude', 4, '', 'hex' ], [ 'latitude', 4, '', 'hex' ], [ 'elevation', 2 ],
		[ 'horizontal_error', 2 ], [ 'altitude_error', 2 ],
		[ 'area_code', 8, '', 'hex' ], [ 'timestamp', 4 ],
		[ 'gis_digest', 8, '', 'hex' ]
	] ],
	'65528': [ 'CTC loop detection', [
		[ 'operator_id', 4, '', 'str' ], [ 'loop_detect_mgmt', 2 ],
		[ 'loop_port_down', 2 ], [ 'detect_msg_freq', 2 ],
		[ 'recovery_interval', 2 ], [ 'port_vlan_table', 7, 't' ]
	] ],
	'65529': [ 'CTC ONU capability', [
		[ 'operator_id', 4, '', 'str' ], [ 'ctc_spec_version', 1 ],
		[ 'onu_type', 1 ], [ 'tx_power_supply_ctrl', 1 ],
		[ 'customized_onu_type', 1 ]
	] ],
	'65530': [ 'CTC LOID authentication', [
		[ 'operator_id', 4, '', 'str' ], [ 'loid', 24, '', 'secret' ],
		[ 'password', 12, '', 'secret' ], [ 'auth_status', 1 ]
	] ],
	'65531': [ 'CTC extended multicast operations profile', [
		[ 'igmp_version', 1, 'c' ], [ 'igmp_function', 1, 'c' ],
		[ 'immediate_leave', 1, 'c' ], [ 'upstream_igmp_tci', 2, 'c', 'hex' ],
		[ 'upstream_igmp_tag_ctrl', 1, 'c' ], [ 'upstream_igmp_rate', 4, 'c' ],
		[ 'ext_dynamic_acl', 0, 't' ], [ 'ext_static_acl', 0, 't' ],
		[ 'ext_lost_groups', 0, 't' ], [ 'robustness', 1, 'c' ],
		[ 'querier_ip', 16, '', 'hex' ], [ 'query_interval', 4, 'c' ],
		[ 'query_max_resp_time', 4, 'c' ], [ 'last_member_query_interval', 4 ],
		[ 'unauthorized_join_behaviour', 1 ], [ 'ds_igmp_mcast_tci', 3, 'c', 'hex' ]
	] ],

	/* China Unicom */
	'65457': [ 'CUC ONU capability', [
		[ 'operator_id', 4 ], [ 'spec_version', 1 ], [ 'onu_type', 1 ],
		[ 'tx_power_control', 1 ], [ 'customized_onu_type', 1 ]
	] ],
	'65458': [ 'CUC optical transceiver info', [
		[ 'module_type', 1 ], [ 'module_sub_type', 1 ], [ 'used_type', 1 ],
		[ 'encapsulation', 1 ], [ 'tx_wavelength', 2 ], [ 'rx_wavelength', 2 ],
		[ 'vendor_name', 16, '', 'str' ], [ 'vendor_pn', 16, '', 'str' ],
		[ 'vendor_sn', 16, '', 'str' ]
	] ],

	/* VSOL */
	'30000': [ 'VSOL ONT code', [
		[ 'ont_code', 2 ]
	] ],
	'30001': [ 'VSOL WAN count', [
		[ 'wan_number', 1, 'c' ]
	] ],
	'30002': [ 'VSOL WAN configuration', [
		[ 'wan_index', 1, 'c' ], [ 'name1', 16, 'c', 'str' ],
		[ 'name2', 16, 'c', 'str' ], [ 'wan_conn_mode', 1, 'c' ],
		[ 'wan_conn_type', 1, 'c' ], [ 'wan_vlan_id', 2, 'c' ],
		[ 'wan_vlan_priority', 1, 'c' ], [ 'wan_nat_en', 1, 'c' ],
		[ 'wan_address_mode', 1, 'c' ], [ 'wan_qos_en', 1, 'c' ],
		[ 'wan_conn_status', 1, 'c' ], [ 'wan_mtu', 2, 'c' ],
		[ 'wan_ip_protocol', 1, 'c' ], [ 'wan_mac', 6, 'c', 'mac' ]
	] ],
	'30003': [ 'VSOL WAN PPPoE configuration', [
		[ 'pppoe_proxy_en', 1, 'c' ], [ 'pppoe_dial_pattern', 1, 'c' ],
		[ 'username1', 16, 'c', 'secret' ], [ 'username2', 16, 'c', 'secret' ],
		[ 'password1', 16, 'c', 'secret' ], [ 'password2', 16, 'c', 'secret' ],
		[ 'service_name1', 16, 'c', 'str' ], [ 'service_name2', 16, 'c', 'str' ]
	] ],
	'30004': [ 'VSOL WAN port binding', [
		[ 'fe_bind_mask', 1, 'c', 'hex' ], [ 'ssid_bind_mask', 1, 'c', 'hex' ]
	] ],
	'30005': [ 'VSOL WAN static IPv4 configuration', [
		[ 'ip_address', 4, 'c', 'ip' ], [ 'mask', 4, 'c', 'ip' ],
		[ 'gateway', 4, 'c', 'ip' ], [ 'primary_dns', 4, 'c', 'ip' ],
		[ 'secondary_dns', 4, 'c', 'ip' ]
	] ],
	'30006': [ 'VSOL LAN port or VLAN binding', [
		[ 'bind_mode', 1 ], [ 'vlan0', 4 ], [ 'vlan1', 4 ], [ 'vlan2', 4 ],
		[ 'vlan3', 4 ]
	] ],
	'30007': [ 'VSOL WAN static IPv6 configuration', [
		[ 'ipv6_address', 16, 'c', 'hex' ], [ 'ipv6_netmask', 4, 'c', 'hex' ],
		[ 'ipv6_gateway', 16, 'c', 'hex' ], [ 'request_dns_mode', 1, 'c' ],
		[ 'ipv6_primary_dns', 16, 'c', 'hex' ],
		[ 'ipv6_secondary_dns', 16, 'c', 'hex' ]
	] ],
	'30008': [ 'VSOL WAN DHCPv6 configuration', [
		[ 'ipv6_address_mode', 1, 'c' ],
		[ 'dhcpv6_client_request_address', 1, 'c' ],
		[ 'dhcpv6_client_request_prefix', 1, 'c' ]
	] ],
	'30009': [ 'VSOL WAN DS-Lite configuration', [
		[ 'ds_lite_enable', 1, 'c' ], [ 'ds_lite_aftr_mode', 1, 'c' ],
		[ 'ds_lite_address_type', 1, 'c' ],
		[ 'ds_lite_address1', 22, 'c', 'str' ],
		[ 'ds_lite_address2', 22, 'c', 'str' ],
		[ 'ds_lite_address3', 22, 'c', 'str' ],
		[ 'ds_lite_address4', 22, 'c', 'str' ],
		[ 'ds_lite_address5', 22, 'c', 'str' ],
		[ 'ds_lite_address6', 18, 'c', 'str' ]
	] ],
	'30010': [ 'VSOL WAN 6rd configuration', [
		[ 'wan_6rd_enable', 1, 'c' ], [ 'wan_6rd_router_address', 4, 'c', 'ip' ],
		[ 'wan_6rd_ipv4_mask_len', 4, 'c' ],
		[ 'wan_6rd_ipv6_prefix', 16, 'c', 'hex' ],
		[ 'wan_6rd_ipv6_prefix_len', 1, 'c' ]
	] ],
	'30011': [ 'VSOL WAN VLAN mode', [
		[ 'vlan_mode', 2, 'c' ], [ 'translation_enable', 1, 'c' ],
		[ 'translation_vlan', 2, 'c' ], [ 'translation_cos', 2, 'c' ],
		[ 'qinq_enable', 1, 'c' ], [ 'tpid', 2, 'c', 'hex' ], [ 'svlan', 2, 'c' ],
		[ 'svlan_cos', 2, 'c' ]
	] ],
	'30100': [ 'VSOL WiFi control', [
		[ 'wlan_ap_module_enable', 1 ], [ 'wlan_country', 1 ],
		[ 'wlan_channel', 1 ], [ 'wlan_standard', 1 ], [ 'wlan_power', 1 ]
	] ],
	'30101': [ 'VSOL WiFi SSID configuration', [
		[ 'ssid_name1', 16, '', 'str' ], [ 'ssid_name2', 16, '', 'str' ],
		[ 'ssid_enable', 1 ], [ 'ssid_hide', 1 ], [ 'auth_mode', 1 ],
		[ 'encryption_type', 1 ], [ 'preshared_key1', 22, '', 'secret' ],
		[ 'preshared_key2', 22, '', 'secret' ],
		[ 'preshared_key3', 20, '', 'secret' ], [ 'wpa_rekey_interval', 4 ]
	] ],
	'30102': [ 'VSOL WiFi RADIUS configuration', [
		[ 'radius_serv_ip_type', 1 ], [ 'radius_serv_ip_len', 1 ],
		[ 'radius_serv_ip1', 22, '', 'str' ],
		[ 'radius_serv_ip2', 22, '', 'str' ],
		[ 'radius_serv_ip3', 22, '', 'str' ],
		[ 'radius_serv_ip4', 22, '', 'str' ],
		[ 'radius_serv_ip5', 22, '', 'str' ],
		[ 'radius_serv_ip6', 18, '', 'str' ], [ 'radius_serv_ip_prefix_len', 4 ],
		[ 'radius_port', 2 ], [ 'radius_key1', 16, '', 'secret' ],
		[ 'radius_key2', 16, '', 'secret' ]
	] ],
	'30103': [ 'VSOL WiFi WEP configuration', [
		[ 'wlan_wep_encryption_level', 1 ], [ 'wlan_wep_key_index', 1 ],
		[ 'wlan_wep_key1_1', 16, '', 'secret' ],
		[ 'wlan_wep_key1_2', 16, '', 'secret' ],
		[ 'wlan_wep_key2_1', 16, '', 'secret' ],
		[ 'wlan_wep_key2_2', 16, '', 'secret' ],
		[ 'wlan_wep_key3_1', 16, '', 'secret' ],
		[ 'wlan_wep_key3_2', 16, '', 'secret' ],
		[ 'wlan_wep_key4_1', 16, '', 'secret' ],
		[ 'wlan_wep_key4_2', 16, '', 'secret' ]
	] ],
	'30104': [ 'VSOL WiFi channel width', [
		[ 'channel_width', 1 ]
	] ],
	'30105': [ 'VSOL WiFi mesh', [
		[ 'enable', 1 ]
	] ],
	'30203': [ 'VSOL POTS configuration', [
		[ 'vad', 1 ], [ 'echo_cancel', 1 ], [ 'input_gain', 1 ],
		[ 'output_gain', 1 ], [ 'dtmf_mode', 1 ]
	] ],
	'30205': [ 'VSOL NGN configuration', [
		[ 'pots_id', 1 ], [ 'action', 1 ]
	] ],
	'30208': [ 'VSOL POTS status', [
		[ 'pots_status', 4 ], [ 'termination_id', 20, '', 'str' ],
		[ 'rtp_name', 16, '', 'str' ], [ 'rtp_port', 2 ]
	] ],
	'30209': [ 'VSOL VoIP global configuration 1', [
		[ 'ip_config_mode', 1 ], [ 'ip', 4, '', 'ip' ], [ 'mask', 4, '', 'ip' ],
		[ 'gateway', 4, '', 'ip' ], [ 'rtp_ip', 4, '', 'ip' ],
		[ 'rtp_ip_mask', 4, '', 'ip' ], [ 'rtp_gateway', 4, '', 'ip' ],
		[ 'primary_dns', 4, '', 'ip' ], [ 'secondary_dns', 4, '', 'ip' ],
		[ 'pppoe_username1', 16, '', 'secret' ],
		[ 'pppoe_username2', 16, '', 'secret' ],
		[ 'pppoe_password1', 16, '', 'secret' ],
		[ 'pppoe_password2', 16, '', 'secret' ], [ 'pppoe_auth', 1 ],
		[ 'dhcp_op60_en', 1 ]
	] ],
	'30210': [ 'VSOL VoIP global configuration 2', [
		[ 'dhcp_op60_base1', 16, '', 'str' ],
		[ 'dhcp_op60_base2', 16, '', 'str' ],
		[ 'dhcp_op60_value1', 16, '', 'str' ],
		[ 'dhcp_op60_value2', 16, '', 'str' ], [ 'svlan_tpid', 2, '', 'hex' ],
		[ 'svlan_id', 2 ], [ 'svlan_cos', 1 ], [ 'cvlan_tpid', 2, '', 'hex' ],
		[ 'cvlan_id', 2 ], [ 'cvlan_cos', 1 ], [ 'rtp_svlan_tpid', 2, '', 'hex' ],
		[ 'rtp_svlan_id', 2 ], [ 'rtp_svlan_cos', 1 ],
		[ 'rtp_cvlan_tpid', 2, '', 'hex' ], [ 'rtp_cvlan_id', 2 ],
		[ 'rtp_cvlan_cos', 1 ]
	] ],
	'30213': [ 'VSOL VoIP SIP configuration 1', [
		[ 'mg_port_no', 2, 'c' ], [ 'sip_proxy_serv_ip1', 22, 'c', 'str' ],
		[ 'sip_proxy_serv_ip2', 22, 'c', 'str' ],
		[ 'sip_proxy_serv_ip3', 20, 'c', 'str' ],
		[ 'sip_proxy_serv_com_port_no', 2, 'c' ],
		[ 'backup_sip_proxy_serv_ip1', 22, 'c', 'str' ],
		[ 'backup_sip_proxy_serv_ip2', 22, 'c', 'str' ],
		[ 'backup_sip_proxy_serv_ip3', 20, 'c', 'str' ],
		[ 'backup_sip_proxy_serv_com_port_no', 2, 'c' ],
		[ 'active_sip_proxy_server1', 22, 'c', 'str' ],
		[ 'active_sip_proxy_server2', 22, 'c', 'str' ],
		[ 'active_sip_proxy_server3', 20, 'c', 'str' ],
		[ 'sip_reg_serv_ip1', 22, 'c', 'str' ],
		[ 'sip_reg_serv_ip2', 22, 'c', 'str' ],
		[ 'sip_reg_serv_ip3', 20, 'c', 'str' ],
		[ 'sip_reg_serv_com_port_no', 2, 'c' ]
	] ],
	'30214': [ 'VSOL VoIP SIP configuration 2', [
		[ 'backup_sip_reg_serv_ip1', 22, '', 'str' ],
		[ 'backup_sip_reg_serv_ip2', 22, '', 'str' ],
		[ 'backup_sip_reg_serv_ip3', 20, '', 'str' ],
		[ 'backup_sip_reg_serv_com_port_no', 2 ],
		[ 'out_bound_serv_ip1', 22, '', 'str' ],
		[ 'out_bound_serv_ip2', 22, '', 'str' ],
		[ 'out_bound_serv_ip3', 20, '', 'str' ], [ 'out_bound_serv_port_no', 2 ],
		[ 'sip_reg_interval', 4 ], [ 'heartbeat_switch', 1 ],
		[ 'heartbeat_cycle', 2 ], [ 'heartbeat_count', 2 ]
	] ],
	'30216': [ 'VSOL VoIP POTS account', [
		[ 'manage', 1 ], [ 'account', 16, '', 'secret' ],
		[ 'password', 16, '', 'secret' ], [ 'name1', 16, '', 'str' ],
		[ 'name2', 16, '', 'str' ], [ 'tid_name1', 16, '', 'str' ],
		[ 'tid_name2', 16, '', 'str' ]
	] ],
	'30217': [ 'VSOL VoIP digit map', [
		[ 'manage', 1 ], [ 'digit_map', 28, '', 'str' ]
	] ],
	'30310': [ 'VSOL TR-069 configuration', [
		[ 'tr069_enable', 1 ], [ 'inform_enable', 1 ], [ 'inform_interval', 4 ],
		[ 'certificate_enable', 1 ], [ 'id', 20, '', 'str' ]
	] ],
	'30311': [ 'VSOL TR-069 ACS server', [
		[ 'acs_server_url1', 22, '', 'str' ],
		[ 'acs_server_url2', 22, '', 'str' ],
		[ 'acs_server_url3', 22, '', 'str' ],
		[ 'acs_server_url4', 22, '', 'str' ],
		[ 'acs_server_url5', 22, '', 'str' ],
		[ 'acs_server_url6', 18, '', 'str' ],
		[ 'acs_server_username1', 22, '', 'secret' ],
		[ 'acs_server_username2', 22, '', 'secret' ],
		[ 'acs_server_username3', 20, '', 'secret' ],
		[ 'acs_server_password1', 22, '', 'secret' ],
		[ 'acs_server_password2', 22, '', 'secret' ],
		[ 'acs_server_password3', 20, '', 'secret' ]
	] ],
	'30312': [ 'VSOL TR-069 connection request', [
		[ 'port', 2 ], [ 'username1', 22, '', 'secret' ],
		[ 'username2', 22, '', 'secret' ], [ 'username3', 20, '', 'secret' ],
		[ 'password1', 22, '', 'secret' ], [ 'password2', 22, '', 'secret' ],
		[ 'password3', 20, '', 'secret' ]
	] ],
	'30314': [ 'VSOL STUN configuration', [
		[ 'status', 1 ], [ 'stun_server_address1', 22, '', 'str' ],
		[ 'stun_server_address2', 22, '', 'str' ],
		[ 'stun_server_address3', 22, '', 'str' ],
		[ 'stun_server_address4', 22, '', 'str' ],
		[ 'stun_server_address5', 22, '', 'str' ],
		[ 'stun_server_address6', 18, '', 'str' ], [ 'stun_server_port', 2 ],
		[ 'stun_server_username1', 22, '', 'secret' ],
		[ 'stun_server_username2', 22, '', 'secret' ],
		[ 'stun_server_username3', 20, '', 'secret' ],
		[ 'stun_server_password1', 22, '', 'secret' ],
		[ 'stun_server_password2', 22, '', 'secret' ],
		[ 'stun_server_password3', 20, '', 'secret' ]
	] ],
	'30400': [ 'VSOL DHCP server', [
		[ 'ip_type', 1 ], [ 'lan_ip_address', 16, '', 'hex' ],
		[ 'lan_subnet_mask', 4, '', 'ip' ], [ 'lease_time', 4 ],
		[ 'enable_dhcp_server', 1 ], [ 'dhcp_pool_start', 16, '', 'hex' ],
		[ 'dhcp_pool_end', 16, '', 'hex' ], [ 'dhcp_pool_type', 1 ],
		[ 'dhcp_pri_dns', 16, '', 'hex' ], [ 'dhcp_sec_dns', 16, '', 'hex' ],
		[ 'dhcp_gateway', 16, '', 'hex' ],
		[ 'dhcp_server_ip_addr', 16, '', 'hex' ], [ 'dhcp_dns_mode', 1 ]
	] ],
	'30401': [ 'VSOL IGMP enable', [
		[ 'enable', 1 ]
	] ],
	'30405': [ 'VSOL PON speed limit', [
		[ 'up_speed_limit', 4, 'c' ], [ 'down_speed_limit', 4, 'c' ]
	] ],
	'30406': [ 'VSOL MAC aging time', [
		[ 'mac_aging_time', 2 ]
	] ],
	'30407': [ 'VSOL MAC address limit', [
		[ 'pon_mac_limit_en', 1 ], [ 'pon_mac_limit_cnt', 2 ],
		[ 'lan_mac_limit_en', 1 ], [ 'lan_mac_limit_cnt', 2 ]
	] ],
	'30408': [ 'VSOL port isolation', [
		[ 'port_isolate', 1 ]
	] ],
	'30410': [ 'VSOL loop check configuration', [
		[ 'loop_check_status', 1 ], [ 'loop_check_interval', 2 ],
		[ 'recover_interval', 2 ], [ 'ethernet_type', 2, '', 'hex' ],
		[ 'vlan', 2 ], [ 'dest_mac_type', 1 ], [ 'port_closing_time', 2 ],
		[ 'alarm_ena', 1 ], [ 'port_dis_looped_ena', 1 ]
	] ],
	'30413': [ 'VSOL DHCP option 82', [
		[ 'option82_switch', 1 ], [ 'pppoe_switch', 1 ],
		[ 'dhcp_v6_option18_switch', 1 ], [ 'dhcp_v6_option37_switch', 1 ],
		[ 'slot_id', 1 ], [ 'pon_id', 1 ], [ 'onu_id', 1 ],
		[ 'circuit_id_format_mode', 1 ], [ 'remote_id_format_mode', 1 ]
	] ],
	'30414': [ 'VSOL circuit ID format', [
		[ 'circuit_id_format', 22, '', 'str' ]
	] ],
	'30415': [ 'VSOL remote ID format', [
		[ 'remote_id_format', 22, '', 'str' ]
	] ],
	'30416': [ 'VSOL LAN IPv6 prefix', [
		[ 'lan_ipv6_prefix_mode', 1 ], [ 'lan_ipv6_prefix', 16, '', 'hex' ],
		[ 'dhcp_dns_mode', 1 ], [ 'ra_enable', 1 ],
		[ 'ra_manage_config_flag', 1 ], [ 'ra_other_config_flag', 1 ],
		[ 'ra_max_interval', 4 ], [ 'ra_min_interval', 4 ],
		[ 'lan_ipv6_prefix_length', 1 ]
	] ],
	'30417': [ 'VSOL DHCPv6 server', [
		[ 'ipv6_type', 1 ], [ 'lan_ipv6_address', 16, '', 'hex' ],
		[ 'lan_net_mask_ipv6', 1 ], [ 'lease_time_ipv6', 4 ],
		[ 'enable_dhcp_server_ipv6', 1 ],
		[ 'dhcp_pool_start_ipv6', 16, '', 'hex' ],
		[ 'dhcp_pool_end_ipv6', 16, '', 'hex' ], [ 'dhcp_pool_type_ipv6', 1 ],
		[ 'dhcp_pri_dns_ipv6', 16, '', 'hex' ],
		[ 'dhcp_sec_dns_ipv6', 16, '', 'hex' ],
		[ 'dhcp_gateway_ipv6', 16, '', 'hex' ],
		[ 'dhcp_server_ip_addr', 16, '', 'hex' ], [ 'preferred_lifetime', 4 ],
		[ 'valid_lifetime', 4 ]
	] ],
	'30418': [ 'VSOL NAT type', [
		[ 'nat_type', 1, 'c' ]
	] ],
	'30419': [ 'VSOL UPnP configuration', [
		[ 'upnp_status', 1, 'c' ], [ 'wan_index', 1, 'c' ]
	] ],
	'30420': [ 'VSOL device type switch', [
		[ 'status', 1, 'c' ], [ 'mode', 1, 'c' ]
	] ],
	'30421': [ 'VSOL DHCP server interface', [
		[ 'support_interface', 1 ], [ 'interface', 1 ]
	] ],
	'30423': [ 'VSOL reset button', [
		[ 'enable', 1 ]
	] ],
	'30425': [ 'VSOL router connection', [
		[ 'status', 1 ], [ 'device1', 20, '', 'str' ],
		[ 'device2', 12, '', 'str' ]
	] ],
	'30500': [ 'VSOL login configuration', [
		[ 'login_username1', 22, 'c', 'secret' ],
		[ 'login_username2', 10, 'c', 'secret' ],
		[ 'login_pwd1', 22, 'c', 'secret' ], [ 'login_pwd2', 10, 'c', 'secret' ],
		[ 'login_change', 1 ]
	] ],
	'30501': [ 'VSOL firewall level', [
		[ 'firewall_level', 1, 'c' ]
	] ],
	'30502': [ 'VSOL access control', [
		[ 'enable', 1 ], [ 'lan_en', 1 ], [ 'wan_en', 1 ], [ 'wan_ipv4_ctl', 1 ],
		[ 'wan_ipv4_addr', 4, '', 'ip' ], [ 'wan_ipv4_mask', 4, '', 'ip' ],
		[ 'wan_ipv6_ctl', 1 ], [ 'wan_ipv6_addr', 16, '', 'hex' ],
		[ 'wan_ipv6_mask', 4, '', 'hex' ], [ 'port', 2 ]
	] ],
	'30700': [ 'VSOL ONU capability', [
		[ 'wan_ge_ports', 1, 'c' ], [ 'wan_fe_ports', 1, 'c' ],
		[ 'wan_pots_ports', 1, 'c' ], [ 'wifi_ssid_number', 1, 'c' ],
		[ 'catv_number', 1, 'c' ], [ 'support_catv', 2, 'c' ],
		[ 'support_private', 1, 'c' ], [ 'support_wan', 2, 'c' ],
		[ 'support_wifi', 2, 'c' ], [ 'support_dhcp', 2, 'c' ],
		[ 'support_security', 2, 'c' ], [ 'support_voip', 2, 'c' ],
		[ 'support_port', 2, 'c' ], [ 'support_control', 2, 'c' ],
		[ 'support_rstp', 2, 'c' ], [ 'support_application', 2, 'c' ]
	] ],
	'30900': [ 'VSOL IGMP MAC ACL', [
		[ 'status', 1 ], [ 'mode', 1 ]
	] ],
	'30901': [ 'VSOL IGMP MAC ACL list', [
		[ 'action', 1 ], [ 'group_num', 1 ], [ 'mac_address', 6, '', 'mac' ],
		[ 'mac_address_mask', 6, '', 'mac' ]
	] ],

	/* Any other OLT */
	'240': [ 'ONT system management', [
		[ 'disable_transceiver', 2 ], [ 'polling_interval', 2 ],
		[ 'rogue_ont_polling_count', 1 ], [ 'enable_alarm', 1 ],
		[ 'alarming_count', 1 ], [ 'no_response_wait', 2 ]
	] ],
	'244': [ 'ONT self loop detection', [
		[ 'enable_loop_detect', 1 ], [ 'detect_action', 1 ],
		[ 'sending_period', 2 ], [ 'block_timer', 2 ],
		[ 'onu_uni_detect_state', 1 ], [ 'onu_uni_block_state', 1 ],
		[ 'unblock_reason', 1 ], [ 'unblock_uni', 1 ]
	] ],
	'253': [ 'Loop detection', [
		[ 'admin_state', 1 ], [ 'arc', 1 ], [ 'arc_interval', 1 ],
		[ 'eth_loop_detect_cfg', 1 ]
	] ],

	/* Nokia/ALCL */
	'65295': [ 'Nokia optical supervision', numbered([ 1, 2, 1, 2, 1, 2, 1, 2, 1, 2 ]) ],
	'65296': [ 'Nokia ONT generic V2', numbered([ 1, 1, 4, 1, 1, 1, 4, 1, 1, 12, 4, 25, 6, 2 ]) ],
	'65297': [ 'Nokia UNI supplemental V2', numbered([ 1, 1, 2, 1, 1, 1, 1, 1, 1, 1, 1 ]) ],
	'65305': [ 'Nokia VLAN downstream supplemental', numbered([ 1, 6 ]) ],
	'65306': [ 'Nokia VLAN upstream policer', numbered([ 19 ]) ]
};

/*
 * Classes the OLT vendors share by number. The layout follows the OLT profile
 * (omci.agent: 1 generic, 3 nokia-alcl, 5 huawei, 6 fiberhome, 7 zte,
 * 8 genexis); a variant without profiles is the default. classes above holds
 * the default.
 */
const ip_filter = [
	[ 'state', 1, 'c' ], [ 'mode', 1, 'c' ], [ 'protocol', 1, 'c' ],
	[ 'ingress_type', 2, 'c' ], [ 'ingress_type_value', 2, 'c' ],
	[ 'start_src_ip', 4, 'c', 'ip' ], [ 'end_src_ip', 4, 'c', 'ip' ]
];

export const variants = {
	'255': [
		{ profiles: [ 8 ], vendor: 'genexis', name: 'Genexis Ethernet PM history data 4', attrs: [
			[ 'interval_end_time', 1 ], [ 'threshold_id', 2, 'c', 'hex' ],
			[ 'associate_type', 1, 'c' ], [ 'tx_traffic_kbps', 4 ],
			[ 'rx_traffic_kbps', 4 ], [ 'tx_rate_pps', 4 ], [ 'rx_rate_pps', 4 ],
			[ 'tx_octets', 4 ], [ 'rx_octets', 4 ], [ 'tx_discards', 4 ],
			[ 'rx_discards', 4 ], [ 'tx_errors', 4 ], [ 'rx_errors', 4 ]
		] },
		{ profiles: [ 1 ], vendor: 'other', name: 'Tellion ONT statistics', attrs: [
			[ 'reset', 1 ], [ 'up_total_frame', 4 ], [ 'up_pause_frame', 4 ],
			[ 'up_error_frame', 4 ], [ 'up_uc_frame', 4 ],
			[ 'up_mc_frame', 4 ], [ 'up_bc_frame', 4 ],
			[ 'up_drop_frame', 4 ], [ 'down_total_frame', 4 ],
			[ 'down_pause_frame', 4 ], [ 'down_error_frame', 4 ],
			[ 'down_uc_frame', 4 ], [ 'down_mc_frame', 4 ],
			[ 'down_bc_frame', 4 ], [ 'down_drop_frame', 4 ]
		] }
	],
	'65305': [
		{ profiles: [ 7 ], vendor: 'zte', name: 'ZTE IP flow filter', attrs: [
			[ 'state', 1, 'c' ], [ 'mode', 1, 'c' ], [ 'protocol', 1, 'c' ],
			[ 'ingress_type', 1, 'c' ], [ 'ingress_type_value', 2, 'c' ],
			[ 'start_src_ip', 4, '', 'ip' ], [ 'end_src_ip', 4, '', 'ip' ]
		] },
		{ profiles: [ 8 ], vendor: 'genexis', name: 'Genexis IP flow filter', attrs: ip_filter },
		{ vendor: 'nokia', name: 'Nokia VLAN downstream supplemental', attrs: numbered([ 1, 6 ]) }
	],
	'65306': [
		{ profiles: [ 1 ], vendor: 'other', name: 'WAN IP host configuration', attrs: [
			[ 'current_address', 4, '', 'ip' ],
			[ 'current_mask', 4, '', 'ip' ],
			[ 'current_gateway', 4, '', 'ip' ],
			[ 'current_primary_dns', 4, '', 'ip' ],
			[ 'current_secondary_dns', 4, '', 'ip' ],
			[ 'ip_address', 4, '', 'ip' ], [ 'mask', 4, '', 'ip' ],
			[ 'gateway', 4, '', 'ip' ], [ 'primary_dns', 4, '', 'ip' ],
			[ 'secondary_dns', 4, '', 'ip' ]
		] },
		{ vendor: 'nokia', name: 'Nokia VLAN upstream policer', attrs: numbered([ 19 ]) }
	],
	'65321': [
		{ profiles: [ 6 ], vendor: 'fiberhome', name: 'FiberHome WAN profile', attrs: [
			[ 'attr_1', 2 ], [ 'attr_2', 2 ]
		] },
		{ vendor: 'ctc', name: 'CTC WAN service binding', attrs: [
			[ 'service', 1, 'c' ], [ 'ip_host_instance', 2, 'c', 'hex' ],
			[ 'lan_port_mask', 2, 'c', 'hex' ], [ 'attr_4', 2 ],
			[ 'mvlan', 2, 'c' ], [ 'mtu', 2, 'c' ]
		] }
	]
};

/*
 * Vendor MEs whose attributes have no known meaning, by OLT profile: the sizes
 * of the attributes, and 0 for a table. They go before the variants.
 */
const vendor_layouts = {
	'3': { vendor: 'nokia', sizes: {
		'65281': '1 2 4 4 5 5 5 4 5 4 8 8',
		'65282': '1 2 4 4 4 4 4 4 4 4 4 8 8 8 8', '65283': '4 4 4 4 4 4 4 4',
		'65285': '2 1 1 2 2 1 6 4 4 2 1', '65286': '1 2 4 4 4 4',
		'65287': '1 2 2 1 1', '65288': '1 1 4 4 4 1 2 16 4 2',
		'65289': '1 4 4 2 1 1 1 2 1 2 25 18 2 25 20',
		'65290': '1 1 4 4 4 4 4 4 4 4 6 6 6 6',
		'65291': '1 4 4 2 1 1 2 1 4 4 4 1 25 25 1 1',
		'65292': '2 25 1 2 1 2 25 25 25 9',
		'65293': '25 25 25 4 16 2 4 1 2 4 4 4 25 25 25 25', '65298': '1 2 2',
		'65299': '1 2 2', '65300': '1 2 4 5',
		'65301': '1 4 4 4 4 4 4 4 4 6 6 6 6', '65302': '1', '65303': '2',
		'65304': '1 1 4 4 4 1 2 16 4 2', '65307': '1 1 1 6 1 1 1 1',
		'65308': '1 2 4 4 4 4 4 4 4 4 4 4 4 4', '65309': '1 2 4 4 4 4 4 4 4 4',
		'65311': '1 25 25 2 6 1 1 2 1 1 2 4 8',
		'65312': '2 2 2 2 2 2 2 2 2 2 2 2 1 1 1 1',
		'65313': '1 2 4 4 8 8 8 8 8 8 8 8 8 8 8 8', '65318': '1', '65326': '1 2',
		'65333': '1 2 4 4', '65334': '1 2 4', '65335': '1 14 14'
	} },
	'5': { vendor: 'huawei', sizes: {
		'247': '1 1 12 1 1 1 1 1 1 1 1 1 1 1 1 1', '253': '2 1', '367': '1 2 2 2',
		'65294': '2 4 4 4 1 1', '65302': '1 1 1 1 1 1 1 2',
		'65305': '1 1 1 1 2 2 4 4', '65321': '1 2 2 2 2 2 4 2',
		'65325': '1 1 1 1 1 1 1 1 2 1 1 1 1 1 1 1',
		'65367': '1 4 5 4 2 2 2 2 2 2', '65368': '1 1 1 1 2 1 4 2 4 2',
		'65381': '1 2 1 24 24 24 24 24 24 24 24', '65382': '4 1 4 4 4 1',
		'65384': '1 1 2 1 4 2 4 2', '65385': '1 2 2 2 2',
		'65392': '1 2 1 1 1 4 4 4', '65394': '1 15', '65397': '1 2 1 2 1 1 4 0 2',
		'65399': '1 1 1 1 1 1 2 1 1 2 1', '65400': '2',
		'65408': '1 1 1 1 2 4 16 1 24 16 1 25 1 1 4 4', '65409': '1 1 1 0 1',
		'65410': '1', '65411': '1 0 1 1 2 2 1 1 2 1 2 1 2 1 2 1',
		'65418': '1 1 2 2 16 1 1 4 1', '65419': '2', '65420': '1 2 2',
		'65421': '2 2', '65422': '1', '65424': '1 4 4 4', '65435': '1',
		'65436': '2 4 6 1 1 1 1 1 6', '65437': '1 1 1 1', '65438': '1',
		'65439': '1', '65440': '16 4 16 16 6', '65446': '21 4', '65449': '1',
		'65455': '2 2 2 2 2 2 2 2 2 2 2', '65456': '2', '65499': '4 4 2 2 2 8 4 8'
	} },
	'7': { vendor: 'zte', sizes: {
		'240': '2 2 2 2 2 2 2 2', '241': '1 2 4 4 4 4 4 4 4 4 4 4 4 4',
		'244': '1 2 4 2 4 2 4 2 4 5 5 5 5 5 5', '245': '2 2 1 1 1 4 1 1',
		'249': '24 1 1', '251': '2', '252': '6 1 2 2 2', '253': '4 1 2 1',
		'254': '1 2 2 2 1 0 2 24', '350': '1 1 1 1 2 4 1 4 4 1 1 1 1 4 8 1',
		'351': '1 2 4 4 4 4 4 4 4 4 4 4 4 4 4 4', '65283': '1 1',
		'65284': '1 1 1 4 4 4 4 2 2 2 2 1 2 1 2',
		'65285': '1 1 2 1 4 6 2 2 2 2 4 4', '65286': '1 1',
		'65287': '15 1 8 1 1 1 8 1 1 1 25 1 25 2 2',
		'65288': '1 2 2 20 1 1 1 1 2', '65289': '1 2 1 1', '65290': '1 4 2',
		'65291': '1 1 1 2 2 2 4 4 4 2 4 1 4 4 2', '65295': '1 1 1 4 4 4 4',
		'65296': '1 25 25 1 2 1 1 2 6 16 16 2 1',
		'65297': '2 4 2 2 2 2 2 30 4 2 5',
		'65298': '1 2 2 2 4 4 4 4 4 4 4 4 4 4 4 4',
		'65299': '1 2 4 4 4 4 4 4 4 4 4 4 4 4 4 4', '65300': '25 16',
		'65301': '1 2 2 2 4 4 4 4 4 4 4 4', '65302': '1 1 6 2 1 2 8',
		'65303': '1 2 4 4 4 4', '65306': '24 24',
		'65307': '1 1 1 1 1 2 1 1 1 1 1 1', '65317': '1 1 2 16 6 2 2 1 2 2',
		'65318': '1 1 1 4 4 2 1 2 1 1 2 2 2', '65319': '16 1 25 1 25 2',
		'65321': '1 2 2 2 2 2 4', '65322': '1 2 2 1 16 6 16 1',
		'65323': '1 1 4 4 4 4 4 4 4 4 4 4 16 6 1',
		'65324': '1 2 4 4 2 2 2 4 4 4 4 2', '65325': '1 2 4 4 4 4 4 4',
		'65326': '24', '65330': '1 2 2 1 2 2 1 2 4 4 4 4',
		'65335': '1 4 4 4 4 4 4 4 4', '65376': '1 1 1', '65377': '2 2',
		'65379': '1', '65408': '2 8 1 1 1 8 4 1 20 14 1 14 8 4 1 1',
		'65499': '4 4 2 2 2 8 4 8'
	} }
};

/* the variant of a shared class for @profile, or null for a class without any */
export function variant_for(class_id, profile) {
	let vendor = vendor_layouts[profile], sizes = vendor?.sizes[class_id];
	let list = variants[class_id];

	if (sizes)
		return { vendor: vendor.vendor, attrs: numbered(map(split(sizes, ' '), (n) => int(n))) };
	if (!list)
		return null;
	for (let v in list)
		if (v.profiles && profile in v.profiles)
			return v;
	for (let v in list)
		if (!v.profiles)
			return v;
	return null;
}

/* the vendor a shared class belongs to under @profile, or null */
export function vendor_of(class_id, profile) {
	return variant_for(class_id, profile)?.vendor;
}

export const actions = {
	'4': 'Create', '6': 'Delete', '8': 'Set', '9': 'Get',
	'11': 'Get all alarms', '12': 'Get all alarms next', '13': 'MIB upload',
	'14': 'MIB upload next', '15': 'MIB reset', '16': 'Alarm', '17': 'AVC',
	'18': 'Test', '19': 'Start SW download', '20': 'Download section',
	'21': 'End SW download', '22': 'Activate image', '23': 'Commit image',
	'24': 'Synchronize time', '25': 'Reboot', '26': 'Get next',
	'27': 'Test result', '28': 'Get current data', '29': 'Set table'
};

export const results = {
	'0': 'success', '1': 'processing error', '2': 'not supported',
	'3': 'parameter error', '4': 'unknown ME', '5': 'unknown instance',
	'6': 'device busy', '7': 'instance exists', '9': 'attribute(s) failed'
};

export function vendor_class(class_id) {
	return (class_id >= 240 && class_id <= 255) ||
	       (class_id >= 30000 && class_id <= 30999) || class_id >= 65280;
}

/*
 * The classes of the datapath, whose values name neither the subscriber nor the
 * equipment. The values of any other class do not belong in a public report.
 */
const datapath_classes = {
	'2': true, '5': true, '7': true, '11': true, '45': true, '47': true, '78': true, '84': true,
	'130': true, '131': true, '171': true, '262': true, '263': true, '264': true,
	'266': true, '268': true, '277': true, '278': true, '280': true, '281': true,
	'309': true, '310': true, '311': true, '329': true
};

export function shareable(class_id) {
	return exists(datapath_classes, `${class_id}`);
}

export function class_name(class_id) {
	let c = classes[class_id];

	return c ? c[0] : (vendor_class(class_id) ? `vendor ME ${class_id}` : `ME ${class_id}`);
}

export function bytes(hexstr) {
	let out = [];

	for (let i = 0; i + 1 < length(hexstr); i += 2)
		push(out, hex(substr(hexstr, i, 2)));
	return out;
}

function be(b, at, len) {
	let n = 0;

	for (let i = 0; i < len; i++)
		n = n * 256 + (b[at + i] ?? 0);
	return n;
}

function hexstr(b, at, len) {
	let s = '';

	for (let i = 0; i < len; i++)
		s += sprintf('%02x', b[at + i] ?? 0);
	return s;
}

function text(b, at, len) {
	let s = '';

	for (let i = 0; i < len; i++) {
		let c = b[at + i] ?? 0;

		if (!c)
			break;
		s += (c >= 0x20 && c < 0x7f) ? chr(c) : '.';
	}
	return trim(s);
}

export function serial(b, at) {
	return text(b, at, 4) + uc(hexstr(b, at + 4, 4));
}

/* Priority 8 in a filter is "don't care", 14 a default rule, 15 no tag. */
function tag(pbit, vid, tpid, treatment) {
	if (pbit == 15)
		return treatment ? '-' : 'untagged';
	if (!treatment && pbit == 14)
		return 'default';

	let p = (pbit == 8) ? (treatment ? 'inner' : '*') :
		(pbit == 9) ? 'outer' : (pbit == 10) ? 'dscp' : pbit;
	let v = (vid == 4096) ? (treatment ? 'inner' : '*') :
		(vid == 4097) ? 'outer' : vid;

	return `${v}/p${p}` + (tpid ? `/t${tpid}` : '');
}

/* G.988 9.3.13 received frame VLAN tagging operation table row. */
export function ext_vlan_rule(b, at) {
	let w = map([ 0, 4, 8, 12 ], (o) => be(b, at + o, 4));
	let ethertypes = [ '*', 'IPoE', 'PPPoE', 'ARP', 'IPv6' ];

	return sprintf('[%s %s %s] -> pop %d push [%s %s]',
		tag(w[0] >> 28, (w[0] >> 15) & 0x1fff, (w[0] >> 12) & 7),
		tag(w[1] >> 28, (w[1] >> 15) & 0x1fff, (w[1] >> 12) & 7),
		ethertypes[w[1] & 15] ?? `eth${w[1] & 15}`, w[2] >> 30,
		tag((w[2] >> 16) & 15, (w[2] >> 3) & 0x1fff, w[2] & 7, true),
		tag((w[3] >> 16) & 15, (w[3] >> 3) & 0x1fff, w[3] & 7, true));
}

/* G.988: a row whose treatment words are all ones deletes its filter. */
export function ext_vlan_rule_deleted(b, at) {
	for (let i = 8; i < 16; i++)
		if (b[at + i] != 0xff)
			return false;
	return true;
}

function value(class_id, spec, b, at) {
	let size = spec[1], format = spec[3];

	if (class_id == 171 && spec[0] == 'rule')
		return ext_vlan_rule(b, at);
	if (class_id == 84 && spec[0] == 'filter_list') {
		let vids = [];

		for (let i = 0; i < 12; i++) {
			let tci = be(b, at + 2 * i, 2);

			if (tci)
				push(vids, `${tci & 0xfff}/p${tci >> 13}`);
		}
		return length(vids) ? join(',', vids) : '-';
	}
	switch (format) {
	case 'str':
		return `"${text(b, at, size)}"`;
	case 'secret':
		return text(b, at, size) == '' ? '""' : '<redacted>';
	case 'sn':
		return serial(b, at);
	case 'mac':
		return join(':', map([ 0, 1, 2, 3, 4, 5 ], (i) => hexstr(b, at + i, 1)));
	case 'ip':
		return join('.', map([ 0, 1, 2, 3 ], (i) => b[at + i] ?? 0));
	case 'hex':
		return '0x' + hexstr(b, at, size);
	default:
		if (type(format) == 'object') {
			let n = be(b, at, size);

			return format[n] != null ? `${n}(${format[n]})` : n;
		}
		return size > 4 ? '0x' + hexstr(b, at, size) : be(b, at, size);
	}
}

/*
 * Split attribute values packed in mask order (attribute 1 is bit 15).
 * A table attribute carries one row in a Set, and its 4-byte size in a Get
 * response (get_response). Returns { attrs, complete }.
 */
export function attributes(class_id, mask, b, at, end, get_response) {
	let c = classes[class_id], out = [];

	if (!mask)
		return { attrs: out, complete: true };
	if (!c) {
		push(out, { name: sprintf('mask 0x%04x', mask), value: '0x' + hexstr(b, at, end - at) });
		return { attrs: out, complete: false };
	}
	for (let i = 0; i < 16; i++) {
		if (!(mask & (0x8000 >> i)))
			continue;

		let spec = c[1][i];

		if (!spec) {
			push(out, { name: `attr_${i + 1}`, value: '0x' + hexstr(b, at, end - at) });
			return { attrs: out, complete: false };
		}
		let size = (get_response && index(spec[2] ?? '', 't') >= 0) ? 4 : spec[1];

		if (at + size > end) {
			push(out, { name: spec[0], value: '(truncated)' });
			return { attrs: out, complete: false };
		}
		push(out, { name: spec[0], index: i + 1, value: (size == spec[1]) ?
			    value(class_id, spec, b, at) : `table ${be(b, at, size)} bytes`,
			    at, size });
		at += size;
	}
	return { attrs: out, complete: true };
}

/* The attribute mask of a Create: every set-by-create attribute. */
export function create_mask(class_id) {
	let c = classes[class_id], mask = 0;

	if (!c)
		return null;
	for (let i, spec in c[1])
		if (index(spec[2] ?? '', 'c') >= 0)
			mask |= 0x8000 >> i;
	return mask;
}

export function mask_names(class_id, mask) {
	let c = classes[class_id], names = [];

	for (let i = 0; i < 16; i++)
		if (mask & (0x8000 >> i))
			push(names, c?.[1]?.[i]?.[0] ?? `attr_${i + 1}`);
	return join(',', names);
}

/*
 * One OMCI PDU as omcid traced it: baseline (device id 0x0a, 32 bytes of
 * contents) or extended (0x0b, explicit length). The trailer is ignored.
 */
export function omci_pdu(hexdata) {
	let b = bytes(hexdata);

	if (length(b) < 8)
		return null;

	let mt = b[2], extended = b[3] == 0x0b;
	let p = {
		tci: be(b, 0, 2), mt, db: !!(mt & 0x80), ar: !!(mt & 0x40),
		ak: !!(mt & 0x20), action: mt & 0x1f, extended,
		class_id: be(b, 4, 2), entity: be(b, 6, 2), b
	};

	p.at = extended ? 10 : 8;
	p.end = extended ? min(10 + be(b, 8, 2), length(b)) : min(40, length(b));
	return p;
}

export function action_name(action) {
	return actions[action] ?? `action ${action}`;
}

export function result_name(r) {
	return results[r] ?? `result ${r}`;
}

/* ---- PLOAM, G.984.3 ---- */

const ploam_down = {
	'1': 'Upstream_Overhead', '2': 'Serial_Number_Mask', '3': 'Assign_ONU-ID',
	'4': 'Ranging_Time', '5': 'Deactivate_ONU-ID', '6': 'Disable_Serial_Number',
	'7': 'Configure_VP/VC',
	'8': 'Encrypted_Port-ID', '9': 'Request_Password', '10': 'Assign_Alloc-ID',
	'11': 'No_Message', '12': 'POPUP', '13': 'Request_Key',
	'14': 'Configure_Port-ID', '15': 'PEE', '16': 'Change_Power_Level',
	'17': 'PST', '18': 'BER_Interval', '19': 'Key_Switching_Time',
	'20': 'Extended_Burst_Length', '21': 'PON-ID', '22': 'Swift_POPUP',
	'23': 'Ranging_Adjustment', '24': 'Sleep_Allow',
	'129': 'Disable_Serial_Number (vendor)'
};

const ploam_up = {
	'1': 'Serial_Number_ONU', '2': 'Password', '3': 'Dying_Gasp',
	'4': 'No_Message', '5': 'Encryption_Key', '6': 'PEE', '7': 'PST',
	'8': 'REI', '9': 'Acknowledge', '10': 'Sleep_Request'
};

export function ploam_name(down, id) {
	return (down ? ploam_down : ploam_up)[id] ?? sprintf('unknown 0x%02x', id);
}

function port_id(d, at) {
	return (d[at] << 4) | (d[at + 1] >> 4);
}

/* A record's PLOAM: ONU-ID, message ID, 10 data bytes (and CRC). */
export function ploam(down, hexdata) {
	let b = bytes(hexdata);

	/* An all-zero record is a ring slot that was never filled. */
	if (length(b) < 12 || !length(filter(b, (x) => x)))
		return null;

	let onu = b[0], id = b[1], d = slice(b, 2, 12), info = '';

	if (down) {
		switch (id) {
		case 3: info = `onu-id ${d[0]} sn ${serial(d, 1)}`; break;
		case 4: info = `EqD ${be(d, 1, 4)} bits${d[0] & 1 ? ' (protection path)' : ''}`; break;
		case 6: info = `${d[0] == 0xff ? 'disable' : d[0] == 0x0f ? 'enable all' : 'enable'} sn ${serial(d, 1)}`; break;
		case 8: info = `port ${port_id(d, 1)} ${d[0] & 1 ? 'encrypted' : 'clear'}`; break;
		case 10: info = `alloc ${port_id(d, 0)} type ${d[2] == 255 ? 'deallocate' : d[2] == 1 ? 'GEM' : d[2]}`; break;
		case 14: info = `port ${port_id(d, 1)} ${d[0] & 1 ? 'activate' : 'deactivate'}`; break;
		case 18: info = `${be(d, 0, 4)} frames`; break;
		case 19: info = `superframe ${be(d, 0, 4)}`; break;
		case 21: info = `type ${d[0]} pon-id 0x${hexstr(d, 1, 7)}`; break;
		}
	} else {
		switch (id) {
		case 1: info = `sn ${serial(d, 0)}`; break;
		case 2: info = '<redacted>'; break;
		case 5: info = `key index ${d[0]} fragment ${d[1]}`; break;
		case 8: info = `${be(d, 0, 4)} BIP errors, seq ${d[4] >> 4}`; break;
		case 9: info = `acks ${ploam_name(true, d[0])}`; break;
		}
	}
	return { onu, id, name: ploam_name(down, id), info };
}
