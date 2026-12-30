// SPDX-License-Identifier: GPL-2.0-only
/*
 * GPON MAC of the Realtek RTL9601D
 *
 * The MAC frames the upstream bursts and maps GEM ports and Alloc-IDs to flows
 * and T-CONTs. The activation of ITU-T G.984.3 is done by the xPON core, which
 * gets the PLOAM messages from here. Packets take the way over the PON packet
 * buffer and port 2 of the switch.
 */

#include <linux/bitfield.h>
#include <linux/bits.h>
#include <linux/cleanup.h>
#include <linux/delay.h>
#include <linux/interrupt.h>
#include <linux/mfd/syscon.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_platform.h>
#include <linux/of_reserved_mem.h>
#include <linux/platform_device.h>
#include <linux/random.h>
#include <linux/reset.h>
#include <linux/unaligned.h>

#include "rtl960x_pon.h"
#include "rtl960x_pon_regs.h"

#define PBO_POOL_SIZE			0x100000

/* Upstream PLOAM buffers. The MAC sends from the last three on its own. */
#define PLOAM_QUEUE_URGENT		1
#define PLOAM_QUEUE_DYING_GASP		5
#define PLOAM_QUEUE_SERIAL		6
#define PLOAM_QUEUE_NO_MESSAGE		7

#define PLOAM_RX_BUDGET			64
#define PLOAM_WORDS			(sizeof(struct gpon_ploam_msg) / 2)

/* G.984.3: a frame is 125 us, which is 19440 bytes upstream */
#define GPON_US_FRAME_BITS		(19440 * 8)
/* 38880 bytes downstream, the MAC counts half of the 255 byte codewords */
#define GPON_DS_FEC_CODEWORDS		77

#define BOH_STORED_LEN			12
#define BOH_MAX_LEN			252
#define BOH_DELIMITER_LEN		3

#define WATCHDOG_MS			500
#define WATCHDOG_TICKS(ms)		((ms) / WATCHDOG_MS)
/* Bad superframe counters and bandwidth maps in 5 s that need a new lock */
#define WATCHDOG_MAX_LOM		20

const struct xpon_link_mode rtl9601d_pon_mode = {
	.tech		= XPON_TECH_GPON,
	.rx_rate_mbps	= 2488,
	.tx_rate_mbps	= 1244,
};

/*
 * Some upstream registers ignore writes unless they are unlocked. They control
 * when the laser is on, so lock them again after each write.
 */
static void rtl960x_pon_write_protected(struct rtl960x_pon *pon, u32 reg,
					u32 val)
{
	regmap_write(pon->gpon, GPON_US_WRITE_PROTECT, GPON_US_WRITE_UNLOCK);
	regmap_write(pon->gpon, reg, val);
	regmap_write(pon->gpon, GPON_US_WRITE_PROTECT, 0);
}

/* Let the MAC send a burst for each grant without help from software. */
static void rtl960x_pon_set_auto_burst(struct rtl960x_pon *pon, bool enable)
{
	regmap_write(pon->gpon, GPON_US_WRITE_PROTECT, GPON_US_WRITE_UNLOCK);
	regmap_assign_bits(pon->gpon, GPON_US_PROC_MODE,
			   GPON_US_PROC_MODE_AUTO, enable);
	regmap_write(pon->gpon, GPON_US_WRITE_PROTECT, 0);
}

/* Address tables */

/*
 * Run one operation on an address table. The MAC starts it when the request bit
 * goes from 0 to 1, so the index is written twice, first without the bit.
 */
static int rtl960x_pon_cam_op(struct rtl960x_pon *pon, u32 reg, u32 op,
			      unsigned int index)
{
	u32 val;

	index |= FIELD_PREP(GPON_CAM_OP, op);
	regmap_write(pon->gpon, reg, index);
	regmap_write(pon->gpon, reg, index | GPON_CAM_REQ);

	return regmap_read_poll_timeout(pon->gpon, reg, val,
					val & GPON_CAM_DONE, 1, 1000);
}

static int rtl960x_pon_cam_write(struct rtl960x_pon *pon, u32 reg,
				 unsigned int index, u16 id)
{
	/* The data register follows the control register in both tables */
	regmap_write(pon->gpon, reg + 4, id);

	return rtl960x_pon_cam_op(pon, reg, GPON_CAM_OP_WRITE, index);
}

static int rtl960x_pon_cam_clear(struct rtl960x_pon *pon, u32 reg,
				 unsigned int index)
{
	return rtl960x_pon_cam_op(pon, reg, GPON_CAM_OP_CLEAR, index);
}

/*
 * The tables hold random entries after a reset. A stale Alloc-ID would make the
 * ONU answer the grants of another one, so clear all entries before the MAC
 * gets a signal.
 */
static int rtl960x_pon_cam_clear_all(struct rtl960x_pon *pon)
{
	unsigned int i;
	int ret;

	for (i = 0; i < RTL960X_PON_NUM_FLOWS; i++) {
		ret = rtl960x_pon_cam_clear(pon, GPON_DS_PORT_IND, i);
		if (ret)
			return ret;
		regmap_clear_bits(pon->gpon, GPON_DS_FLOW_CFG(i),
				  GPON_DS_FLOW_CFG_MASK);
	}

	for (i = 0; i < RTL960X_PON_NUM_TCONTS; i++) {
		ret = rtl960x_pon_cam_clear(pon, GPON_DS_ALLOC_IND, i);
		if (ret)
			return ret;
	}

	return 0;
}

/*
 * Connect a flow to a GEM port in both directions. The encryption of the port
 * can be known before the port itself, see rtl960x_pon_set_port_crypto().
 */
static int rtl960x_pon_map_flow(struct rtl960x_pon *pon, unsigned int flow,
				u16 gem_port, u32 cfg)
{
	int ret;

	ret = rtl960x_pon_cam_write(pon, GPON_DS_PORT_IND, flow, gem_port);
	if (ret)
		return ret;

	if (test_bit(gem_port, pon->gem_encrypted))
		cfg |= GPON_DS_FLOW_CFG_AES;
	regmap_write(pon->gpon, GPON_DS_FLOW_CFG(flow), cfg);
	regmap_write(pon->gpon, GPON_GEM_US_PORT(flow), gem_port);

	return 0;
}

/* A T-CONT has a single queue until the OLT sets a scheduling policy. */
static unsigned int rtl960x_pon_num_levels(u8 policy)
{
	return policy ? RTL960X_PON_NUM_LEVELS : 1;
}

/*
 * The queue is emptied before the Alloc-ID goes away, because only a T-CONT
 * that still gets grants sends its packets.
 */
static int rtl960x_pon_remove_tcont(struct rtl960x_pon *pon, unsigned int i)
{
	unsigned int tcont = RTL960X_PON_TCONT_DATA + i;
	unsigned int level;

	for (level = 0; level < rtl960x_pon_num_levels(pon->tcont_policy[i]); level++)
		rtl960x_pbo_queue_disable(pon, tcont, RTL960X_PON_QUEUE(i, level));
	rtl960x_pbo_tcont_enable(pon, tcont, false);
	pon->tcont_policy[i] = 0;
	pon->tcont_valid[i] = false;

	return rtl960x_pon_cam_clear(pon, GPON_DS_ALLOC_IND, tcont);
}

/*
 * Stop the stream first, so that no new packet gets into the queue while the
 * GEM port is removed.
 */
static int rtl960x_pon_unmap_flow(struct rtl960x_pon *pon, unsigned int flow)
{
	int ret;

	rtl960x_pbo_flow_disable(pon, flow);
	regmap_write(pon->gpon, GPON_GEM_US_PORT(flow), 0);
	ret = rtl960x_pon_cam_clear(pon, GPON_DS_PORT_IND, flow);
	regmap_write(pon->gpon, GPON_DS_FLOW_CFG(flow), 0);

	return ret;
}

/* Upstream burst */

/*
 * Set the overhead of the upstream bursts: guard time, preamble and delimiter.
 *
 * The MAC stores up to 12 bytes, of which the last three are the delimiter. It
 * repeats the byte before the delimiter until the overhead has its full length,
 * so a longer type 3 preamble needs no more bytes. Without an
 * Extended_Burst_Length message there is no type 3 length, and the overhead has
 * the 12 bytes of G.984.3.
 *
 * The OLT gives one length for the time before the ONU is ranged and one for
 * the time after, which @ranged selects.
 */
static void rtl960x_pon_set_burst(struct rtl960x_pon *pon, bool ranged)
{
	const struct rtl960x_pon_burst *burst = &pon->burst;
	u8 t3_len = ranged ? burst->t3_o5_len : burst->t3_o3_len;
	unsigned int guard = min(burst->guard_bits, 32) / 8;
	unsigned int len = BOH_STORED_LEN, stored, i;
	u8 data[BOH_STORED_LEN];

	if (t3_len)
		len = min(guard + (burst->t1_bits + burst->t2_bits) / 8 +
			  t3_len + BOH_DELIMITER_LEN, BOH_MAX_LEN);
	stored = clamp(len, BOH_DELIMITER_LEN + 1, BOH_STORED_LEN);

	for (i = 0; i < stored - BOH_DELIMITER_LEN; i++)
		data[i] = i < guard ? 0xaa : burst->t3_pattern;
	memcpy(&data[i], burst->delimiter, BOH_DELIMITER_LEN);

	regmap_write(pon->gpon, GPON_US_BOH_CFG,
		     FIELD_PREP(GPON_US_BOH_CFG_REPEAT,
				stored - BOH_DELIMITER_LEN - 1) |
		     FIELD_PREP(GPON_US_BOH_CFG_LEN, len));
	for (i = 0; i < stored; i++)
		regmap_write(pon->gpon, GPON_US_BOH_DATA(i), data[i]);
}

/*
 * Set the equalization delay, which is in bits like in the Ranging_Time
 * message.
 *
 * The MAC counts the delay from its own minimum response time, so add that. The
 * register has separate fields for whole frames and the bits of the rest.
 */
static void rtl960x_pon_set_eqd(struct rtl960x_pon *pon, u32 eqd)
{
	u32 delay = eqd + 128 * FIELD_GET(GPON_US_MIN_DELAY1,
					  GPON_US_MIN_DELAY_VAL);

	regmap_write(pon->gpon, GPON_US_EQD,
		     FIELD_PREP(GPON_US_EQD_FRAMES,
				delay / GPON_US_FRAME_BITS & 0x7) |
		     FIELD_PREP(GPON_US_EQD_BITS, delay % GPON_US_FRAME_BITS));
}

/*
 * Power saving between the bursts, and the threshold for the signal of the
 * laser driver. The values are those of the vendor driver.
 */
static void rtl960x_pon_init_burst_gate(struct rtl960x_pon *pon)
{
	rtl960x_pon_write_protected(pon, GPON_US_OPTIC_SD_TH,
				    GPON_US_OPTIC_SD_TH_VAL);
	regmap_set_bits(pon->gpon, GPON_US_PWR_SAV, GPON_US_PWR_SAV_EN);
	regmap_write(pon->gpon, GPON_GEM_US_PWR_SAV, GPON_GEM_US_PWR_SAV_VAL);
	regmap_write(pon->gpon, GPON_GEM_US_EOB_MERGE,
		     GPON_GEM_US_EOB_MERGE_VAL);
}

/* Upstream PLOAM */

/*
 * Queue an upstream PLOAM message. It is sent with the next grant that has the
 * PLOAMu flag, and the MAC adds the CRC and the ONU-ID.
 *
 * Returns -ENETDOWN if the transmitter is off, as the MAC would never empty the
 * queue then.
 */
static int rtl960x_pon_ploam_tx(struct rtl960x_pon *pon, unsigned int queue,
				const struct gpon_ploam_msg *msg)
{
	const u8 *data = (const u8 *)msg;
	unsigned int i;
	u32 val;
	int ret;

	lockdep_assert_held(&pon->lock);

	if (!pon->tx_enabled)
		return -ENETDOWN;

	/* There is one buffer for the data of all queues */
	ret = regmap_read_poll_timeout(pon->gpon, GPON_US_PLOAM_IND, val,
				       !(val & GPON_US_PLOAM_IND_ENQ),
				       5, 5000);
	if (ret)
		return ret;

	val &= ~(GPON_US_PLOAM_IND_QUEUE | GPON_US_PLOAM_IND_ENQ);
	val |= FIELD_PREP(GPON_US_PLOAM_IND_QUEUE, queue);
	regmap_write(pon->gpon, GPON_US_PLOAM_IND, val);

	if (queue == PLOAM_QUEUE_URGENT) {
		u32 ind;

		ret = regmap_read_poll_timeout(pon->gpon, GPON_US_PLOAM_IND, ind,
					       !(ind & GPON_US_PLOAM_IND_URG_FULL),
					       5, 2000);
		if (ret)
			return ret;
	}

	for (i = 0; i < PLOAM_WORDS; i++)
		regmap_write(pon->gpon, GPON_US_PLOAM_DATA(i),
			     get_unaligned_be16(&data[i * 2]));

	regmap_write(pon->gpon, GPON_US_PLOAM_CFG,
		     GPON_US_PLOAM_CFG_FLUSH_N | GPON_US_PLOAM_CFG_CRC |
		     GPON_US_PLOAM_CFG_ONU_ID);
	regmap_write(pon->gpon, GPON_US_PLOAM_IND, val | GPON_US_PLOAM_IND_ENQ);

	return 0;
}

/*
 * Load a message that the MAC sends on its own: No_Message, if there is nothing
 * else to send, and Dying_Gasp, when the power fails. The latter has to be
 * ready in the MAC, since there is no time left for software at that point.
 */
static void rtl960x_pon_ploam_set_auto(struct rtl960x_pon *pon,
				       unsigned int queue, u8 msg_id)
{
	struct gpon_ploam_msg msg = {
		.onu_id = GPON_PLOAM_ONU_UNASSIGNED,
		.msg_id = msg_id,
	};

	memset(msg.content, 0xaa, sizeof(msg.content));
	if (rtl960x_pon_ploam_tx(pon, queue, &msg))
		dev_warn_ratelimited(pon->dev,
				     "PLOAM message 0x%02x not loaded\n",
				     msg_id);
}

/*
 * Load the answer to the serial number requests of the OLT. The MAC sends it by
 * itself while the ONU is in O3.
 */
static void rtl960x_pon_ploam_set_serial(struct rtl960x_pon *pon)
{
	struct gpon_ploam_msg msg = {
		.onu_id = GPON_PLOAM_ONU_UNASSIGNED,
		.msg_id = GPON_PLOAM_UP_SERIAL_NUMBER_ONU,
	};

	memcpy(msg.content, pon->serial, sizeof(pon->serial));
	/* No random delay from software, GEM supported, power level mode 0 */
	msg.content[9] = 0x04;
	rtl960x_pon_ploam_tx(pon, PLOAM_QUEUE_SERIAL, &msg);
}

static void rtl960x_pon_ploam_flush(struct rtl960x_pon *pon)
{
	regmap_clear_bits(pon->gpon, GPON_US_PLOAM_CFG,
			  GPON_US_PLOAM_CFG_FLUSH_N);
	regmap_set_bits(pon->gpon, GPON_US_PLOAM_CFG,
			GPON_US_PLOAM_CFG_FLUSH_N);
}

/*
 * Turn the transmitter on or off.
 *
 * The burst enable signal of the MAC turns the laser on. With the transmitter
 * disabled the MAC answers no grant, so the signal stays inactive. An ONU that
 * sends without a grant disturbs all others on the fibre, so this is the only
 * place that starts the upstream direction.
 */
int rtl960x_pon_tx_enable(struct rtl960x_pon *pon, bool enable)
{
	guard(mutex)(&pon->lock);

	if (enable == pon->tx_enabled)
		return 0;

	if (!enable) {
		pon->tx_enabled = false;
		rtl960x_pon_write_protected(pon, GPON_US_CFG,
					    GPON_US_CFG_BEN_HIGH);
		regmap_write(pon->gpon, GPON_US_PLOAM_CFG, 0);
		regmap_write(pon->gpon, GPON_US_PLOAM_IND, 0);
		rtl960x_pon_set_auto_burst(pon, false);
		regmap_clear_bits(pon->pbo, PBO_US_CTL, PBO_CTL_EN);
		return 0;
	}

	if (!pon->started)
		return -ENETDOWN;

	rtl960x_pon_write_protected(pon, GPON_US_CFG,
				    GPON_US_CFG_LESS_RANDOM |
				    GPON_US_CFG_PLOAM_NORMAL |
				    GPON_US_CFG_SCRAMBLER |
				    GPON_US_CFG_BEN_HIGH);
	regmap_write(pon->gpon, GPON_US_PLOAM_CFG,
		     GPON_US_PLOAM_CFG_CRC | GPON_US_PLOAM_CFG_ONU_ID);
	rtl960x_pon_set_auto_burst(pon, true);
	pon->tx_enabled = true;
	rtl960x_pon_ploam_set_auto(pon, PLOAM_QUEUE_NO_MESSAGE,
				   GPON_PLOAM_UP_NO_MESSAGE);

	/*
	 * The upstream path stalls when the MAC starts after the buffer. The
	 * core enables the transmitter before it sets up any flow or T-CONT,
	 * so none gets lost here.
	 */
	rtl960x_pon_serdes_reset_framer(pon);
	rtl960x_pbo_init(pon);
	rtl960x_pbo_us_restart(pon);

	return 0;
}

/* Line status, for the SerDes driver */

/*
 * Each of the two detectors reports a loss at times when there is a signal.
 * Trust the one that sees light.
 */
static bool rtl960x_pon_has_signal(struct rtl960x_pon *pon)
{
	u32 val;

	regmap_read(pon->swcore, SW_SDS_FIB_STATUS, &val);
	if (val & SW_SDS_FIB_STATUS_SDET)
		return true;

	regmap_read(pon->gpon, GPON_DS_LOS, &val);

	return val != GPON_NO_CLK && !(val & GPON_DS_LOS_OPTIC);
}

int rtl960x_pon_get_line_status(struct rtl960x_pon *pon,
				struct xpon_phy_status *status)
{
	u32 ds, us, val;

	guard(mutex)(&pon->lock);

	status->valid = XPON_PHY_STATUS_F_READY | XPON_PHY_STATUS_F_LOS |
			XPON_PHY_STATUS_F_SD | XPON_PHY_STATUS_F_RX_LOCK |
			XPON_PHY_STATUS_F_TX_ENABLED |
			XPON_PHY_STATUS_F_FEC_DS | XPON_PHY_STATUS_F_FEC_US;
	status->los = true;
	if (!pon->started)
		return 0;

	regmap_read(pon->swcore, SW_SDS_FIB_EXT(21), &val);
	status->ready = val & SW_SDS_FIB_EXT21_READY;
	status->los = !rtl960x_pon_has_signal(pon);
	status->signal_detect = !status->los;
	status->tx_enabled = pon->tx_enabled;

	regmap_read(pon->gpon, GPON_DS_INTR_STS, &ds);
	regmap_read(pon->gpon, GPON_US_INTR_STS, &us);
	if (ds == GPON_NO_CLK)
		return 0;

	status->rx_lock = !status->los && !(ds & GPON_DS_INTR_STS_LOF);
	status->fec_ds = status->rx_lock && (ds & GPON_DS_INTR_STS_FEC);
	status->fec_us = status->rx_lock && (us & GPON_US_INTR_STS_FEC);

	return 0;
}

static u32 rtl960x_pon_read_counter(struct rtl960x_pon *pon, u32 reg)
{
	u32 val;

	regmap_read(pon->gpon, reg, &val);

	return val;
}

/*
 * Add the BIP errors since the last call. The counter clears on read, but it
 * has two users: the statistics, and the REI message, which reports the errors
 * since the last message. Keep a value for each.
 */
static void rtl960x_pon_update_bip(struct rtl960x_pon *pon)
{
	u32 val = rtl960x_pon_read_counter(pon, GPON_DS_CNT_BIP);

	lockdep_assert_held(&pon->lock);

	pon->stats.bip_errors += val;
	pon->bip_untaken += val;
}

/* Return the BIP errors since the last call, for the REI message. */
int rtl960x_pon_take_bip(struct rtl960x_pon *pon, u32 *count)
{
	guard(mutex)(&pon->lock);

	rtl960x_pon_update_bip(pon);
	*count = pon->bip_untaken;
	pon->bip_untaken = 0;

	return 0;
}

/*
 * Read a counter that is selected by its flow. A counter that does not answer
 * in time is taken as 0, its count is added the next time.
 */
static u32 rtl960x_pon_read_flow_counter(struct rtl960x_pon *pon, u32 ind,
					 u32 flow, u32 reg)
{
	u32 val;

	regmap_write(pon->gpon, ind, flow);
	/* The count stays in the register until the next time */
	if (regmap_read_poll_timeout(pon->gpon, ind, val,
				     val & GPON_CNT_IND_ACK, 1, 100))
		return 0;

	return rtl960x_pon_read_counter(pon, reg);
}

/* Add the counters of a flow to its totals. All of them clear on read. */
static void rtl960x_pon_update_flow_stats(struct rtl960x_pon *pon,
					  unsigned int flow)
{
	struct xpon_port_stats *stats = &pon->flow_stats[flow];
	u32 low;

	lockdep_assert_held(&pon->lock);

	stats->rx_packets +=
		rtl960x_pon_read_flow_counter(pon, GPON_GEM_DS_RX_CNT_IND, flow,
					      GPON_GEM_DS_RX_CNT);
	stats->rx_bytes +=
		rtl960x_pon_read_flow_counter(pon, GPON_DS_FLOW_CNT_IND,
					      flow | GPON_DS_FLOW_CNT_IND_BYTES,
					      GPON_DS_FLOW_CNT);
	stats->tx_packets +=
		rtl960x_pon_read_flow_counter(pon, GPON_GEM_US_CNT_IND,
					      flow | GPON_GEM_US_CNT_IND_ETH,
					      GPON_GEM_US_CNT);
	low = rtl960x_pon_read_counter(pon, GPON_GEM_US_BYTES(flow));
	stats->tx_bytes += low |
		(u64)rtl960x_pon_read_counter(pon, GPON_GEM_US_BYTES(flow) + 4) << 32;
	stats->valid = true;
}

/* Drop what the GEM port that had this flow before has left */
static void rtl960x_pon_reset_flow_stats(struct rtl960x_pon *pon,
					 unsigned int flow)
{
	rtl960x_pon_update_flow_stats(pon, flow);
	memset(&pon->flow_stats[flow], 0, sizeof(pon->flow_stats[flow]));
}

/*
 * Add the counters of the MAC to the totals. Called once per second, which is
 * what counts the FEC seconds.
 *
 * The MAC does not count the FEC codewords it receives. Their number follows
 * from the superframes that have passed, as each has the same number of
 * codewords.
 */
static void rtl960x_pon_update_stats(struct rtl960x_pon *pon)
{
	struct xpon_phy_stats *stats = &pon->stats;
	u32 superframe, uncorrectable, status;
	unsigned int flow;

	guard(mutex)(&pon->lock);

	if (pon->state != GPON_O5_OPERATION) {
		pon->stats_superframe_valid = false;
		return;
	}

	/* At full rate, the byte counters overflow after 13 seconds */
	for_each_set_bit(flow, pon->flow_used, RTL960X_PON_FLOW_LAST + 1)
		rtl960x_pon_update_flow_stats(pon, flow);

	rtl960x_pon_update_bip(pon);
	stats->fec_corrected_bytes +=
		rtl960x_pon_read_counter(pon, GPON_DS_CNT_FEC_BYTES);
	stats->fec_corrected_cw +=
		rtl960x_pon_read_counter(pon, GPON_DS_CNT_FEC_CW);
	uncorrectable = rtl960x_pon_read_counter(pon, GPON_DS_CNT_FEC_UNCOR);
	stats->fec_uncorrectable_cw += uncorrectable;
	if (uncorrectable)
		stats->fec_seconds++;

	regmap_read(pon->gpon, GPON_DS_INTR_STS, &status);
	regmap_read(pon->gpon, GPON_DS_SUPERFRAME, &superframe);
	if (pon->stats_superframe_valid && (status & GPON_DS_INTR_STS_FEC))
		stats->fec_total_cw += GPON_DS_FEC_CODEWORDS *
				       ((superframe - pon->stats_superframe) &
					GPON_DS_SUPERFRAME_MASK);
	pon->stats_superframe = superframe;
	pon->stats_superframe_valid = true;
}

void rtl960x_pon_get_line_stats(struct rtl960x_pon *pon,
				struct xpon_phy_stats *stats)
{
	guard(mutex)(&pon->lock);

	*stats = pon->stats;
	stats->valid = XPON_PHY_STAT_F_BIP | XPON_PHY_STAT_F_FEC_RX;
}

/* xPON core: PLOAM */

/*
 * Send a PLOAM message, several times if G.984.3 asks for this because the OLT
 * does not acknowledge it.
 */
static int rtl960x_gpon_send_upstream(struct xpon_device *xpon,
				      const struct gpon_ploam_msg *msg,
				      int times)
{
	struct rtl960x_pon *pon = xpon_device_priv(xpon);
	int ret;

	/* Called in hard irq, and the MAC has sent this one on its own */
	if (msg->msg_id == GPON_PLOAM_UP_DYING_GASP)
		return 0;

	guard(mutex)(&pon->lock);

	do {
		ret = rtl960x_pon_ploam_tx(pon, PLOAM_QUEUE_URGENT, msg);
	} while (!ret && --times > 0);

	return ret;
}

/*
 * Set the ONU-ID, which is also the Alloc-ID of the OMCC.
 *
 * This runs in the middle of the activation. The queue of the OMCC was set up
 * by rtl960x_pbo_init() and is not touched here: draining a queue can only
 * finish if the scheduler serves it, and it gets no grant before the ONU is
 * ranged.
 */
static void rtl960x_gpon_set_onu_id(struct xpon_device *xpon, u8 onu_id)
{
	struct rtl960x_pon *pon = xpon_device_priv(xpon);
	int ret;

	guard(mutex)(&pon->lock);

	regmap_update_bits(pon->gpon, GPON_DS_ONU_ID, GPON_ONU_ID_MASK,
			   FIELD_PREP(GPON_ONU_ID_MASK, onu_id));
	regmap_update_bits(pon->gpon, GPON_US_ONU_ID, GPON_ONU_ID_MASK,
			   FIELD_PREP(GPON_ONU_ID_MASK, onu_id));
	pon->onu_id = onu_id;

	if (onu_id == GPON_PLOAM_ONU_UNASSIGNED) {
		rtl960x_pon_cam_clear(pon, GPON_DS_ALLOC_IND,
				      RTL960X_PON_TCONT_OMCC);
		return;
	}

	ret = rtl960x_pon_cam_write(pon, GPON_DS_ALLOC_IND,
				    RTL960X_PON_TCONT_OMCC, onu_id);
	if (ret)
		dev_err(pon->dev, "T-CONT of the OMCC not set up: %d\n", ret);
}

/*
 * Use the delay of the Ranging_Time message, which takes the ONU from O4 to O5.
 */
static void rtl960x_gpon_set_eqd(struct xpon_device *xpon, u32 eqd)
{
	struct rtl960x_pon *pon = xpon_device_priv(xpon);

	guard(mutex)(&pon->lock);

	rtl960x_pon_init_burst_gate(pon);
	rtl960x_pon_ploam_set_auto(pon, PLOAM_QUEUE_NO_MESSAGE,
				   GPON_PLOAM_UP_NO_MESSAGE);
	rtl960x_pon_ploam_set_auto(pon, PLOAM_QUEUE_DYING_GASP,
				   GPON_PLOAM_UP_DYING_GASP);

	/*
	 * The core enters O5 right after this. Do nothing slow from here on: a
	 * MAC with the delay of O5 in the state of O4 takes the first grants
	 * for ranging requests.
	 */
	rtl960x_pon_set_eqd(pon, eqd);
	rtl960x_pon_set_burst(pon, true);
	rtl960x_pon_ploam_flush(pon);
}

/*
 * The OLT corrects the delay of an ONU in O5, for example when the fibre gets
 * warmer. The burst overhead does not change.
 */
static void rtl960x_gpon_adjust_eqd(struct xpon_device *xpon, u32 eqd)
{
	struct rtl960x_pon *pon = xpon_device_priv(xpon);

	guard(mutex)(&pon->lock);
	rtl960x_pon_set_eqd(pon, eqd);
}

/*
 * Use the overhead of the Upstream_Overhead message. An ONU in O2 waits for it,
 * because it may not send before.
 */
static int
rtl960x_gpon_set_overhead(struct xpon_device *xpon,
			  const struct gpon_burst_overhead *overhead)
{
	struct rtl960x_pon *pon = xpon_device_priv(xpon);

	guard(mutex)(&pon->lock);

	/* The lengths of the type 3 preamble come with another message */
	pon->burst.guard_bits = overhead->guard_bits;
	pon->burst.t1_bits = overhead->t1_bits;
	pon->burst.t2_bits = overhead->t2_bits;
	pon->burst.t3_pattern = overhead->t3_pattern;
	/* The unit of the delay is 32 bytes */
	pon->burst.delay = overhead->delay_valid ? overhead->delay * 32 * 8 : 0;
	memcpy(pon->burst.delimiter, overhead->delimiter,
	       sizeof(pon->burst.delimiter));

	rtl960x_pon_set_burst(pon, false);
	rtl960x_pon_set_eqd(pon, pon->burst.delay);

	return 0;
}

static void rtl960x_gpon_set_t3_preamble(struct xpon_device *xpon, u8 o3_len,
					 u8 o5_len)
{
	struct rtl960x_pon *pon = xpon_device_priv(xpon);

	guard(mutex)(&pon->lock);

	pon->burst.t3_o3_len = o3_len;
	pon->burst.t3_o5_len = o5_len;
	rtl960x_pon_set_burst(pon, false);
}

/*
 * Make a new AES key and load it into the MAC. The OLT gets the same key in
 * Encryption_Key messages. The MAC keeps the old key until the superframe that
 * the OLT names in Key_Switching_Time, so no frame is lost at the change.
 */
static int rtl960x_gpon_generate_key(struct xpon_device *xpon, u8 key[16])
{
	struct rtl960x_pon *pon = xpon_device_priv(xpon);
	unsigned int i;
	u32 val;
	int ret;

	get_random_bytes(key, 16);

	guard(mutex)(&pon->lock);

	/* The new key is used from the switch time on */
	regmap_write(pon->gpon, GPON_AES_KEY_CFG, 0);
	regmap_write(pon->gpon, GPON_AES_KEY_CFG, GPON_AES_KEY_CFG_REQ);
	for (i = 0; i < 8; i++) {
		regmap_write(pon->gpon, GPON_AES_KEY_WORD,
			     get_unaligned_be16(&key[i * 2]));
		regmap_write(pon->gpon, GPON_AES_KEY_IND, i);
		regmap_write(pon->gpon, GPON_AES_KEY_IND,
			     i | GPON_AES_KEY_IND_REQ);
		ret = regmap_read_poll_timeout(pon->gpon, GPON_AES_KEY_IND, val,
					       val & GPON_AES_KEY_IND_DONE,
					       5, 1000);
		if (ret)
			return ret;
	}

	return 0;
}

static void rtl960x_gpon_set_key_switch_time(struct xpon_device *xpon,
					     u32 superframe)
{
	struct rtl960x_pon *pon = xpon_device_priv(xpon);

	guard(mutex)(&pon->lock);
	regmap_write(pon->gpon, GPON_AES_SWITCH_TIME, superframe);
}

/*
 * The MAC counts bit errors from the moment it sees a signal, also while the
 * receiver still adapts to it. Those errors do not come from the line, so they
 * must not get into the totals. The counters clear on read, so reading them once
 * is enough to discard the values.
 */
static void rtl960x_pon_drop_line_errors(struct rtl960x_pon *pon)
{
	rtl960x_pon_read_counter(pon, GPON_DS_CNT_BIP);
	rtl960x_pon_read_counter(pon, GPON_DS_CNT_FEC_BYTES);
	rtl960x_pon_read_counter(pon, GPON_DS_CNT_FEC_CW);
	rtl960x_pon_read_counter(pon, GPON_DS_CNT_FEC_UNCOR);
}

/*
 * Tell the MAC about the state of the activation, which decides about the
 * grants it answers.
 */
static void rtl960x_gpon_state_changed(struct xpon_device *xpon,
				       enum gpon_state state)
{
	struct rtl960x_pon *pon = xpon_device_priv(xpon);

	guard(mutex)(&pon->lock);

	/* A broadcast POPUP asks for the ranging to be done again */
	if (pon->state == GPON_O6_POPUP && state == GPON_O4_RANGING) {
		rtl960x_pon_set_burst(pon, false);
		rtl960x_pon_set_eqd(pon, pon->burst.delay);
	}

	if (state == GPON_O3_SERIAL_NUMBER) {
		rtl960x_pon_serdes_relock_tx(pon);
		rtl960x_pon_serdes_reset_tx(pon);
	}

	/* The totals only cover O5, see rtl960x_pon_update_stats() */
	if (pon->state == GPON_O4_RANGING && state == GPON_O5_OPERATION)
		rtl960x_pon_drop_line_errors(pon);

	regmap_update_bits(pon->gpon, GPON_DS_ONU_ID, GPON_ONU_STATE_MASK,
			   FIELD_PREP(GPON_ONU_STATE_MASK, state));
	pon->state = state;

	if (state == GPON_O3_SERIAL_NUMBER)
		rtl960x_pon_ploam_set_serial(pon);
}

/*
 * Remove all services. The OLT assigns the ONU-ID, the Alloc-IDs and the GEM
 * ports again after the next activation.
 */
static void rtl960x_gpon_deactivate(struct xpon_device *xpon)
{
	struct rtl960x_pon *pon = xpon_device_priv(xpon);
	unsigned int i;

	guard(mutex)(&pon->lock);

	/*
	 * The core has forgotten all services. Stop to answer the grants of
	 * their Alloc-IDs, the OLT can give these to another ONU.
	 */
	for_each_set_bit(i, pon->flow_used, RTL960X_PON_FLOW_LAST + 1)
		rtl960x_pon_unmap_flow(pon, i);
	bitmap_zero(pon->flow_used, RTL960X_PON_FLOW_LAST + 1);
	/* A queue only gets empty when no flow fills it any more */
	for (i = 0; i < RTL960X_PON_NUM_DATA_TCONTS; i++)
		if (pon->tcont_valid[i])
			rtl960x_pon_remove_tcont(pon, i);
	if (pon->omcc_valid)
		rtl960x_pon_unmap_flow(pon, RTL960X_PON_FLOW_OMCC);
	pon->omcc_valid = false;

	/* The OLT marks the encrypted ports again after an activation */
	bitmap_zero(pon->gem_encrypted, GPON_NUM_GEM_PORTS);

	rtl960x_pon_set_burst(pon, false);
	rtl960x_pon_set_eqd(pon, pon->burst.delay);
}

/*
 * Tell if there was a valid bandwidth map since the last call. The core uses
 * this to find out that the OLT has forgotten the ONU, which does not cause a
 * loss of signal.
 */
static bool rtl960x_gpon_granted(struct xpon_device *xpon)
{
	struct rtl960x_pon *pon = xpon_device_priv(xpon);

	guard(mutex)(&pon->lock);

	return rtl960x_pon_read_counter(pon, GPON_DS_CNT_BWM_OK);
}

static const struct xpon_ploam_hw_ops rtl960x_pon_ploam_ops = {
	.send_upstream	= rtl960x_gpon_send_upstream,
	.set_onu_id	= rtl960x_gpon_set_onu_id,
	.set_eqd	= rtl960x_gpon_set_eqd,
	.adjust_eqd	= rtl960x_gpon_adjust_eqd,
	.set_overhead	= rtl960x_gpon_set_overhead,
	.set_t3_preamble = rtl960x_gpon_set_t3_preamble,
	.set_key_switch_time = rtl960x_gpon_set_key_switch_time,
	.generate_key	= rtl960x_gpon_generate_key,
	.state_changed	= rtl960x_gpon_state_changed,
	.deactivate	= rtl960x_gpon_deactivate,
	.granted	= rtl960x_gpon_granted,
};

/* xPON core: services */

/* Return the flow of a GEM port, or -ENOENT. */
int rtl960x_pon_find_flow(struct rtl960x_pon *pon, u16 gem_port)
{
	unsigned int flow;

	for_each_set_bit(flow, pon->flow_used, RTL960X_PON_FLOW_LAST + 1)
		if (pon->flow_gem[flow] == gem_port)
			return flow;

	return -ENOENT;
}

/*
 * Return the index of the data T-CONT with this Alloc-ID, or -ENOENT. The core
 * never gives out slot 0, which stands for the T-CONT of the OMCC.
 */
static int rtl960x_pon_find_tcont(struct rtl960x_pon *pon, u16 alloc_id)
{
	unsigned int i;

	for (i = 0; i < RTL960X_PON_NUM_DATA_TCONTS; i++)
		if (pon->tcont_valid[i] && pon->tcont_alloc[i] == alloc_id)
			return i;

	return -ENOENT;
}

/*
 * Limit the upstream queues to the rates of their GEM ports. The GEM ports of a
 * queue share the sum of their limits. There is none if one of them has no limit.
 */
void rtl960x_pon_update_rates(struct rtl960x_pon *pon)
{
	u64 rate[RTL960X_PON_QUEUE_OMCC] = {};
	DECLARE_BITMAP(unlimited, RTL960X_PON_QUEUE_OMCC) = {};
	unsigned int flow, i, level, queue;

	for_each_set_bit(flow, pon->flow_used, RTL960X_PON_FLOW_LAST + 1) {
		queue = pon->flow_queue[flow];
		if (queue == RTL960X_PON_QUEUE_NONE)
			continue;
		rate[queue] += pon->flow_rate[flow];
		if (!pon->flow_rate[flow])
			__set_bit(queue, unlimited);
	}

	for (i = 0; i < RTL960X_PON_NUM_DATA_TCONTS; i++) {
		if (!pon->tcont_valid[i])
			continue;
		for (level = 0; level < rtl960x_pon_num_levels(pon->tcont_policy[i]);
		     level++) {
			queue = RTL960X_PON_QUEUE(i, level);
			rtl960x_pbo_queue_set_rate(pon, queue,
						   test_bit(queue, unlimited) ?
						   0 : rate[queue]);
		}
	}
}

/*
 * Put an upstream flow into the queue of its priority. There are eight
 * priorities and 0 is the highest, so two of them share a queue.
 */
int rtl960x_pon_update_flow_queue(struct rtl960x_pon *pon, unsigned int flow)
{
	unsigned int tcont = pon->flow_tcont[flow];
	unsigned int level = 0, priority, queue;
	int ret;

	if (tcont == RTL960X_PON_TCONT_NONE)
		return 0;

	if (pon->tcont_policy[tcont]) {
		priority = rtl960x_pon_gem_priority(pon, pon->flow_gem[flow]);
		level = RTL960X_PON_NUM_LEVELS - 1 - priority / 2;
	}

	queue = RTL960X_PON_QUEUE(tcont, level);
	if (pon->flow_queue[flow] == queue)
		return 0;

	ret = rtl960x_pbo_flow_enable(pon, flow, queue);
	if (ret)
		return ret;
	pon->flow_queue[flow] = queue;

	return 0;
}

/*
 * Set up the queues of a T-CONT for the policy of the OLT. The flows move before
 * a queue goes away, as it does not get empty otherwise.
 */
static int rtl960x_pon_schedule_tcont(struct rtl960x_pon *pon, unsigned int i,
				      const struct xpon_tcont_info *tcont,
				      unsigned int old_levels)
{
	unsigned int hw_tcont = RTL960X_PON_TCONT_DATA + i;
	unsigned int levels = rtl960x_pon_num_levels(tcont->policy);
	unsigned int flow, level, weight;
	int ret;

	for (level = old_levels; level < levels; level++) {
		ret = rtl960x_pbo_queue_enable(pon, hw_tcont,
					       RTL960X_PON_QUEUE(i, level));
		if (ret)
			return ret;
	}

	pon->tcont_policy[i] = tcont->policy;
	memcpy(pon->tcont_weight[i], tcont->weight, sizeof(tcont->weight));

	for (level = 0; level < levels; level++) {
		const u8 *pair = &tcont->weight[(RTL960X_PON_NUM_LEVELS - 1 - level) * 2];

		weight = tcont->policy == XPON_TCONT_POLICY_WRR ?
			 max3(pair[0], pair[1], 1) : 0;
		rtl960x_pbo_queue_set_weight(pon, RTL960X_PON_QUEUE(i, level),
					     weight);
	}

	for_each_set_bit(flow, pon->flow_used, RTL960X_PON_FLOW_LAST + 1) {
		if (pon->flow_tcont[flow] != i)
			continue;
		ret = rtl960x_pon_update_flow_queue(pon, flow);
		if (ret)
			return ret;
	}

	for (level = levels; level < old_levels; level++)
		rtl960x_pbo_queue_disable(pon, hw_tcont,
					  RTL960X_PON_QUEUE(i, level));
	rtl960x_pon_update_rates(pon);

	return 0;
}

/* Set up or remove a T-CONT, or change its scheduling. */
static int rtl960x_pon_set_tcont(struct xpon_device *xpon,
				 const struct xpon_tcont_info *tcont, bool valid)
{
	struct rtl960x_pon *pon = xpon_device_priv(xpon);
	unsigned int i = tcont->hw_slot - 1;
	unsigned int hw_tcont;
	int ret;

	if (i >= RTL960X_PON_NUM_DATA_TCONTS)
		return -EINVAL;

	hw_tcont = RTL960X_PON_TCONT_DATA + i;

	guard(mutex)(&pon->lock);

	if (!valid)
		return pon->tcont_valid[i] ? rtl960x_pon_remove_tcont(pon, i) : 0;

	/* The OLT repeats the assignment, which must not drop any packet */
	if (pon->tcont_valid[i] && pon->tcont_alloc[i] == tcont->alloc_id) {
		if (pon->tcont_policy[i] == tcont->policy &&
		    !memcmp(pon->tcont_weight[i], tcont->weight,
			    sizeof(tcont->weight)))
			return 0;

		return rtl960x_pon_schedule_tcont(pon, i, tcont,
				rtl960x_pon_num_levels(pon->tcont_policy[i]));
	}

	ret = rtl960x_pon_cam_write(pon, GPON_DS_ALLOC_IND, hw_tcont,
				    tcont->alloc_id);
	if (ret)
		return ret;

	rtl960x_pbo_tcont_enable(pon, hw_tcont, true);
	ret = rtl960x_pon_schedule_tcont(pon, i, tcont, 0);
	if (ret)
		return ret;

	pon->tcont_alloc[i] = tcont->alloc_id;
	pon->tcont_valid[i] = true;
	rtl960x_pon_update_rates(pon);

	return 0;
}

/*
 * Set up or remove a GEM port. An upstream port needs its T-CONT first, as the
 * stream goes to the queue of that T-CONT.
 */
static int rtl960x_pon_set_gem(struct xpon_device *xpon,
			       const struct xpon_gem_info *gem, bool valid)
{
	struct rtl960x_pon *pon = xpon_device_priv(xpon);
	bool upstream = gem->direction & XPON_UAPI_GEM_DIR_UNI_TO_ANI;
	u32 cfg = GPON_DS_FLOW_CFG_ETH;
	bool new;
	int flow, tcont = 0, ret;

	if (gem->gem_port_id >= GPON_NUM_GEM_PORTS)
		return -EINVAL;

	guard(mutex)(&pon->lock);

	flow = rtl960x_pon_find_flow(pon, gem->gem_port_id);

	if (!valid) {
		if (flow < 0)
			return 0;
		__clear_bit(flow, pon->flow_used);
		rtl960x_pon_update_rates(pon);
		rtl960x_pon_update_rules(pon, gem->gem_port_id);
		return rtl960x_pon_unmap_flow(pon, flow);
	}

	if (gem->type == XPON_UAPI_GEM_OMCC ||
	    (pon->omcc_valid && gem->gem_port_id == pon->omcc_gem))
		return -EBUSY;

	if (gem->type == XPON_UAPI_GEM_MULTICAST ||
	    gem->type == XPON_UAPI_GEM_BROADCAST) {
		cfg |= GPON_DS_FLOW_CFG_MCAST;
		upstream = false;
	}

	if (upstream) {
		tcont = rtl960x_pon_find_tcont(pon, gem->tcont_alloc_id);
		if (tcont < 0)
			return tcont;
	}

	new = flow < 0;
	if (new) {
		flow = find_next_zero_bit(pon->flow_used,
					  RTL960X_PON_FLOW_LAST + 1,
					  RTL960X_PON_FLOW_FIRST);
		if (flow > RTL960X_PON_FLOW_LAST)
			return -ENOSPC;
	}

	pon->flow_gem[flow] = gem->gem_port_id;
	pon->flow_tcont[flow] = upstream ? tcont : RTL960X_PON_TCONT_NONE;
	pon->flow_queue[flow] = RTL960X_PON_QUEUE_NONE;
	pon->flow_rate[flow] = gem->us_rate;

	ret = rtl960x_pon_map_flow(pon, flow, gem->gem_port_id, cfg);
	if (!ret)
		ret = rtl960x_pon_update_flow_queue(pon, flow);
	if (ret) {
		__clear_bit(flow, pon->flow_used);
		rtl960x_pon_update_rules(pon, gem->gem_port_id);
		rtl960x_pon_unmap_flow(pon, flow);
		return ret;
	}
	if (!upstream)
		rtl960x_pbo_flow_disable(pon, flow);
	rtl960x_pbo_ds_latch(pon);

	if (new)
		rtl960x_pon_reset_flow_stats(pon, flow);
	__set_bit(flow, pon->flow_used);
	rtl960x_pon_update_rates(pon);

	return rtl960x_pon_update_rules(pon, gem->gem_port_id);
}

/*
 * Set up the GEM port of the OMCC, which the OLT assigns with
 * Configure_Port-ID. It has a fixed flow, and the MAC marks its frames as OMCI
 * for the switch.
 */
static int rtl960x_pon_set_omcc(struct xpon_device *xpon, u16 gem_port,
				bool valid)
{
	struct rtl960x_pon *pon = xpon_device_priv(xpon);
	int ret;

	guard(mutex)(&pon->lock);

	if (!valid) {
		if (!pon->omcc_valid)
			return 0;
		pon->omcc_valid = false;
		return rtl960x_pon_unmap_flow(pon, RTL960X_PON_FLOW_OMCC);
	}

	if (gem_port >= GPON_NUM_GEM_PORTS)
		return -EINVAL;

	ret = rtl960x_pon_map_flow(pon, RTL960X_PON_FLOW_OMCC, gem_port,
				   GPON_DS_FLOW_CFG_OMCI);
	if (!ret)
		ret = rtl960x_pbo_flow_enable(pon, RTL960X_PON_FLOW_OMCC,
					      RTL960X_PON_QUEUE_OMCC);
	if (ret) {
		rtl960x_pon_unmap_flow(pon, RTL960X_PON_FLOW_OMCC);
		pon->omcc_valid = false;
		return ret;
	}

	/* The upstream path has to see the stream ID before its first frame */
	rtl960x_pbo_us_restart(pon);
	rtl960x_pon_set_auto_burst(pon, true);

	pon->omcc_gem = gem_port;
	pon->omcc_valid = true;

	return 0;
}

/* Handle Encrypted_Port-ID. The port may be the one of the OMCC. */
static int rtl960x_pon_set_port_crypto(struct xpon_device *xpon,
				       const struct xpon_crypto_port_info *port)
{
	struct rtl960x_pon *pon = xpon_device_priv(xpon);
	bool encrypted = port->status == XPON_UAPI_CRYPTO_ACTIVE;
	int flow;

	if (port->port_id >= GPON_NUM_GEM_PORTS)
		return -EINVAL;

	guard(mutex)(&pon->lock);

	/* The GEM port can be set up later than its encryption */
	assign_bit(port->port_id, pon->gem_encrypted, encrypted);

	if (pon->omcc_valid && port->port_id == pon->omcc_gem)
		flow = RTL960X_PON_FLOW_OMCC;
	else
		flow = rtl960x_pon_find_flow(pon, port->port_id);
	if (flow >= 0)
		regmap_assign_bits(pon->gpon, GPON_DS_FLOW_CFG(flow),
				   GPON_DS_FLOW_CFG_AES, encrypted);

	return 0;
}

static int rtl960x_pon_get_hw_status(struct xpon_device *xpon,
				     struct xpon_hw_status *status)
{
	struct rtl960x_pon *pon = xpon_device_priv(xpon);
	u32 val;

	guard(mutex)(&pon->lock);

	if (!pon->started)
		return -ENETDOWN;

	regmap_read(pon->gpon, GPON_DS_SUPERFRAME, &val);
	status->superframe = val & GPON_DS_SUPERFRAME_MASK;
	status->valid |= XPON_HW_F_SUPERFRAME;

	return 0;
}

/* xPON core: start and stop */

/* Set the serial number, which user space can change at any time. */
static int rtl960x_pon_set_identity(struct xpon_device *xpon,
				    const struct xpon_identity *id)
{
	struct rtl960x_pon *pon = xpon_device_priv(xpon);

	guard(mutex)(&pon->lock);

	memcpy(pon->serial, id->serial_number, sizeof(pon->serial));
	if (pon->state == GPON_O3_SERIAL_NUMBER)
		rtl960x_pon_ploam_set_serial(pon);

	return 0;
}

/*
 * Set up the receiver: signal detection, filters for the PLOAM messages and the
 * bandwidth map, and the reassembly of the GEM frames. The ONU has no ID yet,
 * so it takes only broadcast messages.
 */
static void rtl960x_pon_init_downstream(struct rtl960x_pon *pon)
{
	struct regmap *map = pon->gpon;

	regmap_set_bits(map, GPON_DS_LOS, GPON_DS_LOS_OPTIC_EN);
	regmap_set_bits(map, GPON_DS_LOS, GPON_DS_LOS_OPTIC_INV);
	regmap_update_bits(map, GPON_DS_ONU_ID,
			   GPON_ONU_ID_MASK | GPON_ONU_STATE_MASK,
			   FIELD_PREP(GPON_ONU_ID_MASK,
				      GPON_PLOAM_ONU_UNASSIGNED) |
			   FIELD_PREP(GPON_ONU_STATE_MASK, GPON_O1_INITIAL));
	regmap_clear_bits(map, GPON_DS_CFG, GPON_DS_CFG_FEC_THRESHOLD |
					    GPON_DS_CFG_BWM_NO_FILTER);
	regmap_set_bits(map, GPON_DS_PLOAM_CFG, GPON_DS_PLOAM_CFG_BCAST |
						GPON_DS_PLOAM_CFG_FILTER);

	/* End of packet, multicast filter and reassembly of the GEM frames */
	regmap_write(map, GPON_DS_PTI_OMCI, GPON_DS_PTI_END);
	regmap_write(map, GPON_DS_PTI_TDM, GPON_DS_PTI_END);
	regmap_write(map, GPON_DS_PTI_ETH, GPON_DS_PTI_END);
	regmap_write(map, GPON_GEM_DS_MC_CFG, GPON_GEM_DS_MC_CFG_VAL);
	regmap_update_bits(map, GPON_GEM_DS_TIMEOUT,
			   GPON_GEM_DS_TIMEOUT_OMCI |
			   GPON_GEM_DS_TIMEOUT_FRAMES,
			   GPON_GEM_DS_TIMEOUT_OMCI |
			   FIELD_PREP(GPON_GEM_DS_TIMEOUT_FRAMES, 16));
}

/* Set up the transmitter and leave it off, see rtl960x_pon_tx_enable(). */
static void rtl960x_pon_init_upstream(struct rtl960x_pon *pon)
{
	/* The transmitter is off, only give the burst enable its polarity */
	rtl960x_pon_write_protected(pon, GPON_US_CFG, GPON_US_CFG_BEN_HIGH);
	rtl960x_pon_set_auto_burst(pon, false);
	regmap_write(pon->gpon, GPON_US_PLOAM_CFG, 0);

	regmap_write(pon->gpon, GPON_GEM_US_PTI, GPON_GEM_US_PTI_VAL);
	rtl960x_pon_write_protected(pon, GPON_US_LASER,
				    FIELD_PREP(GPON_US_LASER_ON_TIME, 32) |
				    FIELD_PREP(GPON_US_LASER_OFF_TIME, 40));
	regmap_update_bits(pon->gpon, GPON_US_ONU_ID, GPON_ONU_ID_MASK,
			   FIELD_PREP(GPON_ONU_ID_MASK,
				      GPON_PLOAM_ONU_UNASSIGNED));
	rtl960x_pon_write_protected(pon, GPON_US_MIN_DELAY,
				    GPON_US_MIN_DELAY_VAL);
	rtl960x_pon_set_eqd(pon, 0);
	rtl960x_pon_init_burst_gate(pon);
}

static int rtl960x_pon_reset(struct rtl960x_pon *pon)
{
	u32 val;

	regmap_write(pon->gpon, GPON_RESET, GPON_RESET_REQ);
	regmap_write(pon->gpon, GPON_RESET, 0);

	return regmap_read_poll_timeout(pon->gpon, GPON_RESET, val,
					val & GPON_RESET_DONE, 10, 10000);
}

/*
 * Force the link of the PON port of the switch. There is no PHY to report one,
 * and the OMCI messages also go through the switch, long before the PON is up.
 */
static void rtl960x_pon_set_port_link(struct rtl960x_pon *pon, bool up)
{
	regmap_write(pon->swcore, SW_ABLTY_FORCE_MODE, SW_ABLTY_FORCE_MODE_ALL);
	regmap_write(pon->swcore, SW_FORCE_P_ABLTY,
		     up ? SW_FORCE_P_ABLTY_LINK | SW_FORCE_P_ABLTY_DUPLEX |
			  FIELD_PREP(SW_FORCE_P_ABLTY_SPEED,
				     SW_FORCE_P_ABLTY_SPEED_1000) : 0);
}

/*
 * Bring up the MAC, called when the network device is opened. The transmitter
 * stays off until the core enables it. The interrupt is enabled last, when all
 * state it uses is valid.
 */
static int rtl960x_pon_start(struct xpon_device *xpon)
{
	struct rtl960x_pon *pon = xpon_device_priv(xpon);
	int ret;

	scoped_guard(mutex, &pon->lock) {
		rtl960x_pbo_init(pon);

		ret = rtl960x_pon_reset(pon);
		if (!ret)
			ret = rtl960x_pon_cam_clear_all(pon);
		if (ret) {
			dev_err(pon->dev, "GPON MAC does not start: %d\n", ret);
			return ret;
		}

		bitmap_zero(pon->flow_used, RTL960X_PON_FLOW_LAST + 1);
		bitmap_zero(pon->gem_encrypted, GPON_NUM_GEM_PORTS);
		memset(pon->tcont_valid, 0, sizeof(pon->tcont_valid));
		pon->omcc_valid = false;
		pon->onu_id = GPON_PLOAM_ONU_UNASSIGNED;
		pon->state = GPON_O1_INITIAL;
		memset(&pon->burst, 0, sizeof(pon->burst));

		ret = rtl960x_pon_init_rules(pon);
		if (ret)
			return ret;

		rtl960x_pon_init_downstream(pon);
		rtl960x_pon_init_upstream(pon);

		regmap_set_bits(pon->swcore, SW_DYNGASP_CTRL,
				SW_DYNGASP_CTRL_CMP_INV);
		regmap_update_bits(pon->swcore, SW_PON_TRAP_CFG,
				   SW_PON_TRAP_CFG_OMCI_PRI, 7);

		regmap_write(pon->gpon, GPON_DS_INTR_MASK,
			     GPON_DS_INTR_MASK_VAL);
		regmap_write(pon->gpon, GPON_INTR_MASK, GPON_INTR_DS);
		regmap_write(pon->swcore, SW_INTR_IMS,
			     SW_INTR_GPON | SW_INTR_DYING_GASP);
		regmap_set_bits(pon->swcore, SW_INTR_IMR,
				SW_INTR_GPON | SW_INTR_DYING_GASP);
		rtl960x_pon_set_port_link(pon, true);
		pon->started = true;
	}

	enable_irq(pon->irq);
	schedule_delayed_work(&pon->watchdog, msecs_to_jiffies(WATCHDOG_MS));

	return 0;
}

/*
 * Undo rtl960x_pon_start(). The watchdog and the interrupt take the lock, so
 * stop them before taking it.
 */
static void rtl960x_pon_stop(struct xpon_device *xpon)
{
	struct rtl960x_pon *pon = xpon_device_priv(xpon);

	cancel_delayed_work_sync(&pon->watchdog);
	disable_irq(pon->irq);
	rtl960x_pon_tx_enable(pon, false);

	guard(mutex)(&pon->lock);

	rtl960x_pon_set_port_link(pon, false);
	regmap_clear_bits(pon->swcore, SW_INTR_IMR,
			  SW_INTR_GPON | SW_INTR_DYING_GASP);
	regmap_write(pon->gpon, GPON_INTR_MASK, 0);
	regmap_clear_bits(pon->pbo, PBO_DS_CTL, PBO_CTL_EN);
	pon->started = false;
}

static int rtl960x_pon_get_gem_stats(struct xpon_device *xpon, u16 gem_port_id,
				     struct xpon_port_stats *stats)
{
	struct rtl960x_pon *pon = xpon_device_priv(xpon);
	int flow;

	guard(mutex)(&pon->lock);

	flow = rtl960x_pon_find_flow(pon, gem_port_id);
	if (flow < 0)
		return flow;

	rtl960x_pon_update_flow_stats(pon, flow);
	*stats = pon->flow_stats[flow];

	return 0;
}

static const struct xpon_mac_ops rtl960x_pon_mac_ops = {
	.start		= rtl960x_pon_start,
	.stop		= rtl960x_pon_stop,
	.set_identity	= rtl960x_pon_set_identity,
	.set_tcont	= rtl960x_pon_set_tcont,
	.set_gem	= rtl960x_pon_set_gem,
	.set_omcc	= rtl960x_pon_set_omcc,
	.set_port_crypto = rtl960x_pon_set_port_crypto,
	.offload_rule	= rtl960x_pon_offload_rule,
	.set_uni	= rtl960x_pon_set_uni,
	.get_hw_status	= rtl960x_pon_get_hw_status,
	.get_gem_stats	= rtl960x_pon_get_gem_stats,
	.ploam_ops	= &rtl960x_pon_ploam_ops,
};

static int rtl960x_pon_get_limits(struct xpon_device *xpon,
				  const struct xpon_link_mode *mode,
				  struct xpon_mac_limits *limits)
{
	*limits = (struct xpon_mac_limits) {
		.max_tconts	= RTL960X_PON_NUM_DATA_TCONTS + 1,
		.max_gems	= RTL960X_PON_FLOW_LAST,
		.max_queues	= RTL960X_PON_NUM_LEVELS,
		.capabilities	= XPON_MAC_CAP_CRYPTO |
				  XPON_MAC_CAP_DYING_GASP |
				  XPON_MAC_CAP_SUPERFRAME,
	};

	return 0;
}

/*
 * The limits are known before the PON is up, because omcid reports them to the
 * OLT in its first MIB upload.
 */
static const struct xpon_mac_desc rtl9601d_pon_mac_desc = {
	.name		= "rtl9601d-pon",
	.modes		= &rtl9601d_pon_mode,
	.num_modes	= 1,
	.get_limits	= rtl960x_pon_get_limits,
};

/* Interrupt and watchdog */

/*
 * Handle the interrupt that the GPON MAC and the detector of the supply voltage
 * share.
 *
 * A dying gasp is reported from here, as the board only runs for some
 * milliseconds more. PLOAM messages go to the thread, because their handling
 * sleeps.
 */
static irqreturn_t rtl960x_pon_irq(int irq, void *data)
{
	struct rtl960x_pon *pon = data;
	u32 status, events;

	regmap_read(pon->swcore, SW_INTR_IMS, &status);
	status &= SW_INTR_GPON | SW_INTR_DYING_GASP;
	regmap_write(pon->swcore, SW_INTR_IMS, status);

	if (status & SW_INTR_DYING_GASP) {
		/* The supply does not come back without a restart */
		regmap_clear_bits(pon->swcore, SW_INTR_IMR, SW_INTR_DYING_GASP);
		dev_emerg(pon->dev, "power is failing\n");
		xpon_report_dying_gasp(pon->xpon);
	}

	/* Reading the events clears them */
	regmap_read(pon->gpon, GPON_DS_INTR_DLT, &events);
	if (events)
		return IRQ_WAKE_THREAD;

	return status ? IRQ_HANDLED : IRQ_NONE;
}

/* Pass a message from the FIFO to the core. Returns false if there was none. */
static bool rtl960x_pon_ploam_rx(struct rtl960x_pon *pon)
{
	struct gpon_ploam_msg msg;
	unsigned int i;
	u32 val;

	regmap_read(pon->gpon, GPON_DS_PLOAM_IND, &val);
	if (val == GPON_NO_CLK || (val & GPON_DS_PLOAM_IND_EMPTY))
		return false;

	for (i = 0; i < PLOAM_WORDS; i++) {
		regmap_read(pon->gpon, GPON_DS_PLOAM_DATA(i), &val);
		put_unaligned_be16(val, (u8 *)&msg + i * 2);
	}
	regmap_write(pon->gpon, GPON_DS_PLOAM_IND, GPON_DS_PLOAM_IND_DEQ);

	xpon_ploam_rx(pon->xpon, &msg);

	return true;
}

/*
 * Empty the PLOAM FIFO. The budget keeps a broken line that floods the FIFO
 * from using all of the CPU.
 */
static irqreturn_t rtl960x_pon_irq_thread(int irq, void *data)
{
	struct rtl960x_pon *pon = data;
	unsigned int count = 0;

	while (count < PLOAM_RX_BUDGET && rtl960x_pon_ploam_rx(pon))
		count++;

	/*
	 * A signal at the limit of the receiver changes the line status all the
	 * time. The interrupt is masked until this function returns, so wait.
	 */
	if (!count)
		fsleep(1000);

	return IRQ_HANDLED;
}

/*
 * Restart the clock recovery. The registers of the MAC must not be read while
 * its clock is in reset, so keep the interrupt handler out as well.
 */
static void rtl960x_pon_relock_rx(struct rtl960x_pon *pon)
{
	disable_irq(pon->irq);
	scoped_guard(mutex, &pon->lock)
		rtl960x_pon_serdes_reset_cdr(pon);
	enable_irq(pon->irq);
}

/*
 * The receiver can lock to a wrong position after the signal was lost. Then
 * there is no framing, or the frames have no valid bandwidth map.
 */
static bool rtl960x_pon_rx_is_misaligned(struct rtl960x_pon *pon, u32 status)
{
	u32 lom = rtl960x_pon_read_counter(pon, GPON_DS_CNT_LOM);

	if (status & GPON_DS_INTR_STS_LOF)
		return rtl960x_pon_has_signal(pon);

	return FIELD_GET(GPON_DS_CNT_LOM_PLEND, lom) +
	       FIELD_GET(GPON_DS_CNT_LOM_SUPERFRAME, lom) > WATCHDOG_MAX_LOM;
}

/*
 * Repair what the hardware does not recover from by itself:
 *
 * * a receiver that has stopped, or has locked to a wrong position
 * * a transmitter that did not start right, which the OLT never answers
 *
 * It also collects the statistics.
 */
static void rtl960x_pon_watchdog(struct work_struct *work)
{
	struct rtl960x_pon *pon = container_of(to_delayed_work(work),
					       struct rtl960x_pon, watchdog);
	unsigned int tick = ++pon->watchdog_ticks;
	bool relock = false;
	u32 status;

	scoped_guard(mutex, &pon->lock) {
		regmap_read(pon->gpon, GPON_DS_INTR_STS, &status);
		if (status == GPON_NO_CLK)
			rtl960x_pon_serdes_restart_rx(pon);
		else if (!(tick % WATCHDOG_TICKS(5000)))
			relock = rtl960x_pon_rx_is_misaligned(pon, status);

		if (pon->tx_enabled && pon->state >= GPON_O3_SERIAL_NUMBER &&
		    pon->onu_id == GPON_PLOAM_ONU_UNASSIGNED) {
			/* The transmitter does not start right every time */
			if (!(tick % WATCHDOG_TICKS(2000)))
				rtl960x_pon_serdes_reset_tx(pon);
			rtl960x_pon_ploam_set_serial(pon);
		}
	}

	if (relock) {
		dev_dbg(pon->dev, "downstream is misaligned, locking again\n");
		rtl960x_pon_relock_rx(pon);
	}

	if (!(tick % WATCHDOG_TICKS(1000)))
		rtl960x_pon_update_stats(pon);

	schedule_delayed_work(&pon->watchdog, msecs_to_jiffies(WATCHDOG_MS));
}

/* Probe */

/*
 * Get one of the two parts of the RAM in which the packet buffer keeps its
 * packets. The hardware takes only a base address and expects PBO_POOL_SIZE.
 */
static int rtl960x_pon_get_pool(struct rtl960x_pon *pon, const char *name,
				u32 *base)
{
	struct resource res;
	int ret;

	ret = of_reserved_mem_region_to_resource_byname(pon->dev->of_node, name,
							&res);
	if (ret)
		return dev_err_probe(pon->dev, ret, "no %s memory\n", name);
	if (resource_size(&res) < PBO_POOL_SIZE)
		return dev_err_probe(pon->dev, -EINVAL,
				     "%s memory is too small\n", name);
	*base = res.start;

	return 0;
}

/* An access between these ranges is a bus error */
static const struct regmap_range rtl960x_pbo_ranges[] = {
	regmap_reg_range(0x2000, 0x2bfc),
	regmap_reg_range(0x4000, 0x40fc),
	regmap_reg_range(0x5400, 0x54fc),
	regmap_reg_range(0xa000, 0xa1fc),
	regmap_reg_range(0xc000, 0xc0fc),
	regmap_reg_range(0xd400, 0xd4fc),
};

static const struct regmap_access_table rtl960x_pbo_table = {
	.yes_ranges = rtl960x_pbo_ranges,
	.n_yes_ranges = ARRAY_SIZE(rtl960x_pbo_ranges),
};

static struct regmap *rtl960x_pon_init_regmap(struct platform_device *pdev,
					      const char *name,
					      const struct regmap_access_table *table)
{
	const struct regmap_config config = {
		.name = name,
		.reg_bits = 32,
		.val_bits = 32,
		.reg_stride = 4,
		.max_register = 0xfffc,
		.rd_table = table,
		.wr_table = table,
	};
	void __iomem *base;

	base = devm_platform_ioremap_resource_byname(pdev, name);
	if (IS_ERR(base))
		return ERR_CAST(base);

	return devm_regmap_init_mmio(&pdev->dev, base, &config);
}

/*
 * The SerDes is a child node. Its driver has to register the PHY before the
 * core can use the MAC, so populate the children first.
 */
static int rtl960x_pon_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct reset_control *reset;
	struct rtl960x_pon *pon;
	int ret;

	BUILD_BUG_ON(sizeof(struct gpon_ploam_msg) != 12);

	pon = devm_kzalloc(dev, sizeof(*pon), GFP_KERNEL);
	if (!pon)
		return -ENOMEM;

	pon->dev = dev;
	pon->onu_id = GPON_PLOAM_ONU_UNASSIGNED;
	pon->state = GPON_O1_INITIAL;
	INIT_DELAYED_WORK(&pon->watchdog, rtl960x_pon_watchdog);
	ret = devm_mutex_init(dev, &pon->lock);
	if (ret)
		return ret;
	memset(pon->port_pcp, XPON_RULE_PCP_KEEP, sizeof(pon->port_pcp));
	platform_set_drvdata(pdev, pon);

	pon->swcore = syscon_regmap_lookup_by_phandle(dev->of_node,
						      "realtek,switch");
	if (IS_ERR(pon->swcore))
		return dev_err_probe(dev, PTR_ERR(pon->swcore),
				     "no switch core registers\n");

	pon->gpon = rtl960x_pon_init_regmap(pdev, "gpon", NULL);
	if (IS_ERR(pon->gpon))
		return PTR_ERR(pon->gpon);

	pon->pbo = rtl960x_pon_init_regmap(pdev, "buffer", &rtl960x_pbo_table);
	if (IS_ERR(pon->pbo))
		return PTR_ERR(pon->pbo);

	ret = rtl960x_pon_get_pool(pon, "upstream", &pon->pbo_us_base);
	if (ret)
		return ret;
	ret = rtl960x_pon_get_pool(pon, "downstream", &pon->pbo_ds_base);
	if (ret)
		return ret;

	reset = devm_reset_control_get_exclusive_deasserted(dev, NULL);
	if (IS_ERR(reset))
		return dev_err_probe(dev, PTR_ERR(reset), "no reset\n");

	pon->irq = platform_get_irq(pdev, 0);
	if (pon->irq < 0)
		return pon->irq;

	pon->xpon = xpon_device_alloc(dev, &rtl9601d_pon_mac_desc,
				      &rtl960x_pon_mac_ops, pon);
	if (IS_ERR(pon->xpon))
		return PTR_ERR(pon->xpon);

	ret = request_threaded_irq(pon->irq, rtl960x_pon_irq,
				   rtl960x_pon_irq_thread,
				   IRQF_ONESHOT | IRQF_NO_AUTOEN,
				   dev_name(dev), pon);
	if (ret)
		goto err_free;

	ret = of_platform_populate(dev->of_node, NULL, NULL, dev);
	if (ret)
		goto err_irq;

	ret = xpon_device_register(pon->xpon);
	if (ret)
		goto err_depopulate;

	ret = rtl960x_pon_netdev_init(pon);
	if (ret)
		goto err_unregister;

	return 0;

err_unregister:
	xpon_device_unregister(pon->xpon);
err_depopulate:
	of_platform_depopulate(dev);
err_irq:
	free_irq(pon->irq, pon);
err_free:
	xpon_device_free(pon->xpon);
	return ret;
}

static void rtl960x_pon_remove(struct platform_device *pdev)
{
	struct rtl960x_pon *pon = platform_get_drvdata(pdev);

	rtl960x_pon_netdev_exit(pon);
	xpon_device_unregister(pon->xpon);
	of_platform_depopulate(&pdev->dev);
	free_irq(pon->irq, pon);
	xpon_device_free(pon->xpon);
}

static const struct of_device_id rtl960x_pon_of_match[] = {
	{ .compatible = "realtek,rtl9601d-pon" },
	{ /* sentinel */ }
};
MODULE_DEVICE_TABLE(of, rtl960x_pon_of_match);

static struct platform_driver rtl960x_pon_driver = {
	.probe	= rtl960x_pon_probe,
	.remove	= rtl960x_pon_remove,
	.driver	= {
		.name		= "rtl960x-pon",
		.of_match_table	= rtl960x_pon_of_match,
	},
};

static struct platform_driver * const rtl960x_pon_drivers[] = {
	&rtl960x_pon_serdes_driver,
	&rtl960x_pon_driver,
};

static int __init rtl960x_pon_module_init(void)
{
	return platform_register_drivers(rtl960x_pon_drivers,
					 ARRAY_SIZE(rtl960x_pon_drivers));
}
module_init(rtl960x_pon_module_init);

static void __exit rtl960x_pon_module_exit(void)
{
	platform_unregister_drivers(rtl960x_pon_drivers,
				    ARRAY_SIZE(rtl960x_pon_drivers));
}
module_exit(rtl960x_pon_module_exit);

MODULE_DESCRIPTION("Realtek RTL9601D GPON MAC driver");
MODULE_LICENSE("GPL");
