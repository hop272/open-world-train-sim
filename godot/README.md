# Open World Train Sim - Godot 4 project (C++ core)

This is the Godot 4 front end of Open World Train Sim. It shows an Open World
from real OpenStreetMap rail ways and Copernicus DEM GLO-30 heights. It uses
Godot 4.5 and a C++ GDExtension (`libow_native.so`). It has no OpenRails code,
no Rust code and no Bevy code.

## What is in this folder

| Path | Owner | What it is |
| --- | --- | --- |
| `project.godot`, `main.tscn`, `core/` | world core | Scene, lighting, fog, ground shader, proof-frame script, procedural textures. |
| `native/` | world core | C++ core `ow::World` and the GDExtension class `OWWorld` (CMake + godot-cpp). Reads cached data only. |
| `scenarios/*.json` | data | Start point, corridor size and proof camera views. Place coordinates live here, not in code. |
| `tools/ow_fetch.py` | data | Downloads OSM ways and a DEM tile into a cache folder. |
| `tools/build_native.sh`, `tools/get_godot_cpp.sh` | world core | Build the C++ core and fetch godot-cpp. |
| `tools/proof_linux.sh` | world core | Run Godot on a machine without a display or GPU (Xvfb + Mesa llvmpipe). |
| `data/`, `lineside/` | lineside (branch `godot-lineside`) | C++ data readers and level-crossing / station builders. Pulled in as-is; not linked into `libow_native.so` yet. |
| `../packaging/` | lineside | Release folder scripts. They pack `libow_lineside.so`; they do not pack `libow_native.so` yet. |

`trains/` (cab, HUD, minimap, train physics) comes from branch `godot-trains`
and is not in this tree yet.

## Requirements

- Linux x86-64, Godot 4.5-stable binary (4.4 or newer should work).
- A C++17 compiler, CMake 3.20 or newer, `git`.
- Python 3 with `numpy`, `tifffile` and `imagecodecs` (only to fetch data).

## 1. Fetch and cache real data

```sh
python3 godot/tools/ow_fetch.py --cache /tmp/owcache --name tuebingen \
    --lat 48.5155 --lon 9.0555 --span-km 3.0
```

This writes `osm_tuebingen.json` (Overpass API) and a Copernicus GLO-30 tile
decoded to `*.owdem` into the cache folder. The core only reads this cache; it
never touches the network. Any area works: pick a start point and a span that
covers the corridor.

## 2. Build the C++ core

```sh
bash godot/tools/build_native.sh
```

The script clones godot-cpp branch 4.5 into `godot/native/third_party/` (not
committed), builds it as a static library, and writes `godot/bin/libow_native.so`
(also not committed).

## 3. Run

With a real display and GPU:

```sh
OW_CACHE=/tmp/owcache OW_AREA=tuebingen godot --path godot
```

On a server without display or GPU (Xvfb + software Vulkan, as used for the
proof frames in the reply):

```sh
OW_CACHE=/tmp/owcache OW_AREA=tuebingen OW_SHOT_DIR=/tmp/owshots OW_SETTLE=3 \
  bash godot/tools/proof_linux.sh /path/to/Godot_v4.5-stable_linux.x86_64 \
  --path godot --resolution 1280x720 --audio-driver Dummy
```

Environment variables:

- `OW_CACHE`: cache folder (required).
- `OW_AREA`: scenario name, loads `res://scenarios/<name>.json` (or `OW_SCENARIO` for a full path).
- `OW_SHOT_DIR`: save one PNG per view in the scenario, then quit.
- `OW_ONLY`: comma list of view names to save (e.g. `04_yard,06_turnout_top`).
- `OW_SETTLE`: frames to wait before each shot (default 4).
- `OW_STATS_FILE`: write build statistics and camera positions as JSON.
- `OW_HIDE`: comma list of mesh names to hide (debug, e.g. `ground,sleepers`).
- `OW_PROOF_ROOT`: private root for the Xvfb/llvmpipe packages (default `/tmp/ow-proof-root`).

If `libow_native.so` is rebuilt, run Godot's import once so the extension
registers its classes:

```sh
godot --headless --path godot --import
```

## How the world is built (general rules, no place data in code)

1. **Route**: from the start point and heading, the core walks the rail graph
   forward (ahead) and backward (back). Heights come from the DEM, smoothed and
   limited to 2.5 % grade. The route length is `back + ahead`.
2. **Tracks**: every rail way within `track_half` of that route becomes a
   track. Rails (12-point rail profile, 1.435 m gauge), sleepers (every 0.65 m)
   and a ballast bed (1.70 m top half-width, 2.45 m bottom, 0.67 m deep) are
   built along each track.
3. **Junctions**: for each loose track end:
   - tagged `railway=buffer_stop` in OSM, or no other track within
     `join_radius` (28 m): true dead end, so it gets a buffer stop;
   - else the end lies on another track's centre line (offset < 0.6 m): the
     rails already meet, nothing to draw;
   - else: a turnout is built. A Hermite curve joins the target track to the
     loose end with converging rails, a common crossing (frog block) under the
     crossing, a 3.2 m check rail on the target track and a check rail on the
     connector, all on overlapping ballast.
4. **Ground**: a corridor-aligned grid (2 m cells near the line, growing to
   12 m at the edge, `ground_half` = 420 m). Height rule at a point, with
   `d` = distance to the nearest track and `f` = formation level (0.67 m below
   rail top):
   - `d <= 4 m`: flat formation, `f`;
   - else: natural DEM height, clamped to `f +/- w / 2.5`, where
     `w = min(d - 4, 220)`. Side slopes are never steeper than 1:2.5 and the
     slope band is capped at 220 m wide;
   - `f` is always below the ballast top, so ground never covers the ballast.
   The outer edge has a skirt down and an underside 5 m below the ground that
   follows the terrain. The ground mesh is one closed shell.
5. **Lighting**: sun, sky, ambient light and exponential fog; grass, soil and
   rock blend by slope in `core/ground.gdshader`. Textures are procedural
   (`tools/make_textures.py`).

## What is ready and what is not

Ready and checked in this build: real OSM + DEM cache load; ground mesh with
formation, 1:2.5 slopes, 220 m cap, skirt and underside; textured ground with
sun, ambient light and fog; rails, sleepers and ballast on all tracks in the
corridor; rule-based junctions with frog and check rails; buffer stops only on
mapped dead ends.

Not ready: bridges, tunnels, signals, stations and level crossings are not
drawn by this core (`godot/lineside/` has builders for crossings and stations
but is not linked in yet); the turnout curve is a simple Hermite curve, good
for proof but not surveyed geometry; no LOD or streaming of new areas while
moving (one corridor is loaded at start); trains, cab, HUD and minimap are on
branch `godot-trains`; proof was made with software Vulkan only; Windows is
untested.

## Pulling other branches

Files from `godot-lineside` (`godot/data`, `godot/lineside`, `packaging`) were
copied into this tree with `git checkout origin/godot-lineside -- <paths>`,
not merged. `godot/lineside/proof/` (a separate demo project and its PNGs) was
left out. `trains/` and `ui/` belong to branch `godot-trains` and are untouched
here.
