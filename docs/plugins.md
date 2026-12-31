# Plugins, site config, and embedding

The core is just `iris_fetch` (departures) and the display. Everything else
is a **plugin**: a small daemon that talks to the display through files in
`/run/bahnhofstafel/`:

| Interface | Directory | Bundled plugin |
|-----------|-----------|----------------|
| Bottom bar groups | `bar.d/NN-name.json` | `weather_fetch` |
| Screen on/off | `screen.d/NN-name.json` | `presence_ctl` |
| Screen effects (snow, fireworks) | `effects.d/NN-name.json` | — (e.g. a seasonal plugin) |
| (none, drives hardware directly) | | `brightness_ctl` (DDC/CI backlight) |

Which plugins start is a runtime setting:

```sh
# bahnhofstafel.conf — default: all bundled plugins + EXTRA_BINS
PLUGINS="weather_fetch brightness_ctl presence_ctl"
```

`start.sh` clears `bar.d/`, `screen.d/` and `effects.d/` on every (re)start,
so groups and requests of plugins you removed disappear.

## Plugin files — `bar.d/NN-name.json`

- Every `*.json` in `BAR_DIR` (`/run/bahnhofstafel/bar.d`) is read; files are
  concatenated in **filename order**, hence the `NN-` prefix (weather uses
  `10-weather.json`).
- Write atomically (`write_atomic()` from `src/fileio.c`: temp file +
  `rename()`), or the display may read a half-written file.
- Delete your file to remove your groups. The display rescans every
  `BAR_POLL_MS` and only rebuilds widgets when the layout changes.
- Limits: 16 files, 16 groups total, 2 sub-values per group.

```json
{
  "groups": [
    { "emoji": "🌡", "value": "21°", "width": 170,
      "sub": [ { "arrow": "↓", "value": "14°", "width": 90 },
               { "arrow": "↑", "value": "25°", "width": 90 } ] },
    { "icon": "⛅", "align": "right" }
  ]
}
```

| Field   | Meaning |
|---------|---------|
| `emoji` | Glyph left of the top value |
| `value` | Pre-formatted text (the plugin decides units/formatting) |
| `width` | Fixed label width in px so the bar doesn't reflow as values change (default 240 top / 160 sub) |
| `sub`   | 0-2 smaller values below the top value, each `{ arrow?, value, width? }` |
| `arrow` | Optional dim glyph before a sub-value |
| `icon`  | Makes this a big single-emoji group (no `emoji`/`value`/`sub`) |
| `align` | `"left"` (default) or `"right"`; right groups hug the right edge |
| `dim`   | `true` = draw at 40 % opacity, e.g. placeholder before the first real data |

### The sample: `weather_fetch`

`src/weather_fetch.c` polls Open-Meteo, writes `weather.json` (consumed by
`brightness_ctl` for sunrise/sunset), and renders its plugin file in
`write_bar()`:

- 🌡 temperature, ↓ min / ↑ max
- ☀ UV index, ↑ daily max
- 🌧 next-hour rain %, ↑ daily max
- the condition emoji as a right-aligned `icon` group

Before the first fetch (no cache) it writes a dimmed `–` placeholder so the
layout is in place immediately. `weather_fetch --demo` cycles worst-case
values to check label widths.

### Writing your own

Any language works; a C plugin can reuse the shared helpers:

```c
#include "config.h"   /* BAR_DIR */
#include "schema.h"   /* BAR_* field names */
#include "fileio.h"   /* write_atomic() */
#include "http.h"     /* http_get() */
...
mkdir(BAR_DIR, 0755);
write_atomic(BAR_DIR "/50-myplugin.json", json);
```

A shell one-off works too:

```sh
echo '{"groups":[{"emoji":"🌡","value":"19°","width":170}]}' > /run/bahnhofstafel/bar.d/.tmp \
  && mv /run/bahnhofstafel/bar.d/.tmp /run/bahnhofstafel/bar.d/60-room.json
```

## Screen plugins — `screen.d/NN-name.json`

```json
{ "on": false }
```

The screen is **on unless at least one** file in `screen.d/` says
`"on": false`. Several plugins can combine this way (presence, a night
schedule, a manual switch). C plugins use `screen_request("60-night", 0)` from
`src/screen.h`; the display blanks the framebuffer (`FBIOBLANK`) and
`brightness_ctl` pauses while the screen is off.

`presence_ctl` is the sample: a DFRobot C4001 mmWave radar on
`PRESENCE_DEVICE` turns the screen off after `PRESENCE_TIMEOUT_S` seconds
without presence. Without the sensor it exits and the screen stays on.

`brightness_ctl` sets the monitor backlight over DDC/CI on a sunrise/sunset
curve (`BRIGHT_*` settings). It reads `weather.json` when the weather plugin
runs, otherwise it uses fixed fallback hours.

## Effect plugins — `effects.d/NN-name.json`

```json
{ "snow": true }
```

An effect runs while **at least one** file in `effects.d/` sets it to `true`;
removing your file (or the plugin not running) turns it off. C plugins use
`effect_request("50-season", FX_SNOW, 1)` from `src/effects.h`. The display
checks once a second and pauses effects while the screen is off.

| Effect | What | Settings |
|--------|------|----------|
| `snow` | ❄ flakes in three depths falling over the whole board; the wind holds its direction for 10-25 min, then turns, with occasional soft gusts; snow gradually settles at the bottom edge, in hollows below the bar's text and icons and hills where the bar is empty, which slowly lean over to follow the wind. Once the hills are full, the snow rises everywhere and covers the lowest text, until a railway snowplow clears it and it starts over. After the display was off, the snow has grown as if it had kept snowing; the plow only drives while it is on, and within 5 min if everything is already covered | `SNOW_FLAKES` (45, max 120), `SNOW_FRAME_MS` (40 = 25 fps), `SNOW_DRIFT` (45 = maximum slant to either side, sideways speed in % of the fall speed), `SNOW_GUST` (90 = peak gust speed in px/s, 0 = none), `SNOW_PILE_MAX` (55 = height in px where the bar is empty, 0 = no pile), `SNOW_PILE_RATE` (100 % = full after about 2 h), `SNOW_BURY` (66 = height in px before the plow comes, 0 = never cover the text, no plow), `SNOW_BURY_MIN` (30 = minutes from full hills to the plow), `SNOW_PLOW_S` (15 = seconds per pass), `SNOW_START_MIN` (0 = snow to start with after a restart, as minutes it has already been snowing; ~110 = hills full, 150+ = all covered) |
| `fireworks` | rockets rising from the bottom edge and bursting in balls, rings, willows and crackling stars, behind the snow; a big show at 00:00-00:10 local time, a finale at 05:50-06:00, otherwise a rocket every 5-15 s | `FIREWORKS_RATE` (100 = how often, %), `FIREWORKS_SPARKS` (100 = sparks per burst, %; fewer = less CPU), `FIREWORKS_SNOW` (30 = share of the snowflakes that keep falling meanwhile, %) |

The animation redraws the screen continuously while it runs, so it costs CPU
— only while some plugin asks for it. *When* to show an effect (a season, the
weather, a manual switch) is the plugin's business, not the display's.

## Site settings — `bahnhofstafel.conf`

Everything site-specific is a **runtime setting**: `KEY=value` lines in
`~/bahnhofstafel/bahnhofstafel.conf` on the Pi, read at startup (restart to
apply). Keys are the macro names from `src/config.h`, which holds the
compiled-in defaults; environment variables override the file. All keys are
listed in [`bahnhofstafel.conf.example`](../bahnhofstafel.conf.example).

```sh
STATION_NAME="Hamburg Hbf"     # IRIS station name, looked up at startup
OPEN_METEO_LAT=53.55
OPEN_METEO_LON=10.01
TRAIN_FILTER="S, RE8"          # optional: type, line label or train number
DELAY_THRESHOLD_MIN=5
```

Keep your copy as `bahnhofstafel.conf` next to the `Makefile` (git-ignored);
`make deploy` installs it, `make config` pushes it and restarts. Plugins can
use the same mechanism (`cfg_str()` / `cfg_long()` from `src/settings.h`,
linked via `bahnhof_common`) for their own keys.

Train line colours live in `line_colors.json` (see [`line-colors.md`](line-colors.md)).

Deploy settings (`PI`, `SSH_KEY`, `APP_DIR`, `EXTRA_BINS`, `CONFIG_FILE`,
`LINE_COLORS_FILE`) go in a git-ignored `local.mk` next to the `Makefile`, or
on the `make` command line.

A `config_local.h` on the include path (or `-DBAHNHOF_LOCAL_CONFIG_DIR=<dir>`)
can still change the compiled-in defaults, but is rarely needed now.

## Embedding in a private repo

Keep site data and private plugins in your own repo and include this one as
a submodule:

```
my-site/
├── public/                 # this repo (git submodule)
├── bahnhofstafel.conf      # site settings (runtime)
├── src/my_plugin.c         # writes bar.d/50-my.json
├── CMakeLists.txt
└── Makefile
```

`CMakeLists.txt`:

```cmake
cmake_minimum_required(VERSION 3.16)
project(my_site C)
add_subdirectory(public)
add_executable(my_plugin src/my_plugin.c)
target_link_libraries(my_plugin PRIVATE bahnhof_common)   # http.c, fileio.c, curl, cJSON
```

`Makefile`:

```make
PUB        := public
SRC_DIR    := .
EXTRA_BINS := my_plugin
PI         := pi@192.0.2.10
include public/Makefile
```

`make deploy` copies `EXTRA_BINS` to the Pi and writes their names to
`~/bahnhofstafel/extra_daemons`. `start.sh` starts them along with the
bundled plugins unless `PLUGINS` is set, in which case only the listed ones
run (`PLUGINS="weather_fetch my_plugin"`). Each plugin logs to
`log/<name>.log`.
