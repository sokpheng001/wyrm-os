/*
 * Project: Wyrm OS
 * Date: 2026-12-23
 * Authors: kwan, oda, sokpheng001
 *
 * System calls for C user programs (user/README.md), numbers and errors from
 * include/syscall.h. Each is one instruction: svc #0 (number in x8, arguments in x0..x5)
 * on AArch64, syscall (number in RAX, arguments in RDI, RSI, RDX, R10, R8, R9; RCX and
 * R11 lost) on x86_64. A negative result is an error.
 */

#ifndef WYRM_USER_RT_H
#define WYRM_USER_RT_H

#include "syscall.h"

typedef unsigned long wyrm_word;

static inline long wyrm_syscall3(long n, wyrm_word a, wyrm_word b, wyrm_word c)
{
#if defined(__aarch64__)
	register long x8 __asm__("x8") = n;
	register wyrm_word x0 __asm__("x0") = a;
	register wyrm_word x1 __asm__("x1") = b;
	register wyrm_word x2 __asm__("x2") = c;

	__asm__ volatile("svc #0" : "+r"(x0) : "r"(x8), "r"(x1), "r"(x2) : "memory");
	return (long)x0;
#elif defined(__x86_64__)
	long r;

	__asm__ volatile("syscall"
			 : "=a"(r)
			 : "a"(n), "D"(a), "S"(b), "d"(c)
			 : "rcx", "r11", "memory");
	return r;
#else
#error "no system call instruction for this architecture"
#endif
}

static inline long wyrm_syscall4(long n, wyrm_word a, wyrm_word b, wyrm_word c, wyrm_word d)
{
#if defined(__aarch64__)
	register long x8 __asm__("x8") = n;
	register wyrm_word x0 __asm__("x0") = a;
	register wyrm_word x1 __asm__("x1") = b;
	register wyrm_word x2 __asm__("x2") = c;
	register wyrm_word x3 __asm__("x3") = d;

	__asm__ volatile("svc #0" : "+r"(x0) : "r"(x8), "r"(x1), "r"(x2), "r"(x3) : "memory");
	return (long)x0;
#elif defined(__x86_64__)
	long r;
	register wyrm_word r10 __asm__("r10") = d;

	__asm__ volatile("syscall"
			 : "=a"(r)
			 : "a"(n), "D"(a), "S"(b), "d"(c), "r"(r10)
			 : "rcx", "r11", "memory");
	return r;
#else
#error "no system call instruction for this architecture"
#endif
}

/* Print len bytes of buf on the console (needs the console permission). */
static inline long wyrm_write(const void *buf, wyrm_word len)
{
	return wyrm_syscall3(SYS_WRITE, (wyrm_word)buf, len, 0);
}

static inline long wyrm_getpid(void)
{
	return wyrm_syscall3(SYS_GETPID, 0, 0, 0);
}

/* Where the input or output area lies (which: SYS_AREA_INPUT or SYS_AREA_OUTPUT), and its
 * length into *len; NULL and 0 if the program has none. */
static inline void *wyrm_area(long which, wyrm_word *len)
{
	*len = (wyrm_word)wyrm_syscall3(SYS_AREA, (wyrm_word)which, SYS_AREA_LEN, 0);
	return *len ? (void *)wyrm_syscall3(SYS_AREA, (wyrm_word)which, SYS_AREA_ADDR, 0) : 0;
}

/* The network (needs the network permission): an IPv4 address a.b.c.d is the number
 * a << 24 | b << 16 | c << 8 | d. */
#define WYRM_IPV4(a, b, c, d)                                                                      \
	((wyrm_word)(a) << 24 | (wyrm_word)(b) << 16 | (wyrm_word)(c) << 8 | (wyrm_word)(d))

/* The address of a host name (len bytes). */
static inline long wyrm_net_lookup(const char *name, wyrm_word len)
{
	return wyrm_syscall3(SYS_NET_LOOKUP, (wyrm_word)name, len, 0);
}

/* Open a TCP connection to address and port: its handle. */
static inline long wyrm_tcp_connect(wyrm_word address, wyrm_word port)
{
	return wyrm_syscall3(SYS_TCP_CONNECT, address, port, 0);
}

/* Send up to SYS_NET_CHUNK bytes: the count sent, once acknowledged. */
static inline long wyrm_tcp_send(long handle, const void *buf, wyrm_word len)
{
	return wyrm_syscall3(SYS_TCP_SEND, (wyrm_word)handle, (wyrm_word)buf, len);
}

/* Read up to max received bytes, waiting at most wait_ms: the count, 0 at the end. */
static inline long wyrm_tcp_recv(long handle, void *buf, wyrm_word max, wyrm_word wait_ms)
{
	return wyrm_syscall4(SYS_TCP_RECV, (wyrm_word)handle, (wyrm_word)buf, max, wait_ms);
}

static inline long wyrm_tcp_close(long handle)
{
	return wyrm_syscall3(SYS_TCP_CLOSE, (wyrm_word)handle, 0, 0);
}

/* The program's argument comes in, its exit code goes out. */
long main(long arg);

#endif
