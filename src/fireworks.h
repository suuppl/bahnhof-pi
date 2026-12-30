#pragma once
#include <stdbool.h>

/* Fireworks over the board (effects.d "fireworks"): rockets rising from the
 * bottom edge and bursting in balls, rings, willows and crackling stars.
 * How many depends on the local time: a big show at 00:00-00:10, a finale at
 * 05:50-06:00, otherwise a rocket every 5-15 s.
 * fireworks_init() creates the layer (before snow_init(), so snow falls in
 * front); fireworks_set() starts and stops it. Off costs nothing. */
void fireworks_init(void);
void fireworks_set(bool on);
