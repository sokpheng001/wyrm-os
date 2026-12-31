/*
 * Project: Wyrm OS
 * Date: 2026-12-31
 * Authors: kwan, oda, sokpheng001
 *
 * Intel gigabit network cards of the e1000 family (drivers/e1000/e1000.c): the 82540EM
 * (QEMU's e1000, VirtualBox's default card), the 82545EM (VMware's e1000) and the 82574L
 * (QEMU's and VMware's e1000e). Polled, one frame sent at a time.
 */

#ifndef WYRM_DRIVERS_E1000_H
#define WYRM_DRIVERS_E1000_H

#include "drivers/pci.h"
#include "types.h"

#ifndef __ASSEMBLY__

#define PCI_VENDOR_INTEL 0x8086u

/* Descriptors in each ring: a ring is a multiple of 128 bytes (16-byte descriptors). */
#define E1000_RING_SIZE 8u

struct e1000 {
	uptr regs;	       /* the registers (memory BAR 0) */
	const char *model;     /* "82540EM", "82545EM" or "82574L" */
	u8 mac[6];	       /* its address */
	bool has_mac;	       /* an address was found (receive address 0 or the EEPROM) */
	bool link_up;	       /* the link was up when it was set up */
	uptr rx_ring, tx_ring; /* one page each */
	uptr rxbuf[E1000_RING_SIZE / 2]; /* receive buffers, two to a page */
	uptr txbuf;			 /* the frame being sent */
	u32 rx_next, tx_next;		 /* the next descriptor to look at / fill */
	u64 received, sent;		 /* frames */
	bool failed;			 /* a send was never finished: the card is not used again */
};

/* Whether pci is one of the cards above. */
bool e1000_is_card(const struct pci_dev *pci);

/*
 * Set up the card pci: its registers (BAR 0, mapped with map), a reset, all its
 * interrupts masked, its address read, both rings set up and receiving switched on
 * (its own address and broadcasts). Returns 0, or -1 with a reason in *why.
 */
int e1000_probe(const struct pci_dev *pci, bool (*map)(u64 addr, u64 size), struct e1000 *nic,
		const char **why);

/* Send one Ethernet frame (NET_FRAME_MIN to NET_FRAME_MAX bytes), waiting until the card
 * has taken it (at most a second). False if the length is wrong or the card failed. */
bool e1000_send(struct e1000 *nic, const void *frame, u32 len);

/* Copy one received frame (at most max bytes) into buf and give its buffer back: its
 * length, or 0 if none has arrived. */
u32 e1000_recv(struct e1000 *nic, void *buf, u32 max);

#endif /* __ASSEMBLY__ */

#endif /* WYRM_DRIVERS_E1000_H */
