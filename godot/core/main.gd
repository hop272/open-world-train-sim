extends Node3D
## Open World Train Sim - Godot 4 game entry scene.
##
## One project: the start menu (res://ui/start_menu.gd) picks a train and a real
## start point; TrackSource.build() loads the real line through the world core
## (OWWorld: OSM rail ways, roads, platforms, stations + Copernicus DEM) and the
## driving session (res://trains/scripts/train_session.gd) drives the train
## along those tracks with HUD, minimap, cab view and camera views.
##
## Keys after START DRIVING: W/S throttle, D/A brake, R reverser, Space horn,
## E emergency, H lights, C camera, 1 cab, 2 chase, 3 side, F12 hide HUD.
##
## Proof run (saves PNG frames and quits):
##   OW_CACHE=<cache> OW_GAME_SHOTS=<dir> godot --path godot
## takes the start menu, the HST 43159 exterior and cab view with HUD and
## minimap on the real line at Stirling, a level crossing deck and a station
## name board, and the junctions of the Tübingen yard.

const TrainEnv = preload("res://trains/scripts/train_env.gd")
const TrackSource = preload("res://trains/scripts/track_source.gd")

var core
var session
var path
var world: Node3D
var menu
var _menu_layer: CanvasLayer
var _env_done := false
var _proof_cam: Camera3D
var _active_point := {}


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
	var shots := OS.get_environment("OW_GAME_SHOTS")
	if shots != "":
		await _run_proof(shots)
	else:
		_ensure_env()
		_open_menu()


# ---------------------------------------------------------------- environment --
func _ensure_env() -> void:
	if not _env_done:
		TrainEnv.install(self)
		_env_done = true


func _texture(name: String) -> ImageTexture:
	var p := "res://core/textures/%s.png" % name
	var img := Image.load_from_file(ProjectSettings.globalize_path(p))
	if img == null:
		return null
	return ImageTexture.create_from_image(img)


func _ground_material() -> ShaderMaterial:
	var gm := ShaderMaterial.new()
	gm.shader = load("res://core/ground.gdshader")
	gm.set_shader_parameter("grass_tex", _texture("grass"))
	gm.set_shader_parameter("rock_tex", _texture("rock"))
	gm.set_shader_parameter("soil_tex", _texture("soil"))
	gm.set_shader_parameter("tint", Color(0.98, 1.04, 0.92))
	return gm


# The track materials come from TrainEnv (TrackSource._dress_world). The world
# ground keeps the grass/soil/rock shader so cut and fill slopes show rock.
func _lineside_material(brightness: float, roughness_value: float) -> StandardMaterial3D:
	var m := StandardMaterial3D.new()
	m.vertex_color_use_as_albedo = true
	m.vertex_color_is_srgb = true
	m.albedo_color = Color(brightness, brightness, brightness)
	m.roughness = roughness_value
	m.metallic = 0.0
	m.metallic_specular = 0.25
	m.cull_mode = BaseMaterial3D.CULL_DISABLED
	m.texture_filter = BaseMaterial3D.TEXTURE_FILTER_LINEAR_WITH_MIPMAPS_ANISOTROPIC
	return m


func _steel_material(col: Color, rough: float, metal: float) -> StandardMaterial3D:
	var m := StandardMaterial3D.new()
	m.albedo_color = col
	m.roughness = rough
	m.metallic = metal
	m.cull_mode = BaseMaterial3D.CULL_DISABLED
	return m


# The track materials come from TrainEnv (TrackSource._dress_world). The world
# ground keeps the grass/soil/rock shader so cut and fill slopes show rock.
# Lineside meshes (road, deck, platform, board, ...) use a two-sided vertex
# colour shader; rails and steel use a duller steel so they do not mirror the
# whole blue sky.
func _dress_world(w: Node3D) -> void:
	if w == null:
		return
	var g := w.get_node_or_null("Ground")
	if g != null:
		g.material_override = _ground_material()
	var road_mat := _lineside_material(1.0, 0.95)
	var deck_mat := _lineside_material(1.0, 0.92)
	var plat_mat := _lineside_material(0.95, 0.9)
	var white_mat := _lineside_material(1.0, 0.85)
	var bridge_mat := _lineside_material(1.05, 0.85)
	# Scenery (lineside items from OSM): buildings and structures are matte, foliage
	# almost chalky, water glossy so it picks up the sky, steel work and signals dull.
	var sc_bld := _lineside_material(0.95, 0.9)
	var sc_sig := _lineside_material(1.0, 0.65)
	var sc_tree := _lineside_material(0.95, 0.95)
	var sc_bush := _lineside_material(0.95, 0.95)
	var sc_bar := _lineside_material(0.95, 0.8)
	var sc_water := _lineside_material(1.0, 0.22)
	sc_water.metallic_specular = 0.55
	var sc_road := _lineside_material(1.0, 0.95)
	var sc_struct := _lineside_material(0.95, 0.9)
	var mats := {
		"RoadApproaches": road_mat, "RoadRamps": road_mat, "CrossingDecks": deck_mat,
		"Platforms": plat_mat, "SafetyLines": white_mat, "StationBoards": white_mat,
		"Footbridges": bridge_mat, "Subways": bridge_mat,
		"SceneryBuildings": sc_bld, "ScenerySignals": sc_sig, "SceneryTrees": sc_tree,
		"SceneryBushes": sc_bush, "SceneryBarriers": sc_bar, "SceneryWater": sc_water,
		"SceneryRoads": sc_road, "SceneryStructures": sc_struct,
	}
	for nm in mats.keys():
		var mi := w.get_node_or_null(nm)
		if mi != null:
			mi.material_override = mats[nm]
	var rail := w.get_node_or_null("Rails")
	if rail != null:
		rail.material_override = _steel_material(Color(0.46, 0.44, 0.42), 0.42, 0.55)
	var steel := w.get_node_or_null("Steel")
	if steel != null:
		steel.material_override = _steel_material(Color(0.40, 0.40, 0.42), 0.5, 0.5)
	var buf := w.get_node_or_null("Buffers")
	if buf != null:
		buf.material_override = _steel_material(Color(0.62, 0.07, 0.05), 0.6, 0.1)


# ---------------------------------------------------------------- menu + drive --
func _open_menu() -> void:
	if _menu_layer == null:
		_menu_layer = CanvasLayer.new()
		_menu_layer.layer = 20
		add_child(_menu_layer)
		menu = load("res://ui/start_menu.gd").new()
		_menu_layer.add_child(menu)
		menu.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
		menu.setup(core, TrackSource.all_points())
		menu.start_requested.connect(_on_start_requested)
		menu.back_requested.connect(_on_back_requested)
	_menu_layer.visible = true


func _on_back_requested() -> void:
	if session == null:
		get_tree().quit()
		return
	_stop_drive()
	_open_menu()


func _stop_drive() -> void:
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
	if _menu_layer != null:
		_menu_layer.visible = false
	_stop_drive()
	var t0 := Time.get_ticks_msec()
	var res: Dictionary = TrackSource.build(self, point)
	var build_ms := Time.get_ticks_msec() - t0
	world = res.get("world")
	path = res.get("path", null)
	_active_point = point
	var note := str(res.get("note", ""))
	if note != "":
		print("[game] ", note)
	if world == null or path == null:
		print("[game] could not build %s: %s" % [str(point.get("name", "")), note])
		if _menu_layer != null:
			_menu_layer.visible = true
		return
	if world != null:
		_dress_world(world)
		var st: Dictionary = world.stats()
		print("[game] world built in %d ms (%s): route %.0f m, tracks %.0f m, crossings=%d stations=%d platforms=%d boards=%d frogs=%d buffers=%d" % [
			build_ms, str(point.get("name", "")), float(st.get("routes_last_s", 0.0)) - float(st.get("routes_first_s", 0.0)),
			float(st.get("track_len", 0.0)), int(st.get("crossings", 0)), int(st.get("stations", 0)),
			int(st.get("platforms", 0)), int(st.get("station_boards", 0)), int(st.get("frogs", 0)), int(st.get("buffer_stops", 0))])
		print("[game] stats=", JSON.stringify(st))
		var ln := str(world.lineside_note())
		if ln != "":
			print("[game] lineside:\n", ln)
	session = load("res://trains/scripts/train_session.gd").new()
	add_child(session)
	session.setup(core, train_index, path)
	session.set_camera_mode("chase")
	var sf: float = minf(path.length - 15.0, session.sim.consist_length() + 25.0)
	session.sim.set_s_front(sf)
	session.sim.set_speed_mps(0.0)
	session.input_enabled = true
	session.lights_on = true
	session.refresh_view()
	print("[game] drive: %s on %s; path %.0f m; real world=%s" % [str(session.info["name"]), str(point.get("name", "")), path.length, str(world != null)])


func _find_point(id: String) -> Dictionary:
	for p in TrackSource.all_points():
		if str(p.get("id", "")) == id:
			return p
	# Hidden debug points (OW_DEBUG_POINT=<area>): never listed in the menu.
	for p in TrackSource.debug_points():
		if str(p.get("id", "")) == id:
			return p
	return {}


# ---------------------------------------------------------------- proof -------
func _freeze() -> void:
	if session != null:
		session.set_process(false)
		session.input_enabled = false


func _frames(n: int) -> void:
	for i in range(n):
		await get_tree().process_frame


func _save(dir: String, fname: String) -> void:
	for i in range(3):
		await get_tree().process_frame
	await RenderingServer.frame_post_draw
	var img: Image = get_viewport().get_texture().get_image()
	if img.get_width() != 1280 or img.get_height() != 720:
		img.resize(1280, 720, Image.INTERPOLATE_LANCZOS)
	img.save_png(dir.path_join(fname))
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

	# Flow check through the menu signal: the default real pin (Stirling - Dunblane).
	menu.start_requested.emit(1, "stirling_dunblane")
	await _frames(2)
	if session == null or world == null or path == null:
		print("[proof] FAILED: START on the real pin did not open a real driving session")
		get_tree().quit(1)
		return
	print("[proof] menu START (real pin): train=%s number=%s real_world=%s path=%.0f m" % [str(session.info["name"]), str(session.info["number"]), str(world != null), path.length])

	# Real line proof run: the full Stirling corridor on the HST 43159.
	menu.start_requested.emit(1, "scenario_stirling")
	await _frames(2)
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

	# ---- Drive test: throttle then brake (simulated), report speed and distance ----
	session.set_camera_mode("cab")
	session.sim.set_s_front(st_path_s + 40.0)
	session.sim.set_speed_mps(0.0)
	session.sim.set_throttle(0)
	session.sim.set_brake(0)
	session.sim.set_reverser(0)
	session.simulate(2.0)
	var s0: float = session.sim.get_s_front()
	session.sim.set_throttle(6)
	session.simulate(40.0)
	var s1: float = session.sim.get_s_front()
	var v1: float = session.sim.speed_kmh()
	session.refresh_view()
	await _save(dir, "05_hst_43159_cab_hud_minimap.png")
	session.sim.set_throttle(0)
	session.sim.set_brake(3)
	var vb0: float = session.sim.speed_kmh()
	session.simulate(18.0)
	var s2: float = session.sim.get_s_front()
	var v2: float = session.sim.speed_kmh()
	print("[proof] drive HST: throttle 6 for 40 s: speed %.1f km/h, distance %.1f m (s %.1f -> %.1f); brake 3 for 18 s: speed %.1f -> %.1f km/h, distance %.1f m; clock %.0f s; next_limit=%s" % [
		v1, s1 - s0, s0, s1, vb0, v2, s2 - s1, float(session.clock_s), str(session._next_limit_ahead(s2, path.speed_limit_for(s2, session.sim.consist_length())))])
	session.sim.set_brake(5)
	session.simulate(25.0)
	print("[proof] drive HST: after brake 5 for 25 s: speed %.1f km/h, s=%.1f m" % [session.sim.speed_kmh(), session.sim.get_s_front()])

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
	# railway bridge / viaduct and any tunnel portal in reach.
	var sinf: Dictionary = world.scenery_info()
	var cnt_keys := ["buildings_osm", "buildings_placed", "buildings_flat", "buildings_pitched",
		"buildings_skipped_track", "buildings_skipped_road", "buildings_skipped_bounds",
		"signals_osm", "signals_placed", "masts_osm", "masts_placed", "masts_synthetic", "mast_wire_spans",
		"trees_osm", "trees_placed", "trees_woodland", "trees_lineside",
		"bushes_placed", "bushes_hedge", "bushes_scrub", "bushes_woodland", "bushes_lineside", "bushes_field",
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

	# 15: station area from the air: platforms, town, roads, trees, masts, signals.
	_cam(world.rail_point(plat_s_w - 70.0, 105.0, 52.0), world.rail_point(plat_s_w + 35.0, 0.0, 2.0), 60.0)
	await _save(dir, "15_scenery_station_area.png")
	# 16: the yard and station throat.
	_cam(world.rail_point(plat_s_w + 150.0, -80.0, 44.0), world.rail_point(plat_s_w + 215.0, 0.0, 1.0), 60.0)
	await _save(dir, "16_scenery_yard.png")

	# 17/18: a real signal beside the line: cab approach and outside view.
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
		print("[proof] 17/18 signal at world route s=%.1f pos=(%.1f,%.2f,%.1f) of %d placed" % [ss + first_s, spos.x, spos.y, spos.z, marks.size()])
		session.rig.visible = true
		session.hud.visible = true
		session.minimap.visible = true
		session.set_camera_mode("cab")
		session.sim.set_throttle(0)
		session.sim.set_brake(0)
		session.sim.set_s_front(ss - 32.0)
		session.sim.set_speed_mps(0.0)
		session.refresh_view()
		await _save(dir, "17_scenery_signal_cab.png")
		session.rig.visible = false
		session.hud.visible = false
		session.minimap.visible = false
		_cam(world.rail_point(ss + first_s + 15.0, -7.5, 2.6), Vector3(spos.x, spos.y + 3.2, spos.z), 52.0)
		await _save(dir, "18_scenery_signal_outside.png")

	# 19: a substantial building close to the line (tallest within 200 m of the station).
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
			await _save(dir, "19_scenery_buildings.png")
			print("[proof] 19 building at world route s=%.1f pos=(%.1f,%.2f,%.1f) eaves=%.1f of %d placed" % [bw, bpos.x, bpos.y, bpos.z, bpos.y, bmarks.size()])

	# 20: railway bridge / viaduct, 21/22: tunnel portals if the corridor has any.
	var spans: Array = sinf.get("spans", [])
	for spn in spans:
		if str(spn.get("kind", "")) == "bridge":
			var b0: float = float(spn["s0"])
			var b1: float = float(spn["s1"])
			var bmid: float = 0.5 * (b0 + b1)
			_cam(world.rail_point(bmid - 26.0, 46.0, 7.0), world.rail_point(bmid, 0.0, -2.5), 60.0)
			await _save(dir, "20_scenery_bridge.png")
			print("[proof] 20 railway bridge at world s=%.1f..%.1f" % [b0, b1])
			break
	for spn in spans:
		if str(spn.get("kind", "")) == "tunnel":
			var t0: float = float(spn["s0"])
			var t1: float = float(spn["s1"])
			_cam(world.rail_point(t0 - 36.0, 26.0, 6.0), world.rail_point(t0 + 6.0, 0.0, 2.6), 58.0)
			await _save(dir, "21_tunnel_portal.png")
			_cam(world.rail_point(t0 + 20.0, -1.6, 2.2), world.rail_point(t0 - 12.0, 0.8, 3.0), 62.0)
			await _save(dir, "22_tunnel_inside_out.png")
			_cam(world.rail_point(t1 + 36.0, -26.0, 6.0), world.rail_point(t1 - 6.0, 0.0, 2.6), 58.0)
			await _save(dir, "23_tunnel_portal_far.png")
			print("[proof] 21-23 tunnel at world s=%.1f..%.1f" % [t0, t1])
			break


	# ---- Junctions and yard: hidden debug point (OW_DEBUG_POINT=tuebingen) ----
	var dbg_pts := TrackSource.debug_points()
	print("[proof] hidden debug points active: %s" % str(dbg_pts.map(func(p): return p["id"])))
	if not dbg_pts.is_empty():
		menu.start_requested.emit(1, "scenario_tuebingen")
		await _frames(2)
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
