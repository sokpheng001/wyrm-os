/*
 * Project: Wyrm OS
 * Date: 2026-11-25
 * Authors: kwan, oda, sokpheng001
 *
 * Kernel time: periodic tick and uptime.
 */

#ifndef WYRM_TIME_H
#define WYRM_TIME_H

#include "types.h"

#ifndef __ASSEMBLY__

/* Scheduler and timekeeping tick rate. */
#define TIME_TICK_HZ 100u

/* Start the periodic tick. Needs the interrupt controller (hal_init) first. */
void time_init(void);

/* Call poll on every tick, in the tick's interrupt, before the scheduler (one function:
 * drivers of polled devices such as USB keyboards). NULL stops it. */
void time_set_poll(void (*poll)(void));

/* Call each_second once a second, in the tick's interrupt (one function: it should only
 * wake a thread). NULL stops it. */
void time_set_second(void (*each_second)(void));

/* Call each_frame TIME_FRAME_HZ times a second, in the tick's interrupt (one function:
 * the desktop's moving wallpaper; it should only wake a thread). NULL stops it. */
#define TIME_FRAME_HZ 4u
_Static_assert(TIME_TICK_HZ % TIME_FRAME_HZ == 0, "frames fall on ticks");
void time_set_frame(void (*each_frame)(void));

/* Ticks since time_init(). */
u64 time_ticks(void);

/* Milliseconds since the system counter started (normally power-on), from the hardware counter. */
u64 time_uptime_ms(void);

#endif /* !__ASSEMBLY__ */

#endif /* WYRM_TIME_H */
