/*
 * Project: Wyrm OS
 * Date: 2026-12-31
 * Authors: kwan, oda, sokpheng001
 *
 * DNS queries and answers, written from RFC 1035 (sections 4.1 and 4.1.4 for the message
 * and name compression) and RFC 1123 2.1 (host names). Byte by byte; every length is
 * checked against the message before it is used.
 */

#include "lib/dns.h"
#include "lib/string.h"

#define HDR_SIZE       12u
#define FLAG_QR	       0x8000u
#define FLAG_OPCODE    0x7800u
#define FLAG_TC	       0x0200u
#define FLAG_RD	       0x0100u
#define RCODE_MASK     0x000fu
#define RCODE_NXDOMAIN 3u
#define TYPE_A	       1u
#define TYPE_CNAME     5u
#define CLASS_IN       1u
#define LABEL_MAX      63u
#define POINTER	       0xc0u
#define POINTER_HOPS   32u		   /* compression pointers followed in one name at most */
#define CNAME_HOPS     8u		   /* CNAME records followed from the name at most */
#define TEXT_MAX       (DNS_NAME_MAX + 1u) /* a name's text and its terminating zero */

static u32 get16(const u8 *p)
{
	return (u32)p[0] << 8 | p[1];
}

static void put16(u8 *p, u32 v)
{
	p[0] = (u8)(v >> 8);
	p[1] = (u8)v;
}

static char lower(char c)
{
	return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c;
}

static bool is_ldh(char c)
{
	return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
	       c == '-';
}

bool dns_name_ok(const char *name)
{
	u32 len = 0, label = 0;

	while (name[len] && len <= DNS_NAME_MAX + 1)
		len++;
	if (len > 0 && name[len - 1] == '.')
		len--; /* one last dot */
	if (len == 0 || len > DNS_NAME_MAX || name[len] != (name[len] ? '.' : '\0') ||
	    (name[len] && name[len + 1]))
		return false;
	for (u32 i = 0; i < len; i++) {
		char c = name[i];

		if (c == '.') {
			if (label == 0 || name[i - 1] == '-')
				return false;
			label = 0;
		} else if (!is_ldh(c) || (label == 0 && c == '-') || ++label > LABEL_MAX) {
			return false;
		}
	}
	return label > 0 && name[len - 1] != '-';
}

u32 dns_query_put(u8 *p, u16 id, const char *name)
{
	if (!dns_name_ok(name))
		return 0;
	memset(p, 0, HDR_SIZE);
	put16(p, id);
	put16(p + 2, FLAG_RD);
	put16(p + 4, 1); /* one question */

	u32 at = HDR_SIZE;

	while (*name) {
		u32 len = 0;

		while (name[len] && name[len] != '.')
			len++;
		p[at++] = (u8)len;
		memcpy(p + at, name, len);
		at += len;
		name += len;
		if (*name == '.')
			name++;
	}
	p[at++] = 0;
	put16(p + at, TYPE_A);
	put16(p + at + 2, CLASS_IN);
	return at + 4;
}

/*
 * The name at offset at of message p (n bytes) as lower-case text with dots, into out
 * (TEXT_MAX bytes); *next gets the offset after the name where it starts (after its
 * first pointer, if any). False if a label runs past the message, the text is too long,
 * a label type is reserved, or a pointer does not point backwards (or too many do).
 */
static bool read_name(const u8 *p, u32 n, u32 at, char *out, u32 *next)
{
	u32 len = 0, hops = 0;
	bool jumped = false;

	for (;;) {
		if (at >= n)
			return false;
		u8 b = p[at];

		if ((b & POINTER) == POINTER) {
			if (at + 2 > n || ++hops > POINTER_HOPS)
				return false;
			u32 to = (b & ~POINTER) << 8 | p[at + 1];

			if (to >= at)
				return false; /* only backwards: no loops */
			if (!jumped)
				*next = at + 2;
			jumped = true;
			at = to;
			continue;
		}
		if (b & POINTER)
			return false; /* reserved label types (01, 10) */
		if (b == 0) {
			if (!jumped)
				*next = at + 1;
			out[len] = '\0';
			return true;
		}
		if (at + 1 + b > n || len + (len ? 1u : 0u) + b > DNS_NAME_MAX)
			return false;
		if (len)
			out[len++] = '.';
		for (u32 i = 0; i < b; i++)
			out[len++] = lower((char)p[at + 1 + i]);
		at += 1u + b;
	}
}

/* Whether two names read from messages (lower case) are the same. */
static bool same_text(const char *a, const char *b)
{
	for (; *a && *a == *b; a++, b++)
		;
	return *a == *b;
}

/* Whether text (lower case, no last dot) is the name asked, ignoring case and one last
 * dot of the asked name. */
static bool same_name(const char *text, const char *asked)
{
	for (; *asked; text++, asked++) {
		if (asked[0] == '.' && asked[1] == '\0')
			break;
		if (*text != lower(*asked))
			return false;
	}
	return *text == '\0';
}

enum dns_result dns_answer_parse(const u8 *p, u32 n, u16 id, const char *name, u8 ip[4], u32 *ttl)
{
	char text[TEXT_MAX], current[TEXT_MAX];
	u32 at;

	if (n < HDR_SIZE || get16(p) != id)
		return DNS_BAD;
	u32 flags = get16(p + 2), answers = get16(p + 6);

	if (!(flags & FLAG_QR) || (flags & FLAG_OPCODE) || get16(p + 4) != 1)
		return DNS_BAD;
	/* The question must be ours, exactly. */
	if (!read_name(p, n, HDR_SIZE, text, &at) || !same_name(text, name) || at + 4 > n ||
	    get16(p + at) != TYPE_A || get16(p + at + 2) != CLASS_IN)
		return DNS_BAD;
	at += 4;
	if ((flags & RCODE_MASK) == RCODE_NXDOMAIN)
		return DNS_NO_NAME;
	if ((flags & RCODE_MASK) != 0 || (flags & FLAG_TC))
		return DNS_FAILED;

	/* The name's record, or a CNAME from it to another name and that name's record. */
	u32 cnames = 0;

	if (!read_name(p, n, HDR_SIZE, current, &(u32){0}))
		return DNS_BAD;
	for (u32 i = 0; i < answers; i++) {
		u32 after;

		if (!read_name(p, n, at, text, &after) || after + 10 > n)
			return DNS_FAILED;
		u32 type = get16(p + after), class = get16(p + after + 2);
		u32 rr_ttl = get16(p + after + 4) << 16 | get16(p + after + 6);
		u32 rdlen = get16(p + after + 8), data = after + 10;

		if (data + rdlen > n)
			return DNS_FAILED;
		if (class == CLASS_IN && same_text(text, current)) {
			if (type == TYPE_A && rdlen == 4) {
				memcpy(ip, p + data, 4);
				*ttl = rr_ttl;
				return DNS_OK;
			}
			if (type == TYPE_CNAME && cnames < CNAME_HOPS) {
				u32 end;

				if (!read_name(p, data + rdlen, data, text, &end) ||
				    end != data + rdlen)
					return DNS_FAILED;
				memcpy(current, text, TEXT_MAX);
				cnames++;
			}
		}
		at = data + rdlen;
	}
	return DNS_NO_ADDRESS;
}
