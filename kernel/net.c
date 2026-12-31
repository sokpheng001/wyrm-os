/*
 * Project: Wyrm OS
 * Date: 2026-12-31
 * Authors: kwan, oda, sokpheng001
 *
 * The registered network cards (include/net.h).
 */

#include "net.h"

static const struct net_card *cards[NET_MAX_CARDS];
static int ncards;

bool net_register(const struct net_card *card)
{
	if (!card || !card->send || !card->recv || ncards == NET_MAX_CARDS)
		return false;
	cards[ncards++] = card;
	return true;
}

int net_count(void)
{
	return ncards;
}

const struct net_card *net_get(int i)
{
	return i >= 0 && i < ncards ? cards[i] : NULL;
}
