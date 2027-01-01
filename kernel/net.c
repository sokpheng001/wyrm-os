/*
 * Project: Wyrm OS
 * Date: 2026-12-31
 * Authors: kwan, oda, sokpheng001
 *
 * The registered network cards, the stack started on the first one, and the network
 * system calls for programs (include/net.h).
 */

#include "net.h"
#include "arch.h"
#include "lib/kprintf.h"
#include "lib/netstack.h"
#include "lib/string.h"
#include "random.h"
#include "syscall.h"
#include "thread.h"
#include "time.h"

static const struct net_card *cards[NET_MAX_CARDS];
static int ncards;

bool net_register(const struct net_card *card)
{
	if (!card || !card->send || !card->recv || ncards == NET_MAX_CARDS)
		return false;
	cards[ncards++] = card;
	return true;
}

int net_count(void)
{
	return ncards;
}

const struct net_card *net_get(int i)
{
	return i >= 0 && i < ncards ? cards[i] : NULL;
}

static struct netstack stack;
static bool started;

void net_start(void)
{
	const struct net_card *c = net_get(0);
	u32 xid;

	if (!c || started)
		return;
	started = true;
	netstack_init(&stack, c, time_uptime_ms);
	random_bytes(&xid, sizeof(xid));
	enum netstack_dhcp r = netstack_dhcp(&stack, xid, NET_DHCP_WAIT_MS);

	if (r != NETSTACK_DHCP_OK) {
		kprintf("Net:    no address on %s (DHCP: %s)\n", c->name, netstack_dhcp_text(r));
		return;
	}
	const u8 *a = stack.ip, *m = stack.mask, *g = stack.gateway, *d = stack.dns,
		 *v = stack.dhcp_server;
	u32 bits = 0;

	for (u32 i = 0; i < 4; i++)
		for (u32 b = 0; b < 8; b++)
			bits += (m[i] >> b) & 1u;
	kprintf("Net:    address %u.%u.%u.%u/%u from DHCP server %u.%u.%u.%u, lease %u s\n", a[0],
		a[1], a[2], a[3], bits, v[0], v[1], v[2], v[3], stack.lease_s);
	kprintf("Net:    gateway %u.%u.%u.%u, DNS %u.%u.%u.%u\n", g[0], g[1], g[2], g[3], d[0],
		d[1], d[2], d[3]);
}

struct netstack *net_stack(void)
{
	return started ? &stack : NULL;
}

/* The network system calls' waits. */
#define NET_SYS_CONNECT_MS 5000u
#define NET_SYS_SEND_MS	   10000u
#define NET_SYS_CLOSE_MS   3000u
#define NET_SYS_LOOKUP_MS  3000u
#define NET_SYS_HANDLE	   1u /* the one connection's handle */

static bool busy;     /* a call is using the stack */
static u32 tcp_owner; /* the program whose connection it is, 0 if none */

/* Take the stack for one call, waiting (yielding to others) while another has it. */
static struct netstack *net_take(void)
{
	if (!started)
		return NULL;
	for (;;) {
		unsigned long flags = arch_irq_save();
		bool got = !busy;

		busy = true;
		arch_irq_restore(flags);
		if (got)
			return &stack;
		thread_yield();
	}
}

static void net_give(void)
{
	busy = false;
}

/* A random number from lo to lo + span - 1. */
static u16 net_random(u16 lo, u32 span)
{
	u16 r;

	random_bytes(&r, sizeof(r));
	return (u16)(lo + r % span);
}

long net_sys_lookup(const char *name)
{
	struct netstack *s = net_take();
	u8 ip[4];

	if (!s)
		return -SYS_ENETUNREACH;
	u16 id = net_random(0, 65536u);
	/* A random port above the well-known and registered ones (RFC 6056). */
	enum netstack_lookup r =
	    netstack_lookup(s, name, id, net_random(49152u, 16384u), NET_SYS_LOOKUP_MS, ip);

	net_give();
	switch (r) {
	case NETSTACK_LOOKUP_OK:
		return (long)((u32)ip[0] << 24 | (u32)ip[1] << 16 | (u32)ip[2] << 8 | ip[3]);
	case NETSTACK_LOOKUP_BAD_NAME:
		return -SYS_EINVAL;
	case NETSTACK_LOOKUP_NO_NAME:
	case NETSTACK_LOOKUP_NO_IPV4:
		return -SYS_ENOENT;
	case NETSTACK_LOOKUP_NO_ANSWER:
		return -SYS_ETIMEDOUT;
	case NETSTACK_LOOKUP_FAILED:
		return -SYS_EIO;
	default:
		return -SYS_ENETUNREACH;
	}
}

static long tcp_error(enum netstack_tcp_result r)
{
	switch (r) {
	case NETSTACK_TCP_OK:
		return 0;
	case NETSTACK_TCP_BAD_PORT:
		return -SYS_EINVAL;
	case NETSTACK_TCP_BUSY:
		return -SYS_EBUSY;
	case NETSTACK_TCP_REFUSED:
		return -SYS_ECONNREFUSED;
	case NETSTACK_TCP_TIMEOUT:
		return -SYS_ETIMEDOUT;
	case NETSTACK_TCP_RESET:
		return -SYS_ECONNRESET;
	case NETSTACK_TCP_NOT_OPEN:
		return -SYS_EPIPE;
	default:
		return -SYS_ENETUNREACH;
	}
}

long net_sys_connect(u32 pid, u64 ip, u64 port)
{
	if (ip > 0xffffffffu || port == 0 || port > 0xffffu)
		return -SYS_EINVAL;
	struct netstack *s = net_take();

	if (!s)
		return -SYS_ENETUNREACH;
	if (tcp_owner) {
		net_give();
		return -SYS_EBUSY;
	}
	u8 a[4] = {(u8)(ip >> 24), (u8)(ip >> 16), (u8)(ip >> 8), (u8)ip};
	u32 iss;

	random_bytes(&iss, sizeof(iss)); /* RFC 6528: not guessable */
	enum netstack_tcp_result r = netstack_tcp_connect(
	    s, a, (u16)port, net_random(49152u, 16384u), iss, NET_SYS_CONNECT_MS);

	if (r == NETSTACK_TCP_OK)
		tcp_owner = pid;
	net_give();
	return r == NETSTACK_TCP_OK ? (long)NET_SYS_HANDLE : tcp_error(r);
}

/* The stack, taken, if handle is pid's connection. */
static struct netstack *net_take_conn(u32 pid, u64 handle)
{
	struct netstack *s = net_take();

	if (s && (handle != NET_SYS_HANDLE || tcp_owner == 0 || tcp_owner != pid)) {
		net_give();
		return NULL;
	}
	return s;
}

long net_sys_send(u32 pid, u64 handle, const void *buf, u32 len)
{
	struct netstack *s = net_take_conn(pid, handle);

	if (!s)
		return -SYS_EBADF;
	enum netstack_tcp_result r = netstack_tcp_send(s, buf, len, NET_SYS_SEND_MS);

	net_give();
	return r == NETSTACK_TCP_OK ? (long)len : tcp_error(r);
}

long net_sys_recv(u32 pid, u64 handle, void *buf, u32 max, u32 wait_ms)
{
	struct netstack *s = net_take_conn(pid, handle);
	u32 got = 0;

	if (!s)
		return -SYS_EBADF;
	enum netstack_tcp_result r = netstack_tcp_recv(s, buf, max, wait_ms, &got);

	net_give();
	if (r == NETSTACK_TCP_NOT_OPEN)
		return 0; /* the peer has closed: the end of the data */
	return r == NETSTACK_TCP_OK ? (long)got : tcp_error(r);
}

long net_sys_close(u32 pid, u64 handle)
{
	struct netstack *s = net_take_conn(pid, handle);

	if (!s)
		return -SYS_EBADF;
	if (netstack_tcp_close(s, NET_SYS_CLOSE_MS) != NETSTACK_TCP_OK)
		netstack_tcp_abort(s);
	tcp_owner = 0;
	net_give();
	return 0;
}

void net_release(u32 pid)
{
	if (!started || tcp_owner == 0 || tcp_owner != pid)
		return;
	struct netstack *s = net_take();

	if (tcp_owner == pid) {
		netstack_tcp_abort(s);
		tcp_owner = 0;
	}
	net_give();
}

bool net_info(struct net_info *out)
{
	struct netstack *s = net_take();

	if (!s)
		return false;
	out->card = s->card->name;
	memcpy(out->mac, s->card->mac, NET_MAC_SIZE);
	out->has_address = s->has_address;
	out->has_dns = s->has_dns;
	memcpy(out->ip, s->ip, 4);
	memcpy(out->mask, s->mask, 4);
	memcpy(out->gateway, s->gateway, 4);
	memcpy(out->dns, s->dns, 4);
	out->lease_s = s->lease_s;
	out->received = s->stats.received;
	out->dropped = s->stats.dropped;
	net_give();
	return true;
}

const char *net_ping(const u8 ip[4], u16 seq, u32 wait_ms, u32 *rtt_ms)
{
	struct netstack *s = net_take();

	if (!s)
		return "no network card";
	enum netstack_ping r = netstack_ping(s, ip, seq, wait_ms, rtt_ms);

	net_give();
	return r == NETSTACK_PING_OK ? NULL : netstack_ping_text(r);
}
