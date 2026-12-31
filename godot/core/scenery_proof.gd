extends RefCounted
# Scenery proof (OW_SCENERY_PROOF=<dir>, OW_NWR_ZIP=<zip>): NWR-only route
# Stirling - Dunblane, clear noon, normal quality. Saves the same fixed
# cameras at Stirling and Bridge of Allan: town from the chase cam, a close
# view of houses and a shop, a street with junctions, and a hillside. Prints
# triangle counts and frame time at each camera. Delete the folder after use.

var failed := false
var dir := ""
var shots := 0

const P_START := {"picked_lat": 56.11965, "picked_lon": -3.9343, "snapped_lat": 56.11965, "snapped_lon": -3.9343, "name": "Stirling", "snap_m": NAN}
const P_END := {"picked_lat": 56.18584, "picked_lon": -3.96571, "snapped_lat": 56.18584, "snapped_lon": -3.96571, "name": "Dunblane", "snap_m": NAN}


func _fail(note: String) -> void:
	failed = true
	print("[SCENERY_PROOF] FAIL: %s" % note)


func _rss_mb() -> float:
	var f := FileAccess.open("/proc/self/status", FileAccess.READ)
	if f == null:
		return 0.0
	while not f.eof_reached():
		var l := f.get_line()
		if l.begins_with("VmRSS:"):
			var parts := l.split(" ", false)
			if parts.size() >= 2:
				return float(parts[1]) / 1024.0
	return 0.0


func _shot(host, fname: String) -> void:
	for i in range(2):
		await host.get_tree().process_frame
	await RenderingServer.frame_post_draw
	await host._save(dir, fname)
	shots += 1


func _perf_frame(host) -> float:
	await host.get_tree().process_frame
	await RenderingServer.frame_post_draw
	var t0: int = Time.get_ticks_usec()
	await host.get_tree().process_frame
	await RenderingServer.frame_post_draw
	return float(Time.get_ticks_usec() - t0) / 1000.0


func _measure(host, n: int) -> float:
	for i in range(2):
		await _perf_frame(host)
	var best: float = 1.0e9
	for i in range(n):
		best = minf(best, await _perf_frame(host))
	return best


func _stats_line(ws: Dictionary) -> String:
	var s := "tris: scenery=%s buildings=%s roads=%s signals=%s trees=%s bushes=%s barriers=%s water=%s structures=%s" % [
		str(ws.get("scenery_tris", 0)), str(ws.get("scenery_building_tris", 0)), str(ws.get("scenery_road_tris", 0)),
		str(ws.get("scenery_signal_tris", 0)), str(ws.get("scenery_tree_tris", 0)), str(ws.get("scenery_bush_tris", 0)),
		str(ws.get("scenery_barrier_tris", 0)), str(ws.get("scenery_water_tris", 0)), str(ws.get("scenery_structure_tris", 0))]
	return s


func _stream_to(host, world, session, sim_s: float) -> void:
	# Move the train and the stream window to this place and wait for its tiles.
	session.sim.set_s_front(clampf(sim_s, 20.0, float(world.route_last_s()) - 40.0))
	session.sim.set_speed_mps(0.0)
	session.refresh_view()
	var first_s: float = float(world.route_first_s())
	var quiet := 0
	for i in range(900):
		world.update_stream(float(session.sim.get_s_front()) + first_s, false)
		await host.get_tree().process_frame
		var st: Dictionary = world.stream_stats()
		if int(st.get("queued_count", 1)) == 0 and int(st.get("loaded_count", 0)) > 0:
			quiet += 1
			if quiet >= 8:
				break
		else:
			quiet = 0
	print("[SCENERY_PROOF] stream at s=%.0f: loaded=%d queued=%d" % [float(session.sim.get_s_front()), int(world.stream_stats().get("loaded_count", 0)), int(world.stream_stats().get("queued_count", 0))])


func _view(host, world, name: String, eye: Vector3, look: Vector3, fov: float) -> void:
	host._cam(eye, look, fov)
	await host._frames(5)
	host._cam(eye, look, fov)
	await host._frames(3)
	await _shot(host, name + ".png")
	var ms: float = await _measure(host, 3)
	var ws: Dictionary = world.scenery_info()
	var stats := ""
	for k in ws.keys():
		if str(k).ends_with("_tris") or str(k) == "scenery_tris":
			stats += " %s=%s" % [str(k), str(ws[k])]
	print("[SCENERY_PROOF] view=%s eye=(%.1f,%.1f,%.1f) look=(%.1f,%.1f,%.1f) fov=%.0f frame_ms=%.1f fps=%.1f rss_mb=%.0f%s" % [
		name, eye.x, eye.y, eye.z, look.x, look.y, look.z, fov, ms, 1000.0 / maxf(ms, 0.001), _rss_mb(), stats])


func run(host, out_dir: String) -> void:
	dir = out_dir
	DirAccess.make_dir_recursive_absolute(dir)
	var zip := OS.get_environment("OW_NWR_ZIP").strip_edges()
	if zip == "" or not FileAccess.file_exists(zip):
		_fail("OW_NWR_ZIP is not set or missing: '%s'" % zip)
		host.get_tree().quit(1)
		return
	host._ensure_env()
	host._open_menu()
	await host._frames(4)
	var store = host.store
	if store != null:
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
	print("[SCENERY_PROOF] import: ok=%s links=%d nodes=%d" % [str(r1.get("ok", false)), int(r1.get("links", 0)), int(r1.get("nodes", 0))])
	if host._menu_layer != null:
		host._menu_layer.visible = true
	if menu != null:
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
	m._start = P_START.duplicate(true)
	m._end = P_END.duplicate(true)
	m._start_preview()
	var t0 := Time.get_ticks_msec()
	while Time.get_ticks_msec() - t0 < 150000:
		await host.get_tree().process_frame
		if m._preview_state == "ready" or m._preview_state == "failed":
			break
	m.queue_redraw()
	await host._frames(8)
	if m._preview_state != "ready" or m._plan.is_empty():
		_fail("no map plan (state=%s error='%s')" % [str(m._preview_state), str(m._preview_error)])
		host.get_tree().quit(1)
		return
	m._on_start_driving()
	var ready: bool = await host._wait_drive_ready(600.0)
	if not ready or host.session == null or host.world == null or host.path == null:
		_fail("no driving session (note='%s')" % str(host._load_note))
		host.get_tree().quit(1)
		return
	host._freeze()
	await host._frames(10)
	if host._fx != null:
		host._fx._refresh_marks()
	var session = host.session
	var world = host.world
	var path = host.path
	if session.rig != null:
		session.rig.visible = false
	if session.hud != null:
		session.hud.visible = false
	if session.minimap != null:
		session.minimap.visible = false
	var inf: Dictionary = world.lineside_info()
	var ws: Dictionary = world.scenery_info()
	var bmarks: Array = ws.get("building_marks", [])
	print("[SCENERY_PROOF] world: path_len=%.0f buildings=%d %s rss_mb=%.0f" % [path.length, bmarks.size(), _stats_line(ws), _rss_mb()])
	var ole_ways := int(ws.get("electrified_ways", 0))
	var ole_ways_built := int(ws.get("electrified_ways_ole", 0))
	var ole_masts := int(ws.get("ole_masts", 0))
	var ole_spans := int(ws.get("ole_spans", 0))
	print("[SCENERY_PROOF] OLE: electrified_ways=%d ways_with_ole=%d masts=%d spans=%d portals=%d twin_cantilevers=%d tunnel_supports=%d" % [ole_ways, ole_ways_built, ole_masts, ole_spans, int(ws.get("ole_portals", 0)), int(ws.get("ole_twin_cantilevers", 0)), int(ws.get("ole_tunnel_supports", 0))])
	if ole_ways > 0 and (ole_ways_built < ole_ways or ole_masts <= 0 or ole_spans <= 0):
		_fail("OLE missing: electrified_ways=%d ways_with_ole=%d masts=%d spans=%d" % [ole_ways, ole_ways_built, ole_masts, ole_spans])
	var stations: Array = inf.get("stations", [])
	var wanted := ["Stirling", "Bridge of Allan"]
	for wname in wanted:
		var st: Dictionary = {}
		for s in stations:
			if str(s.get("name", "")).to_lower().find(wname.to_lower()) >= 0:
				st = s
				break
		if st.is_empty():
			print("[SCENERY_PROOF] station not found: %s (stations=%d)" % [wname, stations.size()])
			continue
		var stw := Vector3(float(st["x"]), float(st["y"]), float(st["z"]))
		var st_s: float = host._path_s_near(stw.x, stw.z)
		var tag: String = wname.to_lower().replace(" ", "_")
		await _stream_to(host, world, session, st_s)
		# Town from the chase cam: above the rails, behind the station, looking along the line.
		var eye_chase: Vector3 = world.rail_point(st_s - 85.0, 1.5, 13.0)
		var look_chase: Vector3 = world.rail_point(st_s + 35.0, 0.0, 4.0)
		await _view(host, world, "01_%s_town_chase" % tag, eye_chase, look_chase, 62.0)
		# Town built-up marks near this station.
		# Town buildings: marks 70 to 320 m from the station (the station's own
		# buildings and platforms sit inside 70 m and would hide the town).
		var near: Array = []
		for bm in bmarks:
			var bp := Vector3(float(bm.get("x", 0.0)), float(bm.get("y", 0.0)), float(bm.get("z", 0.0)))
			var dd: float = bp.distance_to(stw)
			if dd > 70.0 and dd < 320.0:
				near.append(bp)
		if near.is_empty():
			for bm in bmarks:
				var bp2 := Vector3(float(bm.get("x", 0.0)), float(bm.get("y", 0.0)), float(bm.get("z", 0.0)))
				if bp2.distance_to(stw) < 320.0:
					near.append(bp2)
		if near.is_empty():
			near.append(stw)
		var cen := Vector3.ZERO
		for bp in near:
			cen += bp
		cen /= float(near.size())
		# Close view of two houses and a shop: the mark nearest the centre and
		# its nearest neighbour 10 to 45 m away; camera 26 m to one side.
		var b1: Vector3 = near[0]
		var best_d := 1.0e9
		for bp in near:
			var d: float = bp.distance_to(cen)
			if d < best_d:
				best_d = d
				b1 = bp
		var b2: Vector3 = b1
		best_d = 1.0e9
		for bp in near:
			var d2: float = bp.distance_to(b1)
			if d2 > 10.0 and d2 < 45.0 and d2 < best_d:
				best_d = d2
				b2 = bp
		var mid: Vector3 = (b1 + b2) * 0.5
		var bdir: Vector3 = b2 - b1
		bdir.y = 0.0
		if bdir.length() < 0.01:
			bdir = Vector3(1.0, 0.0, 0.0)
		bdir = bdir.normalized()
		var side := Vector3(-bdir.z, 0.0, bdir.x)
		# Stand 30 m from the pair, on the side with the most clear ground, so the
		# camera is never inside or under another building.
		var eye_h: Vector3 = mid + side * 30.0
		var best_cl := -1.0
		for k in range(24):
			var ang: float = TAU * float(k) / 24.0
			var cand: Vector3 = mid + Vector3(cos(ang), 0.0, sin(ang)) * 30.0
			var cl := 1.0e9
			for bp in near:
				cl = minf(cl, Vector2(cand.x - bp.x, cand.z - bp.z).length())
			if cl > best_cl:
				best_cl = cl
				eye_h = cand
		eye_h.y = maxf(float(world.ground_height(eye_h.x, eye_h.z)) + 1.7, maxf(b1.y, b2.y) + 2.0)
		var look_h: Vector3 = mid + Vector3(0.0, 3.4, 0.0)
		await _view(host, world, "02_%s_houses_shop" % tag, eye_h, look_h, 62.0)
		# Street with junctions: find the widest gap between buildings near the
		# town centre (a street or square), then look along it from 11 m up so the
		# road surface, kerbs, pavements and junctions are in view.
		var best_sc := -1.0e9
		var p_s: Vector3 = cen
		for gx in range(-22, 23):
			for gz in range(-22, 23):
				var pp := cen + Vector3(gx * 3.0, 0.0, gz * 3.0)
				var dmin := 1.0e9
				for b in near:
					var d := Vector2(pp.x - b.x, pp.z - b.z).length()
					if d < dmin:
						dmin = d
				if dmin < 4.0:
					continue
				var sc: float = minf(dmin, 11.0) - 0.02 * Vector2(gx, gz).length()
				if sc > best_sc:
					best_sc = sc
					p_s = pp
		var to_c: Vector3 = cen - p_s
		to_c.y = 0.0
		if to_c.length() < 4.0:
			to_c = Vector3(1.0, 0.0, 0.4)
		to_c = to_c.normalized()
		var eye_s: Vector3 = p_s - to_c * 14.0
		var look_s: Vector3 = p_s + to_c * 22.0
		# Fly the eye above the highest ground of the three points (hillside towns).
		var hi_y: float = maxf(float(world.ground_height(eye_s.x, eye_s.z)), maxf(float(world.ground_height(p_s.x, p_s.z)), float(world.ground_height(look_s.x, look_s.z))))
		eye_s.y = hi_y + 11.0
		look_s.y = hi_y - 3.0
		await _view(host, world, "03_%s_street" % tag, eye_s, look_s, 60.0)
		# Top-down view of the town centre: shows the road network, junctions,
		# kerbs and pavements without the perspective hiding them.
		var eye_t: Vector3 = cen + Vector3(0.0, 200.0, 1.0)
		var look_t: Vector3 = cen
		await _view(host, world, "05_%s_roads_top" % tag, eye_t, look_t, 58.0)
		# Hillside: the highest open ground beside the line near the town, seen
		# from the other side so the slope fills the frame.
		var hbest := -1.0e9
		var hs_s: float = st_s
		var hs_side := 1.0
		for ds in [-600.0, -450.0, -300.0, -150.0, 0.0, 150.0, 300.0, 450.0, 600.0]:
			for lat in [110.0, 150.0, 190.0, -110.0, -150.0, -190.0]:
				var s_try: float = clampf(st_s + ds, 60.0, float(world.route_last_s()) - 60.0)
				var p: Vector3 = world.rail_point(s_try, lat, 0.0)
				var gy: float = float(world.ground_height(p.x, p.z))
				var score: float = gy - float(world.rail_level(s_try)) - 0.004 * absf(lat)
				if score > hbest:
					hbest = score
					hs_s = s_try
					hs_side = signf(lat)
		var hp: Vector3 = world.rail_point(hs_s, hs_side * 150.0, 0.0)
		hp.y = float(world.ground_height(hp.x, hp.z))
		var eye_g: Vector3 = world.rail_point(hs_s, -hs_side * 120.0, 0.0)
		eye_g.y = float(world.ground_height(eye_g.x, eye_g.z)) + 38.0
		var look_g: Vector3 = hp + Vector3(0.0, 18.0, 0.0)
		await _view(host, world, "04_%s_hillside" % tag, eye_g, look_g, 64.0)
	host._stop_drive()
	if host._menu_layer != null:
		host._menu_layer.visible = true
	if not failed:
		print("[SCENERY_PROOF] RESULT PASS frames=%d rss_end=%.0f MB" % [shots, _rss_mb()])
		host.get_tree().quit(0)
	else:
		print("[SCENERY_PROOF] RESULT FAIL")
		host.get_tree().quit(1)
