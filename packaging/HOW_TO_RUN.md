# Open World Train Sim - How to run (branch `main-rc-cpp`)

One Godot 4 project (`godot/`) holds the real world (Network Rail Track Model and
OpenStreetMap rails + Copernicus DEM), level crossings and stations, the five trains
with cabs, the driving session, HUD, minimap, map screen and the scene lighting.

## Quick start (one command)

From the repository root:

```sh
./tools/run.sh
```

This checks the build tools, builds the world core and the train core when they
are out of date, imports the Godot project when needed, downloads Godot 4.5
into `.cache/godot/` if it is missing, and starts the game. `tools/run.sh`
builds the train core for `template_debug` and `template_release`. Extra
arguments go to Godot, for example `./tools/run.sh --resolution 1280x720`.
`./tools/run.sh --install-deps` installs missing build tools.

The steps below do the same work one step at a time.

## 1. Build the C++ libraries (once)

Needs Linux x86-64, a C++17 compiler, CMake, git, Python 3 and Godot 4.5.

```sh
# World core: libow_native.so (OWWorld + lineside crossings/stations)
bash godot/tools/build_native.sh

# Train core: libtrain_core.linux.*.so (trains, cabs, driving physics)
# Reuses the godot-cpp that build_native.sh cloned and built.
mkdir -p /tmp/ow-gcpp
ln -sfn "$PWD/godot/native/third_party/godot-cpp/include" /tmp/ow-gcpp/include
ln -sfn "$PWD/godot/native/third_party/godot-cpp/gdextension" /tmp/ow-gcpp/gdextension
ln -sfn "$PWD/godot/native/build/third_party/godot-cpp/gen" /tmp/ow-gcpp/gen
ln -sfn "$PWD/godot/native/build/bin" /tmp/ow-gcpp/bin
TARGET=template_release GODOT_CPP=/tmp/ow-gcpp bash godot/trains/native/build.sh
cp -f godot/trains/native/bin/libtrain_core.linux.template_release.x86_64.so \
      godot/trains/native/bin/libtrain_core.linux.template_debug.x86_64.so

# Register both GDExtensions with Godot (writes godot/.godot/extension_list.cfg)
godot --headless --path godot --import
```

`packaging/build_linux.sh` runs these steps itself when a library is missing.

## 2. Make a world data cache

The world core reads cached Overpass OSM + Copernicus DEM files and does not use the
network itself. The map screen and loading screen download the start-area map data;
remaining route tiles are fetched while driving. `godot/tools/ow_fetch.py` can
pre-fill the cache for offline work:

```sh
# Stirling corridor (area "stirling"): Stirling station, 3 level crossings
python3 godot/tools/ow_fetch.py --cache /tmp/owcache --name stirling \
    --lat 56.11965 --lon -3.9343 --span-km 10

# Tuebingen yard (area "tuebingen"): turnouts that join, mapped buffer stops
python3 godot/tools/ow_fetch.py --cache /tmp/owcache --name tuebingen \
    --lat 48.5155 --lon 9.0555 --span-km 3
```

The map screen opens on the last route area (Scotland on the first run), with
Stirling – Dunblane as the default route. Scenario files in `godot/scenarios/*.json`
hold start points and corridor sizes for proofs and debug runs; `tuebingen` is a
hidden debug point and needs `OW_DEBUG_POINT=tuebingen` (or `all`) in the environment.

## 3. Run from the source tree

```sh
OW_CACHE=/tmp/owcache godot --path godot
```

The map screen opens. Search or click to set the start and end, choose a train and
press **START DRIVING**. Top bar buttons: Options, Key Commands, Quit. Options has
**General** and **Stations** tabs; `Esc` closes Options (`F2` closes it from the
General tab), and `Tab` is not bound. Driving keys: W/S throttle, D brake apply, A brake release, R reverser,
Space horn, E emergency brake, H bell, U headlights, C camera, 1 cab, 2 chase, 3 side,
Esc pause, F1 Key Commands in the pause menu, F6 save, F9 load, F7/F8 time,
F11 minimap, F12 hide HUD, O mute, right mouse drag in the cab to look around,
V reset the cab look to forward (see README.md for the full key table).
Settings and saves go to `~/.config/linux-trainsim/settings.ron` and `save.ron`
(`LINUX_TRAINSIM_CONFIG_DIR` overrides the root). Station plugins, editable tiles
and `map/last_area.txt` go under `~/.local/share/linux-trainsim/openworld`
(`LINUX_TRAINSIM_OPENWORLD_DIR` overrides the root). Map rail tiles go under
`~/.cache/linux-trainsim/openworld/map`. The world cache uses `OW_CACHE`, else
`~/.local/share/open-world-train-sim/cache`.

Proof frames from the real world without a display or GPU (Xvfb + Mesa llvmpipe).
`proof_linux.sh` wraps any command and provides the software display:

```sh
OW_CACHE=/tmp/owcache OW_GAME_SHOTS=/tmp/gameshots \
  bash godot/tools/proof_linux.sh /path/to/Godot_v4.5-stable_linux.x86_64 \
  --path godot --resolution 1280x720 --audio-driver Dummy

# same frames from the Linux package launcher
OW_CACHE=/tmp/owcache OW_GAME_SHOTS=/tmp/gameshots \
  bash godot/tools/proof_linux.sh dist/open-world-train-sim-linux/open-world-train-sim
```

With `OW_GAME_SHOTS=<dir>` the game saves 28 PNG frames and quits: 01 map screen; 01b
Options dialog; 02/03 HST 43159 chase and side at Stirling; 04 HST at the platform; 05
cab view with painted dials, HUD and minimap at about 60 km/h; 17 cab braking; 18 cab
after a right-drag mouse look; 19 FPS counter on; 20 the Class 66, 158, 390 and 08 cabs;
06/07 cutting cab and chase; 08 cutting outside; 09-11 level crossing "Ladysneuk Road"
(deck 0.03 m below the rail head with the real rails through it, approach, wide);
12 all 9 Stirling platforms; 13 footbridge; 14 name board; 21 Stirling station overhead
(bay platforms and their buffer stops); 22/23 Stirling north yard turnouts and overhead;
24 Stirling south yard turnouts; 15/16 junction turnouts and yard overhead (Tuebingen,
only when `OW_DEBUG_POINT=tuebingen` is set). The log also prints the cab sound levels at standstill, about 60 km/h under
power, at speed, horn and braking, the audio capture RMS on the master bus, the `V` look
reset, F3 saved in settings.ron, settings.ron / save.ron / last_area.txt read back, and a
resume from save.

`OW_STREAM_PROOF=<dir>` runs the streaming proof instead: it drives the HST 43159
through the tile boundaries at world s = 1120, 1620, 2120 and 2620 at Stirling, saves
cab, side and seam frames at each boundary and prints tiles loaded, tiles queued, frame
time, memory and seam-check numbers.

## 4. Linux package

```sh
GODOT_BIN=/path/to/Godot_v4.5-stable_linux.x86_64 bash packaging/build_linux.sh
```

Output `dist/open-world-train-sim-linux/`:

- `open-world-train-sim` - launcher (sets `LD_LIBRARY_PATH`, `OW_CACHE`)
- `game/` - the whole project with `bin/libow_native.so` and
  `trains/native/bin/libtrain_core.linux.*.so`, imported once
- `runtime/godot` - Godot binary (skip with `OW_SKIP_BUNDLE_GODOT=1`)
- `README.txt`

Run it: `OW_CACHE=/tmp/owcache dist/open-world-train-sim-linux/open-world-train-sim`

## 5. Windows zip

For a release package, use `packaging/release/build_release.sh` (see `RELEASE.md`).
It cross-builds both Windows cores with mingw-w64 and makes a zip with the `.exe`,
`.pck` and both DLLs:

```sh
GODOT_BIN=/path/to/Godot_v4.5-stable_linux.x86_64 bash packaging/release/build_release.sh windows
```

`bash packaging/build_windows.sh` also makes an older draft zip
(`dist/open-world-train-sim-windows-UNTESTED.zip`) without DLLs for testing on
Windows. That draft has not been run on Windows.

## Known limits

- Windows package: the release zip was started under Wine only, not on a real Windows machine; the older draft has no DLLs.
- The world streams in 500 m tiles around the train. The loading screen downloads the
  start-area OSM and DEM data; remaining route tiles are fetched on worker threads
  while driving and cached. Tiles far behind the train are unloaded. A missing or
  offline route tile does not break the generated world.
- Stations are the platforms of every track in the corridor (Stirling: 9 at their real
  height and length, each at the edge offset of its own track) with safety lines, a
  footbridge (deck, parapets, solid stairs with sloped handrails) or subway where OSM
  maps one, and one name board per station. Signals, buildings, bridges and tunnels are
  drawn from OSM tags (see OPEN_WORLD.md). Station plugins or editable tiles replace the
  normal station building where installed. Buffer stops stand only on true dead ends
  (Stirling: 6 mapped buffer stops at the 5 bay platform ends and 1 siding end; the
  other 8 yard loose ends join). Two stray OSM platform rings 2.8 km from Stirling are
  skipped; platform 2 is 8 m wide as mapped.
- Level crossings are drawn from OSM highway ways that cross the driven line: deck 0.03 m
  below the rail head with the real rails through it, road ribbon draped on the ground
  with solid ramp sides (no floating plates or skirts), deck 0.10 m past the road edge
  either side.
- The ground shader paints rock on banks steeper than about 1:1.9; a few steep natural
  hillsides (e.g. behind the Ladysneuk Road crossing) show a pale sand-coloured patch.
- Proof rendering used software Vulkan (Mesa llvmpipe) only; no GPU was tested.
- Sound was checked with the Dummy audio driver and bus capture; no sound card was heard.
- The cab panel is plain painted metal without the Rust painted panel texture; engine
  loops are 2D players (horn and clack are 3D at the locomotive).
