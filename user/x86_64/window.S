/*
 * Project: Wyrm OS
 * Date: 2026-12-21
 * Authors: kwan, oda, sokpheng001
 *
 * WINDOW.BIN for x86_64: opens a window on the desktop, draws a coloured bar and a line
 * of text in it, checks that a handle it was not given is refused, and says so. With an
 * argument N above 0 it then waits (N yields) so the window can be seen; it never closes
 * the window itself, so the kernel must close it when the program ends. Exits with 0,
 * with the error number if the window cannot be opened, or with 99 if a wrong handle
 * worked.
 */

#include "syscall.h"

	.text
	.global _start
_start:
	mov	%rdi, %rbx		/* N */
	mov	$360, %edi		/* content width */
	mov	$140, %esi		/* and height */
	lea	title(%rip), %rdx
	mov	$title_len, %r10d
	mov	$SYS_WIN_OPEN, %eax
	syscall
	test	%rax, %rax
	js	failed
	mov	%rax, %r12		/* the window's handle */

	mov	%r12, %rdi		/* a bar across the top in the accent blue */
	xor	%esi, %esi
	xor	%edx, %edx
	mov	$360, %r10d
	mov	$8, %r8d
	mov	$0x2f5fa0, %r9d
	mov	$SYS_WIN_FILL, %eax
	syscall

	mov	%r12, %rdi		/* the text at 16,30, scale 2, near black */
	mov	$16, %esi
	mov	$30, %edx
	lea	text(%rip), %r10
	mov	$text_len, %r8d
	mov	$0x021c1c24, %r9d
	mov	$SYS_WIN_TEXT, %eax
	syscall

	lea	7(%r12), %rdi		/* a handle it was never given */
	xor	%esi, %esi
	xor	%edx, %edx
	mov	$10, %r10d
	mov	$10, %r8d
	xor	%r9d, %r9d
	mov	$SYS_WIN_FILL, %eax
	syscall
	cmp	$-SYS_EBADF, %rax
	jne	wrong

	lea	open_msg(%rip), %rdi
	mov	$open_len, %esi
	mov	$SYS_WRITE, %eax
	syscall
	test	%rbx, %rbx
	jz	done
	lea	wait_msg(%rip), %rdi
	mov	$wait_len, %esi
	mov	$SYS_WRITE, %eax
	syscall
1:	mov	$SYS_YIELD, %eax
	syscall
	dec	%rbx
	jnz	1b
done:
	xor	%edi, %edi
	jmp	leave
failed:
	mov	%rax, %rdi
	neg	%rdi
	jmp	leave
wrong:
	mov	$99, %edi
leave:
	mov	$SYS_EXIT, %eax
	syscall
2:	jmp	2b			/* exit does not return */

title:	.ascii	"Hello window"
	.equ	title_len, . - title
text:	.ascii	"Hello from WINDOW.BIN"
	.equ	text_len, . - text
open_msg:
	.ascii	"WINDOW.BIN: window open\n"
	.equ	open_len, . - open_msg
wait_msg:
	.ascii	"WINDOW.BIN: waiting\n"
	.equ	wait_len, . - wait_msg
