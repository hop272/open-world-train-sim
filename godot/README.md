# Open World Train Sim - Godot 4 project (branch `main-rc-cpp`)

One Godot 4.5 project that loads the real world from OpenStreetMap rails and
Copernicus DEM GLO-30 heights, draws tracks, level crossings and stations, and
drives the five trains through the start menu and driving session. No OpenRails
code, no Rust, no Bevy.

## What is in this folder

| Path | Where it comes from | What it is |
| --- | --- | --- |
| `project.godot`, `main.tscn`, `core/` | world core (this branch) | Game entry: start menu, `TrackSource.build()` -> `OWWorld` real world, driving session, scene sky/lighting, ground shader, proof-frame mode (`OW_GAME_SHOTS=<dir>`). |
| `native/` | world core (this branch) | C++ core `ow::World` and GDExtension class `OWWorld`: tracks, turnout joins, buffer stops, ground, and the lineside builder link (crossings, platforms, one name board per station, footbridges). The world is built as 500 m tiles; `OWWorld` builds tiles on worker threads and adds them under a per-frame time budget. |
| `scenarios/*.json` | data | Start points and corridor sizes (`tuebingen`, `stirling`). Place data lives here, not in code. |
| `stream/` | streaming branch `godot-stream` | Streaming proof run (`OW_STREAM_PROOF=<dir>`): drives the HST 43159 through tile boundaries at Stirling, saves cab/outside/seam frames and prints tile, frame-time, memory and seam-check numbers. |
| `tools/` | world core | `ow_fetch.py` (OSM + DEM cache), `build_native.sh`, `get_godot_cpp.sh`, `proof_linux.sh` (Xvfb + llvmpipe), `make_textures.py`. |
| `data/`, `lineside/` | branch `godot-lineside` (copied, not merged) | C++ OSM/DEM readers and crossing/station mesh builders. Linked into `libow_native.so` through `native/src/ow_lineside_bridge.cpp`. |
| `trains/`, `ui/` | branch `godot-trains` (copied, not merged) | Five trains in C++ (`trains/native/`), cabs, driving physics, HUD, track minimap, start menu with map, train env. |
| `../packaging/` | lineside, updated here | `build_linux.sh` (working Linux folder with `libow_native.so` + train core), `build_windows.sh` (zip marked untested), `HOW_TO_RUN.md`. |

## Build, run, package

See `../packaging/HOW_TO_RUN.md` for the full steps. Short form:

```sh
bash godot/tools/build_native.sh                      # godot/bin/libow_native.so
# train core: godot/trains/native/build.sh (TARGET=template_release, GODOT_CPP=... see HOW_TO_RUN.md)
godot --headless --path godot --import                # register both GDExtensions
OW_CACHE=/tmp/owcache godot --path godot              # start menu -> Start
GODOT_BIN=/path/to/godot bash packaging/build_linux.sh
bash packaging/build_windows.sh                       # zip, UNTESTED
```

## What the core draws (general rules, no coordinates in code)

- **Route**: walks the rail graph forward/back from the start point; DEM heights with a
  2.5 % grade limit.
- **Tracks**: every rail way within `track_half`: rails (1.435 m gauge), sleepers, ballast.
- **Junctions**: loose ends that lie on another track join without a stop; ends within
  `join_radius` get a Hermite turnout with frog and check rails; buffer stops only on
  OSM `railway=buffer_stop` nodes or true dead ends.
- **Ground**: corridor grid tied to the formation level, cut/fill side slopes never
  steeper than 1:2.5 from the ballast toe, blended to the real DEM, no vertical faces
  and no shelf at the toe; capped at 220 m band width, closed shell; folded quads
  inside tight curves are skipped; `ground_height()` interpolates on the rendered
  triangles so everything placed on it sits on the terrain.
- **Lineside** (`godot/lineside/` via the bridge): highway ways that cross the driven
  line become level crossings (deck ribbon flush with rail top and rail strips across
  it, kerbs, ramps to road height, approach road on the graded ground, mitred ribbon
  with no gaps); OSM platforms of every track in the corridor become platforms at
  their real height and length, each at the edge offset of its own track, with
  safety lines; one name board per station on the longest platform; footbridge ways
  at stations become a deck with parapets and stairs with open railings down to the
  platform (or the ground); subway ways become a floor, walls and ceiling below rail.
- **Game entry** (`core/main.gd`): the start menu lists real-world start points only.
  The chosen point goes to `TrackSource.build()`, which builds `OWWorld` from the cache
  and drives the selected train on the real line (`OW_CACHE`, area files
  `osm_<area>.json` + `*.owdem`). There is no demo route and no fallback line. The
  Tuebingen yard point in `scenarios/tuebingen.json` has `"debug": true` and is used
  only when `OW_DEBUG_POINT=tuebingen` (or `all`) is set.

## What is ready and what is not

Ready and checked with frames from this machine (software Vulkan, Mesa llvmpipe):
start menu in the Rust Open World look (real start points only); real line load from
the menu and from the scenario points; HST 43159 chase, side, cab (with HUD and
minimap) at Stirling and cab/chase along the cutting, plus an outside view of the
1:2.5 cutting slope; station "Stirling" with 8 platforms at real height and length,
safety lines, 2 footbridges (deck, parapets, stairs with open railings) and 1 name
board; level crossing "Ladysneuk Road" with deck flush (0.0000 m), rail strips across
the deck and 4.23 % ramps; Tuebingen yard turnouts that join with 7 mapped buffer stops
and no stop on a join; Linux package from `packaging/build_linux.sh` whose launcher
produced the same 16 proof frames.

Not ready / not verified: Windows package (untested, no DLLs in the zip); no GPU
rendering was tested (software Vulkan only); bridges over the line, tunnel portals,
signals and buildings are not drawn; the world streams in 500 m tiles around the train
from the start point's cached OSM and DEM data (no new network fetch while driving);
each tile is still built from one global route, track and height grid, so tiles ahead
are queued when the train is about 1650 m away and tiles more than about 950 m behind
are unloaded; footbridge stairs are straight flights with open railings
(no lifts, roofs or ramps); the turnout curve is a Hermite fit; the cutting slope is
plain grass with patches of the ground texture; occasional Godot hang at software-Vulkan
frame start was seen during proof runs (a retry finished) and was not diagnosed.
