#!/usr/bin/env python3
# Project: Wyrm OS
# Date: 2027-01-01
# Authors: kwan, oda, sokpheng001
#
# A tiny TCP echo server for the network boot runs (tests/boot_test.sh): it listens on
# 127.0.0.1 at the TCP port given, which a guest on QEMU's user network reaches as
# 10.0.2.2 at that port, so the runs need no internet. Each connection gets back every
# byte it sends, and is closed once the guest has closed its side. The port after it is
# left closed on purpose (the guest checks that a connection there is refused). It runs
# until it is stopped.
#
# usage: tcp_echo_server.py PORT

import socket
import sys
import threading


def echo(conn):
    total = 0
    with conn:
        conn.settimeout(30)
        try:
            while True:
                data = conn.recv(4096)
                if not data:
                    break
                conn.sendall(data)
                total += len(data)
        except OSError:
            pass
    print("tcp_echo_server: echoed %d bytes" % total, flush=True)


def main():
    port = int(sys.argv[1])
    sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    sock.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    sock.bind(("127.0.0.1", port))
    sock.listen(4)
    print("tcp_echo_server: ready on 127.0.0.1:%d" % port, flush=True)
    while True:
        conn, _ = sock.accept()
        threading.Thread(target=echo, args=(conn,), daemon=True).start()


if __name__ == "__main__":
    main()
