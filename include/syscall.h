/*
 * Project: Wyrm OS
 * Date: 2026-11-26
 * Authors: kwan, oda, sokpheng001
 *
 * System call numbers and error codes, shared by the kernel and user programs (safe
 * to include from assembly). AArch64 convention: number in x8, arguments in x0-x5,
 * `svc #0`, result in x0 (negative = error).
 */

#ifndef WYRM_SYSCALL_H
#define WYRM_SYSCALL_H

/*
 * write(buf, len): print len bytes of the caller's memory on the console; returns len.
 * Needs PERM_CONSOLE.
 */
#define SYS_WRITE     0
/* exit(code): end the calling program. Does not return. */
#define SYS_EXIT      1
/* yield(): let other threads run. Returns 0. */
#define SYS_YIELD     2
/* perm_get(): the caller's permission set (perm.h). */
#define SYS_PERM_GET  3
/* perm_drop(set): give up the permissions in set for good; returns what is left. */
#define SYS_PERM_DROP 4
/*
 * send(pid, w0, w1): send a two-word message to program pid and wait until it is
 * received; returns 0 (ipc.h).
 */
#define SYS_SEND      5
/* recv(): wait for a message; returns the sender's pid in x0 and the words in x1-x2. */
#define SYS_RECV      6
/* getpid(): the caller's own id (above 0, never reused). */
#define SYS_GETPID    7

/*
 * The kernel's key store (keys.h): keys stay in the kernel; a program holds handles.
 * key_new(): a new 256-bit key for the caller; returns its handle (above 0), or
 * -EAGAIN while the random generator is not strong, -ENOSPC when the caller holds
 * SYS_KEY_PER_PROGRAM keys or the store is full. Keys are wiped when the program ends.
 */
#define SYS_KEY_NEW	8
/*
 * key_seal(handle, buf, len): seal (ChaCha20-Poly1305) the len bytes at buf +
 * SYS_KEY_DATA_OFFSET in place: buf then holds the nonce, the ciphertext and the tag,
 * len + SYS_KEY_OVERHEAD bytes. buf must be writable memory of the caller (its stack).
 * Returns 0, or -EBADF (not the caller's key), -E2BIG (len over SYS_KEY_MAX_DATA).
 */
#define SYS_KEY_SEAL	9
/*
 * key_open(handle, buf, len): open the sealed message of len bytes at buf in place;
 * returns the data's length (len - SYS_KEY_OVERHEAD), the data at buf +
 * SYS_KEY_DATA_OFFSET. A damaged or changed message: -EBADMSG, buf unchanged.
 */
#define SYS_KEY_OPEN	10
/* key_destroy(handle): wipe and free one of the caller's keys; returns 0 or -EBADF. */
#define SYS_KEY_DESTROY 11

/*
 * open(name, len): open the file name (len bytes, an 8.3 name such as "HELLO.TXT", no
 * NUL) on the boot volume for reading. Returns a file descriptor (0 or more), or
 * -ENOENT (no such file or a bad name), -EISDIR, -EMFILE (SYS_FILES_PER_PROGRAM open),
 * -ENAMETOOLONG, -EFAULT. Needs PERM_FILES.
 */
#define SYS_OPEN  12
/*
 * read(fd, buf, len): read up to len bytes of open file fd into buf (writable memory of
 * the caller: its stack) and move on past them; returns the number read, 0 at the end.
 * Needs PERM_FILES (held now, not only when the file was opened).
 */
#define SYS_READ  13
/* close(fd): close open file fd; returns 0 or -EBADF. Needs no permission. */
#define SYS_CLOSE 14

/*
 * list(index, buf, len): the name of the index-th entry (0 first) of the boot volume's
 * root directory, such as "HELLO.TXT", or "DOCS/" for a directory, into buf (writable
 * memory of the caller: its stack), without a NUL. Returns the name's length, 0 past
 * the last entry, or -E2BIG (len too small: SYS_LIST_MAX always fits), -EFAULT, -EIO.
 * Needs PERM_FILES.
 */
#define SYS_LIST     15
#define SYS_LIST_MAX 13 /* a directory's name and its '/' */

/*
 * Windows on the desktop (needs PERM_WINDOWS, held at each call). win_open(width,
 * height, title, title length) opens a window whose content is width x height pixels
 * (SYS_WIN_MIN_W..SYS_WIN_MAX_W by SYS_WIN_MIN_H..SYS_WIN_MAX_H), white at first, on top
 * of the others, and returns a handle; -EINVAL (size), -E2BIG (title over
 * SYS_WIN_TITLE_MAX), -EFAULT, -EMFILE (SYS_WINDOWS_PER_PROGRAM open), -ENODEV (the
 * desktop is not on), -ENOMEM. The window is the caller's alone and closes when it ends.
 */
#define SYS_WIN_OPEN	 16
/* win_fill(handle, x, y, w, h, colour 0x00RRGGBB): fill a rectangle of the content, cut
 * to it. -EBADF (not the caller's window), -EINVAL (a coordinate beyond SYS_WIN_COORD_MAX). */
#define SYS_WIN_FILL	 17
/* win_text(handle, x, y, text, length, colour | scale << 24): draw text in the kernel's
 * font at an integer scale (1..16), cut to the content. -EBADF, -EINVAL, -E2BIG (over
 * SYS_WIN_TEXT_MAX), -EFAULT. */
#define SYS_WIN_TEXT	 18
/* win_close(handle). -EBADF. */
#define SYS_WIN_CLOSE	 19
/* win_put(handle, x, y, w, h, pixels): copy a w x h picture (1..SYS_WIN_MAX_W by
 * 1..SYS_WIN_MAX_H, row by row, 0x00RRGGBB, the top byte ignored) from the caller's own
 * memory into the content with its top left at x, y, cut to the content. -EBADF,
 * -EINVAL, -EFAULT (the picture is not all in the caller's memory), -ENOMEM. */
#define SYS_WIN_PUT	 20
/* win_event(handle): the oldest input event for the window, removed, or 0 if there is
 * none (it never waits). An event is (type << 32) | data: SYS_EV_KEY (data: the
 * character typed while the window had the focus), SYS_EV_CLICK (a left press in the
 * content: data x << 16 | y, in content pixels) or SYS_EV_CLOSE (its close button was
 * clicked; the program decides whether to close). Up to SYS_WIN_EVENTS wait; more are
 * dropped. -EBADF. */
#define SYS_WIN_EVENT	 21
/*
 * area(which, field): where the caller's input or output area lies (which:
 * SYS_AREA_INPUT or SYS_AREA_OUTPUT) - its address or its length in bytes (field:
 * SYS_AREA_ADDR or SYS_AREA_LEN); 0 for both if the program was started without one.
 * The kernel fills the input area (read-only, never executed) before the program
 * starts and hands the output area (zeroed, writable) back to whoever started it when
 * the program ends. No permission: they are the program's own memory. -EINVAL.
 */
#define SYS_AREA	 22
/*
 * The network, all with the network permission (PERM_NETWORK); nothing listens: a
 * program can only connect out. Addresses are IPv4 as one number, a.b.c.d being
 * a << 24 | b << 16 | c << 8 | d.
 *
 * net_lookup(name, len): the IPv4 address of a host name (len bytes, at most
 * SYS_NET_NAME_MAX) from the DNS server the network gave. -EINVAL (not a host name),
 * -ENOENT (no such name, or it has no IPv4 address), -ENETUNREACH (no address or DNS
 * server, or it cannot be reached), -ETIMEDOUT, -EIO (the server failed), -EFAULT.
 */
#define SYS_NET_LOOKUP	 23
/* tcp_connect(address, port): open a TCP connection (one at a time in the whole
 * system); returns its handle. -EINVAL (port 0 or above 65535), -EBUSY (a connection
 * is open), -ENETUNREACH, -ECONNREFUSED, -ETIMEDOUT. It is reset when the program ends. */
#define SYS_TCP_CONNECT	 24
/* tcp_send(handle, buf, len): send up to SYS_NET_CHUNK bytes and wait until they are
 * acknowledged; returns the count sent. -EBADF (not the caller's connection),
 * -ECONNRESET, -ETIMEDOUT (the connection is then reset), -EPIPE (not open), -EFAULT. */
#define SYS_TCP_SEND	 25
/* tcp_recv(handle, buf, max, wait_ms): read up to max (at most SYS_NET_CHUNK) received
 * bytes, waiting at most wait_ms (at most SYS_NET_WAIT_MAX) for the first; returns the
 * count, 0 once the peer has closed and everything is read. -ETIMEDOUT (nothing came;
 * the connection stays), -EBADF, -ECONNRESET, -EFAULT. */
#define SYS_TCP_RECV	 26
/* tcp_close(handle): close the connection (FIN both ways, or reset if the peer does not
 * answer in time) and free its handle. -EBADF. No permission: it is the caller's own. */
#define SYS_TCP_CLOSE	 27
#define SYS_NET_NAME_MAX 253
#define SYS_NET_CHUNK	 4096
#define SYS_NET_WAIT_MAX 30000

#define SYS_AREA_INPUT	0
#define SYS_AREA_OUTPUT 1
#define SYS_AREA_ADDR	0
#define SYS_AREA_LEN	1
#define SYS_EV_KEY	1
#define SYS_EV_CLICK	2
#define SYS_EV_CLOSE	3
#define SYS_WIN_EVENTS	32

#define SYS_WINDOWS_PER_PROGRAM 4
#define SYS_WIN_MIN_W		128
#define SYS_WIN_MIN_H		32
#define SYS_WIN_MAX_W		1024
#define SYS_WIN_MAX_H		768
#define SYS_WIN_TITLE_MAX	40
#define SYS_WIN_TEXT_MAX	256
#define SYS_WIN_COORD_MAX	32767

#define SYS_FILES_PER_PROGRAM 8	 /* open files one program may hold at once */
#define SYS_NAME_MAX	      12 /* longest file name: "NAMEXXXX.EXT" */

#define SYS_KEY_DATA_OFFSET 12	 /* the nonce comes first */
#define SYS_KEY_OVERHEAD    28	 /* nonce and tag */
#define SYS_KEY_MAX_DATA    1024 /* most bytes one call seals */
#define SYS_KEY_PER_PROGRAM 8	 /* keys one program may hold at once */

/* Errors, returned negated. */
#define SYS_EPERM	 1   /* the caller does not hold the permission */
#define SYS_ENOENT	 2   /* no such file */
#define SYS_ESRCH	 3   /* no such program, or it ended */
#define SYS_EIO		 5   /* the disk failed, or the file is damaged */
#define SYS_E2BIG	 7   /* data too long */
#define SYS_EBADF	 9   /* no such key handle or open file, or not the caller's */
#define SYS_EAGAIN	 11  /* not possible yet (no strong random numbers) */
#define SYS_ENOMEM	 12  /* the kernel is out of memory */
#define SYS_EFAULT	 14  /* a pointer outside the caller's own memory */
#define SYS_EISDIR	 21  /* a directory where a file is needed */
#define SYS_EMFILE	 24  /* the caller has too many open files */
#define SYS_ENODEV	 19  /* no such device: the desktop is not on */
#define SYS_EINVAL	 22  /* an argument out of range */
#define SYS_ENOSPC	 28  /* no room for another key */
#define SYS_EDEADLK	 35  /* a message to itself: it could never be received */
#define SYS_ENAMETOOLONG 36  /* a file name longer than SYS_NAME_MAX */
#define SYS_ENOSYS	 38  /* no such system call */
#define SYS_EBADMSG	 74  /* a sealed message that is damaged or changed */
#define SYS_EBUSY	 16  /* in use: the network connection is taken */
#define SYS_EPIPE	 32  /* the connection is not open */
#define SYS_ENETUNREACH	 101 /* no network address, or no way to the other end */
#define SYS_ECONNRESET	 104 /* the other end reset the connection */
#define SYS_ETIMEDOUT	 110 /* no answer in time */
#define SYS_ECONNREFUSED 111 /* nothing listens at that port */

#endif /* WYRM_SYSCALL_H */
