/*
 * Project: Wyrm OS
 * Date: 2027-01-01
 * Authors: kwan, oda, sokpheng001
 *
 * USB Ethernet adapters of the CDC Ethernet Control Model (drivers/usb/cdc.c), from
 * USB CDC 1.2 (sections 4 and 5.2.3) and its ECM subclass 1.2 (section 5.4): finding the
 * control and data interfaces and their endpoints in a configuration descriptor, and
 * the adapter's Ethernet address in its string descriptor. Free of any host controller,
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
 * Read the Ethernet address from the string descriptor s (len bytes read): exactly 12
 * hexadecimal digits in UTF-16LE (CDC ECM 1.2, table 3). False if it is anything else,
 * or a group (multicast) or all-zero address, which a card must not have.
 */
bool usb_cdc_mac(const u8 *s, u32 len, u8 mac[6]);

#endif /* !__ASSEMBLY__ */

#endif /* WYRM_DRIVERS_USB_CDC_H */
