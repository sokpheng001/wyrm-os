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
 */

#include "drivers/usb_cdc.h"

int puts(const char *s);
int printf(const char *fmt, ...);
void *malloc(unsigned long n);
void free(void *p);
void *memcpy(void *restrict dst, const void *restrict src, unsigned long n);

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

int main(void)
{
	test_find();
	test_mac();
	if (failures) {
		printf("usbcdc_test: %d failure(s)\n", failures);
		return 1;
	}
	puts("usbcdc_test: all checks passed");
	return 0;
}
