'use strict';
'require baseclass';

/*
 * What the managed entities of ITU-T G.988 and their attributes do, in plain
 * words. The attribute names are those of omci/mib.uc and omci/g988.uc.
 */

var classes = {
	2: _('Maintains the MIB data sync counter. The OLT compares this counter with its own copy during a MIB audit. If the two values differ, the OLT resets the MIB and provisions the ONU again.'),
	5: _('Represents an equipment slot, or a virtual slot of an integrated ONU. The first byte of the entity ID of a UNI is the slot number.'),
	6: _('Represents a real or virtual circuit pack in the slot with the same number: its unit type, number of ports and vendor. The OLT reads it to determine the capabilities of the ONU.'),
	7: _('Represents one of the two software image instances of the ONU. The OLT can download, activate and commit an image. The version is the one reported over OMCI, not the OpenWrt version.'),
	11: _('Represents a physical path termination point at an Ethernet UNI. The OLT can lock the port and set its maximum frame size and auto-detection configuration. The second byte of the entity ID is the port number.'),
	24: _('Performance monitoring history data of an Ethernet UNI, collected over 15-minute intervals.'),
	45: _('Represents a MAC bridge in the ONU. MAC bridge port configuration data (class 47) links UNIs and GEM ports to it.'),
	46: _('Reports the status of a MAC bridge: bridge MAC address, designated root and port count. Read-only for the OLT.'),
	47: _('Represents a port of a MAC bridge. It links the bridge to a UNI or VEIP, or to an 802.1p mapper or GEM interworking termination point. A VLAN tagging filter with the same entity ID applies to this port.'),
	48: _('Reports the spanning tree status of a MAC bridge port.'),
	49: _('The MAC address filter table of a MAC bridge port.'),
	50: _('The bridge table of a MAC bridge port, with the learned and the static MAC addresses.'),
	51: _('Performance monitoring history data of a MAC bridge, collected over 15-minute intervals.'),
	52: _('Performance monitoring history data of a MAC bridge port, collected over 15-minute intervals.'),
	53: _('Represents a physical path termination point at a POTS UNI.'),
	58: _('Voice processing parameters of a POTS UNI, such as echo cancellation and jitter buffer.'),
	78: _('Specifies the VLAN tagging operation at a UNI, upstream and downstream. The extended VLAN tagging operation (class 171) supports multiple rules.'),
	79: _('Ethertype-based filtering at a MAC bridge port, for example of ARP or IPv4 multicast.'),
	84: _('Specifies the VLAN tags that a MAC bridge port admits. It is associated with the bridge port (class 47) of the same entity ID.'),
	89: _('Additional performance monitoring history data of an Ethernet UNI, collected over 15-minute intervals.'),
	130: _('Maps the 802.1p priority of upstream frames to GEM interworking termination points, and so to GEM ports.'),
	131: _('Identifies the OLT by vendor ID, equipment ID and version. The OLT profile is selected by the vendor ID.'),
	133: _('Controls the shedding of services when the ONU runs on battery power.'),
	134: _('Configures an IPv4 host of the ONU for services such as voice or management. It is independent of the address of the subscriber.'),
	135: _('Performance monitoring history data of an IP host, collected over 15-minute intervals.'),
	136: _('Configures TCP/UDP services of an IP host: port, protocol and TOS/DSCP field.'),
	137: _('Associates a network address with the security methods required to access it.'),
	138: _('Defines the VoIP signalling protocol and the configuration method of the voice service.'),
	139: _('Associates a POTS UNI with a voice service profile and a signalling user agent.'),
	141: _('Reports the status of a VoIP line, such as the codec in use and the session type.'),
	142: _('Specifies the codec selection and the fax mode of a voice service.'),
	143: _('Configures RTP: local port range, DSCP mark and events.'),
	145: _('Defines the dial plan of a VoIP service.'),
	146: _('Defines the call features of a subscriber, such as call waiting and caller ID.'),
	147: _('Defines the feature access codes of a VoIP service.'),
	148: _('Contains the user name and password for a client authentication, for example of SIP or TR-069.'),
	150: _('Defines the SIP agent: proxy server, outbound proxy and registrar.'),
	153: _('Defines the user data of a SIP user agent, such as the user part of its address of record.'),
	157: _('Holds a character string that exceeds the size of a single attribute, such as a server name.'),
	158: _('Provides remote access of the OLT to the diagnostics of the ONU.'),
	171: _('Specifies VLAN tagging operations: add, remove, modify or discard. The table is searched in order, and the first matching rule applies to a frame.'),
	256: _('Represents the ONU as equipment: vendor ID, version, serial number and state. The OLT reads it to identify the ONU.'),
	257: _('Contains additional attributes of the ONU: equipment ID, OMCC version, and total numbers of priority queues, traffic schedulers and GEM port-IDs.'),
	262: _('Represents a transmission container (T-CONT), a logical group of traffic flows. The OLT assigns an Alloc-ID to it and grants upstream bandwidth to that Alloc-ID.'),
	263: _('Represents the access network interface of a G-PON: optical signal levels, SF and SD thresholds, and DBA reporting.'),
	264: _('Represents the common properties of a UNI, whatever its type: administrative state and management capability.'),
	266: _('Represents the point in the ONU where the GEM payload is adapted to the interworking service, such as a MAC bridge or an 802.1p mapper.'),
	268: _('Represents the termination of a GEM port on the ONU: port-ID, direction, encryption, and pointers to the T-CONT and the traffic management MEs.'),
	272: _('Defines the GEM adaptation layer for Ethernet: the maximum GEM payload size. Longer frames are fragmented.'),
	273: _('Contains threshold values for performance monitoring. A threshold crossing alert is raised when a counter exceeds its threshold.'),
	274: _('Contains further threshold values, in addition to threshold data 1 (class 273).'),
	276: _('Performance monitoring history data of a GEM interworking termination point, such as discarded frames.'),
	277: _('Specifies a priority queue. If the most significant bit of the entity ID is 1, it is an upstream queue of a T-CONT; otherwise it is a downstream queue of a UNI.'),
	278: _('Represents a traffic scheduler that controls upstream GEM packets among the priority queues of a T-CONT.'),
	280: _('Specifies traffic parameters: committed and peak information rate, and committed and peak burst size.'),
	281: _('Represents the point in the ONU where a multicast GEM port is adapted to the interworking service.'),
	287: _('Describes the managed entities and the message types that the ONU supports.'),
	288: _('Describes one managed entity class that the ONU supports.'),
	289: _('Describes one attribute of a managed entity class that the ONU supports.'),
	290: _('Configures IEEE 802.1X port-based access control of a UNI.'),
	296: _('Additional performance monitoring history data of an Ethernet UNI, collected over 15-minute intervals.'),
	298: _('Limits the rate of broadcast, multicast and unknown unicast frames of a MAC bridge.'),
	309: _('Defines the multicast policy: IGMP version and function, access control lists and upstream IGMP handling.'),
	310: _('Associates a UNI or bridge port with a multicast operations profile (class 309), with limits for groups and bandwidth.'),
	311: _('Reports the multicast groups that are currently active on a UNI.'),
	312: _('Performance monitoring history data of the downstream FEC: corrected and uncorrectable code words.'),
	321: _('Performance monitoring history data of downstream Ethernet frames by size, collected over 15-minute intervals.'),
	322: _('Performance monitoring history data of upstream Ethernet frames by size, collected over 15-minute intervals.'),
	329: _('Represents the data plane hand-off point between the OMCI-managed domain and a domain managed by other means, such as TR-069. On an HGU, the OLT links the services to it.'),
	332: _('Provides the enhanced security control: mutual authentication of ONU and OLT, and key exchange.'),
	334: _('Extended performance monitoring history data of Ethernet frames, collected over 15-minute intervals.'),
	336: _('Manages the power saving modes of the ONU, such as doze and cyclic sleep.'),
	340: _('Specifies the auto-configuration server (ACS) of a TR-069 management domain. This ONU does not contact the ACS.'),
	341: _('Performance monitoring history data of a GEM port network CTP, collected over 15-minute intervals.'),
	347: _('Configures an IPv6 host of the ONU for services such as voice or management.'),
	425: _('Extended performance monitoring history data of Ethernet frames with 64-bit counters, collected over 15-minute intervals.'),
	441: _('Contains additional attributes of the ONU: latest restart reason and status snapshots.'),
	456: _('Contains the manufacturing data of the ONU, such as model and serial numbers.'),
	457: _('Specifies the source of the time of day of the ONU.'),
	65295: _('Optical signal levels in the vendor-specific format of Nokia OLTs.'),
	65296: _('ONU identification in the vendor-specific format of Nokia OLTs.'),
	65297: _('Additional UNI attributes, specific to Nokia OLTs.'),
	65306: _('Upstream traffic limits for each VLAN, specific to Nokia OLTs.'),
	65528: _('Loop detection at the UNIs, as specified by China Telecom.'),
	65530: _('Authentication by logical ONU ID (LOID), as specified by China Telecom.')
};

var intervals = _('In units of 1/256 second.');
var pointsTd = _('Traffic descriptor (class 280) for this direction. A null pointer means no limit.');

/* By attribute, or by class and attribute where a name has several meanings. */
var fields = {
	admin_state: _('Locks or unlocks the functions of this ME. A locked ME is out of service.'),
	oper_state: _('Reports whether the ME is currently capable of performing its function.'),
	arc: _('Alarm reporting control (ARC). While ARC is active, the alarms of this ME are not reported.'),
	arc_interval: _('ARC interval, in minutes.'),
	vendor_id: _('Identifies the vendor of the equipment by 4 characters.'),
	equipment_id: _('Identifies the specific type of the ONU.'),
	version: _('Identifies the version, as reported to the OLT.'),
	mac_learning_depth: _('Maximum number of MAC addresses to be learned. 0 means no limit.'),
	spanning_tree: _('Enables the spanning tree algorithm.'),
	interval_end_time: _('Identifies the most recently finished 15-minute interval.'),
	threshold_data: _('Threshold data 1 (class 273) for these counters. A null pointer means no threshold.'),
	bridged_or_ip: _('0: MAC bridged. 1: IP router. 2: inherited from the parent circuit pack.'),
	gal_profile: _('GAL Ethernet profile (class 272), which defines the maximum GEM payload size.'),

	'2.mib_data_sync': _('Incremented by 1 with each MIB change by the OLT. After 255, the next value is 1. 0 is the value after a MIB reset.'),
	'5.actual_type': _('Actual type of the circuit pack in the slot.'),
	'5.expected_type': _('Expected type of the circuit pack, provisioned by the OLT. 0: no circuit pack. 255: plug and play.'),
	'5.expected_port_count': _('Expected number of ports, provisioned by the OLT.'),
	'5.expected_equipment_id': _('Expected equipment ID of the circuit pack, provisioned by the OLT.'),
	'5.actual_equipment_id': _('Actual equipment ID of the circuit pack.'),
	'5.protection_profile': _('Protection profile of the circuit pack.'),
	'6.type': _('Unit type of the circuit pack.'),
	'6.ports': _('Number of access ports on the circuit pack.'),
	'6.serial': _('Serial number of the circuit pack.'),
	'6.card_configuration': _('Selects the interface type of a circuit pack that supports more than one.'),
	'6.tcont_buffers': _('Total number of T-CONT buffers on the circuit pack.'),
	'6.priority_queues': _('Total number of priority queues on the circuit pack.'),
	'6.traffic_schedulers': _('Total number of traffic schedulers on the circuit pack.'),
	'7.committed': _('1: committed. The ONU loads this image at start-up.'),
	'7.active': _('1: active. The ONU currently runs this image.'),
	'7.valid': _('1: valid. The integrity of the image has been verified.'),

	'11.expected_type': _('Expected type of the UNI, provisioned by the OLT. 0: autosense.'),
	'11.sensed_type': _('Sensed type of the UNI.'),
	'11.auto_detect': _('Auto-detection configuration: speed and duplex mode set by the OLT. 0: auto-negotiation.'),
	'11.loopback': _('Ethernet loopback configuration. 0: no loopback. 3: loopback at the PHY.'),
	'11.duplex': _('Configuration indication: current speed and duplex mode. 0: unknown.'),
	'11.max_frame_size': _('Maximum frame size, in bytes. 0: default of the ONU.'),
	'11.dte_or_dce': _('Physical wiring. 0: DCE (MDI-X). 1: DTE (MDI). 2: automatic selection.'),
	'11.pause_time': _('Pause time requested from the subscriber equipment under congestion. 0: no pause frames.'),
	'11.pppoe_filter': _('PPPoE filter. 1: all frames other than PPPoE are discarded. 0: all frames are accepted.'),
	'11.power_control': _('Power over Ethernet (PoE) function of the port.'),

	'45.learning': _('Enables the learning function of the bridge.'),
	'45.port_bridging': _('Enables bridging between the UNI ports of this bridge.'),
	'45.priority': _('Bridge priority in the spanning tree. The bridge with the lowest value becomes the root.'),
	'45.max_age': _('Maximum age of received spanning tree information.') + ' ' + intervals,
	'45.hello_time': _('Interval between the hello messages of the bridge.') + ' ' + intervals,
	'45.forward_delay': _('Forward delay of the bridge when it acts as the root.') + ' ' + intervals,
	'45.unknown_mac_discard': _('1: frames with unknown destination MAC addresses are discarded. 0: they are forwarded to all permitted ports.'),
	'45.ageing_time': _('Ageing time of dynamic filtering entries, in seconds. 0: the default of 300 s.'),

	'47.bridge': _('MAC bridge service profile (class 45) of this port.'),
	'47.port_number': _('Bridge port number.'),
	'47.tp_type': _('Type of the associated termination point.'),
	'47.tp': _('Termination point associated with this bridge port.'),
	'47.priority': _('Priority of the port in the spanning tree.'),
	'47.path_cost': _('Path cost contribution of the port in the spanning tree.'),
	'47.encapsulation': _('Deprecated by ITU-T G.988.'),
	'47.lan_fcs': _('Deprecated by ITU-T G.988.'),
	'47.mac': _('MAC address of the port.'),
	'47.outbound_td': pointsTd,
	'47.inbound_td': pointsTd,

	'79.ipv4_mcast': _('IPv4 multicast filtering. 0: forward. 1: filter.'),
	'79.ipv6_mcast': _('IPv6 multicast filtering. 0: forward. 1: filter.'),
	'79.ipv4_bcast': _('IPv4 broadcast filtering. 0: forward. 1: filter.'),
	'79.arp': _('ARP filtering. 0: forward. 1: filter.'),
	'79.bpdu': _('BPDU filtering. 0: forward. 1: filter.'),
	'79.pppoe_bcast': _('PPPoE broadcast filtering. 0: forward. 1: filter.'),

	'79.rarp': _('RARP filtering. 0: forward. 1: filter.'),
	'79.ipx': _('IPX filtering. 0: forward. 1: filter.'),
	'79.netbeui': _('NetBEUI filtering. 0: forward. 1: filter.'),
	'79.appletalk': _('AppleTalk filtering. 0: forward. 1: filter.'),

	'84.forward_operation': _('Forward operation of the filter. With 0x10, only tagged frames whose VID is in the list are forwarded.'),
	'84.entries': _('Number of valid entries in the VLAN filter list.'),

	'130.tp': _('UNI associated with the mapper when no bridge is used. A null pointer means that a bridge port refers to the mapper.'),
	'130.unmarked_frame_option': _('Handling of untagged frames. 0: priority derived from DSCP. 1: default P-bit assumption.'),
	'130.default_pbit': _('Default 802.1p priority of untagged frames.'),
	'130.tp_type': _('Type of the termination point. 0: MAC bridge.'),
	'131.time_of_day': _('Time of day information of the OLT, if provided.'),
	'133.restore_power_interval': _('Restore power timer reset interval, in seconds: the delay after the return of external power before services are restored.'),
	'133.shedding_status': _('Shedding status: the services that are currently shut down.'),

	'158.command_format': _('Mode. 0: ASCII string. 1: free format.'),
	'158.command': _('Last command received from the OLT.'),

	'171.association_type': _('Association type: the ME type to which the table applies.'),
	'171.associated_me': _('ME instance to which the table applies.'),
	'171.max_table_size': _('Maximum number of entries in the received frame VLAN tagging operation table.'),
	'171.input_tpid': _('Input TPID: the TPID recognised in received frames.'),
	'171.output_tpid': _('Output TPID: the TPID of the tags added by the ONU.'),
	'171.downstream_mode': _('Downstream mode. 0: the inverse of the upstream operation. 1: no operation. Other values match only part of the tag.'),
	'171.dscp_to_priority': _('Mapping of the 64 DSCP values to 802.1p priorities.'),

	'256.serial': _('Serial number of the ONU, used in the activation.'),
	'256.traffic_management': _('Upstream traffic management. 0: priority controlled. 1: rate controlled. 2: priority and rate controlled.'),
	'256.battery_backup': _('Backup battery monitoring.'),
	'257.omcc_version': _('Version of the OMCC protocol used by the ONU.'),
	'257.vendor_product_code': _('Vendor-specific product code of the ONU.'),
	'257.security_capability': _('Security capability. 1: AES encryption of the downstream payload.'),
	'257.security_mode': _('Security mode. 1: AES-128.'),
	'257.priority_queues': _('Total number of upstream priority queues not associated with a circuit pack.'),
	'257.traffic_schedulers': _('Total number of traffic schedulers not associated with a circuit pack.'),
	'257.gem_ports': _('Total number of GEM port-IDs supported by the ONU.'),

	'262.alloc_id': _('Alloc-ID assigned to this T-CONT. 255 or none: not assigned.'),
	'262.policy': _('Scheduling policy among the priority queues of the T-CONT.'),
	'263.sr_indication': _('SR indication. 1: the ONU supports status reporting DBA.'),
	'263.tconts': _('Total number of T-CONTs supported on this ANI.'),
	'263.gem_block_length': _('GEM block length: granularity of the queue occupancy report for DBA, in bytes.'),
	'263.sf_threshold': _('Signal fail (SF) threshold. The value x stands for a bit error rate of 10^-x.'),
	'263.sd_threshold': _('Signal degrade (SD) threshold. The value x stands for a bit error rate of 10^-x.'),
	'263.optical_signal_level': _('Received downstream optical power, in dBm with a granularity of 0.002 dB.'),
	'263.transmit_level': _('Mean optical launch power, in dBm with a granularity of 0.002 dB.'),
	'263.lower_optical_threshold': _('Lower optical threshold for the low received optical power alarm, in units of -0.5 dBm. 255: internal policy of the ONU.'),
	'263.upper_optical_threshold': _('Upper optical threshold for the high received optical power alarm, in units of -0.5 dBm. 255: internal policy of the ONU.'),
	'263.response_time': _('ONU response time, in nanoseconds.'),

	'264.management_capability': _('Management capability. 0: OMCI only. 1: non-OMCI only. 2: both.'),
	'264.non_omci_management': _('Non-OMCI management ME of this port.'),

	'266.gem_port': _('GEM port network CTP (class 268) of this termination point.'),
	'266.interworking': _('Interworking option: the type of non-GEM function.'),
	'266.service_profile': _('Service profile: MAC bridge or 802.1p mapper.'),
	'266.interworking_tp': _('Not used for Ethernet services.'),
	'268.port_id': _('Port-ID of the GEM port.'),
	'268.tcont': _('T-CONT that carries the upstream traffic of this GEM port.'),
	'268.direction': _('Direction of the GEM port. UNI-to-ANI: upstream. ANI-to-UNI: downstream.'),
	'268.upstream_tm': _('Priority queue for the upstream traffic.'),
	'268.upstream_td': pointsTd,
	'268.downstream_queue': _('Priority queue for the downstream traffic.'),
	'268.downstream_td': pointsTd,
	'268.encryption': _('Encryption key ring. 0: no encryption. 1: unicast, both directions. 2: broadcast. 3: unicast, downstream only.'),
	'272.max_gem_payload': _('Value in bytes.'),

	'277.queue_configuration': _('Queue configuration option. 0: individual buffer for each queue. 1: common buffer of all queues.'),
	'277.max_size': _('Maximum size of the queue.'),
	'277.allocated_size': _('Allocated size of the queue.'),
	'277.related_port': _('Related port: slot and port of the UNI, or T-CONT, and the priority of the queue. 0: lowest priority.'),
	'277.scheduler': _('Traffic scheduler associated with this queue.'),
	'277.weight': _('Weight for weighted round robin (WRR) scheduling.'),
	'278.tcont': _('T-CONT associated with this traffic scheduler.'),
	'278.parent': _('Superior traffic scheduler, if the schedulers are cascaded.'),
	'278.policy': _('Scheduling policy: strict priority or weighted round robin (WRR).'),
	'278.priority_weight': _('Priority for strict priority scheduling, or weight for WRR scheduling.'),

	'280.cir': _('Committed information rate (CIR), in bytes per second.'),
	'280.pir': _('Peak information rate (PIR), in bytes per second.'),
	'280.cbs': _('Committed burst size (CBS), in bytes.'),
	'280.pbs': _('Peak burst size (PBS), in bytes.'),
	'280.meter_type': _('Meter type. 1: RFC 4115. 2: RFC 2698.'),

	'281.gem_port': _('GEM port network CTP (class 268) of the multicast traffic.'),

	'309.igmp_version': _('IGMP version supported by the profile.'),
	'309.igmp_function': _('IGMP function. 0: transparent snooping. 1: snooping with proxy reporting. 2: IGMP proxy.'),
	'309.immediate_leave': _('Immediate leave function. 1: enabled.'),
	'309.upstream_igmp_tci': _('Upstream IGMP TCI: VLAN ID and priority of upstream IGMP messages.'),
	'309.upstream_igmp_tag_control': _('Upstream IGMP tag control. 0: pass transparently. 1: add a tag. 2: replace the TCI. 3: replace the VLAN ID only.'),
	'309.upstream_igmp_rate': _('Maximum rate of upstream IGMP messages per second. 0: no limit.'),
	'310.me_type': _('ME type. 0: MAC bridge port configuration data. 1: 802.1p mapper service profile.'),
	'310.multicast_operations_profile': _('Multicast operations profile (class 309) of this subscriber.'),
	'310.max_simultaneous_groups': _('Maximum number of simultaneous multicast groups. 0: no limit.'),
	'310.max_multicast_bandwidth': _('Maximum multicast bandwidth, in bytes per second. 0: no limit.'),
	'310.bandwidth_enforcement': _('Bandwidth enforcement. 1: a join that exceeds the maximum multicast bandwidth is denied. 0: it is only counted.'),

	'312.corrected_bytes': _('Bytes corrected by the FEC function.'),
	'312.corrected_code_words': _('Code words corrected by the FEC function.'),
	'312.uncorrectable_code_words': _('Code words that the FEC function could not correct.'),
	'312.total_code_words': _('Total number of received code words.'),
	'312.fec_seconds': _('Seconds with at least one uncorrectable FEC code word.'),

	'336.power_reduction_management_capability': _('Power reduction management capability of the ONU. 0: none.'),
	'336.power_reduction_management_mode': _('Power reduction management mode enabled by the OLT. 0: none.'),
	'336.itransinit': _('Full transceiver initialization time, in units of 125 µs.'),
	'336.itxinit': _('Transmitter initialization time, in units of 125 µs.'),
	'336.maximum_sleep_interval': _('Maximum sleep interval, in units of 125 µs.'),
	'336.maximum_receiver_off_interval': _('Maximum receiver-off interval, in units of 125 µs.'),
	'336.minimum_aware_interval': _('Minimum aware interval, in units of 125 µs.'),
	'336.minimum_active_held_interval': _('Minimum active held interval, in units of 125 µs.'),

	'329.interdomain_name': _('Name of the interdomain.'),
	'329.tcp_udp': _('TCP/UDP configuration data (class 136) of the non-OMCI management protocol.'),
	'329.iana_port': _('IANA-assigned port of the non-OMCI management protocol. 0 or 65535: not specified.'),
	'340.acs_address': _('Network address (class 137) of the server. 0xffff: null pointer.'),
	'340.associated_tag': _('TCI of the management traffic. 0xffff: untagged.')
};

var sheddingHelp = _('Shedding interval, in seconds: the delay between loss of external power and shutdown of this service. 0: disabled.');
var pbitHelp = _('GEM interworking termination point (class 266) for this 802.1p priority.');

/* Which class a pointer attribute names, and by its type where it has several. */
var terminationPoints = { 1: 11, 3: 130, 4: 134, 5: 266, 6: 281, 11: 329 };
var associations = { 0: 47, 1: 130, 2: 11, 3: 134, 5: 266, 6: 281, 10: 329 };
var services = { 1: 45, 5: 130 };

function by(table, field) {
	return function(f) { return table[parseInt(f[field], 10)]; };
}

var pointers = {
	47: { bridge: 45, tp: by(terminationPoints, 'tp_type'), outbound_td: 280, inbound_td: 280 },
	130: {},
	171: { associated_me: by(associations, 'association_type') },
	264: { non_omci_management: 329 },
	266: { gem_port: 268, service_profile: by(services, 'interworking'), gal_profile: 272 },
	268: { tcont: 262, upstream_tm: 277, upstream_td: 280, downstream_queue: 277, downstream_td: 280 },
	277: { scheduler: 278 },
	278: { tcont: 262, parent: 278 },
	281: { gem_port: 268, gal_profile: 272 },
	310: { multicast_operations_profile: 309 },
	329: { tcp_udp: 136 },
	340: { acs_address: 137 }
};

for (var p = 0; p < 8; p++)
	pointers[130]['pbit%d_iwtp'.format(p)] = 266;

return baseclass.extend({
	/* What the class does, or null. */
	forClass: function(id) {
		return classes[id] || null;
	},

	/* What the attribute does, or null. */
	forField: function(id, name) {
		if (id == 130 && /^pbit\d_iwtp$/.test(name))
			return pbitHelp;
		if (id == 133 && /_interval$/.test(name) && !fields['133.' + name])
			return sheddingHelp;
		return fields[id + '.' + name] || fields[name] || null;
	},

	/* The class that attribute @name of @object points to, or null. */
	target: function(object, name) {
		var to = (pointers[object.class_id] || {})[name];

		return (typeof(to) == 'function' ? to(object.fields || {}) : to) || null;
	}
});
