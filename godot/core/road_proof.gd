extends RefCounted
# Road surface proof (OW_ROAD_PROOF=<dir>, OW_NWR_ZIP=<zip>): road surfaces in
# the loaded map data. Default route: Stirling - Dunblane (NWR only, clear
# noon, Medium quality, sharp: no FSR, no blur). Saves cab and overhead frames
# at Stirling, Bridge of Allan and Dunblane. With OW_ROAD_ROUTE=long it plans
# Inverness - Nairn and saves the long-route town (Nairn).
# OW_ROAD_TAG=before_ / after_ prefixes the file names.
# OW_ROAD_SHOTS=cab,above,name limits the frames. OW_ROAD_ALL=1 (or --headless)
# walks every tile of the route and prints the whole-route road cost.
# Delete the output folder after the run.

var failed := false
var dir := ""
var shots := 0
var only: Array = []
var tag := ""

const P_START := {"picked_lat": 56.11965, "picked_lon": -3.9343, "snapped_lat": 56.11965, "snapped_lon": -3.9343, "name": "Stirling", "snap_m": NAN}
const P_END := {"picked_lat": 56.18584, "picked_lon": -3.96571, "snapped_lat": 56.18584, "snapped_lon": -3.96571, "name": "Dunblane", "snap_m": NAN}
const P_START_LONG := {"picked_lat": 57.4778, "picked_lon": -4.2260, "snapped_lat": 57.4778, "snapped_lon": -4.2260, "name": "Inverness", "snap_m": NAN}
const P_END_LONG := {"picked_lat": 57.5844, "picked_lon": -3.8692, "snapped_lat": 57.5844, "snapped_lon": -3.8692, "name": "Nairn", "snap_m": NAN}


func _fail(note: String) -> void:
	failed = true
	print("[ROAD_PROOF] FAIL: %s" % note)


func _want(name: String) -> bool:
	if only.is_empty():
		return true
	for k in only:
		if name == k or name.begins_with(k):
			return true
	return false


func _rss() -> Dictionary:
	var out := {"rss": 0.0, "peak": 0.0}
	var f := FileAccess.open("/proc/self/status", FileAccess.READ)
	if f == null:
		return out
	while not f.eof_reached():
		var l := f.get_line()
		var parts := l.split(" ", false)
		if parts.size() >= 2 and l.begins_with("VmRSS:"):
			out["rss"] = float(parts[1]) / 1024.0
		elif parts.size() >= 2 and l.begins_with("VmHWM:"):
			out["peak"] = float(parts[1]) / 1024.0
	return out


func _cost_line(world) -> String:
	var ws: Dictionary = world.scenery_info()
	var st: Dictionary = world.stream_stats()
	var r: Dictionary = _rss()
	return "road_ways=%d road_ways_osm=%d road_tris=%d road_build_ms=%d road_clipped=%d(%d/%d/%d/%d) road_check verts=%d off=%d off02=%d tol=%.2f worst_err=%.2f gap=%.2f worst_grade=%.3f grade_change=%.3f step=%.2f scenery_tris=%d rss_mb=%.0f peak_rss_mb=%.0f tiles_built=%d" % [
		int(ws.get("roads_placed", 0)), int(ws.get("roads_osm", 0)), int(ws.get("scenery_road_tris", 0)),
		int(ws.get("roads_build_ms", 0)), int(ws.get("roads_clipped_track", 0)),
		int(ws.get("roads_clipped_track", 0)), int(ws.get("roads_clipped_platform", 0)), int(ws.get("roads_clipped_building", 0)), int(ws.get("roads_clipped_water", 0)),
		int(ws.get("road_surface_verts", 0)), int(ws.get("road_off_ground", 0)), int(ws.get("road_off_02", 0)), float(ws.get("road_ground_tol", 0.35)),
		float(ws.get("road_worst_height_err", 0.0)), float(ws.get("road_worst_gap", 0.0)),
		float(ws.get("road_worst_grade", 0.0)), float(ws.get("road_worst_grade_change", 0.0)), float(ws.get("road_worst_step", 0.0)),
		int(ws.get("scenery_tris", 0)), float(r["rss"]), float(r["peak"]), int(st.get("tiles_built_total", 0))]


func _road_check_at(world, label: String) -> void:
	var ws: Dictionary = world.scenery_info()
	print("[ROAD_PROOF] ROAD_CHECK %s off=%d/%d off02=%d tol=%.2f worst_err=%.2f gap=%.2f at=(%.1f,%.1f) s=%.0f | worst_grade=%.3f grade_change=%.3f at=(%.1f,%.1f) s=%.0f | worst_step=%.2f at=(%.1f,%.1f) s=%.0f" % [
		label, int(ws.get("road_off_ground", 0)), int(ws.get("road_surface_verts", 0)), int(ws.get("road_off_02", 0)), float(ws.get("road_ground_tol", 0.35)),
		float(ws.get("road_worst_height_err", 0.0)), float(ws.get("road_worst_gap", 0.0)),
		float(ws.get("road_worst_height_x", 0.0)), float(ws.get("road_worst_height_z", 0.0)), float(ws.get("road_worst_height_s", 0.0)),
		float(ws.get("road_worst_grade", 0.0)), float(ws.get("road_worst_grade_change", 0.0)),
		float(ws.get("road_worst_grade_x", 0.0)), float(ws.get("road_worst_grade_z", 0.0)), float(ws.get("road_worst_grade_s", 0.0)),
		float(ws.get("road_worst_step", 0.0)), float(ws.get("road_worst_step_x", 0.0)), float(ws.get("road_worst_step_z", 0.0)), float(ws.get("road_worst_step_s", 0.0))])


func _class_line(world) -> String:
	var ws: Dictionary = world.scenery_info()
	return "classes motorway=%d trunk=%d primary=%d secondary=%d tertiary=%d residential=%d living_street=%d unclassified=%d service=%d track=%d link=%d path=%d road_bridges=%d" % [
		int(ws.get("road_class_motorway", 0)), int(ws.get("road_class_trunk", 0)), int(ws.get("road_class_primary", 0)),
		int(ws.get("road_class_secondary", 0)), int(ws.get("road_class_tertiary", 0)), int(ws.get("road_class_residential", 0)),
		int(ws.get("road_class_living_street", 0)), int(ws.get("road_class_unclassified", 0)), int(ws.get("road_class_service", 0)),
		int(ws.get("road_class_track", 0)), int(ws.get("road_class_link", 0)), int(ws.get("road_class_path", 0)),
		int(ws.get("road_bridges", 0))]


func _ensure_chunk(host, world, s_world: float, max_s: float = 240.0) -> bool:
	var ts = host._tile_stream
	if ts == null:
		return true
	var t0 := Time.get_ticks_msec()
	var last_log := 0
	while Time.get_ticks_msec() - t0 < int(max_s * 1000.0):
		# The chunk whose range holds s_world; past the last chunk end (the plan
		# length can be a little shorter than the driven path) use the last chunk.
		var pick := -1
		var last_i := -1
		var last_s1 := -1e18
		for i in range(ts.chunks.size()):
			var ch: Dictionary = ts.chunks[i]
			var s0 := float(ch.get("s0", 0.0))
			var s1 := float(ch.get("s1", 0.0))
			if s1 > last_s1:
				last_s1 = s1
				last_i = i
			if s_world >= s0 - 2.0 and s_world <= s1 + 2.0:
				pick = i
				break
		if pick < 0:
			pick = last_i
		if pick >= 0:
			if str(ts.states[pick]) == "applied" and int(world.osm_tiles_pending()) == 0:
				return true
			if Time.get_ticks_msec() - last_log > 10000:
				last_log = Time.get_ticks_msec()
				print("[ROAD_PROOF] wait chunk s=%.0f idx=%d state=%s pending=%d" % [s_world, pick, str(ts.states[pick]), int(world.osm_tiles_pending())])
		await host.get_tree().process_frame
	return false


func _prime_route_data(host, world, session, max_s: float = 240.0) -> void:
	# Fetch the route data around the start, middle and end so every station
	# record exists before the place list is searched (short routes) and the
	# long-route town has its tile data.
	var first_s: float = float(world.route_first_s())
	var span: float = float(world.route_last_s()) - first_s
	for frac in [0.0, 0.5, 1.0]:
		var s := clampf(span * float(frac), 20.0, maxf(40.0, span - 40.0))
		session.sim.set_s_front(s)
		session.sim.set_speed_mps(0.0)
		var s_world_pr: float = minf(s + first_s, float(world.route_last_s()) - 5.0)
		var ok: bool = await _ensure_chunk(host, world, s_world_pr, max_s)
		print("[ROAD_PROOF] prime s=%.0f chunk_ok=%s" % [s, str(ok)])


func _stream_to(host, world, session, sim_s: float, max_s: float = 240.0) -> void:
	var first_s: float = float(world.route_first_s())
	var span: float = float(world.route_last_s()) - first_s
	var s := clampf(sim_s, 20.0, maxf(40.0, span - 40.0))
	session.sim.set_s_front(s)
	session.sim.set_speed_mps(0.0)
	session.refresh_view()
	var s_world := s + first_s
	await _ensure_chunk(host, world, s_world, max_s)
	world.update_stream(s_world, true)
	var t0 := Time.get_ticks_msec()
	var quiet := 0
	var last_log := 0
	while Time.get_ticks_msec() - t0 < int(max_s * 1000.0):
		await host.get_tree().process_frame
		world.update_stream(s_world, false)
		var st: Dictionary = world.stream_stats()
		var loaded: Array = st.get("tiles_loaded", [])
		var need_k := int(world.tile_of_s(s_world))
		var ok: bool = loaded.has(need_k)
		if Time.get_ticks_msec() - last_log > 8000:
			last_log = Time.get_ticks_msec()
			print("[ROAD_PROOF] wait tiles s=%.0f need_k=%d loaded=%s queued=%d building=%d integ=%d" % [s_world, need_k, str(loaded), int(st.get("queued_count", 0)), int(st.get("building_count", 0)), int(st.get("integrating_count", 0))])
		if ok:
			quiet += 1
			if quiet >= 2:
				break
		else:
			quiet = 0
	var st2: Dictionary = world.stream_stats()
	print("[ROAD_PROOF] stream at s=%.0f: loaded=%d queued=%d (wait %.1f s)" % [
		s, int(st2.get("loaded_count", 0)), int(st2.get("queued_count", 0)), float(Time.get_ticks_msec() - t0) / 1000.0])


func _view(host, fname: String, eye: Vector3, look: Vector3, fov: float) -> void:
	if DisplayServer.get_name() == "headless":
		return
	var t0 := Time.get_ticks_msec()
	host._cam(eye, look, fov)
	await host._frames(2)
	host._cam(eye, look, fov)
	await host._save(dir, tag + fname + ".png")
	shots += 1
	print("[ROAD_PROOF] view=%s eye=(%.1f,%.1f,%.1f) look=(%.1f,%.1f,%.1f) frame_ms=%d" % [
		fname, eye.x, eye.y, eye.z, look.x, look.y, look.z, Time.get_ticks_msec() - t0])


func _find_station(world, name: String) -> Dictionary:
	var inf: Dictionary = world.lineside_info()
	var q := name.to_lower()
	for s in inf.get("stations", []):
		if str(s.get("name", "")).to_lower().find(q) >= 0:
			return s
	return {}


func _shots_at(host, world, session, pname: String, st: Dictionary, want_cab: bool, want_above: bool, max_s: float = 240.0) -> void:
	var stw := Vector3(float(st.get("x", 0.0)), float(st.get("y", 0.0)), float(st.get("z", 0.0)))
	var sps: float = host._path_s_near(stw.x, stw.z)
	await _stream_to(host, world, session, sps, max_s)
	var first_s: float = float(world.route_first_s())
	var span: float = float(world.route_last_s()) - first_s
	var ws: float = sps + first_s
	var r: Dictionary = _rss()
	print("[ROAD_PROOF] place=%s path_s=%.0f %s" % [pname, sps, _cost_line(world)])
	# Town centre: centroid of the building marks near the station.
	var bmarks: Array = world.scenery_info().get("building_marks", [])
	var near: Array = []
	for bm in bmarks:
		var bp := Vector3(float(bm.get("x", 0.0)), float(bm.get("y", 0.0)), float(bm.get("z", 0.0)))
		var dd: float = bp.distance_to(stw)
		if dd > 50.0 and dd < 380.0:
			near.append(bp)
	if near.is_empty():
		for bm in bmarks:
			var bp2 := Vector3(float(bm.get("x", 0.0)), float(bm.get("y", 0.0)), float(bm.get("z", 0.0)))
			if bp2.distance_to(stw) < 380.0:
				near.append(bp2)
	if near.is_empty():
		near.append(stw)
	var cen := Vector3.ZERO
	for bp in near:
		cen += bp
	cen /= float(near.size())
	if want_cab:
		# Driver's eye view: on the centreline of the running line, cab height,
		# looking ahead into the station and the town beside it.
		var eye_s: float = clampf(ws - 34.0, first_s + 12.0, first_s + span - 90.0)
		var eye: Vector3 = world.rail_point(eye_s, 0.0, 0.0)
		eye.y = world.rail_level(eye_s) + 3.4
		var look: Vector3 = world.rail_point(eye_s + 80.0, 0.0, 0.0)
		look.y = world.rail_level(eye_s + 80.0) + 1.4
		await _view(host, pname.to_lower().replace(" ", "_") + "_cab", eye, look, 62.0)
	if want_above:
		var gy: float = float(world.ground_height(cen.x, cen.z))
		var eye_u := Vector3(cen.x + 0.5, gy + 165.0, cen.z + 0.5)
		var look_u := Vector3(cen.x, gy, cen.z)
		await _view(host, pname.to_lower().replace(" ", "_") + "_above", eye_u, look_u, 56.0)


func _spot_shots(host, world, session) -> void:
	# OW_ROAD_SPOTS="x,z[,dx,dz,eye_h,look_h,fov];..." in world metres: a ground-
	# level look at one place from a fixed offset, for before/after frames.
	var spec := OS.get_environment("OW_ROAD_SPOTS").strip_edges()
	if spec == "":
		return
	var idx := 0
	for item in spec.split(";", false):
		var p := item.split(",", false)
		if p.size() < 2:
			continue
		var x := float(p[0])
		var z := float(p[1])
		var dx := float(p[2]) if p.size() > 2 else 12.0
		var dz := float(p[3]) if p.size() > 3 else 16.0
		var eh := float(p[4]) if p.size() > 4 else 6.0
		var lh := float(p[5]) if p.size() > 5 else 1.0
		var fov := float(p[6]) if p.size() > 6 else 55.0
		var sps: float = host._path_s_near(x, z)
		await _stream_to(host, world, session, sps)
		var gy: float = float(world.ground_height(x, z))
		var eye := Vector3(x + dx, gy + eh, z + dz)
		var look := Vector3(x, gy + lh, z)
		await _view(host, "spot_%d" % idx, eye, look, fov)
		print("[ROAD_PROOF] SPOT %d at=(%.1f,%.1f) ground=%.2f eye=(%.1f,%.1f,%.1f) look=(%.1f,%.1f,%.1f) fov=%.0f" % [
			idx, x, z, gy, eye.x, eye.y, eye.z, look.x, look.y, look.z, fov])
		idx += 1


func _walk_route(host, world, session) -> void:
	var first_s: float = float(world.route_first_s())
	var st0: Dictionary = world.stream_stats()
	var nt := int(st0.get("tile_count", 0))
	var tile_len := float(st0.get("tile_len", 500.0))
	var tile_start := float(st0.get("tile_start", 0.0))
	print("[ROAD_PROOF] walk %d tiles of %.0f m (%.0f..%.0f)" % [nt, tile_len, tile_start, tile_start + nt * tile_len])
	var t_all := Time.get_ticks_msec()
	for k in range(nt):
		var s_world_raw: float = tile_start + (k + 0.5) * tile_len
		var s_world: float = minf(s_world_raw, float(world.route_last_s()) - 5.0)
		var sim_s: float = s_world - first_s
		var span: float = float(world.route_last_s()) - first_s
		session.sim.set_s_front(clampf(sim_s, 20.0, maxf(40.0, span - 40.0)))
		session.sim.set_speed_mps(0.0)
		await _ensure_chunk(host, world, s_world, 240.0)
		world.update_stream(s_world, true)
		var t0 := Time.get_ticks_msec()
		while Time.get_ticks_msec() - t0 < 60000:
			await host.get_tree().process_frame
			world.update_stream(s_world, false)
			var st: Dictionary = world.stream_stats()
			if (st.get("tiles_loaded", []) as Array).has(k):
				break
		if k % 4 == 0 or k == nt - 1:
			print("[ROAD_PROOF] tile %d/%d %s" % [k + 1, nt, _cost_line(world)])
	var r: Dictionary = _rss()
	var stw: Dictionary = world.stream_stats()
	print("[ROAD_PROOF] ROUTE_COST tiles=%d %s walk_ms=%d stream_peak_loaded_mb=%.0f" % [
		nt, _cost_line(world), Time.get_ticks_msec() - t_all, float(stw.get("peak_loaded_mb", 0.0))])
	print("[ROAD_PROOF] ROUTE_CLASSES %s" % _class_line(world))


func run(host, out_dir: String) -> void:
	dir = out_dir
	DirAccess.make_dir_recursive_absolute(dir)
	tag = OS.get_environment("OW_ROAD_TAG").strip_edges()
	var spec := OS.get_environment("OW_ROAD_SHOTS").strip_edges()
	if spec != "":
		for k in spec.split(",", false):
			only.append(k.strip_edges())
	var is_long := OS.get_environment("OW_ROAD_ROUTE").strip_edges().to_lower() == "long"
	var zip := OS.get_environment("OW_NWR_ZIP").strip_edges()
	if zip == "" or not FileAccess.file_exists(zip):
		_fail("OW_NWR_ZIP is not set or missing: '%s'" % zip)
		host.get_tree().quit(1)
		return
	host._ensure_env()
	var vp: Viewport = host.get_viewport()
	vp.msaa_3d = Viewport.MSAA_DISABLED
	vp.screen_space_aa = Viewport.SCREEN_SPACE_AA_DISABLED
	RenderingServer.directional_soft_shadow_filter_set_quality(RenderingServer.SHADOW_QUALITY_HARD)
	host._open_menu()
	await host._frames(4)
	var store = host.store
	if store != null:
		store.settings["quality"] = "Medium"
		store.settings["fsr"] = false
		store.settings["sharpen"] = true
		store.settings["ow_time_mode"] = "Fixed"
		store.settings["ow_fixed_hour"] = 12.0
		store.settings["time_of_day"] = 12.0
		store.settings["ow_weather_mode"] = "Preset"
		store.settings["ow_weather_preset"] = "clear"
		store.settings["weather"] = "Clear"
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
	print("[ROAD_PROOF] import: ok=%s links=%d nodes=%d" % [str(r1.get("ok", false)), int(r1.get("links", 0)), int(r1.get("nodes", 0))])
	if host._menu_layer != null:
		host._menu_layer.visible = true
	menu.visible = false
	m.visible = true
	m.queue_redraw()
	await host._frames(6)
	store.settings["map_source"] = "NWR only"
	store.settings["nwr_zip"] = zip
	m._plan = {}
	m._plan_pending = false
	m._preview_state = ""
	m._preview_error = ""
	m._start = (P_START_LONG if is_long else P_START).duplicate(true)
	m._end = (P_END_LONG if is_long else P_END).duplicate(true)
	var t_build := 0
	for pass_i in range(2):
		m._start_preview()
		var tp := Time.get_ticks_msec()
		while Time.get_ticks_msec() - tp < 150000:
			await host.get_tree().process_frame
			if m._preview_state == "ready" or m._preview_state == "failed":
				break
		if m._preview_state != "ready" or m._plan.is_empty():
			_fail("no map plan (state=%s error='%s')" % [str(m._preview_state), str(m._preview_error)])
			host.get_tree().quit(1)
			return
		print("[ROAD_PROOF] plan %s -> %s len=%.0f m ways=%d snap=%.0f/%.0f can_drive=%s" % [str(m._start.get("name", "")), str(m._end.get("name", "")), float(m._plan.get("length_m", 0.0)), int(m._plan.get("way_count", 0)), float(m._plan.get("start_snap_m", -1.0)), float(m._plan.get("end_snap_m", -1.0)), str(m._plan.get("can_drive", false))])
		if bool(m._plan.get("can_drive", false)) or pass_i == 1:
			break
		# Pick the snapped track points the plan found, then plan again.
		m._start["picked_lat"] = float(m._plan["start_lat"])
		m._start["picked_lon"] = float(m._plan["start_lon"])
		m._end["picked_lat"] = float(m._plan["end_lat"])
		m._end["picked_lon"] = float(m._plan["end_lon"])
	t_build = Time.get_ticks_msec()
	m._on_start_driving()
	var ready: bool = await host._wait_drive_ready(600.0)
	if not ready or host.session == null or host.world == null or host.path == null:
		_fail("no driving session (note='%s')" % str(host._load_note))
		host.get_tree().quit(1)
		return
	var build_ms := Time.get_ticks_msec() - t_build
	host._freeze()
	await host._frames(2)
	var session = host.session
	var world = host.world
	var path = host.path
	if session.rig != null:
		session.rig.visible = false
	if session.hud != null:
		session.hud.visible = false
	if session.minimap != null:
		session.minimap.visible = false
	if host._tile_layer != null:
		host._tile_layer.visible = false
	if host._tile_label != null:
		host._tile_label.visible = false
	print("[ROAD_PROOF] start route=%s len=%.0f build_ms=%d %s" % [
		("long" if is_long else "short"), path.length, build_ms, _cost_line(world)])
	print("[ROAD_PROOF] start %s" % _class_line(world))
	await _prime_route_data(host, world, session)
	var places: Array = ["Nairn"] if is_long else ["Stirling", "Bridge of Allan", "Dunblane"]
	var want_places := true
	if not only.is_empty():
		want_places = false
		for o in only:
			var os := str(o).to_lower()
			if os != "cab" and os != "above":
				want_places = true
	for pname in places:
		var key: String = str(pname).to_lower().replace(" ", "_")
		var place_hit := false
		for o in only:
			var os := str(o).to_lower()
			if os.find(key) >= 0 or key.find(os) >= 0:
				place_hit = true
		if not only.is_empty() and want_places and not place_hit:
			continue
		var want_cab: bool = only.is_empty() or only.has("cab") or place_hit
		var want_above: bool = only.is_empty() or only.has("above") or place_hit
		var st: Dictionary = _find_station(world, pname)
		if st.is_empty():
			print("[ROAD_PROOF] station not found: %s" % pname)
			continue
		await _shots_at(host, world, session, pname, st, want_cab, want_above)
		_road_check_at(world, pname)
	await _spot_shots(host, world, session)
	if (OS.get_environment("OW_ROAD_ALL") == "1" and OS.get_environment("OW_ROAD_SPOTS").strip_edges() == "") or DisplayServer.get_name() == "headless":
		await _walk_route(host, world, session)
	var r: Dictionary = _rss()
	print("[ROAD_PROOF] FINAL route=%s %s" % [("long" if is_long else "short"), _cost_line(world)])
	_road_check_at(world, "FINAL")
	if not failed:
		print("[ROAD_PROOF] RESULT PASS frames=%d peak_rss_mb=%.0f" % [shots, float(r["peak"])])
		host._stop_drive()
		await host._frames(2)
		host.get_tree().quit(0)
	else:
		print("[ROAD_PROOF] RESULT FAIL")
		host._stop_drive()
		await host._frames(2)
		host.get_tree().quit(1)
