/*
 * Project: Wyrm OS
 * Date: 2026-12-31
 * Authors: kwan, oda, sokpheng001
 *
 * Network self-test (make KERNEL_TEST=net), for a board whose first card sits on QEMU's
 * user network: the guest is 10.0.2.15 and the gateway 10.0.2.2. Frames of a wrong size
 * must be refused by the card's driver. Then the IPv4 stack (lib/netstack.c) on that
 * card: without an address it pings nothing and a mask with a hole is refused; the
 * stack started at boot (net_start) must have QEMU's address, gateway and DNS server
 * from its DHCP server; through it the gateway's Ethernet address is asked with ARP and
 * the gateway pinged (ICMP echo), and no one is found at an unused address. Last, names
 * are looked up with DNS at the boot run's own server (tests/dns_server.py, on the
 * host's 127.0.0.1:53535, which the guest reaches as 10.0.2.2:53535): a name, a name
 * through a CNAME, a name that does not exist, and a bad name not asked at all. Then TCP
 * (lib/netstack_tcp.c): a connection to the boot run's echo server (tests/tcp_echo_server.py,
 * the host's 127.0.0.1:7777, the guest's 10.0.2.2:7777) sends a few kilobytes in several
 * segments, reads every byte back unchanged and closes from both ends; one to the port
 * after it, where nothing listens, is refused. Last, the network system calls from a
 * program (NETTEST.BIN, user/c/nettest.c): with the network permission it looks names up
 * and echoes through a connection; without it every call is refused; and a connection
 * a program leaves open is reset when it ends, so the next one can connect.
 */

#include "exec.h"
#include "file.h"
#include "lib/kprintf.h"
#include "lib/netstack.h"
#include "lib/string.h"
#include "net.h"
#include "perm.h"
#include "random.h"
#include "selftest.h"
#include "thread.h"
#include "time.h"
#include "user.h"

#if defined(KERNEL_TEST_NET)
#define PING_WAIT_MS   3000u
#define NOBODY_WAIT_MS 1500u
#define DNS_WAIT_MS    3000u
#define TEST_DNS_PORT  53535u
#define TCP_WAIT_MS    5000u
#define TEST_TCP_PORT  7777u
#define TCP_TEST_BYTES 3000u /* more than two full segments */

static const u8 guest_ip[4] = {10, 0, 2, 15};
static const u8 gateway_ip[4] = {10, 0, 2, 2};
static const u8 dns_ip[4] = {10, 0, 2, 3};
static const u8 nobody_ip[4] = {10, 0, 2, 99};
static const u8 netmask[4] = {255, 255, 255, 0};
static const u8 bad_mask[4] = {255, 0, 255, 0};

static struct netstack stack;

/* A random local port above the well-known and registered ones (RFC 6056). */
static u16 random_port(void)
{
	u16 r;

	random_bytes(&r, sizeof(r));
	return (u16)(49152u + r % 16384u);
}

static u32 random_iss(void)
{
	u32 r;

	random_bytes(&r, sizeof(r));
	return r;
}

static u8 tcp_byte(u32 i)
{
	return (u8)(i * 7u + (i >> 8));
}

/* Run NETTEST.BIN with arg and perms to its end: its exit code, or -99 if it could not
 * run or did not end in time. */
static int selftest_program(u64 arg, u32 perms)
{
	struct user_proc *p = exec_file(file_get_volume(), "NETTEST.BIN", arg, perms);
	int code = -99;

	if (!p)
		return code;
	for (u32 spins = 0; thread_count() > 1 && spins < 100000; spins++)
		thread_yield();
	if (thread_count() == 1)
		code = p->exit_code;
	user_release(p);
	return code;
}

/* The network system calls from programs, whose names go to the boot run's own DNS
 * server (as the stack's DNS server, for this test only). */
static void selftest_programs(struct netstack *s)
{
	u8 dns[4];
	u16 dns_port = s->dns_server_port;

	memcpy(dns, s->dns, sizeof(dns));
	memcpy(s->dns, gateway_ip, sizeof(dns));
	s->dns_server_port = TEST_DNS_PORT;
	int with = selftest_program(0, PERM_NETWORK);
	int without = selftest_program(1, PERM_NONE);
	int left = selftest_program(2, PERM_NETWORK);
	int again = left == 0 ? selftest_program(0, PERM_NETWORK) : -99;

	memcpy(s->dns, dns, sizeof(dns));
	s->dns_server_port = dns_port;

	kprintf("Self-test: net programs: lookups and a TCP echo %d, without the permission %d, "
		"a connection left open %d, then again %d%s\n",
		with, without, left, again,
		with == 0 && without == 0 && left == 0 && again == 0 ? "" : " FAILED");
}

/* A TCP echo through the host's echo server, then a refused port. */
static void selftest_tcp(struct netstack *s)
{
	static u8 out[TCP_TEST_BYTES], back[TCP_TEST_BYTES];
	u32 have = 0, got = 0;
	bool same = true;

	for (u32 i = 0; i < TCP_TEST_BYTES; i++)
		out[i] = tcp_byte(i);
	enum netstack_tcp_result r = netstack_tcp_connect(s, gateway_ip, TEST_TCP_PORT,
							  random_port(), random_iss(), TCP_WAIT_MS);
	if (r == NETSTACK_TCP_OK)
		r = netstack_tcp_send(s, out, TCP_TEST_BYTES, TCP_WAIT_MS);
	while (r == NETSTACK_TCP_OK && have < TCP_TEST_BYTES) {
		r = netstack_tcp_recv(s, back + have, TCP_TEST_BYTES - have, TCP_WAIT_MS, &got);
		have += got;
	}
	for (u32 i = 0; i < have; i++)
		same = same && back[i] == out[i];
	if (r == NETSTACK_TCP_OK)
		r = netstack_tcp_close(s, TCP_WAIT_MS);
	u32 mss = s->tcp.snd_mss;
	bool closed = s->tcp.state == NETSTACK_TCP_TIME_WAIT;
	enum netstack_tcp_result refused = netstack_tcp_connect(
	    s, gateway_ip, TEST_TCP_PORT + 1u, random_port(), random_iss(), TCP_WAIT_MS);
	bool ok = r == NETSTACK_TCP_OK && have == TCP_TEST_BYTES && same && closed &&
		  refused == NETSTACK_TCP_REFUSED;

	kprintf("Self-test: net TCP echo of %u bytes from 10.0.2.2:%u (MSS %u): %s%s, closed: %s, "
		"port %u: %s%s\n",
		have, TEST_TCP_PORT, mss, netstack_tcp_text(r), same ? "" : ", CHANGED",
		closed ? "yes" : "no", TEST_TCP_PORT + 1u, netstack_tcp_text(refused),
		ok ? "" : " FAILED");
	if (ok)
		selftest_programs(s);
}

void selftest_net(void)
{
	const struct net_card *c = net_get(0);
	static u8 frame[NET_FRAME_MAX + 1];
	u32 rtt = 0;

	if (!c) {
		kprintf("Self-test: net FAILED, no network card\n");
		return;
	}
	/* Wrong sizes are refused before anything reaches the card. */
	bool refused = !c->send(c->ctx, frame, NET_FRAME_MIN - 1) &&
		       !c->send(c->ctx, frame, NET_FRAME_MAX + 1) && !c->send(c->ctx, NULL, 60);

	netstack_init(&stack, c, time_uptime_ms);
	enum netstack_ping none = netstack_ping(&stack, gateway_ip, 1, PING_WAIT_MS, &rtt);
	bool hole = netstack_set_address(&stack, guest_ip, bad_mask, gateway_ip);

	if (!refused || none != NETSTACK_PING_NO_ADDRESS || hole ||
	    !netstack_set_address(&stack, guest_ip, netmask, gateway_ip)) {
		kprintf("Self-test: net FAILED, wrong sizes %s, ping without an address: %s, "
			"mask with a hole %s\n",
			refused ? "refused" : "SENT", netstack_ping_text(none),
			hole ? "TAKEN" : "refused");
		return;
	}
	kprintf("Self-test: net wrong sizes refused, no ping without an address, mask with a "
		"hole refused\n");

	/* From here on the stack started at boot, with its address from DHCP. */
	struct netstack *s = net_stack();

	if (!s || !s->has_address || !inet_same_ip(s->ip, guest_ip) ||
	    !inet_same_ip(s->mask, netmask) || !inet_same_ip(s->gateway, gateway_ip) ||
	    !s->has_dns || !inet_same_ip(s->dns, dns_ip)) {
		kprintf("Self-test: net FAILED, not QEMU's address, gateway and DNS from DHCP\n");
		return;
	}
	kprintf("Self-test: net DHCP gave 10.0.2.15/24, gateway 10.0.2.2, DNS 10.0.2.3\n");

	enum netstack_ping r = netstack_ping(s, gateway_ip, 1, PING_WAIT_MS, &rtt);
	u8 mac[NET_MAC_SIZE] = {0};

	if (r != NETSTACK_PING_OK || !netstack_resolve(s, gateway_ip, mac, 0)) {
		kprintf("Self-test: net FAILED, ping 10.0.2.2: %s\n", netstack_ping_text(r));
		return;
	}
	kprintf("Self-test: net ping 10.0.2.2: reply in %u ms, gateway at "
		"%02x:%02x:%02x:%02x:%02x:%02x\n",
		rtt, mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);

	r = netstack_ping(s, nobody_ip, 2, NOBODY_WAIT_MS, &rtt);
	kprintf("Self-test: net ping 10.0.2.99: %s%s (%lu frames read, %lu dropped)\n",
		netstack_ping_text(r), r == NETSTACK_PING_NO_ARP ? "" : ", FAILED",
		(unsigned long)s->stats.received, (unsigned long)s->stats.dropped);
	if (r != NETSTACK_PING_NO_ARP)
		return;

	static const char *names[3] = {"wyrm-test.example", "alias.wyrm-test.example",
				       "missing.wyrm-test.example"};
	enum netstack_lookup got[4];
	u8 ip[3][4] = {{0}};

	for (u32 i = 0; i < 4; i++) {
		u16 id_port[2];

		random_bytes(id_port, sizeof(id_port));
		/* A random port above the well-known and registered ones. */
		got[i] = netstack_lookup_at(
		    s, gateway_ip, TEST_DNS_PORT, i < 3 ? names[i] : "bad..name", id_port[0],
		    (u16)(49152u + id_port[1] % 16384u), DNS_WAIT_MS, ip[i < 3 ? i : 0]);
	}
	bool ok = got[0] == NETSTACK_LOOKUP_OK && got[1] == NETSTACK_LOOKUP_OK &&
		  got[2] == NETSTACK_LOOKUP_NO_NAME && got[3] == NETSTACK_LOOKUP_BAD_NAME;

	kprintf("Self-test: net DNS %s is %u.%u.%u.%u, %s is %u.%u.%u.%u, %s: %s, bad..name: "
		"%s%s\n",
		names[0], ip[0][0], ip[0][1], ip[0][2], ip[0][3], names[1], ip[1][0], ip[1][1],
		ip[1][2], ip[1][3], names[2], netstack_lookup_text(got[2]),
		netstack_lookup_text(got[3]), ok ? "" : " FAILED");
	if (ok)
		selftest_tcp(s);
}
#endif
