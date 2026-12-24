#pragma once
#include <stdbool.h>
#include "lvgl/lvgl.h"

/* Falling-snow overlay on LVGL's top layer (above the whole board).
 * snow_init() builds SNOW_FLAKES flake labels (hidden); snow_set() starts or
 * stops the animation timer (SNOW_FRAME_MS). Off costs nothing. */
void snow_init(lv_font_t *small, lv_font_t *medium, lv_font_t *large);
/* The bottom bar: settled snow stays below all of its text and icons, drifts
 * up to SNOW_PILE_MAX where it is empty, and never rises above its top. */
void snow_set_bar(lv_obj_t *bar);
void snow_set(bool on);
