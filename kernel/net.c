/*
 * Project: Wyrm OS
 * Date: 2026-12-31
 * Authors: kwan, oda, sokpheng001
 *
 * The registered network cards (include/net.h).
 */

#include "net.h"
#include "lib/kprintf.h"
#include "lib/netstack.h"
#include "random.h"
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
