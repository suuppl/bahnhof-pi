/* Railway snowplow (tools/snowplow.svg -> snowplow_img.c) with a flashing beacon and
 * snow spraying off the blade. */
#include "plow.h"
#include "config.h"
#include "settings.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

extern const lv_image_dsc_t snowplow_img;

/* positions in the drawing (tools/snowplow.svg, 450 wide), driving right */
#define DRAWING_W 450
#define AT(v)     ((v) * (int32_t)snowplow_img.header.w / DRAWING_W)
#define BLADE_X   AT(404)   /* back of the hollow */
#define BLADE_D   AT(44)    /* from there to the tip */
#define BLADE_TOP AT(80)
#define BEACON_X  AT(172)
#define BEACON_Y  AT(8)
#define GLOW      40        /* px across */
#define SPRAY_N   22
#define GRAVITY   420.0f    /* px/s^2 */

typedef struct { lv_obj_t *o; float x, y, vx, vy; bool on; } Drop;

static lv_draw_buf_t *g_buf;
static lv_obj_t *g_img, *g_glow;
static Drop      g_drop[SPRAY_N];
static float     g_x, g_t, g_emit;
static int       g_dir;

static float frand(float lo, float hi) { return lo + (hi - lo) * (float)rand() / (float)RAND_MAX; }

static lv_obj_t *dot(lv_obj_t *parent, int32_t size, uint32_t color, lv_opa_t opa) {
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, size, size);
    lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(o, opa, 0);
    lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
    return o;
}

/* palette image -> ARGB, mirrored when driving left */
static void paint(bool mirror) {
    int32_t w = snowplow_img.header.w, h = snowplow_img.header.h;
    const uint8_t *pal = snowplow_img.data, *idx = pal + 256 * 4;
    for (int32_t y = 0; y < h; y++) {
        uint8_t *row = (uint8_t *)g_buf->data + y * g_buf->header.stride;
        for (int32_t x = 0; x < w; x++)
            memcpy(row + 4 * x, pal + 4 * idx[y * w + (mirror ? w - 1 - x : x)], 4);
    }
}

void plow_init(lv_obj_t *parent) {
    g_buf = lv_draw_buf_create(snowplow_img.header.w, snowplow_img.header.h, LV_COLOR_FORMAT_ARGB8888, LV_STRIDE_AUTO);
    if (!g_buf) return;
    for (int i = 0; i < SPRAY_N; i++) g_drop[i].o = dot(parent, 5 + i % 6, 0xeef4fa, LV_OPA_90);
    g_img = lv_image_create(parent);
    lv_image_set_src(g_img, g_buf);
    lv_obj_add_flag(g_img, LV_OBJ_FLAG_HIDDEN);
    g_glow = dot(parent, GLOW, 0xffcc4d, LV_OPA_40);
}

void plow_start(int dir) {
    if (!g_img) return;
    g_dir = dir;
    paint(dir < 0);
    g_x = dir > 0 ? -(float)snowplow_img.header.w : (float)lv_display_get_horizontal_resolution(NULL);
    g_t = g_emit = 0;
}

void plow_blade(float *depth, float *top) {
    *depth = (float)BLADE_D;
    *top = (float)BLADE_TOP;
}

void plow_stop(void) {
    if (!g_img) return;
    lv_obj_add_flag(g_img, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(g_glow, LV_OBJ_FLAG_HIDDEN);
    for (int i = 0; i < SPRAY_N; i++) { g_drop[i].on = false; lv_obj_add_flag(g_drop[i].o, LV_OBJ_FLAG_HIDDEN); }
}

bool plow_step(float dt, float *blade_x) {
    if (!g_img) return false;
    int32_t sw = lv_display_get_horizontal_resolution(NULL), sh = lv_display_get_vertical_resolution(NULL);
    int32_t w = snowplow_img.header.w, h = snowplow_img.header.h;
    float v = (float)(sw + w) / (float)LV_MAX(1, CFG_I(SNOW_PLOW_S));
    g_t += dt;
    g_x += (float)g_dir * v * dt;
    *blade_x = g_x + (float)(g_dir > 0 ? BLADE_X : w - BLADE_X);

    int32_t y = sh - h - 1 + (int32_t)(1.2f * sinf(g_t * 17.0f));      /* engine rattle */
    lv_obj_set_pos(g_img, (int32_t)g_x, y);
    lv_obj_remove_flag(g_img, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_pos(g_glow, (int32_t)g_x + (g_dir > 0 ? BEACON_X : w - BEACON_X) - GLOW / 2, y + BEACON_Y - GLOW / 2);
    if (fmodf(g_t, 0.6f) < 0.3f) lv_obj_remove_flag(g_glow, LV_OBJ_FLAG_HIDDEN);
    else                         lv_obj_add_flag(g_glow, LV_OBJ_FLAG_HIDDEN);

    g_emit += dt * 24.0f;
    for (int i = 0; i < SPRAY_N; i++) {
        Drop *d = &g_drop[i];
        if (!d->on && g_emit >= 1.0f && *blade_x > 0 && *blade_x < sw) {
            g_emit -= 1.0f;
            d->on = true;
            d->x = *blade_x + (float)g_dir * ((float)BLADE_D + frand(-8, 10));
            d->y = (float)sh - frand(25, 65);
            d->vx = (float)g_dir * v * frand(1.0f, 1.9f);
            d->vy = -frand(60, 190);
        } else if (d->on) {
            d->vy += GRAVITY * dt;
            d->x += d->vx * dt;
            d->y += d->vy * dt;
            if (d->y > (float)sh - 20) d->on = false;
        }
        if (d->on) {
            lv_obj_set_pos(d->o, (int32_t)d->x, (int32_t)d->y);
            lv_obj_remove_flag(d->o, LV_OBJ_FLAG_HIDDEN);
        } else lv_obj_add_flag(d->o, LV_OBJ_FLAG_HIDDEN);
    }
    if (g_emit > 1.0f) g_emit = 1.0f;

    if (g_dir > 0 ? g_x < (float)sw : g_x > -(float)w) return true;
    plow_stop();
    return false;
}
