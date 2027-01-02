extends Node3D
# One drivable train in the scene: driving controls, physics along the track
# path, 3D cab, HUD, minimap, camera views and cab sound.
#
# Plug-in: add a Node3D with this script, then call
#     session.setup(train_core, train_index, track_path, store)
# See godot/trains/README.md.
#
# Keys: W/S throttle, D/A brake, R reverser, E emergency (free view: raise),
# Space horn, H bell (hold), O mute, -/= volume, F4 sound list, X AWS cancel,
# G switches, Z electric override, U headlights, C cab/chase, 1..6 views,
# B chase snap, T trackside spot, V look ahead, F3 FPS, F11 minimap
# off/small/large, F12 HUD and minimap hide/show.
# Cab mouse look: hold right button. Chase/free: hold right button to orbit.
# Wheel: chase zoom, free move along view. Free camera keys: I/K along line,
# J/L strafe, Q/E lower/raise, Shift boost, N station, M speed limit sign.

const CAMERA_MODES := ["cab", "chase", "side", "overhead", "trackside", "free"]
const CAMERA_NAMES := {"cab": "Cab", "chase": "Chase", "side": "Side", "overhead": "Overhead", "trackside": "Trackside", "free": "Free"}
const TRACKSIDE_LATERAL := [-13.0, 15.0, -18.0]
const FREE_FLY_SPEED := 40.0
const FREE_STRAFE_SPEED := 24.0
const FREE_LIFT_SPEED := 18.0
const FREE_BOOST := 4.0
const BASE_MOUSE_SENSITIVITY := 0.0026
const CAB_PITCH_DEFAULT := -0.02
const REVERSER_KEYS := ["Forward", "Neutral", "Reverse"]
const BRAKE_PIPE_RELEASE_PSI := 90.0
const SIM_STEP := 0.05
const SIM_MAX_FRAME_DT := 2.0
const SIM_MAX_STEPS := 40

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
# Save.ron version 2 fields: camera pose and per-car state.
var chase_yaw := 0.0
var chase_pitch := 0.30
var chase_distance := 27.0
var free_pos = null
var free_yaw := 0.0
var free_pitch := 0.0
var _saved_car_state := {}
var _trackside_spot := 0
var electric_override := false
var sound_list_visible := false
var _sound_overlay: CanvasLayer
var _sound_panel: Control
var _sound_font: Font
var _held_keys := {}
var _sim_accum := 0.0
# Rendered position between two fixed 0.05 s simulation steps: the sim runs at
# 20 Hz and every rendered frame interpolates between its last two states, so
# the train and camera move every frame instead of jumping three times a second.
var _prev_car_s := PackedFloat32Array()
var _prev_s_front := 0.0
var _prev_wheel_m := 0.0
var _render_car_s := PackedFloat32Array()
var _render_s_front := 0.0
var _render_wheel_m := 0.0
var _sim_alpha := 0.0
# End of line: the train brakes for the buffer stop at the end of the built
# line and stops just before it, instead of hitting an invisible wall.
const END_STOP_GAP_M := 1.0
const END_STOP_BRAKE_DECEL := 0.55
const END_STOP_REBOUND_MPS := 0.4
var _end_stop_braking := false
var _end_stop_contacts := 0
var _limit_changes: Array = []
var _blocker_marks: Array = []
var _blocker_cells: Dictionary = {}
var _blocker_built_for = null
const BLOCKER_CELL := 8.0
var _blocker_age := 99.0
# Lightly filtered camera height: route height changes are smooth, and these
# two filters stop any remaining 1 m step or ground clamp from reaching the
# camera in one frame.
var _cam_target_init := false
var _cam_eye_init := false
var _cam_target_y := 0.0
var _cam_eye_y := 0.0
var _station_s: Array = []
var _stations_loaded := false
# Lineside data ahead of the train: stations and signals along this path.
# Each station: {name, s, pos}. Each signal: {s, pos}. Built once per drive.
var _stations_ahead: Array = []
var _signals_ahead: Array = []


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
	# A new drive starts ready to depart: brake pipe charged and brake
	# cylinders empty. The parked state from reset() (brake 5, 64 psi
	# cylinders) would otherwise take 2-3 s of braking away from full power
	# and the train would stay near 0 for the first seconds.
	for i in range(sim.car_count()):
		sim.set_car_brake_pipe_psi(i, BRAKE_PIPE_RELEASE_PSI)
		sim.set_car_brake_cyl_psi(i, 0.0)
	if sim.has_method("set_air_command"):
		sim.set_air_command(0.0)

	var dir: String = get_script().resource_path.get_base_dir()
	rig = load(dir + "/train_rig.gd").new()
	add_child(rig)
	rig.setup(core, index)

	# Cab look limits from the cab description (degrees). Every cab starts at
	# its own start_direction, the same rule as the HST, so the view follows
	# the track tangent at the eye for all trains.
	look_base_yaw = deg_to_rad(float(rig.cab_info.get("start_yaw", 0.0)))
	look_base_pitch = deg_to_rad(float(rig.cab_info.get("start_pitch", 0.0)))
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
	_load_lineside_ahead()
	minimap.set_route(path.minimap_points(), null, path.length, path.s_arr, _stations_ahead, _signals_ahead)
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
	_headlight.light_energy = 20.0
	_headlight.spot_range = 175.0
	_headlight.spot_angle = 28.0
	_headlight.spot_attenuation = 1.0
	_headlight.light_volumetric_fog_energy = 6.0
	_headlight.shadow_enabled = false
	rig.lead_vehicle.add_child(_headlight)
	_headlight.position = Vector3(-0.62, 1.55, front_len + 0.35)
	_headlight.rotation_degrees = Vector3(-2.0, 180.0, 0.0)

	# Cab sound: the Rust Open World sounds (loops + horn + rail joints).
	sound = load(dir + "/cab_sound.gd").new()
	sound.name = "CabSound"
	add_child(sound)
	sound.setup(store, info, sim.loco_center_offset())
	_build_sound_overlay()
	_build_limit_changes()
	_sync_render_to_sim()
	_place()
	_update_sound(0.0)


func _process(delta: float) -> void:
	if sim == null:
		return
	# Fixed 0.05 s simulation steps, driven by real frame time. A slow frame
	# must not stop the train: each frame catches up (up to SIM_MAX_FRAME_DT)
	# instead of advancing only min(delta, 0.1) once.
	var wall: float = clampf(delta, 0.0, SIM_MAX_FRAME_DT)
	if conditions != null:
		clock_s = fposmod(float(conditions.time.get("local_time", clock_s / 3600.0)), 24.0) * 3600.0
	else:
		clock_s = fposmod(clock_s + wall, 86400.0)
	_sim_accum += wall
	var steps: int = 0
	while _sim_accum >= SIM_STEP and steps < SIM_MAX_STEPS:
		_snapshot_prev()
		_step_sim(SIM_STEP)
		_sim_accum -= SIM_STEP
		elapsed_s += SIM_STEP
		steps += 1
		if _end_stop_contact():
			_sim_accum = 0.0
			break
	_interpolate_render()
	_stream_update(false)
	_place(true)
	if camera_mode == "free" and input_enabled:
		_update_free_camera(minf(wall, 0.1))
	_update_camera(wall)
	_push_ui()
	_update_sound(minf(wall, 0.1))


func _stream_s() -> float:
	return sim.get_s_front() + float(world.route_first_s())


func _sync_render_to_sim() -> void:
	var n: int = sim.car_count()
	_prev_car_s.resize(n)
	_render_car_s.resize(n)
	for i in range(n):
		var cs: float = sim.car_s(i)
		_prev_car_s[i] = cs
		_render_car_s[i] = cs
	_prev_s_front = sim.get_s_front()
	_render_s_front = _prev_s_front
	_prev_wheel_m = sim.wheel_distance_m()
	_render_wheel_m = _prev_wheel_m
	_sim_alpha = 0.0


func _snapshot_prev() -> void:
	var n: int = sim.car_count()
	if _prev_car_s.size() != n:
		_prev_car_s.resize(n)
	for i in range(n):
		_prev_car_s[i] = sim.car_s(i)
	_prev_s_front = sim.get_s_front()
	_prev_wheel_m = sim.wheel_distance_m()


func _interpolate_render() -> void:
	var a: float = clampf(_sim_accum / SIM_STEP, 0.0, 1.0)
	_sim_alpha = a
	var n: int = sim.car_count()
	if _render_car_s.size() != n:
		_render_car_s.resize(n)
	for i in range(n):
		var cur: float = sim.car_s(i)
		var prev: float = float(_prev_car_s[i]) if i < _prev_car_s.size() else cur
		_render_car_s[i] = lerpf(prev, cur, a)
	_render_s_front = lerpf(_prev_s_front, sim.get_s_front(), a)
	_render_wheel_m = lerpf(_prev_wheel_m, sim.wheel_distance_m(), a)


# Tell the world where the train is so it loads tiles ahead and unloads tiles
# far behind. flush=true loads the window at once (start and teleports).
func _stream_update(flush: bool) -> void:
	if world != null and sim != null and world.has_method("update_stream"):
		# Travel direction along route s: the tile window and its queue order
		# follow it, so a reversing train gets the full look-ahead on the side
		# it is heading toward.
		var dir := -1.0 if int(sim.get_reverser()) == 2 else 1.0
		world.update_stream(_stream_s(), flush, dir)


# Advance one physics step with the grade at each vehicle's own track position.
func _end_stop_limit_s() -> float:
	return maxf(sim.consist_length() + 2.0, path.length - END_STOP_GAP_M)


# Full brake when the train cannot stop before the buffer stop in the
# remaining distance. The driver sees the brake handle go full on.
func _end_stop_approach() -> void:
	if sim == null or path == null:
		return
	var v: float = sim.speed_mps
	var lim: float = _end_stop_limit_s()
	var d: float = lim - sim.get_s_front()
	if v > 0.05 and d > 0.0 and d <= (v * v) / (2.0 * END_STOP_BRAKE_DECEL) + 1.0:
		if not _end_stop_braking:
			_end_stop_braking = true
			print("[stop] end of the line %.0f m ahead at %.0f km/h: full brake" % [d, v * 3.6])
		sim.set_throttle(0)
		sim.set_brake(5)
	elif _end_stop_braking and v <= 0.02:
		_end_stop_braking = false


# Buffer stop contact: the train front never passes the end of the built line.
# At speed the stop pushes the train back a little and stops it.
func _end_stop_contact() -> bool:
	if sim == null or path == null:
		return false
	var lim: float = _end_stop_limit_s()
	if sim.get_s_front() <= lim:
		return false
	var v_in: float = sim.speed_mps
	sim.set_s_front(lim)
	if v_in > 0.05:
		sim.set_speed_mps(-minf(END_STOP_REBOUND_MPS, v_in * 0.15))
		sim.set_throttle(0)
		sim.set_brake(5)
		_end_stop_contacts += 1
		print("[stop] buffer stop at the end of the line: hit at %.1f km/h, pushed back %.2f m/s" % [v_in * 3.6, -minf(END_STOP_REBOUND_MPS, v_in * 0.15)])
	else:
		sim.set_speed_mps(0.0)
	_end_stop_braking = false
	_sync_render_to_sim()
	return true


func _step_sim(dt: float) -> void:
	if sim == null or path == null:
		return
	var sf: float = sim.get_s_front()
	var ncar: int = sim.car_count()
	var grades := PackedFloat32Array()
	grades.resize(ncar)
	for i in range(ncar):
		grades[i] = float(path.sample(clampf(float(sim.car_s(i)), 0.0, path.length))["grade"])
	_end_stop_approach()
	sim.step_cars(dt, grades, path.speed_limit_for(sf, sim.consist_length()))
	_end_stop_contact()


func _place(use_render: bool = false) -> void:
	if use_render and _render_car_s.size() == sim.car_count():
		rig.place(sim, path, _render_car_s, _render_wheel_m)
	else:
		rig.place(sim, path)
	rig.update_cab(sim)
	rig.set_cab_visible(camera_mode == "cab")
	if _headlight != null:
		_headlight.visible = lights_on
	if rig != null and rig.lead_vehicle != null:
		var twin = rig.lead_vehicle.get_node_or_null("HeadlampTwin")
		if twin != null:
			twin.visible = lights_on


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
	_sync_render_to_sim()
	_place()
	if camera_mode == "free":
		_cam_target_init = false
		_cam_eye_init = false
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
	if event is InputEventMouseMotion:
		if not input_enabled:
			return
		var mm: InputEventMouseMotion = event
		if (mm.button_mask & MOUSE_BUTTON_MASK_RIGHT) == 0:
			return
		if camera_mode == "cab":
			_apply_look(mm.relative.x, mm.relative.y)
		elif camera_mode == "chase":
			var sens: float = BASE_MOUSE_SENSITIVITY * (float(store.settings.get("mouse_sensitivity", 1.0)) if store != null else 1.0)
			chase_yaw = wrapf(chase_yaw + mm.relative.x * sens, -PI, PI)
			chase_pitch = clampf(chase_pitch + mm.relative.y * sens, -0.10, 1.35)
		elif camera_mode == "free":
			var sens: float = BASE_MOUSE_SENSITIVITY * (float(store.settings.get("mouse_sensitivity", 1.0)) if store != null else 1.0)
			free_yaw = wrapf(free_yaw + mm.relative.x * sens, -PI, PI)
			free_pitch = clampf(free_pitch + mm.relative.y * sens, -1.45, 1.45)
		return
	if event is InputEventMouseButton:
		if not input_enabled:
			return
		var mb: InputEventMouseButton = event
		if mb.pressed and (mb.button_index == MOUSE_BUTTON_WHEEL_UP or mb.button_index == MOUSE_BUTTON_WHEEL_DOWN):
			var scroll: float = 1.0 if mb.button_index == MOUSE_BUTTON_WHEEL_UP else -1.0
			if camera_mode == "chase":
				chase_distance = clampf(chase_distance * (1.0 - scroll * 0.10), 7.0, 95.0)
				print("[keys] mouse wheel chase zoom distance=%.1f" % chase_distance)
			elif camera_mode == "free":
				var eye: Vector3 = _get_free_eye()
				eye += _free_dir() * scroll * 9.0 * _free_boost()
				_set_free_eye(_clamp_eye_ground(eye))
				print("[keys] mouse wheel free move pos=%s" % str(_get_free_eye()))
		return
	if event is InputEventKey:
		var k: InputEventKey = event
		if k.echo:
			return
		var kc: int = k.keycode
		_held_keys[kc] = k.pressed
		if k.physical_keycode != 0:
			_held_keys[k.physical_keycode] = k.pressed
		# Bell is hold: release must reach the sound even when input is off.
		if kc == KEY_H and sound != null:
			if k.pressed and input_enabled:
				sound.set_bell(true)
				print("[keys] H bell on (hold)")
			elif not k.pressed:
				sound.set_bell(false)
				print("[keys] H bell off")
			if not k.pressed:
				return
		if not k.pressed:
			return
		if not input_enabled:
			return
		match kc:
			KEY_SPACE:
				if sound != null:
					sound.play_horn()
				print("[keys] Space horn")
			KEY_W, KEY_UP:
				sim.notch_up()
				print("[keys] W/Up throttle up -> %d" % sim.get_throttle())
			KEY_S, KEY_DOWN:
				sim.notch_down()
				print("[keys] S/Down throttle down -> %d" % sim.get_throttle())
			KEY_D, KEY_RIGHT:
				sim.brake_apply()
				print("[keys] D/Right brake apply -> %d" % sim.get_brake())
			KEY_A, KEY_LEFT:
				sim.brake_release()
				print("[keys] A/Left brake release -> %d" % sim.get_brake())
			KEY_R:
				sim.cycle_reverser()
				print("[keys] R reverser -> %d" % sim.get_reverser())
			KEY_E:
				# In free view E raises the camera; elsewhere it is emergency brake.
				if camera_mode != "free":
					sim.emergency_brake()
					print("[keys] E emergency brake")
			KEY_O:
				if sound != null:
					var m: bool = sound.toggle_mute()
					print("[keys] O mute %s" % ("on" if m else "off"))
			KEY_MINUS:
				_change_volume(-0.1)
			KEY_EQUAL:
				_change_volume(0.1)
			KEY_F4:
				_toggle_sound_list()
			KEY_X:
				_aws_cancel()
			KEY_G:
				_switch_toggle()
			KEY_Z:
				_electric_override()
			KEY_C:
				_set_camera("chase" if camera_mode == "cab" else "cab")
			KEY_1:
				_set_camera("cab")
			KEY_2:
				_set_camera("chase")
			KEY_3:
				_set_camera("side")
			KEY_4:
				_set_camera("overhead")
			KEY_5:
				_set_camera("trackside")
			KEY_6:
				_set_camera("free")
			KEY_B:
				_set_camera("chase")
			KEY_T:
				if camera_mode == "trackside":
					_trackside_spot = (_trackside_spot + 1) % TRACKSIDE_LATERAL.size()
					print("[keys] T trackside spot=%d" % _trackside_spot)
					_update_camera()
				else:
					print("[keys] T ignored: T only moves spots in Trackside view (press 5)")
			KEY_N:
				if camera_mode == "free":
					_free_jump_station()
			KEY_M:
				if camera_mode == "free":
					_free_jump_limit()
			KEY_U:
				lights_on = not lights_on
				print("[keys] U headlights %s" % ("on" if lights_on else "off"))
			KEY_V:
				reset_look()
				print("[keys] V cab look reset")
			KEY_F3:
				toggle_fps()
				print("[keys] F3 FPS counter %s" % ("on" if hud.show_fps else "off"))
			KEY_F11:
				minimap.cycle_mode()
				print("[keys] F11 minimap %s" % minimap.mode_name())
			KEY_F12:
				hud.visible = not hud.visible
				minimap.set_hud_shown(hud.visible)
				print("[keys] F12 HUD %s" % ("on" if hud.visible else "off"))


func _held(k: int) -> bool:
	return bool(_held_keys.get(k, false))


func _change_volume(delta: float) -> void:
	if store == null:
		return
	var v: float = clampf(snappedf(float(store.settings.get("master_volume", 0.8)) + delta, 0.01), 0.0, 1.0)
	store.settings["master_volume"] = v
	store.save_settings()
	print("[keys] %s master_volume=%.0f%%" % ["=" if delta > 0.0 else "-", v * 100.0])


func _toggle_sound_list() -> void:
	sound_list_visible = not sound_list_visible
	if _sound_panel != null:
		_sound_panel.visible = sound_list_visible
		_sound_panel.queue_redraw()
	print("[keys] F4 sound list %s (%d lines)" % ["on" if sound_list_visible else "off", _sound_list_text().split("\n").size()])


func _sound_list_text() -> String:
	if sound != null and sound.has_method("sound_list_text"):
		return str(sound.sound_list_text())
	return "SOUND FILES  (F4 to close)\nNo sound engine."


func _build_sound_overlay() -> void:
	_sound_overlay = CanvasLayer.new()
	_sound_overlay.layer = 7
	add_child(_sound_overlay)
	_sound_panel = Control.new()
	_sound_panel.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	_sound_panel.mouse_filter = Control.MOUSE_FILTER_IGNORE
	_sound_overlay.add_child(_sound_panel)
	var f = load("res://ui/fonts/LiberationSans-Regular.ttf")
	_sound_font = f if f is Font else ThemeDB.fallback_font
	_sound_panel.draw.connect(_draw_sound_overlay)
	_sound_panel.visible = false


func _draw_sound_overlay() -> void:
	if not sound_list_visible or _sound_panel == null:
		return
	var sz: Vector2 = _sound_panel.size
	_sound_panel.draw_rect(Rect2(Vector2(14.0, 14.0), Vector2(minf(720.0, sz.x - 28.0), minf(460.0, sz.y - 28.0))), Color(0.02, 0.03, 0.04, 0.9), true)
	_sound_panel.draw_rect(Rect2(Vector2(14.0, 14.0), Vector2(minf(720.0, sz.x - 28.0), minf(460.0, sz.y - 28.0))), Color(0.5, 0.55, 0.6, 0.8), false, 1.0)
	var font: Font = _sound_font if _sound_font != null else ThemeDB.fallback_font
	_sound_panel.draw_multiline_string(font, Vector2(28.0, 28.0 + font.get_ascent(13.0)), _sound_list_text(), HORIZONTAL_ALIGNMENT_LEFT, minf(680.0, sz.x - 56.0), 13, -1, Color(0.92, 0.95, 0.98))


# X: cancel an AWS warning. Signal aspects are not part of this build yet, so
# there is never an active warning; do nothing harmful and say so.
func _aws_cancel() -> void:
	print("[keys] X AWS cancel: no active AWS warning (signal aspects are not in this build yet)")


# G: next switch normal / branch. Open World has no switch branch data in this
# build; do nothing harmful and say so.
func _switch_toggle() -> void:
	print("[keys] G switch points: no switch branch data on Open World routes in this build yet (no change)")


# Z: electric supply override. There is no electric supply warning source in
# this build; toggle the hook flag, do nothing harmful and say so.
func _electric_override() -> void:
	electric_override = not electric_override
	print("[keys] Z electric supply override %s (no supply warning source in this build yet)" % ("on" if electric_override else "off"))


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
	if not CAMERA_MODES.has(mode):
		return
	if mode == "chase":
		_snap_chase()
	elif mode == "free":
		_init_free_camera()
	_cam_target_init = false
	_cam_eye_init = false
	camera_mode = mode
	_cam_index = CAMERA_MODES.find(mode)
	if _cam_index < 0:
		_cam_index = 0
	if store != null:
		store.settings["camera_mode"] = CAMERA_NAMES.get(mode, "Chase")
		store.save_settings()
	_update_camera()
	print("[keys] view=%s" % CAMERA_NAMES.get(mode, mode))


# Restore/select a view without resetting its pose (Resume, start options).
func set_camera_mode(mode: String) -> void:
	if not CAMERA_MODES.has(mode):
		mode = "chase"
	if mode == "free" and free_pos == null:
		_init_free_camera()
	_cam_target_init = false
	_cam_eye_init = false
	camera_mode = mode
	_cam_index = CAMERA_MODES.find(mode)
	if _cam_index < 0:
		_cam_index = 0


# B / entering Chase: orbit behind the train (yaw 0, pitch 0.30, distance 27).
func _snap_chase() -> void:
	chase_yaw = 0.0
	chase_pitch = 0.30
	chase_distance = 27.0


func _lead_axes() -> Dictionary:
	var lt: Transform3D = rig.lead_vehicle.global_transform
	var fwd := Vector3(lt.basis.z.x, 0.0, lt.basis.z.z)
	if fwd.length() < 0.0001:
		fwd = Vector3(0.0, 0.0, 1.0)
	fwd = fwd.normalized()
	return {"center": lt.origin, "forward": fwd, "right": Vector3(fwd.z, 0.0, -fwd.x)}


func _right_at(heading: float) -> Vector3:
	return Vector3(cos(heading), 0.0, -sin(heading))


# Free camera pose helpers ---------------------------------------------------

func _free_dir() -> Vector3:
	var cp: float = cos(free_pitch)
	return Vector3(sin(free_yaw) * cp, -sin(free_pitch), cos(free_yaw) * cp)


func _free_boost() -> float:
	if _held(KEY_SHIFT) or Input.is_key_pressed(KEY_SHIFT):
		return FREE_BOOST
	return 1.0


func _free_start_pose() -> Dictionary:
	var s: float = clampf(sim.get_s_front() + 40.0, 0.0, path.length)
	var smp: Dictionary = path.sample(s)
	var p: Vector3 = smp["pos"]
	var h: float = float(smp["heading"])
	var right: Vector3 = _right_at(h)
	var lead: Dictionary = _lead_axes()
	var eye: Vector3 = p - right * 16.0 + Vector3.UP * 9.0
	var target: Vector3 = (lead["center"] as Vector3) + Vector3.UP * 2.0
	return {"eye": eye, "target": target}


func _init_free_camera() -> void:
	var st: Dictionary = _free_start_pose()
	var eye: Vector3 = st["eye"]
	var dir: Vector3 = (st["target"] as Vector3) - eye
	free_pos = [eye.x, eye.y, eye.z]
	free_yaw = atan2(dir.x, dir.z)
	free_pitch = clampf(-atan2(dir.y, Vector2(dir.x, dir.z).length()), -1.45, 1.45)


func _get_free_eye() -> Vector3:
	if free_pos is Array and (free_pos as Array).size() == 3:
		return Vector3(float(free_pos[0]), float(free_pos[1]), float(free_pos[2]))
	return (_free_start_pose()["eye"] as Vector3)


func _set_free_eye(p: Vector3) -> void:
	free_pos = [p.x, p.y, p.z]


func _nearest_s(pos: Vector3) -> float:
	var arr_s: PackedFloat32Array = path.s_arr
	var ax: PackedFloat32Array = path.x_arr
	var az: PackedFloat32Array = path.z_arr
	var n: int = mini(arr_s.size(), mini(ax.size(), az.size()))
	if n <= 0:
		return 0.0
	var best_i := 0
	var best_d := INF
	for i in range(n):
		var dx: float = pos.x - ax[i]
		var dz: float = pos.z - az[i]
		var d: float = dx * dx + dz * dz
		if d < best_d:
			best_d = d
			best_i = i
	return arr_s[best_i]


func _ground_at(pos: Vector3) -> float:
	var g := -100000.0
	if world != null and world.has_method("ground_height"):
		g = maxf(g, float(world.ground_height(pos.x, pos.z)))
	if path != null and path.s_arr.size() > 0:
		var smp: Dictionary = path.sample(_nearest_s(pos))
		g = maxf(g, float((smp["pos"] as Vector3).y))
	return g


func _clamp_eye_ground(eye: Vector3) -> Vector3:
	var g: float = _ground_at(eye)
	if g < -90000.0:
		return eye
	if eye.y < g + 1.2:
		eye.y = g + 1.2
	return eye


# Scenery blockers: building markers exposed by OWWorld (x, y, z at the eaves).
# Each is treated as a box 12 m wide and 14 m high; the camera slides toward
# the target or lifts over it so it never enters a building.
func _blocker_refresh() -> void:
	_blocker_age = 0.0
	if _blocker_built_for == world:
		return
	_blocker_marks.clear()
	_blocker_cells.clear()
	_blocker_built_for = world
	if world == null or not world.has_method("scenery_info"):
		return
	var sc = world.scenery_info()
	if not (sc is Dictionary):
		return
	var bm = (sc as Dictionary).get("building_marks", [])
	if not (bm is Array):
		return
	_blocker_marks = bm
	for m in bm:
		if not (m is Dictionary):
			continue
		var key := Vector2i(int(floor(float(m.get("x", 0.0)) / BLOCKER_CELL)), int(floor(float(m.get("z", 0.0)) / BLOCKER_CELL)))
		if not _blocker_cells.has(key):
			_blocker_cells[key] = []
		(_blocker_cells[key] as Array).append(m)


func _blocked(p: Vector3) -> bool:
	if _blocker_cells.is_empty():
		return false
	var cx: int = int(floor(p.x / BLOCKER_CELL))
	var cz: int = int(floor(p.z / BLOCKER_CELL))
	for dx in [-1, 0, 1]:
		for dz in [-1, 0, 1]:
			var arr = _blocker_cells.get(Vector2i(cx + dx, cz + dz), null)
			if arr == null:
				continue
			for m in (arr as Array):
				var mx: float = float(m.get("x", 0.0))
				var my: float = float(m.get("y", 0.0))
				var mz: float = float(m.get("z", 0.0))
				if absf(p.x - mx) < 6.0 and absf(p.z - mz) < 6.0 and p.y > my - 14.0 and p.y < my + 3.0:
					return true
	return false


func _clear_eye(eye: Vector3, target: Vector3) -> Vector3:
	if not _blocked(eye):
		return eye
	var p: Vector3 = eye
	for i in range(160):
		p = p.move_toward(target, 0.5)
		if not _blocked(p):
			return p
	p = eye
	for i in range(160):
		p.y += 0.5
		if not _blocked(p):
			return p
	return p


func _free_jump_pose(s: float, forward: bool) -> void:
	var smp: Dictionary = path.sample(clampf(s, 0.0, path.length))
	var p: Vector3 = smp["pos"]
	var h: float = float(smp["heading"])
	var eye: Vector3 = p - _right_at(h) * 14.0 + Vector3.UP * 9.0
	_set_free_eye(_clamp_eye_ground(eye))
	free_yaw = h if forward else wrapf(h + PI, -PI, PI)
	free_pitch = -0.14


func _free_jump_station() -> void:
	if not _stations_loaded:
		_stations_loaded = true
		_station_s.clear()
		if world != null and world.has_method("lineside_info"):
			var li = world.lineside_info()
			if li is Dictionary:
				for st in (li as Dictionary).get("stations", []):
					if st is Dictionary:
						var sp := Vector3(float(st.get("x", 0.0)), float(st.get("y", 0.0)), float(st.get("z", 0.0)))
						_station_s.append(_nearest_s(sp))
	var cur: float = _nearest_s(_get_free_eye())
	var beat: float = cur + 45.0
	var target := -1.0
	for sv in _station_s:
		var s: float = float(sv)
		if s > beat and (target < 0.0 or s < target):
			target = s
	if target < 0.0 and _station_s.size() > 0:
		target = INF
		for sv in _station_s:
			if float(sv) < target:
				target = float(sv)
	if target < 0.0:
		target = fposmod(cur + 400.0, maxf(1.0, path.length))
	_free_jump_pose(target, true)
	print("[keys] N free jump station s=%.0f (%d stations)" % [target, _station_s.size()])


func _free_jump_limit() -> void:
	var cur: float = _nearest_s(_get_free_eye())
	var beat: float = cur + 45.0
	var target := -1.0
	var arr_s: PackedFloat32Array = path.s_arr
	var arr_l: PackedFloat32Array = path.l_arr
	var n: int = mini(arr_s.size(), arr_l.size())
	var prev: float = 0.0
	var started := false
	for i in range(n):
		var s: float = arr_s[i]
		if s <= beat:
			continue
		var lim: float = arr_l[i]
		if not started:
			prev = lim
			started = true
			continue
		if absf(lim - prev) > 0.5:
			target = maxf(0.0, s - 40.0)
			break
		prev = lim
	if target < 0.0:
		target = minf(path.length, cur + 400.0)
	_free_jump_pose(target, true)
	print("[keys] M free jump speed limit sign s=%.0f limit=%.0f km/h" % [target, path.speed_limit_for(target, sim.consist_length())])


func _update_free_camera(dt: float) -> void:
	var eye: Vector3 = _get_free_eye()
	var boost: float = _free_boost()
	var along: float = 0.0
	if _held(KEY_I):
		along += 1.0
	if _held(KEY_K):
		along -= 1.0
	if along != 0.0:
		# Move along the line at a fixed height above the track and fixed
		# lateral offset, keeping within 60 m sideways and 3..250 m up.
		var s_now: float = _nearest_s(eye)
		var smp: Dictionary = path.sample(s_now)
		var sp: Vector3 = smp["pos"]
		var h: float = float(smp["heading"])
		var right: Vector3 = _right_at(h)
		var height: float = clampf(eye.y - sp.y, 3.0, 250.0)
		var lateral: float = clampf((eye - sp).dot(right), -60.0, 60.0)
		var s_next: float = clampf(s_now + along * FREE_FLY_SPEED * boost * dt, 0.0, path.length)
		var nxt: Dictionary = path.sample(s_next)
		var np: Vector3 = nxt["pos"]
		var nh: float = float(nxt["heading"])
		eye = np + _right_at(nh) * lateral + Vector3.UP * height
		free_yaw = nh if along > 0.0 else wrapf(nh + PI, -PI, PI)
		free_pitch = -0.14
	else:
		if _held(KEY_E):
			eye.y += FREE_LIFT_SPEED * boost * dt
		if _held(KEY_Q):
			eye.y -= FREE_LIFT_SPEED * boost * dt
		var right: Vector3 = Vector3(cos(free_yaw), 0.0, -sin(free_yaw))
		if _held(KEY_L):
			eye += right * FREE_STRAFE_SPEED * boost * dt
		if _held(KEY_J):
			eye -= right * FREE_STRAFE_SPEED * boost * dt
	eye = _clamp_eye_ground(eye)
	_set_free_eye(eye)


# One-pole low-pass for the camera target height. A jump larger than 12 m
# is a teleport and snaps at once; every normal frame follows smoothly.
func _cam_filter_target(y: float, dt: float) -> float:
	if not _cam_target_init or absf(y - _cam_target_y) > 12.0:
		_cam_target_y = y
		_cam_target_init = true
		return y
	var a: float = 1.0 - exp(-maxf(dt, 0.0) / 0.16)
	_cam_target_y += (y - _cam_target_y) * a
	return _cam_target_y

# A second, shorter filter on the eye height removes any ground clamp or
# blocker slide step between frames without changing the camera distance.
func _cam_filter_eye(y: float, dt: float) -> float:
	if not _cam_eye_init or absf(y - _cam_eye_y) > 6.0:
		_cam_eye_y = y
		_cam_eye_init = true
		return y
	var a: float = 1.0 - exp(-maxf(dt, 0.0) / 0.10)
	_cam_eye_y += (y - _cam_eye_y) * a
	return _cam_eye_y


func _update_camera(dt: float = 0.016) -> void:
	if cam != null and not cam.current:
		cam.make_current()
	var cam_dt: float = clampf(dt, 0.0, 0.1)
	_blocker_age += cam_dt
	if _blocker_age > 1.0:
		_blocker_refresh()
	var axes: Dictionary = _lead_axes()
	var center: Vector3 = axes["center"]
	var forward: Vector3 = axes["forward"]
	var right: Vector3 = axes["right"]
	if camera_mode == "cab":
		var eye: Vector3 = rig.cab_eye_global()
		# Head angles on top of the cab's start direction; the cab eye point
		# itself is not moved.
		var yaw: float = look_base_yaw - look_yaw
		var pitch: float = look_base_pitch - look_pitch
		# The eye stays on the cab body, but the view follows the track tangent
		# at the eye point, not the vehicle chord across its two bogies. On a
		# bend or switch this keeps the rails ahead centred in the cab view;
		# look yaw/pitch are then added on top.
		var eye_basis: Basis = rig.lead_vehicle.global_transform.basis
		if path != null:
			var guess_s: float = sim.car_s(0) if sim != null else 0.0
			if _render_car_s.size() > 0:
				guess_s = float(_render_car_s[0])
			eye_basis = path.track_basis_near(eye, guess_s)
		var b: Basis = eye_basis * Basis.from_euler(Vector3(-pitch, PI + yaw, 0.0))
		cam.global_transform = Transform3D(b, eye)
		cam.fov = 64.0
		cam.near = 0.06
	elif camera_mode == "chase":
		var target: Vector3 = center + Vector3.UP * 2.2
		target.y = _cam_filter_target(center.y + 2.2, cam_dt)
		var cp: float = cos(chase_pitch)
		var offset: Vector3 = (-forward * cos(chase_yaw) * cp + right * sin(chase_yaw) * cp + Vector3.UP * sin(chase_pitch)) * chase_distance
		var eye: Vector3 = _clamp_eye_ground(target + offset)
		eye = _clear_eye(eye, target)
		eye.y = _cam_filter_eye(eye.y, cam_dt)
		cam.global_position = eye
		if eye.distance_squared_to(target) > 0.01:
			cam.look_at(target, Vector3.UP)
		cam.fov = 52.0
		cam.near = 0.1
	elif camera_mode == "side":
		var target: Vector3 = center + Vector3.UP * 2.2
		target.y = _cam_filter_target(center.y + 2.2, cam_dt)
		var eye: Vector3 = _clear_eye(center + right * 13.0 + forward * 2.0 + Vector3.UP * 3.8, target)
		eye.y = _cam_filter_eye(eye.y, cam_dt)
		cam.global_position = eye
		cam.look_at(target, Vector3.UP)
		cam.fov = 55.0
		cam.near = 0.1
	elif camera_mode == "overhead":
		var target: Vector3 = center + forward * 2.0
		target.y = _cam_filter_target(center.y, cam_dt)
		var eye: Vector3 = _clear_eye(center - forward * 6.0 + Vector3.UP * 40.0, target)
		cam.global_position = eye
		cam.look_at(target, Vector3.UP)
		cam.fov = 50.0
		cam.near = 0.1
	elif camera_mode == "trackside":
		var sf: float = sim.get_s_front()
		var len_s: float = path.length
		var near_s: float = clampf(minf(sf + 70.0, len_s - 15.0), 20.0, maxf(20.0, len_s - 15.0))
		var mid_s: float = clampf(len_s * 0.45, 60.0, maxf(60.0, len_s - 15.0))
		var far_s: float = clampf(len_s * 0.80, 60.0, maxf(60.0, len_s - 15.0))
		var spot_s: float = [near_s, mid_s, far_s][clampi(_trackside_spot, 0, 2)]
		var smp: Dictionary = path.sample(spot_s)
		var pos: Vector3 = smp["pos"]
		var lateral: float = float(TRACKSIDE_LATERAL[clampi(_trackside_spot, 0, 2)])
		var target: Vector3 = center + Vector3.UP * 2.2
		target.y = _cam_filter_target(center.y + 2.2, cam_dt)
		var eye: Vector3 = _clear_eye(pos - _right_at(float(smp["heading"])) * lateral + Vector3.UP * 5.2, target)
		cam.global_position = eye
		if eye.distance_squared_to(target) > 0.01:
			cam.look_at(target, Vector3.UP)
		cam.fov = 48.0
		cam.near = 0.1
	else:
		# Free: position, yaw and pitch are saved in save.ron.
		var eye: Vector3 = _clamp_eye_ground(_get_free_eye())
		var dir: Vector3 = _free_dir()
		if dir.length() < 0.0001:
			dir = Vector3(0.0, 0.0, 1.0)
		dir = dir.normalized()
		var target: Vector3 = eye + dir * 20.0
		eye = _clear_eye(eye, target)
		cam.global_position = eye
		cam.look_at(target, Vector3.UP)
		cam.fov = 60.0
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
	var next_station: Dictionary = _next_station_ahead(sf)
	var next_signal: Dictionary = _next_signal_ahead(sf, lim)
	var d := {
		"name": str(info["name"]),
		"number": str(info["number"]),
		"speed_kmh": sim.speed_kmh(),
		"speed_mph": sim.speed_mph(),
		# Open World HUD readouts use mph and the local clock (Scotland).
		"speed_unit": "Mph",
		"aws_enabled": aws_enabled,
		"weather": wlabel,
		"limit_kmh": lim,
		"next_limit": _next_limit_ahead(sf, lim),
		"next_station": next_station,
		"signal": next_signal,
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
	var hdg: float = float(smp["heading"])
	var ui_s: float = sf
	if is_processing() and _render_s_front > 0.0:
		var rmp: Dictionary = path.sample(clampf(_render_s_front, 0.0, path.length))
		pos = rmp["pos"]
		hdg = float(rmp["heading"])
		ui_s = clampf(_render_s_front, 0.0, path.length)
	minimap.set_train(Vector2(pos.x, pos.z), hdg, ui_s, lim, next_station, next_signal)


# Nearest path distance and squared distance (metres) for a world x/z point.
func _nearest_s_dist(x: float, z: float) -> Array:
	var ax: PackedFloat32Array = path.x_arr
	var az: PackedFloat32Array = path.z_arr
	var arr_s: PackedFloat32Array = path.s_arr
	var n: int = mini(arr_s.size(), mini(ax.size(), az.size()))
	if n <= 0:
		return [0.0, INF]
	var best_i := 0
	var best_d := INF
	var step: int = maxi(1, n / 400)
	var i := 0
	while i < n:
		var dx: float = x - ax[i]
		var dz: float = z - az[i]
		var d: float = dx * dx + dz * dz
		if d < best_d:
			best_d = d
			best_i = i
		i += step
	var lo: int = maxi(0, best_i - step)
	var hi: int = mini(n - 1, best_i + step)
	for j in range(lo, hi + 1):
		var dx2: float = x - ax[j]
		var dz2: float = z - az[j]
		var d2: float = dx2 * dx2 + dz2 * dz2
		if d2 < best_d:
			best_d = d2
			best_i = j
	return [float(arr_s[best_i]), best_d]


# Stations and signal marks along this path, from the real lineside and
# scenery data of the built world. Each one is reduced to its path distance
# once, so the HUD and the minimap only scan two short sorted arrays.
func _load_lineside_ahead() -> void:
	_stations_ahead.clear()
	_signals_ahead.clear()
	if world == null or path == null or path.s_arr.size() < 2:
		return
	if world.has_method("lineside_info"):
		var li = world.lineside_info()
		if li is Dictionary:
			var raw: Array = []
			for st in (li as Dictionary).get("stations", []):
				if not (st is Dictionary):
					continue
				var nm := str(st.get("name", "")).strip_edges()
				if nm == "":
					continue
				var sd: Array = _nearest_s_dist(float(st.get("x", 0.0)), float(st.get("z", 0.0)))
				if float(sd[1]) > 300.0 * 300.0:
					continue
				raw.append({"name": nm, "s": float(sd[0]), "pos": Vector2(float(st.get("x", 0.0)), float(st.get("z", 0.0)))})
			raw.sort_custom(func(a, b): return float(a["s"]) < float(b["s"]))
			for e in raw:
				if _stations_ahead.size() > 0:
					var last: Dictionary = _stations_ahead[_stations_ahead.size() - 1]
					if absf(float(e["s"]) - float(last["s"])) < 40.0 or (str(e["name"]).to_lower() == str(last["name"]).to_lower() and absf(float(e["s"]) - float(last["s"])) < 400.0):
						continue
				_stations_ahead.append(e)
	if world.has_method("scenery_info"):
		var si = world.scenery_info()
		if si is Dictionary:
			var marks: Array = []
			for sm in (si as Dictionary).get("signal_marks", []):
				if not (sm is Dictionary):
					continue
				var sd2: Array = _nearest_s_dist(float(sm.get("x", 0.0)), float(sm.get("z", 0.0)))
				# Keep only signals that stand beside this line (not a branch).
				if float(sd2[1]) > 25.0 * 25.0:
					continue
				marks.append({"s": float(sd2[0]), "pos": Vector2(float(sm.get("x", 0.0)), float(sm.get("z", 0.0)))})
			marks.sort_custom(func(a, b): return float(a["s"]) < float(b["s"]))
			for m in marks:
				if _signals_ahead.size() > 0 and absf(float(m["s"]) - float(_signals_ahead[_signals_ahead.size() - 1]["s"])) < 12.0:
					continue
				_signals_ahead.append(m)


# Next station ahead of the train front: {name, s, dist_m, pos} or {}.
func _next_station_ahead(sf: float) -> Dictionary:
	for st in _stations_ahead:
		if float(st["s"]) > sf + 2.0:
			return {"name": str(st["name"]), "s": float(st["s"]), "dist_m": maxf(0.0, float(st["s"]) - sf), "pos": st["pos"]}
	return {}


# Next signal ahead: {known, s, dist_m, aspect, pos, simulated}. The Open
# World data has the signal positions, not real interlocking aspects. The
# aspect shown is a general line rule, not location data: Red when the line
# ends within 200 m and the signal is at the end; Caution when a lower speed
# limit is within 600 m ahead or before the signal; otherwise Green.
func _next_signal_ahead(sf: float, cur_limit: float) -> Dictionary:
	var sig: Dictionary = {}
	for sg in _signals_ahead:
		if float(sg["s"]) > sf + 1.0:
			sig = sg
			break
	if sig.is_empty():
		return {"known": false, "s": -1.0, "dist_m": -1.0, "aspect": "", "simulated": true}
	var dist: float = maxf(0.0, float(sig["s"]) - sf)
	var aspect := "Green"
	var route_left: float = path.length - sf
	if route_left < 200.0 and path.length - float(sig["s"]) < 250.0:
		aspect = "Red"
	else:
		var next_low = _next_limit_ahead(sf, cur_limit)
		if next_low is Array and (next_low as Array).size() >= 2:
			var dlow: float = float(next_low[0])
			var llow: float = float(next_low[1])
			if llow < cur_limit - 0.5 and dlow <= dist + 600.0:
				aspect = "Caution"
	return {"known": true, "s": float(sig["s"]), "dist_m": dist, "aspect": aspect, "pos": sig["pos"], "simulated": true}


# Next lower limit ahead of the train front on the path: [distance_m, limit_kmh]
# or null when the line keeps the current limit to the end.
func _build_limit_changes() -> void:
	_limit_changes.clear()
	if path == null:
		return
	var n: int = mini(path.s_arr.size(), path.l_arr.size())
	var prev := INF
	for i in range(n):
		var l: float = path.l_arr[i]
		if prev == INF or absf(l - prev) > 0.5:
			_limit_changes.append({"i": i, "s": path.s_arr[i], "l": l})
			prev = l


func _next_limit_ahead(sf: float, cur: float) -> Variant:
	var n: int = path.s_arr.size()
	if n < 2:
		return null
	if _limit_changes.is_empty():
		_build_limit_changes()
	var i: int = path._segment_index(clampf(sf, 0.0, path.length))
	for e in _limit_changes:
		if int(e["i"]) <= i:
			continue
		var l: float = float(e["l"])
		if absf(l - cur) > 0.5:
			return [maxf(0.0, float(e["s"]) - sf), l]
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
	var spd: float = sim.get_speed_mps()
	var car_s: Array = []
	var car_v: Array = []
	var slack: Array = []
	var pipe_arr: Array = []
	var cyl_arr: Array = []
	var tilt: Array = []
	for i in range(sim.car_count()):
		car_s.append(float(sim.car_s(i)))
		car_v.append(float(sim.car_speed_mps(i)))
		pipe_arr.append(float(sim.car_brake_pipe_psi(i)))
		cyl_arr.append(float(sim.car_brake_cyl_psi(i)))
		tilt.append(float(sim.car_tilt_rad(i)))
	for i in range(sim.coupler_count()):
		slack.append(float(sim.coupler_slack_m(i)))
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
		"brake_command": float(sim.air_command()) if sim.has_method("air_command") else float(clampi(sim.get_brake(), 0, 5)) / 5.0,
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
	# Per-car state: restore each body and coupler through the TrainSim
	# setters, then freeze the air brake command at the saved value so the
	# restored pipe and cylinder pressures do not jump on the next step.
	var ncar: int = sim.car_count()
	var cs: Array = d.get("car_s_m", []) if d.get("car_s_m", []) is Array else []
	var cv: Array = d.get("car_speed_mps", []) if d.get("car_speed_mps", []) is Array else []
	var sl: Array = d.get("coupler_slack_m", []) if d.get("coupler_slack_m", []) is Array else []
	var pp: Array = d.get("brake_pipe_psi", []) if d.get("brake_pipe_psi", []) is Array else []
	var cc: Array = d.get("brake_cylinder_psi", []) if d.get("brake_cylinder_psi", []) is Array else []
	var tt: Array = d.get("tilt_rad", []) if d.get("tilt_rad", []) is Array else []
	for i in range(ncar):
		if i < cs.size():
			sim.set_car_s(i, float(cs[i]))
		if i < cv.size():
			sim.set_car_speed_mps(i, float(cv[i]))
		if i < pp.size():
			sim.set_car_brake_pipe_psi(i, float(pp[i]))
		if i < cc.size():
			sim.set_car_brake_cyl_psi(i, float(cc[i]))
		if i < tt.size():
			sim.set_car_tilt_rad(i, float(tt[i]))
	for i in range(sim.coupler_count()):
		if i < sl.size():
			sim.set_coupler_slack_m(i, float(sl[i]))
	if sim.has_method("set_air_command"):
		sim.set_air_command(float(d.get("brake_command", float(sim.get_brake()) / 5.0)))
	_saved_car_state = {
		"car_s_m": cs,
		"car_speed_mps": cv,
		"coupler_slack_m": sl,
		"brake_pipe_psi": pp,
		"brake_cylinder_psi": cc,
		"tilt_rad": tt,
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
		_step_sim(0.05)
		_stream_update(true)
		_update_sound(0.05)
	_sync_render_to_sim()
	_place()
	_push_ui()
