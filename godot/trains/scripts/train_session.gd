extends Node3D
# One drivable train in the scene: driving controls, physics along the track
# path, 3D cab, HUD, minimap, camera views and cab sound.
#
# Plug-in: add a Node3D with this script, then call
#     session.setup(train_core, train_index, track_path, store)
# See godot/trains/README.md.
#
# Keys: W/S throttle, D/A brake, R reverser, E emergency, H headlight,
# Space horn (one chime), C camera, 1 cab, 2 chase, 3 side, F3 FPS counter,
# F12 hide HUD, V look straight ahead (cab mouse look: hold right button).

const CAMERA_MODES := ["chase", "cab", "side"]
const CAMERA_NAMES := {"chase": "Chase", "cab": "Cab", "side": "Side"}
const BASE_MOUSE_SENSITIVITY := 0.0026
const CAB_PITCH_DEFAULT := -0.02
const REVERSER_KEYS := ["Forward", "Neutral", "Reverse"]

var core
var sim
var rig
var path
var world = null  # OWWorld node; streamed tiles follow the train
var hud
var minimap
var cam: Camera3D
var info := {}
var store
var conditions = null
var aws_enabled := false
var use_osm_openworld := true
var train_index := 1
var camera_mode := "chase"
var input_enabled := true
var lights_on := true
var clock_s := 43200.0  # 12:00:00 clock shown on the HUD
var elapsed_s := 0.0
var sound
# Driver's head in cab view (radians): look_yaw positive turns right,
# look_pitch positive looks up (the Rust mode's cab_yaw / cab_pitch).
var look_yaw := 0.0
var look_pitch := CAB_PITCH_DEFAULT
var look_yaw_limit := deg_to_rad(70.0)
var look_pitch_limit := deg_to_rad(35.0)
var look_base_yaw := 0.0     # radians, from the cab's start direction
var look_base_pitch := 0.0   # radians, positive looks down
var _cam_index := 0
var _headlight: SpotLight3D
# Save.ron version 2 hooks: camera pose fields and per-car state. Later jobs
# fill the chase/free camera controls and the per-car physics restore.
var chase_yaw := 0.0
var chase_pitch := 0.30
var chase_distance := 27.0
var free_pos = null
var free_yaw := 0.0
var free_pitch := 0.0
var _saved_car_state := {}


func setup(core_obj, index: int, track_path, store_obj = null) -> void:
	core = core_obj
	train_index = index
	path = track_path
	store = store_obj
	info = core.train_info(index)
	sim = core.new_sim(index)
	sim.set_s_front(minf(path.length - 10.0, sim.consist_length() + 60.0))
	sim.set_brake(0)
	sim.set_reverser(0)

	var dir: String = get_script().resource_path.get_base_dir()
	rig = load(dir + "/train_rig.gd").new()
	add_child(rig)
	rig.setup(core, index)

	# Cab look limits from the cab description (degrees).
	look_base_yaw = deg_to_rad(float(rig.cab_info.get("start_yaw", 0.0)))
	var start_pitch: float = float(rig.cab_info.get("start_pitch", 0.0))
	if str(rig.cab_info.get("id", "")) != "hst":
		start_pitch += 7.0
	look_base_pitch = deg_to_rad(start_pitch)
	look_yaw_limit = deg_to_rad(maxf(5.0, float(rig.cab_info.get("limit_yaw", 70.0))))
	look_pitch_limit = deg_to_rad(maxf(5.0, float(rig.cab_info.get("limit_pitch", 35.0))))

	cam = Camera3D.new()
	cam.fov = 62.0
	cam.near = 0.08
	cam.far = 6000.0
	add_child(cam)
	cam.make_current()

	# UI: quiet Rust-style HUD top-left and route mini map bottom-right.
	var ui_layer := CanvasLayer.new()
	ui_layer.layer = 5
	add_child(ui_layer)
	hud = load("res://ui/hud.gd").new()
	ui_layer.add_child(hud)
	minimap = load("res://ui/minimap.gd").new()
	ui_layer.add_child(minimap)
	hud.visible = true
	minimap.set_route(path.minimap_points(), null, path.length)
	if store != null:
		hud.show_fps = bool(store.settings.get("show_fps", false))
		aws_enabled = bool(store.settings.get("aws_enabled", false))
		use_osm_openworld = bool(store.settings.get("use_osm_openworld", true))

	if rig.cab != null:
		rig.cab.set_lamps(true, false, false, true)

	# Headlight beam on the leading vehicle (H key).
	var front_len: float = 10.0
	if not info.is_empty() and int(info["vehicles"].size()) > 0:
		front_len = float(info["vehicles"][0]["length_m"]) * 0.5
	_headlight = SpotLight3D.new()
	_headlight.light_color = Color(1.0, 0.95, 0.82)
	_headlight.light_energy = 6.0
	_headlight.spot_range = 140.0
	_headlight.spot_angle = 24.0
	_headlight.spot_attenuation = 1.2
	_headlight.shadow_enabled = false
	rig.lead_vehicle.add_child(_headlight)
	_headlight.position = Vector3(0.0, 1.55, front_len + 0.35)
	_headlight.rotation_degrees = Vector3(-2.0, 180.0, 0.0)

	# Cab sound: the Rust Open World sounds (loops + horn + rail joints).
	sound = load(dir + "/cab_sound.gd").new()
	sound.name = "CabSound"
	add_child(sound)
	sound.setup(store, info, sim.loco_center_offset())
	_place()
	_update_sound(0.0)


func _process(delta: float) -> void:
	if sim == null:
		return
	var dt: float = minf(delta, 0.1)
	if conditions != null:
		clock_s = fposmod(float(conditions.time.get("local_time", clock_s / 3600.0)), 24.0) * 3600.0
	else:
		clock_s = fposmod(clock_s + dt, 86400.0)
	elapsed_s += dt
	var sf: float = sim.get_s_front()
	var smp: Dictionary = path.sample(sf)
	sim.step(dt, float(smp["grade"]), path.speed_limit_for(sf, sim.consist_length()))
	if sim.get_s_front() > path.length:
		sim.set_s_front(path.length)
		sim.set_speed_mps(0.0)
	_stream_update(false)
	_place()
	_update_camera()
	_push_ui()
	_update_sound(dt)


func _stream_s() -> float:
	return sim.get_s_front() + float(world.route_first_s())


# Tell the world where the train is so it loads tiles ahead and unloads tiles
# far behind. flush=true loads the window at once (start and teleports).
func _stream_update(flush: bool) -> void:
	if world != null and sim != null and world.has_method("update_stream"):
		world.update_stream(_stream_s(), flush)


func _place() -> void:
	rig.place(sim, path)
	rig.update_cab(sim)
	rig.set_cab_visible(camera_mode == "cab")
	if _headlight != null:
		_headlight.visible = lights_on


func _update_sound(dt: float) -> void:
	if sound == null or sim == null:
		return
	var s_loco: float = clampf(sim.get_s_front() - sim.loco_center_offset(), 0.0, path.length)
	var loco_pos: Vector3 = path.sample(s_loco)["pos"]
	# Bogie positions for the 3D rolling, clack and squeal layers: the front
	# and rear bogie of every vehicle, at wheel height.
	var wheels: Array = []
	var nv: int = int(info.get("vehicles", []).size())
	for i in range(nv):
		var half_len: float = float(info["vehicles"][i].get("length_m", 20.0)) * 0.5
		var car_s: float = sim.car_s(i)
		var bogie: float = clampf(half_len * 0.62, 2.0, 7.5)
		for k in range(2):
			var sb: float = clampf(car_s + (bogie if k == 0 else -bogie), 0.0, path.length)
			var bp: Vector3 = path.sample(sb)["pos"]
			wheels.append({"s": sb, "pos": bp + Vector3(0.0, 0.6, 0.0), "car": i, "front": k == 0})
	sound.update_sound(dt, sim.get_s_front(), sim.speed_kmh(), sim.get_throttle(), sim.get_brake(), loco_pos, wheels)


# Re-place the train, camera and UI right now (used by the proof after a
# scripted run, or by the game after teleporting the train).
func refresh_view() -> void:
	if sim == null:
		return
	_stream_update(true)
	_place()
	_update_camera()
	_push_ui()
	_update_sound(0.0)


# --- mouse look in the cab ---------------------------------------------------

func _apply_look(dx: float, dy: float) -> void:
	var sens: float = BASE_MOUSE_SENSITIVITY
	if store != null:
		sens *= clampf(float(store.settings.get("mouse_sensitivity", 1.0)), 0.2, 4.0)
	look_yaw = clampf(look_yaw + dx * sens, -look_yaw_limit, look_yaw_limit)
	look_pitch = clampf(look_pitch - dy * sens, -look_pitch_limit, look_pitch_limit)


# V: look straight ahead again (back to the forward view).
func reset_look() -> void:
	look_yaw = 0.0
	look_pitch = CAB_PITCH_DEFAULT


func look_forward() -> bool:
	return absf(look_yaw) < 0.0001 and absf(look_pitch - CAB_PITCH_DEFAULT) < 0.0001


func _unhandled_input(event: InputEvent) -> void:
	if not input_enabled:
		return
	if event is InputEventMouseMotion:
		var mm: InputEventMouseMotion = event
		if camera_mode == "cab" and (mm.button_mask & MOUSE_BUTTON_MASK_RIGHT) != 0:
			_apply_look(mm.relative.x, mm.relative.y)
		return
	if event is InputEventKey:
		var k: InputEventKey = event
		if k.keycode == KEY_SPACE:
			if k.pressed and not k.echo and sound != null:
				sound.play_horn()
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
				_set_camera(CAMERA_MODES[_cam_index])
			KEY_1:
				_cam_index = 1
				_set_camera("cab")
			KEY_2:
				_cam_index = 0
				_set_camera("chase")
			KEY_3:
				_cam_index = 2
				_set_camera("side")
			KEY_V:
				reset_look()
			KEY_F3:
				toggle_fps()
			KEY_F12:
				hud.visible = not hud.visible
				minimap.visible = hud.visible


# F3 and the Options dialog share this: toggle the FPS counter and remember it.
# Apply the Options settings that touch this drive right away.
func apply_options() -> void:
	if store == null:
		return
	aws_enabled = bool(store.settings.get("aws_enabled", false))
	use_osm_openworld = bool(store.settings.get("use_osm_openworld", true))
	if sim != null:
		sim.set_enforce_speed_limit(bool(store.settings.get("enforce_speed_limit", true)))
	if hud != null:
		hud.show_fps = bool(store.settings.get("show_fps", false))
		hud.queue_redraw()


func toggle_fps() -> void:
	if hud == null:
		return
	hud.toggle_fps()
	if store != null:
		store.settings["show_fps"] = hud.show_fps
		store.save_settings()


func _set_camera(mode: String) -> void:
	camera_mode = mode
	_cam_index = CAMERA_MODES.find(mode)
	if _cam_index < 0:
		_cam_index = 0
	if store != null:
		store.settings["camera_mode"] = CAMERA_NAMES.get(mode, "Chase")
		store.save_settings()


func set_camera_mode(mode: String) -> void:
	camera_mode = mode
	_cam_index = CAMERA_MODES.find(mode)
	if _cam_index < 0:
		_cam_index = 0


func _update_camera() -> void:
	if cam != null and not cam.current:
		cam.make_current()
	var lt: Transform3D = rig.lead_vehicle.global_transform
	var ll: float = 18.0
	if not info.is_empty():
		ll = float(info["vehicles"][0]["length_m"])
	if camera_mode == "cab":
		var eye: Vector3 = rig.cab_eye_global()
		# Head angles on top of the cab's start direction; the cab eye point
		# itself is not moved.
		var yaw: float = look_base_yaw - look_yaw
		var pitch: float = look_base_pitch - look_pitch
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
		var high: float = clampf(0.26 * ll + 1.9, 4.2, 5.4)
		var p: Vector3 = lt * Vector3(-(1.1 + 0.05 * ll), high, -back)
		cam.global_position = p
		var target: Vector3 = lt * Vector3(0.0, 2.2, 0.3 * ll + 1.0)
		cam.look_at(target, (lt.basis.y).normalized())
		cam.fov = 62.0
		cam.near = 0.1


func _push_ui() -> void:
	var sf: float = sim.get_s_front()
	var lim: float = path.speed_limit_for(sf, sim.consist_length())
	var rv: int = sim.get_reverser()
	var smp: Dictionary = path.sample(sf)
	var wlabel := "Clear"
	if conditions != null:
		wlabel = str(conditions.weather_state.get("kind", "Clear"))
	elif store != null:
		var wl := str(store.settings.get("weather", "Clear")).strip_edges().to_lower()
		if wl == "rain" or wl == "overcast, rain" or wl == "overcast" or wl == "cloudy":
			wlabel = "Rain"
		elif wl == "fog":
			wlabel = "Fog"
		elif wl == "snow":
			wlabel = "Snow"
		else:
			wlabel = "Clear"
	var d := {
		"name": str(info["name"]),
		"number": str(info["number"]),
		"speed_kmh": sim.speed_kmh(),
		"speed_mph": sim.speed_mph(),
		"speed_unit": str(store.settings.get("speed_unit", "Kmh")) if store != null else "Kmh",
		"aws_enabled": aws_enabled,
		"weather": wlabel,
		"limit_kmh": lim,
		"next_limit": _next_limit_ahead(sf, lim),
		"throttle": sim.get_throttle(),
		"brake": sim.get_brake(),
		"reverser_label": str(core.reverser_text(rv)).to_upper(),
		"reverser_dir": rv,
		"speeding": sim.speeding(),
		"auto_brake": sim.auto_brake_active(),
		"traction_kn": sim.traction_kn(),
		"brake_kn": sim.brake_force_kn(),
		"pipe_psi": sim.brake_pipe_psi(),
		"cyl_psi": sim.brake_cyl_psi(),
		"camera": camera_mode,
		"grade": float(smp.get("grade", 0.0)),
		"clock_s": clock_s,
		"s": sf,
		"length": path.length,
	}
	hud.update_state(d)
	var pos: Vector3 = smp["pos"]
	minimap.set_train(Vector2(pos.x, pos.z), float(smp["heading"]), sf, lim)


# Next lower limit ahead of the train front on the path: [distance_m, limit_kmh]
# or null when the line keeps the current limit to the end.
func _next_limit_ahead(sf: float, cur: float) -> Variant:
	var n: int = path.s_arr.size()
	if n < 2:
		return null
	var i: int = path._segment_index(clampf(sf, 0.0, path.length))
	for k in range(i + 1, n):
		var l: float = path.l_arr[k]
		if absf(l - cur) > 0.5:
			return [maxf(0.0, path.s_arr[k] - sf), l]
	return null


# --- saves -------------------------------------------------------------------

func _canon_weather(v: Variant) -> String:
	var s := str(v).strip_edges().to_lower()
	if s == "rain" or s == "overcast, rain" or s == "overcast" or s == "cloudy":
		return "Rain"
	if s == "fog":
		return "Fog"
	if s == "snow":
		return "Snow"
	return "Clear"


# Snapshot of the driving state in the Rust save.ron layout (version 2).
func save_snapshot(point_id: String, route_name: String, route_index: int) -> Dictionary:
	var rv: int = sim.get_reverser()
	var nv: int = int(info.get("vehicles", []).size())
	var spd: float = sim.get_speed_mps()
	var pipe: float = sim.brake_pipe_psi()
	var cyl: float = sim.brake_cyl_psi()
	var car_s: Array = []
	var car_v: Array = []
	var slack: Array = []
	var pipe_arr: Array = []
	var cyl_arr: Array = []
	var tilt: Array = []
	for i in range(nv):
		car_s.append(float(sim.car_s(i)))
		car_v.append(spd)
		slack.append(0.0)
		pipe_arr.append(pipe)
		cyl_arr.append(cyl)
		tilt.append(0.0)
	var weather := _canon_weather(store.settings.get("weather", "Clear")) if store != null else "Clear"
	var branches: Array = []
	if store != null and store.settings.get("branch_switches", []) is Array:
		branches = store.settings.get("branch_switches", []).duplicate()
	return {
		"version": 2,
		"route_name": route_name,
		"route_index": route_index,
		"train_name": str(info["name"]),
		"train_index": train_index,
		"start_point": point_id,
		"s_front": sim.get_s_front(),
		"speed_mps": spd,
		"throttle": sim.get_throttle(),
		"brake": sim.get_brake(),
		"reverser": REVERSER_KEYS[clampi(rv, 0, 2)],
		"camera_mode": CAMERA_NAMES.get(camera_mode, "Chase"),
		# Camera pose hooks (chase / free).
		"chase_yaw": chase_yaw,
		"chase_pitch": chase_pitch,
		"chase_distance": chase_distance,
		"cab_yaw": look_yaw,
		"cab_pitch": look_pitch,
		"free_pos": free_pos.duplicate() if free_pos is Array else null,
		"free_yaw": free_yaw,
		"free_pitch": free_pitch,
		"drive_mode": "Explore",
		"in_game_time_s": elapsed_s,
		# Per-car hooks, filled from the current sim state.
		"car_s_m": car_s,
		"car_speed_mps": car_v,
		"coupler_slack_m": slack,
		"brake_pipe_psi": pipe_arr,
		"brake_cylinder_psi": cyl_arr,
		"tilt_rad": tilt,
		"brake_command": float(clampi(sim.get_brake(), 0, 5)) / 5.0,
		"time_of_day": fposmod(clock_s / 3600.0, 24.0),
		"weather": weather,
		"branch_switches": branches,
	}


# Put the session back into a saved state (Resume).
func apply_save(d: Dictionary) -> void:
	if sim == null: return
	sim.set_s_front(clampf(float(d.get("s_front", 0.0)), 0.0, path.length))
	sim.set_speed_mps(clampf(float(d.get("speed_mps", 0.0)), 0.0, 149.0))
	sim.set_throttle(clampi(int(d.get("throttle", 0)), 0, 8))
	sim.set_brake(clampi(int(d.get("brake", 0)), 0, 5))
	var rev: String = str(d.get("reverser", "Forward"))
	sim.set_reverser(maxi(0, REVERSER_KEYS.find(rev)))
	elapsed_s = maxf(0.0, float(d.get("in_game_time_s", 0.0)))
	clock_s = fposmod(float(d.get("time_of_day", 12.0)), 24.0) * 3600.0
	look_yaw = clampf(float(d.get("cab_yaw", 0.0)), -look_yaw_limit, look_yaw_limit)
	look_pitch = clampf(float(d.get("cab_pitch", CAB_PITCH_DEFAULT)), -look_pitch_limit, look_pitch_limit)
	# Camera pose hooks.
	chase_yaw = float(d.get("chase_yaw", chase_yaw))
	chase_pitch = float(d.get("chase_pitch", chase_pitch))
	chase_distance = clampf(float(d.get("chase_distance", chase_distance)), 1.0, 300.0)
	var fp = d.get("free_pos", null)
	free_pos = fp.duplicate() if fp is Array and fp.size() == 3 else null
	free_yaw = float(d.get("free_yaw", free_yaw))
	free_pitch = float(d.get("free_pitch", free_pitch))
	# Per-car hooks: keep the saved lists for later jobs; TrainCore has no
	# per-car restore setters yet.
	_saved_car_state = {
		"car_s_m": d.get("car_s_m", []),
		"car_speed_mps": d.get("car_speed_mps", []),
		"coupler_slack_m": d.get("coupler_slack_m", []),
		"brake_pipe_psi": d.get("brake_pipe_psi", []),
		"brake_cylinder_psi": d.get("brake_cylinder_psi", []),
		"tilt_rad": d.get("tilt_rad", []),
		"brake_command": float(d.get("brake_command", 0.0)),
	}
	# Clock and weather hooks: put saved values back into settings.
	if store != null:
		store.settings["time_of_day"] = fposmod(float(d.get("time_of_day", 12.0)), 24.0)
		store.settings["weather"] = _canon_weather(d.get("weather", "Clear"))
		var bs = d.get("branch_switches", [])
		if bs is Array:
			store.settings["branch_switches"] = bs.duplicate()
	set_camera_mode(str(d.get("camera_mode", "Chase")).to_lower())
	refresh_view()


# --- helpers for the proof scene and the merged game -----------------------

# Drive the train forward by a number of simulated seconds (no rendering).
func simulate(seconds: float) -> void:
	if sim == null:
		return
	var steps: int = int(seconds / 0.05)
	if conditions != null:
		conditions.update(seconds, store)
		clock_s = fposmod(float(conditions.time.get("local_time", 0.0)), 24.0) * 3600.0
	else:
		clock_s = fposmod(clock_s + seconds, 86400.0)
	elapsed_s += seconds
	for i in range(steps):
		var sf: float = sim.get_s_front()
		var smp: Dictionary = path.sample(sf)
		sim.step(0.05, float(smp["grade"]), path.speed_limit_for(sf, sim.consist_length()))
		_stream_update(true)
	_place()
	_push_ui()
	_update_sound(0.0)
