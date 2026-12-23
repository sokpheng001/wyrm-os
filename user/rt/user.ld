/*
 * Project: Wyrm OS
 * Date: 2026-12-23
 * Authors: kwan, oda, sokpheng001
 *
 * Linker script for C user programs (user/README.md): a flat binary that starts with
 * _start at its first byte, code and constants only. A program's pages are mapped read
 * and execute, so writable data (or a table of addresses the loader would have to fix)
 * cannot work: the link fails if any is left.
 */

ENTRY(_start)

SECTIONS
{
	. = 0;
	.text : {
		*(.text.start)
		*(.text .text.*)
		*(.rodata .rodata.*)
	}
	.data : {
		*(.data .data.* .bss .bss.* COMMON)
		*(.got .got.* .data.rel.ro .data.rel.ro.*)
	}
	/DISCARD/ : {
		*(.comment) *(.note .note.*) *(.eh_frame .eh_frame_hdr) *(.interp)
		*(.dynsym .dynstr .dynamic .hash .gnu.hash .rela.* .rel.*)
	}
}

ASSERT(SIZEOF(.data) == 0, "a user program cannot have writable data: its pages are read-only")
