/*
 * Project: Wyrm OS
 * Date: 2026-12-21
 * Authors: kwan, oda, sokpheng001
 *
 * WINDOW.BIN: opens a window on the desktop, draws a coloured bar, a line of text and a
 * small picture in it, checks that a handle it was not given and a picture outside its
 * memory are refused, and says so. With an argument N above 0 it then waits (N rounds)
 * and answers its window's input: it names the key typed (h or another), marks a click
 * at 200,100, and ends when its close button is clicked. It never closes the window
 * itself, so the kernel must close it when the program ends. Exits with 0, with the error number if the window cannot be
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
wait:	mov	x0, x20			/* its input: keys, clicks, the close button */
	mov	x8, #SYS_WIN_EVENT
	svc	#0
	cbz	x0, idle
	lsr	x1, x0, #32		/* the event's type */
	and	x2, x0, #0xffffffff	/* and its data */
	cmp	x1, #SYS_EV_KEY
	b.eq	on_key
	cmp	x1, #SYS_EV_CLICK
	b.eq	on_click
	cmp	x1, #SYS_EV_CLOSE
	b.eq	on_close
	b	next
idle:	mov	x8, #SYS_YIELD
	svc	#0
next:	subs	x19, x19, #1
	b.ne	wait
	b	done
on_key:					/* says whether the key was h */
	cmp	x2, #'h'
	adr	x0, key_h
	mov	x1, #key_h_len
	b.eq	say
	adr	x0, key_other
	mov	x1, #key_other_len
	b	say
on_click:				/* a click at 200,100 leaves a violet mark there */
	movz	x3, #100
	movk	x3, #200, lsl #16
	cmp	x2, x3
	adr	x0, click_other
	mov	x1, #click_other_len
	b.ne	say
	mov	x0, x20
	mov	x1, #200
	mov	x2, #100
	mov	x3, #6
	mov	x4, #6
	movz	x5, #0x5cd6
	movk	x5, #0x7b, lsl #16
	mov	x8, #SYS_WIN_FILL
	svc	#0
	adr	x0, click_ok
	mov	x1, #click_ok_len
say:	mov	x8, #SYS_WRITE
	svc	#0
	b	next
on_close:				/* the close button: say so and end */
	adr	x0, close_msg
	mov	x1, #close_len
	mov	x8, #SYS_WRITE
	svc	#0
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
