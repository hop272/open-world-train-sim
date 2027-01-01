extends RefCounted
# Building proof (OW_BUILDING_PROOF=<dir>, OW_NWR_ZIP=<zip>,
# OW_BUILDING_ROUTE=short|long). Builds the route from map data, saves frames
# from the cab eye and from above at the towns, and prints building counts,
# triangles, build time and peak RSS. Delete the folder after use.

var failed := false
var dir := ""
var shots := 0
var peak_rss := 0.0

const TOWN_FRAC := {"bridge of allan": 0.55}

const ROUTES := {
	"short": {
		"name": "Stirling - Dunblane",
		"start": {"picked_lat": 56.11965, "picked_lon": -3.9343, "snapped_lat": 56.11965, "snapped_lon": -3.9343, "name": "Stirling", "snap_m": NAN},
		"end": {"picked_lat": 56.18584, "picked_lon": -3.96571, "snapped_lat": 56.18584, "snapped_lon": -3.96571, "name": "Dunblane", "snap_m": NAN},
		"towns": ["Stirling", "Bridge of Allan", "Dunblane"],
	},
	"long": {
		"name": "Perth - Stirling",
		"start": {"picked_lat": 56.3920, "picked_lon": -3.4345, "snapped_lat": 56.3920, "snapped_lon": -3.4345, "name": "Perth", "snap_m": NAN},
		"end": {"picked_lat": 56.11965, "picked_lon": -3.9343, "snapped_lat": 56.11965, "snapped_lon": -3.9343, "name": "Stirling", "snap_m": NAN},
		"towns": ["Perth"],
	},
}


func _fail(note: String) -> void:
	failed = true
	print("[BUILDING_PROOF] FAIL: %s" % note)


func _rss_mb() -> float:
	var f := FileAccess.open("/proc/self/status", FileAccess.READ)
	if f == null:
		return 0.0
	var rss := 0.0
	while not f.eof_reached():
		var l := f.get_line()
		if l.begins_with("VmRSS:") or l.begins_with("VmHWM:"):
			var parts := l.split(" ", false)
			if parts.size() >= 2:
				var v := float(parts[1]) / 1024.0
				if l.begins_with("VmHWM:"):
					peak_rss = maxf(peak_rss, v)
				else:
					rss = v
	peak_rss = maxf(peak_rss, rss)
	return rss


func _shot(host, fname: String) -> void:
	# Render only for the frame we capture; the software renderer is far too
	# slow to draw while tiles load and stream.
	RenderingServer.set_render_loop_enabled(true)
	await host.get_tree().process_frame
	await RenderingServer.frame_post_draw
	var img: Image = host.get_viewport().get_texture().get_image()
	if img.get_width() != 1280 or img.get_height() != 720:
		img.resize(1280, 720, Image.INTERPOLATE_LANCZOS)
	img.save_png(dir.path_join(fname))
	RenderingServer.set_render_loop_enabled(false)
	shots += 1


func _view(host, name: String, eye: Vector3, look: Vector3, fov: float) -> void:
	host._cam(eye, look, fov)
	var t0 := Time.get_ticks_msec()
	await _shot(host, name + ".png")
	print("[BUILDING_PROOF] view=%s shot_ms=%d eye=(%.1f,%.1f,%.1f) look=(%.1f,%.1f,%.1f) rss_mb=%.0f" % [name, Time.get_ticks_msec() - t0, eye.x, eye.y, eye.z, look.x, look.y, look.z, _rss_mb()])


func _measure_line(world, tag: String, elapsed_ms: float) -> void:
	var ws: Dictionary = world.scenery_info()
	var st: Dictionary = world.stream_stats()
	print("[BUILDING_PROOF] measure %s: buildings=%d flat=%d pitched=%d lod_full=%d lod_mid=%d lod_far=%d street=%d skip_track=%d skip_road=%d skip_platform=%d skip_water=%d skip_broken=%d building_tris=%d scenery_tris=%d tiles_built=%d build_elapsed_ms=%.0f initial_load_ms=%.0f peak_rss_mb=%.0f rss_mb=%.0f" % [
		tag,
		int(ws.get("buildings_placed", 0)), int(ws.get("buildings_flat", 0)), int(ws.get("buildings_pitched", 0)),
		int(ws.get("buildings_lod_full", 0)), int(ws.get("buildings_lod_mid", 0)), int(ws.get("buildings_lod_far", 0)),
		int(ws.get("buildings_street_facing", 0)),
		int(ws.get("buildings_skipped_track", 0)), int(ws.get("buildings_skipped_road", 0)),
		int(ws.get("buildings_skipped_platform", 0)), int(ws.get("buildings_skipped_water", 0)),
		int(ws.get("buildings_skipped_broken", 0)),
		int(ws.get("building_tris", ws.get("scenery_building_tris", 0))), int(ws.get("scenery_tris", 0)),
		int(st.get("tiles_built_total", 0)), elapsed_ms, float(st.get("initial_load_ms", 0.0)),
		_rss_mb(), float(st.get("rss_mb", 0.0))])


func _hide_veg(world) -> void:
	for tile in world.get_children():
		for ch in tile.get_children():
			var nm := str(ch.name)
			if nm.begins_with("SceneryGrass") or nm.begins_with("SceneryBushes") or nm.begins_with("SceneryTrees"):
				ch.visible = false


# The route tile stream fetches OSM map data lazily while driving. Fetch and
# apply every route tile once before the proof walk so the whole long route is
# measured with real map data (the cache keeps the tiles for later runs).
func _prefetch_osm(host, world, last_s: float) -> void:
	var ts = host._tile_stream
	if ts == null:
		return
	var t0 := Time.get_ticks_msec()
	var s := 0.0
	var last_log := 0
	while s <= last_s + 2600.0:
		var s_use: float = minf(s, last_s)
		var tw := Time.get_ticks_msec()
		while Time.get_ticks_msec() - tw < 240000:
			ts.update(s_use, 40.0)
			await host.get_tree().process_frame
			var need := false
			for i in range(ts.chunks.size()):
				var ch: Dictionary = ts.chunks[i]
				if float(ch["s0"]) <= s_use + 2600.0 and str(ts.states[i]) != "applied":
					need = true
					break
			if not need and int(world.osm_tiles_pending()) == 0:
				break
		if int(s / 2500.0) > last_log:
			last_log = int(s / 2500.0)
			var sm0: Dictionary = ts.summary()
			print("[BUILDING_PROOF] osm prefetch s=%.0f applied=%d/%d fetch=%d cache=%d rss_mb=%.0f" % [s_use, int(sm0.get("applied", 0)), int(sm0.get("total", 0)), int(sm0.get("network_fetches", 0)), int(sm0.get("cache_hits", 0)), _rss_mb()])
		s += 2500.0
	# Let the world data thread apply the last queued tiles.
	var tw2 := Time.get_ticks_msec()
	while int(world.osm_tiles_pending()) > 0 and Time.get_ticks_msec() - tw2 < 120000:
		await host.get_tree().process_frame
	var sm: Dictionary = ts.summary()
	print("[BUILDING_PROOF] osm ready in %.1f s: applied=%d/%d fetch=%d cache=%d failed=%d rss_mb=%.0f" % [(Time.get_ticks_msec() - t0) / 1000.0, int(sm.get("applied", 0)), int(sm.get("total", 0)), int(sm.get("network_fetches", 0)), int(sm.get("cache_hits", 0)), int(sm.get("failed_waiting", 0)), _rss_mb()])


func _stream_to(host, world, session, sim_s: float) -> void:
	session.sim.set_s_front(clampf(sim_s, 20.0, float(world.route_last_s()) - 40.0))
	session.sim.set_speed_mps(0.0)
	session.refresh_view()
	var first_s: float = float(world.route_first_s())
	var quiet := 0
	for i in range(6000):
		world.update_stream(float(session.sim.get_s_front()) + first_s, false)
		await host.get_tree().process_frame
		_rss_mb()
		var st: Dictionary = world.stream_stats()
		if int(st.get("queued_count", 1)) == 0 and int(st.get("integrating_count", 1)) == 0 and int(st.get("loaded_count", 0)) > 0:
			quiet += 1
			if quiet >= 4:
				break
		else:
			quiet = 0
	var st2: Dictionary = world.stream_stats()
	print("[BUILDING_PROOF] stream s=%.0f loaded=%d queued=%d building=%d integrating=%d" % [sim_s, int(st2.get("loaded_count", 0)), int(st2.get("queued_count", 0)), int(st2.get("building_count", 0)), int(st2.get("integrating_count", 0))])
	_hide_veg(world)

func _pick_eye(cen: Vector3, radius: float, height: float, marks: Array) -> Vector3:
	var best := cen + Vector3(radius, height, 0.0)
	var best_cl := -1.0
	for k in range(16):
		var ang: float = TAU * float(k) / 16.0
		var cand: Vector3 = cen + Vector3(cos(ang), 0.0, sin(ang)) * radius
		var cl := 1.0e9
		for bm in marks:
			var bp: Vector3 = bm if bm is Vector3 else Vector3(float(bm.get("x", 0.0)), float(bm.get("y", 0.0)), float(bm.get("z", 0.0)))
			cl = minf(cl, Vector2(cand.x - bp.x, cand.z - bp.z).length())
		if cl > best_cl:
			best_cl = cl
			best = cand + Vector3(0.0, height, 0.0)
	return best


func run(host, out_dir: String) -> void:
	dir = out_dir
	DirAccess.make_dir_recursive_absolute(dir)
	var zip := OS.get_environment("OW_NWR_ZIP").strip_edges()
	if zip == "" or not FileAccess.file_exists(zip):
		_fail("OW_NWR_ZIP is not set or missing: '%s'" % zip)
		host.get_tree().quit(1)
		return
	var route_key := OS.get_environment("OW_BUILDING_ROUTE").strip_edges().to_lower()
	if route_key == "":
		route_key = "short"
	if not ROUTES.has(route_key):
		_fail("unknown OW_BUILDING_ROUTE '%s'" % route_key)
		host.get_tree().quit(1)
		return
	var route: Dictionary = ROUTES[route_key]
	RenderingServer.set_render_loop_enabled(false)
	host._ensure_env()
	host._open_menu()
	await host._frames(3)
	var store = host.store
	if store != null:
		store.settings["ow_time_mode"] = "Fixed"
		store.settings["ow_fixed_hour"] = 12.0
		store.settings["time_of_day"] = 12.0
		store.settings["ow_weather_mode"] = "Preset"
		store.settings["ow_weather_preset"] = "clear"
		store.settings["weather"] = "Clear"
		store.settings["quality"] = "Low"
		store.settings["fsr"] = false
		store.settings["sharpen"] = false
		store.settings["motion_blur"] = false
		store.settings["film_look"] = false
		store.settings["light_shafts"] = false
		store.settings["particles"] = "Off"
		host._on_options_changed()
		if host.conditions != null:
			host.conditions.sync_weather(0.0)
			host.conditions._blend = 1.0
			if not host.conditions._to.is_empty():
				host.conditions.shown = host.conditions._to.duplicate(true)
				host.conditions.weather_state = host.conditions.shown
	var menu = host.menu
	var m = host.map_screen
	if menu == null or store == null or m == null:
		_fail("menu, store or map screen missing")
		host.get_tree().quit(1)
		return
	var r1: Dictionary = menu.nwr_import_zip(zip)
	print("[BUILDING_PROOF] route=%s import ok=%s links=%d nodes=%d" % [str(route["name"]), str(r1.get("ok", false)), int(r1.get("links", 0)), int(r1.get("nodes", 0))])
	if host._menu_layer != null:
		host._menu_layer.visible = true
	if menu != null:
		menu.visible = false
	m.visible = true
	m.queue_redraw()
	await host._frames(4)
	store.settings["map_source"] = "NWR only"
	store.settings["nwr_zip"] = zip
	m._plan = {}
	m._plan_pending = false
	m._preview_state = ""
	m._preview_error = ""
	m._start = (route["start"] as Dictionary).duplicate(true)
	m._end = (route["end"] as Dictionary).duplicate(true)
	m._start_preview()
	var t0 := Time.get_ticks_msec()
	while Time.get_ticks_msec() - t0 < 150000:
		await host.get_tree().process_frame
		if m._preview_state == "ready" or m._preview_state == "failed":
			break
	m.queue_redraw()
	await host._frames(4)
	if m._preview_state != "ready" or m._plan.is_empty():
		_fail("no map plan (state=%s error='%s')" % [str(m._preview_state), str(m._preview_error)])
		host.get_tree().quit(1)
		return
	print("[BUILDING_PROOF] plan ready in %d ms" % (Time.get_ticks_msec() - t0))
	var t_drive := Time.get_ticks_msec()
	m._on_start_driving()
	var ready: bool = await host._wait_drive_ready(600.0)
	var load_ms := float(Time.get_ticks_msec() - t_drive)
	if not ready or host.session == null or host.world == null or host.path == null:
		_fail("no driving session (note='%s')" % str(host._load_note))
		host.get_tree().quit(1)
		return
	host._freeze()
	await host._frames(4)
	var session = host.session
	var world = host.world
	var path = host.path
	if session.rig != null:
		session.rig.visible = false
	if session.hud != null:
		session.hud.visible = false
	if session.minimap != null:
		session.minimap.visible = false
	if host._fx != null:
		host._fx.set_process(false)
		host._fx.visible = false
	if host._tile_label != null:
		host._tile_label.visible = false
	# Proof frames: keep the sun and sky, turn off the shadow pass (software
	# renderer speed), and hide dense grass/bush cards so the town is clear.
	for k in host._env_nodes.keys():
		var nd = host._env_nodes[k]
		if nd is DirectionalLight3D:
			(nd as DirectionalLight3D).shadow_enabled = false

	for tile in world.get_children():
		for ch in tile.get_children():
			var nm := str(ch.name)
			if nm.begins_with("SceneryGrass") or nm.begins_with("SceneryBushes") or nm.begins_with("SceneryTrees"):
				ch.visible = false
	var inf: Dictionary = world.lineside_info()
	var ws: Dictionary = world.scenery_info()
	await _prefetch_osm(host, world, float(world.route_last_s()))
	inf = world.lineside_info()
	ws = world.scenery_info()
	var bmarks: Array = ws.get("building_marks", [])
	print("[BUILDING_PROOF] world route=%s path_len=%.0f buildings=%d building_tris=%d rss_mb=%.0f" % [
		str(route["name"]), path.length, bmarks.size(),
		int(ws.get("building_tris", ws.get("scenery_building_tris", 0))), _rss_mb()])
	var stations: Array = inf.get("stations", [])
	var first_s: float = float(world.route_first_s())
	var last_s: float = float(world.route_last_s())
	for wname in route["towns"]:
		var st: Dictionary = {}
		for stn in stations:
			if str(stn.get("name", "")).to_lower().find(str(wname).to_lower()) >= 0:
				st = stn
				break
		var lname: String = str(wname).to_lower()
		var at_start: bool = lname == str(route["start"]["name"]).to_lower()
		var at_end: bool = lname == str(route["end"]["name"]).to_lower()
		var used_s := -1.0
		if st.is_empty():
			if at_start or at_end:
				used_s = 45.0 if at_start else last_s - 45.0
				var pp: Vector3 = world.rail_point(used_s, 0.0, 0.0)
				st = {"x": pp.x, "y": pp.y, "z": pp.z}
			elif TOWN_FRAC.has(lname):
				used_s = clampf(last_s * float(TOWN_FRAC[lname]), 30.0, last_s - 60.0)
				var pp2: Vector3 = world.rail_point(used_s, 0.0, 0.0)
				st = {"x": pp2.x, "y": pp2.y, "z": pp2.z}
			else:
				print("[BUILDING_PROOF] station not found: %s" % str(wname))
				continue
		var stw := Vector3(float(st["x"]), float(st["y"]), float(st["z"]))
		var st_s: float = host._path_s_near(stw.x, stw.z) if used_s < 0.0 else used_s
		if used_s < 0.0 and str(st.get("name", "")) == "":
			st_s = 45.0 if at_start else last_s - 45.0
		var tag: String = str(wname).to_lower().replace(" ", "_")
		await _stream_to(host, world, session, st_s)
		ws = world.scenery_info()
		bmarks = ws.get("building_marks", [])
		# Town buildings near this station (leave out the station itself).
		var near: Array = []
		for bm in bmarks:
			var bp := Vector3(float(bm.get("x", 0.0)), float(bm.get("y", 0.0)), float(bm.get("z", 0.0)))
			var dd: float = bp.distance_to(stw)
			if dd > 45.0 and dd < 300.0:
				near.append(bp)
		if near.is_empty():
			near.append(stw)
		var cen := Vector3.ZERO
		for bp in near:
			cen += bp
		cen /= float(near.size())
		var gcen: float = float(world.ground_height(cen.x, cen.z))
		cen.y = gcen
		# Cab eye: driver's eye on the line looking toward the town.
		var cab_s: float = clampf(st_s - 140.0, 30.0, last_s - 60.0)
		var eye_c: Vector3 = world.rail_point(cab_s, 0.0, 2.9)
		var look_c: Vector3 = world.rail_point(minf(st_s + 45.0, last_s - 10.0), 0.0, 2.6)
		await _view(host, "cab_close_%s" % tag, eye_c, look_c, 62.0)
		# Cab eye from middle distance along the line. At a route-end station the
		# approach can be in a tunnel or cutting, so look back from the far end.
		var eye_m: Vector3
		var look_m: Vector3
		if at_end and last_s - st_s > 200.0:
			eye_m = world.rail_point(maxf(30.0, last_s - 25.0), 0.0, 2.9)
			look_m = world.rail_point(maxf(30.0, st_s - 15.0), 0.0, 3.2)
		else:
			var mid_s: float = clampf(st_s - 240.0, 30.0, last_s - 60.0)
			eye_m = world.rail_point(mid_s, 0.0, 2.9)
			var gm: float = float(world.ground_height(eye_m.x, eye_m.z))
			if eye_m.y < gm + 1.5:
				eye_m.y = gm + 4.0
			look_m = world.rail_point(minf(st_s + 40.0, last_s - 10.0), 0.0, 3.5)
		await _view(host, "cab_mid_%s" % tag, eye_m, look_m, 55.0)
		# Above, close: 28 m away and 17 m up among the roofs.
		var eye_ac: Vector3 = _pick_eye(cen, 28.0, 17.0, near)
		eye_ac.y = maxf(eye_ac.y, gcen + 12.0)
		await _view(host, "above_close_%s" % tag, eye_ac, cen + Vector3(0.0, 4.0, 0.0), 58.0)
		# Above, middle distance: whole town group and roofscape.
		var eye_am: Vector3 = _pick_eye(cen, 95.0, 110.0, near)
		eye_am.y = maxf(eye_am.y, gcen + 90.0)
		await _view(host, "above_mid_%s" % tag, eye_am, cen + Vector3(0.0, 2.0, 0.0), 55.0)
		_measure_line(world, tag, load_ms)

	# Whole-route totals: walk the stream along the full route so every tile is
	# built once and its counts and triangles add to the corridor totals.
	var t_all := Time.get_ticks_msec()
	var s := 20.0
	while s < last_s - 20.0:
		world.update_stream(s + first_s, false)
		await host.get_tree().process_frame
		for j in range(500):
			var stw: Dictionary = world.stream_stats()
			if int(stw.get("queued_count", 1)) == 0 and int(stw.get("integrating_count", 1)) == 0 and int(stw.get("building_count", 1)) == 0:
				break
			world.update_stream(s + first_s, false)
			await host.get_tree().process_frame
		_rss_mb()
		s += 450.0
	var quiet := 0
	for i in range(8000):
		world.update_stream(last_s - 20.0 + first_s, false)
		await host.get_tree().process_frame
		_rss_mb()
		var st2: Dictionary = world.stream_stats()
		if int(st2.get("queued_count", 1)) == 0 and int(st2.get("building_count", 1)) == 0 and int(st2.get("integrating_count", 1)) == 0:
			quiet += 1
			if quiet >= 4:
				break
		else:
			quiet = 0
	var full_ms := float(Time.get_ticks_msec() - t_all)
	_measure_line(world, "route_%s" % route_key, full_ms)
	host._stop_drive()
	RenderingServer.set_render_loop_enabled(true)
	if host._menu_layer != null:
		host._menu_layer.visible = true
	if not failed:
		print("[BUILDING_PROOF] RESULT PASS route=%s frames=%d peak_rss_mb=%.0f" % [route_key, shots, _rss_mb()])
		host.get_tree().quit(0)
	else:
		print("[BUILDING_PROOF] RESULT FAIL")
		host.get_tree().quit(1)
