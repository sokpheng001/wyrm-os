/*
 * Project: Wyrm OS
 * Date: 2026-12-31
 * Authors: kwan, oda, sokpheng001
 *
 * Intel e1000-family network cards, written from Intel's "PCI/PCI-X Family of Gigabit
 * Ethernet Controllers Software Developer's Manual" (8254x, revision 4.0; sections
 * below refer to it) and the "82574 GbE Controller Datasheet" (where the 82574L
 * differs). Legacy descriptors only (3.2.3, 3.3.3): a receive ring of 2 KiB buffers,
 * each handed straight back once its frame is copied out, and a send ring used one
 * frame at a time, a send waiting until the card has written the descriptor back.
 *
 * As with the disk controllers, there is no IOMMU yet to limit the card's own memory
 * accesses (DMA), so it is only ever given its two rings and its buffers. All its
 * interrupts are masked (polled), every wait has a time limit, a length the card writes
 * back is checked against its buffer, and a card that never finishes a send is not
 * used again.
 */

#include "drivers/e1000.h"
#include "hal.h"
#include "lib/string.h"
#include "mmio.h"
#include "net.h"
#include "pmm.h"

/* PCI configuration registers (PCI Local Bus Specification 3.0, 6.2). */
#define PCI_COMMAND		 0x04
#define PCI_COMMAND_MEMORY	 (1u << 1)
#define PCI_COMMAND_BUS_MASTER	 (1u << 2)
#define PCI_COMMAND_INTX_DISABLE (1u << 10)
#define PCI_BAR0		 0x10
#define BAR_IO			 1u
#define BAR_TYPE_MASK		 0x6u
#define BAR_TYPE_64		 0x4u
#define BAR_ADDR_MASK		 (~(u64)0xf)
#define REGS_SIZE		 0x20000u /* 128 KiB of registers (4.1) */

/* Device IDs (5.1; 82574 datasheet 9.3.3). */
#define DEVICE_82540EM 0x100eu
#define DEVICE_82545EM 0x100fu
#define DEVICE_82574L  0x10d3u

/* Registers (13.1, table 13-2). */
#define REG_CTRL   0x0000u
#define REG_STATUS 0x0008u
#define REG_EERD   0x0014u
#define REG_ICR	   0x00c0u
#define REG_IMC	   0x00d8u
#define REG_RCTL   0x0100u
#define REG_TCTL   0x0400u
#define REG_TIPG   0x0410u
#define REG_RDBAL  0x2800u
#define REG_RDBAH  0x2804u
#define REG_RDLEN  0x2808u
#define REG_RDH	   0x2810u
#define REG_RDT	   0x2818u
#define REG_TDBAL  0x3800u
#define REG_TDBAH  0x3804u
#define REG_TDLEN  0x3808u
#define REG_TDH	   0x3810u
#define REG_TDT	   0x3818u
#define REG_MTA	   0x5200u /* multicast table, 128 words */
#define REG_RAL0   0x5400u
#define REG_RAH0   0x5404u
#define MTA_WORDS  128u

#define CTRL_ASDE   (1u << 5)	  /* speed found by itself (13.4.1) */
#define CTRL_SLU    (1u << 6)	  /* link up */
#define CTRL_RST    (1u << 26)	  /* reset; reads 1 until done */
#define STATUS_LU   (1u << 1)	  /* link up (13.4.2) */
#define RAH_AV	    (1u << 31)	  /* receive address valid (13.4.63) */
#define RCTL_EN	    (1u << 1)	  /* receive (13.4.22) */
#define RCTL_BAM    (1u << 15)	  /* accept broadcasts; buffer size 00 is 2048 bytes */
#define RCTL_SECRC  (1u << 26)	  /* strip the frame check sequence */
#define TCTL_EN	    (1u << 1)	  /* send (13.4.33) */
#define TCTL_PSP    (1u << 3)	  /* pad short frames */
#define TCTL_CT	    (0x0fu << 4)  /* collision threshold, as 14.5 recommends */
#define TCTL_COLD   (0x40u << 12) /* collision distance, full duplex */
#define TIPG_COPPER (10u | 8u << 10 | 6u << 20) /* IPGT, IPGR1, IPGR2 (13.4.34) */

/* EEPROM reads (13.4.4): the 8254x has the done bit at 4 and the word address at 8, the
 * 82574 at 1 and 2. Words 0 to 2 are the card's address (table 5-2). */
#define EERD_START	1u
#define EERD_DONE_8254X (1u << 4)
#define EERD_ADDR_8254X 8u
#define EERD_DONE_82574 (1u << 1)
#define EERD_ADDR_82574 2u
#define EERD_DATA	16u

/* Legacy descriptors (3.2.3, 3.3.3). */
struct rx_desc {
	u64 addr;
	u16 length;
	u16 checksum;
	u8 status;
	u8 errors;
	u16 special;
};

struct tx_desc {
	u64 addr;
	u16 length;
	u8 cso;
	u8 cmd;
	u8 status;
	u8 css;
	u16 special;
};

_Static_assert(sizeof(struct rx_desc) == 16 && sizeof(struct tx_desc) == 16,
	       "descriptors are 16 bytes");
_Static_assert((E1000_RING_SIZE * 16) % 128 == 0 && E1000_RING_SIZE * 16 <= PMM_PAGE_SIZE,
	       "a ring is a multiple of 128 bytes and fits a page");

#define RX_DD	  (1u << 0) /* descriptor done */
#define RX_EOP	  (1u << 1) /* end of the frame */
/* CRC, symbol, sequence, carrier extension and data errors (3.2.3.2). */
#define RX_ERRORS 0x97u
#define TX_EOP	  (1u << 0)
#define TX_IFCS	  (1u << 1) /* add the frame check sequence */
#define TX_RS	  (1u << 3) /* report status: write DD back */
#define TX_DD	  (1u << 0)

#define RX_BUF_SIZE 2048u
_Static_assert(2 * RX_BUF_SIZE == PMM_PAGE_SIZE, "two receive buffers a page");
_Static_assert(NET_FRAME_MAX + 4 <= RX_BUF_SIZE, "a frame with its check sequence fits");

#define RESET_WAIT_MS  10u
#define EEPROM_WAIT_MS 10u
#define SEND_WAIT_MS   1000u

static u32 rd(const struct e1000 *nic, u32 reg)
{
	return mmio_read32(nic->regs + reg);
}

static void wr(const struct e1000 *nic, u32 reg, u32 v)
{
	mmio_write32(nic->regs + reg, v);
}

/* Whether ms milliseconds have passed since start (the hardware counter). */
static bool past(u64 start, u64 ms)
{
	return hal_counter() - start > hal_counter_freq() * ms / 1000;
}

bool e1000_is_card(const struct pci_dev *pci)
{
	return pci->vendor == PCI_VENDOR_INTEL &&
	       (pci->device == DEVICE_82540EM || pci->device == DEVICE_82545EM ||
		pci->device == DEVICE_82574L);
}

/* One EEPROM word, or false if the read never finishes. */
static bool eeprom_word(const struct e1000 *nic, bool is_82574, u32 addr, u16 *out)
{
	u32 done = is_82574 ? EERD_DONE_82574 : EERD_DONE_8254X;

	wr(nic, REG_EERD, EERD_START | addr << (is_82574 ? EERD_ADDR_82574 : EERD_ADDR_8254X));
	u64 start = hal_counter();
	u32 v;

	while (!((v = rd(nic, REG_EERD)) & done))
		if (past(start, EEPROM_WAIT_MS))
			return false;
	*out = (u16)(v >> EERD_DATA);
	return true;
}

/* The card's address: receive address 0 if the card filled it in from the EEPROM after
 * reset (13.4.62), otherwise read from the EEPROM and written there. */
static bool read_mac(struct e1000 *nic, bool is_82574)
{
	u32 low = rd(nic, REG_RAL0), high = rd(nic, REG_RAH0);

	if (!(high & RAH_AV)) {
		u16 w[3];

		for (u32 i = 0; i < 3; i++)
			if (!eeprom_word(nic, is_82574, i, &w[i]))
				return false;
		low = w[0] | (u32)w[1] << 16;
		high = w[2] | RAH_AV;
		wr(nic, REG_RAL0, low);
		wr(nic, REG_RAH0, high);
	}
	for (u32 i = 0; i < 4; i++)
		nic->mac[i] = (u8)(low >> (8 * i));
	nic->mac[4] = (u8)high;
	nic->mac[5] = (u8)(high >> 8);
	return (low | (high & 0xffffu)) != 0;
}

static uptr zeroed_page(void)
{
	uptr p = pmm_alloc_page();

	if (p)
		memset((void *)p, 0, PMM_PAGE_SIZE);
	return p;
}

static void free_pages(struct e1000 *nic)
{
	uptr *pages[] = {&nic->rx_ring,	 &nic->tx_ring,	 &nic->txbuf,	&nic->rxbuf[0],
			 &nic->rxbuf[1], &nic->rxbuf[2], &nic->rxbuf[3]};

	_Static_assert(E1000_RING_SIZE / 2 == 4, "the list above names every buffer page");
	for (usize i = 0; i < sizeof(pages) / sizeof(pages[0]); i++) {
		if (*pages[i])
			pmm_free_page(*pages[i]);
		*pages[i] = 0;
	}
}

/* Reset the card and mask its interrupts; false if the reset never finishes. */
static bool reset(const struct e1000 *nic)
{
	wr(nic, REG_IMC, ~0u);
	wr(nic, REG_CTRL, rd(nic, REG_CTRL) | CTRL_RST);
	u64 start = hal_counter();

	/* The register must not be read for a while after the reset starts (14.3). */
	while (!past(start, 1))
		;
	while (rd(nic, REG_CTRL) & CTRL_RST)
		if (past(start, RESET_WAIT_MS))
			return false;
	wr(nic, REG_IMC, ~0u); /* masked again: the reset cleared the mask */
	(void)rd(nic, REG_ICR);
	return true;
}

int e1000_probe(const struct pci_dev *pci, bool (*map)(u64 addr, u64 size), struct e1000 *nic,
		const char **why)
{
	*nic = (struct e1000){0};
	*why = "not an e1000 card";
	if (!e1000_is_card(pci))
		return -1;
	bool is_82574 = pci->device == DEVICE_82574L;

	nic->model = pci->device == DEVICE_82540EM   ? "82540EM"
		     : pci->device == DEVICE_82545EM ? "82545EM"
						     : "82574L";

	u32 bar = pci_read32(pci, PCI_BAR0);
	u64 base = bar & BAR_ADDR_MASK;

	*why = "registers cannot be mapped";
	if (bar & BAR_IO)
		return -1;
	if ((bar & BAR_TYPE_MASK) == BAR_TYPE_64)
		base |= (u64)pci_read32(pci, PCI_BAR0 + 4) << 32;
	if (base == 0 || !map(base, REGS_SIZE))
		return -1;
	nic->regs = (uptr)base;

	/* Memory decoding and bus mastering for this card only; its INTx line off. */
	u32 cmd = pci_read32(pci, PCI_COMMAND) & 0xffffu;

	pci_write32(pci, PCI_COMMAND,
		    cmd | PCI_COMMAND_MEMORY | PCI_COMMAND_BUS_MASTER | PCI_COMMAND_INTX_DISABLE);

	*why = "card did not reset";
	if (rd(nic, REG_STATUS) == ~0u || !reset(nic))
		return -1;
	nic->has_mac = read_mac(nic, is_82574);
	wr(nic, REG_CTRL, rd(nic, REG_CTRL) | CTRL_SLU | CTRL_ASDE);
	for (u32 i = 0; i < MTA_WORDS; i++)
		wr(nic, REG_MTA + 4 * i, 0); /* no multicast groups */

	*why = "out of memory";
	nic->rx_ring = zeroed_page();
	nic->tx_ring = zeroed_page();
	nic->txbuf = zeroed_page();
	bool have_all = nic->rx_ring && nic->tx_ring && nic->txbuf;

	for (u32 i = 0; i < E1000_RING_SIZE / 2; i++) {
		nic->rxbuf[i] = zeroed_page();
		have_all &= nic->rxbuf[i] != 0;
	}
	if (!have_all) {
		free_pages(nic); /* the card was given none of it yet */
		return -1;
	}

	/* Receiving (14.4): every descriptor one buffer; the card owns head to tail - 1, so
	 * the tail one short of the head gives it all but one. */
	volatile struct rx_desc *rx = (void *)nic->rx_ring;

	for (u32 i = 0; i < E1000_RING_SIZE; i++)
		rx[i].addr = (u64)(nic->rxbuf[i / 2] + (i % 2) * RX_BUF_SIZE);
	wr(nic, REG_RDBAL, (u32)nic->rx_ring);
	wr(nic, REG_RDBAH, (u32)((u64)nic->rx_ring >> 32));
	wr(nic, REG_RDLEN, E1000_RING_SIZE * sizeof(struct rx_desc));
	wr(nic, REG_RDH, 0);
	wr(nic, REG_RDT, E1000_RING_SIZE - 1);
	wr(nic, REG_RCTL, RCTL_EN | RCTL_BAM | RCTL_SECRC);

	/* Sending (14.5). */
	wr(nic, REG_TDBAL, (u32)nic->tx_ring);
	wr(nic, REG_TDBAH, (u32)((u64)nic->tx_ring >> 32));
	wr(nic, REG_TDLEN, E1000_RING_SIZE * sizeof(struct tx_desc));
	wr(nic, REG_TDH, 0);
	wr(nic, REG_TDT, 0);
	wr(nic, REG_TIPG, TIPG_COPPER);
	wr(nic, REG_TCTL, TCTL_EN | TCTL_PSP | TCTL_CT | TCTL_COLD);

	nic->link_up = (rd(nic, REG_STATUS) & STATUS_LU) != 0;
	return 0;
}

bool e1000_send(struct e1000 *nic, const void *frame, u32 len)
{
	if (nic->failed || !nic->tx_ring || !frame || len < NET_FRAME_MIN || len > NET_FRAME_MAX)
		return false;
	volatile struct tx_desc *d = (volatile struct tx_desc *)nic->tx_ring + nic->tx_next;

	memcpy((void *)nic->txbuf, frame, len);
	d->addr = (u64)nic->txbuf;
	d->length = (u16)len;
	d->cso = 0;
	d->css = 0;
	d->special = 0;
	d->status = 0;
	d->cmd = TX_EOP | TX_IFCS | TX_RS;
	nic->tx_next = (nic->tx_next + 1) % E1000_RING_SIZE;
	/* The descriptor must be in memory before the tail that hands it over. */
	mmio_barrier();
	wr(nic, REG_TDT, nic->tx_next);

	/* Wait on the hardware counter, which runs with interrupts masked too. */
	u64 start = hal_counter();

	while (!(d->status & TX_DD)) {
		if (past(start, SEND_WAIT_MS)) {
			nic->failed = true;
			return false;
		}
	}
	nic->sent++;
	return true;
}

u32 e1000_recv(struct e1000 *nic, void *buf, u32 max)
{
	u32 n = 0;

	if (!nic->rx_ring)
		return 0;
	/* At most one pass over the ring, so a card that keeps receiving cannot hold the
	 * caller here. */
	for (u32 seen = 0; n == 0 && seen < E1000_RING_SIZE; seen++) {
		volatile struct rx_desc *d = (volatile struct rx_desc *)nic->rx_ring + nic->rx_next;
		u8 status = d->status;

		if (!(status & RX_DD))
			break;
		/* Read the rest only after seeing DD. */
		mmio_order();
		u32 got = d->length;

		/* A frame with errors, split over buffers, or with a length the card claims
		 * past its buffer or shorter than an Ethernet header is dropped. */
		if ((status & RX_EOP) && !(d->errors & RX_ERRORS) && got >= NET_FRAME_MIN &&
		    got <= RX_BUF_SIZE) {
			n = got < max ? got : max;
			memcpy(buf,
			       (const void *)(nic->rxbuf[nic->rx_next / 2] +
					      (nic->rx_next % 2) * RX_BUF_SIZE),
			       n);
			nic->received++;
		}
		d->status = 0;
		d->errors = 0;
		/* Give the buffer back: it becomes the last the card may fill. */
		mmio_barrier();
		wr(nic, REG_RDT, nic->rx_next);
		nic->rx_next = (nic->rx_next + 1) % E1000_RING_SIZE;
	}
	return n;
}
