/*
 * Project: Wyrm OS
 * Date: 2026-12-23
 * Authors: kwan, oda, sokpheng001
 *
 * Start of a C user program on AArch64 (user/README.md): the kernel enters at the first
 * byte with the argument in x0 and the stack pointer 16-byte aligned; main's result is
 * the exit code.
 */

#include "syscall.h"

	.section .text.start, "ax"
	.balign 4
	.global _start
_start:
	bl	main			/* main(argument): x0 in, x0 out */
	mov	x8, #SYS_EXIT
	svc	#0
1:	b	1b			/* exit does not return */
