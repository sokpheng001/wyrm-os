/*
 * Project: Wyrm OS
 * Date: 2026-12-31
 * Authors: kwan, oda, sokpheng001
 *
 * Host tests for the Internet packets (lib/inet.c) and the IPv4 stack (lib/netstack.c),
 * run by tests/netstack_test.sh. The checksum against RFC 1071's example and a known
 * IPv4 header; every way a packet can be malformed refused; then the stack on a pretend
 * card whose pretend network (a gateway at 10.0.2.2) answers ARP and pings, or answers
 * wrongly on purpose: nothing sent or answered without an address, ARP requests for us
 * answered and others not, ARP replies nobody asked for not believed, pings to us not
 * answered, replies that do not match our ping ignored, far addresses reached through
 * the gateway, and an unanswered ARP request sent again.
 */

#include "lib/inet.h"
#include "lib/netstack.h"

int puts(const char *s);
int printf(const char *fmt, ...);
void *memcpy(void *restrict dst, const void *restrict src, unsigned long n);
void *memset(void *dst, int c, unsigned long n);

static int failures;

static void check(bool ok, const char *what)
{
	if (!ok) {
		printf("FAIL: %s\n", what);
		failures++;
	}
}

/* ---- the pretend card and network ---- */

#define QUEUE 16

static const u8 our_mac[6] = {0x52, 0x54, 0x00, 0x12, 0x34, 0x56};
static const u8 gw_mac[6] = {0x52, 0x55, 0x0a, 0x00, 0x02, 0x02};
static const u8 stranger_mac[6] = {0x02, 0xba, 0xd0, 0x00, 0x00, 0x01};
static const u8 bcast[6] = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff};
static const u8 our_ip[4] = {10, 0, 2, 15};
static const u8 gw_ip[4] = {10, 0, 2, 2};
static const u8 other_ip[4] = {10, 0, 2, 3};
static const u8 far_ip[4] = {192, 0, 2, 7};
static const u8 mask24[4] = {255, 255, 255, 0};
static const u8 zero_ip[4];
static const u8 zero_mac[6];

struct frame {
	u8 b[NET_FRAME_MAX];
	u32 n;
};

static struct frame inbox[QUEUE], outbox[QUEUE];
static u32 in_head, in_tail, sent;
static u64 clock_ms;

/* How the pretend gateway behaves. */
static struct {
	bool answer_arp;  /* answers ARP requests for gw_ip */
	u32 arp_skip;	  /* ...but ignores this many first */
	bool answer_ping; /* answers echo requests */
	int ping_tamper;  /* 0 honest, 1 wrong seq, 2 wrong id, 3 wrong data, 4 wrong source */
	u32 arp_requests; /* ARP requests seen */
} net;

static u64 now(void)
{
	return clock_ms++;
}

static void push(const u8 *b, u32 n)
{
	if (in_tail - in_head < QUEUE) {
		memcpy(inbox[in_tail % QUEUE].b, b, n);
		inbox[in_tail % QUEUE].n = n;
		in_tail++;
	}
}

static void reset_net(void)
{
	in_head = in_tail = sent = 0;
	memset(&net, 0, sizeof(net));
	net.answer_arp = net.answer_ping = true;
}

/* The gateway answering what the stack sent. */
static void network(const u8 *f, u32 n)
{
	struct eth_hdr eh;
	struct arp_msg m;
	struct ipv4_hdr h;
	struct icmp_echo e;
	u8 r[NET_FRAME_MAX];

	if (!eth_parse(f, n, &eh))
		return;
	if (eh.type == ETH_TYPE_ARP && arp_parse(f + ETH_HDR_SIZE, n - ETH_HDR_SIZE, &m) &&
	    m.op == ARP_REQUEST) {
		net.arp_requests++;
		if (!net.answer_arp || !inet_same_ip(m.tpa, gw_ip) || net.arp_skip) {
			if (net.arp_skip)
				net.arp_skip--;
			return;
		}
		struct arp_msg a = {.op = ARP_REPLY};

		memcpy(a.sha, gw_mac, 6);
		memcpy(a.spa, gw_ip, 4);
		memcpy(a.tha, m.sha, 6);
		memcpy(a.tpa, m.spa, 4);
		eth_put(r, m.sha, gw_mac, ETH_TYPE_ARP);
		arp_put(r + ETH_HDR_SIZE, &a);
		push(r, ETH_HDR_SIZE + ARP_SIZE);
		return;
	}
	if (eh.type != ETH_TYPE_IPV4 || !net.answer_ping ||
	    !ipv4_parse(f + ETH_HDR_SIZE, n - ETH_HDR_SIZE, &h) || h.proto != IP_PROTO_ICMP ||
	    !icmp_echo_parse(f + ETH_HDR_SIZE + h.hdr_len, h.data_len, &e) ||
	    e.type != ICMP_ECHO_REQUEST)
		return;
	u8 data[64];
	u32 len = e.data_len < sizeof(data) ? e.data_len : sizeof(data);

	memcpy(data, e.data, len);
	u16 id = e.id, seq = e.seq;
	const u8 *src = h.dst;

	if (net.ping_tamper == 1)
		seq++;
	if (net.ping_tamper == 2)
		id++;
	if (net.ping_tamper == 3 && len)
		data[0] ^= 1;
	if (net.ping_tamper == 4)
		src = other_ip;
	eth_put(r, eh.src, gw_mac, ETH_TYPE_IPV4);
	u32 l = ipv4_put(r + ETH_HDR_SIZE, src, h.src, IP_PROTO_ICMP, 1, ICMP_HDR_SIZE + len);

	l += icmp_echo_put(r + ETH_HDR_SIZE + l, ICMP_ECHO_REPLY, id, seq, data, len);
	push(r, ETH_HDR_SIZE + l);
}

static bool card_send(void *ctx, const void *frame, u32 len)
{
	(void)ctx;
	if (sent < QUEUE) {
		memcpy(outbox[sent].b, frame, len);
		outbox[sent].n = len;
	}
	sent++;
	network(frame, len);
	return true;
}

static u32 card_recv(void *ctx, void *buf, u32 max)
{
	(void)ctx;
	if (in_head == in_tail)
		return 0;
	struct frame *f = &inbox[in_head++ % QUEUE];
	u32 n = f->n < max ? f->n : max;

	memcpy(buf, f->b, n);
	return n;
}

static struct net_card card = {"pretend", {0}, 0, card_send, card_recv};
static struct netstack st;

static void fresh_stack(bool with_address)
{
	reset_net();
	memcpy(card.mac, our_mac, 6);
	netstack_init(&st, &card, now);
	if (with_address)
		check(netstack_set_address(&st, our_ip, mask24, gw_ip), "address taken");
}

/* An ARP message from mac/ip to the stack, into the inbox. */
static void arp_in(u16 op, const u8 eth_dst[6], const u8 sha[6], const u8 spa[4], const u8 tha[6],
		   const u8 tpa[4])
{
	u8 f[64] = {0};
	struct arp_msg m = {.op = op};

	memcpy(m.sha, sha, 6);
	memcpy(m.spa, spa, 4);
	memcpy(m.tha, tha, 6);
	memcpy(m.tpa, tpa, 4);
	eth_put(f, eth_dst, sha, ETH_TYPE_ARP);
	arp_put(f + ETH_HDR_SIZE, &m);
	push(f, 60); /* padded to Ethernet's minimum, as on a real network */
}

/* ---- packets ---- */

static void test_checksum(void)
{
	/* RFC 1071, 3: the words 0001 f203 f4f5 f6f7 sum to ddf2. */
	static const u8 rfc[8] = {0x00, 0x01, 0xf2, 0x03, 0xf4, 0xf5, 0xf6, 0xf7};
	/* An IPv4 header whose checksum is b861 (192.168.0.1 to 192.168.0.199, UDP). */
	u8 ip[20] = {0x45, 0x00, 0x00, 0x73, 0x00, 0x00, 0x40, 0x00, 0x40, 0x11,
		     0x00, 0x00, 0xc0, 0xa8, 0x00, 0x01, 0xc0, 0xa8, 0x00, 0xc7};
	static const u8 odd[3] = {0x01, 0x02, 0x03}; /* 0102 + 0300 = 0402 */

	check(inet_checksum(rfc, 8) == (u16)~0xddf2u, "RFC 1071 example");
	check(inet_checksum(ip, 20) == 0xb861u, "known IPv4 header checksum");
	ip[10] = 0xb8;
	ip[11] = 0x61;
	check(inet_checksum(ip, 20) == 0, "a header with its checksum sums to zero");
	check(inet_checksum(odd, 3) == (u16)~0x0402u, "odd length padded with zero");
	check(inet_checksum(rfc, 0) == 0xffffu, "empty");
}

static void test_ipv4(void)
{
	u8 p[64] = {0};
	struct ipv4_hdr h;
	u32 len = ipv4_put(p, our_ip, gw_ip, IP_PROTO_ICMP, 0x1234, 12);

	check(len == 20 && ipv4_parse(p, 32, &h), "built header parses");
	check(h.hdr_len == 20 && h.data_len == 12 && h.proto == IP_PROTO_ICMP && h.id == 0x1234 &&
		  h.ttl == IPV4_TTL && inet_same_ip(h.src, our_ip) && inet_same_ip(h.dst, gw_ip),
	      "header fields");
	check(ipv4_parse(p, 46, &h) && h.data_len == 12, "Ethernet padding after it ignored");
	check(!ipv4_parse(p, 31, &h), "total length past the bytes given refused");
	check(!ipv4_parse(p, 19, &h), "shorter than a header refused");
	check(ipv4_put(p, our_ip, gw_ip, 1, 0, IPV4_MAX_TOTAL - 19) == 0, "too long not built");

	u8 q[64];
	struct {
		u32 at;
		u8 value;
		const char *what;
	} bad[] = {
	    {0, 0x65, "version 6 refused"},
	    {0, 0x44, "header length 16 refused"},
	    {3, 0x10, "total length below the header refused"},
	    {6, 0x20, "more-fragments flag refused"},
	    {7, 0x01, "fragment offset refused"},
	    {12, 0x0b, "changed byte (bad checksum) refused"},
	};
	for (u32 i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
		memcpy(q, p, sizeof(q));
		q[bad[i].at] = bad[i].value;
		if (bad[i].at != 12) { /* every other case with a right checksum */
			q[10] = q[11] = 0;
			u16 c = inet_checksum(q, 20);

			q[10] = (u8)(c >> 8);
			q[11] = (u8)c;
		}
		check(!ipv4_parse(q, 32, &h), bad[i].what);
	}
	/* A header with options (24 bytes) is accepted and skipped. */
	memset(q, 0, sizeof(q));
	q[0] = 0x46;
	q[3] = 28;
	q[9] = IP_PROTO_ICMP;
	u16 c = inet_checksum(q, 24);

	q[10] = (u8)(c >> 8);
	q[11] = (u8)c;
	check(ipv4_parse(q, 28, &h) && h.hdr_len == 24 && h.data_len == 4, "options skipped");
}

static void test_arp_icmp(void)
{
	u8 p[64];
	struct arp_msg m = {.op = ARP_REQUEST}, out;

	memcpy(m.sha, our_mac, 6);
	memcpy(m.spa, our_ip, 4);
	memcpy(m.tpa, gw_ip, 4);
	arp_put(p, &m);
	check(arp_parse(p, ARP_SIZE, &out) && out.op == ARP_REQUEST &&
		  inet_same_mac(out.sha, our_mac) && inet_same_ip(out.tpa, gw_ip),
	      "ARP round trip");
	check(!arp_parse(p, ARP_SIZE - 1, &out), "short ARP refused");
	static const u32 at[] = {1, 3, 4, 5, 7};
	static const char *what[] = {"ARP hardware type", "ARP protocol type", "ARP hardware size",
				     "ARP protocol size", "ARP operation"};
	for (u32 i = 0; i < 5; i++) {
		u8 q[ARP_SIZE];

		memcpy(q, p, ARP_SIZE);
		q[at[i]] ^= 0x10;
		check(!arp_parse(q, ARP_SIZE, &out), what[i]);
	}

	static const u8 data[5] = {1, 2, 3, 4, 5};
	struct icmp_echo e;
	u32 n = icmp_echo_put(p, ICMP_ECHO_REQUEST, 7, 9, data, 5);

	check(n == 13 && icmp_echo_parse(p, n, &e) && e.type == ICMP_ECHO_REQUEST && e.id == 7 &&
		  e.seq == 9 && e.data_len == 5 && e.data[4] == 5,
	      "echo round trip (odd length)");
	p[12] ^= 0x40;
	check(!icmp_echo_parse(p, n, &e), "echo with a changed byte refused");
	p[12] ^= 0x40;
	p[1] = 1;
	check(!icmp_echo_parse(p, n, &e), "echo with code 1 refused");
	n = icmp_echo_put(p, 3, 7, 9, data, 5); /* destination unreachable */
	check(!icmp_echo_parse(p, n, &e), "other ICMP types refused");
	check(!icmp_echo_parse(p, 7, &e), "short ICMP refused");
}

static void test_next_hop(void)
{
	u8 hop[4];

	check(inet_next_hop(our_ip, mask24, gw_ip, other_ip, hop) && inet_same_ip(hop, other_ip),
	      "same network: straight there");
	check(inet_next_hop(our_ip, mask24, gw_ip, far_ip, hop) && inet_same_ip(hop, gw_ip),
	      "far: through the gateway");
	check(!inet_next_hop(our_ip, mask24, zero_ip, far_ip, hop), "far without a gateway");

	struct netstack s;
	static const u8 holes[][4] = {{255, 0, 255, 0}, {0, 255, 255, 255}, {255, 255, 1, 0}};

	netstack_init(&s, &card, now);
	for (u32 i = 0; i < 3; i++)
		check(!netstack_set_address(&s, our_ip, holes[i], gw_ip), "mask with a hole");
	check(!netstack_set_address(&s, zero_ip, mask24, gw_ip), "address 0.0.0.0 refused");
	check(!netstack_set_address(&s, bcast, mask24, gw_ip), "address 255.255.255.255");
	check(!s.has_address, "no address after refusals");
}

/* ---- the stack ---- */

static void test_no_address(void)
{
	u32 rtt;

	fresh_stack(false);
	arp_in(ARP_REQUEST, bcast, gw_mac, gw_ip, zero_mac, our_ip);
	/* Asked for 0.0.0.0, which an address-less stack's own fields still hold. */
	arp_in(ARP_REQUEST, bcast, gw_mac, gw_ip, zero_mac, zero_ip);
	netstack_poll(&st, NULL, 0, NULL);
	check(sent == 0 && st.stats.dropped == 2, "nothing answered without an address");
	check(netstack_ping(&st, gw_ip, 1, 100, &rtt) == NETSTACK_PING_NO_ADDRESS && sent == 0,
	      "no ping without an address");
}

static void test_arp_answers(void)
{
	struct eth_hdr eh;
	struct arp_msg m;

	fresh_stack(true);
	arp_in(ARP_REQUEST, bcast, gw_mac, gw_ip, zero_mac, our_ip);
	netstack_poll(&st, NULL, 0, NULL);
	check(sent == 1 && eth_parse(outbox[0].b, outbox[0].n, &eh) &&
		  arp_parse(outbox[0].b + ETH_HDR_SIZE, outbox[0].n - ETH_HDR_SIZE, &m),
	      "ARP request for us answered");
	check(inet_same_mac(eh.dst, gw_mac) && inet_same_mac(eh.src, our_mac) &&
		  eh.type == ETH_TYPE_ARP && m.op == ARP_REPLY && inet_same_mac(m.sha, our_mac) &&
		  inet_same_ip(m.spa, our_ip) && inet_same_mac(m.tha, gw_mac) &&
		  inet_same_ip(m.tpa, gw_ip),
	      "ARP answer's fields");

	arp_in(ARP_REQUEST, bcast, gw_mac, gw_ip, zero_mac, other_ip);
	arp_in(ARP_REQUEST, bcast, bcast, gw_ip, zero_mac, our_ip); /* from a group address */
	netstack_poll(&st, NULL, 0, NULL);
	check(sent == 1, "ARP requests for others, or from a group address, not answered");

	/* A frame to another card is not ours, even an ARP request for our address. */
	arp_in(ARP_REQUEST, stranger_mac, gw_mac, gw_ip, zero_mac, our_ip);
	netstack_poll(&st, NULL, 0, NULL);
	check(sent == 1, "frame to another card ignored");
}

static void test_arp_unasked(void)
{
	u8 mac[6];

	/* A stranger claims to be the gateway before anyone asked. */
	fresh_stack(true);
	arp_in(ARP_REPLY, our_mac, stranger_mac, gw_ip, our_mac, our_ip);
	netstack_poll(&st, NULL, 0, NULL);
	check(st.stats.arp_unasked == 1, "unasked ARP reply counted");
	net.answer_arp = false;
	check(!netstack_resolve(&st, gw_ip, mac, 50), "unasked ARP reply not believed");

	/* Asked, but the reply is broadcast, or names another card: not believed. */
	fresh_stack(true);
	net.answer_arp = false;
	for (int k = 0; k < 2; k++) {
		/* The answer must arrive while the request is pending: queue it so that it is
		 * read during the wait. */
		if (k == 0)
			arp_in(ARP_REPLY, bcast, stranger_mac, gw_ip, our_mac, our_ip);
		else
			arp_in(ARP_REPLY, our_mac, stranger_mac, gw_ip, stranger_mac, our_ip);
		check(!netstack_resolve(&st, gw_ip, mac, 50),
		      k == 0 ? "broadcast ARP reply not believed"
			     : "ARP reply for another card not believed");
	}

	/* An answer after the wait ended is not believed either. */
	fresh_stack(true);
	net.answer_arp = false;
	check(!netstack_resolve(&st, gw_ip, mac, 50), "no answer: resolve fails");
	arp_in(ARP_REPLY, our_mac, gw_mac, gw_ip, our_mac, our_ip);
	netstack_poll(&st, NULL, 0, NULL);
	check(st.stats.arp_unasked == 1 && !netstack_resolve(&st, gw_ip, mac, 0),
	      "late ARP reply not believed");
}

static void test_ping(void)
{
	u32 rtt = 99;
	struct eth_hdr eh;
	struct arp_msg m;
	struct ipv4_hdr h;
	struct icmp_echo e;

	fresh_stack(true);
	check(netstack_ping(&st, gw_ip, 5, 3000, &rtt) == NETSTACK_PING_OK, "ping the gateway");
	check(sent == 2 && net.arp_requests == 1, "one ARP request, one echo request");
	check(eth_parse(outbox[0].b, outbox[0].n, &eh) && inet_same_mac(eh.dst, bcast) &&
		  arp_parse(outbox[0].b + ETH_HDR_SIZE, outbox[0].n - ETH_HDR_SIZE, &m) &&
		  m.op == ARP_REQUEST && inet_same_ip(m.tpa, gw_ip) && inet_same_ip(m.spa, our_ip),
	      "ARP request broadcast for the gateway");
	check(eth_parse(outbox[1].b, outbox[1].n, &eh) && inet_same_mac(eh.dst, gw_mac) &&
		  eh.type == ETH_TYPE_IPV4 &&
		  ipv4_parse(outbox[1].b + ETH_HDR_SIZE, outbox[1].n - ETH_HDR_SIZE, &h) &&
		  inet_same_ip(h.dst, gw_ip) && inet_same_ip(h.src, our_ip) &&
		  icmp_echo_parse(outbox[1].b + ETH_HDR_SIZE + h.hdr_len, h.data_len, &e) &&
		  e.type == ICMP_ECHO_REQUEST && e.seq == 5,
	      "echo request to the gateway");

	/* The second ping uses the table: no new ARP request. */
	check(netstack_ping(&st, gw_ip, 6, 3000, &rtt) == NETSTACK_PING_OK &&
		  net.arp_requests == 1 && sent == 3,
	      "second ping without ARP");

	/* Far away: ARP for the gateway, the echo to the far address through it. */
	fresh_stack(true);
	check(netstack_ping(&st, far_ip, 1, 3000, &rtt) == NETSTACK_PING_OK, "ping far away");
	check(arp_parse(outbox[0].b + ETH_HDR_SIZE, outbox[0].n - ETH_HDR_SIZE, &m) &&
		  inet_same_ip(m.tpa, gw_ip),
	      "far: ARP asks for the gateway");
	check(eth_parse(outbox[1].b, outbox[1].n, &eh) && inet_same_mac(eh.dst, gw_mac) &&
		  ipv4_parse(outbox[1].b + ETH_HDR_SIZE, outbox[1].n - ETH_HDR_SIZE, &h) &&
		  inet_same_ip(h.dst, far_ip),
	      "far: echo addressed far, sent to the gateway's card");

	/* No gateway: nothing far can be reached, and nothing is sent. */
	fresh_stack(false);
	check(netstack_set_address(&st, our_ip, mask24, zero_ip), "address without a gateway");
	check(netstack_ping(&st, far_ip, 1, 100, &rtt) == NETSTACK_PING_NO_ROUTE && sent == 0,
	      "far without a gateway: no route");

	/* Replies that are not ours are ignored. */
	static const char *tampered[] = {
	    "", "reply with another sequence ignored", "reply with another identifier ignored",
	    "reply with other data ignored", "reply from another address ignored"};
	for (int t = 1; t <= 4; t++) {
		fresh_stack(true);
		net.ping_tamper = t;
		check(netstack_ping(&st, gw_ip, 1, 500, &rtt) == NETSTACK_PING_TIMEOUT,
		      tampered[t]);
	}

	/* Nobody at the address. */
	fresh_stack(true);
	check(netstack_ping(&st, other_ip, 1, 2500, &rtt) == NETSTACK_PING_NO_ARP &&
		  net.arp_requests == 3,
	      "no ARP answer, asked once a second");

	/* The gateway answers only the second request. */
	fresh_stack(true);
	net.arp_skip = 1;
	check(netstack_ping(&st, gw_ip, 1, 3000, &rtt) == NETSTACK_PING_OK && net.arp_requests == 2,
	      "ARP request sent again");
}

static void test_closed(void)
{
	u8 f[NET_FRAME_MAX];
	static const u8 data[8] = {0};

	/* Someone pings us: not answered. */
	fresh_stack(true);
	eth_put(f, our_mac, gw_mac, ETH_TYPE_IPV4);
	u32 l = ipv4_put(f + ETH_HDR_SIZE, gw_ip, our_ip, IP_PROTO_ICMP, 1, ICMP_HDR_SIZE + 8);

	l += icmp_echo_put(f + ETH_HDR_SIZE + l, ICMP_ECHO_REQUEST, 1, 1, data, 8);
	push(f, ETH_HDR_SIZE + l);
	netstack_poll(&st, NULL, 0, NULL);
	check(sent == 0 && st.stats.echo_ignored == 1, "pings to us not answered");

	/* Broken or foreign frames are dropped, nothing sent. */
	push(f, 10);		   /* shorter than an Ethernet header */
	f[ETH_HDR_SIZE + 15] ^= 1; /* IPv4 checksum now wrong */
	push(f, ETH_HDR_SIZE + l);
	f[ETH_HDR_SIZE + 15] ^= 1;
	f[12] = 0x86; /* IPv6 */
	f[13] = 0xdd;
	push(f, ETH_HDR_SIZE + l);
	netstack_poll(&st, NULL, 0, NULL);
	check(sent == 0 && st.stats.dropped == 3, "broken and foreign frames dropped");
}

int main(void)
{
	test_checksum();
	test_ipv4();
	test_arp_icmp();
	test_next_hop();
	test_no_address();
	test_arp_answers();
	test_arp_unasked();
	test_ping();
	test_closed();
	if (failures) {
		printf("netstack: %d check(s) failed\n", failures);
		return 1;
	}
	puts("netstack: all checks passed");
	return 0;
}
