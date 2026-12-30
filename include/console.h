/*
 * Project: Wyrm OS
 * Date: 2026-11-25
 * Authors: kwan, oda, sokpheng001
 *
 * Kernel console: routes kprintf output to the board console through the HAL.
 */

#ifndef WYRM_CONSOLE_H
#define WYRM_CONSOLE_H

#include "fb.h"
#include "lib/gfx.h"
#include "lib/theme.h"
#include "types.h"

#ifndef __ASSEMBLY__

/* Call after hal_init(). From then on kprintf writes to the board console. */
void console_init(void);

/* Write len bytes to the console exactly as kprintf would (newline becomes CR+LF). */
void console_write(const char *buf, usize len);

/*
 * Write text that came from outside the kernel (a program, a file on disk). Only
 * printable ASCII, newline and tab pass; every other byte is written as '?'. Terminal
 * control sequences (ESC and the other C0 and C1 controls) could otherwise move the
 * cursor, clear the screen or rewrite earlier lines, passing the text off as the
 * kernel's own, such as a permission prompt. Written whole, with interrupts off: pass a
 * few dozen bytes at a time.
 */
void console_write_untrusted(const char *buf, usize len);

/*
 * Clear the console: the screen, if one is attached, is emptied with the cursor at the
 * top left, and the serial terminal is sent the same request (ECMA-48 "erase in
 * display" ESC [ 2 J, then "cursor position" ESC [ H). Only the kernel can do this:
 * console_write_untrusted never lets ESC through.
 */
void console_clear(void);

/*
 * Also show console output on the screen fb (needs the heap). The output written so far
 * is replayed first (the last CONSOLE_EARLY_LOG bytes of it), so the screen shows the
 * boot messages too. Returns false if the screen is too small or out of memory.
 */
bool console_attach_screen(const struct fb *fb);

/* " in Wyrm Sans" if the screen's text is drawn in Wyrm Sans (from scale 3 up), else "":
 * for the boot report's Console line. */
const char *console_font_note(void);

/*
 * Switch the screen to the desktop: the text console moves into a window (its latest
 * lines kept) over the desktop, drawn by the window manager through the back buffer.
 * True if the desktop is shown (also when it already was); false without a screen
 * with a back buffer, or out of memory, and the console stays as it was.
 */
bool console_desktop(void);

/* True if typed keys are for the console: always, except on the desktop when another
 * window is focused (the keyboard goes only to the focused window). */
bool console_has_focus(void);

/*
 * Terminal windows: console_term_open opens one on the desktop (64 x 30 characters) with
 * its own shell, and returns its window manager id, or -SYS_ENODEV (no desktop),
 * -SYS_ENOMEM or -SYS_EMFILE (4 are open, or no window slot). A thread prints into the
 * terminal it belongs to (struct thread's term, passed on to the threads it starts).
 * console_in_term tells whether the running thread belongs to one; console_term_getc
 * waits for the next key typed into its window (-1 if it belongs to none).
 */
long console_term_open(void);

/*
 * The kernel log: everything printed is kept here too, the last CONSOLE_LOG_SIZE bytes.
 * On the desktop it is the only place on the screen side for messages of threads that
 * belong to no terminal (they also go to the serial line). console_log copies the newest
 * len bytes at most into buf and returns how many.
 */
#define CONSOLE_LOG_SIZE (32u * 1024u)
usize console_log(char *buf, usize len);

bool console_in_term(void);
int console_term_getc(void);

/* What console_term_getc gives once the terminal's close button was clicked. */
#define CONSOLE_TERM_CLOSED (-2)

/* Close the running thread's terminal (its window and memory) and end the thread: a
 * terminal's shell calls it for exit or the close button. Returns only if the thread
 * belongs to no terminal. */
void console_term_exit(void);

/* True if the running thread's terminal had its close button clicked. */
bool console_term_closing(void);

/*
 * Windows for programs (kernel/user.c checks the permission and the owner first).
 * console_win_open opens a window with a white w x h content area and title on top of
 * the others and returns its window manager id, or -SYS_ENODEV (no desktop), -SYS_ENOMEM
 * or -SYS_EMFILE (no window slot left). The others act on a window opened this way:
 * fill a rectangle of its content, draw text in it (both cut to the content, then shown
 * on the screen), or close it.
 */
long console_win_open(s32 w, s32 h, const char *title);

/* Ask the user, in a permission request on the desktop (wm_set_request), whether who
 * may do what ("wants to open windows"); the calling thread waits for the answer, and
 * requests from several threads are asked one after another. Returns 1 (Allow once), 0
 * (Deny), or -1 when there is no desktop to ask on. */
int console_request(const char *who, const char *what);
void console_win_fill(u32 id, struct gfx_rect r, u32 color);
void console_win_text(u32 id, s32 x, s32 y, const char *s, usize len, u32 scale, u32 color);
void console_win_close(u32 id);
/* The window's oldest input event (syscall.h: SYS_WIN_EVENT), removed; 0 if none. */
u64 console_win_event(u32 id);
/* Copy a w x h picture (pixels, row by row) into the content at x, y, cut to it. */
void console_win_put(u32 id, s32 x, s32 y, s32 w, s32 h, const u32 *pixels);

/* On the desktop, open the About window on top (or bring it there): it has the focus,
 * so keys no longer reach the console until its window is clicked. False if the
 * desktop is not shown or out of memory. */
bool console_about(void);

/* The same for the Icons window, which shows every icon of the set (lib/icons.c) at
 * CONSOLE_ICON_SIZE pixels with its name, CONSOLE_ICONS_TOP pixels from the top and
 * 20 from the right edge. */
#define CONSOLE_ICON_SIZE 64
#define CONSOLE_ICON_GAP  24
#define CONSOLE_ICONS_TOP 300
bool console_icons(void);

/* The appearance settings (include/lib/theme.h), THEME_DEFAULTS at boot. Setting them
 * (false, changing nothing, if a choice is not valid) redraws the desktop in the new look
 * if it is shown, else the desktop takes it when it starts. */
void console_appearance(struct theme_settings *out);
bool console_set_appearance(const struct theme_settings *s);

/* Window titles in the added font f, named name (fonts_find; it must stay while used), or
 * back in the Appearance font family for NULL. False if out of memory. */
bool console_set_added_font(const char *name, const struct fonttext_font *f);

/* The added font titles are drawn in, or NULL for the Appearance font family. */
const char *console_added_font(void);

/* Whether the look in effect now is dark (for "By time of day", at the local time). */
bool console_look_dark(void);

/* The desktop's size, which a photo wallpaper must have; false without the desktop or
 * without memory for a wallpaper. */
bool console_photo_size(u32 *w, u32 *h);

/* Show pixels (the size console_photo_size gave, kmalloc'd; the console keeps and frees
 * them) as the wallpaper in both looks, or for NULL the drawn scene (WALLPAPER_HILLS,
 * WALLPAPER_AURORA: include/lib/wallpaper.h). Returns 0, or CONSOLE_PHOTO_BUSY (the
 * wallpaper is being drawn: try again; pixels stay the caller's) or
 * CONSOLE_PHOTO_NO_DESKTOP (likewise, also for a scene past the last). */
#define CONSOLE_PHOTO_BUSY	 (-1)
#define CONSOLE_PHOTO_NO_DESKTOP (-2)
int console_set_wallpaper(u32 scene, u32 *pixels);

/* The time zone, minutes east of UTC (0 at boot), used for the local time: setting it
 * (false if outside CLOCK_ZONE_MIN..CLOCK_ZONE_MAX) redraws a desktop that follows the
 * time of day. */
s32 console_zone(void);
bool console_set_zone(s32 minutes);

/* The dock's place (WM_DOCK_BOTTOM, _LEFT or _RIGHT, include/wm.h) and icon size in
 * pixels: setting them (false, changing nothing, if not offered or with no desktop)
 * moves the dock at once. console_desktop_on: whether the desktop is shown. */
void console_dock(u32 *pos, s32 *icon);
bool console_desktop_on(void);

/* The apps that can be in the dock, by number: 0 Files, 1 Terminal, 2 Text editor,
 * 3 Notes, 4 Ask the AI, 5 Settings. console_dock_apps copies the dock's ones, in its
 * order, to out (CONSOLE_DOCK_APPS of room) and returns how many; console_set_dock_apps
 * makes them apps[0..n) (false, changing nothing, unless 1 to CONSOLE_DOCK_APPS
 * different apps on the desktop). Hidden: the dock waits for the pointer at its edge
 * (wm_set_dock_hide). */
#define CONSOLE_DOCK_APPS 6u
u32 console_dock_apps(u32 *out);
bool console_set_dock_apps(const u32 *apps, u32 n);
bool console_dock_hidden(void);
bool console_set_dock_hide(bool on);
bool console_set_dock(u32 pos, s32 icon);

/* Bytes of output kept until a screen is attached. */
#define CONSOLE_EARLY_LOG 4096u

#endif /* !__ASSEMBLY__ */

#endif /* WYRM_CONSOLE_H */
