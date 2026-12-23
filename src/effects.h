#pragma once
/* Screen effects — a tiny plugin interface, like screen.d.
 *
 * Any plugin may drop a file into EFFECTS_DIR (/run/bahnhofstafel/effects.d/),
 * e.g. 50-season.json: { "snow": true }. An effect is shown while at least
 * one file sets it to true; removing your file (or the plugin never running)
 * turns it off. Effect names: FX_* in schema.h. See docs/plugins.md. */

/* Write EFFECTS_DIR/<name>.json with {"<effect>": on} atomically. 0 on success. */
int effect_request(const char *name, const char *effect, int on);

/* 1 if at least one plugin currently requests `effect`, else 0. */
int effect_wanted(const char *effect);
