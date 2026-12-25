#pragma once
#include <stdbool.h>
#include "lvgl/lvgl.h"

/* Snowplow driving along the bottom edge (snow.c decides when). plow_init()
 * creates it hidden on `parent`; plow_start() sends it off to the right
 * (dir 1) or left (-1); plow_step() moves it by dt seconds and reports where
 * the back of the blade's hollow is: snow is cleared behind that, and the
 * hollow in front of it is filled. Returns false once it has left the screen. */
void plow_init(lv_obj_t *parent);
void plow_start(int dir);
bool plow_step(float dt, float *blade_x);
/* Take it off the screen in the middle of a pass. */
void plow_stop(void);
/* Blade shape in px: depth of its hollow (back to tip) and height of its top. */
void plow_blade(float *depth, float *top);
