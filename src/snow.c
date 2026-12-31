/* Falling snow: ❄ glyphs (U+2744, in DejaVu Sans) in three sizes, each at a
 * random rotation (new one every time it re-enters at the top).
 *
 * Wind: one slant shared by all flakes, up to ±SNOW_DRIFT. It holds for
 * WIND_HOLD_* s, then turns gradually to a new random one. Occasional short,
 * soft gusts (SNOW_GUST) blow the same way.
 * Pile: flakes reaching the bottom settle into a layer of snow that grows
 * gradually: thin below the bar's text and icons (never covering them), in
 * soft drifts up to SNOW_PILE_MAX px where the bar is empty. The drifts lean
 * downwind and slowly shift when the wind has turned.
 * Snowplow: when the drifts are full, the snow rises everywhere (covering the
 * lowest text) until the plow (plow.c) clears it and it all starts over.
 *
 * Per frame only the flakes' small areas are redrawn; the pile's strip is
 * redrawn at most every PILE_REDRAW_S. */
#include "snow.h"
#include "plow.h"
#include "config.h"
#include "settings.h"
#include "lvgl/src/misc/lv_text_private.h"   /* lv_text_encoded_next */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define SNOW_MAX 120
#define FLAKE "\xe2\x9d\x84"   /* ❄ */
#define PI_F 3.14159265f

#define WIND_HOLD_MIN  600.0f  /* s the wind keeps its direction */
#define WIND_HOLD_MAX  1500.0f
#define WIND_TURN_S    15.0f   /* time constant of a turn */

/* pile profile: one height per PILE_COL px */
#define PILE_COL       4
#define PILE_COLS_MAX  1024
#define PILE_SPREAD    7       /* columns either side a landing flake feeds */
#define PILE_REDRAW_S  1.0f
#define PILE_GAP       2       /* px kept free below text and icons */
#define PILE_MARGIN    10      /* ... and beside them */
#define PILE_LOW       36.0f   /* columns with less room than this are "below text" */
#define PILE_SAG       0.55f   /* the surface sags by up to this share there */
#define PILE_GAP_MIN   18      /* columns a gap needs to get a hill */
#define HEAP_W         110     /* px of snow heaped up in front of the plow's blade */
#define HEAP_H         20.0f
#define PILE_LEAN      0.28f   /* how far full wind moves a hill's top downwind (share of its gap) */
#define PILE_FOLLOW_S  240.0f  /* time constant of the drifts following the wind */
#define PILE_SHIFT_S   60.0f   /* ... and of the snow moving into the new shape */
#define PILE_STEEP     0.32f   /* hill height per gap width */

typedef struct {
    lv_obj_t *lbl;
    float x0, y;      /* sway centre, top edge */
    float vy;         /* fall speed, px/s */
    float amp, freq, phase;
    float gust;       /* share of a gust it feels: near flakes more than far */
    float mass;       /* what it adds to the pile, px x columns */
    bool  parked;     /* not falling (snow_share()) */
    int   size;       /* glyph box height */
} Flake;

static Flake      g_f[SNOW_MAX];
static int        g_n, g_shown = SNOW_MAX;   /* flakes, how many of them fall */
static lv_obj_t  *g_layer;
static lv_timer_t *g_timer;
static float      g_t;                       /* animation time, s */

static float g_slant, g_slant_to, g_slant_at;          /* now, target, next change */
static float g_gust_v, g_gust_t0, g_gust_len, g_gust_at;

static lv_draw_buf_t *g_pile_buf;
static lv_obj_t  *g_pile_img;
static float      g_pile[PILE_COLS_MAX];     /* height now */
static float      g_cap[PILE_COLS_MAX];      /* and its limit */
static float      g_vary[PILE_COLS_MAX];     /* 0-1: small irregularities in hills and hollows */
static float      g_blow;                    /* wind the drifts have adapted to, -1..1 */
static float      g_spill;                   /* snow that found its column full */
static enum { DRIFTS, RISING, PLOWING } g_phase;
static float      g_rise, g_rise_len;        /* s since the drifts were full, s until it covers all */
static float      g_wait;                    /* extra s until the plow, after catching up */
static time_t     g_off_at;                  /* display went off, 0 = not off */
static float      g_blade;                   /* x of the plow's blade */
static int        g_dir;                     /* its direction */
static int        g_cols, g_pile_max;
static float      g_pile_drawn;
static bool       g_pile_dirty;
static lv_obj_t  *g_bar;

static float frand(float lo, float hi) { return lo + (hi - lo) * (float)rand() / (float)RAND_MAX; }

/* ── wind ──────────────────────────────────────────────────────────────── */

/* A clear breeze (35-100 % of SNOW_DRIFT) from a random side. */
static float new_slant(void) {
    float r = fabsf((float)CFG_I(SNOW_DRIFT)) / 100.0f;
    return r * frand(0.35f, 1.0f) * (rand() % 2 ? 1.0f : -1.0f);
}

/* Advance the wind by dt; returns the current gust speed in px/s. */
static float wind_step(float dt) {
    if (g_t >= g_slant_at) {
        g_slant_to = new_slant();
        g_slant_at = g_t + frand(WIND_HOLD_MIN, WIND_HOLD_MAX);
    }
    g_slant += (g_slant_to - g_slant) * dt / WIND_TURN_S;

    if (g_t >= g_gust_at) {
        float peak = fabsf((float)CFG_I(SNOW_GUST));
        g_gust_v   = frand(0.4f, 1.0f) * peak * (g_slant < 0 ? -1.0f : 1.0f);
        g_gust_t0  = g_t;
        g_gust_len = frand(2.5f, 5.0f);
        g_gust_at  = g_t + g_gust_len + frand(15, 60);
    }
    float p = g_gust_len > 0 ? (g_t - g_gust_t0) / g_gust_len : 1.0f;
    if (p >= 1.0f) return 0;
    float s = sinf(PI_F * p);
    return g_gust_v * s * s;                            /* swells and fades softly */
}

/* ── pile ──────────────────────────────────────────────────────────────── */

static float pile_at(float x) {
    int c = (int)(x / PILE_COL);
    return c >= 0 && c < g_cols ? g_pile[c] : 0;
}

static void pile_put(int c, float mass) {
    if (g_phase != DRIFTS) return;           /* rising: grows evenly; plowing: stays clear */
    for (int k = -PILE_SPREAD; k <= PILE_SPREAD; k++) {
        int i = c + k;
        if (i < 0 || i >= g_cols) continue;
        /* raised cosine, weights sum to 1 */
        float add = mass * (1.0f + cosf(PI_F * (float)k / (PILE_SPREAD + 1))) / (2.0f * (PILE_SPREAD + 1));
        float room = LV_MAX(0.0f, g_cap[i] - g_pile[i]);
        if (add > room) { g_spill += add - room; add = room; }
        g_pile[i] += add;
    }
    g_pile_dirty = true;
}

static void pile_add(float x, float mass) {
    if (!g_pile_buf || x < 0) return;
    int c = (int)(x / PILE_COL);
    if (c >= g_cols) return;
    pile_put(c, mass * (float)CFG_I(SNOW_PILE_RATE) / 100.0f);
    /* what didn't fit is blown on to somewhere with room left */
    for (int n = 0; n < 8 && g_spill > 0; n++) {
        int r = rand() % g_cols;
        if (g_cap[r] - g_pile[r] < 0.5f) continue;
        float m = g_spill;
        g_spill = 0;
        pile_put(r, m);
        break;
    }
    g_spill = LV_MIN(g_spill, 5.0f);         /* everything full: drop the rest */
}

/* Lower the free height over the columns a label's text covers. Uses the
 * glyphs' real extent, not the label box (fixed widths, font descent). */
static void cap_label(lv_obj_t *l) {
    const char *txt = lv_label_get_text(l);
    if (!txt[0]) return;
    const lv_font_t *font = lv_obj_get_style_text_font(l, LV_PART_MAIN);
    int32_t below = INT32_MIN;               /* lowest glyph edge, px below the baseline */
    uint32_t ofs = 0, cp, chars = 0;
    while ((cp = lv_text_encoded_next(txt, &ofs)) != 0) {
        lv_font_glyph_dsc_t g;
        chars++;
        if (lv_font_get_glyph_dsc(font, &g, cp, 0) && g.box_h) below = LV_MAX(below, -g.ofs_y);
    }
    if (below == INT32_MIN) return;
    lv_area_t a;
    lv_point_t p0, p1;
    lv_obj_get_coords(l, &a);
    lv_label_get_letter_pos(l, 0, &p0);
    lv_label_get_letter_pos(l, chars, &p1);
    int32_t bottom = a.y1 + p0.y + font->line_height - font->base_line + below;
    float room = LV_MAX(0.0f, (float)(lv_display_get_vertical_resolution(NULL) - bottom - PILE_GAP));
    int c0 = LV_MAX(0, (a.x1 + p0.x - PILE_MARGIN) / PILE_COL);
    int c1 = LV_MIN(g_cols - 1, (a.x1 + p1.x + PILE_MARGIN) / PILE_COL);
    for (int i = c0; i <= c1; i++) g_cap[i] = LV_MIN(g_cap[i], room);
}

static void cap_walk(lv_obj_t *o) {
    if (lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) return;
    if (lv_obj_check_type(o, &lv_label_class)) cap_label(o);
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++) cap_walk(lv_obj_get_child(o, (int32_t)i));
}

/* Turn the free height (steps: low below text, high beside it) in g_cap into
 * a natural surface that never exceeds it: one soft hill per gap, and hollows
 * sagging between them below the text. */
static void pile_shape(void) {
    static float lim[PILE_COLS_MAX], base[PILE_COLS_MAX];
    memcpy(lim, g_cap, sizeof(lim));
    for (int i = 0; i < g_cols;) {                       /* too narrow for a hill: no gap */
        int e = i;
        while (e < g_cols && lim[e] >= PILE_LOW) e++;
        if (e > i && e - i < PILE_GAP_MIN) {
            float l = LV_MIN(i > 0 ? lim[i - 1] : PILE_LOW, e < g_cols ? lim[e] : PILE_LOW);
            for (int c = i; c < e; c++) lim[c] = LV_MIN(l, PILE_LOW - 1.0f);
        }
        i = LV_MAX(e, i + 1);
    }

    /* base: the low limits, bridged straight across the gaps */
    for (int i = 0; i < g_cols;) {
        if (lim[i] < PILE_LOW) { base[i] = lim[i]; i++; continue; }
        int e = i;
        while (e < g_cols && lim[e] >= PILE_LOW) e++;
        float l = i > 0 ? lim[i - 1] : e < g_cols ? lim[e] : PILE_LOW;
        float r = e < g_cols ? lim[e] : l;
        for (int c = i; c < e; c++) base[c] = l + (r - l) * ((float)(c - i) + 0.5f) / (float)(e - i);
        i = e;
    }
    /* smooth its steps without exceeding it: minimum over ±R, then average */
    enum { R = 8 };
    static float ero[PILE_COLS_MAX];
    for (int i = 0; i < g_cols; i++) {
        ero[i] = base[i];
        for (int k = LV_MAX(0, i - R); k <= LV_MIN(g_cols - 1, i + R); k++) ero[i] = LV_MIN(ero[i], base[k]);
    }
    for (int i = 0; i < g_cols; i++) {
        float sum = 0, wsum = 0;
        for (int k = LV_MAX(0, i - R); k <= LV_MIN(g_cols - 1, i + R); k++) {
            float w = 1.0f + cosf(PI_F * (float)(k - i) / (float)(R + 1));
            sum += w * ero[k];
            wsum += w;
        }
        g_cap[i] = 0.75f * sum / wsum;                   /* room for rounding the joints below */
    }
    for (int i = 0; i < g_cols;) {
        bool gap = lim[i] >= PILE_LOW;
        int e = i;
        while (e < g_cols && (lim[e] >= PILE_LOW) == gap) e++;
        float len = (float)(e - i);
        /* hill tops lean downwind; the hollow is deepest close behind them */
        float mid = 0.44f + 0.12f * g_vary[i] + g_blow * (gap ? PILE_LEAN : -PILE_LEAN * 0.8f);
        mid = LV_CLAMP(0.15f, mid, 0.85f);
        /* half wave: 0 at both ends, 1 at mid; hills and hollows meet at a
         * slant, so the surface runs through without steps */
        #define BUMP(c) sinf(0.5f * PI_F * (((c) - i + 0.5f) / len < mid ? \
                        ((c) - i + 0.5f) / len / mid : (1.0f - ((c) - i + 0.5f) / len) / (1.0f - mid)))
        if (gap) {                                       /* hill, as high as fits */
            float hill = PILE_STEEP * len * PILE_COL;
            for (int c = i; c < e; c++) {
                float b = BUMP(c);
                if (b > 0.02f) hill = LV_MIN(hill, (lim[c] - g_cap[c]) / b);
            }
            for (int c = i; c < e; c++) g_cap[c] += hill * BUMP(c);
        } else {                                         /* hollow */
            float sag = PILE_SAG * LV_MIN(1.0f, len / 25.0f);
            for (int c = i; c < e; c++) g_cap[c] *= 1.0f - sag * BUMP(c);
        }
        #undef BUMP
        i = e;
    }
    /* round what's left of the joints; only ever lowers the surface */
    for (int i = 0; i < g_cols; i++) {
        float sum = 0;
        int n = 0;
        for (int k = LV_MAX(0, i - R); k <= LV_MIN(g_cols - 1, i + R); k++, n++) sum += g_cap[k];
        ero[i] = sum / (float)n;
    }
    /* Rounding can lift a steep foot above the limit: take the excess off
     * softly around it, not as a notch. */
    for (int i = 0; i < g_cols; i++) {
        float cut = 0;
        for (int k = LV_MAX(0, i - 2 * R); k <= LV_MIN(g_cols - 1, i + 2 * R); k++) {
            float over = ero[k] - lim[k];
            if (over > 0) cut = LV_MAX(cut, over * 0.5f * (1.0f + cosf(PI_F * (float)(k - i) / (float)(2 * R + 1))));
        }
        g_cap[i] = LV_CLAMP(0.0f, ero[i] - cut, lim[i]);
    }
}

/* Height limits from what the bar shows right now, shaped by the wind. */
static void pile_caps(void) {
    float top = (float)g_pile_max;
    if (g_bar) top = LV_MIN(top, (float)lv_obj_get_height(g_bar) - 4.0f);
    for (int i = 0; i < g_cols; i++) g_cap[i] = LV_MAX(0.0f, top);
    if (g_bar) cap_walk(g_bar);
    pile_shape();
}

static void start_rising(void) {
    g_phase = RISING;
    g_rise = g_wait = 0;
    g_rise_len = 60.0f * (float)LV_MAX(1, CFG_I(SNOW_BURY_MIN)) * frand(0.85f, 1.15f);
}

/* Let the pile follow bar and wind for dt seconds. Snow above a limit goes at
 * once, so changed text is never covered; otherwise the snow only moves: its
 * total stays, unless there's no room left for it. */
static void pile_step(float dt) {
    float r = fabsf((float)CFG_I(SNOW_DRIFT)) / 100.0f;
    float w = r > 0 ? LV_CLAMP(-1.0f, g_slant / r, 1.0f) : 0;
    g_blow += (w - g_blow) * LV_MIN(1.0f, dt / PILE_FOLLOW_S);
    if (g_phase == PLOWING) return;
    pile_caps();

    if (g_phase == RISING) {
        /* from the drifts' shape to a rolling blanket over everything */
        g_rise += dt;
        float p = LV_MIN(1.0f, g_rise / g_rise_len);
        float top = (float)CFG_I(SNOW_BURY);
        if (g_bar) top = LV_MIN(top, (float)lv_obj_get_height(g_bar) - 4.0f);
        for (int i = 0; i < g_cols; i++) {
            float to = top * (0.88f + 0.12f * g_vary[i]);
            float h = g_cap[i] + LV_MAX(0.0f, to - g_cap[i]) * p;
            g_pile[i] += (h - g_pile[i]) * LV_MIN(1.0f, dt / 20.0f);
        }
        g_pile_dirty = true;
        if (p >= 1.0f && (g_wait -= dt) <= 0) {
            g_phase = PLOWING;
            g_dir = rand() % 2 ? 1 : -1;
            g_blade = g_dir > 0 ? -400.0f : (float)lv_display_get_horizontal_resolution(NULL) + 400.0f;
            plow_start(g_dir);
        }
        return;
    }

    float snow = 0, room = 0, moved = 0;
    for (int i = 0; i < g_cols; i++) { snow += g_pile[i]; room += g_cap[i]; }
    if (room <= 0 || snow <= 0) return;
    if (snow >= 0.995f * room && CFG_I(SNOW_BURY) > 0) {
        start_rising();
    }
    float fill = LV_MIN(1.0f, snow / room), k = LV_MIN(1.0f, dt / PILE_SHIFT_S);
    float left = snow, space = 0;
    for (int i = 0; i < g_cols; i++) {
        float h = g_pile[i] + (g_cap[i] * fill - g_pile[i]) * k;
        h = LV_MIN(h, g_cap[i]);
        moved = LV_MAX(moved, fabsf(h - g_pile[i]));
        g_pile[i] = h;
        left -= h;
        space += g_cap[i] - h;
    }
    if (left > 0 && space > 0) {              /* cut off above: spread over the free room */
        float f = LV_MIN(1.0f, left / space);
        for (int i = 0; i < g_cols; i++) g_pile[i] += (g_cap[i] - g_pile[i]) * f;
    }
    if (moved > 0.01f) g_pile_dirty = true;
}

/* Snow height at x with what the plow does to it: heaped up in front of the
 * blade, filling its hollow and rolling over in a curve at its top. */
static float plowed(float x, float ht) {
    if (g_phase != PLOWING) return ht;
    float depth, top, d = (x - g_blade) * (float)g_dir;
    plow_blade(&depth, &top);
    if (d < 0 || d > depth + HEAP_W) return ht;
    float room = LV_MIN(1.0f, ht / 20.0f);                      /* needs snow to push */
    float u = LV_MAX(0.0f, d - depth * 0.6f) / (depth * 0.4f + HEAP_W);
    ht += HEAP_H * room * 0.5f * (1.0f + cosf(PI_F * u));
    if (d < depth && ht > top) {
        float r = 1.0f - d / depth;
        ht = top + (ht - top) * sqrtf(1.0f - r * r);
    }
    return ht;
}

static void pile_draw_range(int32_t x0, int32_t x1) {
    int32_t w = g_pile_buf->header.w, h = g_pile_buf->header.h;
    x0 = LV_MAX(0, x0);
    x1 = LV_MIN(w - 1, x1);
    if (x0 > x1) return;
    for (int32_t x = x0; x <= x1; x++) {
        /* height between column centres, edge pixel anti-aliased */
        float fc = ((float)x + 0.5f) / PILE_COL - 0.5f;
        int c = LV_CLAMP(0, (int)fc, g_cols - 1), n = LV_MIN(c + 1, g_cols - 1);
        float t = LV_CLAMP(0.0f, fc - (float)c, 1.0f);
        float ht = plowed((float)x, g_pile[c] * (1.0f - t) + g_pile[n] * t);
        for (int32_t y = 0; y < h; y++) {
            uint8_t *px = (uint8_t *)g_pile_buf->data + y * g_pile_buf->header.stride + 4 * x;
            float a = LV_CLAMP(0.0f, ht - (float)(h - 1 - y), 1.0f);
            px[0] = 0xfa; px[1] = 0xf4; px[2] = 0xee;    /* b, g, r: snow white */
            px[3] = (uint8_t)(a * 255.0f);
        }
    }
    lv_area_t a;
    lv_obj_get_coords(g_pile_img, &a);
    a.x2 = a.x1 + x1;
    a.x1 += x0;
    lv_obj_invalidate_area(g_pile_img, &a);
}

static void pile_draw(void) {
    pile_draw_range(0, g_pile_buf->header.w - 1);
    g_pile_dirty = false;
    g_pile_drawn = g_t;
}

/* The plow has moved to `blade`: leave a thin uneven rest behind it. */
static void pile_plow(float blade) {
    float from = g_blade, depth, top;
    plow_blade(&depth, &top);
    g_blade = blade;
    for (int i = 0; i < g_cols; i++) {
        float x = ((float)i + 0.5f) * PILE_COL;
        if ((x - from) * (float)g_dir < -PILE_COL || (x - blade) * (float)g_dir > 0) continue;
        g_pile[i] = LV_MIN(g_pile[i], 3.0f + 3.0f * g_vary[i] + frand(0, 0.8f));
    }
    float lo = LV_MIN(from, blade) - (g_dir < 0 ? HEAP_W + depth : 2 * PILE_COL);
    float hi = LV_MAX(from, blade) + (g_dir > 0 ? HEAP_W + depth : 2 * PILE_COL);
    pile_draw_range((int32_t)lo - 2, (int32_t)hi + 2);
}

static void pile_init(int32_t w) {
    g_pile_max = (int)CFG_I(SNOW_PILE_MAX);
    if (g_pile_max <= 0) return;
    g_cols = LV_MIN((w + PILE_COL - 1) / PILE_COL, PILE_COLS_MAX);
    int32_t strip = LV_MAX(g_pile_max, (int32_t)CFG_I(SNOW_BURY)) + (int32_t)HEAP_H + 4;
    g_pile_buf = lv_draw_buf_create(w, strip, LV_COLOR_FORMAT_ARGB8888, LV_STRIDE_AUTO);
    if (!g_pile_buf) return;
    float p1 = frand(0, 2 * PI_F), p2 = frand(0, 2 * PI_F);
    for (int i = 0; i < g_cols; i++) {
        float u = (float)i / (float)g_cols * 2 * PI_F;
        g_vary[i] = 0.5f + 0.3f * sinf(5 * u + p1) + 0.2f * sinf(11 * u + p2);
    }
    pile_caps();
    g_pile_img = lv_image_create(g_layer);
    lv_image_set_src(g_pile_img, g_pile_buf);
    lv_obj_align(g_pile_img, LV_ALIGN_BOTTOM_LEFT, 0, 0);
    pile_draw();
}

/* ── flakes ────────────────────────────────────────────────────────────── */

/* Even over the whole width: flakes leaving a side wrap to the other, so
 * coverage stays uniform whatever the wind does. */
static void respawn(Flake *f, int32_t w, bool anywhere) {
    f->x0 = frand(0, (float)w);
    f->y = anywhere ? frand(-(float)f->size, (float)lv_display_get_vertical_resolution(NULL))
                    : -(float)f->size;
    /* random orientation for each new flake; ❄ is 6-fold symmetric, so
     * 0-60° covers every look (rotation is in 0.1° units) */
    lv_obj_set_style_transform_rotation(f->lbl, (int32_t)frand(0, 600), 0);
}

static void tick(lv_timer_t *t) {
    (void)t;
    float dt = (float)CFG_I(SNOW_FRAME_MS) / 1000.0f;
    int32_t w = lv_display_get_horizontal_resolution(NULL);
    int32_t h = lv_display_get_vertical_resolution(NULL);
    g_t += dt;
    float gust = wind_step(dt);
    if (g_phase == PLOWING) {
        float blade = g_blade;
        bool on = plow_step(dt, &blade);
        pile_plow(blade);
        if (!on) { g_phase = DRIFTS; g_pile_dirty = true; }
    }
    for (int i = 0; i < g_n; i++) {
        Flake *f = &g_f[i];
        if (f->parked) {
            if (i >= g_shown) continue;
            f->parked = false;                          /* back, but not all at once */
            respawn(f, w, false);
            f->y -= frand(0, (float)h);
            lv_obj_remove_flag(f->lbl, LV_OBJ_FLAG_HIDDEN);
        }
        f->y  += f->vy * dt;
        f->x0 += (f->vy * g_slant + gust * f->gust) * dt;
        if (f->x0 > w + 40)  f->x0 -= (float)w + 80;   /* wrap sideways */
        if (f->x0 < -40)     f->x0 += (float)w + 80;
        float x  = f->x0 + f->amp * sinf(f->phase + g_t * f->freq);
        float cx = x + 0.4f * (float)f->size, cy = f->y + 0.5f * (float)f->size;   /* glyph centre */
        if (cy >= (float)h - pile_at(cx)) {             /* landed */
            pile_add(cx, f->mass);
            if (i >= g_shown) {
                f->parked = true;
                lv_obj_add_flag(f->lbl, LV_OBJ_FLAG_HIDDEN);
                continue;
            }
            respawn(f, w, false);
            x = f->x0 + f->amp * sinf(f->phase + g_t * f->freq);
        }
        lv_obj_set_pos(f->lbl, (int32_t)x, (int32_t)f->y);
    }
    if (g_pile_buf && g_t - g_pile_drawn >= PILE_REDRAW_S) {
        pile_step(g_t - g_pile_drawn);
        g_pile_drawn = g_t;
        if (g_pile_dirty && g_phase != PLOWING) pile_draw();
    }
}

void snow_init(lv_font_t *small, lv_font_t *medium, lv_font_t *large) {
    srand((unsigned)time(NULL));        /* else every restart repeats the same weather */
    g_layer = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(g_layer);
    lv_obj_set_size(g_layer, LV_PCT(100), LV_PCT(100));
    lv_obj_remove_flag(g_layer, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(g_layer, LV_OBJ_FLAG_HIDDEN);

    int32_t w = lv_display_get_horizontal_resolution(NULL);
    pile_init(w);                       /* first children: flakes fall in front of them */
    if (g_pile_buf) plow_init(g_layer);
    g_gust_at = frand(8, 30);
    g_slant = g_slant_to = new_slant();
    g_slant_at = frand(WIND_HOLD_MIN, WIND_HOLD_MAX);

    g_n = CFG_I(SNOW_FLAKES);
    if (g_n > SNOW_MAX) g_n = SNOW_MAX;
    if (g_n < 0) g_n = 0;
    for (int i = 0; i < g_n; i++) {
        Flake *f = &g_f[i];
        /* ~half small and slow (far away), fewer large and faster (near) */
        int k = i % 6;
        lv_font_t *font = k < 3 ? small : (k < 5 ? medium : large);
        lv_opa_t opa = k < 3 ? LV_OPA_50 : (k < 5 ? LV_OPA_70 : LV_OPA_90);
        f->vy   = k < 3 ? frand(35, 55) : (k < 5 ? frand(55, 80) : frand(80, 110));
        f->gust = k < 3 ? 0.5f : (k < 5 ? 0.75f : 1.0f);
        f->mass = k < 3 ? 0.5f : (k < 5 ? 0.9f : 1.4f);
        f->amp = frand(8, 30);
        f->freq = frand(0.4f, 1.0f);
        f->phase = frand(0, 6.283f);
        f->size = lv_font_get_line_height(font);
        f->lbl = lv_label_create(g_layer);
        lv_label_set_text(f->lbl, FLAKE);
        lv_obj_set_style_text_font(f->lbl, font, 0);
        lv_obj_set_style_text_color(f->lbl, lv_color_white(), 0);
        lv_obj_set_style_text_opa(f->lbl, opa, 0);
        lv_obj_set_style_transform_pivot_x(f->lbl, LV_PCT(50), 0);   /* rotate about the centre */
        lv_obj_set_style_transform_pivot_y(f->lbl, LV_PCT(50), 0);
        respawn(f, w, true);
        lv_obj_set_pos(f->lbl, (int32_t)f->x0, (int32_t)f->y);
    }
}

void snow_set_bar(lv_obj_t *bar) { g_bar = bar; }

void snow_share(int percent) { g_shown = g_n * LV_CLAMP(0, percent, 100) / 100; }

/* The display was off for `off` seconds (or: start with that much snow): let wind and pile get to where they
 * would be, except that the snowplow waits for the display. */
static void catch_up(float off) {
    if (!g_pile_buf || off < 5.0f) return;
    if (g_t + off >= g_slant_at) {
        g_slant = g_slant_to = new_slant();
        g_slant_at = g_t + frand(0.2f, 1.0f) * WIND_HOLD_MIN;
    } else g_slant_at -= off;
    if (g_phase == PLOWING) {                 /* that pass is long over */
        plow_stop();
        g_phase = DRIFTS;
        for (int i = 0; i < g_cols; i++) g_pile[i] = LV_MIN(g_pile[i], 3.0f + 3.0f * g_vary[i]);
    }
    if (g_phase == DRIFTS) {
        /* what the flakes would have brought down */
        float h = (float)lv_display_get_vertical_resolution(NULL), per_s = 0;
        for (int i = 0; i < LV_MIN(g_n, g_shown); i++) per_s += g_f[i].mass * g_f[i].vy / h;
        per_s *= (float)CFG_I(SNOW_PILE_RATE) / 100.0f;
        pile_step(off);                       /* shape for the present wind and bar */
        float snow = 0, room = 0;
        for (int i = 0; i < g_cols; i++) { snow += g_pile[i]; room += g_cap[i]; }
        if (g_phase == DRIFTS && room > 0) {
            float need = room - snow;
            float fill = LV_MIN(1.0f, (snow + per_s * off) / room);
            for (int i = 0; i < g_cols; i++) g_pile[i] = LV_MAX(g_pile[i], g_cap[i] * fill);
            off = fill >= 1.0f && per_s > 0 ? off - need / per_s : 0;
            if (fill >= 1.0f && CFG_I(SNOW_BURY) > 0) start_rising();
        }
    }
    if (g_phase == RISING && off > 0) {
        bool full = g_rise + off >= g_rise_len;
        g_wait = full ? 1e9f : 0;             /* no plow from the step below */
        pile_step(off);
        g_wait = full ? frand(60, 300) : 0;   /* it's all white: the plow comes soon */
    }
    pile_draw();
}

void snow_set(bool wanted, bool screen_on) {
    if (!g_layer) return;
    bool on = wanted && screen_on, running = g_timer != NULL;
    if (!wanted && g_pile_buf && (running || g_off_at)) {       /* season over */
        plow_stop();
        g_phase = DRIFTS;
        memset(g_pile, 0, sizeof(g_pile));
        g_off_at = 0;
        pile_draw();
    }
    if (on == running) return;
    if (on) {
        if (g_off_at) {
            double off = difftime(time(NULL), g_off_at);
            g_off_at = 0;
            catch_up((float)LV_CLAMP(0.0, off, 86400.0));
        } else catch_up(60.0f * (float)LV_CLAMP(0, CFG_I(SNOW_START_MIN), 1440));
        lv_obj_remove_flag(g_layer, LV_OBJ_FLAG_HIDDEN);
        g_timer = lv_timer_create(tick, CFG_I(SNOW_FRAME_MS), NULL);
    } else {
        lv_timer_delete(g_timer);
        g_timer = NULL;
        lv_obj_add_flag(g_layer, LV_OBJ_FLAG_HIDDEN);
        if (wanted) g_off_at = time(NULL);
    }
}
