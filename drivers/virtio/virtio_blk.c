/*
 * Project: Wyrm OS
 * Date: 2026-12-08
 * Authors: kwan, oda, sokpheng001
 *
 * virtio block requests, shared by the MMIO transport (drivers/virtio/virtio_mmio.c) and
 * the PCI one (drivers/virtio_pci/), from OASIS "Virtual I/O Device (VIRTIO) Version 1.2"
 * (section numbers below refer to it). Moved here from virtio_mmio.c.
 */

#include "arch.h"
#include "drivers/virtio.h"
#include "lib/kprintf.h"
#include "mmio.h"
#include "time.h"
#include "virtio_mmio.h"

/* Block request (5.2.6): header, data, then one status byte the device writes. */
struct virtio_blk_req {
	u32 type;
	u32 reserved;
	u64 sector;
};

#define VIRTIO_BLK_T_IN	 0u /* read */
#define VIRTIO_BLK_T_OUT 1u /* write */
#define VIRTIO_BLK_S_OK	 0u

#define QUEUE_OFF_REQ	 QUEUE_OFF_FREE
#define QUEUE_OFF_STATUS (QUEUE_OFF_FREE + 16u)

/* Largest transfer one descriptor can describe: its length is 32 bits. */
#define VIRTIO_BLK_MAX_SECTORS (0xffffffffu / VIRTIO_BLK_SECTOR_SIZE)

/*
 * How long a request may take before it is declared lost, measured on the hardware
 * counter (time_uptime_ms runs with interrupts masked). A count of polls was used
 * before, but how long a poll takes depends on the machine: on the CI's slow emulated
 * CPU 100 million polls ran out before QEMU had written a sector to the host's disk.
 */
#define VIRTIO_BLK_TIMEOUT_MS 10000u
#define VIRTIO_BLK_POLL_STEP  1024u /* polls between looks at the clock */

/*
 * One request at a time, polled: the chain is always descriptors 0-2, put in the
 * available ring, announced with a notify, then the used ring is polled until the
 * device hands it back (2.7.13, 2.7.14). IRQs stay masked meanwhile so no other thread
 * can start a request on the same queue. The device's DMA is cache-coherent (QEMU virt's
 * Device Tree marks virtio-mmio "dma-coherent"; PCI on x86 always is), so barriers are
 * enough.
 */
int virtio_blk_rw(struct virtio_blk *blk, u64 sector, void *buf, u32 count, bool write)
{
	if (!blk->queue || blk->failed || count == 0 || count > VIRTIO_BLK_MAX_SECTORS ||
	    sector >= blk->sectors || count > blk->sectors - sector || (write && blk->read_only))
		return -1;

	volatile struct virtq_desc *desc = (void *)(blk->queue + QUEUE_OFF_DESC);
	volatile struct virtq_avail *avail = (void *)(blk->queue + QUEUE_OFF_AVAIL);
	volatile struct virtq_used *used = (void *)(blk->queue + QUEUE_OFF_USED);
	volatile struct virtio_blk_req *req = (void *)(blk->queue + QUEUE_OFF_REQ);
	volatile u8 *status = (volatile u8 *)(blk->queue + QUEUE_OFF_STATUS);
	unsigned long flags = arch_irq_save();

	req->type = write ? VIRTIO_BLK_T_OUT : VIRTIO_BLK_T_IN;
	req->reserved = 0;
	req->sector = sector;
	*status = 0xff; /* anything but OK, so a request the device never finished fails */

	desc[0].addr = (u64)(uptr)req;
	desc[0].len = sizeof(struct virtio_blk_req);
	desc[0].flags = VIRTQ_DESC_F_NEXT;
	desc[0].next = 1;
	desc[1].addr = (u64)(uptr)buf;
	desc[1].len = count * VIRTIO_BLK_SECTOR_SIZE;
	desc[1].flags = VIRTQ_DESC_F_NEXT | (write ? 0 : VIRTQ_DESC_F_WRITE);
	desc[1].next = 2;
	desc[2].addr = (u64)(uptr)status;
	desc[2].len = 1;
	desc[2].flags = VIRTQ_DESC_F_WRITE;
	desc[2].next = 0;

	avail->ring[blk->avail_idx % VIRTQ_SIZE] = 0;
	/* The device must see the chain and ring entry before the new index (2.7.13.3). */
	mmio_order();
	avail->idx = ++blk->avail_idx;
	/* ...and the new index before the notification (2.7.13.4). */
	mmio_barrier();
	if (blk->pci)
		mmio_write16(blk->notify, VIRTQ_BLK_REQUESTQ); /* 4.1.4.4: the queue's index */
	else
		mmio_write32(blk->base + VIRTIO_MMIO_QUEUE_NOTIFY, VIRTQ_BLK_REQUESTQ);

	u64 start = time_uptime_ms(), waited = 0;
	u32 polls = 0;

	while (used->idx == blk->used_idx) {
		if (++polls % VIRTIO_BLK_POLL_STEP == 0 &&
		    (waited = time_uptime_ms() - start) >= VIRTIO_BLK_TIMEOUT_MS)
			break;
	}
	bool done = used->idx != blk->used_idx;

	if (done)
		blk->used_idx++;
	else
		blk->failed = true; /* the device still owns the chain: never reuse it */
	/* Read the status byte only after seeing the used index move. */
	mmio_order();
	int r = done && *status == VIRTIO_BLK_S_OK ? 0 : -1;

	/* No interrupt handler yet: clear whatever the device raised for this request
	 * (PCI: reading the ISR status clears it, 4.1.4.5). */
	if (blk->pci)
		(void)mmio_read8(blk->isr);
	else
		mmio_write32(blk->base + VIRTIO_MMIO_INTERRUPT_ACK,
			     mmio_read32(blk->base + VIRTIO_MMIO_INTERRUPT_STATUS));
	arch_irq_restore(flags);
	/* Said, so a disk that stops working is not a mystery: a lost request switches the
	 * device off for good (above), a refused one fails only itself. */
	if (!done)
		kprintf("Disk:   virtio block request lost (%s at sector %lu, no answer after %lu "
			"ms); the disk is off now\n",
			write ? "write" : "read", (unsigned long)sector, (unsigned long)waited);
	else if (r != 0)
		kprintf("Disk:   virtio block %s at sector %lu (%u sectors) failed, status %u\n",
			write ? "write" : "read", (unsigned long)sector, count, (u32)*status);
	return r;
}
