/*
 * Project: Wyrm OS
 * Date: 2026-12-29
 * Authors: kwan, oda, sokpheng001
 *
 * The settings file on a FAT32 volume (fs/settings_file.c): SETTINGS.TXT in the root
 * directory, in the format of include/lib/settings.h. FAT32 has no atomic replace, so
 * saving writes the new settings to SETTINGS.NEW first, then deletes SETTINGS.TXT,
 * creates it again with the same text and deletes SETTINGS.NEW. fat32_create and
 * fat32_delete leave a file whole or absent, so a failure (or power cut) at any step
 * leaves SETTINGS.TXT whole, or SETTINGS.NEW whole with SETTINGS.TXT absent, and
 * loading reads SETTINGS.TXT, or SETTINGS.NEW if SETTINGS.TXT is not there.
 */

#ifndef WYRM_FS_SETTINGS_FILE_H
#define WYRM_FS_SETTINGS_FILE_H

#include "fs/fat32.h"
#include "lib/settings.h"
#include "types.h"

#ifndef __ASSEMBLY__

#define SETTINGS_FILE	  "SETTINGS.TXT"
#define SETTINGS_FILE_NEW "SETTINGS.NEW"

/* Where loaded settings came from. */
#define SETTINGS_FROM_NONE 0 /* no file: the defaults */
#define SETTINGS_FROM_FILE 1 /* SETTINGS.TXT */
#define SETTINGS_FROM_NEW  2 /* SETTINGS.NEW (a save was cut short) */
#define SETTINGS_FROM_BAD  3 /* a file refused (or unreadable): the defaults */

/* Load the settings from fs into *out (the defaults unless a file is read and taken);
 * returns SETTINGS_FROM_*. */
int settings_file_load(struct fat32 *fs, struct settings *out);

/* The step a save stopped at, as settings_file_save returns it (negated). */
#define SETTINGS_SAVE_BAD      1 /* no volume, or s not valid: nothing written */
#define SETTINGS_SAVE_OLD_NEW  2 /* deleting a SETTINGS.NEW left before */
#define SETTINGS_SAVE_NEW      3 /* creating SETTINGS.NEW */
#define SETTINGS_SAVE_OLD      4 /* deleting SETTINGS.TXT */
#define SETTINGS_SAVE_FILE     5 /* creating SETTINGS.TXT */
#define SETTINGS_SAVE_DONE_NEW 6 /* deleting SETTINGS.NEW */

/* Save s to fs as above; 0, or minus the SETTINGS_SAVE_* step it stopped at (read-only
 * device, volume full, write error: what is on the disk is then one of the whole files
 * above). */
int settings_file_save(struct fat32 *fs, const struct settings *s);

/* What a step is, for messages ("creating SETTINGS.NEW"); NULL for one not known. */
const char *settings_file_step(int step);

#endif /* __ASSEMBLY__ */

#endif /* WYRM_FS_SETTINGS_FILE_H */
