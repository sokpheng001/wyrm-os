/*
 * Project: Wyrm OS
 * Date: 2027-01-01
 * Authors: kwan, oda, sokpheng001
 *
 * CDC Ethernet Control Model descriptors, from USB CDC 1.2 (5.2.3: the header, union and
 * Ethernet networking functional descriptors, type CS_INTERFACE) and the ECM subclass 1.2
 * (5.4, table 3: the MAC address string). A configuration descriptor is a list of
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

int usb_cdc_ecm_find(const u8 *config, u32 len, struct usb_cdc_ecm *out)
{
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
			    d[6] == USB_CDC_SUBCLASS_ECM && d[7] == 0) {
				found_control = true;
				at_place = CONTROL;
				e.control = d[2];
			} else if (has_union && ethernet && d[2] == e.data &&
				   d[5] == USB_CLASS_CDC_DATA) {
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
