# Open World Train Sim - Godot 4 project (branch `main-rc-cpp`)

One Godot 4.5 project that loads the real world from OpenStreetMap rails and
Copernicus DEM GLO-30 heights, draws tracks, level crossings and stations, and
drives the five trains through the start menu and driving session. No OpenRails
code, no Rust, no Bevy.

## What is in this folder

| Path | Where it comes from | What it is |
| --- | --- | --- |
| `project.godot`, `main.tscn`, `core/` | world core (this branch) | Game entry: start menu, `TrackSource.build()` -> `OWWorld` real world, driving session, scene sky/lighting, ground shader, proof-frame mode (`OW_GAME_SHOTS=<dir>`). |
| `native/` | world core (this branch) | C++ core `ow::World` and GDExtension class `OWWorld`: tracks, turnout joins, buffer stops, ground, and the lineside builder link (crossings, platforms, one name board per station, footbridges). |
| `scenarios/*.json` | data | Start points and corridor sizes (`tuebingen`, `stirling`). Place data lives here, not in code. |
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
OW_CACHE=/tmp/owcache godot --path godot              # start menu -> START DRIVING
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
  steeper than 1:2.5 (so cuttings show a rock-tinted slope, not a vertical wall),
  capped at 220 m band width, closed shell.
- **Lineside** (`godot/lineside/` via the bridge): highway ways that cross the driven
  line become level crossings (deck flush with rail top, kerbs, ramps to road height);
  OSM platforms on the driven line become platforms at real height; one name board per
  station (a `Label3D`); footbridge/subway ways at stations become simple boxes.
- **Game entry** (`core/main.gd`): the start menu's start point goes to
  `TrackSource.build()`, which builds `OWWorld` from the cache and drives the selected
  train on the real route (`OW_CACHE`, area files `osm_<area>.json` + `*.owdem`).

## What is ready and what is not

Ready and checked with frames from this machine (software Vulkan, Mesa llvmpipe):
start menu; real line load from the menu pin and from scenario start points; HST 43159
chase, side and cab frames with HUD + minimap + readout; one level crossing (Stirling
corridor, "Ladysneuk Road") with deck flush (0.0000 m) and 3.55 % ramps; one station
("Stirling") with 3 platforms, 2 footbridge boxes and 1 name board; Tuebingen yard
turnouts that join with 7 mapped buffer stops and no stop on a join; Linux package from
`packaging/build_linux.sh` that produced the proof frames.

Not ready / not verified: Windows package (untested, no DLLs in the zip); no GPU
rendering was tested (software Vulkan only); bridges/tunnels/signals/buildings are not
drawn; the corridor is loaded once per start point (no streaming); only one crossing and
one station exist in the Stirling corridor and none on the Tuebingen start; footbridges
and subways are plain boxes; the turnout curve is a Hermite fit; rock-tinted cut slopes
have a sharp colour border; occasional Godot hang at software-Vulkan frame start was
seen during proof runs (a retry finished) and was not diagnosed.
