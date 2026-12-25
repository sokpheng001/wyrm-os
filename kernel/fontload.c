/*
 * Project: Wyrm OS
 * Date: 2026-12-23
 * Authors: kwan, oda, sokpheng001
 *
 * Fonts from the disk (include/fontload.h). The kernel never parses a font file itself:
 * it copies the file into the input area of the font reader program, started with no
 * permissions, waits for it to end, and checks the answer it hands back before keeping
 * it. A file that misleads the reader can make it crash or answer wrongly, and both are
 * refused here; it cannot reach anything outside the reader's own memory.
 */

#include "exec.h"
#include "fontload.h"
#include "file.h"
#include "heap.h"
#include "thread.h"
#include "user.h"

int fontload_read(struct fat32 *fs, const char *name, u32 first, u32 count, struct fontload *f)
{
	struct fat32_file file;

	f->answer = NULL;
	f->reader_exit = 0;
	if (!fs || file_find(fs, name, &file) != 0 || file.directory || file.size == 0 ||
	    file.size > USER_IN_MAX)
		return FONTLOAD_NO_FILE;
	usize out_len = FONTLOAD_ANSWER + sizeof(struct ttf_outline) + 8;
	u8 *in = kmalloc(file.size), *out = kmalloc(out_len);
	struct ttf_outline *work = kmalloc(sizeof(*work));
	int rc = FONTLOAD_NO_MEMORY;

	if (!in || !out || !work)
		goto done;
	rc = FONTLOAD_NO_FILE;
	if (file_read_at(fs, &file, 0, in, file.size) != (long)file.size)
		goto done;
	struct user_io io = {in, file.size, out, out_len};
	struct user_proc *p = exec_file_io(fs, FONTLOAD_READER, (u64)count << 32 | first, 0, &io);

	rc = FONTLOAD_NO_READER;
	if (!p)
		goto done;
	while (!p->exited)
		thread_yield();
	f->reader_exit = p->exit_code;
	user_release(p);
	rc = FONTLOAD_REFUSED;
	if (f->reader_exit != FONTRD_OK)
		goto done;
	rc = FONTLOAD_BAD;
	if (!fontout_check(out, out_len, first, count, &f->h, work))
		goto done;
	/* Keep only the answer's own bytes. */
	rc = FONTLOAD_NO_MEMORY;
	f->answer = kmalloc(f->h.bytes);
	if (!f->answer)
		goto done;
	for (u32 i = 0; i < f->h.bytes; i++)
		f->answer[i] = out[i];
	f->first = first;
	f->count = count;
	rc = 0;
done:
	kfree(in);
	kfree(out);
	kfree(work);
	return rc;
}

bool fontload_glyph(const struct fontload *f, u32 code, struct ttf_outline *o, u8 *status)
{
	if (!f->answer || code < f->first || code - f->first >= f->count)
		return false;
	usize at = FONTOUT_HEADER;

	/* Records vary in size: walk to the one wanted (each was checked already). */
	for (u32 c = f->first; at && c <= code; c++)
		at = fontout_glyph(f->answer, &f->h, at, c, o, status);
	return at != 0;
}

void fontload_free(struct fontload *f)
{
	kfree(f->answer);
	f->answer = NULL;
}
