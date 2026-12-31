/*
 * Project: Wyrm OS
 * Date: 2026-11-27
 * Authors: kwan, oda, sokpheng001
 *
 * virtio devices over the MMIO transport (OASIS "Virtual I/O Device (VIRTIO)
 * Version 1.2", section 4.2), as found on QEMU's virt board; block and input devices also
 * over PCI (include/drivers/virtio_pci.h). Network cards so far over MMIO only.
 */

#ifndef WYRM_DRIVERS_VIRTIO_H
#define WYRM_DRIVERS_VIRTIO_H

#include "types.h"

#ifndef __ASSEMBLY__

/* Device IDs (spec 5). 0 means an empty slot. */
#define VIRTIO_ID_NONE	  0u
#define VIRTIO_ID_NET	  1u
#define VIRTIO_ID_BLOCK	  2u
#define VIRTIO_ID_CONSOLE 3u
#define VIRTIO_ID_ENTROPY 4u
#define VIRTIO_ID_INPUT	  18u

/* Bytes in one block-device sector: capacity and requests count in these (spec 5.2.4). */
#define VIRTIO_BLK_SECTOR_SIZE 512u

/* Entries in the block device's request queue, and in the other queues these drivers
 * set up but the input devices' (a power of two, spec 2.7; the entropy device allows no
 * more than 8 in QEMU). */
#define VIRTIO_BLK_QUEUE_SIZE 8u

/*
 * Entries in an input device's event queue (a power of two). Each key is about four
 * events (press, sync, release, sync), and a device drops events once every buffer is
 * full, so 32 hold about 8 keys typed while the kernel is busy (8 held only 2, and keys
 * were lost while the desktop drew its first screen).
 */
#define VIRTIO_INPUT_QUEUE_SIZE 32u

/* A block device found and made ready by virtio_mmio_probe. */
struct virtio_blk {
	uptr base;	/* MMIO registers */
	u32 irq;	/* interrupt number at the board's interrupt controller */
	u64 sectors;	/* capacity in VIRTIO_BLK_SECTOR_SIZE sectors */
	bool read_only; /* the device refuses writes (VIRTIO_BLK_F_RO) */
	uptr queue;	/* one page: descriptors, rings, request header and status */
	u16 avail_idx;	/* requests handed to the device so far (wraps) */
	u16 used_idx;	/* requests the device has completed so far (wraps) */
	bool failed;	/* a request was never answered: the device is not used again */
	bool pci;	/* on the PCI transport: notified and acknowledged through... */
	uptr notify;	/* ...the request queue's notify address (16-bit writes) */
	uptr isr;	/* ...and the ISR status byte (read to clear) */
};

/*
 * Look at the virtio-mmio slot at base. Returns its device ID (VIRTIO_ID_NONE for an
 * empty slot), or -1 if there is no virtio device there or it uses the legacy
 * (version 1) interface. A block device is reset, its features negotiated and its
 * request queue set up, and its details are stored in *blk (if blk is not NULL);
 * other devices are left untouched.
 */
int virtio_mmio_probe(uptr base, u32 irq, struct virtio_blk *blk);

/*
 * Read (write = false) or write count sectors starting at sector, to or from buf.
 * buf is a kernel address of count * VIRTIO_BLK_SECTOR_SIZE bytes; the device reaches
 * it by DMA, so it must be physically contiguous (any kernel address is: the kernel's
 * map is an identity map). Waits for the device. Returns 0, or -1 if the range is
 * outside the disk, the disk is read-only for a write, or the device reports an error.
 */
int virtio_blk_rw(struct virtio_blk *blk, u64 sector, void *buf, u32 count, bool write);

/* Longest input device name kept, including the terminating NUL. */
#define VIRTIO_INPUT_NAME_SIZE 32u

/* A keyboard found by virtio_input_probe. */
struct virtio_input {
	uptr base;     /* MMIO registers */
	u32 irq;       /* interrupt number at the board's interrupt controller */
	uptr queue;    /* one page: the event queue and its event buffers */
	u16 avail_idx; /* buffers handed to the device so far (wraps) */
	u16 used_idx;  /* buffers the device has filled so far (wraps) */
	char name[VIRTIO_INPUT_NAME_SIZE]; /* the device's name, e.g. "QEMU Virtio Keyboard" */
	u64 events;			   /* key events received */
	bool pci;    /* on the PCI transport: polled, and notified through... */
	uptr notify; /* ...the event queue's notify address (16-bit writes) */
};

/*
 * Set up the virtio input device at base (VIRTIO_ID_INPUT) if it is a keyboard (it
 * reports letter keys): its event queue is filled with buffers and its interrupt irq
 * registered, so every key press and release goes to keyboard_event (keyboard.h).
 * Returns false, leaving the device alone, if it is not a keyboard or cannot be set up.
 */
bool virtio_input_probe(uptr base, u32 irq, struct virtio_input *in);

/*
 * Read every key event the device has written since the last call, pass each to
 * keyboard_event, and hand the buffers back. The MMIO transport calls it from the
 * device's interrupt; on PCI (polled) the board calls it from the timer tick.
 */
void virtio_input_poll(struct virtio_input *in);

/*
 * A network card (5.1): a receive queue kept full of frame buffers and a send queue
 * that holds one frame at a time. VIRTIO_NET_QUEUE_SIZE entries in each.
 */
#define VIRTIO_NET_QUEUE_SIZE 8u

struct virtio_net {
	uptr base;	 /* MMIO registers (on PCI: the common configuration block) */
	u32 irq;	 /* interrupt number (unused: the card is polled) */
	bool pci;	 /* on the PCI transport: notified through... */
	uptr rx_notify;	 /* ...the receive queue's notify address and... */
	uptr tx_notify;	 /* ...the send queue's (16-bit writes) */
	u8 mac[6];	 /* its address, from the configuration (or 0 if it gives none) */
	bool has_mac;	 /* the card gave its address (VIRTIO_NET_F_MAC) */
	bool link_known; /* the card reports its link (VIRTIO_NET_F_STATUS)... */
	bool link_up;	 /* ...and the link was up when it was set up */
	uptr rxq, txq;	 /* one page each: the queues' descriptors and rings */
	uptr rxbuf[VIRTIO_NET_QUEUE_SIZE / 2];	  /* receive buffers, two to a page */
	uptr txbuf;				  /* the frame being sent */
	u16 rx_avail, rx_used, tx_avail, tx_used; /* indexes so far (they wrap) */
	u64 received, sent;			  /* frames */
	bool failed; /* a send was never finished: the card is not used again */
};

/*
 * Set up the virtio network card at base (VIRTIO_ID_NET, MMIO; virtio_pci_net_probe for
 * PCI): features VERSION_1, MAC and STATUS, its address and link read, the receive
 * queue filled with buffers. Returns
 * false, leaving the card reset, if it cannot be set up (or out of memory).
 */
bool virtio_net_probe(uptr base, u32 irq, struct virtio_net *net);

/* Send one Ethernet frame (NET_FRAME_MIN to NET_FRAME_MAX bytes), waiting until the card
 * has taken it (at most a second). False if the length is wrong or the card failed. */
bool virtio_net_send(struct virtio_net *net, const void *frame, u32 len);

/* Copy one received frame (at most max bytes) into buf and give its buffer back: its
 * length, or 0 if none has arrived. */
u32 virtio_net_recv(struct virtio_net *net, void *buf, u32 max);

#endif /* !__ASSEMBLY__ */

#endif /* WYRM_DRIVERS_VIRTIO_H */
