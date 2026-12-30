/*
 * Project: Wyrm OS
 * Date: 2026-12-30
 * Authors: kwan, oda, sokpheng001
 *
 * Photos from the disk (include/photoload.h). The kernel never parses a PNG file itself:
 * it copies the file into the input area of the photo reader program, started with no
 * permissions, twice: once to learn how much room the picture needs, once to decode it
 * at the screen's size. It checks each answer's header before trusting its sizes; the
 * pixels themselves can hold any value, as each is only a colour.
 */

#include "exec.h"
#include "file.h"
#include "heap.h"
#include "photoload.h"
#include "thread.h"
#include "user.h"

/* Run the reader on in with arg and an output area of out_len bytes; its exit code. */
static int run(struct fat32 *fs, const u8 *in, usize in_len, u64 arg, u8 *out, usize out_len,
	       int *reader_exit)
{
	struct user_io io = {in, in_len, out, out_len};
	struct user_proc *p = exec_file_io(fs, PHOTOLOAD_READER, arg, 0, &io);

	if (!p)
		return PHOTOLOAD_NO_READER;
	while (!p->exited)
		thread_yield();
	*reader_exit = p->exit_code;
	user_release(p);
	return *reader_exit == PHOTORD_OK ? 0 : PHOTOLOAD_REFUSED;
}

static bool header_ok(const u8 *out, u32 w, u32 h, bool size_answer)
{
	const struct photo_header *hd = (const struct photo_header *)(const void *)out;

	if (hd->magic != PHOTO_MAGIC)
		return false;
	if (size_answer)
		return hd->width && hd->height && hd->work;
	return hd->width == w && hd->height == h && hd->work == 0;
}

int photoload_read(struct fat32 *fs, const char *name, u32 w, u32 h, u32 bg, u32 **pixels,
		   int *reader_exit)
{
	struct fat32_file file;
	u8 size[PHOTO_HEADER] __attribute__((aligned(8)));
	u8 *in = NULL, *out = NULL;
	usize out_len = 0;
	int rc;

	*pixels = NULL;
	*reader_exit = 0;
	if (w == 0 || h == 0 || w > PHOTO_MAX_SIDE || h > PHOTO_MAX_SIDE)
		return PHOTOLOAD_TOO_BIG;
	if (!fs || file_find(fs, name, &file) != 0 || file.directory || file.size == 0 ||
	    file.size > USER_IN_MAX)
		return PHOTOLOAD_NO_FILE;
	rc = PHOTOLOAD_NO_MEMORY;
	in = kmalloc(file.size);
	if (!in)
		goto done;
	rc = PHOTOLOAD_NO_FILE;
	if (file_read_at(fs, &file, 0, in, file.size) != (long)file.size)
		goto done;
	/* First run: the picture's size and the work room it needs. */
	rc = run(fs, in, file.size, 0, size, sizeof(size), reader_exit);
	if (rc)
		goto done;
	rc = PHOTOLOAD_BAD;
	if (!header_ok(size, 0, 0, true))
		goto done;
	/* Second run: the answer (header and w * h pixels) and the work room after it. */
	usize answer = PHOTO_HEADER + (usize)w * h * sizeof(u32);
	usize work = ((const struct photo_header *)(const void *)size)->work;

	rc = PHOTOLOAD_TOO_BIG;
	if (work > PHOTO_WORK_MAX || answer + work > USER_OUT_MAX)
		goto done;
	out_len = answer + work;
	rc = PHOTOLOAD_NO_MEMORY;
	out = kmalloc(out_len);
	if (!out)
		goto done;
	rc = run(fs, in, file.size, PHOTO_ARG(w, h, bg), out, out_len, reader_exit);
	if (rc)
		goto done;
	rc = PHOTOLOAD_BAD;
	if (!header_ok(out, w, h, false))
		goto done;
	/* Keep only the pixels. */
	rc = PHOTOLOAD_NO_MEMORY;
	*pixels = kmalloc((usize)w * h * sizeof(u32));
	if (!*pixels)
		goto done;
	const u32 *from = (const u32 *)(const void *)(out + PHOTO_HEADER);

	for (usize i = 0; i < (usize)w * h; i++)
		(*pixels)[i] = from[i] & 0xffffffu;
	rc = 0;
done:
	kfree(in);
	kfree(out);
	return rc;
}
