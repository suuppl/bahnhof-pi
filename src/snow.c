/* Falling snow: ❄ glyphs (U+2744, in DejaVu Sans) in three sizes, each at a
 * random rotation (new one every time it re-enters at the top).
 *
 * Wind: one slant shared by all flakes that wanders slowly between
 * ±SNOW_DRIFT, plus occasional short, soft gusts (SNOW_GUST).
 * Pile: flakes reaching the bottom settle into a layer of snow that grows
 * gradually: thin below the bar's text and icons (never covering them), in
 * soft drifts up to SNOW_PILE_MAX px where the bar is empty.
 *
 * Per frame only the flakes' small areas are redrawn; the pile's strip is
 * redrawn at most every PILE_REDRAW_S. */
#include "snow.h"
#include "config.h"
#include "settings.h"
#include "lvgl/src/misc/lv_text_private.h"   /* lv_text_encoded_next */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define SNOW_MAX 120
#define FLAKE "\xe2\x9d\x84"   /* ❄ */
#define PI_F 3.14159265f

/* pile profile: one height per PILE_COL px */
#define PILE_COL       4
#define PILE_COLS_MAX  1024
#define PILE_SPREAD    7       /* columns either side a landing flake feeds */
#define PILE_REDRAW_S  1.0f
#define PILE_GAP       2       /* px kept free below text and icons */
#define PILE_MARGIN    14      /* ... and beside them */
#define PILE_SLOPE     0.45f   /* steepest drift, px per px */

typedef struct {
    lv_obj_t *lbl;
    float x0, y;      /* sway centre, top edge */
    float vy;         /* fall speed, px/s */
    float amp, freq, phase;
    float gust;       /* share of a gust it feels: near flakes more than far */
    float mass;       /* what it adds to the pile, px x columns */
    int   size;       /* glyph box height */
} Flake;

static Flake      g_f[SNOW_MAX];
static int        g_n;
static lv_obj_t  *g_layer;
static lv_timer_t *g_timer;
static float      g_t;                       /* animation time, s */

static float g_slant, g_slant_to, g_slant_at;          /* now, target, next change */
static float g_gust_v, g_gust_t0, g_gust_len, g_gust_at;

static lv_draw_buf_t *g_pile_buf;
static lv_obj_t  *g_pile_img;
static float      g_pile[PILE_COLS_MAX];     /* height now */
static float      g_cap[PILE_COLS_MAX];      /* and its limit */
static float      g_roll[PILE_COLS_MAX];     /* 0.6-1: rolling surface */
static float      g_spill;                   /* snow that found its column full */
static int        g_cols, g_pile_max;
static float      g_pile_drawn;
static bool       g_pile_dirty;
static lv_obj_t  *g_bar;

static float frand(float lo, float hi) { return lo + (hi - lo) * (float)rand() / (float)RAND_MAX; }

/* ── wind ──────────────────────────────────────────────────────────────── */

/* Advance the wind by dt; returns the current gust speed in px/s. */
static float wind_step(float dt) {
    if (g_t >= g_slant_at) {
        float r = fabsf((float)CFG_I(SNOW_DRIFT)) / 100.0f;
        g_slant_to = frand(-r, r);
        g_slant_at = g_t + frand(20, 60);
    }
    g_slant += (g_slant_to - g_slant) * dt / 8.0f;      /* eases over, ~8 s */

    if (g_t >= g_gust_at) {
        float peak = fabsf((float)CFG_I(SNOW_GUST));
        g_gust_v   = frand(0.4f, 1.0f) * peak * (rand() % 2 ? 1.0f : -1.0f);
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

/* Height limits from what the bar shows right now; snow above a new limit
 * goes at once, so changed text is never covered. */
static void pile_caps(void) {
    float top = (float)g_pile_max;
    if (g_bar) top = LV_MIN(top, (float)lv_obj_get_height(g_bar) - 4.0f);
    for (int i = 0; i < g_cols; i++) g_cap[i] = LV_MAX(0.0f, top);
    if (g_bar) cap_walk(g_bar);
    for (int i = 0; i < g_cols; i++) g_cap[i] *= g_roll[i];
    /* slopes instead of walls beside the text */
    const float d = PILE_SLOPE * PILE_COL;
    for (int i = 1; i < g_cols; i++)      g_cap[i] = LV_MIN(g_cap[i], g_cap[i - 1] + d);
    for (int i = g_cols - 2; i >= 0; i--) g_cap[i] = LV_MIN(g_cap[i], g_cap[i + 1] + d);
    /* round the drifts' shoulders; only ever lowers a limit */
    static float avg[PILE_COLS_MAX];
    for (int i = 0; i < g_cols; i++) {
        float sum = 0;
        int n = 0;
        for (int k = LV_MAX(0, i - 12); k <= LV_MIN(g_cols - 1, i + 12); k++, n++) sum += g_cap[k];
        avg[i] = sum / (float)n;
    }
    for (int i = 0; i < g_cols; i++) {
        g_cap[i] = LV_MIN(g_cap[i], avg[i]);
        if (g_pile[i] > g_cap[i]) { g_pile[i] = g_cap[i]; g_pile_dirty = true; }
    }
}

static void pile_draw(void) {
    int32_t w = g_pile_buf->header.w, h = g_pile_buf->header.h;
    for (int32_t y = 0; y < h; y++) {
        uint8_t *px = (uint8_t *)g_pile_buf->data + y * g_pile_buf->header.stride;
        for (int32_t x = 0; x < w; x++, px += 4) {
            /* height between column centres, edge pixel anti-aliased */
            float fc = ((float)x + 0.5f) / PILE_COL - 0.5f;
            int c = LV_CLAMP(0, (int)fc, g_cols - 1), n = LV_MIN(c + 1, g_cols - 1);
            float t = LV_CLAMP(0.0f, fc - (float)c, 1.0f);
            float ht = g_pile[c] * (1.0f - t) + g_pile[n] * t;
            float a = LV_CLAMP(0.0f, ht - (float)(h - 1 - y), 1.0f);
            px[0] = 0xfa; px[1] = 0xf4; px[2] = 0xee;    /* b, g, r: snow white */
            px[3] = (uint8_t)(a * 235.0f);
        }
    }
    lv_obj_invalidate(g_pile_img);
    g_pile_dirty = false;
    g_pile_drawn = g_t;
}

static void pile_init(int32_t w) {
    g_pile_max = (int)CFG_I(SNOW_PILE_MAX);
    if (g_pile_max <= 0) return;
    g_cols = LV_MIN((w + PILE_COL - 1) / PILE_COL, PILE_COLS_MAX);
    g_pile_buf = lv_draw_buf_create(w, g_pile_max, LV_COLOR_FORMAT_ARGB8888, LV_STRIDE_AUTO);
    if (!g_pile_buf) return;
    /* gently rolling surface (60-100 % of the limit) */
    float p1 = frand(0, 2 * PI_F), p2 = frand(0, 2 * PI_F);
    for (int i = 0; i < g_cols; i++) {
        float u = (float)i / (float)g_cols * 2 * PI_F;
        g_roll[i] = 0.8f + 0.12f * sinf(3 * u + p1) + 0.08f * sinf(7 * u + p2);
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
    for (int i = 0; i < g_n; i++) {
        Flake *f = &g_f[i];
        f->y  += f->vy * dt;
        f->x0 += (f->vy * g_slant + gust * f->gust) * dt;
        if (f->x0 > w + 40)  f->x0 -= (float)w + 80;   /* wrap sideways */
        if (f->x0 < -40)     f->x0 += (float)w + 80;
        float x  = f->x0 + f->amp * sinf(f->phase + g_t * f->freq);
        float cx = x + 0.4f * (float)f->size, cy = f->y + 0.5f * (float)f->size;   /* glyph centre */
        if (cy >= (float)h - pile_at(cx)) {             /* landed */
            pile_add(cx, f->mass);
            respawn(f, w, false);
            x = f->x0 + f->amp * sinf(f->phase + g_t * f->freq);
        }
        lv_obj_set_pos(f->lbl, (int32_t)x, (int32_t)f->y);
    }
    if (g_pile_buf && g_t - g_pile_drawn >= PILE_REDRAW_S) {
        pile_caps();
        g_pile_drawn = g_t;
        if (g_pile_dirty) pile_draw();
    }
}

void snow_init(lv_font_t *small, lv_font_t *medium, lv_font_t *large) {
    g_layer = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(g_layer);
    lv_obj_set_size(g_layer, LV_PCT(100), LV_PCT(100));
    lv_obj_remove_flag(g_layer, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(g_layer, LV_OBJ_FLAG_HIDDEN);

    int32_t w = lv_display_get_horizontal_resolution(NULL);
    pile_init(w);                       /* first child: flakes fall in front of it */
    g_gust_at = frand(8, 30);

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

void snow_set(bool on) {
    if (!g_layer) return;
    bool running = g_timer != NULL;
    if (on == running) return;
    if (on) {
        lv_obj_remove_flag(g_layer, LV_OBJ_FLAG_HIDDEN);
        g_timer = lv_timer_create(tick, CFG_I(SNOW_FRAME_MS), NULL);
    } else {
        lv_timer_delete(g_timer);
        g_timer = NULL;
        lv_obj_add_flag(g_layer, LV_OBJ_FLAG_HIDDEN);
    }
}
