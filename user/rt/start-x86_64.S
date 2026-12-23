/*
 * Project: Wyrm OS
 * Date: 2026-12-23
 * Authors: kwan, oda, sokpheng001
 *
 * Start of a C user program on x86_64 (user/README.md): the kernel enters at the first
 * byte with the argument in RDI; the stack is aligned to 16 bytes before the call, as
 * the System V ABI requires, and main's result is the exit code.
 */

#include "syscall.h"

	.section .text.start, "ax"
	.global _start
_start:
	and	$-16, %rsp
	call	main			/* main(argument): RDI in, RAX out */
	mov	%rax, %rdi
	mov	$SYS_EXIT, %eax
	syscall
1:	jmp	1b			/* exit does not return */
