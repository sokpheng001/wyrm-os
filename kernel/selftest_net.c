/*
 * Project: Wyrm OS
 * Date: 2026-12-31
 * Authors: kwan, oda, sokpheng001
 *
 * Network card self-test (make KERNEL_TEST=net), for a board whose first card sits on
 * QEMU's user network: the guest is 10.0.2.15 and the gateway 10.0.2.2. It sends one
 * ARP request (RFC 826) for the gateway, built by hand, and waits for the gateway's
 * reply: a frame went out through the card and one came back in. Frames of a wrong
 * size must be refused.
 */

#include "lib/kprintf.h"
#include "lib/string.h"
#include "net.h"
#include "selftest.h"
#include "time.h"

#if defined(KERNEL_TEST_NET)
#define ETH_TYPE_ARP  0x0806u
#define ARP_HW_ETH    1u
#define ARP_PROTO_IP4 0x0800u
#define ARP_REQUEST   1u
#define ARP_REPLY     2u
#define ARP_FRAME     42u /* Ethernet header (14) and an IPv4 ARP packet (28) */
#define WAIT_MS	      3000u

static const u8 guest_ip[4] = {10, 0, 2, 15};
static const u8 gateway_ip[4] = {10, 0, 2, 2};

/* Whether the n bytes at a and b are the same. */
static bool same(const u8 *a, const u8 *b, u32 n)
{
	for (u32 i = 0; i < n; i++)
		if (a[i] != b[i])
			return false;
	return true;
}

static void put16(u8 *p, u32 v)
{
	p[0] = (u8)(v >> 8);
	p[1] = (u8)v;
}

static u32 get16(const u8 *p)
{
	return (u32)p[0] << 8 | p[1];
}

/* The ARP request for the gateway from card c, into f (ARP_FRAME bytes). */
static void arp_request(const struct net_card *c, u8 *f)
{
	memset(f, 0xff, NET_MAC_SIZE); /* to everyone */
	memcpy(f + 6, c->mac, NET_MAC_SIZE);
	put16(f + 12, ETH_TYPE_ARP);
	put16(f + 14, ARP_HW_ETH);
	put16(f + 16, ARP_PROTO_IP4);
	f[18] = NET_MAC_SIZE;
	f[19] = 4;
	put16(f + 20, ARP_REQUEST);
	memcpy(f + 22, c->mac, NET_MAC_SIZE);
	memcpy(f + 28, guest_ip, 4);
	memset(f + 32, 0, NET_MAC_SIZE); /* the address asked for */
	memcpy(f + 38, gateway_ip, 4);
}

/* Whether f (n bytes) is the gateway's ARP reply to card c. */
static bool arp_reply(const struct net_card *c, const u8 *f, u32 n)
{
	return n >= ARP_FRAME && same(f, c->mac, NET_MAC_SIZE) && get16(f + 12) == ETH_TYPE_ARP &&
	       get16(f + 20) == ARP_REPLY && same(f + 28, gateway_ip, 4) &&
	       same(f + 32, c->mac, NET_MAC_SIZE) && same(f + 38, guest_ip, 4);
}

void selftest_net(void)
{
	const struct net_card *c = net_get(0);
	static u8 frame[NET_FRAME_MAX + 1];

	if (!c) {
		kprintf("Self-test: net FAILED, no network card\n");
		return;
	}
	/* Wrong sizes are refused before anything reaches the card. */
	bool refused = !c->send(c->ctx, frame, NET_FRAME_MIN - 1) &&
		       !c->send(c->ctx, frame, NET_FRAME_MAX + 1) && !c->send(c->ctx, NULL, 60);

	arp_request(c, frame);
	if (!c->send(c->ctx, frame, ARP_FRAME)) {
		kprintf("Self-test: net FAILED, the card did not send the ARP request\n");
		return;
	}

	u32 others = 0;
	u64 start = time_uptime_ms();

	while (time_uptime_ms() - start < WAIT_MS) {
		u32 n = c->recv(c->ctx, frame, sizeof(frame));

		if (n == 0)
			continue;
		if (arp_reply(c, frame, n)) {
			kprintf("Self-test: net ARP reply from 10.0.2.2 at "
				"%02x:%02x:%02x:%02x:%02x:%02x (%u other frame%s), wrong sizes "
				"%s\n",
				frame[22], frame[23], frame[24], frame[25], frame[26], frame[27],
				others, others == 1 ? "" : "s", refused ? "refused" : "SENT");
			return;
		}
		others++;
	}
	kprintf("Self-test: net FAILED, no ARP reply within %u ms (%u other frames)\n", WAIT_MS,
		others);
}
#endif
