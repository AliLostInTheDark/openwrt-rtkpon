// SPDX-License-Identifier: GPL-2.0-only
/*
 * PON packet buffer of the Realtek RTL9601D
 *
 * The buffer is between the PON port of the switch and the GPON MAC. In the
 * upstream direction it maps the stream ID of a frame to a queue, and serves
 * the queues of a T-CONT when the OLT grants bandwidth to it.
 */

#include <linux/bitfield.h>
#include <linux/bits.h>
#include <linux/delay.h>

#include "rtl960x_pon.h"
#include "rtl960x_pon_regs.h"

#define PBO_LATCH_RETRIES		4

/*
 * Set an entry of a table that has as many whole entries in a word as fit. The
 * write itself can have an effect, so do it for an unchanged value as well.
 */
static void rtl960x_pbo_set_entry(struct rtl960x_pon *pon, u32 reg,
				  unsigned int index, unsigned int bits, u32 val)
{
	unsigned int per_word = 32 / bits;
	unsigned int shift = index % per_word * bits;

	regmap_write_bits(pon->pbo, reg + index / per_word * 4,
			  GENMASK(shift + bits - 1, shift), val << shift);
}

/* Read an entry of a table that rtl960x_pbo_set_entry() writes. */
static u32 rtl960x_pbo_get_entry(struct rtl960x_pon *pon, u32 reg,
				 unsigned int index, unsigned int bits)
{
	unsigned int per_word = 32 / bits;
	u32 val;

	regmap_read(pon->pbo, reg + index / per_word * 4, &val);

	return val >> (index % per_word * bits) & GENMASK(bits - 1, 0);
}

/* The MAC reads the stream ID tables when its receiver is turned on */
void rtl960x_pbo_us_latch(struct rtl960x_pon *pon)
{
	regmap_write(pon->pbo, PBO_MAC_MEDIA(PBO_MAC_US), PBO_MAC_MEDIA_VAL);
	regmap_write(pon->pbo, PBO_MAC_IO_CMD(PBO_MAC_US), PBO_MAC_IO_CMD_US);
	fsleep(50);
	regmap_write(pon->pbo, PBO_MAC_IO_CMD(PBO_MAC_US),
		     PBO_MAC_IO_CMD_US | PBO_MAC_IO_CMD_RX_EN);
}

/* Same as rtl960x_pbo_us_latch() for the downstream direction. */
void rtl960x_pbo_ds_latch(struct rtl960x_pon *pon)
{
	regmap_write(pon->pbo, PBO_MAC_MEDIA(PBO_MAC_DS), PBO_MAC_MEDIA_VAL);
	regmap_write(pon->pbo, PBO_MAC_IO_CMD(PBO_MAC_DS), PBO_MAC_IO_CMD_DS);
	fsleep(50);
	regmap_write(pon->pbo, PBO_MAC_IO_CMD(PBO_MAC_DS),
		     PBO_MAC_IO_CMD_DS | PBO_MAC_IO_CMD_RX_EN);
}

/* Restart the upstream FIFO and leave the buffered packets alone */
void rtl960x_pbo_us_restart(struct rtl960x_pon *pon)
{
	u32 val;

	regmap_write(pon->pbo, PBO_MAC_IO_CMD(PBO_MAC_US), PBO_MAC_IO_CMD_US);
	regmap_clear_bits(pon->pbo, PBO_US_CTL, PBO_CTL_EN);
	regmap_update_bits(pon->pbo, PBO_US_FIFO,
			   PBO_US_FIFO_SPACE | PBO_US_FIFO_START,
			   FIELD_PREP(PBO_US_FIFO_SPACE, 1) |
			   FIELD_PREP(PBO_US_FIFO_START, 3));
	regmap_set_bits(pon->pbo, PBO_US_CTL, PBO_CTL_EN);
	if (regmap_read_poll_timeout(pon->pbo, PBO_US_STATUS, val,
				     val & PBO_US_STATUS_READY, 200, 20000))
		dev_warn(pon->dev, "upstream packet buffer is not ready\n");
	regmap_write(pon->pbo, PBO_MAC_IO_CMD(PBO_MAC_US),
		     PBO_MAC_IO_CMD_US | PBO_MAC_IO_CMD_RX_EN);
}

/* Invalidate all stream IDs except that of the OMCC */
void rtl960x_pbo_flows_reset(struct rtl960x_pon *pon)
{
	unsigned int sid;

	for (sid = 0; sid <= RTL960X_PON_FLOW_OMCC; sid++) {
		rtl960x_pbo_set_entry(pon, PBO_SID_VALID, sid, 1,
				      sid == RTL960X_PON_FLOW_OMCC);
		rtl960x_pbo_set_entry(pon, PBO_SID2QID, sid, 7,
				      RTL960X_PON_QUEUE_OMCC);
	}

	regmap_update_bits(pon->pbo, PBO_OMCI_CFG, PBO_OMCI_CFG_SID,
			   RTL960X_PON_FLOW_OMCC);
	rtl960x_pbo_set_entry(pon, PBO_DS_SID_QMAP, RTL960X_PON_FLOW_OMCC, 2, 0);
	regmap_set_bits(pon->pbo, PBO_US_CNT_MASK(RTL960X_PON_FLOW_OMCC),
			BIT(RTL960X_PON_FLOW_OMCC % 32));
	regmap_write(pon->pbo, PBO_US_DBG, PBO_US_DBG_VAL);
	rtl960x_pbo_us_latch(pon);
}

/* Send the frames of a stream to an upstream queue. */
int rtl960x_pbo_flow_enable(struct rtl960x_pon *pon, unsigned int flow,
			    unsigned int queue)
{
	unsigned int i;

	/* A write that meets a packet of another stream can get lost */
	for (i = 0; i < PBO_LATCH_RETRIES; i++) {
		rtl960x_pbo_set_entry(pon, PBO_SID2QID, flow, 7, queue);
		rtl960x_pbo_set_entry(pon, PBO_SID_VALID, flow, 1, 1);
		rtl960x_pbo_us_latch(pon);

		if (rtl960x_pbo_get_entry(pon, PBO_SID2QID, flow, 7) == queue &&
		    rtl960x_pbo_get_entry(pon, PBO_SID_VALID, flow, 1)) {
			rtl960x_pbo_set_entry(pon, PBO_DS_SID_QMAP, flow, 2, 0);
			return 0;
		}
	}

	return -EIO;
}

/*
 * Drop the frames of a stream. The packets that are in the queue already stay.
 */
void rtl960x_pbo_flow_disable(struct rtl960x_pon *pon, unsigned int flow)
{
	rtl960x_pbo_set_entry(pon, PBO_SID_VALID, flow, 1, 0);
}

static int rtl960x_pbo_drain_wait(struct rtl960x_pon *pon)
{
	u32 val;

	return regmap_read_poll_timeout(pon->pbo, PBO_DRAIN, val,
					!(val & PBO_DRAIN_BUSY), 10, 10000);
}

/*
 * Drop the packets of a queue. Only one drain can run at a time. Remove the
 * streams that fill the queue first, or it may never get empty.
 */
static int rtl960x_pbo_drain(struct rtl960x_pon *pon, unsigned int queue)
{
	int ret;

	ret = rtl960x_pbo_drain_wait(pon);
	if (ret)
		return ret;

	regmap_write(pon->pbo, PBO_DRAIN,
		     FIELD_PREP(PBO_DRAIN_QUEUE, queue) | PBO_DRAIN_ALL |
		     PBO_DRAIN_REQ);

	return rtl960x_pbo_drain_wait(pon);
}

/*
 * Limit the rate of a queue, or remove the limit if @rate is 0. The rate is in
 * byte/s and the register counts in steps of 8 kbit/s from 1.
 */
void rtl960x_pbo_queue_set_rate(struct rtl960x_pon *pon, unsigned int queue,
				u64 rate)
{
	u32 val = PBO_QID_RATE;

	if (rate)
		val = clamp_t(u64, DIV_ROUND_UP_ULL(rate, PBO_QID_RATE_UNIT), 2,
			      PBO_QID_RATE) - 1;

	regmap_update_bits(pon->pbo, PBO_QID_PIR(queue), PBO_QID_RATE, val);
}

/* Set the weight of a queue. 0 stands for strict priority. */
void rtl960x_pbo_queue_set_weight(struct rtl960x_pon *pon, unsigned int queue,
				  unsigned int weight)
{
	rtl960x_pbo_set_entry(pon, PBO_WFQ_TYPE, queue, 1, 0);
	rtl960x_pbo_set_entry(pon, PBO_WFQ_WEIGHT, queue, 10, max(weight, 1));
	if (weight)
		rtl960x_pbo_set_entry(pon, PBO_WFQ_TYPE, queue, 1, 1);
}

/* Set up a queue without a rate limit and without a guaranteed rate. */
static void rtl960x_pbo_queue_setup(struct rtl960x_pon *pon, unsigned int queue)
{
	rtl960x_pbo_queue_set_rate(pon, queue, 0);
	regmap_update_bits(pon->pbo, PBO_QID_CIR(queue), PBO_QID_RATE, 0);
	rtl960x_pbo_queue_set_weight(pon, queue, 0);
}

/*
 * Give a queue to a data T-CONT. It can still hold packets of the T-CONT that
 * had it before, which must not go to the new one.
 */
int rtl960x_pbo_queue_enable(struct rtl960x_pon *pon, unsigned int tcont,
			     unsigned int queue)
{
	int ret;

	ret = rtl960x_pbo_drain(pon, queue);
	if (ret)
		return ret;

	/* The map has a bit for each of the 32 queues of the T-CONT group */
	regmap_set_bits(pon->pbo, PBO_SCH_QMAP(tcont), BIT(queue % 32));
	rtl960x_pbo_queue_setup(pon, queue);

	return 0;
}

void rtl960x_pbo_queue_disable(struct rtl960x_pon *pon, unsigned int tcont,
			       unsigned int queue)
{
	if (rtl960x_pbo_drain(pon, queue))
		dev_warn(pon->dev, "upstream queue %u is not empty\n", queue);
	regmap_clear_bits(pon->pbo, PBO_SCH_QMAP(tcont), BIT(queue % 32));
}

/* Turn a data T-CONT on or off. It starts without a queue. */
void rtl960x_pbo_tcont_enable(struct rtl960x_pon *pon, unsigned int tcont,
			      bool enable)
{
	regmap_write(pon->pbo, PBO_SCH_QMAP(tcont), 0);
	rtl960x_pbo_set_entry(pon, PBO_TCONT_EN, tcont, 1, enable);
}

/*
 * Set up one of the two Ethernet MACs that connect the buffer with the switch.
 */
static void rtl960x_pbo_mac_init(struct rtl960x_pon *pon, u32 base)
{
	regmap_clear_bits(pon->pbo, PBO_MAC_IO_CMD1(base),
			  PBO_MAC_IO_CMD1_RX_PAGE | PBO_MAC_IO_CMD1_TX_PAGE);
	regmap_update_bits(pon->pbo, PBO_MAC_CFG(base),
			   PBO_MAC_CFG_AFULL | PBO_MAC_CFG_TX_STOP |
			   PBO_MAC_CFG_TXE_EXTRA | PBO_MAC_CFG_RX_SID,
			   PBO_MAC_CFG_AFULL | PBO_MAC_CFG_TX_STOP |
			   PBO_MAC_CFG_TXE_EXTRA |
			   FIELD_PREP(PBO_MAC_CFG_RX_SID,
				      RTL960X_PON_FLOW_OMCC));
	regmap_update_bits(pon->pbo, PBO_MAC_TX_CFG(base),
			   PBO_MAC_TX_CFG_IFG | PBO_MAC_TX_CFG_PREAMBLE |
			   PBO_MAC_TX_CFG_PAD,
			   FIELD_PREP(PBO_MAC_TX_CFG_IFG, 3) |
			   FIELD_PREP(PBO_MAC_TX_CFG_PREAMBLE, 1) |
			   PBO_MAC_TX_CFG_PAD);
	/* The frames from the GPON MAC have no FCS */
	regmap_set_bits(pon->pbo, PBO_MAC_RX_CFG(base), PBO_MAC_RX_CFG_CRC_ERR);
}

/*
 * Program the whole buffer. Packets in it are lost, and all T-CONTs and stream
 * IDs except those of the OMCC have to be set up again.
 */
void rtl960x_pbo_init(struct rtl960x_pon *pon)
{
	struct regmap *map = pon->pbo;
	unsigned int sid;

	/* Stop both directions before the memory changes */
	regmap_clear_bits(map, PBO_MAC_IO_CMD(PBO_MAC_US),
			  PBO_MAC_IO_CMD_RX_EN | PBO_MAC_IO_CMD_TX_EN);
	regmap_clear_bits(map, PBO_MAC_IO_CMD(PBO_MAC_DS),
			  PBO_MAC_IO_CMD_RX_EN | PBO_MAC_IO_CMD_TX_EN);
	regmap_clear_bits(map, PBO_US_CTL, PBO_CTL_EN);
	regmap_clear_bits(map, PBO_DS_CTL, PBO_CTL_EN);

	/*
	 * The first pages of 128 bytes are in the SRAM of the block, the others
	 * in the 1 MiB of reserved memory of each direction. The runout is the
	 * number of used pages at which the buffer counts as full.
	 */
	regmap_write(map, PBO_US_BASE, pon->pbo_us_base);
	regmap_update_bits(map, PBO_US_DSC,
			   PBO_PAGES_DRAM | PBO_DSC_PAGE_SIZE | PBO_PAGES_SRAM,
			   FIELD_PREP(PBO_PAGES_DRAM, 0x1fff) |
			   FIELD_PREP(PBO_PAGES_SRAM, 127));
	regmap_write(map, PBO_US_RUNOUT, FIELD_PREP(PBO_PAGES_DRAM, 0x1f58) |
					 FIELD_PREP(PBO_PAGES_SRAM, 126));
	regmap_write(map, PBO_DS_BASE, pon->pbo_ds_base);
	regmap_write(map, PBO_DS_DSC, FIELD_PREP(PBO_PAGES_DRAM, 0x1fff) |
				      FIELD_PREP(PBO_PAGES_SRAM, 31));
	regmap_write(map, PBO_DS_RUNOUT, FIELD_PREP(PBO_PAGES_DRAM, 0x1fb8) |
					 FIELD_PREP(PBO_PAGES_SRAM, 30));

	/* Pages at which a stream, or all of them, stop and start again */
	regmap_update_bits(map, PBO_SID_STOP_TH, PBO_TH_OFF, 0x1f30);
	regmap_write(map, PBO_SID_GLB_TH, FIELD_PREP(PBO_TH_ON, 0x1ee0) |
					  FIELD_PREP(PBO_TH_OFF, 0x1e40));
	for (sid = 0; sid <= RTL960X_PON_FLOW_OMCC; sid++)
		regmap_write(map, PBO_SID_TH(sid), FIELD_PREP(PBO_TH_ON, 150) |
						   FIELD_PREP(PBO_TH_OFF, 130));
	regmap_write(map, PBO_DS_FC, FIELD_PREP(PBO_TH_ON, 0x1f32) |
				     FIELD_PREP(PBO_TH_OFF, 0x1f52));

	regmap_update_bits(map, PBO_US_CTL, PBO_CTL_EPON | PBO_CTL_STOP_RXC,
			   PBO_CTL_STOP_RXC);
	regmap_clear_bits(map, PBO_DS_CTL, PBO_CTL_EPON);

	regmap_write(map, PBO_MAC_PROBE(PBO_MAC_US), 0x40);
	rtl960x_pbo_mac_init(pon, PBO_MAC_US);
	rtl960x_pbo_mac_init(pon, PBO_MAC_DS);
	regmap_set_bits(map, PBO_MAC_IO_CMD1(PBO_MAC_DS),
			PBO_MAC_IO_CMD1_PRECISE_DMA);

	/* The upstream buffer is enabled together with the transmitter */
	regmap_set_bits(map, PBO_DS_CTL, PBO_CTL_EN);
	regmap_set_bits(map, PBO_DS_CTL, PBO_CTL_TX_PAUSE);
	regmap_write(map, PBO_MAC_MEDIA(PBO_MAC_DS), PBO_MAC_MEDIA_VAL);
	regmap_write(map, PBO_MAC_IO_CMD(PBO_MAC_DS),
		     PBO_MAC_IO_CMD_DS | PBO_MAC_IO_CMD_RX_EN);
	regmap_write(map, PBO_MAC_PROBE(PBO_MAC_DS), 0x40);
	regmap_write(map, PBO_DS_MAC_D404, 0x11100348);
	regmap_write(map, PBO_DS_MAC_CLK, 0x40);

	/* Bandwidth accounting of the scheduler and the DBRu reports */
	regmap_write(map, PBO_MOCIR_FRC_MD, 0x1ffff);
	regmap_write(map, PBO_MOCIR_FRC_VAL, 0x1ffff);
	regmap_write(map, PBO_BW_THRES, 0x00050005);
	regmap_write(map, PBO_US_FIFO, FIELD_PREP(PBO_US_FIFO_SPACE, 1) |
				       FIELD_PREP(PBO_US_FIFO_START, 3));
	regmap_write(map, PBO_US_DBG, PBO_US_DBG_VAL);
	regmap_write(map, PBO_DBRU, 0x3002);
	regmap_write(map, PBO_MOCIR_TH_H, 0x1000);
	regmap_write(map, PBO_MOCIR_TH_L, 0x1000);
	regmap_write(map, PBO_OLT_BW_MTR, 0x3ffff);
	regmap_write(map, PBO_TB_CTRL, 0x956e);
	regmap_write(map, PBO_SCH_CTRL, 0x66000);
	regmap_write(map, PBO_SCH_QMAP(0), 0xf);
	regmap_write(map, PBO_TCONT_EN, BIT(RTL960X_PON_TCONT_OMCC) | BIT(0));

	/* Connect the buffer to the switch and to the SerDes */
	regmap_set_bits(pon->swcore, SW_FE_POLL_WD, SW_FE_POLL_WD_PON);
	fsleep(10000);
	regmap_clear_bits(pon->swcore, SW_SDS_EXT(28), SW_SDS_EXT28_SEL);
	regmap_update_bits(pon->swcore, SW_WSDS_DIG(0x2c), SW_WSDS_PCS_MODE,
			   SW_WSDS_PCS_MODE_GPON);
	regmap_set_bits(map, PBO_DS_RSVD, PBO_DS_RSVD_EN);
	regmap_set_bits(pon->swcore, SW_WSDS_DIG(0x14), SW_WSDS_PCS_EN);

	rtl960x_pbo_flows_reset(pon);
	regmap_write(map, PBO_SCH_QMAP(RTL960X_PON_TCONT_OMCC),
		     BIT(RTL960X_PON_QUEUE_OMCC % 32));
	rtl960x_pbo_queue_setup(pon, RTL960X_PON_QUEUE_OMCC);
}
