/*
 * Project: Wyrm OS
 * Date: 2026-12-01
 * Authors: kwan, oda, sokpheng001
 *
 * Kernel shell. Input comes from the keyboard (keyboard.h) and the serial console
 * (hal_console_getc), so it works with a screen and keyboard as well as over a serial
 * line. Typed characters are echoed; Backspace erases. Programs started with "run"
 * get only the console permission and the shell waits for them to end.
 */

#include "shell.h"
#include "arch.h"
#include "console.h"
#include "exec.h"
#include "file.h"
#include "fontload.h"
#include "fonts.h"
#include "fs/settings_file.h"
#include "hal.h"
#include "heap.h"
#include "keyboard.h"
#include "net.h"
#include "lib/clock.h"
#include "lib/inet.h"
#include "lib/kprintf.h"
#include "lib/string.h"
#include "lib/wallpaper.h"
#include "perm.h"
#include "photoload.h"
#include "syscall.h"
#include "pmm.h"
#include "thread.h"
#include "time.h"
#include "user.h"
#include "version.h"
#include "wm.h"

/* Words a command line is split into (the command and its arguments). */
#define SHELL_MAX_ARGS 11u /* appearance and its five settings */

/* Characters from a serial terminal: Enter sends CR, Backspace often sends DEL. */
#define CH_CR  '\r'
#define CH_DEL 0x7f

/* Bytes cat reads at a time. */
#define SHELL_CAT_CHUNK 512u
#define SHELL_CAT_PIECE 64 /* bytes written to the console at a time */

static struct fat32 *shell_fs;

/* The next typed character, waiting (CPU asleep) until there is one. */
static char read_char(void)
{
	for (;;) {
		/* A terminal's shell reads only the keys typed into its window. */
		int c = console_in_term() ? console_term_getc() : keyboard_getc();

		if (c == CONSOLE_TERM_CLOSED)
			console_term_exit(); /* the close button: this shell ends here */

		/* The keyboard goes only to the focused window: not ours, the key is not for
		 * us (the serial terminal is not a window and always reaches the shell). */
		if (c >= 0 && !console_in_term() && !console_has_focus())
			continue;
		if (c < 0)
			c = hal_console_getc();
		if (c == CH_CR)
			return '\n';
		if (c == CH_DEL)
			return '\b';
		if (c >= 0)
			return (char)c;
		/* The timer tick (or a keyboard interrupt) wakes us up again. */
		arch_wait_for_interrupt();
	}
}

/* Read one line into line (echoing it); returns its length. */
static usize read_line(char *line)
{
	usize n = 0;

	for (;;) {
		char c = read_char();

		if (c == '\n') {
			kprintf("\n");
			line[n] = '\0';
			return n;
		}
		if (c == '\b') {
			if (n > 0) {
				n--;
				kprintf("\b \b");
			}
		} else if ((c >= ' ' && c <= '~') && n < SHELL_LINE - 1) {
			line[n++] = c;
			kprintf("%c", c);
		}
	}
}

/* Split line in place at spaces; returns the number of words put in argv. */
static u32 split(char *line, char *argv[SHELL_MAX_ARGS])
{
	u32 argc = 0;

	while (*line && argc < SHELL_MAX_ARGS) {
		while (*line == ' ')
			*line++ = '\0';
		if (!*line)
			break;
		argv[argc++] = line;
		while (*line && *line != ' ')
			line++;
	}
	return argc;
}

static bool equal(const char *a, const char *b)
{
	while (*a && *a == *b) {
		a++;
		b++;
	}
	return *a == *b;
}

/* A decimal number, or false if s is not one. */
static bool parse_u64(const char *s, u64 *out)
{
	u64 v = 0;

	if (!*s)
		return false;
	for (; *s; s++) {
		if (*s < '0' || *s > '9')
			return false;
		v = v * 10 + (u64)(*s - '0');
	}
	*out = v;
	return true;
}

static bool need_fs(void)
{
	if (!shell_fs)
		kprintf("no disk\n");
	return shell_fs != NULL;
}

/*
 * The settings kept on the disk (fs/settings_file.c): read when the first shell starts,
 * the look and time zone used at once and the dock's when the desktop comes; written
 * again after every change the appearance, timezone and dock commands make. kept holds
 * what was last read or written, so an unchanged setting writes nothing.
 */
_Static_assert(SETTINGS_DOCK_APPS == CONSOLE_DOCK_APPS, "the dock's apps differ");
_Static_assert(SETTINGS_DOCK_ICON_MIN == WM_DOCK_ICON_MIN &&
		   SETTINGS_DOCK_ICON_MAX == WM_DOCK_ICON_MAX &&
		   SETTINGS_DOCK_ICON_STEP == WM_DOCK_ICON_STEP &&
		   SETTINGS_DOCK_BOTTOM == WM_DOCK_BOTTOM && SETTINGS_DOCK_RIGHT == WM_DOCK_RIGHT,
	       "the dock's settings differ");

static struct settings kept;
static bool kept_ready;
/* The wallpaper chosen last (a scene's name or a photo's file name), for the file. */
static char wall_choice[SETTINGS_WALLPAPER_MAX + 1] = "hills";

static void cmd_wallpaper(const char *name);

static void settings_read(void)
{
	static const char *const from[] = {
	    [SETTINGS_FROM_NONE] = "none on the disk, the defaults",
	    [SETTINGS_FROM_FILE] = "read from " SETTINGS_FILE,
	    [SETTINGS_FROM_NEW] = "read from " SETTINGS_FILE_NEW " (the last save was cut short)",
	    [SETTINGS_FROM_BAD] =
		SETTINGS_FILE " refused (damaged or changed by hand), the defaults",
	};
	unsigned long flags = arch_irq_save();
	int r = settings_file_load(shell_fs, &kept);

	arch_irq_restore(flags);
	kept_ready = true;
	kprintf("Settings: %s%s\n", from[r],
		shell_fs->dev->read_only ? "; changes are not kept (read-only disk)" : "");
	for (usize i = 0; i <= SETTINGS_WALLPAPER_MAX; i++)
		wall_choice[i] = kept.wallpaper[i];
	if (r == SETTINGS_FROM_FILE || r == SETTINGS_FROM_NEW) {
		console_set_appearance(&kept.look);
		console_set_zone(kept.zone);
	}
}

/* The desktop is on: give the dock and the wallpaper their kept settings (a photo is
 * read again by the photo reader, with its usual messages). */
static void settings_desktop(void)
{
	if (kept_ready && (!console_set_dock(kept.dock_pos, kept.dock_icon) ||
			   !console_set_dock_apps(kept.dock_apps, kept.dock_count) ||
			   !console_set_dock_hide(kept.dock_hide)))
		kprintf("Settings: the dock's not used\n");
	if (kept_ready && !equal(kept.wallpaper, "hills")) {
		kprintf("Settings: wallpaper %s\n", kept.wallpaper);
		cmd_wallpaper(kept.wallpaper);
	}
}

/* After a change: write the settings as they are now, if they differ from kept. */
static void settings_write(void)
{
	struct settings now = kept;
	static char a[SETTINGS_MAX], b[SETTINGS_MAX];

	if (!kept_ready)
		return;
	console_appearance(&now.look);
	now.zone = console_zone();
	for (usize i = 0; i <= SETTINGS_WALLPAPER_MAX; i++)
		now.wallpaper[i] = wall_choice[i];
	if (console_desktop_on()) {
		console_dock(&now.dock_pos, &now.dock_icon);
		now.dock_count = console_dock_apps(now.dock_apps);
		now.dock_hide = console_dock_hidden();
	}
	usize na = settings_format(&now, a, sizeof(a)), nb = settings_format(&kept, b, sizeof(b));

	usize same = 0;

	while (same < na && na == nb && a[same] == b[same])
		same++;
	if (!na || same == na)
		return;
	kept = now;
	if (shell_fs->dev->read_only)
		return; /* said when they were read */
	unsigned long flags = arch_irq_save();
	int r = settings_file_save(shell_fs, &now);

	arch_irq_restore(flags);
	if (r != 0)
		kprintf("Settings: could not be written to the disk (stopped at %s)\n",
			settings_file_step(-r));
}

static void cmd_help(void)
{
	kprintf("Commands:\n"
		"  help             this list\n"
		"  version          the OS version\n"
		"  uptime           time since boot\n"
		"  date             the date and time from the machine's clock\n"
		"  timezone [ZONE]  show or set the time zone: UTC, +09:00, -05:30 ...\n"
		"  mem              free memory\n"
		"  echo TEXT        print TEXT\n"
		"  clear            empty the screen\n"
		"  desktop          show the desktop, with this console in a window\n"
		"  about            on the desktop: open the About window\n"
		"  icons            on the desktop: show every icon\n"
		"  terminal         on the desktop: open a terminal with its own shell\n"
		"  exit             close this terminal (not the console)\n"
		"  log              the kernel's messages (also those of no terminal)\n"
		"  appearance [mode light|dark|time] [accent blue|green|orange|violet|pink]\n"
		"     [corners square|soft|round|extra] [font sans|rounded|serif|simple]\n"
		"     [glass 0-100]  (0 frosted, 100 clearest) [motion on|off]\n"
		"                   show or change the look of the desktop\n"
		"  dock [position bottom|left|right] [size 32|40|48|56|64] [hide on|off]\n"
		"  dock add|remove APP, dock move APP PLACE  (APP: files terminal text\n"
		"     notes ask settings)  on the desktop: show or change the dock\n"
		"  ls               files on the disk\n"
		"  cat FILE         print a file\n"
		"  font FILE [C]    read a font file (no permissions) and check it\n"
		"  fonts [add|show FILE]  list, add or show added fonts\n"
		"  wallpaper FILE|hills|aurora|sea|city|default  a PNG photo (read\n"
		"                   with no permissions) or a drawn scene (default: hills)\n"
		"  ip               the network card, its address, gateway and DNS server\n"
		"  ping HOST [N]    ping HOST (an address or a name) N times (1-20, default 4)\n"
		"  run PROGRAM [N]  run a program from the disk with argument N\n"
		"  run -w PROGRAM [N]  the same, and let it open windows\n"
		"  poweroff         switch the machine off\n"
		"  reboot           restart the machine\n");
}

/* The index of word among the names that names(i) gives, or -1. */
static int choice(const char *word, const char *(*names)(u32))
{
	for (u32 i = 0; names(i); i++)
		if (equal(word, names(i)))
			return (int)i;
	return -1;
}

/* A glass setting: a whole number from 0 to THEME_GLASS_MAX, at most 3 digits; or -1. */
static int glass_value(const char *word)
{
	u32 v = 0;

	if (!word[0])
		return -1;
	for (const char *c = word; *c; c++) {
		if (*c < '0' || *c > '9' || c - word >= 3)
			return -1;
		v = v * 10 + (u32)(*c - '0');
	}
	return v <= THEME_GLASS_MAX ? (int)v : -1;
}

static const char *on_off_name(u32 i)
{
	return i == 0 ? "off" : i == 1 ? "on" : NULL;
}

static void print_appearance(void)
{
	struct theme_settings s;

	console_appearance(&s);
	const char *added = console_added_font();

	kprintf("Appearance: mode %s%s, accent %s, corners %s, font %s%s, glass %u, motion %s\n",
		theme_mode_name(s.mode),
		s.mode != THEME_BY_TIME ? ""
		: console_look_dark()	? " (dark now)"
					: " (light now)",
		theme_accent_name(s.accent), theme_corners_name(s.corners),
		added ? added : theme_font_name(s.font), added ? " (added)" : "", (u32)s.glass,
		s.motion ? "on" : "off");
}

/* appearance [KEY VALUE]...: every pair is checked before any is used. */
static void cmd_appearance(char **argv, u32 argc)
{
	struct theme_settings s;
	const char *added = console_added_font();
	const struct fonttext_font *added_f = added ? fonts_find(added) : NULL;

	console_appearance(&s);
	if (argc % 2 == 0) {
		kprintf("appearance: unknown setting or value (try help)\n");
		return;
	}
	for (u32 i = 1; i < argc; i += 2) {
		int v = -1;
		u8 *field = NULL;

		if (equal(argv[i], "mode")) {
			v = choice(argv[i + 1], theme_mode_name);
			field = &s.mode;
		} else if (equal(argv[i], "accent")) {
			v = choice(argv[i + 1], theme_accent_name);
			field = &s.accent;
		} else if (equal(argv[i], "corners")) {
			v = choice(argv[i + 1], theme_corners_name);
			field = &s.corners;
		} else if (equal(argv[i], "motion")) {
			v = choice(argv[i + 1], on_off_name);
			field = &s.motion;
		} else if (equal(argv[i], "glass")) {
			v = glass_value(argv[i + 1]);
			field = &s.glass;
		} else if (equal(argv[i], "font")) {
			v = choice(argv[i + 1], theme_font_name);
			field = &s.font;
			if (v >= 0) {
				added = NULL; /* a family: no added font */
				added_f = NULL;
			} else if ((added_f = fonts_find(argv[i + 1]))) {
				added = fonts_name_of(added_f);
				v = s.font; /* the family stays for when it is dropped */
			}
		}
		if (v < 0) {
			kprintf("appearance: unknown setting or value (try help)\n");
			return;
		}
		*field = (u8)v;
	}
	if (argc > 1 && (!console_set_appearance(&s) || !console_set_added_font(added, added_f))) {
		kprintf("appearance: not changed\n");
		return;
	}
	print_appearance();
	if (argc > 1)
		settings_write();
}

static const char *dock_position_name(u32 i)
{
	static const char *const names[] = {"bottom", "left", "right"};

	return i < 3 ? names[i] : NULL;
}

/* The dock's apps by number (console_dock_apps), as the dock command names them. */
static const char *dock_app_name(u32 i)
{
	static const char *const names[] = {"files", "terminal", "text",
					    "notes", "ask",	 "settings"};

	return i < CONSOLE_DOCK_APPS ? names[i] : NULL;
}

static void print_dock(void)
{
	u32 pos, apps[CONSOLE_DOCK_APPS], n = console_dock_apps(apps);
	s32 icon;

	console_dock(&pos, &icon);
	kprintf("Dock: %s, icons %d pixels, %s; apps:", dock_position_name(pos), icon,
		console_dock_hidden() ? "hidden until the pointer reaches it" : "always shown");
	for (u32 k = 0; k < n; k++)
		kprintf(" %s", dock_app_name(apps[k]));
	kprintf("\n");
}

/* dock add|remove APP, dock move APP PLACE: the dock's apps; false (with the reason
 * printed) if not possible. */
static bool dock_apps_change(char **argv, u32 argc)
{
	u32 apps[CONSOLE_DOCK_APPS], n = console_dock_apps(apps), at = n;
	int app = argc >= 3 ? choice(argv[2], dock_app_name) : -1;
	u64 place = 0;

	if (app < 0 || (equal(argv[1], "move") ? argc != 4 : argc != 3)) {
		kprintf("dock: unknown setting or value (try help)\n");
		return false;
	}
	for (u32 k = 0; k < n; k++)
		if (apps[k] == (u32)app)
			at = k;
	if (equal(argv[1], "add")) {
		if (at < n) {
			kprintf("dock: %s is already in the dock\n", argv[2]);
			return false;
		}
		apps[n++] = (u32)app;
	} else if (at == n) {
		kprintf("dock: %s is not in the dock\n", argv[2]);
		return false;
	} else if (equal(argv[1], "remove")) {
		if (n == 1) {
			kprintf("dock: it keeps at least one app\n");
			return false;
		}
		for (u32 k = at; k + 1 < n; k++)
			apps[k] = apps[k + 1];
		n--;
	} else {
		if (!parse_u64(argv[3], &place) || place < 1 || place > n) {
			kprintf("dock: give a place from 1 to %u\n", n);
			return false;
		}
		for (u32 k = at; k + 1 < n; k++) /* out of its place... */
			apps[k] = apps[k + 1];
		for (u32 k = n - 1; k > place - 1; k--) /* ...and into the new one */
			apps[k] = apps[k - 1];
		apps[place - 1] = (u32)app;
	}
	if (!console_set_dock_apps(apps, n)) {
		kprintf("dock: not changed\n");
		return false;
	}
	return true;
}

/*
 * dock: show the dock's settings. dock add|remove APP and dock move APP PLACE change its
 * apps; dock [position P] [size S] [hide on|off] the rest, every pair checked before any
 * is used.
 */
static void cmd_dock(char **argv, u32 argc)
{
	u32 pos;
	s32 icon;
	int hide;

	if (!console_desktop_on()) {
		kprintf("dock: only on the desktop (type desktop)\n");
		return;
	}
	if (argc > 1 &&
	    (equal(argv[1], "add") || equal(argv[1], "remove") || equal(argv[1], "move"))) {
		if (dock_apps_change(argv, argc)) {
			print_dock();
			settings_write();
		}
		return;
	}
	console_dock(&pos, &icon);
	hide = console_dock_hidden();
	if (argc % 2 == 0) {
		kprintf("dock: unknown setting or value (try help)\n");
		return;
	}
	for (u32 i = 1; i < argc; i += 2) {
		u64 v;

		if (equal(argv[i], "position") && choice(argv[i + 1], dock_position_name) >= 0) {
			pos = (u32)choice(argv[i + 1], dock_position_name);
		} else if (equal(argv[i], "size") && parse_u64(argv[i + 1], &v) &&
			   v >= WM_DOCK_ICON_MIN && v <= WM_DOCK_ICON_MAX &&
			   (v - WM_DOCK_ICON_MIN) % WM_DOCK_ICON_STEP == 0) {
			icon = (s32)v;
		} else if (equal(argv[i], "hide") && choice(argv[i + 1], on_off_name) >= 0) {
			hide = choice(argv[i + 1], on_off_name);
		} else {
			kprintf("dock: unknown setting or value (try help)\n");
			return;
		}
	}
	if (argc > 1 && (!console_set_dock(pos, icon) || !console_set_dock_hide(hide == 1))) {
		kprintf("dock: not changed\n");
		return;
	}
	print_dock();
	if (argc > 1)
		settings_write();
}

/* log: the kernel log, copied first (printing it adds to it), from its first whole line. */
static void cmd_log(void)
{
	char *buf = kmalloc(CONSOLE_LOG_SIZE);

	if (!buf) {
		kprintf("log: no memory\n");
		return;
	}
	usize n = console_log(buf, CONSOLE_LOG_SIZE), from = 0;

	if (n == CONSOLE_LOG_SIZE)
		while (from < n && buf[from++] != '\n')
			;
	for (usize k = from; k < n; k += SHELL_CAT_PIECE)
		console_write_untrusted(buf + k, n - k < SHELL_CAT_PIECE ? n - k : SHELL_CAT_PIECE);
	kfree(buf);
}

static void cmd_ls(void)
{
	char name[FAT32_NAME_SIZE];
	struct fat32_file f;
	u32 i = 0;
	int r;

	if (!need_fs())
		return;
	while ((r = file_readdir(shell_fs, i, name, &f)) == 0) {
		if (f.directory)
			kprintf("   <dir>  %s\n", name);
		else
			kprintf("%8u  %s\n", f.size, name);
		i++;
	}
	if (r < 0)
		kprintf("ls: cannot read the disk\n");
	else
		kprintf("%u file%s\n", i, i == 1 ? "" : "s");
}

static void cmd_cat(const char *name)
{
	char buf[SHELL_CAT_CHUNK]; /* one per shell */
	struct fat32_file f;
	char last = '\n';

	if (!need_fs())
		return;
	if (file_find(shell_fs, name, &f) != 0 || f.directory) {
		kprintf("cat: no file %s\n", name);
		return;
	}
	for (u32 off = 0; off < f.size; off += SHELL_CAT_CHUNK) {
		long n = file_read_at(shell_fs, &f, off, buf, SHELL_CAT_CHUNK);

		if (n <= 0) {
			kprintf("\ncat: cannot read %s\n", name);
			return;
		}
		/* A file on a disk is not trusted: no terminal control bytes reach the console.
		 * In small pieces, as each is written with interrupts off. */
		for (long k = 0; k < n; k += SHELL_CAT_PIECE)
			console_write_untrusted(
			    buf + k, (usize)(n - k < SHELL_CAT_PIECE ? n - k : SHELL_CAT_PIECE));
		last = buf[n - 1];
	}
	if (last != '\n')
		kprintf("\n");
}

static void cmd_run(const char *name, u64 arg, u32 perms)
{
	if (!need_fs())
		return;

	/* name stays valid: the line it points into is not reused until the program ends. */
	struct user_proc *p = exec_file(shell_fs, name, arg, perms);

	if (!p) {
		kprintf("run: cannot start %s\n", name);
		return;
	}
	while (!p->exited) {
		/* The terminal it runs in was closed: the program is stopped too. */
		if (console_term_closing())
			user_stop(p);
		thread_yield();
	}
	if (p->exit_code == USER_EXIT_STOPPED)
		kprintf("[%s stopped]\n", name);
	else
		kprintf("[%s exited with code %d]\n", name, p->exit_code);
	user_release(p);
}

/* The font commands keep large working space in one place (and the added fonts are
 * shared): one shell at a time may use them; another is told to try again. */
static volatile bool font_busy;

static bool font_take(void)
{
	unsigned long flags = arch_irq_save();
	bool free = !font_busy;

	font_busy = true;
	arch_irq_restore(flags);
	if (!free)
		kprintf("font: another terminal is using the fonts; try again\n");
	return free;
}

/* font FILE [CHARACTER]: read the printable ASCII characters of a font file with the font
 * reader (no permissions) and report what the checked answer holds. */
static void cmd_font(const char *name, const char *ch)
{
	static struct fontload f;
	static struct ttf_outline o;
	u32 missing = 0, unreadable = 0;
	u8 status;

	if (!need_fs())
		return;
	if (ch && (ch[0] < 0x20 || ch[0] > 0x7e || ch[1])) {
		kprintf("font: CHARACTER is one printable character\n");
		return;
	}
	int rc = fontload_read(shell_fs, name, 0x20, 0x5f, &f);

	if (rc == FONTLOAD_NO_FILE || rc == FONTLOAD_NO_MEMORY) {
		kprintf("font: cannot read %s\n", name);
		return;
	}
	if (rc == FONTLOAD_NO_READER) {
		kprintf("font: cannot start the font reader (%s)\n", FONTLOAD_READER);
		return;
	}
	if (rc == FONTLOAD_REFUSED) {
		if (f.reader_exit == FONTRD_BAD_FONT)
			kprintf("font: %s is not a font the reader can read\n", name);
		else
			kprintf("font: the font reader ended with code %d\n", f.reader_exit);
		return;
	}
	if (rc != 0) {
		kprintf("font: the font reader's answer was refused\n");
		return;
	}
	for (u32 c = 0x20; c <= 0x7e; c++)
		if (fontload_glyph(&f, c, &o, &status)) {
			missing += status == FONTOUT_MISSING;
			unreadable += status == FONTOUT_UNREADABLE;
		}
	kprintf("%s: %u characters read and checked, %u missing, %u unreadable\n", name, f.count,
		missing, unreadable);
	kprintf("%s: %u units per em, ascent %d, descent %d\n", name, f.h.units_per_em, f.h.ascent,
		f.h.descent);
	if (ch && fontload_glyph(&f, (u8)ch[0], &o, &status))
		kprintf("%c: advance %u, %u contours, %u points\n", ch[0], o.advance, o.ncontours,
			o.npoints);
	fontload_free(&f);
}

#define PHOTO_BG 0x000000u /* behind a photo's transparent pixels */

/* wallpaper FILE: show a PNG photo as the wallpaper, decoded and scaled by the photo
 * reader (no permissions); wallpaper SCENE: one of our drawn scenes (hills, aurora, sea,
 * city); wallpaper default: the dusk hills again. */
static void cmd_wallpaper(const char *name)
{
	u32 w, h, *px = NULL, scene = WALLPAPER_HILLS;
	bool drawn = equal(name, "default");
	int exit_code, rc;

	for (u32 i = 0; wallpaper_scene_name(i); i++)
		if (equal(name, wallpaper_scene_name(i))) {
			scene = i;
			drawn = true;
		}
	if (!console_photo_size(&w, &h)) {
		kprintf("wallpaper: needs the desktop (try desktop)\n");
		return;
	}
	if (!drawn) {
		if (!need_fs())
			return;
		rc = photoload_read(shell_fs, name, w, h, PHOTO_BG, &px, &exit_code);
		if (rc == PHOTOLOAD_NO_FILE) {
			kprintf("wallpaper: cannot read %s\n", name);
			return;
		}
		if (rc == PHOTOLOAD_NO_READER) {
			kprintf("wallpaper: cannot start the photo reader (%s)\n",
				PHOTOLOAD_READER);
			return;
		}
		if (rc == PHOTOLOAD_REFUSED && exit_code == PHOTORD_BAD_PHOTO) {
			kprintf("wallpaper: %s is not a PNG photo the reader can read\n", name);
			return;
		}
		if (rc == PHOTOLOAD_TOO_BIG ||
		    (rc == PHOTOLOAD_REFUSED && exit_code == PHOTORD_TOO_BIG)) {
			kprintf("wallpaper: %s is too large\n", name);
			return;
		}
		if (rc == PHOTOLOAD_NO_MEMORY) {
			kprintf("wallpaper: not enough memory for %s\n", name);
			return;
		}
		if (rc == PHOTOLOAD_REFUSED) {
			kprintf("wallpaper: the photo reader ended with code %d\n", exit_code);
			return;
		}
		if (rc != 0) {
			kprintf("wallpaper: the photo reader's answer was refused\n");
			return;
		}
	}
	rc = console_set_wallpaper(scene, px);
	if (rc != 0) {
		kfree(px);
		kprintf(rc == CONSOLE_PHOTO_BUSY ? "wallpaper: busy drawing; try again\n"
						 : "wallpaper: needs the desktop (try desktop)\n");
		return;
	}
	/* Kept for the settings file, when it may be written there. */
	const char *keep = equal(name, "default") ? "hills" : name;
	usize n = 0;

	while (keep[n] && n < SETTINGS_WALLPAPER_MAX + 1)
		n++;
	if (settings_wallpaper_ok(keep, n)) {
		for (usize i = 0; i < n; i++)
			wall_choice[i] = keep[i];
		wall_choice[n] = '\0';
		settings_write();
	}
	if (px)
		kprintf("wallpaper: %s, %ux%u (read and scaled by %s, no permissions)\n", name, w,
			h, PHOTOLOAD_READER);
	else if (equal(name, "default"))
		kprintf("wallpaper: the drawn wallpaper\n");
	else
		kprintf("wallpaper: %s, drawn by Wyrm OS (a day and a night look)\n", name);
}

/* fonts: list the added fonts; fonts add FILE: add one (read by the font reader, no
 * permissions); fonts show FILE: show an added font's sample in a window. */
static void cmd_fonts(char **argv, u32 argc)
{
	if (argc == 1) {
		const char *n;
		u32 i = 0;

		while ((n = fonts_name(i)))
			kprintf("  %s\n", n), i++;
		kprintf("%u added fonts\n", i);
	} else if (argc == 3 && equal(argv[1], "add")) {
		int exit_code;

		if (!need_fs())
			return;
		int rc = fonts_add(shell_fs, argv[2], &exit_code);

		if (rc == 0)
			kprintf("fonts: %s added (read and checked by %s, no permissions)\n",
				argv[2], FONTLOAD_READER);
		else if (rc == FONTS_ALREADY)
			kprintf("fonts: %s is already added\n", argv[2]);
		else if (rc == FONTS_FULL)
			kprintf("fonts: %u fonts are added already\n", FONTS_MAX);
		else if (rc == FONTLOAD_REFUSED && exit_code == FONTRD_BAD_FONT)
			kprintf("fonts: %s is not a font the reader can read\n", argv[2]);
		else if (rc == FONTLOAD_NO_FILE)
			kprintf("fonts: cannot read %s\n", argv[2]);
		else
			kprintf("fonts: %s refused (%d)\n", argv[2], rc);
	} else if (argc == 3 && equal(argv[1], "show")) {
		long rc = fonts_show(argv[2]);

		if (rc >= 0)
			kprintf("fonts: %s sample shown, %ld pixels inked\n", argv[2], rc);
		else if (rc == -SYS_ENODEV)
			kprintf("fonts: only on the desktop\n");
		else if (rc == -SYS_ENOENT)
			kprintf("fonts: %s is not added (fonts add %s)\n", argv[2], argv[2]);
		else
			kprintf("fonts: cannot show %s\n", argv[2]);
	} else {
		kprintf("fonts: unknown command or wrong arguments (try help)\n");
	}
}

static void print_ip(const u8 a[4])
{
	kprintf("%u.%u.%u.%u", a[0], a[1], a[2], a[3]);
}

static void cmd_ip(void)
{
	struct net_info n;

	if (!net_info(&n)) {
		kprintf("ip: no network card\n");
		return;
	}
	kprintf("%s %02x:%02x:%02x:%02x:%02x:%02x\n", n.card, n.mac[0], n.mac[1], n.mac[2],
		n.mac[3], n.mac[4], n.mac[5]);
	if (!n.has_address) {
		kprintf("  no address (no DHCP server answered)\n");
	} else {
		u32 bits = 0;

		for (u32 i = 0; i < 4; i++)
			for (u32 b = 0; b < 8; b++)
				bits += (n.mask[i] >> b) & 1u;
		kprintf("  address ");
		print_ip(n.ip);
		kprintf("/%u", bits);
		if (n.lease_s)
			kprintf(", lease %u s", n.lease_s);
		kprintf("\n  gateway ");
		if (n.gateway[0] | n.gateway[1] | n.gateway[2] | n.gateway[3])
			print_ip(n.gateway);
		else
			kprintf("none");
		kprintf(", DNS ");
		if (n.has_dns)
			print_ip(n.dns);
		else
			kprintf("none");
		kprintf("\n");
	}
	kprintf("  %lu frames read, %lu not for us\n", (unsigned long)n.received,
		(unsigned long)n.dropped);
}

#define PING_MAX      20u
#define PING_WAIT_MS  2000u
#define PING_EVERY_MS 1000u

/* Why a name could not be looked up (net_sys_lookup's error). */
static const char *lookup_error(long r)
{
	switch (-r) {
	case SYS_EINVAL:
		return "not an address or a host name";
	case SYS_ENOENT:
		return "no such name";
	case SYS_ETIMEDOUT:
		return "no answer from the DNS server";
	case SYS_EIO:
		return "the DNS server failed";
	default:
		return "no DNS server";
	}
}

static void cmd_ping(const char *host, const char *count)
{
	u8 ip[4];
	u64 n = 4;

	if (count && (!parse_u64(count, &n) || n < 1 || n > PING_MAX)) {
		kprintf("ping: give a count from 1 to %u\n", PING_MAX);
		return;
	}
	if (!inet_parse_ip(host, ip)) {
		long r = net_sys_lookup(host);

		if (r < 0) {
			kprintf("ping: %s: %s\n", host, lookup_error(r));
			return;
		}
		for (u32 i = 0; i < 4; i++)
			ip[i] = (u8)((u64)r >> (24 - 8 * i));
		kprintf("%s is ", host);
		print_ip(ip);
		kprintf("\n");
	}
	u32 replies = 0;

	for (u32 seq = 1; seq <= n; seq++) {
		u64 start = time_uptime_ms();
		u32 rtt = 0;
		const char *why = net_ping(ip, (u16)seq, PING_WAIT_MS, &rtt);

		if (why) {
			kprintf("seq %u: %s\n", seq, why);
		} else {
			replies++;
			kprintf("reply from ");
			print_ip(ip);
			kprintf(": seq %u, %u ms\n", seq, rtt);
		}
		while (seq < n && time_uptime_ms() - start < PING_EVERY_MS)
			thread_yield();
	}
	kprintf("ping: %lu sent, %u replies\n", (unsigned long)n, replies);
}

static void run_command(char *line)
{
	char *argv[SHELL_MAX_ARGS];
	u32 argc = split(line, argv);
	u64 arg = 0;

	if (argc == 0)
		return;
	if (equal(argv[0], "help")) {
		cmd_help();
	} else if (equal(argv[0], "version")) {
		kprintf("%s %s\n", WYRM_NAME, WYRM_VERSION);
	} else if (equal(argv[0], "uptime")) {
		u64 ms = time_uptime_ms();

		kprintf("up %lu.%03lu s\n", (unsigned long)(ms / 1000), (unsigned long)(ms % 1000));
	} else if (equal(argv[0], "date") && argc == 1) {
		u64 now;
		struct clock_time t;

		s32 z = console_zone();
		char zt[CLOCK_ZONE_TEXT];

		clock_zone_text(z, zt);
		/* The local time: the zone is at most 12 hours west, and the clock is past
		 * 1970-01-01 12:00 on any machine set to a real date. */
		if (hal_wall_time(&now) && (s64)now + (s64)z * 60 >= 0 &&
		    clock_from_seconds((u64)((s64)now + (s64)z * 60), &t))
			kprintf("%u-%02u-%02u %02u:%02u:%02u %s\n", t.year, t.month, t.day, t.hour,
				t.minute, t.second, zt);
		else
			kprintf("date: this machine has no clock\n");
	} else if (equal(argv[0], "timezone") && argc <= 2) {
		s32 z;
		char zt[CLOCK_ZONE_TEXT];

		if (argc == 2 && !(clock_parse_zone(argv[1], &z) && console_set_zone(z))) {
			kprintf(
			    "timezone: give UTC or an offset from -12:00 to +14:00, like +09:00\n");
		} else {
			clock_zone_text(console_zone(), zt);
			kprintf("Time zone: %s\n", zt);
			if (argc == 2)
				settings_write();
		}
	} else if (equal(argv[0], "mem")) {
		usize free = pmm_free_count(), total = pmm_total_count();

		kprintf("%lu of %lu pages free (%lu of %lu MiB)\n", (unsigned long)free,
			(unsigned long)total, (unsigned long)(free * PMM_PAGE_SIZE >> 20),
			(unsigned long)(total * PMM_PAGE_SIZE >> 20));
	} else if (equal(argv[0], "echo")) {
		for (u32 i = 1; i < argc; i++)
			kprintf("%s%s", argv[i], i + 1 < argc ? " " : "");
		kprintf("\n");
	} else if (equal(argv[0], "clear") && argc == 1) {
		console_clear();
	} else if (equal(argv[0], "log") && argc == 1) {
		cmd_log();
	} else if (equal(argv[0], "exit") && argc == 1) {
		console_term_exit(); /* returns only outside a terminal */
		kprintf("exit: only in a terminal (the console's shell keeps running)\n");
	} else if (equal(argv[0], "terminal") && argc == 1) {
		long r = console_term_open();

		if (r == -SYS_ENODEV)
			kprintf("terminal: only on the desktop\n");
		else if (r < 0)
			kprintf("terminal: cannot open another (at most 4)\n");
		else
			kprintf("Terminal: opened, with its own shell\n");
	} else if (equal(argv[0], "desktop") && argc == 1) {
		if (!console_desktop())
			kprintf("desktop: needs a screen with a back buffer\n");
		else
			settings_desktop();
	} else if (equal(argv[0], "about") && argc == 1) {
		if (!console_about())
			kprintf("about: only on the desktop\n");
	} else if (equal(argv[0], "icons") && argc == 1) {
		if (!console_icons())
			kprintf("icons: only on the desktop\n");
	} else if (equal(argv[0], "appearance")) {
		cmd_appearance(argv, argc);
	} else if (equal(argv[0], "dock")) {
		cmd_dock(argv, argc);
	} else if (equal(argv[0], "poweroff") && argc == 1) {
		kprintf("Switching off\n");
		hal_poweroff();
		arch_irq_enable(); /* still here: the keyboard must work again */
		kprintf("poweroff: this machine cannot be switched off by the OS (yet)\n");
	} else if (equal(argv[0], "reboot") && argc == 1) {
		kprintf("Restarting\n");
		hal_reboot();
		arch_irq_enable();
		kprintf("reboot: this machine cannot be restarted by the OS (yet)\n");
	} else if (equal(argv[0], "ip") && argc == 1) {
		cmd_ip();
	} else if (equal(argv[0], "ping") && (argc == 2 || argc == 3)) {
		cmd_ping(argv[1], argc == 3 ? argv[2] : NULL);
	} else if (equal(argv[0], "ls")) {
		cmd_ls();
	} else if (equal(argv[0], "font") && (argc == 2 || argc == 3)) {
		if (font_take()) {
			cmd_font(argv[1], argc == 3 ? argv[2] : NULL);
			font_busy = false;
		}
	} else if (equal(argv[0], "fonts")) {
		if (font_take()) {
			cmd_fonts(argv, argc);
			font_busy = false;
		}
	} else if (equal(argv[0], "wallpaper") && argc == 2) {
		cmd_wallpaper(argv[1]);
	} else if (equal(argv[0], "cat") && argc == 2) {
		cmd_cat(argv[1]);
	} else if (equal(argv[0], "run") && argc >= 2) {
		/* -w: the user lets this program open windows from the start; without it, a
		 * program that tries is asked about in a permission request. */
		u32 first = equal(argv[1], "-w") ? 2 : 1;
		u32 perms = PERM_CONSOLE | (first == 2 ? PERM_WINDOWS : 0);

		if (argc == first + 1 || (argc == first + 2 && parse_u64(argv[first + 1], &arg)))
			cmd_run(argv[first], arg, perms);
		else
			kprintf("run: unknown command or wrong arguments (try help)\n");
	} else {
		kprintf("%s: unknown command or wrong arguments (try help)\n", argv[0]);
	}
}

void shell_run(struct fat32 *fs)
{
	char line[SHELL_LINE]; /* one per shell: terminals run their own */

	if (fs)
		shell_fs = fs; /* a terminal's shell (NULL) uses the first shell's volume */
	if (fs && !kept_ready)
		settings_read();
	kprintf("Shell:  type help for the commands\n");
	for (;;) {
		kprintf(SHELL_PROMPT);
		read_line(line);
		run_command(line);
	}
}
