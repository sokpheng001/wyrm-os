/*
 * Project: Wyrm OS
 * Date: 2026-12-29
 * Authors: kwan, oda, sokpheng001
 *
 * The settings file on a FAT32 volume (include/fs/settings_file.h).
 */

#include "fs/settings_file.h"

/* Read name and take it as settings: 1 taken, 0 not there, -1 refused or unreadable. */
static int read_one(struct fat32 *fs, const char *name, struct settings *out)
{
	static char text[SETTINGS_MAX];
	struct fat32_file f;

	if (fat32_find(fs, name, &f) != 0)
		return 0;
	if (f.directory || f.size > SETTINGS_MAX ||
	    fat32_read(fs, &f, 0, text, f.size) != (long)f.size)
		return -1;
	return settings_parse(text, f.size, out) ? 1 : -1;
}

int settings_file_load(struct fat32 *fs, struct settings *out)
{
	int r;

	settings_defaults(out);
	if (!fs)
		return SETTINGS_FROM_NONE;
	r = read_one(fs, SETTINGS_FILE, out);
	if (r != 0)
		return r > 0 ? SETTINGS_FROM_FILE : SETTINGS_FROM_BAD;
	r = read_one(fs, SETTINGS_FILE_NEW, out);
	if (r != 0)
		return r > 0 ? SETTINGS_FROM_NEW : SETTINGS_FROM_BAD;
	return SETTINGS_FROM_NONE;
}

int settings_file_save(struct fat32 *fs, const struct settings *s)
{
	static char text[SETTINGS_MAX];
	struct fat32_file f;
	usize len = settings_format(s, text, sizeof(text));

	if (!fs || !len)
		return -SETTINGS_SAVE_BAD;
	/* A SETTINGS.NEW left by a save cut short goes first. */
	if (fat32_find(fs, SETTINGS_FILE_NEW, &f) == 0 && fat32_delete(fs, SETTINGS_FILE_NEW) != 0)
		return -SETTINGS_SAVE_OLD_NEW;
	if (fat32_create(fs, SETTINGS_FILE_NEW, text, (u32)len, NULL) != 0)
		return -SETTINGS_SAVE_NEW;
	if (fat32_find(fs, SETTINGS_FILE, &f) == 0 && fat32_delete(fs, SETTINGS_FILE) != 0)
		return -SETTINGS_SAVE_OLD;
	if (fat32_create(fs, SETTINGS_FILE, text, (u32)len, NULL) != 0)
		return -SETTINGS_SAVE_FILE;
	return fat32_delete(fs, SETTINGS_FILE_NEW) == 0 ? 0 : -SETTINGS_SAVE_DONE_NEW;
}

const char *settings_file_step(int step)
{
	static const char *const steps[] = {
	    [SETTINGS_SAVE_BAD] = "checking the settings",
	    [SETTINGS_SAVE_OLD_NEW] = "deleting the " SETTINGS_FILE_NEW " left before",
	    [SETTINGS_SAVE_NEW] = "creating " SETTINGS_FILE_NEW,
	    [SETTINGS_SAVE_OLD] = "deleting " SETTINGS_FILE,
	    [SETTINGS_SAVE_FILE] = "creating " SETTINGS_FILE,
	    [SETTINGS_SAVE_DONE_NEW] = "deleting " SETTINGS_FILE_NEW,
	};

	return step >= SETTINGS_SAVE_BAD && step <= SETTINGS_SAVE_DONE_NEW ? steps[step] : NULL;
}
