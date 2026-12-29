/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef __RTL960X_PON_REGS_H
#define __RTL960X_PON_REGS_H

#include <linux/bits.h>

/* Switch core */
#define SW_SC_WDATA			0x0003c
#define SW_SC_CMD			0x00040
#define   SW_SC_CMD_WRITE		BIT(17)
#define   SW_SC_CMD_READ		BIT(16)
#define   SW_SC_REG_LDO			0xfdca
#define SW_SC_DATA			0x00044
#define   SW_SC_LDO_DRAM_MASK		GENMASK(3, 2)
#define SW_FE_POLL_WD			0x000f4
#define   SW_FE_POLL_WD_PON		BIT(5)
#define SW_SOFTWARE_RST			0x00104
#define   SW_SOFTWARE_RST_SDS		BIT(0)
#define SW_THERMAL_CTRL_0		0x00130
#define SW_FORCE_P_ABLTY		0x00188	/* port 2 */
#define   SW_FORCE_P_ABLTY_LINK		BIT(4)
#define   SW_FORCE_P_ABLTY_DUPLEX	BIT(2)
#define   SW_FORCE_P_ABLTY_SPEED	GENMASK(1, 0)
#define   SW_FORCE_P_ABLTY_SPEED_1000	2
#define SW_ABLTY_FORCE_MODE		0x001bc	/* port 2 */
#define   SW_ABLTY_FORCE_MODE_ALL	0xfff
#define SW_SDS_CFG			0x001d0
#define   SW_SDS_CFG_MODE		GENMASK(4, 0)
#define   SW_SDS_CFG_MODE_GPON		0x08
#define   SW_SDS_CFG_MODE_OFF		0x1f
#define SW_SDS_FIB_STATUS		0x001e4
#define   SW_SDS_FIB_STATUS_SDET	BIT(17)
#define SW_DYNGASP_CTRL			0x001ec
#define   SW_DYNGASP_CTRL_CMP_INV	BIT(3)
#define SW_PON_TRAP_CFG			0x111f8
#define   SW_PON_TRAP_CFG_OMCI_PRI	GENMASK(2, 0)
#define SW_INTR_IMR			0x1d00c
#define SW_INTR_IMS			0x1d010
#define   SW_INTR_DYING_GASP		BIT(13)
#define   SW_INTR_GPON			BIT(10)

/* PON SerDes, part of the switch core */
#define SW_WSDS_ANA(n)			(0x22000 + (n) * 4)
#define SW_WSDS_DIG(n)			(0x22030 + (n) * 4)
/* SW_WSDS_DIG(0x00) */
#define   SW_WSDS_DIG00_RUN		0xf30
#define   SW_WSDS_GPON_RST_N		BIT(10)
#define   SW_WSDS_STOP_CLK		BIT(0)
/* SW_WSDS_DIG(0x02) and (0x03) */
#define   SW_WSDS_PDOWN_BEN		BIT(10)
#define   SW_WSDS_TXDIS_DELAY		GENMASK(6, 4)
#define   SW_WSDS_D2A_SEL		GENMASK(3, 0)
/* SW_WSDS_DIG(0x14) */
#define   SW_WSDS_PCS_EN		BIT(12)
/* SW_WSDS_DIG(0x18) */
#define   SW_WSDS_OPTIC_LOS_EPON	BIT(15)
#define   SW_WSDS_OPTIC_LOS_FORCE	BIT(14)
#define   SW_WSDS_OPTIC_LOS_FORCE_VAL	BIT(13)
#define   SW_WSDS_BEN_OE		BIT(12)
/* SW_WSDS_DIG(0x1d) */
#define   SW_WSDS_TX_RST_N		BIT(16)
#define   SW_WSDS_RX_RST_N		BIT(15)
#define   SW_WSDS_INF_RST_N		BIT(14)
/* SW_WSDS_DIG(0x1e), (0x2c) and (0x2d) */
#define   SW_WSDS_D2A_DELAY		GENMASK(5, 4)
#define   SW_WSDS_PCS_MODE		GENMASK(9, 8)
#define   SW_WSDS_PCS_MODE_GPON		BIT(8)
#define   SW_WSDS_BEN_FORCE		BIT(0)
#define SW_SDS_MISC(n)			(0x22500 + (n) * 4)
#define   SW_SDS_MISC0_RX_EN		BIT(5)
#define   SW_SDS_MISC0_RX_EN_FORCE	BIT(4)
#define   SW_SDS_MISC1_SPEED		GENMASK(7, 5)
#define   SW_SDS_MISC1_SPEED_GPON	BIT(5)
#define   SW_SDS_MISC1_SPEED_FORCE	BIT(4)
#define   SW_SDS_MISC2_SD		BIT(13)
#define   SW_SDS_MISC2_SD_FORCE		BIT(12)
#define SW_SDS_COM(n)			(0x22580 + (n) * 4)
#define   SW_SDS_COM11_RX_FILTER	GENMASK(7, 0)
#define   SW_SDS_COM12_CDR_RST		BIT(15)
#define   SW_SDS_COM12_CDR_AFEN		BIT(14)
#define   SW_SDS_COM22_TX_AMP		GENMASK(5, 3)
#define   SW_SDS_COM22_TX_EMP		GENMASK(2, 0)
#define   SW_SDS_COM27_CMU_EN		BIT(10)
/* The registers of the GPON rate are numbered from 32 */
#define SW_SDS_GPON(n)			(0x22700 + ((n) - 32) * 4)
#define SW_SDS_REG(n)			(0x22800 + (n) * 4)
#define   SW_SDS_REG0_EN_RX		BIT(1)
#define   SW_SDS_REG7_NEG_CLKWR		BIT(14)
#define SW_SDS_EXT(n)			(0x22a00 + (n) * 4)
#define   SW_SDS_EXT12_NEG_CLKRD	BIT(8)
#define   SW_SDS_EXT28_SEL		BIT(11)
#define SW_SDS_FIB_BANKS		4
#define SW_SDS_FIB(bank, n)		(0x22c00 + (bank) * 0x80 + (n) * 4)
#define   SW_SDS_FIB0_PDOWN		BIT(11)
#define SW_SDS_FIB_EXT(n)		(0x22e00 + (n) * 4)
#define   SW_SDS_FIB_EXT21_READY	BIT(13)

/* The downstream registers read as this while the recovered clock is stopped */
#define GPON_NO_CLK			0xca0eca0f

/* GPON MAC, downstream */
#define GPON_RESET			0x000c
#define   GPON_RESET_DONE		BIT(8)
#define   GPON_RESET_REQ		BIT(0)
#define GPON_INTR_MASK			0x0040
#define   GPON_INTR_DS			BIT(1)
#define GPON_DS_INTR_DLT		0x1000
#define GPON_DS_INTR_MASK		0x1004
#define   GPON_DS_INTR_MASK_VAL		0x070f
#define GPON_DS_INTR_STS		0x1008
#define   GPON_DS_INTR_STS_FEC		BIT(2)
#define   GPON_DS_INTR_STS_LOF		BIT(1)
#define GPON_DS_ONU_ID			0x1010
#define   GPON_ONU_ID_MASK		GENMASK(15, 8)
#define   GPON_ONU_STATE_MASK		GENMASK(3, 0)
#define GPON_DS_CFG			0x1014
#define   GPON_DS_CFG_BWM_NO_FILTER	BIT(11)
#define   GPON_DS_CFG_FEC_THRESHOLD	GENMASK(3, 1)
#define GPON_DS_PLOAM_CFG		0x101c
#define   GPON_DS_PLOAM_CFG_BCAST	BIT(9)
#define   GPON_DS_PLOAM_CFG_FILTER	BIT(8)
#define GPON_DS_LOS			0x1040
#define   GPON_DS_LOS_OPTIC		BIT(8)
#define   GPON_DS_LOS_OPTIC_INV		BIT(1)
#define   GPON_DS_LOS_OPTIC_EN		BIT(0)
#define GPON_DS_SUPERFRAME		0x1048
#define   GPON_DS_SUPERFRAME_MASK	GENMASK(29, 0)
#define GPON_DS_PLOAM_IND		0x1080
#define   GPON_DS_PLOAM_IND_EMPTY	BIT(5)
#define   GPON_DS_PLOAM_IND_DEQ		BIT(0)
#define GPON_DS_PLOAM_DATA(n)		(0x10a0 + (n) * 4)
#define GPON_DS_ALLOC_IND		0x10c0
#define GPON_DS_ALLOC_WR		0x10c4
#define GPON_DS_PORT_IND		0x1100
#define GPON_DS_PORT_WR			0x1104
#define   GPON_CAM_REQ			BIT(15)
#define   GPON_CAM_DONE			BIT(14)
#define   GPON_CAM_OP			GENMASK(9, 8)
#define   GPON_CAM_OP_WRITE		1
#define   GPON_CAM_OP_CLEAR		3
/*
 * Counters of the flows. All of them clear on read. The first register of a
 * pair takes the flow, and the second one has the count after the acknowledge.
 */
#define GPON_CNT_IND_ACK		BIT(15)
#define GPON_DS_FLOW_CNT_IND		0x1140
#define   GPON_DS_FLOW_CNT_IND_BYTES	BIT(8)
#define GPON_DS_FLOW_CNT		0x1144

#define GPON_DS_CNT_BIP			0x1180
#define GPON_DS_CNT_FEC_BYTES		0x118c
#define GPON_DS_CNT_FEC_CW		0x1190
#define GPON_DS_CNT_FEC_UNCOR		0x1194
#define GPON_DS_CNT_LOM			0x1198
#define   GPON_DS_CNT_LOM_PLEND		GENMASK(31, 16)
#define   GPON_DS_CNT_LOM_SUPERFRAME	GENMASK(15, 0)
#define GPON_DS_CNT_BWM_OK		0x11b0
#define GPON_DS_CNT_HEC			0x11b8
#define GPON_DS_CNT_GEM			0x11c4
/* A GEM frame is the last of a packet if its PTI has this bit set */
#define GPON_DS_PTI_TDM			0x1200
#define GPON_DS_PTI_OMCI		0x1204
#define GPON_DS_PTI_ETH			0x1208
#define   GPON_DS_PTI_END		0x11
#define GPON_DS_FLOW_CFG(flow)		(0x1400 + (flow) * 4)
#define   GPON_DS_FLOW_CFG_MASK		GENMASK(4, 0)
#define   GPON_DS_FLOW_CFG_AES		BIT(4)
#define   GPON_DS_FLOW_CFG_OMCI		BIT(2)
#define   GPON_DS_FLOW_CFG_ETH		BIT(1)
#define   GPON_DS_FLOW_CFG_MCAST	BIT(0)
#define GPON_AES_KEY_CFG		0x3010
#define   GPON_AES_KEY_CFG_REQ		BIT(15)
#define GPON_AES_SWITCH_TIME		0x3014
#define GPON_AES_KEY_IND		0x3020
#define   GPON_AES_KEY_IND_REQ		BIT(15)
#define   GPON_AES_KEY_IND_DONE		BIT(14)
#define GPON_AES_KEY_WORD		0x3024
#define GPON_GEM_DS_MC_CFG		0x4080
#define   GPON_GEM_DS_MC_CFG_VAL	0x59
#define GPON_GEM_DS_TIMEOUT		0x4098
#define   GPON_GEM_DS_TIMEOUT_OMCI	BIT(8)
#define   GPON_GEM_DS_TIMEOUT_FRAMES	GENMASK(4, 0)

/* GPON MAC, upstream */
#define GPON_US_INTR_STS		0x5008
#define   GPON_US_INTR_STS_FEC		BIT(2)
#define GPON_US_ONU_ID			0x5010
#define GPON_US_CFG			0x5014
#define   GPON_US_CFG_LESS_RANDOM	BIT(11)
#define   GPON_US_CFG_PLOAM_NORMAL	BIT(10)
#define   GPON_US_CFG_SCRAMBLER		BIT(4)
#define   GPON_US_CFG_BEN_HIGH		BIT(3)
#define GPON_US_WRITE_PROTECT		0x5018
#define   GPON_US_WRITE_UNLOCK		0xcc19
#define GPON_US_MIN_DELAY		0x5040
#define   GPON_US_MIN_DELAY_VAL		0x9132
#define   GPON_US_MIN_DELAY1		GENMASK(15, 7)
#define GPON_US_EQD			0x5044
#define   GPON_US_EQD_FRAMES		GENMASK(26, 24)
#define   GPON_US_EQD_BITS		GENMASK(17, 0)
#define GPON_US_LASER			0x504c
#define   GPON_US_LASER_ON_TIME		GENMASK(13, 8)
#define   GPON_US_LASER_OFF_TIME	GENMASK(5, 0)
#define GPON_US_BOH_CFG			0x5054
#define   GPON_US_BOH_CFG_REPEAT	GENMASK(11, 8)
#define   GPON_US_BOH_CFG_LEN		GENMASK(7, 0)
#define GPON_US_BOH_DATA(n)		(0x5080 + (n) * 4)
#define GPON_US_PLOAM_IND		0x50c0
#define   GPON_US_PLOAM_IND_QUEUE	GENMASK(10, 8)
#define   GPON_US_PLOAM_IND_URG_FULL	BIT(4)
#define   GPON_US_PLOAM_IND_ENQ		BIT(0)
#define GPON_US_PLOAM_DATA(n)		(0x50e0 + (n) * 4)
#define GPON_US_PLOAM_CFG		0x5100
#define   GPON_US_PLOAM_CFG_FLUSH_N	BIT(4)
#define   GPON_US_PLOAM_CFG_CRC		BIT(1)
#define   GPON_US_PLOAM_CFG_ONU_ID	BIT(0)
#define GPON_US_OPTIC_SD_TH		0x5188
#define   GPON_US_OPTIC_SD_TH_VAL	0x00504bfa
#define GPON_US_PROC_MODE		0x5200
#define   GPON_US_PROC_MODE_AUTO	BIT(0)
#define GPON_US_PWR_SAV			0x526c
#define   GPON_US_PWR_SAV_EN		BIT(0)
#define GPON_GEM_DS_RX_CNT_IND		0x4040	/* Ethernet frames */
#define GPON_GEM_DS_RX_CNT		0x4044

#define GPON_GEM_US_PTI			0x6020
#define   GPON_GEM_US_PTI_VAL		0x1010
#define GPON_GEM_US_PWR_SAV		0x6024
#define   GPON_GEM_US_PWR_SAV_VAL	0x00100100
#define GPON_GEM_US_CNT_IND		0x6048
#define   GPON_GEM_US_CNT_IND_ETH	BIT(7)
#define GPON_GEM_US_CNT			0x604c
#define GPON_GEM_US_EOB_MERGE		0x6260
#define   GPON_GEM_US_EOB_MERGE_VAL	0x28
#define GPON_GEM_US_PORT(flow)		(0x6400 + (flow) * 4)
#define GPON_GEM_US_BYTES(flow)		(0x6800 + (flow) * 8)	/* 64 bits, low word first */

/* Packet buffer between the GPON MAC and the switch, upstream */
#define PBO_US_CTL			0x20d8
#define   PBO_CTL_TX_PAUSE		BIT(7)
#define   PBO_CTL_EPON			BIT(2)
#define   PBO_CTL_STOP_RXC		BIT(1)
#define   PBO_CTL_EN			BIT(0)
#define PBO_US_RUNOUT			0x20e0
#define   PBO_PAGES_DRAM		GENMASK(28, 16)
#define   PBO_PAGES_SRAM		GENMASK(12, 0)
#define PBO_DRAIN			0x20e4
#define   PBO_DRAIN_QUEUE		GENMASK(9, 3)
#define   PBO_DRAIN_ALL			BIT(2)
#define   PBO_DRAIN_REQ			BIT(1)
#define   PBO_DRAIN_BUSY		BIT(0)
#define PBO_US_BASE			0x20e8
#define PBO_US_FIFO			0x20f0
#define   PBO_US_FIFO_SPACE		GENMASK(5, 4)
#define   PBO_US_FIFO_START		GENMASK(3, 0)
#define PBO_US_STATUS			0x20f4
#define   PBO_US_STATUS_READY		BIT(0)
#define PBO_US_CNT_MASK(sid)		(0x20a8 + (sid) / 32 * 4)
#define PBO_SID2QID			0x20f8
#define PBO_SID_VALID			0x213c
#define PBO_BW_THRES			0x2150
#define PBO_OMCI_CFG			0x2154
#define   PBO_OMCI_CFG_SID		GENMASK(6, 0)
#define PBO_US_DSC			0x215c
#define   PBO_DSC_PAGE_SIZE		GENMASK(14, 13)
#define PBO_MOCIR_FRC_MD		0x2170
#define PBO_MOCIR_FRC_VAL		0x2174
#define PBO_MOCIR_TH_H			0x2184
#define PBO_MOCIR_TH_L			0x2188
#define PBO_OLT_BW_MTR			0x218c
#define PBO_TB_CTRL			0x2190
#define PBO_SCH_CTRL			0x2194
#define PBO_QID_CIR(qid)		(0x2198 + (qid) * 4)
#define PBO_QID_PIR(qid)		(0x229c + (qid) * 4)
#define   PBO_QID_RATE			GENMASK(17, 0)
#define   PBO_QID_RATE_UNIT		1000	/* byte/s */
#define PBO_SCH_QMAP(tcont)		(0x23a0 + (tcont) * 4)
#define PBO_TCONT_EN			0x23e4
#define PBO_WFQ_TYPE			0x23e8
#define PBO_WFQ_WEIGHT			0x23f8
#define PBO_SID_STOP_TH			0x2450
#define   PBO_TH_ON			GENMASK(28, 16)
#define   PBO_TH_OFF			GENMASK(12, 0)
#define PBO_SID_GLB_TH			0x2454
#define PBO_SID_TH(sid)			(0x2458 + (sid) * 4)
#define PBO_US_DBG			0x255c
#define   PBO_US_DBG_VAL		0x00086000
#define PBO_DBRU			0x2568

/* Ethernet MACs of the packet buffer, one for each direction */
#define PBO_MAC_US			0x4000
#define PBO_MAC_DS			0xc000
#define PBO_MAC_TX_CFG(base)		((base) + 0x040)
#define   PBO_MAC_TX_CFG_IFG		GENMASK(12, 10)
#define   PBO_MAC_TX_CFG_PREAMBLE	GENMASK(2, 1)
#define   PBO_MAC_TX_CFG_PAD		BIT(0)
#define PBO_MAC_RX_CFG(base)		((base) + 0x044)
#define   PBO_MAC_RX_CFG_CRC_ERR	BIT(5)
#define PBO_MAC_CFG(base)		((base) + 0x04c)
#define   PBO_MAC_CFG_AFULL		BIT(26)
#define   PBO_MAC_CFG_TX_STOP		BIT(17)
#define   PBO_MAC_CFG_TXE_EXTRA		BIT(16)
#define   PBO_MAC_CFG_RX_SID		GENMASK(6, 0)
#define PBO_MAC_MEDIA(base)		((base) + 0x058)
#define   PBO_MAC_MEDIA_VAL		0x106e8400
#define PBO_MAC_PROBE(base)		((base) + 0x1400)
#define PBO_MAC_IO_CMD(base)		((base) + 0x1434)
#define   PBO_MAC_IO_CMD_RX_EN		BIT(5)
#define   PBO_MAC_IO_CMD_TX_EN		BIT(4)
#define   PBO_MAC_IO_CMD_US		0x90101050
#define   PBO_MAC_IO_CMD_DS		0x90081050
#define PBO_MAC_IO_CMD1(base)		((base) + 0x1438)
#define   PBO_MAC_IO_CMD1_PRECISE_DMA	BIT(27)
#define   PBO_MAC_IO_CMD1_RX_PAGE	GENMASK(5, 4)
#define   PBO_MAC_IO_CMD1_TX_PAGE	GENMASK(1, 0)
#define PBO_DS_MAC_D404			0xd404
#define PBO_DS_MAC_CLK			0xd42c

/* Packet buffer, downstream */
#define PBO_DS_CTL			0xa0ac
#define PBO_DS_RUNOUT			0xa0b4
#define PBO_DS_BASE			0xa0b8
#define PBO_DS_DSC			0xa0cc
#define PBO_DS_SID_QMAP			0xa0e4
#define PBO_DS_FC			0xa0fc
#define PBO_DS_RSVD			0xa10c
#define   PBO_DS_RSVD_EN		GENMASK(13, 12)

#endif /* __RTL960X_PON_REGS_H */
