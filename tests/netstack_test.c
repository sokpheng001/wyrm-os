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
 * the gateway, and an unanswered ARP request sent again. UDP checked, and DHCP against a
 * pretend server: an address taken, the client telling it nothing beyond its card's
 * address, messages sent again while unanswered, and every wrong answer (another
 * transaction or card, a NAK, another address, no mask, another server, a bad checksum,
 * a cut option) refused. DNS: host names checked, hostile answers (pointer loops,
 * forward pointers, names and records cut off) refused, and lookups through a pretend
 * server that answers, follows a CNAME, says no, or answers wrongly on purpose (another
 * identifier, question, port or address). TCP segments: built and read back, the
 * checksum against an independent sum, every malformed header or option refused, and
 * sequence numbers and the acceptability test compared across the 2^32 wrap. TCP
 * connections against a pretend echo server: opened, data sent in pieces no larger than
 * its MSS or window and echoed back, closed from either end; lost segments sent again,
 * a closed port refusing, a closed window probed, a silent server timing out, and
 * hostile segments (from another port or address, a guessed reset or SYN, a SYN-ACK for
 * another SYN, data out of order or past the window) not believed.
 */

#include "lib/dhcp.h"
#include "lib/dns.h"
#include "lib/inet.h"
#include "lib/netstack.h"

int puts(const char *s);
int printf(const char *fmt, ...);
void *memcpy(void *restrict dst, const void *restrict src, unsigned long n);
void *memset(void *dst, int c, unsigned long n);
void *malloc(unsigned long n);
void free(void *p);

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
	/* The pretend DHCP server (10.0.2.2): 0 silent, 1 honest, 2 NAK, 3 another
	 * transaction, 4 acks another address, 5 no mask, 6 acks as another server, 7 bad
	 * UDP checksum, 8 an option cut off, 9 a router off the network, 10 answers for
	 * another card. */
	/* The pretend DNS server (at the gateway, port 53): 0 silent, 1 honest, 2 NXDOMAIN,
	 * 3 CNAME then A, 4 no A record, 5 another identifier, 6 another question, 7 from
	 * another port, 8 from another address, 9 truncated (TC), 10 SERVFAIL. */
	int dns;
	u32 dns_queries;
	int dhcp;
	/* The pretend TCP server (the gateway, port 7, echoes what it gets; other ports
	 * refuse): mode 0 honest, 1 silent, 2 SYN-ACK acknowledging another SYN, 3 closes
	 * first (FIN after its first echo), 4 no echo (only acknowledges), 5 does not
	 * answer our FIN, 6 answers a SYN with a reset without ACK (not a real refusal). */
	int tcp;
	u32 tcp_drop;	      /* drops this many client segments first (lost) */
	u16 tcp_mss, tcp_wnd; /* what it tells the client */
	u32 tcp_syns, tcp_segs, tcp_rsts, tcp_fins, tcp_acks; /* client segments seen */
	u32 tcp_max_data;     /* the largest data in one client segment */
	u32 tcp_first_data;   /* the data in the first client segment that had any */
	u16 syn_mss;	      /* the MSS option of the client's last SYN */
	u32 srv_nxt, cli_nxt; /* its next sequence number, and the client's expected */
	u16 cli_port;
	bool srv_fin; /* it has sent its FIN */
	u8 got[4096]; /* bytes it received in order */
	u32 got_len;
	u32 discovers, requests;       /* client messages seen */
	u8 last_client[DHCP_MSG_SIZE]; /* the last one, as sent */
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

/* One option, written at *o. */
static void opt(u8 **o, u8 code, u8 len, const u8 *v)
{
	*(*o)++ = code;
	*(*o)++ = len;
	memcpy(*o, v, len);
	*o += len;
}

/* The pretend DHCP server's answer to a client message: whether f was one. */
static bool dhcp_server(const u8 *f, u32 n)
{
	struct ipv4_hdr h;
	struct udp_hdr u;

	if (!ipv4_parse(f + ETH_HDR_SIZE, n - ETH_HDR_SIZE, &h) || h.proto != IP_PROTO_UDP ||
	    !udp_parse(h.src, h.dst, f + ETH_HDR_SIZE + h.hdr_len, h.data_len, &u) ||
	    u.dport != DHCP_SERVER_PORT || u.data_len < 243)
		return false;
	const u8 *c = u.data;
	u8 type = c[242]; /* the client always puts its message type first */

	memcpy(net.last_client, c, DHCP_MSG_SIZE);
	if (type == DHCP_DISCOVER)
		net.discovers++;
	else
		net.requests++;
	if (net.dhcp == 0)
		return true;

	static const u8 offer_ip[4] = {10, 0, 2, 15}, other[4] = {10, 0, 2, 16};
	static const u8 dns[4] = {10, 0, 2, 3}, lease[4] = {0, 1, 81, 128}; /* 86400 */
	static const u8 rogue[4] = {10, 0, 2, 66}, far_router[4] = {192, 168, 9, 1};
	u8 r[NET_FRAME_MAX] = {0};
	u8 *ip = r + ETH_HDR_SIZE, *udp = ip + IPV4_HDR_SIZE, *m = udp + UDP_HDR_SIZE;
	u8 reply = type == DHCP_DISCOVER ? DHCP_OFFER : net.dhcp == 2 ? DHCP_NAK : DHCP_ACK;

	m[0] = 2; /* BOOTP reply */
	m[1] = 1;
	m[2] = 6;
	memcpy(m + 4, c + 4, 4); /* xid */
	if (net.dhcp == 3)
		m[7] ^= 1;
	memcpy(m + 16, net.dhcp == 4 && reply == DHCP_ACK ? other : offer_ip, 4);
	memcpy(m + 28, c + 28, 6); /* chaddr */
	if (net.dhcp == 10)
		m[33] ^= 1;
	m[236] = 99, m[237] = 130, m[238] = 83, m[239] = 99;
	u8 *o = m + 240;

	opt(&o, 53, 1, &reply);
	opt(&o, 54, 4, net.dhcp == 6 && reply == DHCP_ACK ? rogue : gw_ip);
	if (net.dhcp != 5)
		opt(&o, 1, 4, mask24);
	opt(&o, 3, 4, net.dhcp == 9 ? far_router : gw_ip);
	opt(&o, 6, 4, dns);
	opt(&o, 51, 4, lease);
	if (net.dhcp == 8) {
		*o++ = 6; /* DNS, claiming 40 bytes the message does not have */
		*o++ = 40;
	} else {
		*o++ = 255;
	}
	u32 len = (u32)(o - m);

	eth_put(r, bcast, gw_mac, ETH_TYPE_IPV4);
	len = udp_put(udp, gw_ip, (const u8[]){255, 255, 255, 255}, DHCP_SERVER_PORT,
		      DHCP_CLIENT_PORT, len);
	if (net.dhcp == 7)
		udp[7] ^= 1;
	len += ipv4_put(ip, gw_ip, (const u8[]){255, 255, 255, 255}, IP_PROTO_UDP, 2, len);
	push(r, ETH_HDR_SIZE + len);
	return true;
}

/* The pretend DNS server's answer to a query: whether f was one. */
static bool dns_server(const u8 *f, u32 n)
{
	struct ipv4_hdr h;
	struct udp_hdr u;
	static const u8 addr[4] = {192, 0, 2, 44};

	if (!ipv4_parse(f + ETH_HDR_SIZE, n - ETH_HDR_SIZE, &h) || h.proto != IP_PROTO_UDP ||
	    !udp_parse(h.src, h.dst, f + ETH_HDR_SIZE + h.hdr_len, h.data_len, &u) ||
	    u.dport != DNS_PORT || u.data_len < 17)
		return false;
	net.dns_queries++;
	if (net.dns == 0)
		return true;
	u8 r[NET_FRAME_MAX] = {0};
	u8 *ip = r + ETH_HDR_SIZE, *udp = ip + IPV4_HDR_SIZE, *m = udp + UDP_HDR_SIZE;
	u32 len = u.data_len; /* the question, copied */

	memcpy(m, u.data, len);
	if (net.dns == 5)
		m[1] ^= 1;
	if (net.dns == 6)
		m[13] ^= 1;			 /* a letter of the first label */
	m[2] = 0x81 | (net.dns == 9 ? 0x02 : 0); /* QR, RD (and TC) */
	m[3] = 0x80 | (net.dns == 2 ? 3 : net.dns == 10 ? 2 : 0);
	m[6] = 0;
	m[7] = net.dns == 3 ? 2 : net.dns == 4 ? 1 : (net.dns == 2 || net.dns >= 9) ? 0 : 1;
	if (net.dns == 3 || net.dns == 4) { /* name CNAME alias.example (compressed) */
		static const u8 cname[] = {0xc0, 12,  0,   5,	0,   1,	  0,   0,   0,
					   60,	 0,   15,  5,	'a', 'l', 'i', 'a', 's',
					   7,	 'e', 'x', 'a', 'm', 'p', 'l', 'e', 0};

		memcpy(m + len, cname, sizeof(cname));
		u32 alias = len + 12;

		len += sizeof(cname);
		if (net.dns == 3) { /* alias.example A, the owner a pointer to the alias */
			u8 a[] = {0xc0, (u8)alias, 0, 1, 0, 1, 0, 0, 0, 30, 0, 4, 0, 0, 0, 0};

			memcpy(a + 12, addr, 4);
			memcpy(m + len, a, sizeof(a));
			len += sizeof(a);
		}
	} else if (m[7]) { /* name A 192.0.2.44, the owner a pointer to the question */
		u8 a[] = {0xc0, 12, 0, 1, 0, 1, 0, 0, 1, 44, 0, 4, 0, 0, 0, 0};

		memcpy(a + 12, addr, 4);
		memcpy(m + len, a, sizeof(a));
		len += sizeof(a);
	}
	static const u8 other[4] = {10, 0, 2, 9};

	eth_put(r, our_mac, gw_mac, ETH_TYPE_IPV4);
	len = udp_put(udp, net.dns == 8 ? other : h.dst, h.src, net.dns == 7 ? 5353 : DNS_PORT,
		      u.sport, len);
	len += ipv4_put(ip, net.dns == 8 ? other : h.dst, h.src, IP_PROTO_UDP, 3, len);
	push(r, ETH_HDR_SIZE + len);
	return true;
}

#define TCP_ECHO_PORT 7u
#define TCP_SRV_ISS   0xfffffff0u /* the server's numbers wrap during the tests */

/* A TCP segment from the gateway (address src, port sport) to the stack. */
static void tcp_in(const u8 src[4], u16 sport, u16 dport, u8 flags, u32 seq, u32 ack, u16 wnd,
		   u16 mss, const u8 *data, u32 len)
{
	u8 r[NET_FRAME_MAX];
	struct tcp_seg t = {.sport = sport,
			    .dport = dport,
			    .seq = seq,
			    .ack = ack,
			    .flags = flags,
			    .window = wnd,
			    .mss = mss};
	u32 hdr = mss ? 24u : 20u;

	eth_put(r, our_mac, gw_mac, ETH_TYPE_IPV4);
	u32 l = ipv4_put(r + ETH_HDR_SIZE, src, our_ip, IP_PROTO_TCP, 3, hdr + len);

	l += tcp_put(r + ETH_HDR_SIZE + l, src, our_ip, &t, data, len);
	push(r, ETH_HDR_SIZE + l);
}

/* The pretend TCP server's answer to a client segment: whether f was one. */
static bool tcp_server(const u8 *f, u32 n)
{
	struct ipv4_hdr h;
	struct tcp_seg t;

	if (!ipv4_parse(f + ETH_HDR_SIZE, n - ETH_HDR_SIZE, &h) || h.proto != IP_PROTO_TCP ||
	    !tcp_parse(h.src, h.dst, f + ETH_HDR_SIZE + h.hdr_len, h.data_len, &t))
		return false;
	net.tcp_segs++;
	if (t.flags & TCP_SYN)
		net.tcp_syns++;
	if (t.flags & TCP_RST)
		net.tcp_rsts++;
	if (t.flags & TCP_FIN)
		net.tcp_fins++;
	if (t.flags == TCP_ACK && t.data_len == 0)
		net.tcp_acks++;
	if (t.data_len > net.tcp_max_data)
		net.tcp_max_data = t.data_len;
	if (t.data_len && !net.tcp_first_data)
		net.tcp_first_data = t.data_len;
	if (t.flags & TCP_SYN)
		net.syn_mss = t.mss;
	if (net.tcp_drop) {
		net.tcp_drop--;
		return true;
	}
	if (net.tcp == 1 || (t.flags & TCP_RST))
		return true;
	u16 wnd = net.tcp_wnd ? net.tcp_wnd : 4096;

	if (t.flags & TCP_SYN) {
		if (net.tcp == 6) {
			tcp_in(h.dst, t.dport, t.sport, TCP_RST, 0, 0, 0, 0, NULL, 0);
			return true;
		}
		if (t.dport != TCP_ECHO_PORT) {
			tcp_in(h.dst, t.dport, t.sport, TCP_RST | TCP_ACK, 0, t.seq + 1, 0, 0, NULL,
			       0);
			return true;
		}
		net.cli_port = t.sport;
		net.cli_nxt = t.seq + 1;
		net.srv_nxt = TCP_SRV_ISS + 1;
		tcp_in(h.dst, TCP_ECHO_PORT, t.sport, TCP_SYN | TCP_ACK, TCP_SRV_ISS,
		       net.tcp == 2 ? t.seq + 7 : t.seq + 1, wnd, net.tcp_mss, NULL, 0);
		return true;
	}
	if (t.seq != net.cli_nxt) { /* not the next piece: acknowledge what it has */
		tcp_in(h.dst, TCP_ECHO_PORT, t.sport, TCP_ACK, net.srv_nxt, net.cli_nxt, wnd, 0,
		       NULL, 0);
		return true;
	}
	u32 take = t.data_len > wnd ? wnd : t.data_len;

	if (net.got_len + take <= sizeof(net.got)) {
		memcpy(net.got + net.got_len, t.data, take);
		net.got_len += take;
	}
	net.cli_nxt += take;
	if (take && net.tcp != 4 && !net.srv_fin) {
		u8 echo[NET_FRAME_MAX];

		memcpy(echo, t.data, take);
		tcp_in(h.dst, TCP_ECHO_PORT, t.sport, TCP_ACK | TCP_PSH, net.srv_nxt, net.cli_nxt,
		       wnd, 0, echo, take);
		net.srv_nxt += take;
		if (net.tcp == 3) {
			tcp_in(h.dst, TCP_ECHO_PORT, t.sport, TCP_FIN | TCP_ACK, net.srv_nxt,
			       net.cli_nxt, wnd, 0, NULL, 0);
			net.srv_nxt++;
			net.srv_fin = true;
		}
	} else if (take) {
		tcp_in(h.dst, TCP_ECHO_PORT, t.sport, TCP_ACK, net.srv_nxt, net.cli_nxt, wnd, 0,
		       NULL, 0);
	}
	if ((t.flags & TCP_FIN) && take == t.data_len) {
		net.cli_nxt++;
		bool fin = net.tcp != 5 && !net.srv_fin;

		tcp_in(h.dst, TCP_ECHO_PORT, t.sport, (u8)(TCP_ACK | (fin ? TCP_FIN : 0u)),
		       net.srv_nxt, net.cli_nxt, wnd, 0, NULL, 0);
		if (fin) {
			net.srv_nxt++;
			net.srv_fin = true;
		}
	}
	return true;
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
	if (eh.type == ETH_TYPE_IPV4 && dhcp_server(f, n))
		return;
	if (eh.type == ETH_TYPE_IPV4 && dns_server(f, n))
		return;
	if (eh.type == ETH_TYPE_IPV4 && tcp_server(f, n))
		return;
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

static void test_udp(void)
{
	u8 p[64] = {0};
	struct udp_hdr u;

	memcpy(p + UDP_HDR_SIZE, "hello", 5);
	u32 n = udp_put(p, our_ip, gw_ip, 1234, 53, 5);

	check(n == 13 && udp_parse(our_ip, gw_ip, p, 20, &u) && u.sport == 1234 && u.dport == 53 &&
		  u.data_len == 5 && u.data[0] == 'h',
	      "UDP round trip, padding ignored");
	check(!udp_parse(our_ip, other_ip, p, n, &u), "UDP checksum covers the addresses");
	check(!udp_parse(our_ip, gw_ip, p, n - 1, &u), "UDP length past the bytes refused");
	p[9] ^= 1;
	check(!udp_parse(our_ip, gw_ip, p, n, &u), "UDP with a changed byte refused");
	p[6] = p[7] = 0;
	check(udp_parse(our_ip, gw_ip, p, n, &u), "UDP without a checksum (0) accepted");
	p[4] = 0;
	p[5] = 7;
	check(!udp_parse(our_ip, gw_ip, p, n, &u), "UDP length below its header refused");
}

/* Whether the client message m has option code. */
static bool has_option(const u8 *m, u8 code)
{
	for (u32 i = 240; i < DHCP_MSG_SIZE && m[i] != 255;)
		if (m[i] == 0)
			i++;
		else if (m[i] == code)
			return true;
		else
			i += 2u + m[i + 1];
	return false;
}

static void test_dhcp(void)
{
	u32 rtt;
	struct eth_hdr eh;
	struct ipv4_hdr h;
	struct udp_hdr u;
	static const u8 dns[4] = {10, 0, 2, 3};

	fresh_stack(false);
	net.dhcp = 1;
	check(netstack_dhcp(&st, 0xabcd1234u, 3000) == NETSTACK_DHCP_OK, "DHCP address taken");
	check(st.has_address && inet_same_ip(st.ip, our_ip) && inet_same_ip(st.mask, mask24) &&
		  inet_same_ip(st.gateway, gw_ip) && st.has_dns && inet_same_ip(st.dns, dns) &&
		  st.lease_s == 86400 && inet_same_ip(st.dhcp_server, gw_ip),
	      "DHCP lease used");
	check(net.discovers == 1 && net.requests == 1, "one DISCOVER, one REQUEST");
	check(eth_parse(outbox[0].b, outbox[0].n, &eh) && inet_same_mac(eh.dst, bcast) &&
		  ipv4_parse(outbox[0].b + ETH_HDR_SIZE, outbox[0].n - ETH_HDR_SIZE, &h) &&
		  inet_same_ip(h.src, zero_ip) && inet_same_ip(h.dst, bcast) &&
		  udp_parse(h.src, h.dst, outbox[0].b + ETH_HDR_SIZE + h.hdr_len, h.data_len, &u) &&
		  u.sport == DHCP_CLIENT_PORT && u.dport == DHCP_SERVER_PORT &&
		  u.data_len == DHCP_MSG_SIZE,
	      "DISCOVER broadcast from 0.0.0.0, port 68 to 67");
	const u8 *m = net.last_client; /* the REQUEST */

	check(m[4] == 0xab && m[7] == 0x34 && m[10] == 0x80 && inet_same_mac(m + 28, our_mac),
	      "client message: transaction, broadcast flag, card address");
	check(has_option(m, 50) && has_option(m, 54) && !has_option(m, 12) && !has_option(m, 61) &&
		  !has_option(m, 60) && !has_option(m, 81),
	      "REQUEST names address and server; no host name, client id or vendor class");
	check(netstack_ping(&st, gw_ip, 1, 1000, &rtt) == NETSTACK_PING_OK, "ping after DHCP");

	struct {
		int mode;
		enum netstack_dhcp want;
		const char *what;
	} bad[] = {
	    {0, NETSTACK_DHCP_NO_OFFER, "silent server: no offer"},
	    {2, NETSTACK_DHCP_REFUSED, "NAK: refused"},
	    {3, NETSTACK_DHCP_NO_OFFER, "answers to another transaction ignored"},
	    {4, NETSTACK_DHCP_BAD_LEASE, "ACK for another address not used"},
	    {5, NETSTACK_DHCP_BAD_LEASE, "lease without a mask not used"},
	    {6, NETSTACK_DHCP_NO_ACK, "ACK from another server ignored"},
	    {7, NETSTACK_DHCP_NO_OFFER, "answer with a bad UDP checksum ignored"},
	    {8, NETSTACK_DHCP_NO_OFFER, "answer with an option cut off ignored"},
	    {10, NETSTACK_DHCP_NO_OFFER, "answer for another card ignored"},
	};
	for (u32 i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
		fresh_stack(false);
		net.dhcp = bad[i].mode;
		check(netstack_dhcp(&st, 7, 2500) == bad[i].want && !st.has_address, bad[i].what);
	}
	check(net.discovers == 3, "DISCOVER sent again each second while no offer is usable");

	/* A router off the offered network is not used as the gateway. */
	fresh_stack(false);
	net.dhcp = 9;
	check(netstack_dhcp(&st, 7, 2500) == NETSTACK_DHCP_OK && inet_same_ip(st.gateway, zero_ip),
	      "router off the network not used");

	/* An answer nobody asked for is not taken. */
	fresh_stack(false);
	net.dhcp = 1;
	st.dhcp_xid = 7;	   /* even with the right transaction, outside an exchange... */
	st.dhcp_want = DHCP_OFFER; /* ...as an exchange that got no offer leaves it */
	u8 b[DHCP_MSG_SIZE];

	(void)dhcp_put(b, DHCP_DISCOVER, 7, our_mac, NULL, NULL);
	{
		u8 f[NET_FRAME_MAX];
		u8 *ip = f + ETH_HDR_SIZE, *udp = ip + IPV4_HDR_SIZE;

		eth_put(f, our_mac, our_mac, ETH_TYPE_IPV4);
		memcpy(udp + UDP_HDR_SIZE, b, DHCP_MSG_SIZE);
		u32 l =
		    udp_put(udp, zero_ip, bcast, DHCP_CLIENT_PORT, DHCP_SERVER_PORT, DHCP_MSG_SIZE);

		l += ipv4_put(ip, zero_ip, bcast, IP_PROTO_UDP, 1, l);
		network(f, ETH_HDR_SIZE + l); /* the server answers a DISCOVER */
	}
	netstack_poll(&st, NULL, 0, NULL);
	check(!st.has_address && !st.dhcp_got && st.stats.dropped == 1,
	      "DHCP answer outside an exchange dropped");
}

static void test_dns_names(void)
{
	static const char *good[] = {"example.com", "a.b.", "x", "xn--bcher-kva.example",
				     "a-b.c-d.e1"};
	static const char *bad[] = {"",	     ".",	"a..b", "-a.com", "a-.com", "a b.com",
				    "a.b..", "a_b.com", "a.-b", "..",	  "a.b.c-"};
	char longlabel[70], longname[300];

	for (u32 i = 0; i < sizeof(good) / sizeof(good[0]); i++)
		check(dns_name_ok(good[i]), good[i]);
	for (u32 i = 0; i < sizeof(bad) / sizeof(bad[0]); i++)
		check(!dns_name_ok(bad[i]), bad[i]);
	memset(longlabel, 'a', 64);
	longlabel[64] = '\0';
	check(!dns_name_ok(longlabel), "64-byte label refused");
	longlabel[63] = '\0';
	check(dns_name_ok(longlabel), "63-byte label taken");
	/* 63 * 4 + 3 dots = 255 bytes: too long; 253 is the most. */
	for (u32 i = 0; i < 255; i++)
		longname[i] = (i % 64 == 63) ? '.' : 'b';
	longname[255] = '\0';
	check(!dns_name_ok(longname), "255-byte name refused");
	longname[253] = '\0';
	check(dns_name_ok(longname), "253-byte name taken");
	longname[253] = '.';
	longname[254] = '\0';
	check(dns_name_ok(longname), "253 bytes and a last dot taken");

	u8 q[DNS_MSG_MAX];
	u32 n = dns_query_put(q, 0xbeef, "Wyrm.Example.");

	static const u8 want[] = {0xbe, 0xef, 0x01, 0x00, 0,   1,   0,	 0, 0,	 0,
				  0,	0,    4,    'W',  'y', 'r', 'm', 7, 'E', 'x',
				  'a',	'm',  'p',  'l',  'e', 0,   0,	 1, 0,	 1};
	bool same = n == sizeof(want);

	for (u32 i = 0; same && i < n; i++)
		same = q[i] == want[i];
	check(same, "query bytes (recursion asked, one A question, last dot dropped)");
	check(dns_query_put(q, 1, "a..b") == 0, "no query for a bad name");
}

/* A crafted answer to a query for "a.example" (id 7): header, question, then extra
 * bytes. */
static u32 answer(u8 *m, const u8 *extra, u32 extra_len, u16 count)
{
	static const u8 head[] = {0, 7,	  0x81, 0x80, 0,   1,	0,   0,	  0, 0, 0, 0, 1, 'a',
				  7, 'e', 'x',	'a',  'm', 'p', 'l', 'e', 0, 0, 1, 0, 1};

	memcpy(m, head, sizeof(head));
	m[7] = (u8)count;
	memcpy(m + sizeof(head), extra, extra_len);
	return sizeof(head) + extra_len;
}

/* dns_answer_parse on an exact-size copy, so a read past the end is caught by the
 * address sanitizer. */
static enum dns_result parse(const u8 *m, u32 n, u16 id, const char *name, u8 ip[4], u32 *ttl)
{
	u8 *copy = malloc(n);

	memcpy(copy, m, n);
	enum dns_result r = dns_answer_parse(copy, n, id, name, ip, ttl);

	free(copy);
	return r;
}

static void test_dns_answers(void)
{
	u8 m[DNS_MSG_MAX], ip[4];
	u32 ttl, n;
	static const u8 good[] = {0xc0, 12, 0, 1, 0, 1, 0, 0, 0, 9, 0, 4, 1, 2, 3, 4};

	n = answer(m, good, sizeof(good), 1);
	check(parse(m, n, 7, "A.Example.", ip, &ttl) == DNS_OK && ip[0] == 1 && ip[3] == 4 &&
		  ttl == 9,
	      "answer read, case and last dot ignored");
	check(parse(m, n, 8, "a.example", ip, &ttl) == DNS_BAD, "other identifier");
	check(parse(m, n, 7, "b.example", ip, &ttl) == DNS_BAD, "other question");
	check(parse(m, n - 1, 7, "a.example", ip, &ttl) == DNS_FAILED, "record cut off");
	m[2] = 0x01;
	check(parse(m, n, 7, "a.example", ip, &ttl) == DNS_BAD, "a query, not an answer");

	/* A record for another name is not taken. */
	static const u8 other[] = {1, 'b', 0xc0, 14, 0, 1, 0, 1, 0, 0, 0, 9, 0, 4, 1, 2, 3, 4};

	n = answer(m, other, sizeof(other), 1);
	check(parse(m, n, 7, "a.example", ip, &ttl) == DNS_NO_ADDRESS,
	      "record for another name not taken");

	/* Hostile names: a pointer to itself, a pointer forwards, a reserved label type, a
	 * label running past the message. */
	static const u8 loop[] = {0xc0, 27, 0, 1, 0, 1, 0, 0, 0, 9, 0, 4, 1, 2, 3, 4};
	/* The A record's owner points forwards, to a good name in the next record's data. */
	static const u8 fwd[] = {0xc0, 55, 0, 1,    0,	1,   0,	  0,   0,   9,	 0,   4,   1,
				 2,    3,  4, 0xc0, 12, 0,   99,  0,   1,   0,	 0,   0,   0,
				 0,    11, 1, 'a',  7,	'e', 'x', 'a', 'm', 'p', 'l', 'e', 0};
	/* A label of length 64 (type bits 01, reserved), all inside the message. */
	u8 resv[1 + 64 + 1 + 14];

	resv[0] = 0x40;
	memset(resv + 1, 'a', 64);
	resv[65] = 0;
	memcpy(resv + 66, good + 2, 14);
	static const u8 past[] = {40, 'a'};

	n = answer(m, loop, sizeof(loop), 1);
	check(parse(m, n, 7, "a.example", ip, &ttl) == DNS_FAILED, "pointer to itself");
	n = answer(m, fwd, sizeof(fwd), 2);
	check(parse(m, n, 7, "a.example", ip, &ttl) == DNS_FAILED, "pointer forwards");
	n = answer(m, resv, sizeof(resv), 1);
	check(parse(m, n, 7, "a.example", ip, &ttl) == DNS_FAILED, "reserved label");
	n = answer(m, past, sizeof(past), 1);
	check(parse(m, n, 7, "a.example", ip, &ttl) == DNS_FAILED, "label past the end");

	/* A chain of pointers, each pointing back to the one before, kept in the data of a
	 * first record (an unknown type, skipped); the A record's owner is the chain's last
	 * pointer: 41 hops to the question's name, more than the 32 allowed. */
	u8 chain[12 + 80 + 16];
	u32 data = 27 + 12; /* where the chain starts in the message */
	static const u8 rr1[] = {0xc0, 12, 0, 99, 0, 1, 0, 0, 0, 0, 0, 80};
	static const u8 rr2[] = {0, 1, 0, 1, 0, 0, 0, 9, 0, 4, 1, 2, 3, 4};

	memcpy(chain, rr1, 12);
	for (u32 i = 0; i < 40; i++) {
		chain[12 + 2 * i] = 0xc0;
		chain[12 + 2 * i + 1] = (u8)(i == 0 ? 12 : data + 2 * (i - 1));
	}
	chain[92] = 0xc0;
	chain[93] = (u8)(data + 78);
	memcpy(chain + 94, rr2, sizeof(rr2));
	n = answer(m, chain, 94 + sizeof(rr2), 2);
	check(parse(m, n, 7, "a.example", ip, &ttl) == DNS_FAILED,
	      "more than 32 pointers in a name refused");
	/* With 20 links (21 hops) the same answer is read. */
	chain[93] = (u8)(data + 38);
	n = answer(m, chain, 94 + sizeof(rr2), 2);
	check(parse(m, n, 7, "a.example", ip, &ttl) == DNS_OK, "a name through 21 pointers read");
}

static void test_lookup(void)
{
	u8 ip[4];
	struct {
		int mode;
		enum netstack_lookup want;
		const char *what;
	} cases[] = {
	    {1, NETSTACK_LOOKUP_OK, "lookup answered"},
	    {3, NETSTACK_LOOKUP_OK, "lookup through a CNAME"},
	    {2, NETSTACK_LOOKUP_NO_NAME, "no such name"},
	    {4, NETSTACK_LOOKUP_NO_IPV4, "CNAME without an address"},
	    {10, NETSTACK_LOOKUP_FAILED, "server failure"},
	    {9, NETSTACK_LOOKUP_FAILED, "truncated answer"},
	    {0, NETSTACK_LOOKUP_NO_ANSWER, "silent server"},
	    {5, NETSTACK_LOOKUP_NO_ANSWER, "answer with another identifier ignored"},
	    {6, NETSTACK_LOOKUP_NO_ANSWER, "answer to another question ignored"},
	    {7, NETSTACK_LOOKUP_NO_ANSWER, "answer from another port ignored"},
	    {8, NETSTACK_LOOKUP_NO_ANSWER, "answer from another address ignored"},
	};
	for (u32 i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		fresh_stack(true);
		net.dns = cases[i].mode;
		memset(ip, 0, 4);
		enum netstack_lookup r = netstack_lookup_at(&st, gw_ip, DNS_PORT, "wyrm.example",
							    0x1234, 40000, 2500, ip);

		check(r == cases[i].want &&
			  (r != NETSTACK_LOOKUP_OK || (ip[0] == 192 && ip[3] == 44)),
		      cases[i].what);
	}
	check(net.dns_queries == 3, "unanswered query sent again each second");

	fresh_stack(true);
	net.dns = 1;
	check(netstack_lookup(&st, "wyrm.example", 1, 40000, 1000, ip) == NETSTACK_LOOKUP_NO_SERVER,
	      "no DNS server known: nothing asked");
	check(netstack_lookup_at(&st, gw_ip, DNS_PORT, "bad..name", 1, 40000, 1000, ip) ==
		      NETSTACK_LOOKUP_BAD_NAME &&
		  net.dns_queries == 0,
	      "bad name: nothing asked");
	fresh_stack(false);
	check(netstack_lookup_at(&st, gw_ip, DNS_PORT, "wyrm.example", 1, 40000, 1000, ip) ==
		  NETSTACK_LOOKUP_NO_SERVER,
	      "no address: nothing asked");
}

/* An independent TCP checksum (pseudo-header with protocol 6), written into p. */
static void tcp_refix(u8 *p, u32 n, const u8 src[4], const u8 dst[4])
{
	u32 sum = 0;

	p[16] = p[17] = 0;
	for (u32 i = 0; i < 4; i += 2)
		sum += (u32)(src[i] << 8 | src[i + 1]) + (u32)(dst[i] << 8 | dst[i + 1]);
	sum += 6 + n;
	for (u32 i = 0; i < n; i += 2)
		sum += (u32)p[i] << 8 | (i + 1 < n ? p[i + 1] : 0);
	while (sum >> 16)
		sum = (sum & 0xffff) + (sum >> 16);
	sum = ~sum & 0xffff;
	p[16] = (u8)(sum >> 8);
	p[17] = (u8)sum;
}

static void test_parse_ip(void)
{
	u8 ip[4] = {1, 2, 3, 4};

	check(inet_parse_ip("10.0.2.15", ip) && ip[0] == 10 && ip[1] == 0 && ip[2] == 2 &&
		  ip[3] == 15,
	      "10.0.2.15 read");
	check(inet_parse_ip("255.255.255.255", ip) && ip[3] == 255 &&
		  inet_parse_ip("0.0.0.0", ip) && ip[0] == 0,
	      "the largest and smallest addresses read");
	static const char *const bad[] = {
	    "",
	    "10.0.2",
	    "10.0.2.15.1",
	    "10.0.2.256",
	    "10.0.2.015",
	    "10..2.15",
	    ".10.0.2.15",
	    "10.0.2.15.",
	    "10.0.2.1x",
	    "-1.0.0.0",
	    "10.0.2. 15",
	    "1000.0.0.0",
	    "10.0.2.00",
	    "a.b.c.d",
	    "10,0,2,15",
	    "4294967306.0.0.1", /* 2^32 + 10: wraps to 10 if the digits were not limited */
	};
	bool refused = true;

	ip[0] = 7;
	for (u32 i = 0; i < sizeof(bad) / sizeof(bad[0]); i++)
		refused = refused && !inet_parse_ip(bad[i], ip);
	check(refused && ip[0] == 7, "malformed addresses refused, the address unchanged");
}

static void test_tcp_segments(void)
{
	u8 p[128], q[128];
	struct tcp_seg t, out;

	t = (struct tcp_seg){.sport = 49152,
			     .dport = 80,
			     .seq = 0xfffffff0u,
			     .ack = 0,
			     .flags = TCP_SYN,
			     .window = 4096,
			     .mss = 1460};
	u32 n = tcp_put(p, our_ip, gw_ip, &t, NULL, 0);

	check(n == 24 && tcp_parse(our_ip, gw_ip, p, n, &out) && out.sport == 49152 &&
		  out.dport == 80 && out.seq == 0xfffffff0u && out.flags == TCP_SYN &&
		  out.window == 4096 && out.mss == 1460 && out.data_len == 0,
	      "SYN with MSS round trip");
	memcpy(q, p, n);
	tcp_refix(q, n, our_ip, gw_ip);
	check(q[16] == p[16] && q[17] == p[17], "TCP checksum matches an independent sum");
	check(!tcp_parse(our_ip, other_ip, p, n, &out), "TCP checksum covers the addresses");

	t = (struct tcp_seg){.sport = 49152,
			     .dport = 80,
			     .seq = 7,
			     .ack = 9,
			     .flags = TCP_ACK | TCP_PSH,
			     .window = 512};
	n = tcp_put(p, our_ip, gw_ip, &t, (const u8 *)"hello", 5);
	check(n == 25 && tcp_parse(our_ip, gw_ip, p, n, &out) && out.data_len == 5 &&
		  out.data[4] == 'o' && out.mss == 0 && out.ack == 9,
	      "data segment round trip (odd length)");
	check(!tcp_parse(our_ip, gw_ip, p, n - 1, &out), "TCP length is the IP data length");
	p[22] ^= 1;
	check(!tcp_parse(our_ip, gw_ip, p, n, &out), "TCP with a changed byte refused");
	p[22] ^= 1;
	check(!tcp_parse(our_ip, gw_ip, p, 19, &out), "shorter than a TCP header refused");

	struct {
		u32 at;
		u8 value;
		const char *what;
	} bad[] = {
	    {12, 0x40, "TCP header length 16 refused"},
	    {12, 0x70, "TCP header length past the segment refused"},
	    {13, TCP_SYN | TCP_FIN, "SYN with FIN refused"},
	    {13, TCP_SYN | TCP_RST, "SYN with RST refused"},
	};
	for (u32 i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
		memcpy(q, p, n);
		q[bad[i].at] = bad[i].value;
		tcp_refix(q, n, our_ip, gw_ip);
		check(!tcp_parse(our_ip, gw_ip, q, n, &out), bad[i].what);
	}

	/* A header claiming 28 bytes in a 25-byte segment whose last bytes are NOPs: refused
	 * without reading past the segment (an exact-size copy, under the sanitizer). */
	memcpy(q, p, 20);
	memset(q + 20, 1, 5);
	q[12] = 0x70;
	tcp_refix(q, 25, our_ip, gw_ip);
	{
		u8 *exact = malloc(25);

		memcpy(exact, q, 25);
		check(!tcp_parse(our_ip, gw_ip, exact, 25, &out),
		      "header longer than the segment refused");
		free(exact);
	}

	/* Options in a 32-byte header (12 option bytes) before 5 data bytes. */
	struct {
		u8 opt[12];
		bool ok;
		u16 mss;
		const char *what;
	} opts[] = {
	    {{1, 1, 2, 4, 5, 0xb4, 8, 6, 0, 0, 0, 0}, true, 1460, "NOPs, MSS, unknown skipped"},
	    {{0, 2, 3, 0, 0, 0, 0, 0, 0, 0, 0, 0}, true, 0, "END stops the options"},
	    {{2, 3, 5, 0, 0, 0, 0, 0, 0, 0, 0, 0}, false, 0, "MSS of length 3 refused"},
	    {{8, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}, false, 0, "option length 1 refused"},
	    {{1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 8, 10}, false, 0, "option past the header refused"},
	    {{1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 8}, false, 0, "option cut by the header's end"},
	};
	for (u32 i = 0; i < sizeof(opts) / sizeof(opts[0]); i++) {
		memcpy(q, p, 20);
		q[12] = 0x80;
		memcpy(q + 20, opts[i].opt, 12);
		memcpy(q + 32, "hello", 5);
		tcp_refix(q, 37, our_ip, gw_ip);
		bool ok = tcp_parse(our_ip, gw_ip, q, 37, &out);

		check(ok == opts[i].ok && (!ok || (out.mss == opts[i].mss && out.data_len == 5 &&
						   out.data[0] == 'h')),
		      opts[i].what);
	}

	check(tcp_seq_lt(0xfffffff0u, 0x10) && !tcp_seq_lt(0x10, 0xfffffff0u) &&
		  !tcp_seq_lt(5, 5) && tcp_seq_le(5, 5) && tcp_seq_lt(1, 2) &&
		  !tcp_seq_le(4, 0x80000005u) && tcp_seq_lt(0x80000005u, 4),
	      "sequence numbers compared across the wrap");
	t.flags = TCP_SYN;
	t.data_len = 0;
	check(tcp_seg_len(&t) == 1, "SYN counts one");
	t.flags = TCP_FIN | TCP_ACK;
	t.data_len = 5;
	check(tcp_seg_len(&t) == 6, "data and FIN count");

	u32 nx = 0xfffffffeu; /* the window 0xfffffffe .. 7 wraps */

	check(tcp_acceptable(nx, 0, nx, 0) && !tcp_acceptable(nx + 1, 0, nx, 0),
	      "empty segment, closed window: only rcv_nxt");
	check(tcp_acceptable(3, 0, nx, 10) && !tcp_acceptable(8, 0, nx, 10) &&
		  !tcp_acceptable(nx - 1, 0, nx, 10),
	      "empty segment, open window (across the wrap)");
	check(!tcp_acceptable(nx, 1, nx, 0), "data with a closed window refused");
	check(tcp_acceptable(nx - 3, 5, nx, 10) && tcp_acceptable(7, 5, nx, 10) &&
		  !tcp_acceptable(nx - 6, 5, nx, 10) && !tcp_acceptable(8, 5, nx, 10),
	      "data: start or end inside the window (across the wrap)");
}

#define CLIENT_PORT 49200u
#define CLIENT_ISS  0x12345678u

static void fill(u8 *b, u32 n, u32 seed)
{
	for (u32 i = 0; i < n; i++)
		b[i] = (u8)(seed + i * 13u);
}

static bool same_bytes(const u8 *a, const u8 *b, u32 n)
{
	for (u32 i = 0; i < n; i++)
		if (a[i] != b[i])
			return false;
	return true;
}

/* Read n bytes (in as many pieces as come) into b. */
static bool read_all(u8 *b, u32 n)
{
	u32 have = 0, got;

	while (have < n)
		if (netstack_tcp_recv(&st, b + have, n - have, 2000, &got) != NETSTACK_TCP_OK)
			return false;
		else
			have += got;
	return true;
}

/* A stack connected to the pretend echo server. */
static bool connected(u16 mss)
{
	fresh_stack(true);
	net.tcp_mss = mss;
	return netstack_tcp_connect(&st, gw_ip, TCP_ECHO_PORT, CLIENT_PORT, CLIENT_ISS, 5000) ==
	       NETSTACK_TCP_OK;
}

static void test_tcp_connect(void)
{
	u8 out[300], back[300];
	u32 got;

	fresh_stack(false);
	check(netstack_tcp_connect(&st, gw_ip, 7, CLIENT_PORT, 1, 1000) ==
		      NETSTACK_TCP_NO_ADDRESS &&
		  sent == 0,
	      "no TCP connection without an address");
	fresh_stack(true);
	check(netstack_tcp_connect(&st, gw_ip, 0, CLIENT_PORT, 1, 1000) == NETSTACK_TCP_BAD_PORT &&
		  netstack_tcp_connect(&st, gw_ip, 7, 0, 1, 1000) == NETSTACK_TCP_BAD_PORT &&
		  sent == 0,
	      "port 0 refused");
	check(netstack_tcp_send(&st, "x", 1, 100) == NETSTACK_TCP_NOT_OPEN &&
		  netstack_tcp_recv(&st, out, 1, 100, &got) == NETSTACK_TCP_NOT_OPEN &&
		  netstack_tcp_close(&st, 100) == NETSTACK_TCP_NOT_OPEN,
	      "nothing to send, read or close before connecting");

	check(connected(100) && st.tcp.state == NETSTACK_TCP_ESTABLISHED && net.tcp_syns == 1 &&
		  net.syn_mss == NETSTACK_TCP_MSS && st.tcp.snd_mss == 100 &&
		  st.tcp.snd_una == CLIENT_ISS + 1 && st.tcp.rcv_nxt == TCP_SRV_ISS + 1,
	      "connection opened, our MSS told, the server's taken");
	check(netstack_tcp_connect(&st, gw_ip, 7, CLIENT_PORT + 1, 1, 1000) == NETSTACK_TCP_BUSY,
	      "one connection at a time");
	fill(out, sizeof(out), 1);
	check(netstack_tcp_send(&st, out, 250, 5000) == NETSTACK_TCP_OK &&
		  net.tcp_max_data == 100 && net.got_len == 250 && same_bytes(net.got, out, 250),
	      "250 bytes sent in pieces of the server's MSS");
	check(read_all(back, 250) && same_bytes(back, out, 250) && st.tcp.rx_len == 0,
	      "the echo read back in order (server numbers across the wrap)");
	check(netstack_tcp_close(&st, 5000) == NETSTACK_TCP_OK &&
		  st.tcp.state == NETSTACK_TCP_TIME_WAIT && net.tcp_fins == 1,
	      "closed: our FIN acknowledged, the server's taken");
	u32 acks = net.tcp_acks;

	tcp_in(gw_ip, TCP_ECHO_PORT, CLIENT_PORT, TCP_FIN | TCP_ACK, net.srv_nxt - 1, net.cli_nxt,
	       4096, 0, NULL, 0);
	netstack_poll(&st, NULL, 0, NULL);
	check(net.tcp_acks == acks + 1 && st.tcp.state == NETSTACK_TCP_TIME_WAIT,
	      "TIME-WAIT acknowledges the server's FIN sent again");
	check(netstack_tcp_connect(&st, gw_ip, TCP_ECHO_PORT, CLIENT_PORT + 1, 99, 5000) ==
		  NETSTACK_TCP_OK,
	      "a new connection replaces TIME-WAIT");

	fresh_stack(true);
	check(netstack_tcp_connect(&st, gw_ip, 9, CLIENT_PORT, 1, 5000) == NETSTACK_TCP_REFUSED &&
		  st.tcp.state == NETSTACK_TCP_CLOSED,
	      "a closed port refuses");
	check(netstack_tcp_connect(&st, far_ip, 9, CLIENT_PORT, 1, 5000) == NETSTACK_TCP_REFUSED,
	      "far address reached through the gateway");

	fresh_stack(true);
	net.tcp = 1;
	check(netstack_tcp_connect(&st, gw_ip, 7, CLIENT_PORT, 5, 5000) == NETSTACK_TCP_TIMEOUT &&
		  net.tcp_syns == 3 && st.tcp.state == NETSTACK_TCP_CLOSED,
	      "silent server: SYN sent at 0, 1 and 3 seconds (doubling), then timed out");
	u64 unasked = st.stats.tcp_unasked;

	tcp_in(gw_ip, 7, CLIENT_PORT, TCP_SYN | TCP_ACK, 1, 6, 4096, 0, NULL, 0);
	netstack_poll(&st, NULL, 0, NULL);
	check(st.stats.tcp_unasked == unasked + 1 && st.tcp.state == NETSTACK_TCP_CLOSED,
	      "a SYN-ACK after the timeout not taken");

	fresh_stack(true);
	net.tcp = 2;
	check(netstack_tcp_connect(&st, gw_ip, 7, CLIENT_PORT, 5, 2500) == NETSTACK_TCP_TIMEOUT &&
		  net.tcp_rsts >= 1,
	      "a SYN-ACK for another SYN answered with a reset, never taken");

	fresh_stack(true);
	net.tcp = 6;
	check(netstack_tcp_connect(&st, gw_ip, 7, CLIENT_PORT, 5, 2500) == NETSTACK_TCP_TIMEOUT,
	      "a reset without ACK does not refuse a SYN");

	check(connected(9000) && st.tcp.snd_mss == NETSTACK_TCP_MSS,
	      "a server MSS larger than a frame capped at ours");

	fresh_stack(true);
	net.tcp_drop = 1;
	check(netstack_tcp_connect(&st, gw_ip, 7, CLIENT_PORT, 5, 5000) == NETSTACK_TCP_OK &&
		  net.tcp_syns == 2,
	      "a lost SYN sent again");
}

static void test_tcp_transfer(void)
{
	u8 out[100], back[100];
	u32 got;

	check(connected(0) && st.tcp.snd_mss == NETSTACK_TCP_DEFAULT_MSS,
	      "no MSS option: 536 assumed");
	net.tcp_drop = 1;
	fill(out, 50, 7);
	check(netstack_tcp_send(&st, out, 50, 5000) == NETSTACK_TCP_OK &&
		  st.stats.tcp_resent == 1 && net.got_len == 50 && same_bytes(net.got, out, 50),
	      "a lost segment sent again, taken once");
	check(read_all(back, 50) && same_bytes(back, out, 50), "its echo read");

	/* A window of 30: no segment larger. */
	check(connected(100), "connected again");
	net.tcp_wnd = 30;
	tcp_in(gw_ip, 7, CLIENT_PORT, TCP_ACK, net.srv_nxt, net.cli_nxt, 30, 0, NULL, 0);
	netstack_poll(&st, NULL, 0, NULL);
	check(netstack_tcp_send(&st, out, 100, 5000) == NETSTACK_TCP_OK && net.tcp_max_data == 30 &&
		  net.got_len == 100 && same_bytes(net.got, out, 100),
	      "segments no larger than the server's window");

	/* The server takes only 30 bytes of each segment without saying so first: the rest is
	 * sent again from its first unacknowledged byte. */
	check(connected(100), "connected again");
	net.tcp_wnd = 30;
	check(netstack_tcp_send(&st, out, 100, 9000) == NETSTACK_TCP_OK && net.got_len == 100 &&
		  same_bytes(net.got, out, 100) && net.tcp_max_data == 100,
	      "a partly acknowledged segment sent again from the first byte missing");

	/* A closed window: probed one byte at a time until it opens. */
	check(connected(100), "connected again");
	tcp_in(gw_ip, 7, CLIENT_PORT, TCP_ACK, net.srv_nxt, net.cli_nxt, 0, 0, NULL, 0);
	netstack_poll(&st, NULL, 0, NULL);
	check(st.tcp.snd_wnd == 0, "closed window taken");
	check(netstack_tcp_send(&st, out, 5, 5000) == NETSTACK_TCP_OK && net.tcp_first_data == 1 &&
		  net.got_len == 5,
	      "closed window probed with one byte");

	/* The server closes first. */
	check(connected(100), "connected again");
	net.tcp = 3;
	check(netstack_tcp_send(&st, out, 10, 5000) == NETSTACK_TCP_OK && read_all(back, 10) &&
		  same_bytes(back, out, 10),
	      "echo before the server closes");
	check(netstack_tcp_recv(&st, back, 10, 2000, &got) == NETSTACK_TCP_NOT_OPEN && got == 0 &&
		  st.tcp.state == NETSTACK_TCP_CLOSE_WAIT,
	      "the server's FIN ends the reading");
	check(netstack_tcp_send(&st, out, 4, 5000) == NETSTACK_TCP_OK && net.got_len == 14,
	      "still sending after the server closed");
	check(netstack_tcp_close(&st, 5000) == NETSTACK_TCP_OK &&
		  st.tcp.state == NETSTACK_TCP_CLOSED,
	      "closed after the server (LAST-ACK)");

	/* The server never sends its FIN. */
	check(connected(100), "connected again");
	net.tcp = 5;
	check(netstack_tcp_close(&st, 3000) == NETSTACK_TCP_TIMEOUT &&
		  st.tcp.state == NETSTACK_TCP_CLOSED && net.tcp_rsts == 1,
	      "no FIN from the server: reset after the wait");

	/* A silent server while sending. */
	check(connected(100), "connected again");
	net.tcp = 1;
	check(netstack_tcp_send(&st, out, 10, 4000) == NETSTACK_TCP_TIMEOUT &&
		  st.tcp.state == NETSTACK_TCP_CLOSED && net.tcp_rsts == 1 &&
		  st.stats.tcp_resent == 2,
	      "unacknowledged data sent again at 1 and 3 seconds, then reset");
	check(netstack_tcp_recv(&st, back, 1, 100, &got) == NETSTACK_TCP_NOT_OPEN,
	      "nothing to read after the timeout");
}

static void test_tcp_hostile(void)
{
	u8 data[NETSTACK_TCP_MSS], back[NETSTACK_TCP_RX_SIZE];
	u32 got;

	check(connected(100), "connected for the hostile tests");
	net.tcp = 4; /* only acknowledges */
	u32 rn = st.tcp.rcv_nxt, una = st.tcp.snd_una;
	u64 unasked = st.stats.tcp_unasked, challenged = st.stats.tcp_challenged;

	fill(data, sizeof(data), 3);
	tcp_in(gw_ip, 8, CLIENT_PORT, TCP_ACK, rn, una, 4096, 0, data, 10);
	tcp_in(other_ip, 7, CLIENT_PORT, TCP_ACK, rn, una, 4096, 0, data, 10);
	tcp_in(gw_ip, 7, CLIENT_PORT + 1, TCP_ACK, rn, una, 4096, 0, data, 10);
	netstack_poll(&st, NULL, 0, NULL);
	check(st.stats.tcp_unasked == unasked + 3 && st.tcp.rx_len == 0,
	      "segments from another port or address, or to another port, ignored");

	u32 acks = net.tcp_acks;

	tcp_in(gw_ip, 7, CLIENT_PORT, TCP_RST, rn + 1, 0, 0, 0, NULL, 0);
	tcp_in(gw_ip, 7, CLIENT_PORT, TCP_SYN, rn + 2, 0, 4096, 0, NULL, 0);
	netstack_poll(&st, NULL, 0, NULL);
	check(st.tcp.state == NETSTACK_TCP_ESTABLISHED &&
		  st.stats.tcp_challenged == challenged + 2 && net.tcp_acks == acks + 2,
	      "a guessed reset or SYN in the window answered with an ACK, not obeyed");
	tcp_in(gw_ip, 7, CLIENT_PORT, TCP_RST, rn + 100000, 0, 0, 0, NULL, 0);
	netstack_poll(&st, NULL, 0, NULL);
	check(st.tcp.state == NETSTACK_TCP_ESTABLISHED && net.tcp_acks == acks + 2,
	      "a reset outside the window ignored without an answer");

	tcp_in(gw_ip, 7, CLIENT_PORT, TCP_ACK, rn + 5, una, 4096, 0, data, 10);
	tcp_in(gw_ip, 7, CLIENT_PORT, TCP_ACK, rn + NETSTACK_TCP_RX_SIZE, una, 4096, 0, data, 10);
	tcp_in(gw_ip, 7, CLIENT_PORT, TCP_ACK, rn, una + 100, 4096, 0, data, 10);
	tcp_in(gw_ip, 7, CLIENT_PORT, TCP_PSH, rn, 0, 4096, 0, data, 10);
	netstack_poll(&st, NULL, 0, NULL);
	check(st.tcp.rx_len == 0 && st.tcp.rcv_nxt == rn && st.tcp.snd_una == una &&
		  net.tcp_acks == acks + 5,
	      "data out of order, past the window, acknowledging unsent bytes or without ACK: "
	      "not taken");

	tcp_in(gw_ip, 7, CLIENT_PORT, TCP_ACK, rn, una, 4096, 0, data, 10);
	tcp_in(gw_ip, 7, CLIENT_PORT, TCP_ACK, rn, una, 4096, 0, data, 20);
	netstack_poll(&st, NULL, 0, NULL);
	check(st.tcp.rx_len == 20 && st.tcp.rcv_nxt == rn + 20 && read_all(back, 20) &&
		  same_bytes(back, data, 20),
	      "overlapping data taken once, in order");

	tcp_in(gw_ip, 7, CLIENT_PORT, TCP_ACK | TCP_FIN, st.tcp.rcv_nxt + 5, una, 4096, 0, NULL, 0);
	netstack_poll(&st, NULL, 0, NULL);
	check(!st.tcp.peer_fin && st.tcp.state == NETSTACK_TCP_ESTABLISHED,
	      "a FIN before data still missing not taken");

	/* Fill the ring (the last segment 100 bytes longer than the room left, only partly
	 * taken): then nothing more is taken until it is read. */
	rn = st.tcp.rcv_nxt;
	for (u32 i = 0; i * NETSTACK_TCP_MSS < NETSTACK_TCP_RX_SIZE; i++) {
		u32 n = NETSTACK_TCP_RX_SIZE - i * NETSTACK_TCP_MSS;

		tcp_in(gw_ip, 7, CLIENT_PORT, TCP_ACK, rn + i * NETSTACK_TCP_MSS, una, 4096, 0,
		       data, n < NETSTACK_TCP_MSS ? n + 100 : NETSTACK_TCP_MSS);
	}
	tcp_in(gw_ip, 7, CLIENT_PORT, TCP_ACK, rn + NETSTACK_TCP_RX_SIZE, una, 4096, 0, data, 1);
	netstack_poll(&st, NULL, 0, NULL);
	check(st.tcp.rx_len == NETSTACK_TCP_RX_SIZE && st.tcp.wnd_sent == 0 &&
		  st.tcp.rcv_nxt == rn + NETSTACK_TCP_RX_SIZE,
	      "a full ring closes the window and takes no more");
	acks = net.tcp_acks;
	check(netstack_tcp_recv(&st, back, 2000, 100, &got) == NETSTACK_TCP_OK && got == 2000 &&
		  same_bytes(back, data, NETSTACK_TCP_MSS) && net.tcp_acks == acks + 1 &&
		  st.tcp.wnd_sent == 2000,
	      "reading opens the window and tells the server");
	check(netstack_tcp_recv(&st, back, sizeof(back), 100, &got) == NETSTACK_TCP_OK &&
		  got == NETSTACK_TCP_RX_SIZE - 2000,
	      "the rest of the ring read across its end");

	/* A bad checksum is not a segment. */
	unasked = st.stats.tcp_unasked;
	tcp_in(gw_ip, 7, CLIENT_PORT, TCP_RST, st.tcp.rcv_nxt, 0, 0, 0, NULL, 0);
	inbox[(in_tail - 1) % QUEUE].b[ETH_HDR_SIZE + IPV4_HDR_SIZE + 16] ^= 1;
	netstack_poll(&st, NULL, 0, NULL);
	check(st.stats.tcp_unasked == unasked + 1 && st.tcp.state == NETSTACK_TCP_ESTABLISHED,
	      "a reset with a bad checksum ignored");

	tcp_in(gw_ip, 7, CLIENT_PORT, TCP_RST, st.tcp.rcv_nxt, 0, 0, 0, NULL, 0);
	netstack_poll(&st, NULL, 0, NULL);
	check(st.tcp.state == NETSTACK_TCP_CLOSED &&
		  netstack_tcp_recv(&st, back, 1, 100, &got) == NETSTACK_TCP_RESET &&
		  netstack_tcp_send(&st, data, 1, 100) == NETSTACK_TCP_RESET,
	      "a reset at the exact next number closes the connection");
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
	test_udp();
	test_dhcp();
	test_dns_names();
	test_dns_answers();
	test_lookup();
	test_parse_ip();
	test_tcp_segments();
	test_tcp_connect();
	test_tcp_transfer();
	test_tcp_hostile();
	if (failures) {
		printf("netstack: %d check(s) failed\n", failures);
		return 1;
	}
	puts("netstack: all checks passed");
	return 0;
}
