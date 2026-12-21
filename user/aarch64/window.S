/*
 * Project: Wyrm OS
 * Date: 2026-12-21
 * Authors: kwan, oda, sokpheng001
 *
 * WINDOW.BIN: opens a window on the desktop, draws a coloured bar, a line of text and a
 * small picture in it, checks that a handle it was not given and a picture outside its
 * memory are refused, and says so. With an argument N above 0 it then waits (N yields)
 * so the window can be seen; it never closes the window itself, so the kernel must close
 * it when the program ends. Exits with 0, with the error number if the window cannot be
 * opened, or with 99 if a wrong handle or picture worked.
 */

#include "syscall.h"

	.text
	.balign 4
	.global _start
_start:
	mov	x19, x0			/* N */
	mov	x0, #360		/* content width */
	mov	x1, #140		/* and height */
	adr	x2, title
	mov	x3, #title_len
	mov	x8, #SYS_WIN_OPEN
	svc	#0
	cmp	x0, #0
	b.lt	failed
	mov	x20, x0			/* the window's handle */

	mov	x0, x20			/* a bar across the top in the accent blue */
	mov	x1, #0
	mov	x2, #0
	mov	x3, #360
	mov	x4, #8
	movz	x5, #0x5fa0
	movk	x5, #0x2f, lsl #16
	mov	x8, #SYS_WIN_FILL
	svc	#0

	mov	x0, x20			/* the text at 16,30, scale 2, near black */
	mov	x1, #16
	mov	x2, #30
	adr	x3, text
	mov	x4, #text_len
	movz	x5, #0x1c24
	movk	x5, #0x021c, lsl #16
	mov	x8, #SYS_WIN_TEXT
	svc	#0

	add	x0, x20, #7		/* a handle it was never given */
	mov	x1, #0
	mov	x2, #0
	mov	x3, #10
	mov	x4, #10
	mov	x5, #0
	mov	x8, #SYS_WIN_FILL
	svc	#0
	cmn	x0, #SYS_EBADF
	b.ne	wrong

	mov	x0, x20			/* an 8x8 picture from its own memory at 300,30 */
	mov	x1, #300
	mov	x2, #30
	mov	x3, #8
	mov	x4, #8
	adr	x5, picture
	mov	x8, #SYS_WIN_PUT
	svc	#0

	mov	x0, x20			/* a picture outside its memory is refused */
	mov	x1, #0
	mov	x2, #0
	mov	x3, #8
	mov	x4, #8
	mov	x5, #16
	mov	x8, #SYS_WIN_PUT
	svc	#0
	cmn	x0, #SYS_EFAULT
	b.ne	wrong

	mov	x0, x20			/* one starting 16 bytes before its stack's end too */
	mov	x1, #0
	mov	x2, #0
	mov	x3, #8
	mov	x4, #8
	mov	x5, sp
	add	x5, x5, #4095
	and	x5, x5, #~4095
	sub	x5, x5, #16
	mov	x8, #SYS_WIN_PUT
	svc	#0
	cmn	x0, #SYS_EFAULT
	b.ne	wrong

	adr	x0, open_msg
	mov	x1, #open_len
	mov	x8, #SYS_WRITE
	svc	#0
	cbz	x19, done
	adr	x0, wait_msg
	mov	x1, #wait_len
	mov	x8, #SYS_WRITE
	svc	#0
1:	mov	x8, #SYS_YIELD
	svc	#0
	subs	x19, x19, #1
	b.ne	1b
done:
	mov	x0, #0
	b	leave
failed:
	neg	x0, x0
	b	leave
wrong:
	mov	x0, #99
leave:
	mov	x8, #SYS_EXIT
	svc	#0
2:	b	2b			/* exit does not return */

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

	.balign	4
picture:				/* 8x8, red and green like a chessboard */
	.rept	4
	.long	0xe5484d, 0x3fb06b, 0xe5484d, 0x3fb06b, 0xe5484d, 0x3fb06b, 0xe5484d, 0x3fb06b
	.long	0x3fb06b, 0xe5484d, 0x3fb06b, 0xe5484d, 0x3fb06b, 0xe5484d, 0x3fb06b, 0xe5484d
	.endr
