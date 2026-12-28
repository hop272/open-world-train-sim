# Trains for Godot 4 (C++ core)

This folder holds the train part of Open World Train Sim for the Godot 4
project: the five built-in trains, their 3D cabs, the driving physics, the HUD
and the track minimap. Everything is in C++ (a GDExtension built with
godot-cpp) plus a few GDScript helpers. The Rust game is not touched.

## Folders

| Path | What it is |
| --- | --- |
| `trains/native/` | C++ core: `train_core.h/.cpp` (math, meshes, train catalog, physics), `train_models.cpp` (vehicle bodies, liveries, bogies, wheels), `train_cabs.cpp` (cab interiors from `cab_data.h`), `train_extension.cpp` (Godot classes), `cab_data.h` (generated from the cab descriptions), `tools/gen_cabs.py`, `build.sh` |
| `trains/assets/cabs/*.ron` | The cab descriptions, copied from the Rust repo's `assets/cabs/<id>/cab.ron` (source for `cab_data.h`) |
| `trains/scripts/` | `train_path.gd` (track path: position, heading, grade and speed limit along the line), `train_rig.gd` (model + cab on the path, camera helpers), `train_session.gd` (driving input, physics step, HUD, minimap, camera views) |
| `ui/` | `hud.gd` (speed, limit, notches, train state, controls line), `minimap.gd` (track map with the train marker), `cab_overlay.gd` (cab readout bar) |
| `trains/proof/` | Small pre-merge test project scene that renders cab, chase and side frames for every train with `tools/proof_display.sh` |

## Build the C++ extension

Needs godot-cpp at the 4.3 branch (its static library built once with scons):
`GODOT_CPP=/path/to/godot-cpp bash godot/trains/native/build.sh`.
This writes `godot/trains/native/bin/libtrain_core.linux.template_debug.x86_64.so`
(the folder `native/bin/` is not committed; build it after a fresh clone).
`scons` puts an extra `gdextension_dir`/`build` folder in `native/`; only the
final `.so` is used.

If you change a cab description, run `python3 godot/trains/native/tools/gen_cabs.py`
first: it rewrites `native/cab_data.h`.

## How it plugs into a Godot project

1. Keep `godot/trains/` and `godot/ui/` in the project (so in the merged
   project they are `res://trains/...` and `res://ui/...`).
2. Register the extension: `trains/native/train_core.gdextension` already
   points to `res://trains/native/bin/libtrain_core.linux.template_debug.x86_64.so`.
   Godot picks GDExtensions up when the editor imports the project. From a
   shell run once: `godot --headless --path godot --import` (this writes
   `.godot/extension_list.cfg`).
3. Add a `Node3D` with `res://trains/scripts/train_session.gd` to the scene
   and call, after it is in the tree:

   ```gdscript
   var core = ClassDB.instantiate("TrainCore")
   var path = load("res://trains/scripts/train_path.gd").demo()
   # or build your own line: add_straight / add_curve, or set_samples()
   # with the track owner's samples (s, x, y, z, heading, grade, limit).
   session.setup(core, 1, path)          # 0..4: Class 66, HST, Class 158, Class 390, Class 08
   session.set_camera_mode("cab")        # "chase", "cab", "side"
   ```

   `TrainSession` then does everything each frame: reads the keys, steps the
   physics (`TrainSim.step(dt, grade, limit)`), places every vehicle on the
   path, moves the cab needles and levers, sets the lamps, positions the
   camera, and updates the HUD, minimap and cab readouts.
4. `ui/*.gd` are plain `Control` nodes; `TrainSession` creates them under its
   own `CanvasLayer`, so nothing else is needed. They can also be used alone
   (`hud.update_state(dict)`, `minimap.set_route(...)`, `minimap.set_train(...)`).
5. Keys: `W`/`S` throttle up/down (with the brake released first, as a driver
   would), `D` brake apply, `A` brake release, `R` reverser (only when
   stopped), `Space` horn, `E` emergency brake, `H` lights, `C` camera,
   `1` cab, `2` chase, `3` side, `F12` hide HUD. Set `input_enabled = false`
   when the game wants to drive the train itself (for example a menu or a
   scripted run): `sim.set_throttle(n)`, `sim.set_brake(n)`,
   `sim.set_reverser(0 forward / 1 neutral / 2 reverse)`.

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

`godot --path godot/trains -- --shots <dir> [--trains 1,0,2,3,4]` builds a
demo line (straights and curves, limits from 80 to 200 km/h), puts a train on
it at speed (reverser forward, notch 6, 45 s of simulated time) and saves
`train<i>_cab.png`, `train<i>_chase.png`, `train<i>_side.png` for each train.

Under a headless display use the repo script:

```
tools/proof_display.sh <godot binary> --path godot/trains --audio-driver Dummy -- --shots /tmp/shots
```

## Pre-merge test project vs merged project

`godot/trains/` is its own Godot project (it has `project.godot`) whose root
is the trains folder, so `res://native/...`, `res://scripts/...` and
`res://ui` (a symlink to `../ui`) work before the merge. For the merged
project (`godot/project.godot`), delete or ignore these proof-only files:
`trains/project.godot`, `trains/train_core_test.gdextension`, `trains/proof/`
and the `trains/ui` symlink; keep `trains/native/train_core.gdextension`.

## What is not in yet

- A real track: the proof uses its own demo path and a ribbon of ground,
  ballast, rails and sleepers. Plug the project core's track in with
  `TrainPath.set_samples()`.
- Horn and light switches are state flags on the session (`horn`, `lights_on`)
  drawn on the HUD; there is no horn sound and no headlight beam yet.
- The cab camera is fixed to the leading vehicle. On a train that is driven
  from the other cab (reversed), the view stays in the leading cab.
- Mouse look in the cab is not wired (the limits come from the cab data).
- Cab instruments are plain faces, tick marks, needles and labels; the Rust
  game's painted instrument textures are not reproduced.
