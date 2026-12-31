/*
 * Project: Wyrm OS
 * Date: 2027-01-01
 * Authors: kwan, oda, sokpheng001
 *
 * NETTEST.BIN: checks the network system calls, run by the network self-test on QEMU's
 * user network with the boot run's DNS and TCP echo servers at 10.0.2.2. Exits with 0
 * when every check holds, or the number of the first that failed. Argument 0 (with the
 * network permission): names looked up (one found, one missing, one not a host name),
 * a connection to the echo server (a second one refused while it is open), 2000 bytes
 * sent and read back unchanged, a bad buffer and another handle refused, the connection
 * closed, and a closed port refusing. 1 (without the permission): every call refused.
 * 2 (with it): connects and ends without closing, which the kernel must clean up.
 */

#include "wyrm.h"

#define NETTEST_BYTES 2000
#define ECHO_PORT     7777
#define GATEWAY	      WYRM_IPV4(10, 0, 2, 2)

static long lookup(const char *name)
{
	wyrm_word n = 0;

	while (name[n])
		n++;
	return wyrm_net_lookup(name, n);
}

static long full(void)
{
	unsigned char out[NETTEST_BYTES], back[NETTEST_BYTES];

	if (lookup("wyrm-test.example") != (long)WYRM_IPV4(192, 0, 2, 44))
		return 1;
	if (lookup("missing.wyrm-test.example") != -SYS_ENOENT)
		return 2;
	if (lookup("bad..name") != -SYS_EINVAL)
		return 3;
	long h = wyrm_tcp_connect(GATEWAY, ECHO_PORT);

	if (h < 0)
		return 4;
	if (wyrm_tcp_connect(GATEWAY, ECHO_PORT) != -SYS_EBUSY)
		return 5;
	for (int i = 0; i < NETTEST_BYTES; i++)
		out[i] = (unsigned char)(i * 11 + 5);
	if (wyrm_tcp_send(h, out, NETTEST_BYTES) != NETTEST_BYTES)
		return 6;
	long have = 0;

	while (have < NETTEST_BYTES) {
		long n = wyrm_tcp_recv(h, back + have, (wyrm_word)(NETTEST_BYTES - have), 5000);

		if (n <= 0)
			return 7;
		have += n;
	}
	for (int i = 0; i < NETTEST_BYTES; i++)
		if (back[i] != out[i])
			return 8;
	if (wyrm_tcp_send(h, (const void *)16, 4) != -SYS_EFAULT ||
	    wyrm_tcp_recv(h + 1, back, 4, 0) != -SYS_EBADF)
		return 9;
	if (wyrm_tcp_close(h) != 0 || wyrm_tcp_close(h) != -SYS_EBADF)
		return 10;
	if (wyrm_tcp_connect(GATEWAY, ECHO_PORT + 1) != -SYS_ECONNREFUSED)
		return 11;
	return 0;
}

long main(long arg)
{
	unsigned char out[4] = {1, 2, 3, 4}, back[4];

	switch (arg) {
	case 0:
		return full();
	case 1:
		return lookup("wyrm-test.example") == -SYS_EPERM &&
			       wyrm_tcp_connect(GATEWAY, ECHO_PORT) == -SYS_EPERM &&
			       wyrm_tcp_send(1, out, 1) == -SYS_EPERM &&
			       wyrm_tcp_recv(1, back, 1, 0) == -SYS_EPERM
			   ? 0
			   : 1;
	case 2:
		return wyrm_tcp_connect(GATEWAY, ECHO_PORT) > 0 ? 0 : 1;
	default:
		return -1;
	}
}
