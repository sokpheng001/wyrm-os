#!/bin/sh
# Project: Wyrm OS
# Date: 2026-12-29
# Authors: kwan, oda, sokpheng001
#
# Build the boot tests' host tool tests/fatfile.c (files put on or read from a copy of
# the test disk through fs/fat32.c) as build/host/fatfile.

set -eu

HOSTCC=${HOSTCC:-cc}
OUT=build/host
mkdir -p "$OUT"

$HOSTCC -std=c17 -O2 -Wall -Wextra -Werror -ffreestanding -fno-builtin \
    -Dmemset=lib_memset -Dmemcpy=lib_memcpy -Dstrlen=lib_strlen \
    -Iinclude \
    tests/fatfile.c fs/fat32.c kernel/block.c lib/string.c -o "$OUT/fatfile"
