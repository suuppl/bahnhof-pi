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
/* wanted: some plugin asks for snow; screen_on: the display is on. Animates
 * only while both hold. When the display comes back on, the settled snow has
 * grown as if it had kept snowing (the snowplow only drives with the display
 * on); when snow is no longer wanted, the pile is cleared. */
void snow_set(bool wanted, bool screen_on);
/* Share of the flakes that fall, in % (100 = all). Changes gradually: flakes
 * leave when they land and come back from the top. */
void snow_share(int percent);
