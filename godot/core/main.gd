extends Node3D
## Open World Train Sim - Godot 4 game entry scene.
##
## One project: the map screen (res://ui/open_world_map.gd) is the start screen
## and picks the start and end points and the train; the Options dialog lives in
## res://ui/start_menu.gd. TrackSource.build() loads the real line through the
## world core (OWWorld: OSM rail ways, roads, platforms, stations + Copernicus
## DEM) and the driving session (res://trains/scripts/train_session.gd) drives
## the train along those tracks with HUD, minimap, cab view and camera views.
##
## Keys after START DRIVING: W/S throttle, D/A brake, R reverser, Space horn,
## E emergency, H bell (hold), U headlights, O mute, C camera, 1 to 6 views,
## F3 FPS counter, F11 minimap, F12 hide HUD. Esc pauses; the pause menu has
## F1 Key Commands and F10 Content report. In the cab: hold right mouse button
## to look around, V looks straight ahead again.
##
## Settings and saves (res://trains/scripts/app_store.gd): settings.ron and
## save.ron in the same user config folder as the Rust mode
## ($LINUX_TRAINSIM_CONFIG_DIR or $XDG_CONFIG_HOME/linux-trainsim or
## $HOME/.config/linux-trainsim), last_area.txt in the open world data folder.
##
## Proof run (saves PNG frames and quits):
##   OW_CACHE=<cache> OW_GAME_SHOTS=<dir> godot --path godot
## takes the map screen and Options dialog, the HST 43159 exterior and cab view
## with HUD and minimap on the real line at Stirling, a level crossing deck and
## a station name board, and the junctions of the Tübingen yard.

const TrainEnv = preload("res://trains/scripts/train_env.gd")
const TrackSource = preload("res://trains/scripts/track_source.gd")
const AppStore = preload("res://trains/scripts/app_store.gd")
const WorldLook = preload("res://core/world_look.gd")
const OwConditions = preload("res://core/ow_conditions.gd")
const LoadingScreen = preload("res://ui/loading_screen.gd")
const PauseMenu = preload("res://ui/pause_menu.gd")
const RouteTileStream = preload("res://core/route_tile_stream.gd")
const StationStore = preload("res://station_plugins/station_store.gd")
const StationWorld = preload("res://station_plugins/station_world.gd")
const TileStore = preload("res://tiles/tile_store.gd")
const TileWorld = preload("res://tiles/tile_world.gd")

var core
var session
var path
var world: Node3D
var menu
var map_screen
var store
var _menu_layer: CanvasLayer
var _env_done := false
var _env_nodes := {}
var _look_mats := {}
var _fx
var _proof_cam: Camera3D
var _active_point := {}
var _autosave_t := 0.0
var _loading_layer
var _load_state := ""
var _load_note := ""
var _loading_captured := true
var _pause_menu
var _paused := false
var _pre_pause_process := true
var _pre_pause_input := true
var _pause_notice := ""
var conditions
var _tile_stream = null
var _tile_label: Label = null
var _tile_layer: CanvasLayer = null
var _tile_done_logged := false
var station_store = null
var station_world = null
var tile_store = null
var tile_world = null
var _station_layer: CanvasLayer = null
var _station_note: Label = null
var _station_note_t := 0.0


func _ready() -> void:
	if not ClassDB.class_exists("OWWorld"):
		push_error("The world core (OWWorld) is not loaded. Build it with godot/tools/build_native.sh and run: godot --headless --path godot --import")
		get_tree().quit(1)
		return
	if not ClassDB.class_exists("TrainCore"):
		push_error("The train core (TrainCore) is not loaded. Build it with godot/trains/native/build.sh and run: godot --headless --path godot --import")
		get_tree().quit(1)
		return
	core = ClassDB.instantiate("TrainCore")
	store = AppStore.new()
	station_store = StationStore.new()
	station_store.setup(store)
	station_world = StationWorld.new()
	station_world.name = "StationWorld"
	add_child(station_world)
	tile_store = TileStore.new()
	tile_store.setup(store)
	tile_world = TileWorld.new()
	tile_world.name = "TileWorld"
	add_child(tile_world)
	_apply_fps_limit()
	var tile_online_dir := OS.get_environment("OW_TILE_ONLINE_PROOF").strip_edges()
	if tile_online_dir != "":
		await load("res://core/tile_online_proof.gd").new().run(self, tile_online_dir)
		return
	var station_dir := OS.get_environment("OW_STATION_PROOF").strip_edges()
	if station_dir != "":
		await load("res://core/station_proof.gd").new().run(self, station_dir)
		return
	var station_online_dir := OS.get_environment("OW_STATION_ONLINE_PROOF").strip_edges()
	if station_online_dir != "":
		await load("res://core/station_online_proof.gd").new().run(self, station_online_dir)
		return
	var stream_dir := OS.get_environment("OW_STREAM_PROOF")
	if stream_dir != "":
		var proof = load("res://stream/stream_proof.gd").new()
		await proof.run(self, stream_dir)
		return
	var look_dir := OS.get_environment("OW_LOOK_SHOTS")
	if look_dir != "":
		await _run_look(look_dir)
		return
	var long_dir := OS.get_environment("OW_LONG_PROOF")
	if long_dir != "":
		await _run_long_route_proof(long_dir)
		return
	var tile_dir := OS.get_environment("OW_TILE_PROOF").strip_edges()
	if tile_dir != "":
		await _run_tile_proof(tile_dir)
		return
	var map_first_dir := OS.get_environment("OW_MAP_FIRST_PROOF").strip_edges()
	if map_first_dir != "":
		await _run_map_first_proof(map_first_dir)
		return
	var feel_dir := OS.get_environment("OW_FEEL_PROOF").strip_edges()
	if feel_dir != "":
		await load("res://core/feel_proof.gd").new().run(self, feel_dir)
		return
	var car_dir := OS.get_environment("OW_CAR_PROOF").strip_edges()
	if car_dir != "":
		await load("res://core/car_proof.gd").new().run(self, car_dir)
		return
	var surf_dir := OS.get_environment("OW_SURF_PROOF").strip_edges()
	if surf_dir != "":
		await load("res://core/surface_proof.gd").new().run(self, surf_dir)
		return
	var sky_dir := OS.get_environment("OW_SKY_PROOF").strip_edges()
	if sky_dir != "":
		await load("res://core/sky_proof.gd").new().run(self, sky_dir)
		return
	var air_dir := OS.get_environment("OW_AIR_PROOF").strip_edges()
	if air_dir != "":
		await load("res://core/air_proof.gd").new().run(self, air_dir)
		return
	var nwr_dir := OS.get_environment("OW_NWR_PROOF").strip_edges()
	if nwr_dir != "":
		await load("res://core/nwr_proof.gd").new().run(self, nwr_dir)
		return
	var run_side_dir := OS.get_environment("OW_RUN_SIDE_PROOF").strip_edges()
	if run_side_dir != "":
		await load("res://core/running_side_proof.gd").new().run(self, run_side_dir)
		return
	var place_dir := OS.get_environment("OW_PLACE_PROOF").strip_edges()
	if place_dir != "":
		await load("res://core/placement_proof.gd").new().run(self, place_dir)
		return
	var drive_dir := OS.get_environment("OW_DRIVE_PROOF").strip_edges()
	if drive_dir != "":
		await load("res://core/nwr_drive_proof.gd").new().run(self, drive_dir)
		return
	var road_dir := OS.get_environment("OW_ROAD_PROOF").strip_edges()
	if road_dir != "":
		await load("res://core/road_proof.gd").new().run(self, road_dir)
		return
	var building_dir := OS.get_environment("OW_BUILDING_PROOF").strip_edges()
	if building_dir != "":
		await load("res://core/building_proof.gd").new().run(self, building_dir)
		return
	var terrain_dir := OS.get_environment("OW_TERRAIN_PROOF").strip_edges()
	if terrain_dir != "":
		await load("res://core/terrain_proof.gd").new().run(self, terrain_dir)
		return
	var scenery_dir := OS.get_environment("OW_SCENERY_PROOF").strip_edges()
	if scenery_dir != "":
		await load("res://core/scenery_proof.gd").new().run(self, scenery_dir)
		return
	var blur_dir := OS.get_environment("OW_BLUR_PROOF").strip_edges()
	if blur_dir != "":
		await load("res://core/blur_proof.gd").new().run(self, blur_dir)
		return
	var start_tile_dir := OS.get_environment("OW_START_TILE_PROOF").strip_edges()
	if start_tile_dir != "":
		await load("res://core/start_tile_proof.gd").new().run(self, start_tile_dir)
		return
	var terminus_dir := OS.get_environment("OW_TERMINUS_PROOF").strip_edges()
	if terminus_dir != "":
		await load("res://core/terminus_proof.gd").new().run(self, terminus_dir)
		return
	var map_dir := OS.get_environment("OW_MAP_SHOTS")
	if map_dir != "":
		await _run_map_proof(map_dir)
		return
	var pause_dir := OS.get_environment("OW_PAUSE_SHOTS")
	if pause_dir != "":
		await _run_pause_proof(pause_dir)
		return
	var opt_dir := OS.get_environment("OW_OPTIONS_SHOTS")
	if opt_dir != "":
		await _run_options_proof(opt_dir)
		return
	var curve_dir := OS.get_environment("OW_CURVE_PROOF").strip_edges()
	var haze_dir := OS.get_environment("OW_HAZE_PROOF").strip_edges()
	if curve_dir != "" or haze_dir != "":
		await _run_curve_haze_proof(curve_dir if curve_dir != "" else haze_dir, curve_dir != "", haze_dir != "")
		return
	var ground_dir := OS.get_environment("OW_GROUND_SHOTS")
	if ground_dir != "":
		await _run_ground_proof(ground_dir)
		return
	var cam_dir := OS.get_environment("OW_CAMERA_SHOTS")
	if cam_dir != "":
		await _run_camera_proof(cam_dir)
		return
	var shots := OS.get_environment("OW_GAME_SHOTS")
	if shots != "":
		await _run_proof(shots)
	else:
		_ensure_env()
		_open_menu()


# ---------------------------------------------------------------- environment --
func _ensure_env() -> void:
	if not _env_done:
		_env_nodes = TrainEnv.install(self)
		_env_nodes["cur_hour"] = 12.0
		TrainEnv.apply_quality(_env_nodes, str(store.settings.get("quality", "Medium")))
		conditions = OwConditions.new()
		conditions.name = "Conditions"
		add_child(conditions)
		conditions.sync_weather(0.0)
		_apply_view_options()
		_env_done = true


func _exit_tree() -> void:
	if station_store != null:
		station_store.shutdown()
	if tile_store != null:
		tile_store.shutdown()


func _process(delta: float) -> void:
	if station_store != null:
		station_store.poll()
	if tile_store != null:
		tile_store.poll()
	if _station_note != null and _station_note.visible:
		_station_note_t -= delta
		if _station_note_t <= 0.0:
			_station_note.visible = false
	# Conditions clock and weather while driving (not while paused or loading).
	if session != null and _load_state == "done" and not _paused and not _menu_layer.visible and conditions != null and store != null:
		if session.conditions == null:
			session.conditions = conditions
		conditions.update(minf(delta, 0.5), store)
	# Close the options overlay from the map and return to the map.
	if menu != null and menu.options_only and menu.visible and not menu._options_open:
		menu.visible = false
		menu.options_only = false
		if map_screen != null:
			map_screen.visible = true
			map_screen.input_blocked = false
			map_screen.queue_redraw()
		print("[game] options closed")
	if _pause_menu != null and not _pause_menu.visible and map_screen != null and map_screen.input_blocked and (menu == null or not menu.visible):
		map_screen.input_blocked = false
	# Autosave every 10 s while driving (not while paused).
	if session != null and _menu_layer != null and not _menu_layer.visible and not _paused:
		_autosave_t += delta
		if _autosave_t >= 10.0:
			_autosave_t = 0.0
			_save_session_now()
	if session != null and _load_state == "done":
		_tile_stream_step()


func _notification(what: int) -> void:
	if what == NOTIFICATION_WM_CLOSE_REQUEST:
		_save_session_now()


func _dress_world(w: Node3D) -> void:
	if w == null:
		return
	# Photo-look materials for the whole streamed world (procedural PBR maps,
	# shaders for ground, ballast, rails, lineside/scenery surfaces, foliage and
	# water). The core applies them to every loaded tile and to later tiles.
	_look_mats = WorldLook.dress_world(w)


# Attach the runtime look effects to a new driving session: planar reflection,
# motion blur, particles (wheel dust/spray, rain), wetness and the
# time-of-day sun/sky/HDRI update. Purely visual; the train and gameplay are
# not changed.
func _attach_look(w: Node3D) -> void:
	_stop_fx()
	if _env_nodes.is_empty() or w == null or session == null or OS.get_environment("OW_LOOK_NOFX") == "1":
		return
	_fx = load("res://core/world_fx.gd").new()
	add_child(_fx)
	_fx.setup(self, w, session, _env_nodes, _look_mats)
	var he := OS.get_environment("OW_LOOK_HOUR").strip_edges()
	if he != "":
		session.clock_s = fposmod(float(he), 24.0) * 3600.0


func _stop_fx() -> void:
	if _fx != null:
		_fx.queue_free()
		_fx = null


# ---------------------------------------------------------------- menu + drive --
func _open_menu() -> void:
	if _menu_layer == null:
		_menu_layer = CanvasLayer.new()
		_menu_layer.layer = 20
		add_child(_menu_layer)
		menu = load("res://ui/start_menu.gd").new()
		_menu_layer.add_child(menu)
		menu.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
		menu.station_store = station_store
		menu.setup(core, TrackSource.all_points(), {}, store)
		menu.start_requested.connect(_on_start_requested)
		menu.back_requested.connect(_on_back_requested)
		menu.options_changed.connect(_on_options_changed)
		menu.resume_requested.connect(_on_resume_requested)
		menu.open_world_requested.connect(_on_open_world)
		map_screen = load("res://ui/open_world_map.gd").new()
		_menu_layer.add_child(map_screen)
		map_screen.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
		map_screen.setup(core, store)
		map_screen.visible = false
		map_screen.back_requested.connect(_on_map_back)
		map_screen.start_requested.connect(_on_map_start_requested)
		map_screen.options_requested.connect(_on_map_options_requested)
		map_screen.key_commands_requested.connect(_on_map_key_commands_requested)
		map_screen.quit_requested.connect(_on_map_quit_requested)
	if map_screen != null:
		map_screen.visible = true
		map_screen.on_shown()
	if menu != null:
		menu.visible = false
	_menu_layer.visible = true


func _on_open_world() -> void:
	if _menu_layer == null or map_screen == null:
		return
	menu.visible = false
	map_screen.visible = true
	_menu_layer.visible = true
	map_screen.on_shown()


func _on_map_options_requested() -> void:
	if menu == null:
		return
	menu.options_only = true
	menu.open_options()
	menu.visible = true
	if map_screen != null:
		map_screen.visible = false
		map_screen.input_blocked = true
		if map_screen._search_edit != null:
			map_screen._search_edit.release_focus()
	print("[game] options opened from map")


func _on_map_key_commands_requested() -> void:
	_ensure_pause_menu()
	_pause_menu.open_help_overlay()
	if map_screen != null:
		map_screen.input_blocked = true
		if map_screen._search_edit != null:
			map_screen._search_edit.release_focus()
	print("[game] key commands opened from map")


func _on_map_quit_requested() -> void:
	print("[game] quit from map")
	get_tree().quit(0)


func _on_map_back() -> void:
	# The map is the start screen. There is no launcher behind it.
	if map_screen != null:
		map_screen.visible = true
		map_screen.queue_redraw()


func _on_map_start_requested(point: Dictionary, train_index: int) -> void:
	if store != null:
		store.settings["selected_train"] = train_index
		store.save_settings()
	var res: Dictionary = await _start_drive(point, train_index, {})
	if map_screen != null:
		map_screen.on_drive_finished(bool(res.get("ok", false)), str(res.get("note", "")))


# 3D scaling: native resolution (bilinear 1.0) by default and on every
# quality preset. FSR upscaling (0.77) only when the user turns FSR on in
# Options. Low changes effects and shadows, never the 3D render scale.
func _apply_fps_limit() -> void:
	var cap: int = int(store.settings.get("fps_limit", 0)) if store != null else 0
	Engine.max_fps = cap if cap > 0 else 0


func _apply_view_options() -> void:
	var vp := get_viewport()
	if vp == null or store == null:
		return
	if bool(store.settings.get("fsr", false)):
		vp.scaling_3d_mode = Viewport.SCALING_3D_MODE_FSR
		vp.scaling_3d_scale = 0.77
	else:
		vp.scaling_3d_mode = Viewport.SCALING_3D_MODE_BILINEAR
		vp.scaling_3d_scale = 1.0


func _options_summary() -> String:
	var s: Dictionary = store.settings
	return "quality=%s fsr=%s sharpen=%s amount=%.2f blur=%s particles=%s film=%s shafts=%s volume=%.2f sens=%.2f speed_unit=%s limit=%s aws=%s time=%s weather=%s osm=%s | time_mode=%s fixed=%.2f start=%.2f speed=%s | weather_mode=%s preset=%s wind=%.1f vis=%.0f" % [
		str(s.get("quality", "Medium")), str(s.get("fsr", false)), str(s.get("sharpen", false)), float(s.get("sharpen_amount", 0.0)),
		str(s.get("motion_blur", false)), str(s.get("particles", "Full")), str(s.get("film_look", true)), str(s.get("light_shafts", true)),
		float(s.get("master_volume", 0.8)), float(s.get("mouse_sensitivity", 1.0)), str(s.get("speed_unit", "Kmh")),
		str(s.get("enforce_speed_limit", true)), str(s.get("aws_enabled", false)), str(s.get("time_of_day", 12.0)), str(s.get("weather", "Clear")), str(s.get("use_osm_openworld", true)),
		str(s.get("ow_time_mode", "Live")), float(s.get("ow_fixed_hour", 14.0)), float(s.get("ow_start_hour", 8.0)), OwConditions.format_clock_speed(float(s.get("ow_time_speed", 1.0))),
		str(s.get("ow_weather_mode", "Live")), str(s.get("ow_weather_preset", "clear")), float(s.get("ow_wind_ms", 2.0)), float(s.get("ow_visibility_m", 24000.0))]


func _options_summary_source() -> String:
	var s: Dictionary = store.settings
	return "map_source=%s nwr_zip=%s" % [str(s.get("map_source", "All")), str(s.get("nwr_zip", ""))]


func _on_options_changed() -> void:
	# Apply the changed settings right away (menu and driving session).
	if store == null:
		return
	TrainEnv.apply_quality(_env_nodes, str(store.settings.get("quality", "Medium")))
	_apply_view_options()
	_apply_fps_limit()
	if _fx != null:
		_fx.set_quality(str(store.settings.get("quality", "Medium")))
		_fx.apply_options()
	if conditions != null:
		if session != null and _load_state == "done":
			conditions.update(0.0, store)
			if session != null:
				session.clock_s = fposmod(float(conditions.time.get("local_time", session.clock_s / 3600.0)), 24.0) * 3600.0
				if session.path != null:
					session.refresh_view()
		else:
			conditions.sync_weather(0.0)
	if session != null:
		session.store = store
		session.input_enabled = true
		session.conditions = conditions
		session.apply_options()
		if session.hud != null:
			session.hud.show_fps = bool(store.settings.get("show_fps", false))
			session.hud.queue_redraw()
	if menu != null:
		menu.sync_from_store()
		menu.queue_redraw()
	print("[options] applied: %s" % _options_summary())
	if conditions != null and not conditions.weather_state.is_empty():
		var w: Dictionary = conditions.weather_state
		var look: Dictionary = WorldLook.state(float(conditions.time.get("local_time", 12.0)), w)
		print("[conditions] %s | weather=%s cloud=%.2f visibility=%.0f m snow=%.2f rain=%.2f fog=%.3f wind=%.1f m/s | sun_energy=%.3f exposure=%.2f" % [str(conditions.time_label), str(w.get("kind", "Clear")), float(w.get("cloud", 0.0)), float(w.get("visibility_m", 0.0)), float(w.get("snow_intensity", 0.0)), float(w.get("rain_intensity", 0.0)), float(w.get("fog", 0.0)), float(w.get("wind_ms", 0.0)), float(look.get("sun_energy", 0.0)), float(look.get("exposure", 0.0))])


# Values and steps for the pause menu and the options proof (keys = OPT_ROWS keys).
func _option_value(key: String) -> String:
	if store == null:
		return ""
	var s: Dictionary = store.settings
	match key:
		"ow_time_mode":
			return OwConditions.time_choice_label(s)
		"ow_fixed_hour":
			return OwConditions.format_time_of_day(float(s.get("ow_fixed_hour", 14.0)))
		"ow_start_hour":
			return OwConditions.format_time_of_day(float(s.get("ow_start_hour", 8.0)))
		"ow_time_speed":
			return OwConditions.format_clock_speed(float(s.get("ow_time_speed", 1.0)))
		"ow_weather_pick":
			return OwConditions.weather_choice_label(s)
		"ow_wind_ms":
			return "%.0f m/s" % float(s.get("ow_wind_ms", 2.0))
		"ow_visibility_m":
			return OwConditions.format_visibility(float(s.get("ow_visibility_m", 24000.0)))
	return ""


func _option_time_now_text() -> String:
	if conditions != null and session != null and _load_state == "done":
		return conditions.time_now_text()
	if store == null:
		return ""
	var s: Dictionary = store.settings
	var mode := str(s.get("ow_time_mode", "Live"))
	if mode == "Live":
		return "Live real time - now %s UTC" % OwConditions.format_time_of_day(OwConditions.now_unix() / 3600.0)
	var t: Dictionary = OwConditions.resolve_time(mode, float(s.get("ow_fixed_hour", 14.0)), float(s.get("ow_start_hour", 8.0)), float(s.get("ow_time_speed", 1.0)), 0.0, OwConditions.now_unix(), float(_active_point.get("lon", -3.9343)) if not _active_point.is_empty() else -3.9343, 0)
	return "%s - now %s" % [OwConditions.time_choice_label(s), OwConditions.format_time_of_day(float(t.get("local_time", 0.0)))]


func _option_weather_now_text() -> String:
	if conditions != null and session != null and _load_state == "done":
		return str(conditions.show_now())
	if store == null:
		return ""
	var s: Dictionary = store.settings
	if str(s.get("ow_weather_mode", "Live")) == "Preset":
		return "Fixed weather: %s" % OwConditions.preset_label(str(s.get("ow_weather_preset", "clear")))
	return "Live weather: waiting for first report"


func _condition_step(key: String, delta: int) -> void:
	if store == null:
		return
	var s: Dictionary = store.settings
	match key:
		"live":
			if delta == 0:
				s["ow_time_mode"] = "Live"
			else:
				s["ow_weather_mode"] = "Live"
		"ow_time_mode":
			var modes := ["Live", "Fixed", "Running"]
			var mi: int = modes.find(str(s.get("ow_time_mode", "Live")))
			s["ow_time_mode"] = modes[posmod((mi if mi >= 0 else 0) + delta, 3)]
			if str(s["ow_time_mode"]) == "Fixed":
				s["time_of_day"] = float(s.get("ow_fixed_hour", 14.0))
		"ow_fixed_hour":
			var fh: float = fposmod(float(s.get("ow_fixed_hour", 14.0)) + 0.5 * float(delta), 24.0)
			s["ow_fixed_hour"] = fh
			s["time_of_day"] = fh
			s["ow_time_mode"] = "Fixed"
		"ow_start_hour":
			s["ow_start_hour"] = fposmod(float(s.get("ow_start_hour", 8.0)) + 0.5 * float(delta), 24.0)
		"ow_time_speed":
			var sp: Array = OwConditions.OW_CLOCK_SPEEDS
			var si: int = 0
			for k in range(sp.size()):
				if absf(float(sp[k]) - float(s.get("ow_time_speed", 1.0))) < 0.01:
					si = k
					break
			s["ow_time_speed"] = float(sp[posmod(si + delta, sp.size())])
		"ow_weather_pick":
			var pre: Array = ["Live"] + OwConditions.WEATHER_PRESETS
			var cur := 0
			if str(s.get("ow_weather_mode", "Live")) == "Preset":
				var pi: int = pre.find(str(s.get("ow_weather_preset", "clear")).strip_edges().to_lower())
				cur = pi if pi > 0 else 1
			var ni: int = posmod(cur + delta, pre.size())
			if ni == 0:
				s["ow_weather_mode"] = "Live"
			else:
				var pn: String = str(pre[ni])
				s["ow_weather_mode"] = "Preset"
				s["ow_weather_preset"] = pn
				var pst: Dictionary = OwConditions.preset(pn)
				if not pst.is_empty():
					s["ow_wind_ms"] = float(pst.get("wind_ms", 2.0))
					s["ow_visibility_m"] = float(pst.get("visibility_m", 24000.0))
				for wk in ["clear", "rain", "fog", "snow"]:
					if pn == wk:
						s["weather"] = wk.capitalize()
		"ow_wind_ms":
			s["ow_weather_mode"] = "Preset"
			s["ow_wind_ms"] = clampf(float(s.get("ow_wind_ms", 2.0)) + float(delta), 0.0, 40.0)
		"ow_visibility_m":
			s["ow_weather_mode"] = "Preset"
			s["ow_visibility_m"] = clampf(float(s.get("ow_visibility_m", 24000.0)) + 500.0 * float(delta), 40.0, 40000.0)
		_:
			return
	store.save_settings()
	print("[options] %s: %s" % [key, _option_value(key) if key != "live" else ("Time live" if delta == 0 else "Weather live")])
	_on_options_changed()


# F7 / F8 / Y (driving and pause menu).
func _condition_key(key: String) -> void:
	if store == null or conditions == null:
		return
	match key:
		"F7":
			conditions.key_time(store, -0.5)
		"F8":
			conditions.key_time(store, 0.5)
		"Y":
			conditions.key_weather(store)
		_:
			return
	_on_options_changed()
	if _fx != null and session != null and _load_state == "done":
		# Finish the weather blend quickly when paused or just stepped.
		conditions.update(0.0, store)
		_fx.set_quality(str(store.settings.get("quality", "Medium")))


func _on_back_requested() -> void:
	if session == null:
		_save_session_now()
		get_tree().quit()
		return
	_save_session_now()
	_stop_drive()
	store.reload_save()
	_open_menu()
	if menu != null:
		menu.queue_redraw()


# Write save.ron for the running session (last train, route, start point and
# driving state), in the same file layout as the Rust mode.
func _save_session_now() -> bool:
	if session == null or _active_point.is_empty() or store == null:
		return false
	var d: Dictionary = session.save_snapshot(str(_active_point.get("id", "")), str(_active_point.get("name", "")), int(store.settings.get("selected_route", 0)))
	return store.write_save(d)


func _find_save_point(d: Dictionary) -> Dictionary:
	var sp := str(d.get("start_point", ""))
	var rn := str(d.get("route_name", ""))
	if not _active_point.is_empty() and (str(_active_point.get("id", "")) == sp or str(_active_point.get("name", "")) == rn):
		return _active_point.duplicate(true)
	var point := _find_point(sp)
	if not point.is_empty():
		return point
	for p in TrackSource.all_points():
		if str(p.get("name", "")) == rn:
			return p
	return {}


func _find_save_train_index(d: Dictionary) -> int:
	var n: int = core.train_count()
	if n <= 0:
		return -1
	var tn := str(d.get("train_name", ""))
	for i in range(n):
		if str(core.train_info(i).get("name", "")) == tn:
			return i
	return clampi(int(d.get("train_index", 0)), 0, n - 1)


func _on_resume_requested() -> void:
	if store == null:
		return
	store.reload_save()
	if store.save.is_empty():
		print("[game] resume refused: %s" % store.save_message)
		return
	var d: Dictionary = store.save.duplicate(true)
	var point := _find_save_point(d)
	if point.is_empty():
		print("[game] resume refused: saved session route is not in this build: %s" % str(d.get("route_name", "")))
		return
	var ti := _find_save_train_index(d)
	print("[game] loading saved session: %s" % store.summary())
	var res: Dictionary = await _start_drive(point, ti, d)
	if bool(res.get("ok", false)):
		print("[game] loaded saved session: %s" % store.summary())
	else:
		print("[game] resume refused: %s" % str(res.get("note", "")))


func _stop_drive() -> void:
	_stop_fx()
	_stop_tile_stream()
	if station_world != null:
		station_world.detach()
	if tile_world != null:
		tile_world.detach()
	if tile_store != null:
		tile_store.stop_route()
	if _station_note != null:
		_station_note.visible = false
	if _paused:
		_set_paused(false)
	if _pause_menu != null:
		_pause_menu.close()
	if session != null:
		session.queue_free()
		session = null
	if world != null:
		var par: Node = world.get_parent()
		if par != null:
			par.remove_child(world)
		world.queue_free()
		world = null
	path = null


func _on_start_requested(train_index: int, point_id: String) -> void:
	var point := _find_point(point_id)
	if point.is_empty():
		return
	# Remember the last train, route and start point in settings.ron.
	if store != null:
		store.settings["selected_train"] = train_index
		store.settings["selected_start"] = str(point.get("id", ""))
		store.save_settings()
	await _start_drive(point, train_index, {})


func _show_loading(title: String) -> void:
	if _loading_layer == null:
		_loading_layer = LoadingScreen.new()
		add_child(_loading_layer)
	_loading_layer.show_loading(title)


func _hide_loading() -> void:
	if _loading_layer != null:
		_loading_layer.hide_loading()


# Show the screen that launched the drive again when a build fails.
func _restore_menu_after_fail(from_map: bool) -> void:
	if _menu_layer != null:
		_menu_layer.visible = true
	if from_map and map_screen != null:
		map_screen.visible = true
	elif menu != null:
		menu.visible = true


func _remove_world(w) -> void:
	if w == null:
		return
	var par: Node = w.get_parent()
	if par != null:
		par.remove_child(w)
	w.queue_free()


# Wait for an async START (menu Start, map START DRIVING, resume) to finish.
func _wait_drive_ready(max_s: float = 900.0) -> bool:
	var t0 := Time.get_ticks_msec()
	while true:
		if _load_state == "failed":
			return false
		if _load_state == "done" and session != null and world != null and path != null:
			return true
		if Time.get_ticks_msec() - t0 > int(max_s * 1000.0):
			return false
		await get_tree().process_frame
	return false


# Plain reason why the start-area tile files that the world core will read are
# not usable, or an empty problem when they are all there and parse as map data.
func _start_tiles_problem(point: Dictionary) -> Dictionary:
	var tp = point.get("_tile_plan", {})
	if not (tp is Dictionary) or (tp as Dictionary).is_empty():
		return {"problem": "", "file": ""}
	var chunks: Array = (tp as Dictionary).get("chunks", [])
	var idxs: Array = (tp as Dictionary).get("start_indices", [])
	if idxs.is_empty():
		return {"problem": "no start tile is listed for this route", "file": ""}
	for i in idxs:
		var ii := int(i)
		if ii < 0 or ii >= chunks.size():
			return {"problem": "the start tile list is bad", "file": ""}
		var f := str(chunks[ii].get("file", ""))
		var pr := RouteTileStream.file_problem(f)
		if pr != "":
			return {"problem": pr, "file": f}
	return {"problem": "", "file": ""}


func _start_drive(point: Dictionary, train_index: int, load_save: Dictionary) -> Dictionary:
	var t_all := Time.get_ticks_msec()
	if _paused:
		_paused = false
	if _pause_menu != null:
		_pause_menu.close()
	_stop_drive()
	var from_map: bool = map_screen != null and map_screen.visible
	if _menu_layer != null:
		_menu_layer.visible = false
	# Hide the menu and map screens too, so their Esc handler is not active.
	if menu != null:
		menu.visible = false
	if map_screen != null:
		map_screen.visible = false
	_load_state = "loading"
	_load_note = ""
	_loading_captured = OS.get_environment("OW_MAP_SHOTS") == ""
	_show_loading(str(point.get("name", "")))
	var route_title := str(point.get("name", "Open World route"))
	var proof_on := OS.get_environment("OW_MAP_FIRST_PROOF").strip_edges() != ""
	var note := ""
	var map_source := str(store.settings.get("map_source", "All")) if store != null else "All"
	# Missing area data: download on the loading screen, with real file counts.
	# NWR only still downloads OpenStreetMap for stations, signals and lineside.
	# Before the line is built the start-area tile files are checked: a bad or
	# stale cached tile is removed and fetched again, and the check runs once
	# more on the files the world core will really read.
	var start_ok := false
	for attempt in range(1, 3):
		var cached: Dictionary = {}
		if map_screen != null and map_screen.has_method("cached_area_for_point"):
			cached = map_screen.cached_area_for_point(point)
		if not cached.is_empty():
			point["area"] = str(cached.get("area", ""))
			if cached.has("_tile_plan"):
				point["_tile_plan"] = cached["_tile_plan"]
			if cached.has("_rail_osm_file"):
				point["_rail_osm_file"] = str(cached["_rail_osm_file"])
			print("[game] data cached for %s: area=%s" % [route_title, str(point["area"])])
			if proof_on:
				print("[OW_MAP_FIRST_PROOF] cached=true area=%s title='%s'" % [str(point["area"]), route_title])
		elif map_screen != null and map_screen.has_method("start_route_download_for_point"):
			print("[game] downloading data for %s on the loading screen (attempt %d)" % [route_title, attempt])
			if proof_on:
				print("[OW_MAP_FIRST_PROOF] cached=false title='%s' attempt=%d" % [route_title, attempt])
			if _loading_layer != null:
				_loading_layer.update_progress({"stage": "Downloading data for this route", "detail": "", "progress": 0.0, "steps_done": 0, "steps_total": 0})
			var started: bool = map_screen.start_route_download_for_point(point)
			if not started:
				note = "Could not start the data download for this route."
				_hide_loading()
				if map_screen != null:
					map_screen.on_drive_finished(false, note)
				_restore_menu_after_fail(from_map)
				_load_state = "failed"
				_load_note = note
				return {"ok": false, "note": note}
			var last_dl_line := ""
			var dl_ok := false
			while true:
				var ds: Dictionary = map_screen.download_state()
				var dstg := str(ds.get("stage", ""))
				var ddn := int(ds.get("done_count", 0))
				var dtt := int(ds.get("total", 0))
				if _loading_layer != null:
					_loading_layer.update_progress({"stage": dstg, "detail": "", "progress": float(ds.get("progress", 0.0)), "steps_done": ddn, "steps_total": dtt})
				var dline := "%s (%d / %d)" % [dstg, ddn, dtt] if dtt > 0 else dstg
				if dline != last_dl_line:
					last_dl_line = dline
					print("[game] downloading: %s" % dline)
					if proof_on:
						print("[OW_MAP_FIRST_PROOF] loading title='%s' status='%s' done=%d total=%d progress=%.2f visible=%s" % [route_title, dline, ddn, dtt, float(ds.get("progress", 0.0)), str(_loading_layer != null and _loading_layer.visible)])
				if bool(ds.get("done", false)):
					dl_ok = bool(ds.get("ok", false))
					if dl_ok:
						var got: Dictionary = ds.get("point", {})
						if not got.is_empty():
							point = got
						point["area"] = str(point.get("area", ""))
					else:
						note = str(ds.get("note", "Could not download the data for this route."))
					break
				await get_tree().process_frame
			if not dl_ok:
				_hide_loading()
				if map_screen != null:
					map_screen.on_drive_finished(false, note)
				_restore_menu_after_fail(from_map)
				_load_state = "failed"
				_load_note = note
				print("[game] could not download %s: %s" % [route_title, note])
				return {"ok": false, "note": note}
		# A finished download covers the route tiles and DEM tiles. Without a
		# download, build the tile plan from the map screen so a plan is ready.
		var tp0 = point.get("_tile_plan", {})
		var rf0 := str(point.get("_rail_osm_file", ""))
		if (not (tp0 is Dictionary) or (tp0 as Dictionary).is_empty() or rf0 == "" or not FileAccess.file_exists(rf0)) and map_screen != null and map_screen.has_method("route_tile_plan_for_point"):
			var tp2: Dictionary = map_screen.route_tile_plan_for_point(point)
			if not tp2.is_empty():
				point["_tile_plan"] = tp2
				point["_rail_osm_file"] = str(point.get("_rail_osm_file", ""))
		var chk: Dictionary = _start_tiles_problem(point)
		var prob := str(chk.get("problem", ""))
		if prob == "":
			start_ok = true
			break
		var bad_file := str(chk.get("file", ""))
		print("[game] start-area map data for %s is not usable: %s %s" % [str(point.get("area", "")), bad_file.get_file() if bad_file != "" else "(no file)", prob])
		if bad_file != "" and FileAccess.file_exists(bad_file):
			DirAccess.remove_absolute(bad_file)
		if attempt >= 2 or map_screen == null or not map_screen.has_method("start_route_download_for_point"):
			break
		print("[game] fetching the start-area map data again for %s" % route_title)
	if not start_ok:
		var chk2: Dictionary = _start_tiles_problem(point)
		var bad2 := str(chk2.get("file", ""))
		note = "The line could not be built: the start-area OpenStreetMap map data for %s is not usable. Tile %s %s. Step: checking the start-area map data before the build. Check your internet connection and free disk space, then press START DRIVING to try again." % [str(point.get("area", "")), bad2.get_file() if bad2 != "" else "(no file)", str(chk2.get("problem", "is missing"))]
		_hide_loading()
		if map_screen != null:
			map_screen.on_drive_finished(false, note)
		_restore_menu_after_fail(from_map)
		_load_state = "failed"
		_load_note = note
		print("[game] could not build %s: %s" % [route_title, note])
		return {"ok": false, "note": note}
	if not point.has("opts") or not (point["opts"] is Dictionary):
		point["opts"] = {}
	point["opts"]["nwr_zip"] = str(store.settings.get("nwr_zip", "")) if store != null else ""
	point["opts"]["map_source"] = map_source
	point["opts"]["default_limit_kmh"] = float(point.get("limit_kmh", 160.0))
	var replace_names: Array = station_store.replace_station_names() if station_store != null else []
	if tile_store != null:
		for sn in tile_store.station_replace_names():
			if not replace_names.has(str(sn)):
				replace_names.append(str(sn))
	point["opts"]["station_replace"] = PackedStringArray(replace_names)
	if replace_names.size() > 0:
		print("[stations] enabled plugins and tiles replace the normal station building at: %s" % ", ".join(replace_names))
	# Lazy route data tiles: the start tile(s) are in the world config, the rest
	# stream from the worker threads while driving.
	var tp = point.get("_tile_plan", {})
	var rail_file := str(point.get("_rail_osm_file", ""))
	if (not (tp is Dictionary) or (tp as Dictionary).is_empty()) and map_screen != null and map_screen.has_method("route_tile_plan_for_point"):
		var tp2: Dictionary = map_screen.route_tile_plan_for_point(point)
		if not tp2.is_empty():
			tp = tp2
			rail_file = str(point.get("_rail_osm_file", ""))
	var start_files := PackedStringArray()
	var start_bounds := PackedFloat64Array()
	var start_indices := PackedInt32Array()
	if tp is Dictionary and not (tp as Dictionary).is_empty():
		var all_chunks: Array = (tp as Dictionary).get("chunks", [])
		for i in (tp as Dictionary).get("start_indices", []):
			var ii := int(i)
			if ii < 0 or ii >= all_chunks.size():
				continue
			var ch: Dictionary = all_chunks[ii]
			start_files.append(str(ch["file"]))
			start_bounds.append_array(PackedFloat64Array([float(ch["lat0"]), float(ch["lon0"]), float(ch["lat1"]), float(ch["lon1"])]))
			start_indices.append(ii)
	if start_files.size() > 0:
		point["opts"]["lazy_data"] = true
		point["opts"]["osm_tile_files"] = start_files
		point["opts"]["osm_tile_bounds"] = start_bounds
		point["opts"]["osm_tile_indices"] = start_indices
		if rail_file != "" and FileAccess.file_exists(rail_file):
			point["opts"]["rail_osm_file"] = rail_file
		else:
			print("[game] no OSM rail cache for %s; the world core uses the start-area map data" % route_title)
	else:
		print("[game] tile plan unavailable for %s" % route_title)
	print("[game] map source: %s (nwr_zip=%s)" % [map_source, str(point["opts"]["nwr_zip"])])
	var res: Dictionary = TrackSource.start_build_async(self, point)
	var world_async = res.get("world", null)
	note = str(res.get("note", ""))
	if world_async == null:
		_hide_loading()
		_restore_menu_after_fail(from_map)
		_load_state = "failed"
		_load_note = note
		print("[game] could not build %s: %s" % [str(point.get("name", "")), note])
		return {"ok": false, "note": note}
	# Plant prototypes (trees, bushes, grass) must be on the world before the
	# loading screen integrates the first tiles, because the tile builder makes
	# the plant instances while it loads. _dress_world() sets the same cached
	# prototypes again after the build.
	WorldLook._build_trees(world_async)
	var t0 := Time.get_ticks_msec()
	var last_load_line := ""
	while true:
		var pr: Dictionary = world_async.build_progress()
		if _loading_layer != null:
			var lpr: Dictionary = pr.duplicate()
			lpr["steps_done"] = int(pr.get("tiles_done", 0))
			lpr["steps_total"] = int(pr.get("tiles_total", 0))
			_loading_layer.update_progress(lpr)
		var stg := str(pr.get("stage", ""))
		var dline := str(pr.get("detail", ""))
		var ltd := int(pr.get("tiles_done", 0))
		var ltt := int(pr.get("tiles_total", 0))
		if stg == "Loading tiles" and ltt > 0:
			dline = "Loading tiles (%d / %d)" % [ltd, ltt]
		var lline := dline if stg == "Loading tiles" and ltt > 0 else (stg if (dline == "" or dline == stg) else "%s - %s" % [stg, dline])
		if lline != last_load_line:
			last_load_line = lline
			print("[game] loading: %s (%.0f%%)" % [lline, float(pr.get("progress", 0.0)) * 100.0])
		if bool(pr.get("done", false)):
			if not bool(pr.get("ok", true)):
				note = "The world core could not build this line: %s." % str(pr.get("error", "unknown error"))
				_hide_loading()
				_remove_world(world_async)
				_restore_menu_after_fail(from_map)
				_load_state = "failed"
				_load_note = note
				print("[game] could not build %s: %s" % [str(point.get("name", "")), note])
				return {"ok": false, "note": note}
			# Proof handshake: keep the loading screen up until the frame is saved.
			if not _loading_captured:
				await get_tree().process_frame
				continue
			break
		await get_tree().process_frame
	var build_ms := Time.get_ticks_msec() - t0
	var fin: Dictionary = TrackSource.finish_build(self, world_async, point)
	world = fin.get("world", null)
	path = fin.get("path", null)
	if world == null or path == null:
		note = str(fin.get("note", ""))
		_hide_loading()
		_restore_menu_after_fail(from_map)
		_load_state = "failed"
		_load_note = note
		print("[game] could not build %s: %s" % [str(point.get("name", "")), note])
		_active_point = {}
		return {"ok": false, "note": note}
	_active_point = point
	if world != null:
		_dress_world(world)
		if station_world != null:
			station_world.setup(world, station_store)
		_station_route_started(world)
		_tile_route_started(world)
		var st: Dictionary = world.stats()
		print("[game] world built in %d ms (%s): route %.0f m, tracks %.0f m, crossings=%d stations=%d platforms=%d boards=%d frogs=%d buffers=%d" % [
			build_ms, str(point.get("name", "")), float(st.get("routes_last_s", 0.0)) - float(st.get("routes_first_s", 0.0)),
			float(st.get("track_len", 0.0)), int(st.get("crossings", 0)), int(st.get("stations", 0)),
			int(st.get("platforms", 0)), int(st.get("station_boards", 0)), int(st.get("frogs", 0)), int(st.get("buffer_stops", 0))])
		print("[game] stats=", JSON.stringify(st))
		var ln := str(world.lineside_note())
		if ln != "":
			print("[game] lineside:\n", ln)
		var sr := str(world.source_report())
		if sr != "":
			print("[game] source report:\n", sr)
		if world.has_method("speed_report"):
			var spr := str(world.speed_report())
			if spr != "":
				print("[game] speed report:\n", spr)
		if world.has_method("gradient_report"):
			var grr := str(world.gradient_report())
			if grr != "":
				print("[game] gradient report:\n", grr)
	session = load("res://trains/scripts/train_session.gd").new()
	add_child(session)
	session.world = world
	session.setup(core, train_index, path, store)
	session.sim.set_enforce_speed_limit(bool(store.settings.get("enforce_speed_limit", true)))
	session.input_enabled = true
	session.lights_on = true
	_autosave_t = 0.0
	if not load_save.is_empty():
		# Resume: back to the saved place, controls, camera and look angles.
		session.apply_save(load_save)
		print("[game] resume: %s on %s at s=%.1f m, speed %.1f km/h, camera %s" % [str(session.info["name"]), str(point.get("name", "")), session.sim.get_s_front(), session.sim.speed_kmh(), session.camera_mode])
	else:
		var cam_mode: String = str(store.settings.get("camera_mode", "Chase")).to_lower()
		session.set_camera_mode(cam_mode if ["cab", "chase", "side", "overhead", "trackside", "free"].has(cam_mode) else "chase")
		var sf: float = minf(path.length - 15.0, session.sim.consist_length() + 25.0)
		# Start at a station: put the train on the platform track with its front
		# at the platform stopping point (forward end of the platform).
		if world != null and world.has_method("start_platform"):
			var sp: Dictionary = world.start_platform()
			if bool(sp.get("found", false)):
				var stop_s := float(sp.get("stop_s", -1.0))
				var front_min := minf(session.sim.consist_length(), path.length - 15.0)
				if stop_s > 0.0:
					sf = maxf(front_min, minf(stop_s, path.length - 5.0))
				print("[game] start platform: station='%s' osm=%d s0=%.1f s1=%.1f stop_s=%.1f train_front=%.1f consist=%.1f" % [
					str(sp.get("station", "")), int(sp.get("osm_id", 0)), float(sp.get("s0", 0.0)), float(sp.get("s1", 0.0)),
					float(sp.get("stop_s", 0.0)), sf, session.sim.consist_length()])
		session.sim.set_s_front(sf)
		session.sim.set_speed_mps(0.0)
		session.refresh_view()
	# Resume keeps the saved time and weather; a new drive uses the chosen settings.
	if not load_save.is_empty() and store != null:
		var wpreset := str(OwConditions.MENU_WEATHER_TO_PRESET.get(str(store.settings.get("weather", "Clear")), "clear"))
		store.settings["ow_time_mode"] = "Fixed"
		store.settings["ow_fixed_hour"] = fposmod(session.clock_s / 3600.0, 24.0)
		store.settings["time_of_day"] = float(store.settings["ow_fixed_hour"])
		store.settings["ow_weather_mode"] = "Preset"
		store.settings["ow_weather_preset"] = wpreset
		var pst: Dictionary = OwConditions.preset(wpreset)
		if not pst.is_empty():
			store.settings["ow_wind_ms"] = float(pst.get("wind_ms", 2.0))
			store.settings["ow_visibility_m"] = float(pst.get("visibility_m", 24000.0))
		store.save_settings()
	if conditions != null:
		conditions.start_drive(store, float(point.get("lat", 56.11965)), float(point.get("lon", -3.9343)))
		conditions.update(0.0, store)
		session.conditions = conditions
		session.clock_s = fposmod(float(conditions.time.get("local_time", session.clock_s / 3600.0)), 24.0) * 3600.0
		session.apply_options()
		if session.path != null:
			session.refresh_view()
	# Remember the last route area for the open world map, and write the save.
	store.save_last_area(point)
	_save_session_now()
	_attach_look(world)
	if conditions != null:
		var cw: Dictionary = conditions.weather_state
		var clook: Dictionary = WorldLook.state(float(conditions.time.get("local_time", 12.0)), cw)
		print("[conditions] drive start: %s | local_time=%s | weather=%s cloud=%.2f visibility=%.0f m snow=%.2f rain=%.2f fog=%.3f wind=%.1f m/s | sun_energy=%.3f exposure=%.2f" % [str(conditions.time_label), OwConditions.format_time_of_day(float(conditions.time.get("local_time", 0.0))), str(cw.get("kind", "Clear")), float(cw.get("cloud", 0.0)), float(cw.get("visibility_m", 0.0)), float(cw.get("snow_intensity", 0.0)), float(cw.get("rain_intensity", 0.0)), float(cw.get("fog", 0.0)), float(cw.get("wind_ms", 0.0)), float(clook.get("sun_energy", 0.0)), float(clook.get("exposure", 0.0))])
	print("[game] drive: %s on %s; path %.0f m; real world=%s; camera=%s" % [str(session.info["name"]), str(point.get("name", "")), path.length, str(world != null), session.camera_mode])
	print("[game] load time: %d ms total (%d ms world build, %s)" % [Time.get_ticks_msec() - t_all, build_ms, str(point.get("name", ""))])
	_hide_loading()
	_start_tile_stream(point)
	_load_state = "done"
	_load_note = ""
	_pause_notice = ""
	return {"ok": true, "note": ""}


func _station_route_started(w: Node3D) -> void:
	if w == null or station_store == null:
		return
	var info: Dictionary = w.lineside_info()
	var names: Array = []
	for st in info.get("stations", []):
		if st is Dictionary:
			var nm := str(st.get("name", ""))
			if nm != "" and not names.has(nm):
				names.append(nm)
	# Enabled but not installed plugins that cover a station of this route are
	# fetched in the background; the route load never waits for them.
	station_store.fetch_for_stations(names)
	if names.size() == 0:
		return
	var parts: Array = []
	var seen := {}
	for e in station_store.catalog:
		var id := str(e.get("id", ""))
		if seen.has(id):
			continue
		var covers := false
		for sn in e.get("stations", []):
			if names.has(str(sn)):
				covers = true
				break
		if not covers:
			continue
		var installed: bool = station_store.local_plugins.has(id)
		var enabled: bool = station_store.is_enabled(id)
		if installed and enabled:
			continue
		seen[id] = true
		if not bool(e.get("compatible", false)):
			parts.append("%s (not compatible with this game)" % str(e.get("name", id)))
		elif enabled and not installed:
			parts.append("%s (downloading in the background)" % str(e.get("name", id)))
		elif not installed:
			parts.append("%s (not installed)" % str(e.get("name", id)))
		else:
			parts.append("%s (switched off)" % str(e.get("name", id)))
	if parts.size() == 0:
		return
	_show_station_note("Station plugins for this route: " + ", ".join(parts) + ".  Open Options > Stations from the map screen to install or switch on.")


func _tile_route_started(w: Node3D) -> void:
	if w == null or tile_store == null or tile_world == null:
		return
	tile_world.setup(w, tile_store, station_store)
	var names: Array = []
	# Stations of the whole planned route (from the map plan) decide which
	# station tiles belong to the route, independent of the route start point.
	if _active_point is Dictionary:
		var opts = (_active_point as Dictionary).get("opts", {})
		if opts is Dictionary:
			for nm in (opts as Dictionary).get("route_stations", []):
				var sn := str(nm).strip_edges()
				if sn != "" and not names.has(sn):
					names.append(sn)
	for st in w.lineside_info().get("stations", []):
		if st is Dictionary:
			var nm2 := str(st.get("name", ""))
			if nm2 != "" and not names.has(nm2):
				names.append(nm2)
	tile_store.start_route(w, names)


func _show_station_note(text: String) -> void:
	if _station_layer == null:
		_station_layer = CanvasLayer.new()
		_station_layer.layer = 26
		add_child(_station_layer)
		_station_note = Label.new()
		_station_note.add_theme_font_size_override("font_size", 13)
		_station_note.add_theme_color_override("font_color", Color(1.0, 1.0, 1.0))
		var sb := StyleBoxFlat.new()
		sb.bg_color = Color(0.06, 0.09, 0.13, 0.82)
		sb.set_corner_radius_all(4)
		sb.content_margin_left = 10.0
		sb.content_margin_right = 10.0
		sb.content_margin_top = 6.0
		sb.content_margin_bottom = 6.0
		_station_note.add_theme_stylebox_override("normal", sb)
		_station_note.mouse_filter = Control.MOUSE_FILTER_IGNORE
		_station_layer.add_child(_station_note)
		_station_note.set_anchors_and_offsets_preset(Control.PRESET_BOTTOM_LEFT)
		_station_note.offset_left = 12.0
		_station_note.offset_right = 760.0
		_station_note.offset_top = -62.0
		_station_note.offset_bottom = -26.0
	_station_note.text = text
	_station_note.visible = true
	_station_note_t = 10.0
	print("[stations] %s" % text)


func _start_tile_stream(point: Dictionary) -> void:
	_stop_tile_stream()
	var tp = point.get("_tile_plan", {})
	if world == null or not (tp is Dictionary) or (tp as Dictionary).is_empty():
		return
	var cdir := ""
	if map_screen != null and map_screen.has_method("_corridor_cache_dir"):
		cdir = str(map_screen._corridor_cache_dir())
	if cdir == "":
		return
	_tile_stream = RouteTileStream.new()
	_tile_stream.setup(world, tp, cdir, str(point.get("area", "")))
	_tile_stream.start()
	_tile_done_logged = false
	if _tile_layer == null:
		_tile_layer = CanvasLayer.new()
		_tile_layer.layer = 30
		add_child(_tile_layer)
		_tile_label = Label.new()
		_tile_label.add_theme_font_size_override("font_size", 13)
		_tile_label.modulate = Color(0.85, 0.92, 0.98, 0.82)
		_tile_layer.add_child(_tile_label)
		_tile_label.set_anchors_and_offsets_preset(Control.PRESET_TOP_RIGHT)
		_tile_label.offset_left = -260.0
		_tile_label.offset_right = -14.0
		_tile_label.offset_top = 10.0
		_tile_label.horizontal_alignment = HORIZONTAL_ALIGNMENT_RIGHT
	_tile_label.visible = true
	var sm: Dictionary = _tile_stream.summary()
	_tile_label.text = "Map data %d / %d" % [int(sm.get("applied", 0)), int(sm.get("total", 0))]
	if _proof_tile_on():
		print("[OW_TILE_PROOF] stream_start area=%s total=%d start_tiles=%d lazy=true" % [str(point.get("area", "")), int(sm.get("total", 0)), int(sm.get("start", 0))])


func _stop_tile_stream() -> void:
	if _tile_stream != null:
		_tile_stream.stop()
		_tile_stream = null
	if _tile_label != null:
		_tile_label.visible = false


func _proof_tile_on() -> bool:
	return OS.get_environment("OW_TILE_PROOF").strip_edges() != ""


func _tile_stream_step() -> void:
	if _tile_stream == null or world == null or session == null:
		return
	var s: float = float(session._stream_s()) if session.has_method("_stream_s") else float(session.sim.get_s_front())
	var spd := 0.0
	if session.sim != null and session.sim.has_method("speed_mps"):
		spd = float(session.sim.speed_mps())
	else:
		spd = float(session.sim.speed_kmh()) / 3.6
	# Signed speed: the route tile stream looks ahead in the travel direction,
	# so a reversing train keeps fetching the tiles it is heading toward.
	if session.sim != null and session.sim.has_method("get_reverser") and int(session.sim.get_reverser()) == 2:
		spd = -absf(spd)
	_tile_stream.update(s, spd)
	var sm: Dictionary = _tile_stream.summary()
	var done := bool(sm.get("done", false))
	if _tile_label != null:
		if done:
			_tile_label.visible = false
		else:
			var extra := ""
			var fw := int(sm.get("failed_waiting", 0))
			if fw > 0:
				extra = " (retrying %d)" % fw
			_tile_label.text = "Map data %d / %d%s" % [int(sm.get("applied", 0)), int(sm.get("total", 0)), extra]
	if done and not _tile_done_logged:
		_tile_done_logged = true
		_tile_log_done(sm, "driving")


func _tile_log_done(sm: Dictionary, tag: String) -> void:
	var rss := 0.0
	var peak := 0.0
	if world != null:
		var ws: Dictionary = world.stream_stats()
		rss = float(ws.get("rss_mb", 0.0))
		peak = float(ws.get("peak_loaded_bytes", 0.0))
	if _proof_tile_on():
		print("[OW_TILE_PROOF] stream_done tag=%s applied=%d total=%d network_fetches=%d cache_hits=%d retries=%d failed_waiting=%d rss_mb=%.0f osm_applied=%d osm_pending=%d" % [
			tag, int(sm.get("applied", 0)), int(sm.get("total", 0)), int(sm.get("network_fetches", 0)),
			int(sm.get("cache_hits", 0)), int(sm.get("retries", 0)), int(sm.get("failed_waiting", 0)),
			rss, int(world.osm_tiles_applied()) if world != null else 0, int(world.osm_tiles_pending()) if world != null else 0])


func _find_point(id: String) -> Dictionary:
	for p in TrackSource.all_points():
		if str(p.get("id", "")) == id:
			return p
	# Hidden debug points (OW_DEBUG_POINT=<area>): never listed in the menu.
	for p in TrackSource.debug_points():
		if str(p.get("id", "")) == id:
			return p
	return {}


# ---------------------------------------------------------------- pause + save --
func _ensure_pause_menu() -> void:
	if _pause_menu == null:
		_pause_menu = PauseMenu.new()
		add_child(_pause_menu)
		_pause_menu.setup(self)


# Pause stops the train simulation and opens the Rust-style pause window.
func _set_paused(p: bool) -> void:
	if _paused == p:
		return
	_paused = p
	if p:
		if session != null:
			_pre_pause_process = session.is_processing()
			_pre_pause_input = session.input_enabled
			session.set_process(false)
			session.input_enabled = false
		_ensure_pause_menu()
		_pause_menu.open(_pause_notice)
		print("[game] paused")
	else:
		if _pause_menu != null:
			_pause_menu.close()
		if session != null:
			session.set_process(_pre_pause_process)
			session.input_enabled = _pre_pause_input
		print("[game] resumed")


func _pause_continue() -> void:
	if _paused:
		_set_paused(false)


# F6 / pause row Save your game: write save.ron now, even while driving.
func _pause_save() -> void:
	if session == null or store == null:
		return
	var ok: bool = _save_session_now()
	if ok:
		_pause_notice = "Session saved: %s" % store.summary()
		print("[game] session saved: %s summary='%s'" % [store.save_path(), store.summary()])
	else:
		_pause_notice = "Save failed: could not write save.ron"
		print("[game] save failed: %s" % store.save_path())
	if _pause_menu != null:
		_pause_menu.set_notice(_pause_notice)


# F9 / pause row Load saved session: re-read save.ron, rebuild that route and
# apply the saved train state (the loading screen runs as for Start).
func _pause_load() -> bool:
	if session == null or store == null:
		return false
	store.reload_save()
	if store.save.is_empty():
		var why: String = store.save_message if store.save_message != "" else "No saved session yet."
		_pause_notice = "Resume refused: %s" % why
		print("[game] resume refused: %s" % why)
		if _pause_menu != null:
			_pause_menu.set_notice(_pause_notice)
		return false
	var d: Dictionary = store.save.duplicate(true)
	var point := _find_save_point(d)
	var ti := _find_save_train_index(d)
	if point.is_empty() or ti < 0:
		_pause_notice = "Resume refused: saved session route or train is not in this build."
		print("[game] %s" % _pause_notice)
		if _pause_menu != null:
			_pause_menu.set_notice(_pause_notice)
		return false
	var sum: String = store.summary()
	_set_paused(false)
	print("[game] loading saved session: %s" % sum)
	var res: Dictionary = await _start_drive(point, ti, d)
	if bool(res.get("ok", false)):
		print("[game] loaded saved session: %s" % sum)
		return true
	_pause_notice = "Resume refused: %s" % str(res.get("note", ""))
	print("[game] %s" % _pause_notice)
	return false


# Restart / Backspace: reload the same route at its start.
func _pause_restart() -> void:
	if session == null or _active_point.is_empty():
		return
	var point := _active_point.duplicate(true)
	var ti: int = int(session.train_index)
	var load_save: Dictionary = {}
	_set_paused(false)
	print("[game] restart: %s (train %d)" % [str(point.get("name", "")), ti])
	var res: Dictionary = await _start_drive(point, ti, load_save)
	print("[game] restart done: ok=%s" % str(res.get("ok", false)))


func _pause_main_menu() -> void:
	if session == null:
		return
	_save_session_now()
	_set_paused(false)
	_stop_drive()
	_active_point = {}
	if store != null:
		store.reload_save()
	_open_menu()
	if menu != null:
		menu.queue_redraw()
	print("[game] main menu")


func _pause_quit() -> void:
	_save_session_now()
	_set_paused(false)
	print("[game] quit")
	get_tree().quit(0)


# Content Report page: the data the current drive is using.
func _content_report_lines() -> Array:
	var lines: Array = []
	lines.append("Open World Train Sim - Content Report")
	if _active_point.is_empty():
		lines.append("Route: (none)")
	else:
		var pt: Dictionary = _active_point
		lines.append("Route: %s" % str(pt.get("name", "")))
		lines.append("Start point: %s   Area: %s" % [str(pt.get("id", "")), str(pt.get("area", "(map route)"))])
		lines.append("Start lat/lon: %.5f, %.5f   Heading: %.1f deg" % [float(pt.get("lat", 0.0)), float(pt.get("lon", 0.0)), float(pt.get("heading_deg", 0.0))])
		if pt.has("lat2") and pt.has("lon2"):
			lines.append("End lat/lon: %.5f, %.5f" % [float(pt.get("lat2", 0.0)), float(pt.get("lon2", 0.0))])
		var o: Dictionary = pt.get("opts", {})
		lines.append("Route options: back=%.0f m ahead=%.0f m workers=%s" % [float(o.get("back", 0.0)), float(o.get("ahead", 0.0)), str(o.get("stream_workers", "default"))])
	var cdir: String = TrackSource.cache_dir()
	lines.append("Cache folder: %s" % cdir)
	var d := DirAccess.open(cdir)
	if d == null:
		lines.append("Cache: folder not found")
	else:
		var files: Array = d.get_files()
		files.sort()
		var listed := 0
		for f in files:
			if f.ends_with(".json") or f.ends_with(".owdem"):
				var fa := FileAccess.open(cdir.path_join(f), FileAccess.READ)
				var sz: int = fa.get_length() if fa != null else 0
				if fa != null:
					fa.close()
				lines.append("Cache: %s (%.1f MB)" % [f, float(sz) / 1048576.0])
				listed += 1
		if listed == 0:
			lines.append("Cache: no OSM/DEM files yet")
	if world != null:
		var st: Dictionary = world.stats()
		lines.append("World route: %.0f m (s %.0f..%.0f)   Tiles: %d x %.0f m" % [float(st.get("routes_last_s", 0.0)) - float(st.get("routes_first_s", 0.0)), float(st.get("routes_first_s", 0.0)), float(st.get("routes_last_s", 0.0)), int(world.tile_count()), float(world.tile_len())])
		lines.append("Track: %.0f m; ways=%d track_edges=%d loose_ends=%d joins=%d dead_ends=%d frogs=%d buffers=%d osm_stops=%d" % [float(st.get("track_len", 0.0)), int(st.get("ways", 0)), int(st.get("track_edges", 0)), int(st.get("loose_ends", 0)), int(st.get("shared_junctions", 0)), int(st.get("dead_ends", 0)), int(st.get("frogs", 0)), int(st.get("buffer_stops", 0)), int(st.get("osm_buffer_stops", 0))])
		lines.append("Ground: tris=%.0f verts=%d cut_max=%.1f m fill_max=%.1f m" % [float(st.get("ground_tris", 0.0)), int(st.get("ground_verts", 0)), float(st.get("cut_max", 0.0)), float(st.get("fill_max", 0.0))])
		lines.append("Track meshes: rail_tris=%d ballast_tris=%d sleeper_tris=%d" % [int(st.get("rail_tris", 0)), int(st.get("ballast_tris", 0)), int(st.get("sleeper_tris", 0))])
		lines.append("Lineside: crossings=%d stations=%d platforms=%d boards=%d footbridges=%d subways=%d" % [int(st.get("crossings", 0)), int(st.get("stations", 0)), int(st.get("platforms", 0)), int(st.get("station_boards", 0)), int(st.get("footbridges", 0)), int(st.get("subways", 0))])
		var li: Dictionary = world.lineside_info()
		for s in li.get("stations", []):
			lines.append("Station: %s (%d platforms)" % [str(s.get("name", "")), int(s.get("platforms", 0))])
		var sc: Dictionary = world.scenery_info()
		lines.append("Scenery: buildings=%d signals=%d masts=%d trees=%d bushes=%d walls=%d roads=%d water=%d bridges=%d violations=%d tris=%d" % [int(sc.get("buildings_placed", 0)), int(sc.get("signals_placed", 0)), int(sc.get("masts_placed", 0)), int(sc.get("trees_placed", 0)), int(sc.get("bushes_placed", 0)), int(sc.get("wall_panels", 0)), int(sc.get("roads_placed", 0)), int(sc.get("water_areas_placed", 0)), int(sc.get("bridges_placed", 0)), int(sc.get("clearances_violations", 0)), int(sc.get("scenery_tris", 0))])
		var sr2 := str(world.source_report())
		if sr2 != "":
			for sl in sr2.split("\n"):
				lines.append(str(sl))
		var ss: Dictionary = world.stream_stats()
		lines.append("Stream: window [%d..%d] behind=%.0f ahead=%.0f loaded=%d queued=%d building=%d loaded_mb=%.1f workers=%d built_total=%d" % [int(ss.get("window_first", 0)), int(ss.get("window_last", 0)), float(ss.get("behind", 0.0)), float(ss.get("ahead", 0.0)), int(ss.get("loaded_count", 0)), int(ss.get("queued_count", 0)), int(ss.get("building_count", 0)), float(ss.get("loaded_mb", 0.0)), int(ss.get("worker_threads", 0)), int(ss.get("tiles_built_total", 0))])
	if session != null:
		var nveh: int = int(session.info.get("vehicles", []).size())
		lines.append("Train: %s (%s)   vehicles=%d   drive path=%.0f m" % [str(session.info.get("name", "")), str(session.info.get("number", "")), nveh, path.length if path != null else 0.0])
		lines.append("State: s=%.1f m speed=%.1f km/h throttle=%d brake=%d reverser=%d camera=%s elapsed=%.0f s" % [session.sim.get_s_front(), session.sim.speed_kmh(), session.sim.get_throttle(), session.sim.get_brake(), session.sim.get_reverser(), session.camera_mode, session.elapsed_s])
		lines.append("Clock: time_of_day=%.3f h   weather=%s" % [fposmod(session.clock_s / 3600.0, 24.0), AppStore.canonical_weather(store.settings.get("weather", "Clear")) if store != null else "Clear"])
	if store != null:
		lines.append("Settings file: %s" % store.settings_path())
		lines.append("Save file: %s" % store.save_path())
		if store.save.is_empty():
			lines.append("Save slot: %s" % store.save_message)
		else:
			lines.append("Save summary: %s" % store.summary())
		var la: String = store.last_area_path()
		var latxt := FileAccess.get_file_as_string(la).strip_edges() if FileAccess.file_exists(la) else "(none)"
		lines.append("Last area file: %s -> %s" % [la, latxt])
	var ver: Dictionary = Engine.get_version_info()
	lines.append("Engine: Godot %s" % str(ver.get("string", "")))
	return lines


func _unhandled_input(event: InputEvent) -> void:
	if not (event is InputEventKey):
		return
	var k: InputEventKey = event
	if not k.pressed or k.echo:
		return
	# Map Key Commands overlay: close with Esc, F1 or Enter. Options handles
	# its own closing keys in start_menu.gd.
	if _pause_menu != null and _pause_menu._help_overlay and _pause_menu.visible:
		if k.keycode == KEY_ESCAPE or k.keycode == KEY_F1 or k.keycode == KEY_ENTER or k.keycode == KEY_KP_ENTER:
			_pause_menu.close_help_overlay()
			get_viewport().set_input_as_handled()
			return
	if session == null:
		return
	if _paused:
		if _pause_menu != null and _pause_menu.handle_key(k):
			get_viewport().set_input_as_handled()
		return
	match k.keycode:
		KEY_ESCAPE:
			_set_paused(true)
			get_viewport().set_input_as_handled()
		KEY_F6:
			_pause_save()
			get_viewport().set_input_as_handled()
		KEY_F9:
			_pause_load()
			get_viewport().set_input_as_handled()
		KEY_F7:
			_condition_key("F7")
			get_viewport().set_input_as_handled()
		KEY_F8:
			_condition_key("F8")
			get_viewport().set_input_as_handled()
		KEY_Y:
			_condition_key("Y")
			get_viewport().set_input_as_handled()


# ---------------------------------------------------------------- proof -------
func _pause_row_center(id: String) -> Vector2:
	if _pause_menu == null:
		return Vector2(-1.0, -1.0)
	_pause_menu._layout()
	for i in range(_pause_menu.ROW_LABELS.size()):
		if str(_pause_menu.ROW_LABELS[i][0]) == id:
			var r: Rect2 = _pause_menu._row_rects[i]
			return r.position + r.size * 0.5
	return Vector2(-1.0, -1.0)


# Pause / save / load / restart / main menu / quit proof (OW_PAUSE_SHOTS=<dir>).
func _run_pause_proof(dir: String) -> void:
	DirAccess.make_dir_recursive_absolute(dir)
	_ensure_env()
	_open_menu()
	await _frames(2)
	menu.select_train(1)
	menu.select_point(0)
	await _frames(2)
	menu.start_requested.emit(1, "scenario_stirling")
	await _wait_drive_ready()
	if session == null or world == null or path == null:
		print("[proof] FAILED: no real driving session for scenario_stirling")
		get_tree().quit(1)
		return
	# Drive a little, then Esc opens the pause window.
	session.input_enabled = false
	session.sim.set_reverser(0)
	session.sim.set_brake(0)
	session.sim.set_throttle(4)
	session.simulate(6.0)
	session.refresh_view()
	var s_before: float = session.sim.get_s_front()
	await _frames(3)
	var s_moving: float = session.sim.get_s_front()
	# F6 while driving (not paused): save without pausing.
	await _press_key(KEY_F6)
	await _frames(2)
	print("[proof] save F6 while driving: paused=%s notice='%s' exists=%s" % [str(_paused), str(_pause_notice), str(FileAccess.file_exists(store.save_path()))])
	await _press_key(KEY_ESCAPE)
	await _frames(3)
	print("[proof] pause open: visible=%s paused=%s sim_process=%s rows=%d notice='%s' s_moving=%.2f -> %.2f" % [str(_pause_menu != null and _pause_menu.visible), str(_paused), str(session.is_processing()), _pause_menu.ROW_LABELS.size() if _pause_menu != null else 0, str(_pause_notice), s_before, s_moving])
	await _save(dir, "70_pause_window.png")
	var s_p1: float = session.sim.get_s_front()
	await _frames(20)
	var s_p2: float = session.sim.get_s_front()
	print("[proof] pause holds simulation: s %.3f -> %.3f over 20 frames (moved %.4f m)" % [s_p1, s_p2, absf(s_p2 - s_p1)])
	# Key Commands page (F1), then back.
	await _press_key(KEY_F1)
	await _frames(3)
	print("[proof] key commands page: mode=%s visible=%s" % [str(_pause_menu._mode), str(_pause_menu.visible)])
	await _save(dir, "71_pause_key_commands.png")
	await _press_key(KEY_ESCAPE)
	await _frames(2)
	# Content report page (F10), then back.
	await _press_key(KEY_F10)
	await _frames(3)
	print("[proof] content report page: mode=%s lines=%d" % [str(_pause_menu._mode), _pause_menu._report_lines.size()])
	await _save(dir, "72_pause_content_report.png")
	await _press_key(KEY_ESCAPE)
	await _frames(2)
	# F6 save while paused (pause window hotkey).
	await _press_key(KEY_F6)
	await _frames(2)
	var save_txt: String = FileAccess.get_file_as_string(store.save_path())
	print("[proof] pause save F6: notice='%s' path=%s exists=%s version2=%s weather=%s car_s=%s" % [str(_pause_notice), store.save_path(), str(FileAccess.file_exists(store.save_path())), str(save_txt.contains("version: 2")), str(save_txt.contains("weather: ")), str(save_txt.contains("car_s_m: ["))])
	# settings.ron full Rust fields and weather names round-trip.
	var stxt: String = FileAccess.get_file_as_string(store.settings_path())
	var rust_fields := ["quality", "fsr", "sharpen", "sharpen_amount", "master_volume", "mouse_sensitivity", "speed_unit", "selected_route", "selected_train", "selected_activity", "openrails_folder", "use_osm_openworld", "drive_mode", "explore_start", "explore_reverse", "enforce_speed_limit", "aws_enabled", "branch_switches", "time_of_day", "weather", "ow_time_mode", "ow_fixed_hour", "ow_start_hour", "ow_time_speed", "ow_weather_mode", "ow_weather_preset", "ow_wind_ms", "ow_visibility_m"]
	var missing: Array = []
	for f in rust_fields:
		if not stxt.contains("    %s:" % f):
			missing.append(f)
	var w_ok: bool = false
	var w_label := ""
	if store != null:
		store.settings["weather"] = "Overcast, rain"
		store.save_settings()
		var fresh_s = AppStore.new()
		w_ok = str(fresh_s.settings.get("weather", "")) == "Rain"
		w_label = AppStore.weather_label(fresh_s.settings.get("weather", ""))
		store.settings["weather"] = "Rain"
		store.save_settings()
		var stxt2: String = FileAccess.get_file_as_string(store.settings_path())
		print("[proof] settings.ron: fields=%d missing=%s weather_value=Rain in_file=%s label='%s' roundtrip=%s" % [rust_fields.size(), str(missing), str(stxt2.contains("weather: Rain")), w_label, str(w_ok)])
	# Fresh reader must read the save and settings (weather names and lists).
	var fresh = AppStore.new()
	print("[proof] save.ron reload: ok=%s version=%d route='%s' train='%s' s_front=%.1f throttle=%d weather=%s time_of_day=%.3f car_s=%d car_v=%d camera=%s cab_yaw=%.3f" % [str(not fresh.save.is_empty()), int(fresh.save.get("version", 0)), str(fresh.save.get("route_name", "")), str(fresh.save.get("train_name", "")), float(fresh.save.get("s_front", 0.0)), int(fresh.save.get("throttle", 0)), str(fresh.save.get("weather", "")), float(fresh.save.get("time_of_day", 0.0)), (fresh.save.get("car_s_m", []) as Array).size(), (fresh.save.get("car_speed_mps", []) as Array).size(), str(fresh.save.get("camera_mode", "")), float(fresh.save.get("cab_yaw", 0.0))])
	# Continue playing row (mouse click) works.
	session.input_enabled = false
	await _press_key(KEY_ESCAPE)
	await _frames(2)
	await _click_at(_pause_row_center("resume"))
	await _frames(2)
	print("[proof] pause row Continue playing: paused=%s pause_visible=%s" % [str(_paused), str(_pause_menu.visible if _pause_menu != null else false)])
	# F9 while driving (not paused): rebuild the route and restore the save.
	var s_saved: float = session.sim.get_s_front()
	var th_saved: int = session.sim.get_throttle()
	await _press_key(KEY_F9)
	await _frames(2)
	await _wait_drive_ready()
	var s_loaded: float = session.sim.get_s_front() if session != null else -1.0
	print("[proof] load F9 while driving: paused=%s session=%s s %.1f -> %.1f throttle %d -> %d camera=%s" % [str(_paused), str(session != null), s_saved, s_loaded, th_saved, session.sim.get_throttle() if session != null else -1, session.camera_mode if session != null else "?"])
	await _frames(3)
	await _save(dir, "73_after_load.png")
	# Restart row (mouse click): same route at its start.
	var path_len_before: float = path.length
	session.input_enabled = false
	await _press_key(KEY_ESCAPE)
	await _frames(2)
	await _click_at(_pause_row_center("restart"))
	await _frames(2)
	await _wait_drive_ready()
	var s_restart: float = session.sim.get_s_front() if session != null else -1.0
	print("[proof] pause row Restart: session=%s s %.1f -> %.1f path %.0f -> %.0f paused=%s" % [str(session != null), s_loaded, s_restart, path_len_before, path.length if path != null else 0.0, str(_paused)])
	await _frames(3)
	# Main menu row (mouse click): stops the drive and returns to the menu.
	session.input_enabled = false
	await _press_key(KEY_ESCAPE)
	await _frames(2)
	await _click_at(_pause_row_center("menu"))
	await _frames(4)
	print("[proof] pause row Main menu: session=%s menu_visible=%s resume_wording='%s' last_area='%s'" % [str(session != null), str(menu != null and menu.visible), menu._subtext() if menu != null else "", FileAccess.get_file_as_string(store.last_area_path()).strip_edges()])
	# Quit row (mouse click): open the pause window over the menu (no route
	# rebuild needed) and confirm the click makes the app exit with code 0.
	_ensure_pause_menu()
	_pause_menu.open("")
	await _frames(3)
	print("[proof] pause row Quit click at %s" % str(_pause_row_center("quit")))
	await _click_at(_pause_row_center("quit"))
	await _frames(3)
	print("[proof] FAILED: Quit row did not quit")
	get_tree().quit(1)


# Options + time/weather proof (OW_OPTIONS_SHOTS=<dir>): every row changes
# settings and logs applied values; 22:00 + Snow drive; F7/F8/Y; pause right column.
func _run_options_proof(dir: String) -> void:
	DirAccess.make_dir_recursive_absolute(dir)
	_ensure_env()
	_open_menu()
	await _frames(2)
	menu.select_train(1)
	menu.select_point(0)
	await _frames(2)
	menu.open_options()
	await _frames(2)
	# Every Options row must change its value (and save + emit apply).
	var row_ok := 0
	var row_bad: Array = []
	for i in range(menu.OPT_ROWS.size()):
		var key: String = str(menu.OPT_ROWS[i]["key"])
		var before: String = str(menu._opt_value(key))
		menu._opt_step(i, 1)
		var after: String = str(menu._opt_value(key))
		if before != after:
			row_ok += 1
		else:
			row_bad.append("%d:%s" % [i, key])
	print("[proof] options rows changed: %d / %d; unchanged=%s" % [row_ok, menu.OPT_ROWS.size(), str(row_bad)])
	# Set 22:00 and Snow through the same helpers the menu fields use.
	menu.open_options()
	OwConditions.set_menu_time(store, 22.0)
	OwConditions.set_menu_weather(store, "Snow")
	store.save_settings()
	_on_options_changed()
	menu.sync_from_store()
	menu._opt_row = 10
	await _frames(2)
	await _save(dir, "80_options_dialog.png")
	var stxt: String = FileAccess.get_file_as_string(store.settings_path())
	var rust_fields := ["quality", "fsr", "sharpen", "sharpen_amount", "master_volume", "mouse_sensitivity", "speed_unit", "selected_route", "selected_train", "selected_activity", "openrails_folder", "use_osm_openworld", "drive_mode", "explore_start", "explore_reverse", "enforce_speed_limit", "aws_enabled", "branch_switches", "time_of_day", "weather", "ow_time_mode", "ow_fixed_hour", "ow_start_hour", "ow_time_speed", "ow_weather_mode", "ow_weather_preset", "ow_wind_ms", "ow_visibility_m"]
	var missing: Array = []
	for f in rust_fields:
		if not stxt.contains("    %s:" % f):
			missing.append(f)
	print("[proof] settings.ron after options: fields=%d missing=%s weather_Snow=%s fixed_22=%s preset_snow=%s time_22=%s" % [rust_fields.size(), str(missing), str(stxt.contains("weather: Snow")), str(stxt.contains("ow_fixed_hour: 22")), str(stxt.contains("ow_weather_preset: \"snow\"")), str(stxt.contains("time_of_day: 22"))])
	print("[proof] menu choice: time=%s weather=%s" % [str(menu._field_label("time")), str(menu._field_label("weather"))])
	# Browse / Reload folder hook.
	DirAccess.make_dir_recursive_absolute("/tmp/owopt_openrails")
	var tf := FileAccess.open("/tmp/owopt_openrails/test.trk", FileAccess.WRITE)
	if tf != null:
		tf.store_string("test")
		tf.close()
	menu._browser_open_at()
	menu._browser_load("/tmp/owopt_openrails")
	menu._browser_use()
	menu._opt_button("folder_reload")
	print("[proof] folder browse: openrails_folder=%s status='%s'" % [str(store.settings.get("openrails_folder", "")), str(menu._folder_status)])
	store.settings["openrails_folder"] = ""
	store.save_settings()
	menu._scan_openrails_folder()
	menu.close_options()
	await _frames(1)
	# START DRIVING reads the chosen time and weather.
	menu.start_requested.emit(1, "scenario_stirling")
	await _wait_drive_ready()
	if session == null or world == null or path == null:
		print("[proof] FAILED: no real driving session for scenario_stirling")
		get_tree().quit(1)
		return
	_freeze()
	conditions.update(0.0, store)
	session._push_ui()
	if session.hud != null:
		session.hud.queue_redraw()
	await _frames(8)
	conditions.update(0.0, store)
	session.clock_s = fposmod(float(conditions.time.get("local_time", 0.0)), 24.0) * 3600.0
	session._push_ui()
	if session.hud != null:
		session.hud.queue_redraw()
	await _frames(2)
	var w: Dictionary = conditions.weather_state
	var look: Dictionary = WorldLook.state(float(conditions.time.get("local_time", 0.0)), w)
	var hud_clock_s: float = float(session.hud.state.get("clock_s", -1.0)) if session.hud != null else -1.0
	var hud_weather: String = str(session.hud.state.get("weather", "")) if session.hud != null else ""
	print("[proof] drive 22:00 Snow: time=%s local=%s weather=%s cloud=%.2f vis=%.0f snow=%.2f fog=%.3f | sun_energy=%.3f exposure=%.2f | HUD clock=%s (%s) HUD weather=%s" % [str(conditions.time_label), OwConditions.format_time_of_day(float(conditions.time.get("local_time", 0.0))), str(w.get("kind", "")), float(w.get("cloud", 0.0)), float(w.get("visibility_m", 0.0)), float(w.get("snow_intensity", 0.0)), float(w.get("fog", 0.0)), float(look.get("sun_energy", 0.0)), float(look.get("exposure", 0.0)), OwConditions.format_time_of_day(hud_clock_s / 3600.0), str(snappedf(hud_clock_s, 1.0)), hud_weather])
	await _save(dir, "82_drive_22_snow.png")
	# Drive HUD / effects follow options: mph unit, AWS flag, sharpen, FSR scaling.
	store.settings["speed_unit"] = "Mph"
	store.settings["aws_enabled"] = true
	_on_options_changed()
	session._push_ui()
	var mph_ok: bool = str(session.hud.state.get("speed_unit", "")) == "Mph" and bool(session.hud.state.get("aws_enabled", false))
	print("[proof] drive options: speed_unit=Mph -> HUD=%s; aws_enabled=true -> HUD=%s" % [str(session.hud.state.get("speed_unit", "")), str(session.hud.state.get("aws_enabled", false))])
	store.settings["speed_unit"] = "Kmh"
	store.settings["aws_enabled"] = false
	_on_options_changed()
	var sharp_vis := false
	store.settings["sharpen"] = false
	_on_options_changed()
	sharp_vis = _fx != null and _fx._sharpen_layer != null and not _fx._sharpen_layer.visible
	store.settings["sharpen"] = true
	_on_options_changed()
	print("[proof] drive fx options: mph+aws_ok=%s sharpen off hides layer=%s sharpen on layer=%s" % [str(mph_ok), str(sharp_vis), str(_fx != null and _fx._sharpen_layer != null and _fx._sharpen_layer.visible)])
	store.settings["fsr"] = false
	_on_options_changed()
	var fsr_off_ok: bool = get_viewport().scaling_3d_mode == Viewport.SCALING_3D_MODE_BILINEAR and absf(get_viewport().scaling_3d_scale - 1.0) < 0.01
	store.settings["fsr"] = true
	_on_options_changed()
	print("[proof] view scaling: fsr off bilinear 1.0=%s; fsr on mode=%d scale=%.2f" % [str(fsr_off_ok), get_viewport().scaling_3d_mode, get_viewport().scaling_3d_scale])
	# F7 / F8 / Y while driving.
	var t0: float = float(store.settings.get("ow_fixed_hour", 0.0))
	_condition_key("F8")
	var t1: float = float(store.settings.get("ow_fixed_hour", 0.0))
	_condition_key("F7")
	var t2: float = float(store.settings.get("ow_fixed_hour", 0.0))
	var w0: String = str(store.settings.get("ow_weather_preset", ""))
	_condition_key("Y")
	var w1: String = str(store.settings.get("ow_weather_preset", ""))
	print("[proof] drive keys: F8 %.1f -> %.1f, F7 -> %.1f; Y %s -> %s" % [t0, t1, t2, w0, w1])
	# Back to 22:00 Snow and let the weather blend finish.
	OwConditions.set_menu_time(store, 22.0)
	OwConditions.set_menu_weather(store, "Snow")
	store.save_settings()
	_on_options_changed()
	conditions.update(9.0, store)
	session._push_ui()
	if session.hud != null:
		session.hud.queue_redraw()
	await _frames(2)
	# Pause menu right column (Open World Time and Weather controls).
	await _press_key(KEY_ESCAPE)
	await _frames(3)
	if session.hud != null:
		_ensure_pause_menu()
	_pause_menu._layout()
	print("[proof] pause right column: visible=%s paused=%s time='%s' weather='%s' wind='%s' vis='%s' live_btns=%s" % [str(_pause_menu != null and _pause_menu.visible), str(_paused), _option_value("ow_time_mode"), _option_value("ow_weather_pick"), _option_value("ow_wind_ms"), _option_value("ow_visibility_m"), str(_pause_menu._live_rects.keys())])
	await _save(dir, "83_pause_conditions.png")
	# Click the wind minus button in the pause right column.
	_pause_menu._layout()
	var wind0: float = float(store.settings.get("ow_wind_ms", 0.0))
	var hit := Vector2(-1.0, -1.0)
	for cr in _pause_menu._cond_rects:
		if str(cr["key"]) == "ow_wind_ms":
			var rr: Rect2 = cr["minus"]
			hit = rr.position + rr.size * 0.5
	await _click_at(hit)
	await _frames(2)
	var wind1: float = float(store.settings.get("ow_wind_ms", 0.0))
	print("[proof] pause wind minus click at %s: %.0f -> %.0f; F7/F8/Y while paused:" % [str(hit), wind0, wind1])
	await _press_key(KEY_F8)
	var ph1: float = float(conditions.time.get("local_time", 0.0))
	await _press_key(KEY_F7)
	var ph2: float = float(conditions.time.get("local_time", 0.0))
	await _press_key(KEY_Y)
	var pw: String = OwConditions.weather_choice_label(store.settings)
	print("[proof] pause keys: F8 local=%.2f, F7 local=%.2f, Y weather=%s" % [ph1, ph2, pw])
	get_tree().quit(0)


# Camera views + driving keys proof (OW_CAMERA_SHOTS=<dir>): one frame of each
# of the 6 views, the Key Commands page, every key handled in the log, then
# save and load back to the same view and free camera pose.
func _run_camera_proof(dir: String) -> void:
	DirAccess.make_dir_recursive_absolute(dir)
	_ensure_env()
	_open_menu()
	await _frames(2)
	menu.start_requested.emit(1, "scenario_stirling")
	await _wait_drive_ready()
	if session == null or world == null or path == null:
		print("[proof] FAILED: no real driving session for scenario_stirling")
		get_tree().quit(1)
		return
	session.set_process(true)
	session.input_enabled = true
	session.sim.set_reverser(0)
	session.sim.set_brake(0)
	session.sim.set_throttle(0)
	session.sim.set_speed_mps(0.0)
	session.refresh_view()
	await _frames(4)
	print("[proof] camera proof start: mode=%s camera_current=%s viewport_cam=%s" % [session.camera_mode, str(session.cam.current), str(get_viewport().get_camera_3d() == session.cam)])
	var modes := ["cab", "chase", "side", "overhead", "trackside", "free"]
	for i in range(6):
		await _tap_key(KEY_1 + i)
		await _frames(1)
		var cpos: Vector3 = session.cam.global_position
		print("[proof] view %d (%s): mode=%s fov=%.1f cam_pos=(%.1f, %.1f, %.1f) current=%s" % [i + 1, modes[i], session.camera_mode, session.cam.fov, cpos.x, cpos.y, cpos.z, str(session.cam.current)])
		await _save(dir, "9%d_%s.png" % [i + 1, modes[i]])

	# Chase orbit, wheel zoom, then B snap behind the train.
	await _tap_key(KEY_2)
	await _frames(2)
	var yaw0: float = session.chase_yaw
	var pitch0: float = session.chase_pitch
	var dist0: float = session.chase_distance
	await _mouse_drag(Vector2(180.0, 70.0), 3)
	await _frames(2)
	print("[proof] chase orbit drag: yaw %.3f -> %.3f, pitch %.3f -> %.3f" % [yaw0, session.chase_yaw, pitch0, session.chase_pitch])
	await _wheel(1)
	await _wheel(1)
	var dist_after: float = session.chase_distance
	print("[proof] chase wheel zoom up x2: distance %.1f -> %.1f m" % [dist0, dist_after])
	await _wheel(-1)
	print("[proof] chase wheel zoom down: distance %.1f -> %.1f m" % [dist_after, session.chase_distance])
	await _tap_key(KEY_B)
	await _frames(2)
	print("[proof] B snap chase: mode=%s yaw=%.3f pitch=%.3f distance=%.1f" % [session.camera_mode, session.chase_yaw, session.chase_pitch, session.chase_distance])

	# Trackside T cycles the 3 spots.
	await _tap_key(KEY_5)
	await _frames(2)
	var spot0: int = session._trackside_spot
	await _tap_key(KEY_T)
	await _frames(2)
	var spot1: int = session._trackside_spot
	await _tap_key(KEY_T)
	await _frames(2)
	var spot2: int = session._trackside_spot
	print("[proof] T trackside spots: %d -> %d -> %d" % [spot0, spot1, spot2])
	await _tap_key(KEY_T)
	await _frames(2)

	# Free camera: start pose, I/K along line, Q/E lift, J/L strafe, Shift
	# boost, wheel move along view, N station, M speed limit sign.
	await _tap_key(KEY_6)
	await _frames(3)
	var f0: Vector3 = session._get_free_eye()
	var span0: float = session._nearest_s(f0)
	print("[proof] free start: eye=(%.1f, %.1f, %.1f) yaw=%.3f pitch=%.3f s=%.0f ground=%.1f" % [f0.x, f0.y, f0.z, session.free_yaw, session.free_pitch, span0, session._ground_at(f0)])
	session._held_keys[KEY_I] = true
	await _frames(3)
	session._held_keys[KEY_I] = false
	await _frames(1)
	var f1: Vector3 = session._get_free_eye()
	var span1: float = session._nearest_s(f1)
	print("[proof] free I along line: s %.1f -> %.1f m, eye=(%.1f, %.1f, %.1f), yaw=%.3f pitch=%.3f" % [span0, span1, f1.x, f1.y, f1.z, session.free_yaw, session.free_pitch])
	session._held_keys[KEY_SHIFT] = true
	var f_fast0: Vector3 = session._get_free_eye()
	var s_fast0: float = session._nearest_s(f_fast0)
	session._held_keys[KEY_I] = true
	await _frames(3)
	session._held_keys[KEY_I] = false
	session._held_keys[KEY_SHIFT] = false
	await _frames(1)
	var s_fast1: float = session._nearest_s(session._get_free_eye())
	print("[proof] free Shift boost I: s %.1f -> %.1f m (boost=%.0f), normal step was %.1f m" % [s_fast0, s_fast1, 4.0, span1 - span0])
	session._held_keys[KEY_K] = true
	await _frames(2)
	session._held_keys[KEY_K] = false
	await _frames(1)
	var span_k: float = session._nearest_s(session._get_free_eye())
	print("[proof] free K along line: s %.1f -> %.1f m, yaw=%.3f" % [s_fast1, span_k, session.free_yaw])
	var y_e0: float = session._get_free_eye().y
	session._held_keys[KEY_E] = true
	await _frames(2)
	session._held_keys[KEY_E] = false
	await _frames(1)
	var y_e1: float = session._get_free_eye().y
	session._held_keys[KEY_Q] = true
	await _frames(2)
	session._held_keys[KEY_Q] = false
	await _frames(1)
	var y_q1: float = session._get_free_eye().y
	print("[proof] free E raise / Q lower: y %.1f -> %.1f -> %.1f (emergency brake not fired=%s)" % [y_e0, y_e1, y_q1, str(session.sim.get_brake() == 0)])
	var before_strafe: Vector3 = session._get_free_eye()
	session._held_keys[KEY_L] = true
	await _frames(2)
	session._held_keys[KEY_L] = false
	await _frames(1)
	var after_l: Vector3 = session._get_free_eye()
	session._held_keys[KEY_J] = true
	await _frames(2)
	session._held_keys[KEY_J] = false
	await _frames(1)
	var after_j: Vector3 = session._get_free_eye()
	print("[proof] free L/J strafe: moved %.2f m then back %.2f m" % [before_strafe.distance_to(after_l), after_l.distance_to(after_j)])
	# Wheel moves along the view direction.
	var wheel0: Vector3 = session._get_free_eye()
	await _wheel(1)
	var wheel1: Vector3 = session._get_free_eye()
	print("[proof] free wheel up: eye moved %.2f m along view" % wheel0.distance_to(wheel1))
	# Ground clamp: put the eye far below ground, let one frame clamp it.
	var gy: float = session._ground_at(Vector3(wheel1.x, 0.0, wheel1.z))
	session._set_free_eye(Vector3(wheel1.x, -500.0, wheel1.z))
	await _frames(3)
	var clamped: Vector3 = session._get_free_eye()
	print("[proof] free ground clamp: ground %.1f m, eye y -500 -> %.1f (min ground+1.2 = %.1f)" % [gy, clamped.y, gy + 1.2])
	# N next station, M next speed limit sign.
	await _tap_key(KEY_N)
	await _frames(2)
	var s_n: float = session._nearest_s(session._get_free_eye())
	print("[proof] N next station: s=%.0f m (%d stations), eye=(%.1f, %.1f, %.1f)" % [s_n, session._station_s.size(), session._get_free_eye().x, session._get_free_eye().y, session._get_free_eye().z])
	await _tap_key(KEY_M)
	await _frames(2)
	var s_m: float = session._nearest_s(session._get_free_eye())
	print("[proof] M next speed limit sign: s=%.0f m, limit=%.0f km/h" % [s_m, path.speed_limit_for(s_m, session.sim.consist_length())])
	# Free orbit with right mouse drag.
	var fy0: float = session.free_yaw
	var fp0: float = session.free_pitch
	await _mouse_drag(Vector2(-140.0, 50.0), 3)
	await _frames(2)
	print("[proof] free orbit drag: yaw %.3f -> %.3f, pitch %.3f -> %.3f" % [fy0, session.free_yaw, fp0, session.free_pitch])
	await _save(dir, "96b_free_moved.png")

	# Remaining driving keys: all handled and logged.
	await _tap_key(KEY_W)
	await _tap_key(KEY_S)
	await _tap_key(KEY_D)
	await _tap_key(KEY_A)
	await _tap_key(KEY_R)
	await _tap_key(KEY_R)
	await _tap_key(KEY_R)
	await _tap_key(KEY_SPACE)
	var h_down := InputEventKey.new()
	h_down.keycode = KEY_H
	h_down.physical_keycode = KEY_H
	h_down.pressed = true
	Input.parse_input_event(h_down)
	await _frames(4)
	var bell_on: bool = session.sound.bell_playing()
	var h_up := InputEventKey.new()
	h_up.keycode = KEY_H
	h_up.physical_keycode = KEY_H
	h_up.pressed = false
	Input.parse_input_event(h_up)
	await _frames(3)
	var bell_off: bool = session.sound.bell_playing()
	print("[proof] H bell hold: playing on press=%s, stopped on release=%s, rings=%d" % [str(bell_on), str(not bell_off), session.sound.bell_count])
	await _tap_key(KEY_O)
	var muted_on: bool = session.sound.muted
	await _tap_key(KEY_O)
	var muted_off: bool = session.sound.muted
	print("[proof] O mute: on=%s off=%s" % [str(muted_on), str(not muted_off)])
	var vol0: float = float(store.settings.get("master_volume", 0.8))
	await _tap_key(KEY_MINUS)
	var vol1: float = float(store.settings.get("master_volume", 0.8))
	await _tap_key(KEY_EQUAL)
	var vol2: float = float(store.settings.get("master_volume", 0.8))
	print("[proof] - / = volume: %.2f -> %.2f -> %.2f" % [vol0, vol1, vol2])
	await _tap_key(KEY_F4)
	await _frames(3)
	print("[proof] F4 sound list: visible=%s overlay=%s lines=%d" % [str(session.sound_list_visible), str(session._sound_panel.visible if session._sound_panel != null else false), session._sound_list_text().split("\n").size()])
	await _save(dir, "98_sound_list.png")
	await _tap_key(KEY_F4)
	await _frames(1)
	await _tap_key(KEY_X)
	await _tap_key(KEY_G)
	await _tap_key(KEY_Z)
	var z_on: bool = session.electric_override
	await _tap_key(KEY_Z)
	print("[proof] X/G/Z hooks: Z flag %s -> %s; brake=%d throttle=%d" % [str(z_on), str(session.electric_override), session.sim.get_brake(), session.sim.get_throttle()])
	# E outside free view is still the emergency brake; U is headlights.
	await _tap_key(KEY_1)
	await _tap_key(KEY_E)
	print("[proof] E emergency outside free view: brake=%d" % session.sim.get_brake())
	await _tap_key(KEY_A)
	await _tap_key(KEY_D)
	var lights0: bool = session.lights_on
	await _tap_key(KEY_U)
	var lights1: bool = session.lights_on
	await _tap_key(KEY_U)
	print("[proof] U headlights: %s -> %s -> %s" % [str(lights0), str(lights1), str(session.lights_on)])
	await _tap_key(KEY_V)
	print("[proof] V cab look reset: look_forward=%s" % str(session.look_forward()))
	await _tap_key(KEY_3)
	await _tap_key(KEY_C)
	await _tap_key(KEY_C)
	await _tap_key(KEY_4)
	await _tap_key(KEY_5)
	await _tap_key(KEY_6)
	await _tap_key(KEY_F3)
	await _tap_key(KEY_F3)
	await _tap_key(KEY_F12)
	await _tap_key(KEY_F12)
	var t0: float = float(conditions.time.get("local_time", 0.0))
	await _tap_key(KEY_F8)
	await _tap_key(KEY_F7)
	await _tap_key(KEY_Y)
	print("[proof] F3/F12/F8/F7/Y: time %.2f -> %.2f, weather=%s, HUD visible=%s, fps=%s" % [t0, float(conditions.time.get("local_time", 0.0)), OwConditions.weather_choice_label(store.settings), str(session.hud.visible), str(session.hud.show_fps)])

	# Key Commands page (pause menu F1): save a frame and check notes.
	await _tap_key(KEY_ESCAPE)
	await _frames(3)
	await _tap_key(KEY_F1)
	await _frames(3)
	print("[proof] Key Commands page: pause_visible=%s mode=%s has_notes=%s has_godot_extras=%s" % [str(_pause_menu != null and _pause_menu.visible), str(_pause_menu._mode), str(_pause_menu.CONTROLS_TEXT.contains("NOTES (this build")), str(_pause_menu.CONTROLS_TEXT.contains("Godot extra"))])
	await _save(dir, "97_key_commands.png")
	await _tap_key(KEY_ESCAPE)
	await _frames(2)
	await _tap_key(KEY_ESCAPE)
	await _frames(3)
	print("[proof] resume after help: paused=%s input=%s" % [str(_paused), str(session.input_enabled)])

	# Save then load must return to the same view and free camera pose.
	await _tap_key(KEY_6)
	await _frames(2)
	session._held_keys[KEY_I] = true
	await _frames(3)
	session._held_keys[KEY_I] = false
	await _mouse_drag(Vector2(90.0, 30.0))
	await _wheel(1)
	await _frames(2)
	var save_mode: String = session.camera_mode
	var save_eye: Vector3 = session._get_free_eye()
	var save_yaw: float = session.free_yaw
	var save_pitch: float = session.free_pitch
	await _tap_key(KEY_F6)
	await _frames(3)
	var save_txt: String = FileAccess.get_file_as_string(store.save_path())
	print("[proof] save F6 in Free view: mode=%s eye=(%.2f, %.2f, %.2f) yaw=%.4f pitch=%.4f | save.ron Free=%s free_pos_Some=%s" % [save_mode, save_eye.x, save_eye.y, save_eye.z, save_yaw, save_pitch, str(save_txt.contains('camera_mode: "Free"')), str(save_txt.contains("free_pos: Some("))])
	await _tap_key(KEY_2)
	await _frames(2)
	print("[proof] switched away before load: mode=%s" % session.camera_mode)
	await _tap_key(KEY_F9)
	await _frames(1)
	await _wait_drive_ready()
	if session == null:
		print("[proof] FAILED: no session after F9 load")
		get_tree().quit(1)
		return
	await _frames(4)
	var load_eye: Vector3 = session._get_free_eye()
	var eye_err: float = load_eye.distance_to(save_eye)
	print("[proof] load F9: mode=%s (want %s) free_pos=(%.2f, %.2f, %.2f) yaw=%.4f (want %.4f) pitch=%.4f (want %.4f) eye_err=%.4f m current=%s" % [session.camera_mode, save_mode, load_eye.x, load_eye.y, load_eye.z, session.free_yaw, save_yaw, session.free_pitch, save_pitch, eye_err, str(session.cam.current)])
	var ok: bool = session.camera_mode == save_mode and eye_err < 0.05 and absf(session.free_yaw - save_yaw) < 0.001 and absf(session.free_pitch - save_pitch) < 0.001
	await _save(dir, "99_after_load_free.png")
	print("[proof] camera proof %s: 6 views saved, Key Commands saved, save/load same view=%s" % ["PASS" if ok else "FAILED", str(ok)])
	get_tree().quit(0 if ok else 1)


func _freeze() -> void:
	if session != null:
		session.set_process(false)
		session.input_enabled = false


func _frames(n: int) -> void:
	for i in range(n):
		await get_tree().process_frame


func _save(dir: String, fname: String) -> void:
	if DisplayServer.get_name() == "headless":
		return
	# Screenshots are taken with motion blur off (it depends on frame-to-frame
	# motion, so a still capture must not show a trail).
	if _fx != null:
		_fx.capture_clean = true
		_fx._update_blur(0.016)
	for i in range(3):
		await get_tree().process_frame
	await RenderingServer.frame_post_draw
	var img: Image = get_viewport().get_texture().get_image()
	if img.get_width() != 1280 or img.get_height() != 720:
		img.resize(1280, 720, Image.INTERPOLATE_LANCZOS)
	img.save_png(dir.path_join(fname))
	if _fx != null:
		_fx.capture_clean = false
	print("[proof] saved ", fname, " ", img.get_width(), "x", img.get_height())


func _cam(eye: Vector3, look: Vector3, fov: float = 60.0, up: Vector3 = Vector3.UP) -> Camera3D:
	if _proof_cam == null:
		_proof_cam = Camera3D.new()
		_proof_cam.near = 0.1
		_proof_cam.far = 9000.0
		add_child(_proof_cam)
	_proof_cam.fov = fov
	_proof_cam.position = eye
	_proof_cam.look_at(look, up)
	_proof_cam.make_current()
	print("[proof] cam eye=", eye, " look=", look)
	return _proof_cam


# --- proof helpers: cab sound, input events ------------------------------------
func _sound_report(tag: String) -> void:
	if session == null or session.sound == null:
		return
	var lv: Dictionary = session.sound.last_levels
	var db: Dictionary = session.sound.applied_db()
	var sp: Dictionary = session.sound.spatial_report()
	print("[proof] sound %s: kmh=%.1f throttle=%d brake=%d master=%.2f cam=%s | idle %.3f (%.1f dB) load %.3f (%.1f dB) wind %.3f (%.1f dB) squeal %.3f (%.1f dB) hum %.3f (%.1f dB) rolling %.3f (%.1f dB) clack %.1f dB | engine pitch %.2f wind pitch %.2f squeal pitch %.2f | clacks=%d horn_playing=%s | 3D engine_dist=%.1f m gain=%.3f wheel_dist=%.1f m gain=%.3f horn_dist=%.1f m gain=%.3f bogies=%d clack_players=%d" % [
		tag, session.sim.speed_kmh(), session.sim.get_throttle(), session.sim.get_brake(), float(lv.get("master", 0.0)), session.camera_mode,
		float(lv.get("idle", 0.0)), float(db.get("idle", -80.0)), float(lv.get("load", 0.0)), float(db.get("load", -80.0)),
		float(lv.get("wind", 0.0)), float(db.get("wind", -80.0)), float(lv.get("squeal", 0.0)), float(db.get("squeal", -80.0)),
		float(lv.get("hum", 0.0)), float(db.get("hum", -80.0)), float(lv.get("rolling", 0.0)), float(db.get("rolling", -80.0)),
		float(db.get("clack", -80.0)), float(lv.get("engine_speed", 1.0)), float(lv.get("wind_speed", 1.0)),
		float(lv.get("squeal_speed", 1.0)), int(session.sound.clack_count),
		str(session.sound._horn != null and session.sound._horn.playing),
		float(sp.get("engine_dist", 0.0)), float(sp.get("engine_gain", 0.0)), float(sp.get("wheel_dist", 0.0)),
		float(sp.get("wheel_gain", 0.0)), float(sp.get("horn_dist", 0.0)), float(sp.get("horn_gain", 0.0)),
		int(sp.get("bogies", 0)), int(sp.get("clack_players", 0))])


# Measure the mixed output on the Master bus (Dummy audio driver still mixes).
func _sound_rms(cap: AudioEffectCapture, tag: String) -> void:
	cap.clear_buffer()
	await get_tree().create_timer(0.45).timeout
	var n: int = cap.get_frames_available()
	var arr: PackedVector2Array = cap.get_buffer(mini(n, 60000))
	if arr.size() == 0:
		print("[proof] sound capture %s: no audio frames from the Dummy output (players only)" % tag)
		return
	var sum := 0.0
	var peak := 0.0
	for v in arr:
		sum += v.x * v.x + v.y * v.y
		peak = maxf(peak, maxf(absf(v.x), absf(v.y)))
	var rms: float = sqrt(sum / float(arr.size() * 2))
	print("[proof] sound capture %s: frames=%d rms=%.4f peak=%.3f" % [tag, arr.size(), rms, peak])


# Hold the right mouse button and move the mouse in steps, as a player does.
func _mouse_drag(delta: Vector2, steps_in: int = 6) -> void:
	var steps := steps_in
	for i in range(steps):
		var ev := InputEventMouseMotion.new()
		ev.button_mask = MOUSE_BUTTON_MASK_RIGHT
		ev.relative = delta / float(steps)
		ev.position = Vector2(640.0, 360.0) + delta * (float(i + 1) / float(steps))
		Input.parse_input_event(ev)
		await _frames(1)


func _press_key(keycode: int) -> void:
	var ev := InputEventKey.new()
	ev.keycode = keycode
	ev.physical_keycode = keycode
	ev.pressed = true
	Input.parse_input_event(ev)
	await _frames(2)
	var up := InputEventKey.new()
	up.keycode = keycode
	up.physical_keycode = keycode
	up.pressed = false
	Input.parse_input_event(up)
	await _frames(1)


func _wheel(scroll: int) -> void:
	var ev := InputEventMouseButton.new()
	ev.button_index = MOUSE_BUTTON_WHEEL_UP if scroll > 0 else MOUSE_BUTTON_WHEEL_DOWN
	ev.pressed = true
	ev.position = Vector2(640.0, 360.0)
	Input.parse_input_event(ev)
	var up := InputEventMouseButton.new()
	up.button_index = ev.button_index
	up.pressed = false
	up.position = Vector2(640.0, 360.0)
	Input.parse_input_event(up)
	await _frames(1)


# Press and release in the same frame, then wait one frame (proof only).
func _tap_key(keycode: int) -> void:
	var ev := InputEventKey.new()
	ev.keycode = keycode
	ev.physical_keycode = keycode
	ev.pressed = true
	Input.parse_input_event(ev)
	var up := InputEventKey.new()
	up.keycode = keycode
	up.physical_keycode = keycode
	up.pressed = false
	Input.parse_input_event(up)
	await _frames(1)


func _path_s_near(x: float, z: float) -> float:
	var best := 1e20
	var bs := 0.0
	for i in range(path.s_arr.size()):
		var dx: float = path.x_arr[i] - x
		var dz: float = path.z_arr[i] - z
		var d2: float = dx * dx + dz * dz
		if d2 < best:
			best = d2
			bs = path.s_arr[i]
	return bs


# Open World Mode map proof (OW_MAP_SHOTS=<dir>): the map screen opened with
# a real mouse click, a station searched with the real
# search field, the Stirling - Dunblane shortcut with its route preview,
# Set end with the searched station, START DRIVING and a cab frame after a
# short drive. Prints the map route length against the built line length.
func _click_at(pos: Vector2) -> void:
	var mv := InputEventMouseMotion.new()
	mv.position = pos
	mv.global_position = pos
	Input.parse_input_event(mv)
	await _frames(1)
	var dn := InputEventMouseButton.new()
	dn.position = pos
	dn.global_position = pos
	dn.button_index = MOUSE_BUTTON_LEFT
	dn.pressed = true
	Input.parse_input_event(dn)
	await _frames(1)
	var up := InputEventMouseButton.new()
	up.position = pos
	up.global_position = pos
	up.button_index = MOUSE_BUTTON_LEFT
	up.pressed = false
	Input.parse_input_event(up)
	await _frames(1)


func _type_keys(text: String) -> void:
	for i in range(text.length()):
		var u: int = text.unicode_at(i)
		var ev := InputEventKey.new()
		ev.keycode = 0
		ev.physical_keycode = 0
		ev.unicode = u
		ev.pressed = true
		Input.parse_input_event(ev)
		await _frames(1)
		var up := InputEventKey.new()
		up.keycode = 0
		up.physical_keycode = 0
		up.unicode = u
		up.pressed = false
		Input.parse_input_event(up)


func _press_enter() -> void:
	var ev := InputEventKey.new()
	ev.keycode = KEY_ENTER
	ev.physical_keycode = KEY_ENTER
	ev.unicode = 13
	ev.pressed = true
	Input.parse_input_event(ev)
	await _frames(1)
	var up := InputEventKey.new()
	up.keycode = KEY_ENTER
	up.physical_keycode = KEY_ENTER
	up.pressed = false
	Input.parse_input_event(up)


func _map_btn_center(m, action: String, arg = null) -> Vector2:
	for b in m._btns:
		if str(b["action"]) == action and (arg == null or str(b.get("arg")) == str(arg)):
			var r: Rect2 = b["rect"]
			return r.position + r.size * 0.5
	return Vector2(-1.0, -1.0)


func _wait_map_idle(m, max_s: float) -> bool:
	var t0 := Time.get_ticks_msec()
	var quiet := 0
	while Time.get_ticks_msec() - t0 < int(max_s * 1000.0):
		await get_tree().process_frame
		if m._map_tex != null and not m._paint_busy and not m._paint_wanted:
			quiet += 1
			if quiet >= 4:
				return true
		else:
			quiet = 0
	return false


func _wait_map_preview(m, max_s: float) -> String:
	var t0 := Time.get_ticks_msec()
	while Time.get_ticks_msec() - t0 < int(max_s * 1000.0):
		await get_tree().process_frame
		if m._preview_state == "ready" or m._preview_state == "failed":
			return str(m._preview_state)
	return str(m._preview_state)


func _run_map_proof(dir: String) -> void:
	DirAccess.make_dir_recursive_absolute(dir)
	_ensure_env()
	# The game starts on the map; there is no launcher menu.
	_open_menu()
	await _frames(6)
	await _save(dir, "49_start_menu.png")
	var m = map_screen
	if m == null or not m.visible:
		print("[proof] FAILED: the game did not start on the map screen")
		get_tree().quit(1)
		return
	print("[proof] map screen active at start: active_screen=map launcher_visible=%s" % str(menu != null and menu.visible))
	# Wait for the live rail tile fetch and the first map paint.
	var t0 := Time.get_ticks_msec()
	while Time.get_ticks_msec() - t0 < 180000:
		await get_tree().process_frame
		if m._rail_error != "":
			break
		if m._loaded_tiles.size() > 0 and m._map_tex != null and not m._paint_busy and not m._paint_wanted and not m._rail_loading:
			break
	await _wait_map_idle(m, 15.0)
	await _save(dir, "50_map_open.png")
	var rc: Dictionary = m._ow.rail_counts()
	print("[proof] map open: tiles=%d rail_ways=%d rail_stations=%d map_tex=%s rail_error='%s' zoom=%.2f" % [m._loaded_tiles.size(), int(rc.get("ways", 0)), int(rc.get("stations", 0)), str(m._map_tex != null), str(m._rail_error), float(m._zoom)])
	if m._rail_error != "" or int(rc.get("ways", 0)) == 0:
		print("[proof] FAILED: the Open World map has no real rail data (error='%s')" % str(m._rail_error))
		get_tree().quit(1)
		return
	# 2. Search a station with real clicks and typed keys.
	var field_c: Vector2 = m._search_edit.position + m._search_edit.size * 0.5
	await _click_at(field_c)
	await _frames(2)
	await _type_keys("Bridge of Allan")
	await _frames(2)
	print("[proof] search typed: '%s' field='%s'" % [str(m._search_query), str(m._search_edit.text)])
	await _press_enter()
	t0 = Time.get_ticks_msec()
	while m._search_loading or (m._search_results.is_empty() and m._search_error == ""):
		if Time.get_ticks_msec() - t0 > 45000:
			break
		await get_tree().process_frame
	await _frames(2)
	print("[proof] search '%s': loading=%s results=%d error='%s' names=%s" % [str(m._search_query), str(m._search_loading), m._search_results.size(), str(m._search_error), str(m._search_results.map(func(r): return "%s [%s] (%.5f,%.5f)" % [str(r.get("name", "")), str(r.get("kind", "")), float(r.get("lat", 0.0)), float(r.get("lon", 0.0))]))])
	await _wait_map_idle(m, 10.0)
	await _save(dir, "51_map_search.png")
	if m._search_results.is_empty():
		print("[proof] FAILED: station search returned no results")
		get_tree().quit(1)
		return
	# 3. Pick the HST 43159 in the map's train list.
	var hst_idx := -1
	for i in range(m._trains.size()):
		if str(m._trains[i].get("name", "")).findn("InterCity 125") >= 0:
			hst_idx = i
	if hst_idx >= 0:
		await _click_at(_map_btn_center(m, "train", hst_idx))
		await _frames(2)
	print("[proof] map train: idx=%d selected=%d '%s' trains=%s" % [hst_idx, int(m._selected_train), str(m._trains[int(m._selected_train)].get("name", "")) if m._selected_train < m._trains.size() else "?", str(m._trains.map(func(t): return str(t.get("name", ""))))])
	# 4. Stirling - Dunblane shortcut: route and preview.
	await _click_at(_map_btn_center(m, "shortcut", 0))
	var pstate1: String = await _wait_map_preview(m, 60000.0)
	await _wait_map_idle(m, 15.0)
	await _save(dir, "52_map_shortcut.png")
	var p1: Dictionary = m._plan
	var map_shortcut_len: float = float(p1.get("length_m", 0.0))
	print("[proof] map shortcut: state=%s start='%s' end='%s' len=%.0f m ways=%d tracks=%d stations=%s can_drive=%s maxspeed=%.0f electrified=%s points=%d error='%s'" % [pstate1, str(m._start.get("name", "")), str(m._end.get("name", "")), map_shortcut_len, int(p1.get("way_count", 0)), int(p1.get("tracks_max", 0)), str(p1.get("stations", [])), str(p1.get("can_drive", false)), float(p1.get("maxspeed_kmh", 0.0)), str(p1.get("electrified", false)), int(p1.get("points", PackedFloat64Array()).size() / 2), str(m._preview_error)])
	# 5. Set end, then pick the searched station from the search results.
	await _click_at(_map_btn_center(m, "set_end"))
	await _frames(2)
	var sr_pos := _map_btn_center(m, "search_result", 0)
	print("[proof] set end: pick='%s' search_result click at %s (results=%d)" % [str(m._pick), str(sr_pos), m._search_results.size()])
	await _click_at(sr_pos)
	var pstate2: String = await _wait_map_preview(m, 60000.0)
	await _wait_map_idle(m, 15.0)
	await _save(dir, "53_map_set_end.png")
	var p2: Dictionary = m._plan
	var map_route_len: float = float(p2.get("length_m", 0.0))
	print("[proof] map set end: state=%s start='%s' end='%s' len=%.0f m ways=%d stations=%s can_drive=%s snap_end=%.0f m error='%s'" % [pstate2, str(m._start.get("name", "")), str(m._end.get("name", "")), map_route_len, int(p2.get("way_count", 0)), str(p2.get("stations", [])), str(p2.get("can_drive", false)), float(p2.get("end_snap_m", 0.0)), str(m._preview_error)])
	# 6. START DRIVING: the 3D world starts from the map route.
	var sd_pos := _map_btn_center(m, "start_driving")
	print("[proof] map START DRIVING click at %s can_start=%s status='%s'" % [str(sd_pos), str(m._can_start()), str(m._status)])
	await _click_at(sd_pos)
	# The loading screen must appear at once, then the world builds off-thread.
	var t_load := Time.get_ticks_msec()
	while (_loading_layer == null or not _loading_layer.visible) and Time.get_ticks_msec() - t_load < 10000:
		await get_tree().process_frame
	if _loading_layer == null or not _loading_layer.visible:
		print("[proof] FAILED: loading screen did not appear after START DRIVING")
		get_tree().quit(1)
		return
	await _frames(2)
	print("[proof] loading screen: visible=%s status='%s' progress=%.2f" % [str(_loading_layer.visible), _loading_layer.status_text(), float(_loading_layer._progress)])
	await _save(dir, "53b_loading_screen.png")
	_loading_captured = true
	var t_wait := Time.get_ticks_msec()
	while _load_state == "loading" and Time.get_ticks_msec() - t_wait < 900000:
		await get_tree().process_frame
	await _frames(2)
	if session == null or world == null or path == null:
		print("[proof] FAILED: START DRIVING did not open a 3D driving session (state='%s' note='%s' status='%s')" % [str(_load_state), str(_load_note), str(m._status)])
		get_tree().quit(1)
		return
	print("[proof] loading done: state='%s' loading_screen_visible=%s load_state=%s session=%s" % [str(_load_state), str(_loading_layer != null and _loading_layer.visible), str(_load_state), str(session != null)])
	var wst: Dictionary = world.stats()
	var world_route_m: float = float(wst.get("routes_last_s", 0.0)) - float(wst.get("routes_first_s", 0.0))
	print("[proof] map START DRIVING: train=%s number=%s point='%s' area='%s' map_shortcut_route=%.0f m map_route=%.0f m built_path=%.0f m world_route=%.0f m map_minus_built=%.0f m camera=%s" % [str(session.info["name"]), str(session.info["number"]), str(_active_point.get("name", "")), str(_active_point.get("area", "")), map_shortcut_len, map_route_len, path.length, world_route_m, map_route_len - path.length, session.camera_mode])
	await _save(dir, "54_start_driving_world.png")
	_freeze()
	session.set_camera_mode("cab")
	session.reset_look()
	session.sim.set_reverser(0)
	session.sim.set_brake(0)
	session.sim.set_throttle(5)
	session.refresh_view()
	var s_start: float = session.sim.get_s_front()
	var t_drive := 0.0
	while t_drive < 25.0 and session.sim.get_s_front() < path.length - 40.0:
		session.simulate(1.0)
		t_drive += 1.0
	session.refresh_view()
	print("[proof] map START DRIVING drive: throttle 5 for %.0f s: speed %.1f km/h, s %.1f -> %.1f m, driven %.1f m of built path %.0f m; map route %.0f m" % [t_drive, session.sim.speed_kmh(), s_start, session.sim.get_s_front(), session.sim.get_s_front() - s_start, path.length, map_route_len])
	await _save(dir, "55_map_cab_after_drive.png")
	print("[proof] done")
	get_tree().quit(0)


func _key_event(keycode: int, unicode: int = 0) -> void:
	var ev := InputEventKey.new()
	ev.keycode = keycode
	ev.physical_keycode = keycode
	ev.unicode = unicode
	ev.pressed = true
	Input.parse_input_event(ev)
	await _frames(1)
	var up := InputEventKey.new()
	up.keycode = keycode
	up.physical_keycode = keycode
	up.unicode = unicode
	up.pressed = false
	Input.parse_input_event(up)
	await _frames(1)


# Live station search in the map screen: click the search field, clear it with
# Backspace, type the name, Enter, wait for Nominatim, click the best result.
func _long_search_pick(m, query: String) -> Dictionary:
	var field_c: Vector2 = m._search_edit.position + m._search_edit.size * 0.5
	await _click_at(field_c)
	await _frames(2)
	var cur := str(m._search_edit.text)
	for i in range(cur.length() + 4):
		await _key_event(KEY_BACKSPACE)
	await _frames(1)
	await _type_keys(query)
	await _frames(3)
	print("[long] search typed: '%s' field='%s'" % [str(m._search_query), str(m._search_edit.text)])
	await _press_enter()
	var t0 := Time.get_ticks_msec()
	while m._search_loading or (m._search_results.is_empty() and m._search_error == ""):
		if Time.get_ticks_msec() - t0 > 60000:
			break
		await get_tree().process_frame
	await _frames(3)
	print("[long] search '%s': results=%d error='%s' names=%s" % [query, m._search_results.size(), str(m._search_error), str(m._search_results.map(func(r): return "%s [%s] (%.5f,%.5f)" % [str(r.get("name", "")), str(r.get("kind", "")), float(r.get("lat", 0.0)), float(r.get("lon", 0.0))]))])
	if m._search_results.is_empty():
		return {}
	var pick_i := 0
	var ql := query.to_lower()
	for i in range(m._search_results.size()):
		var nm := str(m._search_results[i].get("name", "")).to_lower()
		if nm == ql or nm.find(ql) >= 0:
			pick_i = i
			break
	var chosen: Dictionary = m._search_results[pick_i]
	var pos := _map_btn_center(m, "search_result", pick_i)
	await _click_at(pos)
	await _frames(3)
	return chosen


# Long route proof: empty cache, start and end picked in the map by live
# search, the game fetches map and terrain itself, START DRIVING, then a
# simulated drive that crosses out of the first built part into tiles built
# while driving, all the way to the planned destination.
func _run_long_route_proof(dir: String) -> void:
	DirAccess.make_dir_recursive_absolute(dir)
	_ensure_env()
	# The game starts on the map; there is no launcher menu.
	_open_menu()
	await _frames(6)
	var route_env := OS.get_environment("OW_PROOF_ROUTE").strip_edges()
	var start_q := "Inverness"
	var end_q := "Nairn"
	if route_env != "":
		var rp := route_env.split("|")
		start_q = rp[0].strip_edges()
		if rp.size() >= 2:
			end_q = rp[1].strip_edges()
	var speedup := 3.0
	var se := OS.get_environment("OW_PROOF_SPEEDUP").strip_edges()
	if se != "":
		speedup = maxf(0.5, float(se))
	print("[long] route start='%s' end='%s' cache='%s' speedup=%.1f" % [start_q, end_q, OS.get_environment("OW_CACHE"), speedup])
	var t_click := Time.get_ticks_msec()
	# 1. The game starts on the Open World map; there is no launcher menu.
	var m = map_screen
	if m == null or not m.visible:
		print("[long] FAILED: the game did not start on the map screen")
		get_tree().quit(1)
		return
	# Wait for the live rail tiles and the first map paint.
	var tw := Time.get_ticks_msec()
	while Time.get_ticks_msec() - tw < 180000:
		await get_tree().process_frame
		if m._rail_error != "":
			break
		if m._loaded_tiles.size() > 0 and m._map_tex != null and not m._paint_busy and not m._paint_wanted and not m._rail_loading:
			break
	await _wait_map_idle(m, 15.0)
	await _save(dir, "60_map_open.png")
	var rc: Dictionary = m._ow.rail_counts()
	print("[long] map open: tiles=%d rail_ways=%d rail_stations=%d rail_error='%s' t=%.1f s" % [m._loaded_tiles.size(), int(rc.get("ways", 0)), int(rc.get("stations", 0)), str(m._rail_error), (Time.get_ticks_msec() - t_click) / 1000.0])
	if m._rail_error != "" or int(rc.get("ways", 0)) == 0:
		print("[long] FAILED: the Open World map has no real rail data (error='%s')" % str(m._rail_error))
		get_tree().quit(1)
		return
	# Pick the HST 43159 in the map's train list.
	var hst_idx := -1
	for i in range(m._trains.size()):
		if str(m._trains[i].get("name", "")).findn("InterCity 125") >= 0:
			hst_idx = i
	if hst_idx >= 0:
		await _click_at(_map_btn_center(m, "train", hst_idx))
		await _frames(2)
	print("[long] train: idx=%d selected=%d '%s'" % [hst_idx, int(m._selected_train), str(m._trains[int(m._selected_train)].get("name", "")) if m._selected_train < m._trains.size() else "?"])
	# 2. Start station by live search.
	var sres: Dictionary = await _long_search_pick(m, start_q)
	if sres.is_empty():
		print("[long] FAILED: search for start '%s' returned no results" % start_q)
		get_tree().quit(1)
		return
	await _wait_map_idle(m, 10.0)
	print("[long] start picked: '%s' -> start='%s'" % [str(sres.get("name", "")), str(m._start.get("name", ""))])
	# 3. End station: Set end, then live search.
	await _click_at(_map_btn_center(m, "set_end"))
	await _frames(2)
	var eres: Dictionary = await _long_search_pick(m, end_q)
	if eres.is_empty():
		print("[long] FAILED: search for end '%s' returned no results" % end_q)
		get_tree().quit(1)
		return
	var pstate: String = await _wait_map_preview(m, 180000.0)
	await _wait_map_idle(m, 15.0)
	await _save(dir, "61_route_preview.png")
	var plan: Dictionary = m._plan
	var map_len: float = float(plan.get("length_m", 0.0))
	print("[long] map route: state=%s start='%s' end='%s' len=%.0f m ways=%d stations=%s can_drive=%s points=%d error='%s'" % [pstate, str(m._start.get("name", "")), str(m._end.get("name", "")), map_len, int(plan.get("way_count", 0)), str(plan.get("stations", [])), str(plan.get("can_drive", false)), int(plan.get("points", PackedFloat64Array()).size() / 2), str(m._preview_error)])
	if pstate != "ready" or map_len < 100.0:
		print("[long] FAILED: route preview not ready (state=%s len=%.0f error='%s')" % [pstate, map_len, str(m._preview_error)])
		get_tree().quit(1)
		return
	# 4. START DRIVING: the game fetches map + terrain, then builds the world.
	var sd_pos := _map_btn_center(m, "start_driving")
	var t_sd := Time.get_ticks_msec()
	await _click_at(sd_pos)
	var last_status := ""
	var spin := 0
	while session == null or world == null or path == null:
		await get_tree().process_frame
		spin += 1
		var s_now := str(m._status)
		if s_now != last_status:
			last_status = s_now
			print("[long] loading status after %.1f s: '%s'" % [(Time.get_ticks_msec() - t_sd) / 1000.0, s_now])
		if not m._start_busy and not m._corridor_busy and session == null and s_now != "" and spin > 30:
			print("[long] FAILED: START DRIVING failed: %s" % s_now)
			get_tree().quit(1)
			return
		if Time.get_ticks_msec() - t_sd > 1500000:
			print("[long] FAILED: START DRIVING timed out (status='%s')" % s_now)
			get_tree().quit(1)
			return
	var t_driving_ms := Time.get_ticks_msec() - t_sd
	var st0: Dictionary = world.stream_stats()
	print("[long] START DRIVING: t_to_driving_s=%.1f map_route_m=%.0f path_len_m=%.0f route_first_s=%.0f route_last_s=%.0f tiles=%d tile_len=%.0f first_built_end_s=%.0f first_built_ahead_m=%.0f window_behind=%.0f window_ahead=%.0f workers=%d" % [
		t_driving_ms / 1000.0, map_len, path.length, float(world.route_first_s()), float(world.route_last_s()),
		int(world.tile_count()), float(world.tile_len()), float(st0.get("first_built_end_s", 0.0)), float(st0.get("first_built_ahead_m", 0.0)),
		float(st0.get("behind", 0.0)), float(st0.get("ahead", 0.0)), int(st0.get("worker_threads", 0))])
	print("[long] after START: loaded=%s queued=%s loaded_mb=%.1f rss_mb=%.0f initial_load_ms=%.1f" % [str(st0.get("tiles_loaded", [])), str(st0.get("tiles_queued", [])), float(st0.get("loaded_mb", 0.0)), float(st0.get("rss_mb", 0.0)), float(st0.get("initial_load_ms", 0.0))])
	# 5. Drive: cab view, HST at full throttle, simulated 30 Hz steps paced at speedup x real time.
	_freeze()
	session.set_camera_mode("cab")
	session.reset_look()
	session.sim.set_reverser(0)
	session.sim.set_brake(0)
	session.sim.set_throttle(7)
	session.refresh_view()
	await _save(dir, "62_cab_start.png")
	var first_s := float(world.route_first_s())
	var dest_s: float = first_s + float(path.length)
	var first_end_s := float(st0.get("first_built_end_s", 0.0))
	var drive_start_s: float = session.sim.get_s_front() + first_s
	var DT := 1.0 / 30.0
	var frames := 0
	var sim_time := 0.0
	var rss_max := 0.0
	var loaded_ahead_max := 0.0
	var built_ahead_events := 0
	var seen_built := {}
	for e in st0.get("tile_info", []):
		var sname0 := str(e.get("state", ""))
		if sname0 == "loaded" or sname0 == "ready" or sname0 == "integrating" or sname0 == "building":
			seen_built[int(e.get("index", -1))] = true
	var beyond_done := false
	var near_end_done := false
	var next_poll_s := first_s
	var next_log_s := first_s + 500.0
	var stop_reason := "frame cap"
	var wall0 := Time.get_ticks_msec()
	while frames < 40000:
		var sf: float = session.sim.get_s_front()
		var smp: Dictionary = path.sample(sf)
		session.sim.step(DT, float(smp["grade"]), path.speed_limit_for(sf, session.sim.consist_length()))
		if session.sim.get_s_front() > path.length:
			session.sim.set_s_front(path.length)
			session.sim.set_speed_mps(0.0)
		var s_world: float = session.sim.get_s_front() + first_s
		world.update_stream(s_world, false)
		_tile_stream_step()
		session._place()
		session._update_camera()
		frames += 1
		sim_time += DT
		# Pace the simulated drive so worker tiles keep ahead as in real play.
		var want_ms := sim_time * 1000.0 / speedup
		var got_ms := float(Time.get_ticks_msec() - wall0)
		if want_ms > got_ms:
			OS.delay_msec(int(minf(want_ms - got_ms, 25.0)))
		# Streaming poll: log tiles built ahead while the train moves.
		if s_world >= next_poll_s:
			next_poll_s = s_world + 40.0
			var ls: Dictionary = world.stream_stats()
			if float(ls.get("rss_mb", 0.0)) > rss_max:
				rss_max = float(ls.get("rss_mb", 0.0))
			var cur_k: int = int(world.tile_of_s(s_world))
			var loaded_ahead := 0.0
			for e in ls.get("tile_info", []):
				var k := int(e.get("index", -1))
				var sname := str(e.get("state", ""))
				if sname == "loaded" or sname == "ready" or sname == "building" or sname == "integrating":
					if not seen_built.has(k):
						seen_built[k] = true
						if k > cur_k and float(e.get("s1", 0.0)) > s_world + 20.0:
							built_ahead_events += 1
							print("[long] built ahead during drive: tile %d [%.0f..%.0f] is %s while train at s=%.0f m (ahead %.0f m) sim=%.0f s" % [k, float(e["s0"]), float(e["s1"]), sname, s_world, float(e["s1"]) - s_world, sim_time])
				if sname == "loaded" and float(e.get("s1", 0.0)) > s_world:
					loaded_ahead = maxf(loaded_ahead, float(e["s1"]) - s_world)
			if loaded_ahead > loaded_ahead_max:
				loaded_ahead_max = loaded_ahead
			if s_world >= next_log_s:
				next_log_s = s_world + 500.0
				print("[long] drive s=%.0f/%.0f speed_kmh=%.0f tiles_loaded=%d queued=%d loaded_mb=%.1f rss_mb=%.0f built_ahead_m=%.0f max_ahead_m=%.0f builds=%d unloads=%d sim=%.0f s" % [
					s_world, dest_s, session.sim.speed_kmh(), int(ls.get("loaded_count", 0)), int(ls.get("queued_count", 0)),
					float(ls.get("loaded_mb", 0.0)), float(ls.get("rss_mb", 0.0)), loaded_ahead, float(ls.get("max_ahead_m", 0.0)),
					int(ls.get("tiles_built_total", 0)), int(ls.get("tiles_unloaded_total", 0)), sim_time])
		# Frame: beyond the end of the first built part.
		if not beyond_done and s_world > first_end_s + 25.0:
			beyond_done = true
			var bs: Dictionary = world.stream_stats()
			print("[long] frame beyond first built part: s=%.0f m (first built end %.0f m, +25 m into tiles built while driving) built_ahead_current=%.0f max_ahead_m=%.0f" % [s_world, first_end_s, float(bs.get("built_end_s", 0.0)) - s_world, float(bs.get("max_ahead_m", 0.0))])
			await _save(dir, "63_cab_beyond_first_built.png")
		# Frame: near the destination.
		if not near_end_done and s_world >= dest_s - 160.0:
			near_end_done = true
			var ns: Dictionary = world.stream_stats()
			print("[long] frame near destination: s=%.0f m of %.0f m (%.0f m to go) loaded=%s built_end_s=%.0f" % [s_world, dest_s, dest_s - s_world, str(ns.get("tiles_loaded", [])), float(ns.get("built_end_s", 0.0))])
			await _save(dir, "64_cab_near_destination.png")
		if s_world >= dest_s - 6.0 or (near_end_done and session.sim.speed_kmh() < 1.0 and s_world > dest_s - 60.0):
			stop_reason = "destination"
			break
	var fin: Dictionary = world.stream_stats()
	if float(fin.get("rss_mb", 0.0)) > rss_max:
		rss_max = float(fin.get("rss_mb", 0.0))
	var s_end: float = session.sim.get_s_front() + first_s
	print("[long] SUMMARY planned_route_m=%.0f built_path_m=%.0f max_ahead_m=%.0f built_end_s=%.0f first_built_end_s=%.0f first_built_ahead_m=%.0f loaded_ahead_max_m=%.0f distance_driven_m=%.0f s_end=%.0f dest_s=%.0f stop=%s sim_time_s=%.0f wall_s=%.0f frames=%d speed_kmh=%.1f built_ahead_events=%d" % [
		map_len, path.length, float(fin.get("max_ahead_m", 0.0)), float(fin.get("built_end_s", 0.0)), first_end_s,
		float(st0.get("first_built_ahead_m", 0.0)), loaded_ahead_max, s_end - drive_start_s, s_end, dest_s, stop_reason,
		sim_time, (Time.get_ticks_msec() - wall0) / 1000.0, frames, session.sim.speed_kmh(), built_ahead_events])
	print("[long] MEMORY peak_loaded_mb=%.1f rss_mb_max=%.0f rss_mb_end=%.0f loaded_mb_end=%.1f" % [
		float(fin.get("peak_loaded_mb", 0.0)), rss_max, float(fin.get("rss_mb", 0.0)), float(fin.get("loaded_mb", 0.0))])
	print("[long] TIMES t_to_driving_s=%.1f" % (t_driving_ms / 1000.0))
	print("[long] TILES built_total=%d unloaded_total=%d loaded_end=%s" % [int(fin.get("tiles_built_total", 0)), int(fin.get("tiles_unloaded_total", 0)), str(fin.get("tiles_loaded", []))])
	print("[long] done")
	get_tree().quit(0)


func _run_proof(dir: String) -> void:
	DirAccess.make_dir_recursive_absolute(dir)
	_ensure_env()
	_open_menu()
	await _frames(2)
	menu.select_train(1)
	menu.select_point(0)
	await _frames(2)
	await _save(dir, "01_start_menu.png")
	print("[proof] menu: train=%d point=%s; menu points=%s" % [menu.get_selected_train(), str(menu.get_selected_point().get("name", "")), str(TrackSource.all_points().map(func(p): return p["id"]))])

	# ---- Settings (Options dialog from the map screen): change, save and frame ----
	menu.open_options()
	await _frames(2)
	menu._opt_step(4, 1)  # Sound volume 80 % -> 85 %
	menu._opt_step(1, 1)  # FSR on (proof of toggle; default is off)
	await _frames(2)
	await _save(dir, "01b_options_dialog.png")
	var stxt: String = FileAccess.get_file_as_string(store.settings_path())
	print("[proof] options: path=%s master_volume=%.2f fsr=%s; settings.ron has fsr: true -> %s" % [store.settings_path(), float(store.settings["master_volume"]), str(store.settings["fsr"]), str(stxt.contains("fsr: true"))])
	menu._opt_step(1, 1)  # FSR off before the Low check (default)
	menu._opt_step(0, 1)  # Medium -> High
	var hi_ok: bool = (_env_nodes["env"].environment as Environment).ssr_enabled and (_env_nodes["env"].environment as Environment).ssr_max_steps == 96
	menu._opt_step(0, 1)  # High -> Low
	var low_env: Environment = _env_nodes["env"].environment
	print("[proof] quality High ok=%s; Low: glow=%s ssr=%s ssao=%s shadow_max=%.0f scale=%.2f" % [str(hi_ok), str(low_env.glow_enabled), str(low_env.ssr_enabled), str(low_env.ssao_enabled), (_env_nodes["sun"] as DirectionalLight3D).directional_shadow_max_distance, get_viewport().scaling_3d_scale])
	menu._opt_step(0, 1)  # Low -> Medium
	menu._opt_step(4, -1)  # Sound back to 80 %
	menu.close_options()
	var stxt2: String = FileAccess.get_file_as_string(store.settings_path())
	print("[proof] options restored: quality=%s master_volume=%.2f fsr=%s; settings.ron has fsr: false -> %s" % [str(store.settings["quality"]), float(store.settings["master_volume"]), str(store.settings["fsr"]), str(stxt2.contains("fsr: false"))])
	await _frames(1)

	# Flow check through the menu signal: the default real pin (Stirling - Dunblane).
	menu.start_requested.emit(1, "stirling_dunblane")
	await _wait_drive_ready()
	if session == null or world == null or path == null:
		print("[proof] FAILED: START on the real pin did not open a real driving session")
		get_tree().quit(1)
		return
	print("[proof] menu START (real pin): train=%s number=%s real_world=%s path=%.0f m" % [str(session.info["name"]), str(session.info["number"]), str(world != null), path.length])

	# Real line proof run: the full Stirling corridor on the HST 43159.
	menu.start_requested.emit(1, "scenario_stirling")
	await _wait_drive_ready()
	if session == null or world == null or path == null:
		print("[proof] FAILED: no real driving session for scenario_stirling")
		get_tree().quit(1)
		return
	_freeze()
	var inf: Dictionary = world.lineside_info()
	var st: Dictionary = {}
	for s in inf.get("stations", []):
		st = s
		break
	var bd: Dictionary = {}
	for b in inf.get("boards", []):
		bd = b
		break
	var first_s: float = float(world.route_first_s())
	var stw := Vector3.ZERO
	var st_path_s := 300.0
	if not st.is_empty():
		stw = Vector3(float(st["x"]), float(st["y"]), float(st["z"]))
		st_path_s = _path_s_near(stw.x, stw.z)
	print("[proof] Stirling station at path s=%.1f (world s=%.1f) platforms=%d footbridges=%d boards=%d" % [st_path_s, st_path_s + first_s, int(st.get("platforms", 0)), (st.get("footbridges", []) as Array).size(), inf.get("boards", []).size()])

	# ---- HST 43159 at Stirling: chase, side, cab with HUD + minimap ----
	session.set_camera_mode("chase")
	session.sim.set_throttle(0)
	session.sim.set_brake(0)
	session.sim.set_reverser(0)
	session.sim.set_s_front(st_path_s + 55.0)
	session.sim.set_speed_mps(0.0)
	session.refresh_view()
	await _save(dir, "02_hst_43159_chase_stirling.png")
	session.set_camera_mode("side")
	session.refresh_view()
	await _save(dir, "03_hst_43159_side_stirling.png")
	# HST at the platform, seen from outside across the platform.
	session.sim.set_s_front(st_path_s + 14.0)
	session.sim.set_speed_mps(0.0)
	session.refresh_view()
	var plat_s_w: float = st_path_s + first_s
	_cam(world.rail_point(plat_s_w - 2.0, 20.0, 3.6), world.rail_point(plat_s_w + 9.0, 0.0, 2.0), 58.0)
	await _save(dir, "04_hst_at_platform.png")
	# Side lettering: INTERCITY and 43159 on the leading power car, from outside.
	var sloco_s: float = plat_s_w + 5.5
	_cam(world.rail_point(sloco_s + 1.0, 9.0, 2.9), world.rail_point(sloco_s, 0.0, 2.1), 50.0)
	await _save(dir, "38_hst_side_lettering_pos.png")
	_cam(world.rail_point(sloco_s + 1.0, -9.0, 2.9), world.rail_point(sloco_s, 0.0, 2.1), 50.0)
	await _save(dir, "38_hst_side_lettering_neg.png")

	# ---- Drive test: throttle then brake (simulated), report speed and distance ----
	var cap := AudioEffectCapture.new()
	cap.buffer_length = 2.0
	AudioServer.add_bus_effect(0, cap)
	session.set_camera_mode("cab")
	session.sim.set_s_front(st_path_s + 40.0)
	session.sim.set_speed_mps(0.0)
	session.sim.set_throttle(0)
	session.sim.set_brake(0)
	session.sim.set_reverser(0)
	session.reset_look()
	session.simulate(2.0)
	session.refresh_view()
	_sound_report("standstill")
	await _sound_rms(cap, "standstill")
	await _save(dir, "34_hst_cab_standstill.png")
	var s0: float = session.sim.get_s_front()
	session.sim.set_throttle(6)
	# Step up to about 60 km/h under power first, then on to the 40 s mark.
	var t_acc := 0.0
	while session.sim.speed_kmh() < 60.0 and t_acc < 39.0:
		session.simulate(1.0)
		t_acc += 1.0
	session.refresh_view()
	_sound_report("about 60 km/h under power")
	await _sound_rms(cap, "about 60 km/h under power")
	if 40.0 - t_acc > 0.0:
		session.simulate(40.0 - t_acc)
	var s1: float = session.sim.get_s_front()
	var v1: float = session.sim.speed_kmh()
	session.refresh_view()
	await _save(dir, "05_hst_43159_cab_hud_minimap.png")
	_sound_report("at speed after throttle 6 for 40 s")
	# Around 96 km/h: cab, chase and side frames.
	var t96 := 0.0
	while session.sim.speed_kmh() < 95.0 and t96 < 60.0:
		session.simulate(1.0)
		t96 += 1.0
	session.refresh_view()
	print("[proof] HST 96 km/h: speed %.1f km/h, s=%.1f m (extra %.0f s at throttle 6)" % [session.sim.speed_kmh(), session.sim.get_s_front(), t96])
	await _save(dir, "35_hst_cab_96kmh.png")
	_sound_report("about 96 km/h under power")
	session.set_camera_mode("chase")
	session.refresh_view()
	await _save(dir, "36_hst_outside_96kmh.png")
	session.set_camera_mode("side")
	session.refresh_view()
	await _save(dir, "36_hst_side_96kmh.png")
	session.set_camera_mode("cab")
	session.refresh_view()
	var horn_ok: bool = session.sound.play_horn()
	var hsp: Dictionary = session.sound.spatial_report()
	print("[proof] horn: played=%s horns=%d length=%.2f s volume=%.2f dB master=%.2f | 3D horn_dist=%.1f m gain=%.3f" % [str(horn_ok), int(session.sound.horn_count), float(session.sound._horn.stream.get_length()), float(session.sound._horn.volume_db), float(session.store.settings.get("master_volume", 0.8)), float(hsp.get("horn_dist", 0.0)), float(hsp.get("horn_gain", 0.0))])
	await _sound_rms(cap, "horn")
	session.sim.set_throttle(0)
	session.sim.set_brake(3)
	var vb0: float = session.sim.speed_kmh()
	session.simulate(18.0)
	var s2: float = session.sim.get_s_front()
	var v2: float = session.sim.speed_kmh()
	print("[proof] drive HST: throttle 6 for 40 s: speed %.1f km/h, distance %.1f m (s %.1f -> %.1f); brake 3 for 18 s: speed %.1f -> %.1f km/h, distance %.1f m; clock %.0f s; next_limit=%s" % [
		v1, s1 - s0, s0, s1, vb0, v2, s2 - s1, float(session.clock_s), str(session._next_limit_ahead(s2, path.speed_limit_for(s2, session.sim.consist_length())))])
	session.sim.set_brake(5)
	var t_brk := 0.0
	while session.sim.speed_kmh() > 24.0 and t_brk < 80.0:
		session.simulate(1.0)
		t_brk += 1.0
	session.refresh_view()
	session.set_camera_mode("side")
	session.refresh_view()
	await _save(dir, "37_hst_outside_braking.png")
	session.set_camera_mode("cab")
	session.refresh_view()
	_sound_report("braking, brake 5")
	await _sound_rms(cap, "braking, brake 5")
	await _save(dir, "17_hst_cab_braking.png")
	session.simulate(30.0)
	print("[proof] drive HST: after brake 5 for %.0f s: speed %.1f km/h, s=%.1f m" % [t_brk + 30.0, session.sim.speed_kmh(), session.sim.get_s_front()])

	# ---- Mouse look in the cab: hold right button and drag, frame, then V ----
	session.input_enabled = true
	session.refresh_view()
	var yaw_before: float = session.look_yaw
	await _mouse_drag(Vector2(260.0, -30.0))
	session.refresh_view()
	await _frames(2)
	print("[proof] cab mouse look: before yaw %.1f deg; after right-drag: look_yaw %.1f deg, look_pitch %.1f deg (limits +-%.0f yaw, +-%.0f pitch)" % [rad_to_deg(yaw_before), rad_to_deg(session.look_yaw), rad_to_deg(session.look_pitch), rad_to_deg(session.look_yaw_limit), rad_to_deg(session.look_pitch_limit)])
	await _save(dir, "18_hst_cab_mouse_look_right.png")
	# V: back to the forward view.
	await _press_key(KEY_V)
	var look_reset: bool = session.look_forward()
	session.refresh_view()
	await _frames(2)
	print("[proof] cab look reset (V): look_yaw %.2f deg, look_pitch %.2f rad, forward view=%s" % [rad_to_deg(session.look_yaw), session.look_pitch, str(look_reset)])
	# F3: FPS counter on (saved in settings.ron), frame, then off again.
	await _press_key(KEY_F3)
	var fps_on: bool = session.hud.show_fps
	await _frames(2)
	await _save(dir, "19_hst_cab_fps_counter_on.png")
	var stxt3: String = FileAccess.get_file_as_string(store.settings_path())
	print("[proof] FPS counter F3: hud.show_fps=%s, settings.ron has show_fps: true -> %s" % [str(fps_on), str(stxt3.contains("show_fps: true"))])
	await _press_key(KEY_F3)
	print("[proof] FPS counter F3 again: hud.show_fps=%s" % str(session.hud.show_fps))
	session.input_enabled = false

	# ---- Save (save.ron) and resume from the menu signal ----
	_save_session_now()
	var sv_before: Dictionary = store.save.duplicate(true)
	print("[proof] save.ron: path=%s version=%d route='%s' train='%s' train_index=%d start_point=%s s_front=%.1f throttle=%d brake=%d camera=%s in_game_time_s=%.1f summary='%s'" % [store.save_path(), int(sv_before.get("version", 0)), str(sv_before.get("route_name", "")), str(sv_before.get("train_name", "")), int(sv_before.get("train_index", -1)), str(sv_before.get("start_point", "")), float(sv_before.get("s_front", 0.0)), int(sv_before.get("throttle", 0)), int(sv_before.get("brake", 0)), str(sv_before.get("camera_mode", "")), float(sv_before.get("in_game_time_s", 0.0)), store.summary()])
	var la_txt: String = FileAccess.get_file_as_string(store.last_area_path())
	print("[proof] last_area.txt: path=%s text='%s'" % [store.last_area_path(), la_txt.strip_edges()])
	# A new reader object (as on a fresh start) must see the same settings and save.
	var fresh = AppStore.new()
	var same_settings: bool = str(fresh.settings["quality"]) == str(store.settings["quality"]) and absf(float(fresh.settings["master_volume"]) - float(store.settings["master_volume"])) < 0.001 and str(fresh.settings["camera_mode"]) == str(store.settings["camera_mode"]) and bool(fresh.settings["show_fps"]) == bool(store.settings["show_fps"]) and int(fresh.settings["selected_train"]) == int(store.settings["selected_train"]) and str(fresh.settings["selected_start"]) == str(store.settings["selected_start"])
	var same_save: bool = not fresh.save.is_empty() and int(fresh.save.get("train_index", -1)) == int(sv_before.get("train_index", -2)) and absf(float(fresh.save.get("s_front", -1.0)) - float(sv_before.get("s_front", -2.0))) < 0.01 and str(fresh.save.get("start_point", "")) == str(sv_before.get("start_point", "x"))
	print("[proof] reload from disk: settings equal=%s (quality=%s volume=%.2f camera=%s fps=%s train=%d start=%s); save equal=%s summary='%s'" % [str(same_settings), str(fresh.settings["quality"]), float(fresh.settings["master_volume"]), str(fresh.settings["camera_mode"]), str(fresh.settings["show_fps"]), int(fresh.settings["selected_train"]), str(fresh.settings["selected_start"]), str(same_save), fresh.summary()])
	var prev_s: float = session.sim.get_s_front()
	menu.resume_requested.emit()
	await _wait_drive_ready()
	if session == null or world == null or path == null:
		print("[proof] FAILED: Resume did not rebuild the saved session")
		get_tree().quit(1)
		return
	_freeze()
	print("[proof] resume: %s on %s; s_front %.1f -> %.1f m, speed %.1f km/h, throttle %d, brake %d, camera=%s, look yaw %.1f deg, world=%s (from save.ron, start_point=%s)" % [str(session.info["name"]), str(_active_point.get("name", "")), prev_s, session.sim.get_s_front(), session.sim.speed_kmh(), session.sim.get_throttle(), session.sim.get_brake(), session.camera_mode, rad_to_deg(session.look_yaw), str(world != null), str(store.save.get("start_point", ""))])

	# ---- Painted cab dials on the other trains: one cab frame each ----
	var other_names: Array = []
	for ti in [0, 2, 3, 4]:
		var ns = load("res://trains/scripts/train_session.gd").new()
		add_child(ns)
		ns.world = world  # stream the station tiles again for this cab frame
		ns.setup(core, ti, path, store)
		ns.set_process(false)
		ns.input_enabled = false
		ns.sim.set_s_front(st_path_s + 40.0)
		ns.sim.set_speed_mps(0.0)
		ns.sim.set_throttle(0)
		ns.sim.set_brake(0)
		ns.sim.set_reverser(0)
		ns.set_camera_mode("cab")
		ns.refresh_view()
		var cfname: String = "20_cab_%s.png" % str(ns.info.get("cab", "train"))
		await _save(dir, cfname)
		# Front three-quarter view of the same train (the 66 with its hoppers).
		# One HUD only: hide both sessions' HUDs for the outside frame.
		session.rig.visible = false
		session.hud.visible = false
		session.minimap.visible = false
		ns.hud.visible = false
		ns.minimap.visible = false
		ns.set_camera_mode("chase")
		ns.refresh_view()
		var wf: float = ns.sim.get_s_front() + first_s
		var cab_id: String = str(ns.info.get("cab", "train"))
		if cab_id == "class66":
			_cam(world.rail_point(wf + 13.0, 7.5, 6.5), world.rail_point(wf - 22.0, 0.0, 1.8), 58.0)
		else:
			_cam(world.rail_point(wf + 11.0, 5.5, 4.4), world.rail_point(wf - 6.0, 0.0, 1.7), 55.0)
		await _save(dir, "39_front_%s.png" % cab_id)
		session.rig.visible = true
		session.hud.visible = true
		session.minimap.visible = true
		other_names.append("%s (%s)" % [str(ns.info.get("cab", "?")), str(ns.info.get("name", ""))])
		ns.queue_free()
		await _frames(2)
	print("[proof] other cab dial frames: %s" % str(other_names))
	# ---- HST pass-by at the platform: the train at about 96 km/h through the station
	session.set_camera_mode("chase")
	session.sim.set_reverser(0)
	session.sim.set_throttle(6)
	session.sim.set_brake(0)
	session.sim.set_s_front(st_path_s + 18.0)
	session.sim.set_speed_mps(26.7)
	session.refresh_view()
	_cam(world.rail_point(plat_s_w - 5.0, 19.0, 3.4), world.rail_point(plat_s_w + 8.0, 0.0, 2.2), 58.0)
	await _save(dir, "43_hst_pass_by_platform.png")
	print("[proof] 43 pass-by at the platform: speed %.1f km/h, s=%.1f m" % [session.sim.speed_kmh(), session.sim.get_s_front()])
	session.sim.set_speed_mps(0.0)
	session.sim.set_throttle(0)
	session.refresh_view()

	# ---- Cut frames continue from the resumed session (world rebuilt above) ----

	# ---- Cutting at Cornton (world route s ~ 2440-2520): cab, chase, outside ----
	var cut_s: float = 2440.0 - first_s
	session.set_camera_mode("cab")
	session.sim.set_throttle(0)
	session.sim.set_brake(0)
	session.sim.set_s_front(cut_s)
	session.sim.set_speed_mps(0.0)
	session.refresh_view()
	await _save(dir, "06_cutting_cab.png")
	session.set_camera_mode("chase")
	session.sim.set_s_front(cut_s + 75.0)
	session.refresh_view()
	await _save(dir, "07_cutting_chase.png")
	# Keep the train and its HUD out of the lineside close-ups.
	session.rig.visible = false
	session.hud.visible = false
	session.minimap.visible = false
	# From outside the line, across the valley, looking at the 1:2.5 cut bank.
	_cam(world.rail_point(cut_s + 155.0, -46.0, 8.0), world.rail_point(cut_s + 115.0, 55.0, 15.0), 62.0)
	await _save(dir, "08_cutting_outside.png")

	# ---- Level crossing: deck flush with the rail top, ramps, approach road ----
	var cr: Dictionary = {}
	for c in inf.get("crossings", []):
		if str(c.get("road", "")) != "":
			cr = c
			break
	if cr.is_empty() and not (inf.get("crossings", []) as Array).is_empty():
		cr = inf["crossings"][0]
	if not cr.is_empty():
		var deck := Vector3(float(cr["x"]), float(cr["y"]), float(cr["z"]))
		var rdir := Vector3(float(cr["dx"]), 0.0, float(cr["dz"])).normalized()
		var sc := _path_s_near(deck.x, deck.z)
		var sw: float = sc + first_s
		# Streaming: move the train to the crossing so the tiles load there.
		session.sim.set_s_front(sc)
		session.sim.set_speed_mps(0.0)
		session.refresh_view()
		_cam(deck - rdir * 14.0 + Vector3(0, 4.4, 0), deck + Vector3(0, 0.1, 0), 55.0)
		await _save(dir, "09_level_crossing_flush.png")
		print("[proof] 09 crossing '%s' at route s=%.1f world=(%.1f,%.2f,%.1f) tracks=%d deck=%.2fx%.2f flush=%.4f m ramp=%.2f%% joined=%s" % [
			str(cr["road"]), sw, deck.x, deck.y, deck.z, int(cr["tracks"]), float(cr["deck_len"]), float(cr["deck_w"]),
			float(cr["flush"]), float(cr["ramp_grade"]) * 100.0, str(cr["joined"])])
		_cam(world.rail_point(sw - 26.0, 0.0, 2.5), world.rail_point(sw + 2.0, 0.0, 0.4), 55.0)
		await _save(dir, "10_level_crossing_approach.png")
		_cam(deck - rdir * 30.0 + Vector3(0, 9.0, 0) + rdir.cross(Vector3.UP) * 14.0, deck + Vector3(0, 0.2, 0), 55.0)
		await _save(dir, "11_level_crossing_wide.png")
	else:
		print("[proof] no level crossing in this corridor")

	# ---- Station: all platforms, one name board, footbridge ----
	if not st.is_empty():
		# Streaming: move the train back to the station so its tiles load.
		session.sim.set_s_front(st_path_s + 14.0)
		session.sim.set_speed_mps(0.0)
		session.refresh_view()
		_cam(world.rail_point(plat_s_w - 48.0, -30.0, 12.0), world.rail_point(plat_s_w + 12.0, 0.0, 1.0), 62.0)
		await _save(dir, "12_station_platforms.png")
		print("[proof] 12 station '%s' at route s=%.1f platforms=%d" % [str(st["name"]), plat_s_w, int(st["platforms"])])
		var fbs: Array = st.get("footbridges", [])
		if not fbs.is_empty():
			var f0: Dictionary = fbs[0]
			var fpos := Vector3(float(f0["x"]), float(f0["y"]), float(f0["z"]))
			var fps: float = _path_s_near(fpos.x, fpos.z) + first_s
			_cam(world.rail_point(fps + 7.0, 17.0, 7.5), world.rail_point(fps - 1.0, 0.0, 4.6), 58.0)
			await _save(dir, "13_station_footbridge.png")
			print("[proof] 13 footbridge at route s=%.1f world=(%.1f,%.2f,%.1f)" % [fps, fpos.x, fpos.y, fpos.z])
	if not bd.is_empty():
		var bp := Vector3(float(bd["x"]), float(bd["y"]), float(bd["z"]))
		var bf := Vector3(float(bd["fx"]), float(bd["fy"]), float(bd["fz"])).normalized()
		_cam(bp + bf * 7.5 + Vector3(0, 0.9, 0), bp + Vector3(0, -0.12, 0), 48.0)
		await _save(dir, "14_station_name_board.png")
		print("[proof] 14 board '%s' at world=(%.1f,%.2f,%.1f) facing=(%.2f,%.2f,%.2f); boards in corridor=%d" % [str(bd["name"]), bp.x, bp.y, bp.z, bf.x, bf.y, bf.z, inf.get("boards", []).size()])

	# ---- Scenery: real lineside items from OSM data (Rust Open World rules) ----
	# Counts per source dataset, then views: station area, yard, signals, buildings,
	# railway bridge / viaduct and any tunnel portal in reach. Frames 25-33.
	var sinf: Dictionary = world.scenery_info()
	var cnt_keys := ["buildings_osm", "buildings_placed", "buildings_flat", "buildings_pitched",
		"buildings_lod_full", "buildings_lod_mid", "buildings_lod_far", "buildings_street_facing",
		"buildings_skipped_track", "buildings_skipped_road", "buildings_skipped_bounds",
		"buildings_skipped_platform", "buildings_skipped_water", "buildings_skipped_broken",
		"signals_osm", "signals_placed", "masts_osm", "masts_placed", "masts_synthetic", "mast_wire_spans",
		"electrified_ways", "electrified_ways_ole", "ole_masts", "ole_spans", "ole_portals", "ole_twin_cantilevers", "ole_tunnel_supports",
		"trees_osm", "trees_placed", "trees_woodland", "trees_lineside",
		"bushes_placed", "bushes_hedge", "bushes_scrub", "bushes_woodland", "bushes_lineside", "bushes_field",
		"bushes_embankment", "bushes_fence", "bushes_edge", "bushes_waste",
		"grass_placed", "grass_lineside", "grass_field",
		"barriers_osm", "wall_panels", "wall_metres", "fence_posts", "fence_metres", "guard_metres", "hedges_osm", "barriers_skipped_track",
		"water_areas_osm", "water_areas_placed", "water_lines_osm", "water_lines_placed",
		"roads_osm", "roads_placed", "roads_clipped_track",
		"bridges_placed", "bridge_piers", "bridge_abutments", "tunnels_placed", "tunnel_portals",
		"lamps_osm", "lamps_placed", "traffic_signals_osm", "traffic_signals_placed", "furniture_osm", "furniture_placed",
		"gantries_osm", "gantries_placed", "wood_areas", "scrub_areas", "farmland_areas",
		"clearances_violations", "scenery_tris"]
	var parts: PackedStringArray = []
	for k in cnt_keys:
		parts.append("%s=%d" % [k, int(sinf.get(k, 0))])
	print("[proof] scenery counts: ", ", ".join(parts))
	print("[proof] scenery tris: building=%d signal=%d tree=%d bush=%d barrier=%d water=%d road=%d structure=%d tunnel=%d; rail_bridges=%d rail_tunnels=%d tunnel_portals=%d; spans=%d" % [
		int(sinf.get("building_tris", 0)), int(sinf.get("signal_tris", 0)), int(sinf.get("tree_tris", 0)),
		int(sinf.get("bush_tris", 0)), int(sinf.get("barrier_tris", 0)), int(sinf.get("water_tris", 0)),
		int(sinf.get("scenery_road_tris", 0)), int(sinf.get("structure_tris", 0)), int(sinf.get("tunnel_tris", 0)),
		int(sinf.get("rail_bridges", 0)), int(sinf.get("rail_tunnels", 0)), int(sinf.get("tunnel_portals", 0)),
		(sinf.get("spans", []) as Array).size()])

	# 25: station area from the air: platforms, town, roads, trees, masts, signals.
	_cam(world.rail_point(plat_s_w - 70.0, 105.0, 52.0), world.rail_point(plat_s_w + 35.0, 0.0, 2.0), 60.0)
	await _save(dir, "25_scenery_station_area.png")
	# 26: the yard and station throat.
	_cam(world.rail_point(plat_s_w + 150.0, -80.0, 44.0), world.rail_point(plat_s_w + 215.0, 0.0, 1.0), 60.0)
	await _save(dir, "26_scenery_yard.png")

	# 27/28: a real signal beside the line: cab approach and outside view.
	var marks: Array = sinf.get("signal_marks", [])
	if not marks.is_empty():
		var best := 0
		var bestd := 1e20
		for i in range(marks.size()):
			var m: Dictionary = marks[i]
			var d := absf(_path_s_near(float(m["x"]), float(m["z"])) - st_path_s)
			if d < bestd:
				bestd = d
				best = i
		var sm: Dictionary = marks[best]
		var spos := Vector3(float(sm["x"]), float(sm["y"]), float(sm["z"]))
		var ss: float = _path_s_near(spos.x, spos.z)
		print("[proof] 27/28 signal at world route s=%.1f pos=(%.1f,%.2f,%.1f) of %d placed" % [ss + first_s, spos.x, spos.y, spos.z, marks.size()])
		session.rig.visible = true
		session.hud.visible = true
		session.minimap.visible = true
		session.set_camera_mode("cab")
		session.sim.set_throttle(0)
		session.sim.set_brake(0)
		session.sim.set_s_front(ss - 32.0)
		session.sim.set_speed_mps(0.0)
		session.refresh_view()
		await _save(dir, "27_scenery_signal_cab.png")
		session.rig.visible = false
		session.hud.visible = false
		session.minimap.visible = false
		_cam(world.rail_point(ss + first_s + 15.0, -7.5, 2.6), Vector3(spos.x, spos.y + 3.2, spos.z), 52.0)
		await _save(dir, "28_scenery_signal_outside.png")

	# 29: a substantial building close to the line (tallest within 200 m of the station).
	var bmarks: Array = sinf.get("building_marks", [])
	if not bmarks.is_empty():
		var bi := -1
		var bscore := 1e20
		for i in range(bmarks.size()):
			var m: Dictionary = bmarks[i]
			var sb := _path_s_near(float(m["x"]), float(m["z"]))
			if absf(sb - st_path_s) > 600.0:
				continue
			var eaves := float(m["y"])
			if eaves < 4.0 or eaves > 22.0:
				continue
			# Distance from the line, with a mild preference for the station end.
			var rp: Vector3 = world.rail_point(sb + first_s, 0.0, 0.0)
			var off := Vector2(float(m["x"]) - rp.x, float(m["z"]) - rp.z).length()
			if off < 8.0 or off > 95.0:
				continue
			var score := off + 0.06 * absf(sb - st_path_s) + 0.35 * absf(eaves - 8.0)
			if score < bscore:
				bscore = score
				bi = i
		if bi >= 0:
			var bm: Dictionary = bmarks[bi]
			var bpos := Vector3(float(bm["x"]), float(bm["y"]), float(bm["z"]))
			var bw: float = _path_s_near(bpos.x, bpos.z) + first_s
			# Camera on the other side of the line from the building, looking across the track.
			var tp: Vector3 = world.rail_point(bw, 0.0, 0.0)
			var tf: Vector3 = world.rail_point(bw + 12.0, 0.0, 0.0) - tp
			var tr := Vector3(-tf.z, 0.0, tf.x).normalized()
			var side: float = signf((bpos.x - tp.x) * tr.x + (bpos.z - tp.z) * tr.z)
			if side == 0.0:
				side = 1.0
			var fw := tf.normalized()
			var eye: Vector3 = tp - tr * side * 10.0 + Vector3(0.0, 9.0, 0.0) - fw * 24.0
			_cam(eye, Vector3(bpos.x, bpos.y - 2.0, bpos.z), 58.0)
			await _save(dir, "29_scenery_buildings.png")
			print("[proof] 29 building at world route s=%.1f pos=(%.1f,%.2f,%.1f) eaves=%.1f of %d placed" % [bw, bpos.x, bpos.y, bpos.z, bpos.y, bmarks.size()])

	# 30: railway bridge / viaduct, 31-33: tunnel portals and inside if the corridor has any.
	var spans: Array = sinf.get("spans", [])
	for spn in spans:
		if str(spn.get("kind", "")) == "bridge":
			var b0: float = float(spn["s0"])
			var b1: float = float(spn["s1"])
			var bmid: float = 0.5 * (b0 + b1)
			_cam(world.rail_point(bmid - 26.0, 46.0, 7.0), world.rail_point(bmid, 0.0, -2.5), 60.0)
			await _save(dir, "30_scenery_bridge.png")
			print("[proof] 30 railway bridge at world s=%.1f..%.1f" % [b0, b1])
			break
	for spn in spans:
		if str(spn.get("kind", "")) == "tunnel":
			var t0: float = float(spn["s0"])
			var t1: float = float(spn["s1"])
			_cam(world.rail_point(t0 - 36.0, 26.0, 6.0), world.rail_point(t0 + 6.0, 0.0, 2.6), 58.0)
			await _save(dir, "31_tunnel_portal.png")
			_cam(world.rail_point(t0 + 20.0, -1.6, 2.2), world.rail_point(t0 - 12.0, 0.8, 3.0), 62.0)
			await _save(dir, "32_tunnel_inside_out.png")
			_cam(world.rail_point(t1 + 36.0, -26.0, 6.0), world.rail_point(t1 - 6.0, 0.0, 2.6), 58.0)
			await _save(dir, "33_tunnel_portal_far.png")
			print("[proof] 31-33 tunnel at world s=%.1f..%.1f" % [t0, t1])
			break

	# ---- Stirling station and yards from above: bays, buffer stops, turnouts ----
	if not st.is_empty():
		var r0: Vector3 = world.rail_point(plat_s_w, 0.0, 0.0)
		var r1: Vector3 = world.rail_point(plat_s_w + 6.0, 0.0, 0.0)
		var upv := Vector3(r1.x - r0.x, 0.0, r1.z - r0.z).normalized()
		var latv: Vector3 = world.rail_point(plat_s_w, 1.0, 0.0) - r0
		var slat: float = (Vector3(stw.x, r0.y, stw.z) - r0).dot(latv) + 16.0
		_cam(world.rail_point(plat_s_w + 52.0, slat, 160.0), world.rail_point(plat_s_w + 52.0, slat, 0.0), 60.0, upv)
		await _save(dir, "21_stirling_station_overhead.png")
		var sw_n: float = _path_s_near(-137.0, -420.0) + first_s
		var rn: Vector3 = world.rail_point(sw_n, 0.0, 0.0)
		var nlat: float = (Vector3(-137.0, rn.y, -420.0) - rn).dot(world.rail_point(sw_n, 1.0, 0.0) - rn)
		_cam(world.rail_point(sw_n - 40.0, nlat + 22.0, 13.0), world.rail_point(sw_n + 4.0, nlat, 0.8), 55.0)
		await _save(dir, "22_stirling_north_turnouts.png")
		_cam(world.rail_point(sw_n, nlat, 70.0), world.rail_point(sw_n, nlat, 0.0), 55.0, upv)
		await _save(dir, "23_stirling_north_turnouts_top.png")
		var sw_s: float = _path_s_near(118.0, 200.0) + first_s
		var rs: Vector3 = world.rail_point(sw_s, 0.0, 0.0)
		var slat2: float = (Vector3(118.0, rs.y, 200.0) - rs).dot(world.rail_point(sw_s, 1.0, 0.0) - rs)
		_cam(world.rail_point(sw_s - 40.0, slat2 + 22.0, 13.0), world.rail_point(sw_s + 4.0, slat2, 0.8), 55.0)
		await _save(dir, "24_stirling_south_turnouts.png")
		var sts: Dictionary = world.stats()
		print("[proof] 21-24 Stirling: station overhead, north turnouts (s=%.0f) and south turnouts (s=%.0f); loose_ends=%d near_joins=%d shared=%d dead_ends=%d buffer_stops=%d osm_stops=%d of %d nodes" % [sw_n, sw_s, int(sts.get("loose_ends", 0)), int(sts.get("near_joins", 0)), int(sts.get("shared_junctions", 0)), int(sts.get("dead_ends", 0)), int(sts.get("buffer_stops", 0)), int(sts.get("osm_buffer_stops", 0)), int(sts.get("osm_buffer_stop_nodes", 0))])

	# ---- Junctions and yard: hidden debug point (OW_DEBUG_POINT=tuebingen) ----
	var dbg_pts := TrackSource.debug_points()
	print("[proof] hidden debug points active: %s" % str(dbg_pts.map(func(p): return p["id"])))
	if not dbg_pts.is_empty():
		menu.start_requested.emit(1, "scenario_tuebingen")
		await _wait_drive_ready()
		if session == null or world == null or path == null:
			print("[proof] FAILED: no real driving session for scenario_tuebingen")
			get_tree().quit(1)
			return
		_freeze()
		session.rig.visible = false
		session.hud.visible = false
		session.minimap.visible = false
		session.refresh_view()
		var st2: Dictionary = world.stats()
		_cam(world.rail_point(-243.0, 30.0, 7.5), world.rail_point(-211.0, 45.5, 0.3), 55.0)
		await _save(dir, "15_junction_turnout.png")
		_cam(world.rail_point(-250.0, 40.0, 255.0), world.rail_point(-250.0, 40.0, 0.0), 60.0, Vector3(0, 0, -1))
		await _save(dir, "16_yard_joins_overhead.png")
		print("[proof] 15/16 Tuebingen yard: loose_ends=%d near_joins=%d shared=%d dead_ends=%d frogs=%d check_rails=%d buffer_stops=%d cut=%.2f fill=%.2f" % [
			int(st2.get("loose_ends", 0)), int(st2.get("near_joins", 0)), int(st2.get("shared_junctions", 0)),
			int(st2.get("dead_ends", 0)), int(st2.get("frogs", 0)), int(st2.get("check_rails", 0)),
			int(st2.get("buffer_stops", 0)), float(st2.get("cut_max", 0.0)), float(st2.get("fill_max", 0.0))])
	else:
		print("[proof] OW_DEBUG_POINT not set: hidden Tuebingen yard frames skipped")
	print("[proof] done")
	get_tree().quit(0)


# ---------------------------------------------------------------- look proof --
# Photo-look comparison run (OW_LOOK_SHOTS=<dir>): the same cameras before and
# after the look work. menu, side at the station, station wide, pass-by, cab at
# 96 km/h, chase at 96 km/h, outside side view at 96 km/h, cutting, water.
# OW_LOOK_TAG=<name> prefixes the file names (for example before_ / after_).
# OW_LOOK_PERF_N=<frames> frames timed per shot (default 3).
# OW_LOOK_PERF_ALL=1 also times Low and High at every shot.
# OW_LOOK_HOUR=<0..24> sets the clock before the extra frames A_<tag>_hour_*.png.
func _look_shot(dir: String, fname: String, tag: String, n: int, perf_all: bool) -> void:
	var q0: String = str(store.settings.get("quality", "Medium"))
	var quals: Array = ["Low", "Medium", "High"] if perf_all else [q0]
	for q in quals:
		_set_quality(str(q))
		await _frames(1)
		var ms: float = await _look_perf(tag, n)
		print("[look] perf quality=%s shot=%s avg_ms=%.1f fps=%.1f" % [str(q), tag, ms, 1000.0 / maxf(ms, 0.001)])
	_set_quality(q0)
	await _frames(1)
	await _save(dir, fname)


func _set_quality(q: String) -> void:
	store.settings["quality"] = q
	_on_options_changed()


func _look_perf(tag: String, n: int) -> float:
	await get_tree().process_frame
	var t0: int = Time.get_ticks_usec()
	for i in range(maxi(1, n)):
		await get_tree().process_frame
		await RenderingServer.frame_post_draw
	return float(Time.get_ticks_usec() - t0) / 1000.0 / float(maxi(1, n))


func _scan_water() -> Dictionary:
	var best := {}
	for tile in world.get_children():
		for ch in tile.get_children():
			if ch is MeshInstance3D and str(ch.name).begins_with("SceneryWater"):
				var mi: MeshInstance3D = ch
				if mi.mesh == null or mi.mesh.get_surface_count() == 0:
					continue
				var ab: AABB = mi.get_aabb()
				var area: float = ab.size.x * ab.size.z
				if best.is_empty() or area > float(best["area"]):
					best = {"area": area, "center": ab.get_center(), "size": ab.size, "node": mi}
	return best


# A point on open water near the middle of the water mesh: the centroid of a
# water triangle whose surface stands clear of the terrain (not the bank under
# the grass). Water vertices sit on the bank outline, so test triangle centres.
func _water_view_point(mi: MeshInstance3D, centre: Vector3) -> Dictionary:
	var arrs: Array = mi.mesh.surface_get_arrays(0)
	if arrs.size() == 0:
		return {"pos": centre, "ok": false}
	var verts: PackedVector3Array = arrs[Mesh.ARRAY_VERTEX]
	var idx: PackedInt32Array = arrs[Mesh.ARRAY_INDEX]
	var gt: Transform3D = mi.global_transform
	var best := Vector3.ZERO
	var best_score := -1e9
	var found := false
	var nt: int = idx.size() / 3
	var step: int = maxi(1, nt / 4000)
	for t in range(0, nt, step):
		var a: Vector3 = gt * verts[idx[t * 3]]
		var b: Vector3 = gt * verts[idx[t * 3 + 1]]
		var c: Vector3 = gt * verts[idx[t * 3 + 2]]
		var p: Vector3 = (a + b + c) / 3.0
		var gh: float = float(world.ground_height(p.x, p.z))
		var clear: float = p.y - gh
		if clear < 0.05:
			continue
		var d: float = Vector2(p.x - centre.x, p.z - centre.z).length()
		var score: float = minf(clear, 1.0) * 40.0 - d * 0.05
		if score > best_score:
			best_score = score
			best = p
			found = true
	return {"pos": best, "ok": found}



# Ground proof run (OW_GROUND_SHOTS=<dir>): height-rule tests and scenery
# frames at Stirling and Tuebingen. Checks the DEM smoothing pass count,
# land-cover layer weights, water sitting inside its carved bed, building pads,
# the 2.5 % side slope and rail vertical profile, plus quick drive/save checks.
func _scan_nodes(prefix: String) -> Array:
	var out: Array = []
	for tile in world.get_children():
		for ch in tile.get_children():
			if ch is MeshInstance3D and str(ch.name).begins_with(prefix):
				var mi: MeshInstance3D = ch
				if mi.mesh != null and mi.mesh.get_surface_count() > 0:
					out.append(mi)
	return out


func _ground_water_test() -> Dictionary:
	var nodes: Array = _scan_nodes("SceneryWater")
	var water_tris := 0
	var float_bad := 0
	var buried_bad := 0
	var min_clear := 1e9
	var max_clear := -1e9
	var sum_clear := 0.0
	var max_float := -1e9
	var n_s := 0
	for nd in nodes:
		var mi: MeshInstance3D = nd
		var arrs: Array = mi.mesh.surface_get_arrays(0)
		if arrs.size() == 0:
			continue
		var verts: PackedVector3Array = arrs[Mesh.ARRAY_VERTEX]
		var idx: PackedInt32Array = arrs[Mesh.ARRAY_INDEX]
		if idx.is_empty():
			continue
		var gt: Transform3D = mi.global_transform
		# Water floating check: every mesh vertex must sit at or below the
		# filtered natural ground at that same vertex. Lake outlines are bank
		# vertices; river corners are natural - 0.05.
		var stepv: int = maxi(1, verts.size() / 2000)
		for vi in range(0, verts.size(), stepv):
			var v: Vector3 = gt * verts[vi]
			var vny: float = float(world.natural_height(v.x, v.z))
			var vflt: float = v.y - vny
			max_float = maxf(max_float, vflt)
			if vflt > 0.35:
				float_bad += 1
				if float_bad <= 4:
					print("[ground]   float vertex p=(%.1f,%.1f,%.1f) ny=%.2f flt=%.2f" % [v.x, v.y, v.z, vny, vflt])
		var nt: int = idx.size() / 3
		var step: int = maxi(1, nt / 1500)
		for t in range(0, nt, step):
			var a: Vector3 = gt * verts[idx[t * 3]]
			var b: Vector3 = gt * verts[idx[t * 3 + 1]]
			var c: Vector3 = gt * verts[idx[t * 3 + 2]]
			var p: Vector3 = (a + b + c) / 3.0
			var gy: float = float(world.ground_height(p.x, p.z))
			var ny: float = float(world.natural_height(p.x, p.z))
			var clear: float = p.y - gy
			water_tris += 1
			n_s += 1
			min_clear = minf(min_clear, clear)
			max_clear = maxf(max_clear, clear)
			sum_clear += clear
			if clear < 0.03:
				buried_bad += 1
				if buried_bad <= 4:
					print("[ground]   buried sample node=%s p=(%.1f,%.1f,%.1f) gy=%.2f ny=%.2f clear=%.2f a=(%.1f,%.2f,%.1f) b=(%.1f,%.2f,%.1f) c=(%.1f,%.2f,%.1f)" % [str(mi.name), p.x, p.y, p.z, gy, ny, clear, a.x, a.y, a.z, b.x, b.y, b.z, c.x, c.y, c.z])
	return {"tris": water_tris, "nodes": nodes.size(), "min_clear": min_clear, "max_clear": max_clear,
		"mean_clear": (sum_clear / float(n_s)) if n_s > 0 else 0.0, "max_float": max_float,
		"buried_bad": buried_bad, "float_bad": float_bad}

func _ground_land_test() -> Dictionary:
	var maxw := [0.0, 0.0, 0.0, 0.0, 0.0]
	var have_col := 0
	var verts := 0
	for tile in world.get_children():
		for ch in tile.get_children():
			var gnm := str(ch.name)
			# Ground is split into chunks named Ground_0, Ground_1, ...
			if ch is MeshInstance3D and (gnm == "Ground" or gnm.begins_with("Ground_")):
				var mi: MeshInstance3D = ch
				if mi.mesh == null or mi.mesh.get_surface_count() == 0:
					continue
				var arrs: Array = mi.mesh.surface_get_arrays(0)
				if arrs.size() <= Mesh.ARRAY_COLOR or arrs[Mesh.ARRAY_COLOR] == null:
					continue
				var cols: PackedColorArray = arrs[Mesh.ARRAY_COLOR]
				if cols.size() == 0:
					continue
				have_col += 1
				verts += cols.size()
				for c in cols:
					var g: float = c.r
					var m: float = c.g
					var so: float = c.b
					var rk: float = c.a
					var gr: float = maxf(0.0, 1.0 - (g + m + so + rk))
					var ws := [g, m, so, rk, gr]
					for k in range(5):
						maxw[k] = maxf(maxw[k], ws[k])
	return {"meshes": have_col, "verts": verts, "maxw": maxw}


func _ground_rule_test(first_s: float, spans: Array) -> Dictionary:
	var s0: float = first_s + 60.0
	var s1: float = float(world.route_last_s()) - 60.0
	var max_side := 0.0
	var max_grade := 0.0
	var ns := 0
	var prev_y := float(world.rail_level(s0))
	var s := s0 + 15.0
	while s <= s1:
		var y := float(world.rail_level(s))
		max_grade = maxf(max_grade, absf(y - prev_y) / 15.0)
		prev_y = y
		var skip := false
		for sp in spans:
			if s >= float(sp.get("s0", 0.0)) - 30.0 and s <= float(sp.get("s1", 0.0)) + 30.0:
				skip = true
				break
		if not skip and s + 50.0 < s1:
			for side in [-1.0, 1.0]:
				var p1: Vector3 = world.rail_point(s, side * 8.0, 0.0)
				var p2: Vector3 = world.rail_point(s, side * 12.0, 0.0)
				var p3: Vector3 = world.rail_point(s, side * 16.0, 0.0)
				var h1: float = float(world.ground_base(p1.x, p1.z))
				var h2: float = float(world.ground_base(p2.x, p2.z))
				var h3: float = float(world.ground_base(p3.x, p3.z))
				max_side = maxf(max_side, absf(h2 - h1) / maxf(0.5, Vector2(p2.x - p1.x, p2.z - p1.z).length()))
				max_side = maxf(max_side, absf(h3 - h2) / maxf(0.5, Vector2(p3.x - p2.x, p3.z - p2.z).length()))
				ns += 1
		s += 60.0
	return {"samples": ns, "max_side_slope": max_side, "max_rail_grade": max_grade}



# ---------------------------------------------------------- curve + haze proof --
# OW_CURVE_PROOF=<dir> and/or OW_HAZE_PROOF=<dir>. Runs Stirling and Tuebingen.
# Curve: prints angle change per joint on a bend before (OSM chords) and after
# (smooth spline, 2 m samples), plus route/track gap and span seam error, and
# saves a top-down frame of the bend.
# Haze: same clear-weather camera before (old haze values) and after the fix,
# prints fog/exposure/tonemap values, then cycles fog/rain/snow/clear presets
# and checks clear returns to the baseline without leftover haze.
func _haze_snapshot() -> Dictionary:
	var env: Environment = (_env_nodes["env"] as WorldEnvironment).environment
	var sun: DirectionalLight3D = _env_nodes["sun"]
	var fill: DirectionalLight3D = _env_nodes["fill"]
	return {
		"fog_enabled": env.fog_enabled, "fog_density": env.fog_density,
		"fog_light_color": env.fog_light_color, "fog_light_energy": env.fog_light_energy,
		"fog_sun_scatter": env.fog_sun_scatter, "fog_aerial": env.fog_aerial_perspective,
		"fog_sky": env.fog_sky_affect, "vol_enabled": env.volumetric_fog_enabled,
		"vol_density": env.volumetric_fog_density, "vol_length": env.volumetric_fog_length,
		"vol_albedo": env.volumetric_fog_albedo, "tonemap_mode": env.tonemap_mode,
		"tonemap_exposure": env.tonemap_exposure, "tonemap_white": env.tonemap_white,
		"glow_enabled": env.glow_enabled, "glow_intensity": env.glow_intensity,
		"glow_bloom": env.glow_bloom, "glow_threshold": env.glow_hdr_threshold,
		"adj_enabled": env.adjustment_enabled, "adj_brightness": env.adjustment_brightness,
		"adj_contrast": env.adjustment_contrast, "adj_saturation": env.adjustment_saturation,
		"adj_cc": env.adjustment_color_correction,
		"ambient_color": env.ambient_light_color, "ambient_energy": env.ambient_light_energy,
		"ambient_sky": env.ambient_light_sky_contribution,
		"sun_color": sun.light_color, "sun_energy": sun.light_energy,
		"fill_color": fill.light_color, "fill_energy": fill.light_energy,
	}

func _haze_restore(d: Dictionary) -> void:
	var env: Environment = (_env_nodes["env"] as WorldEnvironment).environment
	var sun: DirectionalLight3D = _env_nodes["sun"]
	var fill: DirectionalLight3D = _env_nodes["fill"]
	env.fog_enabled = bool(d["fog_enabled"]); env.fog_density = float(d["fog_density"])
	env.fog_light_color = d["fog_light_color"]; env.fog_light_energy = float(d["fog_light_energy"])
	env.fog_sun_scatter = float(d["fog_sun_scatter"]); env.fog_aerial_perspective = float(d["fog_aerial"])
	env.fog_sky_affect = float(d["fog_sky"]); env.volumetric_fog_enabled = bool(d["vol_enabled"])
	env.volumetric_fog_density = float(d["vol_density"]); env.volumetric_fog_length = float(d["vol_length"])
	env.volumetric_fog_albedo = d["vol_albedo"]; env.tonemap_mode = int(d["tonemap_mode"])
	env.tonemap_exposure = float(d["tonemap_exposure"]); env.tonemap_white = float(d["tonemap_white"])
	env.glow_enabled = bool(d["glow_enabled"]); env.glow_intensity = float(d["glow_intensity"])
	env.glow_bloom = float(d["glow_bloom"]); env.glow_hdr_threshold = float(d["glow_threshold"])
	env.adjustment_enabled = bool(d["adj_enabled"]); env.adjustment_brightness = float(d["adj_brightness"])
	env.adjustment_contrast = float(d["adj_contrast"]); env.adjustment_saturation = float(d["adj_saturation"])
	env.adjustment_color_correction = d["adj_cc"]
	env.ambient_light_color = d["ambient_color"]; env.ambient_light_energy = float(d["ambient_energy"])
	env.ambient_light_sky_contribution = float(d["ambient_sky"])
	sun.light_color = d["sun_color"]; sun.light_energy = float(d["sun_energy"])
	fill.light_color = d["fill_color"]; fill.light_energy = float(d["fill_energy"])

# Re-create the old washed-out look for the before frame: dense fog, strong
# volumetric haze, low contrast, high ambient, ACES white 6.
func _haze_legacy(keep: Dictionary) -> void:
	var env: Environment = (_env_nodes["env"] as WorldEnvironment).environment
	var sun: DirectionalLight3D = _env_nodes["sun"]
	var fill: DirectionalLight3D = _env_nodes["fill"]
	env.fog_enabled = true
	env.fog_density = 0.00022
	env.fog_aerial_perspective = 0.45
	env.fog_sky_affect = 0.22
	env.fog_sun_scatter = 0.20
	env.volumetric_fog_enabled = true
	env.volumetric_fog_density = 0.0035
	env.volumetric_fog_length = 70.0
	env.volumetric_fog_albedo = Color(0.88, 0.92, 0.97)
	env.glow_enabled = true
	env.glow_intensity = 0.30
	env.glow_bloom = 0.05
	env.glow_hdr_threshold = 1.05
	env.tonemap_mode = Environment.TONE_MAPPER_ACES
	env.tonemap_exposure = 0.92
	env.tonemap_white = 6.0
	env.adjustment_enabled = true
	env.adjustment_brightness = 1.0
	env.adjustment_contrast = 1.05
	env.adjustment_saturation = 1.03
	env.adjustment_color_correction = WorldLook._grade_lut()
	env.ambient_light_energy = float(keep["ambient_energy"]) * 1.9
	env.ambient_light_sky_contribution = 0.65
	fill.light_energy = float(keep["fill_energy"]) * 2.0

func _haze_report(tag: String) -> String:
	var env: Environment = (_env_nodes["env"] as WorldEnvironment).environment
	var sun: DirectionalLight3D = _env_nodes["sun"]
	var w: Dictionary = conditions.weather_state if conditions != null else {}
	return "%s fog_enabled=%s fog_density=%.6f fog_aerial=%.2f fog_sky=%.2f vol=%s vol_density=%.4f vol_length=%.0f exposure=%.3f tonemap=%d white=%.2f contrast=%.2f saturation=%.2f brightness=%.2f ambient_energy=%.2f ambient_sky=%.2f sun_energy=%.2f glow=%.2f/%.2f preset=%s kind=%s cloud=%.2f fog=%.2f vis=%.0f" % [
		tag, str(env.fog_enabled), env.fog_density, env.fog_aerial_perspective, env.fog_sky_affect,
		str(env.volumetric_fog_enabled), env.volumetric_fog_density, env.volumetric_fog_length,
		env.tonemap_exposure, int(env.tonemap_mode), env.tonemap_white,
		env.adjustment_contrast, env.adjustment_saturation, env.adjustment_brightness,
		env.ambient_light_energy, env.ambient_light_sky_contribution, sun.light_energy,
		env.glow_intensity, env.glow_bloom,
		str(store.settings.get("ow_weather_preset", "clear")), str(w.get("kind", "Clear")),
		float(w.get("cloud", 0.0)), float(w.get("fog", 0.0)), float(w.get("visibility_m", 0.0))]

func _proof_set_weather(pname: String) -> void:
	store.settings["ow_time_mode"] = "Fixed"
	store.settings["ow_fixed_hour"] = 12.0
	store.settings["ow_weather_mode"] = "Preset"
	store.settings["ow_weather_preset"] = pname
	var pst: Dictionary = OwConditions.preset(pname)
	if not pst.is_empty():
		store.settings["ow_wind_ms"] = float(pst.get("wind_ms", 2.0))
		store.settings["ow_visibility_m"] = float(pst.get("visibility_m", 40000.0))
	for wk in ["clear", "rain", "fog", "snow"]:
		if pname == wk:
			store.settings["weather"] = wk.capitalize()
	conditions.sync_weather(0.0)
	conditions.update(9.0, store)
	conditions.update(9.0, store)
	conditions.update(9.0, store)
	if session != null:
		session.clock_s = 12.0 * 3600.0
		session.conditions = conditions
	WorldLook.apply_conditions(_env_nodes, 12.0, conditions.weather_state, conditions.surface)

func _haze_clear_matches(base: Dictionary, cur: Dictionary) -> bool:
	var ok := true
	if absf(float(base["fog_density"]) - float(cur["fog_density"])) > 0.0000005: ok = false
	if absf(float(base["tonemap_exposure"]) - float(cur["tonemap_exposure"])) > 0.0005: ok = false
	if absf(float(base["tonemap_white"]) - float(cur["tonemap_white"])) > 0.001: ok = false
	if absf(float(base["ambient_energy"]) - float(cur["ambient_energy"])) > 0.0005: ok = false
	if absf(float(base["sun_energy"]) - float(cur["sun_energy"])) > 0.0005: ok = false
	if bool(cur["vol_enabled"]) or float(cur["vol_density"]) > 0.00001: ok = false
	if absf(float(cur["fog_aerial"])) > 0.0001 or absf(float(cur["fog_sky"])) > 0.0001: ok = false
	var bfc: Color = base["fog_light_color"]
	var cfc: Color = cur["fog_light_color"]
	if Vector3(bfc.r, bfc.g, bfc.b).distance_to(Vector3(cfc.r, cfc.g, cfc.b)) > 0.002: ok = false
	var bac: Color = base["sky_ambient_color"]
	var cac: Color = cur["ambient_color"]
	if Vector3(bac.r, bac.g, bac.b).distance_to(Vector3(cac.r, cac.g, cac.b)) > 0.002: ok = false
	if absf(float(base["ambient_sky"]) - float(cur["ambient_sky"])) > 0.001: ok = false
	if absf(float(base["adj_contrast"]) - float(cur["adj_contrast"])) > 0.001: ok = false
	return ok

func _run_curve_haze_proof(dir: String, do_curve: bool, do_haze: bool) -> void:
	DirAccess.make_dir_recursive_absolute(dir)
	_ensure_env()
	_open_menu()
	await _frames(2)
	var failed := false
	var curve_failed := false
	var haze_failed := false
	# The hidden Tuebingen scenario is needed for the second curve proof.
	if OS.get_environment("OW_DEBUG_POINT").strip_edges() == "":
		OS.set_environment("OW_DEBUG_POINT", "tuebingen")
	var scens: Array = ["scenario_stirling", "scenario_tuebingen"]
	var one_scen: String = OS.get_environment("OW_PROOF_ONE").strip_edges()
	if one_scen == "stirling":
		scens = ["scenario_stirling"]
	elif one_scen == "tuebingen":
		scens = ["scenario_tuebingen"]
	for scen in scens:
		var tag: String = "stirling" if scen == "scenario_stirling" else "tuebingen"
		menu.start_requested.emit(1, scen)
		for _w in range(120):
			await _frames(1)
			if _load_state != "done":
				break
		var ok: bool = await _wait_drive_ready(600.0)
		if not ok or session == null or world == null or path == null:
			print("[OW_CURVE_PROOF] FAILED: no driving session for %s" % scen)
			print("[OW_HAZE_PROOF] FAILED: no driving session for %s" % scen)
			get_tree().quit(1)
			return
		_freeze()
		session.rig.visible = false
		session.hud.visible = false
		session.minimap.visible = false
		_proof_set_weather("clear")
		session.refresh_view()
		await _frames(4)
		_proof_set_weather("clear")
		await _frames(2)
		var first_s: float = float(world.route_first_s())
		var last_s: float = float(world.route_last_s())
		if do_curve:
			var cp: Dictionary = world.curve_proof(first_s + 30.0, last_s - 30.0)
			var before: Array = cp.get("before", [])
			var after: Array = cp.get("after", [])
			var maxb: float = float(cp.get("max_angle_before", 0.0))
			var maxa: float = float(cp.get("max_angle_after", 0.0))
			var meana: float = float(cp.get("mean_angle_after", 0.0))
			var gap: float = float(cp.get("max_route_track_gap", 0.0))
			var serr: float = float(cp.get("max_span_s_error", 0.0))
			var bend_s: float = float(cp.get("bend_s", first_s + 100.0))
			var tight_s: float = float(cp.get("tight_s", bend_s))
			var wmaxb: float = float(cp.get("window_max_before", 0.0))
			var wmaxa: float = float(cp.get("window_max_after", 0.0))
			var sb := ""
			for v in before: sb += "%.2f " % float(v)
			var sa := ""
			for v in after: sa += "%.2f " % float(v)
			var even_ratio: float = wmaxa / maxf(meana, 0.001)
			print("[OW_CURVE_PROOF] %s joints=%d max_before=%.2f deg max_after=%.2f deg window_before=%.2f window_after=%.2f mean_after=%.2f even_ratio=%.2f bend_s=%.1f tight_s=%.1f gap=%.3f m span_s_error=%.3f m" % [
				tag, int(cp.get("joints", 0)), maxb, maxa, wmaxb, wmaxa, meana, even_ratio, bend_s, tight_s, gap, serr])
			print("[OW_CURVE_PROOF] %s before=[%s] after=[%s]" % [tag, sb.strip_edges(), sa.strip_edges()])
			var stb := ""
			for v in cp.get("tight_before", []): stb += "%.2f " % float(v)
			var sta := ""
			for v in cp.get("tight_after", []): sta += "%.2f " % float(v)
			print("[OW_CURVE_PROOF] %s tight_before=[%s] tight_after=[%s]" % [tag, stb.strip_edges(), sta.strip_edges()])
			# Eye reads a curve when each 1 m joint turns a small, even angle:
			# no joint above 2.8 degrees, window spike below 3x the mean,
			# and the old node spike is gone (window drop to 75% or less).
			var dropped: bool = wmaxa <= wmaxb * 0.75 or wmaxb <= 0.5
			var ok_curve: bool = int(cp.get("joints", 0)) >= 8 and maxa <= 2.8 and even_ratio <= 3.0 and dropped and gap <= 0.35 and serr <= 0.5
			print("[OW_CURVE_PROOF] %s check angle_after<=2.8=%s even_ratio<=3.0=%s max_dropped=%s gap<=0.35=%s span_join<=0.5=%s -> %s" % [
				tag, str(maxa <= 2.8), str(even_ratio <= 3.0), str(dropped),
				str(gap <= 0.35), str(serr <= 0.5), "PASS" if ok_curve else "FAIL"])
			if not ok_curve:
				curve_failed = true
				failed = true
			# Top-down proof frame of the tightest bend, with its tiles loaded.
			var frame_s: float = tight_s if tight_s != 0.0 else bend_s
			var bp: Vector3 = world.rail_point(frame_s, 0.0, 0.0)
			session.sim.set_s_front(clampf(_path_s_near(bp.x, bp.z), 5.0, maxf(6.0, path.length - 5.0)))
			session.sim.set_speed_mps(0.0)
			session.refresh_view()
			await _frames(8)
			var beye := Vector3(bp.x, bp.y + 30.0, bp.z + 0.05)
			_cam(beye, Vector3(bp.x, bp.y, bp.z), 50.0, Vector3(0.0, 0.0, -1.0))
			await _frames(6)
			_cam(beye, Vector3(bp.x, bp.y, bp.z), 50.0, Vector3(0.0, 0.0, -1.0))
			await _save(dir, tag + "_bend_top.png")
			print("[OW_CURVE_PROOF] %s bend top frame at s=%.1f point=(%.1f,%.1f,%.1f)" % [tag, frame_s, bp.x, bp.y, bp.z])
		if do_haze:
			# Same clear-weather camera for the before/after frames.
			var cam_s: float = first_s + minf(520.0, maxf(120.0, (last_s - first_s) * 0.25))
			var look_p: Vector3 = world.rail_point(cam_s + 110.0, 0.0, 1.0)
			var eye_p: Vector3 = world.rail_point(cam_s - 20.0, 26.0, 14.0)
			eye_p.y = maxf(eye_p.y, float(world.ground_height(eye_p.x, eye_p.z)) + 10.0)
			session.sim.set_s_front(clampf(_path_s_near(eye_p.x, eye_p.z), 5.0, maxf(6.0, path.length - 5.0)))
			session.sim.set_speed_mps(0.0)
			session.refresh_view()
			await _frames(8)
			_cam(eye_p, look_p, 58.0)
			await _frames(8)
			_cam(eye_p, look_p, 58.0)
			await _save(dir, tag + "_clear_after.png")
			var base: Dictionary = _haze_snapshot()
			base["sky_ambient_color"] = base["ambient_color"]
			print("[OW_HAZE_PROOF] %s start clear | %s" % [tag, _haze_report("after")])
			# Old look: recreate the haze values for the before frame. Stop the
			# world FX node so it does not re-apply the new clear state.
			var keep: Dictionary = _haze_snapshot()
			if _fx != null:
				_fx.set_process(false)
			_haze_legacy(keep)
			_cam(eye_p, look_p, 58.0)
			await _save(dir, tag + "_clear_before.png")
			print("[OW_HAZE_PROOF] %s legacy before | %s" % [tag, _haze_report("before")])
			_haze_restore(keep)
			if _fx != null:
				_fx.set_process(true)
			await _frames(2)
			_cam(eye_p, look_p, 58.0)
			# Weather presets: each adds haze/weather, and clear must restore all.
			var presets: Array = ["fog", "rain", "snow", "clear"]
			var all_presets_ok := true
			var restored := false
			for pname in presets:
				_proof_set_weather(pname)
				await _frames(3)
				WorldLook.apply_conditions(_env_nodes, 12.0, conditions.weather_state, conditions.surface)
				await _frames(1)
				var cur: Dictionary = _haze_snapshot()
				cur["sky_ambient_color"] = cur["ambient_color"]
				var env: Environment = (_env_nodes["env"] as WorldEnvironment).environment
				var preset_ok: bool = (not env.volumetric_fog_enabled) and env.volumetric_fog_density <= 0.00001 and env.fog_enabled and absf(env.fog_aerial_perspective) <= 0.0001 and absf(env.fog_sky_affect) <= 0.0001
				if pname != "clear":
					preset_ok = preset_ok and env.fog_density > float(base["fog_density"]) * 1.5
				else:
					restored = _haze_clear_matches(base, cur)
					preset_ok = preset_ok and restored
				if pname == "fog":
					_cam(eye_p, look_p, 58.0)
					await _frames(3)
					await _save(dir, tag + "_fog_preset.png")
				print("[OW_HAZE_PROOF] %s preset=%s ok=%s | %s" % [tag, pname, str(preset_ok), _haze_report("preset")])
				if not preset_ok:
					all_presets_ok = false
			# Clear return frame from the same camera.
			_cam(eye_p, look_p, 58.0)
			await _frames(4)
			await _save(dir, tag + "_clear_return.png")
			var ok_haze: bool = all_presets_ok and restored
			print("[OW_HAZE_PROOF] %s clear_restored=%s presets_ok=%s camera=(%.1f,%.1f,%.1f) -> %s" % [
				tag, str(restored), str(all_presets_ok), eye_p.x, eye_p.y, eye_p.z, "PASS" if ok_haze else "FAIL"])
			if not ok_haze:
				haze_failed = true
				failed = true
	if do_curve:
		print("[OW_CURVE_PROOF] RESULT %s" % ("PASS" if not curve_failed else "FAIL"))
	if do_haze:
		print("[OW_HAZE_PROOF] RESULT %s" % ("PASS" if not haze_failed else "FAIL"))
	print("[proof] curve_haze %s" % ("PASS" if not failed else "FAIL"))
	get_tree().quit(0 if not failed else 1)

func _run_ground_proof(dir: String) -> void:
	DirAccess.make_dir_recursive_absolute(dir)
	_ensure_env()
	_open_menu()
	await _frames(2)
	# Options dialog still opens and closes.
	menu.open_options()
	await _frames(2)
	var opt_open: bool = bool(menu._options_open)
	menu.close_options()
	await _frames(1)
	print("[ground] options open=%s" % str(opt_open))
	var failed := false
	if not opt_open:
		failed = true
	var scens: Array = ["scenario_stirling", "scenario_tuebingen"]
	var only_scen: String = OS.get_environment("OW_GROUND_ONE").strip_edges()
	if only_scen == "stirling":
		scens = ["scenario_stirling"]
	elif only_scen == "tuebingen":
		scens = ["scenario_tuebingen"]
	for scen in scens:
		var tag: String = "stirling" if scen == "scenario_stirling" else "tuebingen"
		menu.start_requested.emit(1, scen)
		# Wait until the previous world is torn down and the new load starts.
		for _w in range(120):
			await _frames(1)
			if _load_state != "done":
				break
		var ok: bool = await _wait_drive_ready(600.0)
		if not ok or session == null or world == null or path == null:
			print("[ground] FAILED: no driving session for %s" % scen)
			get_tree().quit(1)
			return
		_freeze()
		# Set a fixed midday light for proof frames.
		if store != null:
			store.settings["ow_time_mode"] = "Fixed"
			store.settings["ow_fixed_hour"] = 12.0
		session.clock_s = 12.0 * 3600.0
		if conditions != null and store != null:
			conditions.update(0.0, store)
			session.conditions = conditions
			session.clock_s = 12.0 * 3600.0
		session.refresh_view()
		await _frames(2)
		var st: Dictionary = world.stats()
		var sinf: Dictionary = world.scenery_info()
		print("[ground] %s stats land_areas=%d water_areas=%d water_beds=%d pads=%d roads=%d dem_passes=%.0f cut=%.1f fill=%.1f" % [
			tag, int(st.get("land_areas", 0)), int(st.get("water_areas", 0)), int(st.get("water_beds", 0)),
			int(st.get("building_pads", 0)), int(st.get("road_beds", 0)), float(st.get("dem_smooth_passes", 0.0)),
			float(st.get("cut_max", 0.0)), float(st.get("fill_max", 0.0))])
		if int(st.get("land_areas", 0)) <= 0 or int(st.get("water_beds", 0)) <= 0 or int(st.get("building_pads", 0)) <= 0 or int(st.get("road_beds", 0)) <= 0 or absf(float(st.get("dem_smooth_passes", 0.0)) - 3.0) > 0.01:
			print("[ground] FAIL: feature counts or DEM smoothing passes wrong")
			failed = true
		session.rig.visible = false
		session.hud.visible = false
		session.minimap.visible = false
		# Stream along the line so water and building tiles load.
		var wbest := {}
		var ws: float = 220.0
		while ws < path.length - 220.0:
			session.sim.set_s_front(ws)
			session.sim.set_speed_mps(0.0)
			session.refresh_view()
			await _frames(3)
			var w: Dictionary = _scan_water()
			if not w.is_empty() and float(w["area"]) > 50.0 and (wbest.is_empty() or float(w["area"]) > float(wbest["area"])):
				wbest = w.duplicate()
				wbest["s"] = ws
				if float(w["area"]) > 500.0:
					break
			ws += 150.0
		await _frames(4)
		var land: Dictionary = _ground_land_test()
		var maxw: Array = land["maxw"]
		print("[ground] %s land cover meshes=%d verts=%d max weights grass=%.2f meadow=%.2f soil=%.2f rock=%.2f gravel=%.2f" % [
			tag, int(land["meshes"]), int(land["verts"]), float(maxw[0]), float(maxw[1]), float(maxw[2]), float(maxw[3]), float(maxw[4])])
		if int(land["meshes"]) <= 0:
			failed = true
		for k in range(5):
			if float(maxw[k]) < 0.20:
				print("[ground] FAIL: land layer %d missing (max %.2f)" % [k, float(maxw[k])])
				failed = true
		var wt: Dictionary = _ground_water_test()
		print("[ground] %s water nodes=%d tris=%d bed_clear min=%.2f mean=%.2f max=%.2f max_above_natural=%.2f buried=%d floating=%d" % [
			tag, int(wt["nodes"]), int(wt["tris"]), float(wt["min_clear"]), float(wt["mean_clear"]),
			float(wt["max_clear"]), float(wt["max_float"]), int(wt["buried_bad"]), int(wt["float_bad"])])
		if int(wt["tris"]) <= 0 or int(wt["buried_bad"]) > 0 or int(wt["float_bad"]) > 0:
			failed = true
		var bmarks: Array = sinf.get("building_marks", [])
		var pt: Dictionary = world.pad_check()
		print("[ground] %s building pads tested=%d worst_spread=%.3f m at (%.1f,%.1f)" % [tag, int(pt["count"]), float(pt["worst_spread"]), float(pt["x"]), float(pt["z"])])
		if int(pt["count"]) > 0 and float(pt["worst_spread"]) > 0.35:
			print("[ground] FAIL: building pad not level")
			failed = true
		var first_s: float = float(world.route_first_s())
		var rt: Dictionary = _ground_rule_test(first_s, sinf.get("spans", []))
		print("[ground] %s rules track_samples=%d max_side_slope=%.3f (limit 0.40) max_rail_grade=%.4f" % [
			tag, int(rt["samples"]), float(rt["max_side_slope"]), float(rt["max_rail_grade"])])
		if float(rt["max_side_slope"]) > 0.45 or float(rt["max_rail_grade"]) > 0.15:
			print("[ground] FAIL: height rule exceeded")
			failed = true
		# Quick drive check: throttle moves the train, then stop.
		session.sim.set_s_front(300.0)
		session.sim.set_reverser(0)
		session.sim.set_brake(0)
		session.sim.set_throttle(6)
		session.simulate(3.0)
		var spd: float = session.sim.speed_kmh()
		print("[ground] %s drive check speed=%.1f km/h" % [tag, spd])
		if spd < 1.0:
			print("[ground] FAIL: train did not move")
			failed = true
		session.sim.set_throttle(0)
		session.sim.set_speed_mps(0.0)
		session.refresh_view()
		# Proof frames: water, hillside land cover, building group.
		if not wbest.is_empty():
			var wc: Vector3 = wbest["center"]
			var wnode: MeshInstance3D = wbest["node"]
			var vp: Dictionary = _water_view_point(wnode, wc)
			var wp: Vector3 = vp["pos"]
			var reach: float = clampf(maxf((wbest["size"] as Vector3).x, (wbest["size"] as Vector3).z) * 0.05, 10.0, 20.0)
			var eye: Vector3 = wp + Vector3(reach, 0.0, reach)
			eye.y = maxf(float(world.ground_height(eye.x, eye.z)), wp.y) + 2.6
			_cam(eye, wp, 58.0)
			await _frames(8)
			_cam(eye, wp, 58.0)
			await _save(dir, tag + "_water.png")
			print("[ground] %s water frame centre=(%.1f,%.2f,%.1f) size=(%.1f,%.1f,%.1f) point=(%.1f,%.2f,%.1f) ok=%s" % [
				tag, wc.x, wc.y, wc.z, (wbest["size"] as Vector3).x, (wbest["size"] as Vector3).y,
				(wbest["size"] as Vector3).z, wp.x, wp.y, wp.z, str(vp["ok"])])
		else:
			print("[ground] FAIL: no water frame available for %s" % tag)
			failed = true
		# Building group: mark with the most neighbours within 80 m.
		if bmarks.size() > 0:
			var step_b: int = maxi(1, bmarks.size() / 250)
			var best_i := 0
			var best_n := -1
			for i in range(0, bmarks.size(), step_b):
				var mi: Dictionary = bmarks[i]
				var cnt := 0
				for j in range(0, bmarks.size(), step_b):
					var mj: Dictionary = bmarks[j]
					var dx: float = float(mi["x"]) - float(mj["x"])
					var dz: float = float(mi["z"]) - float(mj["z"])
					if dx * dx + dz * dz < 80.0 * 80.0:
						cnt += 1
				if cnt > best_n:
					best_n = cnt
					best_i = i
			var bc: Vector3 = Vector3.ZERO
			var cnt2 := 0
			var refm: Dictionary = bmarks[best_i]
			for j in range(0, bmarks.size(), step_b):
				var mj: Dictionary = bmarks[j]
				var dx: float = float(refm["x"]) - float(mj["x"])
				var dz: float = float(refm["z"]) - float(mj["z"])
				if dx * dx + dz * dz < 80.0 * 80.0:
					bc += Vector3(float(mj["x"]), float(mj["y"]), float(mj["z"]))
					cnt2 += 1
			bc /= float(maxi(1, cnt2))
			var beye: Vector3 = bc + Vector3(58.0, 30.0, 58.0)
			beye.y = maxf(beye.y, float(world.ground_height(beye.x, beye.z)) + 16.0)
			_cam(beye, Vector3(bc.x, bc.y - 2.0, bc.z), 58.0)
			await _frames(8)
			_cam(beye, Vector3(bc.x, bc.y - 2.0, bc.z), 58.0)
			await _save(dir, tag + "_buildings.png")
			print("[ground] %s buildings frame group=%d centre=(%.1f,%.2f,%.1f)" % [tag, cnt2, bc.x, bc.y, bc.z])
		else:
			print("[ground] FAIL: no building marks for %s" % tag)
			failed = true
		# Hillside with land cover: highest ground above the line beside the track.
		var hs := Vector3.ZERO
		var hbest := -1e9
		var hs_s: float = first_s + 200.0
		var s := first_s + 200.0
		while s < float(world.route_last_s()) - 200.0:
			for lat in [-160.0, -130.0, 130.0, 160.0, -100.0, 100.0]:
				var p: Vector3 = world.rail_point(s, lat, 0.0)
				var gy: float = float(world.ground_height(p.x, p.z))
				var score: float = gy - float(world.rail_level(s))
				if score > hbest:
					hbest = score
					hs = Vector3(p.x, gy, p.z)
					hs_s = s
			s += 80.0
		if hbest > -1e8:
			# Move the stream window to the hillside so its tiles are loaded.
			session.sim.set_s_front(clampf(hs_s, first_s + 20.0, float(world.route_last_s()) - 20.0))
			session.sim.set_speed_mps(0.0)
			session.refresh_view()
			await _frames(8)
			var heye: Vector3 = hs + Vector3(58.0, 64.0, 36.0)
			heye.y = maxf(heye.y, float(world.ground_height(heye.x, heye.z)) + 20.0)
			_cam(heye, hs + Vector3(0.0, 6.0, 0.0), 58.0)
			await _frames(8)
			_cam(heye, hs + Vector3(0.0, 6.0, 0.0), 58.0)
			await _save(dir, tag + "_hillside.png")
			print("[ground] %s hillside frame at (%.1f,%.2f,%.1f) rise=%.1f m" % [tag, hs.x, hs.y, hs.z, hbest])
		else:
			print("[ground] FAIL: no hillside frame for %s" % tag)
			failed = true
		# Put the train and camera back on the route before the save check.
		session.sim.set_s_front(clampf(300.0, float(world.route_first_s()) + 20.0, float(world.route_last_s()) - 20.0))
		session.sim.set_speed_mps(0.0)
		session.set_camera_mode("chase")
		session.refresh_view()
		await _frames(2)
		# Save still works.
		var saved: bool = _save_session_now()
		print("[ground] %s save check=%s" % [tag, str(saved)])
		if not saved:
			failed = true
	print("[ground] RESULT %s" % ("PASS" if not failed else "FAIL"))
	get_tree().quit(0 if not failed else 1)


func _run_look(dir: String) -> void:
	DirAccess.make_dir_recursive_absolute(dir)
	var tag: String = OS.get_environment("OW_LOOK_TAG").strip_edges()
	var pfx: String = (tag + "_") if tag != "" else ""
	var perf_all: bool = OS.get_environment("OW_LOOK_PERF_ALL") == "1"
	var perf_n: int = maxi(1, int(OS.get_environment("OW_LOOK_PERF_N")) if OS.get_environment("OW_LOOK_PERF_N") != "" else 3)
	var only: String = OS.get_environment("OW_LOOK_ONLY").strip_edges()
	_ensure_env()
	_open_menu()
	await _frames(2)
	menu.select_train(1)
	menu.select_point(0)
	await _frames(2)
	if only == "" or only == "menu":
		await _look_shot(dir, pfx + "01_menu.png", "menu", perf_n, false)
	print("[look] emit start")
	menu.start_requested.emit(1, "scenario_stirling")
	print("[look] wait frames")
	await _wait_drive_ready()
	print("[look] frames done")
	if session == null or world == null or path == null:
		print("[look] FAILED: no driving session for scenario_stirling")
		get_tree().quit(1)
		return
	print("[look] freeze")
	_freeze()
	print("[look] info")
	var hour_env := OS.get_environment("OW_LOOK_HOUR").strip_edges()
	if hour_env != "":
		session.clock_s = fposmod(float(hour_env), 24.0) * 3600.0
	var inf: Dictionary = world.lineside_info()
	var st: Dictionary = {}
	for s in inf.get("stations", []):
		st = s
		break
	var first_s: float = float(world.route_first_s())
	var stw := Vector3.ZERO
	var st_path_s := 300.0
	if not st.is_empty():
		stw = Vector3(float(st["x"]), float(st["y"]), float(st["z"]))
		st_path_s = _path_s_near(stw.x, stw.z)
	var plat_s_w: float = st_path_s + first_s
	print("[look] half=%.1f station_s=%.1f" % [float(world.ground_height(stw.x, stw.z)) if not st.is_empty() else 0.0, st_path_s])
	if only == "quick":
		session.set_camera_mode("chase")
		print("[look] quick refresh")
		session.refresh_view()
		print("[look] quick frames")
		await _frames(2)
		print("[look] quick save")
		await _save(dir, pfx + "00_quick.png")
		print("[look] quick done")
		get_tree().quit(0)
		return
	if only == "":
		# 1. Outside side view at the station (train stopped at the platform).
		session.set_camera_mode("side")
		session.sim.set_s_front(st_path_s + 14.0)
		session.sim.set_speed_mps(0.0)
		session.sim.set_throttle(0)
		session.sim.set_brake(0)
		session.refresh_view()
		await _look_shot(dir, pfx + "02_side_station.png", "side_station", perf_n, perf_all)

		# 2. Station wide: all platforms, name board and footbridge.
		_cam(world.rail_point(plat_s_w - 48.0, -30.0, 12.0), world.rail_point(plat_s_w + 12.0, 0.0, 1.0), 62.0)
		await _look_shot(dir, pfx + "03_station.png", "station", perf_n, perf_all)

		# 3. Pass-by at the platform at about 96 km/h.
		session.set_camera_mode("chase")
		session.sim.set_reverser(0)
		session.sim.set_throttle(6)
		session.sim.set_brake(0)
		session.sim.set_s_front(st_path_s + 18.0)
		session.sim.set_speed_mps(26.7)
		session.refresh_view()
		_cam(world.rail_point(plat_s_w - 5.0, 19.0, 3.4), world.rail_point(plat_s_w + 8.0, 0.0, 2.2), 58.0)
		await _look_shot(dir, pfx + "04_pass_by.png", "pass_by", perf_n, perf_all)

		# 4. HST at about 96 km/h: cab with HUD, chase, outside side.
		session.set_camera_mode("cab")
		session.sim.set_s_front(st_path_s + 40.0)
		session.sim.set_speed_mps(0.0)
		session.sim.set_throttle(0)
		session.sim.set_brake(0)
		session.sim.set_reverser(0)
		session.reset_look()
		session.simulate(2.0)
		session.sim.set_throttle(6)
		var t_acc := 0.0
		while session.sim.speed_kmh() < 95.0 and t_acc < 120.0:
			session.simulate(1.0)
			t_acc += 1.0
		session.refresh_view()
		print("[look] 96 km/h: speed=%.1f km/h s=%.1f m" % [session.sim.speed_kmh(), session.sim.get_s_front()])
		await _look_shot(dir, pfx + "05_cab_96kmh.png", "cab_96", perf_n, perf_all)
		session.set_camera_mode("chase")
		session.refresh_view()
		await _look_shot(dir, pfx + "06_chase_96kmh.png", "chase_96", perf_n, perf_all)
		session.set_camera_mode("side")
		session.refresh_view()
		await _look_shot(dir, pfx + "07_side_96kmh.png", "side_96", perf_n, perf_all)
		session.sim.set_speed_mps(0.0)
		session.sim.set_throttle(0)
		session.set_camera_mode("chase")

		# 5. Cutting: chase view, then the cut bank from outside the line.
		var cut_s: float = 2440.0 - first_s
		session.sim.set_s_front(cut_s + 75.0)
		session.refresh_view()
		await _look_shot(dir, pfx + "08_cutting.png", "cutting", perf_n, perf_all)
		session.rig.visible = false
		session.hud.visible = false
		session.minimap.visible = false
		_cam(world.rail_point(cut_s + 155.0, -46.0, 8.0), world.rail_point(cut_s + 115.0, 55.0, 15.0), 62.0)
		await _look_shot(dir, pfx + "09_cutting_outside.png", "cutting_outside", perf_n, perf_all)
		session.rig.visible = true
		session.hud.visible = true
		session.minimap.visible = true

	# 6. Water: stream along the line until a tile with a water area is loaded.
	if only == "" or only == "water":
		var wbest := {}
		var ws := 250.0
		while ws < path.length - 250.0:
			session.sim.set_s_front(ws)
			session.sim.set_speed_mps(0.0)
			session.refresh_view()
			await _frames(3)
			var w: Dictionary = _scan_water()
			if not w.is_empty() and float(w["area"]) > 60.0 and (wbest.is_empty() or float(w["area"]) > float(wbest["area"])):
				wbest = w.duplicate()
				wbest["s"] = ws
				if float(w["area"]) > 400.0:
					break
			ws += 120.0
		if not wbest.is_empty():
			session.sim.set_s_front(float(wbest["s"]))
			session.sim.set_speed_mps(0.0)
			session.refresh_view()
			await _frames(3)
			var wc: Vector3 = wbest["center"]
			var wsize: Vector3 = wbest["size"]
			var wnode: MeshInstance3D = wbest["node"]
			var vp: Dictionary = _water_view_point(wnode, wc)
			var wp: Vector3 = vp["pos"]
			var reach: float = clampf(maxf(wsize.x, wsize.z) * 0.05, 10.0, 20.0)
			var eye: Vector3 = wp + Vector3(reach, 0.0, reach)
			eye.y = maxf(float(world.ground_height(eye.x, eye.z)), wp.y) + 2.4
			_cam(eye, wp, 58.0)
			# Let the water tile load and its shader pipeline finish before the shot.
			await _frames(8)
			_cam(eye, wp, 58.0)
			print("[look] water centre=(%.1f,%.2f,%.1f) size=(%.1f,%.1f,%.1f) area=%.0f visible=%s point=(%.1f,%.2f,%.1f)" % [wc.x, wc.y, wc.z, wsize.x, wsize.y, wsize.z, float(wbest["area"]), str(vp["ok"]), wp.x, wp.y, wp.z])
			await _look_shot(dir, pfx + "10_water.png", "water", perf_n, perf_all)
		else:
			print("[look] no water area found in the loaded corridor")
		session.rig.visible = true
		session.hud.visible = true
		session.minimap.visible = true

	print("[look] done")
	get_tree().quit(0)


# Map-first start and in-game download proof (OW_MAP_FIRST_PROOF=<dir>).
# Phase "cold" uses an empty data cache: map first, no launcher, Options and
# Key Commands work, PARTIAL search, START DRIVING downloads on the loading
# screen with a real growing file count, then builds and drives.
# Phase "warm" uses the same cache: rail cache import is fast, partial search
# is served from the station cache, and ring loading order is logged.
func _run_tile_proof(dir: String) -> void:
	DirAccess.make_dir_recursive_absolute(dir)
	var route_env := OS.get_environment("OW_TILE_PROOF_ROUTE").strip_edges()
	var coords_env := OS.get_environment("OW_TILE_PROOF_COORDS").strip_edges()
	var route_mode := route_env != "" or coords_env != ""
	var nwr_env := OS.get_environment("OW_NWR_ZIP").strip_edges()
	if nwr_env != "":
		store.settings["nwr_zip"] = nwr_env
	_ensure_env()
	_open_menu()
	await _frames(6)
	var phase := OS.get_environment("OW_PROOF_PHASE").strip_edges()
	var m = map_screen
	if m == null or not m.visible:
		print("[OW_TILE_PROOF] FAILED: the game did not start on the map screen")
		get_tree().quit(1)
		return
	var tw := Time.get_ticks_msec()
	while Time.get_ticks_msec() - tw < 180000:
		await get_tree().process_frame
		if m._rail_error != "":
			break
		if m._loaded_tiles.size() > 0 and m._map_tex != null and not m._paint_busy and not m._paint_wanted and not m._rail_loading:
			break
	await _wait_map_idle(m, 15.0)
	var pstate := ""
	if route_mode:
		if coords_env != "":
			var cp := coords_env.split("|")
			var ca := cp[0].split(",") if cp.size() >= 1 else PackedStringArray()
			var cb := cp[1].split(",") if cp.size() >= 2 else PackedStringArray()
			if ca.size() < 2 or cb.size() < 2:
				print("[OW_TILE_PROOF] FAILED: OW_TILE_PROOF_COORDS needs 'lat,lon|lat,lon'")
				get_tree().quit(1)
				return
			m._set_point("start", float(ca[0]), float(ca[1]))
			m._set_point("end", float(cb[0]), float(cb[1]))
			m._start["name"] = "start"
			m._end["name"] = "end"
			await _frames(4)
		else:
			var rp := route_env.split("|")
			var start_q := rp[0].strip_edges()
			var end_q := rp[1].strip_edges() if rp.size() >= 2 else ""
			if end_q == "":
				print("[OW_TILE_PROOF] FAILED: OW_TILE_PROOF_ROUTE needs 'Start|End'")
				get_tree().quit(1)
				return
			var sres: Dictionary = await _long_search_pick(m, start_q)
			if sres.is_empty():
				print("[OW_TILE_PROOF] FAILED: search for start '%s' returned no results" % start_q)
				get_tree().quit(1)
				return
			await _wait_map_idle(m, 10.0)
			await _click_at(_map_btn_center(m, "set_end"))
			await _frames(2)
			var eres: Dictionary = await _long_search_pick(m, end_q)
			if eres.is_empty():
				print("[OW_TILE_PROOF] FAILED: search for end '%s' returned no results" % end_q)
				get_tree().quit(1)
				return
		pstate = await _wait_map_preview(m, 300000.0)
	else:
		await _click_at(_map_btn_center(m, "shortcut", 0))
		pstate = await _wait_map_preview(m, 180000.0)
	await _wait_map_idle(m, 15.0)
	if pstate != "ready":
		print("[OW_TILE_PROOF] FAILED: route preview not ready (state=%s error='%s')" % [pstate, str(m._preview_error)])
		get_tree().quit(1)
		return
	if route_mode:
		print("[OW_TILE_PROOF] route start='%s' end='%s' len=%.0f m ways=%d" % [str(m._start.get("name", "")), str(m._end.get("name", "")), float(m._plan.get("length_m", 0.0)), int(m._plan.get("way_count", 0))])
	var t_click := Time.get_ticks_msec()
	await _click_at(_map_btn_center(m, "start_driving"))
	var t_loading_seen := Time.get_ticks_msec()
	var download_lines: Array = []
	var last_stage := ""
	var last_status := ""
	while session == null or world == null or path == null:
		await get_tree().process_frame
		if _load_state == "failed":
			break
		var ds: Dictionary = m.download_state()
		var sst := "%s %d/%d" % [str(ds.get("stage", "")), int(ds.get("done_count", 0)), int(ds.get("total", 0))]
		if sst != last_stage:
			last_stage = sst
			download_lines.append(sst)
		var ltxt := str(m._status)
		if ltxt != last_status:
			last_status = ltxt
		if Time.get_ticks_msec() - t_click > 1200000:
			break
	var t_drive := Time.get_ticks_msec()
	if session == null or world == null or path == null:
		print("[OW_TILE_PROOF] FAILED phase=%s not drivable state=%s note='%s' loading=%s dl=%s area=%s" % [phase, str(_load_state), str(_load_note), str((t_drive - t_loading_seen) / 1000.0), str(download_lines), str(m._corridor_area)])
		get_tree().quit(1)
		return
	var sm0: Dictionary = _tile_stream.summary() if _tile_stream != null else {}
	print("[OW_TILE_PROOF] drive_ready phase=%s t_to_drive=%.1f s loading_wait=%.1f s load_ms=%d area='%s' path_m=%.0f download=%s start_tiles=%d/%d route_tiles=%d fetches=%d cached=%d cache_limit_mb=%.0f cache_files=%d" % [
		phase, (t_drive - t_click) / 1000.0, (t_drive - t_loading_seen) / 1000.0, Time.get_ticks_msec() - t_click,
		str(_active_point.get("area", "")), path.length, str(download_lines), int(sm0.get("applied", 0)), int(sm0.get("total", 0)),
		int(sm0.get("total", 0)), int(sm0.get("network_fetches", 0)), int(sm0.get("cache_hits", 0)),
		float(sm0.get("cache_limit_mb", 0.0)), int(sm0.get("cache_files", 0))])
	await _save(dir, "tile_%s_ready.png" % phase)
	# Stream the rest while the train runs along the route (simulated at 45 m/s).
	var DT := 0.25 if route_mode else 1.0 / 30.0
	var first_s := float(world.route_first_s())
	var s_front := float(session.sim.get_s_front())
	var elapsed := 0.0
	var rss_max := 0.0
	var last_logged := -1
	var t_stream0 := Time.get_ticks_msec()
	# A long route is driven at a controlled speedup so worker fetches keep
	# ahead of the train; a warm run uses cached tiles and can go faster.
	var speedup := 12.0
	if phase == "warm":
		speedup = 80.0
	var se := OS.get_environment("OW_TILE_PROOF_SPEEDUP").strip_edges()
	if se != "":
		speedup = maxf(1.0, float(se))
	var max_elapsed := 600.0
	if route_mode:
		max_elapsed = path.length / 45.0 + 120.0
	var wall0 := Time.get_ticks_msec()
	while _tile_stream != null and elapsed < max_elapsed and ((route_mode and (not _tile_stream.is_done() or s_front < path.length - 20.0)) or (not route_mode and not _tile_stream.is_done())):
		elapsed += DT
		if s_front < path.length - 20.0:
			s_front = minf(path.length - 20.0, s_front + 45.0 * DT)
		var smp: Dictionary = path.sample(s_front)
		session.sim.set_s_front(s_front)
		session.sim.set_speed_mps(45.0 if s_front < path.length - 25.0 else 0.0)
		var s_world := s_front + first_s
		world.update_stream(s_world, false)
		_tile_stream.update(s_world, 45.0)
		session._place()
		session._update_camera()
		var ws: Dictionary = world.stream_stats()
		rss_max = maxf(rss_max, float(ws.get("rss_mb", 0.0)))
		var smc: Dictionary = _tile_stream.summary()
		if int(smc.get("applied", 0)) != last_logged:
			last_logged = int(smc.get("applied", 0))
			if _proof_tile_on():
				print("[OW_TILE_PROOF] progress phase=%s applied=%d/%d fetches=%d cached=%d jit=%d retries=%d s=%.0f/%.0f t=%.1f" % [
					phase, last_logged, int(smc.get("total", 0)), int(smc.get("network_fetches", 0)), int(smc.get("cache_hits", 0)),
					int(smc.get("jit_fetches", 0)), int(smc.get("retries", 0)), s_front, path.length, (Time.get_ticks_msec() - t_stream0) / 1000.0])
		if route_mode:
			var want_ms := elapsed * 1000.0 / speedup
			var got_ms := float(Time.get_ticks_msec() - wall0)
			OS.delay_msec(int(clampf(want_ms - got_ms, 1.0, 50.0)))
		else:
			OS.delay_msec(4)
	if route_mode and _tile_stream != null:
		# If the drive reached the far end just before the last tile finished,
		# wait a little for the remaining stream work (do not run dry at the end).
		var tw_done := Time.get_ticks_msec()
		var s_wait_end: float = path.length - 20.0 + first_s
		while not _tile_stream.is_done() and Time.get_ticks_msec() - tw_done < 180000:
			world.update_stream(s_wait_end, false)
			_tile_stream.update(s_wait_end, 0.0)
			var wsw: Dictionary = world.stream_stats()
			rss_max = maxf(rss_max, float(wsw.get("rss_mb", 0.0)))
			OS.delay_msec(10)
	if route_mode:
		# Let the far-end world tiles build and capture frames there.
		session.sim.set_s_front(path.length - 30.0)
		session.sim.set_speed_mps(0.0)
		session.set_camera_mode("cab")
		session.refresh_view()
		var s_world_end: float = path.length - 30.0 + first_s
		var tw_end := Time.get_ticks_msec()
		while Time.get_ticks_msec() - tw_end < 40000:
			world.update_stream(s_world_end, false)
			_tile_stream.update(s_world_end, 0.0)
			var ws2: Dictionary = world.stream_stats()
			if int(ws2.get("queued_count", 0)) == 0 and int(ws2.get("loaded_count", 0)) > 0:
				break
			OS.delay_msec(10)
		for i in range(12):
			await get_tree().process_frame
		session._place()
		session._update_camera()
		var ws_end: Dictionary = world.stream_stats()
		print("[OW_TILE_PROOF] far_end phase=%s s=%.0f/%.0f loaded=%s queued=%s loaded_mb=%.1f rss_mb=%.0f" % [
			phase, s_front, path.length, str(ws_end.get("tiles_loaded", [])), str(ws_end.get("tiles_queued", [])),
			float(ws_end.get("loaded_mb", 0.0)), float(ws_end.get("rss_mb", 0.0))])
		await _save(dir, "tile_%s_far_end_cab.png" % phase)
		session.set_camera_mode("chase")
		session.refresh_view()
		await _frames(8)
		await _save(dir, "tile_%s_far_end_chase.png" % phase)
	var smf: Dictionary = _tile_stream.summary() if _tile_stream != null else {}
	_tile_log_done(smf, "proof_" + phase)
	var ok_stream: bool = _tile_stream != null and _tile_stream.is_done()
	if route_mode:
		ok_stream = ok_stream and s_front >= path.length - 25.0 and int(smf.get("applied", 0)) >= int(smf.get("total", 0))
	if phase == "warm":
		ok_stream = ok_stream and int(smf.get("network_fetches", 0)) == 0
	else:
		ok_stream = ok_stream and int(smf.get("network_fetches", 0)) > 0
	print("[OW_TILE_PROOF] summary phase=%s route='%s' path_m=%.0f start_tiles=%d route_tiles=%d applied=%d fetches=%d cache_hits=%d jit_fetches=%d cache_bytes=%d cache_files=%d cache_evicted=%d cache_limit_mb=%.0f rss_max_mb=%.0f stream_s=%.1f -> %s" % [
		phase, route_env, path.length, int(smf.get("start", 0)), int(smf.get("total", 0)), int(smf.get("applied", 0)),
		int(smf.get("network_fetches", 0)), int(smf.get("cache_hits", 0)), int(smf.get("jit_fetches", 0)),
		int(smf.get("cache_bytes", 0)), int(smf.get("cache_files", 0)), int(smf.get("cache_evicted", 0)),
		float(smf.get("cache_limit_mb", 0.0)), rss_max, (Time.get_ticks_msec() - t_stream0) / 1000.0,
		"PASS" if ok_stream else "FAIL"])
	await _save(dir, "tile_%s_done.png" % phase)
	_stop_tile_stream()
	get_tree().quit(0 if ok_stream else 1)


func _run_map_first_proof(dir: String) -> void:
	DirAccess.make_dir_recursive_absolute(dir)
	_ensure_env()
	_open_menu()
	await _frames(6)
	var phase := OS.get_environment("OW_PROOF_PHASE").strip_edges()
	if phase == "":
		phase = "cold"
	var m = map_screen
	var active_screen := "map" if (m != null and m.visible and (menu == null or not menu.visible)) else "other"
	print("[OW_MAP_FIRST_PROOF] phase=%s active_screen=%s map_visible=%s launcher_visible=%s menu_hidden=%s" % [phase, active_screen, str(m != null and m.visible), str(menu != null and menu.visible), str(menu == null or not menu.visible)])
	if m == null or not m.visible or (menu != null and menu.visible):
		print("[OW_MAP_FIRST_PROOF] FAIL: startup screen is not the map (launcher visible=%s)" % str(menu != null and menu.visible))
		get_tree().quit(1)
		return
	await _wait_map_idle(m, 20.0)
	await _frames(2)
	await _save(dir, "map_first_start.png")
	# Buttons: Options, Key Commands and Quit are on the map.
	var opt_pos := _map_btn_center(m, "options")
	var keys_pos := _map_btn_center(m, "key_commands")
	var quit_pos := _map_btn_center(m, "quit")
	print("[OW_MAP_FIRST_PROOF] map_buttons options=%s key_commands=%s quit=%s" % [str(opt_pos.x > 0.0), str(keys_pos.x > 0.0), str(quit_pos.x > 0.0)])
	var buttons_ok := opt_pos.x > 0.0 and keys_pos.x > 0.0 and quit_pos.x > 0.0
	# Options opens from the map, with no launcher behind it.
	await _click_at(opt_pos)
	await _frames(4)
	var opt_ok: bool = menu != null and menu.visible and menu.options_only and menu._options_open
	print("[OW_MAP_FIRST_PROOF] options_open visible=%s options_only=%s options_open=%s launcher_drawn=%s" % [str(menu != null and menu.visible), str(menu != null and menu.options_only), str(menu != null and menu._options_open), str(menu != null and menu.visible and not menu.options_only)])
	await _save(dir, "map_first_options.png")
	await _press_key(KEY_ESCAPE)
	await _frames(4)
	var opt_closed: bool = m.visible and (menu == null or not menu.visible)
	print("[OW_MAP_FIRST_PROOF] options_close map_visible=%s options_visible=%s ok=%s" % [str(m.visible), str(menu != null and menu.visible), str(opt_closed)])
	# Key Commands opens from the map and closes with Esc.
	await _click_at(keys_pos)
	await _frames(4)
	var keys_ok: bool = _pause_menu != null and _pause_menu.visible and _pause_menu._mode == "help"
	print("[OW_MAP_FIRST_PROOF] key_commands_open visible=%s mode=%s has_text=%s" % [str(_pause_menu != null and _pause_menu.visible), str(_pause_menu._mode) if _pause_menu != null else "", str(_pause_menu != null and _pause_menu.CONTROLS_TEXT.length() > 100)])
	await _save(dir, "map_first_key_commands.png")
	await _press_key(KEY_ESCAPE)
	await _frames(4)
	var keys_closed: bool = _pause_menu == null or not _pause_menu.visible
	print("[OW_MAP_FIRST_PROOF] key_commands_close visible=%s ok=%s" % [str(_pause_menu != null and _pause_menu.visible), str(keys_closed)])
	print("[OW_MAP_FIRST_PROOF] map_open cache_source=%s cache_load_ms=%d map_open_ms=%d ways=%d stations=%d boxes=%d tiles_marked=%d" % [m._cache_source, int(m._cache_load_ms), int(m._map_open_ms), int(m._ow.rail_counts().get("ways", 0)), int(m._ow.rail_counts().get("stations", 0)), int(m._ow.rail_counts().get("boxes", 0)), m._loaded_tiles.size()])
	if phase == "warm":
		# Cached rail and stations: no tile rebuild needed.
		var cache_ok: bool = m._cache_source == "disk" and int(m._ow.rail_counts().get("ways", 0)) > 0 and int(m._ow.rail_counts().get("stations", 0)) > 0
		var rcpath: String = m._rail_cache_path()
		var rcsize := FileAccess.get_file_as_bytes(rcpath).size() if FileAccess.file_exists(rcpath) else 0
		print("[OW_MAP_FIRST_PROOF] cache_reuse ok=%s file=%s bytes=%d stations_indexed=%d load_ms=%d" % [str(cache_ok), rcpath, rcsize, m._stations.size(), int(m._cache_load_ms)])
		# Partial station name search, not only from the start of the name.
		var field_c: Vector2 = m._search_edit.position + m._search_edit.size * 0.5
		await _click_at(field_c)
		await _frames(2)
		await _type_keys("irling")
		await _frames(2)
		await _press_enter()
		var t_s := Time.get_ticks_msec()
		while m._search_results.is_empty() and m._search_error == "" and Time.get_ticks_msec() - t_s < 10000:
			await get_tree().process_frame
		await _frames(2)
		var names: Array = m._search_results.map(func(r): return str(r.get("name", "")))
		var partial_ok := false
		for nm in names:
			if str(nm).to_lower().find("stirling") >= 0:
				partial_ok = true
		print("[OW_MAP_FIRST_PROOF] partial_search query='irling' results=%d names=%s matched_stirling=%s error='%s'" % [names.size(), str(names), str(partial_ok), str(m._search_error)])
		await _save(dir, "map_first_partial_search.png")
		# Ring loading order: zoom out to a view that spans several tiles.
		m._focus_on(56.0, -3.5, 11.0)
		await get_tree().process_frame
		var t_r := Time.get_ticks_msec()
		while not m._rail_loading and Time.get_ticks_msec() - t_r < 3000:
			await get_tree().process_frame
		await _frames(3)
		var rings: Array = m._ring_log_order.duplicate()
		var ring_ok := rings.size() >= 2
		for i in range(1, rings.size()):
			if int(rings[i]) < int(rings[i - 1]):
				ring_ok = false
		var ring_set := {}
		for r in rings:
			ring_set[int(r)] = true
		if ring_set.size() < 2:
			ring_ok = false
		print("[OW_MAP_FIRST_PROOF] ring_order rings=%s distinct=%d nondecreasing=%s marker_visible=%s" % [str(rings), ring_set.size(), str(ring_ok), str(m._rail_loading)])
		await _frames(2)
		await _save(dir, "map_first_ring_marker.png")
		var ok := buttons_ok and opt_ok and opt_closed and keys_ok and keys_closed and cache_ok and partial_ok and ring_ok
		print("[OW_MAP_FIRST_PROOF] warm check buttons=%s options=%s/%s keys=%s/%s cache=%s search=%s ring=%s -> %s" % [str(buttons_ok), str(opt_ok), str(opt_closed), str(keys_ok), str(keys_closed), str(cache_ok), str(partial_ok), str(ring_ok), "PASS" if ok else "FAIL"])
		get_tree().quit(0 if ok else 1)
		return
	# ---- cold phase: empty cache, real download on the loading screen ----
	# Pick the default route shortcut (Stirling - Dunblane), wait for preview.
	await _click_at(_map_btn_center(m, "shortcut", 0))
	var pstate: String = await _wait_map_preview(m, 180000.0)
	await _wait_map_idle(m, 20.0)
	await _save(dir, "map_first_cold_route.png")
	var map_len := float(m._plan.get("length_m", 0.0))
	print("[OW_MAP_FIRST_PROOF] cold_route state=%s len=%.0f can_start=%s status='%s'" % [pstate, map_len, str(m._can_start()), str(m._status)])
	if pstate != "ready" or map_len < 100.0:
		print("[OW_MAP_FIRST_PROOF] FAIL: cold route preview not ready (state=%s error='%s')" % [pstate, str(m._preview_error)])
		get_tree().quit(1)
		return
	var t_click := Time.get_ticks_msec()
	await _click_at(_map_btn_center(m, "start_driving"))
	var t_l := Time.get_ticks_msec()
	while (_loading_layer == null or not _loading_layer.visible) and Time.get_ticks_msec() - t_l < 8000:
		await get_tree().process_frame
	await _frames(2)
	var loading_seen: bool = _loading_layer != null and _loading_layer.visible
	var title_seen := str(_loading_layer._title) if loading_seen else ""
	print("[OW_MAP_FIRST_PROOF] start_click loading_visible=%s title='%s' status='%s'" % [str(loading_seen), title_seen, _loading_layer.status_text() if loading_seen else ""])
	await _save(dir, "map_first_loading_start.png")
	var counts: Array = []
	var stages: Array = []
	var last_seen := ""
	var loading_captured_dl := false
	var t_wait := Time.get_ticks_msec()
	while (session == null or world == null or path == null) and _load_state != "failed" and Time.get_ticks_msec() - t_wait < 1200000:
		await get_tree().process_frame
		if _loading_layer != null and _loading_layer.visible:
			var stg := str(_loading_layer._stage)
			var dd := int(_loading_layer._steps_done)
			var tt := int(_loading_layer._steps_total)
			var line := "%s (%d / %d)" % [stg, dd, tt] if tt > 0 else stg
			if line != last_seen:
				last_seen = line
				if not stages.has(stg):
					stages.append(stg)
				if tt > 0 and stg.find("Downloading") >= 0:
					if not counts.has(dd):
						counts.append(dd)
					print("[OW_MAP_FIRST_PROOF] loading_progress status='%s' done=%d total=%d progress=%.2f t=%.1f s" % [line, dd, tt, float(_loading_layer._progress), (Time.get_ticks_msec() - t_click) / 1000.0])
					if not loading_captured_dl and dd > 0:
						loading_captured_dl = true
						await _save(dir, "map_first_loading_progress.png")
	if session == null or world == null or path == null:
		print("[OW_MAP_FIRST_PROOF] FAIL: cold START DRIVING did not finish (state=%s note='%s' status='%s' stages=%s counts=%s)" % [str(_load_state), str(_load_note), str(m._status), str(stages), str(counts)])
		get_tree().quit(1)
		return
	var grown := counts.size() >= 2
	print("[OW_MAP_FIRST_PROOF] cold_drive title='%s' loading_seen=%s download_stages=%s counts=%s grown=%s t_to_drive=%.1f s area='%s' path_m=%.0f" % [title_seen, str(loading_seen), str(stages), str(counts), str(grown), (Time.get_ticks_msec() - t_click) / 1000.0, str(_active_point.get("area", "")), path.length])
	await _save(dir, "map_first_driving_after_cold.png")
	var rcpath: String = m._rail_cache_path()
	var rcsize := FileAccess.get_file_as_bytes(rcpath).size() if FileAccess.file_exists(rcpath) else 0
	var cache_written := rcsize > 100 and FileAccess.file_exists(m._station_index_path())
	print("[OW_MAP_FIRST_PROOF] cache_written rail_file=%s bytes=%d station_index=%s stations_indexed=%d" % [rcpath, rcsize, str(FileAccess.file_exists(m._station_index_path())), m._stations.size()])
	var ok := buttons_ok and opt_ok and opt_closed and keys_ok and keys_closed and loading_seen and title_seen != "" and grown and cache_written
	print("[OW_MAP_FIRST_PROOF] cold check buttons=%s options=%s/%s keys=%s/%s loading=%s title=%s grown=%s cache=%s -> %s" % [str(buttons_ok), str(opt_ok), str(opt_closed), str(keys_ok), str(keys_closed), str(loading_seen), str(title_seen != ""), str(grown), str(cache_written), "PASS" if ok else "FAIL"])
	get_tree().quit(0 if ok else 1)
