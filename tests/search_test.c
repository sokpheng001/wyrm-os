/*
 * Project: Wyrm OS
 * Date: 2026-12-29
 * Authors: kwan, oda, sokpheng001
 *
 * Host tests for the name search (lib/search.c): case, the order of the groups (start,
 * word start, elsewhere) and within them, spaces around the query, the limit, and empty
 * or missing input.
 */

#include "lib/search.h"

#include <stdio.h>

static int failures;

static void check(bool ok, const char *what)
{
	if (!ok) {
		printf("search_test: %s\n", what);
		failures++;
	}
}

static const char *const names[] = {"Files",	  "Terminal", "Text editor", "Notes",
				    "Ask the AI", "Settings", "HELLO.TXT",   "NOTES.TXT",
				    "HELLO.BIN",  "TESTDIR",  NULL,	     "my-notes"};
#define N ((u32)(sizeof(names) / sizeof(names[0])))

/* The matches for q equal want (count names' places, best first). */
static bool gives(const char *q, const u32 *want, u32 count)
{
	u32 out[N + 1];
	u32 n = search_names(q, names, N, out, N);

	if (n != count)
		return false;
	for (u32 i = 0; i < n; i++)
		if (out[i] != want[i])
			return false;
	return true;
}

int main(void)
{
	/* Starts first (apps before files, as listed), then word starts, then the rest. */
	check(gives("notes", (const u32[]){3, 7, 11}, 3), "notes: wrong order");
	check(gives("NoTeS", (const u32[]){3, 7, 11}, 3), "case counts");
	check(gives("  notes ", (const u32[]){3, 7, 11}, 3), "spaces around count");
	check(gives("t", (const u32[]){1, 2, 9, 4, 6, 7, 3, 5, 11}, 9),
	      "t: groups or their order wrong");
	check(gives("editor", (const u32[]){2}, 1), "a word inside not found");
	check(gives("txt", (const u32[]){6, 7}, 2), "a word after a dot not found");
	check(gives("hello.t", (const u32[]){6}, 1), "a dot in the query");
	check(gives("ext ed", (const u32[]){2}, 1), "a space in the query");
	check(gives("zzz", NULL, 0), "no match gives matches");
	check(gives("", NULL, 0) && gives("   ", NULL, 0), "an empty query matches");
	check(gives("notes.txt.", NULL, 0), "a query longer than the name matches");

	/* The limit keeps the best. */
	u32 out[2];

	check(search_names("t", names, N, out, 2) == 2 && out[0] == 1 && out[1] == 2,
	      "the limit does not keep the best");
	check(search_names(NULL, names, N, out, 2) == 0 && search_names("a", NULL, N, out, 2) == 0,
	      "missing input matches");

	if (failures) {
		printf("search_test: %d failure(s)\n", failures);
		return 1;
	}
	printf("search_test: all passed\n");
	return 0;
}
