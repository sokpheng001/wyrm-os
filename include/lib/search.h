/*
 * Project: Wyrm OS
 * Date: 2026-12-29
 * Authors: kwan, oda, sokpheng001
 *
 * Name search for the dock's ask field (lib/search.c): which of a list of names (apps,
 * files) match what was typed, best first. Letters are compared without case; spaces
 * around the query do not count. A name matches if it contains the query; names that
 * start with it come first, then those with a word starting with it (after a space, a
 * dot, a dash or an underscore), then the rest, each group in the list's order.
 */

#ifndef WYRM_LIB_SEARCH_H
#define WYRM_LIB_SEARCH_H

#include "types.h"

#ifndef __ASSEMBLY__

/*
 * Put the places in names (n of them) of the names matching query into out, best first,
 * at most max; returns how many. An empty query (or one of spaces only) matches nothing;
 * NULL names never match.
 */
u32 search_names(const char *query, const char *const *names, u32 n, u32 *out, u32 max);

#endif /* __ASSEMBLY__ */

#endif /* WYRM_LIB_SEARCH_H */
