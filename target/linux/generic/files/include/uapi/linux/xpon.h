/* SPDX-License-Identifier: GPL-2.0 WITH Linux-syscall-note */
#ifndef _UAPI_LINUX_XPON_H
#define _UAPI_LINUX_XPON_H

#include <linux/types.h>

#define XPON_GENL_NAME			"pon"
#define XPON_GENL_VERSION		4

#define XPON_OAM_FRAME_MAX		1514
#define XPON_OMCI_PDU_MAX		1980
#define XPON_MAX_CONFIG_LEN		64
#define XPON_SN_LEN			8
#define XPON_VENDOR_ID_LEN		4
#define XPON_PASSWORD_LEN		10
#define XPON_REG_ID_LEN			36
#define XPON_LOID_LEN			24
#define XPON_LOID_PW_LEN		12
#define XPON_EQUIP_ID_LEN		20
#define XPON_VERSION_LEN		14

/* Multicast group names */
#define XPON_MCGRP_EVENTS		"events"
#define XPON_MCGRP_MONITOR		"monitor"

/* Bits of XPON_ATTR_CHANGED */
#define XPON_EVENT_READINESS		(1U << 0)
#define XPON_EVENT_MODE			(1U << 1)
#define XPON_EVENT_REGISTRATION		(1U << 2)
#define XPON_EVENT_CARRIER		(1U << 3)
#define XPON_EVENT_OPTICAL		(1U << 4)
#define XPON_EVENT_CRYPTO		(1U << 5)
#define XPON_EVENT_TCONT		(1U << 6)
#define XPON_EVENT_GEM			(1U << 7)
#define XPON_EVENT_LINK			(1U << 8)
#define XPON_EVENT_ENDPOINT		(1U << 9)
#define XPON_EVENT_RULE			(1U << 10)
#define XPON_EVENT_OMCI			(1U << 11)
#define XPON_EVENT_OAM			(1U << 12)
#define XPON_EVENT_CONFIG		(1U << 13)
#define XPON_EVENT_DYING_GASP		(1U << 14)
#define XPON_EVENT_REJECT		(1U << 15)

/* Bits of XPON_ATTR_TELEM_VALID */
#define XPON_TELEM_TEMP			(1U << 0)
#define XPON_TELEM_BOSA_TEMP		(1U << 1)
#define XPON_TELEM_VOLTAGE		(1U << 2)
#define XPON_TELEM_BIAS			(1U << 3)
#define XPON_TELEM_TX_POWER		(1U << 4)
#define XPON_TELEM_RX_POWER		(1U << 5)
#define XPON_TELEM_ALARMS		(1U << 6)

/* Technology identifiers (rate is carried separately in rx/tx_rate_mbps). */
enum xpon_uapi_tech {
	XPON_UAPI_TECH_UNSPEC = 0,
	XPON_UAPI_TECH_GPON,
	XPON_UAPI_TECH_EPON,
};

enum xpon_hw_readiness_uapi {
	XPON_UAPI_HW_WAIT_NETDEV = 0,
	XPON_UAPI_HW_WAIT_PHY,
	XPON_UAPI_HW_WAIT_OPTICAL,
	XPON_UAPI_HW_CALIBRATING,
	XPON_UAPI_HW_READY,
	XPON_UAPI_HW_ACTIVE,
	XPON_UAPI_HW_FAULTED,
};

enum xpon_registration_state {
	XPON_REGISTRATION_DOWN = 0,
	XPON_REGISTRATION_DISCOVERY,
	XPON_REGISTRATION_RANGING,
	XPON_REGISTRATION_REGISTERING,
	XPON_REGISTRATION_OPERATIONAL,
	XPON_REGISTRATION_POPUP,
	XPON_REGISTRATION_EMERGENCY_STOP,
};

enum xpon_endpoint_type {
	XPON_ENDPOINT_GEM = 0,
	XPON_ENDPOINT_LLID,
};

enum xpon_link_state {
	XPON_LINK_DISABLED = 0,
	XPON_LINK_WAIT,
	XPON_LINK_REGISTERING,
	XPON_LINK_REGISTERED,
};

enum xpon_gem_direction_uapi {
	XPON_UAPI_GEM_DIR_UNI_TO_ANI = 1,
	XPON_UAPI_GEM_DIR_ANI_TO_UNI = 2,
	XPON_UAPI_GEM_DIR_BIDIR = 3,
};

enum xpon_gem_type_uapi {
	XPON_UAPI_GEM_UNICAST = 0,
	XPON_UAPI_GEM_MULTICAST,
	XPON_UAPI_GEM_BROADCAST,
	XPON_UAPI_GEM_OMCC,
};

enum xpon_crypto_mode_uapi {
	XPON_UAPI_CRYPTO_NONE = 0,
	XPON_UAPI_CRYPTO_GPON_AES128_CTR,
	XPON_UAPI_CRYPTO_EPON_TRIPLE_CHURN,
	XPON_UAPI_CRYPTO_EPON_AES128,
};

enum xpon_crypto_state_uapi {
	XPON_UAPI_CRYPTO_OFF = 0,
	XPON_UAPI_CRYPTO_PENDING,
	XPON_UAPI_CRYPTO_ACTIVE,
	XPON_UAPI_CRYPTO_ERROR,
};

enum xpon_crypto_dir_uapi {
	XPON_UAPI_CRYPTO_DIR_NONE = 0,
	XPON_UAPI_CRYPTO_DIR_DOWNSTREAM,
	XPON_UAPI_CRYPTO_DIR_UPSTREAM,
	XPON_UAPI_CRYPTO_DIR_BIDIR,
};

enum xpon_config_key {
	XPON_CFG_UNSPEC = 0,
	XPON_CFG_SERIAL_NUMBER,
	XPON_CFG_VENDOR_ID,
	XPON_CFG_PASSWORD,
	XPON_CFG_REG_ID,
	XPON_CFG_LOID,
	XPON_CFG_LOID_PASSWORD,
	XPON_CFG_EQUIPMENT_ID,
	XPON_CFG_HW_VERSION,
	XPON_CFG_SW_VERSION_0,
	XPON_CFG_SW_VERSION_1,
	XPON_CFG_DYING_GASP,
	XPON_CFG_TRANSMIT,

	__XPON_CFG_MAX,
};
#define XPON_CFG_MAX (__XPON_CFG_MAX - 1)

enum xpon_config_source {
	XPON_CFG_SRC_UNSPEC = 0,
	XPON_CFG_SRC_DEFAULT,
	XPON_CFG_SRC_DT,
	XPON_CFG_SRC_NVMEM,
	XPON_CFG_SRC_DRIVER,
	XPON_CFG_SRC_NETLINK,
	XPON_CFG_SRC_SYSFS,
};

enum xpon_reject_by_uapi {
	XPON_UAPI_REJECT_BY_ONU = 0,
	XPON_UAPI_REJECT_BY_OLT,
};

/* Each layer gives XPON_ATTR_REJECT_ID its meaning. */
enum xpon_reject_layer_uapi {
	XPON_UAPI_REJECT_PLOAM = 0,	/* message type, or 0 without a message */
	XPON_UAPI_REJECT_OMCI,		/* class << 16 | instance */
	XPON_UAPI_REJECT_TCONT,		/* Alloc-ID */
	XPON_UAPI_REJECT_GEM,		/* GEM Port-ID */
	XPON_UAPI_REJECT_RULE,		/* rule ID */
	XPON_UAPI_REJECT_UNI,		/* UNI ID */
};

enum xpon_rule_origin_uapi {
	XPON_UAPI_RULE_USER = 0,
	XPON_UAPI_RULE_OMCI,
	XPON_UAPI_RULE_OAM,
};

/*
 * Values of XPON_ATTR_ACT_*_VID and XPON_ATTR_ACT_*_PCP that are no VLAN ID
 * or priority. They follow the treatment fields of the extended VLAN tagging
 * operation in ITU-T G.988, clause 9.3.13.
 */
#define XPON_RULE_VID_COPY_INNER	4096
#define XPON_RULE_VID_COPY_OUTER	4097
#define XPON_RULE_PCP_COPY_INNER	8
#define XPON_RULE_PCP_COPY_OUTER	9
#define XPON_RULE_PCP_DSCP		10	/* from XPON_ATTR_DSCP_MAP */
#define XPON_RULE_PCP_KEEP		0xff

/* 3-bit priorities for the 64 DSCP values, packed as in G.988 */
#define XPON_DSCP_MAP_LEN		24

/*
 * What to do downstream with the tags of a bidirectional rule. The values
 * are those of the downstream mode in ITU-T G.988, clause 9.3.13.
 */
enum xpon_rule_ds_mode_uapi {
	XPON_UAPI_DS_INVERSE = 0,	/* undo the upstream action */
	XPON_UAPI_DS_KEEP,		/* pass the frame unchanged */
	XPON_UAPI_DS_VID_PCP_PASS,	/* match both, pass the others */
	XPON_UAPI_DS_VID_PASS,		/* match the VLAN ID, pass the others */
	XPON_UAPI_DS_PCP_PASS,		/* match the priority, pass the others */
	XPON_UAPI_DS_VID_PCP_DROP,	/* match both, drop the others */
	XPON_UAPI_DS_VID_DROP,		/* match the VLAN ID, drop the others */
	XPON_UAPI_DS_PCP_DROP,		/* match the priority, drop the others */
	XPON_UAPI_DS_DROP,		/* drop all frames */
};

/*
 * The match and the action always describe the upstream frame. A rule that is
 * only for downstream frames also undoes the action.
 */
enum xpon_rule_dir_uapi {
	XPON_UAPI_RULE_UPSTREAM = 1,
	XPON_UAPI_RULE_DOWNSTREAM = 2,
	XPON_UAPI_RULE_BIDIR = 3,
};

/* Unified Generic Netlink commands for the entire xPON subsystem */
enum xpon_cmd {
	XPON_CMD_UNSPEC = 0,

	/* Device, mode & 1:1 config */
	XPON_CMD_DEV_GET,
	XPON_CMD_MODE_SET,
	XPON_CMD_CONFIG_GET,
	XPON_CMD_CONFIG_SET,

	/* Global HW/SW status, telemetry & encryption */
	XPON_CMD_STATE_GET,
	XPON_CMD_HW_STATUS_GET,
	XPON_CMD_TELEMETRY_GET,
	XPON_CMD_CRYPTO_GET,
	XPON_CMD_EVENT,

	/* GPON */
	XPON_CMD_PLOAM_GET,
	XPON_CMD_TCONT_GET,
	XPON_CMD_TCONT_SET,
	XPON_CMD_GEM_GET,
	XPON_CMD_GEM_SET,

	/* EPON */
	XPON_CMD_LINK_GET,
	XPON_CMD_LINK_SET,
	XPON_CMD_REPORT_GET,
	XPON_CMD_REPORT_SET,

	/* UNIs, logical endpoints & ANI/UNI offload rules */
	XPON_CMD_UNI_GET,
	XPON_CMD_UNI_SET,
	XPON_CMD_ENDPOINT_NEW,
	XPON_CMD_ENDPOINT_GET,
	XPON_CMD_ENDPOINT_SET,
	XPON_CMD_ENDPOINT_DEL,
	XPON_CMD_RULE_NEW,
	XPON_CMD_RULE_GET,
	XPON_CMD_RULE_DEL,

	/* OMCI transport. The MIB belongs to the daemon that is bound. */
	XPON_CMD_OMCI_GET,
	XPON_CMD_OMCI_SET,
	XPON_CMD_OMCI_BEGIN,		/* mark the services as stale */
	XPON_CMD_OMCI_COMMIT,		/* remove what is still stale */
	XPON_CMD_OMCI_BIND,
	XPON_CMD_OMCI_UNBIND,
	XPON_CMD_OMCI_TX,
	XPON_CMD_OMCI_RX,

	/* OAM transport */
	XPON_CMD_OAM_GET,
	XPON_CMD_OAM_BIND,
	XPON_CMD_OAM_UNBIND,
	XPON_CMD_OAM_TX,
	XPON_CMD_OAM_RX,

	/* Record of what the OLT or the ONU has refused */
	XPON_CMD_REJECT_GET,
	XPON_CMD_REJECT_CLEAR,

	__XPON_CMD_MAX,
};
#define XPON_CMD_MAX (__XPON_CMD_MAX - 1)

/* Unified Generic Netlink attributes */
enum xpon_attr {
	XPON_ATTR_UNSPEC = 0,

	/* Addressing */
	XPON_ATTR_DEV_ID,		/* u32: xpon device id */
	XPON_ATTR_IFINDEX,		/* u32: attached PON netdev ifindex */
	XPON_ATTR_NAME,			/* string */
	XPON_ATTR_PAD,

	/* Mode & capabilities */
	XPON_ATTR_TECH,			/* u8: enum xpon_uapi_tech */
	XPON_ATTR_RX_RATE_MBPS,		/* u32 */
	XPON_ATTR_TX_RATE_MBPS,		/* u32 */
	XPON_ATTR_MODE_FLAGS,		/* u32 */
	XPON_ATTR_AVAILABLE_MODES,	/* nested array of XPON_MODE_ATTR_* */
	XPON_ATTR_CAPABILITIES,		/* u32 */
	XPON_ATTR_MAX_TCONTS,		/* u16 */
	XPON_ATTR_MAX_GEMS,		/* u16 */
	XPON_ATTR_MAX_LINKS,		/* u16 */
	XPON_ATTR_MAX_ENDPOINTS,	/* u16 */
	XPON_ATTR_MAX_QUEUES,		/* u8 */
	XPON_ATTR_MAX_REPORT_SETS,	/* u8 */
	XPON_ATTR_UNI_COUNT,		/* u8 */

	/* 1:1 Config */
	XPON_ATTR_CONFIG_KEY,		/* u16: enum xpon_config_key */
	XPON_ATTR_CONFIG_VALUE,		/* binary/string */
	XPON_ATTR_CONFIG_SOURCE,	/* u8: enum xpon_config_source */

	/* Global state */
	XPON_ATTR_HW_READINESS,		/* u8: enum xpon_hw_readiness_uapi */
	XPON_ATTR_REGISTRATION,		/* u8: enum xpon_registration_state */
	XPON_ATTR_ADMIN_UP,		/* u8 */
	XPON_ATTR_CARRIER,		/* u8 */
	XPON_ATTR_SIGNAL_DETECT,	/* u8 */
	XPON_ATTR_LOS,			/* u8 */
	XPON_ATTR_CHANGED,		/* u32: event bitmask */

	/* Hardware status (superframes, EqD, ONU-ID, ToD, FEC, MAC/PHY PM) */
	XPON_ATTR_HW_VALID,		/* u32 */
	XPON_ATTR_SUPERFRAME,		/* u64 */
	XPON_ATTR_ONU_ID,		/* u16 */
	XPON_ATTR_EQD,			/* u32 */
	XPON_ATTR_TOD_SYNCED,		/* u8 */
	XPON_ATTR_TOD_SUPERFRAME,	/* u32 */
	XPON_ATTR_TOD_SEC,		/* u64 */
	XPON_ATTR_TOD_NSEC,		/* u32 */
	XPON_ATTR_FEC_DS,		/* u8 */
	XPON_ATTR_FEC_US,		/* u8 */
	XPON_ATTR_BIP_ERRORS,		/* u64 */
	XPON_ATTR_FEC_CORR_BYTES,	/* u32 */
	XPON_ATTR_FEC_CORR_CW,		/* u32 */
	XPON_ATTR_FEC_UNCORR_CW,	/* u32 */
	XPON_ATTR_FEC_TOTAL_CW,		/* u32 */
	XPON_ATTR_RX_FRAMES,		/* u64 */
	XPON_ATTR_TX_FRAMES,		/* u64 */
	XPON_ATTR_RX_CRC_ERRORS,	/* u64 */
	XPON_ATTR_RX_HEC_ERRORS,	/* u64 */
	XPON_ATTR_RX_LOF,		/* u32 */
	XPON_ATTR_FIFO_ERRORS,		/* u32 */

	/* Optical telemetry */
	XPON_ATTR_TELEM_VALID,		/* u32 */
	XPON_ATTR_TEMP_MC,		/* s32 */
	XPON_ATTR_BOSA_TEMP_MC,		/* s32 */
	XPON_ATTR_VOLTAGE_UV,		/* u32 */
	XPON_ATTR_BIAS_UA,		/* u32 */
	XPON_ATTR_TX_POWER_NW,		/* u32 */
	XPON_ATTR_RX_POWER_NW,		/* u32 */
	XPON_ATTR_OPTICAL_ALARMS,	/* u32 */
	XPON_ATTR_TX_FAULT,		/* u8 */
	XPON_ATTR_ROGUE_ONU,		/* u8 */

	/* Encryption (global & per-port) */
	XPON_ATTR_CRYPTO_MODE,		/* u8 */
	XPON_ATTR_CRYPTO_STATE,		/* u8 */
	XPON_ATTR_CRYPTO_DIR,		/* u8 */
	XPON_ATTR_CRYPTO_KEY_IDX,	/* u8 */
	XPON_ATTR_CRYPTO_SWITCH_SF,	/* u32 */
	XPON_ATTR_CRYPTO_EXCHANGES,	/* u32 */
	XPON_ATTR_PORT_ID,		/* u16: GEM Port-ID or LLID */
	XPON_ATTR_PORT_TYPE,		/* u8: endpoint_type */

	/* ITU-T PLOAM / T-CONT / GEM */
	XPON_ATTR_PLOAM_STATE,		/* u8 */
	XPON_ATTR_PLOAM_TO1_FAILS,	/* u32 */
	XPON_ATTR_PLOAM_RX_MSGS,	/* u32 */
	XPON_ATTR_PLOAM_TX_MSGS,	/* u32 */
	XPON_ATTR_PLOAM_DROPS,		/* u32 */
	XPON_ATTR_ALLOC_ID,		/* u16 */
	XPON_ATTR_ME_ID,		/* u16 */
	XPON_ATTR_TCONT_ME_ID,		/* u16 */
	XPON_ATTR_HW_SLOT,		/* u16 */
	XPON_ATTR_POLICY,		/* u8 */
	XPON_ATTR_HW_ACTIVE,		/* u8 */
	XPON_ATTR_GEM_PORT_ID,		/* u16 */
	XPON_ATTR_GEM_DIR,		/* u8 */
	XPON_ATTR_GEM_TYPE,		/* u8 */
	XPON_ATTR_GEM_COUNT,		/* u16 */
	XPON_ATTR_WEIGHTS,		/* 8 bytes: weight of each queue */
	XPON_ATTR_US_RATE,		/* u32: byte/s, 0 = no limit */
	XPON_ATTR_US_BURST,		/* u32: byte */
	XPON_ATTR_DS_RATE,		/* u32: byte/s, 0 = no limit */
	XPON_ATTR_DS_BURST,		/* u32: byte */

	/* IEEE EPON / LLID / REPORT */
	XPON_ATTR_ID,			/* u32: local object ID */
	XPON_ATTR_TYPE,			/* u8 */
	XPON_ATTR_WIRE_ID,		/* u16 */
	XPON_ATTR_SCHEDULER_ID,		/* u16 */
	XPON_ATTR_LINK_ID,		/* u32 */
	XPON_ATTR_LINK_STATE,		/* u8 */
	XPON_ATTR_MAC_ADDR,		/* 6 bytes */
	XPON_ATTR_RTT_TQ,		/* u32 */
	XPON_ATTR_TIME_DRIFT,		/* u32 */
	XPON_ATTR_QUEUE,		/* u8 */
	XPON_ATTR_ENABLED,		/* u8 */
	XPON_ATTR_NETDEV_IFINDEX,	/* u32 */
	XPON_ATTR_REPORT_SET,		/* u8 */
	XPON_ATTR_REPORT_SETS,		/* u8 */
	XPON_ATTR_THRESHOLD_TQ,		/* u32 */

	/* Stats */
	XPON_ATTR_RX_PACKETS,		/* u64 */
	XPON_ATTR_RX_BYTES,		/* u64 */
	XPON_ATTR_RX_DROPPED,		/* u64 */
	XPON_ATTR_TX_PACKETS,		/* u64 */
	XPON_ATTR_TX_BYTES,		/* u64 */
	XPON_ATTR_TX_ERRORS,		/* u64 */

	/* ANI/UNI Offload Rules */
	XPON_ATTR_RULE_ORIGIN,		/* u8 */
	XPON_ATTR_RULE_DIR,		/* u8 */
	XPON_ATTR_RULE_PRIORITY,	/* u16 */
	XPON_ATTR_UNI_ID,		/* u16 */
	XPON_ATTR_AUTONEG,		/* u8: auto detection of G.988 9.5.1 */
	XPON_ATTR_MAX_FRAME,		/* u16: byte, 0 = default */
	XPON_ATTR_PAUSE_QUANTA,		/* u16: 0 = no PAUSE frames */
	XPON_ATTR_AGEING,		/* u32: s, 0 = default */
	XPON_ATTR_LEARN_LIMIT,		/* u16: 0 = no limit */
	XPON_ATTR_OFFLOADED,		/* u8 */
	XPON_ATTR_RULE_DS_MODE,		/* u8: enum xpon_rule_ds_mode_uapi */
	XPON_ATTR_RULE_MULTICAST,	/* u8: the GEM port carries multicast */
	XPON_ATTR_DSCP_MAP,		/* XPON_DSCP_MAP_LEN bytes */
	XPON_ATTR_MATCH_TAG_COUNT,	/* u8 */
	XPON_ATTR_MATCH_OUTER_TPID,	/* u16 */
	XPON_ATTR_MATCH_OUTER_VID,	/* u16 */
	XPON_ATTR_MATCH_OUTER_PCP,	/* u8 */
	XPON_ATTR_MATCH_INNER_TPID,	/* u16 */
	XPON_ATTR_MATCH_INNER_VID,	/* u16 */
	XPON_ATTR_MATCH_INNER_PCP,	/* u8 */
	XPON_ATTR_MATCH_ETHERTYPE,	/* u16 */
	XPON_ATTR_ACT_DROP,		/* u8 */
	XPON_ATTR_ACT_POP_TAGS,		/* u8 */
	XPON_ATTR_ACT_PUSH_OUTER,	/* u8 */
	XPON_ATTR_ACT_OUTER_TPID,	/* u16 */
	XPON_ATTR_ACT_OUTER_VID,	/* u16 */
	XPON_ATTR_ACT_OUTER_PCP,	/* u8 */
	XPON_ATTR_ACT_PUSH_INNER,	/* u8 */
	XPON_ATTR_ACT_INNER_TPID,	/* u16 */
	XPON_ATTR_ACT_INNER_VID,	/* u16 */
	XPON_ATTR_ACT_INNER_PCP,	/* u8 */

	/* OMCI / OAM transport */
	XPON_ATTR_BOUND,		/* u8: a daemon handles the channel */
	XPON_ATTR_CHANNEL_UP,		/* u8 */
	XPON_ATTR_OPERATIONAL,		/* u8 */
	XPON_ATTR_SEQUENCE,		/* u64 */
	XPON_ATTR_FLAGS,		/* u32 */
	XPON_ATTR_FRAME,		/* binary: OMCI PDU or OAM frame */
	XPON_ATTR_GENERATION,		/* u32: changes when the OMCC does */

	/* Refusals */
	XPON_ATTR_REJECT_BY,		/* u8: enum xpon_reject_by_uapi */
	XPON_ATTR_REJECT_LAYER,		/* u8: enum xpon_reject_layer_uapi */
	XPON_ATTR_REJECT_ID,		/* u32: depends on the layer */
	XPON_ATTR_REJECT_DETAIL,	/* u8: PLOAM state or OMCI action */
	XPON_ATTR_REJECT_ERROR,		/* s32: -errno or OMCI result code */
	XPON_ATTR_REJECT_MASK,		/* u32: OMCI, unsupported << 16 | failed */
	XPON_ATTR_REJECT_REASON,	/* string */
	XPON_ATTR_REJECT_COUNT,		/* u32 */
	XPON_ATTR_REJECT_FIRST,		/* u64: ns since boot */
	XPON_ATTR_REJECT_LAST,		/* u64: ns since boot */

	XPON_ATTR_UNI_PCP,		/* u8: 0..7 or XPON_RULE_PCP_KEEP */
	XPON_ATTR_FEC_SECONDS,		/* u32 */
	XPON_ATTR_REJECT_MESSAGE,	/* binary: refused PLOAM or OMCI message */

	/* Upstream storm limits of a UNI in byte/s, 0 for the default */
	XPON_ATTR_FLOOD_RATE,		/* u32 */
	XPON_ATTR_BROADCAST_RATE,	/* u32 */
	XPON_ATTR_MULTICAST_RATE,	/* u32 */

	__XPON_ATTR_MAX,
};
#define XPON_ATTR_MAX (__XPON_ATTR_MAX - 1)

enum xpon_mode_nested_attr {
	XPON_MODE_ATTR_UNSPEC = 0,
	XPON_MODE_ATTR_TECH,
	XPON_MODE_ATTR_RX_RATE_MBPS,
	XPON_MODE_ATTR_TX_RATE_MBPS,
	XPON_MODE_ATTR_FLAGS,

	__XPON_MODE_ATTR_MAX,
};
#define XPON_MODE_ATTR_MAX (__XPON_MODE_ATTR_MAX - 1)

#endif /* _UAPI_LINUX_XPON_H */
