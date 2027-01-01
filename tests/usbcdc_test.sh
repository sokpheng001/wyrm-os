#!/bin/sh
# Project: Wyrm OS
# Date: 2027-01-01
# Authors: kwan, oda, sokpheng001
#
# Builds the USB Ethernet (CDC ECM) descriptor code (drivers/usb/cdc.c) for the host,
# with the address and undefined behaviour sanitizers where the compiler has them, and
# runs tests/usbcdc_test.c.

set -eu

HOSTCC=${HOSTCC:-cc}
OUT=build/host
mkdir -p "$OUT"

SAN="-fsanitize=address,undefined -fno-sanitize-recover=all"
if ! echo 'int main(void){return 0;}' | $HOSTCC $SAN -x c - -o "$OUT/san_probe" 2>/dev/null; then
    SAN=
fi

$HOSTCC -std=c17 -O1 -g -Wall -Wextra -Werror -ffreestanding -fno-builtin $SAN -Iinclude \
    tests/usbcdc_test.c drivers/usb/cdc.c -o "$OUT/usbcdc_test"

"$OUT/usbcdc_test"
