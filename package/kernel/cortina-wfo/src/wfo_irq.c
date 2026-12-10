// SPDX-License-Identifier: GPL-2.0-only
/*
 * Soft interrupts raised by the packet engines. Both radios share one event
 * line and one fault line; the handler finds the radio that raised an event
 * by comparing each context's event generation with its acknowledgment.
 */
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/irqdomain.h>
#include <linux/of.h>

#include "wfo.h"

#define WFO_SOFT_IRQ_NODE	"/soc/interrupt-controller@f4329004"
/* Host view of WFO_PE_SOFT_EVENT and WFO_PE_SOFT_FAULT */
#define WFO_SOFT_IRQ_PHYS	0xf4329014
#define WFO_SOFT_IRQ_SIZE	8
#define WFO_SOFT_EVENT		0x0
#define WFO_SOFT_FAULT		0x4
#define WFO_HWIRQ_FAULT		0
#define WFO_HWIRQ_EVENT		1

static DEFINE_MUTEX(wfo_irq_lock);
static void __iomem *wfo_soft;
static unsigned int wfo_event_irq;
static unsigned int wfo_fault_irq;
static struct wfo_radio *wfo_irq_radios[WFO_SLOTS];
static u64 wfo_event_irqs;
static u64 wfo_fault_irqs;

u64 wfo_irq_event_count(void)
{
	return READ_ONCE(wfo_event_irqs);
}

u64 wfo_irq_fault_count(void)
{
	return READ_ONCE(wfo_fault_irqs);
}

void wfo_kick(struct wfo_radio *r)
{
	if (READ_ONCE(r->running))
		mod_delayed_work_on(wfo_work_cpu(), system_wq, &r->work, 0);
}

static irqreturn_t wfo_fault_handler(int irq, void *data)
{
	unsigned int slot;

	writel(0, wfo_soft + WFO_SOFT_FAULT);
	readl(wfo_soft + WFO_SOFT_FAULT);
	wfo_fault_irqs++;
	wfo_engine_report_faults();
	for (slot = 0; slot < WFO_SLOTS; slot++) {
		struct wfo_radio *r = READ_ONCE(wfo_irq_radios[slot]);

		if (r)
			wake_up_all(&r->wait);
	}
	return IRQ_HANDLED;
}

static bool wfo_ack_tx_event(struct wfo_radio *r)
{
	u32 gen = wfo_pe1_rd(r, WFO_MB_EVENT_GEN);

	if (gen == wfo_pe1_rd(r, WFO_MB_EVENT_ACK))
		return false;
	wfo_pe1_wr(r, WFO_MB_EVENT_ACK, gen);
	return true;
}

static bool wfo_ack_rx_event(struct wfo_radio *r)
{
	u32 gen;

	if (!READ_ONCE(r->rx_owned) || !r->pe0.memory)
		return false;
	gen = wfo_pe0_rd(r, WFO_MB_EVENT_GEN);
	if (gen == wfo_pe0_rd(r, WFO_MB_EVENT_ACK))
		return false;
	wfo_pe0_wr(r, WFO_MB_EVENT_ACK, gen);
	return true;
}

static void wfo_radio_event(struct wfo_radio *r)
{
	bool tx_event, rx_event;
	u32 sent;

	tx_event = wfo_ack_tx_event(r);
	rx_event = wfo_ack_rx_event(r);
	if (tx_event || rx_event) {
		if (wq_has_sleeper(&r->wait))
			wake_up_all(&r->wait);
		wfo_kick(r);
	}
	if (!tx_event || !READ_ONCE(r->running))
		return;

	/*
	 * Frames held for a dozing peer went out through the NI, or the PE
	 * queued one for it: it raises an event when a TIM changes, but
	 * publishes the TIM through its cache, so recount PS_PENDING instead.
	 */
	sent = wfo_pe1_rd(r, WFO_TXM_NI_SENT);
	if (sent != r->tx.ni_sent_seen ||
	    !bitmap_empty(r->ps_peers, WFO_MACIDS) ||
	    !bitmap_empty(r->sp_peers, WFO_MACIDS)) {
		r->tx.ni_sent_seen = sent;
		queue_work_on(wfo_work_cpu(), system_wq, &r->ps_work);
	}
}

static irqreturn_t wfo_event_handler(int irq, void *data)
{
	unsigned int slot;

	writel(0, wfo_soft + WFO_SOFT_EVENT);
	readl(wfo_soft + WFO_SOFT_EVENT);
	wfo_event_irqs++;
	for (slot = 0; slot < WFO_SLOTS; slot++) {
		struct wfo_radio *r = READ_ONCE(wfo_irq_radios[slot]);

		if (r && r->pe1.memory)
			wfo_radio_event(r);
	}
	return IRQ_HANDLED;
}

static int wfo_irq_map(void)
{
	struct irq_domain *domain;
	struct device_node *np;

	np = of_find_node_by_path(WFO_SOFT_IRQ_NODE);
	if (!np)
		return -ENODEV;
	domain = irq_find_host(np);
	of_node_put(np);
	if (!domain)
		return -ENODEV;

	wfo_event_irq = irq_create_mapping(domain, WFO_HWIRQ_EVENT);
	if (!wfo_event_irq)
		return -ENODEV;
	wfo_fault_irq = irq_create_mapping(domain, WFO_HWIRQ_FAULT);
	if (!wfo_fault_irq)
		return -ENODEV;
	return 0;
}

static int wfo_irq_setup(void)
{
	int ret;

	ret = wfo_irq_map();
	if (ret)
		return ret;

	wfo_soft = ioremap(WFO_SOFT_IRQ_PHYS, WFO_SOFT_IRQ_SIZE);
	if (!wfo_soft)
		return -ENOMEM;
	/* A pending soft interrupt means someone else drives these lines */
	if (readl(wfo_soft + WFO_SOFT_EVENT) ||
	    readl(wfo_soft + WFO_SOFT_FAULT)) {
		ret = -EBUSY;
		goto unmap;
	}

	ret = request_irq(wfo_event_irq, wfo_event_handler, IRQF_NO_AUTOEN,
			  "cortina-wfo-event", wfo_irq_radios);
	if (ret)
		goto unmap;
	ret = request_irq(wfo_fault_irq, wfo_fault_handler, IRQF_NO_AUTOEN,
			  "cortina-wfo-fault", wfo_irq_radios);
	if (ret) {
		free_irq(wfo_event_irq, wfo_irq_radios);
		goto unmap;
	}
	enable_irq(wfo_fault_irq);
	enable_irq(wfo_event_irq);
	wfo_engine_fault_notify(WFO_PE_SOFT_FAULT);
	return 0;

unmap:
	iounmap(wfo_soft);
	wfo_soft = NULL;
	return ret;
}

static void wfo_irq_teardown(void)
{
	wfo_engine_fault_notify(0);
	disable_irq(wfo_fault_irq);
	writel(0, wfo_soft + WFO_SOFT_FAULT);
	free_irq(wfo_fault_irq, wfo_irq_radios);
	disable_irq(wfo_event_irq);
	writel(0, wfo_soft + WFO_SOFT_EVENT);
	free_irq(wfo_event_irq, wfo_irq_radios);
	iounmap(wfo_soft);
	wfo_soft = NULL;
}

int wfo_irq_register(struct wfo_radio *r)
{
	u32 count;
	int ret = 0;

	mutex_lock(&wfo_irq_lock);
	if (!wfo_soft)
		ret = wfo_irq_setup();
	if (!ret) {
		WRITE_ONCE(wfo_irq_radios[r->slot], r);
		count = wfo_pe1_rd(r, WFO_MB_EVENT_COUNT);
		wfo_pe1_wr(r, WFO_TXM_PS_BUFFERED, 0);
		wfo_pe1_wr(r, WFO_MB_EVENT_ACK, count);
		wfo_pe1_wr(r, WFO_MB_EVENT_GEN, count);
		wfo_pe1_wr(r, WFO_MB_EVENT_ADDR, WFO_PE_SOFT_EVENT);
		dma_wmb();
	}
	mutex_unlock(&wfo_irq_lock);
	return ret;
}

void wfo_irq_unregister(struct wfo_radio *r)
{
	unsigned int slot;

	mutex_lock(&wfo_irq_lock);
	if (!wfo_soft || wfo_irq_radios[r->slot] != r)
		goto out;

	if (r->pe1.memory)
		wfo_pe1_wr(r, WFO_MB_EVENT_ADDR, 0);
	if (r->pe0.memory)
		wfo_pe0_wr(r, WFO_MB_EVENT_ADDR, 0);
	dma_wmb();
	WRITE_ONCE(wfo_irq_radios[r->slot], NULL);
	synchronize_irq(wfo_event_irq);
	synchronize_irq(wfo_fault_irq);

	for (slot = 0; slot < WFO_SLOTS; slot++)
		if (wfo_irq_radios[slot])
			goto out;
	wfo_irq_teardown();
out:
	mutex_unlock(&wfo_irq_lock);
}
