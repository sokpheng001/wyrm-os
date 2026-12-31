/*
 * Project: Wyrm OS
 * Date: 2026-12-31
 * Authors: kwan, oda, sokpheng001
 *
 * DHCP client messages, written from RFC 2131 (the message, section 2 and 4.4.1) and
 * RFC 2132 (the options). Byte by byte, every option bounds-checked against the message.
 */

#include "lib/dhcp.h"
#include "lib/string.h"

#define BOOTP_REQUEST  1u
#define BOOTP_REPLY    2u
#define HTYPE_ETH      1u
#define FLAG_BROADCAST 0x8000u

/* Field offsets (RFC 2131, figure 1). */
#define OFF_OP	   0u
#define OFF_HTYPE  1u
#define OFF_HLEN   2u
#define OFF_XID	   4u
#define OFF_FLAGS  10u
#define OFF_YIADDR 16u
#define OFF_CHADDR 28u
#define OFF_COOKIE 236u
#define OFF_OPTS   240u

static const u8 cookie[4] = {99, 130, 83, 99}; /* RFC 2131, 3 */

/* Options (RFC 2132). */
#define OPT_PAD	      0u
#define OPT_MASK      1u
#define OPT_ROUTER    3u
#define OPT_DNS	      6u
#define OPT_REQ_IP    50u
#define OPT_LEASE     51u
#define OPT_MSG_TYPE  53u
#define OPT_SERVER_ID 54u
#define OPT_PARAMS    55u
#define OPT_END	      255u

static bool same(const u8 *a, const u8 *b, u32 n)
{
	for (u32 i = 0; i < n; i++)
		if (a[i] != b[i])
			return false;
	return true;
}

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

u32 dhcp_put(u8 *p, u8 type, u32 xid, const u8 mac[6], const u8 *requested, const u8 *server)
{
	memset(p, 0, DHCP_MSG_SIZE);
	p[OFF_OP] = BOOTP_REQUEST;
	p[OFF_HTYPE] = HTYPE_ETH;
	p[OFF_HLEN] = 6;
	put32(p + OFF_XID, xid);
	p[OFF_FLAGS] = (u8)(FLAG_BROADCAST >> 8);
	memcpy(p + OFF_CHADDR, mac, 6);
	memcpy(p + OFF_COOKIE, cookie, 4);

	u8 *o = p + OFF_OPTS;

	*o++ = OPT_MSG_TYPE;
	*o++ = 1;
	*o++ = type;
	if (requested) {
		*o++ = OPT_REQ_IP;
		*o++ = 4;
		memcpy(o, requested, 4);
		o += 4;
	}
	if (server) {
		*o++ = OPT_SERVER_ID;
		*o++ = 4;
		memcpy(o, server, 4);
		o += 4;
	}
	*o++ = OPT_PARAMS;
	*o++ = 4;
	*o++ = OPT_MASK;
	*o++ = OPT_ROUTER;
	*o++ = OPT_DNS;
	*o++ = OPT_LEASE;
	*o = OPT_END; /* the rest is padding (zeros) */
	return DHCP_MSG_SIZE;
}

bool dhcp_parse(const u8 *p, u32 n, u32 xid, const u8 mac[6], struct dhcp_reply *r)
{
	memset(r, 0, sizeof(*r));
	if (n < OFF_OPTS || p[OFF_OP] != BOOTP_REPLY || p[OFF_HTYPE] != HTYPE_ETH ||
	    p[OFF_HLEN] != 6 || get32(p + OFF_XID) != xid || !same(p + OFF_CHADDR, mac, 6) ||
	    !same(p + OFF_COOKIE, cookie, 4))
		return false;
	memcpy(r->yiaddr, p + OFF_YIADDR, 4);

	/* Each option is a code, a length and that many bytes, all inside the message;
	 * an option cut off by the end of the message makes the whole message wrong. */
	for (u32 i = OFF_OPTS; i < n;) {
		u8 code = p[i];

		if (code == OPT_END)
			break;
		if (code == OPT_PAD) {
			i++;
			continue;
		}
		if (i + 2 > n || i + 2 + p[i + 1] > n)
			return false;
		u32 len = p[i + 1];
		const u8 *v = p + i + 2;

		if (code == OPT_MSG_TYPE && len == 1) {
			r->type = v[0];
		} else if (code == OPT_SERVER_ID && len == 4) {
			memcpy(r->server, v, 4);
			r->has_server = true;
		} else if (code == OPT_MASK && len == 4) {
			memcpy(r->mask, v, 4);
			r->has_mask = true;
		} else if (code == OPT_ROUTER && len >= 4 && len % 4 == 0) {
			memcpy(r->router, v, 4);
			r->has_router = true;
		} else if (code == OPT_DNS && len >= 4 && len % 4 == 0) {
			memcpy(r->dns, v, 4);
			r->has_dns = true;
		} else if (code == OPT_LEASE && len == 4) {
			r->lease_s = get32(v);
			r->has_lease = true;
		}
		i += 2 + len;
	}
	return r->type == DHCP_OFFER || r->type == DHCP_ACK || r->type == DHCP_NAK;
}
