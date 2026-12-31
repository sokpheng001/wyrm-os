#!/bin/sh
# Project: Wyrm OS
# Date: 2026-12-31
# Authors: kwan, oda, sokpheng001
#
# Builds the Internet packets (lib/inet.c), DHCP messages (lib/dhcp.c) and the IPv4
# stack (lib/netstack.c, lib/netstack_tcp.c) for the host, with the address and undefined behaviour
# sanitizers where the compiler has them, and runs tests/netstack_test.c (the host C
# library's memcpy and memset stand in for lib/string.c's).

set -eu

HOSTCC=${HOSTCC:-cc}
OUT=build/host
mkdir -p "$OUT"

SAN="-fsanitize=address,undefined -fno-sanitize-recover=all"
if ! echo 'int main(void){return 0;}' | $HOSTCC $SAN -x c - -o "$OUT/san_probe" 2>/dev/null; then
    SAN=
fi

$HOSTCC -std=c17 -O1 -g -Wall -Wextra -Werror -ffreestanding $SAN -Iinclude \
    tests/netstack_test.c lib/inet.c lib/dhcp.c lib/dns.c lib/netstack.c lib/netstack_tcp.c -o "$OUT/netstack_test"

"$OUT/netstack_test"
