/*
 * Project: Wyrm OS
 * Date: 2027-01-01
 * Authors: kwan, oda, sokpheng001
 *
 * CDC Ethernet Control Model descriptors, from USB CDC 1.2 (5.2.3: the header, union and
 * Ethernet networking functional descriptors, type CS_INTERFACE) and the ECM subclass 1.2
 * (5.4, table 3: the MAC address string), and the Network Control Model, NCM 1.0 (5.2.1:
 * its functional descriptor; 6.2.1: GET_NTB_PARAMETERS; 3.2 and 3.3: the 16-bit transfer
 * blocks, NTH16 and NDP16). A configuration descriptor is a list of
 * descriptors, each starting with its length and type (USB 2.0, 9.6.3 to 9.6.6); every
 * one is checked to lie inside what was read before it is looked at.
 */

#include "drivers/usb_cdc.h"

#define DESC_CONFIG	  2u
#define DESC_STRING	  3u
#define DESC_INTERFACE	  4u
#define DESC_ENDPOINT	  5u
#define DESC_CS_INTERFACE 0x24u
#define CONFIG_LEN	  9u
#define INTERFACE_LEN	  9u
#define ENDPOINT_LEN	  7u
#define CDC_HEADER	  0x00u /* functional descriptor subtypes */
#define CDC_UNION	  0x06u
#define CDC_ETHERNET	  0x0fu
#define CDC_NCM		  0x1au
#define CDC_NCM_LEN	  6u
#define CDC_HEADER_LEN	  5u
#define CDC_UNION_LEN	  5u
#define CDC_ETHERNET_LEN  13u
#define EP_DIR_IN	  0x80u
#define EP_ADDRESS_MASK	  0x8fu
#define EP_TYPE(attr)	  ((attr) & 3u)
#define EP_BULK		  2u
#define EP_INTERRUPT	  3u
#define MAC_DIGITS	  12u

/* Where the walk is: nowhere of interest, the control interface, or an alternate
 * setting of the data interface. */
enum place { OTHER, CONTROL, DATA };

static struct usb_endpoint endpoint(const u8 *d)
{
	return (struct usb_endpoint){.address = d[2] & EP_ADDRESS_MASK,
				     .interval = d[6],
				     .max_packet = (u16)((d[4] | d[5] << 8) & 0x7ff)};
}

/* Both models: the subclass asked for; NCM also needs its functional descriptor and a
 * data interface of protocol NTB. */
static int cdc_find(const u8 *config, u32 len, u8 subclass, struct usb_cdc_ecm *out)
{
	bool ncm = subclass == USB_CDC_SUBCLASS_NCM, ncm_desc = false;

	if (len < CONFIG_LEN || config[0] < CONFIG_LEN || config[1] != DESC_CONFIG)
		return -1;
	u32 total = (u32)config[2] | (u32)config[3] << 8; /* wTotalLength */

	if (total < len)
		len = total;
	struct usb_cdc_ecm e = {.config_value = config[5]};
	bool found_control = false, header = false, has_union = false, ethernet = false;
	enum place at_place = OTHER;

	for (u32 at = config[0]; at + 2 <= len;) {
		u32 dlen = config[at];

		if (dlen < 2 || dlen > len - at)
			return -1;
		const u8 *d = config + at;

		if (d[1] == DESC_INTERFACE) {
			if (dlen < INTERFACE_LEN)
				return -1;
			at_place = OTHER;
			if (!found_control && d[3] == 0 && d[5] == USB_CLASS_CDC &&
			    d[6] == subclass && d[7] == 0) {
				found_control = true;
				at_place = CONTROL;
				e.control = d[2];
			} else if (has_union && ethernet && (ncm_desc || !ncm) && d[2] == e.data &&
				   d[5] == USB_CLASS_CDC_DATA &&
				   (!ncm || d[7] == USB_CDC_PROTOCOL_NTB)) {
				at_place = DATA;
				e.data_alt = d[3];
				e.bulk_in = e.bulk_out = (struct usb_endpoint){0};
			}
		} else if (d[1] == DESC_CS_INTERFACE && at_place == CONTROL && dlen >= 3) {
			if (d[2] == CDC_HEADER && dlen >= CDC_HEADER_LEN) {
				header = true;
			} else if (d[2] == CDC_UNION && dlen >= CDC_UNION_LEN && header &&
				   d[3] == e.control && d[4] != e.control) {
				has_union = true;
				e.data = d[4];
			} else if (d[2] == CDC_ETHERNET && dlen >= CDC_ETHERNET_LEN && header) {
				e.mac_string = d[3];
				e.max_segment = (u16)(d[8] | d[9] << 8);
				ethernet =
				    e.mac_string != 0 && e.max_segment >= USB_CDC_MIN_SEGMENT;
			} else if (d[2] == CDC_NCM && dlen >= CDC_NCM_LEN && header && ncm) {
				ncm_desc = true;
				e.ncm_capabilities = d[5];
			}
		} else if (d[1] == DESC_ENDPOINT && at_place != OTHER) {
			if (dlen < ENDPOINT_LEN)
				return -1;
			struct usb_endpoint ep = endpoint(d);
			bool in = ep.address & EP_DIR_IN;

			if ((ep.address & 0x0fu) != 0 && ep.max_packet != 0) {
				if (at_place == CONTROL && EP_TYPE(d[3]) == EP_INTERRUPT && in &&
				    !e.notify.address)
					e.notify = ep;
				else if (at_place == DATA && EP_TYPE(d[3]) == EP_BULK && in &&
					 !e.bulk_in.address)
					e.bulk_in = ep;
				else if (at_place == DATA && EP_TYPE(d[3]) == EP_BULK && !in &&
					 !e.bulk_out.address)
					e.bulk_out = ep;
			}
			if (at_place == DATA && e.bulk_in.address && e.bulk_out.address) {
				*out = e;
				return 0;
			}
		}
		at += dlen;
	}
	return -1;
}

int usb_cdc_ecm_find(const u8 *config, u32 len, struct usb_cdc_ecm *out)
{
	return cdc_find(config, len, USB_CDC_SUBCLASS_ECM, out);
}

int usb_cdc_ncm_find(const u8 *config, u32 len, struct usb_cdc_ecm *out)
{
	return cdc_find(config, len, USB_CDC_SUBCLASS_NCM, out);
}

static int hex_digit(u8 lo, u8 hi)
{
	if (hi != 0)
		return -1;
	if (lo >= '0' && lo <= '9')
		return lo - '0';
	if (lo >= 'A' && lo <= 'F')
		return lo - 'A' + 10;
	if (lo >= 'a' && lo <= 'f')
		return lo - 'a' + 10;
	return -1;
}

bool usb_cdc_mac(const u8 *s, u32 len, u8 mac[6])
{
	u8 m[6] = {0};

	if (len < 2 + 2 * MAC_DIGITS || s[0] != 2 + 2 * MAC_DIGITS || s[1] != DESC_STRING)
		return false;
	for (u32 i = 0; i < MAC_DIGITS; i++) {
		int v = hex_digit(s[2 + 2 * i], s[3 + 2 * i]);

		if (v < 0)
			return false;
		m[i / 2] = (u8)(m[i / 2] << 4 | (u8)v);
	}
	if ((m[0] & 1u) || (m[0] | m[1] | m[2] | m[3] | m[4] | m[5]) == 0)
		return false;
	for (u32 i = 0; i < 6; i++)
		mac[i] = m[i];
	return true;
}

#define NCM_FORMAT_NTB16 (1u << 0)
#define NTH16_SIGNATURE	 0x484d434eu /* "NCMH" */
#define NDP16_SIGNATURE	 0x304d434eu /* "NCM0": no CRC after each datagram */
#define NTH16_LEN	 12u
#define NDP16_MIN	 16u /* the header, one datagram pointer and the ending zeros */
#define NDP_CHAIN_MAX	 4u
#define ALIGN_MAX	 64u
#define FRAME_MIN	 14u   /* an Ethernet header */
#define FRAME_MAX	 1514u /* the largest frame without its checksum */

static u16 get16(const u8 *p)
{
	return (u16)(p[0] | p[1] << 8);
}

static u32 get32(const u8 *p)
{
	return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24;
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

static bool power_of_two(u32 v)
{
	return v != 0 && (v & (v - 1)) == 0;
}

/* Where a block of one frame has its NDP: the first multiple of the asked alignment
 * after the header. */
static u32 ndp_at(const struct usb_ncm_params *p)
{
	return (NTH16_LEN + p->out_alignment - 1) & ~(u32)(p->out_alignment - 1);
}

/* And its frame: the first offset past the NDP with the asked remainder modulo the
 * divisor (NCM 1.0, 3.3.4). */
static u32 frame_at(const struct usb_ncm_params *p)
{
	u32 at = ndp_at(p) + NDP16_MIN, d = p->out_divisor;

	return (at + d - 1 - p->out_remainder) / d * d + p->out_remainder;
}

bool usb_ncm_params(const u8 *b, u32 len, struct usb_ncm_params *out)
{
	if (len < USB_NCM_PARAMS_LEN || get16(b) < USB_NCM_PARAMS_LEN ||
	    !(get16(b + 2) & NCM_FORMAT_NTB16))
		return false;
	struct usb_ncm_params p = {.in_max = get32(b + 4),
				   .out_max = get32(b + 16),
				   .out_divisor = get16(b + 20),
				   .out_remainder = get16(b + 22),
				   .out_alignment = get16(b + 24),
				   .out_max_datagrams = get16(b + 26)};

	/* out_max_datagrams: 0 means no limit, and any other count allows our one frame */
	if (!power_of_two(p.out_divisor) || p.out_remainder >= p.out_divisor ||
	    !power_of_two(p.out_alignment) || p.out_alignment < 4 || p.out_alignment > ALIGN_MAX ||
	    p.in_max < NTH16_LEN + NDP16_MIN + FRAME_MAX)
		return false;
	if (p.in_max > USB_NCM_NTB_MAX)
		p.in_max = USB_NCM_NTB_MAX;
	if (p.out_max > USB_NCM_NTB_MAX)
		p.out_max = USB_NCM_NTB_MAX;
	if (p.out_max < frame_at(&p) + FRAME_MAX)
		return false;
	*out = p;
	return true;
}

int usb_ncm_parse(const u8 *ntb, u32 len, struct usb_ncm_datagram *out, u32 max)
{
	if (len < NTH16_LEN || get32(ntb) != NTH16_SIGNATURE || get16(ntb + 4) != NTH16_LEN)
		return -1;
	u32 block = get16(ntb + 8), ndp = get16(ntb + 10), count = 0;

	if (block > len || ndp == 0) /* a block too short for an NDP fails below */
		return -1;
	for (u32 chain = 0; ndp != 0; chain++) {
		if (chain == NDP_CHAIN_MAX || ndp < NTH16_LEN || ndp % 4 ||
		    ndp + NDP16_MIN > block || get32(ntb + ndp) != NDP16_SIGNATURE)
			return -1;
		u32 ndp_len = get16(ntb + ndp + 4);

		if (ndp_len < NDP16_MIN || ndp_len % 4 || ndp_len > block - ndp)
			return -1;
		u32 end = ndp + ndp_len;
		bool ended = false;

		for (u32 at = ndp + 8; at + 4 <= end; at += 4) {
			u32 index = get16(ntb + at), dlen = get16(ntb + at + 2);

			if (index == 0 || dlen == 0) {
				ended = index == 0 && dlen == 0;
				break;
			}
			if (index < NTH16_LEN || dlen < FRAME_MIN || dlen > FRAME_MAX ||
			    dlen > block - index || count == max)
				return -1;
			out[count++] = (struct usb_ncm_datagram){(u16)index, (u16)dlen};
		}
		if (!ended)
			return -1;
		ndp = get16(ntb + ndp + 6); /* wNextNdpIndex */
	}
	return (int)count;
}

u32 usb_ncm_build(u8 *out, u32 cap, u16 seq, const u8 *frame, u32 len,
		  const struct usb_ncm_params *p)
{
	u32 ndp = ndp_at(p), at = frame_at(p), total = at + len;

	if (len < FRAME_MIN || len > FRAME_MAX || total > cap || total > p->out_max)
		return 0;
	for (u32 i = 0; i < at; i++)
		out[i] = 0; /* the padding, and the NDP's ending zeros */
	put32(out, NTH16_SIGNATURE);
	put16(out + 4, NTH16_LEN);
	put16(out + 6, seq);
	put16(out + 8, total);
	put16(out + 10, ndp);
	put32(out + ndp, NDP16_SIGNATURE);
	put16(out + ndp + 4, NDP16_MIN);
	put16(out + ndp + 8, at);
	put16(out + ndp + 10, len);
	for (u32 i = 0; i < len; i++)
		out[at + i] = frame[i];
	return total;
}
