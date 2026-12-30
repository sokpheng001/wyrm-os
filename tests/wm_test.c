/*
 * Project: Wyrm OS
 * Date: 2026-12-18
 * Authors: kwan, oda, sokpheng001
 *
 * Host tests for the window manager (kernel/wm.c), run by tests/wm_test.sh. The surface
 * has guard pixels around it; after every change the whole surface is compared with a
 * model: the desktop where no window is, exactly the topmost window's content inside its
 * content area, and only window chrome (never the desktop or any content) elsewhere.
 */

#include "pointer.h"
#include "wm.h"
#include "lib/icons.h"
#include "lib/glass.h"

int puts(const char *s);
int printf(const char *fmt, ...);
/* For reading the font file (the C library's, FILE as an opaque pointer). */
void *fopen(const char *path, const char *mode);
unsigned long fread(void *buf, unsigned long size, unsigned long n, void *f);
int fclose(void *f);

#define GUARD 0xdeadbeefu
#define DESK  0x123456u
#define SW    260
#define SH    180
#define PAD   8

static int failures;

static void check(bool ok, const char *what)
{
	if (!ok) {
		puts(what);
		failures++;
	}
}

static u32 buf[(SH + 2 * PAD) * (SW + 2 * PAD)];
static struct gfx_surface surf = {buf + PAD * (SW + 2 * PAD) + PAD, SW, SH, SW + 2 * PAD};

static void reset_surface(void)
{
	for (usize i = 0; i < sizeof(buf) / sizeof(buf[0]); i++)
		buf[i] = GUARD;
}

static bool guards_intact(void)
{
	for (s32 y = 0; y < SH + 2 * PAD; y++)
		for (s32 x = 0; x < SW + 2 * PAD; x++) {
			bool in = y >= PAD && y < PAD + SH && x >= PAD && x < PAD + SW;

			if (!in && buf[y * (SW + 2 * PAD) + x] != GUARD)
				return false;
		}
	return true;
}

/* Content of window k: a different value per pixel, in its own range. */
#define CONTENT(k) (0x1000000u + (u32)(k) * 0x100000u) /* above every 24-bit colour */
static u32 content[3][200 * 160];

static void fill_content(int k, struct gfx_rect frame)
{
	struct gfx_rect c = wm_content_rect(frame);

	for (s32 i = 0; i < c.w * c.h; i++)
		content[k][i] = CONTENT(k) + (u32)i;
}

static bool is_content(u32 p)
{
	return p >= CONTENT(0) && p < CONTENT(3);
}

/* The whole surface against the model. */
static bool matches_model(struct wm *wm)
{
	for (s32 y = 0; y < SH; y++)
		for (s32 x = 0; x < SW; x++) {
			u32 p = surf.pixels[y * (s32)surf.stride + x];
			u32 id = wm_window_at(wm, x, y);

			if (!id) {
				if (p != wm->desktop)
					return printf("model: %d,%d should be desktop\n", x, y),
					       false;
				continue;
			}
			const struct wm_window *w = wm_find(wm, id);
			struct gfx_rect c = wm_content_rect(w->frame);
			struct gfx_rect inner = {w->frame.x + 1, w->frame.y + 1, w->frame.w - 2,
						 w->frame.h - 2};
			bool in_content =
			    x >= c.x && y >= c.y && x < c.x + c.w && y < c.y + c.h &&
			    wm_frame_holds(inner, wm->theme.r_window - WM_BORDER, x, y);

			if (in_content) {
				u32 want =
				    w->content
					.pixels[(y - c.y) * (s32)w->content.stride + (x - c.x)];

				if (p != want)
					return printf("model: %d,%d not the content\n", x, y),
					       false;
			} else if (p == wm->desktop || is_content(p)) {
				return printf("model: %d,%d not chrome (%06x)\n", x, y, p), false;
			}
		}
	return guards_intact();
}

/*
 * Window id's title bar, from past the buttons to the rounded corner, is the bar colour
 * with the title in the theme's font: centred, cut to fit TITLE_MARGIN from either side (as in
 * kernel/wm.c), at WM_TITLE_TEXT_Y. Only for a window nothing covers.
 */
#define TITLE_MARGIN 76

static bool title_ok(struct wm *wm, u32 id, usize want_len)
{
	static u32 ref[SW * WM_TITLE_H];
	static u8 scratch[STROKE_PROP_SCRATCH(WM_TITLE_SCALE)];
	const struct wm_window *w = wm_find(wm, id);
	struct gfx_rect f = w->frame;
	usize len = 0;

	while (w->title[len])
		len++;
	s32 room = f.w - 2 * TITLE_MARGIN;

	const struct theme *t = &wm->theme;
	struct gfx_surface r = {ref, (u32)f.w, WM_TITLE_H, (u32)f.w};

	for (s32 i = 0; i < f.w * WM_TITLE_H; i++)
		ref[i] = t->surface;
	if (t->added && wm->font_work) {
		/* An added font: its own widths, the same margins and centring. */
		while (len &&
		       fonttext_width(t->added, w->title, len, WM_ADDED_SIZE) > (s64)room * 256)
			len--;
		if (len != want_len)
			return printf("title: %zu characters shown, expected %zu\n", len, want_len),
			       false;
		s64 tw = fonttext_width(t->added, w->title, len, WM_ADDED_SIZE);

		fonttext_draw(&r, (struct gfx_rect){0, 0, f.w, WM_TITLE_H - 1}, t->added,
			      (s32)(((s64)f.w * 256 - tw) / 2), WM_ADDED_BASE, WM_ADDED_SIZE,
			      w->title, len, t->text, wm->font_work);
	} else {
		while (len && (s64)stroke_prop_width(t->font, w->title, len, WM_TITLE_SCALE,
						     STROKE_REGULAR) > room)
			len--;
		if (len != want_len)
			return printf("title: %zu characters shown, expected %zu\n", len, want_len),
			       false;
		s32 tw =
		    (s32)stroke_prop_width(t->font, w->title, len, WM_TITLE_SCALE, STROKE_REGULAR);

		stroke_prop_text(&r, (struct gfx_rect){0, 0, f.w, WM_TITLE_H - 1}, (f.w - tw) / 2,
				 WM_TITLE_TEXT_Y, t->font, w->title, len, WM_TITLE_SCALE,
				 STROKE_REGULAR, t->text, scratch);
	}
	for (s32 y = f.y + WM_BORDER; y < f.y + WM_TITLE_H - 1; y++)
		for (s32 x = f.x + 66; x < f.x + f.w - t->r_window; x++)
			if (surf.pixels[y * (s32)surf.stride + x] !=
			    ref[(y - f.y) * f.w + (x - f.x)])
				return printf("title: %d,%d wrong (%06x, want %06x)\n", x, y,
					      surf.pixels[y * (s32)surf.stride + x],
					      ref[(y - f.y) * f.w + (x - f.x)]),
				       false;
	return true;
}

static void test_holds(void)
{
	struct gfx_rect f = {10, 20, 60, 50};
	bool mirror = true;

	check(!wm_frame_holds(f, 22, 10, 20) && !wm_frame_holds(f, 22, 69, 69),
	      "holds: a corner pixel inside");
	check(wm_frame_holds(f, 22, 40, 45) && wm_frame_holds(f, 22, 10, 45) &&
		  wm_frame_holds(f, 22, 40, 20),
	      "holds: the middle or an edge's middle outside");
	check(!wm_frame_holds(f, 22, 9, 45) && !wm_frame_holds(f, 22, 70, 45) &&
		  !wm_frame_holds(f, 22, 40, 70),
	      "holds: a pixel past the frame inside");
	for (s32 y = 0; y < 50; y++)
		for (s32 x = 0; x < 60; x++) {
			bool a = wm_frame_holds(f, 22, 10 + x, 20 + y);

			mirror = mirror && a == wm_frame_holds(f, 22, 69 - x, 20 + y) &&
				 a == wm_frame_holds(f, 22, 10 + x, 69 - y);
		}
	check(mirror, "holds: the corners are not mirror images");
	struct gfx_rect small = {0, 0, 6, 4};

	check(wm_frame_holds(small, 22, 3, 2) && !wm_frame_holds(small, 22, 0, 0),
	      "holds: the radius not limited by a small frame");
	check(wm_frame_holds(f, 0, 10, 20), "holds: radius 0 rounded a corner");
	struct gfx_rect empty = {0, 0, 0, 5},
			far = {0x7ffffff0, 0, 0x7fffffff, 100} /* reaches past the s32 range */;

	check(!wm_frame_holds(empty, 3, 0, 0), "holds: an empty frame holds a pixel");
	check(wm_frame_holds(far, 22, 0x7ffffff0 + 10, 50) &&
		  !wm_frame_holds(far, 22, 0x7ffffff0, 0),
	      "holds: wrong near the coordinate limit");
}

static struct gfx_rect damage_all;
static int damage_calls;

/* Each change is drawn at once, inside the call, as the kernel's console does: a
 * change reported before the window manager's state is updated shows up as a wrong
 * picture. The union of the rectangles is kept for the checks. */
static void on_damage(void *ctx, struct gfx_rect r)
{
	wm_draw(ctx, r);
	damage_calls++;
	if (gfx_rect_empty(damage_all)) {
		damage_all = r;
		return;
	}
	s64 x0 = r.x < damage_all.x ? r.x : damage_all.x,
	    y0 = r.y < damage_all.y ? r.y : damage_all.y;
	s64 x1 = (s64)r.x + r.w > (s64)damage_all.x + damage_all.w
		     ? (s64)r.x + r.w
		     : (s64)damage_all.x + damage_all.w;
	s64 y1 = (s64)r.y + r.h > (s64)damage_all.y + damage_all.h
		     ? (s64)r.y + r.h
		     : (s64)damage_all.y + damage_all.h;

	damage_all = (struct gfx_rect){(s32)x0, (s32)y0, (s32)(x1 - x0), (s32)(y1 - y0)};
}

static void forget_damage(void)
{
	damage_all = (struct gfx_rect){0, 0, 0, 0};
	damage_calls = 0;
}

static bool covers(struct gfx_rect outer, struct gfx_rect r)
{
	return r.x >= outer.x && r.y >= outer.y && r.x + r.w <= outer.x + outer.w &&
	       r.y + r.h <= outer.y + outer.h;
}

/* The changes were drawn as they were reported; start counting afresh. */
static void redraw_damage(struct wm *wm)
{
	(void)wm;
	forget_damage();
}

static void test_windows(void)
{
	struct wm wm;
	struct gfx_rect fa = {20, 15, 150, 110}, fb = {58, 60, 200, 105};
	struct gfx_rect whole = {0, 0, SW, SH};

	reset_surface();
	wm_init(&wm, &surf, DESK);
	wm.damage = on_damage;
	wm.damage_ctx = &wm;
	wm_draw(&wm, whole);
	check(matches_model(&wm), "windows: the empty desktop is wrong");

	/* Refused frames. */
	struct gfx_rect tiny = {0, 0, WM_MIN_W - 1, 100}, low = {0, 0, 200, WM_MIN_H - 1};
	struct gfx_rect huge = {0, 0, GFX_COORD_MAX + 1, 100}, out = {0x7fffff00, 0, 200, 100};

	check(!wm_open(&wm, tiny, "x", content[0]) && !wm_open(&wm, low, "x", content[0]) &&
		  !wm_open(&wm, huge, "x", content[0]) && !wm_open(&wm, out, "x", content[0]) &&
		  !wm_open(&wm, fa, "x", NULL),
	      "open: a bad window accepted");
	check(damage_calls == 0, "open: a refused window caused drawing");

	fill_content(0, fa);
	fill_content(1, fb);
	u32 a = wm_open(&wm, fa, "Files", content[0]);
	u32 b = wm_open(&wm, fb, "Terminal\x1b[2J", content[1]);

	check(a && b && a != b, "open: no ids");
	check(covers(damage_all, fa) && covers(damage_all, fb), "open: frames not redrawn");
	check(!__builtin_strcmp(wm_find(&wm, b)->title, "Terminal?[2J"),
	      "open: a control character kept in the title");
	redraw_damage(&wm);
	check(matches_model(&wm), "windows: two windows drawn wrong");
	/* The top window's chrome: its title text in the bar, the three buttons. */
	int ink = 0;

	for (s32 y = fb.y; y < fb.y + WM_TITLE_H; y++)
		for (s32 x = fb.x; x < fb.x + fb.w; x++)
			ink += surf.pixels[y * (s32)surf.stride + x] == wm.theme.text;
	s32 by = fb.y + WM_TITLE_H / 2;

	check(ink > 20, "windows: no title text");
	check(title_ok(&wm, b, 5), "windows: title drawn wrong"); /* "Termi": 48 pixels */
	check(surf.pixels[by * (s32)surf.stride + fb.x + 18] == wm.theme.close &&
		  surf.pixels[by * (s32)surf.stride + fb.x + 38] == wm.theme.minimise &&
		  surf.pixels[by * (s32)surf.stride + fb.x + 58] == wm.theme.maximise,
	      "windows: the buttons missing");
	check(wm_window_at(&wm, 100, 70) == b && wm_window_at(&wm, 30, 50) == a,
	      "windows: the wrong window at a point");
	/* The corner pixel of b, outside its rounding, shows a below it. */
	check(wm_window_at(&wm, 58, 60) == a, "windows: a rounded corner hides the window below");

	/* Raise a: it now covers b. */
	check(wm_raise(&wm, a) && covers(damage_all, fa), "raise: not redrawn");
	redraw_damage(&wm);
	check(matches_model(&wm) && wm_window_at(&wm, 100, 70) == a, "raise: a not on top");
	check(wm_raise(&wm, a) && damage_calls == 0, "raise: the top window redrawn again");

	/* Content changes: only that part, cut to the content area. */
	struct gfx_rect ca = wm_content_rect(fa);

	content[0][5 * ca.w + 7] = CONTENT(2) + 1;
	struct gfx_rect ch = {7, 5, 1000, 1}, want = {ca.x + 7, ca.y + 5, ca.w - 7, 1};

	wm_content_changed(&wm, a, ch);
	check(damage_calls == 1 && damage_all.x == want.x && damage_all.y == want.y &&
		  damage_all.w == want.w && damage_all.h == 1,
	      "content: the change not cut to the content area");
	redraw_damage(&wm);
	check(matches_model(&wm), "content: the change not shown");

	/* Move a partly off every edge: old and new places redrawn. */
	static const s32 moves[][2] = {{-40, -10}, {200, 120}, {-149, 50}, {30, 179}, {60, 30}};

	for (unsigned i = 0; i < sizeof(moves) / sizeof(moves[0]); i++) {
		struct gfx_rect old = wm_find(&wm, a)->frame;

		check(wm_move(&wm, a, moves[i][0], moves[i][1]), "move: refused");
		check(covers(damage_all, old) && covers(damage_all, wm_find(&wm, a)->frame),
		      "move: old or new place not redrawn");
		redraw_damage(&wm);
		if (!matches_model(&wm)) {
			printf("move: wrong after moving to %d,%d\n", moves[i][0], moves[i][1]);
			failures++;
		}
	}

	/* Close b: the desktop and a come back. */
	check(wm_close(&wm, b) && !wm_find(&wm, b), "close: still open");
	redraw_damage(&wm);
	check(matches_model(&wm), "close: wrong afterwards");
	check(!wm_close(&wm, b) && !wm_raise(&wm, b) && !wm_move(&wm, b, 0, 0) && !wm_close(&wm, 0),
	      "close: a closed window still answers");

	/* A long title is cut; a narrow window draws no title text past its margins. */
	static const char long_title[] = "A title much longer than any window could ever show";

	struct gfx_rect fc = {5, 5, WM_MIN_W, 60};

	fill_content(2, fc); /* before it opens: it is drawn at once */
	u32 c = wm_open(&wm, fc, long_title, content[2]);

	check(c && wm_find(&wm, c)->title[WM_TITLE_MAX] == '\0' &&
		  wm_find(&wm, c)->title[WM_TITLE_MAX - 1] == long_title[WM_TITLE_MAX - 1],
	      "open: a long title not cut");
	redraw_damage(&wm);
	check(matches_model(&wm), "open: a narrow window drawn wrong");
	check(title_ok(&wm, c, 0), "open: a narrow window's title not cut to nothing");

	/* At most WM_MAX_WINDOWS. */
	u32 opened = 0;

	while (wm_open(&wm, (struct gfx_rect){0, 0, WM_MIN_W, WM_MIN_H}, "", content[2]))
		opened++;
	check(wm.count == WM_MAX_WINDOWS && opened == WM_MAX_WINDOWS - 2,
	      "open: more windows than slots");
	wm_draw(&wm, whole);
	check(matches_model(&wm), "windows: wrong with every slot used");
}

#define L POINTER_LEFT

static void test_pointer(void)
{
	struct wm wm;
	struct gfx_rect whole = {0, 0, SW, SH};
	struct gfx_rect fa = {20, 15, 150, 110}, fb = {58, 60, 200, 105};

	reset_surface();
	wm_init(&wm, &surf, DESK);
	wm.damage = on_damage;
	wm.damage_ctx = &wm;
	check(wm_focused(&wm) == 0 && wm_pointer(&wm, 10, 10, L) == 0 &&
		  wm_pointer(&wm, 10, 10, 0) == 0,
	      "pointer: something happened without windows");
	fill_content(0, fa);
	fill_content(1, fb);
	u32 a = wm_open(&wm, fa, "A", content[0]);
	u32 b = wm_open(&wm, fb, "B", content[1]);

	check(wm_focused(&wm) == b, "focus: not the newest window");
	wm_draw(&wm, whole);
	forget_damage();

	/* A press in a's content (not covered by b) focuses and raises a, no drag. */
	wm_pointer(&wm, 30, 80, 0);
	wm_pointer(&wm, 30, 80, L);
	check(wm_focused(&wm) == a && covers(damage_all, fa), "click: a not raised");
	wm_pointer(&wm, 60, 100, L);
	check(wm_find(&wm, a)->frame.x == 20 && wm_find(&wm, a)->frame.y == 15,
	      "click: the content dragged the window");
	wm_pointer(&wm, 60, 100, 0);
	redraw_damage(&wm);
	check(matches_model(&wm), "click: drawn wrong");

	/* Drag b by its title bar: it comes to the top and follows by the same amount. */
	wm_pointer(&wm, 200, 70, L);
	check(wm_focused(&wm) == b, "drag: b not raised");
	wm_pointer(&wm, 190, 80, L);
	wm_pointer(&wm, 170, 90, L);
	check(wm_find(&wm, b)->frame.x == 28 && wm_find(&wm, b)->frame.y == 80,
	      "drag: b not moved by the pointer's movement");
	wm_pointer(&wm, 170, 90, 0);
	wm_pointer(&wm, 100, 120, 0);
	check(wm_find(&wm, b)->frame.x == 28 && wm_find(&wm, b)->frame.y == 80,
	      "drag: b still moving after the button was let go");
	redraw_damage(&wm);
	check(matches_model(&wm), "drag: drawn wrong");

	/* Dragged far away: its title bar stays on the surface. */
	struct gfx_rect t;

	wm_pointer(&wm, 150, 85, L);
	wm_pointer(&wm, -5000, -5000, L);
	t = wm_find(&wm, b)->frame;
	check(t.y == 0 && t.x + t.w == WM_KEEP_VISIBLE, "drag: lost past the top left");
	wm_pointer(&wm, 30000, 30000, L);
	t = wm_find(&wm, b)->frame;
	check(t.y == SH - WM_TITLE_H && t.x == SW - WM_KEEP_VISIBLE,
	      "drag: lost past the bottom right");
	wm_pointer(&wm, 30000, 30000, 0);
	redraw_damage(&wm);
	check(matches_model(&wm), "drag: drawn wrong at the edges");
	check(wm_move(&wm, b, 58, 60), "drag: move back refused");

	/* The close button: a click on it is reported; let go elsewhere, nothing. */
	s32 cx = 58 + 12 + WM_BUTTON_D / 2, cy = 60 + WM_TITLE_H / 2;

	wm_pointer(&wm, cx, cy, L);
	check(wm_pointer(&wm, cx + 1, cy, 0) == b, "close: a click not reported");
	check(wm_find(&wm, b) != NULL, "close: closed without the caller deciding");
	wm_pointer(&wm, cx, cy, L);
	wm_pointer(&wm, cx + 40, cy + 40, L);
	check(wm_pointer(&wm, cx + 40, cy + 40, 0) == 0, "close: let go elsewhere still clicked");
	check(wm_find(&wm, b)->frame.x == 58, "close: pressing the button dragged the window");
	/* Pressed elsewhere, let go on the button: no click. */
	wm_pointer(&wm, cx + 60, cy, L);
	wm_pointer(&wm, 58 + 60, 60 + 20, L);
	wm_pointer(&wm, cx, cy, L);
	check(wm_pointer(&wm, cx, cy, 0) == 0, "close: a drag ending on the button clicked");
	wm_move(&wm, b, 58, 60);

	/* Other buttons, and a press on the desktop dragged over a window, do nothing. */
	u32 top = wm_focused(&wm);

	wm_pointer(&wm, 30, 30, POINTER_RIGHT);
	wm_pointer(&wm, 90, 40, POINTER_RIGHT);
	check(wm_find(&wm, a)->frame.x == 20 && wm_focused(&wm) == top,
	      "pointer: the right button acted");
	wm_pointer(&wm, 30, 30, 0);
	wm_pointer(&wm, 5, 170, L);
	wm_pointer(&wm, 30, 20, L);
	check(wm_find(&wm, a)->frame.x == 20 && wm_focused(&wm) == top,
	      "pointer: a press on the desktop acted on a window");
	wm_pointer(&wm, 30, 20, 0);

	/* A window closed while dragged: the drag ends quietly. */
	wm_pointer(&wm, 100, 20, L);
	check(wm_focused(&wm) == a, "drag: a not taken");
	wm_close(&wm, a);
	wm_pointer(&wm, 120, 40, L);
	wm_pointer(&wm, 120, 40, 0);
	redraw_damage(&wm);
	check(matches_model(&wm), "drag: wrong after closing the dragged window");
}

static struct gfx_rect shown_all;

/* What the window manager drew itself; kept as one rectangle covering all of it. */
static void on_shown(void *ctx, struct gfx_rect r)
{
	(void)ctx;
	if (gfx_rect_empty(shown_all)) {
		shown_all = r;
		return;
	}
	s64 x0 = r.x < shown_all.x ? r.x : shown_all.x, y0 = r.y < shown_all.y ? r.y : shown_all.y;
	s64 x1 = (s64)r.x + r.w > (s64)shown_all.x + shown_all.w ? (s64)r.x + r.w
								 : (s64)shown_all.x + shown_all.w;
	s64 y1 = (s64)r.y + r.h > (s64)shown_all.y + shown_all.h ? (s64)r.y + r.h
								 : (s64)shown_all.y + shown_all.h;

	shown_all = (struct gfx_rect){(s32)x0, (s32)y0, (s32)(x1 - x0), (s32)(y1 - y0)};
}

static u32 fast[SH][SW];

/* The surface as it is now equals the surface drawn afresh from nothing. */
static bool same_as_full_redraw(struct wm *wm)
{
	struct gfx_rect whole = {0, 0, SW, SH};

	for (s32 y = 0; y < SH; y++)
		for (s32 x = 0; x < SW; x++)
			fast[y][x] = surf.pixels[y * (s32)surf.stride + x];
	wm_draw(wm, whole);
	for (s32 y = 0; y < SH; y++)
		for (s32 x = 0; x < SW; x++)
			if (fast[y][x] != surf.pixels[y * (s32)surf.stride + x])
				return printf(
					   "fast move: %d,%d is %06x, a full redraw gives %06x\n",
					   x, y, fast[y][x], surf.pixels[y * (s32)surf.stride + x]),
				       false;
	return true;
}

static u32 rnd_seed = 99;

static s32 rnd(s32 lo, s32 hi)
{
	rnd_seed = rnd_seed * 1103515245u + 12345u;
	return lo + (s32)((rnd_seed >> 8) % (u32)(hi - lo + 1));
}

/* A dragged (top) window moves its pixels and draws only what it uncovers: the picture
 * must equal a full redraw after every move, the moves must not be reported as damage,
 * and both places must be shown. */
static void test_fast_move(void)
{
	struct wm wm;
	struct gfx_rect whole = {0, 0, SW, SH};
	struct gfx_rect frames[3] = {{20, 15, 150, 110}, {58, 60, 200, 105}, {5, 90, 140, 80}};
	u32 ids[3];

	reset_surface();
	wm_init(&wm, &surf, DESK);
	wm.damage = on_damage;
	wm.damage_ctx = &wm;
	wm.shown = on_shown;
	for (int k = 0; k < 3; k++) {
		fill_content(k, frames[k]);
		ids[k] = wm_open(&wm, frames[k], k == 1 ? "Second" : "A window", content[k]);
	}
	wm_draw(&wm, whole);

	/* Moved by one pixel, a mark inside the top window travels with it: its pixels
	 * were moved, not drawn again. */
	struct wm_window *top = wm_find(&wm, ids[2]);
	struct gfx_rect c = wm_content_rect(top->frame);
	u32 *mark = &surf.pixels[(c.y + 20) * (s32)surf.stride + c.x + 30];

	*mark = 0xabcdef;
	forget_damage();
	wm_move(&wm, ids[2], top->frame.x + 1, top->frame.y);
	check(mark[1] == 0xabcdef, "fast move: the window was drawn again, not moved");
	check(damage_calls == 0, "fast move: reported as damage");
	wm_draw(&wm, whole);

	bool ok = true;

	for (int n = 0; n < 400 && ok; n++) {
		int k = rnd(0, 2);

		if (n % 7 == 0) {
			wm_raise(&wm, ids[k]); /* a different window on top now and then */
			forget_damage();
		}
		struct wm_window *w = wm_find(&wm, wm_focused(&wm));
		struct gfx_rect old = w->frame;
		s32 nx = old.x + rnd(-40, 40), ny = old.y + rnd(-40, 40);

		if (n % 50 == 0) {
			nx = rnd(-300, SW + 100); /* jumps, partly or wholly off the surface */
			ny = rnd(-200, SH + 60);
		}
		shown_all = (struct gfx_rect){0, 0, 0, 0};
		forget_damage();
		wm_move(&wm, w->id, nx, ny);
		struct gfx_rect on_old = gfx_rect_intersect(old, whole);
		struct gfx_rect on_new = gfx_rect_intersect(w->frame, whole);

		ok = damage_calls == 0 && (gfx_rect_empty(on_old) || covers(shown_all, on_old)) &&
		     (gfx_rect_empty(on_new) || covers(shown_all, on_new));
		if (!ok)
			printf("fast move: case %d not shown fully or reported as damage\n", n);
		ok = ok && same_as_full_redraw(&wm) && matches_model(&wm);
	}
	check(ok, "fast move: the picture differs from a full redraw");

	/* A window below the top one still moves the old way, reported as damage. */
	forget_damage();
	wm_move(&wm, wm.slots[wm.order[0]].id, 10, 10);
	check(damage_calls == 2, "fast move: a covered window did not report damage");
	check(same_as_full_redraw(&wm) && matches_model(&wm), "fast move: covered window wrong");
}

/* A title that fits is drawn whole, centred; one character more than fits is cut. */
static void test_titles(void)
{
	static struct wm wm;
	struct gfx_rect f = {0, 0, 200, 60};

	wm_init(&wm, &surf, DESK);
	fill_content(0, f);
	u32 a = wm_open(&wm, f, "Files", content[0]);

	wm_draw(&wm, (struct gfx_rect){0, 0, SW, SH});
	check(a && title_ok(&wm, a, 5), "titles: a short title not drawn whole");
	wm_close(&wm, a);
	a = wm_open(&wm, f, "Terminal", content[0]);
	wm_draw(&wm, (struct gfx_rect){0, 0, SW, SH});
	check(a && title_ok(&wm, a, 5), "titles: a long title not cut");
}

/* Appearance settings worked out (lib/theme.c), against docs/DESIGN.md. */
static void test_theme_values(void)
{
	static const s32 radii[THEME_CORNERS][5] = {
	    {6, 4, 4, 6, 8}, {12, 8, 6, 10, 16}, {22, 14, 9, 14, 26}, {32, 20, 14, 19, 34}};
	const struct stroke_family *fonts[THEME_FONTS] = {&stroke_wyrm_sans, &stroke_wyrm_rounded,
							  &stroke_wyrm_serif, &stroke_wyrm_simple};
	struct theme t, d;

	/* The defaults are the look windows had before there were settings. */
	theme_resolve(&THEME_DEFAULTS, 0, &d);
	check(!d.dark && d.desktop == 0x5b7fa6u && d.surface == 0xf4f4f7u && d.text == 0x1c1c24u &&
		  d.line == 0xc4c4ceu && d.r_window == WM_RADIUS && d.font == &stroke_wyrm_sans,
	      "theme: defaults changed");
	for (u32 m = 0; m < THEME_MODES; m++)
		for (u32 a = 0; a < THEME_ACCENTS; a++)
			for (u32 c = 0; c < THEME_CORNERS; c++)
				for (u32 f = 0; f < THEME_FONTS; f++) {
					struct theme_settings s = {
					    (u8)m, (u8)a, (u8)c, (u8)f, THEME_GLASS_DEFAULT, 1};

					theme_resolve(&s, 12 * 60, &t);
					check(
					    theme_settings_valid(&s) &&
						t.dark == (m == THEME_DARK) &&
						t.r_window == radii[c][0] &&
						t.r_pane == radii[c][1] &&
						t.r_control == radii[c][2] &&
						t.r_bar == radii[c][3] && t.r_dock == radii[c][4] &&
						t.r_window <= THEME_RADIUS_MAX &&
						t.r_dock <= THEME_RADIUS_MAX && t.font == fonts[f],
					    "theme: a choice worked out wrong");
					/* Text stands out from its background in either mode. */
					check((t.text & 0xff) > (t.surface & 0xff) ? t.dark
										   : !t.dark,
					      "theme: text not lighter in dark mode, darker in "
					      "light");
				}
	/* Different accents differ, and so do the two modes' colours. */
	struct theme_settings s = THEME_DEFAULTS;
	struct theme other;

	s.accent = THEME_PINK;
	theme_resolve(&s, 0, &t);
	check(t.accent != d.accent, "theme: accents the same");
	s.mode = THEME_DARK;
	theme_resolve(&s, 0, &other);
	check(other.dark && other.surface != t.surface && other.desktop != t.desktop &&
		  other.text != t.text && other.accent != t.accent,
	      "theme: dark mode looks like light");

	/* By time of day: light from 07:00 up to 19:00, minutes read modulo a day. */
	static const struct {
		u32 minute;
		bool dark;
	} times[] = {{0, true},		  {7 * 60 - 1, true},	     {7 * 60, false},
		     {12 * 60, false},	  {19 * 60 - 1, false},	     {19 * 60, true},
		     {24 * 60 - 1, true}, {24 * 60 + 8 * 60, false}, {0xffffffffu, true}};

	s.mode = THEME_BY_TIME;
	for (usize i = 0; i < sizeof(times) / sizeof(times[0]); i++) {
		theme_resolve(&s, times[i].minute, &t);
		check(t.dark == times[i].dark, "theme: time of day gives the wrong mode");
	}

	/* Bad choices fall back to the defaults one by one; no settings at all, to all. */
	struct theme_settings bad[6] = {
	    {THEME_MODES, THEME_GREEN, THEME_SOFT, THEME_SERIF, 30, 1},
	    {THEME_DARK, THEME_ACCENTS, THEME_SOFT, THEME_SERIF, 30, 1},
	    {THEME_DARK, THEME_GREEN, THEME_CORNERS, THEME_SERIF, 30, 1},
	    {THEME_DARK, THEME_GREEN, THEME_SOFT, 0xff, 30, 1},
	    {THEME_DARK, THEME_GREEN, THEME_SOFT, THEME_SERIF, THEME_GLASS_MAX + 1, 1},
	    {THEME_DARK, THEME_GREEN, THEME_SOFT, THEME_SERIF, 30, 2}, /* motion: on or off */
	};

	for (int i = 0; i < 6; i++) {
		check(!theme_settings_valid(&bad[i]), "theme: a bad choice accepted");
		theme_resolve(&bad[i], 0, &t);
		check(t.dark == (i != 0) && t.r_window == (i == 2 ? 22 : 12) &&
			  t.font == (i == 3 ? &stroke_wyrm_sans : &stroke_wyrm_serif) &&
			  t.glass == (i == 4 ? THEME_GLASS_DEFAULT : 30),
		      "theme: a bad choice not replaced by its default alone");
	}
	struct theme_settings edge = {THEME_DARK, THEME_GREEN, THEME_SOFT, THEME_SERIF, 0, 0};
	check(theme_settings_valid(&edge), "theme: glass 0 and motion off refused");
	edge.glass = THEME_GLASS_MAX;
	check(theme_settings_valid(&edge), "theme: glass 100 refused");
	check(!theme_settings_valid(NULL), "theme: no settings accepted");
	theme_resolve(NULL, 0, &t);
	check(t.dark == d.dark && t.desktop == d.desktop && t.surface == d.surface &&
		  t.text == d.text && t.line == d.line && t.accent == d.accent &&
		  t.on_accent == d.on_accent && t.r_window == d.r_window && t.r_dock == d.r_dock &&
		  t.font == d.font,
	      "theme: no settings not the defaults");

	/* Names. */
	check(!__builtin_strcmp(theme_mode_name(THEME_BY_TIME), "time") &&
		  !__builtin_strcmp(theme_accent_name(THEME_VIOLET), "violet") &&
		  !__builtin_strcmp(theme_corners_name(THEME_EXTRA_ROUND), "extra") &&
		  !__builtin_strcmp(theme_font_name(THEME_SIMPLE), "simple") &&
		  !theme_mode_name(THEME_MODES) && !theme_accent_name(THEME_ACCENTS) &&
		  !theme_corners_name(THEME_CORNERS) && !theme_font_name(THEME_FONTS),
	      "theme: names wrong");
}

/* Windows drawn in every corner style, font and mode: a new look redraws the whole
 * surface, which then matches the model (corners, colours) and the title reference. */
static void test_theme_windows(void)
{
	static struct wm wm;
	struct gfx_rect fa = {20, 15, 150, 110}, fb = {58, 60, 200, 105};

	reset_surface();
	wm_init(&wm, &surf, DESK);
	wm.damage = on_damage;
	wm.damage_ctx = &wm;
	fill_content(0, fa);
	fill_content(1, fb);
	u32 a = wm_open(&wm, fa, "Notes", content[0]);
	u32 b = wm_open(&wm, fb, "Help", content[1]);

	for (u32 m = THEME_LIGHT; m <= THEME_DARK; m++)
		for (u32 c = 0; c < THEME_CORNERS; c++)
			for (u32 f = 0; f < THEME_FONTS; f++) {
				struct theme_settings s = {(u8)m, THEME_ORANGE,	       (u8)c,
							   (u8)f, THEME_GLASS_DEFAULT, 1};
				struct theme t;

				theme_resolve(&s, 0, &t);
				forget_damage();
				wm_set_theme(&wm, &t);
				check(covers(damage_all, (struct gfx_rect){0, 0, SW, SH}),
				      "theme: a new look not drawn everywhere");
				check(wm.desktop == t.desktop &&
					  surf.pixels[2 * (s32)surf.stride + 2] == t.desktop,
				      "theme: the desktop not in the look's colour");
				check(matches_model(&wm), "theme: windows drawn wrong in a look");
				check(title_ok(&wm, b, 4), "theme: title drawn wrong in a look");
				/* The top window's corner follows the style: inside the frame's
				 * square, just outside the rounding, the window below shows. */
				s32 r = t.r_window, k = r / 4;

				check(wm_window_at(&wm, fb.x + k, fb.y + k) == (k > 0 ? a : b),
				      "theme: the corner not the style's");
			}
}

/* A wallpaper the surface's size shows where no window is, windows look the same over
 * it, partial redraws stay inside their area, and one of another size is not used. */
static void test_wallpaper(void)
{
	static struct wm wm;
	static u32 wall[SW * SH], plain[SW * SH], small[10 * 10];
	struct gfx_rect fa = {20, 15, 150, 110}, fb = {58, 60, 200, 105};

	for (u32 i = 0; i < SW * SH; i++)
		wall[i] = (i * 2654435761u) >> 8;
	for (u32 i = 0; i < 100; i++)
		small[i] = 0x654321u; /* not DESK */
	reset_surface();
	wm_init(&wm, &surf, DESK);
	fill_content(0, fa);
	fill_content(1, fb);
	(void)wm_open(&wm, fa, "Notes", content[0]);
	(void)wm_open(&wm, fb, "Help", content[1]);
	wm_draw(&wm, gfx_surface_rect(&surf));
	for (s32 y = 0; y < SH; y++)
		for (s32 x = 0; x < SW; x++)
			plain[y * SW + x] = surf.pixels[y * (s32)surf.stride + x];

	struct gfx_surface ws = {wall, SW, SH, SW};
	check(wm.wallpaper == NULL, "wallpaper: set by wm_init");
	wm.wallpaper = &ws;
	wm_draw(&wm, gfx_surface_rect(&surf));
	bool ok = true;
	for (s32 y = 0; y < SH; y++)
		for (s32 x = 0; x < SW; x++) {
			u32 p = surf.pixels[y * (s32)surf.stride + x];

			ok &= wm_window_at(&wm, x, y) ? p == plain[y * SW + x]
						      : p == wall[y * SW + x];
		}
	check(ok, "wallpaper: not shown where no window is, or windows changed");
	check(guards_intact(), "wallpaper: drawn outside the surface");

	/* A part drawn again: only that part changes. */
	for (s32 y = 0; y < SH; y++)
		for (s32 x = 0; x < SW; x++)
			surf.pixels[y * (s32)surf.stride + x] = DESK;
	struct gfx_rect part = {3, 4, 12, 9};
	wm_draw(&wm, part);
	ok = true;
	for (s32 y = 0; y < SH; y++)
		for (s32 x = 0; x < SW; x++) {
			bool in = x >= part.x && y >= part.y && x < part.x + part.w &&
				  y < part.y + part.h;

			ok &=
			    surf.pixels[y * (s32)surf.stride + x] == (in ? wall[y * SW + x] : DESK);
		}
	check(ok, "wallpaper: a partial draw wrong");

	/* Another size: the desktop colour. */
	struct gfx_surface wrong = {small, 10, 10, 10};
	wm.wallpaper = &wrong;
	wm_draw(&wm, gfx_surface_rect(&surf));
	check(surf.pixels[2 * (s32)surf.stride + 2] == DESK &&
		  surf.pixels[9 * (s32)surf.stride + 9] == DESK &&
		  surf.pixels[5 * (s32)surf.stride + 100] == DESK,
	      "wallpaper: one of another size used");
	check(guards_intact(), "wallpaper: a wrong size drawn outside the surface");
}

/* Glass frames (wm.glass): the title bar shows the blurred picture tinted for the look,
 * the frame line is the bright edge, the content is unchanged, and dragging the top window
 * (which moves its pixels) gives the same picture as a full redraw. */
static void test_glass(void)
{
	static struct wm wm;
	static u32 wall[SW * SH], blur[SW * SH], plain[SW * SH];
	struct gfx_rect whole = {0, 0, SW, SH};
	struct gfx_rect frames[2] = {{20, 15, 150, 110}, {58, 60, 190, 105}};
	u32 ids[2];

	for (u32 i = 0; i < SW * SH; i++) {
		wall[i] = (i * 2654435761u) >> 8;
		blur[i] = ((i % SW) * 0x010203u + (i / SW) * 0x030201u) & 0xffffffu;
	}
	struct gfx_surface ws = {wall, SW, SH, SW}, bs = {blur, SW, SH, SW};

	for (int d = 0; d < 2; d++) {
		/* Dark with frostier glass than the default. */
		struct theme_settings set = {
		    (u8)(d ? THEME_DARK : THEME_LIGHT), THEME_BLUE, THEME_ROUND, THEME_SANS,
		    (u8)(d ? 30 : THEME_GLASS_DEFAULT), 1};
		struct theme t;
		struct glass_look l;

		theme_resolve(&set, 0, &t);
		glass_look_for(t.dark, t.glass, &l);
		reset_surface();
		wm_init(&wm, &surf, DESK);
		wm_set_theme(&wm, &t);
		for (int k = 0; k < 2; k++) {
			fill_content(k, frames[k]);
			ids[k] = wm_open(&wm, frames[k], "Glass", content[k]);
		}
		wm_draw(&wm, whole);
		for (u32 i = 0; i < SW * SH; i++)
			plain[i] = surf.pixels[(i / SW) * surf.stride + i % SW];
		wm.wallpaper = &ws;
		wm.glass = &bs;
		wm_draw(&wm, whole);

		struct gfx_rect f = frames[1];
		s32 x = f.x + f.w - 30, y = f.y + 12; /* the title bar, clear of text and buttons */
		u32 at = (u32)(y * SW + x);

		check(surf.pixels[y * (s32)surf.stride + x] ==
			  glass_mix(blur[at], l.tint, l.tint_alpha),
		      "glass: the title bar is not tinted glass");
		at = (u32)(f.y * SW + x);
		check(
		    surf.pixels[f.y * (s32)surf.stride + x] ==
			glass_mix(glass_mix(blur[at], l.tint, l.tint_alpha), l.edge, l.edge_alpha),
		    "glass: the frame line is not the bright edge");
		at = (u32)((f.y + 1) * SW + x);
		check(surf.pixels[(f.y + 1) * (s32)surf.stride + x] ==
			  glass_mix(glass_mix(blur[at], l.tint, l.tint_alpha), l.highlight,
				    l.highlight_alpha),
		      "glass: no highlight along the top");
		struct gfx_rect c = wm_content_rect(f);
		bool same = true;
		for (s32 yy = c.y; yy < c.y + c.h - WM_RADIUS; yy++)
			for (s32 xx = c.x; xx < c.x + c.w; xx++)
				same &=
				    surf.pixels[yy * (s32)surf.stride + xx] == plain[yy * SW + xx];
		check(same, "glass: the content changed");
		check(guards_intact(), "glass: drawn outside the surface");

		/* Drags of the top window, with the fast path, the top bar on: moves under the
		 * bar must leave it drawn over the window. */
		wm_set_bar(&wm, true);
		wm_draw(&wm, whole);
		wm.damage = on_damage;
		wm.damage_ctx = &wm;
		wm.shown = on_shown;
		bool ok = true;
		for (int n = 0; n < 120 && ok; n++) {
			struct wm_window *w = wm_find(&wm, wm_focused(&wm));
			s32 nx = w->frame.x + rnd(-30, 30), ny = w->frame.y + rnd(-30, 30);

			forget_damage();
			wm_move(&wm, w->id, nx, ny);
			ok = damage_calls == 0 && same_as_full_redraw(&wm);
			if (n % 40 == 39)
				wm_raise(&wm, ids[n % 2]);
		}
		check(ok, "glass: a drag differs from a full redraw");
	}
}

/* Pixels of colour c inside r of the surface. */
static u32 count_color(struct gfx_rect r, u32 c)
{
	u32 n = 0;

	for (s32 y = r.y; y < r.y + r.h; y++)
		for (s32 x = r.x; x < r.x + r.w; x++)
			n += surf.pixels[y * (s32)surf.stride + x] == c;
	return n;
}

/* The top bar: off until asked, then in its place over every window, covering them from
 * the mouse, with the mark on the left and the text on the right (reported only when it
 * changes, cut to its limit), and windows dragged no higher than below it. */
static void test_bar(void)
{
	static struct wm wm;
	struct gfx_rect whole = {0, 0, SW, SH};
	struct gfx_rect under = {30, -10, 150, 100}, below = {60, 80, 150, 80};

	reset_surface();
	wm_init(&wm, &surf, DESK);
	check(gfx_rect_empty(wm_bar_rect(&wm)) && wm_top(&wm) == 0, "bar: on before it is asked");
	fill_content(0, under);
	fill_content(1, below);
	u32 id = wm_open(&wm, under, "Under", content[0]);
	u32 low = wm_open(&wm, below, "Below", content[1]);

	wm_raise(&wm, id);
	wm.damage = on_damage;
	wm.damage_ctx = &wm;
	forget_damage();
	wm_set_bar(&wm, true);

	struct gfx_rect b = wm_bar_rect(&wm);

	check(b.x == WM_BAR_INSET && b.y == WM_BAR_INSET && b.w == SW - 2 * WM_BAR_INSET &&
		  b.h == WM_BAR_H,
	      "bar: not floating in from the top edge");
	check(wm_top(&wm) == 2 * WM_BAR_INSET + WM_BAR_H, "bar: windows may go under it");
	check(damage_calls > 0 && covers(damage_all, b), "bar: showing it is not reported");
	wm_draw(&wm, whole);

	/* The middle of the bar, clear of its texts, lies over the top window's content. */
	s32 mx = b.x + b.w / 2, my = b.y + b.h - 6;
	u32 p = surf.pixels[my * (s32)surf.stride + mx];

	check(is_content(surf.pixels[(my + 12) * (s32)surf.stride + mx]),
	      "bar: the test's window is not under the bar");
	check(p == wm.theme.surface, "bar: not drawn over the window");
	check(wm_window_at(&wm, mx, my) == 0, "bar: a click on it reaches the window under it");
	check(wm_window_at(&wm, mx, b.y + b.h + 4) == id, "bar: covers more than itself");

	struct gfx_rect left = {b.x, b.y, b.w / 2, b.h}, right = {b.x + b.w / 2, b.y, b.w / 2, b.h};
	u32 ink = wm.theme.text;

	check(count_color(left, ink) > 40, "bar: no mark on the left");
	check(count_color(right, ink) == 0, "bar: text on the right before any is set");
	forget_damage();
	check(wm_set_bar_text(&wm, "Mon 28 Dec 09:07"), "bar: a new text is not a change");
	check(damage_calls > 0 && covers(damage_all, b), "bar: a new text is not reported");
	wm_draw(&wm, whole);
	check(count_color(right, ink) > 40, "bar: the text is not drawn on the right");
	forget_damage();
	check(!wm_set_bar_text(&wm, "Mon 28 Dec 09:07") && damage_calls == 0,
	      "bar: the same text again is reported");
	check(wm_set_bar_text(&wm, "Mon 28 Dec 09:08"), "bar: a new minute is not a change");
	(void)wm_set_bar_text(&wm, "0123456789012345678901234567890123456789");
	usize n = 0;

	while (wm.bar_text[n])
		n++;
	check(n == WM_BAR_TEXT_MAX, "bar: a long text is not cut");
	check(wm_set_bar_text(&wm, NULL) && wm.bar_text[0] == '\0', "bar: no text is not empty");

	/* Too narrow for the switch and the badge: neither is shown (the wide test has them). */
	check(gfx_rect_empty(wm_bar_switch(&wm)) && gfx_rect_empty(wm_bar_badge(&wm)),
	      "bar: the switch or the badge squeezed into a narrow bar");

	/* Dragged up from its title bar, the lower window stops below the bar. */
	struct wm_window *w = wm_find(&wm, low);

	wm_pointer(&wm, below.x + below.w - 20, below.y + 10, POINTER_LEFT);
	wm_pointer(&wm, below.x + below.w - 20, -100, POINTER_LEFT);
	wm_pointer(&wm, below.x + below.w - 20, -100, 0);
	check(w->frame.y == wm_top(&wm), "bar: a window was dragged under it");
	check(guards_intact(), "bar: drawn outside the surface");

	forget_damage();
	wm_set_bar(&wm, false);
	check(gfx_rect_empty(wm_bar_rect(&wm)) && wm_top(&wm) == 0, "bar: still there when off");
	check(damage_calls > 0 && covers(damage_all, b), "bar: hiding it is not reported");
}

/* The top bar on a wide surface: the switch and the badge in their places, showing the
 * look, and a click on the switch told once (never one pressed or let go elsewhere),
 * without touching the windows. */
static void test_bar_switch(void)
{
	enum { BW = 800, BH = 140 };
	static u32 px[BW * BH];
	static struct gfx_surface big = {px, BW, BH, BW};
	static struct wm wm;
	struct gfx_rect whole = {0, 0, BW, BH}, f = {100, 60, 200, 70};

	wm_init(&wm, &big, DESK);
	wm_set_bar(&wm, true);
	fill_content(0, f);
	(void)wm_open(&wm, f, "Window", content[0]);

	struct gfx_rect b = wm_bar_rect(&wm), sw = wm_bar_switch(&wm), badge = wm_bar_badge(&wm);

	check(!gfx_rect_empty(sw) && !gfx_rect_empty(badge) && sw.x >= b.x + b.w / 2 &&
		  badge.x >= b.x + b.w / 2 && badge.x + badge.w + WM_BAR_GAP == sw.x &&
		  sw.y >= b.y && sw.y + sw.h <= b.y + b.h && badge.y >= b.y &&
		  badge.y + badge.h <= b.y + b.h,
	      "bar: the switch or the badge out of place");
	/* The clock's room, right of the switch, holds the widest text of the day. */
	(void)wm_set_bar_text(&wm, "Wed 28 May 00:00");
	wm_draw(&wm, whole);

	s32 kx = sw.x + WM_BAR_SWITCH_H / 2, ky = sw.y + sw.h / 2; /* the knob's middle, left */
	s32 tx = sw.x + sw.w - WM_BAR_SWITCH_H / 2;		   /* the right end */
	u32 on_badge = 0, ink_left_of_clock = 0;

	for (s32 y = badge.y; y < badge.y + badge.h; y++)
		for (s32 x = badge.x; x < badge.x + badge.w; x++)
			on_badge += px[y * BW + x] == wm.theme.on_accent;
	for (s32 y = b.y; y < b.y + b.h; y++)
		for (s32 x = sw.x + sw.w; x < sw.x + sw.w + WM_BAR_GAP; x++)
			ink_left_of_clock += px[y * BW + x] == wm.theme.text;
	check(px[ky * BW + kx] == wm.theme.on_accent && px[ky * BW + tx] == wm.theme.line,
	      "bar: the switch does not show light");
	check(px[(badge.y + badge.h / 2) * BW + badge.x + 4] == wm.theme.accent && on_badge > 40,
	      "bar: the badge has no accent or no words");
	check(ink_left_of_clock == 0, "bar: the clock runs into the switch");

	struct theme dark;

	theme_resolve(&(struct theme_settings){THEME_DARK, THEME_BLUE, THEME_ROUND, THEME_SANS,
					       THEME_GLASS_DEFAULT, 1},
		      0, &dark);
	wm_set_theme(&wm, &dark);
	wm_draw(&wm, whole);
	check(px[ky * BW + tx] == dark.on_accent && px[ky * BW + kx] == dark.accent,
	      "bar: the switch does not show dark");

	u32 focused = wm_focused(&wm);

	check(wm_bar_clicked(&wm) == WM_BAR_NONE, "bar: a click before any");
	wm_pointer(&wm, kx, ky, POINTER_LEFT);
	wm_pointer(&wm, kx, ky, 0);
	check(wm_bar_clicked(&wm) == WM_BAR_SWITCH, "bar: a click on the switch not told");
	check(wm_bar_clicked(&wm) == WM_BAR_NONE, "bar: a click told twice");
	wm_pointer(&wm, kx, ky, POINTER_LEFT);
	wm_pointer(&wm, b.x + 20, ky, 0);
	check(wm_bar_clicked(&wm) == WM_BAR_NONE, "bar: let go off the switch is a click");
	wm_pointer(&wm, badge.x + 4, ky, POINTER_LEFT);
	wm_pointer(&wm, kx, ky, 0);
	check(wm_bar_clicked(&wm) == WM_BAR_NONE, "bar: pressed off the switch is a click");
	check(wm_focused(&wm) == focused && wm_find(&wm, focused)->frame.x == f.x,
	      "bar: a click on it touched a window");
}

/* For the menu test: every reported rectangle drawn at once, as the kernel does. */
static void draw_now(void *ctx, struct gfx_rect r)
{
	wm_draw(ctx, r);
}

/* The app's menu on a wide surface: the focused window's name in the bar, a click on it
 * opens the menu below it over the windows; About and Close are told once and close it,
 * drawn away at once; a press elsewhere only closes it, and so does a change of focus;
 * moving a window under it keeps it drawn; with no window there is no name. */
static void test_bar_menu(void)
{
	enum { BW = 800, BH = 200 };
	static u32 px[BW * BH], again[BW * BH];
	static struct gfx_surface big = {px, BW, BH, BW};
	static struct wm wm;
	struct gfx_rect whole = {0, 0, BW, BH};
	struct gfx_rect fa = {40, 60, 300, 120}, fb = {420, 60, 300, 120};

	wm_init(&wm, &big, DESK);
	wm_set_bar(&wm, true);
	check(gfx_rect_empty(wm_bar_app(&wm)), "menu: a name with no window");
	fill_content(0, fa);
	fill_content(1, fb);
	u32 a = wm_open(&wm, fa, "Alpha", content[0]);
	u32 bb = wm_open(&wm, fb, "Beta", content[1]);

	wm.damage = draw_now;
	wm.damage_ctx = &wm;
	wm.shown = on_shown;
	wm_draw(&wm, whole);

	struct gfx_rect app = wm_bar_app(&wm), b = wm_bar_rect(&wm);
	u32 ink = 0;

	for (s32 y = app.y; y < app.y + app.h; y++)
		for (s32 x = app.x; x < app.x + app.w; x++)
			ink += px[y * BW + x] == wm.theme.text;
	check(!gfx_rect_empty(app) && app.x > b.x + WM_BAR_MARGIN && ink > 20,
	      "menu: the focused window's name not in the bar");

	/* Opened by a click on the name, below it, over the windows. */
	s32 nx = app.x + app.w / 2, ny = app.y + app.h / 2;

	wm_pointer(&wm, nx, ny, POINTER_LEFT);
	wm_pointer(&wm, nx, ny, 0);

	struct gfx_rect m = wm_menu_rect(&wm);

	check(!gfx_rect_empty(m) && m.y >= b.y + b.h && m.x <= app.x,
	      "menu: not opened below the name");
	check(wm_bar_clicked(&wm) == WM_BAR_NONE, "menu: opening it told as a click");
	check(wm_window_at(&wm, m.x + 20, m.y + m.h - 4) == 0, "menu: a window answers under it");
	u32 words = 0;

	for (s32 y = m.y; y < m.y + m.h; y++)
		for (s32 x = m.x; x < m.x + m.w; x++)
			words += px[y * BW + x] == wm.theme.text;
	check(words > 40, "menu: its words are not drawn");

	/* A window moved under it (the fast path): the menu stays drawn over it. */
	wm_move(&wm, bb, 60, 40);
	for (u32 i = 0; i < BW * BH; i++)
		again[i] = px[i];
	wm_draw(&wm, whole);
	bool same = true;

	for (u32 i = 0; i < BW * BH; i++)
		same &= again[i] == px[i];
	check(same, "menu: moving a window under it differs from a full redraw");

	/* About: told once, the menu closed and drawn away at once. */
	m = wm_menu_rect(&wm);
	wm_pointer(&wm, m.x + 30, m.y + WM_MENU_PAD + WM_MENU_ITEM_H / 2, POINTER_LEFT);
	wm_pointer(&wm, m.x + 30, m.y + WM_MENU_PAD + WM_MENU_ITEM_H / 2, 0);
	check(wm_bar_clicked(&wm) == WM_BAR_ABOUT && gfx_rect_empty(wm_menu_rect(&wm)),
	      "menu: About not told, or the menu still open");
	for (u32 i = 0; i < BW * BH; i++)
		again[i] = px[i];
	wm_draw(&wm, whole);
	same = true;
	for (u32 i = 0; i < BW * BH; i++)
		same &= again[i] == px[i];
	check(same, "menu: still drawn after it closed");

	/* Close, for the focused window. */
	app = wm_bar_app(&wm);
	wm_pointer(&wm, app.x + 2, ny, POINTER_LEFT);
	wm_pointer(&wm, app.x + 2, ny, 0);
	m = wm_menu_rect(&wm);
	s32 cy = m.y + WM_MENU_PAD + WM_MENU_ITEM_H + WM_MENU_ITEM_H / 2;

	wm_pointer(&wm, m.x + 30, cy, POINTER_LEFT);
	wm_pointer(&wm, m.x + 30, cy, 0);
	check(wm_bar_clicked(&wm) == WM_BAR_CLOSE, "menu: Close not told");

	/* A press elsewhere only closes it: on the top window's title bar no drag, on the
	 * window below no focus, and no click. */
	u32 top = wm_focused(&wm), low = top == a ? bb : a;
	struct gfx_rect frt = wm_find(&wm, top)->frame, frl = wm_find(&wm, low)->frame;
	s32 lx = -1, ly = -1;

	for (s32 y = frl.y + frl.h - 1; y >= frl.y && lx < 0; y--)
		for (s32 x = frl.x + 4; x < frl.x + frl.w - 4 && lx < 0; x++)
			if (wm_window_at(&wm, x, y) == low)
				lx = x, ly = y;
	check(lx >= 0, "menu: the test's lower window is hidden");
	wm_pointer(&wm, app.x + 2, ny, POINTER_LEFT);
	wm_pointer(&wm, app.x + 2, ny, 0);
	wm_pointer(&wm, frt.x + frt.w - 30, frt.y + 10, POINTER_LEFT);
	wm_pointer(&wm, frt.x + frt.w - 30, frt.y + 60, POINTER_LEFT);
	wm_pointer(&wm, frt.x + frt.w - 30, frt.y + 60, 0);
	check(gfx_rect_empty(wm_menu_rect(&wm)) && wm_find(&wm, top)->frame.y == frt.y &&
		  wm_bar_clicked(&wm) == WM_BAR_NONE,
	      "menu: a press on a title bar with it open dragged the window");
	wm_pointer(&wm, app.x + 2, ny, POINTER_LEFT);
	wm_pointer(&wm, app.x + 2, ny, 0);
	wm_pointer(&wm, lx, ly, POINTER_LEFT);
	wm_pointer(&wm, lx, ly, 0);
	check(gfx_rect_empty(wm_menu_rect(&wm)) && wm_focused(&wm) == top,
	      "menu: a press on a window with it open focused the window");

	/* A press on the name with the menu open closes it; a change of focus does too. */
	wm_pointer(&wm, app.x + 2, ny, POINTER_LEFT);
	wm_pointer(&wm, app.x + 2, ny, 0);
	wm_pointer(&wm, app.x + 2, ny, POINTER_LEFT);
	wm_pointer(&wm, app.x + 2, ny, 0);
	check(gfx_rect_empty(wm_menu_rect(&wm)), "menu: a second click on the name left it open");
	wm_pointer(&wm, app.x + 2, ny, POINTER_LEFT);
	wm_pointer(&wm, app.x + 2, ny, 0);
	wm_raise(&wm, low);
	check(gfx_rect_empty(wm_menu_rect(&wm)), "menu: open after the focus changed");
}

/* The dock on a wide surface: none without items; centred above the bottom edge with
 * its icons, over the windows and covering them from the mouse; a mark under each open
 * item; a click on an item told once (never one let go on another), without touching the
 * windows; a window moved under it equals a full redraw; too narrow a surface has none. */
static void test_dock(void)
{
	enum { BW = 640, BH = 240 };
	static u32 px[BW * BH], again[BW * BH], one[WM_DOCK_ICON * WM_DOCK_ICON];
	static struct gfx_surface big = {px, BW, BH, BW};
	static struct wm wm;
	struct gfx_rect whole = {0, 0, BW, BH}, f = {150, 100, 300, 130};
	const u32 apps[3] = {ICON_FILES, ICON_TERMINAL, ICON_SETTINGS};

	wm_init(&wm, &big, DESK);
	check(gfx_rect_empty(wm_dock_rect(&wm)), "dock: there with no items");
	fill_content(0, f);
	u32 id = wm_open(&wm, f, "Under", content[0]);

	wm.damage = on_damage;
	wm.damage_ctx = &wm;
	forget_damage();
	wm_set_dock(&wm, apps, 3);

	struct gfx_rect d = wm_dock_rect(&wm);
	s32 dw = 2 * WM_DOCK_GAP + WM_DOCK_FIELD_W + 3 * (WM_DOCK_ICON + WM_DOCK_GAP);

	check(d.w == dw && d.h == WM_DOCK_H && d.x == (BW - dw) / 2 &&
		  d.y + d.h + WM_DOCK_INSET == BH,
	      "dock: not centred above the bottom edge");
	check(damage_calls > 0 && covers(damage_all, d), "dock: setting it not reported");
	wm_draw(&wm, whole);

	/* Each icon as icon_draw makes it, in the middle (opaque there). */
	struct gfx_surface os = {one, WM_DOCK_ICON, WM_DOCK_ICON, WM_DOCK_ICON};
	bool icons_ok = true;

	for (u32 k = 0; k < 3; k++) {
		struct gfx_rect it = wm_dock_item(&wm, k);

		icon_draw(&os, gfx_surface_rect(&os), 0, 0, WM_DOCK_ICON, apps[k]);
		for (s32 y = 12; y < WM_DOCK_ICON - 12; y++)
			for (s32 x = 12; x < WM_DOCK_ICON - 12; x++)
				icons_ok &=
				    px[(it.y + y) * BW + it.x + x] == one[y * WM_DOCK_ICON + x];
	}
	check(icons_ok, "dock: an icon is not drawn");
	/* Over the window, which does not answer under it. */
	s32 gx = d.x + WM_DOCK_GAP / 2, gy = d.y + d.h / 2;

	check(gy >= f.y && !is_content(px[gy * BW + gx]) && wm_window_at(&wm, gx, gy) == 0,
	      "dock: not over the window");
	check(wm_window_at(&wm, f.x + 10, d.y - 4) == id, "dock: covers more than itself");

	/* The marks. */
	struct gfx_rect it = wm_dock_item(&wm, 1);
	s32 mx = it.x + WM_DOCK_ICON / 2, my = it.y + WM_DOCK_ICON + WM_DOCK_BELOW / 2;

	check(px[my * BW + mx] != wm.theme.text, "dock: a mark before any item is open");
	forget_damage();
	wm_set_dock_open(&wm, 1u << 1);
	check(damage_calls > 0 && covers(damage_all, d), "dock: an open item not reported");
	wm_draw(&wm, whole);
	check(px[my * BW + mx] == wm.theme.text &&
		  px[my * BW + wm_dock_item(&wm, 0).x + WM_DOCK_ICON / 2] != wm.theme.text,
	      "dock: the mark is not under the open item only");
	forget_damage();
	wm_set_dock_open(&wm, 1u << 1);
	check(damage_calls == 0, "dock: the same items open again reported");

	/* Clicks. */
	struct gfx_rect i0 = wm_dock_item(&wm, 0), i2 = wm_dock_item(&wm, 2);

	wm_pointer(&wm, i2.x + 20, i2.y + 20, POINTER_LEFT);
	wm_pointer(&wm, i2.x + 20, i2.y + 20, 0);
	check(wm_bar_clicked(&wm) == WM_BAR_DOCK + 2, "dock: a click on an item not told");
	check(wm_bar_clicked(&wm) == WM_BAR_NONE, "dock: a click told twice");
	wm_pointer(&wm, i2.x + 20, i2.y + 20, POINTER_LEFT);
	wm_pointer(&wm, i0.x + 20, i0.y + 20, 0);
	check(wm_bar_clicked(&wm) == WM_BAR_NONE, "dock: let go on another item is a click");
	check(wm_focused(&wm) == id && wm_find(&wm, id)->frame.y == f.y,
	      "dock: a click on it touched a window");

	/* A window moved under it, with the fast path. */
	wm.damage = draw_now;
	wm.shown = on_shown;
	wm_move(&wm, id, f.x + 7, f.y + 20);
	for (u32 i = 0; i < BW * BH; i++)
		again[i] = px[i];
	wm_draw(&wm, whole);
	bool same = true;

	for (u32 i = 0; i < BW * BH; i++)
		same &= again[i] == px[i];
	check(same, "dock: moving a window under it differs from a full redraw");

	/* Too many icons for the surface: no dock. */
	const u32 many[WM_DOCK_MAX] = {0};
	static u32 small_px[300 * 200];
	struct gfx_surface small = {small_px, 300, 200, 300};

	wm_init(&wm, &small, DESK);
	wm_set_dock(&wm, many, WM_DOCK_MAX);
	check(gfx_rect_empty(wm_dock_rect(&wm)), "dock: wider than the surface");
}

/* Pixels in r equal to colour. */
static u32 count_colour(const u32 *px, s32 stride, struct gfx_rect r, u32 colour)
{
	u32 n = 0;

	for (s32 y = r.y; y < r.y + r.h; y++)
		for (s32 x = r.x; x < r.x + r.w; x++)
			n += px[y * stride + x] == colour;
	return n;
}

/* The dock's ask field: on the dock's left, level with the icons, which come after it;
 * closed, a thin line around it and the hint, dimmed; open, the accent ring and a caret
 * after the text, whose end stays in view when long, kept off the field's left end; text
 * cut to WM_ASK_MAX; changes reported (the same again not); a click on it told as
 * WM_BAR_ASK without touching the window under the dock. */
static void test_ask(void)
{
	enum { BW = 640, BH = 240 };
	static u32 px[BW * BH], before[BW * BH];
	static struct gfx_surface big = {px, BW, BH, BW};
	static struct wm wm;
	struct gfx_rect whole = {0, 0, BW, BH}, f = {150, 100, 300, 130};
	const u32 apps[3] = {ICON_FILES, ICON_TERMINAL, ICON_SETTINGS};
	char long_text[41];

	wm_init(&wm, &big, DESK);
	check(gfx_rect_empty(wm_dock_field(&wm)), "ask: a field with no dock");
	fill_content(0, f);
	u32 id = wm_open(&wm, f, "Under", content[0]);

	wm_set_dock(&wm, apps, 3);
	wm.damage = on_damage;
	wm.damage_ctx = &wm;
	wm_draw(&wm, whole);

	struct gfx_rect d = wm_dock_rect(&wm), a = wm_dock_field(&wm), i0 = wm_dock_item(&wm, 0);

	check(a.x == d.x + WM_DOCK_GAP && a.w == WM_DOCK_FIELD_W && a.h == WM_DOCK_FIELD_H &&
		  a.y - i0.y == i0.y + i0.h - a.y - a.h && i0.x == a.x + a.w + WM_DOCK_GAP,
	      "ask: the field is not on the dock's left, level with the icons");

	const struct theme *t = &wm.theme;
	s32 mid = a.x + a.w / 2, left = a.x + WM_DOCK_FIELD_PAD;
	struct gfx_rect words = {left, a.y + 2, a.w - 2 * WM_DOCK_FIELD_PAD, a.h - 4};

	check(px[a.y * BW + mid] == t->line && px[(a.y + 1) * BW + mid] == t->surface,
	      "ask: closed, no thin line around the field");
	check(count_colour(px, BW, words, t->surface) < (u32)(words.w * words.h) &&
		  count_colour(px, BW, words, t->text) == 0,
	      "ask: closed and empty, the hint is not drawn dimmed");

	/* Text, closed. */
	forget_damage();
	wm_set_ask(&wm, false, "ls");
	check(damage_calls > 0 && covers(damage_all, a), "ask: new text not reported");
	forget_damage();
	wm_set_ask(&wm, false, "ls");
	check(damage_calls == 0, "ask: the same text again reported");
	wm_draw(&wm, whole);
	check(count_colour(px, BW, words, t->text) > 0, "ask: the text is not drawn");

	/* Open and empty: the ring and the caret at the start. */
	wm_set_ask(&wm, true, "");
	wm_draw(&wm, whole);
	check(px[a.y * BW + mid] == t->accent && px[(a.y + 1) * BW + mid] == t->accent &&
		  px[(a.y + 2) * BW + mid] == t->surface,
	      "ask: open, no accent ring");
	check(px[(a.y + a.h / 2) * BW + left + 1] == t->accent &&
		  count_colour(px, BW, words, t->text) == 0,
	      "ask: open and empty, no caret at the start (or the hint shown)");
	forget_damage();
	wm_set_ask(&wm, false, "");
	check(damage_calls > 0, "ask: closing not reported");
	wm_draw(&wm, whole);
	check(px[(a.y + a.h / 2) * BW + left + 1] != t->accent, "ask: closed with a caret");

	/* Long text: cut to WM_ASK_MAX, its end (and the caret) in view, nothing outside. */
	for (u32 i = 0; i < 40; i++)
		long_text[i] = 'w';
	long_text[40] = '\0';
	for (u32 i = 0; i < BW * BH; i++)
		before[i] = px[i];
	wm_set_ask(&wm, true, long_text);
	wm_draw(&wm, whole);
	u32 n = 0;

	while (wm.ask_text[n])
		n++;
	check(n == WM_ASK_MAX, "ask: text not cut to WM_ASK_MAX");
	bool outside = false;

	for (s32 y = 0; y < BH; y++)
		for (s32 x = 0; x < BW; x++)
			if (x < a.x || y < a.y || x >= a.x + a.w || y >= a.y + a.h)
				outside |= px[y * BW + x] != before[y * BW + x];
	check(!outside, "ask: drawn outside the field");
	struct gfx_rect pad = {a.x + 2, a.y + 2, WM_DOCK_FIELD_PAD - 2, a.h - 4};

	check(count_colour(px, BW, pad, t->text) == 0, "ask: long text runs into the left end");
	struct gfx_rect end = {a.x + a.w - WM_DOCK_FIELD_PAD - 4, a.y + 2, 8, a.h - 4};

	check(count_colour(px, BW, end, t->accent) > 0 && count_colour(px, BW, end, t->text) > 0,
	      "ask: the end of long text (and the caret) not in view");

	/* A click on it. */
	wm_pointer(&wm, a.x + 30, a.y + 10, POINTER_LEFT);
	wm_pointer(&wm, a.x + 30, a.y + 10, 0);
	check(wm_bar_clicked(&wm) == WM_BAR_ASK, "ask: a click on the field not told");
	check(wm_focused(&wm) == id && wm_find(&wm, id)->frame.y == f.y,
	      "ask: a click on it touched a window");
}

/* The ask field's results: none while closed or empty; above the dock, from the field's
 * left, a row each, the first on the accent colour, each with its icon; names and rows
 * cut to their limits; changes reported (the same again not); a click on a row told as
 * WM_BAR_RESULT + k; the panel covers the window under it; closing hides it; a window
 * moved under it equals a full redraw; no room above the dock, no panel. */
static void test_ask_results(void)
{
	enum { BW = 640, BH = 240 };
	static u32 px[BW * BH], again[BW * BH], one[WM_ASK_ROW_ICON * WM_ASK_ROW_ICON];
	static struct gfx_surface big = {px, BW, BH, BW};
	static struct wm wm;
	struct gfx_rect whole = {0, 0, BW, BH}, f = {20, 10, 200, 150};
	const u32 apps[3] = {ICON_FILES, ICON_TERMINAL, ICON_SETTINGS};
	const char *names[8] = {"Terminal", "TESTDIR", "TEXT.TXT", "a", "b", "c", "d", "e"};
	const u32 icons[8] = {ICON_TERMINAL, ICON_FILES, ICON_TEXT, 0, 0, 0, 0, 0};

	wm_init(&wm, &big, DESK);
	fill_content(0, f);
	u32 id = wm_open(&wm, f, "Under", content[0]);

	wm_set_dock(&wm, apps, 3);
	wm.damage = on_damage;
	wm.damage_ctx = &wm;
	wm_set_ask_results(&wm, names, icons, 3);
	check(gfx_rect_empty(wm_ask_results(&wm)), "results: shown while the field is closed");
	wm_set_ask(&wm, true, "te");
	wm_draw(&wm, whole);

	struct gfx_rect p = wm_ask_results(&wm), a = wm_dock_field(&wm), d = wm_dock_rect(&wm);

	check(p.x == a.x && p.w == WM_ASK_PANEL_W && p.y + p.h + WM_ASK_GAP == d.y &&
		  p.h == 2 * WM_ASK_PAD + 3 * WM_ASK_ROW_H,
	      "results: the panel is not above the dock, from the field's left");

	const struct theme *t = &wm.theme;
	struct gfx_rect r0 = wm_ask_row(&wm, 0), r1 = wm_ask_row(&wm, 1);
	s32 rx = r0.x + r0.w - 20;

	check(r0.y == p.y + WM_ASK_PAD && r1.y == r0.y + WM_ASK_ROW_H &&
		  gfx_rect_empty(wm_ask_row(&wm, 3)),
	      "results: rows not one under the other");
	check(px[(r0.y + r0.h / 2) * BW + rx] == t->accent &&
		  px[(r1.y + r1.h / 2) * BW + rx] != t->accent,
	      "results: the first row is not the only one marked");

	struct gfx_surface os = {one, WM_ASK_ROW_ICON, WM_ASK_ROW_ICON, WM_ASK_ROW_ICON};
	bool icons_ok = true;

	for (u32 k = 0; k < 3; k++) {
		struct gfx_rect r = wm_ask_row(&wm, k);
		s32 ix = r.x + (WM_ASK_ROW_H - WM_ASK_ROW_ICON) / 2;
		s32 iy = r.y + (WM_ASK_ROW_H - WM_ASK_ROW_ICON) / 2;

		icon_draw(&os, gfx_surface_rect(&os), 0, 0, WM_ASK_ROW_ICON, icons[k]);
		for (s32 y = 6; y < WM_ASK_ROW_ICON - 6; y++)
			for (s32 x = 6; x < WM_ASK_ROW_ICON - 6; x++)
				icons_ok &=
				    px[(iy + y) * BW + ix + x] == one[y * WM_ASK_ROW_ICON + x];
	}
	check(icons_ok, "results: an icon is not drawn");
	struct gfx_rect words = {r1.x + WM_ASK_ROW_H, r1.y, 120, r1.h};

	check(count_colour(px, BW, words, t->text) > 0, "results: a name is not drawn");

	/* Changes reported; the same again not; limits. */
	forget_damage();
	wm_set_ask_results(&wm, names, icons, 3);
	check(damage_calls == 0, "results: the same results again reported");
	wm_set_ask_results(&wm, names + 1, icons + 1, 3);
	check(damage_calls > 0 && covers(damage_all, p), "results: new results not reported");
	wm_set_ask_results(&wm, names, icons, 8);
	check(wm.ask_count == WM_ASK_ROWS || gfx_rect_empty(wm_ask_results(&wm)),
	      "results: more rows than WM_ASK_ROWS kept");
	check(wm.ask_count == WM_ASK_ROWS && gfx_rect_empty(wm_ask_results(&wm)),
	      "results: a panel with no room above the dock");
	const char *long_name[1] = {"ABCDEFGHIJKLMNOPQRSTUVWXYZ0123"};
	u32 n = 0;

	wm_set_ask_results(&wm, long_name, icons, 1);
	while (wm.ask_names[0][n])
		n++;
	check(n == WM_ASK_NAME_MAX, "results: a name not cut to WM_ASK_NAME_MAX");

	/* Clicks, and covering the window. */
	wm_set_ask_results(&wm, names, icons, 3);
	r1 = wm_ask_row(&wm, 1);
	wm_pointer(&wm, r1.x + 40, r1.y + 10, POINTER_LEFT);
	wm_pointer(&wm, r1.x + 40, r1.y + 10, 0);
	check(wm_bar_clicked(&wm) == WM_BAR_RESULT + 1, "results: a click on a row not told");
	p = wm_ask_results(&wm);
	check(wm_window_at(&wm, p.x + 2, p.y + p.h - 2) == 0 &&
		  wm_window_at(&wm, f.x + 4, p.y + 4) == id,
	      "results: the panel does not cover just itself");
	check(wm_focused(&wm) == id && wm_find(&wm, id)->frame.y == f.y,
	      "results: a click on a row touched a window");

	/* A window moved under it, with the fast path. */
	wm.damage = draw_now;
	wm.shown = on_shown;
	wm_draw(&wm, whole);
	wm_move(&wm, id, f.x + 9, f.y + 5);
	for (u32 i = 0; i < BW * BH; i++)
		again[i] = px[i];
	wm_draw(&wm, whole);
	bool same = true;

	for (u32 i = 0; i < BW * BH; i++)
		same &= again[i] == px[i];
	check(same, "results: moving a window under them differs from a full redraw");

	/* Closing the field hides them, reported. */
	wm.damage = on_damage;
	forget_damage();
	wm_set_ask(&wm, false, "");
	check(gfx_rect_empty(wm_ask_results(&wm)) && damage_calls > 0 && covers(damage_all, p),
	      "results: closing the field does not hide them");
}

/* The dock's place and icon size: what is not offered is refused (nothing changes, nothing
 * reported); the same again is not reported; at the left and right, centred in the
 * height, in from the edge, the icons one under the other, the marks between them and
 * the edge, no ask field, a window under it moved beside it; the icons drawn at the size
 * chosen; changes reported for the
 * old place and the new; clicks on an item at the left; a window moved under it equals a
 * full redraw; a dock too long for the height is not shown. */
static void test_dock_look(void)
{
	enum { BW = 640, BH = 240 };
	static u32 px[BW * BH], again[BW * BH], one[WM_DOCK_ICON_MAX * WM_DOCK_ICON_MAX];
	static struct gfx_surface big = {px, BW, BH, BW};
	static struct wm wm;
	struct gfx_rect whole = {0, 0, BW, BH}, f = {40, 20, 200, 150};
	const u32 apps[3] = {ICON_FILES, ICON_TERMINAL, ICON_SETTINGS};

	wm_init(&wm, &big, DESK);
	fill_content(0, f);
	u32 id = wm_open(&wm, f, "Under", content[0]);

	wm_set_dock(&wm, apps, 3);
	wm_set_dock_open(&wm, 1u << 1);
	wm.damage = on_damage;
	wm.damage_ctx = &wm;

	struct gfx_rect bottom = wm_dock_rect(&wm);

	forget_damage();
	check(!wm_set_dock_look(&wm, 3, WM_DOCK_ICON) &&
		  !wm_set_dock_look(&wm, WM_DOCK_LEFT, WM_DOCK_ICON_MIN - WM_DOCK_ICON_STEP) &&
		  !wm_set_dock_look(&wm, WM_DOCK_LEFT, WM_DOCK_ICON_MAX + WM_DOCK_ICON_STEP) &&
		  !wm_set_dock_look(&wm, WM_DOCK_LEFT, WM_DOCK_ICON + 1) &&
		  wm.dock_pos == WM_DOCK_BOTTOM && wm.dock_icon == WM_DOCK_ICON &&
		  damage_calls == 0,
	      "dock look: one not offered was taken");
	check(wm_set_dock_look(&wm, WM_DOCK_BOTTOM, WM_DOCK_ICON) && damage_calls == 0,
	      "dock look: the same again reported");

	/* At the left. */
	check(wm_set_dock_look(&wm, WM_DOCK_LEFT, WM_DOCK_ICON) && covers(damage_all, bottom),
	      "dock look: the old place not reported");
	struct gfx_rect d = wm_dock_rect(&wm);
	s32 len = WM_DOCK_GAP + 3 * (WM_DOCK_ICON + WM_DOCK_GAP);

	check(covers(damage_all, d), "dock look: the new place not reported");
	check(wm_find(&wm, id)->frame.x == d.x + d.w + WM_DOCK_INSET &&
		  wm_find(&wm, id)->frame.y == f.y,
	      "dock look: the window under it did not move beside it");
	check(d.x == WM_DOCK_INSET && d.w == WM_DOCK_H && d.h == len && d.y == (BH - len) / 2 &&
		  gfx_rect_empty(wm_dock_field(&wm)),
	      "dock look: not at the left, centred in the height, without the field");
	struct gfx_rect i0 = wm_dock_item(&wm, 0), i1 = wm_dock_item(&wm, 1);

	check(i0.x == d.x + WM_DOCK_BELOW && i0.y == d.y + WM_DOCK_GAP && i1.x == i0.x &&
		  i1.y == i0.y + WM_DOCK_ICON + WM_DOCK_GAP,
	      "dock look: the icons not one under the other");
	wm_draw(&wm, whole);
	s32 mx = i1.x - WM_DOCK_BELOW / 2, my = i1.y + WM_DOCK_ICON / 2;

	check(px[my * BW + mx] == wm.theme.text &&
		  px[(i1.y + WM_DOCK_ICON + WM_DOCK_BELOW / 2) * BW + i1.x + WM_DOCK_ICON / 2] !=
		      wm.theme.text &&
		  px[(i0.y + WM_DOCK_ICON / 2) * BW + mx] != wm.theme.text,
	      "dock look: at the left, the mark is not between the open icon and the edge");

	/* Clicks there, and a window moved under it. */
	wm_pointer(&wm, i1.x + 10, i1.y + 10, POINTER_LEFT);
	wm_pointer(&wm, i1.x + 10, i1.y + 10, 0);
	check(wm_bar_clicked(&wm) == WM_BAR_DOCK + 1 &&
		  wm_window_at(&wm, d.x + 4, d.y + d.h / 2) == 0,
	      "dock look: at the left, a click not told or the window answers under it");
	wm.damage = draw_now;
	wm.shown = on_shown;
	wm_move(&wm, id, 10, 30);
	for (u32 i = 0; i < BW * BH; i++)
		again[i] = px[i];
	wm_draw(&wm, whole);
	bool same = true;

	for (u32 i = 0; i < BW * BH; i++)
		same &= again[i] == px[i];
	check(same, "dock look: moving a window under it at the left differs from a full redraw");

	/* At the right, with the largest icons. */
	wm.damage = on_damage;
	check(wm_set_dock_look(&wm, WM_DOCK_RIGHT, WM_DOCK_ICON_MAX) &&
		  wm_find(&wm, id)->frame.x == 10,
	      "dock look: right refused, or a window not under it moved");
	d = wm_dock_rect(&wm);
	i1 = wm_dock_item(&wm, 1);
	check(d.x + d.w + WM_DOCK_INSET == BW &&
		  d.w == WM_DOCK_TOP + WM_DOCK_ICON_MAX + WM_DOCK_BELOW &&
		  i1.x == d.x + WM_DOCK_TOP && i1.w == WM_DOCK_ICON_MAX,
	      "dock look: not at the right with the largest icons");
	wm_draw(&wm, whole);
	struct gfx_surface os = {one, WM_DOCK_ICON_MAX, WM_DOCK_ICON_MAX, WM_DOCK_ICON_MAX};
	bool icon_ok = true;

	icon_draw(&os, gfx_surface_rect(&os), 0, 0, WM_DOCK_ICON_MAX, apps[1]);
	for (s32 y = 16; y < WM_DOCK_ICON_MAX - 16; y++)
		for (s32 x = 16; x < WM_DOCK_ICON_MAX - 16; x++)
			icon_ok &= px[(i1.y + y) * BW + i1.x + x] == one[y * WM_DOCK_ICON_MAX + x];
	check(icon_ok, "dock look: the icon not drawn at the size chosen");
	check(
	    px[(i1.y + WM_DOCK_ICON_MAX / 2) * BW + i1.x + WM_DOCK_ICON_MAX + WM_DOCK_BELOW / 2] ==
		wm.theme.text,
	    "dock look: at the right, the mark is not between the open icon and the edge");

	/* At the bottom with the smallest: thinner, the field still there. */
	check(wm_set_dock_look(&wm, WM_DOCK_BOTTOM, WM_DOCK_ICON_MIN), "dock look: bottom refused");
	d = wm_dock_rect(&wm);
	check(wm_find(&wm, id)->frame.y + wm_find(&wm, id)->frame.h + WM_DOCK_INSET == d.y,
	      "dock look: the window under it did not move above it");
	check(d.h == WM_DOCK_TOP + WM_DOCK_ICON_MIN + WM_DOCK_BELOW &&
		  d.y + d.h + WM_DOCK_INSET == BH && !gfx_rect_empty(wm_dock_field(&wm)),
	      "dock look: the smallest at the bottom is wrong");

	/* Too long for the height: none. */
	const u32 many[WM_DOCK_MAX] = {0};

	wm_set_dock(&wm, many, WM_DOCK_MAX);
	wm_set_dock_look(&wm, WM_DOCK_LEFT, WM_DOCK_ICON);
	check(gfx_rect_empty(wm_dock_rect(&wm)), "dock look: longer than the height");
}

/* A hidden dock: not there (the window under it answers, nothing drawn) until the pointer
 * reaches the edge (anywhere along it), then kept while the pointer is on it or between
 * it and the edge, hidden again once it leaves; at the left, the left edge shows it;
 * shown while the ask field is open; always shown again once hiding is off; each change
 * reported. */
static void test_dock_hide(void)
{
	enum { BW = 640, BH = 240 };
	static u32 px[BW * BH];
	static struct gfx_surface big = {px, BW, BH, BW};
	static struct wm wm;
	struct gfx_rect whole = {0, 0, BW, BH}, f = {300, 60, 200, 150};
	const u32 apps[3] = {ICON_FILES, ICON_TERMINAL, ICON_SETTINGS};

	wm_init(&wm, &big, DESK);
	fill_content(0, f);
	u32 id = wm_open(&wm, f, "Under", content[0]);

	wm_set_dock(&wm, apps, 3);
	wm.damage = on_damage;
	wm.damage_ctx = &wm;

	struct gfx_rect d = wm_dock_rect(&wm), i1 = wm_dock_item(&wm, 1);
	s32 cx = i1.x + 10, cy = i1.y + 10;

	forget_damage();
	wm_set_dock_hide(&wm, true);
	wm_draw(&wm, whole);
	check(gfx_rect_empty(wm_dock_rect(&wm)) && damage_calls > 0 && covers(damage_all, d),
	      "dock hide: still there, or hiding it not reported");
	check(wm_window_at(&wm, cx, cy) == id && is_content(px[cy * BW + cx]),
	      "dock hide: hidden, the window under it does not answer or show");

	/* The pointer reaches the bottom edge, away from the dock's span too. */
	forget_damage();
	wm_pointer(&wm, 5, BH - 1, 0);
	check(!gfx_rect_empty(wm_dock_rect(&wm)) && damage_calls > 0 && covers(damage_all, d),
	      "dock hide: the edge does not show it");
	wm_draw(&wm, whole);
	check(!is_content(px[cy * BW + cx]) && wm_window_at(&wm, cx, cy) == 0,
	      "dock hide: shown, not drawn over the window");

	/* On it and between it and the edge: kept; above it: hidden. */
	wm_pointer(&wm, cx, cy, 0);
	wm_pointer(&wm, cx, BH - 3, 0);
	check(!gfx_rect_empty(wm_dock_rect(&wm)), "dock hide: hidden while the pointer is on it");
	wm_pointer(&wm, cx, cy, POINTER_LEFT);
	wm_pointer(&wm, cx, cy, 0);
	check(wm_bar_clicked(&wm) == WM_BAR_DOCK + 1, "dock hide: shown, a click not told");
	forget_damage();
	wm_pointer(&wm, cx, d.y - 5, 0);
	check(gfx_rect_empty(wm_dock_rect(&wm)) && damage_calls > 0,
	      "dock hide: still shown after the pointer left");
	wm_pointer(&wm, cx, cy, 0);
	check(gfx_rect_empty(wm_dock_rect(&wm)),
	      "dock hide: shown by the pointer away from the edge");

	/* The ask field keeps it shown. */
	wm_set_ask(&wm, true, "");
	check(!gfx_rect_empty(wm_dock_rect(&wm)) && !gfx_rect_empty(wm_dock_field(&wm)),
	      "dock hide: hidden while the ask field is open");
	forget_damage();
	wm_set_ask(&wm, false, "");
	check(gfx_rect_empty(wm_dock_rect(&wm)) && covers(damage_all, d),
	      "dock hide: closing the field does not hide it again");

	/* At the left: the left edge. */
	wm_set_dock_look(&wm, WM_DOCK_LEFT, WM_DOCK_ICON);
	wm_pointer(&wm, 5, BH - 1, 0);
	check(gfx_rect_empty(wm_dock_rect(&wm)),
	      "dock hide: at the left, the bottom edge shows it");
	wm_pointer(&wm, 0, BH / 2, 0);
	check(!gfx_rect_empty(wm_dock_rect(&wm)), "dock hide: at the left, the left edge does not");

	/* Off: always shown. */
	wm_pointer(&wm, BW / 2, BH / 2, 0);
	wm_set_dock_hide(&wm, false);
	check(!gfx_rect_empty(wm_dock_rect(&wm)), "dock hide: off, not shown");
}

/* Titles in an added font (Wyrm Sans read as a TrueType file and passed through the font
 * reader's answer, as the kernel keeps it): cut and centred like the stroke fonts', the
 * title bar's pixels exactly the reference's, a long title cut to what fits, and the
 * theme's own font again once the added one is dropped. */
/* The permission request: in the middle above every window, its buttons told, and every
 * press taken while it is open. */
static void test_request(void)
{
	enum { BW = 640, BH = 240 };
	static u32 px[BW * BH];
	static struct gfx_surface big = {px, BW, BH, BW};
	static struct wm wm;
	struct gfx_rect whole = {0, 0, BW, BH}, f0 = {40, 20, 200, 150}, f1 = {250, 40, 200, 150};

	wm_init(&wm, &big, DESK);
	fill_content(0, f0);
	fill_content(1, f1);
	u32 back = wm_open(&wm, f0, "Back", content[0]);
	u32 top = wm_open(&wm, f1, "Top", content[1]);

	wm.damage = on_damage;
	wm.damage_ctx = &wm;
	check(gfx_rect_empty(wm_request_rect(&wm)) &&
		  gfx_rect_empty(wm_request_button(&wm, WM_BAR_ALLOW)),
	      "request: shown before it is open");

	forget_damage();
	wm_set_request(&wm, "WINDOW.BIN", "wants to open windows");
	struct gfx_rect p = wm_request_rect(&wm), deny = wm_request_button(&wm, WM_BAR_DENY),
			allow = wm_request_button(&wm, WM_BAR_ALLOW);

	check(p.x == (BW - WM_REQ_W) / 2 && p.y == (BH - WM_REQ_H) / 2 && p.w == WM_REQ_W &&
		  p.h == WM_REQ_H && covers(damage_all, p),
	      "request: not in the middle, or not reported");
	check(covers(p, deny) && covers(p, allow) && deny.x + deny.w < allow.x &&
		  gfx_rect_empty(wm_request_button(&wm, WM_BAR_ASK)),
	      "request: buttons not inside it, side by side");
	forget_damage();
	wm_set_request(&wm, "WINDOW.BIN", "wants to open windows");
	check(damage_calls == 0, "request: the same request again reported");

	/* Drawn over the windows: Allow once on the accent colour, Deny not. */
	wm_draw(&wm, whole);
	s32 ay = allow.y + allow.h / 2, py = 120, qx = 440;

	check(px[ay * BW + allow.x + 6] == wm.theme.accent &&
		  px[ay * BW + deny.x + 6] != wm.theme.accent,
	      "request: buttons not drawn");
	check(!is_content(px[py * BW + qx]) && !is_content(px[(p.y + 4) * BW + 200]),
	      "request: the windows show through it");

	/* A press on the window behind (outside the request) neither raises nor drags it;
	 * a press on the top window's title bar does not drag it. */
	wm_pointer(&wm, f0.x + 20, f0.y + 5, POINTER_LEFT);
	wm_pointer(&wm, f0.x + 30, f0.y + 15, POINTER_LEFT);
	wm_pointer(&wm, f0.x + 30, f0.y + 15, 0);
	check(wm_focused(&wm) == top && wm_find(&wm, back)->frame.x == f0.x &&
		  wm_bar_clicked(&wm) == WM_BAR_NONE,
	      "request: a window behind it was pressed");
	wm_pointer(&wm, f1.x + 20, f1.y + 5, POINTER_LEFT);
	wm_pointer(&wm, f1.x + 60, f1.y + 8, POINTER_LEFT);
	wm_pointer(&wm, f1.x + 60, f1.y + 8, 0);
	check(wm_find(&wm, top)->frame.x == f1.x && wm_find(&wm, top)->frame.y == f1.y,
	      "request: a window was dragged while it was open");

	/* Its buttons are told; a press let go elsewhere is not a click. */
	wm_pointer(&wm, deny.x + 5, deny.y + 5, POINTER_LEFT);
	wm_pointer(&wm, deny.x + 5, deny.y + 5, 0);
	check(wm_bar_clicked(&wm) == WM_BAR_DENY, "request: Deny not told");
	wm_pointer(&wm, allow.x + 5, allow.y + 5, POINTER_LEFT);
	wm_pointer(&wm, allow.x + 5, allow.y + 5, 0);
	check(wm_bar_clicked(&wm) == WM_BAR_ALLOW, "request: Allow once not told");
	wm_pointer(&wm, allow.x + 5, allow.y + 5, POINTER_LEFT);
	wm_pointer(&wm, deny.x + 5, deny.y + 5, 0);
	check(wm_bar_clicked(&wm) == WM_BAR_NONE, "request: a press moved off Allow told");

	/* Closed: the windows show again and answer presses. */
	forget_damage();
	wm_set_request(&wm, NULL, NULL);
	check(gfx_rect_empty(wm_request_rect(&wm)) && covers(damage_all, p),
	      "request: closing not reported");
	wm_draw(&wm, whole);
	check(is_content(px[py * BW + qx]) && is_content(px[(p.y + 4) * BW + 200]),
	      "request: still drawn after closing");
	wm_pointer(&wm, deny.x + 5, deny.y + 5, POINTER_LEFT);
	wm_pointer(&wm, deny.x + 5, deny.y + 5, 0);
	check(wm_bar_clicked(&wm) == WM_BAR_NONE, "request: a button told after closing");
}

static void test_added_titles(const char *path)
{
	static unsigned char file[1 << 20];
	static u8 answer[1 << 18];
	static struct ttf_outline o;
	static struct fonttext_font font;
	static struct fonttext_work work;
	static struct wm wm;
	void *fp = fopen(path, "rb");
	usize len = fp ? fread(file, 1, sizeof(file), fp) : 0;
	struct ttf_font f;
	struct fontout_header h;

	if (fp)
		fclose(fp);
	long n = len && ttf_open(&f, file, len)
		     ? fontout_write(&f, 0x20, 0x5f, &o, answer, sizeof(answer))
		     : -1;

	check(n > 0 && fontout_check(answer, (usize)n, 0x20, 0x5f, &h, &o) &&
		  fonttext_open(&font, answer, &h, 0x20, 0x5f, &work),
	      "added: the font read");
	reset_surface();
	wm_init(&wm, &surf, DESK);
	wm.font_work = &work;
	struct gfx_rect fr = {10, 10, 220, 80}, fs = {40, 95, 210, 80};

	fill_content(0, fr);
	fill_content(1, fs);
	u32 a = wm_open(&wm, fr, "Notes", content[0]);
	u32 b = wm_open(&wm, fs, "Terminal window", content[1]);
	struct theme t;

	theme_resolve(&THEME_DEFAULTS, 0, &t);
	t.added = &font;
	wm_set_theme(&wm, &t);
	wm_draw(&wm, (struct gfx_rect){0, 0, SW, SH});
	check(a && b, "added: windows opened");
	check(title_ok(&wm, a, 5), "added: a title in the added font drawn wrong");
	/* 58 pixels free: "Termin" is 55.6 wide at 20 pixels per em, "Termina" 66. */
	check(title_ok(&wm, b, 6), "added: a long title in the added font not cut to fit");
	t.added = NULL;
	wm_set_theme(&wm, &t);
	wm_draw(&wm, (struct gfx_rect){0, 0, SW, SH});
	check(title_ok(&wm, a, 5), "added: the theme's font not back");
}

int main(int argc, char **argv)
{
	test_holds();
	test_windows();
	test_titles();
	test_pointer();
	test_fast_move();
	test_theme_values();
	test_theme_windows();
	test_wallpaper();
	test_glass();
	test_bar();
	test_bar_switch();
	test_bar_menu();
	test_dock();
	test_ask();
	test_ask_results();
	test_dock_look();
	test_dock_hide();
	test_request();
	if (argc == 2)
		test_added_titles(argv[1]);
	else
		check(false, "usage: wm_test SANS.ttf");
	if (failures) {
		printf("wm_test: %d failure(s)\n", failures);
		return 1;
	}
	puts("wm_test: all passed");
	return 0;
}
