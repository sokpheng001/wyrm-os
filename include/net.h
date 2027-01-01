/*
 * Project: Wyrm OS
 * Date: 2026-12-31
 * Authors: kwan, oda, sokpheng001
 *
 * Network cards (kernel/net.c): each driver registers its card with a way to send one
 * Ethernet frame and to take one received frame. The IPv4 stack above the first card
 * (lib/netstack.c) is started at boot by net_start.
 */

#ifndef WYRM_NET_H
#define WYRM_NET_H

#include "types.h"

#ifndef __ASSEMBLY__

#define NET_MAC_SIZE  6u    /* bytes in an Ethernet (MAC) address */
#define NET_FRAME_MIN 14u   /* an Ethernet header: two addresses and the type */
#define NET_FRAME_MAX 1514u /* the largest frame without its checksum (IEEE 802.3) */
#define NET_MAX_CARDS 4	    /* most cards registered at once */

struct net_card {
	const char *name; /* e.g. "virtio-net" */
	u8 mac[NET_MAC_SIZE];
	void *ctx; /* the driver's own state */
	/* Send one frame of len bytes (NET_FRAME_MIN to NET_FRAME_MAX, starting with its
	 * Ethernet header); false if the card did not take it. */
	bool (*send)(void *ctx, const void *frame, u32 len);
	/* Copy one received frame (at most max bytes) into buf: its length, or 0 if none
	 * is waiting. A longer frame is cut to max. */
	u32 (*recv)(void *ctx, void *buf, u32 max);
};

/* Add a card (the structure must stay valid); false if the table is full or the card
 * lacks a function. */
bool net_register(const struct net_card *card);

/* Number of cards registered, and card i (NULL if there is none). */
int net_count(void);
const struct net_card *net_get(int i);

/* How long net_start waits for a DHCP server at boot. */
#define NET_DHCP_WAIT_MS 4000u

struct netstack;

/* Start the IPv4 stack on the first card, if there is one, and ask a DHCP server for an
 * address (a random transaction number), reporting the result ("Net:    address ...").
 * Does nothing without a card. */
void net_start(void);

/* The stack net_start started, or NULL if there is no card. */
struct netstack *net_stack(void);

/*
 * The network for programs (the system calls of include/syscall.h, after the caller's
 * permission and memory are checked): kernel buffers only, results as there (a handle
 * or a count, or a negated SYS_E* error). pid is the calling program's; the one TCP
 * connection belongs to the program that opened it. The stack serves one call at a
 * time: another program's call waits (yielding) until it is free.
 */
long net_sys_lookup(const char *name);
long net_sys_connect(u32 pid, u64 ip, u64 port);
long net_sys_send(u32 pid, u64 handle, const void *buf, u32 len);
long net_sys_recv(u32 pid, u64 handle, void *buf, u32 max, u32 wait_ms);
long net_sys_close(u32 pid, u64 handle);

/* What the shell's ip command shows. */
struct net_info {
	const char *card; /* the card's name */
	u8 mac[NET_MAC_SIZE];
	bool has_address, has_dns;
	u8 ip[4], mask[4], gateway[4], dns[4]; /* gateway all zero: none */
	u32 lease_s;			       /* 0: set by hand, or no lease time */
	u64 received, dropped;		       /* frames read, and of those not for us */
};

/* The stack's state; false if there is no card. */
bool net_info(struct net_info *out);

/* Ping ip once (sequence seq, waiting at most wait_ms): NULL with the time into *rtt_ms,
 * or why not ("no reply", "no ARP answer", ...). Waits while a program uses the stack. */
const char *net_ping(const u8 ip[4], u16 seq, u32 wait_ms, u32 *rtt_ms);

/* A program ends: reset its connection, if it has one. */
void net_release(u32 pid);

#endif /* !__ASSEMBLY__ */

#endif /* WYRM_NET_H */
