/*
 * Project: Wyrm OS
 * Date: 2027-01-01
 * Authors: kwan, oda, sokpheng001
 *
 * USB Ethernet adapters of the CDC Ethernet Control Model (drivers/usb/cdc.c), from
 * USB CDC 1.2 (sections 4 and 5.2.3) and its ECM subclass 1.2 (section 5.4): finding the
 * control and data interfaces and their endpoints in a configuration descriptor, and
 * the adapter's Ethernet address in its string descriptor. Also the Network Control
 * Model (NCM 1.0), which packs frames into transfer blocks (NTBs): finding it, its
 * parameters, and reading and building the blocks. Free of any host controller,
 * so it is tested on the host (tests/usbcdc_test.c). The bytes come from the device and
 * are checked before use.
 */

#ifndef WYRM_DRIVERS_USB_CDC_H
#define WYRM_DRIVERS_USB_CDC_H

#include "drivers/usb.h"
#include "types.h"

#ifndef __ASSEMBLY__

#define USB_CLASS_CDC	     0x02u
#define USB_CLASS_CDC_DATA   0x0au
#define USB_CDC_SUBCLASS_ECM 0x06u
#define USB_CDC_SUBCLASS_NCM 0x0du
#define USB_CDC_PROTOCOL_NTB 0x01u /* an NCM data interface (NCM 1.0, 4.5) */

/* The smallest segment an adapter may claim: one whole Ethernet frame (IEEE 802.3). */
#define USB_CDC_MIN_SEGMENT 1514u

/* What a CDC ECM adapter's configuration says. */
struct usb_cdc_ecm {
	u8 config_value; /* bConfigurationValue, for SET_CONFIGURATION */
	u8 control;	 /* the communication interface */
	u8 data;	 /* the data interface, and the alternate setting with its endpoints */
	u8 data_alt;
	u8 mac_string;		    /* iMACAddress: the string descriptor with its address */
	u16 max_segment;	    /* wMaxSegmentSize */
	struct usb_endpoint notify; /* interrupt IN on the control interface (may be absent) */
	struct usb_endpoint bulk_in, bulk_out; /* on the data interface */
	u8 ncm_capabilities; /* NCM only: bmNetworkCapabilities (NCM 1.0, 5.2.1) */
};

/*
 * Find a CDC ECM function in the configuration descriptor config (len bytes read): a
 * communication interface of subclass ECM with a header, a union naming it and its data
 * interface, and an Ethernet networking descriptor with a MAC address string and a
 * segment size of at least USB_CDC_MIN_SEGMENT; then an alternate setting of that data
 * interface with a bulk IN and a bulk OUT endpoint. Returns 0 and fills *out, or -1.
 */
int usb_cdc_ecm_find(const u8 *config, u32 len, struct usb_cdc_ecm *out);

/*
 * The same for a CDC NCM function (NCM 1.0, 5 and 6): a communication interface of
 * subclass NCM that also has the NCM functional descriptor, and a data interface setting
 * of protocol NTB with the bulk pair.
 */
int usb_cdc_ncm_find(const u8 *config, u32 len, struct usb_cdc_ecm *out);

/* What an NCM adapter's GET_NTB_PARAMETERS answer says (NCM 1.0, 6.2.1), checked. */
struct usb_ncm_params {
	u32 in_max, out_max;		/* dwNtbInMaxSize, dwNtbOutMaxSize */
	u16 out_divisor, out_remainder; /* where a datagram starts in an NTB sent */
	u16 out_alignment;		/* where an NDP starts: a multiple of this */
	u16 out_max_datagrams;		/* 0: no limit */
};

#define USB_NCM_PARAMS_LEN    28u
#define USB_NCM_NTB_MAX	      65535u /* the most a 16-bit NTB can hold */
#define USB_NCM_DATAGRAMS_MAX 64u    /* datagrams taken from one NTB received */

/*
 * Read a GET_NTB_PARAMETERS answer p (len bytes): 16-bit NTBs supported, sizes an NTB
 * of one whole frame fits in, a divisor and alignment that are powers of two (the
 * alignment 4 to 64) and a remainder under the divisor. False otherwise.
 */
bool usb_ncm_params(const u8 *p, u32 len, struct usb_ncm_params *out);

/* A datagram (Ethernet frame) in an NTB received: where it starts, and its length. */
struct usb_ncm_datagram {
	u16 offset, len;
};

/*
 * Read the 16-bit NTB ntb (len bytes received; NCM 1.0, 3.2 and 3.3): the NTH16 header
 * (its block length set, and an NDP), then each NDP16 (without CRCs) chained from it,
 * up to 4, and each datagram they point
 * to, into out (at most max). Every index and length is checked to lie inside the
 * block; every datagram must be a whole Ethernet frame. Returns how many datagrams, or
 * -1 if any of it is wrong (the whole NTB is then dropped).
 */
int usb_ncm_parse(const u8 *ntb, u32 len, struct usb_ncm_datagram *out, u32 max);

/*
 * Build a 16-bit NTB holding the one frame of len bytes into out (room for cap bytes):
 * the NTH16 with sequence number seq, an NDP16 at the alignment p asks, and the frame
 * where p's divisor and remainder put it. Returns the NTB's length, or 0 if it would
 * not fit in cap or p->out_max.
 */
u32 usb_ncm_build(u8 *out, u32 cap, u16 seq, const u8 *frame, u32 len,
		  const struct usb_ncm_params *p);

/*
 * Read the Ethernet address from the string descriptor s (len bytes read): exactly 12
 * hexadecimal digits in UTF-16LE (CDC ECM 1.2, table 3). False if it is anything else,
 * or a group (multicast) or all-zero address, which a card must not have.
 */
bool usb_cdc_mac(const u8 *s, u32 len, u8 mac[6]);

#endif /* !__ASSEMBLY__ */

#endif /* WYRM_DRIVERS_USB_CDC_H */
