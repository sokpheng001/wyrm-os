#!/usr/bin/env python3
# Project: Wyrm OS
# Date: 2026-12-31
# Authors: kwan, oda, sokpheng001
#
# A tiny DNS server for the network boot runs (tests/boot_test.sh), written from RFC 1035:
# it listens on 127.0.0.1 at the UDP port given, which a guest on QEMU's user network
# reaches as 10.0.2.2 at that port, so the runs need no internet. It knows two names:
#   wyrm-test.example        A 192.0.2.44
#   alias.wyrm-test.example  CNAME wyrm-test.example (and that A record)
# Every other name gets NXDOMAIN. It runs until it is stopped.
#
# usage: dns_server.py PORT

import socket
import struct
import sys

ADDRESS = bytes([192, 0, 2, 44])
NAME = "wyrm-test.example"
ALIAS = "alias.wyrm-test.example"


def read_question(msg):
    """The question's name (lower case) and the offset after its type and class."""
    labels = []
    at = 12
    while True:
        n = msg[at]
        at += 1
        if n == 0:
            break
        if n > 63:
            raise ValueError("compressed or reserved label in a question")
        labels.append(msg[at:at + n].decode("ascii").lower())
        at += n
    return ".".join(labels), at + 4


def encode(name):
    out = b""
    for label in name.split("."):
        out += bytes([len(label)]) + label.encode("ascii")
    return out + b"\0"


def answer(msg):
    ident, flags, qdcount = struct.unpack(">HHH", msg[:6])
    if flags & 0x8000 or qdcount != 1:
        return None
    name, end = read_question(msg)
    qtype, qclass = struct.unpack(">HH", msg[end - 4:end])
    question = msg[12:end]
    records = b""
    count = 0
    rcode = 0
    if name in (NAME, ALIAS) and qtype == 1 and qclass == 1:
        owner = b"\xc0\x0c"  # a pointer to the question's name
        if name == ALIAS:
            target = encode(NAME)
            records += owner + struct.pack(">HHIH", 5, 1, 60, len(target)) + target
            owner = bytes([0xC0, 12 + len(question) + 12])  # the CNAME's target
            count += 1
        records += owner + struct.pack(">HHIH", 1, 1, 300, 4) + ADDRESS
        count += 1
    else:
        rcode = 3  # NXDOMAIN
    header = struct.pack(">HHHHHH", ident, 0x8180 | rcode, 1, count, 0, 0)
    return header + question + records


def main():
    port = int(sys.argv[1])
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.bind(("127.0.0.1", port))
    print("dns_server: ready on 127.0.0.1:%d" % port, flush=True)
    while True:
        msg, peer = sock.recvfrom(512)
        try:
            reply = answer(msg)
        except (ValueError, IndexError, UnicodeDecodeError, struct.error):
            reply = None
        if reply:
            sock.sendto(reply, peer)


if __name__ == "__main__":
    main()
