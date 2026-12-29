// SPDX-License-Identifier: GPL-2.0-only
/*
 * OMCI managed entity catalogue and attribute descriptors
 */

#ifdef __KERNEL__
#include <linux/errno.h>
#include <linux/string.h>
#else
#include <errno.h>
#include <string.h>
#endif

#include "me.h"

#define OMCI_ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))

struct omci_class_name {
	__u16 class_id;
	const char *name;
};

static const struct omci_class_name omci_classes[] = {
	{ 1, "ONT" },
	{ 2, "ONU data" },
	{ 3, "PON IF line cardholder" },
	{ 4, "PON IF line card" },
	{ 5, "Cardholder" },
	{ 6, "Circuit pack" },
	{ 7, "Software image" },
	{ 8, "UNI" },
	{ 9, "TC adapter" },
	{ 10, "Physical path termination point ATM UNI" },
	{ 11, "Physical path termination point Ethernet UNI" },
	{ 12, "Physical path termination point CES UNI" },
	{ 13, "Logical N x 64 kbit/s sub-port connection termination point (CTP)" },
	{ 14, "Interworking VCC termination point" },
	{ 15, "AAL 1 profile" },
	{ 16, "AAL 5 profile" },
	{ 17, "AAL 1 protocol monitoring history data" },
	{ 18, "AAL 5 performance monitoring history data" },
	{ 19, "AAL 2 profile" },
	{ 20, "Intentionally left blank" },
	{ 21, "CES service profile" },
	{ 22, "Reserved" },
	{ 23, "CES physical interface performance monitoring history data" },
	{ 24, "Ethernet performance monitoring history data" },
	{ 25, "VP network CTP" },
	{ 26, "ATM VP cross-connection" },
	{ 27, "Priority queue" },
	{ 28, "DBR/CBR traffic descriptor" },
	{ 29, "UBR traffic descriptor" },
	{ 30, "SBR1/VBR1 traffic descriptor" },
	{ 31, "SBR2/VBR2 traffic descriptor" },
	{ 32, "SBR3/VBR3 traffic descriptor" },
	{ 33, "ABR traffic descriptor" },
	{ 34, "GFR traffic descriptor" },
	{ 35, "ABT/DT/IT traffic descriptor" },
	{ 36, "UPC disagreement monitoring history data" },
	{ 37, "Intentionally left blank" },
	{ 38, "ANI" },
	{ 39, "PON TC adapter" },
	{ 40, "PON physical path termination point" },
	{ 41, "TC adapter protocol monitoring history data" },
	{ 42, "Threshold data" },
	{ 43, "Operator specific" },
	{ 44, "Vendor specific" },
	{ 45, "MAC bridge service profile" },
	{ 46, "MAC bridge configuration data" },
	{ 47, "MAC bridge port configuration data" },
	{ 48, "MAC bridge port designation data" },
	{ 49, "MAC bridge port filter table data" },
	{ 50, "MAC bridge port bridge table data" },
	{ 51, "MAC bridge performance monitoring history data" },
	{ 52, "MAC bridge port performance monitoring history data" },
	{ 53, "Physical path termination point POTS UNI" },
	{ 54, "Voice CTP" },
	{ 55, "Voice PM history data" },
	{ 56, "AAL2 PVC profile" },
	{ 57, "AAL2 CPS protocol monitoring history data" },
	{ 58, "Voice service profile" },
	{ 59, "LES service profile" },
	{ 60, "AAL2 SSCS parameter profile 1" },
	{ 61, "AAL2 SSCS parameter profile 2" },
	{ 62, "VP performance monitoring history data" },
	{ 63, "Traffic scheduler" },
	{ 64, "T-CONT buffer" },
	{ 65, "UBR+ traffic descriptor" },
	{ 66, "AAL2 SSCS protocol monitoring history data" },
	{ 67, "IP port configuration data" },
	{ 68, "IP router service profile" },
	{ 69, "IP router configuration data" },
	{ 70, "IP router performance monitoring history data 1" },
	{ 71, "IP router performance monitoring history data 2" },
	{ 72, "ICMP performance monitoring history data 1" },
	{ 73, "ICMP performance monitoring history data 2" },
	{ 74, "IP route table" },
	{ 75, "IP static routes" },
	{ 76, "ARP service profile" },
	{ 77, "ARP configuration data" },
	{ 78, "VLAN tagging operation configuration data" },
	{ 79, "MAC bridge port filter pre-assign table" },
	{ 80, "Physical path termination point ISDN UNI" },
	{ 81, "Reserved" },
	{ 82, "Physical path termination point video UNI" },
	{ 83, "Physical path termination point LCT UNI" },
	{ 84, "VLAN tagging filter data" },
	{ 85, "ONU" },
	{ 86, "ATM VC cross-connection" },
	{ 87, "VC network CTP" },
	{ 88, "VC PM history data" },
	{ 89, "Ethernet performance monitoring history data 2" },
	{ 90, "Physical path termination point video ANI" },
	{ 91, "Physical path termination point IEEE 802.11 UNI" },
	{ 92, "IEEE 802.11 station management data 1" },
	{ 93, "IEEE 802.11 station management data 2" },
	{ 94, "IEEE 802.11 general purpose object" },
	{ 95, "IEEE 802.11 MAC and PHY operation and antenna data" },
	{ 96, "IEEE 802.11 performance monitoring history data" },
	{ 97, "IEEE 802.11 PHY FHSS DSSS IR tables" },
	{ 98, "Physical path termination point xDSL UNI part 1" },
	{ 99, "Physical path termination point xDSL UNI part 2" },
	{ 100, "xDSL line inventory and status data part 1" },
	{ 101, "xDSL line inventory and status data part 2" },
	{ 102, "xDSL channel downstream status data" },
	{ 103, "xDSL channel upstream status data" },
	{ 104, "xDSL line configuration profile part 1" },
	{ 105, "xDSL line configuration profile part 2" },
	{ 106, "xDSL line configuration profile part 3" },
	{ 107, "xDSL channel configuration profile" },
	{ 108, "xDSL subcarrier masking downstream profile" },
	{ 109, "xDSL subcarrier masking upstream profile" },
	{ 110, "xDSL PSD mask profile" },
	{ 111, "xDSL downstream radio frequency interference (RFI) bands profile" },
	{ 112, "xDSL xTU-C performance monitoring history data" },
	{ 113, "xDSL xTU-R performance monitoring history data" },
	{ 114, "xDSL xTU-C channel performance monitoring history data" },
	{ 115, "xDSL xTU-R channel performance monitoring history data" },
	{ 116, "TC adaptor performance monitoring history data xDSL" },
	{ 117, "Physical path termination point VDSL UNI (ITU-T G.993.1 VDSL1)" },
	{ 118, "VDSL VTU-O physical data" },
	{ 119, "VDSL VTU-R physical data" },
	{ 120, "VDSL channel data" },
	{ 121, "VDSL line configuration profile" },
	{ 122, "VDSL channel configuration profile" },
	{ 123, "VDSL band plan configuration profile" },
	{ 124, "VDSL VTU-O physical interface monitoring history data" },
	{ 125, "VDSL VTU-R physical interface monitoring history data" },
	{ 126, "VDSL VTU-O channel performance monitoring history data" },
	{ 127, "VDSL VTU-R channel performance monitoring history data" },
	{ 128, "Video return path service profile" },
	{ 129, "Video return path performance monitoring history data" },
	{ 130, "IEEE 802.1p mapper service profile" },
	{ 131, "OLT-G" },
	{ 132, "Multicast interworking VCC termination point" },
	{ 133, "ONU power shedding" },
	{ 134, "IP host config data" },
	{ 135, "IP host performance monitoring history data" },
	{ 136, "TCP/UDP config data" },
	{ 137, "Network address" },
	{ 138, "VoIP config data" },
	{ 139, "VoIP voice CTP" },
	{ 140, "Call control performance monitoring history data" },
	{ 141, "VoIP line status" },
	{ 142, "VoIP media profile" },
	{ 143, "RTP profile data" },
	{ 144, "RTP performance monitoring history data" },
	{ 145, "Network dial plan table" },
	{ 146, "VoIP application service profile" },
	{ 147, "VoIP feature access codes" },
	{ 148, "Authentication security method" },
	{ 149, "SIP config portal" },
	{ 150, "SIP agent config data" },
	{ 151, "SIP agent performance monitoring history data" },
	{ 152, "SIP call initiation performance monitoring history data" },
	{ 153, "SIP user data" },
	{ 154, "MGC config portal" },
	{ 155, "MGC config data" },
	{ 156, "MGC performance monitoring history data" },
	{ 157, "Large string" },
	{ 158, "ONU remote debug" },
	{ 159, "Equipment protection profile" },
	{ 160, "Equipment extension package" },
	{ 161, "Port-mapping package (legacy B-PON)" },
	{ 162, "Physical path termination point MoCA UNI" },
	{ 163, "MoCA Ethernet performance monitoring history data" },
	{ 164, "MoCA interface performance monitoring history data" },
	{ 165, "VDSL2 line configuration extensions" },
	{ 166, "xDSL line inventory and status data part 3" },
	{ 167, "xDSL line inventory and status data part 4" },
	{ 168, "VDSL2 line inventory and status data part 1" },
	{ 169, "VDSL2 line inventory and status data part 2" },
	{ 170, "VDSL2 line inventory and status data part 3" },
	{ 171, "Extended VLAN tagging operation configuration data" },
	{ 256, "ONU-G" },
	{ 257, "ONU2-G" },
	{ 258, "ONU-G (deprecated)" },
	{ 259, "ONU2-G (deprecated)" },
	{ 260, "PON IF line card-G" },
	{ 261, "PON TC adapter-G" },
	{ 262, "T-CONT" },
	{ 263, "ANI-G" },
	{ 264, "UNI-G" },
	{ 265, "ATM interworking VCC termination point" },
	{ 266, "GEM interworking termination point" },
	{ 267, "GEM port performance monitoring history data (obsolete)" },
	{ 268, "GEM port network CTP" },
	{ 269, "VP network CTP" },
	{ 270, "VC network CTP-G" },
	{ 271, "GAL TDM profile (deprecated)" },
	{ 272, "GAL Ethernet profile" },
	{ 273, "Threshold data 1" },
	{ 274, "Threshold data 2" },
	{ 275, "GAL TDM performance monitoring history data (deprecated)" },
	{ 276, "GAL Ethernet performance monitoring history data" },
	{ 277, "Priority queue" },
	{ 278, "Traffic scheduler" },
	{ 279, "Protection data" },
	{ 280, "Traffic descriptor" },
	{ 281, "Multicast GEM interworking termination point" },
	{ 282, "Pseudowire termination point" },
	{ 283, "RTP pseudowire parameters" },
	{ 284, "Pseudowire maintenance profile" },
	{ 285, "Pseudowire performance monitoring history data" },
	{ 286, "Ethernet flow termination point" },
	{ 287, "OMCI" },
	{ 288, "Managed entity" },
	{ 289, "Attribute" },
	{ 290, "Dot1X port extension package" },
	{ 291, "Dot1X configuration profile" },
	{ 292, "Dot1X performance monitoring history data" },
	{ 293, "Radius performance monitoring history data" },
	{ 294, "TU CTP" },
	{ 295, "TU performance monitoring history data" },
	{ 296, "Ethernet performance monitoring history data 3" },
	{ 297, "Port-mapping package" },
	{ 298, "Dot1 rate limiter" },
	{ 299, "Dot1ag maintenance domain" },
	{ 300, "Dot1ag maintenance association" },
	{ 301, "Dot1ag default MD level" },
	{ 302, "Dot1ag MEP" },
	{ 303, "Dot1ag MEP status" },
	{ 304, "Dot1ag MEP CCM database" },
	{ 305, "Dot1ag CFM stack" },
	{ 306, "Dot1ag chassis - management info" },
	{ 307, "Octet string" },
	{ 308, "General purpose buffer" },
	{ 309, "Multicast operations profile" },
	{ 310, "Multicast subscriber config info" },
	{ 311, "Multicast subscriber monitor" },
	{ 312, "FEC performance monitoring history data" },
	{ 313, "RE ANI-G" },
	{ 314, "Physical path termination point RE UNI" },
	{ 315, "RE upstream amplifier" },
	{ 316, "RE downstream amplifier" },
	{ 317, "RE config portal" },
	{ 318, "File transfer controller" },
	{ 319, "CES physical interface performance monitoring history data 2" },
	{ 320, "CES physical interface performance monitoring history data 3" },
	{ 321, "Ethernet frame performance monitoring history data downstream" },
	{ 322, "Ethernet frame performance monitoring history data upstream" },
	{ 323, "VDSL2 line configuration extensions 2" },
	{ 324, "xDSL impulse noise monitor performance monitoring history data" },
	{ 325, "xDSL line inventory and status data part 5" },
	{ 326, "xDSL line inventory and status data part 6" },
	{ 327, "xDSL line inventory and status data part 7" },
	{ 328, "RE common amplifier parameters" },
	{ 329, "Virtual Ethernet interface point" },
	{ 330, "Generic status portal" },
	{ 331, "ONU-E" },
	{ 332, "Enhanced security control" },
	{ 333, "MPLS pseudowire termination point" },
	{ 334, "Ethernet frame extended PM" },
	{ 335, "Simple network management protocol (SNMP) configuration data" },
	{ 336, "ONU dynamic power management control" },
	{ 337, "PW ATM configuration data" },
	{ 338, "PW ATM performance monitoring history data" },
	{ 339, "PW Ethernet configuration data" },
	{ 340, "BBF TR-069 management server" },
	{ 341, "GEM port network CTP performance monitoring history data" },
	{ 342, "TCP/UDP performance monitoring history data" },
	{ 343, "Energy consumption performance monitoring history data" },
	{ 344, "XG-PON TC performance monitoring history data" },
	{ 345, "XG-PON downstream management performance monitoring history data" },
	{ 346, "XG-PON upstream management performance monitoring history data" },
	{ 347, "IPv6 host config data" },
	{ 348, "MAC bridge port ICMPv6 process pre-assign table" },
	{ 349, "Power over Ethernet (PoE) control" },
	{ 400, "Ethernet pseudowire parameters" },
	{ 401, "Physical path termination point RS232/RS485 UNI" },
	{ 402, "RS232/RS485 port operation configuration data" },
	{ 403, "RS232/RS485 performance monitoring history data" },
	{ 404, "L2 multicast GEM interworking termination point" },
	{ 405, "ANI-E" },
	{ 406, "EPON downstream performance monitoring configuration" },
	{ 407, "SIP agent config data 2" },
	{ 408, "xDSL xTU-C performance monitoring history data part 2" },
	{ 409, "PTM performance monitoring history data xDSL" },
	{ 410, "VDSL2 line configuration extensions 3" },
	{ 411, "Vectoring line configuration extensions" },
	{ 412, "xDSL channel configuration profile part 2" },
	{ 413, "xTU data gathering configuration" },
	{ 414, "xDSL line inventory and status data part 8" },
	{ 415, "VDSL2 line inventory and status data part 4" },
	{ 416, "Vectoring line inventory and status data" },
	{ 417, "Data gathering line test, diagnostic and status" },
	{ 418, "EFM bonding group" },
	{ 419, "EFM bonding link" },
	{ 420, "EFM bonding group performance monitoring history data" },
	{ 421, "EFM bonding group performance monitoring history data part 2" },
	{ 422, "EFM bonding link performance monitoring history data" },
	{ 423, "EFM bonding port performance monitoring history data" },
	{ 424, "EFM bonding port performance monitoring history data part 2" },
	{ 425, "Ethernet frame extended PM 64-bit" },
	{ 426, "Threshold data 64-bit" },
	{ 427, "Physical path termination point xDSL UNI part 3" },
	{ 428, "FAST line configuration profile part 1" },
	{ 429, "FAST line configuration profile part 2" },
	{ 430, "FAST line configuration profile part 3" },
	{ 431, "FAST line configuration profile part 4" },
	{ 432, "FAST channel configuration profile" },
	{ 433, "FAST data path configuration profile" },
	{ 434, "FAST vectoring line configuration extensions" },
	{ 435, "FAST line inventory and status data" },
	{ 436, "FAST line inventory and status data part 2" },
	{ 437, "FAST xTU-C performance monitoring history data" },
	{ 438, "FAST xTU-R performance monitoring history data" },
	{ 439, "OpenFlow config data" },
	{ 440, "Time Status Message" },
	{ 441, "ONU3-G" },
	{ 442, "TWDM System Profile managed entity" },
	{ 443, "TWDM channel managed entity" },
	{ 444, "TWDM channel PHY/LODS performance monitoring history data" },
	{ 445, "TWDM channel XGEM performance monitoring history data" },
	{ 446, "TWDM channel PLOAM performance monitoring history data part 1" },
	{ 447, "TWDM channel PLOAM performance monitoring history data part 2" },
	{ 448, "TWDM channel PLOAM performance monitoring history data part 3" },
	{ 449, "TWDM channel tuning performance monitoring history data part 1" },
	{ 450, "TWDM channel tuning performance monitoring history data part 2" },
	{ 451, "TWDM channel tuning performance monitoring history data part 3" },
	{ 452, "TWDM channel OMCI performance monitoring history data" },
	{ 456, "ONU manufacturing data" },
	{ 457, "ONU time configuration" },
	{ 458, "IP host performance monitoring history data part 2" },
	{ 460, "ONU4-G" },
};

#define OMCI_ATTR(_bit, _offset, _len, _access) \
	{ .mask = OMCI_BIT(_bit), .offset = (_offset), .len = (_len), \
	  .access = (_access) }

#define OMCI_RW_SC	(OMCI_ATTR_ACCESS_READ | OMCI_ATTR_ACCESS_WRITE | \
			 OMCI_ATTR_ACCESS_SET_CREATE)
#define OMCI_RW		(OMCI_ATTR_ACCESS_READ | OMCI_ATTR_ACCESS_WRITE)
#define OMCI_R		OMCI_ATTR_ACCESS_READ
#define OMCI_R_SC	(OMCI_ATTR_ACCESS_READ | OMCI_ATTR_ACCESS_SET_CREATE)
#define OMCI_W		OMCI_ATTR_ACCESS_WRITE

static const struct omci_attr_desc omci_onu_data_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),
};

static const struct omci_attr_desc omci_bridge_service_profile_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
	OMCI_ATTR(14, 1, 1, OMCI_RW_SC),
	OMCI_ATTR(13, 2, 1, OMCI_RW_SC),
	OMCI_ATTR(12, 3, 2, OMCI_RW_SC),
	OMCI_ATTR(11, 5, 2, OMCI_RW_SC),
	OMCI_ATTR(10, 7, 2, OMCI_RW_SC),
	OMCI_ATTR(9, 9, 2, OMCI_RW_SC),
	OMCI_ATTR(8, 11, 1, OMCI_RW_SC),
	OMCI_ATTR(7, 12, 1, OMCI_RW_SC),
	OMCI_ATTR(6, 13, 4, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_gal_ethernet_profile_attrs[] = {
	OMCI_ATTR(15, 0, 2, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_software_image_attrs[] = {
	OMCI_ATTR(15, 0, OMCI_SOFTWARE_VERSION_LEN, OMCI_R),
	OMCI_ATTR(14, 14, 1, OMCI_R),
	OMCI_ATTR(13, 15, 1, OMCI_R),
	OMCI_ATTR(12, 16, 1, OMCI_R),
};

/*
 * G.988 9.1.16. All attributes are optional. The manufacturer name, the second
 * part of the serial number and the manufacturing date are not known here.
 */
static const struct omci_attr_desc omci_onu_manufacturing_data_attrs[] = {
	OMCI_ATTR(14, 0, 25, OMCI_R),		/* Serial number part 1 */
	OMCI_ATTR(12, 25, 25, OMCI_R),		/* Model name */
	OMCI_ATTR(10, 50, 25, OMCI_R),		/* Hardware revision */
	OMCI_ATTR(9, 75, 25, OMCI_R),		/* Firmware revision */
};

static const struct omci_attr_desc omci_cardholder_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),
	OMCI_ATTR(14, 1, 1, OMCI_RW),
	OMCI_ATTR(13, 2, 1, OMCI_RW),
	OMCI_ATTR(12, 3, 20, OMCI_RW),
	OMCI_ATTR(11, 23, 20, OMCI_R),
	OMCI_ATTR(10, 43, 1, OMCI_R),
	OMCI_ATTR(8, 45, 1, OMCI_RW),
	OMCI_ATTR(7, 46, 1, OMCI_RW),
};

static const struct omci_attr_desc omci_circuit_pack_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),
	OMCI_ATTR(14, 1, 1, OMCI_R),
	OMCI_ATTR(13, 2, 8, OMCI_R),
	OMCI_ATTR(12, 10, 14, OMCI_R),
	OMCI_ATTR(11, 24, 4, OMCI_R),
	OMCI_ATTR(10, 28, 1, OMCI_RW),
	OMCI_ATTR(9, 29, 1, OMCI_R),
	OMCI_ATTR(8, 30, 1, OMCI_RW),
	OMCI_ATTR(7, 31, 20, OMCI_R),
	OMCI_ATTR(6, 51, 1, OMCI_RW),
	OMCI_ATTR(5, 52, 1, OMCI_R),
	OMCI_ATTR(4, 53, 1, OMCI_R),
	OMCI_ATTR(3, 54, 1, OMCI_R),
	OMCI_ATTR(2, 55, 4, OMCI_RW),
};

static const struct omci_attr_desc omci_pptp_ethernet_uni_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),
	OMCI_ATTR(14, 1, 1, OMCI_R),
	OMCI_ATTR(13, 2, 1, OMCI_RW),
	OMCI_ATTR(12, 3, 1, OMCI_RW),
	OMCI_ATTR(11, 4, 1, OMCI_RW),
	OMCI_ATTR(10, 5, 1, OMCI_R),
	OMCI_ATTR(9, 6, 1, OMCI_R),
	OMCI_ATTR(8, 7, 2, OMCI_RW),
	OMCI_ATTR(7, 9, 1, OMCI_RW),
	OMCI_ATTR(6, 10, 2, OMCI_RW),
	OMCI_ATTR(5, 12, 1, OMCI_RW),
	OMCI_ATTR(4, 13, 1, OMCI_RW),
	OMCI_ATTR(3, 14, 1, OMCI_RW),
	OMCI_ATTR(2, 15, 1, OMCI_RW),
	OMCI_ATTR(1, 16, 1, OMCI_RW),
};

static const struct omci_attr_desc omci_bridge_port_attrs[] = {
	OMCI_ATTR(15, 0, 2, OMCI_RW_SC),
	OMCI_ATTR(14, 2, 1, OMCI_RW_SC),
	OMCI_ATTR(13, 3, 1, OMCI_RW_SC),
	OMCI_ATTR(12, 4, 2, OMCI_RW_SC),
	OMCI_ATTR(11, 6, 2, OMCI_RW_SC),
	OMCI_ATTR(10, 8, 2, OMCI_RW_SC),
	OMCI_ATTR(9, 10, 1, OMCI_RW_SC),
	OMCI_ATTR(8, 11, 1, OMCI_RW_SC),
	OMCI_ATTR(7, 12, 1, OMCI_RW_SC),
	OMCI_ATTR(6, 13, 6, OMCI_R),
	OMCI_ATTR(5, 19, 2, OMCI_RW),
	OMCI_ATTR(4, 21, 2, OMCI_RW),
	OMCI_ATTR(3, 23, 1, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_traffic_descriptor_attrs[] = {
	OMCI_ATTR(15, 0, 4, OMCI_RW_SC),
	OMCI_ATTR(14, 4, 4, OMCI_RW_SC),
	OMCI_ATTR(13, 8, 4, OMCI_RW_SC),
	OMCI_ATTR(12, 12, 4, OMCI_RW_SC),
	OMCI_ATTR(11, 16, 1, OMCI_RW_SC),
	OMCI_ATTR(10, 17, 1, OMCI_RW_SC),
	OMCI_ATTR(9, 18, 1, OMCI_RW_SC),
	OMCI_ATTR(8, 19, 1, OMCI_ATTR_ACCESS_READ | OMCI_ATTR_ACCESS_SET_CREATE),
};

static const struct omci_attr_desc omci_vlan_operation_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
	OMCI_ATTR(14, 1, 2, OMCI_RW_SC),
	OMCI_ATTR(13, 3, 1, OMCI_RW_SC),
	OMCI_ATTR(12, 4, 1, OMCI_RW_SC),
	OMCI_ATTR(11, 5, 2, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_vlan_filter_attrs[] = {
	OMCI_ATTR(15, 0, 24, OMCI_RW_SC),
	OMCI_ATTR(14, 24, 1, OMCI_RW_SC),
	OMCI_ATTR(13, 25, 1, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_8021p_mapper_attrs[] = {
	OMCI_ATTR(15, 0, 2, OMCI_RW_SC),
	OMCI_ATTR(14, 2, 2, OMCI_RW_SC),
	OMCI_ATTR(13, 4, 2, OMCI_RW_SC),
	OMCI_ATTR(12, 6, 2, OMCI_RW_SC),
	OMCI_ATTR(11, 8, 2, OMCI_RW_SC),
	OMCI_ATTR(10, 10, 2, OMCI_RW_SC),
	OMCI_ATTR(9, 12, 2, OMCI_RW_SC),
	OMCI_ATTR(8, 14, 2, OMCI_RW_SC),
	OMCI_ATTR(7, 16, 2, OMCI_RW_SC),
	OMCI_ATTR(6, 18, 1, OMCI_RW_SC),
	OMCI_ATTR(5, 19, 24, OMCI_RW),
	OMCI_ATTR(4, 43, 1, OMCI_RW_SC),
	OMCI_ATTR(3, 44, 1, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_extended_vlan_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
	OMCI_ATTR(14, 1, 2, OMCI_R),
	OMCI_ATTR(13, 3, 2, OMCI_RW),
	OMCI_ATTR(12, 5, 2, OMCI_RW),
	OMCI_ATTR(11, 7, 1, OMCI_RW),
	OMCI_ATTR(10, 8, 16, OMCI_RW),
	OMCI_ATTR(9, 24, 2, OMCI_RW_SC),
	OMCI_ATTR(8, 26, 24, OMCI_RW),
};

static const struct omci_attr_desc omci_tcont_attrs[] = {
	OMCI_ATTR(15, 0, 2, OMCI_RW),
	OMCI_ATTR(14, 2, 1, OMCI_R),
	OMCI_ATTR(13, 3, 1, OMCI_RW),
};

static const struct omci_attr_desc omci_ani_g_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),	/* SR indication */
	OMCI_ATTR(14, 1, 2, OMCI_R),	/* Total T-CONT number */
	OMCI_ATTR(13, 3, 2, OMCI_RW),	/* GEM block length */
	OMCI_ATTR(12, 5, 1, OMCI_R),	/* Piggyback DBA reporting */
	OMCI_ATTR(11, 6, 1, OMCI_R),	/* Deprecated */
	OMCI_ATTR(10, 7, 1, OMCI_RW),	/* SF threshold */
	OMCI_ATTR(9, 8, 1, OMCI_RW),	/* SD threshold */
	OMCI_ATTR(8, 9, 1, OMCI_RW),	/* ARC */
	OMCI_ATTR(7, 10, 1, OMCI_RW),	/* ARC interval */
	OMCI_ATTR(6, 11, 2, OMCI_R),	/* Optical signal level */
	OMCI_ATTR(5, 13, 1, OMCI_RW),	/* Lower optical threshold */
	OMCI_ATTR(4, 14, 1, OMCI_RW),	/* Upper optical threshold */
	OMCI_ATTR(3, 15, 2, OMCI_R),	/* ONU response time */
	OMCI_ATTR(2, 17, 2, OMCI_R),	/* Transmit optical level */
	OMCI_ATTR(1, 19, 1, OMCI_RW),	/* Lower transmit power threshold */
	OMCI_ATTR(0, 20, 1, OMCI_RW),	/* Upper transmit power threshold */
};

static const struct omci_attr_desc omci_uni_g_attrs[] = {
	OMCI_ATTR(15, 0, 2, OMCI_RW),
	OMCI_ATTR(14, 2, 1, OMCI_RW),
	OMCI_ATTR(13, 3, 1, OMCI_R),
	OMCI_ATTR(12, 4, 2, OMCI_RW),
};

static const struct omci_attr_desc omci_gem_iwtp_attrs[] = {
	OMCI_ATTR(15, 0, 2, OMCI_RW_SC),
	OMCI_ATTR(14, 2, 1, OMCI_RW_SC),
	OMCI_ATTR(13, 3, 2, OMCI_RW_SC),
	OMCI_ATTR(12, 5, 2, OMCI_RW_SC),
	OMCI_ATTR(11, 7, 1, OMCI_R),
	OMCI_ATTR(10, 8, 1, OMCI_R),
	OMCI_ATTR(9, 9, 2, OMCI_RW_SC),
	OMCI_ATTR(8, 11, 1, OMCI_RW),
};

static const struct omci_attr_desc omci_gem_port_ctp_attrs[] = {
	OMCI_ATTR(15, 0, 2, OMCI_RW_SC),
	OMCI_ATTR(14, 2, 2, OMCI_RW_SC),
	OMCI_ATTR(13, 4, 1, OMCI_RW_SC),
	OMCI_ATTR(12, 5, 2, OMCI_RW_SC),
	OMCI_ATTR(11, 7, 2, OMCI_RW_SC),
	OMCI_ATTR(10, 9, 1, OMCI_R),
	OMCI_ATTR(9, 10, 2, OMCI_RW_SC),
	OMCI_ATTR(8, 12, 1, OMCI_R),
	OMCI_ATTR(7, 13, 2, OMCI_RW_SC),
	OMCI_ATTR(6, 15, 1, OMCI_RW_SC),
};

/* G.988 9.2.9 FEC performance monitoring history data */
static const struct omci_attr_desc omci_fec_pm_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),		/* interval end time */
	OMCI_ATTR(14, 1, 2, OMCI_RW_SC),	/* threshold data 1/2 id */
	OMCI_ATTR(13, 3, 4, OMCI_R),		/* corrected bytes */
	OMCI_ATTR(12, 7, 4, OMCI_R),		/* corrected code words */
	OMCI_ATTR(11, 11, 4, OMCI_R),		/* uncorrectable code words */
	OMCI_ATTR(10, 15, 4, OMCI_R),		/* total code words */
	OMCI_ATTR(9, 19, 2, OMCI_R),		/* FEC seconds */
};

static const struct omci_attr_desc omci_veip_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),
	OMCI_ATTR(14, 1, 1, OMCI_R),
	OMCI_ATTR(13, 2, 25, OMCI_RW),
	OMCI_ATTR(12, 27, 2, OMCI_RW),
	OMCI_ATTR(11, 29, 2, OMCI_R),
};

static const struct omci_attr_desc omci_logical_nx64_ctp_attrs[] = {
	OMCI_ATTR(15, 0, 2, OMCI_RW_SC),
	OMCI_ATTR(14, 2, 12, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_ces_service_profile_attrs[] = {
	OMCI_ATTR(15, 0, 2, OMCI_RW_SC),
	OMCI_ATTR(14, 2, 1, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_ip_router_service_profile_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
	OMCI_ATTR(14, 1, 1, OMCI_RW_SC),
	OMCI_ATTR(13, 2, 1, OMCI_RW_SC),
	OMCI_ATTR(12, 3, 1, OMCI_RW_SC),
	OMCI_ATTR(11, 4, 1, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_mgc_config_data_attrs[] = {
	OMCI_ATTR(15, 0, 2, OMCI_RW_SC),
	OMCI_ATTR(14, 2, 2, OMCI_RW_SC),
	OMCI_ATTR(13, 4, 2, OMCI_RW_SC),
	OMCI_ATTR(12, 6, 1, OMCI_RW_SC),
	OMCI_ATTR(11, 7, 1, OMCI_RW_SC),
	OMCI_ATTR(10, 8, 2, OMCI_RW),
	OMCI_ATTR(9, 10, 2, OMCI_RW_SC),
	OMCI_ATTR(8, 12, 2, OMCI_RW),
	OMCI_ATTR(7, 14, 25, OMCI_RW),
	OMCI_ATTR(6, 39, 4, OMCI_RW_SC),
	OMCI_ATTR(5, 43, 2, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_mgc_pm_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),
	OMCI_ATTR(14, 1, 2, OMCI_RW_SC),
	OMCI_ATTR(13, 3, 4, OMCI_R),
	OMCI_ATTR(12, 7, 4, OMCI_R),
	OMCI_ATTR(11, 11, 4, OMCI_R),
	OMCI_ATTR(10, 15, 4, OMCI_R),
	OMCI_ATTR(9, 19, 4, OMCI_R),
	OMCI_ATTR(8, 23, 4, OMCI_R),
	OMCI_ATTR(7, 27, 1, OMCI_R),
	OMCI_ATTR(6, 28, 4, OMCI_R),
	OMCI_ATTR(5, 32, 4, OMCI_R),
};

static const struct omci_attr_desc omci_equipment_protection_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
	OMCI_ATTR(14, 1, 1, OMCI_RW_SC),
	OMCI_ATTR(13, 2, 1, OMCI_RW_SC),
	OMCI_ATTR(12, 3, 1, OMCI_RW_SC),
	OMCI_ATTR(11, 4, 1, OMCI_RW_SC),
	OMCI_ATTR(10, 5, 1, OMCI_RW_SC),
	OMCI_ATTR(9, 6, 1, OMCI_RW_SC),
	OMCI_ATTR(8, 7, 1, OMCI_RW_SC),
	OMCI_ATTR(7, 8, 1, OMCI_RW_SC),
	OMCI_ATTR(6, 9, 1, OMCI_RW_SC),
	OMCI_ATTR(5, 10, 1, OMCI_R),
	OMCI_ATTR(4, 11, 1, OMCI_R),
	OMCI_ATTR(3, 12, 1, OMCI_RW_SC),
	OMCI_ATTR(2, 13, 1, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_moca_ethernet_pm_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),
	OMCI_ATTR(14, 1, 2, OMCI_RW_SC),
	OMCI_ATTR(13, 3, 4, OMCI_R),
	OMCI_ATTR(12, 7, 4, OMCI_R),
	OMCI_ATTR(11, 11, 4, OMCI_R),
	OMCI_ATTR(10, 15, 4, OMCI_R),
	OMCI_ATTR(9, 19, 4, OMCI_R),
	OMCI_ATTR(8, 23, 4, OMCI_R),
	OMCI_ATTR(7, 27, 4, OMCI_R),
	OMCI_ATTR(6, 31, 4, OMCI_R),
	OMCI_ATTR(5, 35, 4, OMCI_R),
	OMCI_ATTR(4, 39, 4, OMCI_R),
	OMCI_ATTR(3, 43, 4, OMCI_R),
	OMCI_ATTR(2, 47, 4, OMCI_R),
	OMCI_ATTR(1, 51, 4, OMCI_R),
	OMCI_ATTR(0, 55, 4, OMCI_R),
};

static const struct omci_attr_desc omci_moca_interface_pm_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),
	OMCI_ATTR(14, 1, 2, OMCI_RW_SC),
	OMCI_ATTR(13, 3, 4, OMCI_R),
};

static const struct omci_attr_desc omci_gem_port_pm_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),
	OMCI_ATTR(14, 1, 2, OMCI_RW_SC),
	OMCI_ATTR(13, 3, 4, OMCI_R),
	OMCI_ATTR(12, 7, 4, OMCI_R),
	OMCI_ATTR(11, 11, 5, OMCI_R),
	OMCI_ATTR(10, 16, 5, OMCI_R),
	OMCI_ATTR(9, 21, 5, OMCI_R),
	OMCI_ATTR(8, 26, 4, OMCI_R),
};

static const struct omci_attr_desc omci_pseudowire_tp_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
	OMCI_ATTR(14, 1, 1, OMCI_RW_SC),
	OMCI_ATTR(13, 2, 1, OMCI_RW_SC),
	OMCI_ATTR(12, 3, 2, OMCI_RW_SC),
	OMCI_ATTR(11, 5, 2, OMCI_RW_SC),
	OMCI_ATTR(10, 7, 2, OMCI_RW_SC),
	OMCI_ATTR(9, 9, 2, OMCI_RW_SC),
	OMCI_ATTR(8, 11, 1, OMCI_RW_SC),
	OMCI_ATTR(7, 12, 1, OMCI_RW),
	OMCI_ATTR(6, 13, 8, OMCI_RW),
	OMCI_ATTR(5, 21, 8, OMCI_RW),
	OMCI_ATTR(4, 29, 8, OMCI_R),
	OMCI_ATTR(3, 37, 2, OMCI_RW),
	OMCI_ATTR(2, 39, 1, OMCI_RW),
	OMCI_ATTR(1, 40, 1, OMCI_RW),
};

static const struct omci_attr_desc omci_rtp_pseudowire_attrs[] = {
	OMCI_ATTR(15, 0, 2, OMCI_RW_SC),
	OMCI_ATTR(14, 2, 1, OMCI_RW_SC),
	OMCI_ATTR(13, 3, 2, OMCI_RW_SC),
	OMCI_ATTR(12, 5, 8, OMCI_RW_SC),
	OMCI_ATTR(11, 13, 2, OMCI_RW_SC),
	OMCI_ATTR(10, 15, 8, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_pseudowire_maintenance_attrs[] = {
	OMCI_ATTR(15, 0, 2, OMCI_RW_SC),
	OMCI_ATTR(14, 2, 2, OMCI_RW_SC),
	OMCI_ATTR(13, 4, 1, OMCI_RW_SC),
	OMCI_ATTR(12, 5, 1, OMCI_RW_SC),
	OMCI_ATTR(11, 6, 1, OMCI_RW_SC),
	OMCI_ATTR(10, 7, 1, OMCI_RW_SC),
	OMCI_ATTR(9, 8, 1, OMCI_RW_SC),
	OMCI_ATTR(8, 9, 1, OMCI_RW_SC),
	OMCI_ATTR(7, 10, 1, OMCI_RW_SC),
	OMCI_ATTR(6, 11, 1, OMCI_RW_SC),
	OMCI_ATTR(5, 12, 1, OMCI_RW_SC),
	OMCI_ATTR(4, 13, 1, OMCI_RW_SC),
	OMCI_ATTR(3, 14, 1, OMCI_RW_SC),
	OMCI_ATTR(2, 15, 1, OMCI_RW_SC),
	OMCI_ATTR(1, 16, 1, OMCI_RW_SC),
	OMCI_ATTR(0, 17, 2, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_pseudowire_pm_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),
	OMCI_ATTR(14, 1, 2, OMCI_RW_SC),
	OMCI_ATTR(13, 3, 4, OMCI_R),
	OMCI_ATTR(12, 7, 4, OMCI_R),
	OMCI_ATTR(11, 11, 4, OMCI_R),
	OMCI_ATTR(10, 15, 4, OMCI_R),
	OMCI_ATTR(9, 19, 4, OMCI_R),
	OMCI_ATTR(8, 23, 4, OMCI_R),
	OMCI_ATTR(7, 27, 4, OMCI_R),
	OMCI_ATTR(6, 31, 4, OMCI_R),
	OMCI_ATTR(5, 35, 4, OMCI_R),
	OMCI_ATTR(4, 39, 4, OMCI_R),
	OMCI_ATTR(3, 43, 4, OMCI_R),
	OMCI_ATTR(2, 47, 4, OMCI_R),
	OMCI_ATTR(1, 51, 4, OMCI_R),
};

static const struct omci_attr_desc omci_ethernet_flow_tp_attrs[] = {
	OMCI_ATTR(15, 0, 6, OMCI_RW_SC),
	OMCI_ATTR(14, 6, 6, OMCI_R),
	OMCI_ATTR(13, 12, 1, OMCI_RW_SC),
	OMCI_ATTR(12, 13, 2, OMCI_RW),
	OMCI_ATTR(11, 15, 1, OMCI_RW),
};

/* Huawei interoperability MEs */
static const struct omci_attr_desc omci_huawei_350_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),
	OMCI_ATTR(14, 1, 1, OMCI_R),
	OMCI_ATTR(13, 2, 1, OMCI_RW),
	OMCI_ATTR(12, 3, 1, OMCI_RW),
	OMCI_ATTR(11, 4, 2, OMCI_R),
	OMCI_ATTR(10, 6, 4, OMCI_RW),
	OMCI_ATTR(9, 10, 1, OMCI_R),
	OMCI_ATTR(8, 11, 4, OMCI_RW),
	OMCI_ATTR(7, 15, 4, OMCI_RW),
	OMCI_ATTR(6, 19, 2, OMCI_R),
	OMCI_ATTR(5, 21, 2, OMCI_R),
	OMCI_ATTR(4, 23, 1, OMCI_R),
	OMCI_ATTR(3, 24, 2, OMCI_R),
	OMCI_ATTR(2, 26, 4, OMCI_R),
	OMCI_ATTR(1, 30, 6, OMCI_RW),
	OMCI_ATTR(0, 36, 1, OMCI_R),
};

static const struct omci_attr_desc omci_huawei_351_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),
	OMCI_ATTR(14, 1, 2, OMCI_RW_SC),
	OMCI_ATTR(13, 3, 4, OMCI_R),
	OMCI_ATTR(12, 7, 4, OMCI_R),
	OMCI_ATTR(11, 11, 4, OMCI_R),
	OMCI_ATTR(10, 15, 4, OMCI_R),
	OMCI_ATTR(9, 19, 4, OMCI_R),
	OMCI_ATTR(8, 23, 4, OMCI_R),
	OMCI_ATTR(7, 27, 8, OMCI_R),
	OMCI_ATTR(6, 35, 8, OMCI_R),
	OMCI_ATTR(5, 43, 8, OMCI_R),
	OMCI_ATTR(4, 51, 8, OMCI_R),
	OMCI_ATTR(3, 59, 1, OMCI_R),
	OMCI_ATTR(2, 60, 4, OMCI_R),
	OMCI_ATTR(1, 64, 8, OMCI_R),
	OMCI_ATTR(0, 72, 8, OMCI_R),
};

static const struct omci_attr_desc omci_huawei_352_attrs[] = {
	OMCI_ATTR(15, 0, 2, OMCI_RW_SC),
	OMCI_ATTR(14, 2, 2, OMCI_RW_SC),
	OMCI_ATTR(13, 4, 2, OMCI_RW_SC),
	OMCI_ATTR(12, 6, 1, OMCI_RW_SC),
	OMCI_ATTR(11, 7, 4, OMCI_RW_SC),
	OMCI_ATTR(10, 11, 4, OMCI_RW_SC),
	OMCI_ATTR(9, 15, 1, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_huawei_353_attrs[] = {
	OMCI_ATTR(15, 0, 14, OMCI_R),
	OMCI_ATTR(14, 14, 1, OMCI_R),
	OMCI_ATTR(13, 15, 1, OMCI_R),
	OMCI_ATTR(12, 16, 1, OMCI_R),
	OMCI_ATTR(11, 17, 4, OMCI_RW),
	OMCI_ATTR(10, 21, 4, OMCI_R),
	OMCI_ATTR(9, 25, 25, OMCI_R),
};

static const struct omci_attr_desc omci_huawei_370_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),
	OMCI_ATTR(14, 1, 1, OMCI_RW),
	OMCI_ATTR(13, 2, 8, OMCI_R),
	OMCI_ATTR(12, 10, 1, OMCI_RW),
	OMCI_ATTR(11, 11, 1, OMCI_R),
	OMCI_ATTR(10, 12, 4, OMCI_R),
	OMCI_ATTR(9, 16, 1, OMCI_R),
	OMCI_ATTR(8, 17, 1, OMCI_R),
	OMCI_ATTR(6, 18, 9, OMCI_R),
};

static const struct omci_attr_desc omci_huawei_373_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),
	OMCI_ATTR(14, 1, 1, OMCI_R),
	OMCI_ATTR(13, 2, 1, OMCI_R),
	OMCI_ATTR(12, 3, 1, OMCI_R),
	OMCI_ATTR(11, 4, 1, OMCI_R),
	OMCI_ATTR(10, 5, 1, OMCI_R),
	OMCI_ATTR(9, 6, 1, OMCI_R),
	OMCI_ATTR(8, 7, 1, OMCI_R),
	OMCI_ATTR(7, 8, 2, OMCI_R),
	OMCI_ATTR(6, 10, 2, OMCI_R),
	OMCI_ATTR(5, 12, 2, OMCI_R),
	OMCI_ATTR(4, 14, 2, OMCI_R),
	OMCI_ATTR(3, 16, 1, OMCI_R),
	OMCI_ATTR(2, 17, 1, OMCI_R),
};

/* Huawei class 375, Ethernet bundle. The names of the parameters are not known. */
static const struct omci_attr_desc omci_huawei_375_attrs[] = {
	OMCI_ATTR(15, 0, 2, OMCI_RW_SC),
	OMCI_ATTR(14, 2, 2, OMCI_RW_SC),
	OMCI_ATTR(13, 4, 2, OMCI_RW_SC),
	OMCI_ATTR(12, 6, 2, OMCI_RW_SC),
	OMCI_ATTR(11, 8, 2, OMCI_RW_SC),
	OMCI_ATTR(10, 10, 2, OMCI_RW_SC),
	OMCI_ATTR(9, 12, 2, OMCI_RW_SC),
	OMCI_ATTR(8, 14, 2, OMCI_RW_SC),
	OMCI_ATTR(7, 16, 2, OMCI_RW_SC),
	OMCI_ATTR(6, 18, 2, OMCI_RW_SC),
	OMCI_ATTR(5, 20, 2, OMCI_RW_SC),
	OMCI_ATTR(4, 22, 2, OMCI_RW_SC),
	OMCI_ATTR(3, 24, 2, OMCI_RW_SC),
	OMCI_ATTR(2, 26, 2, OMCI_RW_SC),
	OMCI_ATTR(1, 28, 2, OMCI_RW_SC),
	OMCI_ATTR(0, 30, 2, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_huawei_65398_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),
	OMCI_ATTR(14, 1, 1, OMCI_RW),
	OMCI_ATTR(13, 2, 1, OMCI_RW),
	OMCI_ATTR(12, 3, 1, OMCI_RW),
	OMCI_ATTR(11, 4, 1, OMCI_RW),
	OMCI_ATTR(10, 5, 1, OMCI_RW),
	OMCI_ATTR(9, 6, 1, OMCI_RW),
	OMCI_ATTR(8, 7, 2, OMCI_RW),
	OMCI_ATTR(7, 9, 2, OMCI_RW),
	OMCI_ATTR(6, 11, 2, OMCI_RW),
	OMCI_ATTR(5, 13, 1, OMCI_RW),
	OMCI_ATTR(4, 14, 1, OMCI_RW),
	OMCI_ATTR(3, 15, 1, OMCI_RW),
	OMCI_ATTR(2, 16, 25, OMCI_RW),
	OMCI_ATTR(1, 41, 1, OMCI_RW),
	OMCI_ATTR(0, 42, 1, OMCI_RW),
};

static const struct omci_attr_desc omci_huawei_65414_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),
	OMCI_ATTR(14, 1, 1, OMCI_R),
	OMCI_ATTR(13, 2, 1, OMCI_R),
	OMCI_ATTR(12, 3, 1, OMCI_R),
	OMCI_ATTR(11, 4, 1, OMCI_R),
	OMCI_ATTR(10, 5, 16, OMCI_R),
	OMCI_ATTR(9, 21, 2, OMCI_R),
	OMCI_ATTR(8, 23, 2, OMCI_R),
	OMCI_ATTR(7, 25, 4, OMCI_R),
	OMCI_ATTR(6, 29, 4, OMCI_R),
	OMCI_ATTR(5, 33, 2, OMCI_R),
	OMCI_ATTR(4, 35, 2, OMCI_R),
	OMCI_ATTR(3, 37, 8, OMCI_R),
};

static const struct omci_attr_desc omci_huawei_65415_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),
	OMCI_ATTR(14, 1, 1, OMCI_RW),
	OMCI_ATTR(13, 2, 1, OMCI_RW),
};

static const struct omci_attr_desc omci_huawei_65417_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),
	OMCI_ATTR(14, 1, 25, OMCI_RW),
	OMCI_ATTR(13, 26, 25, OMCI_RW),
	OMCI_ATTR(12, 51, 25, OMCI_RW),
	OMCI_ATTR(11, 76, 25, OMCI_RW),
	OMCI_ATTR(10, 101, 25, OMCI_RW),
	OMCI_ATTR(9, 126, 25, OMCI_RW),
	OMCI_ATTR(8, 151, 1, OMCI_RW),
};

static const struct omci_attr_desc omci_huawei_65423_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),
	OMCI_ATTR(14, 1, 1, OMCI_R),
	OMCI_ATTR(13, 2, 1, OMCI_R),
	OMCI_ATTR(12, 3, 1, OMCI_R),
	OMCI_ATTR(11, 4, 4, OMCI_R),
	OMCI_ATTR(10, 8, 8, OMCI_R),
	OMCI_ATTR(9, 16, 1, OMCI_R),
	OMCI_ATTR(8, 17, 25, OMCI_R),
	OMCI_ATTR(7, 42, 6, OMCI_R),
	OMCI_ATTR(6, 48, 4, OMCI_R),
	OMCI_ATTR(5, 52, 1, OMCI_R),
	OMCI_ATTR(4, 53, 1, OMCI_R),
	OMCI_ATTR(3, 54, 1, OMCI_R),
	OMCI_ATTR(2, 55, 1, OMCI_R),
	OMCI_ATTR(1, 56, 1, OMCI_R),
	OMCI_ATTR(0, 57, 2, OMCI_R),
};

static const struct omci_attr_desc omci_huawei_65425_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),
	OMCI_ATTR(14, 1, 4, OMCI_RW),
	OMCI_ATTR(13, 5, 4, OMCI_RW),
	OMCI_ATTR(12, 9, 4, OMCI_RW),
	OMCI_ATTR(11, 13, 4, OMCI_RW),
	OMCI_ATTR(10, 17, 2, OMCI_RW),
	OMCI_ATTR(9, 19, 1, OMCI_RW),
};

static const struct omci_attr_desc omci_huawei_65426_attrs[] = {
	OMCI_ATTR(15, 0, 2, OMCI_RW),
	OMCI_ATTR(14, 2, 2, OMCI_RW),
};

static const struct omci_attr_desc omci_huawei_65427_attrs[] = {
	OMCI_ATTR(15, 0, 2, OMCI_R),
	OMCI_ATTR(14, 2, 16, OMCI_R),
};

static const struct omci_attr_desc omci_huawei_65430_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),
	OMCI_ATTR(14, 1, 1, OMCI_R),
	OMCI_ATTR(13, 2, 1, OMCI_R),
	OMCI_ATTR(12, 3, 1, OMCI_R),
	OMCI_ATTR(11, 4, 1, OMCI_R),
	OMCI_ATTR(10, 5, 1, OMCI_R),
	OMCI_ATTR(9, 6, 1, OMCI_R),
	OMCI_ATTR(8, 7, 1, OMCI_R),
	OMCI_ATTR(7, 8, 1, OMCI_R),
	OMCI_ATTR(6, 9, 1, OMCI_R),
	OMCI_ATTR(5, 10, 1, OMCI_R),
	OMCI_ATTR(4, 11, 1, OMCI_R),
	OMCI_ATTR(3, 12, 1, OMCI_R),
	OMCI_ATTR(2, 13, 1, OMCI_R),
	OMCI_ATTR(1, 14, 1, OMCI_R),
	OMCI_ATTR(0, 15, 1, OMCI_R),
};

static const struct omci_attr_desc omci_huawei_65431_attrs[] = {
	OMCI_ATTR(15, 0, 4, OMCI_RW),
};

static const struct omci_attr_desc omci_huawei_65444_attrs[] = {
	OMCI_ATTR(15, 0, 8, OMCI_RW),
};

static const struct omci_attr_desc omci_huawei_65447_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),
};

static const struct omci_attr_desc omci_huawei_65450_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),
	OMCI_ATTR(14, 1, 1, OMCI_RW),
	OMCI_ATTR(13, 2, 1, OMCI_RW),
	OMCI_ATTR(12, 3, 1, OMCI_RW),
	OMCI_ATTR(11, 4, 1, OMCI_RW),
};

static const struct omci_attr_desc omci_huawei_65451_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
	OMCI_ATTR(14, 1, 1, OMCI_RW_SC),
	OMCI_ATTR(13, 2, 2, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_huawei_65453_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
	OMCI_ATTR(14, 1, 1, OMCI_RW_SC),
	OMCI_ATTR(13, 2, 12, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_huawei_65454_attrs[] = {
	OMCI_ATTR(15, 0, 2, OMCI_RW),
	OMCI_ATTR(14, 2, 2, OMCI_RW),
	OMCI_ATTR(13, 4, 2, OMCI_RW),
	OMCI_ATTR(12, 6, 4, OMCI_RW),
	OMCI_ATTR(11, 10, 8, OMCI_RW),
	OMCI_ATTR(10, 18, 6, OMCI_RW),
	OMCI_ATTR(9, 24, 6, OMCI_RW),
};

static const struct omci_attr_desc omci_zte_242_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
	OMCI_ATTR(14, 1, 2, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_zte_243_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
	OMCI_ATTR(14, 1, 8, OMCI_RW_SC),
	OMCI_ATTR(13, 9, 8, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_zte_247_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),
	OMCI_ATTR(14, 1, 1, OMCI_RW),
	OMCI_ATTR(13, 2, 14, OMCI_R),
	OMCI_ATTR(12, 16, 4, OMCI_RW),
	OMCI_ATTR(11, 20, 1, OMCI_RW),
	OMCI_ATTR(10, 21, 4, OMCI_R),
	OMCI_ATTR(9, 25, 4, OMCI_R),
	OMCI_ATTR(8, 29, 4, OMCI_RW),
	OMCI_ATTR(7, 33, 4, OMCI_RW),
	OMCI_ATTR(6, 37, 10, OMCI_W),
	OMCI_ATTR(5, 47, 4, OMCI_RW),
	OMCI_ATTR(4, 51, 4, OMCI_RW),
	OMCI_ATTR(3, 55, 1, OMCI_RW),
	OMCI_ATTR(2, 56, 1, OMCI_RW),
	OMCI_ATTR(1, 57, 2, OMCI_RW),
	OMCI_ATTR(0, 59, 1, OMCI_W),
};

static const struct omci_attr_desc omci_zte_65294_attrs[] = {
	OMCI_ATTR(15, 0, 2, OMCI_RW),
	OMCI_ATTR(14, 2, 4, OMCI_RW),
	OMCI_ATTR(13, 6, 4, OMCI_RW),
	OMCI_ATTR(12, 10, 4, OMCI_RW),
	OMCI_ATTR(11, 14, 1, OMCI_RW),
	OMCI_ATTR(10, 15, 1, OMCI_RW),
};

static const struct omci_attr_desc omci_zte_65305_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
	OMCI_ATTR(14, 1, 1, OMCI_RW_SC),
	OMCI_ATTR(13, 2, 1, OMCI_RW_SC),
	OMCI_ATTR(12, 3, 1, OMCI_RW_SC),
	OMCI_ATTR(11, 4, 2, OMCI_RW_SC),
	OMCI_ATTR(10, 6, 4, OMCI_RW),
	OMCI_ATTR(9, 10, 4, OMCI_RW),
};

static const struct omci_attr_desc omci_genexis_65305_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
	OMCI_ATTR(14, 1, 1, OMCI_RW_SC),
	OMCI_ATTR(13, 2, 1, OMCI_RW_SC),
	OMCI_ATTR(12, 3, 2, OMCI_RW_SC),
	OMCI_ATTR(11, 5, 2, OMCI_RW_SC),
	OMCI_ATTR(10, 7, 4, OMCI_RW_SC),
	OMCI_ATTR(9, 11, 4, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_zte_65314_attrs[] = {
	OMCI_ATTR(15, 0, 6, OMCI_R),
	OMCI_ATTR(14, 6, 2, OMCI_RW),
	OMCI_ATTR(13, 8, 1, OMCI_RW),
	OMCI_ATTR(12, 9, 1, OMCI_RW),
	OMCI_ATTR(11, 10, 2, OMCI_RW),
	OMCI_ATTR(10, 12, 2, OMCI_R),
	OMCI_ATTR(9, 14, 8, OMCI_RW),
	OMCI_ATTR(8, 22, 10, OMCI_R),
};

static const struct omci_attr_desc omci_zte_65315_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),
	OMCI_ATTR(14, 1, 1, OMCI_RW),
	OMCI_ATTR(13, 2, 1, OMCI_RW),
	OMCI_ATTR(12, 3, 2, OMCI_RW),
	OMCI_ATTR(11, 5, 2, OMCI_RW),
	OMCI_ATTR(10, 7, 1, OMCI_RW),
};

static const struct omci_attr_desc omci_fh_65321_attrs[] = {
	OMCI_ATTR(15, 0, 2, OMCI_R),
	OMCI_ATTR(14, 2, 2, OMCI_R),
};

static const struct omci_attr_desc omci_fh_65322_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
	OMCI_ATTR(14, 1, 16, OMCI_RW_SC),
	OMCI_ATTR(13, 17, 16, OMCI_RW),
	OMCI_ATTR(12, 33, 16, OMCI_RW),
	OMCI_ATTR(11, 49, 16, OMCI_RW),
	OMCI_ATTR(10, 65, 1, OMCI_RW_SC),
	OMCI_ATTR(9, 66, 1, OMCI_RW_SC),
	OMCI_ATTR(8, 67, 2, OMCI_RW_SC),
	OMCI_ATTR(7, 69, 2, OMCI_RW_SC),
	OMCI_ATTR(6, 71, 1, OMCI_RW_SC),
	OMCI_ATTR(5, 72, 1, OMCI_RW_SC),
	OMCI_ATTR(4, 73, 1, OMCI_RW),
	OMCI_ATTR(3, 74, 1, OMCI_R),
	OMCI_ATTR(2, 75, 2, OMCI_RW_SC),
	OMCI_ATTR(1, 77, 10, OMCI_RW),
};

static const struct omci_attr_desc omci_fh_65323_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
	OMCI_ATTR(14, 1, 16, OMCI_RW_SC),
	OMCI_ATTR(13, 17, 16, OMCI_RW),
	OMCI_ATTR(12, 33, 16, OMCI_RW_SC),
	OMCI_ATTR(11, 49, 16, OMCI_RW),
	OMCI_ATTR(10, 65, 16, OMCI_RW),
	OMCI_ATTR(9, 81, 16, OMCI_RW),
	OMCI_ATTR(8, 97, 1, OMCI_RW),
};

static const struct omci_attr_desc omci_fh_65324_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
	OMCI_ATTR(14, 1, 1, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_fh_65326_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),
	OMCI_ATTR(14, 1, 1, OMCI_RW),
	OMCI_ATTR(13, 2, 1, OMCI_RW),
	OMCI_ATTR(12, 3, 1, OMCI_RW),
	OMCI_ATTR(11, 4, 1, OMCI_RW),
	OMCI_ATTR(10, 5, 16, OMCI_RW),
	OMCI_ATTR(9, 21, 16, OMCI_RW),
	OMCI_ATTR(8, 37, 16, OMCI_RW),
	OMCI_ATTR(7, 53, 16, OMCI_RW),
	OMCI_ATTR(6, 69, 4, OMCI_RW),
	OMCI_ATTR(5, 73, 2, OMCI_RW),
	OMCI_ATTR(4, 75, 16, OMCI_RW),
	OMCI_ATTR(3, 91, 16, OMCI_RW),
	OMCI_ATTR(2, 107, 1, OMCI_RW),
	OMCI_ATTR(1, 108, 2, OMCI_R),
};

static const struct omci_attr_desc omci_fh_65327_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),
	OMCI_ATTR(14, 1, 16, OMCI_RW),
	OMCI_ATTR(13, 17, 16, OMCI_RW),
	OMCI_ATTR(12, 33, 16, OMCI_RW),
	OMCI_ATTR(11, 49, 16, OMCI_RW),
	OMCI_ATTR(10, 65, 16, OMCI_RW),
	OMCI_ATTR(9, 81, 16, OMCI_RW),
	OMCI_ATTR(8, 97, 16, OMCI_RW),
	OMCI_ATTR(7, 113, 16, OMCI_RW),
	OMCI_ATTR(6, 129, 1, OMCI_RW),
	OMCI_ATTR(5, 130, 1, OMCI_RW),
	OMCI_ATTR(4, 131, 1, OMCI_RW),
	OMCI_ATTR(3, 132, 1, OMCI_RW),
	OMCI_ATTR(2, 133, 2, OMCI_RW),
	OMCI_ATTR(1, 135, 2, OMCI_R),
	OMCI_ATTR(0, 137, 2, OMCI_RW),
};

static const struct omci_attr_desc omci_fh_65328_attrs[] = {
	OMCI_ATTR(15, 0, 2, OMCI_RW),
	OMCI_ATTR(14, 2, 16, OMCI_RW),
	OMCI_ATTR(13, 18, 16, OMCI_RW),
	OMCI_ATTR(12, 34, 16, OMCI_RW),
	OMCI_ATTR(11, 50, 16, OMCI_RW),
	OMCI_ATTR(10, 66, 16, OMCI_RW),
	OMCI_ATTR(9, 82, 16, OMCI_RW),
	OMCI_ATTR(8, 98, 16, OMCI_RW),
	OMCI_ATTR(7, 114, 16, OMCI_RW),
	OMCI_ATTR(6, 130, 2, OMCI_RW),
	OMCI_ATTR(5, 132, 16, OMCI_RW),
	OMCI_ATTR(4, 148, 16, OMCI_RW),
	OMCI_ATTR(3, 164, 4, OMCI_RW),
	OMCI_ATTR(2, 168, 2, OMCI_RW),
};

static const struct omci_attr_desc omci_fh_65329_attrs[] = {
	OMCI_ATTR(15, 0, 4, OMCI_RW_SC),
	OMCI_ATTR(14, 4, 4, OMCI_RW_SC),
	OMCI_ATTR(13, 8, 4, OMCI_RW_SC),
	OMCI_ATTR(12, 12, 4, OMCI_RW_SC),
	OMCI_ATTR(11, 16, 4, OMCI_RW_SC),
	OMCI_ATTR(10, 20, 19, OMCI_RW),
	OMCI_ATTR(9, 39, 19, OMCI_RW),
	OMCI_ATTR(8, 58, 19, OMCI_RW),
	OMCI_ATTR(7, 77, 19, OMCI_RW),
	OMCI_ATTR(6, 96, 1, OMCI_RW),
	OMCI_ATTR(5, 97, 19, OMCI_RW),
};

static const struct omci_attr_desc omci_fh_65333_attrs[] = {
	OMCI_ATTR(15, 0, 4, OMCI_RW),
	OMCI_ATTR(14, 4, 4, OMCI_RW),
};

static const struct omci_attr_desc omci_fh_65338_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
	OMCI_ATTR(14, 1, 1, OMCI_RW_SC),
	OMCI_ATTR(13, 2, 2, OMCI_RW_SC),
	OMCI_ATTR(12, 4, 2, OMCI_RW_SC),
	OMCI_ATTR(11, 6, 1, OMCI_RW),
	OMCI_ATTR(10, 7, 2, OMCI_RW),
	OMCI_ATTR(9, 9, 2, OMCI_RW),
	OMCI_ATTR(8, 11, 2, OMCI_RW),
};

static const struct omci_attr_desc omci_fh_65363_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),
	OMCI_ATTR(14, 1, 12, OMCI_R),
	OMCI_ATTR(13, 13, 2, OMCI_RW),
	OMCI_ATTR(12, 15, 2, OMCI_RW),
	OMCI_ATTR(11, 17, 2, OMCI_RW),
	OMCI_ATTR(10, 19, 6, OMCI_R),
	OMCI_ATTR(9, 25, 2, OMCI_R),
	OMCI_ATTR(8, 27, 1, OMCI_R),
	OMCI_ATTR(7, 28, 1, OMCI_RW),
	OMCI_ATTR(6, 29, 1, OMCI_RW),
	OMCI_ATTR(5, 30, 20, OMCI_R),
	OMCI_ATTR(4, 50, 4, OMCI_R),
};

static const struct omci_attr_desc omci_fh_65411_attrs[] = {
	OMCI_ATTR(15, 0, 2, OMCI_R),
	OMCI_ATTR(14, 2, 1, OMCI_R),
	OMCI_ATTR(13, 3, 1, OMCI_RW),
};

static const struct omci_attr_desc omci_ctc_250_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
	OMCI_ATTR(14, 1, 1, OMCI_RW_SC),
	OMCI_ATTR(13, 2, 1, OMCI_RW_SC),
	OMCI_ATTR(12, 3, 2, OMCI_RW_SC),
	OMCI_ATTR(11, 5, 25, OMCI_RW),
	OMCI_ATTR(10, 30, 25, OMCI_RW),
	OMCI_ATTR(9, 55, 1, OMCI_R),
	OMCI_ATTR(8, 56, 4, OMCI_R),
	OMCI_ATTR(7, 60, 2, OMCI_RW),
	OMCI_ATTR(6, 62, 2, OMCI_RW),
};

static const struct omci_attr_desc omci_ctc_65282_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
	OMCI_ATTR(14, 1, 1, OMCI_RW_SC),
	OMCI_ATTR(13, 2, 24, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_ctc_65320_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),
	OMCI_ATTR(14, 1, 16, OMCI_R),
	OMCI_ATTR(13, 17, 3, OMCI_R),
	OMCI_ATTR(12, 20, 16, OMCI_R),
	OMCI_ATTR(11, 36, 4, OMCI_R),
	OMCI_ATTR(10, 40, 16, OMCI_R),
	OMCI_ATTR(9, 56, 8, OMCI_R),
	OMCI_ATTR(8, 64, 1, OMCI_R),
};

static const struct omci_attr_desc omci_ctc_65321_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
	OMCI_ATTR(14, 1, 2, OMCI_RW_SC),
	OMCI_ATTR(13, 3, 2, OMCI_RW_SC),
	OMCI_ATTR(12, 5, 2, OMCI_RW),
	OMCI_ATTR(11, 7, 2, OMCI_RW_SC),
	OMCI_ATTR(10, 9, 2, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_ctc_65380_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
	OMCI_ATTR(14, 1, 1, OMCI_RW_SC),
	OMCI_ATTR(13, 2, 2, OMCI_RW_SC),
	OMCI_ATTR(12, 4, 1, OMCI_RW_SC),
	OMCI_ATTR(11, 5, 1, OMCI_RW_SC),
	OMCI_ATTR(10, 6, 1, OMCI_RW_SC),
	OMCI_ATTR(9, 7, 2, OMCI_RW_SC),
	OMCI_ATTR(8, 9, 2, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_ctc_65381_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
	OMCI_ATTR(14, 1, 30, OMCI_RW_SC),
	OMCI_ATTR(13, 31, 30, OMCI_RW_SC),
	OMCI_ATTR(12, 61, 1, OMCI_RW_SC),
	OMCI_ATTR(11, 62, 1, OMCI_RW_SC),
	OMCI_ATTR(10, 63, 1, OMCI_RW_SC),
	OMCI_ATTR(9, 64, 4, OMCI_RW_SC),
	OMCI_ATTR(8, 68, 4, OMCI_RW_SC),
	OMCI_ATTR(7, 72, 4, OMCI_RW_SC),
	OMCI_ATTR(6, 76, 4, OMCI_RW_SC),
	OMCI_ATTR(5, 80, 4, OMCI_RW_SC),
	OMCI_ATTR(4, 84, 1, OMCI_RW_SC),
	OMCI_ATTR(3, 85, 1, OMCI_RW_SC),
	OMCI_ATTR(2, 86, 30, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_ctc_65385_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
	OMCI_ATTR(14, 1, 1, OMCI_RW_SC),
	OMCI_ATTR(13, 2, 24, OMCI_RW_SC),
	OMCI_ATTR(12, 26, 1, OMCI_RW_SC),
	OMCI_ATTR(11, 27, 1, OMCI_RW_SC),
	OMCI_ATTR(10, 28, 2, OMCI_RW_SC),
	OMCI_ATTR(9, 30, 2, OMCI_RW_SC),
	OMCI_ATTR(8, 32, 2, OMCI_RW_SC),
	OMCI_ATTR(7, 34, 1, OMCI_RW_SC),
	OMCI_ATTR(6, 35, 1, OMCI_RW_SC),
	OMCI_ATTR(5, 36, 1, OMCI_RW_SC),
	OMCI_ATTR(4, 37, 1, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_ctc_65386_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
	OMCI_ATTR(14, 1, 24, OMCI_RW_SC),
	OMCI_ATTR(13, 25, 1, OMCI_RW_SC),
	OMCI_ATTR(12, 26, 1, OMCI_RW_SC),
	OMCI_ATTR(11, 27, 1, OMCI_RW_SC),
	OMCI_ATTR(10, 28, 26, OMCI_RW_SC),
	OMCI_ATTR(9, 54, 26, OMCI_RW_SC),
	OMCI_ATTR(8, 80, 26, OMCI_RW_SC),
	OMCI_ATTR(7, 106, 26, OMCI_RW_SC),
	OMCI_ATTR(6, 132, 1, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_ctc_65523_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),
	OMCI_ATTR(14, 1, 1, OMCI_RW),
};

static const struct omci_attr_desc omci_ctc_65528_attrs[] = {
	OMCI_ATTR(15, 0, 4, OMCI_R),
	OMCI_ATTR(14, 4, 2, OMCI_RW),
	OMCI_ATTR(13, 6, 2, OMCI_RW),
	OMCI_ATTR(12, 8, 2, OMCI_RW),
	OMCI_ATTR(11, 10, 2, OMCI_RW),
	OMCI_ATTR(10, 12, 7, OMCI_RW),
};

static const struct omci_attr_desc omci_ctc_65529_attrs[] = {
	OMCI_ATTR(15, 0, 4, OMCI_R),
	OMCI_ATTR(14, 4, 1, OMCI_R),
	OMCI_ATTR(13, 5, 1, OMCI_R),
	OMCI_ATTR(12, 6, 1, OMCI_R),
	OMCI_ATTR(11, 7, 1, OMCI_R),
};

static const struct omci_attr_desc omci_ctc_65530_attrs[] = {
	OMCI_ATTR(15, 0, 4, OMCI_R),
	OMCI_ATTR(14, 4, 24, OMCI_R),
	OMCI_ATTR(13, 28, 12, OMCI_R),
	OMCI_ATTR(12, 40, 1, OMCI_RW),
};

static const struct omci_attr_desc omci_ctc_65531_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
	OMCI_ATTR(14, 1, 1, OMCI_RW_SC),
	OMCI_ATTR(13, 2, 1, OMCI_RW_SC),
	OMCI_ATTR(12, 3, 2, OMCI_RW_SC),
	OMCI_ATTR(11, 5, 1, OMCI_RW_SC),
	OMCI_ATTR(10, 6, 4, OMCI_RW_SC),
	OMCI_ATTR(9, 10, 0, OMCI_RW),
	OMCI_ATTR(8, 10, 0, OMCI_RW),
	OMCI_ATTR(7, 10, 0, OMCI_R),
	OMCI_ATTR(6, 10, 1, OMCI_RW_SC),
	OMCI_ATTR(5, 11, 16, OMCI_RW),
	OMCI_ATTR(4, 27, 4, OMCI_RW_SC),
	OMCI_ATTR(3, 31, 4, OMCI_RW_SC),
	OMCI_ATTR(2, 35, 4, OMCI_RW),
	OMCI_ATTR(1, 39, 1, OMCI_RW),
	OMCI_ATTR(0, 40, 3, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_nokia_65295_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),
	OMCI_ATTR(14, 1, 2, OMCI_R),
	OMCI_ATTR(13, 3, 1, OMCI_R),
	OMCI_ATTR(12, 4, 2, OMCI_R),
	OMCI_ATTR(11, 6, 1, OMCI_R),
	OMCI_ATTR(10, 7, 2, OMCI_R),
	OMCI_ATTR(9, 9, 1, OMCI_R),
	OMCI_ATTR(8, 10, 2, OMCI_R),
	OMCI_ATTR(7, 12, 1, OMCI_R),
	OMCI_ATTR(6, 13, 2, OMCI_R),
};

static const struct omci_attr_desc omci_nokia_65296_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),
	OMCI_ATTR(14, 1, 1, OMCI_RW),
	OMCI_ATTR(13, 2, 4, OMCI_RW),
	OMCI_ATTR(12, 6, 1, OMCI_RW),
	OMCI_ATTR(11, 7, 1, OMCI_RW),
	OMCI_ATTR(10, 8, 1, OMCI_RW),
	OMCI_ATTR(9, 9, 4, OMCI_RW),
	OMCI_ATTR(8, 13, 1, OMCI_RW),
	OMCI_ATTR(7, 14, 1, OMCI_RW),
	OMCI_ATTR(6, 15, 12, OMCI_R),
	OMCI_ATTR(5, 27, 4, OMCI_R),
	OMCI_ATTR(4, 31, 25, OMCI_RW),
	OMCI_ATTR(3, 56, 6, OMCI_R),
	OMCI_ATTR(2, 62, 2, OMCI_R),
};

static const struct omci_attr_desc omci_nokia_65297_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),
	OMCI_ATTR(14, 1, 1, OMCI_RW),
	OMCI_ATTR(13, 2, 2, OMCI_RW),
	OMCI_ATTR(12, 4, 1, OMCI_RW),
	OMCI_ATTR(11, 5, 1, OMCI_RW),
	OMCI_ATTR(10, 6, 1, OMCI_RW),
	OMCI_ATTR(9, 7, 1, OMCI_RW),
	OMCI_ATTR(8, 8, 1, OMCI_RW),
	OMCI_ATTR(7, 9, 1, OMCI_RW),
	OMCI_ATTR(6, 10, 1, OMCI_RW),
	OMCI_ATTR(5, 11, 1, OMCI_RW),
};

static const struct omci_attr_desc omci_ctc_65408_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_W),
};

static const struct omci_attr_desc omci_ctc_65527_attrs[] = {
	OMCI_ATTR(15, 0, 4, OMCI_RW),
	OMCI_ATTR(14, 4, 4, OMCI_RW),
	OMCI_ATTR(13, 8, 2, OMCI_RW),
	OMCI_ATTR(12, 10, 2, OMCI_RW),
	OMCI_ATTR(11, 12, 2, OMCI_RW),
	OMCI_ATTR(10, 14, 8, OMCI_RW),
	OMCI_ATTR(9, 22, 4, OMCI_RW),
	OMCI_ATTR(8, 26, 8, OMCI_RW),
};

/* Genexis Ethernet PM history data 4: two flags, then ten counters */
static const struct omci_attr_desc omci_genexis_255_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),
	OMCI_ATTR(14, 1, 2, OMCI_RW_SC),
	OMCI_ATTR(13, 3, 1, OMCI_RW_SC),
	OMCI_ATTR(12, 4, 4, OMCI_R),
	OMCI_ATTR(11, 8, 4, OMCI_R),
	OMCI_ATTR(10, 12, 4, OMCI_R),
	OMCI_ATTR(9, 16, 4, OMCI_R),
	OMCI_ATTR(8, 20, 4, OMCI_R),
	OMCI_ATTR(7, 24, 4, OMCI_R),
	OMCI_ATTR(6, 28, 4, OMCI_R),
	OMCI_ATTR(5, 32, 4, OMCI_R),
	OMCI_ATTR(4, 36, 4, OMCI_R),
	OMCI_ATTR(3, 40, 4, OMCI_R),
};

static const struct omci_attr_desc omci_nokia_65305_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),
	OMCI_ATTR(14, 1, 6, OMCI_RW),
};

static const struct omci_attr_desc omci_nokia_65306_attrs[] = {
	OMCI_ATTR(15, 0, 19, OMCI_RW),
};

static const struct omci_attr_desc omci_omci_attrs[] = {
	OMCI_ATTR(15, 0, 4, OMCI_R),
	OMCI_ATTR(14, 4, 4, OMCI_R),
};

static const struct omci_attr_desc omci_managed_entity_attrs[] = {
	OMCI_ATTR(15, 0, 25, OMCI_R),
	OMCI_ATTR(14, 25, 4, OMCI_R),
	OMCI_ATTR(13, 29, 1, OMCI_R),
	OMCI_ATTR(12, 30, 4, OMCI_R),
	OMCI_ATTR(11, 34, 4, OMCI_R),
	OMCI_ATTR(10, 38, 4, OMCI_R),
	OMCI_ATTR(9, 42, 4, OMCI_R),
	OMCI_ATTR(8, 46, 1, OMCI_R),
};

static const struct omci_attr_desc omci_attribute_attrs[] = {
	OMCI_ATTR(15, 0, 25, OMCI_R),
	OMCI_ATTR(14, 25, 2, OMCI_R),
	OMCI_ATTR(13, 27, 1, OMCI_R),
	OMCI_ATTR(12, 28, 1, OMCI_R),
	OMCI_ATTR(11, 29, 4, OMCI_R),
	OMCI_ATTR(10, 33, 4, OMCI_R),
	OMCI_ATTR(9, 37, 4, OMCI_R),
	OMCI_ATTR(8, 41, 4, OMCI_R),
	OMCI_ATTR(7, 45, 1, OMCI_R),
};

/* G.988 class 24, Ethernet performance monitoring history data */
static const struct omci_attr_desc omci_ethernet_pm_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),	/* Interval end time */
	OMCI_ATTR(14, 1, 2, OMCI_RW_SC),	/* Threshold data 1/2 ID */
	OMCI_ATTR(13, 3, 4, OMCI_R),	/* FCS errors */
	OMCI_ATTR(12, 7, 4, OMCI_R),	/* Excessive collision counter */
	OMCI_ATTR(11, 11, 4, OMCI_R),	/* Late collision counter */
	OMCI_ATTR(10, 15, 4, OMCI_R),	/* Frames too long */
	OMCI_ATTR(9, 19, 4, OMCI_R),	/* Buffer overflows on receive */
	OMCI_ATTR(8, 23, 4, OMCI_R),	/* Buffer overflows on transmit */
	OMCI_ATTR(7, 27, 4, OMCI_R),	/* Single collision frame counter */
	OMCI_ATTR(6, 31, 4, OMCI_R),	/* Multiple collisions frame counter */
	OMCI_ATTR(5, 35, 4, OMCI_R),	/* SQE counter */
	OMCI_ATTR(4, 39, 4, OMCI_R),	/* Deferred transmission counter */
	OMCI_ATTR(3, 43, 4, OMCI_R),	/* Internal MAC transmit error counter */
	OMCI_ATTR(2, 47, 4, OMCI_R),	/* Carrier sense error counter */
	OMCI_ATTR(1, 51, 4, OMCI_R),	/* Alignment error counter */
	OMCI_ATTR(0, 55, 4, OMCI_R),	/* Internal MAC receive error counter */
};

/* G.988 class 49, MAC bridge port filter table data */
static const struct omci_attr_desc omci_mac_bridge_port_filter_table_attrs[] = {
	OMCI_ATTR(15, 0, 8, OMCI_RW),	/* MAC filter table */
};

/* G.988 class 50, MAC bridge port bridge table data */
static const struct omci_attr_desc omci_mac_bridge_port_bridge_table_attrs[] = {
	OMCI_ATTR(15, 0, 8, OMCI_R),	/* Bridge table */
};

/* G.988 class 51, MAC bridge performance monitoring history data */
static const struct omci_attr_desc omci_mac_bridge_pm_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),	/* Interval end time */
	OMCI_ATTR(14, 1, 2, OMCI_RW_SC),	/* Threshold data 1/2 ID */
	OMCI_ATTR(13, 3, 4, OMCI_R),	/* Bridge learning entry discard count */
};

/* G.988 class 52, MAC bridge port performance monitoring history data */
static const struct omci_attr_desc omci_mac_bridge_port_pm_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),	/* Interval end time */
	OMCI_ATTR(14, 1, 2, OMCI_RW_SC),	/* Threshold data 1/2 ID */
	OMCI_ATTR(13, 3, 4, OMCI_R),	/* Forwarded frame counter */
	OMCI_ATTR(12, 7, 4, OMCI_R),	/* Delay exceeded discard counter */
	OMCI_ATTR(11, 11, 4, OMCI_R),	/* MTU exceeded discard counter */
	OMCI_ATTR(10, 15, 4, OMCI_R),	/* Received frame counter */
	OMCI_ATTR(9, 19, 4, OMCI_R),	/* Received and discarded counter */
};

/* G.988 class 53, Physical path termination point POTS UNI */
static const struct omci_attr_desc omci_pptp_pots_uni_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),	/* Administrative state */
	OMCI_ATTR(14, 1, 2, OMCI_RW),	/* Interworking TP pointer */
	OMCI_ATTR(13, 3, 1, OMCI_RW),	/* ARC */
	OMCI_ATTR(12, 4, 1, OMCI_RW),	/* ARC interval */
	OMCI_ATTR(11, 5, 1, OMCI_RW),	/* Impedance */
	OMCI_ATTR(10, 6, 1, OMCI_RW),	/* Transmission path */
	OMCI_ATTR(9, 7, 1, OMCI_RW),	/* Rx gain */
	OMCI_ATTR(8, 8, 1, OMCI_RW),	/* Tx gain */
	OMCI_ATTR(7, 9, 1, OMCI_R),	/* Operational state */
	OMCI_ATTR(6, 10, 1, OMCI_R),	/* Hook state */
	OMCI_ATTR(5, 11, 2, OMCI_RW),	/* POTS holdover time */
	OMCI_ATTR(4, 13, 1, OMCI_RW),	/* Nominal feed voltage */
	OMCI_ATTR(3, 14, 1, OMCI_RW),	/* Loss of softswitch */
};

/* G.988 class 58, Voice service profile */
static const struct omci_attr_desc omci_voice_service_profile_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),	/* Announcement type */
	OMCI_ATTR(14, 1, 2, OMCI_RW_SC),	/* Jitter target */
	OMCI_ATTR(13, 3, 2, OMCI_RW_SC),	/* Jitter buffer max */
	OMCI_ATTR(12, 5, 1, OMCI_RW_SC),	/* Echo cancel ind */
	OMCI_ATTR(11, 6, 2, OMCI_RW_SC),	/* PSTN protocol variant */
	OMCI_ATTR(10, 8, 2, OMCI_RW_SC),	/* DTMF digit levels */
	OMCI_ATTR(9, 10, 2, OMCI_RW_SC),	/* DTMF digit duration */
	OMCI_ATTR(8, 12, 2, OMCI_RW_SC),	/* Hook flash minimum time */
	OMCI_ATTR(7, 14, 2, OMCI_RW_SC),	/* Hook flash maximum time */
	OMCI_ATTR(6, 16, 20, OMCI_RW),	/* Tone pattern table */
	OMCI_ATTR(5, 36, 7, OMCI_RW),	/* Tone event table */
	OMCI_ATTR(4, 43, 5, OMCI_RW),	/* Ringing pattern table */
	OMCI_ATTR(3, 48, 7, OMCI_RW),	/* Ringing event table */
	OMCI_ATTR(2, 55, 2, OMCI_RW_SC),	/* Network specific extensions pointer */
};

/* G.988 class 79, MAC bridge port filter preassign table */
static const struct omci_attr_desc omci_mac_bridge_port_filter_preassign_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),	/* IPv4 multicast filtering */
	OMCI_ATTR(14, 1, 1, OMCI_RW),	/* IPv6 multicast filtering */
	OMCI_ATTR(13, 2, 1, OMCI_RW),	/* IPv4 broadcast filtering */
	OMCI_ATTR(12, 3, 1, OMCI_RW),	/* RARP filtering */
	OMCI_ATTR(11, 4, 1, OMCI_RW),	/* IPX filtering */
	OMCI_ATTR(10, 5, 1, OMCI_RW),	/* NetBEUI filtering */
	OMCI_ATTR(9, 6, 1, OMCI_RW),	/* AppleTalk filtering */
	OMCI_ATTR(8, 7, 1, OMCI_RW),	/* Bridge management information filtering */
	OMCI_ATTR(7, 8, 1, OMCI_RW),	/* ARP filtering */
	OMCI_ATTR(6, 9, 1, OMCI_RW),	/* PPPoE broadcast filtering */
};

/* G.988 class 89, Ethernet performance monitoring history data 2 */
static const struct omci_attr_desc omci_ethernet_pm_2_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),	/* Interval end time */
	OMCI_ATTR(14, 1, 2, OMCI_RW_SC),	/* Threshold data 1/2 ID */
	OMCI_ATTR(13, 3, 4, OMCI_R),	/* PPPoE filtered frame counter */
};

/* G.988 class 133, ONU power shedding */
static const struct omci_attr_desc omci_onu_power_shedding_attrs[] = {
	OMCI_ATTR(15, 0, 2, OMCI_RW),	/* Restore power timer reset interval */
	OMCI_ATTR(14, 2, 2, OMCI_RW),	/* Data class shedding interval */
	OMCI_ATTR(13, 4, 2, OMCI_RW),	/* Voice class shedding interval */
	OMCI_ATTR(12, 6, 2, OMCI_RW),	/* Video overlay class shedding interval */
	OMCI_ATTR(11, 8, 2, OMCI_RW),	/* Video return class shedding interval */
	OMCI_ATTR(10, 10, 2, OMCI_RW),	/* DSL class shedding interval */
	OMCI_ATTR(9, 12, 2, OMCI_RW),	/* ATM class shedding interval */
	OMCI_ATTR(8, 14, 2, OMCI_RW),	/* CES class shedding interval */
	OMCI_ATTR(7, 16, 2, OMCI_RW),	/* Frame class shedding interval */
	OMCI_ATTR(6, 18, 2, OMCI_RW),	/* SDH-SONET class shedding interval */
	OMCI_ATTR(5, 20, 2, OMCI_R),	/* Shedding status */
};

/* G.988 class 134, IP host config data */
static const struct omci_attr_desc omci_ip_host_config_data_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),	/* IP options */
	OMCI_ATTR(14, 1, 6, OMCI_R),	/* MAC address */
	OMCI_ATTR(13, 7, 25, OMCI_RW),	/* ONU identifier */
	OMCI_ATTR(12, 32, 4, OMCI_RW),	/* IP address */
	OMCI_ATTR(11, 36, 4, OMCI_RW),	/* Mask */
	OMCI_ATTR(10, 40, 4, OMCI_RW),	/* Gateway */
	OMCI_ATTR(9, 44, 4, OMCI_RW),	/* Primary DNS */
	OMCI_ATTR(8, 48, 4, OMCI_RW),	/* Secondary DNS */
	OMCI_ATTR(7, 52, 4, OMCI_R),	/* Current address */
	OMCI_ATTR(6, 56, 4, OMCI_R),	/* Current mask */
	OMCI_ATTR(5, 60, 4, OMCI_R),	/* Current gateway */
	OMCI_ATTR(4, 64, 4, OMCI_R),	/* Current primary DNS */
	OMCI_ATTR(3, 68, 4, OMCI_R),	/* Current secondary DNS */
	OMCI_ATTR(2, 72, 25, OMCI_R),	/* Domain name */
	OMCI_ATTR(1, 97, 25, OMCI_R),	/* Host name */
	OMCI_ATTR(0, 122, 2, OMCI_RW),	/* Relay agent options */
};

/* G.988 class 136, TCP/UDP config data */
static const struct omci_attr_desc omci_tcp_udp_config_data_attrs[] = {
	OMCI_ATTR(15, 0, 2, OMCI_RW_SC),	/* Port ID */
	OMCI_ATTR(14, 2, 1, OMCI_RW_SC),	/* Protocol */
	OMCI_ATTR(13, 3, 1, OMCI_RW_SC),	/* TOS/diffserv field */
	OMCI_ATTR(12, 4, 2, OMCI_RW_SC),	/* IP host pointer */
};

/* G.988 class 137, Network address */
static const struct omci_attr_desc omci_network_address_attrs[] = {
	OMCI_ATTR(15, 0, 2, OMCI_RW_SC),	/* Security pointer */
	OMCI_ATTR(14, 2, 2, OMCI_RW_SC),	/* Address pointer */
};

/* G.988 class 138, VoIP config data */
static const struct omci_attr_desc omci_voip_config_data_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),	/* Available signalling protocols */
	OMCI_ATTR(14, 1, 1, OMCI_RW),	/* Signalling protocol used */
	OMCI_ATTR(13, 2, 4, OMCI_R),	/* Available VoIP configuration methods */
	OMCI_ATTR(12, 6, 1, OMCI_RW),	/* VoIP configuration method used */
	OMCI_ATTR(11, 7, 2, OMCI_RW),	/* VoIP configuration address pointer */
	OMCI_ATTR(10, 9, 1, OMCI_R),	/* VoIP configuration state */
	OMCI_ATTR(9, 10, 1, OMCI_W),	/* Retrieve profile */
	OMCI_ATTR(8, 11, 25, OMCI_R),	/* Profile version */
};

/* G.988 class 139, VoIP voice CTP */
static const struct omci_attr_desc omci_voip_voice_ctp_attrs[] = {
	OMCI_ATTR(15, 0, 2, OMCI_RW_SC),	/* User protocol pointer */
	OMCI_ATTR(14, 2, 2, OMCI_RW_SC),	/* PPTP pointer */
	OMCI_ATTR(13, 4, 2, OMCI_RW_SC),	/* VoIP media profile pointer */
	OMCI_ATTR(12, 6, 1, OMCI_RW_SC),	/* Signalling code */
};

/* G.988 class 140, Call control performance monitoring history data */
static const struct omci_attr_desc omci_call_control_pm_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),	/* Interval end time */
	OMCI_ATTR(14, 1, 2, OMCI_RW_SC),	/* Threshold data 1/2 ID */
	OMCI_ATTR(13, 3, 4, OMCI_R),	/* Call setup failures */
	OMCI_ATTR(12, 7, 4, OMCI_R),	/* Call setup timer */
	OMCI_ATTR(11, 11, 4, OMCI_R),	/* Call terminate failures */
	OMCI_ATTR(10, 15, 4, OMCI_R),	/* Analog port releases */
	OMCI_ATTR(9, 19, 4, OMCI_R),	/* Analog port off-hook timer */
};

/* G.988 class 141, VoIP line status */
static const struct omci_attr_desc omci_voip_line_status_attrs[] = {
	OMCI_ATTR(15, 0, 2, OMCI_R),	/* VoIP codec used */
	OMCI_ATTR(14, 2, 1, OMCI_R),	/* VoIP voice server status */
	OMCI_ATTR(13, 3, 1, OMCI_R),	/* VoIP port session type */
	OMCI_ATTR(12, 4, 2, OMCI_R),	/* VoIP call 1 packet period */
	OMCI_ATTR(11, 6, 2, OMCI_R),	/* VoIP call 2 packet period */
	OMCI_ATTR(10, 8, 25, OMCI_R),	/* VoIP call 1 dest addr */
	OMCI_ATTR(9, 33, 25, OMCI_R),	/* VoIP call 2 dest addr */
	OMCI_ATTR(8, 58, 1, OMCI_R),	/* VoIP line state */
	OMCI_ATTR(7, 59, 1, OMCI_R),	/* Emergency call status */
};

/* G.988 class 142, VoIP media profile */
static const struct omci_attr_desc omci_voip_media_profile_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),	/* Fax mode */
	OMCI_ATTR(14, 1, 2, OMCI_RW_SC),	/* Voice service profile pointer */
	OMCI_ATTR(13, 3, 1, OMCI_RW_SC),	/* Codec selection (1st order) */
	OMCI_ATTR(12, 4, 1, OMCI_RW_SC),	/* Packet period selection (1st order) */
	OMCI_ATTR(11, 5, 1, OMCI_RW_SC),	/* Silence suppression (1st order) */
	OMCI_ATTR(10, 6, 1, OMCI_RW_SC),	/* Codec selection (2nd order) */
	OMCI_ATTR(9, 7, 1, OMCI_RW_SC),	/* Packet period selection (2nd order) */
	OMCI_ATTR(8, 8, 1, OMCI_RW_SC),	/* Silence suppression (2nd order) */
	OMCI_ATTR(7, 9, 1, OMCI_RW_SC),	/* Codec selection (3rd order) */
	OMCI_ATTR(6, 10, 1, OMCI_RW_SC),	/* Packet period selection (3rd order) */
	OMCI_ATTR(5, 11, 1, OMCI_RW_SC),	/* Silence suppression (3rd order) */
	OMCI_ATTR(4, 12, 1, OMCI_RW_SC),	/* Codec selection (4th order) */
	OMCI_ATTR(3, 13, 1, OMCI_RW_SC),	/* Packet period selection (4th order) */
	OMCI_ATTR(2, 14, 1, OMCI_RW_SC),	/* Silence suppression (4th order) */
	OMCI_ATTR(1, 15, 1, OMCI_RW_SC),	/* OOB DTMF */
	OMCI_ATTR(0, 16, 2, OMCI_RW_SC),	/* RTP profile pointer */
};

/* G.988 class 143, RTP profile data */
static const struct omci_attr_desc omci_rtp_profile_data_attrs[] = {
	OMCI_ATTR(15, 0, 2, OMCI_RW_SC),	/* Local port min */
	OMCI_ATTR(14, 2, 2, OMCI_RW_SC),	/* Local port max */
	OMCI_ATTR(13, 4, 1, OMCI_RW_SC),	/* DSCP mark */
	OMCI_ATTR(12, 5, 1, OMCI_RW_SC),	/* Piggyback events */
	OMCI_ATTR(11, 6, 1, OMCI_RW_SC),	/* Tone events */
	OMCI_ATTR(10, 7, 1, OMCI_RW_SC),	/* DTMF events */
	OMCI_ATTR(9, 8, 1, OMCI_RW_SC),	/* CAS events */
	OMCI_ATTR(8, 9, 2, OMCI_RW),	/* IP host config pointer */
};

/* G.988 class 144, RTP performance monitoring history data */
static const struct omci_attr_desc omci_rtp_pm_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),	/* Interval end time */
	OMCI_ATTR(14, 1, 2, OMCI_RW_SC),	/* Threshold data 1/2 ID */
	OMCI_ATTR(13, 3, 4, OMCI_R),	/* RTP errors */
	OMCI_ATTR(12, 7, 4, OMCI_R),	/* Packet loss */
	OMCI_ATTR(11, 11, 4, OMCI_R),	/* Maximum jitter */
	OMCI_ATTR(10, 15, 4, OMCI_R),	/* Maximum time between RTCP packets */
	OMCI_ATTR(9, 19, 4, OMCI_R),	/* Buffer underflows */
	OMCI_ATTR(8, 23, 4, OMCI_R),	/* Buffer overflows */
};

/* G.988 class 145, Network dial plan table */
static const struct omci_attr_desc omci_network_dial_plan_table_attrs[] = {
	OMCI_ATTR(15, 0, 2, OMCI_R),	/* Dial plan number */
	OMCI_ATTR(14, 2, 2, OMCI_R_SC),	/* Dial plan table max size */
	OMCI_ATTR(13, 4, 2, OMCI_RW_SC),	/* Critical dial timeout */
	OMCI_ATTR(12, 6, 2, OMCI_RW_SC),	/* Partial dial timeout */
	OMCI_ATTR(11, 8, 1, OMCI_RW_SC),	/* Dial plan format */
	OMCI_ATTR(10, 9, 30, OMCI_RW),	/* Dial plan table */
};

/* G.988 class 146, VoIP application service profile */
static const struct omci_attr_desc omci_voip_app_service_profile_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),	/* CID features */
	OMCI_ATTR(14, 1, 1, OMCI_RW_SC),	/* Call waiting features */
	OMCI_ATTR(13, 2, 2, OMCI_RW_SC),	/* Call progress or transfer features */
	OMCI_ATTR(12, 4, 2, OMCI_RW_SC),	/* Call presentation features */
	OMCI_ATTR(11, 6, 1, OMCI_RW_SC),	/* Direct connect feature */
	OMCI_ATTR(10, 7, 2, OMCI_RW_SC),	/* Direct connect URI pointer */
	OMCI_ATTR(9, 9, 2, OMCI_RW_SC),	/* Bridged line agent URI pointer */
	OMCI_ATTR(8, 11, 2, OMCI_RW_SC),	/* Conference factory URI pointer */
	OMCI_ATTR(7, 13, 2, OMCI_RW),	/* Dial tone feature delay/warmline timer */
};

/* G.988 class 147, VoIP feature access codes */
static const struct omci_attr_desc omci_voip_feature_access_codes_attrs[] = {
	OMCI_ATTR(15, 0, 5, OMCI_RW),	/* Cancel call waiting */
	OMCI_ATTR(14, 5, 5, OMCI_RW),	/* Call hold */
	OMCI_ATTR(13, 10, 5, OMCI_RW),	/* Call park */
	OMCI_ATTR(12, 15, 5, OMCI_RW),	/* Caller ID activate */
	OMCI_ATTR(11, 20, 5, OMCI_RW),	/* Caller ID deactivate */
	OMCI_ATTR(10, 25, 5, OMCI_RW),	/* Do not disturb activation */
	OMCI_ATTR(9, 30, 5, OMCI_RW),	/* Do not disturb deactivation */
	OMCI_ATTR(8, 35, 5, OMCI_RW),	/* Do not disturb PIN change */
	OMCI_ATTR(7, 40, 5, OMCI_RW),	/* Emergency service number */
	OMCI_ATTR(6, 45, 5, OMCI_RW),	/* Intercom service */
	OMCI_ATTR(5, 50, 5, OMCI_RW),	/* Unattended/blind call transfer */
	OMCI_ATTR(4, 55, 5, OMCI_RW),	/* Attended call transfer */
};

/* G.988 class 148, Authentication security method */
static const struct omci_attr_desc omci_auth_method_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),	/* Validation scheme */
	OMCI_ATTR(14, 1, 25, OMCI_RW),	/* Username 1 */
	OMCI_ATTR(13, 26, 25, OMCI_RW),	/* Password */
	OMCI_ATTR(12, 51, 25, OMCI_RW),	/* Realm */
	OMCI_ATTR(11, 76, 25, OMCI_RW),	/* Username 2 */
};

/* G.988 class 150, SIP agent config data */
static const struct omci_attr_desc omci_sip_agent_config_data_attrs[] = {
	OMCI_ATTR(15, 0, 2, OMCI_RW_SC),	/* Proxy server address pointer */
	OMCI_ATTR(14, 2, 2, OMCI_RW_SC),	/* Outbound proxy address pointer */
	OMCI_ATTR(13, 4, 4, OMCI_RW_SC),	/* Primary SIP DNS */
	OMCI_ATTR(12, 8, 4, OMCI_RW_SC),	/* Secondary SIP DNS */
	OMCI_ATTR(11, 12, 2, OMCI_RW),	/* TCP/UDP pointer */
	OMCI_ATTR(10, 14, 4, OMCI_RW),	/* SIP reg exp time */
	OMCI_ATTR(9, 18, 4, OMCI_RW),	/* SIP rereg head start time */
	OMCI_ATTR(8, 22, 2, OMCI_RW_SC),	/* Host part URI */
	OMCI_ATTR(7, 24, 1, OMCI_R),	/* SIP status */
	OMCI_ATTR(6, 25, 2, OMCI_RW_SC),	/* SIP registrar */
	OMCI_ATTR(5, 27, 4, OMCI_RW_SC),	/* Softswitch */
	OMCI_ATTR(4, 31, 5, OMCI_RW),	/* SIP response table */
	OMCI_ATTR(3, 36, 1, OMCI_RW_SC),	/* SIP option transmit control */
	OMCI_ATTR(2, 37, 1, OMCI_R),	/* SIP URI format */
	OMCI_ATTR(1, 38, 2, OMCI_RW_SC),	/* Redundant SIP agent pointer */
};

/* G.988 class 151, SIP agent performance monitoring history data */
static const struct omci_attr_desc omci_sip_agent_pm_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),	/* Interval end time */
	OMCI_ATTR(14, 1, 2, OMCI_RW_SC),	/* Threshold data 1/2 ID */
	OMCI_ATTR(13, 3, 4, OMCI_R),	/* Transactions */
	OMCI_ATTR(12, 7, 4, OMCI_R),	/* Rx invite reqs */
	OMCI_ATTR(11, 11, 4, OMCI_R),	/* Rx invite retrans */
	OMCI_ATTR(10, 15, 4, OMCI_R),	/* Rx noninvite reqs */
	OMCI_ATTR(9, 19, 4, OMCI_R),	/* Rx noninvite retrans */
	OMCI_ATTR(8, 23, 4, OMCI_R),	/* Rx response */
	OMCI_ATTR(7, 27, 4, OMCI_R),	/* Rx response retransmissions */
	OMCI_ATTR(6, 31, 4, OMCI_R),	/* Tx invite reqs */
	OMCI_ATTR(5, 35, 4, OMCI_R),	/* Tx invite retrans */
	OMCI_ATTR(4, 39, 4, OMCI_R),	/* Tx noninvite reqs */
	OMCI_ATTR(3, 43, 4, OMCI_R),	/* Tx noninvite retrans */
	OMCI_ATTR(2, 47, 4, OMCI_R),	/* Tx response */
	OMCI_ATTR(1, 51, 4, OMCI_R),	/* Tx response retransmissions */
};

/* G.988 class 152, SIP call initiation performance monitoring history data */
static const struct omci_attr_desc omci_sip_call_init_pm_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),	/* Interval end time */
	OMCI_ATTR(14, 1, 2, OMCI_RW_SC),	/* Threshold data 1/2 ID */
	OMCI_ATTR(13, 3, 4, OMCI_R),	/* Failed to connect counter */
	OMCI_ATTR(12, 7, 4, OMCI_R),	/* Failed to validate counter */
	OMCI_ATTR(11, 11, 4, OMCI_R),	/* Timeout counter */
	OMCI_ATTR(10, 15, 4, OMCI_R),	/* Failure received counter */
	OMCI_ATTR(9, 19, 4, OMCI_R),	/* Failed to authenticate counter */
};

/* G.988 class 153, SIP user data */
static const struct omci_attr_desc omci_sip_user_data_attrs[] = {
	OMCI_ATTR(15, 0, 2, OMCI_RW_SC),	/* SIP agent pointer */
	OMCI_ATTR(14, 2, 2, OMCI_RW_SC),	/* User part AOR */
	OMCI_ATTR(13, 4, 25, OMCI_RW),	/* SIP display name */
	OMCI_ATTR(12, 29, 2, OMCI_RW_SC),	/* Username/password */
	OMCI_ATTR(11, 31, 2, OMCI_RW_SC),	/* Voicemail server SIP URI */
	OMCI_ATTR(10, 33, 4, OMCI_RW_SC),	/* Voicemail subscription expiration time */
	OMCI_ATTR(9, 37, 2, OMCI_RW_SC),	/* Network dial plan pointer */
	OMCI_ATTR(8, 39, 2, OMCI_RW_SC),	/* Application services profile pointer */
	OMCI_ATTR(7, 41, 2, OMCI_RW_SC),	/* Feature code pointer */
	OMCI_ATTR(6, 43, 2, OMCI_RW_SC),	/* PPTP pointer */
	OMCI_ATTR(5, 45, 1, OMCI_RW),	/* Release timer */
	OMCI_ATTR(4, 46, 1, OMCI_RW),	/* ROH timer */
};

/* G.988 class 157, Large string */
static const struct omci_attr_desc omci_large_string_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),	/* Number of parts */
	OMCI_ATTR(14, 1, 25, OMCI_RW),	/* Part 1 */
	OMCI_ATTR(13, 26, 25, OMCI_RW),	/* Part 2 */
	OMCI_ATTR(12, 51, 25, OMCI_RW),	/* Part 3 */
	OMCI_ATTR(11, 76, 25, OMCI_RW),	/* Part 4 */
	OMCI_ATTR(10, 101, 25, OMCI_RW),	/* Part 5 */
	OMCI_ATTR(9, 126, 25, OMCI_RW),	/* Part 6 */
	OMCI_ATTR(8, 151, 25, OMCI_RW),	/* Part 7 */
	OMCI_ATTR(7, 176, 25, OMCI_RW),	/* Part 8 */
	OMCI_ATTR(6, 201, 25, OMCI_RW),	/* Part 9 */
	OMCI_ATTR(5, 226, 25, OMCI_RW),	/* Part 10 */
	OMCI_ATTR(4, 251, 25, OMCI_RW),	/* Part 11 */
	OMCI_ATTR(3, 276, 25, OMCI_RW),	/* Part 12 */
	OMCI_ATTR(2, 301, 25, OMCI_RW),	/* Part 13 */
	OMCI_ATTR(1, 326, 25, OMCI_RW),	/* Part 14 */
	OMCI_ATTR(0, 351, 25, OMCI_RW),	/* Part 15 */
};

/* G.988 class 158, ONU remote debug */
static const struct omci_attr_desc omci_onu_remote_debug_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),	/* Command format */
	OMCI_ATTR(14, 1, 25, OMCI_W),	/* Command */
	OMCI_ATTR(13, 26, 25, OMCI_R),	/* Reply table */
};

/* G.988 class 273, Threshold data 1 */
static const struct omci_attr_desc omci_threshold_data_1_attrs[] = {
	OMCI_ATTR(15, 0, 4, OMCI_RW_SC),	/* Threshold value 1 */
	OMCI_ATTR(14, 4, 4, OMCI_RW_SC),	/* Threshold value 2 */
	OMCI_ATTR(13, 8, 4, OMCI_RW_SC),	/* Threshold value 3 */
	OMCI_ATTR(12, 12, 4, OMCI_RW_SC),	/* Threshold value 4 */
	OMCI_ATTR(11, 16, 4, OMCI_RW_SC),	/* Threshold value 5 */
	OMCI_ATTR(10, 20, 4, OMCI_RW_SC),	/* Threshold value 6 */
	OMCI_ATTR(9, 24, 4, OMCI_RW_SC),	/* Threshold value 7 */
};

/* G.988 class 274, Threshold data 2 */
static const struct omci_attr_desc omci_threshold_data_2_attrs[] = {
	OMCI_ATTR(15, 0, 4, OMCI_RW_SC),	/* Threshold value 8 */
	OMCI_ATTR(14, 4, 4, OMCI_RW_SC),	/* Threshold value 9 */
	OMCI_ATTR(13, 8, 4, OMCI_RW_SC),	/* Threshold value 10 */
	OMCI_ATTR(12, 12, 4, OMCI_RW_SC),	/* Threshold value 11 */
	OMCI_ATTR(11, 16, 4, OMCI_RW_SC),	/* Threshold value 12 */
	OMCI_ATTR(10, 20, 4, OMCI_RW_SC),	/* Threshold value 13 */
	OMCI_ATTR(9, 24, 4, OMCI_RW_SC),	/* Threshold value 14 */
};

/* G.988 class 276, GAL Ethernet performance monitoring history data */
static const struct omci_attr_desc omci_gal_ethernet_pm_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),	/* Interval end time */
	OMCI_ATTR(14, 1, 2, OMCI_RW_SC),	/* Threshold data 1/2 ID */
	OMCI_ATTR(13, 3, 4, OMCI_R),	/* Discarded frames */
};

/* G.988 class 296, Ethernet performance monitoring history data 3 */
static const struct omci_attr_desc omci_ethernet_pm_3_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),	/* Interval end time */
	OMCI_ATTR(14, 1, 2, OMCI_RW_SC),	/* Threshold data 1/2 ID */
	OMCI_ATTR(13, 3, 4, OMCI_R),	/* Drop events */
	OMCI_ATTR(12, 7, 4, OMCI_R),	/* Octets */
	OMCI_ATTR(11, 11, 4, OMCI_R),	/* Packets */
	OMCI_ATTR(10, 15, 4, OMCI_R),	/* Broadcast packets */
	OMCI_ATTR(9, 19, 4, OMCI_R),	/* Multicast packets */
	OMCI_ATTR(8, 23, 4, OMCI_R),	/* Undersize packets */
	OMCI_ATTR(7, 27, 4, OMCI_R),	/* Fragments */
	OMCI_ATTR(6, 31, 4, OMCI_R),	/* Jabbers */
	OMCI_ATTR(5, 35, 4, OMCI_R),	/* Packets 64 octets */
	OMCI_ATTR(4, 39, 4, OMCI_R),	/* Packets 65 to 127 octets */
	OMCI_ATTR(3, 43, 4, OMCI_R),	/* Packets 128 to 255 octets */
	OMCI_ATTR(2, 47, 4, OMCI_R),	/* Packets 256 to 511 octets */
	OMCI_ATTR(1, 51, 4, OMCI_R),	/* Packets 512 to 1023 octets */
	OMCI_ATTR(0, 55, 4, OMCI_R),	/* Packets 1024 to 1518 octets */
};

/* G.988 class 298, Dot1 rate limiter */
static const struct omci_attr_desc omci_dot1_rate_limiter_attrs[] = {
	OMCI_ATTR(15, 0, 2, OMCI_RW_SC),	/* Parent ME pointer */
	OMCI_ATTR(14, 2, 1, OMCI_RW_SC),	/* TP type */
	OMCI_ATTR(13, 3, 2, OMCI_RW_SC),	/* Upstream unicast flood rate pointer */
	OMCI_ATTR(12, 5, 2, OMCI_RW_SC),	/* Upstream broadcast rate pointer */
	OMCI_ATTR(11, 7, 2, OMCI_RW_SC),	/* Upstream multicast payload rate pointer */
};

/* G.988 class 311, Multicast subscriber monitor */
static const struct omci_attr_desc omci_multicast_subscriber_monitor_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),	/* ME type */
	OMCI_ATTR(14, 1, 4, OMCI_R),	/* Current multicast bandwidth */
	OMCI_ATTR(13, 5, 4, OMCI_R),	/* Join messages counter */
	OMCI_ATTR(12, 9, 4, OMCI_R),	/* Bandwidth exceeded counter */
	OMCI_ATTR(11, 13, 24, OMCI_R),	/* IPv4 active group list table */
	OMCI_ATTR(10, 37, 58, OMCI_R),	/* IPv6 active group list table */
};

/* G.988 class 336, ONU dynamic power management control */
static const struct omci_attr_desc omci_onu_dynamic_power_mgmt_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),	/* Power reduction management capability */
	OMCI_ATTR(14, 1, 1, OMCI_RW),	/* Power reduction management mode */
	OMCI_ATTR(13, 2, 2, OMCI_R),	/* Itransinit */
	OMCI_ATTR(12, 4, 2, OMCI_R),	/* Itxinit */
	OMCI_ATTR(11, 6, 4, OMCI_RW),	/* Maximum sleep interval */
	OMCI_ATTR(10, 10, 4, OMCI_RW),	/* Maximum receiver-off interval */
	OMCI_ATTR(9, 14, 4, OMCI_RW),	/* Minimum aware interval */
	OMCI_ATTR(8, 18, 2, OMCI_RW),	/* Minimum active held interval */
	OMCI_ATTR(7, 20, 8, OMCI_RW),	/* Maximum sleep interval extension */
	OMCI_ATTR(6, 28, 1, OMCI_R),	/* Ethernet passive optical network capability extension */
	OMCI_ATTR(5, 29, 1, OMCI_RW),	/* Ethernet passive optical network setup extension */
	OMCI_ATTR(4, 30, 4, OMCI_RW),	/* Missing consecutive bursts threshold */
};

/* G.988 class 340, TR-069 management server */
static const struct omci_attr_desc omci_tr069_management_server_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),	/* Administrative state */
	OMCI_ATTR(14, 1, 2, OMCI_RW),	/* ACS network address */
	OMCI_ATTR(13, 3, 2, OMCI_RW),	/* Associated tag */
};

/* G.988 class 341, GEM port network CTP performance monitoring history data */
static const struct omci_attr_desc omci_gem_port_ctp_pm_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),	/* Interval end time */
	OMCI_ATTR(14, 1, 2, OMCI_RW_SC),	/* Threshold data 1/2 ID */
	OMCI_ATTR(13, 3, 4, OMCI_R),	/* Transmitted GEM frames */
	OMCI_ATTR(12, 7, 4, OMCI_R),	/* Received GEM frames */
	OMCI_ATTR(11, 11, 8, OMCI_R),	/* Received payload bytes */
	OMCI_ATTR(10, 19, 8, OMCI_R),	/* Transmitted payload bytes */
	OMCI_ATTR(9, 27, 4, OMCI_R),	/* Encryption key errors */
};

/* G.988 classes 321 and 322, Ethernet frame performance monitoring history data */
static const struct omci_attr_desc omci_ethernet_frame_pm_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),	/* Interval end time */
	OMCI_ATTR(14, 1, 2, OMCI_RW_SC),	/* Threshold data 1/2 ID */
	OMCI_ATTR(13, 3, 4, OMCI_R),	/* Drop events */
	OMCI_ATTR(12, 7, 4, OMCI_R),	/* Octets */
	OMCI_ATTR(11, 11, 4, OMCI_R),	/* Packets */
	OMCI_ATTR(10, 15, 4, OMCI_R),	/* Broadcast packets */
	OMCI_ATTR(9, 19, 4, OMCI_R),	/* Multicast packets */
	OMCI_ATTR(8, 23, 4, OMCI_R),	/* CRC errored packets */
	OMCI_ATTR(7, 27, 4, OMCI_R),	/* Undersize packets */
	OMCI_ATTR(6, 31, 4, OMCI_R),	/* Oversize packets */
	OMCI_ATTR(5, 35, 4, OMCI_R),	/* Packets 64 octets */
	OMCI_ATTR(4, 39, 4, OMCI_R),	/* Packets 65 to 127 octets */
	OMCI_ATTR(3, 43, 4, OMCI_R),	/* Packets 128 to 255 octets */
	OMCI_ATTR(2, 47, 4, OMCI_R),	/* Packets 256 to 511 octets */
	OMCI_ATTR(1, 51, 4, OMCI_R),	/* Packets 512 to 1023 octets */
	OMCI_ATTR(0, 55, 4, OMCI_R),	/* Packets 1024 to 1518 octets */
};

/* G.988 class 334, Ethernet frame extended PM */
static const struct omci_attr_desc omci_ethernet_frame_ext_pm_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),	/* Interval end time */
	OMCI_ATTR(14, 1, 16, OMCI_RW_SC),	/* Control block */
	OMCI_ATTR(13, 17, 4, OMCI_R),	/* Drop events */
	OMCI_ATTR(12, 21, 4, OMCI_R),	/* Octets */
	OMCI_ATTR(11, 25, 4, OMCI_R),	/* Frames */
	OMCI_ATTR(10, 29, 4, OMCI_R),	/* Broadcast frames */
	OMCI_ATTR(9, 33, 4, OMCI_R),	/* Multicast frames */
	OMCI_ATTR(8, 37, 4, OMCI_R),	/* CRC errored frames */
	OMCI_ATTR(7, 41, 4, OMCI_R),	/* Undersize frames */
	OMCI_ATTR(6, 45, 4, OMCI_R),	/* Oversize frames */
	OMCI_ATTR(5, 49, 4, OMCI_R),	/* Frames 64 octets */
	OMCI_ATTR(4, 53, 4, OMCI_R),	/* Frames 65 to 127 octets */
	OMCI_ATTR(3, 57, 4, OMCI_R),	/* Frames 128 to 255 octets */
	OMCI_ATTR(2, 61, 4, OMCI_R),	/* Frames 256 to 511 octets */
	OMCI_ATTR(1, 65, 4, OMCI_R),	/* Frames 512 to 1023 octets */
	OMCI_ATTR(0, 69, 4, OMCI_R),	/* Frames 1024 to 1518 octets */
};

/*
 * The ONU creates some of the MEs below by itself, for functions that this
 * agent does not have. It creates none of them, so that the OLT does not see
 * the function. Tables are left out, except where noted.
 */

/* G.988 class 48, MAC bridge port designation data */
static const struct omci_attr_desc omci_bridge_port_designation_attrs[] = {
	OMCI_ATTR(15, 0, 24, OMCI_R),	/* Designated bridge, root, cost and port */
	OMCI_ATTR(14, 24, 1, OMCI_R),	/* Port state */
};

/* G.988 class 135, IP host performance monitoring history data */
static const struct omci_attr_desc omci_ip_host_pm_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),	/* Interval end time */
	OMCI_ATTR(14, 1, 2, OMCI_RW_SC),	/* Threshold data 1/2 ID */
	OMCI_ATTR(13, 3, 4, OMCI_R),	/* ICMP errors */
	OMCI_ATTR(12, 7, 4, OMCI_R),	/* DNS errors */
	OMCI_ATTR(11, 11, 2, OMCI_R),	/* DHCP timeouts */
	OMCI_ATTR(10, 13, 2, OMCI_R),	/* IP address conflicts */
	OMCI_ATTR(9, 15, 2, OMCI_R),	/* Out of memory */
	OMCI_ATTR(8, 17, 2, OMCI_R),	/* Internal errors */
};

/* G.988 class 290, Dot1X port extension package */
static const struct omci_attr_desc omci_dot1x_port_ext_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),	/* Dot1X enable */
	OMCI_ATTR(14, 1, 1, OMCI_W),	/* Action register */
	OMCI_ATTR(13, 2, 1, OMCI_R),	/* Authenticator PAE state */
	OMCI_ATTR(12, 3, 1, OMCI_R),	/* Backend authentication state */
	OMCI_ATTR(11, 4, 1, OMCI_RW),	/* Admin controlled directions */
	OMCI_ATTR(10, 5, 1, OMCI_R),	/* Operational controlled directions */
	OMCI_ATTR(9, 6, 1, OMCI_R),	/* Authenticator controlled port status */
	OMCI_ATTR(8, 7, 2, OMCI_RW),	/* Quiet period */
	OMCI_ATTR(7, 9, 2, OMCI_RW),	/* Server timeout period */
	OMCI_ATTR(6, 11, 2, OMCI_R),	/* Reauthentication period */
	OMCI_ATTR(5, 13, 1, OMCI_R),	/* Reauthentication enabled */
	OMCI_ATTR(4, 14, 1, OMCI_RW),	/* Key transmission enabled */
};

/* G.988 class 291, Dot1X configuration profile */
static const struct omci_attr_desc omci_dot1x_config_profile_attrs[] = {
	OMCI_ATTR(15, 0, 2, OMCI_RW),	/* Circuit ID prefix */
	OMCI_ATTR(14, 2, 1, OMCI_RW),	/* Fallback policy */
	OMCI_ATTR(13, 3, 2, OMCI_RW),	/* Auth server 1 */
	OMCI_ATTR(12, 5, 25, OMCI_RW),	/* Shared secret 1 */
	OMCI_ATTR(11, 30, 2, OMCI_RW),	/* Auth server 2 */
	OMCI_ATTR(10, 32, 25, OMCI_RW),	/* Shared secret 2 */
	OMCI_ATTR(9, 57, 2, OMCI_RW),	/* Auth server 3 */
	OMCI_ATTR(8, 59, 25, OMCI_RW),	/* Shared secret 3 */
	OMCI_ATTR(7, 84, 4, OMCI_RW),	/* OLT proxy address */
	OMCI_ATTR(6, 88, 2, OMCI_RW),	/* Calling station ID format */
};

/* G.988 class 292, Dot1X performance monitoring history data */
static const struct omci_attr_desc omci_dot1x_pm_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),	/* Interval end time */
	OMCI_ATTR(14, 1, 2, OMCI_RW_SC),	/* Threshold data 1/2 ID */
	OMCI_ATTR(13, 3, 4, OMCI_R),	/* EAPOL frames received */
	OMCI_ATTR(12, 7, 4, OMCI_R),	/* EAPOL frames transmitted */
	OMCI_ATTR(11, 11, 4, OMCI_R),	/* EAPOL start frames received */
	OMCI_ATTR(10, 15, 4, OMCI_R),	/* EAPOL logoff frames received */
	OMCI_ATTR(9, 19, 4, OMCI_R),	/* Invalid EAPOL frames received */
	OMCI_ATTR(8, 23, 4, OMCI_R),	/* EAP response/ID frames received */
	OMCI_ATTR(7, 27, 4, OMCI_R),	/* EAP response frames received */
	OMCI_ATTR(6, 31, 4, OMCI_R),	/* EAP initial request frames transmitted */
	OMCI_ATTR(5, 35, 4, OMCI_R),	/* EAP request frames transmitted */
	OMCI_ATTR(4, 39, 4, OMCI_R),	/* EAP length error frames received */
	OMCI_ATTR(3, 43, 4, OMCI_R),	/* EAP success frames generated */
	OMCI_ATTR(2, 47, 4, OMCI_R),	/* EAP failure frames generated */
};

/* G.988 class 293, Radius performance monitoring history data */
static const struct omci_attr_desc omci_radius_pm_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),	/* Interval end time */
	OMCI_ATTR(14, 1, 2, OMCI_RW_SC),	/* Threshold data 1/2 ID */
	OMCI_ATTR(13, 3, 4, OMCI_R),	/* Access request packets transmitted */
	OMCI_ATTR(12, 7, 4, OMCI_R),	/* Access request retransmissions */
	OMCI_ATTR(11, 11, 4, OMCI_R),	/* Access challenge packets received */
	OMCI_ATTR(10, 15, 4, OMCI_R),	/* Access accept packets received */
	OMCI_ATTR(9, 19, 4, OMCI_R),	/* Access reject packets received */
	OMCI_ATTR(8, 23, 4, OMCI_R),	/* Invalid Radius packets received */
};

/* G.988 class 299, Dot1ag maintenance domain */
static const struct omci_attr_desc omci_dot1ag_md_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),	/* MD level */
	OMCI_ATTR(14, 1, 1, OMCI_RW_SC),	/* MD name format */
	OMCI_ATTR(13, 2, 25, OMCI_RW),	/* MD name 1 */
	OMCI_ATTR(12, 27, 25, OMCI_RW),	/* MD name 2 */
	OMCI_ATTR(11, 52, 1, OMCI_RW_SC),	/* MHF creation */
	OMCI_ATTR(10, 53, 1, OMCI_RW_SC),	/* Sender ID permission */
};

/* G.988 class 300, Dot1ag maintenance association */
static const struct omci_attr_desc omci_dot1ag_ma_attrs[] = {
	OMCI_ATTR(15, 0, 2, OMCI_RW_SC),	/* MD pointer */
	OMCI_ATTR(14, 2, 1, OMCI_RW_SC),	/* Short MA name format */
	OMCI_ATTR(13, 3, 25, OMCI_RW),	/* Short MA name 1 */
	OMCI_ATTR(12, 28, 25, OMCI_RW),	/* Short MA name 2 */
	OMCI_ATTR(11, 53, 1, OMCI_RW_SC),	/* CCM interval */
	OMCI_ATTR(10, 54, 24, OMCI_RW),	/* Associated VLANs */
	OMCI_ATTR(9, 78, 1, OMCI_RW_SC),	/* MHF creation */
};

/* G.988 class 301, Dot1ag default MD level */
static const struct omci_attr_desc omci_dot1ag_default_md_level_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),	/* Layer 2 type */
	OMCI_ATTR(14, 1, 1, OMCI_RW),	/* Catchall level */
	OMCI_ATTR(13, 2, 1, OMCI_RW),	/* Catchall MHF creation */
	OMCI_ATTR(12, 3, 1, OMCI_RW),	/* Catchall sender ID permission */
};

/* G.988 class 302, Dot1ag MEP */
static const struct omci_attr_desc omci_dot1ag_mep_attrs[] = {
	OMCI_ATTR(15, 0, 2, OMCI_RW_SC),	/* Layer 2 entity pointer */
	OMCI_ATTR(14, 2, 1, OMCI_RW_SC),	/* Layer 2 type */
	OMCI_ATTR(13, 3, 2, OMCI_RW_SC),	/* MA pointer */
	OMCI_ATTR(12, 5, 2, OMCI_RW_SC),	/* MEP ID */
	OMCI_ATTR(11, 7, 1, OMCI_RW_SC),	/* MEP control */
	OMCI_ATTR(10, 8, 2, OMCI_RW_SC),	/* Primary VLAN */
	OMCI_ATTR(9, 10, 1, OMCI_RW_SC),	/* Administrative state */
	OMCI_ATTR(8, 11, 1, OMCI_RW_SC),	/* CCM and LTM priority */
	OMCI_ATTR(7, 12, 8, OMCI_RW_SC),	/* Egress identifier */
	OMCI_ATTR(6, 20, 24, OMCI_RW),	/* Peer MEP IDs */
	OMCI_ATTR(5, 44, 1, OMCI_RW_SC),	/* ETH-AIS control */
	OMCI_ATTR(4, 45, 1, OMCI_RW_SC),	/* Fault alarm threshold */
	OMCI_ATTR(3, 46, 2, OMCI_RW),	/* Alarm declaration soak time */
	OMCI_ATTR(2, 48, 2, OMCI_RW),	/* Alarm clear soak time */
};

/* G.988 class 305, Dot1ag CFM stack */
static const struct omci_attr_desc omci_dot1ag_cfm_stack_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),	/* Layer 2 type */
};

/* G.988 class 306, Dot1ag chassis - management info */
static const struct omci_attr_desc omci_dot1ag_chassis_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),	/* Chassis ID length */
	OMCI_ATTR(14, 1, 1, OMCI_RW),	/* Chassis ID subtype */
	OMCI_ATTR(13, 2, 25, OMCI_RW),	/* Chassis ID part 1 */
	OMCI_ATTR(12, 27, 25, OMCI_RW),	/* Chassis ID part 2 */
	OMCI_ATTR(11, 52, 1, OMCI_RW),	/* Management address domain length */
	OMCI_ATTR(10, 53, 25, OMCI_RW),	/* Management address domain 1 */
	OMCI_ATTR(9, 78, 25, OMCI_RW),	/* Management address domain 2 */
	OMCI_ATTR(8, 103, 1, OMCI_RW),	/* Management address length */
	OMCI_ATTR(7, 104, 25, OMCI_RW),	/* Management address 1 */
	OMCI_ATTR(6, 129, 25, OMCI_RW),	/* Management address 2 */
};

/* G.988 class 307, Octet string */
static const struct omci_attr_desc omci_octet_string_attrs[] = {
	OMCI_ATTR(15, 0, 2, OMCI_RW),	/* Length */
	OMCI_ATTR(14, 2, 25, OMCI_RW),	/* Part 1 */
	OMCI_ATTR(13, 27, 25, OMCI_RW),	/* Part 2 */
	OMCI_ATTR(12, 52, 25, OMCI_RW),	/* Part 3 */
	OMCI_ATTR(11, 77, 25, OMCI_RW),	/* Part 4 */
	OMCI_ATTR(10, 102, 25, OMCI_RW),	/* Part 5 */
	OMCI_ATTR(9, 127, 25, OMCI_RW),	/* Part 6 */
	OMCI_ATTR(8, 152, 25, OMCI_RW),	/* Part 7 */
	OMCI_ATTR(7, 177, 25, OMCI_RW),	/* Part 8 */
	OMCI_ATTR(6, 202, 25, OMCI_RW),	/* Part 9 */
	OMCI_ATTR(5, 227, 25, OMCI_RW),	/* Part 10 */
	OMCI_ATTR(4, 252, 25, OMCI_RW),	/* Part 11 */
	OMCI_ATTR(3, 277, 25, OMCI_RW),	/* Part 12 */
	OMCI_ATTR(2, 302, 25, OMCI_RW),	/* Part 13 */
	OMCI_ATTR(1, 327, 25, OMCI_RW),	/* Part 14 */
	OMCI_ATTR(0, 352, 25, OMCI_RW),	/* Part 15 */
};

/*
 * G.988 class 308, General purpose buffer. A Get of a table returns its size,
 * which stays 0 as nothing writes to the buffer.
 */
static const struct omci_attr_desc omci_general_purpose_buffer_attrs[] = {
	OMCI_ATTR(15, 0, 4, OMCI_RW_SC),	/* Maximum size */
	OMCI_ATTR(14, 4, 4, OMCI_R),	/* Buffer table */
};

/* G.988 class 332, Enhanced security control */
static const struct omci_attr_desc omci_enhanced_security_attrs[] = {
	OMCI_ATTR(15, 0, 16, OMCI_W),	/* OLT crypto capabilities */
	OMCI_ATTR(13, 16, 1, OMCI_RW),	/* OLT challenge status */
	OMCI_ATTR(12, 17, 1, OMCI_R),	/* ONU selected crypto capabilities */
	OMCI_ATTR(8, 18, 1, OMCI_RW),	/* OLT result status */
	OMCI_ATTR(7, 19, 1, OMCI_R),	/* ONU authentication status */
	OMCI_ATTR(6, 20, 16, OMCI_R),	/* Master session key name */
	OMCI_ATTR(4, 36, 2, OMCI_R),	/* Effective key length */
};

/* G.988 class 335, Simple network management protocol (SNMP) configuration data */
static const struct omci_attr_desc omci_snmp_config_data_attrs[] = {
	OMCI_ATTR(15, 0, 2, OMCI_RW_SC),	/* SNMP version */
	OMCI_ATTR(14, 2, 2, OMCI_RW_SC),	/* SNMP agent address */
	OMCI_ATTR(13, 4, 4, OMCI_RW_SC),	/* SNMP server address */
	OMCI_ATTR(12, 8, 2, OMCI_RW_SC),	/* SNMP server port */
	OMCI_ATTR(11, 10, 2, OMCI_RW_SC),	/* Security name pointer */
	OMCI_ATTR(10, 12, 2, OMCI_RW_SC),	/* Community for read */
	OMCI_ATTR(9, 14, 2, OMCI_RW_SC),	/* Community for write */
	OMCI_ATTR(8, 16, 2, OMCI_RW_SC),	/* Sys name pointer */
};

/* G.988 class 342, TCP/UDP performance monitoring history data */
static const struct omci_attr_desc omci_tcp_udp_pm_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),	/* Interval end time */
	OMCI_ATTR(14, 1, 2, OMCI_RW_SC),	/* Threshold data 1/2 ID */
	OMCI_ATTR(13, 3, 2, OMCI_R),	/* Socket failed */
	OMCI_ATTR(12, 5, 2, OMCI_R),	/* Listen failed */
	OMCI_ATTR(11, 7, 2, OMCI_R),	/* Bind failed */
	OMCI_ATTR(10, 9, 2, OMCI_R),	/* Accept failed */
	OMCI_ATTR(9, 11, 2, OMCI_R),	/* Select failed */
};

/* G.988 class 343, Energy consumption performance monitoring history data */
static const struct omci_attr_desc omci_energy_pm_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),	/* Interval end time */
	OMCI_ATTR(14, 1, 2, OMCI_RW_SC),	/* Threshold data 1/2 ID */
	OMCI_ATTR(13, 3, 4, OMCI_R),	/* Doze time */
	OMCI_ATTR(12, 7, 4, OMCI_R),	/* Cyclic sleep time */
	OMCI_ATTR(11, 11, 4, OMCI_R),	/* Watchful sleep time */
};

/* G.988 class 347, IPv6 host config data */
static const struct omci_attr_desc omci_ipv6_host_config_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),	/* IP options */
	OMCI_ATTR(14, 1, 6, OMCI_R),	/* MAC address */
	OMCI_ATTR(13, 7, 25, OMCI_RW),	/* ONU identifier */
	OMCI_ATTR(12, 32, 16, OMCI_R),	/* IPv6 link-local address */
	OMCI_ATTR(11, 48, 16, OMCI_RW),	/* IPv6 address */
	OMCI_ATTR(10, 64, 16, OMCI_RW),	/* Default router */
	OMCI_ATTR(9, 80, 16, OMCI_RW),	/* Primary DNS */
	OMCI_ATTR(8, 96, 16, OMCI_RW),	/* Secondary DNS */
	OMCI_ATTR(4, 112, 25, OMCI_R),	/* DUID */
	OMCI_ATTR(3, 137, 17, OMCI_RW),	/* On-link prefix */
	OMCI_ATTR(1, 154, 2, OMCI_RW),	/* Relay agent options */
};

/* G.988 class 348, MAC bridge port ICMPv6 process pre-assign table */
static const struct omci_attr_desc omci_bridge_port_icmpv6_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),	/* ICMPv6 error messages */
	OMCI_ATTR(14, 1, 1, OMCI_RW),	/* ICMPv6 informational messages */
	OMCI_ATTR(13, 2, 1, OMCI_RW),	/* Router solicitation */
	OMCI_ATTR(12, 3, 1, OMCI_RW),	/* Router advertisement */
	OMCI_ATTR(11, 4, 1, OMCI_RW),	/* Neighbour solicitation */
	OMCI_ATTR(10, 5, 1, OMCI_RW),	/* Neighbour advertisement */
	OMCI_ATTR(9, 6, 1, OMCI_RW),	/* Redirect */
	OMCI_ATTR(8, 7, 1, OMCI_RW),	/* Multicast listener query */
	OMCI_ATTR(7, 8, 1, OMCI_RW),	/* Unknown ICMPv6 */
};

/* G.988 class 426, Threshold data 64-bit */
static const struct omci_attr_desc omci_threshold_data_64_attrs[] = {
	OMCI_ATTR(15, 0, 8, OMCI_RW),	/* Threshold value 1 */
	OMCI_ATTR(14, 8, 8, OMCI_RW),	/* Threshold value 2 */
	OMCI_ATTR(13, 16, 8, OMCI_RW),	/* Threshold value 3 */
	OMCI_ATTR(12, 24, 8, OMCI_RW),	/* Threshold value 4 */
	OMCI_ATTR(11, 32, 8, OMCI_RW),	/* Threshold value 5 */
	OMCI_ATTR(10, 40, 8, OMCI_RW),	/* Threshold value 6 */
	OMCI_ATTR(9, 48, 8, OMCI_RW),	/* Threshold value 7 */
	OMCI_ATTR(8, 56, 8, OMCI_RW),	/* Threshold value 8 */
	OMCI_ATTR(7, 64, 8, OMCI_RW),	/* Threshold value 9 */
	OMCI_ATTR(6, 72, 8, OMCI_RW),	/* Threshold value 10 */
	OMCI_ATTR(5, 80, 8, OMCI_RW),	/* Threshold value 11 */
	OMCI_ATTR(4, 88, 8, OMCI_RW),	/* Threshold value 12 */
	OMCI_ATTR(3, 96, 8, OMCI_RW),	/* Threshold value 13 */
	OMCI_ATTR(2, 104, 8, OMCI_RW),	/* Threshold value 14 */
};

/* G.988 class 440, Time Status Message */
static const struct omci_attr_desc omci_time_status_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),	/* Domain number */
	OMCI_ATTR(14, 1, 1, OMCI_RW),	/* Flag field */
	OMCI_ATTR(13, 2, 2, OMCI_RW),	/* Current UTC offset */
	OMCI_ATTR(12, 4, 1, OMCI_RW),	/* Priority 1 */
	OMCI_ATTR(11, 5, 1, OMCI_RW),	/* Clock class */
	OMCI_ATTR(10, 6, 1, OMCI_RW),	/* Accuracy */
	OMCI_ATTR(9, 7, 2, OMCI_RW),	/* Offset scaled log variance */
	OMCI_ATTR(8, 9, 1, OMCI_RW),	/* Priority 2 */
	OMCI_ATTR(7, 10, 8, OMCI_RW),	/* Grandmaster ID */
	OMCI_ATTR(6, 18, 2, OMCI_RW),	/* Steps removed */
	OMCI_ATTR(5, 20, 1, OMCI_RW),	/* Time source */
};

/* G.988 class 441, ONU3-G */
static const struct omci_attr_desc omci_onu3_g_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),	/* Flash memory performance value */
	OMCI_ATTR(14, 1, 1, OMCI_R),	/* Latest restart reason */
	OMCI_ATTR(13, 2, 2, OMCI_R),	/* Total number of status snapshots */
	OMCI_ATTR(12, 4, 2, OMCI_R),	/* Number of valid status snapshots */
	OMCI_ATTR(11, 6, 2, OMCI_R),	/* Next status snapshot index */
	OMCI_ATTR(9, 8, 1, OMCI_W),	/* Snap action */
	OMCI_ATTR(7, 9, 1, OMCI_W),	/* Reset action */
	OMCI_ATTR(6, 10, 1, OMCI_R),	/* Enhanced mode */
};

/* G.988 class 457, ONU time configuration */
static const struct omci_attr_desc omci_onu_time_config_attrs[] = {
	OMCI_ATTR(15, 0, 7, OMCI_R),	/* Current local ONU time */
	OMCI_ATTR(14, 7, 2, OMCI_RW),	/* Time qualification block */
};

/* G.988 class 458, IP host performance monitoring history data part 2 */
static const struct omci_attr_desc omci_ip_host_pm_2_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),	/* Interval end time */
	OMCI_ATTR(14, 1, 2, OMCI_RW_SC),	/* Threshold data 1/2 ID */
	OMCI_ATTR(13, 3, 4, OMCI_R),	/* DHCP attempts */
	OMCI_ATTR(12, 7, 4, OMCI_R),	/* DHCP acks received */
	OMCI_ATTR(11, 11, 4, OMCI_R),	/* DHCP nacks */
	OMCI_ATTR(10, 15, 2, OMCI_R),	/* DHCP response errors */
	OMCI_ATTR(9, 17, 2, OMCI_R),	/* DHCP responses incomplete */
};

/* G.988 class 460, ONU4-G */
static const struct omci_attr_desc omci_onu4_g_attrs[] = {
	OMCI_ATTR(15, 0, 2, OMCI_R),	/* Sustained downstream MAC client rate */
	OMCI_ATTR(14, 2, 2, OMCI_R),	/* Downstream RAB size */
	OMCI_ATTR(13, 4, 2, OMCI_R),	/* Sustained upstream MAC client rate */
	OMCI_ATTR(12, 6, 2, OMCI_R),	/* Upstream RAB size */
};

/* G.988 class 46, MAC bridge configuration data */
static const struct omci_attr_desc omci_mac_bridge_config_attrs[] = {
	OMCI_ATTR(15, 0, 6, OMCI_R),	/* Bridge MAC address */
	OMCI_ATTR(14, 6, 2, OMCI_R),	/* Bridge priority */
	OMCI_ATTR(13, 8, 8, OMCI_R),	/* Designated root */
	OMCI_ATTR(12, 16, 4, OMCI_R),	/* Root path cost */
	OMCI_ATTR(11, 20, 1, OMCI_R),	/* Bridge port count */
	OMCI_ATTR(10, 21, 2, OMCI_R),	/* Root port num */
	OMCI_ATTR(9, 23, 2, OMCI_R),	/* Hello time */
	OMCI_ATTR(8, 25, 2, OMCI_R),	/* Forward delay */
};

/* G.988 class 83, Physical path termination point LCT UNI */
static const struct omci_attr_desc omci_lct_uni_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),	/* Administrative state */
};

/* G.988 class 160, Equipment extension package */
static const struct omci_attr_desc omci_equipment_extension_attrs[] = {
	OMCI_ATTR(15, 0, 2, OMCI_RW),	/* Environmental sense */
	OMCI_ATTR(14, 2, 2, OMCI_RW),	/* Contact closure output */
};

/* G.988 class 297, Port-mapping package */
static const struct omci_attr_desc omci_port_mapping_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),	/* Max ports */
	OMCI_ATTR(14, 1, 16, OMCI_R),	/* Port list 1 */
	OMCI_ATTR(13, 17, 16, OMCI_R),	/* Port list 2 */
	OMCI_ATTR(12, 33, 16, OMCI_R),	/* Port list 3 */
	OMCI_ATTR(11, 49, 16, OMCI_R),	/* Port list 4 */
	OMCI_ATTR(10, 65, 16, OMCI_R),	/* Port list 5 */
	OMCI_ATTR(9, 81, 16, OMCI_R),	/* Port list 6 */
	OMCI_ATTR(8, 97, 16, OMCI_R),	/* Port list 7 */
	OMCI_ATTR(7, 113, 16, OMCI_R),	/* Port list 8 */
};

/* G.988 class 303, Dot1ag MEP status */
static const struct omci_attr_desc omci_dot1ag_mep_status_attrs[] = {
	OMCI_ATTR(15, 0, 6, OMCI_R),	/* MEP MAC address */
	OMCI_ATTR(14, 6, 1, OMCI_R),	/* Fault notification generator state */
	OMCI_ATTR(13, 7, 1, OMCI_R),	/* Highest priority defect observed */
	OMCI_ATTR(12, 8, 1, OMCI_R),	/* Current defects */
	OMCI_ATTR(9, 9, 4, OMCI_R),	/* Out of sequence CCMs */
	OMCI_ATTR(8, 13, 4, OMCI_R),	/* CCMs transmitted */
	OMCI_ATTR(7, 17, 4, OMCI_R),	/* Unexpected LTRs */
	OMCI_ATTR(6, 21, 4, OMCI_R),	/* LBRs transmitted */
	OMCI_ATTR(5, 25, 4, OMCI_R),	/* Next loopback transaction ID */
	OMCI_ATTR(4, 29, 4, OMCI_R),	/* Next link trace transaction ID */
};

/* G.988 class 349, Power over Ethernet (PoE) control */
static const struct omci_attr_desc omci_poe_control_attrs[] = {
	OMCI_ATTR(15, 0, 2, OMCI_R),	/* PoE capabilities */
	OMCI_ATTR(14, 2, 1, OMCI_RW),	/* Power pair pinout control */
	OMCI_ATTR(13, 3, 1, OMCI_R),	/* Operational state */
	OMCI_ATTR(12, 4, 1, OMCI_R),	/* Power detection status */
	OMCI_ATTR(11, 5, 1, OMCI_R),	/* Power classification status */
	OMCI_ATTR(10, 6, 1, OMCI_RW),	/* Power priority */
	OMCI_ATTR(9, 7, 2, OMCI_R),	/* Invalid signature counter */
	OMCI_ATTR(8, 9, 2, OMCI_R),	/* Power denied counter */
	OMCI_ATTR(7, 11, 2, OMCI_R),	/* Overload counter */
	OMCI_ATTR(6, 13, 2, OMCI_R),	/* Short counter */
	OMCI_ATTR(5, 15, 2, OMCI_R),	/* MPS absent counter */
	OMCI_ATTR(4, 17, 1, OMCI_RW),	/* PSE class control */
};

/* G.988 class 425, Ethernet frame extended PM 64-bit */
static const struct omci_attr_desc omci_ethernet_frame_ext_pm_64_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),	/* Interval end time */
	OMCI_ATTR(14, 1, 16, OMCI_RW_SC),	/* Control block */
	OMCI_ATTR(13, 17, 8, OMCI_R),	/* Drop events */
	OMCI_ATTR(12, 25, 8, OMCI_R),	/* Octets */
	OMCI_ATTR(11, 33, 8, OMCI_R),	/* Frames */
	OMCI_ATTR(10, 41, 8, OMCI_R),	/* Broadcast frames */
	OMCI_ATTR(9, 49, 8, OMCI_R),	/* Multicast frames */
	OMCI_ATTR(8, 57, 8, OMCI_R),	/* CRC errored frames */
	OMCI_ATTR(7, 65, 8, OMCI_R),	/* Undersize frames */
	OMCI_ATTR(6, 73, 8, OMCI_R),	/* Oversize frames */
	OMCI_ATTR(5, 81, 8, OMCI_R),	/* Frames 64 octets */
	OMCI_ATTR(4, 89, 8, OMCI_R),	/* Frames 65 to 127 octets */
	OMCI_ATTR(3, 97, 8, OMCI_R),	/* Frames 128 to 255 octets */
	OMCI_ATTR(2, 105, 8, OMCI_R),	/* Frames 256 to 511 octets */
	OMCI_ATTR(1, 113, 8, OMCI_R),	/* Frames 512 to 1023 octets */
	OMCI_ATTR(0, 121, 8, OMCI_R),	/* Frames 1024 to 1518 octets */
};

static const struct omci_attr_desc omci_ont_system_mgmt_attrs[] = {
	OMCI_ATTR(15, 0, 2, OMCI_W),
	OMCI_ATTR(14, 2, 2, OMCI_RW),
	OMCI_ATTR(13, 4, 1, OMCI_RW),
	OMCI_ATTR(12, 5, 1, OMCI_RW),
	OMCI_ATTR(11, 6, 1, OMCI_RW),
	OMCI_ATTR(10, 7, 2, OMCI_RW),
};

static const struct omci_attr_desc omci_ont_self_loop_detect_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),
	OMCI_ATTR(14, 1, 1, OMCI_RW),
	OMCI_ATTR(13, 2, 2, OMCI_RW),
	OMCI_ATTR(12, 4, 2, OMCI_RW),
	OMCI_ATTR(11, 6, 1, OMCI_R),
	OMCI_ATTR(10, 7, 1, OMCI_R),
	OMCI_ATTR(9, 8, 1, OMCI_R),
	OMCI_ATTR(8, 9, 1, OMCI_W),
};

static const struct omci_attr_desc omci_loop_detect_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),
	OMCI_ATTR(14, 1, 1, OMCI_RW),
	OMCI_ATTR(13, 2, 1, OMCI_RW),
	OMCI_ATTR(12, 3, 1, OMCI_RW),
};

static const struct omci_attr_desc omci_tellion_ont_stats_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_W),
	OMCI_ATTR(14, 1, 4, OMCI_R),
	OMCI_ATTR(13, 5, 4, OMCI_R),
	OMCI_ATTR(12, 9, 4, OMCI_R),
	OMCI_ATTR(11, 13, 4, OMCI_R),
	OMCI_ATTR(10, 17, 4, OMCI_R),
	OMCI_ATTR(9, 21, 4, OMCI_R),
	OMCI_ATTR(8, 25, 4, OMCI_R),
	OMCI_ATTR(7, 29, 4, OMCI_R),
	OMCI_ATTR(6, 33, 4, OMCI_R),
	OMCI_ATTR(5, 37, 4, OMCI_R),
	OMCI_ATTR(4, 41, 4, OMCI_R),
	OMCI_ATTR(3, 45, 4, OMCI_R),
	OMCI_ATTR(2, 49, 4, OMCI_R),
	OMCI_ATTR(1, 53, 4, OMCI_R),
};

static const struct omci_attr_desc omci_wan_ip_host_attrs[] = {
	OMCI_ATTR(15, 0, 4, OMCI_R),
	OMCI_ATTR(14, 4, 4, OMCI_R),
	OMCI_ATTR(13, 8, 4, OMCI_R),
	OMCI_ATTR(12, 12, 4, OMCI_R),
	OMCI_ATTR(11, 16, 4, OMCI_R),
	OMCI_ATTR(10, 20, 4, OMCI_RW),
	OMCI_ATTR(9, 24, 4, OMCI_RW),
	OMCI_ATTR(8, 28, 4, OMCI_RW),
	OMCI_ATTR(7, 32, 4, OMCI_RW),
	OMCI_ATTR(6, 36, 4, OMCI_RW),
};

static const struct omci_attr_desc omci_fh_device_message_attrs[] = {
	OMCI_ATTR(15, 0, 16, OMCI_R),
	OMCI_ATTR(14, 16, 8, OMCI_R),
	OMCI_ATTR(13, 24, 16, OMCI_R),
	OMCI_ATTR(12, 40, 16, OMCI_R),
	OMCI_ATTR(11, 56, 16, OMCI_R),
	OMCI_ATTR(10, 72, 16, OMCI_R),
	OMCI_ATTR(9, 88, 16, OMCI_R),
	OMCI_ATTR(8, 104, 16, OMCI_R),
};

static const struct omci_attr_desc omci_huawei_65452_attrs[] = {
	OMCI_ATTR(15, 0, 2, OMCI_RW),
};

static const struct omci_attr_desc omci_cuc_onu_cap_attrs[] = {
	OMCI_ATTR(15, 0, 4, OMCI_R),
	OMCI_ATTR(14, 4, 1, OMCI_R),
	OMCI_ATTR(13, 5, 1, OMCI_R),
	OMCI_ATTR(12, 6, 1, OMCI_R),
	OMCI_ATTR(11, 7, 1, OMCI_R),
};

static const struct omci_attr_desc omci_cuc_optical_info_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),
	OMCI_ATTR(14, 1, 1, OMCI_R),
	OMCI_ATTR(13, 2, 1, OMCI_R),
	OMCI_ATTR(12, 3, 1, OMCI_R),
	OMCI_ATTR(11, 4, 2, OMCI_R),
	OMCI_ATTR(10, 6, 2, OMCI_R),
	OMCI_ATTR(9, 8, 16, OMCI_R),
	OMCI_ATTR(8, 24, 16, OMCI_R),
	OMCI_ATTR(7, 40, 16, OMCI_R),
};

static const struct omci_attr_desc omci_vsol_30000_attrs[] = {
	OMCI_ATTR(15, 0, 2, OMCI_R),
};

static const struct omci_attr_desc omci_vsol_30001_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
};

/* A baseline Create has no room for all of these, so they accept a Set too. */
static const struct omci_attr_desc omci_vsol_30002_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
	OMCI_ATTR(14, 1, 16, OMCI_RW_SC),
	OMCI_ATTR(13, 17, 16, OMCI_RW_SC),
	OMCI_ATTR(12, 33, 1, OMCI_RW_SC),
	OMCI_ATTR(11, 34, 1, OMCI_RW_SC),
	OMCI_ATTR(10, 35, 2, OMCI_RW_SC),
	OMCI_ATTR(9, 37, 1, OMCI_RW_SC),
	OMCI_ATTR(8, 38, 1, OMCI_RW_SC),
	OMCI_ATTR(7, 39, 1, OMCI_RW_SC),
	OMCI_ATTR(6, 40, 1, OMCI_RW_SC),
	OMCI_ATTR(5, 41, 1, OMCI_RW_SC),
	OMCI_ATTR(4, 42, 2, OMCI_RW_SC),
	OMCI_ATTR(3, 44, 1, OMCI_RW_SC),
	OMCI_ATTR(2, 45, 6, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_vsol_30003_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
	OMCI_ATTR(14, 1, 1, OMCI_RW_SC),
	OMCI_ATTR(13, 2, 16, OMCI_RW_SC),
	OMCI_ATTR(12, 18, 16, OMCI_RW_SC),
	OMCI_ATTR(11, 34, 16, OMCI_RW_SC),
	OMCI_ATTR(10, 50, 16, OMCI_RW_SC),
	OMCI_ATTR(9, 66, 16, OMCI_RW_SC),
	OMCI_ATTR(8, 82, 16, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_vsol_30004_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
	OMCI_ATTR(14, 1, 1, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_vsol_30005_attrs[] = {
	OMCI_ATTR(15, 0, 4, OMCI_RW_SC),
	OMCI_ATTR(14, 4, 4, OMCI_RW_SC),
	OMCI_ATTR(13, 8, 4, OMCI_RW_SC),
	OMCI_ATTR(12, 12, 4, OMCI_RW_SC),
	OMCI_ATTR(11, 16, 4, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_vsol_30006_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),
	OMCI_ATTR(14, 1, 4, OMCI_RW),
	OMCI_ATTR(13, 5, 4, OMCI_RW),
	OMCI_ATTR(12, 9, 4, OMCI_RW),
	OMCI_ATTR(11, 13, 4, OMCI_RW),
};

static const struct omci_attr_desc omci_vsol_30007_attrs[] = {
	OMCI_ATTR(15, 0, 16, OMCI_RW_SC),
	OMCI_ATTR(14, 16, 4, OMCI_RW_SC),
	OMCI_ATTR(13, 20, 16, OMCI_RW_SC),
	OMCI_ATTR(12, 36, 1, OMCI_RW_SC),
	OMCI_ATTR(11, 37, 16, OMCI_RW_SC),
	OMCI_ATTR(10, 53, 16, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_vsol_30008_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
	OMCI_ATTR(14, 1, 1, OMCI_RW_SC),
	OMCI_ATTR(13, 2, 1, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_vsol_30009_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
	OMCI_ATTR(14, 1, 1, OMCI_RW_SC),
	OMCI_ATTR(13, 2, 1, OMCI_RW_SC),
	OMCI_ATTR(12, 3, 22, OMCI_RW_SC),
	OMCI_ATTR(11, 25, 22, OMCI_RW_SC),
	OMCI_ATTR(10, 47, 22, OMCI_RW_SC),
	OMCI_ATTR(9, 69, 22, OMCI_RW_SC),
	OMCI_ATTR(8, 91, 22, OMCI_RW_SC),
	OMCI_ATTR(7, 113, 18, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_vsol_30010_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
	OMCI_ATTR(14, 1, 4, OMCI_RW_SC),
	OMCI_ATTR(13, 5, 4, OMCI_RW_SC),
	OMCI_ATTR(12, 9, 16, OMCI_RW_SC),
	OMCI_ATTR(11, 25, 1, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_vsol_30011_attrs[] = {
	OMCI_ATTR(15, 0, 2, OMCI_RW_SC),
	OMCI_ATTR(14, 2, 1, OMCI_RW_SC),
	OMCI_ATTR(13, 3, 2, OMCI_RW_SC),
	OMCI_ATTR(12, 5, 2, OMCI_RW_SC),
	OMCI_ATTR(11, 7, 1, OMCI_RW_SC),
	OMCI_ATTR(10, 8, 2, OMCI_RW_SC),
	OMCI_ATTR(9, 10, 2, OMCI_RW_SC),
	OMCI_ATTR(8, 12, 2, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_vsol_30100_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),
	OMCI_ATTR(14, 1, 1, OMCI_RW),
	OMCI_ATTR(13, 2, 1, OMCI_RW),
	OMCI_ATTR(12, 3, 1, OMCI_RW),
	OMCI_ATTR(11, 4, 1, OMCI_RW),
};

static const struct omci_attr_desc omci_vsol_30101_attrs[] = {
	OMCI_ATTR(15, 0, 16, OMCI_RW),
	OMCI_ATTR(14, 16, 16, OMCI_RW),
	OMCI_ATTR(13, 32, 1, OMCI_RW),
	OMCI_ATTR(12, 33, 1, OMCI_RW),
	OMCI_ATTR(11, 34, 1, OMCI_RW),
	OMCI_ATTR(10, 35, 1, OMCI_RW),
	OMCI_ATTR(9, 36, 22, OMCI_RW),
	OMCI_ATTR(8, 58, 22, OMCI_RW),
	OMCI_ATTR(7, 80, 20, OMCI_RW),
	OMCI_ATTR(6, 100, 4, OMCI_RW),
};

static const struct omci_attr_desc omci_vsol_30102_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),
	OMCI_ATTR(14, 1, 1, OMCI_RW),
	OMCI_ATTR(13, 2, 22, OMCI_RW),
	OMCI_ATTR(12, 24, 22, OMCI_RW),
	OMCI_ATTR(11, 46, 22, OMCI_RW),
	OMCI_ATTR(10, 68, 22, OMCI_RW),
	OMCI_ATTR(9, 90, 22, OMCI_RW),
	OMCI_ATTR(8, 112, 18, OMCI_RW),
	OMCI_ATTR(7, 130, 4, OMCI_RW),
	OMCI_ATTR(6, 134, 2, OMCI_RW),
	OMCI_ATTR(5, 136, 16, OMCI_RW),
	OMCI_ATTR(4, 152, 16, OMCI_RW),
};

static const struct omci_attr_desc omci_vsol_30103_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),
	OMCI_ATTR(14, 1, 1, OMCI_RW),
	OMCI_ATTR(13, 2, 16, OMCI_RW),
	OMCI_ATTR(12, 18, 16, OMCI_RW),
	OMCI_ATTR(11, 34, 16, OMCI_RW),
	OMCI_ATTR(10, 50, 16, OMCI_RW),
	OMCI_ATTR(9, 66, 16, OMCI_RW),
	OMCI_ATTR(8, 82, 16, OMCI_RW),
	OMCI_ATTR(7, 98, 16, OMCI_RW),
	OMCI_ATTR(6, 114, 16, OMCI_RW),
};

static const struct omci_attr_desc omci_vsol_30104_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),
};

static const struct omci_attr_desc omci_vsol_30105_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),
};

static const struct omci_attr_desc omci_vsol_30203_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),
	OMCI_ATTR(14, 1, 1, OMCI_RW),
	OMCI_ATTR(13, 2, 1, OMCI_RW),
	OMCI_ATTR(12, 3, 1, OMCI_RW),
	OMCI_ATTR(11, 4, 1, OMCI_RW),
};

static const struct omci_attr_desc omci_vsol_30205_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),
	OMCI_ATTR(14, 1, 1, OMCI_RW),
};

static const struct omci_attr_desc omci_vsol_30208_attrs[] = {
	OMCI_ATTR(15, 0, 4, OMCI_RW),
	OMCI_ATTR(14, 4, 20, OMCI_RW),
	OMCI_ATTR(13, 24, 16, OMCI_RW),
	OMCI_ATTR(12, 40, 2, OMCI_RW),
};

static const struct omci_attr_desc omci_vsol_30209_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),
	OMCI_ATTR(14, 1, 4, OMCI_RW),
	OMCI_ATTR(13, 5, 4, OMCI_RW),
	OMCI_ATTR(12, 9, 4, OMCI_RW),
	OMCI_ATTR(11, 13, 4, OMCI_RW),
	OMCI_ATTR(10, 17, 4, OMCI_RW),
	OMCI_ATTR(9, 21, 4, OMCI_RW),
	OMCI_ATTR(8, 25, 4, OMCI_RW),
	OMCI_ATTR(7, 29, 4, OMCI_RW),
	OMCI_ATTR(6, 33, 16, OMCI_RW),
	OMCI_ATTR(5, 49, 16, OMCI_RW),
	OMCI_ATTR(4, 65, 16, OMCI_RW),
	OMCI_ATTR(3, 81, 16, OMCI_RW),
	OMCI_ATTR(2, 97, 1, OMCI_RW),
	OMCI_ATTR(1, 98, 1, OMCI_RW),
};

static const struct omci_attr_desc omci_vsol_30210_attrs[] = {
	OMCI_ATTR(15, 0, 16, OMCI_RW),
	OMCI_ATTR(14, 16, 16, OMCI_RW),
	OMCI_ATTR(13, 32, 16, OMCI_RW),
	OMCI_ATTR(12, 48, 16, OMCI_RW),
	OMCI_ATTR(11, 64, 2, OMCI_RW),
	OMCI_ATTR(10, 66, 2, OMCI_RW),
	OMCI_ATTR(9, 68, 1, OMCI_RW),
	OMCI_ATTR(8, 69, 2, OMCI_RW),
	OMCI_ATTR(7, 71, 2, OMCI_RW),
	OMCI_ATTR(6, 73, 1, OMCI_RW),
	OMCI_ATTR(5, 74, 2, OMCI_RW),
	OMCI_ATTR(4, 76, 2, OMCI_RW),
	OMCI_ATTR(3, 78, 1, OMCI_RW),
	OMCI_ATTR(2, 79, 2, OMCI_RW),
	OMCI_ATTR(1, 81, 2, OMCI_RW),
	OMCI_ATTR(0, 83, 1, OMCI_RW),
};

static const struct omci_attr_desc omci_vsol_30213_attrs[] = {
	OMCI_ATTR(15, 0, 2, OMCI_RW_SC),
	OMCI_ATTR(14, 2, 22, OMCI_RW_SC),
	OMCI_ATTR(13, 24, 22, OMCI_RW_SC),
	OMCI_ATTR(12, 46, 20, OMCI_RW_SC),
	OMCI_ATTR(11, 66, 2, OMCI_RW_SC),
	OMCI_ATTR(10, 68, 22, OMCI_RW_SC),
	OMCI_ATTR(9, 90, 22, OMCI_RW_SC),
	OMCI_ATTR(8, 112, 20, OMCI_RW_SC),
	OMCI_ATTR(7, 132, 2, OMCI_RW_SC),
	OMCI_ATTR(6, 134, 22, OMCI_RW_SC),
	OMCI_ATTR(5, 156, 22, OMCI_RW_SC),
	OMCI_ATTR(4, 178, 20, OMCI_RW_SC),
	OMCI_ATTR(3, 198, 22, OMCI_RW_SC),
	OMCI_ATTR(2, 220, 22, OMCI_RW_SC),
	OMCI_ATTR(1, 242, 20, OMCI_RW_SC),
	OMCI_ATTR(0, 262, 2, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_vsol_30214_attrs[] = {
	OMCI_ATTR(15, 0, 22, OMCI_RW),
	OMCI_ATTR(14, 22, 22, OMCI_RW),
	OMCI_ATTR(13, 44, 20, OMCI_RW),
	OMCI_ATTR(12, 64, 2, OMCI_RW),
	OMCI_ATTR(11, 66, 22, OMCI_RW),
	OMCI_ATTR(10, 88, 22, OMCI_RW),
	OMCI_ATTR(9, 110, 20, OMCI_RW),
	OMCI_ATTR(8, 130, 2, OMCI_RW),
	OMCI_ATTR(7, 132, 4, OMCI_RW),
	OMCI_ATTR(6, 136, 1, OMCI_RW),
	OMCI_ATTR(5, 137, 2, OMCI_RW),
	OMCI_ATTR(4, 139, 2, OMCI_RW),
};

static const struct omci_attr_desc omci_vsol_30216_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),
	OMCI_ATTR(14, 1, 16, OMCI_RW),
	OMCI_ATTR(13, 17, 16, OMCI_RW),
	OMCI_ATTR(12, 33, 16, OMCI_RW),
	OMCI_ATTR(11, 49, 16, OMCI_RW),
	OMCI_ATTR(10, 65, 16, OMCI_RW),
	OMCI_ATTR(9, 81, 16, OMCI_RW),
};

static const struct omci_attr_desc omci_vsol_30217_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),
	OMCI_ATTR(14, 1, 28, OMCI_RW),
};

static const struct omci_attr_desc omci_vsol_30310_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),
	OMCI_ATTR(14, 1, 1, OMCI_RW),
	OMCI_ATTR(13, 2, 4, OMCI_RW),
	OMCI_ATTR(12, 6, 1, OMCI_RW),
	OMCI_ATTR(11, 7, 20, OMCI_RW),
};

static const struct omci_attr_desc omci_vsol_30311_attrs[] = {
	OMCI_ATTR(15, 0, 22, OMCI_RW),
	OMCI_ATTR(14, 22, 22, OMCI_RW),
	OMCI_ATTR(13, 44, 22, OMCI_RW),
	OMCI_ATTR(12, 66, 22, OMCI_RW),
	OMCI_ATTR(11, 88, 22, OMCI_RW),
	OMCI_ATTR(10, 110, 18, OMCI_RW),
	OMCI_ATTR(9, 128, 22, OMCI_RW),
	OMCI_ATTR(8, 150, 22, OMCI_RW),
	OMCI_ATTR(7, 172, 20, OMCI_RW),
	OMCI_ATTR(6, 192, 22, OMCI_RW),
	OMCI_ATTR(5, 214, 22, OMCI_RW),
	OMCI_ATTR(4, 236, 20, OMCI_RW),
};

static const struct omci_attr_desc omci_vsol_30312_attrs[] = {
	OMCI_ATTR(15, 0, 2, OMCI_RW),
	OMCI_ATTR(14, 2, 22, OMCI_RW),
	OMCI_ATTR(13, 24, 22, OMCI_RW),
	OMCI_ATTR(12, 46, 20, OMCI_RW),
	OMCI_ATTR(11, 66, 22, OMCI_RW),
	OMCI_ATTR(10, 88, 22, OMCI_RW),
	OMCI_ATTR(9, 110, 20, OMCI_RW),
};

static const struct omci_attr_desc omci_vsol_30314_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),
	OMCI_ATTR(14, 1, 22, OMCI_RW),
	OMCI_ATTR(13, 23, 22, OMCI_RW),
	OMCI_ATTR(12, 45, 22, OMCI_RW),
	OMCI_ATTR(11, 67, 22, OMCI_RW),
	OMCI_ATTR(10, 89, 22, OMCI_RW),
	OMCI_ATTR(9, 111, 18, OMCI_RW),
	OMCI_ATTR(8, 129, 2, OMCI_RW),
	OMCI_ATTR(7, 131, 22, OMCI_RW),
	OMCI_ATTR(6, 153, 22, OMCI_RW),
	OMCI_ATTR(5, 175, 20, OMCI_RW),
	OMCI_ATTR(4, 195, 22, OMCI_RW),
	OMCI_ATTR(3, 217, 22, OMCI_RW),
	OMCI_ATTR(2, 239, 20, OMCI_RW),
};

static const struct omci_attr_desc omci_vsol_30400_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),
	OMCI_ATTR(14, 1, 16, OMCI_RW),
	OMCI_ATTR(13, 17, 4, OMCI_RW),
	OMCI_ATTR(12, 21, 4, OMCI_RW),
	OMCI_ATTR(11, 25, 1, OMCI_RW),
	OMCI_ATTR(10, 26, 16, OMCI_RW),
	OMCI_ATTR(9, 42, 16, OMCI_RW),
	OMCI_ATTR(8, 58, 1, OMCI_RW),
	OMCI_ATTR(7, 59, 16, OMCI_RW),
	OMCI_ATTR(6, 75, 16, OMCI_RW),
	OMCI_ATTR(5, 91, 16, OMCI_RW),
	OMCI_ATTR(4, 107, 16, OMCI_RW),
	OMCI_ATTR(3, 123, 1, OMCI_RW),
};

static const struct omci_attr_desc omci_vsol_30401_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),
};

static const struct omci_attr_desc omci_vsol_30405_attrs[] = {
	OMCI_ATTR(15, 0, 4, OMCI_RW_SC),
	OMCI_ATTR(14, 4, 4, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_vsol_30406_attrs[] = {
	OMCI_ATTR(15, 0, 2, OMCI_RW),
};

static const struct omci_attr_desc omci_vsol_30407_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),
	OMCI_ATTR(14, 1, 2, OMCI_RW),
	OMCI_ATTR(13, 3, 1, OMCI_RW),
	OMCI_ATTR(12, 4, 2, OMCI_RW),
};

static const struct omci_attr_desc omci_vsol_30408_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),
};

static const struct omci_attr_desc omci_vsol_30410_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),
	OMCI_ATTR(14, 1, 2, OMCI_RW),
	OMCI_ATTR(13, 3, 2, OMCI_RW),
	OMCI_ATTR(12, 5, 2, OMCI_RW),
	OMCI_ATTR(11, 7, 2, OMCI_RW),
	OMCI_ATTR(10, 9, 1, OMCI_RW),
	OMCI_ATTR(9, 10, 2, OMCI_RW),
	OMCI_ATTR(8, 12, 1, OMCI_RW),
	OMCI_ATTR(7, 13, 1, OMCI_RW),
};

static const struct omci_attr_desc omci_vsol_30413_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),
	OMCI_ATTR(14, 1, 1, OMCI_RW),
	OMCI_ATTR(13, 2, 1, OMCI_RW),
	OMCI_ATTR(12, 3, 1, OMCI_RW),
	OMCI_ATTR(11, 4, 1, OMCI_RW),
	OMCI_ATTR(10, 5, 1, OMCI_RW),
	OMCI_ATTR(9, 6, 1, OMCI_RW),
	OMCI_ATTR(8, 7, 1, OMCI_RW),
	OMCI_ATTR(7, 8, 1, OMCI_RW),
};

static const struct omci_attr_desc omci_vsol_30414_attrs[] = {
	OMCI_ATTR(15, 0, 22, OMCI_RW),
};

static const struct omci_attr_desc omci_vsol_30415_attrs[] = {
	OMCI_ATTR(15, 0, 22, OMCI_RW),
};

static const struct omci_attr_desc omci_vsol_30416_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),
	OMCI_ATTR(14, 1, 16, OMCI_RW),
	OMCI_ATTR(13, 17, 1, OMCI_RW),
	OMCI_ATTR(12, 18, 1, OMCI_RW),
	OMCI_ATTR(11, 19, 1, OMCI_RW),
	OMCI_ATTR(10, 20, 1, OMCI_RW),
	OMCI_ATTR(9, 21, 4, OMCI_RW),
	OMCI_ATTR(8, 25, 4, OMCI_RW),
	OMCI_ATTR(7, 29, 1, OMCI_RW),
};

static const struct omci_attr_desc omci_vsol_30417_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),
	OMCI_ATTR(14, 1, 16, OMCI_RW),
	OMCI_ATTR(13, 17, 1, OMCI_RW),
	OMCI_ATTR(12, 18, 4, OMCI_RW),
	OMCI_ATTR(11, 22, 1, OMCI_RW),
	OMCI_ATTR(10, 23, 16, OMCI_RW),
	OMCI_ATTR(9, 39, 16, OMCI_RW),
	OMCI_ATTR(8, 55, 1, OMCI_RW),
	OMCI_ATTR(7, 56, 16, OMCI_RW),
	OMCI_ATTR(6, 72, 16, OMCI_RW),
	OMCI_ATTR(5, 88, 16, OMCI_RW),
	OMCI_ATTR(4, 104, 16, OMCI_RW),
	OMCI_ATTR(3, 120, 4, OMCI_RW),
	OMCI_ATTR(2, 124, 4, OMCI_RW),
};

static const struct omci_attr_desc omci_vsol_30418_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_vsol_30419_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
	OMCI_ATTR(14, 1, 1, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_vsol_30420_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
	OMCI_ATTR(14, 1, 1, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_vsol_30421_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),
	OMCI_ATTR(14, 1, 1, OMCI_RW),
};

static const struct omci_attr_desc omci_vsol_30423_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),
};

static const struct omci_attr_desc omci_vsol_30425_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),
	OMCI_ATTR(14, 1, 20, OMCI_RW),
	OMCI_ATTR(13, 21, 12, OMCI_RW),
};

static const struct omci_attr_desc omci_vsol_30500_attrs[] = {
	OMCI_ATTR(15, 0, 22, OMCI_RW_SC),
	OMCI_ATTR(14, 22, 10, OMCI_RW_SC),
	OMCI_ATTR(13, 32, 22, OMCI_RW_SC),
	OMCI_ATTR(12, 54, 10, OMCI_RW_SC),
	OMCI_ATTR(11, 64, 1, OMCI_RW),
};

static const struct omci_attr_desc omci_vsol_30501_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_vsol_30502_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),
	OMCI_ATTR(14, 1, 1, OMCI_RW),
	OMCI_ATTR(13, 2, 1, OMCI_RW),
	OMCI_ATTR(12, 3, 1, OMCI_RW),
	OMCI_ATTR(11, 4, 4, OMCI_RW),
	OMCI_ATTR(10, 8, 4, OMCI_RW),
	OMCI_ATTR(9, 12, 1, OMCI_RW),
	OMCI_ATTR(8, 13, 16, OMCI_RW),
	OMCI_ATTR(7, 29, 4, OMCI_RW),
	OMCI_ATTR(6, 33, 2, OMCI_RW),
};

static const struct omci_attr_desc omci_vsol_30700_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
	OMCI_ATTR(14, 1, 1, OMCI_RW_SC),
	OMCI_ATTR(13, 2, 1, OMCI_RW_SC),
	OMCI_ATTR(12, 3, 1, OMCI_RW_SC),
	OMCI_ATTR(11, 4, 1, OMCI_RW_SC),
	OMCI_ATTR(10, 5, 2, OMCI_RW_SC),
	OMCI_ATTR(9, 7, 1, OMCI_RW_SC),
	OMCI_ATTR(8, 8, 2, OMCI_RW_SC),
	OMCI_ATTR(7, 10, 2, OMCI_RW_SC),
	OMCI_ATTR(6, 12, 2, OMCI_RW_SC),
	OMCI_ATTR(5, 14, 2, OMCI_RW_SC),
	OMCI_ATTR(4, 16, 2, OMCI_RW_SC),
	OMCI_ATTR(3, 18, 2, OMCI_RW_SC),
	OMCI_ATTR(2, 20, 2, OMCI_RW_SC),
	OMCI_ATTR(1, 22, 2, OMCI_RW_SC),
	OMCI_ATTR(0, 24, 2, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_vsol_30900_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),
	OMCI_ATTR(14, 1, 1, OMCI_RW),
};

static const struct omci_attr_desc omci_vsol_30901_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),
	OMCI_ATTR(14, 1, 1, OMCI_RW),
	OMCI_ATTR(13, 2, 6, OMCI_RW),
	OMCI_ATTR(12, 8, 6, OMCI_RW),
};

static const struct omci_attr_desc omci_huawei_247_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),
	OMCI_ATTR(14, 1, 1, OMCI_R),
	OMCI_ATTR(13, 2, 12, OMCI_R),
	OMCI_ATTR(12, 14, 1, OMCI_R),
	OMCI_ATTR(11, 15, 1, OMCI_R),
	OMCI_ATTR(10, 16, 1, OMCI_R),
	OMCI_ATTR(9, 17, 1, OMCI_R),
	OMCI_ATTR(8, 18, 1, OMCI_R),
	OMCI_ATTR(7, 19, 1, OMCI_R),
	OMCI_ATTR(6, 20, 1, OMCI_R),
	OMCI_ATTR(5, 21, 1, OMCI_R),
	OMCI_ATTR(4, 22, 1, OMCI_R),
	OMCI_ATTR(3, 23, 1, OMCI_R),
	OMCI_ATTR(2, 24, 1, OMCI_R),
	OMCI_ATTR(1, 25, 1, OMCI_R),
	OMCI_ATTR(0, 26, 1, OMCI_RW),
};

/* Huawei classes 65330 and 65346, as Huawei OLTs create them */
static const struct omci_attr_desc omci_huawei_65330_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
	OMCI_ATTR(14, 1, 1, OMCI_RW_SC),
	OMCI_ATTR(13, 2, 1, OMCI_RW_SC),
	OMCI_ATTR(12, 3, 1, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_huawei_65346_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
	OMCI_ATTR(14, 1, 1, OMCI_RW_SC),
	OMCI_ATTR(13, 2, 1, OMCI_RW_SC),
	OMCI_ATTR(12, 3, 1, OMCI_RW_SC),
	OMCI_ATTR(11, 4, 1, OMCI_RW_SC),
	OMCI_ATTR(10, 5, 1, OMCI_RW_SC),
	OMCI_ATTR(9, 6, 1, OMCI_RW_SC),
	OMCI_ATTR(8, 7, 1, OMCI_RW_SC),
	OMCI_ATTR(7, 8, 1, OMCI_RW_SC),
	OMCI_ATTR(6, 9, 1, OMCI_RW_SC),
	OMCI_ATTR(5, 10, 1, OMCI_RW_SC),
	OMCI_ATTR(4, 11, 1, OMCI_RW_SC),
	OMCI_ATTR(3, 12, 1, OMCI_RW_SC),
	OMCI_ATTR(2, 13, 1, OMCI_RW_SC),
	OMCI_ATTR(1, 14, 1, OMCI_RW_SC),
	OMCI_ATTR(0, 15, 1, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_huawei_253_attrs[] = {
	OMCI_ATTR(15, 0, 2, OMCI_RW),
	OMCI_ATTR(14, 2, 1, OMCI_RW),
};

static const struct omci_attr_desc omci_huawei_367_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),
	OMCI_ATTR(14, 1, 2, OMCI_RW),
	OMCI_ATTR(13, 3, 2, OMCI_RW),
	OMCI_ATTR(12, 5, 2, OMCI_RW),
};

static const struct omci_attr_desc omci_huawei_377_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),
	OMCI_ATTR(14, 1, 25, OMCI_R),
	OMCI_ATTR(13, 26, 25, OMCI_R),
	OMCI_ATTR(12, 51, 25, OMCI_R),
	OMCI_ATTR(11, 76, 25, OMCI_R),
	OMCI_ATTR(10, 101, 25, OMCI_R),
	OMCI_ATTR(9, 126, 25, OMCI_R),
	OMCI_ATTR(8, 151, 25, OMCI_R),
	OMCI_ATTR(7, 176, 25, OMCI_R),
	OMCI_ATTR(6, 201, 25, OMCI_R),
	OMCI_ATTR(5, 226, 25, OMCI_R),
	OMCI_ATTR(4, 251, 25, OMCI_R),
	OMCI_ATTR(3, 276, 25, OMCI_R),
	OMCI_ATTR(2, 301, 25, OMCI_R),
	OMCI_ATTR(1, 326, 25, OMCI_R),
	OMCI_ATTR(0, 351, 25, OMCI_R),
};

static const struct omci_attr_desc omci_huawei_65294_attrs[] = {
	OMCI_ATTR(15, 0, 2, OMCI_RW),
	OMCI_ATTR(14, 2, 4, OMCI_RW),
	OMCI_ATTR(13, 6, 4, OMCI_RW),
	OMCI_ATTR(12, 10, 4, OMCI_RW),
	OMCI_ATTR(11, 14, 1, OMCI_RW),
	OMCI_ATTR(10, 15, 1, OMCI_RW),
};

static const struct omci_attr_desc omci_huawei_65302_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),
	OMCI_ATTR(14, 1, 1, OMCI_R),
	OMCI_ATTR(13, 2, 1, OMCI_R),
	OMCI_ATTR(12, 3, 1, OMCI_R),
	OMCI_ATTR(11, 4, 1, OMCI_R),
	OMCI_ATTR(10, 5, 1, OMCI_R),
	OMCI_ATTR(9, 6, 1, OMCI_R),
	OMCI_ATTR(8, 7, 2, OMCI_RW),
};

static const struct omci_attr_desc omci_huawei_65305_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),
	OMCI_ATTR(14, 1, 1, OMCI_RW),
	OMCI_ATTR(13, 2, 1, OMCI_R),
	OMCI_ATTR(12, 3, 1, OMCI_RW),
	OMCI_ATTR(11, 4, 2, OMCI_RW),
	OMCI_ATTR(10, 6, 2, OMCI_RW),
	OMCI_ATTR(9, 8, 4, OMCI_RW),
	OMCI_ATTR(8, 12, 4, OMCI_RW),
};

static const struct omci_attr_desc omci_huawei_65321_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
	OMCI_ATTR(14, 1, 2, OMCI_RW_SC),
	OMCI_ATTR(13, 3, 2, OMCI_RW_SC),
	OMCI_ATTR(12, 5, 2, OMCI_RW_SC),
	OMCI_ATTR(11, 7, 2, OMCI_RW_SC),
	OMCI_ATTR(10, 9, 2, OMCI_RW_SC),
	OMCI_ATTR(9, 11, 4, OMCI_RW_SC),
	OMCI_ATTR(8, 15, 2, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_huawei_65325_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),
	OMCI_ATTR(14, 1, 1, OMCI_R),
	OMCI_ATTR(13, 2, 1, OMCI_R),
	OMCI_ATTR(12, 3, 1, OMCI_R),
	OMCI_ATTR(11, 4, 1, OMCI_R),
	OMCI_ATTR(10, 5, 1, OMCI_R),
	OMCI_ATTR(9, 6, 1, OMCI_R),
	OMCI_ATTR(8, 7, 1, OMCI_R),
	OMCI_ATTR(7, 8, 2, OMCI_RW),
	OMCI_ATTR(6, 10, 1, OMCI_R),
	OMCI_ATTR(5, 11, 1, OMCI_R),
	OMCI_ATTR(4, 12, 1, OMCI_R),
	OMCI_ATTR(3, 13, 1, OMCI_R),
	OMCI_ATTR(2, 14, 1, OMCI_R),
	OMCI_ATTR(1, 15, 1, OMCI_R),
	OMCI_ATTR(0, 16, 1, OMCI_R),
};

static const struct omci_attr_desc omci_huawei_65367_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),
	OMCI_ATTR(14, 1, 4, OMCI_RW),
	OMCI_ATTR(13, 5, 5, OMCI_R),
	OMCI_ATTR(12, 10, 4, OMCI_RW),
	OMCI_ATTR(11, 14, 2, OMCI_RW),
	OMCI_ATTR(10, 16, 2, OMCI_R),
	OMCI_ATTR(9, 18, 2, OMCI_R),
	OMCI_ATTR(8, 20, 2, OMCI_R),
	OMCI_ATTR(7, 22, 2, OMCI_R),
	OMCI_ATTR(6, 24, 2, OMCI_R),
};

static const struct omci_attr_desc omci_huawei_65368_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
	OMCI_ATTR(14, 1, 1, OMCI_RW_SC),
	OMCI_ATTR(13, 2, 1, OMCI_RW_SC),
	OMCI_ATTR(12, 3, 1, OMCI_RW_SC),
	OMCI_ATTR(11, 4, 2, OMCI_RW),
	OMCI_ATTR(10, 6, 1, OMCI_RW),
	OMCI_ATTR(9, 7, 4, OMCI_RW_SC),
	OMCI_ATTR(8, 11, 2, OMCI_RW_SC),
	OMCI_ATTR(7, 13, 4, OMCI_RW_SC),
	OMCI_ATTR(6, 17, 2, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_huawei_65381_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
	OMCI_ATTR(14, 1, 2, OMCI_RW_SC),
	OMCI_ATTR(13, 3, 1, OMCI_RW),
	OMCI_ATTR(12, 4, 24, OMCI_R),
	OMCI_ATTR(11, 28, 24, OMCI_R),
	OMCI_ATTR(10, 52, 24, OMCI_R),
	OMCI_ATTR(9, 76, 24, OMCI_R),
	OMCI_ATTR(8, 100, 24, OMCI_R),
	OMCI_ATTR(7, 124, 24, OMCI_R),
	OMCI_ATTR(6, 148, 24, OMCI_R),
	OMCI_ATTR(5, 172, 24, OMCI_R),
};

static const struct omci_attr_desc omci_huawei_65382_attrs[] = {
	OMCI_ATTR(15, 0, 4, OMCI_RW),
	OMCI_ATTR(14, 4, 1, OMCI_RW),
	OMCI_ATTR(13, 5, 4, OMCI_R),
	OMCI_ATTR(12, 9, 4, OMCI_R),
	OMCI_ATTR(11, 13, 4, OMCI_R),
	OMCI_ATTR(10, 17, 1, OMCI_RW),
};

static const struct omci_attr_desc omci_huawei_65384_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
	OMCI_ATTR(14, 1, 1, OMCI_RW_SC),
	OMCI_ATTR(13, 2, 2, OMCI_RW_SC),
	OMCI_ATTR(12, 4, 1, OMCI_RW_SC),
	OMCI_ATTR(11, 5, 4, OMCI_RW),
	OMCI_ATTR(10, 9, 2, OMCI_RW),
	OMCI_ATTR(9, 11, 4, OMCI_RW),
	OMCI_ATTR(8, 15, 2, OMCI_RW),
};

static const struct omci_attr_desc omci_huawei_65385_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
	OMCI_ATTR(14, 1, 2, OMCI_RW_SC),
	OMCI_ATTR(13, 3, 2, OMCI_RW),
	OMCI_ATTR(12, 5, 2, OMCI_RW),
	OMCI_ATTR(11, 7, 2, OMCI_RW),
};

static const struct omci_attr_desc omci_huawei_65392_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
	OMCI_ATTR(14, 1, 2, OMCI_RW_SC),
	OMCI_ATTR(13, 3, 1, OMCI_RW_SC),
	OMCI_ATTR(12, 4, 1, OMCI_RW_SC),
	OMCI_ATTR(11, 5, 1, OMCI_RW_SC),
	OMCI_ATTR(10, 6, 4, OMCI_RW_SC),
	OMCI_ATTR(9, 10, 4, OMCI_RW_SC),
	OMCI_ATTR(8, 14, 4, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_huawei_65394_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),
	OMCI_ATTR(14, 1, 15, OMCI_R),
};

static const struct omci_attr_desc omci_huawei_65397_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
	OMCI_ATTR(14, 1, 2, OMCI_RW_SC),
	OMCI_ATTR(13, 3, 1, OMCI_RW_SC),
	OMCI_ATTR(12, 4, 2, OMCI_RW_SC),
	OMCI_ATTR(11, 6, 1, OMCI_RW_SC),
	OMCI_ATTR(10, 7, 1, OMCI_RW_SC),
	OMCI_ATTR(9, 8, 4, OMCI_RW_SC),
	OMCI_ATTR(7, 12, 2, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_huawei_65399_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
	OMCI_ATTR(14, 1, 1, OMCI_RW),
	OMCI_ATTR(13, 2, 1, OMCI_RW),
	OMCI_ATTR(12, 3, 1, OMCI_RW),
	OMCI_ATTR(11, 4, 1, OMCI_RW),
	OMCI_ATTR(10, 5, 1, OMCI_RW),
	OMCI_ATTR(9, 6, 2, OMCI_RW),
	OMCI_ATTR(8, 8, 1, OMCI_RW),
	OMCI_ATTR(7, 9, 1, OMCI_RW),
	OMCI_ATTR(6, 10, 2, OMCI_RW),
	OMCI_ATTR(5, 12, 1, OMCI_RW),
};

static const struct omci_attr_desc omci_huawei_65400_attrs[] = {
	OMCI_ATTR(15, 0, 2, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_huawei_65408_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_W),
	OMCI_ATTR(14, 1, 1, OMCI_RW),
	OMCI_ATTR(13, 2, 1, OMCI_R),
	OMCI_ATTR(12, 3, 1, OMCI_R),
	OMCI_ATTR(11, 4, 2, OMCI_R),
	OMCI_ATTR(10, 6, 4, OMCI_RW),
	OMCI_ATTR(9, 10, 16, OMCI_R),
	OMCI_ATTR(8, 26, 1, OMCI_RW),
	OMCI_ATTR(7, 27, 24, OMCI_R),
	OMCI_ATTR(6, 51, 16, OMCI_RW),
	OMCI_ATTR(5, 67, 1, OMCI_RW),
	OMCI_ATTR(4, 68, 25, OMCI_RW),
	OMCI_ATTR(3, 93, 1, OMCI_RW),
	OMCI_ATTR(2, 94, 1, OMCI_R),
	OMCI_ATTR(1, 95, 4, OMCI_R),
	OMCI_ATTR(0, 99, 4, OMCI_RW),
};

static const struct omci_attr_desc omci_huawei_65409_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),
	OMCI_ATTR(14, 1, 1, OMCI_R),
	OMCI_ATTR(13, 2, 1, OMCI_R),
	OMCI_ATTR(11, 3, 1, OMCI_R),
};

static const struct omci_attr_desc omci_huawei_65410_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),
};

static const struct omci_attr_desc omci_huawei_65411_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),
	OMCI_ATTR(13, 1, 1, OMCI_RW),
	OMCI_ATTR(12, 2, 1, OMCI_RW),
	OMCI_ATTR(11, 3, 2, OMCI_RW),
	OMCI_ATTR(10, 5, 2, OMCI_RW),
	OMCI_ATTR(9, 7, 1, OMCI_RW),
	OMCI_ATTR(8, 8, 1, OMCI_RW),
	OMCI_ATTR(7, 9, 2, OMCI_RW),
	OMCI_ATTR(6, 11, 1, OMCI_R),
	OMCI_ATTR(5, 12, 2, OMCI_RW),
	OMCI_ATTR(4, 14, 1, OMCI_RW),
	OMCI_ATTR(3, 15, 2, OMCI_R),
	OMCI_ATTR(2, 17, 1, OMCI_RW),
	OMCI_ATTR(1, 18, 2, OMCI_RW),
	OMCI_ATTR(0, 20, 1, OMCI_RW),
};

static const struct omci_attr_desc omci_huawei_65418_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
	OMCI_ATTR(14, 1, 1, OMCI_RW_SC),
	OMCI_ATTR(13, 2, 2, OMCI_RW_SC),
	OMCI_ATTR(12, 4, 2, OMCI_RW_SC),
	OMCI_ATTR(11, 6, 16, OMCI_RW_SC),
	OMCI_ATTR(10, 22, 1, OMCI_RW_SC),
	OMCI_ATTR(9, 23, 1, OMCI_RW_SC),
	OMCI_ATTR(8, 24, 4, OMCI_RW_SC),
	OMCI_ATTR(7, 28, 1, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_huawei_65419_attrs[] = {
	OMCI_ATTR(15, 0, 2, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_huawei_65420_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
	OMCI_ATTR(14, 1, 2, OMCI_RW_SC),
	OMCI_ATTR(13, 3, 2, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_huawei_65421_attrs[] = {
	OMCI_ATTR(15, 0, 2, OMCI_RW_SC),
	OMCI_ATTR(14, 2, 2, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_huawei_65422_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),
};

static const struct omci_attr_desc omci_huawei_65424_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),
	OMCI_ATTR(14, 1, 4, OMCI_R),
	OMCI_ATTR(13, 5, 4, OMCI_R),
	OMCI_ATTR(12, 9, 4, OMCI_R),
};

static const struct omci_attr_desc omci_huawei_65435_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),
};

static const struct omci_attr_desc omci_huawei_65436_attrs[] = {
	OMCI_ATTR(15, 0, 2, OMCI_R_SC),
	OMCI_ATTR(14, 2, 4, OMCI_R_SC),
	OMCI_ATTR(13, 6, 6, OMCI_RW_SC),
	OMCI_ATTR(12, 12, 1, OMCI_RW_SC),
	OMCI_ATTR(11, 13, 1, OMCI_RW_SC),
	OMCI_ATTR(10, 14, 1, OMCI_RW_SC),
	OMCI_ATTR(9, 15, 1, OMCI_RW),
	OMCI_ATTR(8, 16, 1, OMCI_RW),
	OMCI_ATTR(7, 17, 6, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_huawei_65437_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),
	OMCI_ATTR(14, 1, 1, OMCI_RW),
	OMCI_ATTR(13, 2, 1, OMCI_R),
	OMCI_ATTR(12, 3, 1, OMCI_R),
};

static const struct omci_attr_desc omci_huawei_65438_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_huawei_65439_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_huawei_65440_attrs[] = {
	OMCI_ATTR(15, 0, 16, OMCI_R),
	OMCI_ATTR(14, 16, 4, OMCI_R),
	OMCI_ATTR(13, 20, 16, OMCI_R),
	OMCI_ATTR(12, 36, 16, OMCI_R),
	OMCI_ATTR(11, 52, 6, OMCI_R),
};

static const struct omci_attr_desc omci_huawei_65446_attrs[] = {
	OMCI_ATTR(15, 0, 21, OMCI_RW_SC),
	OMCI_ATTR(14, 21, 4, OMCI_R_SC),
};

static const struct omci_attr_desc omci_huawei_65449_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_huawei_65455_attrs[] = {
	OMCI_ATTR(15, 0, 2, OMCI_RW),
	OMCI_ATTR(14, 2, 2, OMCI_RW),
	OMCI_ATTR(13, 4, 2, OMCI_RW),
	OMCI_ATTR(12, 6, 2, OMCI_RW),
	OMCI_ATTR(11, 8, 2, OMCI_RW),
	OMCI_ATTR(10, 10, 2, OMCI_RW),
	OMCI_ATTR(9, 12, 2, OMCI_RW),
	OMCI_ATTR(8, 14, 2, OMCI_RW),
	OMCI_ATTR(7, 16, 2, OMCI_R),
	OMCI_ATTR(6, 18, 2, OMCI_R),
	OMCI_ATTR(5, 20, 2, OMCI_R),
};

static const struct omci_attr_desc omci_huawei_65456_attrs[] = {
	OMCI_ATTR(15, 0, 2, OMCI_RW),
};

static const struct omci_attr_desc omci_huawei_65499_attrs[] = {
	OMCI_ATTR(15, 0, 4, OMCI_RW),
	OMCI_ATTR(14, 4, 4, OMCI_RW),
	OMCI_ATTR(13, 8, 2, OMCI_RW),
	OMCI_ATTR(12, 10, 2, OMCI_RW),
	OMCI_ATTR(11, 12, 2, OMCI_RW),
	OMCI_ATTR(10, 14, 8, OMCI_RW),
	OMCI_ATTR(9, 22, 4, OMCI_RW),
	OMCI_ATTR(8, 26, 8, OMCI_RW),
};

static const struct omci_attr_desc omci_zte_240_attrs[] = {
	OMCI_ATTR(15, 0, 2, OMCI_RW),
	OMCI_ATTR(14, 2, 2, OMCI_RW),
	OMCI_ATTR(13, 4, 2, OMCI_RW),
	OMCI_ATTR(12, 6, 2, OMCI_RW),
	OMCI_ATTR(11, 8, 2, OMCI_RW),
	OMCI_ATTR(10, 10, 2, OMCI_RW),
	OMCI_ATTR(9, 12, 2, OMCI_RW),
	OMCI_ATTR(8, 14, 2, OMCI_RW),
};

static const struct omci_attr_desc omci_zte_241_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),
	OMCI_ATTR(14, 1, 2, OMCI_RW_SC),
	OMCI_ATTR(13, 3, 4, OMCI_R),
	OMCI_ATTR(12, 7, 4, OMCI_R),
	OMCI_ATTR(11, 11, 4, OMCI_R),
	OMCI_ATTR(10, 15, 4, OMCI_R),
	OMCI_ATTR(9, 19, 4, OMCI_R),
	OMCI_ATTR(8, 23, 4, OMCI_R),
	OMCI_ATTR(7, 27, 4, OMCI_R),
	OMCI_ATTR(6, 31, 4, OMCI_R),
	OMCI_ATTR(5, 35, 4, OMCI_R),
	OMCI_ATTR(4, 39, 4, OMCI_R),
	OMCI_ATTR(3, 43, 4, OMCI_R),
	OMCI_ATTR(2, 47, 4, OMCI_R),
};

static const struct omci_attr_desc omci_zte_244_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R_SC),
	OMCI_ATTR(14, 1, 2, OMCI_R_SC),
	OMCI_ATTR(13, 3, 4, OMCI_R_SC),
	OMCI_ATTR(12, 7, 2, OMCI_R_SC),
	OMCI_ATTR(11, 9, 4, OMCI_R_SC),
	OMCI_ATTR(10, 13, 2, OMCI_R_SC),
	OMCI_ATTR(9, 15, 4, OMCI_R_SC),
	OMCI_ATTR(8, 19, 2, OMCI_R_SC),
	OMCI_ATTR(7, 21, 4, OMCI_R_SC),
	OMCI_ATTR(6, 25, 5, OMCI_R_SC),
	OMCI_ATTR(5, 30, 5, OMCI_R_SC),
	OMCI_ATTR(4, 35, 5, OMCI_R_SC),
	OMCI_ATTR(3, 40, 5, OMCI_R_SC),
	OMCI_ATTR(2, 45, 5, OMCI_R_SC),
	OMCI_ATTR(1, 50, 5, OMCI_R_SC),
};

static const struct omci_attr_desc omci_zte_245_attrs[] = {
	OMCI_ATTR(15, 0, 2, OMCI_RW_SC),
	OMCI_ATTR(14, 2, 2, OMCI_RW_SC),
	OMCI_ATTR(13, 4, 1, OMCI_RW_SC),
	OMCI_ATTR(12, 5, 1, OMCI_RW_SC),
	OMCI_ATTR(11, 6, 1, OMCI_RW),
	OMCI_ATTR(10, 7, 4, OMCI_RW),
	OMCI_ATTR(9, 11, 1, OMCI_RW),
	OMCI_ATTR(8, 12, 1, OMCI_RW),
};

static const struct omci_attr_desc omci_zte_249_attrs[] = {
	OMCI_ATTR(15, 0, 24, OMCI_RW),
	OMCI_ATTR(14, 24, 1, OMCI_RW),
	OMCI_ATTR(13, 25, 1, OMCI_RW),
};

static const struct omci_attr_desc omci_zte_251_attrs[] = {
	OMCI_ATTR(15, 0, 2, OMCI_RW),
};

static const struct omci_attr_desc omci_zte_252_attrs[] = {
	OMCI_ATTR(15, 0, 6, OMCI_RW),
	OMCI_ATTR(14, 6, 1, OMCI_RW),
	OMCI_ATTR(13, 7, 2, OMCI_R),
	OMCI_ATTR(12, 9, 2, OMCI_R),
	OMCI_ATTR(11, 11, 2, OMCI_R),
};

static const struct omci_attr_desc omci_zte_253_attrs[] = {
	OMCI_ATTR(15, 0, 4, OMCI_RW),
	OMCI_ATTR(14, 4, 1, OMCI_RW),
	OMCI_ATTR(13, 5, 2, OMCI_RW),
	OMCI_ATTR(12, 7, 1, OMCI_RW),
};

static const struct omci_attr_desc omci_zte_254_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
	OMCI_ATTR(14, 1, 2, OMCI_R),
	OMCI_ATTR(13, 3, 2, OMCI_RW),
	OMCI_ATTR(12, 5, 2, OMCI_RW),
	OMCI_ATTR(11, 7, 1, OMCI_RW),
	OMCI_ATTR(9, 8, 2, OMCI_RW_SC),
	OMCI_ATTR(8, 10, 24, OMCI_RW),
};

static const struct omci_attr_desc omci_zte_350_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),
	OMCI_ATTR(14, 1, 1, OMCI_R),
	OMCI_ATTR(13, 2, 1, OMCI_RW),
	OMCI_ATTR(12, 3, 1, OMCI_RW),
	OMCI_ATTR(11, 4, 2, OMCI_R),
	OMCI_ATTR(10, 6, 4, OMCI_RW),
	OMCI_ATTR(9, 10, 1, OMCI_R),
	OMCI_ATTR(8, 11, 4, OMCI_RW),
	OMCI_ATTR(7, 15, 4, OMCI_RW),
	OMCI_ATTR(6, 19, 1, OMCI_RW),
	OMCI_ATTR(5, 20, 1, OMCI_RW),
	OMCI_ATTR(4, 21, 1, OMCI_RW),
	OMCI_ATTR(3, 22, 1, OMCI_RW),
	OMCI_ATTR(2, 23, 4, OMCI_RW),
	OMCI_ATTR(1, 27, 8, OMCI_RW),
	OMCI_ATTR(0, 35, 1, OMCI_R),
};

static const struct omci_attr_desc omci_zte_351_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),
	OMCI_ATTR(14, 1, 2, OMCI_RW_SC),
	OMCI_ATTR(13, 3, 4, OMCI_R),
	OMCI_ATTR(12, 7, 4, OMCI_R),
	OMCI_ATTR(11, 11, 4, OMCI_R),
	OMCI_ATTR(10, 15, 4, OMCI_R),
	OMCI_ATTR(9, 19, 4, OMCI_R),
	OMCI_ATTR(8, 23, 4, OMCI_R),
	OMCI_ATTR(7, 27, 4, OMCI_R),
	OMCI_ATTR(6, 31, 4, OMCI_R),
	OMCI_ATTR(5, 35, 4, OMCI_R),
	OMCI_ATTR(4, 39, 4, OMCI_R),
	OMCI_ATTR(3, 43, 4, OMCI_R),
	OMCI_ATTR(2, 47, 4, OMCI_R),
	OMCI_ATTR(1, 51, 4, OMCI_R),
	OMCI_ATTR(0, 55, 4, OMCI_R),
};

static const struct omci_attr_desc omci_zte_65283_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
	OMCI_ATTR(14, 1, 1, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_zte_65284_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
	OMCI_ATTR(14, 1, 1, OMCI_RW_SC),
	OMCI_ATTR(13, 2, 1, OMCI_RW_SC),
	OMCI_ATTR(12, 3, 4, OMCI_RW),
	OMCI_ATTR(11, 7, 4, OMCI_RW),
	OMCI_ATTR(10, 11, 4, OMCI_RW),
	OMCI_ATTR(9, 15, 4, OMCI_RW),
	OMCI_ATTR(8, 19, 2, OMCI_RW),
	OMCI_ATTR(7, 21, 2, OMCI_RW),
	OMCI_ATTR(6, 23, 2, OMCI_RW),
	OMCI_ATTR(5, 25, 2, OMCI_RW),
	OMCI_ATTR(4, 27, 1, OMCI_RW_SC),
	OMCI_ATTR(3, 28, 2, OMCI_RW_SC),
	OMCI_ATTR(2, 30, 1, OMCI_RW_SC),
	OMCI_ATTR(1, 31, 2, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_zte_65285_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
	OMCI_ATTR(14, 1, 1, OMCI_RW_SC),
	OMCI_ATTR(13, 2, 2, OMCI_RW_SC),
	OMCI_ATTR(12, 4, 1, OMCI_RW_SC),
	OMCI_ATTR(11, 5, 4, OMCI_RW_SC),
	OMCI_ATTR(10, 9, 6, OMCI_RW_SC),
	OMCI_ATTR(9, 15, 2, OMCI_RW_SC),
	OMCI_ATTR(8, 17, 2, OMCI_RW_SC),
	OMCI_ATTR(7, 19, 2, OMCI_RW_SC),
	OMCI_ATTR(6, 21, 2, OMCI_RW_SC),
	OMCI_ATTR(5, 23, 4, OMCI_RW),
	OMCI_ATTR(4, 27, 4, OMCI_RW),
};

static const struct omci_attr_desc omci_zte_65286_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
	OMCI_ATTR(14, 1, 1, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_zte_65287_attrs[] = {
	OMCI_ATTR(15, 0, 15, OMCI_RW),
	OMCI_ATTR(14, 15, 1, OMCI_RW),
	OMCI_ATTR(13, 16, 8, OMCI_RW),
	OMCI_ATTR(12, 24, 1, OMCI_RW),
	OMCI_ATTR(11, 25, 1, OMCI_RW),
	OMCI_ATTR(10, 26, 1, OMCI_RW),
	OMCI_ATTR(9, 27, 8, OMCI_RW),
	OMCI_ATTR(8, 35, 1, OMCI_RW),
	OMCI_ATTR(7, 36, 1, OMCI_RW),
	OMCI_ATTR(6, 37, 1, OMCI_RW),
	OMCI_ATTR(5, 38, 25, OMCI_RW),
	OMCI_ATTR(4, 63, 1, OMCI_RW),
	OMCI_ATTR(3, 64, 25, OMCI_RW),
	OMCI_ATTR(2, 89, 2, OMCI_RW),
	OMCI_ATTR(1, 91, 2, OMCI_RW),
};

static const struct omci_attr_desc omci_zte_65288_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
	OMCI_ATTR(14, 1, 2, OMCI_RW_SC),
	OMCI_ATTR(13, 3, 2, OMCI_RW_SC),
	OMCI_ATTR(12, 5, 20, OMCI_RW_SC),
	OMCI_ATTR(11, 25, 1, OMCI_R),
	OMCI_ATTR(10, 26, 1, OMCI_R),
	OMCI_ATTR(9, 27, 1, OMCI_R),
	OMCI_ATTR(8, 28, 1, OMCI_R),
	OMCI_ATTR(7, 29, 2, OMCI_R),
};

static const struct omci_attr_desc omci_zte_65289_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
	OMCI_ATTR(14, 1, 2, OMCI_RW_SC),
	OMCI_ATTR(13, 3, 1, OMCI_RW_SC),
	OMCI_ATTR(12, 4, 1, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_zte_65290_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
	OMCI_ATTR(14, 1, 4, OMCI_RW_SC),
	OMCI_ATTR(13, 5, 2, OMCI_RW),
};

static const struct omci_attr_desc omci_zte_65291_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
	OMCI_ATTR(14, 1, 1, OMCI_RW_SC),
	OMCI_ATTR(13, 2, 1, OMCI_RW_SC),
	OMCI_ATTR(12, 3, 2, OMCI_RW_SC),
	OMCI_ATTR(11, 5, 2, OMCI_RW_SC),
	OMCI_ATTR(10, 7, 2, OMCI_RW_SC),
	OMCI_ATTR(9, 9, 4, OMCI_RW),
	OMCI_ATTR(8, 13, 4, OMCI_RW),
	OMCI_ATTR(7, 17, 4, OMCI_RW),
	OMCI_ATTR(6, 21, 2, OMCI_RW),
	OMCI_ATTR(5, 23, 4, OMCI_RW),
	OMCI_ATTR(4, 27, 1, OMCI_RW),
	OMCI_ATTR(3, 28, 4, OMCI_RW),
	OMCI_ATTR(2, 32, 4, OMCI_RW),
	OMCI_ATTR(1, 36, 2, OMCI_RW),
};

static const struct omci_attr_desc omci_zte_65295_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),
	OMCI_ATTR(14, 1, 1, OMCI_RW),
	OMCI_ATTR(13, 2, 1, OMCI_R),
	OMCI_ATTR(12, 3, 4, OMCI_R),
	OMCI_ATTR(11, 7, 4, OMCI_R),
	OMCI_ATTR(10, 11, 4, OMCI_R),
	OMCI_ATTR(9, 15, 4, OMCI_R),
};

static const struct omci_attr_desc omci_zte_65296_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),
	OMCI_ATTR(14, 1, 25, OMCI_RW),
	OMCI_ATTR(13, 26, 25, OMCI_RW),
	OMCI_ATTR(12, 51, 1, OMCI_RW_SC),
	OMCI_ATTR(11, 52, 2, OMCI_RW_SC),
	OMCI_ATTR(10, 54, 1, OMCI_R),
	OMCI_ATTR(9, 55, 1, OMCI_R),
	OMCI_ATTR(8, 56, 2, OMCI_R),
	OMCI_ATTR(7, 58, 6, OMCI_R),
	OMCI_ATTR(6, 64, 16, OMCI_R),
	OMCI_ATTR(5, 80, 16, OMCI_R),
	OMCI_ATTR(4, 96, 2, OMCI_R),
	OMCI_ATTR(3, 98, 1, OMCI_R),
};

static const struct omci_attr_desc omci_zte_65297_attrs[] = {
	OMCI_ATTR(15, 0, 2, OMCI_RW_SC),
	OMCI_ATTR(14, 2, 4, OMCI_RW),
	OMCI_ATTR(13, 6, 2, OMCI_RW),
	OMCI_ATTR(12, 8, 2, OMCI_RW),
	OMCI_ATTR(11, 10, 2, OMCI_RW),
	OMCI_ATTR(10, 12, 2, OMCI_RW),
	OMCI_ATTR(9, 14, 2, OMCI_RW),
	OMCI_ATTR(8, 16, 30, OMCI_R),
	OMCI_ATTR(7, 46, 4, OMCI_RW),
	OMCI_ATTR(6, 50, 2, OMCI_R),
	OMCI_ATTR(5, 52, 5, OMCI_RW),
};

static const struct omci_attr_desc omci_zte_65298_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),
	OMCI_ATTR(14, 1, 2, OMCI_RW_SC),
	OMCI_ATTR(13, 3, 2, OMCI_R),
	OMCI_ATTR(12, 5, 2, OMCI_R),
	OMCI_ATTR(11, 7, 4, OMCI_R),
	OMCI_ATTR(10, 11, 4, OMCI_R),
	OMCI_ATTR(9, 15, 4, OMCI_R),
	OMCI_ATTR(8, 19, 4, OMCI_R),
	OMCI_ATTR(7, 23, 4, OMCI_R),
	OMCI_ATTR(6, 27, 4, OMCI_R),
	OMCI_ATTR(5, 31, 4, OMCI_R),
	OMCI_ATTR(4, 35, 4, OMCI_R),
	OMCI_ATTR(3, 39, 4, OMCI_R),
	OMCI_ATTR(2, 43, 4, OMCI_R),
	OMCI_ATTR(1, 47, 4, OMCI_R),
	OMCI_ATTR(0, 51, 4, OMCI_R),
};

static const struct omci_attr_desc omci_zte_65299_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),
	OMCI_ATTR(14, 1, 2, OMCI_RW_SC),
	OMCI_ATTR(13, 3, 4, OMCI_R),
	OMCI_ATTR(12, 7, 4, OMCI_R),
	OMCI_ATTR(11, 11, 4, OMCI_R),
	OMCI_ATTR(10, 15, 4, OMCI_R),
	OMCI_ATTR(9, 19, 4, OMCI_R),
	OMCI_ATTR(8, 23, 4, OMCI_R),
	OMCI_ATTR(7, 27, 4, OMCI_R),
	OMCI_ATTR(6, 31, 4, OMCI_R),
	OMCI_ATTR(5, 35, 4, OMCI_R),
	OMCI_ATTR(4, 39, 4, OMCI_R),
	OMCI_ATTR(3, 43, 4, OMCI_R),
	OMCI_ATTR(2, 47, 4, OMCI_R),
	OMCI_ATTR(1, 51, 4, OMCI_R),
	OMCI_ATTR(0, 55, 4, OMCI_R),
};

static const struct omci_attr_desc omci_zte_65300_attrs[] = {
	OMCI_ATTR(15, 0, 25, OMCI_R),
	OMCI_ATTR(14, 25, 16, OMCI_R),
};

static const struct omci_attr_desc omci_zte_65301_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),
	OMCI_ATTR(14, 1, 2, OMCI_RW_SC),
	OMCI_ATTR(13, 3, 2, OMCI_R),
	OMCI_ATTR(12, 5, 2, OMCI_R),
	OMCI_ATTR(11, 7, 4, OMCI_R),
	OMCI_ATTR(10, 11, 4, OMCI_R),
	OMCI_ATTR(9, 15, 4, OMCI_R),
	OMCI_ATTR(8, 19, 4, OMCI_R),
	OMCI_ATTR(7, 23, 4, OMCI_R),
	OMCI_ATTR(6, 27, 4, OMCI_R),
	OMCI_ATTR(5, 31, 4, OMCI_R),
	OMCI_ATTR(4, 35, 4, OMCI_R),
};

static const struct omci_attr_desc omci_zte_65302_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
	OMCI_ATTR(14, 1, 1, OMCI_RW_SC),
	OMCI_ATTR(13, 2, 6, OMCI_RW_SC),
	OMCI_ATTR(12, 8, 2, OMCI_RW_SC),
	OMCI_ATTR(11, 10, 1, OMCI_RW_SC),
	OMCI_ATTR(10, 11, 2, OMCI_RW_SC),
	OMCI_ATTR(9, 13, 8, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_zte_65303_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),
	OMCI_ATTR(14, 1, 2, OMCI_RW_SC),
	OMCI_ATTR(13, 3, 4, OMCI_R),
	OMCI_ATTR(12, 7, 4, OMCI_R),
	OMCI_ATTR(11, 11, 4, OMCI_R),
	OMCI_ATTR(10, 15, 4, OMCI_R),
};

static const struct omci_attr_desc omci_zte_65306_attrs[] = {
	OMCI_ATTR(15, 0, 24, OMCI_RW),
	OMCI_ATTR(14, 24, 24, OMCI_RW),
};

static const struct omci_attr_desc omci_zte_65307_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),
	OMCI_ATTR(14, 1, 1, OMCI_R),
	OMCI_ATTR(13, 2, 1, OMCI_RW),
	OMCI_ATTR(12, 3, 1, OMCI_RW),
	OMCI_ATTR(11, 4, 1, OMCI_RW),
	OMCI_ATTR(10, 5, 2, OMCI_RW),
	OMCI_ATTR(9, 7, 1, OMCI_RW),
	OMCI_ATTR(8, 8, 1, OMCI_RW),
	OMCI_ATTR(7, 9, 1, OMCI_RW),
	OMCI_ATTR(6, 10, 1, OMCI_RW),
	OMCI_ATTR(5, 11, 1, OMCI_RW),
	OMCI_ATTR(4, 12, 1, OMCI_RW),
};

static const struct omci_attr_desc omci_zte_65317_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_W),
	OMCI_ATTR(14, 1, 1, OMCI_RW_SC),
	OMCI_ATTR(13, 2, 2, OMCI_RW),
	OMCI_ATTR(12, 4, 16, OMCI_RW),
	OMCI_ATTR(11, 20, 6, OMCI_RW),
	OMCI_ATTR(10, 26, 2, OMCI_RW),
	OMCI_ATTR(9, 28, 2, OMCI_RW),
	OMCI_ATTR(8, 30, 1, OMCI_RW),
	OMCI_ATTR(7, 31, 2, OMCI_RW),
	OMCI_ATTR(6, 33, 2, OMCI_RW),
};

static const struct omci_attr_desc omci_zte_65318_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),
	OMCI_ATTR(14, 1, 1, OMCI_R),
	OMCI_ATTR(13, 2, 1, OMCI_R),
	OMCI_ATTR(12, 3, 4, OMCI_R),
	OMCI_ATTR(11, 7, 4, OMCI_R),
	OMCI_ATTR(10, 11, 2, OMCI_R),
	OMCI_ATTR(9, 13, 1, OMCI_R),
	OMCI_ATTR(8, 14, 2, OMCI_R),
	OMCI_ATTR(7, 16, 1, OMCI_R),
	OMCI_ATTR(6, 17, 1, OMCI_R),
	OMCI_ATTR(5, 18, 2, OMCI_R),
	OMCI_ATTR(4, 20, 2, OMCI_R),
	OMCI_ATTR(3, 22, 2, OMCI_R),
};

static const struct omci_attr_desc omci_zte_65319_attrs[] = {
	OMCI_ATTR(15, 0, 16, OMCI_RW),
	OMCI_ATTR(14, 16, 1, OMCI_R),
	OMCI_ATTR(13, 17, 25, OMCI_R),
	OMCI_ATTR(12, 42, 1, OMCI_RW),
	OMCI_ATTR(11, 43, 25, OMCI_R),
	OMCI_ATTR(10, 68, 2, OMCI_R),
};

static const struct omci_attr_desc omci_zte_65321_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
	OMCI_ATTR(14, 1, 2, OMCI_RW_SC),
	OMCI_ATTR(13, 3, 2, OMCI_RW_SC),
	OMCI_ATTR(12, 5, 2, OMCI_RW_SC),
	OMCI_ATTR(11, 7, 2, OMCI_RW_SC),
	OMCI_ATTR(10, 9, 2, OMCI_RW_SC),
	OMCI_ATTR(9, 11, 4, OMCI_R),
};

static const struct omci_attr_desc omci_zte_65322_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),
	OMCI_ATTR(14, 1, 2, OMCI_RW_SC),
	OMCI_ATTR(13, 3, 2, OMCI_RW_SC),
	OMCI_ATTR(12, 5, 1, OMCI_RW_SC),
	OMCI_ATTR(11, 6, 16, OMCI_RW_SC),
	OMCI_ATTR(10, 22, 6, OMCI_RW_SC),
	OMCI_ATTR(9, 28, 16, OMCI_RW),
	OMCI_ATTR(8, 44, 1, OMCI_RW),
};

static const struct omci_attr_desc omci_zte_65323_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),
	OMCI_ATTR(14, 1, 1, OMCI_R),
	OMCI_ATTR(13, 2, 4, OMCI_R),
	OMCI_ATTR(12, 6, 4, OMCI_R),
	OMCI_ATTR(11, 10, 4, OMCI_R),
	OMCI_ATTR(10, 14, 4, OMCI_R),
	OMCI_ATTR(9, 18, 4, OMCI_R),
	OMCI_ATTR(8, 22, 4, OMCI_R),
	OMCI_ATTR(7, 26, 4, OMCI_R),
	OMCI_ATTR(6, 30, 4, OMCI_R),
	OMCI_ATTR(5, 34, 4, OMCI_R),
	OMCI_ATTR(4, 38, 4, OMCI_R),
	OMCI_ATTR(3, 42, 16, OMCI_R),
	OMCI_ATTR(2, 58, 6, OMCI_R),
	OMCI_ATTR(1, 64, 1, OMCI_R),
};

static const struct omci_attr_desc omci_zte_65324_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),
	OMCI_ATTR(14, 1, 2, OMCI_RW_SC),
	OMCI_ATTR(13, 3, 4, OMCI_R),
	OMCI_ATTR(12, 7, 4, OMCI_R),
	OMCI_ATTR(11, 11, 2, OMCI_R),
	OMCI_ATTR(10, 13, 2, OMCI_R),
	OMCI_ATTR(9, 15, 2, OMCI_R),
	OMCI_ATTR(8, 17, 4, OMCI_R),
	OMCI_ATTR(7, 21, 4, OMCI_R),
	OMCI_ATTR(6, 25, 4, OMCI_R),
	OMCI_ATTR(5, 29, 4, OMCI_R),
	OMCI_ATTR(4, 33, 2, OMCI_R),
};

static const struct omci_attr_desc omci_zte_65325_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),
	OMCI_ATTR(14, 1, 2, OMCI_RW_SC),
	OMCI_ATTR(13, 3, 4, OMCI_R),
	OMCI_ATTR(12, 7, 4, OMCI_R),
	OMCI_ATTR(11, 11, 4, OMCI_R),
	OMCI_ATTR(10, 15, 4, OMCI_R),
	OMCI_ATTR(9, 19, 4, OMCI_R),
	OMCI_ATTR(8, 23, 4, OMCI_R),
};

static const struct omci_attr_desc omci_zte_65326_attrs[] = {
	OMCI_ATTR(15, 0, 24, OMCI_RW),
};

static const struct omci_attr_desc omci_zte_65330_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),
	OMCI_ATTR(14, 1, 2, OMCI_RW),
	OMCI_ATTR(13, 3, 2, OMCI_RW),
	OMCI_ATTR(12, 5, 1, OMCI_RW),
	OMCI_ATTR(11, 6, 2, OMCI_RW),
	OMCI_ATTR(10, 8, 2, OMCI_RW),
	OMCI_ATTR(9, 10, 1, OMCI_RW),
	OMCI_ATTR(8, 11, 2, OMCI_RW),
	OMCI_ATTR(7, 13, 4, OMCI_RW),
	OMCI_ATTR(6, 17, 4, OMCI_RW),
	OMCI_ATTR(5, 21, 4, OMCI_RW),
	OMCI_ATTR(4, 25, 4, OMCI_RW),
};

static const struct omci_attr_desc omci_zte_65335_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),
	OMCI_ATTR(14, 1, 4, OMCI_RW),
	OMCI_ATTR(13, 5, 4, OMCI_RW),
	OMCI_ATTR(12, 9, 4, OMCI_RW),
	OMCI_ATTR(11, 13, 4, OMCI_RW),
	OMCI_ATTR(10, 17, 4, OMCI_RW),
	OMCI_ATTR(9, 21, 4, OMCI_RW),
	OMCI_ATTR(8, 25, 4, OMCI_RW),
	OMCI_ATTR(7, 29, 4, OMCI_RW),
};

static const struct omci_attr_desc omci_zte_65376_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
	OMCI_ATTR(14, 1, 1, OMCI_RW_SC),
	OMCI_ATTR(13, 2, 1, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_zte_65377_attrs[] = {
	OMCI_ATTR(15, 0, 2, OMCI_RW_SC),
	OMCI_ATTR(14, 2, 2, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_zte_65379_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),
};

static const struct omci_attr_desc omci_zte_65408_attrs[] = {
	OMCI_ATTR(15, 0, 2, OMCI_RW),
	OMCI_ATTR(14, 2, 8, OMCI_RW),
	OMCI_ATTR(13, 10, 1, OMCI_R),
	OMCI_ATTR(12, 11, 1, OMCI_R),
	OMCI_ATTR(11, 12, 1, OMCI_R),
	OMCI_ATTR(10, 13, 8, OMCI_RW),
	OMCI_ATTR(9, 21, 4, OMCI_RW),
	OMCI_ATTR(8, 25, 1, OMCI_RW),
	OMCI_ATTR(7, 26, 20, OMCI_RW),
	OMCI_ATTR(6, 46, 14, OMCI_RW),
	OMCI_ATTR(5, 60, 1, OMCI_RW),
	OMCI_ATTR(4, 61, 14, OMCI_RW),
	OMCI_ATTR(3, 75, 8, OMCI_RW),
	OMCI_ATTR(2, 83, 4, OMCI_RW),
	OMCI_ATTR(1, 87, 1, OMCI_RW),
	OMCI_ATTR(0, 88, 1, OMCI_RW),
};

static const struct omci_attr_desc omci_zte_65499_attrs[] = {
	OMCI_ATTR(15, 0, 4, OMCI_RW),
	OMCI_ATTR(14, 4, 4, OMCI_RW),
	OMCI_ATTR(13, 8, 2, OMCI_RW),
	OMCI_ATTR(12, 10, 2, OMCI_RW),
	OMCI_ATTR(11, 12, 2, OMCI_RW),
	OMCI_ATTR(10, 14, 8, OMCI_RW),
	OMCI_ATTR(9, 22, 4, OMCI_RW),
	OMCI_ATTR(8, 26, 8, OMCI_RW),
};

static const struct omci_attr_desc omci_nokia_65281_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),
	OMCI_ATTR(14, 1, 2, OMCI_RW_SC),
	OMCI_ATTR(13, 3, 4, OMCI_R),
	OMCI_ATTR(12, 7, 4, OMCI_R),
	OMCI_ATTR(11, 11, 5, OMCI_R),
	OMCI_ATTR(10, 16, 5, OMCI_R),
	OMCI_ATTR(9, 21, 5, OMCI_R),
	OMCI_ATTR(8, 26, 4, OMCI_R),
	OMCI_ATTR(7, 30, 5, OMCI_R),
	OMCI_ATTR(6, 35, 4, OMCI_R),
	OMCI_ATTR(5, 39, 8, OMCI_R),
	OMCI_ATTR(4, 47, 8, OMCI_R),
};

static const struct omci_attr_desc omci_nokia_65282_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),
	OMCI_ATTR(14, 1, 2, OMCI_RW_SC),
	OMCI_ATTR(13, 3, 4, OMCI_R),
	OMCI_ATTR(12, 7, 4, OMCI_R),
	OMCI_ATTR(11, 11, 4, OMCI_R),
	OMCI_ATTR(10, 15, 4, OMCI_R),
	OMCI_ATTR(9, 19, 4, OMCI_R),
	OMCI_ATTR(8, 23, 4, OMCI_R),
	OMCI_ATTR(7, 27, 4, OMCI_R),
	OMCI_ATTR(6, 31, 4, OMCI_R),
	OMCI_ATTR(5, 35, 4, OMCI_R),
	OMCI_ATTR(4, 39, 8, OMCI_R),
	OMCI_ATTR(3, 47, 8, OMCI_R),
	OMCI_ATTR(2, 55, 8, OMCI_R),
	OMCI_ATTR(1, 63, 8, OMCI_R),
};

static const struct omci_attr_desc omci_nokia_65283_attrs[] = {
	OMCI_ATTR(15, 0, 4, OMCI_RW_SC),
	OMCI_ATTR(14, 4, 4, OMCI_RW_SC),
	OMCI_ATTR(13, 8, 4, OMCI_RW_SC),
	OMCI_ATTR(12, 12, 4, OMCI_RW_SC),
	OMCI_ATTR(11, 16, 4, OMCI_RW_SC),
	OMCI_ATTR(10, 20, 4, OMCI_RW_SC),
	OMCI_ATTR(9, 24, 4, OMCI_RW_SC),
	OMCI_ATTR(8, 28, 4, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_nokia_65285_attrs[] = {
	OMCI_ATTR(15, 0, 2, OMCI_RW_SC),
	OMCI_ATTR(14, 2, 1, OMCI_RW_SC),
	OMCI_ATTR(13, 3, 1, OMCI_RW_SC),
	OMCI_ATTR(12, 4, 2, OMCI_RW_SC),
	OMCI_ATTR(11, 6, 2, OMCI_R),
	OMCI_ATTR(10, 8, 1, OMCI_RW_SC),
	OMCI_ATTR(9, 9, 6, OMCI_R),
	OMCI_ATTR(8, 15, 4, OMCI_R),
	OMCI_ATTR(7, 19, 4, OMCI_R),
	OMCI_ATTR(6, 23, 2, OMCI_R),
	OMCI_ATTR(5, 25, 1, OMCI_R),
};

static const struct omci_attr_desc omci_nokia_65286_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),
	OMCI_ATTR(14, 1, 2, OMCI_RW_SC),
	OMCI_ATTR(13, 3, 4, OMCI_R),
	OMCI_ATTR(12, 7, 4, OMCI_R),
	OMCI_ATTR(11, 11, 4, OMCI_R),
	OMCI_ATTR(10, 15, 4, OMCI_R),
};

static const struct omci_attr_desc omci_nokia_65287_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
	OMCI_ATTR(14, 1, 2, OMCI_RW_SC),
	OMCI_ATTR(13, 3, 2, OMCI_RW_SC),
	OMCI_ATTR(12, 5, 1, OMCI_RW_SC),
	OMCI_ATTR(11, 6, 1, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_nokia_65288_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
	OMCI_ATTR(14, 1, 1, OMCI_RW_SC),
	OMCI_ATTR(13, 2, 4, OMCI_RW_SC),
	OMCI_ATTR(12, 6, 4, OMCI_RW_SC),
	OMCI_ATTR(11, 10, 4, OMCI_RW_SC),
	OMCI_ATTR(10, 14, 1, OMCI_RW_SC),
	OMCI_ATTR(9, 15, 2, OMCI_RW_SC),
	OMCI_ATTR(8, 17, 16, OMCI_RW),
	OMCI_ATTR(7, 33, 4, OMCI_RW_SC),
	OMCI_ATTR(6, 37, 2, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_nokia_65289_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R_SC),
	OMCI_ATTR(14, 1, 4, OMCI_RW_SC),
	OMCI_ATTR(13, 5, 4, OMCI_RW_SC),
	OMCI_ATTR(12, 9, 2, OMCI_RW_SC),
	OMCI_ATTR(11, 11, 1, OMCI_RW_SC),
	OMCI_ATTR(10, 12, 1, OMCI_RW_SC),
	OMCI_ATTR(9, 13, 1, OMCI_RW_SC),
	OMCI_ATTR(8, 14, 2, OMCI_RW_SC),
	OMCI_ATTR(7, 16, 1, OMCI_RW_SC),
	OMCI_ATTR(6, 17, 2, OMCI_RW_SC),
	OMCI_ATTR(5, 19, 25, OMCI_RW_SC),
	OMCI_ATTR(4, 44, 18, OMCI_RW_SC),
	OMCI_ATTR(3, 62, 2, OMCI_RW_SC),
	OMCI_ATTR(2, 64, 25, OMCI_RW_SC),
	OMCI_ATTR(1, 89, 20, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_nokia_65290_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R_SC),
	OMCI_ATTR(14, 1, 1, OMCI_RW_SC),
	OMCI_ATTR(13, 2, 4, OMCI_RW),
	OMCI_ATTR(12, 6, 4, OMCI_RW),
	OMCI_ATTR(11, 10, 4, OMCI_RW),
	OMCI_ATTR(10, 14, 4, OMCI_RW),
	OMCI_ATTR(9, 18, 4, OMCI_RW),
	OMCI_ATTR(8, 22, 4, OMCI_RW),
	OMCI_ATTR(7, 26, 4, OMCI_RW),
	OMCI_ATTR(6, 30, 4, OMCI_RW),
	OMCI_ATTR(5, 34, 6, OMCI_RW),
	OMCI_ATTR(4, 40, 6, OMCI_RW),
	OMCI_ATTR(3, 46, 6, OMCI_RW),
	OMCI_ATTR(2, 52, 6, OMCI_RW),
};

static const struct omci_attr_desc omci_nokia_65291_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
	OMCI_ATTR(14, 1, 4, OMCI_RW_SC),
	OMCI_ATTR(13, 5, 4, OMCI_RW_SC),
	OMCI_ATTR(12, 9, 2, OMCI_RW_SC),
	OMCI_ATTR(11, 11, 1, OMCI_RW_SC),
	OMCI_ATTR(10, 12, 1, OMCI_RW_SC),
	OMCI_ATTR(9, 13, 2, OMCI_RW_SC),
	OMCI_ATTR(8, 15, 1, OMCI_RW_SC),
	OMCI_ATTR(7, 16, 4, OMCI_RW_SC),
	OMCI_ATTR(6, 20, 4, OMCI_RW_SC),
	OMCI_ATTR(5, 24, 4, OMCI_RW_SC),
	OMCI_ATTR(4, 28, 1, OMCI_RW_SC),
	OMCI_ATTR(3, 29, 25, OMCI_RW),
	OMCI_ATTR(2, 54, 25, OMCI_RW),
	OMCI_ATTR(1, 79, 1, OMCI_RW_SC),
	OMCI_ATTR(0, 80, 1, OMCI_RW_SC),
};

static const struct omci_attr_desc omci_nokia_65292_attrs[] = {
	OMCI_ATTR(15, 0, 2, OMCI_RW_SC),
	OMCI_ATTR(14, 2, 25, OMCI_RW),
	OMCI_ATTR(13, 27, 1, OMCI_RW_SC),
	OMCI_ATTR(12, 28, 2, OMCI_RW),
	OMCI_ATTR(11, 30, 1, OMCI_RW),
	OMCI_ATTR(10, 31, 2, OMCI_RW),
	OMCI_ATTR(9, 33, 25, OMCI_R),
	OMCI_ATTR(8, 58, 25, OMCI_R),
	OMCI_ATTR(7, 83, 25, OMCI_R),
	OMCI_ATTR(6, 108, 9, OMCI_R),
};

static const struct omci_attr_desc omci_nokia_65293_attrs[] = {
	OMCI_ATTR(15, 0, 25, OMCI_RW_SC),
	OMCI_ATTR(14, 25, 25, OMCI_R),
	OMCI_ATTR(13, 50, 25, OMCI_R),
	OMCI_ATTR(12, 75, 4, OMCI_RW_SC),
	OMCI_ATTR(11, 79, 16, OMCI_RW),
	OMCI_ATTR(10, 95, 2, OMCI_RW),
	OMCI_ATTR(9, 97, 4, OMCI_RW),
	OMCI_ATTR(8, 101, 1, OMCI_RW),
	OMCI_ATTR(7, 102, 2, OMCI_RW_SC),
	OMCI_ATTR(6, 104, 4, OMCI_RW),
	OMCI_ATTR(5, 108, 4, OMCI_R),
	OMCI_ATTR(4, 112, 4, OMCI_R),
	OMCI_ATTR(3, 116, 25, OMCI_RW),
	OMCI_ATTR(2, 141, 25, OMCI_RW),
	OMCI_ATTR(1, 166, 25, OMCI_R),
	OMCI_ATTR(0, 191, 25, OMCI_R),
};

static const struct omci_attr_desc omci_nokia_65298_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),
	OMCI_ATTR(14, 1, 2, OMCI_RW),
	OMCI_ATTR(13, 3, 2, OMCI_R),
};

static const struct omci_attr_desc omci_nokia_65299_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),
	OMCI_ATTR(14, 1, 2, OMCI_RW_SC),
	OMCI_ATTR(13, 3, 2, OMCI_R),
};

static const struct omci_attr_desc omci_nokia_65300_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),
	OMCI_ATTR(14, 1, 2, OMCI_RW_SC),
	OMCI_ATTR(13, 3, 4, OMCI_R),
	OMCI_ATTR(12, 7, 5, OMCI_R),
};

static const struct omci_attr_desc omci_nokia_65301_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW_SC),
	OMCI_ATTR(14, 1, 4, OMCI_RW),
	OMCI_ATTR(13, 5, 4, OMCI_RW),
	OMCI_ATTR(12, 9, 4, OMCI_RW),
	OMCI_ATTR(11, 13, 4, OMCI_RW),
	OMCI_ATTR(10, 17, 4, OMCI_RW),
	OMCI_ATTR(9, 21, 4, OMCI_RW),
	OMCI_ATTR(8, 25, 4, OMCI_RW),
	OMCI_ATTR(7, 29, 4, OMCI_RW),
	OMCI_ATTR(6, 33, 6, OMCI_RW),
	OMCI_ATTR(5, 39, 6, OMCI_RW),
	OMCI_ATTR(4, 45, 6, OMCI_RW),
	OMCI_ATTR(3, 51, 6, OMCI_RW),
};

static const struct omci_attr_desc omci_nokia_65302_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),
};

static const struct omci_attr_desc omci_nokia_65303_attrs[] = {
	OMCI_ATTR(15, 0, 2, OMCI_RW),
};

static const struct omci_attr_desc omci_nokia_65304_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),
	OMCI_ATTR(14, 1, 1, OMCI_RW),
	OMCI_ATTR(13, 2, 4, OMCI_RW),
	OMCI_ATTR(12, 6, 4, OMCI_RW),
	OMCI_ATTR(11, 10, 4, OMCI_RW),
	OMCI_ATTR(10, 14, 1, OMCI_RW),
	OMCI_ATTR(9, 15, 2, OMCI_RW),
	OMCI_ATTR(8, 17, 16, OMCI_RW),
	OMCI_ATTR(7, 33, 4, OMCI_RW),
	OMCI_ATTR(6, 37, 2, OMCI_RW),
};

static const struct omci_attr_desc omci_nokia_65307_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),
	OMCI_ATTR(14, 1, 1, OMCI_R),
	OMCI_ATTR(13, 2, 1, OMCI_R),
	OMCI_ATTR(12, 3, 6, OMCI_R),
	OMCI_ATTR(11, 9, 1, OMCI_RW),
	OMCI_ATTR(10, 10, 1, OMCI_RW),
	OMCI_ATTR(9, 11, 1, OMCI_RW),
	OMCI_ATTR(8, 12, 1, OMCI_R),
};

static const struct omci_attr_desc omci_nokia_65308_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),
	OMCI_ATTR(14, 1, 2, OMCI_RW_SC),
	OMCI_ATTR(13, 3, 4, OMCI_R),
	OMCI_ATTR(12, 7, 4, OMCI_R),
	OMCI_ATTR(11, 11, 4, OMCI_R),
	OMCI_ATTR(10, 15, 4, OMCI_R),
	OMCI_ATTR(9, 19, 4, OMCI_R),
	OMCI_ATTR(8, 23, 4, OMCI_R),
	OMCI_ATTR(7, 27, 4, OMCI_R),
	OMCI_ATTR(6, 31, 4, OMCI_R),
	OMCI_ATTR(5, 35, 4, OMCI_R),
	OMCI_ATTR(4, 39, 4, OMCI_R),
	OMCI_ATTR(3, 43, 4, OMCI_R),
	OMCI_ATTR(2, 47, 4, OMCI_R),
};

static const struct omci_attr_desc omci_nokia_65309_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),
	OMCI_ATTR(14, 1, 2, OMCI_RW_SC),
	OMCI_ATTR(13, 3, 4, OMCI_R),
	OMCI_ATTR(12, 7, 4, OMCI_R),
	OMCI_ATTR(11, 11, 4, OMCI_R),
	OMCI_ATTR(10, 15, 4, OMCI_R),
	OMCI_ATTR(9, 19, 4, OMCI_R),
	OMCI_ATTR(8, 23, 4, OMCI_R),
	OMCI_ATTR(7, 27, 4, OMCI_R),
	OMCI_ATTR(6, 31, 4, OMCI_R),
};

static const struct omci_attr_desc omci_nokia_65311_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),
	OMCI_ATTR(14, 1, 25, OMCI_RW),
	OMCI_ATTR(13, 26, 25, OMCI_RW),
	OMCI_ATTR(12, 51, 2, OMCI_RW),
	OMCI_ATTR(11, 53, 6, OMCI_RW),
	OMCI_ATTR(10, 59, 1, OMCI_RW),
	OMCI_ATTR(9, 60, 1, OMCI_RW),
	OMCI_ATTR(8, 61, 2, OMCI_RW),
	OMCI_ATTR(7, 63, 1, OMCI_R),
	OMCI_ATTR(6, 64, 1, OMCI_R),
	OMCI_ATTR(5, 65, 2, OMCI_R),
	OMCI_ATTR(4, 67, 4, OMCI_R),
	OMCI_ATTR(3, 71, 8, OMCI_R),
};

static const struct omci_attr_desc omci_nokia_65312_attrs[] = {
	OMCI_ATTR(15, 0, 2, OMCI_RW),
	OMCI_ATTR(14, 2, 2, OMCI_RW),
	OMCI_ATTR(13, 4, 2, OMCI_RW),
	OMCI_ATTR(12, 6, 2, OMCI_RW),
	OMCI_ATTR(11, 8, 2, OMCI_RW),
	OMCI_ATTR(10, 10, 2, OMCI_RW),
	OMCI_ATTR(9, 12, 2, OMCI_RW),
	OMCI_ATTR(8, 14, 2, OMCI_RW),
	OMCI_ATTR(7, 16, 2, OMCI_RW),
	OMCI_ATTR(6, 18, 2, OMCI_RW),
	OMCI_ATTR(5, 20, 2, OMCI_RW),
	OMCI_ATTR(4, 22, 2, OMCI_RW),
	OMCI_ATTR(3, 24, 1, OMCI_RW),
	OMCI_ATTR(2, 25, 1, OMCI_RW),
	OMCI_ATTR(1, 26, 1, OMCI_RW),
	OMCI_ATTR(0, 27, 1, OMCI_RW),
};

static const struct omci_attr_desc omci_nokia_65313_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),
	OMCI_ATTR(14, 1, 2, OMCI_RW_SC),
	OMCI_ATTR(13, 3, 4, OMCI_R),
	OMCI_ATTR(12, 7, 4, OMCI_R),
	OMCI_ATTR(11, 11, 8, OMCI_R),
	OMCI_ATTR(10, 19, 8, OMCI_R),
	OMCI_ATTR(9, 27, 8, OMCI_R),
	OMCI_ATTR(8, 35, 8, OMCI_R),
	OMCI_ATTR(7, 43, 8, OMCI_R),
	OMCI_ATTR(6, 51, 8, OMCI_R),
	OMCI_ATTR(5, 59, 8, OMCI_R),
	OMCI_ATTR(4, 67, 8, OMCI_R),
	OMCI_ATTR(3, 75, 8, OMCI_R),
	OMCI_ATTR(2, 83, 8, OMCI_R),
	OMCI_ATTR(1, 91, 8, OMCI_R),
	OMCI_ATTR(0, 99, 8, OMCI_R),
};

static const struct omci_attr_desc omci_nokia_65318_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),
};

static const struct omci_attr_desc omci_nokia_65326_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),
	OMCI_ATTR(14, 1, 2, OMCI_RW),
};

static const struct omci_attr_desc omci_nokia_65333_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),
	OMCI_ATTR(14, 1, 2, OMCI_RW_SC),
	OMCI_ATTR(13, 3, 4, OMCI_R),
	OMCI_ATTR(12, 7, 4, OMCI_R),
};

static const struct omci_attr_desc omci_nokia_65334_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_R),
	OMCI_ATTR(14, 1, 2, OMCI_RW_SC),
	OMCI_ATTR(13, 3, 4, OMCI_R),
};

static const struct omci_attr_desc omci_nokia_65335_attrs[] = {
	OMCI_ATTR(15, 0, 1, OMCI_RW),
	OMCI_ATTR(14, 1, 14, OMCI_RW),
	OMCI_ATTR(13, 15, 14, OMCI_RW),
};

#define STANDARD_ACTIONS (OMCI_ME_ACTION_GET | OMCI_ME_ACTION_SET)
#define OLT_CREATED_ACTIONS (OMCI_ME_ACTION_CREATE | OMCI_ME_ACTION_DELETE | \
			     OMCI_ME_ACTION_GET | OMCI_ME_ACTION_SET)
#define PM_ACTIONS (OLT_CREATED_ACTIONS | OMCI_ME_ACTION_GET_CURRENT_DATA)
#define STANDARD_DESC(_class, _name, _actions, _flags, _mask, _upload, \
		      _len, _category, _support, _attrs) \
	{ .class_id = (_class), .name = (_name), \
	  .profile_mask = OMCI_PROFILE_STANDARD_MASK, .actions = (_actions), \
	  .flags = (_flags), .valid_attr_mask = (_mask), \
	  .mib_upload_mask = (_upload), .data_len = (_len), \
	  .category = (_category), .support = (_support), \
	  .attrs = (_attrs), .num_attrs = OMCI_ARRAY_SIZE(_attrs) }
#define VENDOR_DESC(_class, _name, _profile, _actions, _flags, _mask, \
		    _upload, _len, _category, _support, _attrs) \
	{ .class_id = (_class), .name = (_name), \
	  .profile_mask = OMCI_PROFILE_BIT(_profile), .actions = (_actions), \
	  .flags = (_flags) | OMCI_ME_F_VENDOR, .valid_attr_mask = (_mask), \
	  .mib_upload_mask = (_upload), .data_len = (_len), \
	  .category = (_category), .support = (_support), \
	  .attrs = (_attrs), .num_attrs = OMCI_ARRAY_SIZE(_attrs) }
#define VENDOR_MASK_DESC(_class, _name, _pmask, _actions, _flags, _mask, \
			 _upload, _len, _category, _support, _attrs) \
	{ .class_id = (_class), .name = (_name), \
	  .profile_mask = (_pmask), .actions = (_actions), \
	  .flags = (_flags) | OMCI_ME_F_VENDOR, .valid_attr_mask = (_mask), \
	  .mib_upload_mask = (_upload), .data_len = (_len), \
	  .category = (_category), .support = (_support), \
	  .attrs = (_attrs), .num_attrs = OMCI_ARRAY_SIZE(_attrs) }

/* A vendor ME of which only the attribute sizes and access are known */
#define LAYOUT_DESC(_class, _name, _profile, _actions, _flags, _mask, \
		    _upload, _len, _attrs) \
	VENDOR_DESC(_class, _name, _profile, _actions, _flags, _mask, \
		    _upload, _len, OMCI_CLASS_CATEGORY_VENDOR, \
		    OMCI_CLASS_SUPPORT_SHADOW, _attrs)

/* VSOL keeps its managed entities out of the MIB upload. */
#define VSOL_DESC(_class, _name, _actions, _flags, _mask, _len, _attrs) \
	VENDOR_DESC(_class, _name, OMCI_OLT_PROFILE_GENERIC, _actions, \
		    (_flags) | OMCI_ME_F_NO_MIB_UPLOAD, _mask, 0, _len, \
		    OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW, \
		    _attrs)

/* China Unicom runs OLTs of several vendors. */
#define OMCI_PROFILE_CUC_MASK (OMCI_PROFILE_BIT(OMCI_OLT_PROFILE_GENERIC) | \
			       OMCI_PROFILE_BIT(OMCI_OLT_PROFILE_HUAWEI) | \
			       OMCI_PROFILE_BIT(OMCI_OLT_PROFILE_FIBERHOME) | \
			       OMCI_PROFILE_BIT(OMCI_OLT_PROFILE_ZTE))

#define OMCI_ONU_MANUFACTURING_DATA_ATTR_MASK \
	(OMCI_BIT(14) | OMCI_BIT(12) | OMCI_BIT(10) | OMCI_BIT(9))

static const struct omci_me_desc omci_me_descs[] = {
	STANDARD_DESC(OMCI_CLASS_ONU_DATA, "ONU data", STANDARD_ACTIONS,
		      OMCI_ME_F_ONU_CREATED, OMCI_BIT(15), OMCI_BIT(15), 1,
		      OMCI_CLASS_CATEGORY_EQUIPMENT, OMCI_CLASS_SUPPORT_NATIVE,
		      omci_onu_data_attrs),
	STANDARD_DESC(OMCI_CLASS_MAC_BRIDGE_SERVICE_PROFILE,
		      "MAC bridge service profile", OLT_CREATED_ACTIONS, 0,
		      OMCI_GENMASK(15, 6), OMCI_GENMASK(15, 6), 17,
		      OMCI_CLASS_CATEGORY_LAYER2, OMCI_CLASS_SUPPORT_PARSED,
		      omci_bridge_service_profile_attrs),
	STANDARD_DESC(OMCI_CLASS_GAL_ETHERNET_PROFILE, "GAL Ethernet profile",
		      OLT_CREATED_ACTIONS, 0, OMCI_BIT(15), OMCI_BIT(15), 2,
		      OMCI_CLASS_CATEGORY_ANI, OMCI_CLASS_SUPPORT_SHADOW,
		      omci_gal_ethernet_profile_attrs),
	STANDARD_DESC(OMCI_CLASS_SOFTWARE_IMAGE, "Software image",
		      OMCI_ME_ACTION_GET | OMCI_ME_ACTION_SW_DOWNLOAD,
		      OMCI_ME_F_ONU_CREATED,
		      OMCI_GENMASK(15, 12), OMCI_GENMASK(15, 12), 17,
		      OMCI_CLASS_CATEGORY_EQUIPMENT, OMCI_CLASS_SUPPORT_NATIVE,
		      omci_software_image_attrs),
	STANDARD_DESC(OMCI_CLASS_CARDHOLDER, "Cardholder", STANDARD_ACTIONS,
		      OMCI_ME_F_ONU_CREATED,
		      OMCI_GENMASK(15, 10) | OMCI_GENMASK(8, 7),
		      OMCI_GENMASK(15, 10), 47, OMCI_CLASS_CATEGORY_EQUIPMENT,
		      OMCI_CLASS_SUPPORT_NATIVE, omci_cardholder_attrs),
	STANDARD_DESC(OMCI_CLASS_CIRCUIT_PACK, "Circuit pack", STANDARD_ACTIONS,
		      OMCI_ME_F_ONU_CREATED, OMCI_GENMASK(15, 2), OMCI_GENMASK(15, 2),
		      59, OMCI_CLASS_CATEGORY_EQUIPMENT,
		      OMCI_CLASS_SUPPORT_NATIVE, omci_circuit_pack_attrs),
	STANDARD_DESC(OMCI_CLASS_PPTP_ETHERNET_UNI,
		      "Physical path termination point Ethernet UNI",
		      STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED | OMCI_ME_F_DATAPATH,
		      OMCI_GENMASK(15, 1), OMCI_GENMASK(15, 1), 17,
		      OMCI_CLASS_CATEGORY_UNI, OMCI_CLASS_SUPPORT_PROVISIONED,
		      omci_pptp_ethernet_uni_attrs),
	STANDARD_DESC(OMCI_CLASS_MAC_BRIDGE_PORT_CONFIG_DATA,
		      "MAC bridge port configuration data", OLT_CREATED_ACTIONS,
		      OMCI_ME_F_DATAPATH, OMCI_GENMASK(15, 3), OMCI_GENMASK(15, 3), 24,
		      OMCI_CLASS_CATEGORY_LAYER2, OMCI_CLASS_SUPPORT_PROVISIONED,
		      omci_bridge_port_attrs),
	STANDARD_DESC(OMCI_CLASS_VLAN_TAGGING_OPERATION,
		      "VLAN tagging operation configuration data",
		      OLT_CREATED_ACTIONS, OMCI_ME_F_DATAPATH,
		      OMCI_GENMASK(15, 11), OMCI_GENMASK(15, 11), 7,
		      OMCI_CLASS_CATEGORY_LAYER2, OMCI_CLASS_SUPPORT_PROVISIONED,
		      omci_vlan_operation_attrs),
	STANDARD_DESC(OMCI_CLASS_VLAN_TAGGING_FILTER_DATA,
		      "VLAN tagging filter data", OLT_CREATED_ACTIONS,
		      OMCI_ME_F_DATAPATH, OMCI_GENMASK(15, 13), OMCI_GENMASK(15, 13), 26,
		      OMCI_CLASS_CATEGORY_LAYER2, OMCI_CLASS_SUPPORT_PROVISIONED,
		      omci_vlan_filter_attrs),
	STANDARD_DESC(OMCI_CLASS_8021P_MAPPER,
		      "802.1p mapper service profile", OLT_CREATED_ACTIONS,
		      OMCI_ME_F_DATAPATH, OMCI_GENMASK(15, 3), OMCI_GENMASK(15, 3), 45,
		      OMCI_CLASS_CATEGORY_LAYER2, OMCI_CLASS_SUPPORT_PROVISIONED,
		      omci_8021p_mapper_attrs),
	STANDARD_DESC(OMCI_CLASS_EXTENDED_VLAN,
		      "Extended VLAN tagging operation configuration data",
		      OLT_CREATED_ACTIONS | OMCI_ME_ACTION_SET_TABLE,
		      /* Bit 10, the rule table, is not part of an MIB upload. */
		      OMCI_ME_F_DATAPATH, OMCI_GENMASK(15, 8),
		      OMCI_GENMASK(15, 8) & ~OMCI_BIT(10), 50,
		      OMCI_CLASS_CATEGORY_LAYER2, OMCI_CLASS_SUPPORT_PROVISIONED,
		      omci_extended_vlan_attrs),
	STANDARD_DESC(OMCI_CLASS_TCONT, "T-CONT", STANDARD_ACTIONS,
		      OMCI_ME_F_ONU_CREATED | OMCI_ME_F_DATAPATH,
		      OMCI_GENMASK(15, 13), OMCI_GENMASK(15, 13), 4,
		      OMCI_CLASS_CATEGORY_ANI, OMCI_CLASS_SUPPORT_NATIVE,
		      omci_tcont_attrs),
	STANDARD_DESC(OMCI_CLASS_ANI_G, "ANI-G",
		      STANDARD_ACTIONS | OMCI_ME_ACTION_TEST,
		      OMCI_ME_F_ONU_CREATED, OMCI_GENMASK(15, 0), OMCI_GENMASK(15, 0), 21,
		      OMCI_CLASS_CATEGORY_ANI, OMCI_CLASS_SUPPORT_NATIVE,
		      omci_ani_g_attrs),
	STANDARD_DESC(OMCI_CLASS_UNI_G, "UNI-G", STANDARD_ACTIONS,
		      OMCI_ME_F_ONU_CREATED, OMCI_GENMASK(15, 12), OMCI_GENMASK(15, 12),
		      6, OMCI_CLASS_CATEGORY_UNI, OMCI_CLASS_SUPPORT_NATIVE,
		      omci_uni_g_attrs),
	STANDARD_DESC(OMCI_CLASS_GEM_IWTP,
		      "GEM interworking termination point", OLT_CREATED_ACTIONS,
		      OMCI_ME_F_DATAPATH, OMCI_GENMASK(15, 8), OMCI_GENMASK(15, 8), 12,
		      OMCI_CLASS_CATEGORY_ANI, OMCI_CLASS_SUPPORT_PROVISIONED,
		      omci_gem_iwtp_attrs),
	STANDARD_DESC(OMCI_CLASS_GEM_PORT_CTP, "GEM port network CTP",
		      OLT_CREATED_ACTIONS, OMCI_ME_F_DATAPATH,
		      OMCI_GENMASK(15, 6), OMCI_GENMASK(15, 6), 16,
		      OMCI_CLASS_CATEGORY_ANI, OMCI_CLASS_SUPPORT_PROVISIONED,
		      omci_gem_port_ctp_attrs),
	STANDARD_DESC(OMCI_CLASS_TRAFFIC_DESCRIPTOR, "Traffic descriptor",
		      OLT_CREATED_ACTIONS, OMCI_ME_F_DATAPATH,
		      OMCI_GENMASK(15, 8), OMCI_GENMASK(15, 8), 20,
		      OMCI_CLASS_CATEGORY_ANI, OMCI_CLASS_SUPPORT_PROVISIONED,
		      omci_traffic_descriptor_attrs),
	STANDARD_DESC(OMCI_CLASS_FEC_PM,
		      "FEC performance monitoring history data",
		      OLT_CREATED_ACTIONS | OMCI_ME_ACTION_GET_CURRENT_DATA, 0,
		      OMCI_GENMASK(15, 9), OMCI_BIT(14), 21,
		      OMCI_CLASS_CATEGORY_ANI, OMCI_CLASS_SUPPORT_PROVISIONED,
		      omci_fec_pm_attrs),
	STANDARD_DESC(OMCI_CLASS_OMCI, "OMCI",
		      OMCI_ME_ACTION_GET | OMCI_ME_ACTION_GET_NEXT,
		      OMCI_ME_F_ONU_CREATED | OMCI_ME_F_NO_MIB_UPLOAD,
		      OMCI_GENMASK(15, 14), 0, 8,
		      OMCI_CLASS_CATEGORY_MANAGEMENT, OMCI_CLASS_SUPPORT_NATIVE,
		      omci_omci_attrs),
	STANDARD_DESC(OMCI_CLASS_MANAGED_ENTITY, "Managed entity",
		      OMCI_ME_ACTION_GET | OMCI_ME_ACTION_GET_NEXT,
		      OMCI_ME_F_ONU_CREATED | OMCI_ME_F_NO_MIB_UPLOAD,
		      OMCI_GENMASK(15, 8), 0, 47,
		      OMCI_CLASS_CATEGORY_MANAGEMENT, OMCI_CLASS_SUPPORT_NATIVE,
		      omci_managed_entity_attrs),
	STANDARD_DESC(OMCI_CLASS_ATTRIBUTE, "Attribute",
		      OMCI_ME_ACTION_GET | OMCI_ME_ACTION_GET_NEXT,
		      OMCI_ME_F_ONU_CREATED | OMCI_ME_F_NO_MIB_UPLOAD,
		      OMCI_GENMASK(15, 7), 0, 46,
		      OMCI_CLASS_CATEGORY_MANAGEMENT, OMCI_CLASS_SUPPORT_NATIVE,
		      omci_attribute_attrs),
	STANDARD_DESC(OMCI_CLASS_VEIP, "Virtual Ethernet interface point",
		      STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED | OMCI_ME_F_DATAPATH,
		      OMCI_GENMASK(15, 11), OMCI_GENMASK(15, 11), 31,
		      OMCI_CLASS_CATEGORY_UNI, OMCI_CLASS_SUPPORT_PROVISIONED,
		      omci_veip_attrs),

	STANDARD_DESC(OMCI_CLASS_ETHERNET_PM, "Ethernet performance monitoring history data",
		      PM_ACTIONS, 0,
		      OMCI_GENMASK(15, 0), OMCI_GENMASK(15, 0), 59,
		      OMCI_CLASS_CATEGORY_PERFORMANCE, OMCI_CLASS_SUPPORT_PARSED,
		      omci_ethernet_pm_attrs),
	STANDARD_DESC(OMCI_CLASS_MAC_BRIDGE_PORT_FILTER_TABLE, "MAC bridge port filter table data",
		      STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		      OMCI_GENMASK(15, 15), 0x0000, 8,
		      OMCI_CLASS_CATEGORY_LAYER2, OMCI_CLASS_SUPPORT_PARSED,
		      omci_mac_bridge_port_filter_table_attrs),
	STANDARD_DESC(OMCI_CLASS_MAC_BRIDGE_PORT_BRIDGE_TABLE, "MAC bridge port bridge table data",
		      STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		      OMCI_GENMASK(15, 15), 0x0000, 8,
		      OMCI_CLASS_CATEGORY_LAYER2, OMCI_CLASS_SUPPORT_PARSED,
		      omci_mac_bridge_port_bridge_table_attrs),
	STANDARD_DESC(OMCI_CLASS_MAC_BRIDGE_PM, "MAC bridge performance monitoring history data",
		      PM_ACTIONS, 0,
		      OMCI_GENMASK(15, 13), OMCI_GENMASK(15, 13), 7,
		      OMCI_CLASS_CATEGORY_PERFORMANCE, OMCI_CLASS_SUPPORT_PARSED,
		      omci_mac_bridge_pm_attrs),
	STANDARD_DESC(OMCI_CLASS_MAC_BRIDGE_PORT_PM, "MAC bridge port performance monitoring history data",
		      PM_ACTIONS, 0,
		      OMCI_GENMASK(15, 9), OMCI_GENMASK(15, 9), 23,
		      OMCI_CLASS_CATEGORY_PERFORMANCE, OMCI_CLASS_SUPPORT_PARSED,
		      omci_mac_bridge_port_pm_attrs),
	STANDARD_DESC(OMCI_CLASS_PPTP_POTS_UNI, "Physical path termination point POTS UNI",
		      STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		      OMCI_GENMASK(15, 3), OMCI_GENMASK(15, 3), 15,
		      OMCI_CLASS_CATEGORY_VOICE, OMCI_CLASS_SUPPORT_PARSED,
		      omci_pptp_pots_uni_attrs),
	STANDARD_DESC(OMCI_CLASS_VOICE_SERVICE_PROFILE, "Voice service profile",
		      OLT_CREATED_ACTIONS, 0,
		      OMCI_GENMASK(15, 2), 0xff84, 57,
		      OMCI_CLASS_CATEGORY_VOICE, OMCI_CLASS_SUPPORT_PARSED,
		      omci_voice_service_profile_attrs),
	STANDARD_DESC(OMCI_CLASS_MAC_BRIDGE_PORT_FILTER_PREASSIGN, "MAC bridge port filter preassign table",
		      STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		      OMCI_GENMASK(15, 6), OMCI_GENMASK(15, 6), 10,
		      OMCI_CLASS_CATEGORY_LAYER2, OMCI_CLASS_SUPPORT_PARSED,
		      omci_mac_bridge_port_filter_preassign_attrs),
	STANDARD_DESC(OMCI_CLASS_ETHERNET_PM_2, "Ethernet performance monitoring history data 2",
		      PM_ACTIONS, 0,
		      OMCI_GENMASK(15, 13), OMCI_GENMASK(15, 13), 7,
		      OMCI_CLASS_CATEGORY_PERFORMANCE, OMCI_CLASS_SUPPORT_PARSED,
		      omci_ethernet_pm_2_attrs),
	STANDARD_DESC(OMCI_CLASS_ONU_POWER_SHEDDING, "ONU power shedding",
		      STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		      OMCI_GENMASK(15, 5), OMCI_GENMASK(15, 5), 22,
		      OMCI_CLASS_CATEGORY_EQUIPMENT, OMCI_CLASS_SUPPORT_PARSED,
		      omci_onu_power_shedding_attrs),
	STANDARD_DESC(OMCI_CLASS_IP_HOST_CONFIG_DATA, "IP host config data",
		      STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		      OMCI_GENMASK(15, 0), OMCI_GENMASK(15, 0), 124,
		      OMCI_CLASS_CATEGORY_LAYER3, OMCI_CLASS_SUPPORT_PARSED,
		      omci_ip_host_config_data_attrs),
	STANDARD_DESC(OMCI_CLASS_TCP_UDP_CONFIG_DATA, "TCP/UDP config data",
		      OLT_CREATED_ACTIONS, 0,
		      OMCI_GENMASK(15, 12), OMCI_GENMASK(15, 12), 6,
		      OMCI_CLASS_CATEGORY_LAYER3, OMCI_CLASS_SUPPORT_PARSED,
		      omci_tcp_udp_config_data_attrs),
	STANDARD_DESC(OMCI_CLASS_NETWORK_ADDRESS, "Network address",
		      OLT_CREATED_ACTIONS, 0,
		      OMCI_GENMASK(15, 14), OMCI_GENMASK(15, 14), 4,
		      OMCI_CLASS_CATEGORY_MANAGEMENT, OMCI_CLASS_SUPPORT_PARSED,
		      omci_network_address_attrs),
	STANDARD_DESC(OMCI_CLASS_VOIP_CONFIG_DATA, "VoIP config data",
		      STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		      OMCI_GENMASK(15, 8), OMCI_GENMASK(15, 8), 36,
		      OMCI_CLASS_CATEGORY_VOICE, OMCI_CLASS_SUPPORT_PARSED,
		      omci_voip_config_data_attrs),
	STANDARD_DESC(OMCI_CLASS_VOIP_VOICE_CTP, "VoIP voice CTP",
		      OLT_CREATED_ACTIONS, 0,
		      OMCI_GENMASK(15, 12), OMCI_GENMASK(15, 12), 7,
		      OMCI_CLASS_CATEGORY_VOICE, OMCI_CLASS_SUPPORT_PARSED,
		      omci_voip_voice_ctp_attrs),
	STANDARD_DESC(OMCI_CLASS_CALL_CONTROL_PM, "Call control performance monitoring history data",
		      PM_ACTIONS, 0,
		      OMCI_GENMASK(15, 9), OMCI_GENMASK(15, 9), 23,
		      OMCI_CLASS_CATEGORY_PERFORMANCE, OMCI_CLASS_SUPPORT_PARSED,
		      omci_call_control_pm_attrs),
	STANDARD_DESC(OMCI_CLASS_VOIP_LINE_STATUS, "VoIP line status",
		      STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		      OMCI_GENMASK(15, 7), OMCI_GENMASK(15, 7), 60,
		      OMCI_CLASS_CATEGORY_VOICE, OMCI_CLASS_SUPPORT_PARSED,
		      omci_voip_line_status_attrs),
	STANDARD_DESC(OMCI_CLASS_VOIP_MEDIA_PROFILE, "VoIP media profile",
		      OLT_CREATED_ACTIONS, 0,
		      OMCI_GENMASK(15, 0), OMCI_GENMASK(15, 0), 18,
		      OMCI_CLASS_CATEGORY_VOICE, OMCI_CLASS_SUPPORT_PARSED,
		      omci_voip_media_profile_attrs),
	STANDARD_DESC(OMCI_CLASS_RTP_PROFILE_DATA, "RTP profile data",
		      OLT_CREATED_ACTIONS, 0,
		      OMCI_GENMASK(15, 8), OMCI_GENMASK(15, 8), 11,
		      OMCI_CLASS_CATEGORY_VOICE, OMCI_CLASS_SUPPORT_PARSED,
		      omci_rtp_profile_data_attrs),
	STANDARD_DESC(OMCI_CLASS_RTP_PM, "RTP performance monitoring history data",
		      PM_ACTIONS, 0,
		      OMCI_GENMASK(15, 8), OMCI_GENMASK(15, 8), 27,
		      OMCI_CLASS_CATEGORY_PERFORMANCE, OMCI_CLASS_SUPPORT_PARSED,
		      omci_rtp_pm_attrs),
	STANDARD_DESC(OMCI_CLASS_NETWORK_DIAL_PLAN_TABLE, "Network dial plan table",
		      OLT_CREATED_ACTIONS, 0,
		      OMCI_GENMASK(15, 10), 0xf800, 39,
		      OMCI_CLASS_CATEGORY_VOICE, OMCI_CLASS_SUPPORT_PARSED,
		      omci_network_dial_plan_table_attrs),
	STANDARD_DESC(OMCI_CLASS_VOIP_APP_SERVICE_PROFILE, "VoIP application service profile",
		      OLT_CREATED_ACTIONS, 0,
		      OMCI_GENMASK(15, 7), OMCI_GENMASK(15, 7), 15,
		      OMCI_CLASS_CATEGORY_VOICE, OMCI_CLASS_SUPPORT_PARSED,
		      omci_voip_app_service_profile_attrs),
	STANDARD_DESC(OMCI_CLASS_VOIP_FEATURE_ACCESS_CODES, "VoIP feature access codes",
		      OLT_CREATED_ACTIONS, 0,
		      OMCI_GENMASK(15, 4), OMCI_GENMASK(15, 4), 60,
		      OMCI_CLASS_CATEGORY_VOICE, OMCI_CLASS_SUPPORT_PARSED,
		      omci_voip_feature_access_codes_attrs),
	STANDARD_DESC(OMCI_CLASS_AUTH_METHOD, "Authentication security method",
		      OLT_CREATED_ACTIONS, 0,
		      OMCI_GENMASK(15, 11), OMCI_GENMASK(15, 11), 101,
		      OMCI_CLASS_CATEGORY_SECURITY, OMCI_CLASS_SUPPORT_PARSED,
		      omci_auth_method_attrs),
	STANDARD_DESC(OMCI_CLASS_SIP_AGENT_CONFIG_DATA, "SIP agent config data",
		      OLT_CREATED_ACTIONS, 0,
		      OMCI_GENMASK(15, 1), 0xffee, 40,
		      OMCI_CLASS_CATEGORY_VOICE, OMCI_CLASS_SUPPORT_PARSED,
		      omci_sip_agent_config_data_attrs),
	STANDARD_DESC(OMCI_CLASS_SIP_AGENT_PM, "SIP agent performance monitoring history data",
		      PM_ACTIONS, 0,
		      OMCI_GENMASK(15, 1), OMCI_GENMASK(15, 1), 55,
		      OMCI_CLASS_CATEGORY_PERFORMANCE, OMCI_CLASS_SUPPORT_PARSED,
		      omci_sip_agent_pm_attrs),
	STANDARD_DESC(OMCI_CLASS_SIP_CALL_INIT_PM, "SIP call initiation performance monitoring history data",
		      PM_ACTIONS, 0,
		      OMCI_GENMASK(15, 9), OMCI_GENMASK(15, 9), 23,
		      OMCI_CLASS_CATEGORY_PERFORMANCE, OMCI_CLASS_SUPPORT_PARSED,
		      omci_sip_call_init_pm_attrs),
	STANDARD_DESC(OMCI_CLASS_SIP_USER_DATA, "SIP user data",
		      OLT_CREATED_ACTIONS, 0,
		      OMCI_GENMASK(15, 4), OMCI_GENMASK(15, 4), 47,
		      OMCI_CLASS_CATEGORY_VOICE, OMCI_CLASS_SUPPORT_PARSED,
		      omci_sip_user_data_attrs),
	STANDARD_DESC(OMCI_CLASS_LARGE_STRING, "Large string",
		      OLT_CREATED_ACTIONS, 0,
		      OMCI_GENMASK(15, 0), OMCI_GENMASK(15, 0), 376,
		      OMCI_CLASS_CATEGORY_MANAGEMENT, OMCI_CLASS_SUPPORT_PARSED,
		      omci_large_string_attrs),
	STANDARD_DESC(OMCI_CLASS_ONU_REMOTE_DEBUG, "ONU remote debug",
		      STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		      OMCI_GENMASK(15, 13), 0xc000, 51,
		      OMCI_CLASS_CATEGORY_EQUIPMENT, OMCI_CLASS_SUPPORT_PARSED,
		      omci_onu_remote_debug_attrs),
	STANDARD_DESC(OMCI_CLASS_THRESHOLD_DATA_1, "Threshold data 1",
		      PM_ACTIONS, 0,
		      OMCI_GENMASK(15, 9), OMCI_GENMASK(15, 9), 28,
		      OMCI_CLASS_CATEGORY_PERFORMANCE, OMCI_CLASS_SUPPORT_PARSED,
		      omci_threshold_data_1_attrs),
	STANDARD_DESC(OMCI_CLASS_THRESHOLD_DATA_2, "Threshold data 2",
		      PM_ACTIONS, 0,
		      OMCI_GENMASK(15, 9), OMCI_GENMASK(15, 9), 28,
		      OMCI_CLASS_CATEGORY_PERFORMANCE, OMCI_CLASS_SUPPORT_PARSED,
		      omci_threshold_data_2_attrs),
	STANDARD_DESC(OMCI_CLASS_GAL_ETHERNET_PM, "GAL Ethernet performance monitoring history data",
		      PM_ACTIONS, 0,
		      OMCI_GENMASK(15, 13), OMCI_GENMASK(15, 13), 7,
		      OMCI_CLASS_CATEGORY_PERFORMANCE, OMCI_CLASS_SUPPORT_PARSED,
		      omci_gal_ethernet_pm_attrs),
	STANDARD_DESC(OMCI_CLASS_ETHERNET_PM_3, "Ethernet performance monitoring history data 3",
		      PM_ACTIONS, 0,
		      OMCI_GENMASK(15, 0), OMCI_GENMASK(15, 0), 59,
		      OMCI_CLASS_CATEGORY_PERFORMANCE, OMCI_CLASS_SUPPORT_PARSED,
		      omci_ethernet_pm_3_attrs),
	STANDARD_DESC(OMCI_CLASS_DOT1_RATE_LIMITER, "Dot1 rate limiter",
		      OLT_CREATED_ACTIONS, OMCI_ME_F_DATAPATH,
		      OMCI_GENMASK(15, 11), OMCI_GENMASK(15, 11), 9,
		      OMCI_CLASS_CATEGORY_LAYER2, OMCI_CLASS_SUPPORT_PROVISIONED,
		      omci_dot1_rate_limiter_attrs),
	STANDARD_DESC(OMCI_CLASS_MULTICAST_SUBSCRIBER_MONITOR, "Multicast subscriber monitor",
		      OLT_CREATED_ACTIONS, 0,
		      OMCI_GENMASK(15, 10), 0xf000, 95,
		      OMCI_CLASS_CATEGORY_MULTICAST, OMCI_CLASS_SUPPORT_PARSED,
		      omci_multicast_subscriber_monitor_attrs),
	STANDARD_DESC(OMCI_CLASS_ETHERNET_FRAME_PM_DS, "Ethernet frame performance monitoring history data downstream",
		      PM_ACTIONS, 0,
		      OMCI_GENMASK(15, 0), OMCI_GENMASK(15, 0), 59,
		      OMCI_CLASS_CATEGORY_PERFORMANCE, OMCI_CLASS_SUPPORT_PARSED,
		      omci_ethernet_frame_pm_attrs),
	STANDARD_DESC(OMCI_CLASS_ETHERNET_FRAME_PM_US, "Ethernet frame performance monitoring history data upstream",
		      PM_ACTIONS, 0,
		      OMCI_GENMASK(15, 0), OMCI_GENMASK(15, 0), 59,
		      OMCI_CLASS_CATEGORY_PERFORMANCE, OMCI_CLASS_SUPPORT_PARSED,
		      omci_ethernet_frame_pm_attrs),
	STANDARD_DESC(OMCI_CLASS_ONU_DYNAMIC_POWER_MGMT, "ONU dynamic power management control",
		      STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		      OMCI_GENMASK(15, 4), OMCI_GENMASK(15, 4), 34,
		      OMCI_CLASS_CATEGORY_EQUIPMENT, OMCI_CLASS_SUPPORT_PARSED,
		      omci_onu_dynamic_power_mgmt_attrs),
	STANDARD_DESC(OMCI_CLASS_TR069_MANAGEMENT_SERVER, "TR-069 management server",
		      STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		      OMCI_GENMASK(15, 13), OMCI_GENMASK(15, 13), 5,
		      OMCI_CLASS_CATEGORY_LAYER3, OMCI_CLASS_SUPPORT_PARSED,
		      omci_tr069_management_server_attrs),
	STANDARD_DESC(OMCI_CLASS_GEM_PORT_CTP_PM, "GEM port network CTP performance monitoring history data",
		      PM_ACTIONS, 0,
		      OMCI_GENMASK(15, 9), OMCI_GENMASK(15, 9), 31,
		      OMCI_CLASS_CATEGORY_PERFORMANCE, OMCI_CLASS_SUPPORT_PARSED,
		      omci_gem_port_ctp_pm_attrs),
	STANDARD_DESC(OMCI_CLASS_ETHERNET_FRAME_EXT_PM, "Ethernet frame extended PM",
		      PM_ACTIONS, 0,
		      OMCI_GENMASK(15, 0), OMCI_GENMASK(15, 0), 73,
		      OMCI_CLASS_CATEGORY_PERFORMANCE, OMCI_CLASS_SUPPORT_PARSED,
		      omci_ethernet_frame_ext_pm_attrs),
	STANDARD_DESC(OMCI_CLASS_ETHERNET_FRAME_EXT_PM_64, "Ethernet frame extended PM 64-bit",
		      PM_ACTIONS, 0,
		      OMCI_GENMASK(15, 0), OMCI_GENMASK(15, 0), 129,
		      OMCI_CLASS_CATEGORY_PERFORMANCE, OMCI_CLASS_SUPPORT_PARSED,
		      omci_ethernet_frame_ext_pm_64_attrs),
	STANDARD_DESC(OMCI_CLASS_ONU_MANUFACTURING_DATA, "ONU manufacturing data",
		      OMCI_ME_ACTION_GET, OMCI_ME_F_ONU_CREATED,
		      OMCI_ONU_MANUFACTURING_DATA_ATTR_MASK,
		      OMCI_ONU_MANUFACTURING_DATA_ATTR_MASK, 100,
		      OMCI_CLASS_CATEGORY_EQUIPMENT, OMCI_CLASS_SUPPORT_NATIVE,
		      omci_onu_manufacturing_data_attrs),
	STANDARD_DESC(OMCI_CLASS_MAC_BRIDGE_PORT_DESIGNATION_DATA,
		      "MAC bridge port designation data",
		      OMCI_ME_ACTION_GET, OMCI_ME_F_ONU_CREATED,
		      OMCI_GENMASK(15, 14), OMCI_GENMASK(15, 14), 25,
		      OMCI_CLASS_CATEGORY_LAYER2, OMCI_CLASS_SUPPORT_PARSED,
		      omci_bridge_port_designation_attrs),
	STANDARD_DESC(OMCI_CLASS_IP_HOST_PM,
		      "IP host performance monitoring history data",
		      PM_ACTIONS, 0,
		      OMCI_GENMASK(15, 8), OMCI_GENMASK(15, 8), 19,
		      OMCI_CLASS_CATEGORY_PERFORMANCE, OMCI_CLASS_SUPPORT_PARSED,
		      omci_ip_host_pm_attrs),
	STANDARD_DESC(OMCI_CLASS_DOT1X_PORT_EXT,
		      "Dot1X port extension package",
		      STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		      OMCI_GENMASK(15, 4), OMCI_GENMASK(15, 4), 15,
		      OMCI_CLASS_CATEGORY_LAYER2, OMCI_CLASS_SUPPORT_PARSED,
		      omci_dot1x_port_ext_attrs),
	STANDARD_DESC(OMCI_CLASS_DOT1X_CONFIG_PROFILE,
		      "Dot1X configuration profile",
		      STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		      OMCI_GENMASK(15, 6), OMCI_GENMASK(15, 6), 90,
		      OMCI_CLASS_CATEGORY_LAYER2, OMCI_CLASS_SUPPORT_PARSED,
		      omci_dot1x_config_profile_attrs),
	STANDARD_DESC(OMCI_CLASS_DOT1X_PM,
		      "Dot1X performance monitoring history data",
		      PM_ACTIONS, 0,
		      OMCI_GENMASK(15, 2), OMCI_GENMASK(15, 2), 51,
		      OMCI_CLASS_CATEGORY_PERFORMANCE, OMCI_CLASS_SUPPORT_PARSED,
		      omci_dot1x_pm_attrs),
	STANDARD_DESC(OMCI_CLASS_RADIUS_PM,
		      "Radius performance monitoring history data",
		      PM_ACTIONS, 0,
		      OMCI_GENMASK(15, 8), OMCI_GENMASK(15, 8), 27,
		      OMCI_CLASS_CATEGORY_PERFORMANCE, OMCI_CLASS_SUPPORT_PARSED,
		      omci_radius_pm_attrs),
	STANDARD_DESC(OMCI_CLASS_DOT1AG_MD,
		      "Dot1ag maintenance domain",
		      OLT_CREATED_ACTIONS, 0,
		      OMCI_GENMASK(15, 10), OMCI_GENMASK(15, 10), 54,
		      OMCI_CLASS_CATEGORY_LAYER2, OMCI_CLASS_SUPPORT_PARSED,
		      omci_dot1ag_md_attrs),
	STANDARD_DESC(OMCI_CLASS_DOT1AG_MA,
		      "Dot1ag maintenance association",
		      OLT_CREATED_ACTIONS, 0,
		      OMCI_GENMASK(15, 9), OMCI_GENMASK(15, 9), 79,
		      OMCI_CLASS_CATEGORY_LAYER2, OMCI_CLASS_SUPPORT_PARSED,
		      omci_dot1ag_ma_attrs),
	STANDARD_DESC(OMCI_CLASS_DOT1AG_DEFAULT_MD_LEVEL,
		      "Dot1ag default MD level",
		      STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		      OMCI_GENMASK(15, 12), OMCI_GENMASK(15, 12), 4,
		      OMCI_CLASS_CATEGORY_LAYER2, OMCI_CLASS_SUPPORT_PARSED,
		      omci_dot1ag_default_md_level_attrs),
	STANDARD_DESC(OMCI_CLASS_DOT1AG_MEP,
		      "Dot1ag MEP",
		      OLT_CREATED_ACTIONS, 0,
		      OMCI_GENMASK(15, 2), OMCI_GENMASK(15, 2), 50,
		      OMCI_CLASS_CATEGORY_LAYER2, OMCI_CLASS_SUPPORT_PARSED,
		      omci_dot1ag_mep_attrs),
	STANDARD_DESC(OMCI_CLASS_DOT1AG_CFM_STACK,
		      "Dot1ag CFM stack",
		      OMCI_ME_ACTION_GET, OMCI_ME_F_ONU_CREATED,
		      OMCI_BIT(15), OMCI_BIT(15), 1,
		      OMCI_CLASS_CATEGORY_LAYER2, OMCI_CLASS_SUPPORT_PARSED,
		      omci_dot1ag_cfm_stack_attrs),
	STANDARD_DESC(OMCI_CLASS_DOT1AG_CHASSIS,
		      "Dot1ag chassis - management info",
		      STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		      OMCI_GENMASK(15, 6), OMCI_GENMASK(15, 6), 154,
		      OMCI_CLASS_CATEGORY_LAYER2, OMCI_CLASS_SUPPORT_PARSED,
		      omci_dot1ag_chassis_attrs),
	STANDARD_DESC(OMCI_CLASS_OCTET_STRING,
		      "Octet string",
		      OLT_CREATED_ACTIONS, 0,
		      OMCI_GENMASK(15, 0), OMCI_GENMASK(15, 0), 377,
		      OMCI_CLASS_CATEGORY_MANAGEMENT, OMCI_CLASS_SUPPORT_PARSED,
		      omci_octet_string_attrs),
	STANDARD_DESC(OMCI_CLASS_GENERAL_PURPOSE_BUFFER,
		      "General purpose buffer",
		      OLT_CREATED_ACTIONS, 0,
		      OMCI_GENMASK(15, 14), OMCI_BIT(15), 8,
		      OMCI_CLASS_CATEGORY_MANAGEMENT, OMCI_CLASS_SUPPORT_PARSED,
		      omci_general_purpose_buffer_attrs),
	STANDARD_DESC(OMCI_CLASS_ENHANCED_SECURITY_CONTROL,
		      "Enhanced security control",
		      STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		      OMCI_BIT(15) | OMCI_GENMASK(13, 12) | OMCI_GENMASK(8, 6) | OMCI_BIT(4),
		      OMCI_GENMASK(13, 12) | OMCI_GENMASK(8, 6) | OMCI_BIT(4), 38,
		      OMCI_CLASS_CATEGORY_SECURITY, OMCI_CLASS_SUPPORT_PARSED,
		      omci_enhanced_security_attrs),
	STANDARD_DESC(OMCI_CLASS_SNMP_CONFIG_DATA,
		      "Simple network management protocol (SNMP) configuration data",
		      OLT_CREATED_ACTIONS, 0,
		      OMCI_GENMASK(15, 8), OMCI_GENMASK(15, 8), 18,
		      OMCI_CLASS_CATEGORY_MANAGEMENT, OMCI_CLASS_SUPPORT_PARSED,
		      omci_snmp_config_data_attrs),
	STANDARD_DESC(OMCI_CLASS_TCP_UDP_PM,
		      "TCP/UDP performance monitoring history data",
		      PM_ACTIONS, 0,
		      OMCI_GENMASK(15, 9), OMCI_GENMASK(15, 9), 13,
		      OMCI_CLASS_CATEGORY_PERFORMANCE, OMCI_CLASS_SUPPORT_PARSED,
		      omci_tcp_udp_pm_attrs),
	STANDARD_DESC(OMCI_CLASS_ENERGY_PM,
		      "Energy consumption performance monitoring history data",
		      PM_ACTIONS, 0,
		      OMCI_GENMASK(15, 11), OMCI_GENMASK(15, 11), 15,
		      OMCI_CLASS_CATEGORY_PERFORMANCE, OMCI_CLASS_SUPPORT_PARSED,
		      omci_energy_pm_attrs),
	STANDARD_DESC(OMCI_CLASS_IPV6_HOST_CONFIG_DATA,
		      "IPv6 host config data",
		      STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		      OMCI_GENMASK(15, 8) | OMCI_GENMASK(4, 3) | OMCI_BIT(1),
		      OMCI_GENMASK(15, 8) | OMCI_GENMASK(4, 3) | OMCI_BIT(1), 156,
		      OMCI_CLASS_CATEGORY_LAYER3, OMCI_CLASS_SUPPORT_PARSED,
		      omci_ipv6_host_config_attrs),
	STANDARD_DESC(OMCI_CLASS_MAC_BRIDGE_PORT_ICMPV6,
		      "MAC bridge port ICMPv6 process pre-assign table",
		      STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		      OMCI_GENMASK(15, 7), OMCI_GENMASK(15, 7), 9,
		      OMCI_CLASS_CATEGORY_LAYER2, OMCI_CLASS_SUPPORT_PARSED,
		      omci_bridge_port_icmpv6_attrs),
	STANDARD_DESC(OMCI_CLASS_THRESHOLD_DATA_64,
		      "Threshold data 64-bit",
		      OLT_CREATED_ACTIONS, 0,
		      OMCI_GENMASK(15, 2), OMCI_GENMASK(15, 2), 112,
		      OMCI_CLASS_CATEGORY_PERFORMANCE, OMCI_CLASS_SUPPORT_PARSED,
		      omci_threshold_data_64_attrs),
	STANDARD_DESC(OMCI_CLASS_TIME_STATUS_MESSAGE,
		      "Time Status Message",
		      STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		      OMCI_GENMASK(15, 5), OMCI_GENMASK(15, 5), 21,
		      OMCI_CLASS_CATEGORY_MANAGEMENT, OMCI_CLASS_SUPPORT_PARSED,
		      omci_time_status_attrs),
	STANDARD_DESC(OMCI_CLASS_ONU3_G,
		      "ONU3-G",
		      STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		      OMCI_GENMASK(15, 11) | OMCI_BIT(9) | OMCI_GENMASK(7, 6),
		      OMCI_GENMASK(15, 11) | OMCI_BIT(9) | OMCI_GENMASK(7, 6), 11,
		      OMCI_CLASS_CATEGORY_EQUIPMENT, OMCI_CLASS_SUPPORT_PARSED,
		      omci_onu3_g_attrs),
	STANDARD_DESC(OMCI_CLASS_ONU_TIME_CONFIG,
		      "ONU time configuration",
		      STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		      OMCI_GENMASK(15, 14), OMCI_GENMASK(15, 14), 9,
		      OMCI_CLASS_CATEGORY_MANAGEMENT, OMCI_CLASS_SUPPORT_PARSED,
		      omci_onu_time_config_attrs),
	STANDARD_DESC(OMCI_CLASS_IP_HOST_PM_2,
		      "IP host performance monitoring history data part 2",
		      PM_ACTIONS, 0,
		      OMCI_GENMASK(15, 9), OMCI_GENMASK(15, 9), 19,
		      OMCI_CLASS_CATEGORY_PERFORMANCE, OMCI_CLASS_SUPPORT_PARSED,
		      omci_ip_host_pm_2_attrs),
	STANDARD_DESC(OMCI_CLASS_ONU4_G,
		      "ONU4-G",
		      OMCI_ME_ACTION_GET, OMCI_ME_F_ONU_CREATED,
		      OMCI_GENMASK(15, 12), OMCI_GENMASK(15, 12), 8,
		      OMCI_CLASS_CATEGORY_EQUIPMENT, OMCI_CLASS_SUPPORT_PARSED,
		      omci_onu4_g_attrs),
	STANDARD_DESC(OMCI_CLASS_MAC_BRIDGE_CONFIG_DATA,
		      "MAC bridge configuration data",
		      OMCI_ME_ACTION_GET, OMCI_ME_F_ONU_CREATED,
		      OMCI_GENMASK(15, 8), OMCI_GENMASK(15, 8), 27,
		      OMCI_CLASS_CATEGORY_LAYER2, OMCI_CLASS_SUPPORT_PARSED,
		      omci_mac_bridge_config_attrs),
	STANDARD_DESC(OMCI_CLASS_LCT_UNI,
		      "Physical path termination point LCT UNI",
		      STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		      OMCI_BIT(15), OMCI_BIT(15), 1,
		      OMCI_CLASS_CATEGORY_UNI, OMCI_CLASS_SUPPORT_PARSED,
		      omci_lct_uni_attrs),
	STANDARD_DESC(OMCI_CLASS_EQUIPMENT_EXTENSION,
		      "Equipment extension package",
		      STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		      OMCI_GENMASK(15, 14), OMCI_GENMASK(15, 14), 4,
		      OMCI_CLASS_CATEGORY_EQUIPMENT, OMCI_CLASS_SUPPORT_PARSED,
		      omci_equipment_extension_attrs),
	STANDARD_DESC(OMCI_CLASS_PORT_MAPPING,
		      "Port-mapping package",
		      OMCI_ME_ACTION_GET, OMCI_ME_F_ONU_CREATED,
		      OMCI_GENMASK(15, 7), OMCI_GENMASK(15, 7), 129,
		      OMCI_CLASS_CATEGORY_EQUIPMENT, OMCI_CLASS_SUPPORT_PARSED,
		      omci_port_mapping_attrs),
	STANDARD_DESC(OMCI_CLASS_DOT1AG_MEP_STATUS,
		      "Dot1ag MEP status",
		      OMCI_ME_ACTION_GET, OMCI_ME_F_ONU_CREATED,
		      OMCI_GENMASK(15, 12) | OMCI_GENMASK(9, 4),
		      OMCI_GENMASK(15, 12) | OMCI_GENMASK(9, 4), 33,
		      OMCI_CLASS_CATEGORY_LAYER2, OMCI_CLASS_SUPPORT_PARSED,
		      omci_dot1ag_mep_status_attrs),
	STANDARD_DESC(OMCI_CLASS_POE_CONTROL,
		      "Power over Ethernet (PoE) control",
		      STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		      OMCI_GENMASK(15, 4), OMCI_GENMASK(15, 4), 18,
		      OMCI_CLASS_CATEGORY_UNI, OMCI_CLASS_SUPPORT_PARSED,
		      omci_poe_control_attrs),
	STANDARD_DESC(OMCI_CLASS_LOGICAL_NX64_CTP,
		      "Logical N x 64 kbit/s sub-port connection termination point (CTP)",
		      OLT_CREATED_ACTIONS, 0,
		      OMCI_GENMASK(15, 14), OMCI_GENMASK(15, 14), 14,
		      OMCI_CLASS_CATEGORY_LEGACY, OMCI_CLASS_SUPPORT_SHADOW,
		      omci_logical_nx64_ctp_attrs),
	STANDARD_DESC(OMCI_CLASS_CES_SERVICE_PROFILE,
		      "CES service profile",
		      OLT_CREATED_ACTIONS, 0,
		      OMCI_GENMASK(15, 14), OMCI_GENMASK(15, 14), 3,
		      OMCI_CLASS_CATEGORY_LEGACY, OMCI_CLASS_SUPPORT_SHADOW,
		      omci_ces_service_profile_attrs),
	STANDARD_DESC(OMCI_CLASS_IP_ROUTER_SERVICE_PROFILE,
		      "IP router service profile",
		      OLT_CREATED_ACTIONS, 0,
		      OMCI_GENMASK(15, 11), OMCI_GENMASK(15, 11), 5,
		      OMCI_CLASS_CATEGORY_LEGACY, OMCI_CLASS_SUPPORT_SHADOW,
		      omci_ip_router_service_profile_attrs),
	STANDARD_DESC(OMCI_CLASS_MGC_CONFIG_DATA,
		      "MGC config data",
		      OLT_CREATED_ACTIONS, 0,
		      OMCI_GENMASK(15, 5), OMCI_GENMASK(15, 5), 45,
		      OMCI_CLASS_CATEGORY_VOICE, OMCI_CLASS_SUPPORT_SHADOW,
		      omci_mgc_config_data_attrs),
	STANDARD_DESC(OMCI_CLASS_MGC_PM,
		      "MGC performance monitoring history data",
		      PM_ACTIONS, 0,
		      OMCI_GENMASK(15, 5), OMCI_BIT(14), 36,
		      OMCI_CLASS_CATEGORY_PERFORMANCE, OMCI_CLASS_SUPPORT_SHADOW,
		      omci_mgc_pm_attrs),
	STANDARD_DESC(OMCI_CLASS_EQUIPMENT_PROTECTION,
		      "Equipment protection profile",
		      OLT_CREATED_ACTIONS, 0,
		      OMCI_GENMASK(15, 2), OMCI_GENMASK(15, 2), 14,
		      OMCI_CLASS_CATEGORY_EQUIPMENT, OMCI_CLASS_SUPPORT_SHADOW,
		      omci_equipment_protection_attrs),
	STANDARD_DESC(OMCI_CLASS_MOCA_ETHERNET_PM,
		      "MoCA Ethernet performance monitoring history data",
		      PM_ACTIONS, 0,
		      OMCI_GENMASK(15, 0), OMCI_BIT(14), 59,
		      OMCI_CLASS_CATEGORY_PERFORMANCE, OMCI_CLASS_SUPPORT_SHADOW,
		      omci_moca_ethernet_pm_attrs),
	STANDARD_DESC(OMCI_CLASS_MOCA_INTERFACE_PM,
		      "MoCA interface performance monitoring history data",
		      PM_ACTIONS, 0,
		      OMCI_GENMASK(15, 13), OMCI_BIT(14), 7,
		      OMCI_CLASS_CATEGORY_PERFORMANCE, OMCI_CLASS_SUPPORT_SHADOW,
		      omci_moca_interface_pm_attrs),
	STANDARD_DESC(OMCI_CLASS_GEM_PORT_PM,
		      "GEM port performance monitoring history data (obsolete)",
		      PM_ACTIONS, 0,
		      OMCI_GENMASK(15, 8), OMCI_BIT(14), 30,
		      OMCI_CLASS_CATEGORY_PERFORMANCE, OMCI_CLASS_SUPPORT_SHADOW,
		      omci_gem_port_pm_attrs),
	STANDARD_DESC(OMCI_CLASS_PSEUDOWIRE_TP,
		      "Pseudowire termination point",
		      OLT_CREATED_ACTIONS, 0,
		      OMCI_GENMASK(15, 1), OMCI_GENMASK(15, 1), 41,
		      OMCI_CLASS_CATEGORY_OTHER, OMCI_CLASS_SUPPORT_SHADOW,
		      omci_pseudowire_tp_attrs),
	STANDARD_DESC(OMCI_CLASS_RTP_PSEUDOWIRE,
		      "RTP pseudowire parameters",
		      OLT_CREATED_ACTIONS, 0,
		      OMCI_GENMASK(15, 10), OMCI_GENMASK(15, 10), 23,
		      OMCI_CLASS_CATEGORY_OTHER, OMCI_CLASS_SUPPORT_SHADOW,
		      omci_rtp_pseudowire_attrs),
	STANDARD_DESC(OMCI_CLASS_PSEUDOWIRE_MAINTENANCE,
		      "Pseudowire maintenance profile",
		      OLT_CREATED_ACTIONS, 0,
		      OMCI_GENMASK(15, 0), OMCI_GENMASK(15, 0), 19,
		      OMCI_CLASS_CATEGORY_OTHER, OMCI_CLASS_SUPPORT_SHADOW,
		      omci_pseudowire_maintenance_attrs),
	STANDARD_DESC(OMCI_CLASS_PSEUDOWIRE_PM,
		      "Pseudowire performance monitoring history data",
		      PM_ACTIONS, 0,
		      OMCI_GENMASK(15, 1), OMCI_BIT(14), 55,
		      OMCI_CLASS_CATEGORY_PERFORMANCE, OMCI_CLASS_SUPPORT_SHADOW,
		      omci_pseudowire_pm_attrs),
	STANDARD_DESC(OMCI_CLASS_ETHERNET_FLOW_TP,
		      "Ethernet flow termination point",
		      OLT_CREATED_ACTIONS, 0,
		      OMCI_GENMASK(15, 11), OMCI_GENMASK(15, 11), 16,
		      OMCI_CLASS_CATEGORY_LAYER2, OMCI_CLASS_SUPPORT_SHADOW,
		      omci_ethernet_flow_tp_attrs),
	VENDOR_DESC(OMCI_CLASS_HUAWEI_FLOW_MAPPING,
		    "Huawei ONU management", OMCI_OLT_PROFILE_HUAWEI,
		    STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		    OMCI_GENMASK(15, 0), OMCI_GENMASK(15, 0), 37,
		    OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW,
		    omci_huawei_350_attrs),
	VENDOR_DESC(OMCI_CLASS_HUAWEI_351,
		    "Huawei ME 351 PM history data", OMCI_OLT_PROFILE_HUAWEI,
		    PM_ACTIONS, 0,
		    OMCI_GENMASK(15, 0), OMCI_BIT(14), 80,
		    OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW,
		    omci_huawei_351_attrs),
	VENDOR_DESC(OMCI_CLASS_HUAWEI_VLAN_MAPPING,
		    "Huawei VLAN mapping configuration", OMCI_OLT_PROFILE_HUAWEI,
		    OLT_CREATED_ACTIONS, OMCI_ME_F_NO_MIB_UPLOAD | OMCI_ME_F_DATAPATH,
		    OMCI_GENMASK(15, 9), 0, 16, OMCI_CLASS_CATEGORY_VENDOR,
		    OMCI_CLASS_SUPPORT_SHADOW, omci_huawei_352_attrs),
	VENDOR_DESC(OMCI_CLASS_HUAWEI_SW_IMAGE_EXT,
		    "Huawei VoIP image", OMCI_OLT_PROFILE_HUAWEI,
		    STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		    OMCI_GENMASK(15, 9), OMCI_GENMASK(15, 9), 50,
		    OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_NATIVE,
		    omci_huawei_353_attrs),
	VENDOR_DESC(OMCI_CLASS_HUAWEI_370,
		    "Huawei ME 370", OMCI_OLT_PROFILE_HUAWEI,
		    STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED | OMCI_ME_F_DATAPATH,
		    OMCI_GENMASK(15, 8) | OMCI_BIT(6),
		    OMCI_GENMASK(15, 8) | OMCI_BIT(6), 27,
		    OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW,
		    omci_huawei_370_attrs),
	VENDOR_DESC(OMCI_CLASS_HUAWEI_373,
		    "Huawei ME 373", OMCI_OLT_PROFILE_HUAWEI,
		    OMCI_ME_ACTION_GET, OMCI_ME_F_ONU_CREATED,
		    OMCI_GENMASK(15, 2), OMCI_GENMASK(15, 3), 18,
		    OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW,
		    omci_huawei_373_attrs),
	VENDOR_DESC(OMCI_CLASS_HUAWEI_ETH_BUNDLE,
		    "Huawei Ethernet bundle", OMCI_OLT_PROFILE_HUAWEI,
		    OLT_CREATED_ACTIONS, 0,
		    OMCI_GENMASK(15, 0), OMCI_GENMASK(15, 0), 32,
		    OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW,
		    omci_huawei_375_attrs),
	VENDOR_DESC(OMCI_CLASS_HUAWEI_EXT_ONT_G2,
		    "Huawei extended ONT-G2", OMCI_OLT_PROFILE_HUAWEI,
		    STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		    OMCI_GENMASK(15, 0), OMCI_GENMASK(15, 0), 43,
		    OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW,
		    omci_huawei_65398_attrs),
	VENDOR_DESC(OMCI_CLASS_HUAWEI_MULTICAST_65414,
		    "Huawei optical data", OMCI_OLT_PROFILE_HUAWEI,
		    STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		    OMCI_GENMASK(15, 3), OMCI_GENMASK(15, 3), 45,
		    OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW,
		    omci_huawei_65414_attrs),
	VENDOR_DESC(OMCI_CLASS_HUAWEI_EXT_WAN_INFO,
		    "Huawei extended WAN info", OMCI_OLT_PROFILE_HUAWEI,
		    OLT_CREATED_ACTIONS, 0,
		    OMCI_GENMASK(15, 13), OMCI_GENMASK(15, 13), 3,
		    OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW,
		    omci_huawei_65415_attrs),
	VENDOR_DESC(OMCI_CLASS_HUAWEI_EXT_PPP,
		    "Huawei extended PPP", OMCI_OLT_PROFILE_HUAWEI,
		    STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		    OMCI_GENMASK(15, 8), OMCI_GENMASK(15, 8), 152,
		    OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW,
		    omci_huawei_65417_attrs),
	VENDOR_DESC(OMCI_CLASS_HUAWEI_EXT_ONT3_ABILITY,
		    "Huawei extended ONT3 ability", OMCI_OLT_PROFILE_HUAWEI,
		    OMCI_ME_ACTION_GET, OMCI_ME_F_ONU_CREATED,
		    OMCI_GENMASK(15, 0), OMCI_GENMASK(15, 0), 59,
		    OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW,
		    omci_huawei_65423_attrs),
	VENDOR_DESC(OMCI_CLASS_HUAWEI_MULTICAST_65425,
		    "Huawei extended CPU", OMCI_OLT_PROFILE_HUAWEI,
		    STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		    OMCI_GENMASK(15, 9), OMCI_GENMASK(15, 9), 20,
		    OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW,
		    omci_huawei_65425_attrs),
	VENDOR_DESC(OMCI_CLASS_HUAWEI_MAINTENANCE,
		    "Huawei maintenance", OMCI_OLT_PROFILE_HUAWEI,
		    STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		    OMCI_GENMASK(15, 14), OMCI_GENMASK(15, 14), 4,
		    OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW,
		    omci_huawei_65426_attrs),
	VENDOR_DESC(OMCI_CLASS_HUAWEI_CAPABILITY,
		    "Huawei ME 65427", OMCI_OLT_PROFILE_HUAWEI,
		    OMCI_ME_ACTION_GET, OMCI_ME_F_ONU_CREATED,
		    OMCI_GENMASK(15, 14), OMCI_GENMASK(15, 14), 18,
		    OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW,
		    omci_huawei_65427_attrs),
	VENDOR_DESC(OMCI_CLASS_HUAWEI_EXT_TYPE,
		    "Huawei extended type", OMCI_OLT_PROFILE_HUAWEI,
		    OMCI_ME_ACTION_GET, OMCI_ME_F_ONU_CREATED,
		    OMCI_GENMASK(15, 0), OMCI_GENMASK(15, 0), 16,
		    OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW,
		    omci_huawei_65430_attrs),
	VENDOR_DESC(OMCI_CLASS_HUAWEI_EXT_OLT,
		    "Huawei extended OLT", OMCI_OLT_PROFILE_HUAWEI,
		    STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		    OMCI_BIT(15), OMCI_BIT(15), 4,
		    OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW,
		    omci_huawei_65431_attrs),
	VENDOR_DESC(OMCI_CLASS_HUAWEI_EXT_80211,
		    "Huawei extended 802.11", OMCI_OLT_PROFILE_HUAWEI,
		    STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		    OMCI_BIT(15), OMCI_BIT(15), 8,
		    OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW,
		    omci_huawei_65444_attrs),
	VENDOR_DESC(OMCI_CLASS_HUAWEI_EXT_MAC,
		    "Huawei extended MAC", OMCI_OLT_PROFILE_HUAWEI,
		    STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		    OMCI_BIT(15), OMCI_BIT(15), 1,
		    OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW,
		    omci_huawei_65447_attrs),
	VENDOR_DESC(OMCI_CLASS_HUAWEI_EXT_80211_IF,
		    "Huawei extended 802.11 interface", OMCI_OLT_PROFILE_HUAWEI,
		    STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		    OMCI_GENMASK(15, 11), OMCI_GENMASK(15, 11), 5,
		    OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW,
		    omci_huawei_65450_attrs),
	VENDOR_DESC(OMCI_CLASS_HUAWEI_EXT_WAN_CFG,
		    "Huawei extended WAN config", OMCI_OLT_PROFILE_HUAWEI,
		    OLT_CREATED_ACTIONS, 0,
		    OMCI_GENMASK(15, 13), OMCI_GENMASK(15, 13), 4,
		    OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW,
		    omci_huawei_65451_attrs),
	VENDOR_DESC(OMCI_CLASS_HUAWEI_EXT_WAN_DATA3,
		    "Huawei extended WAN data 3", OMCI_OLT_PROFILE_HUAWEI,
		    OLT_CREATED_ACTIONS, 0,
		    OMCI_GENMASK(15, 13), OMCI_GENMASK(15, 13), 14,
		    OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW,
		    omci_huawei_65453_attrs),
	VENDOR_DESC(OMCI_CLASS_HUAWEI_EXT_80211_MGMT,
		    "Huawei extended 802.11 management", OMCI_OLT_PROFILE_HUAWEI,
		    STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		    OMCI_GENMASK(15, 9), OMCI_GENMASK(15, 9), 30,
		    OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW,
		    omci_huawei_65454_attrs),

	VENDOR_DESC(OMCI_CLASS_ZTE_PPTP_SCHED,
		    "ZTE PPTP schedule pointer", OMCI_OLT_PROFILE_ZTE,
		    OLT_CREATED_ACTIONS, 0,
		    OMCI_GENMASK(15, 14), OMCI_GENMASK(15, 14), 3,
		    OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW,
		    omci_zte_242_attrs),
	VENDOR_DESC(OMCI_CLASS_ZTE_UNI_SCHED,
		    "ZTE UNI schedule configuration", OMCI_OLT_PROFILE_ZTE,
		    OLT_CREATED_ACTIONS, 0,
		    OMCI_GENMASK(15, 13), OMCI_GENMASK(15, 13), 17,
		    OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW,
		    omci_zte_243_attrs),
	VENDOR_DESC(OMCI_CLASS_ZTE_EXT_ONU_G,
		    "ZTE extended ONU-G", OMCI_OLT_PROFILE_ZTE,
		    STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		    OMCI_GENMASK(15, 0), OMCI_GENMASK(15, 7) | OMCI_GENMASK(5, 1), 60,
		    OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW,
		    omci_zte_247_attrs),
	VENDOR_DESC(OMCI_CLASS_ZTE_SNTP,
		    "ZTE SNTP configuration", OMCI_OLT_PROFILE_ZTE,
		    STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		    OMCI_GENMASK(15, 10), OMCI_GENMASK(15, 10), 16,
		    OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW,
		    omci_zte_65294_attrs),
	VENDOR_DESC(OMCI_CLASS_ZTE_IP_FILTER,
		    "ZTE IP flow filter", OMCI_OLT_PROFILE_ZTE,
		    OLT_CREATED_ACTIONS, 0,
		    OMCI_GENMASK(15, 9), OMCI_GENMASK(15, 9), 14,
		    OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW,
		    omci_zte_65305_attrs),
	VENDOR_DESC(OMCI_CLASS_GENEXIS_IP_FILTER,
		    "Genexis IP flow filter", OMCI_OLT_PROFILE_GENEXIS,
		    OLT_CREATED_ACTIONS, 0,
		    OMCI_GENMASK(15, 9), OMCI_GENMASK(15, 9), 15,
		    OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW,
		    omci_genexis_65305_attrs),
	VENDOR_DESC(OMCI_CLASS_GENEXIS_ETH_PM4,
		    "Genexis Ethernet PM history data 4", OMCI_OLT_PROFILE_GENEXIS,
		    PM_ACTIONS, 0,
		    OMCI_GENMASK(15, 3), OMCI_GENMASK(15, 3), 44,
		    OMCI_CLASS_CATEGORY_PERFORMANCE, OMCI_CLASS_SUPPORT_SHADOW,
		    omci_genexis_255_attrs),
	VENDOR_DESC(OMCI_CLASS_ZTE_SSID_CONTROL,
		    "ZTE SSID control", OMCI_OLT_PROFILE_ZTE,
		    STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		    OMCI_GENMASK(15, 8), OMCI_GENMASK(15, 8), 32,
		    OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW,
		    omci_zte_65314_attrs),
	VENDOR_DESC(OMCI_CLASS_ZTE_SSID_AUTH,
		    "ZTE SSID authentication and encryption", OMCI_OLT_PROFILE_ZTE,
		    STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		    OMCI_GENMASK(15, 10), OMCI_GENMASK(15, 10), 8,
		    OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW,
		    omci_zte_65315_attrs),

	VENDOR_DESC(OMCI_CLASS_FH_WAN_PROFILE,
		    "FiberHome WAN profile", OMCI_OLT_PROFILE_FIBERHOME,
		    OMCI_ME_ACTION_GET, OMCI_ME_F_ONU_CREATED,
		    OMCI_GENMASK(15, 14), OMCI_GENMASK(15, 14), 4,
		    OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW,
		    omci_fh_65321_attrs),
	VENDOR_DESC(OMCI_CLASS_FH_WAN_CONFIG,
		    "FiberHome WAN configuration", OMCI_OLT_PROFILE_FIBERHOME,
		    OLT_CREATED_ACTIONS, 0,
		    OMCI_GENMASK(15, 1), OMCI_GENMASK(15, 1), 87,
		    OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW,
		    omci_fh_65322_attrs),
	VENDOR_DESC(OMCI_CLASS_FH_PPPOE_CONFIG,
		    "FiberHome PPPoE configuration", OMCI_OLT_PROFILE_FIBERHOME,
		    OLT_CREATED_ACTIONS, 0,
		    OMCI_GENMASK(15, 8), OMCI_GENMASK(15, 8), 98,
		    OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW,
		    omci_fh_65323_attrs),
	VENDOR_DESC(OMCI_CLASS_FH_WAN_PORT_BIND,
		    "FiberHome WAN port binding", OMCI_OLT_PROFILE_FIBERHOME,
		    OLT_CREATED_ACTIONS, 0,
		    OMCI_GENMASK(15, 14), OMCI_GENMASK(15, 14), 2,
		    OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW,
		    omci_fh_65324_attrs),
	VENDOR_DESC(OMCI_CLASS_FH_WIFI_STA_1,
		    "FiberHome WiFi station management 1", OMCI_OLT_PROFILE_FIBERHOME,
		    STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		    OMCI_GENMASK(15, 1), OMCI_GENMASK(15, 1), 110,
		    OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW,
		    omci_fh_65326_attrs),
	VENDOR_DESC(OMCI_CLASS_FH_WIFI_STA_2,
		    "FiberHome WiFi station management 2", OMCI_OLT_PROFILE_FIBERHOME,
		    STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		    OMCI_GENMASK(15, 0), OMCI_GENMASK(15, 0), 139,
		    OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW,
		    omci_fh_65327_attrs),
	VENDOR_DESC(OMCI_CLASS_FH_WIFI_STA_3,
		    "FiberHome WiFi station management 3", OMCI_OLT_PROFILE_FIBERHOME,
		    STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		    OMCI_GENMASK(15, 2), OMCI_GENMASK(15, 2), 170,
		    OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW,
		    omci_fh_65328_attrs),
	VENDOR_DESC(OMCI_CLASS_FH_WAN_IP_HOST,
		    "FiberHome WAN IP host configuration", OMCI_OLT_PROFILE_FIBERHOME,
		    OLT_CREATED_ACTIONS, 0,
		    OMCI_GENMASK(15, 5), OMCI_GENMASK(15, 5), 116,
		    OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW,
		    omci_fh_65329_attrs),
	VENDOR_DESC(OMCI_CLASS_FH_PON_SWITCHPORT,
		    "FiberHome PON switchport rate limit", OMCI_OLT_PROFILE_FIBERHOME,
		    STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		    OMCI_GENMASK(15, 14), OMCI_GENMASK(15, 14), 8,
		    OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW,
		    omci_fh_65333_attrs),
	VENDOR_DESC(OMCI_CLASS_FH_WAN_EXT_VLAN,
		    "FiberHome WAN extended VLAN", OMCI_OLT_PROFILE_FIBERHOME,
		    OLT_CREATED_ACTIONS, 0,
		    OMCI_GENMASK(15, 8), OMCI_GENMASK(15, 8), 13,
		    OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW,
		    omci_fh_65338_attrs),
	VENDOR_DESC(OMCI_CLASS_FH_OMCI_MODE,
		    "FiberHome OMCI mode", OMCI_OLT_PROFILE_FIBERHOME,
		    STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		    OMCI_GENMASK(15, 4), OMCI_GENMASK(15, 4), 54,
		    OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW,
		    omci_fh_65363_attrs),
	VENDOR_DESC(OMCI_CLASS_FH_WIFI_STATUS,
		    "FiberHome WiFi status", OMCI_OLT_PROFILE_FIBERHOME,
		    STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		    OMCI_GENMASK(15, 13), OMCI_GENMASK(15, 13), 4,
		    OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW,
		    omci_fh_65411_attrs),

	VENDOR_MASK_DESC(OMCI_CLASS_CTC_PPPOE_WAN,
			 "CTC PPPoE WAN configuration", OMCI_PROFILE_STANDARD_MASK,
			 OLT_CREATED_ACTIONS, 0,
			 OMCI_GENMASK(15, 6), OMCI_GENMASK(15, 6), 64,
			 OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW,
			 omci_ctc_250_attrs),
	VENDOR_MASK_DESC(OMCI_CLASS_CTC_VLAN_TRANS,
			 "CTC extended VLAN translation",
			 OMCI_PROFILE_STANDARD_MASK &
			 ~OMCI_PROFILE_BIT(OMCI_OLT_PROFILE_NOKIA_ALCL),
			 OLT_CREATED_ACTIONS | OMCI_ME_ACTION_GET_NEXT, 0,
			 OMCI_GENMASK(15, 13), OMCI_GENMASK(15, 13), 26,
			 OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW,
			 omci_ctc_65282_attrs),
	VENDOR_MASK_DESC(OMCI_CLASS_CTC_OPTICAL_INFO,
			 "CTC optical transceiver info", OMCI_PROFILE_STANDARD_MASK,
			 OMCI_ME_ACTION_GET, OMCI_ME_F_ONU_CREATED,
			 OMCI_GENMASK(15, 8), OMCI_GENMASK(15, 8), 65,
			 OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW,
			 omci_ctc_65320_attrs),
	VENDOR_MASK_DESC(OMCI_CLASS_CTC_WAN_SERVICE,
			 "CTC WAN service binding",
			 OMCI_PROFILE_STANDARD_MASK &
			 ~OMCI_PROFILE_BIT(OMCI_OLT_PROFILE_FIBERHOME) &
			 ~OMCI_PROFILE_BIT(OMCI_OLT_PROFILE_HUAWEI) &
			 ~OMCI_PROFILE_BIT(OMCI_OLT_PROFILE_ZTE),
			 OLT_CREATED_ACTIONS, 0,
			 OMCI_GENMASK(15, 10), OMCI_GENMASK(15, 10), 11,
			 OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW,
			 omci_ctc_65321_attrs),
	VENDOR_MASK_DESC(OMCI_CLASS_CTC_WAN_CONN,
			 "CTC WAN connection configuration", OMCI_PROFILE_STANDARD_MASK,
			 OLT_CREATED_ACTIONS, 0,
			 OMCI_GENMASK(15, 8), OMCI_GENMASK(15, 8), 11,
			 OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW,
			 omci_ctc_65380_attrs),
	VENDOR_MASK_DESC(OMCI_CLASS_CTC_WAN_PROFILE,
			 "CTC WAN IP/PPPoE profile",
			 OMCI_PROFILE_STANDARD_MASK &
			 ~OMCI_PROFILE_BIT(OMCI_OLT_PROFILE_HUAWEI),
			 OLT_CREATED_ACTIONS, 0,
			 OMCI_GENMASK(15, 2), OMCI_GENMASK(15, 2), 116,
			 OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW,
			 omci_ctc_65381_attrs),
	VENDOR_MASK_DESC(OMCI_CLASS_CTC_WIFI_CFG,
			 "CTC WiFi interface configuration",
			 OMCI_PROFILE_STANDARD_MASK &
			 ~OMCI_PROFILE_BIT(OMCI_OLT_PROFILE_HUAWEI),
			 OLT_CREATED_ACTIONS, 0,
			 OMCI_GENMASK(15, 4), OMCI_GENMASK(15, 4), 38,
			 OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW,
			 omci_ctc_65385_attrs),
	VENDOR_MASK_DESC(OMCI_CLASS_CTC_WIFI_SEC,
			 "CTC WiFi security configuration", OMCI_PROFILE_STANDARD_MASK,
			 OLT_CREATED_ACTIONS, 0,
			 OMCI_GENMASK(15, 6), OMCI_GENMASK(15, 6), 133,
			 OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW,
			 omci_ctc_65386_attrs),
	VENDOR_MASK_DESC(OMCI_CLASS_CTC_LOOP_CTRL,
			 "CTC loop detection control", OMCI_PROFILE_STANDARD_MASK,
			 STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
			 OMCI_GENMASK(15, 14), OMCI_GENMASK(15, 14), 2,
			 OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW,
			 omci_ctc_65523_attrs),
	VENDOR_MASK_DESC(OMCI_CLASS_CTC_LOOP_DETECT,
			 "CTC loop detection", OMCI_PROFILE_STANDARD_MASK,
			 STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
			 OMCI_GENMASK(15, 10), OMCI_GENMASK(15, 11), 19,
			 OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW,
			 omci_ctc_65528_attrs),
	VENDOR_MASK_DESC(OMCI_CLASS_CTC_ONU_CAP,
			 "CTC ONU capability", OMCI_PROFILE_STANDARD_MASK,
			 STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
			 OMCI_GENMASK(15, 11), OMCI_GENMASK(15, 11), 8,
			 OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW,
			 omci_ctc_65529_attrs),
	VENDOR_MASK_DESC(OMCI_CLASS_CTC_EXT_ONU_G,
			 "CTC extended ONU-G",
			 OMCI_PROFILE_STANDARD_MASK &
			 ~OMCI_PROFILE_BIT(OMCI_OLT_PROFILE_HUAWEI) &
			 ~OMCI_PROFILE_BIT(OMCI_OLT_PROFILE_ZTE),
			 OMCI_ME_ACTION_SET, OMCI_ME_F_ONU_CREATED,
			 OMCI_BIT(15), 0, 1,
			 OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW,
			 omci_ctc_65408_attrs),
	VENDOR_MASK_DESC(OMCI_CLASS_CTC_OLT_LOCATION,
			 "CTC OLT location configuration data", OMCI_PROFILE_STANDARD_MASK,
			 STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
			 OMCI_GENMASK(15, 8), OMCI_GENMASK(15, 8), 34,
			 OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW,
			 omci_ctc_65527_attrs),
	VENDOR_MASK_DESC(OMCI_CLASS_CTC_LOID_AUTH,
			 "CTC LOID authentication", OMCI_PROFILE_STANDARD_MASK,
			 STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
			 OMCI_GENMASK(15, 12), OMCI_GENMASK(15, 12), 41,
			 OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW,
			 omci_ctc_65530_attrs),
	VENDOR_MASK_DESC(OMCI_CLASS_CTC_EXT_MCAST,
			 "CTC extended multicast operations profile",
			 OMCI_PROFILE_STANDARD_MASK,
			 OLT_CREATED_ACTIONS | OMCI_ME_ACTION_GET_NEXT |
			 OMCI_ME_ACTION_SET_TABLE, 0,
			 OMCI_GENMASK(15, 0),
			 OMCI_GENMASK(15, 10) | OMCI_GENMASK(6, 0), 43,
			 OMCI_CLASS_CATEGORY_MULTICAST, OMCI_CLASS_SUPPORT_SHADOW,
			 omci_ctc_65531_attrs),

	VENDOR_DESC(OMCI_CLASS_NOKIA_OPTICAL_SUPERVISION,
		    "Nokia ONT optical supervision status",
		    OMCI_OLT_PROFILE_NOKIA_ALCL, OMCI_ME_ACTION_GET,
		    OMCI_ME_F_ONU_CREATED, OMCI_GENMASK(15, 6), OMCI_GENMASK(15, 6), 15,
		    OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_NATIVE,
		    omci_nokia_65295_attrs),
	VENDOR_DESC(OMCI_CLASS_NOKIA_ONT_GENERIC_V2,
		    "Nokia ONT generic V2", OMCI_OLT_PROFILE_NOKIA_ALCL,
		    STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		    OMCI_GENMASK(15, 2), OMCI_GENMASK(15, 4), 64,
		    OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_NATIVE,
		    omci_nokia_65296_attrs),
	VENDOR_DESC(OMCI_CLASS_NOKIA_UNI_SUPPLEMENTAL_V2,
		    "Nokia UNI supplemental 1 V2", OMCI_OLT_PROFILE_NOKIA_ALCL,
		    STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		    OMCI_GENMASK(15, 5), OMCI_GENMASK(15, 9), 12,
		    OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW,
		    omci_nokia_65297_attrs),
	VENDOR_DESC(OMCI_CLASS_NOKIA_VLAN_DS_SUPPLEMENTAL,
		    "Nokia VLAN downstream supplemental",
		    OMCI_OLT_PROFILE_NOKIA_ALCL, OLT_CREATED_ACTIONS,
		    OMCI_ME_F_DATAPATH, OMCI_GENMASK(15, 14), OMCI_GENMASK(15, 14), 7,
		    OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW,
		    omci_nokia_65305_attrs),
	VENDOR_DESC(OMCI_CLASS_NOKIA_VLAN_US_POLICER,
		    "Nokia upstream VLAN policer", OMCI_OLT_PROFILE_NOKIA_ALCL,
		    OLT_CREATED_ACTIONS, OMCI_ME_F_DATAPATH,
		    OMCI_BIT(15), OMCI_BIT(15), 19, OMCI_CLASS_CATEGORY_VENDOR,
		    OMCI_CLASS_SUPPORT_SHADOW, omci_nokia_65306_attrs),
	VENDOR_DESC(OMCI_CLASS_ONT_SYSTEM_MGMT,
		    "ONT system management", OMCI_OLT_PROFILE_GENERIC,
		    STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		    OMCI_GENMASK(15, 10), OMCI_GENMASK(15, 10), 9,
		    OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW,
		    omci_ont_system_mgmt_attrs),
	VENDOR_DESC(OMCI_CLASS_ONT_SELF_LOOP_DETECT,
		    "ONT self loop detection", OMCI_OLT_PROFILE_GENERIC,
		    STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		    OMCI_GENMASK(15, 8), OMCI_GENMASK(15, 8), 10,
		    OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW,
		    omci_ont_self_loop_detect_attrs),
	VENDOR_DESC(OMCI_CLASS_LOOP_DETECT,
		    "Loop detection", OMCI_OLT_PROFILE_GENERIC,
		    STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		    OMCI_GENMASK(15, 12), OMCI_GENMASK(15, 12), 4,
		    OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW,
		    omci_loop_detect_attrs),
	VENDOR_DESC(OMCI_CLASS_TELLION_ONT_STATS,
		    "Tellion ONT statistics", OMCI_OLT_PROFILE_GENERIC,
		    STANDARD_ACTIONS,
		    OMCI_ME_F_ONU_CREATED | OMCI_ME_F_NO_MIB_UPLOAD,
		    OMCI_GENMASK(15, 1), 0, 57,
		    OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW,
		    omci_tellion_ont_stats_attrs),
	VENDOR_DESC(OMCI_CLASS_WAN_IP_HOST,
		    "WAN IP host configuration", OMCI_OLT_PROFILE_GENERIC,
		    OLT_CREATED_ACTIONS, OMCI_ME_F_ONU_CREATED,
		    OMCI_GENMASK(15, 6), OMCI_GENMASK(15, 6), 40,
		    OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW,
		    omci_wan_ip_host_attrs),
	VENDOR_DESC(OMCI_CLASS_FH_DEVICE_MESSAGE,
		    "FiberHome device message", OMCI_OLT_PROFILE_FIBERHOME,
		    STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		    OMCI_GENMASK(15, 8), OMCI_GENMASK(15, 8), 120,
		    OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW,
		    omci_fh_device_message_attrs),
	VENDOR_DESC(OMCI_CLASS_HUAWEI_65452,
		    "Huawei ME 65452", OMCI_OLT_PROFILE_HUAWEI,
		    OLT_CREATED_ACTIONS, 0,
		    OMCI_BIT(15), OMCI_BIT(15), 2,
		    OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW,
		    omci_huawei_65452_attrs),
	VENDOR_MASK_DESC(OMCI_CLASS_CUC_ONU_CAP, "CUC ONU capability",
			 OMCI_PROFILE_CUC_MASK,
			 OMCI_ME_ACTION_GET, OMCI_ME_F_ONU_CREATED,
			 OMCI_GENMASK(15, 11), OMCI_GENMASK(15, 11), 8,
			 OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW,
			 omci_cuc_onu_cap_attrs),
	VENDOR_MASK_DESC(OMCI_CLASS_CUC_OPTICAL_INFO, "CUC optical transceiver info",
			 OMCI_PROFILE_CUC_MASK,
			 OMCI_ME_ACTION_GET, OMCI_ME_F_ONU_CREATED,
			 OMCI_GENMASK(15, 7), OMCI_GENMASK(15, 7), 56,
			 OMCI_CLASS_CATEGORY_VENDOR, OMCI_CLASS_SUPPORT_SHADOW,
			 omci_cuc_optical_info_attrs),
	VSOL_DESC(OMCI_CLASS_VSOL_ONT_CODE, "VSOL ONT code",
		  STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		  OMCI_BIT(15), 2, omci_vsol_30000_attrs),
	VSOL_DESC(OMCI_CLASS_VSOL_WAN_COUNT, "VSOL WAN count",
		  OLT_CREATED_ACTIONS, OMCI_ME_F_ONU_CREATED,
		  OMCI_BIT(15), 1, omci_vsol_30001_attrs),
	VSOL_DESC(OMCI_CLASS_VSOL_WAN_CONFIG, "VSOL WAN configuration",
		  OLT_CREATED_ACTIONS, 0,
		  OMCI_GENMASK(15, 2), 51, omci_vsol_30002_attrs),
	VSOL_DESC(OMCI_CLASS_VSOL_WAN_PPPOE, "VSOL WAN PPPoE configuration",
		  OLT_CREATED_ACTIONS, 0,
		  OMCI_GENMASK(15, 8), 98, omci_vsol_30003_attrs),
	VSOL_DESC(OMCI_CLASS_VSOL_WAN_PORT_BIND, "VSOL WAN port binding",
		  OLT_CREATED_ACTIONS, 0,
		  OMCI_GENMASK(15, 14), 2, omci_vsol_30004_attrs),
	VSOL_DESC(OMCI_CLASS_VSOL_WAN_STATIC_IP, "VSOL WAN static IPv4 configuration",
		  OLT_CREATED_ACTIONS, 0,
		  OMCI_GENMASK(15, 11), 20, omci_vsol_30005_attrs),
	VSOL_DESC(OMCI_CLASS_VSOL_LAN_BIND_MODE, "VSOL LAN port or VLAN binding",
		  STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		  OMCI_GENMASK(15, 11), 17, omci_vsol_30006_attrs),
	VSOL_DESC(OMCI_CLASS_VSOL_WAN_STATIC_IPV6, "VSOL WAN static IPv6 configuration",
		  OLT_CREATED_ACTIONS, 0,
		  OMCI_GENMASK(15, 10), 69, omci_vsol_30007_attrs),
	VSOL_DESC(OMCI_CLASS_VSOL_WAN_DHCPV6, "VSOL WAN DHCPv6 configuration",
		  OLT_CREATED_ACTIONS, 0,
		  OMCI_GENMASK(15, 13), 3, omci_vsol_30008_attrs),
	VSOL_DESC(OMCI_CLASS_VSOL_WAN_DS_LITE, "VSOL WAN DS-Lite configuration",
		  OLT_CREATED_ACTIONS, 0,
		  OMCI_GENMASK(15, 7), 131, omci_vsol_30009_attrs),
	VSOL_DESC(OMCI_CLASS_VSOL_WAN_6RD, "VSOL WAN 6rd configuration",
		  OLT_CREATED_ACTIONS, 0,
		  OMCI_GENMASK(15, 11), 26, omci_vsol_30010_attrs),
	VSOL_DESC(OMCI_CLASS_VSOL_WAN_VLAN_MODE, "VSOL WAN VLAN mode",
		  OLT_CREATED_ACTIONS, 0,
		  OMCI_GENMASK(15, 8), 14, omci_vsol_30011_attrs),
	VSOL_DESC(OMCI_CLASS_VSOL_WIFI_CONTROL, "VSOL WiFi control",
		  STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		  OMCI_GENMASK(15, 11), 5, omci_vsol_30100_attrs),
	VSOL_DESC(OMCI_CLASS_VSOL_WIFI_SSID, "VSOL WiFi SSID configuration",
		  STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		  OMCI_GENMASK(15, 6), 104, omci_vsol_30101_attrs),
	VSOL_DESC(OMCI_CLASS_VSOL_WIFI_RADIUS, "VSOL WiFi RADIUS configuration",
		  STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		  OMCI_GENMASK(15, 4), 168, omci_vsol_30102_attrs),
	VSOL_DESC(OMCI_CLASS_VSOL_WIFI_WEP, "VSOL WiFi WEP configuration",
		  STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		  OMCI_GENMASK(15, 6), 130, omci_vsol_30103_attrs),
	VSOL_DESC(OMCI_CLASS_VSOL_WIFI_CHANNEL_WIDTH, "VSOL WiFi channel width",
		  STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		  OMCI_BIT(15), 1, omci_vsol_30104_attrs),
	VSOL_DESC(OMCI_CLASS_VSOL_WIFI_MESH, "VSOL WiFi mesh",
		  STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		  OMCI_BIT(15), 1, omci_vsol_30105_attrs),
	VSOL_DESC(OMCI_CLASS_VSOL_POTS_CONFIG, "VSOL POTS configuration",
		  STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		  OMCI_GENMASK(15, 11), 5, omci_vsol_30203_attrs),
	VSOL_DESC(OMCI_CLASS_VSOL_NGN_CONFIG, "VSOL NGN configuration",
		  STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		  OMCI_GENMASK(15, 14), 2, omci_vsol_30205_attrs),
	VSOL_DESC(OMCI_CLASS_VSOL_POTS_STATUS, "VSOL POTS status",
		  STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		  OMCI_GENMASK(15, 12), 42, omci_vsol_30208_attrs),
	VSOL_DESC(OMCI_CLASS_VSOL_VOIP_GLOBAL_1, "VSOL VoIP global configuration 1",
		  OLT_CREATED_ACTIONS, OMCI_ME_F_ONU_CREATED,
		  OMCI_GENMASK(15, 1), 99, omci_vsol_30209_attrs),
	VSOL_DESC(OMCI_CLASS_VSOL_VOIP_GLOBAL_2, "VSOL VoIP global configuration 2",
		  OLT_CREATED_ACTIONS, OMCI_ME_F_ONU_CREATED,
		  OMCI_GENMASK(15, 0), 84, omci_vsol_30210_attrs),
	VSOL_DESC(OMCI_CLASS_VSOL_VOIP_SIP_1, "VSOL VoIP SIP configuration 1",
		  OLT_CREATED_ACTIONS, OMCI_ME_F_ONU_CREATED,
		  OMCI_GENMASK(15, 0), 264, omci_vsol_30213_attrs),
	VSOL_DESC(OMCI_CLASS_VSOL_VOIP_SIP_2, "VSOL VoIP SIP configuration 2",
		  OLT_CREATED_ACTIONS, OMCI_ME_F_ONU_CREATED,
		  OMCI_GENMASK(15, 4), 141, omci_vsol_30214_attrs),
	VSOL_DESC(OMCI_CLASS_VSOL_VOIP_POTS, "VSOL VoIP POTS account",
		  OLT_CREATED_ACTIONS, OMCI_ME_F_ONU_CREATED,
		  OMCI_GENMASK(15, 9), 97, omci_vsol_30216_attrs),
	VSOL_DESC(OMCI_CLASS_VSOL_VOIP_DIGIT_MAP, "VSOL VoIP digit map",
		  STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		  OMCI_GENMASK(15, 14), 29, omci_vsol_30217_attrs),
	VSOL_DESC(OMCI_CLASS_VSOL_TR069_CONFIG, "VSOL TR-069 configuration",
		  STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		  OMCI_GENMASK(15, 11), 27, omci_vsol_30310_attrs),
	VSOL_DESC(OMCI_CLASS_VSOL_ACS_SERVER, "VSOL TR-069 ACS server",
		  STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		  OMCI_GENMASK(15, 4), 256, omci_vsol_30311_attrs),
	VSOL_DESC(OMCI_CLASS_VSOL_TR069_CONN_REQUEST, "VSOL TR-069 connection request",
		  STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		  OMCI_GENMASK(15, 9), 130, omci_vsol_30312_attrs),
	VSOL_DESC(OMCI_CLASS_VSOL_STUN_CONFIG, "VSOL STUN configuration",
		  STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		  OMCI_GENMASK(15, 2), 259, omci_vsol_30314_attrs),
	VSOL_DESC(OMCI_CLASS_VSOL_DHCP_SERVER, "VSOL DHCP server",
		  OMCI_ME_ACTION_CREATE | OMCI_ME_ACTION_SET | OMCI_ME_ACTION_GET,
		  OMCI_ME_F_ONU_CREATED,
		  OMCI_GENMASK(15, 3), 124, omci_vsol_30400_attrs),
	VSOL_DESC(OMCI_CLASS_VSOL_IGMP_ENABLE, "VSOL IGMP enable",
		  STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		  OMCI_BIT(15), 1, omci_vsol_30401_attrs),
	VSOL_DESC(OMCI_CLASS_VSOL_PON_SPEED_LIMIT, "VSOL PON speed limit",
		  STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		  OMCI_GENMASK(15, 14), 8, omci_vsol_30405_attrs),
	VSOL_DESC(OMCI_CLASS_VSOL_MAC_AGING_TIME, "VSOL MAC aging time",
		  STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		  OMCI_BIT(15), 2, omci_vsol_30406_attrs),
	VSOL_DESC(OMCI_CLASS_VSOL_MAC_LIMIT, "VSOL MAC address limit",
		  STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		  OMCI_GENMASK(15, 12), 6, omci_vsol_30407_attrs),
	VSOL_DESC(OMCI_CLASS_VSOL_PORT_ISOLATION, "VSOL port isolation",
		  STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		  OMCI_BIT(15), 1, omci_vsol_30408_attrs),
	VSOL_DESC(OMCI_CLASS_VSOL_LOOP_CHECK, "VSOL loop check configuration",
		  STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		  OMCI_GENMASK(15, 7), 14, omci_vsol_30410_attrs),
	VSOL_DESC(OMCI_CLASS_VSOL_DHCP_OPTION82, "VSOL DHCP option 82",
		  STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		  OMCI_GENMASK(15, 7), 9, omci_vsol_30413_attrs),
	VSOL_DESC(OMCI_CLASS_VSOL_CIRCUIT_ID_FORMAT, "VSOL circuit ID format",
		  STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		  OMCI_BIT(15), 22, omci_vsol_30414_attrs),
	VSOL_DESC(OMCI_CLASS_VSOL_REMOTE_ID_FORMAT, "VSOL remote ID format",
		  STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		  OMCI_BIT(15), 22, omci_vsol_30415_attrs),
	VSOL_DESC(OMCI_CLASS_VSOL_LAN_IPV6_PREFIX, "VSOL LAN IPv6 prefix",
		  OMCI_ME_ACTION_CREATE | OMCI_ME_ACTION_SET | OMCI_ME_ACTION_GET,
		  OMCI_ME_F_ONU_CREATED,
		  OMCI_GENMASK(15, 7), 30, omci_vsol_30416_attrs),
	VSOL_DESC(OMCI_CLASS_VSOL_DHCPV6_SERVER, "VSOL DHCPv6 server",
		  OMCI_ME_ACTION_CREATE | OMCI_ME_ACTION_SET | OMCI_ME_ACTION_GET,
		  OMCI_ME_F_ONU_CREATED,
		  OMCI_GENMASK(15, 2), 128, omci_vsol_30417_attrs),
	VSOL_DESC(OMCI_CLASS_VSOL_NAT_TYPE, "VSOL NAT type",
		  STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		  OMCI_BIT(15), 1, omci_vsol_30418_attrs),
	VSOL_DESC(OMCI_CLASS_VSOL_UPNP_CONFIG, "VSOL UPnP configuration",
		  STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		  OMCI_GENMASK(15, 14), 2, omci_vsol_30419_attrs),
	VSOL_DESC(OMCI_CLASS_VSOL_DEVICE_TYPE_SWITCH, "VSOL device type switch",
		  STANDARD_ACTIONS, 0,
		  OMCI_GENMASK(15, 14), 2, omci_vsol_30420_attrs),
	VSOL_DESC(OMCI_CLASS_VSOL_DHCP_INTERFACE, "VSOL DHCP server interface",
		  OMCI_ME_ACTION_CREATE | OMCI_ME_ACTION_SET | OMCI_ME_ACTION_GET,
		  OMCI_ME_F_ONU_CREATED,
		  OMCI_GENMASK(15, 14), 2, omci_vsol_30421_attrs),
	VSOL_DESC(OMCI_CLASS_VSOL_RESET_BUTTON, "VSOL reset button",
		  STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		  OMCI_BIT(15), 1, omci_vsol_30423_attrs),
	VSOL_DESC(OMCI_CLASS_VSOL_ROUTER_CONNECTION, "VSOL router connection",
		  OLT_CREATED_ACTIONS, OMCI_ME_F_ONU_CREATED,
		  OMCI_GENMASK(15, 13), 33, omci_vsol_30425_attrs),
	VSOL_DESC(OMCI_CLASS_VSOL_LOGIN_CONFIG, "VSOL login configuration",
		  STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		  OMCI_GENMASK(15, 11), 65, omci_vsol_30500_attrs),
	VSOL_DESC(OMCI_CLASS_VSOL_FIREWALL_LEVEL, "VSOL firewall level",
		  STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		  OMCI_BIT(15), 1, omci_vsol_30501_attrs),
	VSOL_DESC(OMCI_CLASS_VSOL_ACCESS_CONTROL, "VSOL access control",
		  STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		  OMCI_GENMASK(15, 6), 35, omci_vsol_30502_attrs),
	VSOL_DESC(OMCI_CLASS_VSOL_CAPABILITY, "VSOL ONU capability",
		  OMCI_ME_ACTION_CREATE | OMCI_ME_ACTION_DELETE | OMCI_ME_ACTION_GET,
		  0,
		  OMCI_GENMASK(15, 0), 26, omci_vsol_30700_attrs),
	VSOL_DESC(OMCI_CLASS_VSOL_IGMP_MAC_ACL, "VSOL IGMP MAC ACL",
		  STANDARD_ACTIONS, 0,
		  OMCI_GENMASK(15, 14), 2, omci_vsol_30900_attrs),
	VSOL_DESC(OMCI_CLASS_VSOL_IGMP_MAC_ACL_LIST, "VSOL IGMP MAC ACL list",
		  OMCI_ME_ACTION_SET, 0,
		  OMCI_GENMASK(15, 12), 14, omci_vsol_30901_attrs),

	LAYOUT_DESC(247, "Huawei ME 247", OMCI_OLT_PROFILE_HUAWEI,
		    STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		    OMCI_GENMASK(15, 0), OMCI_GENMASK(15, 0), 27,
		    omci_huawei_247_attrs),
	LAYOUT_DESC(65330, "Huawei ME 65330", OMCI_OLT_PROFILE_HUAWEI,
		    OLT_CREATED_ACTIONS, OMCI_ME_F_NO_MIB_UPLOAD,
		    OMCI_GENMASK(15, 12), 0, 4, omci_huawei_65330_attrs),
	LAYOUT_DESC(65346, "Huawei ME 65346", OMCI_OLT_PROFILE_HUAWEI,
		    OLT_CREATED_ACTIONS, OMCI_ME_F_NO_MIB_UPLOAD,
		    OMCI_GENMASK(15, 0), 0, 16, omci_huawei_65346_attrs),
	LAYOUT_DESC(253, "Huawei ME 253", OMCI_OLT_PROFILE_HUAWEI,
		    STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		    OMCI_GENMASK(15, 14), OMCI_GENMASK(15, 14), 3,
		    omci_huawei_253_attrs),
	LAYOUT_DESC(367, "Huawei ME 367", OMCI_OLT_PROFILE_HUAWEI,
		    STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		    OMCI_GENMASK(15, 12), OMCI_GENMASK(15, 12), 7,
		    omci_huawei_367_attrs),
	LAYOUT_DESC(377, "Huawei product identification", OMCI_OLT_PROFILE_HUAWEI,
		    OMCI_ME_ACTION_GET, OMCI_ME_F_ONU_CREATED,
		    OMCI_GENMASK(15, 0), OMCI_GENMASK(15, 0), 376,
		    omci_huawei_377_attrs),
	LAYOUT_DESC(65294, "Huawei ME 65294", OMCI_OLT_PROFILE_HUAWEI,
		    STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		    OMCI_GENMASK(15, 10), OMCI_GENMASK(15, 10), 16,
		    omci_huawei_65294_attrs),
	LAYOUT_DESC(65302, "Huawei ME 65302", OMCI_OLT_PROFILE_HUAWEI,
		    STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		    OMCI_GENMASK(15, 8), OMCI_GENMASK(15, 8), 9,
		    omci_huawei_65302_attrs),
	LAYOUT_DESC(65305, "Huawei ME 65305", OMCI_OLT_PROFILE_HUAWEI,
		    STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		    OMCI_GENMASK(15, 8), OMCI_GENMASK(15, 8), 16,
		    omci_huawei_65305_attrs),
	LAYOUT_DESC(65321, "Huawei ME 65321", OMCI_OLT_PROFILE_HUAWEI,
		    OLT_CREATED_ACTIONS, 0, OMCI_GENMASK(15, 8),
		    OMCI_GENMASK(15, 8), 17, omci_huawei_65321_attrs),
	LAYOUT_DESC(65325, "Huawei ME 65325", OMCI_OLT_PROFILE_HUAWEI,
		    STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		    OMCI_GENMASK(15, 0), OMCI_GENMASK(15, 0), 17,
		    omci_huawei_65325_attrs),
	LAYOUT_DESC(65367, "Huawei ME 65367", OMCI_OLT_PROFILE_HUAWEI,
		    STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		    OMCI_GENMASK(15, 6), OMCI_GENMASK(15, 6), 26,
		    omci_huawei_65367_attrs),
	LAYOUT_DESC(65368, "Huawei ME 65368", OMCI_OLT_PROFILE_HUAWEI,
		    OLT_CREATED_ACTIONS, 0, OMCI_GENMASK(15, 6),
		    OMCI_GENMASK(15, 6), 19, omci_huawei_65368_attrs),
	LAYOUT_DESC(65381, "Huawei ME 65381", OMCI_OLT_PROFILE_HUAWEI,
		    OLT_CREATED_ACTIONS, 0, OMCI_GENMASK(15, 5),
		    OMCI_GENMASK(15, 5), 196, omci_huawei_65381_attrs),
	LAYOUT_DESC(65382, "Huawei ME 65382", OMCI_OLT_PROFILE_HUAWEI,
		    STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		    OMCI_GENMASK(15, 10), OMCI_GENMASK(15, 10), 18,
		    omci_huawei_65382_attrs),
	LAYOUT_DESC(65384, "Huawei ME 65384", OMCI_OLT_PROFILE_HUAWEI,
		    OLT_CREATED_ACTIONS, 0, OMCI_GENMASK(15, 8),
		    OMCI_GENMASK(15, 8), 17, omci_huawei_65384_attrs),
	LAYOUT_DESC(65385, "Huawei ME 65385", OMCI_OLT_PROFILE_HUAWEI,
		    OLT_CREATED_ACTIONS, 0, OMCI_GENMASK(15, 11),
		    OMCI_GENMASK(15, 11), 9, omci_huawei_65385_attrs),
	LAYOUT_DESC(65392, "Huawei ME 65392", OMCI_OLT_PROFILE_HUAWEI,
		    OLT_CREATED_ACTIONS, 0, OMCI_GENMASK(15, 8),
		    OMCI_GENMASK(15, 8), 18, omci_huawei_65392_attrs),
	LAYOUT_DESC(65394, "Huawei ME 65394", OMCI_OLT_PROFILE_HUAWEI,
		    OMCI_ME_ACTION_GET, OMCI_ME_F_ONU_CREATED,
		    OMCI_GENMASK(15, 14), OMCI_GENMASK(15, 14), 16,
		    omci_huawei_65394_attrs),
	LAYOUT_DESC(65397, "Huawei ME 65397", OMCI_OLT_PROFILE_HUAWEI,
		    OLT_CREATED_ACTIONS, 0, OMCI_GENMASK(15, 9) | OMCI_BIT(7),
		    OMCI_GENMASK(15, 9) | OMCI_BIT(7), 14,
		    omci_huawei_65397_attrs),
	LAYOUT_DESC(65399, "Huawei ME 65399", OMCI_OLT_PROFILE_HUAWEI,
		    OLT_CREATED_ACTIONS, 0, OMCI_GENMASK(15, 5),
		    OMCI_GENMASK(15, 5), 13, omci_huawei_65399_attrs),
	LAYOUT_DESC(65400, "Huawei ME 65400", OMCI_OLT_PROFILE_HUAWEI,
		    OLT_CREATED_ACTIONS, 0, OMCI_BIT(15), OMCI_BIT(15), 2,
		    omci_huawei_65400_attrs),
	LAYOUT_DESC(65408, "Huawei ME 65408", OMCI_OLT_PROFILE_HUAWEI,
		    STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		    OMCI_GENMASK(15, 0), OMCI_GENMASK(14, 0), 103,
		    omci_huawei_65408_attrs),
	LAYOUT_DESC(65409, "Huawei ME 65409", OMCI_OLT_PROFILE_HUAWEI,
		    OMCI_ME_ACTION_GET, OMCI_ME_F_ONU_CREATED,
		    OMCI_GENMASK(15, 13) | OMCI_BIT(11),
		    OMCI_GENMASK(15, 13) | OMCI_BIT(11), 4,
		    omci_huawei_65409_attrs),
	LAYOUT_DESC(65410, "Huawei ME 65410", OMCI_OLT_PROFILE_HUAWEI,
		    OMCI_ME_ACTION_GET, OMCI_ME_F_ONU_CREATED, OMCI_BIT(15),
		    OMCI_BIT(15), 1, omci_huawei_65410_attrs),
	LAYOUT_DESC(65411, "Huawei ME 65411", OMCI_OLT_PROFILE_HUAWEI,
		    STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		    OMCI_BIT(15) | OMCI_GENMASK(13, 0),
		    OMCI_BIT(15) | OMCI_GENMASK(13, 0), 21,
		    omci_huawei_65411_attrs),
	LAYOUT_DESC(65418, "Huawei ME 65418", OMCI_OLT_PROFILE_HUAWEI,
		    OLT_CREATED_ACTIONS, 0, OMCI_GENMASK(15, 7),
		    OMCI_GENMASK(15, 7), 29, omci_huawei_65418_attrs),
	LAYOUT_DESC(65419, "Huawei ME 65419", OMCI_OLT_PROFILE_HUAWEI,
		    OLT_CREATED_ACTIONS, 0, OMCI_BIT(15), OMCI_BIT(15), 2,
		    omci_huawei_65419_attrs),
	LAYOUT_DESC(65420, "Huawei ME 65420", OMCI_OLT_PROFILE_HUAWEI,
		    OLT_CREATED_ACTIONS, 0, OMCI_GENMASK(15, 13),
		    OMCI_GENMASK(15, 13), 5, omci_huawei_65420_attrs),
	LAYOUT_DESC(65421, "Huawei ME 65421", OMCI_OLT_PROFILE_HUAWEI,
		    OLT_CREATED_ACTIONS, 0, OMCI_GENMASK(15, 14),
		    OMCI_GENMASK(15, 14), 4, omci_huawei_65421_attrs),
	LAYOUT_DESC(65422, "Huawei ME 65422", OMCI_OLT_PROFILE_HUAWEI,
		    OMCI_ME_ACTION_GET, OMCI_ME_F_ONU_CREATED, OMCI_BIT(15),
		    OMCI_BIT(15), 1, omci_huawei_65422_attrs),
	LAYOUT_DESC(65424, "Huawei ME 65424", OMCI_OLT_PROFILE_HUAWEI,
		    OMCI_ME_ACTION_GET, OMCI_ME_F_ONU_CREATED,
		    OMCI_GENMASK(15, 12), OMCI_GENMASK(15, 12), 13,
		    omci_huawei_65424_attrs),
	LAYOUT_DESC(65435, "Huawei ME 65435", OMCI_OLT_PROFILE_HUAWEI,
		    STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED, OMCI_BIT(15),
		    OMCI_BIT(15), 1, omci_huawei_65435_attrs),
	LAYOUT_DESC(65436, "Huawei ME 65436", OMCI_OLT_PROFILE_HUAWEI,
		    OLT_CREATED_ACTIONS, 0, OMCI_GENMASK(15, 7),
		    OMCI_GENMASK(15, 7), 23, omci_huawei_65436_attrs),
	LAYOUT_DESC(65437, "Huawei ME 65437", OMCI_OLT_PROFILE_HUAWEI,
		    STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		    OMCI_GENMASK(15, 12), OMCI_GENMASK(15, 12), 4,
		    omci_huawei_65437_attrs),
	LAYOUT_DESC(65438, "Huawei ME 65438", OMCI_OLT_PROFILE_HUAWEI,
		    OLT_CREATED_ACTIONS, 0, OMCI_BIT(15), OMCI_BIT(15), 1,
		    omci_huawei_65438_attrs),
	LAYOUT_DESC(65439, "Huawei ME 65439", OMCI_OLT_PROFILE_HUAWEI,
		    OLT_CREATED_ACTIONS, 0, OMCI_BIT(15), OMCI_BIT(15), 1,
		    omci_huawei_65439_attrs),
	LAYOUT_DESC(65440, "Huawei ME 65440", OMCI_OLT_PROFILE_HUAWEI,
		    OMCI_ME_ACTION_GET, OMCI_ME_F_ONU_CREATED,
		    OMCI_GENMASK(15, 11), OMCI_GENMASK(15, 11), 58,
		    omci_huawei_65440_attrs),
	LAYOUT_DESC(65446, "Huawei ME 65446", OMCI_OLT_PROFILE_HUAWEI,
		    OLT_CREATED_ACTIONS, 0, OMCI_GENMASK(15, 14),
		    OMCI_GENMASK(15, 14), 25, omci_huawei_65446_attrs),
	LAYOUT_DESC(65449, "Huawei ME 65449", OMCI_OLT_PROFILE_HUAWEI,
		    STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED, OMCI_BIT(15),
		    OMCI_BIT(15), 1, omci_huawei_65449_attrs),
	LAYOUT_DESC(65455, "Huawei ME 65455", OMCI_OLT_PROFILE_HUAWEI,
		    STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		    OMCI_GENMASK(15, 5), OMCI_GENMASK(15, 5), 22,
		    omci_huawei_65455_attrs),
	LAYOUT_DESC(65456, "Huawei ME 65456", OMCI_OLT_PROFILE_HUAWEI,
		    STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED, OMCI_BIT(15),
		    OMCI_BIT(15), 2, omci_huawei_65456_attrs),
	LAYOUT_DESC(65499, "Huawei ME 65499", OMCI_OLT_PROFILE_HUAWEI,
		    STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		    OMCI_GENMASK(15, 8), OMCI_GENMASK(15, 8), 34,
		    omci_huawei_65499_attrs),

	LAYOUT_DESC(240, "ZTE ME 240", OMCI_OLT_PROFILE_ZTE, STANDARD_ACTIONS,
		    OMCI_ME_F_ONU_CREATED, OMCI_GENMASK(15, 8),
		    OMCI_GENMASK(15, 8), 16, omci_zte_240_attrs),
	LAYOUT_DESC(241, "ZTE ME 241 PM history data", OMCI_OLT_PROFILE_ZTE,
		    PM_ACTIONS, 0, OMCI_GENMASK(15, 2), OMCI_BIT(14), 51,
		    omci_zte_241_attrs),
	LAYOUT_DESC(244, "ZTE ME 244", OMCI_OLT_PROFILE_ZTE, OMCI_ME_ACTION_GET,
		    OMCI_ME_F_ONU_CREATED, OMCI_GENMASK(15, 1),
		    OMCI_GENMASK(15, 1), 55, omci_zte_244_attrs),
	LAYOUT_DESC(245, "ZTE ME 245", OMCI_OLT_PROFILE_ZTE,
		    OLT_CREATED_ACTIONS, 0, OMCI_GENMASK(15, 8),
		    OMCI_GENMASK(15, 8), 13, omci_zte_245_attrs),
	LAYOUT_DESC(249, "ZTE ME 249", OMCI_OLT_PROFILE_ZTE, STANDARD_ACTIONS,
		    OMCI_ME_F_ONU_CREATED, OMCI_GENMASK(15, 13),
		    OMCI_GENMASK(15, 13), 26, omci_zte_249_attrs),
	LAYOUT_DESC(251, "ZTE ME 251", OMCI_OLT_PROFILE_ZTE, STANDARD_ACTIONS,
		    OMCI_ME_F_ONU_CREATED, OMCI_BIT(15), OMCI_BIT(15), 2,
		    omci_zte_251_attrs),
	LAYOUT_DESC(252, "ZTE ME 252", OMCI_OLT_PROFILE_ZTE, STANDARD_ACTIONS,
		    OMCI_ME_F_ONU_CREATED, OMCI_GENMASK(15, 11),
		    OMCI_GENMASK(15, 11), 13, omci_zte_252_attrs),
	LAYOUT_DESC(253, "ZTE ME 253", OMCI_OLT_PROFILE_ZTE, STANDARD_ACTIONS,
		    OMCI_ME_F_ONU_CREATED, OMCI_GENMASK(15, 12),
		    OMCI_GENMASK(15, 12), 8, omci_zte_253_attrs),
	LAYOUT_DESC(254, "ZTE ME 254", OMCI_OLT_PROFILE_ZTE,
		    OLT_CREATED_ACTIONS, 0,
		    OMCI_GENMASK(15, 11) | OMCI_GENMASK(9, 8),
		    OMCI_GENMASK(15, 11) | OMCI_GENMASK(9, 8), 34,
		    omci_zte_254_attrs),
	LAYOUT_DESC(350, "ZTE ME 350", OMCI_OLT_PROFILE_ZTE,
		    OLT_CREATED_ACTIONS, 0, OMCI_GENMASK(15, 0),
		    OMCI_GENMASK(15, 0), 36, omci_zte_350_attrs),
	LAYOUT_DESC(351, "ZTE ME 351 PM history data", OMCI_OLT_PROFILE_ZTE,
		    PM_ACTIONS, 0, OMCI_GENMASK(15, 0), OMCI_BIT(14), 59,
		    omci_zte_351_attrs),
	LAYOUT_DESC(65283, "ZTE ME 65283", OMCI_OLT_PROFILE_ZTE,
		    OLT_CREATED_ACTIONS, 0, OMCI_GENMASK(15, 14),
		    OMCI_GENMASK(15, 14), 2, omci_zte_65283_attrs),
	LAYOUT_DESC(65284, "ZTE ME 65284", OMCI_OLT_PROFILE_ZTE,
		    OLT_CREATED_ACTIONS, 0, OMCI_GENMASK(15, 1),
		    OMCI_GENMASK(15, 1), 33, omci_zte_65284_attrs),
	LAYOUT_DESC(65285, "ZTE ME 65285", OMCI_OLT_PROFILE_ZTE,
		    OLT_CREATED_ACTIONS, 0, OMCI_GENMASK(15, 4),
		    OMCI_GENMASK(15, 4), 31, omci_zte_65285_attrs),
	LAYOUT_DESC(65286, "ZTE ME 65286", OMCI_OLT_PROFILE_ZTE,
		    OLT_CREATED_ACTIONS, 0, OMCI_GENMASK(15, 14),
		    OMCI_GENMASK(15, 14), 2, omci_zte_65286_attrs),
	LAYOUT_DESC(65287, "ZTE ME 65287", OMCI_OLT_PROFILE_ZTE,
		    STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		    OMCI_GENMASK(15, 1), OMCI_GENMASK(15, 1), 93,
		    omci_zte_65287_attrs),
	LAYOUT_DESC(65288, "ZTE ME 65288", OMCI_OLT_PROFILE_ZTE,
		    OLT_CREATED_ACTIONS, 0, OMCI_GENMASK(15, 7),
		    OMCI_GENMASK(15, 7), 31, omci_zte_65288_attrs),
	LAYOUT_DESC(65289, "ZTE ME 65289", OMCI_OLT_PROFILE_ZTE,
		    OLT_CREATED_ACTIONS, 0, OMCI_GENMASK(15, 12),
		    OMCI_GENMASK(15, 12), 5, omci_zte_65289_attrs),
	LAYOUT_DESC(65290, "ZTE ME 65290", OMCI_OLT_PROFILE_ZTE,
		    OLT_CREATED_ACTIONS, 0, OMCI_GENMASK(15, 13),
		    OMCI_GENMASK(15, 13), 7, omci_zte_65290_attrs),
	LAYOUT_DESC(65291, "ZTE ME 65291", OMCI_OLT_PROFILE_ZTE,
		    OLT_CREATED_ACTIONS, 0, OMCI_GENMASK(15, 1),
		    OMCI_GENMASK(15, 1), 38, omci_zte_65291_attrs),
	LAYOUT_DESC(65295, "ZTE ME 65295", OMCI_OLT_PROFILE_ZTE,
		    OLT_CREATED_ACTIONS, 0, OMCI_GENMASK(15, 9),
		    OMCI_GENMASK(15, 9), 19, omci_zte_65295_attrs),
	LAYOUT_DESC(65296, "ZTE ME 65296", OMCI_OLT_PROFILE_ZTE,
		    OLT_CREATED_ACTIONS, 0, OMCI_GENMASK(15, 3),
		    OMCI_GENMASK(15, 3), 99, omci_zte_65296_attrs),
	LAYOUT_DESC(65297, "ZTE ME 65297", OMCI_OLT_PROFILE_ZTE,
		    OLT_CREATED_ACTIONS, 0, OMCI_GENMASK(15, 5),
		    OMCI_GENMASK(15, 9) | OMCI_GENMASK(7, 5), 57,
		    omci_zte_65297_attrs),
	LAYOUT_DESC(65298, "ZTE ME 65298 PM history data", OMCI_OLT_PROFILE_ZTE,
		    PM_ACTIONS, 0, OMCI_GENMASK(15, 0), OMCI_BIT(14), 55,
		    omci_zte_65298_attrs),
	LAYOUT_DESC(65299, "ZTE ME 65299 PM history data", OMCI_OLT_PROFILE_ZTE,
		    PM_ACTIONS, 0, OMCI_GENMASK(15, 0), OMCI_BIT(14), 59,
		    omci_zte_65299_attrs),
	LAYOUT_DESC(65300, "ZTE ME 65300", OMCI_OLT_PROFILE_ZTE,
		    OMCI_ME_ACTION_GET, OMCI_ME_F_ONU_CREATED,
		    OMCI_GENMASK(15, 14), OMCI_GENMASK(15, 14), 41,
		    omci_zte_65300_attrs),
	LAYOUT_DESC(65301, "ZTE ME 65301 PM history data", OMCI_OLT_PROFILE_ZTE,
		    PM_ACTIONS, 0, OMCI_GENMASK(15, 4), OMCI_BIT(14), 39,
		    omci_zte_65301_attrs),
	LAYOUT_DESC(65302, "ZTE ME 65302", OMCI_OLT_PROFILE_ZTE,
		    OLT_CREATED_ACTIONS, 0, OMCI_GENMASK(15, 9),
		    OMCI_GENMASK(15, 9), 21, omci_zte_65302_attrs),
	LAYOUT_DESC(65303, "ZTE ME 65303 PM history data", OMCI_OLT_PROFILE_ZTE,
		    PM_ACTIONS, 0, OMCI_GENMASK(15, 10), OMCI_BIT(14), 19,
		    omci_zte_65303_attrs),
	LAYOUT_DESC(65306, "ZTE ME 65306", OMCI_OLT_PROFILE_ZTE,
		    STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		    OMCI_GENMASK(15, 14), OMCI_GENMASK(15, 14), 48,
		    omci_zte_65306_attrs),
	LAYOUT_DESC(65307, "ZTE ME 65307", OMCI_OLT_PROFILE_ZTE,
		    STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		    OMCI_GENMASK(15, 4), OMCI_GENMASK(15, 4), 13,
		    omci_zte_65307_attrs),
	LAYOUT_DESC(65317, "ZTE ME 65317", OMCI_OLT_PROFILE_ZTE,
		    OLT_CREATED_ACTIONS, 0, OMCI_GENMASK(15, 6),
		    OMCI_GENMASK(14, 6), 35, omci_zte_65317_attrs),
	LAYOUT_DESC(65318, "ZTE ME 65318", OMCI_OLT_PROFILE_ZTE,
		    OMCI_ME_ACTION_GET, OMCI_ME_F_ONU_CREATED,
		    OMCI_GENMASK(15, 3), OMCI_GENMASK(15, 3), 24,
		    omci_zte_65318_attrs),
	LAYOUT_DESC(65319, "ZTE ME 65319", OMCI_OLT_PROFILE_ZTE,
		    OLT_CREATED_ACTIONS, 0, OMCI_GENMASK(15, 10),
		    OMCI_GENMASK(15, 10), 70, omci_zte_65319_attrs),
	LAYOUT_DESC(65321, "ZTE ME 65321", OMCI_OLT_PROFILE_ZTE,
		    OLT_CREATED_ACTIONS, 0, OMCI_GENMASK(15, 9),
		    OMCI_GENMASK(15, 9), 15, omci_zte_65321_attrs),
	LAYOUT_DESC(65322, "ZTE ME 65322", OMCI_OLT_PROFILE_ZTE,
		    OLT_CREATED_ACTIONS, 0, OMCI_GENMASK(15, 8),
		    OMCI_GENMASK(15, 8), 45, omci_zte_65322_attrs),
	LAYOUT_DESC(65323, "ZTE ME 65323", OMCI_OLT_PROFILE_ZTE,
		    OMCI_ME_ACTION_GET, OMCI_ME_F_ONU_CREATED,
		    OMCI_GENMASK(15, 1), OMCI_GENMASK(15, 1), 65,
		    omci_zte_65323_attrs),
	LAYOUT_DESC(65324, "ZTE ME 65324 PM history data", OMCI_OLT_PROFILE_ZTE,
		    PM_ACTIONS, 0, OMCI_GENMASK(15, 4), OMCI_BIT(14), 35,
		    omci_zte_65324_attrs),
	LAYOUT_DESC(65325, "ZTE ME 65325 PM history data", OMCI_OLT_PROFILE_ZTE,
		    PM_ACTIONS, 0, OMCI_GENMASK(15, 8), OMCI_BIT(14), 27,
		    omci_zte_65325_attrs),
	LAYOUT_DESC(65326, "ZTE ME 65326", OMCI_OLT_PROFILE_ZTE,
		    OLT_CREATED_ACTIONS, 0, OMCI_BIT(15), OMCI_BIT(15), 24,
		    omci_zte_65326_attrs),
	LAYOUT_DESC(65330, "ZTE ME 65330", OMCI_OLT_PROFILE_ZTE,
		    STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		    OMCI_GENMASK(15, 4), OMCI_GENMASK(15, 4), 29,
		    omci_zte_65330_attrs),
	LAYOUT_DESC(65335, "ZTE ME 65335", OMCI_OLT_PROFILE_ZTE,
		    STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		    OMCI_GENMASK(15, 7), OMCI_GENMASK(15, 7), 33,
		    omci_zte_65335_attrs),
	LAYOUT_DESC(65376, "ZTE ME 65376", OMCI_OLT_PROFILE_ZTE,
		    OLT_CREATED_ACTIONS, 0, OMCI_GENMASK(15, 13),
		    OMCI_GENMASK(15, 13), 3, omci_zte_65376_attrs),
	LAYOUT_DESC(65377, "ZTE ME 65377", OMCI_OLT_PROFILE_ZTE,
		    OLT_CREATED_ACTIONS, 0, OMCI_GENMASK(15, 14),
		    OMCI_GENMASK(15, 14), 4, omci_zte_65377_attrs),
	LAYOUT_DESC(65379, "ZTE ME 65379", OMCI_OLT_PROFILE_ZTE,
		    STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED, OMCI_BIT(15),
		    OMCI_BIT(15), 1, omci_zte_65379_attrs),
	LAYOUT_DESC(65408, "ZTE ME 65408", OMCI_OLT_PROFILE_ZTE,
		    OLT_CREATED_ACTIONS, 0, OMCI_GENMASK(15, 0),
		    OMCI_GENMASK(15, 0), 89, omci_zte_65408_attrs),
	LAYOUT_DESC(65499, "ZTE ME 65499", OMCI_OLT_PROFILE_ZTE,
		    OLT_CREATED_ACTIONS, 0, OMCI_GENMASK(15, 8),
		    OMCI_GENMASK(15, 8), 34, omci_zte_65499_attrs),

	LAYOUT_DESC(65281, "Nokia ME 65281 PM history data",
		    OMCI_OLT_PROFILE_NOKIA_ALCL, PM_ACTIONS, 0,
		    OMCI_GENMASK(15, 4), OMCI_BIT(14), 55,
		    omci_nokia_65281_attrs),
	LAYOUT_DESC(65282, "Nokia ME 65282 PM history data",
		    OMCI_OLT_PROFILE_NOKIA_ALCL, PM_ACTIONS, 0,
		    OMCI_GENMASK(15, 1), OMCI_BIT(14), 71,
		    omci_nokia_65282_attrs),
	LAYOUT_DESC(65283, "Nokia ME 65283", OMCI_OLT_PROFILE_NOKIA_ALCL,
		    OLT_CREATED_ACTIONS, 0, OMCI_GENMASK(15, 8),
		    OMCI_GENMASK(15, 8), 32, omci_nokia_65283_attrs),
	LAYOUT_DESC(65285, "Nokia ME 65285", OMCI_OLT_PROFILE_NOKIA_ALCL,
		    OLT_CREATED_ACTIONS, 0, OMCI_GENMASK(15, 5),
		    OMCI_GENMASK(15, 5), 26, omci_nokia_65285_attrs),
	LAYOUT_DESC(65286, "Nokia ME 65286 PM history data",
		    OMCI_OLT_PROFILE_NOKIA_ALCL, PM_ACTIONS, 0,
		    OMCI_GENMASK(15, 10), OMCI_BIT(14), 19,
		    omci_nokia_65286_attrs),
	LAYOUT_DESC(65287, "Nokia ME 65287", OMCI_OLT_PROFILE_NOKIA_ALCL,
		    OLT_CREATED_ACTIONS, 0, OMCI_GENMASK(15, 11),
		    OMCI_GENMASK(15, 11), 7, omci_nokia_65287_attrs),
	LAYOUT_DESC(65288, "Nokia ME 65288", OMCI_OLT_PROFILE_NOKIA_ALCL,
		    OLT_CREATED_ACTIONS, 0, OMCI_GENMASK(15, 6),
		    OMCI_GENMASK(15, 6), 39, omci_nokia_65288_attrs),
	LAYOUT_DESC(65289, "Nokia ME 65289", OMCI_OLT_PROFILE_NOKIA_ALCL,
		    OLT_CREATED_ACTIONS, 0, OMCI_GENMASK(15, 1),
		    OMCI_GENMASK(15, 1), 109, omci_nokia_65289_attrs),
	LAYOUT_DESC(65290, "Nokia ME 65290", OMCI_OLT_PROFILE_NOKIA_ALCL,
		    OLT_CREATED_ACTIONS, 0, OMCI_GENMASK(15, 2),
		    OMCI_GENMASK(15, 2), 58, omci_nokia_65290_attrs),
	LAYOUT_DESC(65291, "Nokia ME 65291", OMCI_OLT_PROFILE_NOKIA_ALCL,
		    OLT_CREATED_ACTIONS, 0, OMCI_GENMASK(15, 0),
		    OMCI_GENMASK(15, 0), 81, omci_nokia_65291_attrs),
	LAYOUT_DESC(65292, "Nokia ME 65292", OMCI_OLT_PROFILE_NOKIA_ALCL,
		    OLT_CREATED_ACTIONS, 0, OMCI_GENMASK(15, 6),
		    OMCI_GENMASK(15, 6), 117, omci_nokia_65292_attrs),
	LAYOUT_DESC(65293, "Nokia ME 65293", OMCI_OLT_PROFILE_NOKIA_ALCL,
		    OLT_CREATED_ACTIONS, 0, OMCI_GENMASK(15, 0),
		    OMCI_GENMASK(15, 0), 216, omci_nokia_65293_attrs),
	LAYOUT_DESC(65298, "Nokia ME 65298", OMCI_OLT_PROFILE_NOKIA_ALCL,
		    STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		    OMCI_GENMASK(15, 13), OMCI_GENMASK(15, 13), 5,
		    omci_nokia_65298_attrs),
	LAYOUT_DESC(65299, "Nokia ME 65299 PM history data",
		    OMCI_OLT_PROFILE_NOKIA_ALCL, PM_ACTIONS, 0,
		    OMCI_GENMASK(15, 13), OMCI_BIT(14), 5,
		    omci_nokia_65299_attrs),
	LAYOUT_DESC(65300, "Nokia ME 65300 PM history data",
		    OMCI_OLT_PROFILE_NOKIA_ALCL, PM_ACTIONS, 0,
		    OMCI_GENMASK(15, 12), OMCI_BIT(14), 12,
		    omci_nokia_65300_attrs),
	LAYOUT_DESC(65301, "Nokia ME 65301", OMCI_OLT_PROFILE_NOKIA_ALCL,
		    OLT_CREATED_ACTIONS, 0, OMCI_GENMASK(15, 3),
		    OMCI_GENMASK(15, 3), 57, omci_nokia_65301_attrs),
	LAYOUT_DESC(65302, "Nokia ME 65302", OMCI_OLT_PROFILE_NOKIA_ALCL,
		    STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED, OMCI_BIT(15),
		    OMCI_BIT(15), 1, omci_nokia_65302_attrs),
	LAYOUT_DESC(65303, "Nokia ME 65303", OMCI_OLT_PROFILE_NOKIA_ALCL,
		    STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED, OMCI_BIT(15),
		    OMCI_BIT(15), 2, omci_nokia_65303_attrs),
	LAYOUT_DESC(65304, "Nokia ME 65304", OMCI_OLT_PROFILE_NOKIA_ALCL,
		    STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		    OMCI_GENMASK(15, 6), OMCI_GENMASK(15, 6), 39,
		    omci_nokia_65304_attrs),
	LAYOUT_DESC(65307, "Nokia ME 65307", OMCI_OLT_PROFILE_NOKIA_ALCL,
		    STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		    OMCI_GENMASK(15, 8), OMCI_GENMASK(15, 8), 13,
		    omci_nokia_65307_attrs),
	LAYOUT_DESC(65308, "Nokia ME 65308 PM history data",
		    OMCI_OLT_PROFILE_NOKIA_ALCL, PM_ACTIONS, 0,
		    OMCI_GENMASK(15, 2), OMCI_BIT(14), 51,
		    omci_nokia_65308_attrs),
	LAYOUT_DESC(65309, "Nokia ME 65309 PM history data",
		    OMCI_OLT_PROFILE_NOKIA_ALCL, PM_ACTIONS, 0,
		    OMCI_GENMASK(15, 6), OMCI_BIT(14), 35,
		    omci_nokia_65309_attrs),
	LAYOUT_DESC(65311, "Nokia ME 65311", OMCI_OLT_PROFILE_NOKIA_ALCL,
		    STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		    OMCI_GENMASK(15, 3), OMCI_GENMASK(15, 3), 79,
		    omci_nokia_65311_attrs),
	LAYOUT_DESC(65312, "Nokia ME 65312", OMCI_OLT_PROFILE_NOKIA_ALCL,
		    STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		    OMCI_GENMASK(15, 0), OMCI_GENMASK(15, 0), 28,
		    omci_nokia_65312_attrs),
	LAYOUT_DESC(65313, "Nokia ME 65313 PM history data",
		    OMCI_OLT_PROFILE_NOKIA_ALCL, PM_ACTIONS, 0,
		    OMCI_GENMASK(15, 0), OMCI_BIT(14), 107,
		    omci_nokia_65313_attrs),
	LAYOUT_DESC(65318, "Nokia ME 65318", OMCI_OLT_PROFILE_NOKIA_ALCL,
		    STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED, OMCI_BIT(15),
		    OMCI_BIT(15), 1, omci_nokia_65318_attrs),
	LAYOUT_DESC(65326, "Nokia ME 65326", OMCI_OLT_PROFILE_NOKIA_ALCL,
		    OLT_CREATED_ACTIONS, 0, OMCI_GENMASK(15, 14),
		    OMCI_GENMASK(15, 14), 3, omci_nokia_65326_attrs),
	LAYOUT_DESC(65333, "Nokia ME 65333 PM history data",
		    OMCI_OLT_PROFILE_NOKIA_ALCL, PM_ACTIONS, 0,
		    OMCI_GENMASK(15, 12), OMCI_BIT(14), 11,
		    omci_nokia_65333_attrs),
	LAYOUT_DESC(65334, "Nokia ME 65334 PM history data",
		    OMCI_OLT_PROFILE_NOKIA_ALCL, PM_ACTIONS, 0,
		    OMCI_GENMASK(15, 13), OMCI_BIT(14), 7,
		    omci_nokia_65334_attrs),
	LAYOUT_DESC(65335, "Nokia ME 65335", OMCI_OLT_PROFILE_NOKIA_ALCL,
		    STANDARD_ACTIONS, OMCI_ME_F_ONU_CREATED,
		    OMCI_GENMASK(15, 13), OMCI_GENMASK(15, 13), 29,
		    omci_nokia_65335_attrs),
};

static bool omci_class_name_contains(const char *name, const char *needle)
{
	return strstr(name, needle);
}

static __u8 omci_class_category(__u16 class_id, const char *name)
{
	if ((class_id >= 240 && class_id <= 255) ||
	    (class_id >= 350 && class_id <= 399) || class_id >= 65280)
		return OMCI_CLASS_CATEGORY_VENDOR;
	if ((class_id >= 172 && class_id <= 239) ||
	    omci_class_name_contains(name, "Reserved") ||
	    omci_class_name_contains(name, "Intentionally left blank"))
		return OMCI_CLASS_CATEGORY_RESERVED;
	if (omci_class_name_contains(name, "performance monitoring") ||
	    omci_class_name_contains(name, "PM history") ||
	    omci_class_name_contains(name, "monitoring history"))
		return OMCI_CLASS_CATEGORY_PERFORMANCE;
	if (omci_class_name_contains(name, "xDSL") ||
	    omci_class_name_contains(name, "VDSL") ||
	    omci_class_name_contains(name, "FAST") ||
	    omci_class_name_contains(name, "EFM bonding"))
		return OMCI_CLASS_CATEGORY_XDSL;
	if (omci_class_name_contains(name, "VoIP") ||
	    omci_class_name_contains(name, "SIP") ||
	    omci_class_name_contains(name, "MGC") ||
	    omci_class_name_contains(name, "RTP") ||
	    omci_class_name_contains(name, "Voice") ||
	    omci_class_name_contains(name, "POTS"))
		return OMCI_CLASS_CATEGORY_VOICE;
	if (omci_class_name_contains(name, "Multicast"))
		return OMCI_CLASS_CATEGORY_MULTICAST;
	if (omci_class_name_contains(name, "security") ||
	    omci_class_name_contains(name, "Authentication") ||
	    omci_class_name_contains(name, "Dot1X") ||
	    omci_class_name_contains(name, "Radius"))
		return OMCI_CLASS_CATEGORY_SECURITY;
	if (omci_class_name_contains(name, "IP ") ||
	    omci_class_name_contains(name, "TCP/UDP") ||
	    omci_class_name_contains(name, "ARP") ||
	    omci_class_name_contains(name, "ICMP") ||
	    omci_class_name_contains(name, "TR-069") ||
	    omci_class_name_contains(name, "SNMP") ||
	    omci_class_name_contains(name, "Network address"))
		return OMCI_CLASS_CATEGORY_LAYER3;
	if (omci_class_name_contains(name, "VLAN") ||
	    omci_class_name_contains(name, "MAC bridge") ||
	    omci_class_name_contains(name, "Ethernet") ||
	    omci_class_name_contains(name, "802.1p") ||
	    omci_class_name_contains(name, "Dot1ag") ||
	    omci_class_name_contains(name, "OpenFlow"))
		return OMCI_CLASS_CATEGORY_LAYER2;
	if (omci_class_name_contains(name, "UNI"))
		return OMCI_CLASS_CATEGORY_UNI;
	if (omci_class_name_contains(name, "ANI") ||
	    omci_class_name_contains(name, "GEM") ||
	    omci_class_name_contains(name, "T-CONT") ||
	    omci_class_name_contains(name, "PON") ||
	    omci_class_name_contains(name, "Traffic scheduler") ||
	    omci_class_name_contains(name, "Priority queue"))
		return OMCI_CLASS_CATEGORY_ANI;
	if (class_id <= 7 || class_id == 133 || class_id == 159 ||
	    class_id == 160 || class_id == 256 || class_id == 257 ||
	    class_id == 297 || class_id == 331 || class_id == 336 ||
	    class_id == 441 || class_id == 456 || class_id == 460)
		return OMCI_CLASS_CATEGORY_EQUIPMENT;
	if (class_id == 137 || class_id == 157 || class_id == 158 ||
	    class_id == 287 || class_id == 288 || class_id == 289 ||
	    class_id == 307 || class_id == 308 || class_id == 318 ||
	    class_id == 330 || class_id == 440 || class_id == 457)
		return OMCI_CLASS_CATEGORY_MANAGEMENT;
	if (class_id < 256)
		return OMCI_CLASS_CATEGORY_LEGACY;

	return OMCI_CLASS_CATEGORY_OTHER;
}

static __u32 omci_class_flags(__u16 class_id, const char *name)
{
	__u32 flags = OMCI_CLASS_F_STANDARD;
	__u8 category = omci_class_category(class_id, name);

	if (omci_class_name_contains(name, "deprecated") ||
	    omci_class_name_contains(name, "obsolete"))
		flags |= OMCI_CLASS_F_DEPRECATED;
	if (category == OMCI_CLASS_CATEGORY_RESERVED)
		flags |= OMCI_CLASS_F_RESERVED;
	if (category == OMCI_CLASS_CATEGORY_VENDOR)
		flags |= OMCI_CLASS_F_VENDOR_SPECIFIC;
	if (category == OMCI_CLASS_CATEGORY_PERFORMANCE)
		flags |= OMCI_CLASS_F_PERFORMANCE;
	if (omci_class_name_contains(name, "table") || class_id == 84 ||
	    class_id == 145 || class_id == 171)
		flags |= OMCI_CLASS_F_TABLE;

	return flags;
}

/*
 * The description of a class. A vendor class only exists in the profile of that
 * vendor.
 */
const struct omci_me_desc *omci_me_lookup_profile(__u8 profile, __u16 class_id)
{
	unsigned int i;

	if (profile == OMCI_OLT_PROFILE_UNSPEC ||
	    profile == OMCI_OLT_PROFILE_AUTO)
		profile = OMCI_OLT_PROFILE_GENERIC;

	if (profile > OMCI_OLT_PROFILE_GENEXIS)
		return NULL;

	for (i = 0; i < OMCI_ARRAY_SIZE(omci_me_descs); i++) {
		const struct omci_me_desc *desc = &omci_me_descs[i];

		if (desc->class_id == class_id &&
		    (desc->profile_mask & OMCI_PROFILE_BIT(profile)))
			return desc;
	}

	return NULL;
}

/*
 * Does the ONU answer for this class? A standard class without a description is
 * only stored.
 */
bool omci_me_active_profile(__u8 profile, __u16 class_id)
{
	const struct omci_me_desc *desc;

	if (profile > OMCI_OLT_PROFILE_GENEXIS)
		return false;
	desc = omci_me_lookup_profile(profile, class_id);
	if (desc)
		return true;

	/* Standard catalogue entries remain available as shadow objects. */
	return class_id < 240 || (class_id >= 256 && class_id < 350) ||
	       (class_id >= 400 && class_id <= 452);
}

bool omci_me_action_allowed_profile(__u8 profile, __u16 class_id,
				    __u8 message_type)
{
	const struct omci_me_desc *desc = omci_me_lookup_profile(profile, class_id);

	if (!desc)
		return omci_me_active_profile(profile, class_id);
	if (message_type >= 32)
		return false;

	return !!(desc->actions & OMCI_BIT(message_type));
}

static const struct omci_attr_desc *
omci_me_find_attr(const struct omci_me_desc *desc, __u16 mask)
{
	unsigned int i;

	for (i = 0; i < desc->num_attrs; i++)
		if (desc->attrs[i].mask == mask)
			return &desc->attrs[i];

	return NULL;
}

/*
 * A Create carries the values of the Set-by-create attributes in their order,
 * without a mask
 */
int omci_me_decode_create_data(const struct omci_me_desc *desc,
			       __u8 *object_data, __u16 *object_mask,
			       const __u8 *data, size_t len)
{
	unsigned int i;
	__u16 mask = 0;

	if (!desc)
		return 0;
	if (!object_data || !object_mask || (!data && len))
		return -EINVAL;
	for (i = 0; i < desc->num_attrs; i++) {
		const struct omci_attr_desc *attr = &desc->attrs[i];

		if (!(attr->access & OMCI_ATTR_ACCESS_SET_CREATE))
			continue;
		/*
		 * A vendor ME can have more Set-by-create attributes than a
		 * baseline message holds. The OLT sets the others later.
		 */
		if ((desc->flags & OMCI_ME_F_VENDOR) && len < attr->len)
			break;
		if (attr->offset + attr->len > OMCI_MAX_ATTR_DATA ||
		    len < attr->len)
			return -EINVAL;
		memcpy(object_data + attr->offset, data, attr->len);
		data += attr->len;
		len -= attr->len;
		mask |= attr->mask;
	}
	*object_mask |= mask;

	return 0;
}

/*
 * A Set carries a mask and the values of the attributes in it, attribute 1
 * first
 */
int omci_me_decode_set_data(const struct omci_me_desc *desc,
			    __u8 *object_data, __u16 *object_mask, __u16 mask,
			    const __u8 *data, size_t len)
{
	unsigned int bit;

	if (!desc)
		return 0;
	if (!object_data || !object_mask || (!data && len))
		return -EINVAL;
	if (mask & ~desc->valid_attr_mask)
		return -EINVAL;

	for (bit = 0; bit < 16; bit++) {
		const struct omci_attr_desc *attr;
		__u16 attr_mask = OMCI_BIT(15 - bit);

		if (!(mask & attr_mask))
			continue;
		attr = omci_me_find_attr(desc, attr_mask);
		if (!attr || !(attr->access & OMCI_ATTR_ACCESS_WRITE))
			return -EACCES;
		if (attr->offset + attr->len > OMCI_MAX_ATTR_DATA ||
		    len < attr->len)
			return -EINVAL;
		memcpy(object_data + attr->offset, data, attr->len);
		data += attr->len;
		len -= attr->len;
	}
	*object_mask |= mask;

	return 0;
}

/*
 * Put the attributes of @mask in a Get response. @encoded_mask names the ones
 * that are readable and fit.
 */
int omci_me_encode_data(const struct omci_me_desc *desc,
			const __u8 *object_data,
			__u16 mask, __u8 *data, size_t len,
			__u16 *encoded_mask, size_t *encoded_len)
{
	size_t used = 0;
	unsigned int bit;
	__u16 encoded = 0;

	if (!desc)
		return -ENOENT;
	if (!object_data || (!data && len))
		return -EINVAL;
	mask &= desc->valid_attr_mask;
	for (bit = 0; bit < 16; bit++) {
		const struct omci_attr_desc *attr;
		__u16 attr_mask = OMCI_BIT(15 - bit);

		if (!(mask & attr_mask))
			continue;
		attr = omci_me_find_attr(desc, attr_mask);
		if (!attr || !(attr->access & OMCI_ATTR_ACCESS_READ))
			continue;
		if (attr->offset + attr->len > OMCI_MAX_ATTR_DATA)
			return -EINVAL;
		if (len - used < attr->len)
			continue;
		memcpy(data + used, object_data + attr->offset, attr->len);
		used += attr->len;
		encoded |= attr_mask;
	}
	if (encoded_mask)
		*encoded_mask = encoded;
	if (encoded_len)
		*encoded_len = used;

	return encoded ? 0 : -ENOSPC;
}

unsigned int omci_me_attr_count_profile(__u8 profile)
{
	unsigned int count = 0;
	unsigned int i;

	for (i = 0; i < OMCI_ARRAY_SIZE(omci_me_descs); i++) {
		const struct omci_me_desc *desc = &omci_me_descs[i];

		if (omci_me_lookup_profile(profile, desc->class_id) != desc)
			continue;
		count += desc->num_attrs;
	}

	return count;
}

/*
 * The Attribute ME (class 289) has an instance for each attribute, so each needs
 * a number that is unique in the ONU. Count through all classes to make one.
 */
int omci_me_attr_id_profile(__u8 profile, __u16 class_id,
			    unsigned int attr_index, __u16 *attr_id)
{
	unsigned int next_id = 1;
	unsigned int i;

	if (!attr_id)
		return -EINVAL;

	for (i = 0; i < OMCI_ARRAY_SIZE(omci_me_descs); i++) {
		const struct omci_me_desc *desc = &omci_me_descs[i];

		if (omci_me_lookup_profile(profile, desc->class_id) != desc)
			continue;
		if (desc->class_id == class_id) {
			if (attr_index >= desc->num_attrs)
				return -ENOENT;
			if (next_id + attr_index > 0xffffU)
				return -EOVERFLOW;
			*attr_id = next_id + attr_index;
			return 0;
		}
		if (next_id + desc->num_attrs > 0xffffU)
			return -EOVERFLOW;
		next_id += desc->num_attrs;
	}

	return -ENOENT;
}

int omci_me_attr_get_profile(__u8 profile, __u16 attr_id,
			     __u16 *class_id, unsigned int *attr_index,
			     const struct omci_me_desc **me_desc,
			     const struct omci_attr_desc **me_attr)
{
	unsigned int next_id = 1;
	unsigned int i;

	if (!attr_id)
		return -EINVAL;

	for (i = 0; i < OMCI_ARRAY_SIZE(omci_me_descs); i++) {
		const struct omci_me_desc *desc = &omci_me_descs[i];
		unsigned int index;

		if (omci_me_lookup_profile(profile, desc->class_id) != desc)
			continue;
		if (attr_id < next_id || attr_id >= next_id + desc->num_attrs) {
			next_id += desc->num_attrs;
			continue;
		}

		index = attr_id - next_id;
		if (class_id)
			*class_id = desc->class_id;
		if (attr_index)
			*attr_index = index;
		if (me_desc)
			*me_desc = desc;
		if (me_attr)
			*me_attr = &desc->attrs[index];
		return 0;
	}

	return -ENOENT;
}

const char *omci_me_class_name(__u8 profile, __u16 class_id)
{
	const struct omci_me_desc *desc = omci_me_lookup_profile(profile, class_id);
	unsigned int i;

	if (desc)
		return desc->name;
	for (i = 0; i < OMCI_ARRAY_SIZE(omci_me_descs); i++)
		if (omci_me_descs[i].class_id == class_id)
			return omci_me_descs[i].name;
	for (i = 0; i < OMCI_ARRAY_SIZE(omci_classes); i++)
		if (omci_classes[i].class_id == class_id)
			return omci_classes[i].name;

	if (class_id >= 172 && class_id <= 239)
		return "Reserved for future managed entities";
	if (class_id >= 240 && class_id <= 255)
		return "Reserved for vendor-specific managed entities";
	if (class_id >= 350 && class_id <= 399)
		return "Vendor-specific managed entity";
	if (class_id >= 453 && class_id <= 65279)
		return "Reserved for future standardization";
	if (class_id >= 65280)
		return "Vendor-specific managed entity";

	return "Unassigned managed entity";
}

int omci_me_class_get_profile(__u8 profile, __u16 class_id,
			      struct omci_me_class *class)
{
	const struct omci_me_desc *desc;
	const char *name;

	if (!class)
		return -EINVAL;
	if (!omci_me_active_profile(profile, class_id))
		return -ENOENT;

	desc = omci_me_lookup_profile(profile, class_id);
	name = omci_me_class_name(profile, class_id);
	class->class_id = class_id;
	class->category = desc ? desc->category :
			  omci_class_category(class_id, name);
	class->support = desc ? desc->support : OMCI_CLASS_SUPPORT_SHADOW;
	class->flags = omci_class_flags(class_id, name);
	if (desc) {
		if (desc->flags & OMCI_ME_F_VENDOR)
			class->flags |= OMCI_CLASS_F_VENDOR_SPECIFIC;
		if (desc->flags & OMCI_ME_F_DATAPATH)
			class->flags |= OMCI_CLASS_F_DATAPATH;
	}
	class->name = name;

	return 0;
}

int omci_me_class_next_profile(__u8 profile, __u32 index,
			       struct omci_me_class *class, __u32 *next_index)
{
	__u32 position = 0;
	unsigned int i;

	if (!class || !next_index)
		return -EINVAL;

	for (i = 0; i < OMCI_ARRAY_SIZE(omci_classes); i++) {
		if (!omci_me_active_profile(profile, omci_classes[i].class_id))
			continue;
		if (position++ < index)
			continue;
		omci_me_class_get_profile(profile, omci_classes[i].class_id, class);
		*next_index = index + 1;
		return 0;
	}
	for (i = 0; i < OMCI_ARRAY_SIZE(omci_me_descs); i++) {
		__u16 class_id = omci_me_descs[i].class_id;
		unsigned int j;
		bool catalogued = false;

		for (j = 0; j < OMCI_ARRAY_SIZE(omci_classes); j++)
			if (omci_classes[j].class_id == class_id) {
				catalogued = true;
				break;
			}
		if (catalogued || omci_me_lookup_profile(profile, class_id) != &omci_me_descs[i])
			continue;
		if (position++ < index)
			continue;
		omci_me_class_get_profile(profile, class_id, class);
		*next_index = index + 1;
		return 0;
	}

	return -ENOENT;
}
