<!--
  Project: Wyrm OS
  Date: 2026-11-30
  Authors: kwan, oda, sokpheng001
-->

# `user/`

User programs that live on disk, not inside the kernel. Each `user/<arch>/<name>.S` is
assembled into a flat binary `build/<board>/user/<NAME>.BIN` (upper case, an 8.3 name) and
stored on the test disk next to the files in `tests/disk/`. The kernel loads a program with
`exec_file` (`include/exec.h`) into a new address space at `USER_BASE`.

A program must be position-independent, at most `USER_MAX_PAGES` pages, start at its first
byte with its argument in the first argument register, and reach the kernel only through the
system call instruction (numbers in `include/syscall.h`):

- `aarch64/`: `adr` for addresses, argument in `x0`, `svc #0` with the number in `x8`.
- `x86_64/`: RIP-relative addresses, argument in `rdi`, `syscall` with the number in `rax`
  (arguments in `rdi`, `rsi`, `rdx`, `r10`, `r8`, `r9`; `rcx` and `r11` are lost). Linked by
  `ld.lld` straight into a flat binary.

Programs can also be written in C: `user/c/<name>.c` is built for both architectures with
the start code `user/rt/start-<arch>.S` (it calls `long main(long arg)` and exits with its
result) and linked by `user/rt/user.ld` into the same kind of flat binary, `_start` first.
`user/rt/wyrm.h` has the system calls as inline functions. C programs may also use `lib/string.c`, `lib/ttf.c` and
`lib/fontout.c` (each keeps only the functions it calls). A C program is compiled
position-independent, with the kernel's warnings and hardening flags except the stack
canary, and may hold only code, constants and its stack: its pages are read-only, so the
link fails if it has writable data or a table of addresses the loader would have to fix.

A program can be started with an input and an output area (`user_spawn_io`,
`exec_file_io`): the kernel copies up to 4 MB of input into read-only pages that are never
executed, gives up to 1 MB of zeroed writable pages for output, and copies the output area
back to whoever started the program when it ends, even if it was killed. `SYS_AREA` tells
the program where they are and how long (`wyrm_area` in `user/rt/wyrm.h`); it needs no
permission, so a program with none at all can still take data in and hand results back.
Writing the input or past the output's last page kills the program.

Programs can keep data secret with the kernel's key store (`SYS_KEY_NEW`, `SYS_KEY_SEAL`,
`SYS_KEY_OPEN`, `SYS_KEY_DESTROY`): the key stays in the kernel and the program holds a handle.
Sealing works in place in a buffer on the program's stack: the data starts 12 bytes in (after
room for the nonce), and the sealed message is 28 bytes longer (nonce and tag). At most 1024
bytes per call and 8 keys per program; a program's keys are wiped when it ends.

Programs started with the files permission can read files on the boot volume: `SYS_OPEN`
(name and length, an 8.3 name such as `hello.txt`) returns a descriptor, `SYS_READ` fills a
buffer on the program's stack, `SYS_CLOSE` frees the descriptor. At most 8 files are open at
once. Every open and read needs the permission at that moment, so a program that drops it
can no longer read even the files it has open.
`SYS_LIST` (an index from 0) gives the names in the root directory one at a time, a
directory's name ending in `/`, and 0 after the last.

Programs started with the windows permission (the shell's `run -w`) can open windows on the
desktop: `SYS_WIN_OPEN` (content width and height, 128x32 up to 1024x768, and a title of at
most 40 characters) returns a handle; `SYS_WIN_FILL` fills a rectangle of the content and
`SYS_WIN_TEXT` draws text in the kernel's font (colour in the low 24 bits, scale 1 to 16 in the
next 8), and `SYS_WIN_PUT` copies a picture (width x height pixels, row by row) from the
program's own memory, all cut to the content; `SYS_WIN_CLOSE` closes it. A picture must lie
wholly in the program's memory, or the call is refused. `SYS_WIN_EVENT` returns the window's
oldest input event, or 0 if there is none: a key typed while the window has the focus, a
left click in its content (with its position) or a click on its close button (the program
decides whether to close). Keys typed into a program's window never reach the shell, and no
program gets another program's input. At most 4 windows per program,
each usable only through its owner's handle, and all closed when the program ends.

Programs started with the network permission can reach the network, outwards only:
nothing listens for them. `SYS_NET_LOOKUP` (a host name and its length) returns its IPv4
address as one number (`WYRM_IPV4(a, b, c, d)` in `user/rt/wyrm.h`), from the DNS server the
network gave. `SYS_TCP_CONNECT` (address, port) opens a TCP connection and returns its
handle; there is one connection at a time in the whole system, so a second gets `-EBUSY`.
`SYS_TCP_SEND` sends up to 4096 bytes and returns once they are acknowledged,
`SYS_TCP_RECV` reads up to 4096 received bytes, waiting at most the milliseconds given
(up to 30 seconds), and returns 0 once the other end has closed; `SYS_TCP_CLOSE` closes it.
Only the program that opened the connection can use it, and it is reset when that program
ends. Without the permission every call but closing is refused (`-EPERM`; on the desktop
the user is asked first).

Programs:

- `hello.S` (`HELLO.BIN`, both architectures): prints a greeting and exits with its argument
  plus one.
- `c/chello.c` (`CHELLO.BIN`, both architectures): the first C program; prints a greeting,
  its argument times six and a word chosen by a switch, and exits with its argument plus two.
- `c/fontrd.c` (`FONTRD.BIN`, both architectures): the font reader, run with no permissions:
  reads the TrueType or OpenType file in its input area and writes the outlines of the
  characters its argument names (first in the low 32 bits, count in the high 32) into its
  output area as `include/lib/fontout.h` describes, for the kernel to check.
- `c/pngrd.c` (`PNGRD.BIN`, both architectures): the photo reader, run with no permissions:
  with argument 0 answers the size of the PNG file in its input area and the work room a
  second run needs; with the screen's size (`PHOTO_ARG`) decodes the file, scales it to
  cover the screen and answers the pixels, as `include/lib/photo.h` describes.
- `c/iotest.c` (`IOTEST.BIN`, both architectures): checks the input and output areas for
  the user-mode self-test (copies the input XOR 0xa5 into the output; with other arguments
  writes where it must not, or looks for areas it was not given).
- `c/nettest.c` (`NETTEST.BIN`, both architectures): checks the network system calls for
  the network self-test: looks names up and echoes 2000 bytes through the boot run's TCP
  echo server with the network permission, is refused everything without it, and leaves a
  connection open for the kernel to reset.
- `window.S` (`WINDOW.BIN`, both architectures): opens a window, draws a bar, a line of
  text and an 8x8 picture in it, checks that a handle it was not given and pictures outside
  its memory are refused, and with an argument N waits
  N rounds answering its window's input (the key typed, a click at 200,100, its close
  button); it leaves the window for the kernel to close.
