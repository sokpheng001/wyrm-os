/*
 * Project: Wyrm OS
 * Date: 2026-12-22
 * Authors: kwan, oda, sokpheng001
 *
 * Arm PrimeCell PL031 real-time clock (QEMU virt's wall clock): a count of seconds the
 * host or firmware set, read with one register load.
 */

#ifndef WYRM_DRIVERS_PL031_H
#define WYRM_DRIVERS_PL031_H

#include "types.h"

#ifndef __ASSEMBLY__

/* True if a PL031 answers at base (its PrimeCell and peripheral ID registers match). */
bool pl031_present(uptr base);

/* Its seconds counter: seconds since 1970-01-01 UTC as QEMU and firmware set it. */
u32 pl031_seconds(uptr base);

#endif /* !__ASSEMBLY__ */

#endif /* WYRM_DRIVERS_PL031_H */
