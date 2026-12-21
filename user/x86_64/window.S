/*
 * Project: Wyrm OS
 * Date: 2026-12-21
 * Authors: kwan, oda, sokpheng001
 *
 * WINDOW.BIN for x86_64: opens a window on the desktop, draws a coloured bar, a line
 * of text and a small picture in it, checks that a handle it was not given and a picture
 * outside its memory are refused, and says so. With an argument N above 0 it then waits
 * (N rounds) and answers its window's input: it names the key typed (h or another), marks
 * a click at 200,100, and ends when its close button is clicked. It never closes the
 * window itself, so the kernel must close it when the program ends. Exits with 0, with the error number if the window
 * cannot be opened, or with 99 if a wrong handle or picture worked.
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

	mov	%r12, %rdi		/* an 8x8 picture from its own memory at 300,30 */
	mov	$300, %esi
	mov	$30, %edx
	mov	$8, %r10d
	mov	$8, %r8d
	lea	picture(%rip), %r9
	mov	$SYS_WIN_PUT, %eax
	syscall

	mov	%r12, %rdi		/* a picture outside its memory is refused */
	xor	%esi, %esi
	xor	%edx, %edx
	mov	$8, %r10d
	mov	$8, %r8d
	mov	$16, %r9d
	mov	$SYS_WIN_PUT, %eax
	syscall
	cmp	$-SYS_EFAULT, %rax
	jne	wrong

	mov	%r12, %rdi		/* one starting 16 bytes before its stack's end too */
	xor	%esi, %esi
	xor	%edx, %edx
	mov	$8, %r10d
	mov	$8, %r8d
	mov	%rsp, %r9
	add	$4095, %r9
	and	$-4096, %r9
	sub	$16, %r9
	mov	$SYS_WIN_PUT, %eax
	syscall
	cmp	$-SYS_EFAULT, %rax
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
wait:	mov	%r12, %rdi		/* its input: keys, clicks, the close button */
	mov	$SYS_WIN_EVENT, %eax
	syscall
	test	%rax, %rax
	jz	idle
	mov	%rax, %rcx
	shr	$32, %rcx		/* the event's type */
	mov	%eax, %edx		/* and its data */
	cmp	$SYS_EV_KEY, %rcx
	je	on_key
	cmp	$SYS_EV_CLICK, %rcx
	je	on_click
	cmp	$SYS_EV_CLOSE, %rcx
	je	on_close
	jmp	next
idle:	mov	$SYS_YIELD, %eax
	syscall
next:	dec	%rbx
	jnz	wait
	jmp	done
on_key:					/* says whether the key was h */
	lea	key_h(%rip), %rdi
	mov	$key_h_len, %esi
	cmp	$'h', %edx
	je	say
	lea	key_other(%rip), %rdi
	mov	$key_other_len, %esi
	jmp	say
on_click:				/* a click at 200,100 leaves a violet mark there */
	lea	click_other(%rip), %rdi
	mov	$click_other_len, %esi
	cmp	$(200 << 16 | 100), %edx
	jne	say
	mov	%r12, %rdi
	mov	$200, %esi
	mov	$100, %edx
	mov	$6, %r10d
	mov	$6, %r8d
	mov	$0x7b5cd6, %r9d
	mov	$SYS_WIN_FILL, %eax
	syscall
	lea	click_ok(%rip), %rdi
	mov	$click_ok_len, %esi
say:	mov	$SYS_WRITE, %eax
	syscall
	jmp	next
on_close:				/* the close button: say so and end */
	lea	close_msg(%rip), %rdi
	mov	$close_len, %esi
	mov	$SYS_WRITE, %eax
	syscall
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

key_h:	.ascii	"WINDOW.BIN: key h\n"
	.equ	key_h_len, . - key_h
key_other:
	.ascii	"WINDOW.BIN: another key\n"
	.equ	key_other_len, . - key_other
click_ok:
	.ascii	"WINDOW.BIN: click at 200,100\n"
	.equ	click_ok_len, . - click_ok
click_other:
	.ascii	"WINDOW.BIN: click elsewhere\n"
	.equ	click_other_len, . - click_other
close_msg:
	.ascii	"WINDOW.BIN: close clicked\n"
	.equ	close_len, . - close_msg

	.balign	4
picture:				/* 8x8, red and green like a chessboard */
	.rept	4
	.long	0xe5484d, 0x3fb06b, 0xe5484d, 0x3fb06b, 0xe5484d, 0x3fb06b, 0xe5484d, 0x3fb06b
	.long	0x3fb06b, 0xe5484d, 0x3fb06b, 0xe5484d, 0x3fb06b, 0xe5484d, 0x3fb06b, 0xe5484d
	.endr
