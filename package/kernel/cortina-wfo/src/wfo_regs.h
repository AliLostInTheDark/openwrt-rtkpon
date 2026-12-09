/* SPDX-License-Identifier: GPL-2.0-only */
/* RTL8852C / RTL8192XB MAC and PCIe registers touched by the WFO backend. */
#ifndef WFO_REGS_H
#define WFO_REGS_H

#include <linux/bits.h>

/* PCIe host DMA */
#define WFO_R_HAXI_INIT_CFG1		0x1000
#define  WFO_HAXI_RST_BDRAM		BIT(3)
#define  WFO_HAXI_TXHCI_EN		BIT(7)
#define  WFO_HAXI_RXHCI_EN		BIT(15)
#define  WFO_HAXI_STOP_AXI_MST		BIT(17)
#define WFO_R_HAXI_DMA_STOP1		0x1010
#define  WFO_DMA_STOP_RXQ		BIT(0)
#define  WFO_DMA_STOP_RPQ		BIT(1)
#define  WFO_DMA_STOP_ACH(n)		BIT(8 + (n))
#define  WFO_DMA_STOP_CH8		BIT(16)
#define  WFO_DMA_STOP_CH9		BIT(17)
#define  WFO_DMA_STOP_TX		(GENMASK(11, 8) | WFO_DMA_STOP_CH8 | \
					 WFO_DMA_STOP_CH9)
#define WFO_R_TXBD_RWPTR_CLR1		0x1014
#define  WFO_TXBD_CLR_ALL		(GENMASK(3, 0) | BIT(8) | BIT(9))
#define WFO_R_HAXI_DMA_BUSY1		0x101c
#define WFO_R_HAXI_DMA_STOP2		0x11c0
#define  WFO_DMA_STOP2_ALL		GENMASK(1, 0)
#define WFO_R_RXBD_RWPTR_CLR		0x1200
#define  WFO_RXBD_CLR_ALL		GENMASK(1, 0)
#define WFO_R_HAXI_EXP_CTRL		0x1204
#define WFO_R_HAXI_DMA_BUSY3		0x1208
#define  WFO_DMA_BUSY3_RX		GENMASK(1, 0)
#define WFO_R_RXQ_RXBD_NUM		0x1210
#define WFO_R_RPQ_RXBD_NUM		0x1212
#define WFO_R_RXQ_RXBD_IDX		0x1218
#define WFO_R_RPQ_RXBD_IDX		0x121c
#define WFO_R_RXQ_RXBD_DESA_L		0x1220
#define WFO_R_RXQ_RXBD_DESA_H		0x1224
#define WFO_R_RPQ_RXBD_DESA_L		0x1228
#define WFO_R_RPQ_RXBD_DESA_H		0x122c
/* Host and hardware indices of one BD ring are packed in one register. */
#define  WFO_BD_IDX_MASK		0x3ff03ff
#define  WFO_BD_DESA_VALID		BIT(31)

/* MAC */
#define WFO_R_CSUM_OFFLOAD		0x8830
#define  WFO_CSUM_OFFLOAD_EN		BIT(0)
#define WFO_R_RLSRPT0_CFG1		0x9414
#define  WFO_RLSRPT0_TO_MASK		GENMASK(23, 16)
#define WFO_R_PRELD_CFG0		0x9f48
#define  WFO_PRELD_G0_ENTRIES		GENMASK(4, 0)
#define  WFO_PRELD_G1_ENTRIES		GENMASK(12, 8)
#define WFO_R_EDCA_BE			0xc300
#define WFO_R_EDCA_BK			0xc304
#define WFO_R_PREBKF_CFG1		0xc33c
#define  WFO_PREBKF_TIME_MASK		GENMASK(6, 0)
#define WFO_R_CCA_CFG0		0xc340
#define  WFO_CCA_CFG0_MASK		GENMASK(31, 24)
#define WFO_R_TSF_LOW			0xc438
#define WFO_R_TSF_HIGH			0xc43c
#define WFO_R_AMPDU_TXCFG			0xc604
#define  WFO_AMPDU_TXCFG_CLR		GENMASK(2, 0)
#define WFO_R_AMPDU_AGG_LIMIT			0xc610
#define  WFO_AMPDU_LIMIT_MASK		0xff0000ff
#define  WFO_AMPDU_LIMIT_VAL		0xa000007f
#define WFO_R_AGG_LEN_HT0		0xc614
#define WFO_R_AGG_LEN_VHT0		0xc674
#define WFO_R_AGG_LEN_HE0		0xc678

/* Beamformee (8852C) */
#define WFO_R_BFMER_CTRL0		0xcd78
#define  WFO_BFMER_CTRL0_EN		BIT(2)
#define WFO_R_RESP_CSI_RRSC		0xcd8c
#define  WFO_CSI_RRSC_DEFAULT		0x29292911
#define WFO_R_BFMEE_RESP_OPTION		0xcd80
#define  WFO_BFMEE_RESP_INIT		0xff000007
#define WFO_R_RESP_CSI_CTRL0			0xcd88
#define  WFO_CSI_CTRL0_INIT		0x10520000
#define  WFO_CSI_CTRL0_EN		BIT(28)
#define WFO_R_RESP_CSI_CTRL1			0xcd94
#define WFO_R_CSIRPT_OPTION		0xce64
#define  WFO_CSIRPT_OPTION_INIT		0x03000000
#define  WFO_BFEE_CSI_NC		GENMASK(2, 0)
#define  WFO_BFEE_CSI_NR		GENMASK(5, 3)
#define  WFO_BFEE_CSI_CB		GENMASK(9, 8)
#define  WFO_BFEE_CSI_EN		BIT(10)

/* EDCA word: AIFS [7:0], CWmin [11:8], CWmax [15:12], TXOP [31:16] */
#define WFO_EDCA_WMM_BE			0x642b

#endif
