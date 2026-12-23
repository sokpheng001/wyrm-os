/*
 * Project: Wyrm OS
 * Date: 2026-12-23
 * Authors: kwan, oda, sokpheng001
 *
 * CHELLO.BIN: the first user program written in C (user/README.md). Prints a greeting
 * and its argument times six, worked out and written as decimal digits on its own stack,
 * picks a word with a switch (a jump table in the constants), and exits with its
 * argument plus two, so the kernel can tell it ran with the argument it was given.
 */

#include "wyrm.h"

static unsigned long length(const char *s)
{
	unsigned long n = 0;

	while (s[n])
		n++;
	return n;
}

static void say(const char *s)
{
	wyrm_write(s, length(s));
}

/* v as decimal digits ending at end; returns where they start. */
static char *decimal(unsigned long v, char *end)
{
	do
		*--end = (char)('0' + v % 10);
	while (v /= 10);
	return end;
}

static const char *parity(long v)
{
	switch (v % 4) {
	case 0:
		return "a multiple of four";
	case 1:
		return "one more than a multiple of four";
	case 2:
		return "two more than a multiple of four";
	case 3:
		return "three more than a multiple of four";
	default:
		return "negative";
	}
}

long main(long arg)
{
	char buf[64], *end = buf + sizeof(buf), *p;

	say("Hello from CHELLO.BIN, written in C!\n");
	*--end = '\n';
	p = decimal((unsigned long)arg * 6, end);
	p -= 3;
	p[0] = ' ';
	p[1] = '=';
	p[2] = ' ';
	p = decimal(6, p);
	p -= 3;
	p[0] = ' ';
	p[1] = 'x';
	p[2] = ' ';
	p = decimal((unsigned long)arg, p);
	wyrm_write(p, (wyrm_word)(buf + sizeof(buf) - p));
	say("The argument is ");
	say(parity(arg));
	say(".\n");
	return arg + 2;
}
