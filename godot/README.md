# Open World Train Sim - Godot 4 project (branch `main-rc-cpp`)

One Godot 4.5 project that loads the real world from the Network Rail Track
Model and OpenStreetMap rails with Copernicus DEM GLO-30 heights, draws tracks,
level crossings, stations and Open World scenery, and drives the five trains
from the map screen into the driving session. No OpenRails code is used.

## What is in this folder

| Path | Where it comes from | What it is |
| --- | --- | --- |
| `project.godot`, `main.tscn`, `core/` | world core (this branch) | Game entry: map screen (the start screen), `TrackSource.build()` -> `OWWorld` real world, driving session, scene sky/lighting, ground shader, proof-frame mode (`OW_GAME_SHOTS=<dir>`). |
| `native/` | world core (this branch) | C++ core `ow::World` and GDExtension class `OWWorld`: tracks, turnout joins, buffer stops, ground, and the lineside builder link (crossings, platforms, one name board per station, footbridges). The world is built as 500 m tiles; `OWWorld` builds tiles on worker threads and adds them under a per-frame time budget. |
| `scenarios/*.json` | data | Start points and corridor sizes (`tuebingen`, `stirling`). Place data lives here, not in code. |
| `stream/` | world core (this branch) | Streaming proof run (`OW_STREAM_PROOF=<dir>`): drives the HST 43159 through tile boundaries at Stirling, saves cab/outside/seam frames and prints tile, frame-time, memory and seam-check numbers. |
| `tools/` | world core | `ow_fetch.py` (OSM + DEM cache), `build_native.sh`, `get_godot_cpp.sh`, `proof_linux.sh` (Xvfb + llvmpipe), `make_textures.py`. |
| `data/`, `lineside/` | branch `godot-lineside` (copied, not merged) | C++ OSM/DEM readers and crossing/station mesh builders. Linked into `libow_native.so` through `native/src/ow_lineside_bridge.cpp`. |
| `trains/`, `ui/` | branch `godot-trains` (copied, not merged) | Five trains in C++ (`trains/native/`), cabs with Rust painted dial faces, cab sound (Rust WAVs), driving physics, mouse look in the cab, HUD, track minimap, map screen with Options dialog and resume, settings.ron / save.ron, train env. |
| `../packaging/` | lineside, updated here | `build_linux.sh` (working Linux folder with `libow_native.so` + train core), `build_windows.sh` (zip marked untested), `HOW_TO_RUN.md`. |

## Build, run, package

See `../packaging/HOW_TO_RUN.md` for the full steps. To build both cores and
start the game in one command from the repository root, run `./tools/run.sh`.

Short form:

```sh
bash godot/tools/build_native.sh                      # godot/bin/libow_native.so
# train core: godot/trains/native/build.sh (TARGET=template_release, GODOT_CPP=... see HOW_TO_RUN.md)
godot --headless --path godot --import                # register both GDExtensions
OW_CACHE=/tmp/owcache godot --path godot              # map screen -> START DRIVING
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
  and no shelf at the toe; closed shell whose underside and skirt always stay below
  the graded top (it never shows through a cut); folded quads inside tight curves are
  skipped (0 uncovered quads at Stirling); `ground_height()` interpolates on the
  rendered triangles so everything placed on it sits on the terrain. The ground shader
  shows rock only on cliffs and banks steeper than about 1:1.9, so 1:2.5 cuttings are
  grass.
- **Lineside** (`godot/lineside/` via the bridge): highway ways that cross the driven
  line become level crossings (deck ribbon 0.03 m below the rail head and 0.10 m past
  the road edge, so the real rails stand proud through the deck on the track line; one
  road ribbon draped on the ground through the 1 in 25 ramps with solid ramp sides and
  no colour step); OSM platforms of every track in the corridor become platforms at
  their real height and length, each at the edge offset of its own track, with
  safety lines (carriers are tried nearest-first until one gives a clear, one-sided
  platform, and a carrier that stops at a way break is chained to the track that goes
  straight on, so a platform longer than one OSM way is built in full); one name board
  per station on the longest
  platform; footbridge ways at stations become a deck with parapets and solid stairs
  with sloped handrails and posts down to the platform (or the ground); subway ways
  become a floor, walls and ceiling below rail.
- **Game entry** (`core/main.gd`): the map screen is the start screen and lists real-world start points only.
  The chosen point goes to `TrackSource.build()`, which builds `OWWorld` from the cache
  and drives the selected train on the real line (`OW_CACHE`, area files
  `osm_<area>.json` + `*.owdem`). There is no demo route and no fallback line. The
  Tuebingen yard point in `scenarios/tuebingen.json` has `"debug": true` and is used
  only when `OW_DEBUG_POINT=tuebingen` (or `all`) is set.

## What is ready and what is not

Ready and checked with proof runs on this machine (software Vulkan, Mesa llvmpipe):
the map screen as the start screen with map click, station search, route preview,
train choice, Options (General and Stations tabs) and Key Commands; real line load
from the map screen; route tile streaming while driving (2.5 km route tiles from the
start-area data); the five trains with cabs, HUD and minimap; stations, platforms,
level crossings, footbridges, subways, signals, buildings, roads, bridges and tunnels
from OSM; station plugins and editable tiles; weather and time; settings.ron,
save.ron and last_area.txt; the Linux package from `packaging/build_linux.sh`.

Not ready / not verified:

- Windows package: the release zip was started under Wine with software Vulkan only;
it was not run on a real Windows machine. The older draft zip has no DLLs.
- No GPU rendering was tested (software Vulkan only); the GPU cost of shadows and
effects is not measured.
- Sound was checked with the Dummy audio driver and bus capture; no real sound card
was heard.
- The cab panel is plain painted metal without the Rust painted panel texture; engine
loops are 2D players (horn and clack are 3D at the locomotive); the cab view stays in
the leading cab when the train is reversed and readouts are on the HUD only.
- The world streams in 500 m tiles around the train. The start area's OSM and DEM data
is downloaded before driving; remaining route tiles are fetched from Overpass while
driving when missing and cached. A missing or offline route tile does not break the
generated world.
- Footbridge stairs are straight solid flights with sloped handrails (no lifts, roofs
or ramps); the turnout curve is a Hermite fit; the cutting slope is plain grass with
patches of the ground texture (steep natural banks still get the pale rock material);
platform 2 at Stirling is 8 m wide as mapped in OSM; both stray OSM platform rings
2.8 km from Stirling are skipped; an occasional Godot hang at software-Vulkan frame
start was seen during older proof runs (a retry finished) and was not diagnosed.
