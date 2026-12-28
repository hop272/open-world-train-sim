# Trains for Godot 4 (C++ core)

This folder holds the train part of Open World Train Sim for the Godot 4
project: the five built-in trains, their 3D cabs, the driving physics, the HUD,
the track minimap, the start menu and the scene lighting/materials. The
simulation and mesh building are in C++ (a GDExtension built with godot-cpp);
the path, rig, session, HUD, minimap, menu and environment helpers are
GDScript. The Rust game is not touched.

## Folders

| Path | What it is |
| --- | --- |
| `trains/native/` | C++ core: `train_core.h/.cpp` (math, meshes, train catalog, physics), `train_models.cpp` (vehicle bodies, liveries, bogies, wheels), `train_cabs.cpp` (cab interiors from `cab_data.h`), `train_extension.cpp` (Godot classes and PBR materials), `cab_data.h` (generated from the cab descriptions), `tools/gen_cabs.py`, `build.sh` |
| `trains/assets/cabs/*.ron` | The cab descriptions, copied from the Rust repo's `assets/cabs/<id>/cab.ron` (source for `cab_data.h`) |
| `trains/scripts/` | `train_path.gd` (track path: position, heading, grade and speed limit along the line, `from_world()` built from the OWWorld route; no built-in routes), `train_rig.gd` (model + cab on the path, camera helpers), `train_session.gd` (driving input, physics step, HUD, minimap, camera views, horn sound, headlight beam), `train_env.gd` (sky, sun, fog, glow, SSAO, SSR, ACES tonemap, procedural albedo/normal textures and PBR materials), `track_source.gd` (start points and track source: real line from `OWWorld`, scenario files, built-in lines) |
| `ui/` | `hud.gd` (Rust Open World readouts: speed, throttle, brake, direction, time, limit, signal, forces, status; F3 FPS), `minimap.gd` (Rust Open World corner map: route line, train marker, compass rose, heading), `start_menu.gd` (Rust Open World launcher: Route, Activity, Locomotive/consist, Starting at, Heading to, Time, Weather), `fonts/` (Liberation Sans, OFL) |
| `trains/tools/proof_linux.sh` | Runs Godot on a software Vulkan display (Xvfb + lavapipe) with no GPU |

## Build the C++ extension

Needs godot-cpp for Godot 4.5 (`bin/libgodot-cpp.linux.template_debug.x86_64.a`
built once with scons) and `scons` on PATH:

```
GODOT_CPP=/path/to/godot-cpp bash godot/trains/native/build.sh
```

This writes `godot/trains/native/bin/libtrain_core.linux.template_debug.x86_64.so`
(the folder `native/bin/` is not committed; build it after a fresh clone).
`scons` puts an extra `gdextension_dir`/`build` folder in `native/`; only the
final `.so` is used.

If you change a cab description, run `python3 godot/trains/native/tools/gen_cabs.py`
first: it rewrites `native/cab_data.h`.

Register the extension once with the editor importer:
`godot --headless --path godot/trains --import` (writes `.godot/extension_list.cfg`).
The editor exit may crash on this headless Linux setup; the extension list is
written before that and the runtime loads the `.so` normally.

## How it plugs into a Godot project

1. Keep `godot/trains/` and `godot/ui/` in the project (so in the merged
   project they are `res://trains/...` and `res://ui/...`). `trains/scripts`
   and `trains/proof` use `res://ui/...` for the UI scripts, so the `ui`
   folder must sit at the project root.
2. Register the extension: `trains/native/train_core.gdextension` uses a
   relative path, `bin/libtrain_core.linux.template_debug.x86_64.so` (relative
   to the `.gdextension` file). Godot picks GDExtensions up when the editor
   imports the project; from a shell run once:
   `godot --headless --path godot --import`.
3. In the project's scene (or its own launcher scene) create the train layer:

   ```gdscript
   const TrackSource = preload("res://trains/scripts/track_source.gd")
   const TrainEnv = preload("res://trains/scripts/train_env.gd")

   var core = ClassDB.instantiate("TrainCore")
   TrainEnv.install(world_root)              # sky, sun, fog, glow, SSR, SSAO, tonemap
   var points: Array = TrackSource.all_points()   # real line, scenarios, built-in lines
   var menu = load("res://ui/start_menu.gd").new()
   menu_layer.add_child(menu)
   menu.setup(core, points, TrackSource.menu_geometry())
   menu.start_requested.connect(func(train_index: int, point_id: String) -> void:
       var point: Dictionary = {}
       for p in points:
           if str(p["id"]) == point_id: point = p
       var res: Dictionary = TrackSource.build(world_root, point)   # uses OWWorld when present
       if str(res["note"]) != "": print(res["note"])
       var session = load("res://trains/scripts/train_session.gd").new()
       world_root.add_child(session)
       session.setup(core, train_index, res["path"])               # 0..4: Class 66, HST, 158, 390, 08
       session.set_camera_mode("chase")                           # or "cab", "side"
       session.lights_on = true
   )
   ```

   `TrainSession` then does everything each frame: reads the keys, steps the
   physics (`TrainSim.step(dt, grade, limit)`), places every vehicle on the
   path, moves the cab needles and levers, sets the lamps, positions the
   camera, and updates the HUD, minimap and cab readouts.
4. Real line: `TrackSource.build()` checks for the `OWWorld` class (the world
   core GDExtension from `main-rc-cpp`). When `OWWorld` is loaded and a data
   cache is set (`OW_CACHE` or `LINUX_TRAINSIM_OPENWORLD_DIR`), it builds the
   OpenStreetMap corridor and Copernicus DEM ground around the start point,
   hands `TrainEnv` PBR materials to `world.set_material()` (ground, ballast,
   sleeper, rail, steel, buffer) and turns `world.route_polyline(2.0, 0, 0)`
   into a `TrainPath` with `TrainPath.from_world()`. There is no demo or
   fallback line: if the world core or its cache is missing, `path` is null
   and `res["note"]` says why. Start points come from
   `TrackSource.all_points()` (the real-world points in
   `res://scenarios/*.json`); the Tuebingen yard has `"debug": true` and is
   returned by `TrackSource.debug_points()` only when `OW_DEBUG_POINT` names
   its area (`tuebingen` or `all`). It never appears in the menu.
5. `ui/*.gd` are plain `Control` nodes; `TrainSession` creates the HUD and
   minimap under its own `CanvasLayer`, and the start menu goes in its own
   `CanvasLayer` above it. They can also be used alone
   (`hud.update_state(dict)`, `minimap.set_route(...)`, `minimap.set_train(...)`).
6. Keys: `W`/`S` throttle up/down (with the brake released first, as a driver
   would), `D` brake apply, `A` brake release, `R` reverser (only when
   stopped), `Space` horn, `E` emergency brake, `H` lights, `C` camera,
   `1` cab, `2` chase, `3` side, `F12` hide HUD. Set `input_enabled = false`
   when the game wants to drive the train itself: `sim.set_throttle(n)`,
   `sim.set_brake(n)`, `sim.set_reverser(0 forward / 1 neutral / 2 reverse)`.
   Start menu: mouse (route, activity, locomotive/consist, starting at,
   heading to, time, weather, Start), or arrow keys/Enter to pick and start;
   `Esc` goes back to the menu, `F3` shows FPS, `F9` resumes/replays.
7. In the merged project (`godot/`): copy `trains/` and `ui/` into `godot/`.
   Proof-only files that can be removed from a merged copy:
   `trains/project.godot`, `trains/proof/` and the `trains/ui` symlink (the
   real `ui/` folder is `res://ui`). The merged project keeps its own main
   scene and data/lineside/native folders; `trains/` and `ui/` need nothing
   else from them.

For steps that belong to the game (scoring, missions, signals), read from the
session: `session.sim` (speed, notches, gauges, traction/brake force,
stopping distance, speeding flag, auto-brake flag), `session.cam`,
`session.rig.cab`, `session.path`, `session.info`.

## Godot classes in the extension

- `TrainCore` — `train_count()`, `train_info(i)`, `build_train(i)` →
  `TrainModel`, `build_cab(id)` → `CabInterior`, `cab_info(id)`,
  `new_sim(i)` → `TrainSim`, `reverser_text(rev)`, `val_id(name)`.
- `TrainModel` (Node3D) — `vehicle(i)` (one Node3D per vehicle, centred on its
  own origin, +Z forward), `vehicle_count()`, `center_offsets`,
  `set_wheel_distance(metres)` (spins the wheel sets).
- `CabInterior` (Node3D) — `refresh(throttle, brake, reverser, speed_kmh,
  brake_pipe_psi, brake_cyl_psi, main_res_psi, amps, fuel_pct, load_pct)`,
  `set_lamps(green, caution, danger, aws)`.
- `TrainSim` (RefCounted) — `step(dt, grade_pct, limit_kmh)`, `notch_up()`,
  `notch_down()`, `brake_apply()`, `brake_release()`, `cycle_reverser()`,
  `emergency_brake()`, `set_throttle/brake/reverser`, `set_s_front`,
  `set_speed_mps`, `get_speed_mps`, `speed_kmh()`, `speed_mph()`,
  `consist_length()`, `car_s(i)`, `brake_pipe_psi()`, `brake_cyl_psi()`,
  `main_res_psi()`, `amps()`, `fuel_pct()`, `load_pct()`, `traction_kn()`,
  `brake_force_kn()`, `wheel_distance_m()`, `speeding()`,
  `auto_brake_active()`, `distance_to_stop_m()`, `set_enforce_speed_limit(b)`.

## Trains (same consists and liveries as the Rust catalog)

| # | Train | Vehicles |
| --- | --- | --- |
| 0 | GBRf Class 66 66752 | Class 66 + 8 HOA coal hoppers |
| 1 | InterCity 125 HST 43159 + 43160 | power car 43159, 4 Mk3 coaches, power car 43160 |
| 2 | Northern Class 158 158 752 | 2-car DMU 158 752 + 158 851 |
| 3 | Avanti Class 390 Pendolino 390 141 | 9-car set (69141, coaches A-F/Shop, 69142) |
| 4 | BR Class 08 Shunter 08 627 | Class 08 |

## Physics (ported from the Rust core)

- Tractive effort: `min(max tractive effort, power / v)` per notch, limited by
  adhesion (Curtius-Kniffler, scaled 1.3), cut off at the train's top speed;
  electric traction uses a quadratic power/notch curve like the Rust core.
- Resistance: Davis A/B/C per vehicle (freight, passenger and light-vehicle
  coefficients) plus starting friction blended in below about 8 km/h.
- Braking: brake-shoe friction that rises as speed falls, so the brake holds a
  parked train; brakes and static friction hold the train until the drive
  force beats them; grades act along the line.
- Speed limit assist: after 3 s more than 5 km/h over the limit the controller
  applies up to two brake notches and releases them again when back within
  1 km/h.
- Air gauges: brake pipe follows the brake handle, the brake cylinder follows
  the reduction, main reservoir recovers slowly. Ammeter, load, fuel and
  wheel rotation are computed from the live state.
- `TrainPath.speed_limit_for(s, consist_length)` gives the lowest limit under
  the whole train, so a long train slows for a restriction before it reaches
  the front.

## Proof (software rendering, no GPU)

The proof run lives in the main project (`godot/core/main.gd`). With
`OW_GAME_SHOTS=<dir>` it opens the start menu, presses Start on the real
Stirling – Dunblane point with the HST 43159, simulates throttle and brake,
and saves sixteen frames (start menu, HST chase/side/cab at Stirling, cab and
chase along the cutting, cutting outside, three level-crossing views, all
Stirling platforms, footbridge, name board) and, when `OW_DEBUG_POINT=tuebingen`
is set, the Tuebingen yard turnouts and yard overhead. It then quits.

Under a headless display use the repo script:

```
OW_CACHE=/tmp/owcache OW_GAME_SHOTS=/tmp/gameshots OW_DEBUG_POINT=tuebingen \
  bash godot/tools/proof_linux.sh <godot binary> --path godot \
  --resolution 1280x720 --audio-driver Dummy
```

It downloads Xvfb and Mesa llvmpipe/lavapipe once into a persistent folder
(`OW_PROOF_ROOT`), starts a private X display and runs Godot's Forward+
renderer on software Vulkan.

## What is ready and what is not

Ready and seen in proof frames: all five consists with liveries, windows,
lights, bogies and wheels; 3D cabs from `cab.ron` with moving needles, levers
and lamps; HUD and minimap in the Rust Open World look; throttle/brake/
reverser, speed limits and the speed limit assist; start menu in the Rust
Open World look; horn sound (two-tone WAV) and headlight beam; sky, sun with
soft shadows, fill light, glow, SSR, SSAO, fog, ACES tonemap and procedural
PBR textures.

Not in yet (gaps against the Rust game):

- The models are rebuilt in C++ from the same catalog, livery colours and
  `cab.ron` data, not copied line for line from the Rust model builders
  (`hst_power_car.rs`, `hst_cab.rs`, `cabview.rs`, ...), so body and cab
  details are simpler: cab instruments are plain faces, tick marks, needles
  and labels without the Rust painted panel/dial textures, and grilles,
  roof gear and underframe parts are reduced.
- Sound: only the horn. No engine, rolling or brake sound.
- Cab view: fixed to the leading vehicle's cab, no mouse look. The view
  stays in the leading cab when the train is reversed. Readouts are on the HUD,
  not in a separate cab bar.
- Rust extras such as missions/scoring, freight loading, doors and the
  launcher's other screens are outside this folder.
- The real-track path through `OWWorld` is wired in `TrackSource.build()` and
  is the only path (no demo line).
