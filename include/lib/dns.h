/*
 * Project: Wyrm OS
 * Date: 2026-12-31
 * Authors: kwan, oda, sokpheng001
 *
 * DNS messages (lib/dns.c, RFC 1035): a query for a name's IPv4 address (type A) built,
 * and the answer checked and read. The answer must carry the query's identifier and
 * the very question asked; names in it may be compressed (pointers), which are followed
 * only backwards and a bounded number of times, so a hostile answer cannot loop.
 */

#ifndef WYRM_LIB_DNS_H
#define WYRM_LIB_DNS_H

#include "types.h"

#ifndef __ASSEMBLY__

#define DNS_PORT     53u
#define DNS_NAME_MAX 253u /* a name's text, without the last dot (RFC 1035, 2.3.4) */
#define DNS_MSG_MAX  512u /* the most a UDP answer may hold without extensions */

enum dns_result {
	DNS_OK,
	DNS_NO_NAME,	/* the server says the name does not exist (NXDOMAIN) */
	DNS_NO_ADDRESS, /* the name exists but has no IPv4 address */
	DNS_FAILED,	/* the server could not answer (another error code, or cut short) */
	DNS_BAD,	/* not an answer to our question */
};

/* Whether name is a host name this client asks about: labels of 1 to 63 letters,
 * digits and hyphens (not at a label's ends), dot-separated, 1 to DNS_NAME_MAX bytes,
 * one last dot allowed (RFC 1123, 2.1). */
bool dns_name_ok(const char *name);

/* Write a query for name's A record with identifier id at p (at most DNS_MSG_MAX bytes),
 * asking for recursion: its length, or 0 if the name is not dns_name_ok. */
u32 dns_query_put(u8 *p, u16 id, const char *name);

/* Read the answer at p (n bytes) to the query for name with identifier id: DNS_OK with
 * the first IPv4 address of name (following CNAME records from it) in ip and its time
 * to live in *ttl, or why not. */
enum dns_result dns_answer_parse(const u8 *p, u32 n, u16 id, const char *name, u8 ip[4], u32 *ttl);

#endif /* !__ASSEMBLY__ */

#endif /* WYRM_LIB_DNS_H */
