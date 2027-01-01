/*
 * Project: Wyrm OS
 * Date: 2026-12-31
 * Authors: kwan, oda, sokpheng001
 *
 * Internet packets (lib/inet.c): the Ethernet header (IEEE 802.3), ARP for IPv4 over
 * Ethernet (RFC 826), the IPv4 header (RFC 791), ICMP echo messages (RFC 792), UDP
 * datagrams (RFC 768) and TCP segments (RFC 9293), with
 * the Internet checksum (RFC 1071). Only building and checking: no state. Everything is
 * in network byte order (big-endian) on the wire; the structures here hold plain values.
 */

#ifndef WYRM_LIB_INET_H
#define WYRM_LIB_INET_H

#include "types.h"

#ifndef __ASSEMBLY__

#define INET_MAC_SIZE 6u
#define INET_IP_SIZE  4u

#define ETH_HDR_SIZE  14u
#define ETH_TYPE_IPV4 0x0800u
#define ETH_TYPE_ARP  0x0806u

#define ARP_SIZE    28u /* an IPv4-over-Ethernet ARP packet */
#define ARP_REQUEST 1u
#define ARP_REPLY   2u

#define IPV4_HDR_SIZE  20u   /* without options; longer received headers are accepted */
#define IPV4_MAX_TOTAL 1500u /* the most an Ethernet frame carries */
#define IPV4_TTL       64u
#define IP_PROTO_ICMP  1u
#define IP_PROTO_TCP   6u

#define IP_PROTO_UDP 17u

#define UDP_HDR_SIZE 8u

#define TCP_HDR_SIZE 20u /* without options; 24 with the MSS option */
#define TCP_HDR_MAX  60u
#define TCP_FIN	     0x01u
#define TCP_SYN	     0x02u
#define TCP_RST	     0x04u
#define TCP_PSH	     0x08u
#define TCP_ACK	     0x10u

#define ICMP_HDR_SIZE	  8u
#define ICMP_ECHO_REPLY	  0u
#define ICMP_ECHO_REQUEST 8u

struct eth_hdr {
	u8 dst[INET_MAC_SIZE];
	u8 src[INET_MAC_SIZE];
	u16 type;
};

struct arp_msg {
	u16 op;					  /* ARP_REQUEST or ARP_REPLY */
	u8 sha[INET_MAC_SIZE], spa[INET_IP_SIZE]; /* the sender's addresses */
	u8 tha[INET_MAC_SIZE], tpa[INET_IP_SIZE]; /* the target's */
};

struct ipv4_hdr {
	u8 src[INET_IP_SIZE], dst[INET_IP_SIZE];
	u8 proto, ttl;
	u16 id;
	u32 hdr_len;  /* bytes, options included */
	u32 data_len; /* bytes after the header (total length less hdr_len) */
};

struct udp_hdr {
	u16 sport, dport;
	const u8 *data; /* the bytes after the header, inside the packet given */
	u32 data_len;
};

struct tcp_seg {
	u16 sport, dport;
	u32 seq, ack;
	u8 flags; /* TCP_FIN ... TCP_ACK (URG and the rest kept but unused) */
	u16 window;
	u16 mss;	/* the maximum segment size option, or 0 if absent */
	const u8 *data; /* the bytes after the header, inside the segment given */
	u32 data_len;
};

struct icmp_echo {
	u8 type; /* ICMP_ECHO_REQUEST or ICMP_ECHO_REPLY */
	u16 id, seq;
	const u8 *data; /* the bytes after the header, inside the packet given */
	u32 data_len;
};

/* The Internet checksum of len bytes (RFC 1071): the ones' complement of the ones'
 * complement sum of the big-endian 16-bit words, an odd last byte padded with zero.
 * Stored big-endian in a header it makes the checksum over that header come out 0. */
u16 inet_checksum(const void *data, u32 len);

/* Whether a and b are the same IPv4 address, or the same Ethernet address. */
bool inet_same_ip(const u8 *a, const u8 *b);
bool inet_same_mac(const u8 *a, const u8 *b);

/* The address to send to for dst: dst itself if it is on our network (ip and mask),
 * otherwise the gateway. False if dst is off our network and there is no gateway (an
 * all-zero one). */
bool inet_next_hop(const u8 ip[4], const u8 mask[4], const u8 gateway[4], const u8 dst[4],
		   u8 hop[4]);

/* Read a dotted IPv4 address ("10.0.2.15", NUL-terminated) into ip: exactly four
 * decimal parts of 0 to 255, without signs, spaces or leading zeros ("010" could mean
 * octal elsewhere). False (ip unchanged) otherwise. */
bool inet_parse_ip(const char *text, u8 ip[4]);

/* Read the Ethernet header of frame f (n bytes); false if n is shorter than one. */
bool eth_parse(const u8 *f, u32 n, struct eth_hdr *h);
/* Write an Ethernet header at f (ETH_HDR_SIZE bytes). */
void eth_put(u8 *f, const u8 dst[6], const u8 src[6], u16 type);

/* Read the ARP packet at p (n bytes): false unless it is Ethernet (1) and IPv4 (0x0800)
 * with 6- and 4-byte addresses, and a request or a reply. */
bool arp_parse(const u8 *p, u32 n, struct arp_msg *m);
/* Write m at p (ARP_SIZE bytes). */
void arp_put(u8 *p, const struct arp_msg *m);

/* Read the IPv4 header at p (n bytes): false unless it is version 4, its header length
 * is 20 to 60 bytes and its total length lies between that and n, its checksum is right,
 * and it is a whole packet (not a fragment: no more-fragments flag, offset 0). Bytes
 * after the total length (Ethernet padding) are ignored. */
bool ipv4_parse(const u8 *p, u32 n, struct ipv4_hdr *h);
/* Write a 20-byte IPv4 header at p for data_len bytes of protocol proto (TTL 64, don't
 * fragment, the checksum filled in): IPV4_HDR_SIZE, or 0 if the packet would be longer
 * than IPV4_MAX_TOTAL. */
u32 ipv4_put(u8 *p, const u8 src[4], const u8 dst[4], u8 proto, u16 id, u32 data_len);

/* Read the ICMP echo message at p (n bytes, the whole IPv4 data): false unless it is an
 * echo request or reply with code 0 and its checksum is right. */
bool icmp_echo_parse(const u8 *p, u32 n, struct icmp_echo *e);
/* Write an echo message at p with len data bytes (copied from data), the checksum
 * filled in: its length (ICMP_HDR_SIZE + len). */
u32 icmp_echo_put(u8 *p, u8 type, u16 id, u16 seq, const u8 *data, u32 len);

/* Read the UDP datagram at p (n bytes, the whole IPv4 data) sent from src to dst (RFC
 * 768): false unless its length is 8 to n bytes and its checksum, over the pseudo-header
 * too, is right or absent (0: allowed in IPv4). Bytes after its length are ignored. */
bool udp_parse(const u8 src[4], const u8 dst[4], const u8 *p, u32 n, struct udp_hdr *u);
/* Write a UDP header at p for the len data bytes already at p + UDP_HDR_SIZE, with its
 * checksum (never 0: a sum of 0 is sent as ffff): its length (UDP_HDR_SIZE + len). */
u32 udp_put(u8 *p, const u8 src[4], const u8 dst[4], u16 sport, u16 dport, u32 len);

/* Read the TCP segment at p, exactly n bytes (the IPv4 data length: TCP has no length
 * field of its own), sent from src to dst: false unless its header is 20 to 60 bytes
 * and fits, its checksum over the pseudo-header is right, its options are well formed
 * (each inside the header; MSS exactly 4 bytes), and it does not ask for SYN together
 * with FIN or RST. */
bool tcp_parse(const u8 src[4], const u8 dst[4], const u8 *p, u32 n, struct tcp_seg *t);

/* Write a TCP segment at p from src to dst with len data bytes (copied from data; they
 * may not overlap p), an MSS option if mss is not 0, and the checksum: its length. */
u32 tcp_put(u8 *p, const u8 src[4], const u8 dst[4], const struct tcp_seg *t, const u8 *data,
	    u32 len);

/* Sequence numbers wrap at 2^32: whether a comes before b (or equals it), as RFC 9293
 * 3.4 compares them (the shorter way round). */
bool tcp_seq_lt(u32 a, u32 b);
bool tcp_seq_le(u32 a, u32 b);

/* The segment length that sequence numbers count: the data, and one each for SYN and
 * FIN. */
u32 tcp_seg_len(const struct tcp_seg *t);

/* Whether a segment starting at seq and counting len sequence numbers is acceptable to
 * a receiver expecting rcv_nxt with window wnd (RFC 9293 3.10.7.4, the four cases). */
bool tcp_acceptable(u32 seq, u32 len, u32 rcv_nxt, u32 wnd);

#endif /* !__ASSEMBLY__ */

#endif /* WYRM_LIB_INET_H */
