/*
 * Project: Wyrm OS
 * Date: 2026-12-31
 * Authors: kwan, oda, sokpheng001
 *
 * Internet packets: Ethernet (IEEE 802.3 header), ARP (RFC 826), IPv4 (RFC 791), ICMP
 * echo (RFC 792) and the Internet checksum (RFC 1071), built and checked byte by byte
 * (no casts to packed structures, so no alignment or byte-order assumptions).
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

u16 inet_checksum(const void *data, u32 len)
{
	const u8 *p = data;
	u32 sum = 0;

	for (; len >= 2; p += 2, len -= 2)
		sum += get16(p);
	if (len)
		sum += (u32)p[0] << 8;
	/* Fold the carries back in (twice covers any 32-bit sum of 16-bit words). */
	sum = (sum & 0xffffu) + (sum >> 16);
	sum = (sum & 0xffffu) + (sum >> 16);
	return (u16)~sum;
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
