/*
 * Project: Wyrm OS
 * Date: 2026-12-17
 * Authors: kwan, oda, sokpheng001
 *
 * Files for programs: each program has a small table of open files on the volume the
 * kernel booted from. The system calls in kernel/user.c check permissions and copy
 * to and from the program's memory; this module works on kernel buffers only.
 */

#ifndef WYRM_FILE_H
#define WYRM_FILE_H

#include "fs/fat32.h"
#include "types.h"

#ifndef __ASSEMBLY__

/* Open files one program may hold at once. */
#define FILE_MAX_OPEN 8u

/* One slot of a program's table. */
struct file_slot {
	bool open;
	struct fat32_file f;
	u32 pos; /* where the next read starts */
};

/* The volume programs' files live on, or NULL if there is none. */
void file_set_volume(struct fat32 *fs);

/* The volume set by file_set_volume, or NULL. */
struct fat32 *file_get_volume(void);

/*
 * Open the file name (an 8.3 name, NUL-terminated) for reading into a free slot of
 * table. Returns the slot number (the file descriptor), or a negated SYS_E* error:
 * ENOENT (no volume, no such file, or a bad name), EISDIR, EMFILE (table full), EIO.
 */
long file_open(struct file_slot table[FILE_MAX_OPEN], const char *name);

/*
 * Read up to len bytes from descriptor fd into buf (kernel memory) and move on past
 * them. Returns the number read (0 at the end), or -SYS_EBADF or -SYS_EIO.
 */
long file_read(struct file_slot table[FILE_MAX_OPEN], u64 fd, void *buf, u32 len);

/*
 * The index-th entry of the volume's root directory: its name ("HELLO.TXT", printable
 * ASCII only) and whether it is a directory. Returns the name's length, 0 past the last
 * entry (or with no volume), or -SYS_EIO.
 */
long file_list(u32 index, char name[FAT32_NAME_SIZE], bool *directory);

/* Close descriptor fd. Returns 0 or -SYS_EBADF. */
long file_close(struct file_slot table[FILE_MAX_OPEN], u64 fd);

/*
 * fat32_find, fat32_readdir and fat32_read on any volume, safe while several threads use
 * the disk (several shells, and the programs they start): the volume's sector cache and
 * the disk drivers serve one call at a time, so each call runs with interrupts off, and a
 * read goes in pieces of at most FILE_READ_PIECE bytes so the keyboard and clock never
 * wait long.
 */
#define FILE_READ_PIECE (64u * 1024u)
int file_find(struct fat32 *fs, const char *name, struct fat32_file *out);
int file_readdir(struct fat32 *fs, u32 index, char name[FAT32_NAME_SIZE], struct fat32_file *out);
long file_read_at(struct fat32 *fs, const struct fat32_file *f, u32 offset, void *buf, u32 len);

#endif /* !__ASSEMBLY__ */

#endif /* WYRM_FILE_H */
