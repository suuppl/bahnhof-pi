/* One full-screen object draws all sparks itself (no object per spark). A
 * spark's path has a closed form (drag + gravity), so its trail is simply the
 * same path a moment earlier. Per frame only the boxes around the fireworks
 * are redrawn. */
#include "fireworks.h"
#include "config.h"
#include "settings.h"
#include "lvgl/lvgl.h"
#include <math.h>
#include <stdlib.h>
#include <time.h>

#define FRAME_MS  40
#define MAX_FW    7
#define MAX_SPARK 150
#define PI_F      3.14159265f

typedef enum { BALL, RING, WILLOW, CRACKLE, KINDS } Kind;

/* drag (1/s), gravity (px/s^2), life (s), sparks, trail dots, s between them */
static const struct { float drag, grav, life; int n, trail; float gap; } K[KINDS] = {
    [BALL]    = { 1.9f,  60, 2.4f, 120, 5, 0.05f },
    [RING]    = { 1.9f,  50, 2.2f, 64, 5, 0.05f },
    [WILLOW]  = { 1.5f, 105, 3.6f, 76, 7, 0.10f },
    [CRACKLE] = { 2.1f,  55, 2.9f, 105, 3, 0.05f },
};

typedef struct {
    bool  on, burst;
    Kind  kind;
    float t, rise;                    /* s in this phase, s the rocket takes */
    float x0, x, y;                   /* launch, burst point */
    uint32_t c1, c2;
    int   n;
    float vx[MAX_SPARK], vy[MAX_SPARK], life[MAX_SPARK];
    lv_area_t box;                    /* what was drawn last */
} Firework;

static Firework    g_fw[MAX_FW];
static lv_obj_t   *g_obj;
static lv_timer_t *g_timer;
static float       g_wait;            /* s until the next launch */

static const uint32_t COLORS[] = { 0xffc94d, 0xff5555, 0x5aa9ff, 0x50fa7b, 0xc792ff, 0xff79c6, 0x7de8ff, 0xffffff };
#define N_COLORS (sizeof(COLORS) / sizeof(COLORS[0]))

static float frand(float lo, float hi) { return lo + (hi - lo) * (float)rand() / (float)RAND_MAX; }

/* ── motion ────────────────────────────────────────────────────────────── */

static void spark_at(const Firework *f, int i, float t, float *x, float *y) {
    float k = K[f->kind].drag, g = K[f->kind].grav, e = (1.0f - expf(-k * t)) / k;
    *x = f->x + f->vx[i] * e;
    *y = f->y + (f->vy[i] - g / k) * e + g / k * t;
}

static void rocket_at(const Firework *f, float t, float *x, float *y) {
    float u = 1.0f - LV_CLAMP(0.0f, t / f->rise, 1.0f), h = (float)lv_display_get_vertical_resolution(NULL);
    *x = f->x + (f->x0 - f->x) * u;
    *y = f->y + (h - f->y) * u * u;       /* slows down towards the top */
}

static void launch(void) {
    Firework *f = NULL;
    for (int i = 0; i < MAX_FW && !f; i++) if (!g_fw[i].on) f = &g_fw[i];
    if (!f) return;
    float w = (float)lv_display_get_horizontal_resolution(NULL), h = (float)lv_display_get_vertical_resolution(NULL);
    f->on = true;
    f->burst = false;
    f->t = 0;
    f->rise = frand(1.0f, 1.5f);
    /* mostly over the emptier right half */
    f->x = rand() % 100 < 65 ? frand(0.55f, 0.95f) * w : frand(0.08f, 0.55f) * w;
    f->x0 = f->x + frand(-0.06f, 0.06f) * w;
    f->y = frand(0.12f, 0.6f) * h;
    static const Kind MIX[] = { BALL, BALL, BALL, RING, CRACKLE, CRACKLE, WILLOW };
    f->kind = MIX[(unsigned)rand() % (sizeof(MIX) / sizeof(MIX[0]))];
    f->c1 = COLORS[(unsigned)rand() % N_COLORS];
    f->c2 = rand() % 2 ? f->c1 : COLORS[(unsigned)rand() % N_COLORS];
    if (f->kind == WILLOW) f->c1 = f->c2 = 0xffc261;
    f->n = LV_CLAMP(8, K[f->kind].n * (int)CFG_I(FIREWORKS_SPARKS) / 100, MAX_SPARK);
    float size = frand(1.5f, 2.6f), tilt = frand(0, PI_F), flat = frand(0.35f, 1.0f);
    for (int i = 0; i < f->n; i++) {
        float a, v;
        if (f->kind == RING) {            /* a circle seen at an angle */
            a = 2 * PI_F * (float)i / (float)f->n;
            float cx = cosf(a) * 430, cy = sinf(a) * 430 * flat;
            f->vx[i] = (cx * cosf(tilt) - cy * sinf(tilt)) * size;
            f->vy[i] = (cx * sinf(tilt) + cy * cosf(tilt)) * size;
        } else {                          /* a sphere seen from the side */
            float z = frand(-1, 1);
            a = 2 * PI_F * ((float)i + frand(0, 1)) / (float)f->n * 5.0f;
            v = sqrtf(1.0f - z * z) * (f->kind == WILLOW ? 300 : 450) * frand(0.88f, 1.0f) * size;
            f->vx[i] = cosf(a) * v;
            f->vy[i] = sinf(a) * v - 20;
        }
        f->life[i] = K[f->kind].life * frand(0.75f, 1.0f);
    }
    lv_area_set(&f->box, 0, 0, -1, -1);
}

/* seconds until the next launch, by local time */
static float pause_now(void) {
    time_t now = time(NULL);
    struct tm t;
    localtime_r(&now, &t);
    float s;
    if (t.tm_hour == 0 && t.tm_min < 10) s = rand() % 4 ? frand(0.8f, 2.2f) : 0.25f;
    else if (t.tm_hour == 5 && t.tm_min >= 50) s = rand() % 4 ? frand(1.2f, 3.5f) : 0.3f;
    else                                 s = rand() % 4 ? frand(5, 15) : 0.4f;
    return s * 100.0f / (float)LV_MAX(1, CFG_I(FIREWORKS_RATE));
}

/* ── drawing ───────────────────────────────────────────────────────────── */

static void dot(lv_layer_t *l, float x, float y, int size, uint32_t color, float opa) {
    if (opa <= 0.03f) return;
    lv_area_t a = { (int32_t)x - size / 2, (int32_t)y - size / 2, 0, 0 };
    a.x2 = a.x1 + size - 1;
    a.y2 = a.y1 + size - 1;
    const lv_area_t *c = &l->_clip_area;
    if (a.x2 < c->x1 || a.x1 > c->x2 || a.y2 < c->y1 || a.y1 > c->y2) return;
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = lv_color_hex(color);
    d.bg_opa = (lv_opa_t)(LV_MIN(opa, 1.0f) * 255);
    d.radius = size > 3 ? LV_RADIUS_CIRCLE : 0;
    lv_draw_rect(l, &d, &a);
}

static void draw_cb(lv_event_t *e) {
    lv_layer_t *l = lv_event_get_layer(e);
    for (int n = 0; n < MAX_FW; n++) {
        const Firework *f = &g_fw[n];
        if (!f->on || lv_area_get_height(&f->box) <= 0) continue;
        const lv_area_t *c = &l->_clip_area;
        if (f->box.x2 < c->x1 || f->box.x1 > c->x2 || f->box.y2 < c->y1 || f->box.y1 > c->y2) continue;
        float x, y;
        if (!f->burst) {
            for (int k = 9; k >= 0; k--) {
                rocket_at(f, LV_MAX(0.0f, f->t - 0.022f * (float)k), &x, &y);
                dot(l, x, y, k ? LV_MAX(5, 10 - k) : 13, k ? 0xffb45a : 0xfff3d0, 1.0f - 0.1f * (float)k);
            }
            continue;
        }
        if (f->t < 0.2f) {                /* flash */
            dot(l, f->x, f->y, 220, f->c1, 0.22f * (1.0f - f->t / 0.2f));
            dot(l, f->x, f->y, 90, 0xffffff, 0.6f * (1.0f - f->t / 0.2f));
        }
        for (int i = 0; i < f->n; i++) {
            float u = f->t / f->life[i];
            if (u >= 1.0f) continue;
            float o = 1.0f - u * u * u;
            uint32_t col = i % 3 ? f->c1 : f->c2;
            if (f->kind == CRACKLE && u > 0.45f) {      /* glitters while fading */
                bool lit = (i * 7 + (int)(f->t * 1000 / FRAME_MS) * 5) % 11 < 4;
                spark_at(f, i, f->t, &x, &y);
                if (lit) dot(l, x, y, 11, 0xffffff, o);
                continue;
            }
            for (int k = K[f->kind].trail; k >= 0; k--) {
                float t = f->t - K[f->kind].gap * (float)k;
                if (t < 0) continue;
                spark_at(f, i, t, &x, &y);
                dot(l, x, y, k ? LV_MAX(5, 10 - k) : 13, col, o * (1.0f - 0.7f * (float)k / (float)(K[f->kind].trail + 1)));
            }
        }
    }
}

static void tick(lv_timer_t *timer) {
    (void)timer;
    const float dt = FRAME_MS / 1000.0f;
    g_wait -= dt;
    if (g_wait <= 0) {
        launch();
        g_wait = pause_now();
    }
    for (int n = 0; n < MAX_FW; n++) {
        Firework *f = &g_fw[n];
        if (!f->on) continue;
        f->t += dt;
        if (!f->burst && f->t >= f->rise) { f->burst = true; f->t = 0; }
        float x, y, x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
        #define ADD() do { x0 = LV_MIN(x0, x); y0 = LV_MIN(y0, y); x1 = LV_MAX(x1, x); y1 = LV_MAX(y1, y); } while (0)
        if (!f->burst) {
            rocket_at(f, f->t, &x, &y); ADD();
            rocket_at(f, LV_MAX(0.0f, f->t - 0.2f), &x, &y); ADD();
        } else {
            float back = K[f->kind].gap * (float)K[f->kind].trail;
            for (int i = 0; i < f->n; i++) {
                if (f->t >= f->life[i]) continue;
                spark_at(f, i, f->t, &x, &y); ADD();
                spark_at(f, i, LV_MAX(0.0f, f->t - back), &x, &y); ADD();
            }
            if (f->t < 0.2f + dt) { x = f->x - 110; y = f->y - 110; ADD(); x += 220; y += 220; ADD(); }
        }
        #undef ADD
        lv_area_t now, all = f->box;
        if (x1 < x0) { f->on = false; lv_area_set(&now, 0, 0, -1, -1); }
        else {
            lv_area_set(&now, (int32_t)x0 - 8, (int32_t)y0 - 8, (int32_t)x1 + 8, (int32_t)y1 + 8);
            if (lv_area_get_height(&all) <= 0) all = now;
            else lv_area_set(&all, LV_MIN(all.x1, now.x1), LV_MIN(all.y1, now.y1), LV_MAX(all.x2, now.x2), LV_MAX(all.y2, now.y2));
        }
        f->box = now;
        if (lv_area_get_height(&all) > 0) lv_obj_invalidate_area(g_obj, &all);
    }
}

void fireworks_init(void) {
    g_obj = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(g_obj);
    lv_obj_set_size(g_obj, LV_PCT(100), LV_PCT(100));
    lv_obj_remove_flag(g_obj, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(g_obj, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(g_obj, draw_cb, LV_EVENT_DRAW_MAIN, NULL);
}

void fireworks_set(bool on) {
    if (!g_obj || on == (g_timer != NULL)) return;
    if (on) {
        for (int n = 0; n < MAX_FW; n++) g_fw[n].on = false;
        g_wait = 0;
        lv_obj_remove_flag(g_obj, LV_OBJ_FLAG_HIDDEN);
        g_timer = lv_timer_create(tick, FRAME_MS, NULL);
    } else {
        lv_timer_delete(g_timer);
        g_timer = NULL;
        lv_obj_add_flag(g_obj, LV_OBJ_FLAG_HIDDEN);
    }
}
