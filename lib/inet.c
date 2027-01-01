/*
 * Project: Wyrm OS
 * Date: 2026-12-31
 * Authors: kwan, oda, sokpheng001
 *
 * Internet packets: Ethernet (IEEE 802.3 header), ARP (RFC 826), IPv4 (RFC 791), ICMP
 * echo (RFC 792), UDP (RFC 768) and the Internet checksum (RFC 1071), built and checked byte by
 * byte (no casts to packed structures, so no alignment or byte-order assumptions).
 */

#include "lib/inet.h"
#include "lib/string.h"

#define ARP_HW_ETH     1u
#define IPV4_VERSION   4u
#define IPV4_FLAG_DF   0x4000u
#define IPV4_FLAG_MF   0x2000u
#define IPV4_FRAG_MASK 0x1fffu
#define IPV4_HDR_MAX   60u

static u32 get16(const u8 *p)
{
	return (u32)p[0] << 8 | p[1];
}

static void put16(u8 *p, u32 v)
{
	p[0] = (u8)(v >> 8);
	p[1] = (u8)v;
}

/* The ones' complement sum of len bytes added to sum, not yet folded (RFC 1071). Fine
 * for any packet here: 0xffff * 32768 words still fits in 32 bits. */
static u32 add_words(u32 sum, const u8 *p, u32 len)
{
	for (; len >= 2; p += 2, len -= 2)
		sum += get16(p);
	if (len)
		sum += (u32)p[0] << 8;
	return sum;
}

static u16 fold(u32 sum)
{
	/* Fold the carries back in (twice covers any 32-bit sum of 16-bit words). */
	sum = (sum & 0xffffu) + (sum >> 16);
	sum = (sum & 0xffffu) + (sum >> 16);
	return (u16)~sum;
}

u16 inet_checksum(const void *data, u32 len)
{
	return fold(add_words(0, data, len));
}

/* The checksum of a UDP or TCP packet: the pseudo-header (addresses, protocol, length),
 * then the packet (RFC 768, RFC 9293 3.1). */
static u16 pseudo_checksum(const u8 src[4], const u8 dst[4], u32 proto, const u8 *p, u32 len)
{
	u32 sum = add_words(0, src, INET_IP_SIZE);

	sum = add_words(sum, dst, INET_IP_SIZE);
	sum += proto + len;
	return fold(add_words(sum, p, len));
}

bool inet_same_ip(const u8 *a, const u8 *b)
{
	return a[0] == b[0] && a[1] == b[1] && a[2] == b[2] && a[3] == b[3];
}

bool inet_same_mac(const u8 *a, const u8 *b)
{
	for (u32 i = 0; i < INET_MAC_SIZE; i++)
		if (a[i] != b[i])
			return false;
	return true;
}

bool inet_next_hop(const u8 ip[4], const u8 mask[4], const u8 gateway[4], const u8 dst[4],
		   u8 hop[4])
{
	bool local = true, have_gateway = false;

	for (u32 i = 0; i < INET_IP_SIZE; i++) {
		local &= (ip[i] & mask[i]) == (dst[i] & mask[i]);
		have_gateway |= gateway[i] != 0;
	}
	if (!local && !have_gateway)
		return false;
	memcpy(hop, local ? dst : gateway, INET_IP_SIZE);
	return true;
}

bool inet_parse_ip(const char *text, u8 ip[4])
{
	u8 out[INET_IP_SIZE];
	const char *p = text;

	for (u32 part = 0; part < INET_IP_SIZE; part++) {
		u32 v = 0, digits = 0;

		if (part > 0 && *p++ != '.')
			return false;
		for (; *p >= '0' && *p <= '9'; p++, digits++) {
			if (digits == 3 || (digits == 1 && v == 0))
				return false; /* more than three digits, or a leading zero */
			v = v * 10u + (u32)(*p - '0');
		}
		if (digits == 0 || v > 255)
			return false;
		out[part] = (u8)v;
	}
	if (*p != '\0')
		return false;
	memcpy(ip, out, INET_IP_SIZE);
	return true;
}

bool eth_parse(const u8 *f, u32 n, struct eth_hdr *h)
{
	if (n < ETH_HDR_SIZE)
		return false;
	memcpy(h->dst, f, INET_MAC_SIZE);
	memcpy(h->src, f + 6, INET_MAC_SIZE);
	h->type = (u16)get16(f + 12);
	return true;
}

void eth_put(u8 *f, const u8 dst[6], const u8 src[6], u16 type)
{
	memcpy(f, dst, INET_MAC_SIZE);
	memcpy(f + 6, src, INET_MAC_SIZE);
	put16(f + 12, type);
}

bool arp_parse(const u8 *p, u32 n, struct arp_msg *m)
{
	if (n < ARP_SIZE || get16(p) != ARP_HW_ETH || get16(p + 2) != ETH_TYPE_IPV4 ||
	    p[4] != INET_MAC_SIZE || p[5] != INET_IP_SIZE)
		return false;
	m->op = (u16)get16(p + 6);
	if (m->op != ARP_REQUEST && m->op != ARP_REPLY)
		return false;
	memcpy(m->sha, p + 8, INET_MAC_SIZE);
	memcpy(m->spa, p + 14, INET_IP_SIZE);
	memcpy(m->tha, p + 18, INET_MAC_SIZE);
	memcpy(m->tpa, p + 24, INET_IP_SIZE);
	return true;
}

void arp_put(u8 *p, const struct arp_msg *m)
{
	put16(p, ARP_HW_ETH);
	put16(p + 2, ETH_TYPE_IPV4);
	p[4] = INET_MAC_SIZE;
	p[5] = INET_IP_SIZE;
	put16(p + 6, m->op);
	memcpy(p + 8, m->sha, INET_MAC_SIZE);
	memcpy(p + 14, m->spa, INET_IP_SIZE);
	memcpy(p + 18, m->tha, INET_MAC_SIZE);
	memcpy(p + 24, m->tpa, INET_IP_SIZE);
}

bool ipv4_parse(const u8 *p, u32 n, struct ipv4_hdr *h)
{
	if (n < IPV4_HDR_SIZE || p[0] >> 4 != IPV4_VERSION)
		return false;
	u32 hdr_len = (p[0] & 0xfu) * 4u, total = get16(p + 2), frag = get16(p + 6);

	if (hdr_len < IPV4_HDR_SIZE || hdr_len > IPV4_HDR_MAX || total < hdr_len || total > n ||
	    inet_checksum(p, hdr_len) != 0 || (frag & (IPV4_FLAG_MF | IPV4_FRAG_MASK)))
		return false;
	h->id = (u16)get16(p + 4);
	h->ttl = p[8];
	h->proto = p[9];
	memcpy(h->src, p + 12, INET_IP_SIZE);
	memcpy(h->dst, p + 16, INET_IP_SIZE);
	h->hdr_len = hdr_len;
	h->data_len = total - hdr_len;
	return true;
}

u32 ipv4_put(u8 *p, const u8 src[4], const u8 dst[4], u8 proto, u16 id, u32 data_len)
{
	if (data_len > IPV4_MAX_TOTAL - IPV4_HDR_SIZE)
		return 0;
	p[0] = IPV4_VERSION << 4 | IPV4_HDR_SIZE / 4;
	p[1] = 0; /* no service type */
	put16(p + 2, IPV4_HDR_SIZE + data_len);
	put16(p + 4, id);
	put16(p + 6, IPV4_FLAG_DF);
	p[8] = IPV4_TTL;
	p[9] = proto;
	put16(p + 10, 0);
	memcpy(p + 12, src, INET_IP_SIZE);
	memcpy(p + 16, dst, INET_IP_SIZE);
	put16(p + 10, inet_checksum(p, IPV4_HDR_SIZE));
	return IPV4_HDR_SIZE;
}

bool icmp_echo_parse(const u8 *p, u32 n, struct icmp_echo *e)
{
	if (n < ICMP_HDR_SIZE || (p[0] != ICMP_ECHO_REQUEST && p[0] != ICMP_ECHO_REPLY) ||
	    p[1] != 0 || inet_checksum(p, n) != 0)
		return false;
	e->type = p[0];
	e->id = (u16)get16(p + 4);
	e->seq = (u16)get16(p + 6);
	e->data = p + ICMP_HDR_SIZE;
	e->data_len = n - ICMP_HDR_SIZE;
	return true;
}

u32 icmp_echo_put(u8 *p, u8 type, u16 id, u16 seq, const u8 *data, u32 len)
{
	p[0] = type;
	p[1] = 0;
	put16(p + 2, 0);
	put16(p + 4, id);
	put16(p + 6, seq);
	if (len)
		memcpy(p + ICMP_HDR_SIZE, data, len);
	put16(p + 2, inet_checksum(p, ICMP_HDR_SIZE + len));
	return ICMP_HDR_SIZE + len;
}

bool udp_parse(const u8 src[4], const u8 dst[4], const u8 *p, u32 n, struct udp_hdr *u)
{
	if (n < UDP_HDR_SIZE)
		return false;
	u32 len = get16(p + 4);

	if (len < UDP_HDR_SIZE || len > n ||
	    (get16(p + 6) != 0 && pseudo_checksum(src, dst, IP_PROTO_UDP, p, len)))
		return false;
	u->sport = (u16)get16(p);
	u->dport = (u16)get16(p + 2);
	u->data = p + UDP_HDR_SIZE;
	u->data_len = len - UDP_HDR_SIZE;
	return true;
}

u32 udp_put(u8 *p, const u8 src[4], const u8 dst[4], u16 sport, u16 dport, u32 len)
{
	u32 total = UDP_HDR_SIZE + len;

	put16(p, sport);
	put16(p + 2, dport);
	put16(p + 4, total);
	put16(p + 6, 0);
	u16 c = pseudo_checksum(src, dst, IP_PROTO_UDP, p, total);

	put16(p + 6, c ? c : 0xffffu);
	return total;
}

#define TCP_OPT_END 0u
#define TCP_OPT_NOP 1u
#define TCP_OPT_MSS 2u

static u32 get32(const u8 *p)
{
	return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3];
}

static void put32(u8 *p, u32 v)
{
	p[0] = (u8)(v >> 24);
	p[1] = (u8)(v >> 16);
	p[2] = (u8)(v >> 8);
	p[3] = (u8)v;
}

bool tcp_parse(const u8 src[4], const u8 dst[4], const u8 *p, u32 n, struct tcp_seg *t)
{
	if (n < TCP_HDR_SIZE)
		return false;
	u32 hdr = (u32)(p[12] >> 4) * 4u;
	u8 flags = p[13];

	if (hdr < TCP_HDR_SIZE || hdr > n || pseudo_checksum(src, dst, IP_PROTO_TCP, p, n) != 0 ||
	    ((flags & TCP_SYN) && (flags & (TCP_FIN | TCP_RST))))
		return false;
	t->sport = (u16)get16(p);
	t->dport = (u16)get16(p + 2);
	t->seq = get32(p + 4);
	t->ack = get32(p + 8);
	t->flags = flags;
	t->window = (u16)get16(p + 14);
	t->mss = 0;
	/* Options (RFC 9293 3.2): end, no-operation, or kind, length (2 or more) and data,
	 * all inside the header. */
	for (u32 i = TCP_HDR_SIZE; i < hdr;) {
		u8 kind = p[i];

		if (kind == TCP_OPT_END)
			break;
		if (kind == TCP_OPT_NOP) {
			i++;
			continue;
		}
		if (i + 2 > hdr || p[i + 1] < 2 || i + p[i + 1] > hdr)
			return false;
		if (kind == TCP_OPT_MSS) {
			if (p[i + 1] != 4)
				return false;
			t->mss = (u16)get16(p + i + 2);
		}
		i += p[i + 1];
	}
	t->data = p + hdr;
	t->data_len = n - hdr;
	return true;
}

u32 tcp_put(u8 *p, const u8 src[4], const u8 dst[4], const struct tcp_seg *t, const u8 *data,
	    u32 len)
{
	u32 hdr = t->mss ? TCP_HDR_SIZE + 4u : TCP_HDR_SIZE;

	put16(p, t->sport);
	put16(p + 2, t->dport);
	put32(p + 4, t->seq);
	put32(p + 8, t->ack);
	p[12] = (u8)(hdr / 4u << 4);
	p[13] = t->flags;
	put16(p + 14, t->window);
	put16(p + 16, 0);
	put16(p + 18, 0); /* no urgent data */
	if (t->mss) {
		p[20] = TCP_OPT_MSS;
		p[21] = 4;
		put16(p + 22, t->mss);
	}
	if (len)
		memcpy(p + hdr, data, len);
	put16(p + 16, pseudo_checksum(src, dst, IP_PROTO_TCP, p, hdr + len));
	return hdr + len;
}

bool tcp_seq_lt(u32 a, u32 b)
{
	return (u32)(a - b) >= 0x80000000u;
}

bool tcp_seq_le(u32 a, u32 b)
{
	return a == b || tcp_seq_lt(a, b);
}

u32 tcp_seg_len(const struct tcp_seg *t)
{
	return t->data_len + ((t->flags & TCP_SYN) ? 1u : 0u) + ((t->flags & TCP_FIN) ? 1u : 0u);
}

/* Whether rcv_nxt <= x < rcv_nxt + wnd, counted from rcv_nxt so it holds across the
 * wrap. */
static bool in_window(u32 x, u32 rcv_nxt, u32 wnd)
{
	return x - rcv_nxt < wnd;
}

bool tcp_acceptable(u32 seq, u32 len, u32 rcv_nxt, u32 wnd)
{
	if (len == 0)
		return wnd == 0 ? seq == rcv_nxt : in_window(seq, rcv_nxt, wnd);
	if (wnd == 0)
		return false;
	return in_window(seq, rcv_nxt, wnd) || in_window(seq + len - 1u, rcv_nxt, wnd);
}
