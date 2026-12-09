// SPDX-License-Identifier: GPL-2.0-only
/*
 * Build-time check that the host layout names match the layout the current
 * PE firmware was built with. Removed once host and firmware share one header.
 */
#include <linux/build_bug.h>

#include "wfo.h"
#include "pe-probe.h"
#include "pe/rx-geometry.h"
#include "pe/tx-ownership.h"
#include "pe/amsdu-queue.h"
#include "pe/traffic-flow.h"

static_assert(WFO_CTX_RX_BYTES == PE_PROBE_BYTES);
static_assert(WFO_CTX_TX_BYTES == PE_PROBE_TX_BYTES);
static_assert(WFO_MBOX_OFFSET == PE_PROBE_MAILBOX);
static_assert(WFO_MBOX_MAGIC == PE_PROBE_MAGIC);

static_assert(WFO_MB_DFS_EPOCH_RXQ == RTL_AX_PE_DFS_EPOCH);
static_assert(WFO_TXM_PE0_MBOX == RTL_AX_RX_EVENT_CONTEXT);
static_assert(WFO_TXM_PUBLISH_WRITE == RTL_AX_TX_PUBLISH_WRITE);
static_assert(WFO_TXM_PUBLISH_READ == RTL_AX_TX_PUBLISH_READ);
static_assert(WFO_TXM_WD_NEXT(0) == RTL_AX_TX_WD_NEXT);
static_assert(WFO_RXM_WORK_WRITE == RTL_AX_RX_WORK_WRITE);
static_assert(WFO_RXM_WORK_PROCESS == RTL_AX_RX_WORK_PROCESS);
static_assert(WFO_RXM_WORK_READ == RTL_AX_RX_WORK_READ);
static_assert(WFO_RXM_IDLE_COUNT == RTL_AX_RX_IDLE_COUNT);
static_assert(WFO_RXM_RDU_RXQ == RTL_AX_RX_RDU);
static_assert(WFO_RXM_RDU_RPQ == RTL_AX_RPQ_RDU);
static_assert(WFO_RXM_ARM_BARRIER == RTL_AX_RX_ARM_BARRIER);
static_assert(WFO_RXM_HW_PROD == RTL_AX_RX_HW_PRODUCER);
static_assert(WFO_RXM_REORDER == RTL_AX_RX_REORDER_STATS);
static_assert(WFO_RXM_REJECT == RTL_AX_RX_REJECT_STATS);
static_assert(WFO_RXM_REJECT_COUNT == RTL_AX_RX_REJECT_COUNT);

static_assert(WFO_TX_PS_TIMEOUT == RTL_AX_NI_PS_TIMEOUT);
static_assert(WFO_TX_PS_CANCEL == RTL_AX_NI_PS_CANCEL);
static_assert(WFO_TX_PS_VERSION == RTL_AX_NI_PS_VERSION);
static_assert(WFO_TX_PS_DONE == RTL_AX_NI_PS_DONE);
static_assert(WFO_TX_ACTIVITY == RTL_AX_NI_TX_ACTIVITY);
static_assert(WFO_TX_RPQ_FAULT_TRACE == RTL_AX_RPQ_FAULT_TRACE);
static_assert(WFO_RPQ_FAULT_SLOTS == RTL_AX_RPQ_FAULT_SLOTS);
static_assert(WFO_RPQ_FAULT_WORDS == RTL_AX_RPQ_FAULT_WORDS);
static_assert(WFO_TX_OWNER_STATE == RTL_AX_TX_OWNER_STATE);
static_assert(WFO_TX_NI_FREE == RTL_AX_NI_FREE);
static_assert(WFO_TX_PEER_STATS == RTL_AX_TX_PEER_STATS);
static_assert(WFO_TX_PEER_AMSDU == RTL_AX_TX_PEER_AMSDU);
static_assert(WFO_TX_PEER_BSSID == RTL_AX_TX_PEER_BSSID);
static_assert(WFO_TX_AMSDU_QUEUES == RTL_AX_TX_AMSDU_QUEUES);
static_assert(WFO_TX_NI_AC_PENDING == RTL_AX_TX_NI_AC_PENDING);
static_assert(WFO_TX_ARM_AC_PENDING == RTL_AX_TX_ARM_AC_PENDING);
static_assert(WFO_TX_WMM_QUOTA == RTL_AX_TX_WMM_QUOTA);
static_assert(WFO_TX_WP_FREE == RTL_AX_WP_FREE);
static_assert(WFO_TX_PEER_FLOWS == RTL_AX_TX_PEER_FLOWS);
static_assert(WFO_TX_WP_TAGS == RTL_AX_WP_TAGS);
static_assert(WFO_TX_NI_REQUESTS == RTL_AX_NI_REQUESTS);
static_assert(WFO_TX_HDR_IDS == RTL_AX_NI_ID_END);
static_assert(WFO_TX_REQ_ENTRIES == RTL_AX_TX_REQ_ENTRIES);
static_assert(WFO_REQ_HDR_WORDS == RTL_AX_TX_REQ_HEADER_WORDS);
static_assert(WFO_REQ_INLINE_SEGS == RTL_AX_TX_REQ_INLINE_SEGMENTS);
static_assert(WFO_REQ_MAX_WORDS == RTL_AX_TX_REQ_WORDS);
static_assert(WFO_REQ5_PRELOAD == RTL_AX_TX_AGG_PRELOAD);
static_assert(WFO_REQ4_SHORT_WD == RTL_AX_TX_REQ_SHORT_WD);

static_assert(WFO_RX_WORK_STATUS == RTL_AX_RX_WORK_STATUS);
static_assert(WFO_RX_ARM_RING == RTL_AX_RX_ARM_RING);
static_assert(WFO_RX_SLOT_MAP == RTL_AX_RX_SLOT_MAP);
static_assert(WFO_RX_NI_TAIL == RTL_AX_RX_NI_TAIL);
static_assert(WFO_RX_REORDER_SEARCH == RTL_AX_RX_REORDER_SEARCH);
static_assert(WFO_RX_WORK_IDS == RTL_AX_RX_WORK_IDS);
static_assert(WFO_WORK_ID_OLD == RTL_AX_RX_WORK_OLD);
static_assert(WFO_RX_IDLE_IDS == RTL_AX_RX_IDLE_IDS);
static_assert(WFO_RX_PEER_BYTES == RTL_AX_RX_PEER_BYTES);

static_assert(WFO_TX_ENTRIES == RTL_AX_TX_ENTRIES);
static_assert(WFO_TX_WD_PAGES == RTL_AX_TX_WD_PAGES);
static_assert(WFO_RX_ENTRIES == RTL_AX_RX_ENTRIES);
static_assert(WFO_RX_BUFFERS == RTL_AX_RX_BUFFERS);
static_assert(WFO_RX_BUFFER_BYTES == RTL_AX_RXQ_BUFFER_BYTES);
static_assert(WFO_RPQ_BUFFER_BYTES == RTL_AX_RPQ_BUFFER_BYTES);
static_assert(WFO_NI_UL_ENTRIES == RTL_AX_NI_TX_ENTRIES);

static_assert(sizeof(struct rtl_ax_traffic_flow) == 32);
