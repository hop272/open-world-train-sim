extends Node3D
# One drivable train in the scene: driving controls, physics along the track
# path, 3D cab, HUD, minimap and camera views.
#
# Plug-in: add a Node3D with this script, then call
#     session.setup(train_core, train_index, track_path)
# See godot/trains/README.md.

const CAMERA_MODES := ["chase", "cab", "side"]
const VAL_NAMES := ["SpeedKmh", "SpeedMph", "ThrottleNotch", "BrakePipeBar", "BrakeCylBar", "MainResBar", "BrakePipePsi", "BrakeCylPsi", "MainResPsi", "Amps", "Fuel", "Reverser", "LoadPct", "BrakeVacuumInHg"]

var core
var sim
var rig
var path
var hud
var minimap
var overlay
var cam: Camera3D
var info := {}
var train_index := 1
var camera_mode := "chase"
var input_enabled := true
var lights_on := true
var horn := false
var _vid := {}
var _cam_index := 0


func setup(core_obj, index: int, track_path) -> void:
	core = core_obj
	train_index = index
	path = track_path
	info = core.train_info(index)
	sim = core.new_sim(index)
	sim.set_s_front(minf(path.length - 10.0, sim.consist_length() + 60.0))
	sim.set_brake(0)
	sim.set_reverser(0)

	var dir: String = get_script().resource_path.get_base_dir()
	rig = load(dir + "/train_rig.gd").new()
	add_child(rig)
	rig.setup(core, index)

	cam = Camera3D.new()
	cam.fov = 62.0
	cam.near = 0.08
	cam.far = 6000.0
	add_child(cam)
	cam.make_current()

	for n in VAL_NAMES:
		_vid[n] = core.val_id(n)

	# UI: HUD on top, minimap top-right, cab readout bar at the bottom.
	var ui_layer := CanvasLayer.new()
	ui_layer.layer = 5
	add_child(ui_layer)
	hud = load("res://ui/hud.gd").new()
	ui_layer.add_child(hud)
	overlay = load("res://ui/cab_overlay.gd").new()
	ui_layer.add_child(overlay)
	minimap = load("res://ui/minimap.gd").new()
	ui_layer.add_child(minimap)
	hud.visible = true
	overlay.setup(rig.cab_info)
	minimap.set_route(path.minimap_points(), path.l_arr, path.length)

	if rig.cab != null:
		rig.cab.set_lamps(true, false, false, true)
	_place()


func _process(delta: float) -> void:
	if sim == null:
		return
	var dt: float = minf(delta, 0.1)
	var sf: float = sim.get_s_front()
	var smp: Dictionary = path.sample(sf)
	sim.step(dt, float(smp["grade"]), path.speed_limit_for(sf, sim.consist_length()))
	if sim.get_s_front() > path.length:
		sim.set_s_front(path.length)
		sim.set_speed_mps(0.0)
	_place()
	_update_camera()
	_push_ui()


func _place() -> void:
	rig.place(sim, path)
	rig.update_cab(sim)
	rig.set_cab_visible(camera_mode == "cab")
	overlay.visible = camera_mode == "cab"


func _unhandled_input(event: InputEvent) -> void:
	if not input_enabled:
		return
	if event is InputEventKey:
		var k: InputEventKey = event
		if k.keycode == KEY_SPACE:
			horn = k.pressed
			return
		if not k.pressed or k.echo:
			return
		match k.keycode:
			KEY_W:
				sim.notch_up()
			KEY_S:
				sim.notch_down()
			KEY_D:
				sim.brake_apply()
			KEY_A:
				sim.brake_release()
			KEY_R:
				sim.cycle_reverser()
			KEY_E:
				sim.emergency_brake()
			KEY_H:
				lights_on = not lights_on
			KEY_C:
				_cam_index = (_cam_index + 1) % CAMERA_MODES.size()
				camera_mode = CAMERA_MODES[_cam_index]
			KEY_1:
				_cam_index = 1
				camera_mode = "cab"
			KEY_2:
				_cam_index = 0
				camera_mode = "chase"
			KEY_3:
				_cam_index = 2
				camera_mode = "side"
			KEY_F12:
				hud.visible = not hud.visible
				minimap.visible = hud.visible


func set_camera_mode(mode: String) -> void:
	camera_mode = mode
	_cam_index = CAMERA_MODES.find(mode)
	if _cam_index < 0:
		_cam_index = 0


func _update_camera() -> void:
	var lt: Transform3D = rig.lead_vehicle.global_transform
	var ll: float = 18.0
	if not info.is_empty():
		ll = float(info["vehicles"][0]["length_m"])
	if camera_mode == "cab":
		var eye: Vector3 = rig.cab_eye_global()
		var yaw: float = deg_to_rad(float(rig.cab_info.get("start_yaw", 0)))
		var pitch: float = deg_to_rad(float(rig.cab_info.get("start_pitch", 0)) + (0.0 if str(rig.cab_info.get("id", "")) == "hst" else 7.0))
		var b: Basis = lt.basis * Basis.from_euler(Vector3(-pitch, PI + yaw, 0.0))
		cam.global_transform = Transform3D(b, eye)
		cam.fov = 64.0
		cam.near = 0.06
	elif camera_mode == "side":
		var dist: float = clampf(10.0 + ll * 0.72, 13.0, 25.0)
		var p: Vector3 = lt * Vector3(dist, 1.7 + ll * 0.06, -ll * 0.15)
		cam.global_position = p
		var target: Vector3 = lt * Vector3(0.0, 2.0, -minf(4.5, ll * 0.3))
		cam.look_at(target, Vector3.UP)
		cam.fov = 50.0
		cam.near = 0.1
	else:
		# Chase: above and just behind the leading vehicle, looking ahead.
		var back: float = clampf(ll * 0.36, 5.0, 6.8)
		var high: float = clampf(0.30 * ll + 2.0, 4.6, 6.2)
		var p: Vector3 = lt * Vector3(-(1.4 + 0.07 * ll), high, -back)
		cam.global_position = p
		var target: Vector3 = lt * Vector3(0.0, 2.0, 32.0)
		cam.look_at(target, (lt.basis.y).normalized())
		cam.fov = 62.0
		cam.near = 0.1


func _push_ui() -> void:
	var sf: float = sim.get_s_front()
	var lim: float = path.speed_limit_for(sf, sim.consist_length())
	var rv: int = sim.get_reverser()
	var d := {
		"name": str(info["name"]),
		"number": str(info["number"]),
		"speed_kmh": sim.speed_kmh(),
		"speed_mph": sim.speed_mph(),
		"limit_kmh": lim,
		"throttle": sim.get_throttle(),
		"brake": sim.get_brake(),
		"reverser": str(core.reverser_text(rv)),
		"reverser_dir": rv,
		"speeding": sim.speeding(),
		"auto_brake": sim.auto_brake_active(),
		"traction_kn": sim.traction_kn(),
		"brake_kn": sim.brake_force_kn(),
		"stop_m": sim.distance_to_stop_m(),
		"pipe_psi": sim.brake_pipe_psi(),
		"cyl_psi": sim.brake_cyl_psi(),
		"main_psi": sim.main_res_psi(),
		"amps": sim.amps(),
		"fuel": sim.fuel_pct(),
		"load_pct": sim.load_pct(),
		"camera": camera_mode,
		"horn": horn,
		"lights": lights_on,
		"s": sf,
		"length": path.length,
		"grade": float(path.sample(sf)["grade"]),
	}
	hud.update_state(d)
	var pos: Vector3 = path.sample(sf)["pos"]
	minimap.set_train(Vector2(pos.x, pos.z), float(path.sample(sf)["heading"]), sf, lim)
	var vals := {}
	vals[int(_vid["SpeedKmh"])] = "%.0f" % sim.speed_kmh()
	vals[int(_vid["SpeedMph"])] = "%.0f" % sim.speed_mph()
	vals[int(_vid["ThrottleNotch"])] = "%d" % sim.get_throttle()
	vals[int(_vid["BrakePipeBar"])] = "%.1f" % (sim.brake_pipe_psi() / 14.5038)
	vals[int(_vid["BrakeCylBar"])] = "%.1f" % (sim.brake_cyl_psi() / 14.5038)
	vals[int(_vid["MainResBar"])] = "%.1f" % (sim.main_res_psi() / 14.5038)
	vals[int(_vid["BrakePipePsi"])] = "%.0f" % sim.brake_pipe_psi()
	vals[int(_vid["BrakeCylPsi"])] = "%.0f" % sim.brake_cyl_psi()
	vals[int(_vid["MainResPsi"])] = "%.0f" % sim.main_res_psi()
	vals[int(_vid["Amps"])] = "%.0f" % sim.amps()
	vals[int(_vid["Fuel"])] = "%d%%" % roundi(sim.fuel_pct())
	vals[int(_vid["Reverser"])] = str(core.reverser_text(rv))
	vals[int(_vid["LoadPct"])] = "%d%%" % roundi(sim.load_pct())
	vals[int(_vid["BrakeVacuumInHg"])] = "0"
	overlay.update_values(vals)


# --- helpers for the proof scene and the merged game -----------------------

# Drive the train forward by a number of simulated seconds (no rendering).
func simulate(seconds: float) -> void:
	if sim == null:
		return
	var steps: int = int(seconds / 0.05)
	for i in range(steps):
		var sf: float = sim.get_s_front()
		var smp: Dictionary = path.sample(sf)
		sim.step(0.05, float(smp["grade"]), path.speed_limit_for(sf, sim.consist_length()))
	_place()
