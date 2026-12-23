/*
 * Project: Wyrm OS
 * Date: 2026-12-24
 * Authors: kwan, oda, sokpheng001
 *
 * Fonts the user adds (include/fonts.h). The kernel keeps, per font, the reader's
 * checked answer and an index into it; nothing from the font file itself.
 */

#include "fonts.h"
#include "console.h"
#include "fontload.h"
#include "heap.h"
#include "syscall.h"

struct added {
	char name[FONTS_NAME_SIZE];
	struct fontload load;
	struct fonttext_font *text; /* NULL: a free slot */
};

static struct added added[FONTS_MAX];
static struct fonttext_work *work;
static long sample_win; /* the window showing a sample, or 0 */

static char upper(char c)
{
	return c >= 'a' && c <= 'z' ? (char)(c - 'a' + 'A') : c;
}

static bool same_name(const char *a, const char *b)
{
	while (*a && upper(*a) == upper(*b))
		a++, b++;
	return !*a && !*b;
}

static struct added *find(const char *name)
{
	for (u32 i = 0; i < FONTS_MAX; i++)
		if (added[i].text && same_name(added[i].name, name))
			return &added[i];
	return NULL;
}

int fonts_add(struct fat32 *fs, const char *name, int *reader_exit)
{
	u32 i = 0;
	usize n = 0;

	*reader_exit = 0;
	while (name[n])
		n++;
	if (n >= FONTS_NAME_SIZE)
		return FONTLOAD_NO_FILE;
	if (find(name))
		return FONTS_ALREADY;
	while (i < FONTS_MAX && added[i].text)
		i++;
	if (i == FONTS_MAX)
		return FONTS_FULL;
	if (!work && !(work = kmalloc(sizeof(*work))))
		return FONTLOAD_NO_MEMORY;
	struct added *a = &added[i];
	int rc = fontload_read(fs, name, FONTS_FIRST, FONTS_COUNT, &a->load);

	*reader_exit = a->load.reader_exit;
	if (rc != 0)
		return rc;
	a->text = kmalloc(sizeof(*a->text));
	if (!a->text ||
	    !fonttext_open(a->text, a->load.answer, &a->load.h, FONTS_FIRST, FONTS_COUNT, work)) {
		rc = a->text ? FONTLOAD_BAD : FONTLOAD_NO_MEMORY;
		kfree(a->text);
		a->text = NULL;
		fontload_free(&a->load);
		return rc;
	}
	for (usize k = 0; k <= n; k++)
		a->name[k] = upper(name[k]);
	return 0;
}

const char *fonts_name(u32 i)
{
	for (u32 k = 0, seen = 0; k < FONTS_MAX; k++)
		if (added[k].text && seen++ == i)
			return added[k].name;
	return NULL;
}

const char *fonts_name_of(const struct fonttext_font *f)
{
	for (u32 i = 0; f && i < FONTS_MAX; i++)
		if (added[i].text == f)
			return added[i].name;
	return NULL;
}

const struct fonttext_font *fonts_find(const char *name)
{
	struct added *a = find(name);

	return a ? a->text : NULL;
}

long fonts_show(const char *name)
{
	struct added *a = find(name);

	if (!a)
		return -SYS_ENOENT;
	u32 *pixels = kmalloc((usize)FONTTEXT_SAMPLE_W * FONTTEXT_SAMPLE_H * sizeof(u32));

	if (!pixels)
		return -SYS_ENOMEM;
	struct gfx_surface s = {pixels, FONTTEXT_SAMPLE_W, FONTTEXT_SAMPLE_H, FONTTEXT_SAMPLE_W};
	u32 inked = fonttext_sample(&s, a->text, a->name, work);

	if (sample_win > 0)
		console_win_close((u32)sample_win);
	sample_win = console_win_open(FONTTEXT_SAMPLE_W, FONTTEXT_SAMPLE_H, a->name);
	if (sample_win > 0)
		console_win_put((u32)sample_win, 0, 0, FONTTEXT_SAMPLE_W, FONTTEXT_SAMPLE_H,
				pixels);
	long rc = sample_win > 0 ? (long)inked : sample_win;

	if (sample_win < 0)
		sample_win = 0;
	kfree(pixels);
	return rc;
}
