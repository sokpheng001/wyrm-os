/*
 * Project: Wyrm OS
 * Date: 2026-12-31
 * Authors: kwan, oda, sokpheng001
 *
 * DHCP messages (lib/dhcp.c): the client's DISCOVER and REQUEST built, the server's
 * OFFER, ACK and NAK checked (RFC 2131, options from RFC 2132). The client tells the
 * server as little as it can: no host name, no client identifier, no vendor class; only
 * its card's address, which the server needs to answer it.
 */

#ifndef WYRM_LIB_DHCP_H
#define WYRM_LIB_DHCP_H

#include "types.h"

#ifndef __ASSEMBLY__

#define DHCP_SERVER_PORT 67u
#define DHCP_CLIENT_PORT 68u
#define DHCP_MSG_SIZE	 300u /* what the client sends: BOOTP's minimum (RFC 951) */

/* Message types (option 53). */
#define DHCP_DISCOVER 1u
#define DHCP_OFFER    2u
#define DHCP_REQUEST  3u
#define DHCP_ACK      5u
#define DHCP_NAK      6u

struct dhcp_reply {
	u8 type;      /* DHCP_OFFER, DHCP_ACK or DHCP_NAK */
	u8 yiaddr[4]; /* the address offered */
	u8 server[4]; /* the server's identifier (option 54) */
	u8 mask[4];   /* option 1 */
	u8 router[4]; /* the first of option 3 */
	u8 dns[4];    /* the first of option 6 */
	u32 lease_s;  /* option 51, seconds */
	bool has_server, has_mask, has_router, has_dns, has_lease;
};

/*
 * Write a client message of type (DHCP_DISCOVER or DHCP_REQUEST) with transaction xid
 * from card address mac at p (DHCP_MSG_SIZE bytes), asking for the mask, router, DNS
 * server and lease time, and asking the server to answer by broadcast (the client has no
 * address yet). A REQUEST names the address it wants and the server it chose
 * (requested, server); a DISCOVER passes NULL for both. Returns DHCP_MSG_SIZE.
 */
u32 dhcp_put(u8 *p, u8 type, u32 xid, const u8 mac[6], const u8 *requested, const u8 *server);

/*
 * Read the server message at p (n bytes, the UDP data): false unless it is a BOOTP reply
 * for an Ethernet card with transaction xid for card address mac, carries the DHCP magic
 * cookie, its options all lie inside the message, and it says it is an OFFER, ACK or
 * NAK. Options with the wrong length are ignored; the server's file and name fields are
 * never read for options.
 */
bool dhcp_parse(const u8 *p, u32 n, u32 xid, const u8 mac[6], struct dhcp_reply *r);

#endif /* !__ASSEMBLY__ */

#endif /* WYRM_LIB_DHCP_H */
