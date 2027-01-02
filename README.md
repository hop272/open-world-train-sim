# Open World Train Sim

Open World Train Sim is a train driving simulation in Godot 4 with a C++ core. It follows OpenRails behaviour and formulas, with our own code.

## What it does

- **Open World driving from real map data.** The map screen is the start screen. Search for a station or click the map to set a start and end, choose a train and press **START DRIVING**. The map also shows a route preview with length and track count.
- **Data sources.** Network Rail (NWR) Track Model ZIP (chosen in Options), OpenStreetMap and Copernicus DEM GLO-30 terrain. The Map source option has All, NWR only and OSM only. The Godot C++ core does not read Zoomstack (see Data).
- **Real speed limits and gradients.** The driven line uses real line speed limits and gradients. The first source is the Network Rail Track Model speed and gradient tables (inside the Track Model ZIP or beside it as `.zip`, `.dbf`, `.csv` or `.txt` files). Where a table has no entry, OpenStreetMap `maxspeed` and `gradient`/`incline` tags on the railway way are used. Where neither has data, the speed limit falls back to the default limit (160 km/h) and the gradient falls back to the terrain profile. The Content report (`F10`) lists every source and every gap.
- **Left-hand running.** In Great Britain the route runs on the left-hand line. Everywhere else, including an unknown country, it runs on the right-hand line. The country comes from the route data: the NWR Track Model means Great Britain, and elsewhere the OpenStreetMap country or operator tags are used. The route moves onto the parallel running line on that side and never moves on single track.
- **Scenery from OpenStreetMap.** Stations, platforms, signals, bridges, tunnels, roads, buildings and scenery are built from OSM data. Bridges and tunnels follow the `bridge`, `tunnel` and `covered` tags on the rail ways; a lower `layer` alone does not make a tunnel (see [OPEN_WORLD.md](OPEN_WORLD.md)).
- **Map screen, loading screen and cache.** The map screen picks the start and end. The loading screen downloads the start-area map data and DEM tiles before driving. Other route tiles are downloaded while driving when they are not in the cache. Map data, OSM data, DEM data, the NWR index and the world cache live on disk and are reused.
- **Five built-in trains with cabs.** GBRf Class 66 66752 with eight HOA hoppers; InterCity 125 HST 43159 and 43160; Northern Class 158 two-car DMU; Avanti Class 390 Pendolino nine-car; BR Class 08 shunter 08627.
- **Per-car physics.** Each vehicle has its own mass, speed, Davis resistance, gravity and brake cylinder. Couplers carry draft and buff force with slack. Brake pipe pressure travels from the front car to the rear. Bogie placement follows the rails on gradients and curves.
- **Weather, time and display.** Live or preset weather, live, fixed or running time of day, sky and lighting driven by time and weather, HUD and minimap.
- **Pause and save.** Esc opens the pause menu. F6 saves, F9 loads a saved session, and the game autosaves while driving.

## Controls

### Map screen

The map screen is the start screen. There is no separate launcher behind it.

| Input | Action |
| --- | --- |
| Click the map or search a station | Pick the start and end points |
| Drag / mouse wheel | Pan / zoom the map |
| Set start, Set end, Swap, Clear | Change the route |
| Train buttons | Choose one of the five built-in trains |
| START DRIVING | Start the drive |
| Options, Key Commands, Quit | Top bar buttons |

Options opens with the **Options** button on the map screen. The Options dialog has **General** and **Stations** tabs. `Esc` closes the Options dialog (on the Stations tab, a focused text box takes the first `Esc`). `F2` closes the dialog from the General tab. `Tab` is not bound.

### Driving

| Key | Action |
| --- | --- |
| `W` / `S` or `Up` / `Down` | Throttle up / down |
| `D` / `A` or `Right` / `Left` | Brake apply / release |
| `R` | Reverser |
| `Space` | Horn. This is not the brake |
| `E` | Emergency brake. In free camera it raises the camera |
| `H` (hold) | Bell |
| `U` | Headlights |
| `O` | Mute sound |
| `-` / `=` | Volume down / up |
| `F3` | FPS counter |
| `F6` | Save session |
| `F9` | Load the saved session while driving or paused |
| `F7` / `F8` | Time back / forward 30 minutes |
| `Y` | Next weather |
| `F11` | Minimap off / small / large |
| `F12` | Hide / show HUD and minimap |
| `Esc` | Pause. In the pause menu, Esc or Enter continues |
| `F1` | Key Commands (pause menu) |
| `F4` | Sound list panel |
| `F10` | Content report (pause menu) |
| `Backspace` | Restart the route (pause menu) |
| `G`, `X`, `Z` | Hooks only. G has no switch branch data, X has no AWS warning source, Z toggles a log flag |

The pause menu has Continue, Save your game, Load saved session, Key Commands, Content report, Restart, Main menu (returns to the map screen) and Quit. The map screen's **Key Commands** button opens the same key list.

### Cameras

| Key | Action |
| --- | --- |
| `1` to `6` | Cab, chase, side, overhead, trackside, free |
| `C` | Toggle cab / chase |
| `B` | Snap chase camera behind the train |
| `T` | Next trackside spot |
| Right mouse drag | Look in the cab or orbit outside |
| Mouse wheel | Chase zoom or move the free camera |
| `V` | Reset the cab look straight ahead |
| `I` / `K` | Free camera: move along the line |
| `J` / `L` | Free camera: strafe left / right |
| `Q` / `E` | Free camera: lower / raise |
| `Shift` | Free camera: move faster |
| `N` / `M` | Free camera: next station / next speed limit sign |

## Release packages

Ready-made packages are on the GitHub Releases page: a Linux AppImage and a Windows x64 zip (the `.exe` with its `.pck` and two DLLs). Users need a Vulkan graphics driver and internet access for map data the first time they load a route. See [RELEASE.md](RELEASE.md) for how to run them and how to build them with `packaging/release/build_release.sh`.

## Build and run on Linux

Needs Linux x86-64, a C and C++17 compiler, CMake, make, git, Python 3, pkg-config and a Vulkan driver. `tools/run.sh` checks all build tools in one pass and prints one install command for Debian/Ubuntu/Mint (`sudo apt install`), Arch/CachyOS (`sudo pacman -S`), Fedora/RHEL (`sudo dnf install`) or openSUSE (`sudo zypper install`). Run `./tools/run.sh --install-deps` to let the script install missing build tools with that command. `tools/run.sh` builds the train core for `template_debug` and `template_release` when needed. `godot/trains/native/build.sh` builds the `template_debug` target by default.

To build both cores and start the game, run this single command from the repository root:

```sh
./tools/run.sh
```

It builds the world core and the train core when they are out of date, imports the project when needed, and starts the game.

No Godot setup is needed. The script finds Godot 4.5, or downloads the official Linux x86_64 build into `.cache/godot/` when it is missing. Set `GODOT_BIN` to choose another Godot binary. Extra arguments go to Godot, for example `./tools/run.sh --resolution 1280x720`.

Step by step (fallback):

```sh
# World core -> godot/bin/libow_native.so. This also clones and builds
# godot-cpp into godot/native/build/ with CMake.
bash godot/tools/build_native.sh

# Train core -> godot/trains/native/bin/libtrain_core.linux.template_debug.x86_64.so
# Use GODOT_CPP with include/, gen/, gdextension/ and bin/ from a godot-cpp build.
GODOT_CPP=/path/to/godot-cpp bash godot/trains/native/build.sh

# Register the GDExtensions.
godot --headless --path godot --import

# Run with a cache folder in /tmp.
OW_CACHE=/tmp/owcache godot --path godot
```

Fish shell form for the train core:

```fish
env GODOT_CPP=$HOME/godot-cpp bash godot/trains/native/build.sh
```

`bash godot/tools/build_native.sh` calls `godot/tools/get_godot_cpp.sh`, which clones branch 4.5 into `godot/native/third_party/godot-cpp` when it is missing, then builds with CMake. Built `.so` files and the godot-cpp checkout are not committed.

## Data

- **NWR Track Model ZIP.** The repository tracks Track Model ZIP files in `localdata/nwr/`. Release packages do not include them. Choose a zip in Options: click Options on the map screen, then Choose Track Model zip. The game reads the chosen zip in place and writes its index to the cache folder. Without it, Britain uses OpenStreetMap rail.
- **OpenStreetMap and Copernicus DEM GLO-30.** The loading screen downloads the start-area map data and DEM tiles. The map screen downloads rail tiles and station search data. Remaining route tiles are downloaded while driving when missing. All of it is cached on disk.
- **Cache and user folders.**
  - World cache (`OW_CACHE`, else `LINUX_TRAINSIM_OPENWORLD_DIR`, else `$XDG_DATA_HOME/open-world-train-sim/cache` or `~/.local/share/open-world-train-sim/cache`): corridor OSM, route tiles, DEM and NWR index files.
  - Map cache (`$XDG_CACHE_HOME/linux-trainsim/openworld/map`, usually `~/.cache/linux-trainsim/openworld/map`, with `$XDG_DATA_HOME/linux-trainsim/openworld/map` as fallback): map rail tiles and station search data.
  - User data (`LINUX_TRAINSIM_OPENWORLD_DIR`, else `$XDG_DATA_HOME/linux-trainsim/openworld`): `stations/`, `tiles/` and `map/last_area.txt`.
  - Settings and saves (`LINUX_TRAINSIM_CONFIG_DIR`, else `$XDG_CONFIG_HOME/linux-trainsim`): `settings.ron` and `save.ron`.
- **OS Open Zoomstack.** The Godot C++ core does not read Zoomstack; its source report says "OS Open Zoomstack has no rail layer in this build". The Check maps data button in Options reports that its download hook is not done. Use NWR or OSM rail for this build.

## Options and quality

Options opens with the **Options** button on the map screen. The dialog has two tabs: **General** and **Stations**. The Stations tab lists station plugins from the `owts-stations` index (see [STATION_PLUGINS.md](STATION_PLUGINS.md)); editable tiles are described in [TILES.md](TILES.md).

General rows: Graphics quality (Low, Medium, High), FSR upscaling (On, Off), RCAS sharpening, Sharpen strength, Motion blur, Particles (smoke, spray, rain), Vignette & film grain, Light shafts & lamp beams, Sound volume, Mouse sensitivity, Speed units, Speed limit assist, AWS signal warning, Time of day, Weather, Use OSM in Open World, Map source (All, NWR only, OSM only), FPS limit, and the Open World controls: Time (Live / Fixed / Running), Fixed hour (24 hour clock), Running start hour, Running speed, Weather (Live or preset), Wind and Visibility.

Graphics quality Low turns off most post effects (glow, SSR, SSAO, volumetric fog, planar reflection, motion blur and particles) and uses short hard shadows. Medium is the default. High raises shadow distance and softness, SSR steps, SSAO, fog detail and particle counts. Low never changes the 3D render scale. The 3D render scale is native 1.0 by default; FSR upscaling uses 0.77 when FSR is on.

These environment variables switch off parts of the look at startup:

| Variable | Effect |
| --- | --- |
| `OW_REFL_OFF=1` | Turns off planar reflections |
| `OW_SHADOWS_LOW=1` | Uses low sun shadows |
| `OW_SURF_LITE=1` | Uses the light surface shader at any quality |
| `OW_AIR_OFF=1` | Turns off light shafts and lamp beams |

Example:

```sh
OW_REFL_OFF=1 OW_SHADOWS_LOW=1 OW_SURF_LITE=1 OW_AIR_OFF=1 OW_CACHE=/tmp/owcache godot --path godot
```

## Known limits

- **NWR only.** Rail and the route come from NWR. Terrain is Copernicus DEM only. OpenStreetMap rail, land cover and water are off; OpenStreetMap buildings and roads stay. Stations, platforms, signals and lineside still come from OpenStreetMap.
- **OSM only.** Rail comes from OpenStreetMap and NWR is not used. The OSM-only mode is checked by the proof in `godot/core/nwr_proof.gd` on the Stirling to Dunblane route.
- **Switch blades.** The NWR data has no separate switch-blade records. NWR turnout geometry comes from the three links at a node; other turnouts use a Hermite curve. Open World has no switch branch data, so G only logs the reason.
- **Windows.** The release zip contains the `.exe`, `.pck` and Windows DLLs of both native cores. It was started under Wine with software Vulkan only; it was not run on a real Windows machine.
- **GPU cost.** Proof rendering used software Vulkan (Mesa llvmpipe) only. No GPU rendering was tested, and the GPU cost of shadows and effects is not measured.

## Licence and credits

Open World Train Sim is our own code, released under the Anti-Capitalist Software License v1.4, copyright 2026 Struan (hop272). See [LICENSE](LICENSE).

Our code follows OpenRails behaviour and formulas. No OpenRails GPL code is copied or linked, and the project is not derived from OpenRails source. OpenRails and MSTS content is not included. See [CREDITS.md](CREDITS.md) and [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

| Part | Licence and notice |
| --- | --- |
| godot-cpp 4.5 (`godot/tools/get_godot_cpp.sh` clones branch 4.5) | MIT |
| nlohmann/json 3.11.3 (`godot/data/third_party/nlohmann/json.hpp`) | MIT |
| miniz 3.0.0 (`godot/data/third_party/miniz`) | Public domain / Unlicense, with an MIT-style notice in the source |
| earcut (`godot/data/third_party/earcut/earcut.hpp`) | Vendored header; no licence text is included in the repo |
| zstd 1.5.6, PROJ 9.5.1, libcurl headers (`godot/data/third_party`) | zstd: BSD-3-Clause or GPLv2; PROJ: MIT; libcurl: curl licence |
| Liberation Sans 2.1.5 (`godot/ui/fonts/LiberationSans-Regular.ttf`, `godot/ui/fonts/LiberationSans-Bold.ttf`) | SIL Open Font License 1.1. Copyright Google 2010 and Red Hat 2012. Full text in [OFL.txt](godot/ui/fonts/OFL.txt) |
| Train models, cabs, liveries, textures and scenery | Made for this project by its own code. Liveries are approximate and no logos are included |
| Sounds (`godot/trains/assets/sounds`) | Eight 16-bit WAV files made for this project. No recorded or third-party samples |
| Map data | OpenStreetMap: ODbL 1.0, copyright OpenStreetMap contributors. Copernicus DEM GLO-30: copyright DLR, Airbus and ESA. Network Rail Track Model: Open Government Licence v3.0, copyright Network Rail. Natural Earth: public domain. Open-Meteo: CC BY 4.0. OS Open Zoomstack: Open Government Licence v3.0, Crown copyright |
