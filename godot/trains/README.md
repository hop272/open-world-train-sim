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
| `trains/scripts/` | `train_path.gd` (track path: position, heading, grade and speed limit along the line, built-in routes, `from_world()` for the world core), `train_rig.gd` (model + cab on the path, camera helpers), `train_session.gd` (driving input, physics step, HUD, minimap, camera views, horn sound, headlight beam), `train_env.gd` (sky, sun, fog, glow, SSAO, SSR, ACES tonemap, procedural albedo/normal textures and PBR materials), `track_source.gd` (start points and track source: real line from `OWWorld`, scenario files, built-in lines) |
| `ui/` | `hud.gd` (speed, limit, notches, train state, controls line), `minimap.gd` (track map with the train marker), `cab_overlay.gd` (cab readout bar), `start_menu.gd` (Open World launcher), `fonts/` (Liberation Sans, OFL) |
| `trains/proof/` | Pre-merge proof scene and standalone demo (`main.gd`, `main.tscn`): menu, then driving with the menu's start point |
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
   into a `TrainPath` with `TrainPath.from_world()`. If the world core or its
   cache is missing, the built-in demo line is used and `res["note"]` says
   why. Scenario files `res://scenarios/*.json` are also offered as start
   points. The proof project has no `OWWorld`, so this branch always drives
   the built-in lines; the world path is not tested on this branch.
5. `ui/*.gd` are plain `Control` nodes; `TrainSession` creates HUD, minimap
   and cab readouts under its own `CanvasLayer`, and the start menu goes in
   its own `CanvasLayer` above it. They can also be used alone
   (`hud.update_state(dict)`, `minimap.set_route(...)`, `minimap.set_train(...)`).
6. Keys: `W`/`S` throttle up/down (with the brake released first, as a driver
   would), `D` brake apply, `A` brake release, `R` reverser (only when
   stopped), `Space` horn, `E` emergency brake, `H` lights, `C` camera,
   `1` cab, `2` chase, `3` side, `F12` hide HUD. Set `input_enabled = false`
   when the game wants to drive the train itself: `sim.set_throttle(n)`,
   `sim.set_brake(n)`, `sim.set_reverser(0 forward / 1 neutral / 2 reverse)`.
   Start menu: mouse (click route, start point pin, train list, START
   DRIVING), or arrows/Enter to start.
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

`godot --path godot/trains -- --shots <dir> [--trains 1,0,2,3,4]
[--views chase,side,cab] [--menu] [--flow] [--sim 45]` builds the built-in
Pennine line, puts each listed train on it with 45 s or 30 s of simulated
driving (reverser forward, notch 6) and saves `train<i>_<view>.png`.
`--menu` saves `menu.png` (Stirling – Dunblane pin, HST selected) and
`menu_route.png` (North Pennine Main Line, Class 390), and runs a menu test;
`--flow` also presses START DRIVING in the menu, drives 35 s and saves
`flow_drive.png`. Without `--shots` the same scene opens the start menu and
starts a driving session from the picked train and line.

Under a headless display use the repo script:

```
bash godot/trains/tools/proof_linux.sh <godot binary> \
    --path godot/trains --resolution 1280x720 --audio-driver Dummy \
    -- --shots /tmp/shots --trains 1,0 --views chase,side,cab --menu --flow
```

It downloads Xvfb and Mesa llvmpipe/lavapipe once into a persistent folder
(`OW_PROOF_ROOT`), starts a private X display and runs Godot's Forward+
renderer on software Vulkan.

## What is ready and what is not

Ready and seen in proof frames: all five consists with liveries, windows,
lights, bogies and wheels; 3D cabs from `cab.ron` with moving needles, levers
and lamps; the cab readout bar, HUD and minimap; throttle/brake/reverser,
speed limits and the speed limit assist; start menu with train and line
choice; horn sound (two-tone WAV) and headlight beam; sky, sun with soft
shadows, glow, SSR, SSAO, fog, ACES tonemap and procedural PBR textures.

Not in yet (gaps against the Rust game):

- The models are rebuilt in C++ from the same catalog, livery colours and
  `cab.ron` data, not copied line for line from the Rust model builders
  (`hst_power_car.rs`, `hst_cab.rs`, `cabview.rs`, ...), so body and cab
  details are simpler: cab instruments are plain faces, tick marks, needles
  and labels without the Rust painted panel/dial textures, and grilles,
  roof gear and underframe parts are reduced.
- Sound: only the horn. No engine, rolling or brake sound.
- Cab view: fixed to the leading vehicle's cab, no mouse look, and on some
  cabs the dash shelf hides the top of the dial row (the readouts stay in the
  bottom bar). The view stays in the leading cab when the train is reversed.
- Rust extras such as missions/scoring, freight loading, doors and the
  launcher's other screens are outside this folder.
- The real-track path through `OWWorld` (main-rc-cpp) is wired in
  `TrackSource.build()` but not run on this branch, which has no world core.
