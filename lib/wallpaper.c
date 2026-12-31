/*
 * Project: Wyrm OS
 * Date: 2026-12-25
 * Authors: kwan, oda, sokpheng001
 *
 * The Wyrm OS wallpaper of include/lib/wallpaper.h. Every position is a fraction of the
 * picture's size (in thousandths), so the scene looks the same on any screen; edges are
 * worked out in 1/256 pixel and blended, so the hills and the sun have smooth outlines.
 */

#include "lib/wallpaper.h"

#define SUB	 256  /* 1/256 pixel */
#define TURN	 1024 /* angles: a whole turn */
#define HALF	 (TURN / 2)
#define SIN_ONE	 4096 /* isin's result for a quarter turn */
#define PERMILLE 1000

/* A colour stop of the sky: its colour at the height pos (thousandths of the horizon). */
struct stop {
	u32 pos, color;
};

/* A hill range: its middle height and wave height (thousandths of the picture's height),
 * and two waves (cycles across the width, phase in 1/TURN of a turn). */
struct hill {
	u32 base, amp;
	u32 f1, p1, f2, p2;
};

/* A round light (the sun or the moon): centre and radius in thousandths (x of the width,
 * y and radius of the height), the glow's radius in radii and its strength (of 256). */
struct light {
	u32 x, y, r;
	u32 glow_r, glow_a;
	u32 color, glow;
};

/* The sea: its colour at the horizon and at the picture's bottom, and its waves' crests. */
struct sea {
	u32 far, near, crest;
};

/* The city: its far and near buildings' colours, its windows' (lit and dark), and how
 * many of a hundred windows are lit. */
struct city {
	u32 far, near, lit, dark;
	u32 lit_pct;
};

struct look {
	struct stop sky[3];
	const struct hill *ranges; /* the three hill ranges' shapes, far to near; NULL: none */
	u32 hills[3];		   /* their colours */
	struct light light;
	bool stars;
	bool aurora;		 /* the northern lights' curtains over the sky */
	const struct sea *sea;	 /* the sea below the horizon, or NULL */
	const struct city *city; /* the city's skyline over the lower sky, or NULL */
};

#define HORIZON	  620	/* the sky's last stop, in thousandths of the height */
#define STAR_LINE 560	/* stars only above this (thousandths of the height) */
#define STAR_ODDS 2400u /* about one pixel in this many is a star */
#define STAR_MIN  90u	/* a star's least and greatest strength (of 256) */
#define STAR_SPAN 150u

/* The dusk hills. */
static const struct hill hills[3] = {
    {560, 60, 2, 100, 5, 700}, /* far */
    {660, 70, 1, 400, 3, 50},  /* middle */
    {790, 80, 1, 850, 4, 300}, /* near */
};

/* The northern lights' mountains: higher, sharper ranges. */
static const struct hill peaks[3] = {
    {600, 90, 3, 200, 7, 500}, /* far */
    {700, 70, 2, 600, 5, 100}, /* middle */
    {820, 60, 1, 300, 6, 800}, /* near */
};

/* The slow sea by day (a clear blue, pale towards a hazy horizon) and by night. */
static const struct sea sea_day = {0x7aa6c8u, 0x1d4c78u, 0xdcedf8u};
static const struct sea sea_night = {0x1e2e52u, 0x050a18u, 0x3c5684u};

/* The night city by day (grey-blue towers in a soft haze, windows catching the sky) and
 * by night (dark towers, a third of their windows warm with light). */
static const struct city city_day = {0x9aa8bcu, 0x5d6b82u, 0xc4d4e6u, 0x7a889eu, 100};
static const struct city city_night = {0x1a2036u, 0x0b0f1eu, 0xffd48au, 0x161c30u, 34};

/* Each scene's day and night (WALLPAPER_LOOK: scene * 2 + dark). */
static const struct look looks[WALLPAPER_SCENES * 2] = {
    /* Dusk hills by day. */
    {{{0, 0x3f5f9au}, {550, 0x9a8fb8u}, {PERMILLE, 0xf4c89au}},
     hills,
     {0x9a92b8u, 0x6a6f9eu, 0x3b4470u},
     {700, 560, 45, 4, 110, 0xfff1d6u, 0xffd9a8u},
     false,
     false,
     NULL,
     NULL},
    /* The same hills at night, with a moon and stars. */
    {{{0, 0x070b18u}, {550, 0x111a36u}, {PERMILLE, 0x2a3a6au}},
     hills,
     {0x232c4cu, 0x182038u, 0x0e1426u},
     {230, 200, 30, 3, 60, 0xe6eaf5u, 0x9fb0dau},
     true,
     false,
     NULL,
     NULL},
    /* The northern mountains by day: a cold clear sky and a low pale sun. */
    {{{0, 0x5f97cdu}, {550, 0xa9cbe8u}, {PERMILLE, 0xe9f1f6u}},
     peaks,
     {0x9fb2c8u, 0x6c84a3u, 0x3c5575u},
     {250, 490, 28, 3, 90, 0xfffbe8u, 0xfff0c8u},
     false,
     false,
     NULL,
     NULL},
    /* The same mountains at night under the northern lights, with a small moon. */
    {{{0, 0x040814u}, {550, 0x0a1a2cu}, {PERMILLE, 0x123a48u}},
     peaks,
     {0x1a2540u, 0x111a30u, 0x080e1cu},
     {280, 220, 18, 3, 50, 0xdfe6f0u, 0x8fa8c8u},
     true,
     true,
     NULL,
     NULL},
    /* The slow sea by day: a low warm sun over a calm sea, its light a path on the water. */
    {{{0, 0x4a86c8u}, {550, 0x9cc4e4u}, {PERMILLE, 0xf2e2c4u}},
     NULL,
     {0, 0, 0},
     {700, 520, 34, 4, 110, 0xfff4dcu, 0xffe0b0u},
     false,
     false,
     &sea_day,
     NULL},
    /* The same sea at night under a moon and stars. */
    {{{0, 0x060a18u}, {550, 0x0f1a38u}, {PERMILLE, 0x24365eu}},
     NULL,
     {0, 0, 0},
     {250, 300, 20, 3, 55, 0xe6eaf5u, 0x9fb0dau},
     true,
     false,
     &sea_night,
     NULL},
    /* The night city by day: a pale sky, the sun high on the left. */
    {{{0, 0x5a8ccau}, {550, 0xa8c6e2u}, {PERMILLE, 0xe8e4dcu}},
     NULL,
     {0, 0, 0},
     {220, 200, 30, 4, 100, 0xfff6e0u, 0xffe6bcu},
     false,
     false,
     NULL,
     &city_day},
    /* The same city at night: a deep sky glowing warm above the lights, a moon and stars. */
    {{{0, 0x070a1au}, {550, 0x1a1a3cu}, {PERMILLE, 0x4a3650u}},
     NULL,
     {0, 0, 0},
     {150, 220, 18, 3, 55, 0xe8ecf6u, 0x9fb0dau},
     true,
     false,
     NULL,
     &city_night},
};

/* a with b over it at strength alpha (0..SUB), each channel rounded. */
static u32 mix(u32 a, u32 b, u32 alpha)
{
	if (alpha > SUB)
		alpha = SUB;

	u32 out = 0;

	for (u32 shift = 0; shift <= 16; shift += 8) {
		u32 ca = (a >> shift) & 0xffu, cb = (b >> shift) & 0xffu;

		out |= ((ca * (SUB - alpha) + cb * alpha + SUB / 2) / SUB) << shift;
	}
	return out;
}

/*
 * The sine of angle (in 1/TURN of a turn) times SIN_ONE, by Bhaskara I's rational
 * approximation (7th century), sin x ~ 16x(pi - x) / (5pi^2 - 4x(pi - x)) on 0..pi,
 * within about 0.2 %: smooth, exact at the quarters, and integers only.
 */
static s64 isin(s64 angle)
{
	s64 u = angle % TURN;

	if (u < 0)
		u += TURN;

	s64 t = u < HALF ? u : u - HALF, p = t * (HALF - t);
	s64 v = 16 * p * SIN_ONE / (5 * (s64)HALF * HALF - 4 * p);

	return u < HALF ? v : -v;
}

/* The top of hill range i in column x of a w x h picture, in 1/SUB pixel from the top. */
static s64 hill_top(const struct hill *k, u32 w, u32 h, u32 x)
{
	s64 a1 = ((s64)2 * x + 1) * HALF * k->f1 / w + k->p1;
	s64 a2 = ((s64)2 * x + 1) * HALF * k->f2 / w + k->p2;
	s64 wave = 2 * isin(a1) + isin(a2); /* -3..3 SIN_ONE */

	return (s64)h * k->base * SUB / PERMILLE -
	       (s64)h * k->amp * SUB * wave / (PERMILLE * 3 * SIN_ONE);
}

/* The sky at row y of a picture h high. */
static u32 sky(const struct look *l, u32 h, u32 y)
{
	/* Where the row's middle lies, in thousandths of the horizon's height. */
	u64 horizon = (u64)h * HORIZON;
	u64 pos = horizon ? ((u64)2 * y + 1) * PERMILLE * PERMILLE / (2 * horizon) : PERMILLE;

	if (pos >= PERMILLE)
		return l->sky[2].color;

	u32 i = pos < l->sky[1].pos ? 0 : 1;
	u64 span = l->sky[i + 1].pos - l->sky[i].pos;

	return mix(l->sky[i].color, l->sky[i + 1].color, (u32)((pos - l->sky[i].pos) * SUB / span));
}

/* A small hash of a pixel's place (the multiply-and-xor of M. Teschner et al.,
 * "Optimized Spatial Hashing for Collision Detection of Deformable Objects", VMV 2003),
 * mixed further with xor-shifts so nearby pixels differ. */
static u32 place_hash(u32 x, u32 y)
{
	u32 v = (x * 73856093u) ^ (y * 19349663u);

	v ^= v >> 15;
	v *= 0x2c1b3c6du;
	v ^= v >> 12;
	v *= 0x297a2d39u;
	v ^= v >> 15;
	return v;
}

/* The light (sun or moon) and its glow over c at pixel x, y. */
static u32 light(const struct light *g, u32 w, u32 h, u32 x, u32 y, u32 c)
{
	s64 r = (s64)h * g->r / PERMILLE;

	if (r < 1)
		r = 1;

	/* In half pixels, from the centre to the pixel's middle. */
	s64 cx = (s64)w * g->x / PERMILLE, cy = (s64)h * g->y / PERMILLE;
	s64 dx = 2 * (s64)x + 1 - 2 * cx, dy = 2 * (s64)y + 1 - 2 * cy;
	s64 d2 = dx * dx + dy * dy;
	s64 g2 = 4 * r * r * g->glow_r * g->glow_r;

	if (d2 < g2) {
		/* The glow fades with the square of the distance's share of its radius. */
		s64 f = (g2 - d2) * SUB / g2;

		c = mix(c, g->glow, (u32)(f * f * g->glow_a / (SUB * SUB)));
	}

	s64 outer = (2 * r + 1) * (2 * r + 1), inner = (2 * r - 1) * (2 * r - 1);

	if (d2 <= inner)
		return g->color;
	if (d2 < outer)
		c = mix(c, g->color, (u32)((outer - d2) * SUB / (outer - inner)));
	return c;
}

/*
 * The northern lights: curtains of light hanging from a wavy lower edge, brightest at
 * that edge and fading upward from green to violet, streaked by fine rays and stronger
 * in some parts of the sky than in others. All of it a function of the place alone, in
 * 1/SUB pixel and 1/SUB strength.
 */
#define AURORA_EDGE   440 /* the lower edge's middle height, thousandths of the height */
#define AURORA_WAVE   50  /* how far the edge waves up and down */
#define AURORA_TALL   300 /* the curtains' height above the edge */
#define AURORA_SOFT   14  /* the glow just below the edge */
#define AURORA_ALPHA  210u
#define AURORA_GREEN  0x4cf2a0u
#define AURORA_VIOLET 0x9a6bffu

/* The angle of a wave with f cycles across a w wide picture at column x, plus phase p. */
static s64 wave_at(u32 w, u32 x, u32 f, u32 p)
{
	return ((s64)2 * x + 1) * HALF * f / w + p;
}

/* What a pixel needs of its column, worked out once for the whole column: the hill
 * ranges' tops, and the curtains' lower edge, rays, strength across the sky and gain
 * (SUB in the still picture; more where a surge of light runs along the curtains). */
struct column {
	s64 top[3];
	s64 edge, rays, across;
	u32 gain;
	s64 ripple, fine, from_light; /* the sea's: its waves' bends, and the light's distance */
	s32 far_top, near_top;	      /* the city's: its buildings' tops (rows), */
	u32 tower;		      /* the near building's number, */
	s32 in_tower;		      /* and the column's place in it (pixels from its left) */
};

/*
 * The city: two rows of buildings, far (lower, paler) and near (taller, darker), each a
 * run of blocks a fixed share of the height wide (so towers keep their shape on any
 * screen), each block's height and the gap at its right picked by a hash of its number.
 * Every top stays below CITY_HIGHEST, under the stars and the clouds. The near towers
 * have a grid of windows, lit by night as a hash of the window's place picks.
 */
#define CITY_HIGHEST 460 /* the highest top, thousandths of the height */
#define CITY_FAR_W   38	 /* a far block's width, thousandths of the height */
#define CITY_NEAR_W  64	 /* a near block's width */
#define CITY_FAR_LOW 650 /* the far tops lie from CITY_HIGHEST down to this, */
#define CITY_NEAR_HI 540 /* the near tops from this down to CITY_NEAR_LO */
#define CITY_NEAR_LO 800
#define CITY_WIN_W   10 /* a window's cell, thousandths of the height (at least 3 pixels) */
#define CITY_WIN_H   14

/* At least min pixels: thousandths permille of the height h. */
static s32 city_px(u32 h, u32 permille, s32 min)
{
	s32 v = (s32)((u64)h * permille / PERMILLE);

	return v > min ? v : min;
}

/* The block of a row of buildings (block width bw) that column x is in, its top row
 * (from hi to lo thousandths of h) and the column's place in it; a gap gives no top
 * (the picture's height). */
static s32 city_top(u32 h, u32 x, s32 bw, u32 hi, u32 lo, u32 salt, u32 *block, s32 *in)
{
	u32 b = x / (u32)bw, v = place_hash(b, salt);
	s32 gap = (s32)(v % 4) * bw / 8, at = (s32)(x - b * (u32)bw);

	*block = b;
	*in = at;
	if (at >= bw - gap)
		return (s32)h;
	return (s32)((u64)h * (hi + (v >> 8) % (lo - hi + 1)) / PERMILLE);
}

/* Pixel x, y of the city over c, with its column worked out. */
static u32 city(const struct look *l, u32 h, u32 x, u32 y, const struct column *k, u32 c)
{
	const struct city *m = l->city;

	if ((s32)y >= k->near_top) {
		/* A window's cell: the window is its inner part, away from the tower's edges
		 * and from its top. */
		s32 cw = city_px(h, CITY_WIN_W, 3), ch = city_px(h, CITY_WIN_H, 4);
		s32 col = k->in_tower - cw / 2, row = (s32)y - k->near_top - ch;

		if (col < 0 || row < 0 || col % cw >= cw * 55 / 100 || row % ch >= ch * 55 / 100 ||
		    col / cw >= (city_px(h, CITY_NEAR_W, 8) * 3 / 4 - cw / 2) / cw)
			return m->near;

		u32 v = place_hash(k->tower * 64u + (u32)(col / cw), (u32)(row / ch) + 977u);

		return v % 100 < m->lit_pct ? m->lit : m->dark;
	}
	if ((s32)y >= k->far_top) {
		/* By night a few dim lights in the far towers. */
		u32 v = place_hash(x / 2, y / 2 + 5003u);

		return m->lit_pct < 100 && v % 90 == 0 ? mix(m->far, m->lit, 120) : m->far;
	}
	return c;
}

/* Column x of look l in a w x h picture, the curtains at gain, the sea's glints moved on
 * by shimmer (1/TURN of a turn). */
static void column_of(const struct look *l, u32 w, u32 h, u32 x, u32 gain, u32 shimmer,
		      struct column *k)
{
	for (u32 i = 0; i < 3 && l->ranges; i++)
		k->top[i] = hill_top(&l->ranges[i], w, h, x);
	k->gain = gain;
	if (l->city) {
		u32 b;
		s32 in;

		k->far_top = city_top(h, x, city_px(h, CITY_FAR_W, 4), CITY_HIGHEST, CITY_FAR_LOW,
				      17u, &b, &in);
		k->near_top = city_top(h, x, city_px(h, CITY_NEAR_W, 8), CITY_NEAR_HI, CITY_NEAR_LO,
				       29u, &k->tower, &k->in_tower);
	}
	if (l->sea) {
		/* The crests bend gently along the width, and glints break up finely; the
		 * light's distance is in half pixels from its centre column. */
		k->ripple = isin(wave_at(w, x, 3, 250)) * (TURN / 6) / SIN_ONE +
			    isin(wave_at(w, x, 11, 600)) * (TURN / 12) / SIN_ONE;
		k->fine = isin(wave_at(w, x, 61, 100)) * (TURN / 4) / SIN_ONE + shimmer;

		s64 lx = (s64)w * l->light.x / PERMILLE, d = 2 * (s64)x + 1 - 2 * lx;

		k->from_light = d < 0 ? -d : d;
	}
	if (!l->aurora)
		return;

	s64 wave = 2 * isin(wave_at(w, x, 2, 150)) + isin(wave_at(w, x, 5, 700)); /* -3..3 */

	k->edge = (s64)h * AURORA_EDGE * SUB / PERMILLE -
		  (s64)h * AURORA_WAVE * SUB * wave / (PERMILLE * 3 * SIN_ONE);
	/* Rays: two fine waves multiplied; the strength across the sky: one slow wave. */
	k->rays = 150 + 106 * isin(wave_at(w, x, 23, 100)) / SIN_ONE * isin(wave_at(w, x, 9, 400)) /
			    SIN_ONE;
	k->across = 160 + 96 * isin(wave_at(w, x, 1, 300)) / SIN_ONE;
}

static u32 aurora(u32 h, u32 y, const struct column *k, u32 c)
{
	s64 edge = k->edge;
	s64 tall = (s64)h * AURORA_TALL * SUB / PERMILLE + 1;
	s64 soft = (s64)h * AURORA_SOFT * SUB / PERMILLE + 1;
	s64 py = ((s64)2 * y + 1) * SUB / 2; /* the row's middle */
	s64 v = 0, prof;

	if (py > edge + soft || py < edge - tall)
		return c;
	if (py >= edge) {
		prof = SUB - (py - edge) * SUB / soft; /* the glow below the edge */
	} else {
		v = (edge - py) * SUB / tall; /* 0 at the edge, SUB at the top */
		prof = (SUB - v) * (SUB - v) / SUB;
	}
	s64 alpha = prof * k->rays / SUB * k->across / SUB * (s64)AURORA_ALPHA / SUB;

	if (k->gain != SUB)
		alpha = alpha * k->gain / SUB;

	return mix(c, mix(AURORA_GREEN, AURORA_VIOLET, (u32)v), alpha > 0 ? (u32)alpha : 0);
}

/*
 * The slow sea: from a flat horizon down to the picture's bottom, its colour deepening
 * towards the viewer, with long swells whose crests catch the sky's light. Seen in
 * perspective, a swell's distance below the horizon goes as one over its distance from
 * the viewer, so the crests' phase is SEA_SWELL over the depth below the horizon: wide
 * apart near the viewer, ever closer towards the horizon, where they fade into the haze.
 * Below the light (the sun or the moon) a path of light widens towards the viewer: a
 * soft glow and bright glints on the crests.
 */
#define SEA_HORIZON   600  /* the horizon, thousandths of the height */
#define SEA_SWELL     3200 /* the crests' phase scale: thousandths of turns times the height */
#define SEA_CREST     90u  /* the crests' most light (of 256), nearest the viewer */
#define SEA_PATH_FAR  14   /* the light's path: half its width at the horizon, */
#define SEA_PATH_NEAR 130  /* and at the bottom (thousandths of the height) */
#define SEA_PATH_SOFT 70u  /* its glow's strength, and its glints' (of 256) */
#define SEA_GLINT     230u

#define SEA_SHARP (TURN / 8) /* the most a pattern's phase may move from row to row */

/* How sharply a pattern whose phase moves step (1/TURN of a turn) a row is drawn: SUB
 * up to SEA_SHARP, then less as it moves faster. */
static u32 sharpness(s64 step)
{
	return step <= SEA_SHARP ? SUB : (u32)(SEA_SHARP * SUB / step);
}

/* Row y's depth below the horizon (1/SUB pixel, its middle; at least SUB / 4, for the
 * horizon's own row), and how near it is: 0 at the horizon, SUB at the bottom. */
static s64 sea_depth(u32 h, u32 y)
{
	s64 top = (s64)h * SEA_HORIZON * SUB / PERMILLE;
	s64 depth = ((s64)2 * y + 1) * SUB / 2 - top;

	return depth < SUB / 4 ? SUB / 4 : depth;
}

static s64 sea_near(u32 h, s64 depth)
{
	s64 all = (s64)h * SUB - (s64)h * SEA_HORIZON * SUB / PERMILLE;
	s64 near = depth * SUB / all;

	return near > SUB ? SUB : near;
}

/* The light's path at nearness near: half its width, in half pixels each side of the
 * light's column. */
static s64 sea_path_half(u32 h, s64 near)
{
	return 2 * (s64)h * (SEA_PATH_FAR * (SUB - near) + SEA_PATH_NEAR * near) /
		   ((s64)PERMILLE * SUB) +
	       1;
}

static u32 sea(const struct look *l, u32 h, u32 y, const struct column *k, u32 c)
{
	const struct sea *m = l->sea;
	s64 top = (s64)h * SEA_HORIZON * SUB / PERMILLE;
	s64 cover = ((s64)y + 1) * SUB - top;

	if (cover <= 0)
		return c;

	s64 depth = sea_depth(h, y), near = sea_near(h, depth);

	u32 v = mix(m->far, m->near, (u32)near);

	/*
	 * The swells: their crests' light fades with the square of the distance. Where the
	 * phase moves more than SEA_SHARP from one row to the next, a pattern would break
	 * into moire: it fades into its average instead (the positive part of a sine
	 * averages 1/pi, about 81 of 256; its fourth power 3/(16 pi)... about 15 of 256).
	 */
	s64 swell = (s64)SEA_SWELL * TURN * h * SUB / PERMILLE;
	s64 phase = swell / depth + k->ripple, step = swell * SUB / depth / depth + 1;
	u32 sharp = sharpness(step), crest_sharp = sharpness(3 * step);
	s64 crest = isin(phase), lit = crest > 0 ? crest * SUB / SIN_ONE : 0;

	lit = (lit * sharp + 81 * (SUB - sharp)) / SUB;
	v = mix(v, m->crest, (u32)(lit * SEA_CREST / SUB * near / SUB * near / SUB));

	s64 half = sea_path_half(h, near);

	if (k->from_light < half) {
		s64 t = k->from_light * SUB / half, path = SUB - t * t / SUB;
		s64 glint = isin(3 * phase + k->fine);

		s64 q = glint > 0 ? glint * SUB / SIN_ONE : 0;

		/* Only the brightest part of a crest glints: its fourth power. */
		q = q * q / SUB * q / SUB * q / SUB;
		q = (q * crest_sharp + 15 * (SUB - crest_sharp)) / SUB;
		v = mix(v, l->light.glow, (u32)(path * SEA_PATH_SOFT / SUB));
		v = mix(v, l->light.color, (u32)(path * q / SUB * SEA_GLINT / SUB));
	}
	return cover >= SUB ? v : mix(c, v, (u32)cover);
}

/* Pixel x, y, with its column already worked out. */
static u32 pixel(const struct look *l, u32 w, u32 h, u32 x, u32 y, const struct column *k)
{
	u32 c = sky(l, h, y);

	if (l->stars && (u64)y * PERMILLE < (u64)h * STAR_LINE) {
		u32 v = place_hash(x, y);

		if (v % STAR_ODDS == 0)
			c = mix(c, 0xffffffu, STAR_MIN + (v >> 24) % STAR_SPAN);
	}
	if (l->aurora)
		c = aurora(h, y, k, c);
	c = light(&l->light, w, h, x, y, c);
	if (l->sea)
		c = sea(l, h, y, k, c);
	if (l->city)
		c = city(l, h, x, y, k, c);

	/* Each range covers the part of the pixel's row below its top. */
	for (u32 i = 0; i < 3 && l->ranges; i++) {
		s64 cover = ((s64)y + 1) * SUB - k->top[i];

		if (cover > 0)
			c = mix(c, l->hills[i], cover > SUB ? SUB : (u32)cover);
	}
	return c;
}

static bool size_ok(u32 w, u32 h)
{
	return w && h && w <= WALLPAPER_MAX_SIDE && h <= WALLPAPER_MAX_SIDE;
}

/* The look look names (WALLPAPER_LOOK), or NULL. */
static const struct look *look_of(u32 look)
{
	return look < WALLPAPER_SCENES * 2 ? &looks[look] : NULL;
}

u32 wallpaper_pixel(u32 w, u32 h, u32 look, u32 x, u32 y)
{
	const struct look *l = look_of(look);

	if (!l || !size_ok(w, h) || x >= w || y >= h)
		return 0;

	struct column k;

	column_of(l, w, h, x, SUB, 0, &k);
	return pixel(l, w, h, x, y, &k);
}

const char *wallpaper_scene_name(u32 scene)
{
	static const char *const names[WALLPAPER_SCENES] = {"hills", "aurora", "sea", "city"};

	return scene < WALLPAPER_SCENES ? names[scene] : NULL;
}

bool wallpaper_draw_rect(struct gfx_surface *s, u32 look, struct gfx_rect r)
{
	const struct look *l = look_of(look);

	if (!l || !s || !s->pixels || s->stride < s->width || !size_ok(s->width, s->height))
		return false;

	r = gfx_rect_intersect(r, (struct gfx_rect){0, 0, (s32)s->width, (s32)s->height});
	for (s32 x = r.x; x < r.x + r.w; x++) {
		struct column k;

		column_of(l, s->width, s->height, (u32)x, SUB, 0, &k);
		for (s32 y = r.y; y < r.y + r.h; y++)
			s->pixels[(usize)y * s->stride + (u32)x] =
			    pixel(l, s->width, s->height, (u32)x, (u32)y, &k);
	}
	return true;
}

bool wallpaper_draw(struct gfx_surface *s, u32 look)
{
	const struct look *l = look_of(look);

	if (!l || !s || !s->pixels || s->stride < s->width || !size_ok(s->width, s->height))
		return false;

	/* Column by column, so each column's own part is worked out once. */
	for (u32 x = 0; x < s->width; x++) {
		struct column k;

		column_of(l, s->width, s->height, x, SUB, 0, &k);
		for (u32 y = 0; y < s->height; y++)
			s->pixels[(usize)y * s->stride + x] =
			    pixel(l, s->width, s->height, x, y, &k);
	}
	return true;
}

/* The twinkling stars' places (thousandths, as the light's), in the night sky clear of
 * the moon's glow and above the far hills. */
static const u16 twinkle_at[WALLPAPER_TWINKLES][2] = {
    {90, 120},	{380, 90},  {520, 160}, {640, 70},  {760, 140}, {880, 100},
    {450, 300}, {600, 380}, {720, 260}, {840, 330}, {120, 400}, {330, 420},
};

#define TWINKLE_ARM    3 /* pixels from the centre to an arm's end */
#define TWINKLE_SIDE   (2 * TWINKLE_ARM + 1)
#define TWINKLE_FRAMES 32u /* frames from unseen to brightest and back */
#define TWINKLE_STEP   11u /* frames between one star's brightest and the next one's */

/*
 * The day's clouds: each the soft union of two ellipses, a wide body and a smaller puff
 * on top, white at most CLOUD_ALPHA of 256. Sizes are thousandths of the height (so a
 * cloud keeps its shape on any screen); its row is fixed, and its place along the row
 * moves by the picture's width and its own once every CLOUD_FRAMES, starting from its
 * share of the way (spread evenly, so one is always well inside any third of the sky).
 */
#define CLOUD_FRAMES 1200u /* 5 minutes at 4 frames a second */
#define CLOUD_ALPHA  120u
#define CLOUD_SOFT   40u /* of 100: the outer part of an ellipse fades out */
#define CLOUD_COLOR  0xfff8f0u
static const u16 cloud_row[WALLPAPER_CLOUDS] = {250, 320, 390}; /* centre, of the height */
#define CLOUD_HALF_W 150u /* the body's half width, thousandths of the height */
#define CLOUD_HALF_H 26u  /* the body's half height */
#define CLOUD_TOP    40u  /* the box above the centre, for the puff */

/*
 * The northern lights' surge: a brighter stretch of the curtains running slowly along
 * them from left to right, once every SURGE_FRAMES, as real curtains brighten in waves.
 * Only the columns it leaves and enters change in a frame: a narrow strip of the
 * curtains' band, so a small computer redraws little. Its width is thousandths of the
 * picture's width; its gain is the most light it adds (of 256).
 */
#define SURGE_FRAMES 480u /* 2 minutes at 4 frames a second */
#define SURGE_HALF_W 60u  /* half its width, thousandths of the width */
#define SURGE_GAIN   140u
/* The rows the curtains can reach, thousandths of the height (and a pixel's margin). */
#define SURGE_TOP    (AURORA_EDGE - AURORA_WAVE - AURORA_TALL)
#define SURGE_BOTTOM (AURORA_EDGE + AURORA_WAVE + AURORA_SOFT)

/*
 * The sea's shimmer: the glints on the crests in the light's path move on a little each
 * frame, all of a cycle in SHIMMER_FRAMES, so the path sparkles while the rest of the
 * sea lies still. Only the path changes: two strips, its upper half (narrower, as the
 * path widens towards the viewer) and its lower half.
 */
#define SHIMMER_FRAMES 16u /* 4 seconds at 4 frames a second */

/*
 * The city's windows by night: every WINDOW_STEP frames (a "turn") one window, picked by
 * a hash of the turn's number, changes (a dark one lights up, a lit one goes dark) and
 * stays changed for WINDOW_TURNS turns, then changes back. So about WINDOW_TURNS windows
 * are changed at any time, and a frame changes at most two: the one a turn starts and
 * the one it ends. A window picked twice in that time changes twice, back as it was.
 */
#define WINDOW_STEP  8u				      /* 2 seconds at 4 frames a second */
#define WINDOW_TURNS 24u			      /* a window stays changed 48 seconds */
#define WINDOW_ALL   (WALLPAPER_FRAMES / WINDOW_STEP) /* turns in the whole cycle */

_Static_assert(WALLPAPER_FRAMES % TWINKLE_FRAMES == 0 && WALLPAPER_FRAMES % CLOUD_FRAMES == 0 &&
		   WALLPAPER_FRAMES % SURGE_FRAMES == 0 && WALLPAPER_FRAMES % SHIMMER_FRAMES == 0 &&
		   WALLPAPER_FRAMES % WINDOW_STEP == 0 && WINDOW_TURNS < WINDOW_ALL,
	       "every movement repeats within the whole cycle");

/* Star k's centre in a w x h picture. */
static void twinkle_centre(u32 w, u32 h, u32 k, s32 *cx, s32 *cy)
{
	*cx = (s32)((u64)w * twinkle_at[k][0] / PERMILLE);
	*cy = (s32)((u64)h * twinkle_at[k][1] / PERMILLE);
}

static struct gfx_rect twinkle_rect(u32 w, u32 h, u32 k)
{
	s32 cx, cy;

	twinkle_centre(w, h, k, &cx, &cy);
	return (struct gfx_rect){cx - TWINKLE_ARM, cy - TWINKLE_ARM, TWINKLE_SIDE, TWINKLE_SIDE};
}

/* A cloud's half sizes in pixels (at least 1). */
static s32 cloud_px(u32 h, u32 permille)
{
	s32 v = (s32)((u64)h * permille / PERMILLE);

	return v > 0 ? v : 1;
}

/* Cloud k's box at frame: its centre is x, y; it reaches a (half width) each side, top
 * above and b below. */
static void cloud_place(u32 w, u32 h, u32 k, u32 frame, s32 *x, s32 *y)
{
	s64 a = cloud_px(h, CLOUD_HALF_W), span = (s64)w + 2 * a;
	u32 f = (frame % CLOUD_FRAMES + k * CLOUD_FRAMES / WALLPAPER_CLOUDS) % CLOUD_FRAMES;

	*x = (s32)(span * f / CLOUD_FRAMES - a);
	*y = (s32)((u64)h * cloud_row[k] / PERMILLE);
}

static struct gfx_rect cloud_rect(u32 w, u32 h, u32 k, u32 frame)
{
	s32 x, y, a = cloud_px(h, CLOUD_HALF_W), top = cloud_px(h, CLOUD_TOP);

	cloud_place(w, h, k, frame, &x, &y);
	return (struct gfx_rect){x - a, y - top, 2 * a + 1, top + cloud_px(h, CLOUD_HALF_H) + 1};
}

/* How much of the soft ellipse (centre cx, cy; half sizes a, b) covers pixel x, y: 0 to
 * CLOUD_ALPHA, full inside its inner part, fading out over the outer CLOUD_SOFT. */
static u32 ellipse(s32 x, s32 y, s64 cx, s64 cy, s64 a, s64 b)
{
	s64 dx = x - cx, dy = y - cy;
	s64 q = dx * dx * 100 * b * b + dy * dy * 100 * a * a, one = 100 * a * a * b * b;

	if (q >= one)
		return 0;

	s64 inner = one / 100 * (100 - CLOUD_SOFT);

	if (q <= inner)
		return CLOUD_ALPHA;
	return (u32)((one - q) * CLOUD_ALPHA / (one - inner));
}

/* Pixel x, y of the living wallpaper at frame, the still pixel c under it. */
static u32 living(u32 w, u32 h, bool dark, u32 frame, s32 x, s32 y, u32 c)
{
	if (dark) {
		/* Along a star's arms the light falls off: the centre, then 3/4, 1/3, 1/6. */
		static const u32 fall[TWINKLE_ARM + 1] = {12, 9, 4, 2};
		u32 half = TWINKLE_FRAMES / 2;

		for (u32 k = 0; k < WALLPAPER_TWINKLES; k++) {
			s32 cx, cy;

			twinkle_centre(w, h, k, &cx, &cy);

			s32 dx = x - cx, dy = y - cy;
			s32 d = (dx < 0 ? -dx : dx) + (dy < 0 ? -dy : dy);

			if ((dx != 0 && dy != 0) || d > TWINKLE_ARM)
				continue;
			/* Up and down in a straight line: 0 at the cycle's ends, SUB in its middle.
			 */
			u32 t = (frame + k * TWINKLE_STEP) % TWINKLE_FRAMES;
			u32 strength = (t < half ? t : TWINKLE_FRAMES - t) * SUB / half;

			c = mix(c, 0xffffffu, strength * fall[d] / 12u);
		}
		return c;
	}
	for (u32 k = 0; k < WALLPAPER_CLOUDS; k++) {
		s32 cx, cy;
		s64 a = cloud_px(h, CLOUD_HALF_W), b = cloud_px(h, CLOUD_HALF_H);

		cloud_place(w, h, k, frame, &cx, &cy);
		if (x < cx - a || x > cx + a || y < cy - cloud_px(h, CLOUD_TOP) || y > cy + b)
			continue;
		/* The body, and a puff of half its width and most of its height on its top. */
		u32 body = ellipse(x, y, cx, cy, a, b);
		u32 puff = ellipse(x, y, cx - a / 5, cy - b / 2, a / 2, b * 4 / 5 + 1);

		c = mix(c, CLOUD_COLOR, body > puff ? body : puff);
	}
	return c;
}

/* The surge's half width in a w wide picture, in pixels (at least 1). */
static s64 surge_half(u32 w)
{
	s64 v = (s64)w * SURGE_HALF_W / PERMILLE;

	return v > 0 ? v : 1;
}

/* The surge's centre at frame, in half pixels: from wholly before the picture to wholly
 * past it. */
static s64 surge_centre(u32 w, u32 frame)
{
	s64 a = surge_half(w), span = (s64)w + 2 * a;

	return 2 * (span * (frame % SURGE_FRAMES) / SURGE_FRAMES - a);
}

/* The curtains' gain in column x at frame: SUB, and up to SURGE_GAIN more under the
 * surge, falling smoothly to none at its sides, as (1 - t^2)^2. */
static u32 surge_gain(u32 w, u32 x, u32 frame)
{
	s64 a2 = 2 * surge_half(w), d = 2 * (s64)x + 1 - surge_centre(w, frame);

	if (d <= -a2 || d >= a2)
		return SUB;

	s64 t = d * SUB / a2, f = SUB - t * t / SUB;

	return SUB + (u32)(f * f / SUB * SURGE_GAIN / SUB);
}

/* The columns the surge lifts at frame, over the rows the curtains reach (a pixel's
 * margin each way). */
static struct gfx_rect surge_rect(u32 w, u32 h, u32 frame)
{
	s64 a = surge_half(w), c = surge_centre(w, frame) / 2;
	s32 y0 = (s32)((u64)h * SURGE_TOP / PERMILLE) - 1;
	s32 y1 = (s32)((u64)h * SURGE_BOTTOM / PERMILLE) + 2;

	return (struct gfx_rect){(s32)(c - a - 1), y0, (s32)(2 * a + 3), y1 - y0};
}

/* How far the glints have moved on at frame (1/TURN of a turn; 0 at frame 0, which is
 * the still picture). */
static u32 shimmer_at(u32 frame)
{
	return frame % SHIMMER_FRAMES * (TURN / SHIMMER_FRAMES);
}

/* The light's path over the rows from y0 to (not including) y1 of a w x h picture: as
 * wide as at its lowest row, a pixel's margin each side. */
static struct gfx_rect path_rect(const struct look *l, u32 w, u32 h, s32 y0, s32 y1)
{
	s64 half = sea_path_half(h, sea_near(h, sea_depth(h, (u32)(y1 - 1)))) / 2 + 2;
	s64 lx = (s64)w * l->light.x / PERMILLE;

	return (struct gfx_rect){(s32)(lx - half), y0, (s32)(2 * half + 1), y1 - y0};
}

/* The window turn t (taken modulo WINDOW_ALL) changes in a w x h picture of look l: the
 * window's own pixels (the lit or dark part of its cell) nearest a column the turn's
 * hash picks, or an empty rectangle when that column is a gap between towers. */
static struct gfx_rect window_of_turn(const struct look *l, u32 w, u32 h, u32 t)
{
	struct column k;
	u32 v = place_hash(t % WINDOW_ALL, 7919u), x = v % w;
	s32 cw = city_px(h, CITY_WIN_W, 3), ch = city_px(h, CITY_WIN_H, 4);

	if (!l->city)
		return (struct gfx_rect){0, 0, 0, 0};
	column_of(l, w, h, x, SUB, 0, &k);

	s32 cols = (city_px(h, CITY_NEAR_W, 8) * 3 / 4 - cw / 2) / cw;
	s32 rows = ((s32)h - k.near_top - ch) / ch;

	if (k.near_top >= (s32)h || cols <= 0 || rows <= 0)
		return (struct gfx_rect){0, 0, 0, 0};

	/* The window nearest the pick, in its tower's grid. */
	s32 col = k.in_tower < cw / 2 ? 0 : (k.in_tower - cw / 2) / cw;
	s32 row = (s32)((v >> 12) % (u32)rows);

	if (col >= cols)
		col = cols - 1;

	struct gfx_rect r = {(s32)x - k.in_tower + cw / 2 + col * cw, k.near_top + ch + row * ch,
			     cw * 55 / 100, ch * 55 / 100};
	struct column end;

	/* A narrow tower (a gap beside it) may end before its grid does. */
	column_of(l, w, h, (u32)(r.x + r.w - 1), SUB, 0, &end);
	if (end.near_top != k.near_top || end.tower != k.tower)
		return (struct gfx_rect){0, 0, 0, 0};
	return r;
}

/* Whether pixel x, y is inside r. */
static bool in_rect(struct gfx_rect r, s32 x, s32 y)
{
	return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

/* The smallest rectangle holding both a and b. */
static struct gfx_rect join(struct gfx_rect a, struct gfx_rect b)
{
	s32 x0 = a.x < b.x ? a.x : b.x, y0 = a.y < b.y ? a.y : b.y;
	s32 x1 = a.x + a.w > b.x + b.w ? a.x + a.w : b.x + b.w;
	s32 y1 = a.y + a.h > b.y + b.h ? a.y + a.h : b.y + b.h;

	return (struct gfx_rect){x0, y0, x1 - x0, y1 - y0};
}

u32 wallpaper_changes(u32 w, u32 h, u32 look, u32 frame, struct gfx_rect *out)
{
	struct gfx_rect all = {0, 0, (s32)w, (s32)h};
	bool dark = look & 1u;
	u32 n = 0;

	if (!look_of(look) || !size_ok(w, h) || !out)
		return 0;
	frame %= WALLPAPER_FRAMES;

	u32 last = (frame + WALLPAPER_FRAMES - 1) % WALLPAPER_FRAMES;

	if (dark) {
		/* Every star's square: some step of its light each frame. */
		for (u32 k = 0; k < WALLPAPER_TWINKLES; k++)
			out[n++] = gfx_rect_intersect(twinkle_rect(w, h, k), all);
		if (look_of(look)->aurora) {
			/* Where the surge was and where it is: one strip, or two when it starts
			 * again at the left. */
			struct gfx_rect was = surge_rect(w, h, last), now = surge_rect(w, h, frame);

			if (now.x >= was.x && now.x <= was.x + was.w) {
				out[n++] = gfx_rect_intersect(join(was, now), all);
			} else {
				out[n++] = gfx_rect_intersect(was, all);
				out[n++] = gfx_rect_intersect(now, all);
			}
		}
	} else {
		/* Where each cloud was and where it is now, together. */
		for (u32 k = 0; k < WALLPAPER_CLOUDS; k++)
			out[n++] = gfx_rect_intersect(
			    join(cloud_rect(w, h, k, last), cloud_rect(w, h, k, frame)), all);
	}
	if (look_of(look)->city && dark && frame % WINDOW_STEP == 0) {
		/* A turn starts: its window changes, and the one changed WINDOW_TURNS turns
		 * ago changes back. */
		u32 t = frame / WINDOW_STEP;

		out[n++] = gfx_rect_intersect(window_of_turn(look_of(look), w, h, t), all);
		out[n++] = gfx_rect_intersect(
		    window_of_turn(look_of(look), w, h, t + WINDOW_ALL - WINDOW_TURNS), all);
	}
	if (look_of(look)->sea) {
		/* The light's path, from the horizon's row down, in two halves. */
		s32 y0 = (s32)((u64)h * SEA_HORIZON / PERMILLE), mid = y0 + ((s32)h - y0) / 2;

		if (mid > y0)
			out[n++] = gfx_rect_intersect(path_rect(look_of(look), w, h, y0, mid), all);
		out[n++] = gfx_rect_intersect(path_rect(look_of(look), w, h, mid, (s32)h), all);
	}
	/* Parts wholly off the picture (a cloud before or past it) are left out. */
	u32 kept = 0;

	for (u32 i = 0; i < n; i++)
		if (!gfx_rect_empty(out[i]))
			out[kept++] = out[i];
	return kept;
}

bool wallpaper_draw_frame(struct gfx_surface *s, u32 look, struct gfx_rect r, u32 frame)
{
	const struct look *l = look_of(look);
	bool dark = look & 1u;

	if (!l || !s || !s->pixels || s->stride < s->width || !size_ok(s->width, s->height))
		return false;

	frame %= WALLPAPER_FRAMES;
	r = gfx_rect_intersect(r, (struct gfx_rect){0, 0, (s32)s->width, (s32)s->height});

	/* By night, the city's windows changed now: those of the last WINDOW_TURNS turns. */
	struct gfx_rect changed[WINDOW_TURNS];
	u32 nchanged = 0;

	for (u32 i = 0; l->city && dark && i < WINDOW_TURNS; i++) {
		struct gfx_rect wr =
		    window_of_turn(l, s->width, s->height, frame / WINDOW_STEP + WINDOW_ALL - i);

		if (!gfx_rect_empty(gfx_rect_intersect(wr, r)))
			changed[nchanged++] = wr;
	}
	for (s32 x = r.x; x < r.x + r.w; x++) {
		struct column k;

		column_of(l, s->width, s->height, (u32)x,
			  l->aurora ? surge_gain(s->width, (u32)x, frame) : SUB,
			  l->sea ? shimmer_at(frame) : 0, &k);
		for (s32 y = r.y; y < r.y + r.h; y++) {
			u32 c = pixel(l, s->width, s->height, (u32)x, (u32)y, &k);

			for (u32 i = 0; i < nchanged; i++)
				if (in_rect(changed[i], x, y))
					c = c == l->city->lit ? l->city->dark : l->city->lit;
			s->pixels[(usize)y * s->stride + (u32)x] =
			    living(s->width, s->height, dark, frame, x, y, c);
		}
	}
	return true;
}
