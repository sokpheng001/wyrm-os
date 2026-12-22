/*
 * Project: Wyrm OS
 * Date: 2026-12-22
 * Authors: kwan, oda, sokpheng001
 *
 * Prints each proportional family's advances (tenths of a unit), as tests/mkfont_test.sh
 * gives tests/font_check.py: "family weight a32 ... a126", Bold with its wider spacing.
 */

#include "lib/stroke.h"

int printf(const char *fmt, ...);

int main(void)
{
	static const struct {
		const char *name;
		const struct stroke_family *f;
	} fams[] = {{"sans", &stroke_wyrm_sans},
		    {"rounded", &stroke_wyrm_rounded},
		    {"serif", &stroke_wyrm_serif},
		    {"simple", &stroke_wyrm_simple}};

	for (unsigned i = 0; i < 4; i++)
		for (unsigned bold = 0; bold < 2; bold++) {
			printf("%s %s", fams[i].name, bold ? "bold" : "regular");
			for (unsigned c = STROKE_FIRST; c <= STROKE_LAST; c++)
				printf(" %u",
				       fams[i].f->advance[c - STROKE_FIRST] +
					   (bold && c != ' ' ? 2u * fams[i].f->bold_bear : 0u));
			printf("\n");
		}
	return 0;
}
