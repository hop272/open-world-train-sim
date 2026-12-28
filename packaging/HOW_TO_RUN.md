# Open World Train Sim - How to run (branch `main-rc-cpp`)

One Godot 4 project (`godot/`) holds the real world (OpenStreetMap rails + Copernicus DEM),
level crossings and stations, the five trains with cabs, the driving session, HUD,
minimap, start menu and the scene lighting.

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

The core never touches the network; it reads cached Overpass OSM + Copernicus DEM files.
`godot/tools/ow_fetch.py` downloads them:

```sh
# Stirling corridor (area "stirling"): 1 level crossing, 1 station with 3 platforms
python3 godot/tools/ow_fetch.py --cache /tmp/owcache --name stirling \
    --lat 56.11965 --lon -3.9343 --span-km 10

# Tuebingen yard (area "tuebingen"): turnouts that join, mapped buffer stops
python3 godot/tools/ow_fetch.py --cache /tmp/owcache --name tuebingen \
    --lat 48.5155 --lon 9.0555 --span-km 3
```

Start points and corridor sizes live in `godot/scenarios/*.json`; the menu
default point "Stirling – Dunblane" uses area `stirling`.

## 3. Run from the source tree

```sh
OW_CACHE=/tmp/owcache godot --path godot
```

The start menu opens. Pick a start point and a train, press **START DRIVING**.
Keys: W/S throttle, A/D, R reverser, Space brake, E, H, C, 1/2/3 cameras, F12 screenshot
(see `godot/trains/README.md`).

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

With `OW_GAME_SHOTS=<dir>` the game saves ten PNG frames (start menu, HST 43159 chase
and side, cab view with HUD and minimap, level crossing, station platforms and name
board, division turnouts and yard) and quits.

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

## 5. Windows zip (UNTESTED)

```sh
bash packaging/build_windows.sh
```

Output `dist/open-world-train-sim-windows-UNTESTED.zip`. The zip has the project,
`run-untested.bat` and `README-UNTESTED.txt`. **The Windows package is untested**: it
was made on Linux, has never been run on Windows and contains no Windows DLLs
(`libow_native.windows.*.dll`, `libtrain_core.windows.*.dll`). The readme inside the
zip lists the steps to build those DLLs on Windows and finish the package.

## Known limits

- Windows package: untested, no DLLs.
- The world is one corridor per start point (no streaming of new areas while driving).
- Stations are platforms, safety lines, a footbridge/subway where OSM maps one, and one
  name board per station; there are no buildings, canopies or signals.
- Level crossings are drawn from OSM highway ways that cross the driven line: deck flush
  with rail top, kerbs and ramps to the road height; 0 on the Tuebingen start, 1 on
  the Stirling corridor.
- Proof rendering used software Vulkan (Mesa llvmpipe) only; no GPU was tested.
