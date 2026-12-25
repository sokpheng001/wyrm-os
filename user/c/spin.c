/*
 * Project: Wyrm OS
 * Date: 2026-12-25
 * Authors: kwan, oda, sokpheng001
 *
 * SPIN.BIN: says it is spinning, then loops for ever without calling the kernel again.
 * The tests use it to show that a program can be stopped from outside (user_stop) even
 * when it never makes a system call: the timer's interrupt is a stop point too.
 */

#include "wyrm.h"

long main(long arg)
{
	static const char msg[] = "SPIN.BIN: spinning\n";

	(void)arg;
	wyrm_write(msg, sizeof(msg) - 1);
	for (;;)
		__asm__ volatile("" : : : "memory"); /* an empty step the compiler must keep */
}
