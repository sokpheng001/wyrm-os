/*
 * Project: Wyrm OS
 * Date: 2026-12-22
 * Authors: kwan, oda, sokpheng001
 *
 * Arm PrimeCell PL031 real-time clock: only its data register is read. Register map and
 * ID values from the PL031 Technical Reference Manual (Arm DDI 0224), chapter 3.
 */

#include "drivers/pl031.h"
#include "mmio.h"

#define PL031_DR       0x000 /* data register: the seconds counter */
#define PL031_PERIPHID 0xfe0 /* four registers, 8 bits each */
#define PL031_PCELLID  0xff0

/* Peripheral ID 0x00141031 (part 0x031, designer Arm 0x41) and the PrimeCell ID
 * 0xb105f00d, each spread over four registers, low byte first. */
static const u8 periph_id[4] = {0x31, 0x10, 0x14, 0x00};
static const u8 pcell_id[4] = {0x0d, 0xf0, 0x05, 0xb1};

bool pl031_present(uptr base)
{
	for (uptr i = 0; i < 4; i++) {
		/* Only the revision (bits 7:4 of the third register) may differ. */
		u8 p = (u8)mmio_read32(base + PL031_PERIPHID + 4 * i);
		u8 mask = i == 2 ? 0x0f : 0xff;

		if ((p & mask) != (periph_id[i] & mask) ||
		    (u8)mmio_read32(base + PL031_PCELLID + 4 * i) != pcell_id[i])
			return false;
	}
	return true;
}

u32 pl031_seconds(uptr base)
{
	return mmio_read32(base + PL031_DR);
}
