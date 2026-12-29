/*
 * Project: Wyrm OS
 * Date: 2026-12-29
 * Authors: kwan, oda, sokpheng001
 *
 * Host tool for the boot tests: puts a file on a copy of the test disk, or prints one
 * from it, through the kernel's own FAT32 code (fs/fat32.c) on the image in memory, so
 * a boot run can start with a file of its own and check what the kernel wrote.
 *
 *   fatfile IMAGE put NAME SOURCE   create NAME (replacing it) with SOURCE's bytes
 *   fatfile IMAGE get NAME          print NAME; exit 1 if it is not there
 */

#include "compiler.h"
#include "fs/fat32.h"
#include "lib/string.h"

int puts(const char *s);
void *malloc(unsigned long n);
int open(const char *path, int flags, ...);
long read(int fd, void *buf, unsigned long n);
long write(int fd, const void *buf, unsigned long n);
int close(int fd);

#define HOST_O_RDONLY 0
#define HOST_O_WRONLY 1
#define IMAGE_MAX     (80u * 1024u * 1024u)
#define FILE_MAX      65536u

static u8 *image;

static int img_read(void *ctx, u64 sector, void *buf, u32 count)
{
	(void)ctx;
	memcpy(buf, image + sector * FAT32_SECTOR_SIZE, (usize)count * FAT32_SECTOR_SIZE);
	return 0;
}

static int img_write(void *ctx, u64 sector, const void *buf, u32 count)
{
	(void)ctx;
	memcpy(image + sector * FAT32_SECTOR_SIZE, buf, (usize)count * FAT32_SECTOR_SIZE);
	return 0;
}

static long load(const char *path, u8 *buf, unsigned long max)
{
	int fd = open(path, HOST_O_RDONLY);
	long n = 0, got;

	if (fd < 0)
		return -1;
	while (n < (long)max && (got = read(fd, buf + n, max - (unsigned long)n)) > 0)
		n += got;
	close(fd);
	return n;
}

static bool equal(const char *a, const char *b)
{
	while (*a && *a == *b) {
		a++;
		b++;
	}
	return *a == *b;
}

int main(int argc, char **argv)
{
	static u8 data[FILE_MAX];
	static struct block_dev disk = {.name = "image",
					.sector_size = FAT32_SECTOR_SIZE,
					.read = img_read,
					.write = img_write};
	struct fat32 fs;
	struct fat32_file f;

	if (!(argc == 5 && equal(argv[2], "put")) && !(argc == 4 && equal(argv[2], "get"))) {
		puts("usage: fatfile IMAGE put NAME SOURCE | fatfile IMAGE get NAME");
		return 2;
	}
	image = malloc(IMAGE_MAX);
	long size = image ? load(argv[1], image, IMAGE_MAX) : -1;

	if (size <= 0 || size % FAT32_SECTOR_SIZE != 0) {
		puts("fatfile: cannot load the image");
		return 2;
	}
	disk.sectors = (u64)size / FAT32_SECTOR_SIZE;
	if (fat32_mount(&fs, &disk) != 0) {
		puts("fatfile: no FAT32 volume");
		return 2;
	}
	if (equal(argv[2], "get")) {
		if (fat32_find(&fs, argv[3], &f) != 0)
			return 1;
		if (f.directory || f.size > FILE_MAX ||
		    fat32_read(&fs, &f, 0, data, f.size) != (long)f.size)
			return 2;
		return write(1, data, f.size) == (long)f.size ? 0 : 2;
	}
	long n = load(argv[4], data, FILE_MAX);

	if (n < 0 || (fat32_find(&fs, argv[3], &f) == 0 && fat32_delete(&fs, argv[3]) != 0) ||
	    fat32_create(&fs, argv[3], data, (u32)n, NULL) != 0) {
		puts("fatfile: cannot put the file");
		return 2;
	}
	int fd = open(argv[1], HOST_O_WRONLY);

	for (long done = 0, got = 0; fd >= 0 && done < size; done += got)
		if ((got = write(fd, image + done, (unsigned long)(size - done))) <= 0) {
			close(fd);
			fd = -1;
		}
	if (fd < 0) {
		puts("fatfile: cannot write the image");
		return 2;
	}
	close(fd);
	return 0;
}
