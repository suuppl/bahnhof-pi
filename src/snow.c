/* Falling snow: ❄ glyphs (U+2744, in DejaVu Sans) in three sizes, each at a
 * random rotation (new one every time it re-enters at the top), drifting
 * down on a slanted path (SNOW_DRIFT: sideways speed in % of the fall
 * speed, + = to the right) with a slight sway; a flake leaving the bottom
 * re-enters at the top at a random x, one leaving a side wraps to the other.
 * Only the flakes' small areas are redrawn per frame. */
#include "snow.h"
#include "config.h"
#include "settings.h"
#include <math.h>
#include <stdlib.h>

#define SNOW_MAX 120
#define FLAKE "\xe2\x9d\x84"   /* ❄ */

typedef struct {
    lv_obj_t *lbl;
    float x0, y;      /* sway centre, top edge */
    float vy, vx;     /* px/s: fall speed, sideways drift */
    float amp, freq, phase;
    int   size;       /* glyph box height, for wrap-around */
} Flake;

static Flake      g_f[SNOW_MAX];
static int        g_n;
static lv_obj_t  *g_layer;
static lv_timer_t *g_timer;
static float      g_t;

static float frand(float lo, float hi) { return lo + (hi - lo) * (float)rand() / (float)RAND_MAX; }

static void respawn(Flake *f, int32_t w, bool anywhere) {
    /* start upwind of the screen too, so the slanted paths cover it evenly */
    int32_t h = lv_display_get_vertical_resolution(NULL);
    float up = f->vy > 0 ? f->vx / f->vy * (float)h : 0;
    f->x0 = anywhere ? frand(0, (float)w) : frand(up < 0 ? 0 : -up, (float)w - (up < 0 ? up : 0));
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
    for (int i = 0; i < g_n; i++) {
        Flake *f = &g_f[i];
        f->y += f->vy * dt;
        f->x0 += f->vx * dt;
        if (f->y > h) respawn(f, w, false);
        if (f->x0 > w + 40)  f->x0 -= (float)w + 80;   /* wrap sideways */
        if (f->x0 < -80)     f->x0 += (float)w + 80;
        float x = f->x0 + f->amp * sinf(f->phase + g_t * f->freq);
        lv_obj_set_pos(f->lbl, (int32_t)x, (int32_t)f->y);
    }
}

void snow_init(lv_font_t *small, lv_font_t *medium, lv_font_t *large) {
    g_layer = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(g_layer);
    lv_obj_set_size(g_layer, LV_PCT(100), LV_PCT(100));
    lv_obj_remove_flag(g_layer, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(g_layer, LV_OBJ_FLAG_HIDDEN);

    g_n = CFG_I(SNOW_FLAKES);
    if (g_n > SNOW_MAX) g_n = SNOW_MAX;
    if (g_n < 0) g_n = 0;
    int32_t w = lv_display_get_horizontal_resolution(NULL);
    for (int i = 0; i < g_n; i++) {
        Flake *f = &g_f[i];
        /* ~half small and slow (far away), fewer large and faster (near) */
        int k = i % 6;
        lv_font_t *font = k < 3 ? small : (k < 5 ? medium : large);
        lv_opa_t opa = k < 3 ? LV_OPA_50 : (k < 5 ? LV_OPA_70 : LV_OPA_90);
        f->vy = k < 3 ? frand(35, 55) : (k < 5 ? frand(55, 80) : frand(80, 110));
        f->vx = f->vy * (float)CFG_I(SNOW_DRIFT) / 100.0f;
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
