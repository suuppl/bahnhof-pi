#pragma once
#include <stdbool.h>
#include "lvgl/lvgl.h"

/* Falling-snow overlay on LVGL's top layer (above the whole board).
 * snow_init() builds SNOW_FLAKES flake labels (hidden); snow_set() starts or
 * stops the animation timer (SNOW_FRAME_MS). Off costs nothing. */
void snow_init(lv_font_t *small, lv_font_t *medium, lv_font_t *large);
void snow_set(bool on);
