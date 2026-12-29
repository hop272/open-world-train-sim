extends Node3D
# One drivable train in the scene: driving controls, physics along the track
# path, 3D cab, HUD, minimap and camera views.
#
# Plug-in: add a Node3D with this script, then call
#     session.setup(train_core, train_index, track_path)
# See godot/trains/README.md.

const CAMERA_MODES := ["chase", "cab", "side"]

var core
var sim
var rig
var path
var world = null  # OWWorld node; streamed tiles follow the train
var hud
var minimap
var cam: Camera3D
var info := {}
var train_index := 1
var camera_mode := "chase"
var input_enabled := true
var lights_on := true
var horn := false
var clock_s := 43200.0  # 12:00:00 clock shown on the HUD
var _cam_index := 0
var _headlight: SpotLight3D
var _horn_player: AudioStreamPlayer
var _horn_stream: AudioStreamWAV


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

	if rig.cab != null:
		rig.cab.set_lamps(true, false, false, true)

	# Headlight beam on the leading vehicle (H key) and horn tone (Space).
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
	_horn_stream = _make_horn_stream()
	_horn_player = AudioStreamPlayer.new()
	_horn_player.stream = _horn_stream
	_horn_player.volume_db = -6.0
	add_child(_horn_player)
	_place()


func _make_horn_stream() -> AudioStreamWAV:
	# Two-tone diesel horn (about 311 Hz + 370 Hz) built in code.
	var rate := 22050
	var dur := 0.8
	var n: int = int(rate * dur)
	var data := PackedByteArray()
	data.resize(n * 2)
	for i in range(n):
		var t: float = float(i) / float(rate)
		var env: float = clampf(t / 0.025, 0.0, 1.0) * clampf((dur - t) / 0.04, 0.0, 1.0)
		var s: float = (sin(TAU * 311.0 * t) * 0.5 + sin(TAU * 370.0 * t) * 0.4 + sin(TAU * 622.0 * t) * 0.15) * 0.5 * env
		data.encode_s16(i * 2, int(clampf(s, -1.0, 1.0) * 32767.0))
	var st := AudioStreamWAV.new()
	st.format = AudioStreamWAV.FORMAT_16_BITS
	st.mix_rate = rate
	st.stereo = false
	st.data = data
	st.loop_mode = AudioStreamWAV.LOOP_FORWARD
	st.loop_begin = 0
	st.loop_end = n
	return st


func _process(delta: float) -> void:
	if sim == null:
		return
	var dt: float = minf(delta, 0.1)
	clock_s = fposmod(clock_s + dt, 86400.0)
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
	if _horn_player != null and bool(_horn_player.playing) != horn:
		_horn_player.playing = horn


# Re-place the train, camera and UI right now (used by the proof after a
# scripted run, or by the game after teleporting the train).
func refresh_view() -> void:
	if sim == null:
		return
	_stream_update(true)
	_place()
	_update_camera()
	_push_ui()


func _unhandled_input(event: InputEvent) -> void:
	if not input_enabled:
		return
	if event is InputEventKey:
		var k: InputEventKey = event
		if k.keycode == KEY_SPACE:
			horn = k.pressed
			if _horn_player != null:
				_horn_player.playing = horn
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
			KEY_F3:
				hud.toggle_fps()
			KEY_F12:
				hud.visible = not hud.visible
				minimap.visible = hud.visible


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
	var d := {
		"name": str(info["name"]),
		"number": str(info["number"]),
		"speed_kmh": sim.speed_kmh(),
		"speed_mph": sim.speed_mph(),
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


# --- helpers for the proof scene and the merged game -----------------------

# Drive the train forward by a number of simulated seconds (no rendering).
func simulate(seconds: float) -> void:
	if sim == null:
		return
	var steps: int = int(seconds / 0.05)
	clock_s = fposmod(clock_s + seconds, 86400.0)
	for i in range(steps):
		var sf: float = sim.get_s_front()
		var smp: Dictionary = path.sample(sf)
		sim.step(0.05, float(smp["grade"]), path.speed_limit_for(sf, sim.consist_length()))
	_stream_update(true)
	_place()
	_push_ui()
