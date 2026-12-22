/*
 * Project: Wyrm OS
 * Date: 2026-12-22
 * Authors: kwan, oda, sokpheng001
 *
 * Prints what tests/mkfont_test.sh gives tests/font_check.py: each proportional family's
 * advances (tenths of a unit), "family weight a32 ... a126", Bold with its wider spacing;
 * or, with the argument "ink", every glyph as the kernel draws it at COV_SCALE, its left
 * edge COV_X pixels in: "family weight code" and then COV_H rows of COV_W pixels, '#'
 * fully covered, '.' not at all, '+' in part.
 */

#include "lib/gfx.h"
#include "lib/stroke.h"

int printf(const char *fmt, ...);
int putchar(int c);

#define COV_SCALE 8u
#define COV_X	  4
#define COV_W	  80
#define COV_H	  ((int)STROKE_CELL_H(COV_SCALE))

static void ink(const char *name, const struct stroke_family *f, unsigned bold)
{
	static u32 pixels[COV_W * STROKE_CELL_H(COV_SCALE)];
	static u8 scratch[STROKE_PROP_SCRATCH(COV_SCALE)];
	struct gfx_surface s = {pixels, COV_W, (u32)COV_H, COV_W};

	for (char c = '!'; c <= '~'; c++) {
		for (int i = 0; i < COV_W * COV_H; i++)
			pixels[i] = 0;
		stroke_prop_text(&s, gfx_surface_rect(&s), COV_X, 0, f, &c, 1, COV_SCALE,
				 bold ? STROKE_BOLD : STROKE_REGULAR, 0xffffff, scratch);
		printf("%s %s %d\n", name, bold ? "bold" : "regular", c);
		for (int y = 0; y < COV_H; y++) {
			for (int x = 0; x < COV_W; x++) {
				u32 a = pixels[y * COV_W + x] & 0xff;

				putchar(a == 255 ? '#' : a ? '+' : '.');
			}
			putchar('\n');
		}
	}
}

int main(int argc, char **argv)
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
			if (argc > 1 && argv[1][0] == 'i') {
				ink(fams[i].name, fams[i].f, bold);
				continue;
			}
			printf("%s %s", fams[i].name, bold ? "bold" : "regular");
			for (unsigned c = STROKE_FIRST; c <= STROKE_LAST; c++)
				printf(" %u",
				       fams[i].f->advance[c - STROKE_FIRST] +
					   (bold && c != ' ' ? 2u * fams[i].f->bold_bear : 0u));
			printf("\n");
		}
	return 0;
}
