'use strict';
'require baseclass';

/*
 * What the managed entities of ITU-T G.988 and their attributes do, in plain
 * words. The attribute names are those of omci/mib.uc and omci/g988.uc.
 */

var classes = {
	2: _('A counter that shows whether the OLT and the ONU hold the same MIB. The OLT compares it with its own copy, and resets and provisions the ONU again when the two differ.'),
	5: _('A slot of the ONU. A slot is real in a modular ONU; in others it only groups ports. The high byte of an entity ID on the LAN side is the slot number.'),
	6: _('What is plugged into the slot with the same number: the type of the ports, how many there are, and who made it. The OLT uses it to find out which services the ONU can carry.'),
	7: _('One of the two firmware images of the ONU. The OLT reads the version here, and can replace, activate and commit an image. The version is what this ONU reports, not the OpenWrt version.'),
	11: _('A physical Ethernet port on the LAN side. The OLT can lock it, limit its frame size, or set its speed. The low byte of the entity ID is the port number.'),
	24: _('Error counters of an Ethernet port, collected in intervals of 15 minutes.'),
	45: _('A bridge inside the ONU. Bridge ports (class 47) connect LAN ports and GEM ports to it.'),
	46: _('The current state of a bridge: its address, root and number of ports. The ONU writes it and the OLT only reads it.'),
	47: _('Connects something to a bridge: a LAN port or the VEIP on one side, and an 802.1p mapper or a GEM port on the other. A VLAN filter with the same entity ID applies to this port.'),
	48: _('The spanning tree state of a bridge port.'),
	49: _('MAC addresses that a bridge port blocks or forwards.'),
	50: _('The MAC addresses that a bridge port has learned.'),
	51: _('Counters of a bridge, collected in intervals of 15 minutes.'),
	52: _('Counters of a bridge port, collected in intervals of 15 minutes.'),
	53: _('An analogue telephone port.'),
	58: _('Echo cancellation, jitter buffer and other voice settings of a telephone port.'),
	78: _('The older and simpler way to add, change or remove a VLAN tag at a LAN port. Extended VLAN tagging (class 171) has replaced it.'),
	79: _('Blocks whole protocols on a bridge port, such as ARP or IPv4 multicast.'),
	84: _('The VLANs that may pass a bridge port. It belongs to the bridge port (class 47) with the same entity ID. This is the usual place to find the service VLAN.'),
	89: _('More error counters of an Ethernet port, collected in intervals of 15 minutes.'),
	130: _('Sends each 802.1p priority to a GEM port. This is how the OLT separates, for example, voice from internet traffic.'),
	131: _('What the OLT says about itself: vendor, equipment and version. The interoperability profile follows the vendor.'),
	133: _('Which services the ONU switches off, and when, while it runs on a battery.'),
	134: _('An IP host inside the ONU, for management or voice. It has nothing to do with the address of your internet connection.'),
	135: _('Counters of an IP host inside the ONU, collected in intervals of 15 minutes.'),
	136: _('The TCP or UDP port of a service that runs on an IP host of the ONU.'),
	137: _('Joins the address of a server with the login data for it.'),
	138: _('Tells the ONU which voice protocol to use and how the voice service is configured.'),
	139: _('Connects a telephone port to a voice service.'),
	141: _('The state of a telephone line, such as the codec in use and the registration.'),
	142: _('The codecs and fax settings of a voice service.'),
	143: _('The RTP ports and markings of voice packets.'),
	145: _('The dial plan: which digits make a complete telephone number.'),
	146: _('Telephone features such as call waiting and caller ID.'),
	147: _('The codes a caller dials to control telephone features.'),
	148: _('A user name and password for a service of the ONU, such as voice or remote management.'),
	150: _('The SIP servers of the voice service.'),
	153: _('The SIP account of a telephone port.'),
	157: _('A text that is too long for one attribute, such as a server name.'),
	158: _('Lets the OLT send commands to the ONU for fault finding.'),
	171: _('Rules that say what happens to VLAN tags between the LAN and the PON: add, remove, change, or drop. The ONU uses the first rule that fits a frame.'),
	256: _('The ONU as a whole: vendor, version, serial number and state. The OLT reads it first to find out which ONU it is dealing with.'),
	257: _('More about the ONU: equipment ID, OMCI version, and how many queues, schedulers and GEM ports it offers. Many OLTs check the equipment ID.'),
	262: _('A container for upstream traffic. The OLT gives each one an Alloc-ID and grants bandwidth to that ID. Without a grant, nothing can be sent.'),
	263: _('The optical port of the ONU: signal levels, error thresholds, and how the ONU asks for bandwidth.'),
	264: _('What all LAN-side ports have in common, whatever their type: the state, and who manages what lies behind the port.'),
	266: _('Connects a GEM port to a bridge or an 802.1p mapper, so that Ethernet frames enter and leave the PON there.'),
	268: _('A GEM port: one channel on the fibre, with its number, direction, encryption, and the T-CONT that carries it upstream.'),
	272: _('The largest payload of a GEM frame. Larger Ethernet frames are split.'),
	273: _('Limits for performance counters. The ONU reports an alarm when a counter passes its limit.'),
	274: _('More limits for performance counters, in addition to class 273.'),
	276: _('Counters of GEM frames that could not be turned back into Ethernet frames.'),
	277: _('One queue for packets. If the highest bit of the entity ID is set, it is an upstream queue of a T-CONT. Otherwise it is a downstream queue of a LAN port.'),
	278: _('Decides which queue of a T-CONT may send next.'),
	280: _('A rate limit: the guaranteed and the maximum rate of a flow, and how much it may send at once.'),
	281: _('Receives multicast traffic, such as IPTV, from a GEM port that all ONUs share.'),
	287: _('Lists the classes and the messages that this ONU supports.'),
	288: _('Describes one class that this ONU supports.'),
	289: _('Describes one attribute of a class that this ONU supports.'),
	290: _('802.1X access control of a LAN port.'),
	296: _('More error counters of an Ethernet port, collected in intervals of 15 minutes.'),
	298: _('Limits the rate of broadcast, multicast and unknown unicast frames of a bridge.'),
	309: _('Rules for IPTV: the IGMP version, which groups are allowed, and how joins are sent to the OLT.'),
	310: _('Applies the IPTV rules of class 309 to one LAN port, and limits how much it may receive.'),
	311: _('Which multicast groups a LAN port receives now.'),
	312: _('How many errors the forward error correction has fixed, and how many it could not fix. Uncorrectable code words mean lost data.'),
	321: _('Counters of downstream frames by size, collected in intervals of 15 minutes.'),
	322: _('Counters of upstream frames by size, collected in intervals of 15 minutes.'),
	329: _('A virtual port between the part of the ONU that the OLT manages and the router part. With a router ONT, the OLT attaches the services here and not to the Ethernet ports.'),
	332: _('Mutual authentication of the ONU and the OLT, and encrypted keys.'),
	334: _('Frame counters for one bridge port or VLAN, collected in intervals of 15 minutes.'),
	336: _('Power saving: how long the ONU may switch its receiver or transmitter off.'),
	340: _('The server that manages the router part of an ONT (ACS). This ONU does not contact it.'),
	341: _('Counters of a GEM port, collected in intervals of 15 minutes.'),
	347: _('An IPv6 host inside the ONU, for management or voice.'),
	425: _('Frame counters with 64 bits for one bridge port or VLAN, collected in intervals of 15 minutes.'),
	441: _('More about the ONU: its latest restart reason and stored status snapshots.'),
	456: _('Production data of the ONU, such as the model and the serial numbers.'),
	457: _('How the ONU sets its clock.'),
	65295: _('Optical levels in the form that Nokia OLTs read.'),
	65296: _('Identity data in the form that Nokia OLTs read.'),
	65297: _('Additional settings of a LAN port, as Nokia OLTs use them.'),
	65306: _('Rate limits for upstream VLANs, as Nokia OLTs use them.'),
	65528: _('Detection of loops between LAN ports, as defined by China Telecom.'),
	65530: _('Login with a logical ONU ID (LOID), as defined by China Telecom.')
};

var intervals = _('In units of 1/256 second.');
var pointsTd = _('The rate limit (class 280) for this direction. None means no limit.');

/* By attribute, or by class and attribute where a name has several meanings. */
var fields = {
	admin_state: _('Unlocked means in service. The OLT locks a port or ONU to take it out of service.'),
	oper_state: _('Whether it works now.'),
	arc: _('Alarm reporting control. When on, the ONU holds back the alarms of this object.'),
	arc_interval: _('How many minutes the alarms are held back.'),
	vendor_id: _('Four letters that identify the manufacturer.'),
	equipment_id: _('The model name.'),
	version: _('The version as reported to the OLT.'),
	mac_learning_depth: _('How many MAC addresses may be learned. 0 means no limit.'),
	spanning_tree: _('Whether the spanning tree protocol is on. It prevents loops between bridges.'),
	interval_end_time: _('The number of the last complete interval of 15 minutes.'),
	threshold_data: _('The limits (class 273) for these counters. None means no alarms.'),
	bridged_or_ip: _('0: the port is bridged. 1: the port is routed. 2: as the circuit pack says.'),
	gal_profile: _('The GEM payload size (class 272).'),

	'2.mib_data_sync': _('Goes up by one with every change by the OLT, from 1 to 255 and back to 1. 0 follows a MIB reset.'),
	'5.actual_type': _('What is in the slot now.'),
	'5.expected_type': _('What the OLT expects in the slot. 0 means nothing, 255 means anything.'),
	'5.expected_port_count': _('How many ports the OLT expects.'),
	'5.expected_equipment_id': _('The model that the OLT expects in the slot.'),
	'5.actual_equipment_id': _('The model that is in the slot now.'),
	'5.protection_profile': _('A spare circuit pack that takes over on a failure.'),
	'6.type': _('The type of the ports.'),
	'6.ports': _('How many ports it has.'),
	'6.serial': _('The serial number of the circuit pack.'),
	'6.card_configuration': _('Selects one of several modes of a circuit pack.'),
	'6.tcont_buffers': _('How many T-CONTs it has.'),
	'6.priority_queues': _('How many queues it has.'),
	'6.traffic_schedulers': _('How many schedulers it has.'),
	'7.committed': _('1: the ONU starts this image after a restart.'),
	'7.active': _('1: this image runs now.'),
	'7.valid': _('1: the image is complete and can be started.'),

	'11.expected_type': _('The port type that the OLT expects. 0 accepts what is there.'),
	'11.sensed_type': _('The port type that the ONU has found.'),
	'11.auto_detect': _('The speed that the OLT has set. 0 negotiates it automatically.'),
	'11.loopback': _('3 sends received frames back, for a line test. 0 is normal operation.'),
	'11.duplex': _('The speed and duplex mode in use now. 0 means unknown.'),
	'11.max_frame_size': _('The largest Ethernet frame in bytes. 0 is the default of the ONU.'),
	'11.dte_or_dce': _('How the port is wired. 0: DCE (MDI-X). 1: DTE (MDI). 2: automatic.'),
	'11.pause_time': _('Asks the other side to pause for this time when the buffers are full. 0 is off.'),
	'11.pppoe_filter': _('1 blocks everything except PPPoE on this port.'),
	'11.power_control': _('Whether the port supplies power over Ethernet.'),

	'45.learning': _('Whether the bridge learns MAC addresses.'),
	'45.port_bridging': _('Whether LAN ports of this bridge may talk to each other directly.'),
	'45.priority': _('The priority of this bridge in the spanning tree. The lowest value becomes the root.'),
	'45.max_age': _('How long spanning tree information stays valid.') + ' ' + intervals,
	'45.hello_time': _('How often the bridge announces itself.') + ' ' + intervals,
	'45.forward_delay': _('How long a port waits before it forwards.') + ' ' + intervals,
	'45.unknown_mac_discard': _('1 drops frames to unknown MAC addresses instead of sending them to all ports.'),
	'45.ageing_time': _('After how many seconds a MAC address is forgotten. 0 is the default of 300 seconds.'),

	'47.bridge': _('The bridge (class 45) that this port belongs to.'),
	'47.port_number': _('The number of the port on its bridge.'),
	'47.tp_type': _('What kind of object is connected.'),
	'47.tp': _('The object that is connected to the bridge.'),
	'47.priority': _('The priority of the port in the spanning tree.'),
	'47.path_cost': _('How expensive this path is for the spanning tree.'),
	'47.encapsulation': _('No longer used by G.988.'),
	'47.lan_fcs': _('No longer used by G.988.'),
	'47.mac': _('The MAC address of the port.'),
	'47.outbound_td': pointsTd,
	'47.inbound_td': pointsTd,

	'79.ipv4_mcast': _('IPv4 multicast. 0 forwards, 1 blocks.'),
	'79.ipv6_mcast': _('IPv6 multicast. 0 forwards, 1 blocks.'),
	'79.ipv4_bcast': _('IPv4 broadcast. 0 forwards, 1 blocks.'),
	'79.arp': _('ARP. 0 forwards, 1 blocks.'),
	'79.bpdu': _('Spanning tree messages. 0 forwards, 1 blocks.'),
	'79.pppoe_bcast': _('PPPoE discovery. 0 forwards, 1 blocks.'),

	'79.rarp': _('Reverse ARP. 0 forwards, 1 blocks.'),
	'79.ipx': _('Novell IPX. 0 forwards, 1 blocks.'),
	'79.netbeui': _('NetBEUI. 0 forwards, 1 blocks.'),
	'79.appletalk': _('AppleTalk. 0 forwards, 1 blocks.'),

	'84.forward_operation': _('How frames are compared with the list. With 0x10, only frames of the listed VLANs pass.'),
	'84.entries': _('How many VLANs of the list are in use.'),

	'130.tp': _('A LAN port that is connected directly, without a bridge. None means that a bridge port points here.'),
	'130.unmarked_frame_option': _('Where the priority of untagged frames comes from. 0: from DSCP. 1: the default priority.'),
	'130.default_pbit': _('The priority of untagged frames.'),
	'130.tp_type': _('What kind of object the termination point is. 0 is a bridge.'),
	'131.time_of_day': _('The clock of the OLT, if it sends one.'),
	'133.restore_power_interval': _('How many seconds the mains power must be back before the services start again.'),
	'133.shedding_status': _('Which services are switched off now.'),

	'158.command_format': _('0: text. 1: free format.'),
	'158.command': _('The last command from the OLT.'),

	'171.association_type': _('What kind of object the rules apply to.'),
	'171.associated_me': _('The object that the rules apply to.'),
	'171.max_table_size': _('How many rules fit in the table.'),
	'171.input_tpid': _('The tag type that counts as a VLAN tag on received frames.'),
	'171.output_tpid': _('The tag type of the tags that the ONU adds.'),
	'171.downstream_mode': _('0 applies the rules in reverse to downstream frames. 1 leaves downstream frames as they are. Other values compare only a part of the tag.'),
	'171.dscp_to_priority': _('The VLAN priority for each of the 64 DSCP values.'),

	'256.serial': _('The serial number that the ONU registers with.'),
	'256.traffic_management': _('How the ONU orders upstream traffic. 0: priority. 1: rate. 2: both.'),
	'256.battery_backup': _('Whether the ONU monitors a backup battery.'),
	'257.omcc_version': _('Which edition of the OMCI standard the ONU follows.'),
	'257.vendor_product_code': _('A product number that the manufacturer chose.'),
	'257.security_capability': _('1: the ONU supports AES encryption.'),
	'257.security_mode': _('1: AES is used for encrypted GEM ports.'),
	'257.priority_queues': _('How many queues the ONU has in all.'),
	'257.traffic_schedulers': _('How many schedulers the ONU has in all.'),
	'257.gem_ports': _('How many GEM ports the ONU can use at once.'),

	'262.alloc_id': _('The number that the OLT grants bandwidth to. 255 or none: not in use.'),
	'262.policy': _('How the queues of this T-CONT share the bandwidth.'),
	'263.sr_indication': _('1: the ONU reports how full its queues are, so that the OLT can grant bandwidth on demand.'),
	'263.tconts': _('How many T-CONTs the ONU supports.'),
	'263.gem_block_length': _('The unit in bytes for queue reports.'),
	'263.sf_threshold': _('Signal fail alarm. A value of 5 means one bit error in 10^5 bits.'),
	'263.sd_threshold': _('Signal degrade alarm. A value of 9 means one bit error in 10^9 bits.'),
	'263.optical_signal_level': _('Received power in steps of 0.002 dB, relative to 1 mW.'),
	'263.transmit_level': _('Transmitted power in steps of 0.002 dB, relative to 1 mW.'),
	'263.lower_optical_threshold': _('Low received power alarm, in steps of -0.5 dB. 255: the ONU decides.'),
	'263.upper_optical_threshold': _('High received power alarm, in steps of -0.5 dB. 255: the ONU decides.'),
	'263.response_time': _('How many nanoseconds the ONU needs to answer the OLT.'),

	'264.management_capability': _('0: OMCI manages the port. 1: something else does. 2: both.'),
	'264.non_omci_management': _('What manages the port if it is not OMCI.'),

	'266.gem_port': _('The GEM port (class 268) that carries the traffic.'),
	'266.interworking': _('What kind of service the GEM port is connected to.'),
	'266.service_profile': _('The bridge or 802.1p mapper on the LAN side.'),
	'266.interworking_tp': _('Not used with Ethernet services.'),
	'268.port_id': _('The number of the GEM port on the fibre.'),
	'268.tcont': _('The T-CONT that carries it upstream.'),
	'268.direction': _('UNI to ANI is upstream, ANI to UNI is downstream.'),
	'268.upstream_tm': _('The queue that holds the upstream packets.'),
	'268.upstream_td': pointsTd,
	'268.downstream_queue': _('The queue that holds the downstream packets.'),
	'268.downstream_td': pointsTd,
	'268.encryption': _('0: not encrypted. 1: unicast, both directions. 2: broadcast. 3: unicast, downstream only.'),
	'272.max_gem_payload': _('In bytes.'),

	'277.queue_configuration': _('1: all queues share one buffer. 0: each queue has its own.'),
	'277.max_size': _('The largest size that the queue can have.'),
	'277.allocated_size': _('The size of the queue now.'),
	'277.related_port': _('The LAN port or T-CONT that the queue belongs to, and its priority there. 0 is the lowest.'),
	'277.scheduler': _('The scheduler that empties the queue.'),
	'277.weight': _('The share of the bandwidth with weighted round robin (WRR).'),
	'278.tcont': _('The T-CONT that it schedules.'),
	'278.parent': _('The scheduler above this one.'),
	'278.policy': _('Strict priority always serves the highest queue first. WRR gives each queue its share.'),
	'278.priority_weight': _('Its priority or share at the scheduler above.'),

	'280.cir': _('Guaranteed rate in bytes per second.'),
	'280.pir': _('Maximum rate in bytes per second.'),
	'280.cbs': _('How many bytes may be sent at once at the guaranteed rate.'),
	'280.pbs': _('How many bytes may be sent at once at the maximum rate.'),
	'280.meter_type': _('How the rate is measured. 1: RFC 4115. 2: RFC 2698.'),

	'281.gem_port': _('The GEM port (class 268) that carries the multicast traffic.'),

	'309.igmp_version': _('The protocol that IPTV receivers use to join a group.'),
	'309.igmp_function': _('0: the ONU listens only. 1: it combines the reports of all receivers. 2: it acts as an IGMP proxy.'),
	'309.immediate_leave': _('1 stops a group at once when a receiver leaves it.'),
	'309.upstream_igmp_tci': _('The VLAN and priority of IGMP messages to the OLT.'),
	'309.upstream_igmp_tag_control': _('0: keeps the tag. 1: adds the tag above. 2: replaces it. 3: replaces only the VLAN ID.'),
	'309.upstream_igmp_rate': _('How many IGMP messages per second may go to the OLT. 0 means no limit.'),
	'310.me_type': _('0: applies to a bridge port. 1: applies to an 802.1p mapper.'),
	'310.multicast_operations_profile': _('The IPTV rules (class 309) that apply.'),
	'310.max_simultaneous_groups': _('How many groups may be watched at once. 0 means no limit.'),
	'310.max_multicast_bandwidth': _('In bytes per second. 0 means no limit.'),
	'310.bandwidth_enforcement': _('1 refuses a group that would exceed the bandwidth. 0 only counts it.'),

	'312.corrected_bytes': _('Bytes that were received wrong and corrected.'),
	'312.corrected_code_words': _('Blocks that were received wrong and corrected.'),
	'312.uncorrectable_code_words': _('Blocks with too many errors to correct. Their data is lost.'),
	'312.total_code_words': _('All received blocks.'),
	'312.fec_seconds': _('Seconds with a condition that the correction could not repair.'),

	'336.power_reduction_management_capability': _('Which ways to save power the ONU supports. 0: none.'),
	'336.power_reduction_management_mode': _('Which way to save power the OLT has selected. 0: none.'),
	'336.itransinit': _('How long the ONU needs to wake up completely, in units of 125 microseconds.'),
	'336.itxinit': _('How long the transmitter needs to wake up, in units of 125 microseconds.'),
	'336.maximum_sleep_interval': _('How long the ONU may sleep at a time, in units of 125 microseconds.'),
	'336.maximum_receiver_off_interval': _('How long the receiver may be off at a time, in units of 125 microseconds.'),
	'336.minimum_aware_interval': _('How long the ONU stays awake between two sleeps, in units of 125 microseconds.'),
	'336.minimum_active_held_interval': _('How long the ONU stays fully awake at least, in units of 125 microseconds.'),

	'329.interdomain_name': _('The name of the management domain behind the port.'),
	'329.tcp_udp': _('The connection (class 136) that a protocol behind the port uses.'),
	'329.iana_port': _('The registered number of the protocol behind the port. 0 or 65535: none.'),
	'340.acs_address': _('The address of the server (class 137). 0xffff: not set.'),
	'340.associated_tag': _('The VLAN of the management traffic. 0xffff: untagged.')
};

var sheddingHelp = _('After how many seconds on battery this service is switched off. 0: never.');
var pbitHelp = _('The GEM interworking TP (class 266) for frames of this priority.');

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
