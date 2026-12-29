/*
 * Project: Wyrm OS
 * Date: 2026-12-18
 * Authors: kwan, oda, sokpheng001
 *
 * Window manager. Windows are drawn back to front (the painter's algorithm) into the
 * area that needs it, every drawing call clipped to that area and to the window's own
 * frame, so a window never paints outside itself and a higher window always ends up on
 * top. Rounded corners are tested per pixel against a circle, using pixel centres, so
 * all four corners are mirror images of each other.
 */

#include "wm.h"
#include "lib/glass.h"
#include "lib/icons.h"
#include "lib/stroke.h"
#include "pointer.h"

#define TEXT_SCALE   WM_TITLE_SCALE
#define BUTTON_LEFT  12 /* the first button's left edge, from the frame's */
#define BUTTON_STEP  20 /* from one button to the next */
#define TITLE_MARGIN 76 /* kept free of title text on each side (the buttons' side) */

static void tell(struct wm *wm, struct gfx_rect r)
{
	if (wm->damage && !gfx_rect_empty(r))
		wm->damage(wm->damage_ctx, r);
}

void wm_init(struct wm *wm, struct gfx_surface *surface, u32 desktop)
{
	wm->surface = surface;
	wm->desktop = desktop;
	theme_resolve(&THEME_DEFAULTS, 0, &wm->theme);
	wm->count = 0;
	wm->next_id = 1;
	wm->damage = NULL;
	wm->damage_ctx = NULL;
	wm->shown = NULL;
	wm->buttons = 0;
	wm->drag_id = 0;
	wm->close_id = 0;
	wm->wallpaper = NULL;
	wm->glass = NULL;
	wm->bar = false;
	wm->bar_text[0] = '\0';
	wm->bar_press = WM_BAR_NONE;
	wm->bar_click = WM_BAR_NONE;
	wm->menu_open = false;
	wm->req_open = false;
	wm->req_who[0] = '\0';
	wm->req_what[0] = '\0';
	wm->dock_count = 0;
	wm->dock_open = 0;
	wm->dock_pos = WM_DOCK_BOTTOM;
	wm->dock_icon = WM_DOCK_ICON;
	wm->dock_hide = false;
	wm->dock_shown = false;
	wm->ask_open = false;
	wm->ask_text[0] = '\0';
	wm->ask_count = 0;
	for (u32 i = 0; i < WM_MAX_WINDOWS; i++)
		wm->slots[i].id = 0;
}

void wm_set_theme(struct wm *wm, const struct theme *t)
{
	wm->theme = *t;
	wm->desktop = t->desktop;
	tell(wm, gfx_surface_rect(wm->surface));
}

struct gfx_rect wm_content_rect(struct gfx_rect frame)
{
	struct gfx_rect r = {frame.x + WM_BORDER, frame.y + WM_TITLE_H, frame.w - 2 * WM_BORDER,
			     frame.h - WM_TITLE_H - WM_BORDER};

	return r;
}

/* radius, but no more than half the frame's width or height (and not below 0). */
static s32 corner(struct gfx_rect frame, s32 radius)
{
	s32 r = radius;

	if (r > frame.w / 2)
		r = frame.w / 2;
	if (r > frame.h / 2)
		r = frame.h / 2;
	return r < 0 ? 0 : r;
}

bool wm_frame_holds(struct gfx_rect frame, s32 radius, s32 x, s32 y)
{
	if (gfx_rect_empty(frame) || x < frame.x || y < frame.y ||
	    (s64)x >= (s64)frame.x + frame.w || (s64)y >= (s64)frame.y + frame.h)
		return false;

	s32 r = corner(frame, radius);
	s64 left = (s64)frame.x + r, right = (s64)frame.x + frame.w - r;
	s64 top = (s64)frame.y + r, bottom = (s64)frame.y + frame.h - r;
	s64 cx = x < left ? left : x >= right ? right : x;
	s64 cy = y < top ? top : y >= bottom ? bottom : y;

	if (cx == x || cy == y)
		return true; /* not in a corner square */
	/* Pixel centre against the circle, in half pixels: (2x + 1 - 2cx)^2 + ... <= (2r)^2. */
	s64 dx = 2 * (s64)x + 1 - 2 * cx, dy = 2 * (s64)y + 1 - 2 * cy;

	return dx * dx + dy * dy <= 4 * (s64)r * r;
}

/* Pixels from the frame's left (and right) edge to its rounded outline, on row y. */
static s32 inset(struct gfx_rect frame, s32 radius, s32 y)
{
	s32 r = corner(frame, radius), i = 0;

	while (i < r && !wm_frame_holds(frame, radius, frame.x + i, y))
		i++;
	return i;
}

/* Fill frame with its corners rounded, inside clip. */
static void fill_round(struct gfx_surface *s, struct gfx_rect clip, struct gfx_rect frame,
		       s32 radius, u32 color)
{
	struct gfx_rect rows = gfx_rect_intersect(frame, clip);

	for (s32 y = rows.y; y < rows.y + rows.h; y++) {
		s32 in = inset(frame, radius, y);
		struct gfx_rect span = {frame.x + in, y, frame.w - 2 * in, 1};

		gfx_fill_rect(s, clip, span, color);
	}
}

/* Whether pixel (dx, dy) of a button's square is inside the round button. */
static bool in_button(s64 dx, s64 dy)
{
	s64 ex = 2 * dx + 1 - WM_BUTTON_D, ey = 2 * dy + 1 - WM_BUTTON_D;

	return dx >= 0 && dy >= 0 && dx < WM_BUTTON_D && dy < WM_BUTTON_D &&
	       ex * ex + ey * ey <= WM_BUTTON_D * WM_BUTTON_D;
}

/* Top-left of a window's close button. */
static s64 close_x(struct gfx_rect f)
{
	return (s64)f.x + BUTTON_LEFT;
}

static s64 button_y(struct gfx_rect f)
{
	return (s64)f.y + (WM_TITLE_H - WM_BUTTON_D) / 2;
}

/* A round button of diameter WM_BUTTON_D with its top-left at x, y. */
static void button(struct gfx_surface *s, struct gfx_rect clip, s32 x, s32 y, u32 color)
{
	for (s32 dy = 0; dy < WM_BUTTON_D; dy++)
		for (s32 dx = 0; dx < WM_BUTTON_D; dx++) {
			struct gfx_rect px = {x + dx, y + dy, 1, 1};

			if (in_button(dx, dy))
				gfx_fill_rect(s, clip, px, color);
		}
}

_Static_assert(THEME_GLASS_MAX == GLASS_CLEAR_MAX, "the glass setting is the clearness");

/* A picture usable under the whole surface: set, with pixels, and the surface's size. */
static bool fits(const struct wm *wm, const struct gfx_surface *p)
{
	return p && p->pixels && p->width == wm->surface->width && p->height == wm->surface->height;
}

static void draw_window(struct wm *wm, const struct wm_window *w, struct gfx_rect clip)
{
	struct gfx_surface *s = wm->surface;
	const struct theme *t = &wm->theme;
	s32 radius = t->r_window;
	struct gfx_rect f = w->frame;
	struct gfx_rect inner = {f.x + WM_BORDER, f.y + WM_BORDER, f.w - 2 * WM_BORDER,
				 f.h - 2 * WM_BORDER};

	/* Nothing of this window may land outside its own frame. */
	clip = gfx_rect_intersect(clip, f);
	if (gfx_rect_empty(clip))
		return;
	if (fits(wm, wm->glass)) {
		/* Glass: the blurred wallpaper under the window, tinted, with the bright edge
		 * as the frame line and the highlight along the top (docs/DESIGN.md). */
		struct glass_look gl;

		glass_look_for(t->dark, t->glass, &gl);
		glass_panel(s, clip, f, radius, wm->glass, &gl);
	} else {
		fill_round(s, clip, f, radius, t->line);
		fill_round(s, clip, inner, radius - WM_BORDER, t->surface);
	}
	struct gfx_rect line = {inner.x, f.y + WM_TITLE_H - 1, inner.w, 1};

	gfx_fill_rect(s, clip, line, t->line);

	/* The buttons on the left: close, minimise, maximise. */
	const u32 colors[3] = {t->close, t->minimise, t->maximise};
	s32 by = (s32)button_y(f);

	for (s32 i = 0; i < 3; i++)
		button(s, clip, (s32)close_x(f) + i * BUTTON_STEP, by, colors[i]);

	/* The title in the theme's font, centred, its capitals' middle on the bar's, cut to the
	 * characters that fit between the margins. */
	usize len = 0;

	while (w->title[len])
		len++;
	s32 room = f.w - 2 * TITLE_MARGIN;

	struct gfx_rect bar = {inner.x, inner.y, inner.w, WM_TITLE_H - 1 - WM_BORDER};

	if (t->added && wm->font_work) {
		/* An added font: the same cut and centring, in 1/256 pixel. */
		while (len && fonttext_width(t->added, w->title, len, WM_ADDED_SIZE) >
				  (s64)room * OUTLINE_SUB)
			len--;
		s64 tw = fonttext_width(t->added, w->title, len, WM_ADDED_SIZE);

		(void)fonttext_draw(
		    s, gfx_rect_intersect(clip, bar), t->added,
		    (s32)((s64)f.x * OUTLINE_SUB + ((s64)f.w * OUTLINE_SUB - tw) / 2),
		    f.y + WM_ADDED_BASE, WM_ADDED_SIZE, w->title, len, t->text, wm->font_work);
	} else {
		while (len && (s64)stroke_prop_width(t->font, w->title, len, TEXT_SCALE,
						     STROKE_REGULAR) > room)
			len--;
		s32 tw = (s32)stroke_prop_width(t->font, w->title, len, TEXT_SCALE, STROKE_REGULAR);

		(void)stroke_prop_text(s, gfx_rect_intersect(clip, bar), f.x + (f.w - tw) / 2,
				       f.y + WM_TITLE_TEXT_Y, t->font, w->title, len, TEXT_SCALE,
				       STROKE_REGULAR, t->text, wm->text_scratch);
	}

	/* The content, row by row inside the rounded outline (its bottom corners). */
	struct gfx_rect c = wm_content_rect(f);
	struct gfx_rect rows = gfx_rect_intersect(c, clip);

	for (s32 y = rows.y; y < rows.y + rows.h; y++) {
		s32 in = inset(inner, radius - WM_BORDER, y);
		struct gfx_rect span = {inner.x + in, y, inner.w - 2 * in, 1};
		struct gfx_rect src = {0, y - c.y, c.w, 1};

		gfx_blit(s, gfx_rect_intersect(clip, span), c.x, y, &w->content, src);
	}
}

struct gfx_rect wm_bar_rect(const struct wm *wm)
{
	s32 w = (s32)wm->surface->width - 2 * WM_BAR_INSET;

	if (!wm->bar || w < 2 * WM_BAR_H || (s32)wm->surface->height < WM_BAR_H + 2 * WM_BAR_INSET)
		return (struct gfx_rect){0, 0, 0, 0};
	return (struct gfx_rect){WM_BAR_INSET, WM_BAR_INSET, w, WM_BAR_H};
}

s32 wm_top(const struct wm *wm)
{
	struct gfx_rect b = wm_bar_rect(wm);

	return gfx_rect_empty(b) ? 0 : b.y + b.h + WM_BAR_INSET;
}

/* The top bar's corner radius: the theme's, at most half its height (a pill). */
static s32 bar_radius(const struct wm *wm)
{
	s32 r = wm->theme.r_bar;

	return r < 0 ? 0 : r > WM_BAR_H / 2 ? WM_BAR_H / 2 : r;
}

/* True if x, y lies in r. */
static bool in_rect(struct gfx_rect r, s32 x, s32 y)
{
	return (s64)x >= r.x && (s64)y >= r.y && (s64)x < (s64)r.x + r.w && (s64)y < (s64)r.y + r.h;
}

struct gfx_rect wm_bar_switch(const struct wm *wm)
{
	struct gfx_rect b = wm_bar_rect(wm);
	s32 room =
	    (s32)stroke_prop_width(wm->theme.font, WM_BAR_CLOCK_ROOM, sizeof(WM_BAR_CLOCK_ROOM) - 1,
				   WM_BAR_SCALE, STROKE_REGULAR);
	s32 x = b.x + b.w - WM_BAR_MARGIN - room - WM_BAR_GAP - WM_BAR_SWITCH_W;

	if (gfx_rect_empty(b) || x < b.x + b.w / 2)
		return (struct gfx_rect){0, 0, 0, 0};
	return (struct gfx_rect){x, b.y + (WM_BAR_H - WM_BAR_SWITCH_H) / 2, WM_BAR_SWITCH_W,
				 WM_BAR_SWITCH_H};
}

struct gfx_rect wm_bar_badge(const struct wm *wm)
{
	struct gfx_rect sw = wm_bar_switch(wm), b = wm_bar_rect(wm);
	s32 w = (s32)stroke_prop_width(wm->theme.font, WM_BAR_BADGE, sizeof(WM_BAR_BADGE) - 1,
				       WM_BAR_SCALE, STROKE_REGULAR) +
		2 * WM_BAR_BADGE_PAD;
	s32 x = sw.x - WM_BAR_GAP - w;

	if (gfx_rect_empty(sw) || x < b.x + b.w / 2)
		return (struct gfx_rect){0, 0, 0, 0};
	return (struct gfx_rect){x, b.y + (WM_BAR_H - WM_BAR_BADGE_H) / 2, w, WM_BAR_BADGE_H};
}

u32 wm_bar_clicked(struct wm *wm)
{
	u32 c = wm->bar_click;

	wm->bar_click = WM_BAR_NONE;
	return c;
}

/* The focused window's name as the bar shows it: how much of it fits between the mark
 * and the badge (or the switch, or the bar's middle), and where it starts. */
static usize app_name(const struct wm *wm, s32 *x)
{
	struct gfx_rect b = wm_bar_rect(wm), badge = wm_bar_badge(wm), sw = wm_bar_switch(wm);
	const struct wm_window *w = wm->count ? &wm->slots[wm->order[wm->count - 1]] : NULL;
	const struct stroke_family *f = wm->theme.font;
	s32 end = !gfx_rect_empty(badge) ? badge.x : !gfx_rect_empty(sw) ? sw.x : b.x + b.w / 2;
	usize len = 0;

	*x = b.x + WM_BAR_MARGIN +
	     (s32)stroke_prop_width(f, WM_BAR_MARK, sizeof(WM_BAR_MARK) - 1, WM_BAR_SCALE,
				    STROKE_BOLD) +
	     WM_BAR_GAP;
	if (gfx_rect_empty(b) || !w)
		return 0;
	while (w->title[len])
		len++;
	while (len && *x + (s32)stroke_prop_width(f, w->title, len, WM_BAR_SCALE, STROKE_REGULAR) >
			  end - WM_BAR_GAP)
		len--;
	return len;
}

struct gfx_rect wm_bar_app(const struct wm *wm)
{
	s32 x;
	usize len = app_name(wm, &x);
	const struct wm_window *w = wm->count ? &wm->slots[wm->order[wm->count - 1]] : NULL;

	if (!len)
		return (struct gfx_rect){0, 0, 0, 0};
	return (struct gfx_rect){
	    x, WM_BAR_INSET,
	    (s32)stroke_prop_width(wm->theme.font, w->title, len, WM_BAR_SCALE, STROKE_REGULAR),
	    WM_BAR_H};
}

struct gfx_rect wm_menu_rect(const struct wm *wm)
{
	struct gfx_rect app = wm_bar_app(wm);

	if (!wm->menu_open || gfx_rect_empty(app))
		return (struct gfx_rect){0, 0, 0, 0};
	return (struct gfx_rect){app.x - WM_MENU_PAD, WM_BAR_INSET + WM_BAR_H + WM_BAR_INSET,
				 WM_MENU_W, (s32)WM_MENU_ITEMS * WM_MENU_ITEM_H + 2 * WM_MENU_PAD};
}

/* The menu's item k (0: About, 1: Close). */
static struct gfx_rect menu_item(struct gfx_rect m, u32 k)
{
	return (struct gfx_rect){m.x, m.y + WM_MENU_PAD + (s32)k * WM_MENU_ITEM_H, m.w,
				 WM_MENU_ITEM_H};
}

static const char *const menu_words[WM_MENU_ITEMS] = {"About", "Close"};

/* Close the app's menu, if open (reported as damage). */
static void close_menu(struct wm *wm)
{
	if (!wm->menu_open)
		return;
	/* Closed first: whoever is told may draw at once, and must not draw it again. */
	struct gfx_rect m = wm_menu_rect(wm);

	wm->menu_open = false;
	tell(wm, m);
}

/* The focus may have changed: the bar shows the new window's name, and the menu (for the
 * old one) closes. */
static void focus_changed(struct wm *wm)
{
	close_menu(wm);
	tell(wm, wm_bar_rect(wm));
}

/* The dock's thickness (across the edge it is on) for its icon size. */
static s32 dock_thick(const struct wm *wm)
{
	return WM_DOCK_TOP + wm->dock_icon + WM_DOCK_BELOW;
}

/* Where the icons start along the dock: after the ask field at the bottom. */
static s32 dock_lead(const struct wm *wm)
{
	return wm->dock_pos == WM_DOCK_BOTTOM ? 2 * WM_DOCK_GAP + WM_DOCK_FIELD_W : WM_DOCK_GAP;
}

/* Where the dock is, shown or not. */
static struct gfx_rect dock_place(const struct wm *wm)
{
	s32 len = dock_lead(wm) + (s32)wm->dock_count * (wm->dock_icon + WM_DOCK_GAP);
	s32 thick = dock_thick(wm), top = wm_top(wm);
	s32 sw = (s32)wm->surface->width, sh = (s32)wm->surface->height;

	if (!wm->dock_count)
		return (struct gfx_rect){0, 0, 0, 0};
	if (wm->dock_pos == WM_DOCK_BOTTOM) {
		if (len > sw || sh < thick + 2 * WM_DOCK_INSET + top)
			return (struct gfx_rect){0, 0, 0, 0};
		return (struct gfx_rect){(sw - len) / 2, sh - WM_DOCK_INSET - thick, len, thick};
	}
	if (len > sh - top || sw < thick + 2 * WM_DOCK_INSET)
		return (struct gfx_rect){0, 0, 0, 0};
	return (struct gfx_rect){wm->dock_pos == WM_DOCK_LEFT ? WM_DOCK_INSET
							      : sw - WM_DOCK_INSET - thick,
				 top + (sh - top - len) / 2, thick, len};
}

struct gfx_rect wm_dock_rect(const struct wm *wm)
{
	if (wm->dock_hide && !wm->dock_shown && !wm->ask_open)
		return (struct gfx_rect){0, 0, 0, 0};
	return dock_place(wm);
}

/* The dock's place and the strip between it and its edge: once shown, a hidden dock
 * stays while the pointer is in here. */
static struct gfx_rect dock_zone(const struct wm *wm)
{
	struct gfx_rect d = dock_place(wm);
	s32 sw = (s32)wm->surface->width, sh = (s32)wm->surface->height;

	if (gfx_rect_empty(d))
		return d;
	if (wm->dock_pos == WM_DOCK_LEFT)
		return (struct gfx_rect){0, d.y, d.x + d.w, d.h};
	if (wm->dock_pos == WM_DOCK_RIGHT)
		return (struct gfx_rect){d.x, d.y, sw - d.x, d.h};
	return (struct gfx_rect){d.x, d.y, d.w, sh - d.y};
}

/* A hidden dock follows the pointer at x, y: shown at its edge, kept while on it. */
static void dock_follow(struct wm *wm, s32 x, s32 y)
{
	s32 sw = (s32)wm->surface->width, sh = (s32)wm->surface->height;
	bool edge = wm->dock_pos == WM_DOCK_LEFT    ? x < WM_DOCK_REVEAL
		    : wm->dock_pos == WM_DOCK_RIGHT ? x >= sw - WM_DOCK_REVEAL
						    : y >= sh - WM_DOCK_REVEAL;
	bool now = edge || (wm->dock_shown && in_rect(dock_zone(wm), x, y));

	if (!wm->dock_hide || now == wm->dock_shown)
		return;
	wm->dock_shown = now;
	tell(wm, dock_place(wm));
}

void wm_set_dock_hide(struct wm *wm, bool on)
{
	if (on == wm->dock_hide)
		return;
	wm->dock_hide = on;
	wm->dock_shown = false;
	tell(wm, dock_place(wm));
}

struct gfx_rect wm_dock_item(const struct wm *wm, u32 k)
{
	struct gfx_rect d = wm_dock_rect(wm);
	s32 along = dock_lead(wm) + (s32)k * (wm->dock_icon + WM_DOCK_GAP), icon = wm->dock_icon;

	if (gfx_rect_empty(d) || k >= wm->dock_count)
		return (struct gfx_rect){0, 0, 0, 0};
	if (wm->dock_pos == WM_DOCK_BOTTOM)
		return (struct gfx_rect){d.x + along, d.y + WM_DOCK_TOP, icon, icon};
	/* At the left or right: the room for the marks on the edge's side. */
	return (struct gfx_rect){d.x + (wm->dock_pos == WM_DOCK_LEFT ? WM_DOCK_BELOW : WM_DOCK_TOP),
				 d.y + along, icon, icon};
}

struct gfx_rect wm_dock_field(const struct wm *wm)
{
	struct gfx_rect d = wm_dock_rect(wm);

	if (gfx_rect_empty(d) || wm->dock_pos != WM_DOCK_BOTTOM)
		return (struct gfx_rect){0, 0, 0, 0};
	return (struct gfx_rect){d.x + WM_DOCK_GAP,
				 d.y + WM_DOCK_TOP + (wm->dock_icon - WM_DOCK_FIELD_H) / 2,
				 WM_DOCK_FIELD_W, WM_DOCK_FIELD_H};
}

bool wm_set_dock_look(struct wm *wm, u32 pos, s32 icon)
{
	if (pos > WM_DOCK_RIGHT || icon < WM_DOCK_ICON_MIN || icon > WM_DOCK_ICON_MAX ||
	    (icon - WM_DOCK_ICON_MIN) % WM_DOCK_ICON_STEP)
		return false;
	if (pos == wm->dock_pos && icon == wm->dock_icon)
		return true;

	struct gfx_rect was = wm_dock_rect(wm), results = wm_ask_results(wm);

	wm->dock_pos = pos;
	wm->dock_icon = icon;
	tell(wm, was);
	tell(wm, results);

	/* Windows under the new place move beside it, where they fit. */
	struct gfx_rect d = wm_dock_rect(wm);
	s32 sw = (s32)wm->surface->width;

	for (u32 i = 0; i < wm->count && !gfx_rect_empty(d); i++) {
		struct wm_window *w = &wm->slots[wm->order[i]];
		struct gfx_rect fr = w->frame;
		s32 nx = fr.x, ny = fr.y;

		if (gfx_rect_empty(gfx_rect_intersect(fr, d)))
			continue;
		if (pos == WM_DOCK_LEFT)
			nx = d.x + d.w + WM_DOCK_INSET;
		else if (pos == WM_DOCK_RIGHT)
			nx = d.x - WM_DOCK_INSET - fr.w;
		else
			ny = d.y - WM_DOCK_INSET - fr.h;
		if (nx >= 0 && nx + fr.w <= sw && ny >= wm_top(wm))
			wm_move(wm, w->id, nx, ny);
	}
	tell(wm, d);
	tell(wm, wm_ask_results(wm));
	return true;
}

struct gfx_rect wm_ask_results(const struct wm *wm)
{
	struct gfx_rect f = wm_dock_field(wm);
	s32 h = 2 * WM_ASK_PAD + (s32)wm->ask_count * WM_ASK_ROW_H;
	s32 y = wm_dock_rect(wm).y - WM_ASK_GAP - h;

	if (gfx_rect_empty(f) || !wm->ask_open || !wm->ask_count || y < wm_top(wm))
		return (struct gfx_rect){0, 0, 0, 0};
	return (struct gfx_rect){f.x, y, WM_ASK_PANEL_W, h};
}

struct gfx_rect wm_ask_row(const struct wm *wm, u32 k)
{
	struct gfx_rect p = wm_ask_results(wm);

	if (gfx_rect_empty(p) || k >= wm->ask_count)
		return (struct gfx_rect){0, 0, 0, 0};
	return (struct gfx_rect){p.x + WM_ASK_PAD, p.y + WM_ASK_PAD + (s32)k * WM_ASK_ROW_H,
				 p.w - 2 * WM_ASK_PAD, WM_ASK_ROW_H};
}

/* The results panel changed from was: both places are drawn again. */
static void results_changed(struct wm *wm, struct gfx_rect was)
{
	tell(wm, was);
	tell(wm, wm_ask_results(wm));
}

void wm_set_ask_results(struct wm *wm, const char *const *names, const u32 *icons, u32 n)
{
	struct gfx_rect was = wm_ask_results(wm);
	bool same = (n > WM_ASK_ROWS ? WM_ASK_ROWS : n) == wm->ask_count;

	if (n > WM_ASK_ROWS)
		n = WM_ASK_ROWS;
	for (u32 k = 0; k < n; k++) {
		usize i = 0;

		for (; names && names[k] && names[k][i] && i < WM_ASK_NAME_MAX; i++) {
			same &= wm->ask_names[k][i] == names[k][i];
			wm->ask_names[k][i] = names[k][i];
		}
		same &= wm->ask_names[k][i] == '\0' && wm->ask_icons[k] == icons[k];
		wm->ask_names[k][i] = '\0';
		wm->ask_icons[k] = icons[k];
	}
	wm->ask_count = n;
	if (!same)
		results_changed(wm, was);
}

void wm_set_ask(struct wm *wm, bool open, const char *text)
{
	char now[WM_ASK_MAX + 1];
	usize n = 0;
	bool same = open == wm->ask_open;
	/* A hidden dock shows while the field is open. */
	bool reveal = open != wm->ask_open && wm->dock_hide && !wm->dock_shown;
	struct gfx_rect was = wm_ask_results(wm);

	while (text && text[n] && n < WM_ASK_MAX) {
		now[n] = text[n];
		n++;
	}
	now[n] = '\0';
	for (usize i = 0; i <= n; i++) {
		same &= wm->ask_text[i] == now[i];
		wm->ask_text[i] = now[i];
	}
	wm->ask_open = open;
	if (reveal)
		tell(wm, dock_place(wm));
	if (!same)
		tell(wm, wm_dock_field(wm));
	if (open != (was.w > 0))
		results_changed(wm, was);
}

void wm_set_dock(struct wm *wm, const u32 *icons, u32 n)
{
	tell(wm, wm_dock_rect(wm));
	wm->dock_count = 0;
	for (u32 i = 0; i < n && i < WM_DOCK_MAX; i++)
		wm->dock_icons[wm->dock_count++] = icons[i];
	wm->dock_open = 0;
	tell(wm, wm_dock_rect(wm));
}

void wm_set_dock_open(struct wm *wm, u32 open)
{
	if (open == wm->dock_open)
		return;
	wm->dock_open = open;
	tell(wm, wm_dock_rect(wm));
}

/* The dock's corner radius: the theme's, at most half its height. */
static s32 dock_radius(const struct wm *wm)
{
	s32 r = wm->theme.r_dock;

	s32 half = dock_thick(wm) / 2;

	return r < 0 ? 0 : r > half ? half : r;
}

struct gfx_rect wm_request_rect(const struct wm *wm)
{
	s32 sw = (s32)wm->surface->width, sh = (s32)wm->surface->height;

	if (!wm->req_open)
		return (struct gfx_rect){0, 0, 0, 0};
	return (struct gfx_rect){(sw - WM_REQ_W) / 2, (sh - WM_REQ_H) / 2, WM_REQ_W, WM_REQ_H};
}

struct gfx_rect wm_request_button(const struct wm *wm, u32 which)
{
	struct gfx_rect p = wm_request_rect(wm);
	s32 x = p.x + p.w - WM_REQ_PAD - WM_REQ_BUTTON_W;

	if (gfx_rect_empty(p) || (which != WM_BAR_DENY && which != WM_BAR_ALLOW))
		return (struct gfx_rect){0, 0, 0, 0};
	if (which == WM_BAR_DENY)
		x -= WM_REQ_BUTTON_W + WM_REQ_BUTTON_GAP;
	return (struct gfx_rect){x, p.y + p.h - WM_REQ_PAD - WM_REQ_BUTTON_H, WM_REQ_BUTTON_W,
				 WM_REQ_BUTTON_H};
}

/* Copy at most max characters of from into to (max + 1 bytes); true if it changed. */
static bool copy_text(char *to, const char *from, usize max)
{
	bool changed = false;
	usize n = 0;

	for (; from && from[n] && n < max; n++) {
		changed |= to[n] != from[n];
		to[n] = from[n];
	}
	changed |= to[n] != '\0';
	to[n] = '\0';
	return changed;
}

void wm_set_request(struct wm *wm, const char *who, const char *what)
{
	bool changed = wm->req_open != (who != NULL);

	if (who) {
		changed |= copy_text(wm->req_who, who, WM_REQ_WHO_MAX);
		changed |= copy_text(wm->req_what, what, WM_REQ_WHAT_MAX);
	}
	if (!changed)
		return;
	tell(wm, wm_request_rect(wm)); /* closing: before it is gone */
	wm->req_open = who != NULL;
	tell(wm, wm_request_rect(wm));
}

/* The part of the top bar, of the open menu, or of the dock at x, y. */
static u32 bar_part(const struct wm *wm, s32 x, s32 y)
{
	if (wm->req_open) {
		/* The request takes every press. */
		if (in_rect(wm_request_button(wm, WM_BAR_DENY), x, y))
			return WM_BAR_DENY;
		return in_rect(wm_request_button(wm, WM_BAR_ALLOW), x, y) ? WM_BAR_ALLOW
									  : WM_BAR_NONE;
	}
	for (u32 k = 0; k < wm->dock_count; k++)
		if (in_rect(wm_dock_item(wm, k), x, y))
			return WM_BAR_DOCK + k;
	if (in_rect(wm_dock_field(wm), x, y))
		return WM_BAR_ASK;
	for (u32 k = 0; k < wm->ask_count; k++)
		if (in_rect(wm_ask_row(wm, k), x, y))
			return WM_BAR_RESULT + k;
	struct gfx_rect m = wm_menu_rect(wm);

	if (!gfx_rect_empty(m)) {
		for (u32 k = 0; k < WM_MENU_ITEMS; k++)
			if (in_rect(menu_item(m, k), x, y))
				return WM_BAR_ABOUT + k;
		if (in_rect(m, x, y))
			return WM_BAR_NONE;
	}
	if (!wm->bar || !in_rect(wm_bar_rect(wm), x, y))
		return WM_BAR_NONE;
	if (in_rect(wm_bar_switch(wm), x, y))
		return WM_BAR_SWITCH;
	return in_rect(wm_bar_app(wm), x, y) ? WM_BAR_APP : WM_BAR_NONE;
}

void wm_set_bar(struct wm *wm, bool on)
{
	struct gfx_rect was = wm_bar_rect(wm);

	wm->bar = on;
	tell(wm, gfx_rect_empty(was) ? wm_bar_rect(wm) : was);
}

bool wm_set_bar_text(struct wm *wm, const char *text)
{
	char now[WM_BAR_TEXT_MAX + 1];
	usize n = 0;

	while (text && text[n] && n < WM_BAR_TEXT_MAX) {
		now[n] = text[n];
		n++;
	}
	now[n] = '\0';
	for (usize i = 0; i <= n; i++)
		if (wm->bar_text[i] != now[i])
			goto changed;
	return false;
changed:
	for (usize i = 0; i <= n; i++)
		wm->bar_text[i] = now[i];
	tell(wm, wm_bar_rect(wm));
	return true;
}

/* The top bar over whatever lies under it: glass (or the solid look), the mark on the
 * left and the text on the right, both cut to the bar. */
static void draw_bar(struct wm *wm, struct gfx_rect clip)
{
	struct gfx_surface *s = wm->surface;
	const struct theme *t = &wm->theme;
	struct gfx_rect b = wm_bar_rect(wm);
	s32 radius = bar_radius(wm);

	clip = gfx_rect_intersect(clip, b);
	if (gfx_rect_empty(clip))
		return;
	if (fits(wm, wm->glass)) {
		struct glass_look gl;

		glass_look_for(t->dark, t->glass, &gl);
		glass_panel(s, clip, b, radius, wm->glass, &gl);
	} else {
		struct gfx_rect inner = {b.x + WM_BORDER, b.y + WM_BORDER, b.w - 2 * WM_BORDER,
					 b.h - 2 * WM_BORDER};

		fill_round(s, clip, b, radius, t->line);
		fill_round(s, clip, inner, radius - WM_BORDER, t->surface);
	}
	s32 ty = b.y + WM_BAR_TEXT_Y;
	usize mark = sizeof(WM_BAR_MARK) - 1, len = 0;

	/* The switch: the accent with the knob on the right when dark, the line colour with
	 * the knob on the left when light. */
	struct gfx_rect sw = wm_bar_switch(wm);

	if (!gfx_rect_empty(sw)) {
		s32 inset = (WM_BAR_SWITCH_H - WM_BAR_KNOB) / 2;
		struct gfx_rect knob = {t->dark ? sw.x + sw.w - inset - WM_BAR_KNOB : sw.x + inset,
					sw.y + inset, WM_BAR_KNOB, WM_BAR_KNOB};

		fill_round(s, clip, sw, WM_BAR_SWITCH_H / 2, t->dark ? t->accent : t->line);
		fill_round(s, clip, knob, WM_BAR_KNOB / 2, t->on_accent);
	}
	/* The badge: its words in white on the accent. */
	struct gfx_rect badge = wm_bar_badge(wm);

	if (!gfx_rect_empty(badge)) {
		fill_round(s, clip, badge, WM_BAR_BADGE_H / 2, t->accent);
		(void)stroke_prop_text(s, gfx_rect_intersect(clip, badge),
				       badge.x + WM_BAR_BADGE_PAD, ty, t->font, WM_BAR_BADGE,
				       sizeof(WM_BAR_BADGE) - 1, WM_BAR_SCALE, STROKE_REGULAR,
				       t->on_accent, wm->text_scratch);
	}

	(void)stroke_prop_text(s, clip, b.x + WM_BAR_MARGIN, ty, t->font, WM_BAR_MARK, mark,
			       WM_BAR_SCALE, STROKE_BOLD, t->text, wm->text_scratch);
	s32 ax;
	usize alen = app_name(wm, &ax);

	if (alen)
		(void)stroke_prop_text(s, clip, ax, ty, t->font,
				       wm->slots[wm->order[wm->count - 1]].title, alen,
				       WM_BAR_SCALE, STROKE_REGULAR, t->text, wm->text_scratch);
	while (wm->bar_text[len])
		len++;
	s32 tw = (s32)stroke_prop_width(t->font, wm->bar_text, len, WM_BAR_SCALE, STROKE_REGULAR);

	(void)stroke_prop_text(s, clip, b.x + b.w - WM_BAR_MARGIN - tw, ty, t->font, wm->bar_text,
			       len, WM_BAR_SCALE, STROKE_REGULAR, t->text, wm->text_scratch);
}

/* a and b mixed, a's share being part/256, channel by channel. */
static u32 mix(u32 a, u32 b, u32 part)
{
	u32 out = 0;

	for (u32 sh = 0; sh < 24; sh += 8)
		out |= ((((a >> sh) & 0xffu) * part + ((b >> sh) & 0xffu) * (256u - part)) / 256u)
		       << sh;
	return out;
}

/* The ask field, in the dock: a pill in the panel colour with a line around it (the
 * accent, thicker, while open); the hint, dimmed, when closed and empty, else the text
 * (its end in view) and, while open, a caret after it. */
static void draw_ask(struct wm *wm, struct gfx_rect clip)
{
	struct gfx_surface *s = wm->surface;
	const struct theme *t = &wm->theme;
	struct gfx_rect f = wm_dock_field(wm);
	s32 ring = wm->ask_open ? WM_DOCK_FIELD_RING : 1;
	struct gfx_rect inner = {f.x + ring, f.y + ring, f.w - 2 * ring, f.h - 2 * ring};

	clip = gfx_rect_intersect(clip, f);
	if (gfx_rect_empty(clip))
		return;
	fill_round(s, clip, f, f.h / 2, wm->ask_open ? t->accent : t->line);
	fill_round(s, clip, inner, inner.h / 2, t->surface);

	const char *words = wm->ask_text;
	usize len = 0;
	u32 colour = t->text;

	while (words[len])
		len++;
	if (!len && !wm->ask_open) {
		words = WM_DOCK_FIELD_HINT;
		len = sizeof(WM_DOCK_FIELD_HINT) - 1;
		colour = mix(t->text, t->surface, 150);
	}
	s32 left = f.x + WM_DOCK_FIELD_PAD, right = f.x + f.w - WM_DOCK_FIELD_PAD;
	s32 tw = (s32)stroke_prop_width(t->font, words, len, WM_BAR_SCALE, STROKE_REGULAR);
	s32 tx = left + tw > right ? right - tw : left;
	s32 ty = f.y + (WM_DOCK_FIELD_H - WM_BAR_H) / 2 + WM_BAR_TEXT_Y;
	struct gfx_rect words_clip = gfx_rect_intersect(
	    clip, (struct gfx_rect){left, f.y, right - left + WM_DOCK_FIELD_RING + 1, f.h});

	(void)stroke_prop_text(s, words_clip, tx, ty, t->font, words, len, WM_BAR_SCALE,
			       STROKE_REGULAR, colour, wm->text_scratch);
	if (wm->ask_open) {
		struct gfx_rect caret = {tx + tw + 1, f.y + 8, WM_DOCK_FIELD_RING, f.h - 16};

		gfx_fill_rect(s, words_clip, caret, t->accent);
	}
}

/* The dock, when it has items: glass (or solid), the field, the icons, a mark under each
 * open one. */
static void draw_dock(struct wm *wm, struct gfx_rect clip)
{
	struct gfx_surface *s = wm->surface;
	const struct theme *t = &wm->theme;
	struct gfx_rect d = wm_dock_rect(wm);
	s32 radius = dock_radius(wm);

	clip = gfx_rect_intersect(clip, d);
	if (gfx_rect_empty(clip))
		return;
	if (fits(wm, wm->glass)) {
		struct glass_look gl;

		glass_look_for(t->dark, t->glass, &gl);
		glass_panel(s, clip, d, radius, wm->glass, &gl);
	} else {
		struct gfx_rect inner = {d.x + WM_BORDER, d.y + WM_BORDER, d.w - 2 * WM_BORDER,
					 d.h - 2 * WM_BORDER};

		fill_round(s, clip, d, radius, t->line);
		fill_round(s, clip, inner, radius - WM_BORDER, t->surface);
	}
	for (u32 k = 0; k < wm->dock_count; k++) {
		struct gfx_rect it = wm_dock_item(wm, k);

		s32 icon = wm->dock_icon, mid = (icon - WM_DOCK_MARK) / 2;
		s32 side = (WM_DOCK_BELOW - WM_DOCK_MARK) / 2;

		(void)icon_draw(s, clip, it.x, it.y, icon, wm->dock_icons[k]);
		if (wm->dock_open & (1u << k)) {
			/* Between the icon and the edge the dock is on. */
			struct gfx_rect mark = {it.x + mid, it.y + icon + side, WM_DOCK_MARK,
						WM_DOCK_MARK};

			if (wm->dock_pos == WM_DOCK_LEFT)
				mark = (struct gfx_rect){it.x - WM_DOCK_BELOW + side, it.y + mid,
							 WM_DOCK_MARK, WM_DOCK_MARK};
			else if (wm->dock_pos == WM_DOCK_RIGHT)
				mark = (struct gfx_rect){it.x + icon + side, it.y + mid,
							 WM_DOCK_MARK, WM_DOCK_MARK};
			fill_round(s, clip, mark, WM_DOCK_MARK / 2, t->text);
		}
	}
	draw_ask(wm, clip);
}

/* The app's menu, when open: a glass (or solid) panel with its items' words. */
static void draw_menu(struct wm *wm, struct gfx_rect clip)
{
	struct gfx_surface *s = wm->surface;
	const struct theme *t = &wm->theme;
	struct gfx_rect m = wm_menu_rect(wm);

	clip = gfx_rect_intersect(clip, m);
	if (gfx_rect_empty(clip))
		return;
	if (fits(wm, wm->glass)) {
		struct glass_look gl;

		glass_look_for(t->dark, t->glass, &gl);
		glass_panel(s, clip, m, t->r_pane, wm->glass, &gl);
	} else {
		struct gfx_rect inner = {m.x + WM_BORDER, m.y + WM_BORDER, m.w - 2 * WM_BORDER,
					 m.h - 2 * WM_BORDER};

		fill_round(s, clip, m, t->r_pane, t->line);
		fill_round(s, clip, inner, t->r_pane - WM_BORDER, t->surface);
	}
	for (u32 k = 0; k < WM_MENU_ITEMS; k++) {
		struct gfx_rect it = menu_item(m, k);
		usize n = 0;

		while (menu_words[k][n])
			n++;
		(void)stroke_prop_text(s, gfx_rect_intersect(clip, it), it.x + 2 * WM_MENU_PAD,
				       it.y + (WM_MENU_ITEM_H - WM_BAR_H) / 2 + WM_BAR_TEXT_Y,
				       t->font, menu_words[k], n, WM_BAR_SCALE, STROKE_REGULAR,
				       t->text, wm->text_scratch);
	}
}

/* The ask field's results, while it is open: a glass (or solid) panel with a row each,
 * the first on the accent colour (Enter opens it). */
static void draw_results(struct wm *wm, struct gfx_rect clip)
{
	struct gfx_surface *s = wm->surface;
	const struct theme *t = &wm->theme;
	struct gfx_rect p = wm_ask_results(wm);

	clip = gfx_rect_intersect(clip, p);
	if (gfx_rect_empty(clip))
		return;
	if (fits(wm, wm->glass)) {
		struct glass_look gl;

		glass_look_for(t->dark, t->glass, &gl);
		glass_panel(s, clip, p, t->r_pane, wm->glass, &gl);
	} else {
		struct gfx_rect inner = {p.x + WM_BORDER, p.y + WM_BORDER, p.w - 2 * WM_BORDER,
					 p.h - 2 * WM_BORDER};

		fill_round(s, clip, p, t->r_pane, t->line);
		fill_round(s, clip, inner, t->r_pane - WM_BORDER, t->surface);
	}
	for (u32 k = 0; k < wm->ask_count; k++) {
		struct gfx_rect row = wm_ask_row(wm, k), cut = gfx_rect_intersect(clip, row);
		s32 ix = row.x + (WM_ASK_ROW_H - WM_ASK_ROW_ICON) / 2;
		usize n = 0;

		if (gfx_rect_empty(cut))
			continue;
		if (k == 0)
			fill_round(s, cut, row, t->r_control, t->accent);
		(void)icon_draw(s, cut, ix, row.y + (WM_ASK_ROW_H - WM_ASK_ROW_ICON) / 2,
				WM_ASK_ROW_ICON, wm->ask_icons[k]);
		while (wm->ask_names[k][n])
			n++;
		(void)stroke_prop_text(s, cut, ix + WM_ASK_ROW_ICON + WM_ASK_PAD + 4,
				       row.y + (WM_ASK_ROW_H - WM_BAR_H) / 2 + WM_BAR_TEXT_Y,
				       t->font, wm->ask_names[k], n, WM_BAR_SCALE, STROKE_REGULAR,
				       k == 0 ? t->on_accent : t->text, wm->text_scratch);
	}
}

/* One of the request's buttons: Allow once on the accent colour, Deny plain. */
static void draw_request_button(struct wm *wm, struct gfx_rect clip, u32 which, const char *word)
{
	struct gfx_surface *s = wm->surface;
	const struct theme *t = &wm->theme;
	struct gfx_rect b = wm_request_button(wm, which);
	usize n = 0;

	while (word[n])
		n++;
	u32 tw = stroke_prop_width(t->font, word, n, WM_BAR_SCALE, STROKE_REGULAR);

	if (which == WM_BAR_ALLOW) {
		fill_round(s, clip, b, t->r_control, t->accent);
	} else {
		struct gfx_rect in = {b.x + WM_BORDER, b.y + WM_BORDER, b.w - 2 * WM_BORDER,
				      b.h - 2 * WM_BORDER};

		fill_round(s, clip, b, t->r_control, t->line);
		fill_round(s, clip, in, t->r_control - WM_BORDER, t->surface);
	}
	(void)stroke_prop_text(s, gfx_rect_intersect(clip, b), b.x + (b.w - (s32)tw) / 2,
			       b.y + (WM_REQ_BUTTON_H - WM_BAR_H) / 2 + WM_BAR_TEXT_Y, t->font,
			       word, n, WM_BAR_SCALE, STROKE_REGULAR,
			       which == WM_BAR_ALLOW ? t->on_accent : t->text, wm->text_scratch);
}

/* The permission request, over everything else: who in bold, what it asks, the buttons. */
static void draw_request(struct wm *wm, struct gfx_rect clip)
{
	struct gfx_surface *s = wm->surface;
	const struct theme *t = &wm->theme;
	struct gfx_rect p = wm_request_rect(wm);
	usize nw = 0, nh = 0;

	clip = gfx_rect_intersect(clip, p);
	if (gfx_rect_empty(clip))
		return;
	if (fits(wm, wm->glass)) {
		struct glass_look gl;

		glass_look_for(t->dark, t->glass, &gl);
		glass_panel(s, clip, p, t->r_window, wm->glass, &gl);
	} else {
		struct gfx_rect inner = {p.x + WM_BORDER, p.y + WM_BORDER, p.w - 2 * WM_BORDER,
					 p.h - 2 * WM_BORDER};

		fill_round(s, clip, p, t->r_window, t->line);
		fill_round(s, clip, inner, t->r_window - WM_BORDER, t->surface);
	}
	while (wm->req_who[nw])
		nw++;
	while (wm->req_what[nh])
		nh++;
	(void)stroke_prop_text(s, clip, p.x + WM_REQ_PAD, p.y + WM_REQ_PAD + WM_BAR_TEXT_Y, t->font,
			       wm->req_who, nw, WM_BAR_SCALE, STROKE_BOLD, t->text,
			       wm->text_scratch);
	(void)stroke_prop_text(
	    s, clip, p.x + WM_REQ_PAD, p.y + WM_REQ_PAD + WM_REQ_LINE + WM_BAR_TEXT_Y, t->font,
	    wm->req_what, nh, WM_BAR_SCALE, STROKE_REGULAR, t->text, wm->text_scratch);
	draw_request_button(wm, clip, WM_BAR_DENY, "Deny");
	draw_request_button(wm, clip, WM_BAR_ALLOW, "Allow once");
}

void wm_draw(struct wm *wm, struct gfx_rect area)
{
	struct gfx_rect clip = gfx_rect_intersect(area, gfx_surface_rect(wm->surface));

	if (gfx_rect_empty(clip))
		return;
	const struct gfx_surface *wp = wm->wallpaper;

	if (fits(wm, wp))
		gfx_blit(wm->surface, clip, 0, 0, wp, gfx_surface_rect(wp));
	else
		gfx_fill_rect(wm->surface, clip, clip, wm->desktop);
	for (u32 i = 0; i < wm->count; i++)
		draw_window(wm, &wm->slots[wm->order[i]], clip);
	draw_bar(wm, clip);
	draw_dock(wm, clip);
	draw_menu(wm, clip);
	draw_results(wm, clip);
	draw_request(wm, clip);
}

struct wm_window *wm_find(struct wm *wm, u32 id)
{
	for (u32 i = 0; id && i < WM_MAX_WINDOWS; i++)
		if (wm->slots[i].id == id)
			return &wm->slots[i];
	return NULL;
}

/* Where slot is in the stacking order (it must be open). */
static u32 position(const struct wm *wm, u32 slot)
{
	u32 i = 0;

	while (i < wm->count && wm->order[i] != slot)
		i++;
	return i;
}

u32 wm_open(struct wm *wm, struct gfx_rect frame, const char *title, u32 *pixels)
{
	if (frame.w < WM_MIN_W || frame.h < WM_MIN_H || frame.w > GFX_COORD_MAX ||
	    frame.h > GFX_COORD_MAX || frame.x < -GFX_COORD_MAX || frame.x > GFX_COORD_MAX ||
	    frame.y < -GFX_COORD_MAX || frame.y > GFX_COORD_MAX || !pixels)
		return 0;

	u32 slot = 0;

	while (slot < WM_MAX_WINDOWS && wm->slots[slot].id)
		slot++;
	if (slot == WM_MAX_WINDOWS)
		return 0;

	struct wm_window *w = &wm->slots[slot];
	struct gfx_rect c = wm_content_rect(frame);
	usize n = 0;

	w->frame = frame;
	w->content = (struct gfx_surface){pixels, (u32)c.w, (u32)c.h, (u32)c.w};
	while (title && title[n] && n < WM_TITLE_MAX) {
		char ch = title[n];

		w->title[n++] = ch >= 0x20 && ch < 0x7f ? ch : '?'; /* printable only */
	}
	w->title[n] = '\0';
	w->id = wm->next_id++;
	if (wm->next_id == 0)
		wm->next_id = 1; /* 0 means "no window" */
	close_menu(wm);
	wm->order[wm->count++] = (u8)slot;
	tell(wm, frame);
	focus_changed(wm);
	return w->id;
}

bool wm_close(struct wm *wm, u32 id)
{
	struct wm_window *w = wm_find(wm, id);

	if (!w)
		return false;
	u32 slot = (u32)(w - wm->slots);

	for (u32 i = position(wm, slot); i + 1 < wm->count; i++)
		wm->order[i] = wm->order[i + 1];
	close_menu(wm); /* where it is depends on the window, so before it goes */
	wm->count--;
	w->id = 0;
	tell(wm, w->frame);
	focus_changed(wm);
	return true;
}

bool wm_raise(struct wm *wm, u32 id)
{
	struct wm_window *w = wm_find(wm, id);

	if (!w)
		return false;
	u32 slot = (u32)(w - wm->slots), i = position(wm, slot);

	if (i + 1 == wm->count)
		return true; /* already on top */
	for (; i + 1 < wm->count; i++)
		wm->order[i] = wm->order[i + 1];
	wm->order[wm->count - 1] = (u8)slot;
	tell(wm, w->frame);
	focus_changed(wm);
	return true;
}

/* The parts of a outside b (at most four rectangles) into out; returns how many. */
static u32 subtract(struct gfx_rect a, struct gfx_rect b, struct gfx_rect *out)
{
	struct gfx_rect i = gfx_rect_intersect(a, b);
	u32 n = 0;

	if (gfx_rect_empty(a))
		return 0;
	if (gfx_rect_empty(i)) {
		out[0] = a;
		return 1;
	}
	s32 a_right = a.x + a.w, a_bottom = a.y + a.h, i_right = i.x + i.w, i_bottom = i.y + i.h;

	if (i.y > a.y)
		out[n++] = (struct gfx_rect){a.x, a.y, a.w, i.y - a.y};
	if (i_bottom < a_bottom)
		out[n++] = (struct gfx_rect){a.x, i_bottom, a.w, a_bottom - i_bottom};
	if (i.x > a.x)
		out[n++] = (struct gfx_rect){a.x, i.y, i.x - a.x, i.h};
	if (i_right < a_right)
		out[n++] = (struct gfx_rect){i_right, i.y, a_right - i_right, i.h};
	return n;
}

/* r, cut to the surface, is drawn: tell whoever shows it. */
static void show(struct wm *wm, struct gfx_rect r)
{
	r = gfx_rect_intersect(r, gfx_surface_rect(wm->surface));
	if (!gfx_rect_empty(r))
		wm->shown(wm->damage_ctx, r);
}

/*
 * The top window moved from old to now. Nothing covers it, and inside its rounded
 * outline it is opaque, so its pixels on the surface are still right after moving them
 * along: only what it uncovered, what it brought from beyond the surface's edges, and
 * its four corners (which show what lies below) are drawn. On a small computer with no
 * graphics card this keeps dragging smooth.
 */
static void move_top(struct wm *wm, struct gfx_rect old, struct gfx_rect now)
{
	struct gfx_rect all = gfx_surface_rect(wm->surface);
	s32 dx = now.x - old.x, dy = now.y - old.y; /* both within 2 * GFX_COORD_MAX */
	struct gfx_rect from = gfx_rect_intersect(old, all);
	struct gfx_rect kept = {0, 0, 0, 0};

	if (!gfx_rect_empty(from)) {
		struct gfx_rect landed = {from.x + dx, from.y + dy, from.w, from.h};

		kept = gfx_rect_intersect(landed, gfx_rect_intersect(now, all));
	}
	if (!gfx_rect_empty(kept))
		gfx_move(wm->surface, all,
			 (struct gfx_rect){kept.x - dx, kept.y - dy, kept.w, kept.h}, dx, dy);

	struct gfx_rect parts[8];
	u32 n = subtract(old, kept, parts);

	n += subtract(now, kept, parts + n);
	for (u32 i = 0; i < n; i++)
		wm_draw(wm, parts[i]);

	s32 r = corner(now, wm->theme.r_window);
	s32 right = now.x + now.w - r, bottom = now.y + now.h - r;
	const struct gfx_rect corners[4] = {{now.x, now.y, r, r},
					    {right, now.y, r, r},
					    {now.x, bottom, r, r},
					    {right, bottom, r, r}};

	for (u32 i = 0; i < 4; i++)
		wm_draw(wm, gfx_rect_intersect(corners[i], kept));
	if (fits(wm, wm->glass)) {
		/* Glass shows what lies under its new place: the frame and title bar are drawn
		 * again; only the content's pixels could move along. */
		const struct gfx_rect chrome[4] = {
		    {now.x, now.y, now.w, WM_TITLE_H},
		    {now.x, now.y, WM_BORDER, now.h},
		    {now.x + now.w - WM_BORDER, now.y, WM_BORDER, now.h},
		    {now.x, now.y + now.h - WM_BORDER, now.w, WM_BORDER}};

		for (u32 i = 0; i < 4; i++)
			wm_draw(wm, gfx_rect_intersect(chrome[i], kept));
	}
	/* The top bar and the menu lie over every window: what was moved under them is drawn
	 * again, and so is where their own pixels (moved along with the window's) landed. */
	const struct gfx_rect over[5] = {wm_bar_rect(wm), wm_menu_rect(wm), wm_dock_rect(wm),
					 wm_ask_results(wm), wm_request_rect(wm)};

	for (u32 i = 0; i < 5; i++) {
		struct gfx_rect o = over[i], moved = {o.x + dx, o.y + dy, o.w, o.h};

		if (gfx_rect_empty(o))
			continue;
		wm_draw(wm, gfx_rect_intersect(o, kept));
		wm_draw(wm, gfx_rect_intersect(moved, kept));
	}
	show(wm, old);
	show(wm, now);
}

bool wm_move(struct wm *wm, u32 id, s32 x, s32 y)
{
	struct wm_window *w = wm_find(wm, id);

	if (!w)
		return false;
	x = x < -GFX_COORD_MAX ? -GFX_COORD_MAX : x > GFX_COORD_MAX ? GFX_COORD_MAX : x;
	y = y < -GFX_COORD_MAX ? -GFX_COORD_MAX : y > GFX_COORD_MAX ? GFX_COORD_MAX : y;
	/* The new place first: whoever is told may draw at once, and the old place must
	 * then show what is under the window, not the window again. */
	struct gfx_rect old = w->frame;

	w->frame.x = x;
	w->frame.y = y;
	if (wm->shown && w == &wm->slots[wm->order[wm->count - 1]]) {
		if (x != old.x || y != old.y)
			move_top(wm, old, w->frame);
		return true;
	}
	tell(wm, old);
	tell(wm, w->frame);
	return true;
}

void wm_content_changed(struct wm *wm, u32 id, struct gfx_rect r)
{
	struct wm_window *w = wm_find(wm, id);

	if (!w)
		return;
	struct gfx_rect c = wm_content_rect(w->frame);
	struct gfx_rect local = {0, 0, c.w, c.h};

	r = gfx_rect_intersect(r, local);
	if (gfx_rect_empty(r))
		return;
	r.x += c.x;
	r.y += c.y;
	tell(wm, r);
}

u32 wm_window_at(const struct wm *wm, s32 x, s32 y)
{
	/* The top bar and the open menu cover the windows under them. */
	if (wm->bar && wm_frame_holds(wm_bar_rect(wm), bar_radius(wm), x, y))
		return 0;
	if (in_rect(wm_menu_rect(wm), x, y))
		return 0;
	if (wm->dock_count && wm_frame_holds(wm_dock_rect(wm), dock_radius(wm), x, y))
		return 0;
	if (in_rect(wm_ask_results(wm), x, y))
		return 0;
	for (u32 i = wm->count; i-- > 0;) {
		const struct wm_window *w = &wm->slots[wm->order[i]];

		if (wm_frame_holds(w->frame, wm->theme.r_window, x, y))
			return w->id;
	}
	return 0;
}

u32 wm_focused(const struct wm *wm)
{
	return wm->count ? wm->slots[wm->order[wm->count - 1]].id : 0;
}

/* v kept within lo..hi. */
static s32 keep(s64 v, s64 lo, s64 hi)
{
	return (s32)(v < lo ? lo : v > hi ? hi : v);
}

u32 wm_pointer(struct wm *wm, s32 x, s32 y, u32 buttons)
{
	bool was = wm->buttons & POINTER_LEFT, now = buttons & POINTER_LEFT;
	u32 clicked = 0;

	wm->buttons = buttons;
	dock_follow(wm, x, y);
	if (now && !was) {
		/* Pressed: the window under the pointer comes to the top. */
		u32 id = wm_window_at(wm, x, y);
		struct wm_window *w = wm_find(wm, id);

		/* On the top bar or the menu: which part, for the click when the button is let
		 * go. With the menu open, a press anywhere but on its items only closes it. */
		wm->bar_press = bar_part(wm, x, y);
		if (wm->req_open)
			return 0; /* nothing under the request is pressed */
		if (wm->menu_open) {
			if (wm->bar_press < WM_BAR_ABOUT) {
				wm->bar_press = WM_BAR_NONE;
				close_menu(wm);
			}
			return 0;
		}
		if (!w)
			return 0;
		wm_raise(wm, id);
		struct gfx_rect f = w->frame;

		if (in_button((s64)x - close_x(f), (s64)y - button_y(f))) {
			wm->close_id = id;
		} else if ((s64)y < (s64)f.y + WM_TITLE_H) {
			wm->drag_id = id;
			wm->drag_dx = (s32)((s64)x - f.x);
			wm->drag_dy = (s32)((s64)y - f.y);
		}
		return 0;
	}
	if (now) {
		/* Held: a dragged window follows, its title bar kept on the surface. */
		struct wm_window *w = wm_find(wm, wm->drag_id);

		if (w) {
			s64 sw = wm->surface->width, sh = wm->surface->height;
			s32 nx = keep((s64)x - wm->drag_dx, WM_KEEP_VISIBLE - (s64)w->frame.w,
				      sw - WM_KEEP_VISIBLE);
			s32 ny = keep((s64)y - wm->drag_dy, wm_top(wm), sh - WM_TITLE_H);

			if (nx != w->frame.x || ny != w->frame.y)
				wm_move(wm, wm->drag_id, nx, ny);
		}
		return 0;
	}
	if (was) {
		/* Let go: a close button pressed and let go on is a click. */
		struct wm_window *w = wm_find(wm, wm->close_id);

		if (w && in_button((s64)x - close_x(w->frame), (s64)y - button_y(w->frame)))
			clicked = w->id;
	}
	if (was && wm->bar_press != WM_BAR_NONE && bar_part(wm, x, y) == wm->bar_press) {
		if (wm->bar_press == WM_BAR_APP) {
			wm->menu_open = true;
			tell(wm, wm_menu_rect(wm));
		} else {
			close_menu(wm);
			wm->bar_click = wm->bar_press;
		}
	}
	wm->bar_press = WM_BAR_NONE;
	wm->drag_id = 0;
	wm->close_id = 0;
	return clicked;
}
