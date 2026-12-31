/*
 * Project: Wyrm OS
 * Date: 2026-12-31
 * Authors: kwan, oda, sokpheng001
 *
 * A small IPv4 stack over one network card (lib/netstack.c): its address (given, or
 * from a DHCP server), an ARP table, ping and name lookups (DNS). It is closed by default: with no
 * address it sends and answers nothing; with one it answers only ARP requests for that address
 * (without which nothing can reach it), and never pings. ARP replies are believed only for an
 * address it has just asked about, sent to its own Ethernet address, which keeps a stranger on the
 * network from filling the table with false entries unasked. DHCP answers are taken only while it
 * asks for an address, and only those that carry its own transaction number; a DNS
 * answer only from the server asked, to the random port and identifier it asked from. It
 * opens TCP connections only when asked to (one at a time, as a client: lib/netstack_tcp.c) and
 * listens on no port; segments for no connection are dropped without an answer.
 *
 * The card and the clock are passed in, so the host tests drive the same code with a
 * pretend card (tests/netstack_test.c).
 */

#ifndef WYRM_LIB_NETSTACK_H
#define WYRM_LIB_NETSTACK_H

#include "lib/dhcp.h"
#include "lib/dns.h"
#include "lib/inet.h"
#include "net.h"
#include "types.h"

#ifndef __ASSEMBLY__

#define NETSTACK_ARP_ENTRIES   8u
#define NETSTACK_ARP_KEEP_MS   300000u /* an entry is asked for again after 5 minutes */
#define NETSTACK_ARP_RETRY_MS  1000u   /* a request unanswered this long is sent again */
#define NETSTACK_DHCP_RETRY_MS 1000u   /* a DHCP message unanswered this long is sent again */

#define NETSTACK_TCP_RX_SIZE	 8192u /* bytes received and not yet read, at most */
#define NETSTACK_TCP_MSS	 1460u /* NET_FRAME_MAX less the Ethernet, IPv4 and TCP headers */
#define NETSTACK_TCP_DEFAULT_MSS 536u  /* the peer's, when it sends none (RFC 9293 3.7.1) */
#define NETSTACK_TCP_RTO_MS	 1000u /* first retransmission timeout (RFC 6298 2.1) */
#define NETSTACK_TCP_RTO_MAX_MS	 8000u /* it doubles after each retransmission up to this */

struct netstack_arp {
	u8 ip[INET_IP_SIZE];
	u8 mac[INET_MAC_SIZE];
	u64 at_ms;    /* when it was learnt, or when it was asked for (pending) */
	bool valid;   /* mac is known */
	bool pending; /* asked for, no answer yet */
};

struct netstack_stats {
	u64 received;	    /* frames read from the card */
	u64 dropped;	    /* of those, not for us or not understood */
	u64 arp_answered;   /* ARP requests for our address answered */
	u64 arp_unasked;    /* ARP replies ignored because nothing was asked */
	u64 echo_ignored;   /* ping requests not answered (closed by default) */
	u64 tcp_unasked;    /* TCP segments for no connection of ours, dropped unanswered */
	u64 tcp_challenged; /* resets and SYNs not believed, answered with an ACK (RFC 5961) */
	u64 tcp_resent;	    /* TCP segments sent again */
};

/* TCP connection states (RFC 9293 3.3.2), those a client goes through. */
enum netstack_tcp_state {
	NETSTACK_TCP_CLOSED,
	NETSTACK_TCP_SYN_SENT,
	NETSTACK_TCP_ESTABLISHED,
	NETSTACK_TCP_FIN_WAIT_1,
	NETSTACK_TCP_FIN_WAIT_2,
	NETSTACK_TCP_CLOSE_WAIT,
	NETSTACK_TCP_CLOSING,
	NETSTACK_TCP_LAST_ACK,
	NETSTACK_TCP_TIME_WAIT,
};

/* The one TCP connection (RFC 9293 3.3.1 names the sequence variables). */
struct netstack_tcp {
	enum netstack_tcp_state state;
	u8 ip[INET_IP_SIZE], mac[INET_MAC_SIZE]; /* the peer, and the next hop towards it */
	u16 port, local_port;
	u32 iss, snd_una, snd_nxt, snd_wl1, snd_wl2;
	u32 snd_wnd;  /* the peer's window */
	u32 snd_mss;  /* the largest segment the peer takes */
	u32 rcv_nxt;  /* the next byte expected */
	u32 wnd_sent; /* the window last told to the peer */
	bool fin_sent, peer_fin, refused, reset;
	u8 rx[NETSTACK_TCP_RX_SIZE]; /* received bytes not yet read: a ring */
	u32 rx_start, rx_len;
};

struct netstack {
	const struct net_card *card;
	u64 (*now_ms)(void);
	bool has_address;
	u8 ip[INET_IP_SIZE], mask[INET_IP_SIZE], gateway[INET_IP_SIZE];
	struct netstack_arp arp[NETSTACK_ARP_ENTRIES];
	u16 next_id;		 /* IPv4 identification of the next packet sent */
	u16 ping_id;		 /* echo identifier of this stack's pings */
	u8 frame[NET_FRAME_MAX]; /* the frame being read or built */
	struct netstack_stats stats;
	/* From DHCP: the DNS server, the lease and the server that gave it. */
	bool has_dns;
	u8 dns[INET_IP_SIZE], dhcp_server[INET_IP_SIZE];
	u16 dns_server_port; /* the DNS server's UDP port: DNS_PORT, unless a test changes it */
	u32 lease_s;
	/* While asking for an address: the transaction, the answer wanted and the one got. */
	bool dhcp_wait, dhcp_got;
	u32 dhcp_xid;
	u8 dhcp_want;
	u8 dhcp_chosen[INET_IP_SIZE]; /* the server whose offer was taken */
	struct dhcp_reply dhcp;
	/* While looking up a name: whom it asked, from which port, with which identifier,
	 * and the answer. */
	bool dns_wait, dns_got;
	u8 dns_asked[INET_IP_SIZE];
	u16 dns_asked_port, dns_port, dns_id;
	const char *dns_name;
	enum dns_result dns_result;
	u8 dns_ip[INET_IP_SIZE];
	u32 dns_ttl;
	struct netstack_tcp tcp;
};

/* Start a stack on card with clock now_ms (milliseconds), without an address. */
void netstack_init(struct netstack *s, const struct net_card *card, u64 (*now_ms)(void));

/* Give the stack its address, network mask and gateway (all zero: none); the ARP table
 * is emptied. False if ip is all zero, or all ones, or the mask is not contiguous. */
bool netstack_set_address(struct netstack *s, const u8 ip[4], const u8 mask[4],
			  const u8 gateway[4]);

/* Read and handle every frame waiting on the card: ARP requests for our address are
 * answered, ARP replies we asked for are learnt, echo replies to our pings are counted
 * through *echo (if not NULL: set when the reply to sequence want_seq from want_ip
 * arrives); everything else is dropped. */
void netstack_poll(struct netstack *s, const u8 *want_ip, u16 want_seq, bool *echo);

/* The Ethernet address of the next hop towards ip, asking (and waiting at most wait_ms,
 * handling other frames meanwhile) if it is not known. False if there is no route, no
 * address, or no answer. */
bool netstack_resolve(struct netstack *s, const u8 ip[4], u8 mac[6], u32 wait_ms);

/* Results of netstack_ping. */
enum netstack_ping {
	NETSTACK_PING_OK,
	NETSTACK_PING_NO_ADDRESS, /* the stack has no address */
	NETSTACK_PING_NO_ROUTE,	  /* off our network and no gateway */
	NETSTACK_PING_NO_ARP,	  /* the next hop did not answer ARP */
	NETSTACK_PING_SEND,	  /* the card did not send */
	NETSTACK_PING_TIMEOUT,	  /* no echo reply in time */
};

/* Send one echo request with sequence seq to ip and wait (at most wait_ms in all) for
 * its reply; the time it took goes to *rtt_ms. */
enum netstack_ping netstack_ping(struct netstack *s, const u8 ip[4], u16 seq, u32 wait_ms,
				 u32 *rtt_ms);

/* A short English text for a ping result ("no reply", ...). */
const char *netstack_ping_text(enum netstack_ping r);

/* Results of netstack_dhcp. */
enum netstack_dhcp {
	NETSTACK_DHCP_OK,
	NETSTACK_DHCP_NO_OFFER,	 /* no server offered an address */
	NETSTACK_DHCP_NO_ACK,	 /* the server did not confirm it */
	NETSTACK_DHCP_REFUSED,	 /* the server said no (NAK) */
	NETSTACK_DHCP_BAD_LEASE, /* the confirmed lease cannot be used */
};

/*
 * Ask a DHCP server for an address (RFC 2131: DISCOVER, OFFER, REQUEST, ACK) with
 * transaction number xid (a random one), each message sent again every second while
 * unanswered, waiting at most wait_ms in all. On success the address, mask and gateway
 * are set (a router off the offered network is not used), and the DNS server and lease
 * kept. A lease without a mask, or for another address than offered, is not used.
 */
enum netstack_dhcp netstack_dhcp(struct netstack *s, u32 xid, u32 wait_ms);

/* A short English text for a DHCP result ("no offer", ...). */
const char *netstack_dhcp_text(enum netstack_dhcp r);

/* Results of netstack_lookup. */
enum netstack_lookup {
	NETSTACK_LOOKUP_OK,
	NETSTACK_LOOKUP_BAD_NAME,  /* not a host name (dns_name_ok) */
	NETSTACK_LOOKUP_NO_SERVER, /* no address, or no DNS server known */
	NETSTACK_LOOKUP_NO_ROUTE,  /* the server cannot be reached (no route, no ARP) */
	NETSTACK_LOOKUP_NO_ANSWER, /* no answer in time */
	NETSTACK_LOOKUP_NO_NAME,   /* the name does not exist */
	NETSTACK_LOOKUP_NO_IPV4,   /* the name has no IPv4 address */
	NETSTACK_LOOKUP_FAILED,	   /* the server could not answer */
};

/*
 * Look up name's IPv4 address (into ip) with the DNS server from DHCP, asking from UDP
 * port port with query identifier id (both random: RFC 5452), the query sent again each
 * second while unanswered, waiting at most wait_ms in all.
 */
enum netstack_lookup netstack_lookup(struct netstack *s, const char *name, u16 id, u16 port,
				     u32 wait_ms, u8 ip[4]);

/* The same with the server server_ip at UDP port server_port. */
enum netstack_lookup netstack_lookup_at(struct netstack *s, const u8 server_ip[4], u16 server_port,
					const char *name, u16 id, u16 port, u32 wait_ms, u8 ip[4]);

/* A short English text for a lookup result ("no such name", ...). */
const char *netstack_lookup_text(enum netstack_lookup r);

/* Results of the TCP calls. */
enum netstack_tcp_result {
	NETSTACK_TCP_OK,
	NETSTACK_TCP_NO_ADDRESS, /* the stack has no address */
	NETSTACK_TCP_NO_ROUTE,	 /* no route to the peer, or no ARP answer */
	NETSTACK_TCP_BAD_PORT,	 /* port 0 */
	NETSTACK_TCP_BUSY,	 /* a connection is already open */
	NETSTACK_TCP_REFUSED,	 /* the peer answered the SYN with a reset: nothing listens */
	NETSTACK_TCP_TIMEOUT,	 /* no answer in time (an open connection is then reset) */
	NETSTACK_TCP_RESET,	 /* the peer reset the connection */
	NETSTACK_TCP_NOT_OPEN,	 /* no connection to use, or the peer has finished sending */
};

/*
 * Open a TCP connection to ip, port from local port local_port with initial sequence
 * number iss (both should be random: RFC 6528, RFC 6056), the SYN sent again with a
 * doubling timeout while unanswered, waiting at most wait_ms in all. A connection in
 * TIME-WAIT is replaced (a new local port keeps the two apart). Only the peer's own
 * answer, to the right ports, acknowledging our SYN, is taken.
 */
enum netstack_tcp_result netstack_tcp_connect(struct netstack *s, const u8 ip[4], u16 port,
					      u16 local_port, u32 iss, u32 wait_ms);

/* Send len bytes and wait until the peer has acknowledged all of them, in segments no
 * larger than its MSS or window, each sent again while unacknowledged (probing a closed
 * window one byte at a time). On timeout the connection is reset. */
enum netstack_tcp_result netstack_tcp_send(struct netstack *s, const void *data, u32 len,
					   u32 wait_ms);

/* Read up to max received bytes into buf (their count to *got), waiting at most wait_ms
 * for the first. NETSTACK_TCP_NOT_OPEN once the peer has closed and all is read. */
enum netstack_tcp_result netstack_tcp_recv(struct netstack *s, void *buf, u32 max, u32 wait_ms,
					   u32 *got);

/* Close: send our FIN and wait for its acknowledgement and the peer's FIN (RFC 9293
 * 3.6). The connection then stays in TIME-WAIT, acknowledging a FIN sent again, until
 * the next connect. On timeout it is reset. */
enum netstack_tcp_result netstack_tcp_close(struct netstack *s, u32 wait_ms);

/* Reset the connection at once (a RST to the peer if it was open). */
void netstack_tcp_abort(struct netstack *s);

/* A short English text for a TCP result ("refused", ...). */
const char *netstack_tcp_text(enum netstack_tcp_result r);

/* Handle a TCP segment p for our address, carried in the IPv4 packet h (netstack_poll
 * calls this). */
void netstack_tcp_input(struct netstack *s, const struct ipv4_hdr *h, const u8 *p);

#endif /* !__ASSEMBLY__ */

#endif /* WYRM_LIB_NETSTACK_H */
