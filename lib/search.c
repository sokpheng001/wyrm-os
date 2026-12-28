/*
 * Project: Wyrm OS
 * Date: 2026-12-29
 * Authors: kwan, oda, sokpheng001
 *
 * Name search (include/lib/search.h): a plain scan of each name, which is plenty for the
 * few dozen names the ask field offers.
 */

#include "lib/search.h"

static char lower(char c)
{
	return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c;
}

static bool word_break(char c)
{
	return c == ' ' || c == '.' || c == '-' || c == '_';
}

/* True if name has the len characters of q at i, without case. */
static bool at(const char *name, usize i, const char *q, usize len)
{
	for (usize k = 0; k < len; k++)
		if (!name[i + k] || lower(name[i + k]) != lower(q[k]))
			return false;
	return true;
}

/* How well name matches q (len characters): 0 starts with it, 1 a word starts with it,
 * 2 contains it elsewhere, 3 no match. */
static u32 rank(const char *name, const char *q, usize len)
{
	u32 best = 3;

	for (usize i = 0; name[i]; i++) {
		if (!at(name, i, q, len))
			continue;
		if (i == 0)
			return 0;
		if (word_break(name[i - 1]))
			best = 1;
		else if (best > 2)
			best = 2;
	}
	return best;
}

u32 search_names(const char *query, const char *const *names, u32 n, u32 *out, u32 max)
{
	usize len = 0;
	u32 count = 0;

	if (!query || !names)
		return 0;
	while (*query == ' ')
		query++;
	while (query[len])
		len++;
	while (len && query[len - 1] == ' ')
		len--;
	if (!len)
		return 0;
	for (u32 group = 0; group < 3; group++)
		for (u32 i = 0; i < n && count < max; i++)
			if (names[i] && rank(names[i], query, len) == group)
				out[count++] = i;
	return count;
}
