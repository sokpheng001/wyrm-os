/*
 * Project: Wyrm OS
 * Date: 2026-12-31
 * Authors: kwan, oda, sokpheng001
 *
 * Network self-test (make KERNEL_TEST=net), for a board whose first card sits on QEMU's
 * user network: the guest is 10.0.2.15 and the gateway 10.0.2.2. Frames of a wrong size
 * must be refused by the card's driver. Then the IPv4 stack (lib/netstack.c) on that
 * card: without an address it pings nothing, a mask with a hole is refused, and with
 * QEMU's address it asks the gateway's Ethernet address with ARP and pings it (ICMP
 * echo), and finds no one at an unused address.
 */

#include "lib/kprintf.h"
#include "lib/netstack.h"
#include "net.h"
#include "selftest.h"
#include "time.h"

#if defined(KERNEL_TEST_NET)
#define PING_WAIT_MS   3000u
#define NOBODY_WAIT_MS 1500u

static const u8 guest_ip[4] = {10, 0, 2, 15};
static const u8 gateway_ip[4] = {10, 0, 2, 2};
static const u8 nobody_ip[4] = {10, 0, 2, 99};
static const u8 netmask[4] = {255, 255, 255, 0};
static const u8 bad_mask[4] = {255, 0, 255, 0};

static struct netstack stack;

void selftest_net(void)
{
	const struct net_card *c = net_get(0);
	static u8 frame[NET_FRAME_MAX + 1];
	u32 rtt = 0;

	if (!c) {
		kprintf("Self-test: net FAILED, no network card\n");
		return;
	}
	/* Wrong sizes are refused before anything reaches the card. */
	bool refused = !c->send(c->ctx, frame, NET_FRAME_MIN - 1) &&
		       !c->send(c->ctx, frame, NET_FRAME_MAX + 1) && !c->send(c->ctx, NULL, 60);

	netstack_init(&stack, c, time_uptime_ms);
	enum netstack_ping none = netstack_ping(&stack, gateway_ip, 1, PING_WAIT_MS, &rtt);
	bool hole = netstack_set_address(&stack, guest_ip, bad_mask, gateway_ip);

	if (!refused || none != NETSTACK_PING_NO_ADDRESS || hole ||
	    !netstack_set_address(&stack, guest_ip, netmask, gateway_ip)) {
		kprintf("Self-test: net FAILED, wrong sizes %s, ping without an address: %s, "
			"mask with a hole %s\n",
			refused ? "refused" : "SENT", netstack_ping_text(none),
			hole ? "TAKEN" : "refused");
		return;
	}
	kprintf("Self-test: net wrong sizes refused, no ping without an address, mask with a "
		"hole refused\n");

	enum netstack_ping r = netstack_ping(&stack, gateway_ip, 1, PING_WAIT_MS, &rtt);
	u8 mac[NET_MAC_SIZE] = {0};

	if (r != NETSTACK_PING_OK || !netstack_resolve(&stack, gateway_ip, mac, 0)) {
		kprintf("Self-test: net FAILED, ping 10.0.2.2: %s\n", netstack_ping_text(r));
		return;
	}
	kprintf("Self-test: net ping 10.0.2.2: reply in %u ms, gateway at "
		"%02x:%02x:%02x:%02x:%02x:%02x\n",
		rtt, mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);

	r = netstack_ping(&stack, nobody_ip, 2, NOBODY_WAIT_MS, &rtt);
	kprintf("Self-test: net ping 10.0.2.99: %s%s (%lu frames read, %lu dropped)\n",
		netstack_ping_text(r), r == NETSTACK_PING_NO_ARP ? "" : ", FAILED",
		(unsigned long)stack.stats.received, (unsigned long)stack.stats.dropped);
}
#endif
