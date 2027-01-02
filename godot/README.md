# Open World Train Sim - Godot 4 project (branch `main-rc-cpp`)

One Godot 4.5 project that loads the real world from the Network Rail Track
Model and OpenStreetMap rails with Copernicus DEM GLO-30 heights, draws tracks,
level crossings and stations, and drives the five trains from the map screen
into the driving session. No OpenRails code, no Rust, no Bevy.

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

See `../packaging/HOW_TO_RUN.md` for the full steps. Short form:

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

Ready and checked with frames from this machine (software Vulkan, Mesa llvmpipe):
map screen in the Rust Open World look (real start points only) with the Options dialog
(quality Low/Medium/High, master volume, camera, FPS counter, mouse sensitivity, speed
limit enforce); real line load from the menu and from the scenario points; HST 43159
chase, side and cab at Stirling with Rust painted dial faces, HUD and minimap, the cab
at about 60 km/h and braking, cab mouse look (right mouse button drag, `V` back to
forward), FPS counter (F3), and the Class 66, 158, 390 and 08 cabs with painted dials;
cab sound levels and capture on the master bus at standstill, about 60 km/h under power,
at speed, horn and braking; settings.ron, save.ron and last_area.txt written in the
Rust folder layout and read back, and a resume from save; cab/chase along the cutting
plus an outside view of the 1:2.5 cutting slope (the ground shell never shows through
it and no rock colour on a 1:2.5 slope); station "Stirling" with 9 platforms (refs 2, 3,
6, 7, 8, 9, 10 and the two unnamed bay platforms) at real height and length, safety
lines, 2 footbridges (deck, parapets, solid stairs with sloped handrails) and 1 name
board; level crossing "Ladysneuk Road" with the deck 0.03 m below the rail head (0.0300 m
flush error, real rails stand proud through the deck), road joined on both sides and
4.22 % ramps; Stirling yard (frames 21-24): 14 loose ends, 8 joins, 6 mapped buffer stops
(5 bay platform ends and 1 siding dead end); Tuebingen yard turnouts that join with 7
mapped buffer stops and no stop on a join; 28-frame proof run with 0 script errors;
Linux package from `packaging/build_linux.sh` whose launcher produced the same proof
frames.

Not ready / not verified: Windows package (untested, no DLLs in the zip); the sound was
checked with the Dummy audio driver and bus capture (no real sound card was heard); the
cab panel is plain painted metal without the Rust painted panel texture; engine loops are
2D players (horn and clack are 3D at the locomotive); the cab view stays in the leading cab
when the train is reversed and readouts are on the HUD only; no GPU
rendering was tested (software Vulkan only); bridges over the line, tunnel portals,
signals and buildings are not drawn; the world streams in 500 m tiles around the train
from the start point's cached OSM and DEM data (no new network fetch while driving);
each tile is still built from one global route, track and height grid, so tiles ahead
are queued when the train is about 1650 m away and tiles more than about 950 m behind
are unloaded; footbridge stairs are straight solid flights with sloped handrails
(no lifts, roofs or ramps); the turnout curve is a Hermite fit; the cutting slope is
plain grass with patches of the ground texture (steep natural banks still get the pale
rock material, which reads as a sand patch on a few hillsides); platform 2 at Stirling
is 8 m wide as mapped in OSM; both stray OSM platform rings 2.8 km from Stirling are
skipped; occasional Godot hang at software-Vulkan
frame start was seen during proof runs (a retry finished) and was not diagnosed.
