/*
 * Project: Wyrm OS
 * Date: 2026-12-31
 * Authors: kwan, oda, sokpheng001
 *
 * virtio network card (OASIS "Virtual I/O Device (VIRTIO) Version 1.2", section 5.1)
 * over the MMIO transport. Two queues: the receive queue (0) is kept full of 2 KiB
 * buffers, each handed straight back once its frame is copied out; the send queue (1)
 * holds one frame at a time, and a send waits until the card has taken it. Every frame
 * starts with the 12-byte virtio-net header (5.1.6); this driver asks for no offloads,
 * so the header is all zeros on the way out and only its length matters on the way in.
 * The card is polled, its interrupts switched off (2.7.7).
 */

#include "drivers/virtio.h"
#include "hal.h"
#include "lib/string.h"
#include "mmio.h"
#include "net.h"
#include "pmm.h"
#include "virtio_mmio.h"

/* Feature bits (5.1.3). */
#define VIRTIO_NET_F_MAC    5u	/* the configuration holds the card's address */
#define VIRTIO_NET_F_STATUS 16u /* the configuration holds the link status */

/* Configuration (5.1.4): the address, then the status (VIRTIO_NET_S_LINK_UP). */
#define VIRTIO_NET_CFG_MAC    0x00u
#define VIRTIO_NET_CFG_STATUS 0x06u
#define VIRTIO_NET_S_LINK_UP  1u

#define VIRTIO_NET_RXQ 0u /* receiveq1 (5.1.2) */
#define VIRTIO_NET_TXQ 1u /* transmitq1 */

/* The header before every frame, with VERSION_1 always 12 bytes (5.1.6). */
#define VIRTIO_NET_HDR_SIZE 12u

/* A receive buffer: the header and the largest frame fit (5.1.6.3.1 asks for at least
 * 1526 bytes without merged buffers), two to a page. */
#define RX_BUF_SIZE 2048u

/* The driver asks for no interrupts on a queue (2.7.7). */
#define VIRTQ_AVAIL_F_NO_INTERRUPT 1u

/* How long a send may take before the card counts as failed. */
#define SEND_WAIT_MS 1000u
#define CONFIG_TRIES 100

_Static_assert(VIRTIO_NET_QUEUE_SIZE <= VIRTQ_MAX &&
		   (VIRTIO_NET_QUEUE_SIZE & (VIRTIO_NET_QUEUE_SIZE - 1)) == 0,
	       "a queue size is a power of two the queue page holds");
_Static_assert(VIRTIO_NET_HDR_SIZE + NET_FRAME_MAX <= RX_BUF_SIZE &&
		   2 * RX_BUF_SIZE == PMM_PAGE_SIZE,
	       "a frame fits a buffer, two buffers a page");
_Static_assert(VIRTIO_NET_HDR_SIZE + NET_FRAME_MAX <= PMM_PAGE_SIZE, "a frame fits a page");

/* Receive buffer i. */
static uptr rx_buffer(const struct virtio_net *net, u32 i)
{
	return net->rxbuf[i / 2] + (i % 2) * RX_BUF_SIZE;
}

/* Hand descriptor id of the queue at page to the card (its avail index at *idx). */
static void give(uptr page, u16 *idx, u16 id)
{
	volatile struct virtq_avail *avail = (void *)(page + QUEUE_OFF_AVAIL);

	avail->ring[*idx % VIRTIO_NET_QUEUE_SIZE] = id;
	/* The ring entry must be visible before the index that publishes it (2.7.13.3). */
	mmio_order();
	avail->idx = ++*idx;
}

static void notify(const struct virtio_net *net, u32 q)
{
	/* The new available index must be visible before the notification (2.7.13.4). */
	mmio_barrier();
	mmio_write32(net->base + VIRTIO_MMIO_QUEUE_NOTIFY, q);
}

/* The card's address, read until the configuration generation holds still (2.5.1);
 * false if it never does. */
static bool read_mac(uptr base, u8 mac[6])
{
	for (int tries = 0; tries < CONFIG_TRIES; tries++) {
		u32 gen = mmio_read32(base + VIRTIO_MMIO_CONFIG_GENERATION);

		for (u32 i = 0; i < 6; i++)
			mac[i] = mmio_read8(base + VIRTIO_MMIO_CONFIG + VIRTIO_NET_CFG_MAC + i);
		if (gen == mmio_read32(base + VIRTIO_MMIO_CONFIG_GENERATION))
			return true;
	}
	return false;
}

/* Free everything net holds and reset the card. */
static void release(struct virtio_net *net)
{
	mmio_write32(net->base + VIRTIO_MMIO_STATUS, 0);
	for (u32 i = 0; i < VIRTIO_NET_QUEUE_SIZE / 2; i++)
		if (net->rxbuf[i])
			pmm_free_page(net->rxbuf[i]);
	if (net->rxq)
		pmm_free_page(net->rxq);
	if (net->txq)
		pmm_free_page(net->txq);
	if (net->txbuf)
		pmm_free_page(net->txbuf);
}

/* A zeroed page, or 0. */
static uptr zeroed_page(void)
{
	uptr p = pmm_alloc_page();

	if (p)
		memset((void *)p, 0, PMM_PAGE_SIZE);
	return p;
}

bool virtio_net_probe(uptr base, u32 irq, struct virtio_net *net)
{
	u64 offered;

	*net = (struct virtio_net){0};
	if (mmio_read32(base + VIRTIO_MMIO_MAGIC) != VIRTIO_MMIO_MAGIC_VALUE ||
	    mmio_read32(base + VIRTIO_MMIO_VERSION) != VIRTIO_MMIO_VERSION_2 ||
	    mmio_read32(base + VIRTIO_MMIO_DEVICE_ID) != VIRTIO_ID_NET)
		return false;
	if (!virtio_mmio_negotiate(base, (1ull << VIRTIO_NET_F_MAC) | (1ull << VIRTIO_NET_F_STATUS),
				   &offered))
		return false;
	net->base = base;
	net->irq = irq;
	net->has_mac = (offered & (1ull << VIRTIO_NET_F_MAC)) && read_mac(base, net->mac);
	if (offered & (1ull << VIRTIO_NET_F_STATUS)) {
		net->link_known = true;
		net->link_up = (mmio_read16(base + VIRTIO_MMIO_CONFIG + VIRTIO_NET_CFG_STATUS) &
				VIRTIO_NET_S_LINK_UP) != 0;
	}

	net->rxq = zeroed_page();
	net->txq = zeroed_page();
	net->txbuf = zeroed_page();
	bool have_all = net->rxq && net->txq && net->txbuf;

	for (u32 i = 0; i < VIRTIO_NET_QUEUE_SIZE / 2; i++) {
		net->rxbuf[i] = zeroed_page();
		have_all &= net->rxbuf[i] != 0;
	}
	if (!have_all) {
		release(net);
		return false;
	}

	/* Polled: no interrupts from either queue. */
	((volatile struct virtq_avail *)(net->rxq + QUEUE_OFF_AVAIL))->flags =
	    VIRTQ_AVAIL_F_NO_INTERRUPT;
	((volatile struct virtq_avail *)(net->txq + QUEUE_OFF_AVAIL))->flags =
	    VIRTQ_AVAIL_F_NO_INTERRUPT;

	/* Every receive descriptor is one buffer the card writes, all given at once. */
	volatile struct virtq_desc *rx = (void *)(net->rxq + QUEUE_OFF_DESC);

	for (u16 i = 0; i < VIRTIO_NET_QUEUE_SIZE; i++) {
		rx[i].addr = (u64)rx_buffer(net, i);
		rx[i].len = RX_BUF_SIZE;
		rx[i].flags = VIRTQ_DESC_F_WRITE;
		give(net->rxq, &net->rx_avail, i);
	}
	/* The send queue's one descriptor always points at txbuf. */
	volatile struct virtq_desc *tx = (void *)(net->txq + QUEUE_OFF_DESC);

	tx[0].addr = (u64)net->txbuf;

	if (!virtio_mmio_setup_queue(base, VIRTIO_NET_RXQ, net->rxq, VIRTIO_NET_QUEUE_SIZE) ||
	    !virtio_mmio_setup_queue(base, VIRTIO_NET_TXQ, net->txq, VIRTIO_NET_QUEUE_SIZE)) {
		release(net);
		return false;
	}
	virtio_mmio_driver_ok(base);
	notify(net, VIRTIO_NET_RXQ);
	return true;
}

bool virtio_net_send(struct virtio_net *net, const void *frame, u32 len)
{
	volatile struct virtq_desc *tx = (void *)(net->txq + QUEUE_OFF_DESC);
	volatile struct virtq_used *used = (void *)(net->txq + QUEUE_OFF_USED);

	if (net->failed || !net->txq || !frame || len < NET_FRAME_MIN || len > NET_FRAME_MAX)
		return false;
	memset((void *)net->txbuf, 0, VIRTIO_NET_HDR_SIZE);
	memcpy((void *)(net->txbuf + VIRTIO_NET_HDR_SIZE), frame, len);
	tx[0].len = VIRTIO_NET_HDR_SIZE + len;
	tx[0].flags = 0; /* the card reads it */
	give(net->txq, &net->tx_avail, 0);
	notify(net, VIRTIO_NET_TXQ);

	/* Wait on the hardware counter, which runs with interrupts masked too. */
	u64 start = hal_counter(), limit = hal_counter_freq() * SEND_WAIT_MS / 1000;

	while (used->idx == net->tx_used) {
		if (hal_counter() - start > limit) {
			net->failed = true;
			return false;
		}
	}
	mmio_order();
	net->tx_used = used->idx;
	net->sent++;
	return true;
}

u32 virtio_net_recv(struct virtio_net *net, void *buf, u32 max)
{
	volatile struct virtq_used *used = (void *)(net->rxq + QUEUE_OFF_USED);
	u32 n = 0;

	if (!net->rxq)
		return 0;
	/* At most one pass over the ring, so a card that keeps moving its index cannot
	 * hold the caller here. */
	for (u32 seen = 0; n == 0 && net->rx_used != used->idx && seen < VIRTIO_NET_QUEUE_SIZE;
	     seen++) {
		/* Read the entry only after seeing the index that published it. */
		mmio_order();

		volatile struct virtq_used_elem *e =
		    &used->ring[net->rx_used % VIRTIO_NET_QUEUE_SIZE];
		u32 id = e->id % VIRTIO_NET_QUEUE_SIZE, got = e->len;

		/* A length the card claims past its buffer, or shorter than a header and an
		 * Ethernet header, is not believed: that frame is dropped. */
		if (got >= VIRTIO_NET_HDR_SIZE + NET_FRAME_MIN && got <= RX_BUF_SIZE) {
			n = got - VIRTIO_NET_HDR_SIZE;
			if (n > max)
				n = max;
			memcpy(buf, (const void *)(rx_buffer(net, id) + VIRTIO_NET_HDR_SIZE), n);
			net->received++;
		}
		net->rx_used++;
		give(net->rxq, &net->rx_avail, (u16)id);
		notify(net, VIRTIO_NET_RXQ);
	}
	return n;
}
