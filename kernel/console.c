/*
 * Project: Wyrm OS
 * Date: 2026-11-25
 * Authors: kwan, oda, sokpheng001
 *
 * Kernel console: connects kprintf to hal_console_putc and, once a screen is
 * attached, to a text console on it.
 */

#include "console.h"
#include "arch.h"
#include "backbuf.h"
#include "fbcon.h"
#include "hal.h"
#include "heap.h"
#include "file.h"
#include "keyboard.h"
#include "lib/clock.h"
#include "lib/cursor.h"
#include "lib/kprintf.h"
#include "lib/search.h"
#include "lib/glass.h"
#include "lib/icons.h"
#include "lib/wallpaper.h"
#include "pointer.h"
#include "shell.h"
#include "version.h"
#include "wm.h"
#include "syscall.h"
#include "thread.h"
#include "time.h"

/* Output before a screen is attached, kept for it: a ring of the latest bytes. */
static char early[CONSOLE_EARLY_LOG];
static usize early_len; /* bytes ever written to the ring */

static struct fbcon screen;
static bool on_screen;
/* The console draws into this buffer in memory; only changed parts reach the screen. */
static struct backbuf back;
static bool use_back;
/* Wyrm Sans as the console draws it, when the screen is large enough (fbcon_use_strokes). */
static u8 *glyph_cache;
static usize glyph_cache_len;

static void back_damage(void *ctx, u32 x, u32 y, u32 w, u32 h)
{
	backbuf_damage(ctx, x, y, w, h);
}

/* The desktop (console_desktop): a window manager drawing into the back buffer, and the
 * console in one of its windows. */
#define DESKTOP_COLOR	  0x5b7fa6u /* without memory for the wallpaper */
#define DESKTOP_MARGIN	  20	    /* free space around the console's window */
#define DESKTOP_TOP	  40	    /* above it: room for the top bar */
#define DESKTOP_CONSOLE_W 800	    /* narrowest console window, if the screen allows */
#define DESKTOP_SMALL_W	  1024	    /* narrower screens get a console window of 3/4 */

static struct wm wm;
static struct theme_settings look = THEME_DEFAULTS; /* console_set_appearance */
static s32 zone;				    /* console_set_zone */
static struct thread *look_thread;		    /* follow_time */
static volatile bool look_due;
static volatile bool switch_due; /* the top bar's light/dark switch was clicked */
static volatile bool about_due;	 /* About was chosen in the app's menu */
static volatile bool term_due;	 /* the dock's Terminal asked for a new terminal */
/* The dock's ask field: open (it takes the keyboard), what is typed, and the text handed
 * to the look thread with Enter (ask_due). */
static bool ask_open;
static char ask_text[WM_ASK_MAX + 1];
static usize ask_len;
static volatile bool ask_due;
static char ask_done[WM_ASK_MAX + 1];

/*
 * What the ask field searches: the dock's apps (by name, in the dock's order) and the
 * boot volume's files (read by the look thread each time the field opens, as reading
 * the disk must not happen in an interrupt). ask_found holds the places of the results
 * shown, best first; Enter or a click hands one to the look thread (ask_pick, a name
 * copied, and whether it is an app; -1: none) to open.
 */
#define ASK_APPS  6u
#define ASK_FILES 32u
static const char *const ask_app_names[ASK_APPS] = {"Files", "Terminal",   "Text editor",
						    "Notes", "Ask the AI", "Settings"};
static char ask_files[ASK_FILES][FAT32_NAME_SIZE];
static u32 ask_file_count;
static volatile bool ask_load_due;
static u32 ask_found[WM_ASK_ROWS];
static u32 ask_found_n;
static int ask_pick = -1; /* the app's place in the dock, or ASK_APPS for a file */
static char ask_pick_name[FAT32_NAME_SIZE];

/* The apps (each one's icon, by its number, CONSOLE_DOCK_APPS of them); only the Terminal
 * can be started yet. dock_list: the ones in the dock, in its order (console_set_dock_apps). */
static const u32 dock_apps[CONSOLE_DOCK_APPS] = {ICON_FILES, ICON_TERMINAL, ICON_TEXT,
						 ICON_NOTES, ICON_ASK,	    ICON_SETTINGS};
#define DOCK_TERMINAL 1u /* the Terminal's number */
static u32 dock_list[CONSOLE_DOCK_APPS] = {0, 1, 2, 3, 4, 5};
static u32 dock_n = CONSOLE_DOCK_APPS;
static struct gfx_surface desk;
/* The wallpaper (lib/wallpaper.c), the screen's size, drawn once in the look it shows
 * (wall_dark) and again only when light or dark changes. */
static struct gfx_surface wall;
static bool wall_dark;
static bool wall_busy; /* wall_follow is drawing */
/* A photo from the disk (console_set_wallpaper), the screen's size, shown instead of the
 * drawn wallpaper in both looks; wall_stale asks wall_follow to show a new choice. */
static u32 *photo;
static bool wall_stale;
static u32 wall_scene; /* the drawn scene (WALLPAPER_HILLS...) when there is no photo */
/* The living wallpaper (lib/wallpaper.c: stars by night, clouds by day), drawn by its
 * own thread TIME_FRAME_HZ times a second into the small parts of wall that move; the
 * blurred copy for the glass stays as it was drawn. scene_frame is the next frame to
 * draw (frames are drawn one after another, never skipped, so each frame's parts mend
 * the last one's), scene_drawn whether wall holds one. */
static struct thread *scene_thread;
static volatile bool scene_due;
static u32 scene_frame;
static bool scene_drawn;
/* The wallpaper blurred once for glass (lib/glass.c), redrawn with it; and the blur's
 * working space. */
#define DESKTOP_BLUR 16 /* blur radius in pixels: close to a Gaussian of sigma 16.5 */
static struct gfx_surface blurred;
static u32 *blur_work;
static struct fb win_fb; /* the console window's content */
static u32 win_id;
static bool desktop_on;

/* The About window (console_about): its content is drawn once into about_pixels, kept
 * for the next time it opens (freeing memory from the mouse's interrupt is not safe). */
#define ABOUT_W	     420
#define ABOUT_H	     180
#define ABOUT_MARGIN 20 /* from the screen's right edge */
#define ABOUT_TOP    80
#define ABOUT_BG     0xffffffu
#define ABOUT_FG     0x1c1c24u
static u32 *about_pixels;
/* The Icons window (console_icons), drawn the same way. */
static u32 icons_id;
static u32 *icons_pixels;
#define ICONS_W	   ((s32)ICON_COUNT * (CONSOLE_ICON_SIZE + CONSOLE_ICON_GAP) + CONSOLE_ICON_GAP)
#define ICONS_H	   (CONSOLE_ICON_GAP + CONSOLE_ICON_SIZE + 10 + 8 + 20)
#define ICONS_EDGE 20
static u32 about_id;

/* Program windows: their content pixels and the input waiting for the program, by
 * window manager id. */
static struct {
	u32 id;
	u32 *pixels;
	u64 events[SYS_WIN_EVENTS]; /* (type << 32) | data, oldest at tail */
	u32 head, tail;		    /* free-running */
} prog_wins[WM_MAX_WINDOWS];

/*
 * Terminal windows (console_term_open): each runs its own shell in its own thread. What
 * that thread, and every thread it starts, prints goes to its window (and to the serial
 * line, like everything); keys typed while its window has the focus go to it alone.
 */
#define TERM_MAX     4	/* terminals open at once */
#define TERM_COLS    64 /* FBCON_MIN_COLS and FBCON_MIN_ROWS: the scale the console uses */
#define TERM_ROWS    30
#define TERM_SCALE   2u /* the console's text size: TERM_COLS x TERM_ROWS fit it exactly */
#define TERM_KEYS    64 /* keys waiting for the shell; more are dropped */
#define TERM_TOP     60 /* the first terminal's top edge */
#define TERM_CASCADE 30 /* each further one this much lower and to the right */

struct term {
	u32 id; /* window manager id; 0: free */
	struct fb fb;
	struct fbcon con;
	char keys[TERM_KEYS];
	u32 head, tail;	       /* free-running */
	struct thread *reader; /* its shell, waiting for a key */
	bool closing;	       /* its close button was clicked */
	u32 *pixels;	       /* its content, freed when it closes */
	char *cells;
};

static struct term terms[TERM_MAX];

/* The first shell's terminal: the console's own window (struct thread's term points here
 * for the first shell and the programs it starts). On the desktop, threads that belong to
 * no terminal print only to the serial line and the kernel log. */
static char console_mark;

/* The kernel log: the last CONSOLE_LOG_SIZE bytes of everything printed (console_log). */
static char klog[CONSOLE_LOG_SIZE];
static u64 klog_len; /* bytes ever written; the newest at (klog_len - 1) % size */

/* The terminal whose window has id, or NULL. */
static struct term *term_of(u32 id)
{
	for (u32 i = 0; id && i < TERM_MAX; i++)
		if (terms[i].id == id)
			return &terms[i];
	return NULL;
}

/* The terminal the running thread prints to, or NULL for the console. */
static struct term *term_here(void)
{
	struct thread *t = thread_current();
	struct term *m = t && t->term != &console_mark ? t->term : NULL;

	return m && m->id ? m : NULL;
}

static void term_damage(void *ctx, u32 x, u32 y, u32 w, u32 h)
{
	struct term *m = ctx;

	wm_content_changed(&wm, m->id, (struct gfx_rect){(s32)x, (s32)y, (s32)w, (s32)h});
}

/* The program window with window manager id, or -1. */
static int prog_slot(u32 id)
{
	for (u32 i = 0; id && i < WM_MAX_WINDOWS; i++)
		if (prog_wins[i].id == id)
			return (int)i;
	return -1;
}

/* Queue an input event for program window slot (interrupts off); dropped when full. */
static void prog_event(int slot, u64 type, u64 data)
{
	if (slot < 0 || prog_wins[slot].head - prog_wins[slot].tail == SYS_WIN_EVENTS)
		return;
	prog_wins[slot].events[prog_wins[slot].head++ % SYS_WIN_EVENTS] = type << 32 | data;
}

static void show(void);

/* True if name is a program's file (ending in .BIN). */
static bool is_program(const char *name)
{
	usize len = 0;

	while (name[len])
		len++;
	return len > 4 && name[len - 4] == '.' && name[len - 3] == 'B' && name[len - 2] == 'I' &&
	       name[len - 1] == 'N';
}

/* Search the apps and files for the ask field's text and show the best results
 * (interrupts off). */
static void ask_search(void)
{
	const char *names[ASK_APPS + ASK_FILES];
	const char *shown[WM_ASK_ROWS];
	u32 icons[WM_ASK_ROWS];

	for (u32 i = 0; i < ASK_APPS; i++)
		names[i] = ask_app_names[i];
	for (u32 i = 0; i < ask_file_count; i++)
		names[ASK_APPS + i] = ask_files[i];
	ask_found_n =
	    search_names(ask_text, names, ASK_APPS + ask_file_count, ask_found, WM_ASK_ROWS);
	for (u32 k = 0; k < ask_found_n; k++) {
		u32 at = ask_found[k];

		shown[k] = names[at];
		/* Apps show their own icon; programs (.BIN) run in a terminal; other files
		 * are shown as text. */
		if (at < ASK_APPS)
			icons[k] = dock_apps[at];
		else if (is_program(names[at]))
			icons[k] = ICON_TERMINAL;
		else
			icons[k] = ICON_TEXT;
	}
	wm_set_ask_results(&wm, shown, icons, ask_found_n);
}

/* Open or close the ask field (closing forgets its text and results) and show it.
 * Opening asks the look thread to read the files again. */
static void ask_set(bool open)
{
	if (!open) {
		ask_len = 0;
		ask_text[0] = '\0';
	}
	ask_open = open;
	ask_search();
	wm_set_ask(&wm, open, ask_text);
	if (open && look_thread) {
		ask_load_due = true;
		look_due = true;
		thread_wake(look_thread);
	}
	show();
}

/* Result k of the ask field chosen (Enter: the first, or a click): the field closes and
 * the look thread logs what was typed and opens the result, if there is one. */
static void ask_choose(u32 k)
{
	for (usize i = 0; i <= ask_len; i++)
		ask_done[i] = ask_text[i];
	ask_pick = -1;
	if (k < ask_found_n) {
		u32 at = ask_found[k];
		const char *name = at < ASK_APPS ? ask_app_names[at] : ask_files[at - ASK_APPS];
		usize i = 0;

		for (; name[i] && i < FAT32_NAME_SIZE - 1; i++)
			ask_pick_name[i] = name[i];
		ask_pick_name[i] = '\0';
		ask_pick = at < ASK_APPS ? (int)at : (int)ASK_APPS;
	}
	ask_set(false);
	if (look_thread && ask_done[0]) {
		ask_due = true;
		look_due = true;
		thread_wake(look_thread);
	}
}

/*
 * A key for the open ask field: letters go into it, Backspace takes the last one back
 * (the results follow each change), Escape closes it, and Enter opens the first result
 * (or only hands the text on, with none) and closes it.
 */
static void ask_key(char c)
{
	if (c == '\r' || c == '\n') {
		ask_choose(0);
		return;
	}
	if (c == 0x1b) {
		ask_set(false);
		return;
	}
	if (c == '\b' || c == 0x7f) {
		if (ask_len)
			ask_text[--ask_len] = '\0';
	} else if (c >= ' ' && c <= '~' && ask_len < WM_ASK_MAX) {
		ask_text[ask_len++] = c;
		ask_text[ask_len] = '\0';
	}
	ask_search();
	wm_set_ask(&wm, true, ask_text);
	show();
}

/*
 * Permission requests (console_request): one open at a time. req_answer is 0 while it
 * waits, then WM_BAR_DENY or WM_BAR_ALLOW, set only from the real mouse and keyboard
 * (pointer_moved, route_key): a program cannot answer it, and a window a program draws
 * to look like it grants nothing. Allow once is not taken for REQ_ARM_MS after the
 * request appears, so a click meant for what was there before cannot allow it.
 */
#define REQ_ARM_MS 500u

static bool req_busy;
static u32 req_answer;
static u64 req_since;
static struct thread *req_waiter;

static void req_answered(u32 answer)
{
	if (!req_busy || req_answer)
		return;
	if (answer == WM_BAR_ALLOW && time_uptime_ms() - req_since < REQ_ARM_MS)
		return;
	req_answer = answer;
	if (req_waiter)
		thread_wake(req_waiter);
}

int console_request(const char *who, const char *what)
{
	unsigned long flags = arch_irq_save();

	/* One request at a time: a second waits its turn. */
	while (req_busy && desktop_on) {
		arch_irq_restore(flags);
		thread_yield();
		flags = arch_irq_save();
	}
	if (!desktop_on) {
		arch_irq_restore(flags);
		return -1;
	}
	req_busy = true;
	req_answer = 0;
	req_since = time_uptime_ms();
	wm_set_request(&wm, who, what);
	show();
	while (!req_answer) {
		req_waiter = thread_current();
		thread_block();
	}
	req_waiter = NULL;
	u32 answer = req_answer;

	wm_set_request(&wm, NULL, NULL);
	show();
	req_busy = false;
	arch_irq_restore(flags);
	return answer == WM_BAR_ALLOW;
}

/* A key typed on the desktop: the open ask field takes it; else the focused window's
 * program, if it is one; else Space opens the ask field when no shell would read it. */
static bool route_key(char c)
{
	/* An open permission request takes every key: Escape denies, Allow needs a click. */
	if (desktop_on && req_busy) {
		if (c == 0x1b)
			req_answered(WM_BAR_DENY);
		return true;
	}
	if (desktop_on && ask_open) {
		ask_key(c);
		return true;
	}

	struct term *m = desktop_on ? term_of(wm_focused(&wm)) : NULL;

	if (m) {
		if (m->head - m->tail < TERM_KEYS)
			m->keys[m->head++ % TERM_KEYS] = c;
		if (m->reader)
			thread_wake(m->reader);
		return true;
	}

	int slot = desktop_on ? prog_slot(wm_focused(&wm)) : -1;

	if (slot < 0) {
		if (!desktop_on || c != ' ' || wm_focused(&wm) == win_id)
			return false;
		ask_set(true);
		return true;
	}
	prog_event(slot, SYS_EV_KEY, (u8)c);
	return true;
}

/* The window manager changed r: draw it into the back buffer and note it for the screen. */
static void wm_damaged(void *ctx, struct gfx_rect r)
{
	(void)ctx;
	r = gfx_rect_intersect(r, gfx_surface_rect(&desk));
	if (gfx_rect_empty(r))
		return;
	wm_draw(&wm, r);
	backbuf_damage(&back, (u32)r.x, (u32)r.y, (u32)r.w, (u32)r.h);
}

/* The window manager drew r itself (a dragged window): only note it for the screen. */
static void wm_shown(void *ctx, struct gfx_rect r)
{
	(void)ctx;
	backbuf_damage(&back, (u32)r.x, (u32)r.y, (u32)r.w, (u32)r.h);
}

/* The console changed part of its window's content. */
static void win_damage(void *ctx, u32 x, u32 y, u32 w, u32 h)
{
	(void)ctx;
	wm_content_changed(&wm, win_id, (struct gfx_rect){(s32)x, (s32)y, (s32)w, (s32)h});
}

/* Bring the screen up to date with the back buffer. */
static void show(void)
{
	if (use_back)
		(void)backbuf_present(&back);
}

/*
 * The mouse moved: the arrow follows it, and on the desktop the windows answer it
 * (focus, drag). The arrow first appears with the first movement or button report, so
 * a machine without a mouse shows none. The console's own window cannot be closed: it
 * is the only way to type commands.
 */
/* A window's close button was clicked, or Close chosen in its menu: a terminal ends its
 * shell, About closes, a program is told; the console's own window stays. */
static void close_clicked(u32 clicked)
{
	struct term *closed = term_of(clicked);

	if (closed) {
		/* The shell ends itself the next time it waits for a key (at once, unless a
		 * program it started is still running). */
		closed->closing = true;
		if (closed->reader)
			thread_wake(closed->reader);
	} else if (clicked && clicked == about_id) {
		wm_close(&wm, about_id);
		about_id = 0;
	} else if (clicked && clicked == icons_id) {
		wm_close(&wm, icons_id);
		icons_id = 0;
	} else if (clicked && clicked != win_id) {
		prog_event(prog_slot(clicked), SYS_EV_CLOSE, 0);
	}
}

/*
 * The dock's Terminal was clicked: the topmost Terminal window (the console's or a
 * terminal's) comes to the top; if it is already there, the look thread opens a new
 * terminal (which needs memory).
 */
static void dock_terminal(void)
{
	for (u32 i = wm.count; i-- > 0;) {
		u32 id = wm.slots[wm.order[i]].id;

		if (id != win_id && !term_of(id))
			continue;
		if (id != wm_focused(&wm)) {
			wm_raise(&wm, id);
			return;
		}
		break;
	}
	if (look_thread) {
		term_due = true;
		look_due = true;
		thread_wake(look_thread);
	}
}

static void pointer_moved(u32 x, u32 y, u32 buttons)
{
	unsigned long flags = arch_irq_save();

	if (desktop_on) {
		bool press = (buttons & POINTER_LEFT) && !(wm.buttons & POINTER_LEFT);
		u32 clicked = wm_pointer(&wm, (s32)x, (s32)y, buttons);
		u32 bar = wm_bar_clicked(&wm);

		close_clicked(clicked);
		if (bar == WM_BAR_DENY || bar == WM_BAR_ALLOW)
			req_answered(bar);
		/* The ask field: a click opens it, a press anywhere else closes it. */
		if (bar == WM_BAR_ASK && !ask_open)
			ask_set(true);
		if (bar >= WM_BAR_RESULT && bar < WM_BAR_RESULT + WM_ASK_ROWS && ask_open)
			ask_choose(bar - WM_BAR_RESULT);
		if (press && ask_open) {
			struct gfx_rect f = wm_dock_field(&wm), r = wm_ask_results(&wm);
			bool in_f = (s32)x >= f.x && (s32)y >= f.y && (s32)x < f.x + f.w &&
				    (s32)y < f.y + f.h;
			bool in_r = (s32)x >= r.x && (s32)y >= r.y && (s32)x < r.x + r.w &&
				    (s32)y < r.y + r.h;

			if (!in_f && !in_r)
				ask_set(false);
		}
		if (bar == WM_BAR_CLOSE)
			close_clicked(wm_focused(&wm));
		if (bar >= WM_BAR_DOCK && bar < WM_BAR_DOCK + dock_n &&
		    dock_list[bar - WM_BAR_DOCK] == DOCK_TERMINAL)
			dock_terminal();
		/* The light/dark switch and About: the look thread changes the look (the
		 * wallpaper takes a while to draw) or opens About (which needs memory), never
		 * the interrupt. */
		if ((bar == WM_BAR_SWITCH || bar == WM_BAR_ABOUT) && look_thread) {
			if (bar == WM_BAR_SWITCH)
				switch_due = true;
			else
				about_due = true;
			look_due = true;
			thread_wake(look_thread);
		}
		/* A press in a program window's content: the program gets where. */
		u32 under = press ? wm_window_at(&wm, (s32)x, (s32)y) : 0;
		struct wm_window *w = wm_find(&wm, under);

		if (w && prog_slot(under) >= 0) {
			struct gfx_rect c = wm_content_rect(w->frame);
			s64 cx = (s64)x - c.x, cy = (s64)y - c.y;

			if (cx >= 0 && cy >= 0 && cx < c.w && cy < c.h)
				prog_event(prog_slot(under), SYS_EV_CLICK, (u64)cx << 16 | (u64)cy);
		}
	}
	backbuf_move_overlay(&back, (s32)x, (s32)y);
	show();
	arch_irq_restore(flags);
}

/* Serial terminals need CR+LF to start a new line; kernel code just writes '\n'. */
static void console_sink(char c, void *ctx)
{
	(void)ctx;
	if (c == '\n')
		hal_console_putc('\r');
	hal_console_putc(c);

	/* Any thread or interrupt handler may print: one character at a time. */
	unsigned long flags = arch_irq_save();

	struct thread *t = thread_current();
	struct term *m = desktop_on ? term_here() : NULL;

	klog[klog_len++ % CONSOLE_LOG_SIZE] = c;
	if (m) {
		fbcon_putc(&m->con, c);
		show();
	} else if (desktop_on && (!t || t->term != &console_mark)) {
		/* No terminal of its own: the serial line and the log have it. */
	} else if (on_screen) {
		fbcon_putc(&screen, c);
		show();
	} else
		early[early_len++ % CONSOLE_EARLY_LOG] = c;
	arch_irq_restore(flags);
}

bool console_attach_screen(const struct fb *fb)
{
	usize ncells = fbcon_cells_needed(fb);
	char *cells = ncells ? kmalloc(ncells) : NULL;
	/* The back buffer; without memory for it, the console draws on the screen directly. */
	u32 *pixels = kmalloc((usize)fb->width * fb->height * FB_BYTES_PER_PIXEL);

	use_back = pixels && backbuf_init(&back, fb, pixels);
	if (!use_back) {
		kfree(pixels);
		pixels = NULL;
	}
	if (!cells || !fbcon_init(&screen, use_back ? &back.back : fb, cells, ncells)) {
		kfree(cells);
		kfree(pixels);
		use_back = false;
		return false;
	}
	if (use_back) {
		fbcon_set_damage(&screen, back_damage, &back);
		backbuf_damage(&back, 0, 0, fb->width, fb->height);
		/* The pointer's arrow floats above the text (only with the back buffer). */
		(void)backbuf_set_overlay(&back, cursor_arrow(), CURSOR_KEY);
	}
	/* From scale 3 up, the smooth Wyrm Sans; without memory for it, the pixel font. */
	glyph_cache_len = fbcon_glyph_bytes(fb);
	glyph_cache = glyph_cache_len ? kmalloc(glyph_cache_len) : NULL;
	if (glyph_cache && !fbcon_use_strokes(&screen, glyph_cache, glyph_cache_len)) {
		kfree(glyph_cache);
		glyph_cache = NULL;
	}

	unsigned long flags = arch_irq_save();
	usize start = early_len > CONSOLE_EARLY_LOG ? early_len - CONSOLE_EARLY_LOG : 0;

	for (usize i = start; i < early_len; i++)
		fbcon_putc(&screen, early[i % CONSOLE_EARLY_LOG]);
	show();
	on_screen = true;
	arch_irq_restore(flags);
	if (use_back)
		pointer_set_listener(pointer_moved);
	return true;
}

void console_write(const char *buf, usize len)
{
	for (usize i = 0; i < len; i++)
		console_sink(buf[i], NULL);
}

void console_write_untrusted(const char *buf, usize len)
{
	/* Whole, like a kprintf (callers pass at most 64 bytes at a time). */
	unsigned long flags = arch_irq_save();

	for (usize i = 0; i < len; i++) {
		u8 c = (u8)buf[i];

		console_sink((c == '\n' || c == '\t' || (c >= 0x20 && c < 0x7f)) ? (char)c : '?',
			     NULL);
	}
	arch_irq_restore(flags);
}

/* ECMA-48 control sequences: erase the whole display, then cursor to row 1, column 1. */
#define CONSOLE_SERIAL_CLEAR "\x1b[2J\x1b[H"

void console_clear(void)
{
	for (const char *s = CONSOLE_SERIAL_CLEAR; *s; s++)
		hal_console_putc(*s);

	unsigned long flags = arch_irq_save();

	if (on_screen) {
		fbcon_clear(&screen);
		show();
	}
	arch_irq_restore(flags);
}

/* Write the text of old's rows that fit into con, the last ones first kept (trailing
 * spaces dropped, each row cut to con's width so none wraps). */
static void copy_text(struct fbcon *con, const struct fbcon *old)
{
	u32 used = old->cy + 1, first = used > con->rows ? used - con->rows : 0;

	for (u32 r = first; r < used; r++) {
		const char *row = old->cells + (usize)r * old->cols;
		u32 len = r == old->cy ? old->cx : old->cols;

		while (len > 0 && row[len - 1] == ' ')
			len--;
		if (len > con->cols)
			len = con->cols;
		if (r > first)
			fbcon_putc(con, '\n');
		for (u32 i = 0; i < len; i++)
			fbcon_putc(con, row[i]);
	}
}

const char *console_font_note(void)
{
	return screen.glyphs ? " in Wyrm Sans" : "";
}

/*
 * The window manager takes the look of the settings, "By time of day" at the local
 * minute. A machine without a clock (the Pi 4) is taken to be at noon: light.
 */
#define NO_CLOCK_MINUTE (12u * 60u)

/* The added font chosen for titles (console_set_added_font), or none. */
static const struct fonttext_font *added_font;
static const char *added_name;

static void resolve_look(struct theme *t)
{
	u64 now;
	u32 minute = NO_CLOCK_MINUTE;

	if (hal_wall_time(&now))
		minute = clock_local_minute(now, zone);
	theme_resolve(&look, minute, t);
	t->added = added_font;
}

/* The top bar's clock in the local time, or nothing on a machine without a clock. */
static void bar_clock(char out[WM_BAR_TEXT_MAX + 1])
{
	u64 now;

	_Static_assert(CLOCK_SHORT_TEXT <= WM_BAR_TEXT_MAX + 1, "the clock fits the bar");
	if (!hal_wall_time(&now) || !clock_short_text(now, zone, out))
		out[0] = '\0';
}

static void apply_look(void)
{
	struct theme t;

	resolve_look(&t);
	wm_set_theme(&wm, &t);
}

/* Draw the wallpaper for dark into wall and, when there is room for it, its blurred copy.
 * Interrupts on: this takes a while. True if the wallpaper was drawn. */
static bool draw_walls(bool dark)
{
	if (photo) {
		for (usize i = 0; i < (usize)wall.width * wall.height; i++)
			wall.pixels[i] = photo[i];
	} else if (!wallpaper_draw(&wall, WALLPAPER_LOOK(wall_scene, dark))) {
		return false;
	}
	if (blurred.pixels) {
		for (usize i = 0; i < (usize)wall.width * wall.height; i++)
			blurred.pixels[i] = wall.pixels[i];
		if (!glass_blur(&blurred, DESKTOP_BLUR, blur_work,
				GLASS_BLUR_WORK(wall.width, wall.height)))
			return false;
	}
	return true;
}

/*
 * Draw the wallpaper again if the look in effect is not the one it shows. Called with
 * interrupts on and the lock not held: drawing a large screen takes a while on a small
 * computer, and the keyboard, mouse and clock must not wait for it. While it is drawn the
 * window manager shows the plain colour; then the whole desktop is drawn again.
 */
static void wall_follow(void)
{
	for (;;) {
		struct theme t;

		resolve_look(&t);

		unsigned long flags = arch_irq_save();

		/* One drawing at a time (the shell and the look thread may both ask): the one
		 * drawing checks again when it is done, so a change meanwhile is not lost. */
		if (!desktop_on || !wall.pixels || wall_busy ||
		    (wm.wallpaper && !wall_stale && (photo || wall_dark == t.dark))) {
			arch_irq_restore(flags);
			return;
		}
		wall_busy = true;
		wall_stale = false;
		scene_drawn = false; /* drawn whole again: nothing moving is left in it */
		wm.wallpaper = NULL;
		wm.glass = NULL;
		arch_irq_restore(flags);

		bool ok = draw_walls(t.dark);

		flags = arch_irq_save();
		wall_busy = false;
		if (ok) {
			wall_dark = t.dark;
			wm.wallpaper = &wall;
			wm.glass = blurred.pixels ? &blurred : NULL;
		}
		apply_look();
		show();
		arch_irq_restore(flags);
		if (!ok)
			return;
	}
}

bool console_photo_size(u32 *w, u32 *h)
{
	if (!desktop_on || !wall.pixels)
		return false;
	*w = wall.width;
	*h = wall.height;
	return true;
}

int console_set_wallpaper(u32 scene, u32 *pixels)
{
	unsigned long flags = arch_irq_save();
	u32 *old = photo;

	/* The wallpaper being drawn may be reading the photo: not now. */
	if (scene >= WALLPAPER_SCENES || !desktop_on || !wall.pixels || wall_busy) {
		bool busy = wall_busy && scene < WALLPAPER_SCENES;

		arch_irq_restore(flags);
		return busy ? CONSOLE_PHOTO_BUSY : CONSOLE_PHOTO_NO_DESKTOP;
	}
	photo = pixels;
	wall_scene = scene;
	wall_stale = true;
	arch_irq_restore(flags);
	kfree(old);
	wall_follow();
	return 0;
}

bool console_look_dark(void)
{
	struct theme t;

	resolve_look(&t);
	return t.dark;
}

s32 console_zone(void)
{
	return zone;
}

bool console_set_zone(s32 minutes)
{
	if (minutes < CLOCK_ZONE_MIN || minutes > CLOCK_ZONE_MAX)
		return false;

	unsigned long flags = arch_irq_save();

	zone = minutes;
	if (desktop_on && look.mode == THEME_BY_TIME) {
		apply_look();
		show();
	}
	arch_irq_restore(flags);
	wall_follow();
	return true;
}

/* The drawn wallpaper is on the screen and may move. Lock held. */
static bool scene_on(void)
{
	return desktop_on && look.motion && !photo && !wall_busy && wm.wallpaper == &wall;
}

/* r lies wholly inside one window: its four corners are (windows are rectangles, their
 * round corners only make this answer no more often). */
static bool scene_hidden(struct gfx_rect r)
{
	u32 id = wm_window_at(&wm, r.x, r.y);

	return id && wm_window_at(&wm, r.x + r.w - 1, r.y) == id &&
	       wm_window_at(&wm, r.x, r.y + r.h - 1) == id &&
	       wm_window_at(&wm, r.x + r.w - 1, r.y + r.h - 1) == id;
}

/* The still picture again where the last frame drew something moving (Reduce motion).
 * Lock held. */
static void scene_still(void)
{
	struct gfx_rect parts[WALLPAPER_CHANGES_MAX];
	u32 n;

	if (!scene_drawn || !wall.pixels)
		return;
	n = wallpaper_changes(wall.width, wall.height, WALLPAPER_LOOK(wall_scene, wall_dark),
			      (scene_frame + WALLPAPER_FRAMES - 1) % WALLPAPER_FRAMES, parts);
	for (u32 i = 0; i < n; i++)
		(void)wallpaper_draw_rect(&wall, WALLPAPER_LOOK(wall_scene, wall_dark), parts[i]);
	scene_drawn = false;
}

/* Each frame (in the tick's interrupt): wake the scene thread, only when it has work. */
static void scene_tick(void)
{
	if (scene_on() && !scene_due) {
		scene_due = true;
		thread_wake(scene_thread);
	}
}

/*
 * The scene thread: each frame, the parts that move are drawn again into the wallpaper
 * and onto the screen, with the lock held (a frame is a few small parts: stars, clouds
 * or one narrow strip of the northern lights). A part wholly under a window is drawn
 * only into the wallpaper: nothing moves where nobody sees it, and the wallpaper is
 * right when the window goes.
 */
static void scene_main(void *arg)
{
	(void)arg;
	thread_current()->term = NULL;
	for (;;) {
		unsigned long flags = arch_irq_save();

		while (!scene_due)
			thread_block();
		scene_due = false;

		if (!scene_on()) {
			arch_irq_restore(flags);
			continue;
		}

		struct gfx_rect parts[WALLPAPER_CHANGES_MAX];
		u32 frame = scene_frame, shown = 0;
		u32 look = WALLPAPER_LOOK(wall_scene, wall_dark);
		u32 n = wallpaper_changes(wall.width, wall.height, look, frame, parts);

		scene_frame = (frame + 1) % WALLPAPER_FRAMES;
		scene_drawn = true;
		for (u32 i = 0; i < n; i++) {
			(void)wallpaper_draw_frame(&wall, look, parts[i], frame);
			if (!scene_hidden(parts[i])) {
				wm_damaged(NULL, parts[i]);
				shown++;
			}
		}
		if (shown)
			show();
		arch_irq_restore(flags);
	}
}

void console_dock(u32 *pos, s32 *icon)
{
	unsigned long flags = arch_irq_save();

	*pos = wm.dock_pos;
	*icon = wm.dock_icon;
	arch_irq_restore(flags);
}

/* The dock's apps to the window manager, in dock_list's order; the Terminal, if there,
 * is always open (the console's window is one). Interrupts off. */
static void dock_show(void)
{
	u32 icons[CONSOLE_DOCK_APPS], open = 0;

	for (u32 k = 0; k < dock_n; k++) {
		icons[k] = dock_apps[dock_list[k]];
		if (dock_list[k] == DOCK_TERMINAL)
			open |= 1u << k;
	}
	wm_set_dock(&wm, icons, dock_n);
	wm_set_dock_open(&wm, open);
}

u32 console_dock_apps(u32 *out)
{
	unsigned long flags = arch_irq_save();
	u32 n = dock_n;

	for (u32 k = 0; k < n; k++)
		out[k] = dock_list[k];
	arch_irq_restore(flags);
	return n;
}

bool console_set_dock_apps(const u32 *apps, u32 n)
{
	u32 seen = 0;

	if (n < 1 || n > CONSOLE_DOCK_APPS)
		return false;
	for (u32 k = 0; k < n; k++) {
		if (apps[k] >= CONSOLE_DOCK_APPS || (seen & (1u << apps[k])))
			return false;
		seen |= 1u << apps[k];
	}

	unsigned long flags = arch_irq_save();
	bool ok = desktop_on;

	if (ok) {
		for (u32 k = 0; k < n; k++)
			dock_list[k] = apps[k];
		dock_n = n;
		dock_show();
		show();
	}
	arch_irq_restore(flags);
	return ok;
}

bool console_dock_hidden(void)
{
	return wm.dock_hide;
}

bool console_set_dock_hide(bool on)
{
	unsigned long flags = arch_irq_save();
	bool ok = desktop_on;

	if (ok) {
		wm_set_dock_hide(&wm, on);
		show();
	}
	arch_irq_restore(flags);
	return ok;
}

bool console_desktop_on(void)
{
	return desktop_on;
}

bool console_set_dock(u32 pos, s32 icon)
{
	unsigned long flags = arch_irq_save();
	bool ok = desktop_on && wm_set_dock_look(&wm, pos, icon);

	if (ok)
		show();
	arch_irq_restore(flags);
	return ok;
}

/*
 * "By time of day": once a second the tick wakes this thread, which switches the
 * desktop between light and dark when the local time crosses THEME_DAY_START or
 * THEME_DAY_END. The check is a clock read and a comparison; the desktop is drawn again
 * only when the mode in effect changes.
 */
static void look_second(void)
{
	look_due = true;
	thread_wake(look_thread);
}

/* The boot volume's files (not its directories) for the ask field, read in the look
 * thread; the results are worked out again with them if the field is still open. */
static void ask_load_files(void)
{
	static char names[ASK_FILES][FAT32_NAME_SIZE];
	struct fat32 *fs = file_get_volume();
	struct fat32_file f;
	char name[FAT32_NAME_SIZE];
	u32 n = 0;

	for (u32 i = 0; fs && n < ASK_FILES && file_readdir(fs, i, name, &f) == 0; i++) {
		if (f.directory)
			continue;
		for (usize k = 0; k < FAT32_NAME_SIZE; k++)
			names[n][k] = name[k];
		n++;
	}

	unsigned long flags = arch_irq_save();

	for (u32 i = 0; i < n; i++)
		for (usize k = 0; k < FAT32_NAME_SIZE; k++)
			ask_files[i][k] = names[i][k];
	ask_file_count = n;
	if (desktop_on && ask_open) {
		ask_search();
		show();
	}
	arch_irq_restore(flags);
}

/*
 * What was typed into the ask field and Enter (or a click) chose: the log says what was
 * typed, then the choice opens. The Terminal opens a terminal; the other apps are not
 * written yet. A file opens in a new terminal, which runs it (a program, .BIN) or shows
 * it with cat, until the file viewer comes.
 */
static void ask_open_pick(const char *asked, int pick, const char *name)
{
	kprintf("Ask or search: %s\n", asked);
	if (pick < 0)
		return;
	if (pick == (int)DOCK_TERMINAL) {
		if (console_term_open() >= 0)
			kprintf("Terminal: opened from the search\n");
		return;
	}
	if (pick < (int)ASK_APPS) {
		kprintf("Ask or search: %s is not ready yet\n", name);
		return;
	}

	long id = console_term_open();
	usize len = 0;

	if (id < 0) {
		kprintf("Ask or search: no terminal for %s\n", name);
		return;
	}
	while (name[len])
		len++;

	const char *verb = is_program(name) ? "run " : "cat ";
	unsigned long flags = arch_irq_save();
	struct term *m = term_of((u32)id);

	/* The command, typed into the new terminal for its shell (TERM_KEYS holds it). */
	for (usize i = 0; m && i < 4; i++)
		m->keys[m->head++ % TERM_KEYS] = verb[i];
	for (usize i = 0; m && i < len; i++)
		m->keys[m->head++ % TERM_KEYS] = name[i];
	if (m) {
		m->keys[m->head++ % TERM_KEYS] = '\n';
		if (m->reader)
			thread_wake(m->reader);
	}
	arch_irq_restore(flags);
	kprintf("Ask or search: %s opened in a terminal\n", name);
}

static void follow_time(void *arg)
{
	(void)arg;
	thread_current()->term = NULL; /* its notes go to the log, not into a terminal */
	for (;;) {
		unsigned long flags = arch_irq_save();

		while (!look_due)
			thread_block();
		look_due = false;
		bool flip = switch_due, about = about_due, term = term_due, ask = ask_due;
		bool load = ask_load_due;
		char asked[WM_ASK_MAX + 1], picked[FAT32_NAME_SIZE];
		int pick = ask_pick;

		for (usize i = 0; i <= WM_ASK_MAX; i++)
			asked[i] = ask_done[i];
		for (usize i = 0; i < FAT32_NAME_SIZE; i++)
			picked[i] = ask_pick_name[i];
		switch_due = false;
		about_due = false;
		term_due = false;
		ask_due = false;
		ask_load_due = false;
		arch_irq_restore(flags);
		if (load)
			ask_load_files();
		if (ask)
			ask_open_pick(asked, pick, picked);
		if (about)
			(void)console_about();
		if (term && console_term_open() >= 0)
			kprintf("Terminal: opened from the dock\n");

		struct theme t;
		char text[WM_BAR_TEXT_MAX + 1];

		if (flip) {
			/* The switch: the other mode than the one in effect, kept as the setting
			 * (as appearance mode light or dark would). */
			struct theme_settings s;

			resolve_look(&t);
			flags = arch_irq_save();
			s = look;
			arch_irq_restore(flags);
			s.mode = t.dark ? THEME_LIGHT : THEME_DARK;
			(void)console_set_appearance(&s);
			kprintf("Appearance: %s now (from the top bar)\n",
				t.dark ? "light" : "dark");
		}

		resolve_look(&t);
		bar_clock(text);
		flags = arch_irq_save();
		if (desktop_on && wm_set_bar_text(&wm, text)) /* a new minute */
			show();
		bool changed = look.mode == THEME_BY_TIME && t.dark != wm.theme.dark;

		if (changed) {
			wm_set_theme(&wm, &t);
			show();
		}
		arch_irq_restore(flags);
		wall_follow();
		if (changed)
			kprintf("Appearance: %s now (by time of day)\n", t.dark ? "dark" : "light");
	}
}

void console_appearance(struct theme_settings *out)
{
	*out = look;
}

const char *console_added_font(void)
{
	return added_name;
}

bool console_set_added_font(const char *name, const struct fonttext_font *f)
{
	if (f && !wm.font_work && !(wm.font_work = kmalloc(sizeof(*wm.font_work))))
		return false;

	unsigned long flags = arch_irq_save();

	added_font = f;
	added_name = f ? name : NULL;
	if (desktop_on) {
		apply_look();
		show();
	}
	arch_irq_restore(flags);
	wall_follow();
	return true;
}

bool console_set_appearance(const struct theme_settings *s)
{
	if (!theme_settings_valid(s))
		return false;

	unsigned long flags = arch_irq_save();

	/* Reduce motion: what moved goes back to the still picture before it is drawn. */
	if (!s->motion && scene_on())
		scene_still();
	look = *s;
	if (desktop_on) {
		apply_look(); /* reports the whole screen, drawn at once */
		show();
	}
	arch_irq_restore(flags);
	wall_follow();
	return true;
}

bool console_desktop(void)
{
	if (desktop_on)
		return true;
	if (!on_screen || !use_back)
		return false;

	/* The console's window: the screen's height, and 5/8 of its width but at least
	 * DESKTOP_CONSOLE_W (64 characters at the usual text size), so other windows have
	 * room beside it. On a small screen (UTM's 800x600) that would fill it all: there
	 * the window takes 3/4 of the width, which still holds 64 characters at the
	 * smallest text size, and the wallpaper shows beside it. */
	const struct fb *scr = back.screen;
	s32 full = (s32)scr->width - 2 * DESKTOP_MARGIN, w = (s32)(scr->width * 5 / 8);

	if (scr->width < DESKTOP_SMALL_W)
		w = (s32)(scr->width * 3 / 4);
	else if (w < DESKTOP_CONSOLE_W)
		w = DESKTOP_CONSOLE_W;
	if (w > full)
		w = full;
	/* Above the dock. */
	struct gfx_rect frame = {DESKTOP_MARGIN, DESKTOP_TOP, w,
				 (s32)scr->height - DESKTOP_TOP - WM_DOCK_SPACE};

	if (frame.w < WM_MIN_W || frame.h < WM_MIN_H)
		return false;

	struct gfx_rect c = wm_content_rect(frame);
	struct fb wfb = {
	    .width = (u32)c.w, .height = (u32)c.h, .stride = (u32)c.w * FB_BYTES_PER_PIXEL};
	u32 *pixels = kmalloc((usize)c.w * c.h * FB_BYTES_PER_PIXEL);
	usize ncells;
	char *cells;

	wfb.base = (uptr)pixels;
	ncells = fbcon_cells_needed(&wfb);
	cells = ncells ? kmalloc(ncells) : NULL;
	if (!pixels || !cells) {
		kfree(pixels);
		kfree(cells);
		return false;
	}

	/* The wallpaper, drawn before the lock is taken (see wall_follow), kept for as long
	 * as the system runs; without the memory, the plain colour. */
	if (!wall.pixels) {
		u32 sw = back.back.width, sh = back.back.height;
		u32 *wp = kmalloc((usize)sw * sh * FB_BYTES_PER_PIXEL);
		struct theme t;

		resolve_look(&t);
		if (wp) {
			/* The blurred copy: glass needs it, the wallpaper does not. */
			u32 *bp = kmalloc((usize)sw * sh * FB_BYTES_PER_PIXEL);

			blur_work = bp ? kmalloc(GLASS_BLUR_WORK(sw, sh) * sizeof(u32)) : NULL;
			if (bp && blur_work) {
				blurred = (struct gfx_surface){bp, sw, sh, sw};
			} else {
				kfree(bp);
				kfree(blur_work);
				blur_work = NULL;
			}
			wall = (struct gfx_surface){wp, sw, sh, sw};
			if (draw_walls(t.dark)) {
				wall_dark = t.dark;
			} else {
				kfree(wp);
				kfree(blurred.pixels);
				kfree(blur_work);
				wall.pixels = NULL;
				blurred.pixels = NULL;
				blur_work = NULL;
			}
		}
	}

	unsigned long flags = arch_irq_save();
	struct fbcon old = screen;

	win_fb = wfb;
	desk = (struct gfx_surface){(u32 *)back.back.base, back.back.width, back.back.height,
				    back.back.stride / FB_BYTES_PER_PIXEL};
	wm_init(&wm, &desk, DESKTOP_COLOR);
	if (wall.pixels)
		wm.wallpaper = &wall;
	if (blurred.pixels)
		wm.glass = &blurred;
	apply_look(); /* nobody is told yet: the whole desktop is drawn below */
	char text[WM_BAR_TEXT_MAX + 1];

	bar_clock(text);
	wm_set_bar(&wm, true);
	(void)wm_set_bar_text(&wm, text);
	dock_show();
	if (!fbcon_init(&screen, &win_fb, cells, ncells) ||
	    !(win_id = wm_open(&wm, frame, "Terminal", pixels))) {
		screen = old;
		arch_irq_restore(flags);
		kfree(pixels);
		kfree(cells);
		return false;
	}
	/* The window is no larger than the screen, so the cache holds its glyphs too. */
	if (glyph_cache)
		(void)fbcon_use_strokes(&screen, glyph_cache, glyph_cache_len);
	copy_text(&screen, &old);
	fbcon_set_damage(&screen, win_damage, NULL);
	wm.damage = wm_damaged;
	wm.shown = wm_shown;
	keyboard_set_router(route_key);
	wm_damaged(NULL, gfx_surface_rect(&desk)); /* the whole desktop, once */
	desktop_on = true;
	show();
	arch_irq_restore(flags);
	kfree(old.cells);
	kprintf("Desktop: the console is in a window, %ux%u characters\n", screen.cols,
		screen.rows);
	/* The shell that opened the desktop owns the console's window, and so do the
	 * programs it starts; other threads' messages go to the log. */
	thread_current()->term = &console_mark;
	if (!look_thread && (look_thread = thread_create("look", follow_time, NULL)))
		time_set_second(look_second);
	if (!scene_thread && (scene_thread = thread_create("scene", scene_main, NULL)))
		time_set_frame(scene_tick);
	return true;
}

bool console_has_focus(void)
{
	unsigned long flags = arch_irq_save();
	bool focus = !desktop_on || wm_focused(&wm) == win_id;

	arch_irq_restore(flags);
	return focus;
}

bool console_icons(void)
{
	if (!desktop_on)
		return false;
	s32 fw = ICONS_W + 2 * WM_BORDER, fh = ICONS_H + WM_TITLE_H + WM_BORDER;

	if (!icons_pixels) {
		u32 *p = kmalloc((usize)ICONS_W * ICONS_H * FB_BYTES_PER_PIXEL);

		if (!p)
			return false;
		struct gfx_surface s = {p, ICONS_W, ICONS_H, ICONS_W};
		struct gfx_rect all = {0, 0, ICONS_W, ICONS_H};
		static const char *const names[ICON_COUNT] = {"Files", "Terminal", "Text editor",
							      "Notes", "Ask AI",   "Settings"};

		gfx_fill_rect(&s, all, all, ABOUT_BG);
		for (u32 k = 0; k < ICON_COUNT; k++) {
			s32 x = CONSOLE_ICON_GAP + (s32)k * (CONSOLE_ICON_SIZE + CONSOLE_ICON_GAP);
			usize n = 0;

			while (names[k][n])
				n++;
			(void)icon_draw(&s, all, x, CONSOLE_ICON_GAP, CONSOLE_ICON_SIZE, k);
			/* The name centred under the icon, 8 pixels a character. */
			gfx_text(&s, all, x + (CONSOLE_ICON_SIZE - (s32)n * 8) / 2,
				 CONSOLE_ICON_GAP + CONSOLE_ICON_SIZE + 10, names[k], n, 1,
				 ABOUT_FG);
		}
		icons_pixels = p;
	}

	unsigned long flags = arch_irq_save();
	struct gfx_rect frame = {(s32)desk.width - ICONS_EDGE - fw, CONSOLE_ICONS_TOP, fw, fh};

	if (icons_id && wm_find(&wm, icons_id))
		wm_raise(&wm, icons_id);
	else
		icons_id = wm_open(&wm, frame, "Icons", icons_pixels);
	show();
	arch_irq_restore(flags);
	return icons_id != 0;
}

bool console_about(void)
{
	if (!desktop_on)
		return false;
	struct gfx_rect c = wm_content_rect((struct gfx_rect){0, 0, ABOUT_W, ABOUT_H});

	if (!about_pixels) {
		u32 *p = kmalloc((usize)c.w * c.h * FB_BYTES_PER_PIXEL);

		if (!p)
			return false;
		struct gfx_surface s = {p, (u32)c.w, (u32)c.h, (u32)c.w};
		struct gfx_rect all = {0, 0, c.w, c.h};
		static const char line1[] = WYRM_NAME " " WYRM_VERSION;
		static const char line2[] = "Drag a window by its title bar.";

		gfx_fill_rect(&s, all, all, ABOUT_BG);
		gfx_text(&s, all, 16, 16, line1, sizeof(line1) - 1, 2, ABOUT_FG);
		gfx_text(&s, all, 16, 48, line2, sizeof(line2) - 1, 2, ABOUT_FG);
		about_pixels = p;
	}

	unsigned long flags = arch_irq_save();
	struct gfx_rect frame = {(s32)desk.width - ABOUT_MARGIN - ABOUT_W, ABOUT_TOP, ABOUT_W,
				 ABOUT_H};

	if (about_id)
		wm_raise(&wm, about_id);
	else
		about_id = wm_open(&wm, frame, "About", about_pixels);
	show();
	arch_irq_restore(flags);
	return about_id != 0;
}

static unsigned long print_begin(void)
{
	return arch_irq_save();
}

static void print_end(unsigned long flags)
{
	arch_irq_restore(flags);
}

void console_init(void)
{
	kprintf_set_output(console_sink, NULL);
	/* A whole kprintf at a time: interrupts (and so other threads) wait for one call;
	 * every call is short, and programs' output arrives in pieces of 64 bytes. */
	kprintf_set_bracket(print_begin, print_end);
}

/* Program windows: their content pixels, by window manager id. */

#define PROG_WIN_TOP	 120 /* the first program window's top edge */
#define PROG_WIN_CASCADE 30  /* each further window this much lower and to the right */
#define PROG_WIN_WHITE	 0xffffffu

long console_win_open(s32 w, s32 h, const char *title)
{
	if (!desktop_on)
		return -SYS_ENODEV;

	u32 slot = 0;

	while (slot < WM_MAX_WINDOWS && prog_wins[slot].id)
		slot++;
	if (slot == WM_MAX_WINDOWS)
		return -SYS_EMFILE;
	/* Cleared before anything can show it: no old kernel memory reaches the screen. */
	u32 *pixels = kmalloc((usize)w * (usize)h * FB_BYTES_PER_PIXEL);

	if (!pixels)
		return -SYS_ENOMEM;
	for (usize i = 0; i < (usize)w * (usize)h; i++)
		pixels[i] = PROG_WIN_WHITE;

	unsigned long flags = arch_irq_save();
	s32 fw = w + 2 * WM_BORDER, fh = h + WM_TITLE_H + WM_BORDER;
	s32 k = (s32)wm.count - 1; /* windows open besides the console's */
	s32 x = ((s32)desk.width - fw) / 2 + k * PROG_WIN_CASCADE,
	    y = PROG_WIN_TOP + k * PROG_WIN_CASCADE;

	if (x + fw > (s32)desk.width)
		x = (s32)desk.width - fw;
	if (y + fh > (s32)desk.height)
		y = (s32)desk.height - fh;
	x = x < 0 ? 0 : x;
	y = y < 0 ? 0 : y;
	u32 id = wm_open(&wm, (struct gfx_rect){x, y, fw, fh}, title, pixels);

	if (id) {
		prog_wins[slot].id = id;
		prog_wins[slot].pixels = pixels;
		prog_wins[slot].head = prog_wins[slot].tail = 0;
		show();
	}
	arch_irq_restore(flags);
	if (!id) {
		kfree(pixels);
		return -SYS_EMFILE;
	}
	return (long)id;
}

void console_win_fill(u32 id, struct gfx_rect r, u32 color)
{
	unsigned long flags = arch_irq_save();
	struct wm_window *w = wm_find(&wm, id);

	if (w) {
		struct gfx_rect all = gfx_surface_rect(&w->content);

		gfx_fill_rect(&w->content, all, r, color);
		wm_content_changed(&wm, id, gfx_rect_intersect(r, all));
		show();
	}
	arch_irq_restore(flags);
}

void console_win_text(u32 id, s32 x, s32 y, const char *s, usize len, u32 scale, u32 color)
{
	unsigned long flags = arch_irq_save();
	struct wm_window *w = wm_find(&wm, id);

	if (w) {
		struct gfx_rect all = gfx_surface_rect(&w->content);

		gfx_text(&w->content, all, x, y, s, len, scale, color);
		/* Only the line's height changed; the whole width is simplest to report. */
		wm_content_changed(&wm, id,
				   (struct gfx_rect){0, y, all.w, (s32)(FONT_HEIGHT * scale)});
		show();
	}
	arch_irq_restore(flags);
}

void console_win_close(u32 id)
{
	u32 *pixels = NULL;
	unsigned long flags = arch_irq_save();

	for (u32 i = 0; i < WM_MAX_WINDOWS; i++)
		if (prog_wins[i].id == id) {
			wm_close(&wm, id);
			pixels = prog_wins[i].pixels;
			prog_wins[i].id = 0;
			show();
		}
	arch_irq_restore(flags);
	kfree(pixels);
}

void console_win_put(u32 id, s32 x, s32 y, s32 w, s32 h, const u32 *pixels)
{
	unsigned long flags = arch_irq_save();
	struct wm_window *win = wm_find(&wm, id);

	if (win) {
		struct gfx_rect all = gfx_surface_rect(&win->content);
		const struct gfx_surface pic = {(u32 *)pixels, (u32)w, (u32)h, (u32)w};

		gfx_blit(&win->content, all, x, y, &pic, gfx_surface_rect(&pic));
		wm_content_changed(&wm, id, gfx_rect_intersect((struct gfx_rect){x, y, w, h}, all));
		show();
	}
	arch_irq_restore(flags);
}

u64 console_win_event(u32 id)
{
	unsigned long flags = arch_irq_save();
	int slot = prog_slot(id);
	u64 ev = 0;

	if (slot >= 0 && prog_wins[slot].head != prog_wins[slot].tail)
		ev = prog_wins[slot].events[prog_wins[slot].tail++ % SYS_WIN_EVENTS];
	arch_irq_restore(flags);
	return ev;
}

static void term_main(void *arg)
{
	thread_current()->term = arg;
	shell_run(NULL);
}

long console_term_open(void)
{
	if (!desktop_on)
		return -SYS_ENODEV;

	u32 slot = 0;

	while (slot < TERM_MAX && terms[slot].id)
		slot++;
	if (slot == TERM_MAX)
		return -SYS_EMFILE;

	struct term *m = &terms[slot];
	s32 cw = (s32)(TERM_COLS * FBCON_CELL_W(TERM_SCALE)),
	    ch = (s32)(TERM_ROWS * FBCON_CELL_H(TERM_SCALE));
	struct fb fb = {
	    .width = (u32)cw, .height = (u32)ch, .stride = (u32)cw * FB_BYTES_PER_PIXEL};
	u32 *pixels = kmalloc((usize)cw * ch * FB_BYTES_PER_PIXEL);
	usize ncells;
	char *cells;

	fb.base = (uptr)pixels;
	ncells = fbcon_cells_needed(&fb);
	cells = ncells ? kmalloc(ncells) : NULL;
	if (!pixels || !cells) {
		kfree(pixels);
		kfree(cells);
		return -SYS_ENOMEM;
	}

	unsigned long flags = arch_irq_save();
	s32 fw = cw + 2 * WM_BORDER, fh = ch + WM_TITLE_H + WM_BORDER;
	s32 x = (s32)desk.width - fw - DESKTOP_MARGIN - (s32)slot * TERM_CASCADE,
	    y = TERM_TOP + (s32)slot * TERM_CASCADE;

	if (y + fh > (s32)desk.height)
		y = (s32)desk.height - fh;
	x = x < 0 ? 0 : x;
	y = y < 0 ? 0 : y;
	m->fb = fb;
	m->head = m->tail = 0;
	m->reader = NULL;
	m->closing = false;
	m->pixels = pixels;
	m->cells = cells;
	u32 id = 0;

	if (fbcon_init(&m->con, &m->fb, cells, ncells)) {
		if (glyph_cache)
			(void)fbcon_use_strokes(&m->con, glyph_cache, glyph_cache_len);
		fbcon_clear(&m->con);
		id = wm_open(&wm, (struct gfx_rect){x, y, fw, fh}, "Terminal", pixels);
	}
	if (id) {
		m->id = id;
		fbcon_set_damage(&m->con, term_damage, m);
		wm_damaged(NULL, (struct gfx_rect){x, y, fw, fh});
		show();
	}
	arch_irq_restore(flags);
	if (!id) {
		kfree(pixels);
		kfree(cells);
		return -SYS_EMFILE;
	}
	if (!thread_create("terminal", term_main, m)) {
		/* No shell: the window is no use. */
		flags = arch_irq_save();
		wm_close(&wm, id);
		m->id = 0;
		show();
		arch_irq_restore(flags);
		kfree(pixels);
		kfree(cells);
		return -SYS_ENOMEM;
	}
	return (long)id;
}

int console_term_getc(void)
{
	struct term *m = term_here();

	if (!m)
		return -1;

	unsigned long flags = arch_irq_save();

	while (m->head == m->tail && !m->closing) {
		m->reader = thread_current();
		thread_block();
	}
	m->reader = NULL;
	if (m->closing) {
		arch_irq_restore(flags);
		return CONSOLE_TERM_CLOSED;
	}
	char c = m->keys[m->tail++ % TERM_KEYS];

	arch_irq_restore(flags);
	return (u8)c;
}

void console_term_exit(void)
{
	struct term *m = term_here();

	if (!m)
		return;

	unsigned long flags = arch_irq_save();

	wm_close(&wm, m->id);
	m->id = 0; /* from here on this thread's prints go to the console */
	show();
	arch_irq_restore(flags);
	kfree(m->pixels);
	kfree(m->cells);
	m->pixels = NULL;
	m->cells = NULL;
	thread_exit();
}

bool console_in_term(void)
{
	return term_here() != NULL;
}

bool console_term_closing(void)
{
	struct term *m = term_here();

	return m && m->closing;
}

usize console_log(char *buf, usize len)
{
	unsigned long flags = arch_irq_save();
	u64 have = klog_len < CONSOLE_LOG_SIZE ? klog_len : CONSOLE_LOG_SIZE;
	usize n = have < len ? (usize)have : len;
	u64 start = klog_len - n;

	for (usize i = 0; i < n; i++)
		buf[i] = klog[(start + i) % CONSOLE_LOG_SIZE];
	arch_irq_restore(flags);
	return n;
}
