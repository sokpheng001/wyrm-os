/*
 * Project: Wyrm OS
 * Date: 2026-12-18
 * Authors: kwan, oda, sokpheng001
 *
 * The window manager (kernel/wm.c): windows with a title bar and rounded corners, kept in
 * a stacking order and drawn onto a surface (the screen's back buffer) over a desktop
 * colour. Each window's content is its own surface; nothing a window draws can reach
 * outside its content area, and a window covers those below it. The look (colours,
 * corners, the title's font) comes from the appearance settings (include/lib/theme.h);
 * solid colours for now, glass comes later.
 */

#ifndef WYRM_WM_H
#define WYRM_WM_H

#include "lib/fonttext.h"
#include "lib/gfx.h"
#include "lib/stroke.h"
#include "lib/theme.h"
#include "types.h"

#ifndef __ASSEMBLY__

#define WM_MAX_WINDOWS	16u
#define WM_TITLE_MAX	40u /* characters of a title kept; longer titles are cut */
#define WM_TITLE_H	32  /* title bar height in pixels */
/* The title's text (Wyrm Sans at scale 2, STROKE_CELL_H(2) tall) from the frame's top:
 * the capitals' middle (y = 12 in the design) on the bar's middle row. */
#define WM_TITLE_TEXT_Y ((WM_TITLE_H - 1) / 2 - (120 - STROKE_TOP) * STROKE_UNIT_PX * 2 / 1000)
#define WM_TITLE_SCALE	2
/* An added font in titles: the stroke fonts' em (180 units) and baseline (180 units below
 * the cell's y 0, STROKE_TOP above the top) at WM_TITLE_SCALE, so it lines up with them. */
#define WM_ADDED_SIZE	(180 * STROKE_UNIT_PX * WM_TITLE_SCALE / 1000)
#define WM_ADDED_BASE                                                                              \
	(WM_TITLE_TEXT_Y + (180 - STROKE_TOP) * STROKE_UNIT_PX * WM_TITLE_SCALE / 1000)
#define WM_BORDER   1  /* frame line around the window */
#define WM_RADIUS   22 /* the default corner radius ("Round"); the theme's is used */
#define WM_MIN_W    (2 * WM_RADIUS + 80) /* smallest frame: room for the buttons */
#define WM_MIN_H    (WM_TITLE_H + WM_RADIUS + WM_BORDER)
#define WM_BUTTON_D 12 /* button diameter */

/*
 * The top bar (docs/DESIGN.md), when it is on: floating WM_BAR_INSET pixels in from the
 * surface's top, left and right edges and above every window, with the Wyrm OS mark on
 * the left and a text set by the window manager's owner (the date and the time) on the
 * right. Windows are dragged no higher than WM_BAR_INSET below it.
 */
#define WM_BAR_INSET	   6
#define WM_BAR_H	   28
#define WM_BAR_MARGIN	   14 /* the texts from the bar's ends */
#define WM_BAR_TEXT_MAX	   32u
#define WM_BAR_MARK	   "Wyrm OS"
/* Left of the clock (whose room is the width of WM_BAR_CLOCK_ROOM, so nothing moves as
 * the minutes change): the light/dark switch, then the badge saying the AI runs on this
 * machine and the network is off (there is no network yet). */
#define WM_BAR_CLOCK_ROOM  "Wed 28 May 00:00"
#define WM_BAR_GAP	   16
#define WM_BAR_SWITCH_W	   34
#define WM_BAR_SWITCH_H	   18
#define WM_BAR_KNOB	   14
#define WM_BAR_BADGE	   "Local AI, offline"
#define WM_BAR_BADGE_H	   22
#define WM_BAR_BADGE_PAD   10 /* the badge's text from its ends */
/* What a click on the top bar hit (wm_bar_clicked). */
#define WM_BAR_NONE	   0u
#define WM_BAR_SWITCH	   1u
#define WM_BAR_APP	   2u /* the focused window's name: opens its menu */
#define WM_BAR_ABOUT	   3u /* the menu's items */
#define WM_BAR_CLOSE	   4u
#define WM_BAR_ASK	   5u /* the dock's ask field */
#define WM_BAR_DENY	   6u /* the permission request's buttons */
#define WM_BAR_ALLOW	   7u
/* A click on the ask field's result k is told as WM_BAR_RESULT + k. */
#define WM_BAR_RESULT	   8u
/*
 * Right of the mark, the focused window's name; a click on it opens the app's menu below
 * it, over every window, with WM_MENU_ITEMS items. A press anywhere else closes the menu
 * (and does nothing more); so does any change of focus.
 */
/* A click on the dock's item k is told as WM_BAR_DOCK + k (wm_bar_clicked). */
#define WM_BAR_DOCK	   16u
/*
 * The dock (docs/DESIGN.md), when it has items: a glass panel over every window,
 * WM_DOCK_INSET pixels in from the surface's bottom edge (centred), or from its left or
 * right edge (centred in the height below the top bar), with each item's icon
 * (lib/icons.c) at the dock's icon size and a mark beside each open one (under it, or
 * between it and the edge at the left or right).
 */
#define WM_DOCK_BOTTOM	   0u
#define WM_DOCK_LEFT	   1u
#define WM_DOCK_RIGHT	   2u
#define WM_DOCK_ICON_MIN   32
#define WM_DOCK_ICON_MAX   64
#define WM_DOCK_ICON_STEP  8 /* the sizes offered: 32, 40, 48, 56, 64 */
/* Hidden until the pointer reaches it: the strip along the dock's edge that shows it. */
#define WM_DOCK_REVEAL	   2
#define WM_DOCK_MAX	   8u
#define WM_DOCK_ICON	   48 /* the icon size at first */
#define WM_DOCK_GAP	   12 /* between icons, and from the dock's ends */
#define WM_DOCK_TOP	   10 /* above the icons (on the far side from the edge) */
#define WM_DOCK_BELOW	   14 /* below them (on the edge's side): room for the marks */
#define WM_DOCK_MARK	   6  /* the mark's diameter */
#define WM_DOCK_INSET	   6
#define WM_DOCK_H	   (WM_DOCK_TOP + WM_DOCK_ICON + WM_DOCK_BELOW) /* at first */
/* The "Ask or search" field on the dock's left, before the icons, level with them (on a
 * dock at the bottom only: it does not fit across one at the left or right). */
#define WM_DOCK_FIELD_W	   176
#define WM_DOCK_FIELD_H	   32
#define WM_DOCK_FIELD_PAD  14 /* from its left end to the words */
#define WM_DOCK_FIELD_RING 2  /* the accent ring around it while open */
#define WM_DOCK_FIELD_HINT "Ask or search"
/* The most characters typed into it. */
#define WM_ASK_MAX	   32
/* Its results, while it is open: a panel above it, a row each (an icon and a name), the
 * first one marked as the one Enter opens. */
#define WM_ASK_ROWS	   6
#define WM_ASK_NAME_MAX	   24
#define WM_ASK_PANEL_W	   280
#define WM_ASK_ROW_H	   34
#define WM_ASK_ROW_ICON	   24
#define WM_ASK_PAD	   6 /* inside the panel, around the rows */
#define WM_ASK_GAP	   8 /* between the panel and the dock */
/* Rows the dock takes at the bottom of the surface, its inset above and below included. */
#define WM_DOCK_SPACE	   (WM_DOCK_H + 2 * WM_DOCK_INSET)
#define WM_MENU_ITEMS	   2u
#define WM_MENU_W	   160
#define WM_MENU_ITEM_H	   30
#define WM_MENU_PAD	   6
#define WM_BAR_SCALE	   2
/* The texts' cell top from the bar's top: their capitals' middle on the bar's middle row. */
#define WM_BAR_TEXT_Y                                                                              \
	((WM_BAR_H - 1) / 2 - (120 - STROKE_TOP) * STROKE_UNIT_PX * WM_BAR_SCALE / 1000)

struct wm_window {
	u32 id;			    /* 0: the slot is free */
	struct gfx_rect frame;	    /* the whole window on the surface */
	struct gfx_surface content; /* what the window shows below its title bar */
	char title[WM_TITLE_MAX + 1];
};

/*
 * A permission request (docs/DESIGN.md): "HELLO.BIN" over "wants to open windows", with
 * Deny and Allow once, on a panel in the middle of the surface above every window, the
 * bar and the dock. While it is open it takes every press: nothing under it can be
 * clicked or dragged, and only its buttons are told (WM_BAR_DENY, WM_BAR_ALLOW).
 */
#define WM_REQ_WHO_MAX	  12u /* an 8.3 file name */
#define WM_REQ_WHAT_MAX	  32u
#define WM_REQ_W	  420
#define WM_REQ_H	  136
#define WM_REQ_PAD	  20
#define WM_REQ_LINE	  30 /* from one line of text to the next */
#define WM_REQ_BUTTON_W	  124
#define WM_REQ_BUTTON_H	  34
#define WM_REQ_BUTTON_GAP 12

struct wm {
	struct gfx_surface *surface; /* drawn onto */
	u32 desktop;		     /* colour where no window is */
	struct theme theme;	     /* the look windows are drawn in */
	struct wm_window slots[WM_MAX_WINDOWS];
	u8 order[WM_MAX_WINDOWS]; /* slot numbers, bottom first */
	u32 count;		  /* windows open: order[0..count) */
	u32 next_id;
	/* The mouse (wm_pointer): buttons held at the last report, the window being dragged
	 * and where in its frame it was taken, and the window whose close button was
	 * pressed. */
	u32 buttons;
	u32 drag_id;
	s32 drag_dx, drag_dy;
	u32 close_id;
	/* Told of every rectangle of the surface that must be drawn again (NULL: nobody). */
	void (*damage)(void *ctx, struct gfx_rect r);
	void *damage_ctx;
	/* Told (with damage_ctx) of a rectangle of the surface the window manager has
	 * already drawn itself and that only needs showing. When set, moving the top window
	 * (as a drag does) moves its pixels on the surface and draws only what it uncovers
	 * and its corners, instead of reporting both places as damage. NULL: moves are
	 * reported as damage. */
	void (*shown)(void *ctx, struct gfx_rect r);
	u8 text_scratch[STROKE_PROP_SCRATCH(WM_TITLE_SCALE)]; /* for drawing titles */
	/* Working space for titles in an added font (theme.added); without it they are
	 * drawn in the theme's own font. */
	struct fonttext_work *font_work;
	/* The wallpaper, drawn where no window is instead of the desktop colour when it is
	 * set and the surface's size (NULL: the colour). */
	const struct gfx_surface *wallpaper;
	/* The wallpaper blurred (lib/glass.c): when it is set and the surface's size, window
	 * frames and title bars are glass showing it, tinted for the look (NULL: solid). */
	const struct gfx_surface *glass;
	/* The top bar: on or off, and the text on its right (wm_set_bar_text). */
	bool bar;
	char bar_text[WM_BAR_TEXT_MAX + 1];
	/* The part of the bar the left button was pressed on, and the part clicked (pressed
	 * and let go on), until wm_bar_clicked takes it: WM_BAR_*. */
	u32 bar_press, bar_click;
	bool menu_open; /* the app's menu */
	/* The dock: its items' icons (ICON_*), how many, and which are open (bit k). */
	u32 dock_icons[WM_DOCK_MAX];
	u32 dock_count;
	u32 dock_open;
	u32 dock_pos;	 /* WM_DOCK_BOTTOM, _LEFT or _RIGHT */
	s32 dock_icon;	 /* the icons' size */
	bool dock_hide;	 /* hidden until the pointer reaches its edge */
	bool dock_shown; /* hidden, but shown now (the pointer is at its edge or on it) */
	/* The ask field: open (taking the keyboard) or not, and what is typed into it. */
	bool ask_open;
	char ask_text[WM_ASK_MAX + 1];
	/* Its results: names, icons (ICON_*) and how many. */
	char ask_names[WM_ASK_ROWS][WM_ASK_NAME_MAX + 1];
	u32 ask_icons[WM_ASK_ROWS];
	u32 ask_count;
	/* The permission request, while one is open. */
	bool req_open;
	char req_who[WM_REQ_WHO_MAX + 1];
	char req_what[WM_REQ_WHAT_MAX + 1];
};

/* Start with no windows on surface, the desktop in colour desktop, windows in the
 * default look (THEME_DEFAULTS). */
void wm_init(struct wm *wm, struct gfx_surface *surface, u32 desktop);

/* Draw everything in look t from now on, the desktop in t's desktop colour: the whole
 * surface is reported as damage. */
void wm_set_theme(struct wm *wm, const struct theme *t);

/* The content area of a window with this frame: below the title bar, inside the border. */
struct gfx_rect wm_content_rect(struct gfx_rect frame);

/*
 * Open a window with frame (at least WM_MIN_W x WM_MIN_H, at most GFX_COORD_MAX on a
 * side) and title on top of the others. pixels holds its content: the size of
 * wm_content_rect(frame), row by row, owned by the caller and kept while the window is
 * open. Returns its id, or 0 if the frame is too small or too large or no slot is free.
 */
u32 wm_open(struct wm *wm, struct gfx_rect frame, const char *title, u32 *pixels);

/* The window with this id, or NULL. */
struct wm_window *wm_find(struct wm *wm, u32 id);

/* Close, bring to the top, or move (its top-left to x, y within the coordinate limit) a
 * window. False if there is no such window. */
bool wm_close(struct wm *wm, u32 id);
bool wm_raise(struct wm *wm, u32 id);
bool wm_move(struct wm *wm, u32 id, s32 x, s32 y);

/* The window has changed r of its content (in content coordinates): drawn again. */
void wm_content_changed(struct wm *wm, u32 id, struct gfx_rect r);

/* The topmost window whose frame (with its rounded corners) holds x, y; 0 if none. */
u32 wm_window_at(const struct wm *wm, s32 x, s32 y);

/* True if pixel x, y lies inside frame with its corners rounded by radius. */
bool wm_frame_holds(struct gfx_rect frame, s32 radius, s32 x, s32 y);

/* Visible at least this much of a window's title bar when it is dragged, so it can
 * always be taken again. */
#define WM_KEEP_VISIBLE 48

/*
 * The mouse is at x, y holding buttons (POINTER_* bits of include/pointer.h). Pressing
 * the left button on a window focuses it and brings it to the top; on its title bar it
 * starts dragging the window until the button is let go (the title bar stays on the
 * surface); on its close button it arms closing, done when the button is let go on the
 * same button. Returns the id of a window whose close button was clicked (the caller
 * decides whether it closes), else 0.
 */
u32 wm_pointer(struct wm *wm, s32 x, s32 y, u32 buttons);

/* The focused window (the top one), which gets the keyboard; 0 if none. */
u32 wm_focused(const struct wm *wm);

/* Show or hide the top bar (reported as damage). */
void wm_set_bar(struct wm *wm, bool on);

/* The text on the right of the top bar from now on (cut to WM_BAR_TEXT_MAX characters;
 * NULL: none). Reported as damage only when it changes; true if it changed. */
bool wm_set_bar_text(struct wm *wm, const char *text);

/* Where the top bar is on the surface: empty when it is off. */
struct gfx_rect wm_bar_rect(const struct wm *wm);

/* Where the light/dark switch and the badge are on the surface (empty when the bar is
 * off). */
struct gfx_rect wm_bar_switch(const struct wm *wm);
struct gfx_rect wm_bar_badge(const struct wm *wm);

/* Where the focused window's name is in the bar (empty with no window), and the app's
 * menu (empty when closed). */
struct gfx_rect wm_bar_app(const struct wm *wm);
struct gfx_rect wm_menu_rect(const struct wm *wm);

/* The part of the top bar last clicked (WM_BAR_SWITCH, WM_BAR_ABOUT or WM_BAR_CLOSE, the
 * latter two for the focused window), or WM_BAR_NONE; taking it clears it. The switch
 * shows the look in effect; the caller decides what a click does. */
u32 wm_bar_clicked(struct wm *wm);

/* The dock's items from now on (n icons, at most WM_DOCK_MAX; 0: no dock), none open,
 * and which of them are open (bit k for item k). Reported as damage. */
void wm_set_dock(struct wm *wm, const u32 *icons, u32 n);
void wm_set_dock_open(struct wm *wm, u32 open);

/* Where the dock and its item k's icon are on the surface (empty if there is none). */
struct gfx_rect wm_dock_rect(const struct wm *wm);
struct gfx_rect wm_dock_item(const struct wm *wm, u32 k);

/* The dock's place (WM_DOCK_BOTTOM, _LEFT or _RIGHT) and icon size (a WM_DOCK_ICON_STEP
 * from WM_DOCK_ICON_MIN to WM_DOCK_ICON_MAX) from now on, reported as damage (the old
 * place and the new); windows under the new place move beside it (right of it, left of
 * it, or above it) where they fit. False, changing nothing, if either is not offered. */
bool wm_set_dock_look(struct wm *wm, u32 pos, s32 icon);

/* Hide the dock until the pointer reaches its edge (on) or always show it (off). Hidden,
 * it shows while the pointer is within WM_DOCK_REVEAL pixels of that edge, or on it (or
 * between it and the edge) once shown, and while the ask field is open; wm_dock_rect is
 * empty while it is not shown, so it covers nothing and takes no clicks. Reported as
 * damage. */
void wm_set_dock_hide(struct wm *wm, bool on);

/* The dock's ask field (empty with no dock), and from now on whether it is open (an
 * accent ring and a caret after the text) and its text (at most WM_ASK_MAX characters;
 * empty or NULL: the hint when closed). Reported as damage when it changes. The caller
 * owns the keyboard; a click on the field is told as WM_BAR_ASK. */
struct gfx_rect wm_dock_field(const struct wm *wm);
void wm_set_ask(struct wm *wm, bool open, const char *text);

/* The ask field's results from now on: n names (at most WM_ASK_ROWS, each cut to
 * WM_ASK_NAME_MAX characters) with their icons; shown only while the field is open.
 * Reported as damage when they change. A click on result k is told as WM_BAR_RESULT + k;
 * the panel covers the windows under it. */
void wm_set_ask_results(struct wm *wm, const char *const *names, const u32 *icons, u32 n);
/* Where the results panel and its row k are (empty when not shown). */
struct gfx_rect wm_ask_results(const struct wm *wm);
struct gfx_rect wm_ask_row(const struct wm *wm, u32 k);

/* Open the permission request for who (cut to WM_REQ_WHO_MAX characters) asking what
 * (cut to WM_REQ_WHAT_MAX), or close it (who NULL). Reported as damage. */
void wm_set_request(struct wm *wm, const char *who, const char *what);
/* Where the request and its button (WM_BAR_DENY or WM_BAR_ALLOW) are; empty when it is
 * not open. */
struct gfx_rect wm_request_rect(const struct wm *wm);
struct gfx_rect wm_request_button(const struct wm *wm, u32 which);

/* The highest a window's top may be dragged: below the top bar when it is on, else 0. */
s32 wm_top(const struct wm *wm);

/* Draw everything inside area of the surface: the desktop, then the windows from the
 * bottom up, then the top bar. */
void wm_draw(struct wm *wm, struct gfx_rect area);

#endif /* !__ASSEMBLY__ */

#endif /* WYRM_WM_H */
