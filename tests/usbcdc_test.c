/*
 * Project: Wyrm OS
 * Date: 2027-01-01
 * Authors: kwan, oda, sokpheng001
 *
 * Host tests for drivers/usb/cdc.c: a CDC ECM configuration laid out as the ECM 1.2
 * specification's example and QEMU's usb-net give it (a control interface with header,
 * union and Ethernet descriptors and a notification endpoint; a data interface whose
 * alternate setting 0 has no endpoints and setting 1 has the bulk pair) is found; every
 * way of breaking it is refused (no union, a union before the header or naming the
 * control interface as data, a segment size under a frame, no MAC string, a data
 * interface without both bulk endpoints, another CDC subclass, descriptors of length 0
 * or reaching past the end, every shorter read, read from exact-size copies under the
 * address sanitizer); and MAC address strings are read, or refused when malformed, a
 * group address or all zero.
 *
 * NCM (NCM 1.0): the same configuration as an NCM function is found (and not taken for
 * ECM, nor ECM for NCM), and refused without its NCM descriptor or the data interface's
 * NTB protocol; GET_NTB_PARAMETERS answers are read or refused; transfer blocks built
 * for every divisor, remainder and alignment read back to the same frame where the
 * parameters put it; a block of three frames in two chained NDPs is read; and every
 * broken block (signatures, lengths, indexes, a missing end, a loop of NDPs, too many
 * frames, every shorter read) is refused.
 */

#include "drivers/usb_cdc.h"

int puts(const char *s);
int printf(const char *fmt, ...);
void *malloc(unsigned long n);
void free(void *p);
void *memcpy(void *restrict dst, const void *restrict src, unsigned long n);
int memcmp(const void *a, const void *b, unsigned long n);

static int failures;

static void check(bool ok, const char *what)
{
	if (!ok) {
		printf("FAIL: %s\n", what);
		failures++;
	}
}

/* The configuration: offsets of the parts the tests change. */
static const u8 good[] = {
    9,	2,    80,   0,	  2,	1,    0,  0x80, 50,		  /* configuration, 80 bytes */
    9,	4,    0,    0,	  1,	2,    6,  0,	0,		  /* 9: control interface 0, ECM */
    5,	0x24, 0,    0x10, 0x01,					  /* 18: header, CDC 1.10 */
    5,	0x24, 6,    0,	  1,					  /* 23: union: control 0, data 1 */
    13, 0x24, 15,   3,	  0,	0,    0,  0,	0xea, 5, 0, 0, 0, /* 28: Ethernet */
    7,	5,    0x81, 3,	  16,	0,    32,			  /* 41: notification */
    9,	4,    1,    0,	  0,	0x0a, 0,  0,	0,		  /* 48: data, setting 0 */
    9,	4,    1,    1,	  2,	0x0a, 0,  0,	0,		  /* 57: data, setting 1 */
    7,	5,    0x82, 2,	  64,	0,    0,			  /* 66: bulk IN */
    7,	5,    0x02, 2,	  64,	0,    0,			  /* 73: bulk OUT */
};

/* usb_cdc_ecm_find on an exact-size copy of c (n bytes), so a read past it is caught. */
static int find(const u8 *c, u32 n, struct usb_cdc_ecm *e)
{
	u8 *copy = malloc(n ? n : 1);

	memcpy(copy, c, n);
	int r = usb_cdc_ecm_find(copy, n, e);

	free(copy);
	return r;
}

static int find_ncm(const u8 *c, u32 n, struct usb_cdc_ecm *e)
{
	u8 *copy = malloc(n ? n : 1);

	memcpy(copy, c, n);
	int r = usb_cdc_ncm_find(copy, n, e);

	free(copy);
	return r;
}

static void test_find(void)
{
	struct usb_cdc_ecm e;
	u8 c[sizeof(good)];

	check(sizeof(good) == 80, "the example is 80 bytes");
	check(find(good, sizeof(good), &e) == 0 && e.config_value == 1 && e.control == 0 &&
		  e.data == 1 && e.data_alt == 1 && e.mac_string == 3 && e.max_segment == 1514 &&
		  e.notify.address == 0x81 && e.bulk_in.address == 0x82 &&
		  e.bulk_out.address == 0x02 && e.bulk_in.max_packet == 64,
	      "ECM configuration found");

	struct {
		u32 at;
		u8 value;
		const char *what;
	} bad[] = {
	    {26, 0x01, "a union naming another control interface refused"},
	    {27, 0, "a union naming the control interface as data refused"},
	    {25, 0x01, "no union (its subtype changed) refused"},
	    {31, 0, "no MAC address string refused"},
	    {36, 0xe9, "a segment size under a frame refused"},
	    {15, 2, "another CDC subclass (ACM) refused"},
	    {59, 0, "a data interface named differently refused"},
	    {69, 3, "a data interface without a bulk IN refused"},
	    {76, 3, "a data interface without a bulk OUT refused"},
	    {73, 0, "a descriptor of length 0 refused"},
	    {73, 9, "a descriptor reaching past the end refused"},
	    {20, 0x01, "no header (its subtype changed) refused"},
	    {12, 1, "a control interface in another alternate setting refused"},
	    {16, 1, "a control interface with another protocol refused"},
	    {62, 0xff, "a data interface of another class refused"},
	    {70, 0, "a bulk endpoint with packet size 0 refused"},
	    {68, 0x80, "a bulk endpoint numbered 0 refused"},
	};
	for (u32 i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
		memcpy(c, good, sizeof(c));
		c[bad[i].at] = bad[i].value;
		check(find(c, sizeof(c), &e) != 0, bad[i].what);
	}

	struct {
		u32 at, del, n;
		u8 ins[32];
		const char *what;
	} spliced[] = {
	    /* The union moved before the header. */
	    {18,
	     10,
	     10,
	     {5, 0x24, 6, 0, 1, 5, 0x24, 0, 0x10, 0x01},
	     "a union before the header refused"},
	    /* The Ethernet descriptor moved before the header. */
	    {18,
	     23,
	     23,
	     {13, 0x24, 15,   3, 0,    0,    0, 0,    0xea, 5, 0, 0,
	      0,  5,	0x24, 0, 0x10, 0x01, 5, 0x24, 6,    0, 1},
	     "an Ethernet descriptor before the header refused"},
	    /* A 3-byte header, then a 2-byte descriptor of no interest. */
	    {18, 5, 5, {3, 0x24, 0, 2, 0x30}, "a header shorter than 5 bytes refused"},
	    /* The notification endpoint replaced by a 1-byte and a 6-byte descriptor. */
	    {41, 7, 7, {1, 6, 0x30, 0, 0, 0, 0}, "a descriptor of length 1 refused"},
	    /* The bulk OUT endpoint one byte short. */
	    {73, 7, 6, {6, 5, 0x02, 2, 64, 0}, "an endpoint shorter than 7 bytes refused"},
	    /* The bulk IN in setting 0 and only the bulk OUT in setting 1. */
	    {57,
	     16,
	     16,
	     {7, 5, 0x82, 2, 64, 0, 0, 9, 4, 1, 1, 2, 0x0a, 0, 0, 0},
	     "bulk endpoints split across alternate settings refused"},
	    /* Data setting 0 one byte short. */
	    {48, 9, 8, {8, 4, 1, 0, 0, 0x0a, 0, 0}, "an interface shorter than 9 bytes refused"},
	    /* The union names interface 0 as data, and interface 0 has a data setting. */
	    {27, 1, 1, {0}, "a data interface numbered as the control interface refused"},
	};
	for (u32 i = 0; i < sizeof(spliced) / sizeof(spliced[0]); i++) {
		u8 v[sizeof(good) + 32];
		u32 n = spliced[i].at;

		memcpy(v, good, n);
		memcpy(v + n, spliced[i].ins, spliced[i].n);
		memcpy(v + n + spliced[i].n, good + n + spliced[i].del,
		       sizeof(good) - n - spliced[i].del);
		n = sizeof(good) - spliced[i].del + spliced[i].n;
		v[2] = (u8)n;
		if (i == 7)
			v[50] = v[59] = 0; /* both data settings renamed to interface 0 */
		check(find(v, n, &e) != 0, spliced[i].what);
	}
	/* The splicing itself, checked: the header put back as it was keeps it good. */
	u8 same[sizeof(good)];

	memcpy(same, good, 18);
	memcpy(same + 18, (const u8[]){5, 0x24, 0, 0x10, 0x01}, 5);
	memcpy(same + 23, good + 23, sizeof(good) - 23);
	check(find(same, sizeof(same), &e) == 0, "a configuration spliced back unchanged found");

	bool shorter = true;

	for (u32 n = 0; n < sizeof(good); n++)
		shorter = shorter && find(good, n, &e) != 0;
	check(shorter, "every shorter read refused");
	memcpy(c, good, sizeof(c));
	c[2] = 79; /* wTotalLength one short: the last endpoint lies outside */
	check(find(c, sizeof(c), &e) != 0, "nothing past wTotalLength used");
}

static void test_mac(void)
{
	u8 s[26], mac[6] = {9, 9, 9, 9, 9, 9};
	static const char digits[] = "525400a1B2c3";

	s[0] = 26;
	s[1] = 3;
	for (u32 i = 0; i < 12; i++) {
		s[2 + 2 * i] = (u8)digits[i];
		s[3 + 2 * i] = 0;
	}
	check(usb_cdc_mac(s, 26, mac) && mac[0] == 0x52 && mac[1] == 0x54 && mac[2] == 0 &&
		  mac[3] == 0xa1 && mac[4] == 0xb2 && mac[5] == 0xc3,
	      "MAC string read (either case)");

	u8 t[26];
	bool refused = true;

	struct {
		u32 at;
		u8 value;
	} bad[] = {{0, 24}, {1, 2}, {2, 'g'}, {3, 1}, {25, 0x30}, {3, 0}};
	for (u32 i = 0; i + 1 < sizeof(bad) / sizeof(bad[0]); i++) {
		memcpy(t, s, 26);
		t[bad[i].at] = bad[i].value;
		refused = refused && !usb_cdc_mac(t, 26, mac);
	}
	refused = refused && !usb_cdc_mac(s, 25, mac);
	memcpy(t, s, 26);
	t[2] = '0'; /* "03:...": a group address */
	t[4] = '3';
	refused = refused && !usb_cdc_mac(t, 26, mac);
	for (u32 i = 0; i < 12; i++)
		t[2 + 2 * i] = '0';
	refused = refused && !usb_cdc_mac(t, 26, mac);
	check(refused && mac[0] == 0x52, "malformed, short, group and zero MAC strings refused");
}

/* The ECM example as an NCM function: subclass NCM, an NCM descriptor after the Ethernet
 * one, and data settings of protocol NTB. */
static const u8 ncm_good[] = {
    9,	2,    86,   0,	  2,	1,    0,    0x80, 50,		    /* configuration */
    9,	4,    0,    0,	  1,	2,    0x0d, 0,	  0,		    /* 9: control, NCM */
    5,	0x24, 0,    0x10, 0x01,					    /* 18: header */
    5,	0x24, 6,    0,	  1,					    /* 23: union */
    13, 0x24, 15,   3,	  0,	0,    0,    0,	  0xea, 5, 0, 0, 0, /* 28: Ethernet */
    6,	0x24, 0x1a, 0,	  1,	0x20,				    /* 41: NCM */
    7,	5,    0x81, 3,	  16,	0,    32,			    /* 47: notification */
    9,	4,    1,    0,	  0,	0x0a, 0,    1,	  0,		    /* 54: data, setting 0 */
    9,	4,    1,    1,	  2,	0x0a, 0,    1,	  0,		    /* 63: data, setting 1 */
    7,	5,    0x82, 2,	  64,	0,    0,			    /* 72: bulk IN */
    7,	5,    0x02, 2,	  64,	0,    0,			    /* 79: bulk OUT */
};

static void test_ncm_find(void)
{
	struct usb_cdc_ecm e;
	u8 c[sizeof(ncm_good)];

	check(sizeof(ncm_good) == 86 && find_ncm(ncm_good, sizeof(ncm_good), &e) == 0 &&
		  e.control == 0 && e.data == 1 && e.data_alt == 1 && e.mac_string == 3 &&
		  e.ncm_capabilities == 0x20 && e.bulk_in.address == 0x82 &&
		  e.bulk_out.address == 0x02,
	      "NCM configuration found");
	check(find(ncm_good, sizeof(ncm_good), &e) != 0, "an NCM function not taken for ECM");
	check(find_ncm(good, sizeof(good), &e) != 0, "an ECM function not taken for NCM");

	struct {
		u32 at;
		u8 value;
		const char *what;
	} bad[] = {
	    {43, 0x1b, "NCM without its NCM descriptor refused"},
	    {70, 0, "an NCM data setting without the NTB protocol refused"},
	    {20, 0x01, "NCM without a header refused"},
	};
	for (u32 i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
		memcpy(c, ncm_good, sizeof(c));
		c[bad[i].at] = bad[i].value;
		check(find_ncm(c, sizeof(c), &e) != 0, bad[i].what);
	}
	/* the NCM descriptor moved before the header */
	memcpy(c, ncm_good, 18);
	memcpy(c + 18, ncm_good + 41, 6);
	memcpy(c + 24, ncm_good + 18, 23);
	memcpy(c + 47, ncm_good + 47, sizeof(c) - 47);
	check(find_ncm(c, sizeof(c), &e) != 0, "an NCM descriptor before the header refused");
	/* a 5-byte NCM descriptor, the configuration one byte shorter */
	u8 short_ncm[sizeof(ncm_good) - 1];

	memcpy(short_ncm, ncm_good, 46);
	short_ncm[41] = 5;
	short_ncm[2] = sizeof(short_ncm);
	memcpy(short_ncm + 46, ncm_good + 47, sizeof(ncm_good) - 47);
	check(find_ncm(short_ncm, sizeof(short_ncm), &e) != 0,
	      "an NCM descriptor of 5 bytes, whole, refused");
	memcpy(c, ncm_good, sizeof(c));
	c[70] = 1;
	c[61] = 0; /* setting 0 may have protocol 0: it has no endpoints */
	check(find_ncm(c, sizeof(c), &e) == 0, "only the setting with the endpoints needs NTB");
}

static void put16(u8 *p, u32 v)
{
	p[0] = (u8)v;
	p[1] = (u8)(v >> 8);
}

static void put32(u8 *p, u32 v)
{
	put16(p, v);
	put16(p + 2, v >> 16);
}

static u32 get16(const u8 *p)
{
	return (u32)(p[0] | p[1] << 8);
}

/* A GET_NTB_PARAMETERS answer: 16-bit NTBs, 16 KiB blocks, the given out layout. */
static void params_answer(u8 p[28], u32 divisor, u32 remainder, u32 alignment)
{
	for (u32 i = 0; i < 28; i++)
		p[i] = 0;
	put16(p, 28);
	put16(p + 2, 1);
	put32(p + 4, 16384);
	put16(p + 8, 4);
	put16(p + 12, 4);
	put32(p + 16, 16384);
	put16(p + 20, divisor);
	put16(p + 22, remainder);
	put16(p + 24, alignment);
}

static bool params(const u8 *p, u32 len, struct usb_ncm_params *out)
{
	u8 *copy = malloc(len ? len : 1);

	memcpy(copy, p, len);
	bool r = usb_ncm_params(copy, len, out);

	free(copy);
	return r;
}

static void test_ncm_params(void)
{
	u8 p[28];
	struct usb_ncm_params n;

	params_answer(p, 4, 0, 4);
	check(params(p, 28, &n) && n.in_max == 16384 && n.out_max == 16384 && n.out_divisor == 4 &&
		  n.out_remainder == 0 && n.out_alignment == 4 && n.out_max_datagrams == 0,
	      "NTB parameters read");
	put32(p + 4, 0x100000);
	put32(p + 16, 0x100000);
	check(params(p, 28, &n) && n.in_max == 65535 && n.out_max == 65535,
	      "NTB sizes over 64 KiB cut to what 16-bit NTBs hold");

	struct {
		u32 at, value, size;
		const char *what;
	} bad[] = {
	    {0, 27, 2, "an answer saying it is short refused"},
	    {2, 2, 2, "an adapter without 16-bit NTBs refused"},
	    {4, 12 + 16 + 1513, 4, "an in size under one frame's block refused"},
	    {16, 28 + 1513, 4, "an out size under one frame's block refused"},
	    {20, 0, 2, "a divisor of 0 refused"},
	    {20, 12, 2, "a divisor not a power of two refused"},
	    {22, 4, 2, "a remainder not under the divisor refused"},
	    {24, 2, 2, "an alignment under 4 refused"},
	    {24, 128, 2, "an alignment over 64 refused"},
	    {24, 12, 2, "an alignment not a power of two refused"},
	};
	bool refused = true;

	for (u32 i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
		params_answer(p, 4, 0, 4);
		if (bad[i].size == 4)
			put32(p + bad[i].at, bad[i].value);
		else
			put16(p + bad[i].at, bad[i].value);
		bool r = params(p, 28, &n);

		if (r)
			printf("  (%s)\n", bad[i].what);
		refused = refused && !r;
	}
	params_answer(p, 4, 0, 4);
	refused = refused && !params(p, 27, &n);
	check(refused, "malformed NTB parameters refused");
	params_answer(p, 4, 0, 4);
	put32(p + 16, 28 + 1514);
	check(params(p, 28, &n), "an out size of exactly one frame's block taken");
}

static int parse(const u8 *b, u32 len, struct usb_ncm_datagram *out, u32 max)
{
	u8 *copy = malloc(len ? len : 1);

	memcpy(copy, b, len);
	int r = usb_ncm_parse(copy, len, out, max);

	free(copy);
	return r;
}

static void test_ncm_blocks(void)
{
	static u8 frame[1514], ntb[2048];
	struct usb_ncm_datagram dg[USB_NCM_DATAGRAMS_MAX];
	struct usb_ncm_params n;
	u8 p[28];
	bool round = true;

	for (u32 i = 0; i < sizeof(frame); i++)
		frame[i] = (u8)(i * 7 + 3);
	for (u32 div = 1; div <= 64; div *= 2)
		for (u32 rem = 0; rem < div; rem++)
			for (u32 al = 4; al <= 64; al *= 2)
				for (u32 len = 14; len <= 1514; len += 500) {
					params_answer(p, div, rem, al);
					if (!params(p, 28, &n)) {
						round = false;
						continue;
					}
					u32 t = usb_ncm_build(ntb, sizeof(ntb), 7, frame, len, &n);
					int c = t ? parse(ntb, t, dg, USB_NCM_DATAGRAMS_MAX) : -1;

					round = round && c == 1 && dg[0].len == len &&
						dg[0].offset % div == rem &&
						get16(ntb + 10) % al == 0 && get16(ntb + 6) == 7 &&
						get16(ntb + 8) == t &&
						get16(ntb + get16(ntb + 10) + 4) == 16 &&
						dg[0].offset >= get16(ntb + 10) + 16 &&
						memcmp(ntb + dg[0].offset, frame, len) == 0;
				}
	check(round, "blocks built for every layout read back to the same frame");

	params_answer(p, 4, 0, 4);
	(void)params(p, 28, &n);
	struct usb_ncm_params small = n;

	small.out_max = 28 + 99;
	check(usb_ncm_build(ntb, sizeof(ntb), 0, frame, 100, &small) == 0 &&
		  usb_ncm_build(ntb, sizeof(ntb), 0, frame, 99, &small) == 28 + 99,
	      "a block over the adapter's out size not built");
	check(usb_ncm_build(ntb, 28 + 1513, 0, frame, 1514, &n) == 0 &&
		  usb_ncm_build(ntb, sizeof(ntb), 0, frame, 13, &n) == 0 &&
		  usb_ncm_build(ntb, sizeof(ntb), 0, frame, 1515, &n) == 0 &&
		  usb_ncm_build(ntb, 28 + 1514, 0, frame, 1514, &n) == 28 + 1514,
	      "blocks that would not fit, and wrong frame sizes, not built");

	/* Three frames in two chained NDPs: the NTH, NDP 1 at 12 (frames at 64 and 200),
	 * NDP 2 at 40 (a frame at 400), the frames, 500 bytes in all. */
	static u8 three[500];
	u32 block = sizeof(three);

	for (u32 i = 0; i < block; i++)
		three[i] = 0;
	put32(three, 0x484d434e);
	put16(three + 4, 12);
	put16(three + 8, block);
	put16(three + 10, 12);
	put32(three + 12, 0x304d434e);
	put16(three + 16, 24);
	put16(three + 18, 40);
	put16(three + 20, 64);
	put16(three + 22, 100);
	put16(three + 24, 200);
	put16(three + 26, 60);
	put32(three + 40, 0x304d434e);
	put16(three + 44, 16);
	put16(three + 48, 400);
	put16(three + 50, 100);
	int c = parse(three, block, dg, USB_NCM_DATAGRAMS_MAX);

	check(c == 3 && dg[0].offset == 64 && dg[0].len == 100 && dg[1].offset == 200 &&
		  dg[1].len == 60 && dg[2].offset == 400 && dg[2].len == 100,
	      "a block of three frames in two chained NDPs read");
	check(parse(three, block, dg, 2) < 0, "a block of more frames than asked for refused");

	struct {
		u32 at, value, size;
		const char *what;
	} bad[] = {
	    {0, 0x484d434f, 4, "NTH signature"},
	    {4, 16, 2, "NTH header length"},
	    {8, 501, 2, "block longer than read"},
	    {8, 27, 2, "block shorter than an NTH and an NDP"},
	    {10, 0, 2, "no NDP"},
	    {10, 14, 2, "NDP not at a multiple of 4"},
	    {10, 8, 2, "NDP inside the NTH"},
	    {10, 488, 2, "NDP running past the block"},
	    {12, 0x314d434e, 4, "NDP with CRCs (NCM1), not asked for"},
	    {16, 12, 2, "NDP shorter than 16 bytes"},
	    {16, 26, 2, "NDP length not a multiple of 4"},
	    {16, 492, 2, "NDP running past the block"},
	    {18, 12, 2, "NDP chain looping back"},
	    {18, 44, 2, "next NDP not at a signature"},
	    {20, 8, 2, "frame starting inside the NTH"},
	    {22, 13, 2, "frame shorter than an Ethernet header"},
	    {22, 1515, 2, "frame longer than 1514 bytes"},
	    {22, 437, 2, "frame running past the block"},
	    {24, 0, 2, "an end with a length and no index"},
	    {44, 12, 2, "the second NDP without room for its end"},
	};
	bool refused = true;
	static u8 b[500];

	for (u32 i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
		memcpy(b, three, block);
		if (bad[i].size == 4)
			put32(b + bad[i].at, bad[i].value);
		else
			put16(b + bad[i].at, bad[i].value);
		if (parse(b, block, dg, USB_NCM_DATAGRAMS_MAX) >= 0) {
			printf("  not refused: %s\n", bad[i].what);
			refused = false;
		}
	}
	check(refused, "broken blocks refused");

	/* An NDP filled with frames to its end, with no room for the ending zeros. */
	memcpy(b, three, block);
	put16(b + 44, 16);
	put16(b + 52, 420);
	put16(b + 54, 20);
	put16(b + 16, 16); /* NDP 1 now holds two frames and no end */
	check(parse(b, block, dg, USB_NCM_DATAGRAMS_MAX) < 0, "an NDP without its end refused");

	/* An NDP at 52, then the same NDP at 54 (not a multiple of 4). */
	memcpy(b, three, block);
	put16(b + 10, 52);
	put32(b + 52, 0x304d434e);
	put16(b + 56, 16);
	put16(b + 58, 0);
	put16(b + 60, 400);
	put16(b + 62, 100);
	put16(b + 64, 0);
	put16(b + 66, 0);
	check(parse(b, block, dg, USB_NCM_DATAGRAMS_MAX) == 1, "an NDP elsewhere read");
	for (u32 i = 16; i-- > 0;)
		b[54 + i] = b[52 + i];
	put16(b + 10, 54);
	check(parse(b, block, dg, USB_NCM_DATAGRAMS_MAX) < 0,
	      "an NDP not at a multiple of 4 refused");
	/* An NDP of 12 bytes: room for the ending zeros only. */
	memcpy(b, three, block);
	put16(b + 16, 12);
	put16(b + 18, 0);
	put16(b + 20, 0);
	put16(b + 22, 0);
	check(parse(b, block, dg, USB_NCM_DATAGRAMS_MAX) < 0, "an NDP of 12 bytes refused");
	/* A frame of 1515 bytes inside a large block. */
	static u8 big[1600];

	memcpy(big, three, 64);
	put16(big + 8, sizeof(big));
	put16(big + 18, 0);
	put16(big + 22, 1515);
	put16(big + 24, 0);
	put16(big + 26, 0);
	check(parse(big, sizeof(big), dg, USB_NCM_DATAGRAMS_MAX) < 0,
	      "a frame of 1515 bytes refused");
	put16(big + 22, 1514);
	check(parse(big, sizeof(big), dg, USB_NCM_DATAGRAMS_MAX) == 1,
	      "a frame of 1514 bytes read");

	bool shorter = true;

	for (u32 len = 0; len < block; len++)
		shorter = shorter && parse(three, len, dg, USB_NCM_DATAGRAMS_MAX) < 0;
	check(shorter, "every shorter read of a block refused");
}

int main(void)
{
	test_find();
	test_mac();
	test_ncm_find();
	test_ncm_params();
	test_ncm_blocks();
	if (failures) {
		printf("usbcdc_test: %d failure(s)\n", failures);
		return 1;
	}
	puts("usbcdc_test: all checks passed");
	return 0;
}
