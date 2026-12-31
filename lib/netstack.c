/*
 * Project: Wyrm OS
 * Date: 2026-12-31
 * Authors: kwan, oda, sokpheng001
 *
 * A small IPv4 stack over one card: ARP (RFC 826) with a short table, and ping (ICMP
 * echo, RFC 792). See include/lib/netstack.h for what it answers and what it refuses.
 * Polled: every wait reads the card itself, handling each frame as it comes.
 */

#include "lib/netstack.h"
#include "lib/string.h"

#define POLL_MAX_FRAMES 32u /* frames handled in one netstack_poll at most */
#define PING_DATA	32u /* bytes of data in each echo request */
#define PING_ID_BASE	0x5759u

static const u8 broadcast[INET_MAC_SIZE] = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff};

static u32 be32(const u8 a[4])
{
	return (u32)a[0] << 24 | (u32)a[1] << 16 | (u32)a[2] << 8 | a[3];
}

/* Whether an Ethernet address is a group (multicast or broadcast) address. */
static bool is_group(const u8 mac[6])
{
	return (mac[0] & 1u) != 0;
}

/* The data of echo request seq: a pattern the reply must bring back unchanged. */
static u8 ping_byte(u16 seq, u32 i)
{
	return (u8)(seq + i * 7u);
}

void netstack_init(struct netstack *s, const struct net_card *card, u64 (*now_ms)(void))
{
	memset(s, 0, sizeof(*s));
	s->card = card;
	s->now_ms = now_ms;
	s->ping_id = (u16)(PING_ID_BASE ^ now_ms());
	s->next_id = (u16)(now_ms() * 31u);
}

bool netstack_set_address(struct netstack *s, const u8 ip[4], const u8 mask[4], const u8 gateway[4])
{
	u32 a = be32(ip), m = ~be32(mask);

	/* The mask's host part must be all ones from the right: ~mask + 1 a power of two. */
	if (a == 0 || a == 0xffffffffu || (m & (m + 1u)) != 0)
		return false;
	memcpy(s->ip, ip, INET_IP_SIZE);
	memcpy(s->mask, mask, INET_IP_SIZE);
	memcpy(s->gateway, gateway, INET_IP_SIZE);
	memset(s->arp, 0, sizeof(s->arp));
	s->has_address = true;
	return true;
}

static struct netstack_arp *arp_find(struct netstack *s, const u8 ip[4])
{
	for (u32 i = 0; i < NETSTACK_ARP_ENTRIES; i++)
		if ((s->arp[i].valid || s->arp[i].pending) && inet_same_ip(s->arp[i].ip, ip))
			return &s->arp[i];
	return NULL;
}

/* An entry for ip: its own, a free one, or the oldest. */
static struct netstack_arp *arp_slot(struct netstack *s, const u8 ip[4])
{
	struct netstack_arp *e = arp_find(s, ip), *oldest = &s->arp[0];

	if (e)
		return e;
	for (u32 i = 0; i < NETSTACK_ARP_ENTRIES; i++) {
		if (!s->arp[i].valid && !s->arp[i].pending)
			return &s->arp[i];
		if (s->arp[i].at_ms < oldest->at_ms)
			oldest = &s->arp[i];
	}
	return oldest;
}

static bool send_arp(struct netstack *s, u16 op, const u8 eth_dst[6], const u8 tha[6],
		     const u8 tpa[4])
{
	struct arp_msg m = {.op = op};

	memcpy(m.sha, s->card->mac, INET_MAC_SIZE);
	memcpy(m.spa, s->ip, INET_IP_SIZE);
	memcpy(m.tha, tha, INET_MAC_SIZE);
	memcpy(m.tpa, tpa, INET_IP_SIZE);
	eth_put(s->frame, eth_dst, s->card->mac, ETH_TYPE_ARP);
	arp_put(s->frame + ETH_HDR_SIZE, &m);
	return s->card->send(s->card->ctx, s->frame, ETH_HDR_SIZE + ARP_SIZE);
}

static void handle_arp(struct netstack *s, const struct eth_hdr *eh, u32 n)
{
	struct arp_msg m;

	if (!arp_parse(s->frame + ETH_HDR_SIZE, n - ETH_HDR_SIZE, &m) || is_group(m.sha) ||
	    !inet_same_ip(m.tpa, s->ip)) {
		s->stats.dropped++;
		return;
	}
	if (m.op == ARP_REQUEST) {
		u8 tha[INET_MAC_SIZE], tpa[INET_IP_SIZE];

		memcpy(tha, m.sha, INET_MAC_SIZE); /* the frame is rebuilt in place */
		memcpy(tpa, m.spa, INET_IP_SIZE);
		if (send_arp(s, ARP_REPLY, tha, tha, tpa))
			s->stats.arp_answered++;
		return;
	}
	/* A reply: only to us, and only for an address we asked about. */
	struct netstack_arp *e = arp_find(s, m.spa);

	if (!e || !e->pending || !inet_same_mac(eh->dst, s->card->mac) ||
	    !inet_same_mac(m.tha, s->card->mac)) {
		s->stats.arp_unasked++;
		return;
	}
	memcpy(e->mac, m.sha, INET_MAC_SIZE);
	e->valid = true;
	e->pending = false;
	e->at_ms = s->now_ms();
}

static void handle_ipv4(struct netstack *s, u32 n, const u8 *want_ip, u16 want_seq, bool *echo)
{
	struct ipv4_hdr h;
	struct icmp_echo e;
	const u8 *p = s->frame + ETH_HDR_SIZE;

	if (!ipv4_parse(p, n - ETH_HDR_SIZE, &h) || !inet_same_ip(h.dst, s->ip) ||
	    h.proto != IP_PROTO_ICMP || !icmp_echo_parse(p + h.hdr_len, h.data_len, &e)) {
		s->stats.dropped++;
		return;
	}
	if (e.type == ICMP_ECHO_REQUEST) {
		s->stats.echo_ignored++; /* closed by default: pings are not answered */
		return;
	}
	bool ours = want_ip && echo && e.id == s->ping_id && e.seq == want_seq &&
		    inet_same_ip(h.src, want_ip) && e.data_len == PING_DATA;

	for (u32 i = 0; ours && i < PING_DATA; i++)
		ours = e.data[i] == ping_byte(want_seq, i);
	if (ours)
		*echo = true;
	else
		s->stats.dropped++;
}

void netstack_poll(struct netstack *s, const u8 *want_ip, u16 want_seq, bool *echo)
{
	for (u32 k = 0; k < POLL_MAX_FRAMES; k++) {
		u32 n = s->card->recv(s->card->ctx, s->frame, sizeof(s->frame));
		struct eth_hdr eh;

		if (n == 0)
			return;
		s->stats.received++;
		/* Nothing is answered without an address; frames to other cards are not ours
		 * (a card may pass them on). */
		if (!s->has_address || !eth_parse(s->frame, n, &eh) ||
		    (!inet_same_mac(eh.dst, s->card->mac) && !inet_same_mac(eh.dst, broadcast))) {
			s->stats.dropped++;
			continue;
		}
		if (eh.type == ETH_TYPE_ARP)
			handle_arp(s, &eh, n);
		else if (eh.type == ETH_TYPE_IPV4 && inet_same_mac(eh.dst, s->card->mac))
			handle_ipv4(s, n, want_ip, want_seq, echo);
		else
			s->stats.dropped++;
	}
}

bool netstack_resolve(struct netstack *s, const u8 ip[4], u8 mac[6], u32 wait_ms)
{
	u8 hop[INET_IP_SIZE];

	if (!s->has_address || !inet_next_hop(s->ip, s->mask, s->gateway, ip, hop))
		return false;
	u64 start = s->now_ms();
	struct netstack_arp *e = arp_find(s, hop);

	if (e && e->valid && start - e->at_ms < NETSTACK_ARP_KEEP_MS) {
		memcpy(mac, e->mac, INET_MAC_SIZE);
		return true;
	}
	e = arp_slot(s, hop);
	memset(e, 0, sizeof(*e));
	memcpy(e->ip, hop, INET_IP_SIZE);
	e->pending = true;

	static const u8 unknown[INET_MAC_SIZE];
	u64 asked = 0;
	bool first = true;

	for (;;) {
		u64 now = s->now_ms();

		if (e->valid) {
			memcpy(mac, e->mac, INET_MAC_SIZE);
			return true;
		}
		if (now - start > wait_ms)
			break;
		if (first || now - asked >= NETSTACK_ARP_RETRY_MS) {
			first = false;
			asked = now;
			e->at_ms = now;
			(void)send_arp(s, ARP_REQUEST, broadcast, unknown, hop);
		}
		netstack_poll(s, NULL, 0, NULL);
	}
	e->pending = false; /* a late answer is not believed */
	return false;
}

enum netstack_ping netstack_ping(struct netstack *s, const u8 ip[4], u16 seq, u32 wait_ms,
				 u32 *rtt_ms)
{
	u8 hop[INET_IP_SIZE], mac[INET_MAC_SIZE], data[PING_DATA];

	if (!s->has_address)
		return NETSTACK_PING_NO_ADDRESS;
	if (!inet_next_hop(s->ip, s->mask, s->gateway, ip, hop))
		return NETSTACK_PING_NO_ROUTE;
	u64 start = s->now_ms();

	if (!netstack_resolve(s, ip, mac, wait_ms))
		return NETSTACK_PING_NO_ARP;

	for (u32 i = 0; i < PING_DATA; i++)
		data[i] = ping_byte(seq, i);
	u8 *ipp = s->frame + ETH_HDR_SIZE;

	eth_put(s->frame, mac, s->card->mac, ETH_TYPE_IPV4);
	u32 len = ipv4_put(ipp, s->ip, ip, IP_PROTO_ICMP, s->next_id++, ICMP_HDR_SIZE + PING_DATA);

	len += icmp_echo_put(ipp + len, ICMP_ECHO_REQUEST, s->ping_id, seq, data, PING_DATA);
	u64 sent = s->now_ms();

	if (!s->card->send(s->card->ctx, s->frame, ETH_HDR_SIZE + len))
		return NETSTACK_PING_SEND;

	bool echo = false;

	while (!echo && s->now_ms() - start <= wait_ms)
		netstack_poll(s, ip, seq, &echo);
	if (!echo)
		return NETSTACK_PING_TIMEOUT;
	*rtt_ms = (u32)(s->now_ms() - sent);
	return NETSTACK_PING_OK;
}

const char *netstack_ping_text(enum netstack_ping r)
{
	switch (r) {
	case NETSTACK_PING_OK:
		return "reply";
	case NETSTACK_PING_NO_ADDRESS:
		return "no address";
	case NETSTACK_PING_NO_ROUTE:
		return "no route";
	case NETSTACK_PING_NO_ARP:
		return "no ARP answer";
	case NETSTACK_PING_SEND:
		return "not sent";
	case NETSTACK_PING_TIMEOUT:
		return "no reply";
	}
	return "unknown";
}
