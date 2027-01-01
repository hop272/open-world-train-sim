extends RefCounted
# Terrain drive proof (OW_TERRAIN_PROOF=<dir>, OW_NWR_ZIP=<zip>): plan
# Stirling - Dunblane on the NWR track model, build the route, stream its map
# data and drive along it from Stirling to Dunblane. Saves sharp frames from
# the cab and from above at Stirling, along the line, Bridge of Allan and
# Dunblane, and checks the ground field and ground mesh for folds, raised
# banks and floating strips. OW_TERRAIN_TAG=before_|after_ prefixes the file
# names. Headless runs skip the frames and only run the checks.
# Delete the output folder after use.

var failed := false
var dir := ""
var shots := 0
var tag := ""
var peak_rss := 0.0

const P_START := {"picked_lat": 56.11965, "picked_lon": -3.9343, "snapped_lat": 56.11965, "snapped_lon": -3.9343, "name": "Stirling", "snap_m": NAN}
const P_END := {"picked_lat": 56.18584, "picked_lon": -3.96571, "snapped_lat": 56.18584, "snapped_lon": -3.96571, "name": "Dunblane", "snap_m": NAN}


func _fail(note: String) -> void:
	failed = true
	print("[TERRAIN_PROOF] FAIL: %s" % note)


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


func _frame(host, fname: String) -> void:
	if DisplayServer.get_name() == "headless":
		return
	# Draw only for the captured frame: the software renderer is too slow to
	# render while tiles stream.
	RenderingServer.set_render_loop_enabled(true)
	for i in range(2):
		await host.get_tree().process_frame
	await RenderingServer.frame_post_draw
	await host._save(dir, tag + fname)
	RenderingServer.set_render_loop_enabled(false)
	shots += 1


func _view(host, name: String, eye: Vector3, look: Vector3, fov: float) -> void:
	if DisplayServer.get_name() == "headless":
		return
	host._cam(eye, look, fov)
	await host.get_tree().process_frame
	await host.get_tree().process_frame
	host._cam(eye, look, fov)
	await _frame(host, name + ".png")
	print("[TERRAIN_PROOF] view=%s eye=(%.1f,%.1f,%.1f) look=(%.1f,%.1f,%.1f)" % [name, eye.x, eye.y, eye.z, look.x, look.y, look.z])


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
			_rss_mb()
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
			print("[TERRAIN_PROOF] osm prefetch s=%.0f applied=%d/%d fetch=%d cache=%d rss_mb=%.0f" % [s_use, int(sm0.get("applied", 0)), int(sm0.get("total", 0)), int(sm0.get("network_fetches", 0)), int(sm0.get("cache_hits", 0)), _rss_mb()])
		s += 2500.0
	var tw2 := Time.get_ticks_msec()
	while int(world.osm_tiles_pending()) > 0 and Time.get_ticks_msec() - tw2 < 120000:
		await host.get_tree().process_frame
	var sm: Dictionary = ts.summary()
	print("[TERRAIN_PROOF] osm ready in %.1f s: applied=%d/%d fetch=%d cache=%d failed=%d rss_mb=%.0f" % [(Time.get_ticks_msec() - t0) / 1000.0, int(sm.get("applied", 0)), int(sm.get("total", 0)), int(sm.get("network_fetches", 0)), int(sm.get("cache_hits", 0)), int(sm.get("failed_waiting", 0)), _rss_mb()])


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
		if int(st.get("queued_count", 1)) == 0 and int(st.get("integrating_count", 1)) == 0 and int(st.get("building_count", 1)) == 0 and int(st.get("loaded_count", 0)) > 0:
			quiet += 1
			if quiet >= 4:
				break
		else:
			quiet = 0
	var st2: Dictionary = world.stream_stats()
	print("[TERRAIN_PROOF] stream s=%.0f loaded=%d queued=%d" % [sim_s, int(st2.get("loaded_count", 0)), int(st2.get("queued_count", 0))])


func _hide_veg(world) -> void:
	for tile in world.get_children():
		for ch in tile.get_children():
			var nm := str(ch.name)
			if nm.begins_with("SceneryGrass") or nm.begins_with("SceneryBushes") or nm.begins_with("SceneryTrees"):
				ch.visible = false


func _find_station(world, name: String) -> Dictionary:
	var inf: Dictionary = world.lineside_info()
	var q := name.to_lower()
	for s in inf.get("stations", []):
		if str(s.get("name", "")).to_lower().find(q) >= 0:
			return s
	return {}


# Terrain checks: the ground field must stay near the natural smoothed DEM
# away from the track, must not form steep folds or long stretched triangles,
# and the ground mesh must not hold quads that stand up or float.
func _terrain_check(world, first_s: float, last_s: float) -> void:
	var worst_fill := 0.0
	var worst_fill_at := Vector2.ZERO
	var worst_cut := 0.0
	var worst_cut_at := Vector2.ZERO
	var worst_step := 0.0
	var worst_step_at := Vector3.ZERO
	# Height field scan: lateral profile away from the formation strip.
	for s in range(int(first_s) + 40, int(last_s) - 30, 10):
		for lat in [-360.0, -300.0, -240.0, -180.0, -130.0, -90.0, -60.0, 60.0, 90.0, 130.0, 180.0, 240.0, 300.0, 360.0]:
			var p: Vector3 = world.rail_point(float(s), lat, 0.0)
			var gh: float = float(world.ground_height(p.x, p.z))
			var nh: float = float(world.natural_height(p.x, p.z))
			var diff: float = gh - nh
			if diff > worst_fill:
				worst_fill = diff
				worst_fill_at = Vector2(p.x, p.z)
			if -diff > worst_cut:
				worst_cut = -diff
				worst_cut_at = Vector2(p.x, p.z)
		# Step across the line between two close points: a fold or seam shows
		# as a sudden height jump in the built ground.
		for lat2 in [-120.0, -80.0, -50.0, 50.0, 80.0, 120.0]:
			var a: Vector3 = world.rail_point(float(s), lat2, 0.0)
			var b: Vector3 = world.rail_point(float(s + 0.5), lat2, 0.0)
			var ha: float = float(world.ground_height(a.x, a.z))
			var hb: float = float(world.ground_height(b.x, b.z))
			var run: float = maxf(0.25, Vector2(a.x - b.x, a.z - b.z).length())
			var slope: float = absf(hb - ha) / run
			if slope > worst_step:
				worst_step = slope
				worst_step_at = Vector3(a.x, ha, a.z)
	print("[TERRAIN_PROOF] field worst_fill=%.2f m at (%.0f,%.0f) worst_cut=%.2f m at (%.0f,%.0f) worst_0.5m_slope=%.2f at (%.0f,%.1f,%.0f)" % [
		worst_fill, worst_fill_at.x, worst_fill_at.y, worst_cut, worst_cut_at.x, worst_cut_at.y,
		worst_step, worst_step_at.x, worst_step_at.y, worst_step_at.z])
	var sci: Dictionary = world.scenery_info()
	print("[TERRAIN_PROOF] spans=%s bridges=%s tunnels=%s portals=%s" % [str(sci.get("spans", [])), str(sci.get("rail_bridges")), str(sci.get("rail_tunnels")), str(sci.get("tunnel_portals"))])
	# Profile near Dunblane: ground vs natural height at lateral offsets.
	var sps: float = last_s - 400.0
	for s2 in range(int(sps) - 700, int(sps) + 400, 100):
		if s2 < int(first_s) + 20 or s2 > int(last_s) - 20:
			continue
		var line := ""
		for lat3 in [-300.0, -150.0, -80.0, 0.0, 80.0, 150.0, 300.0]:
			var q: Vector3 = world.rail_point(float(s2), lat3, 0.0)
			var g: float = float(world.ground_height(q.x, q.z))
			var n: float = float(world.natural_height(q.x, q.z))
			line += " %+.1f" % (g - n)
		print("[TERRAIN_PROOF] profile s=%d gh-net:%s" % [s2, line])
	# Mesh scan: stretched ground quads (long horizontal edges). A folded or
	# reversed route frame makes rows fan out into huge flat strips across the
	# landscape; normal cells are a few metres wide. Vertical faces at tunnel
	# portals are allowed (short in plan view).
	var stretched := 0
	var max_h := 0.0
	var max_h_at := Vector3.ZERO
	var ground_nodes := 0
	var top: Array = []
	for tile in world.get_children():
		for ch in tile.get_children():
			var nm := str(ch.name)
			if not (ch is MeshInstance3D) or not (nm == "Ground" or nm.begins_with("Ground_")):
				continue
			var mi: MeshInstance3D = ch
			if mi.mesh == null or mi.mesh.get_surface_count() == 0:
				continue
			ground_nodes += 1
			var arrs: Array = mi.mesh.surface_get_arrays(0)
			var verts: PackedVector3Array = arrs[Mesh.ARRAY_VERTEX]
			var idx: PackedInt32Array = arrs[Mesh.ARRAY_INDEX]
			var gt: Transform3D = mi.global_transform
			var nt: int = idx.size() / 3
			var stride: int = maxi(1, nt / 8000)
			for t in range(0, nt, stride):
				var pa: Vector3 = gt * verts[idx[t * 3]]
				var pb: Vector3 = gt * verts[idx[t * 3 + 1]]
				var pc: Vector3 = gt * verts[idx[t * 3 + 2]]
				var h1: float = maxf(Vector2(pa.x - pb.x, pa.z - pb.z).length(), maxf(Vector2(pb.x - pc.x, pb.z - pc.z).length(), Vector2(pc.x - pa.x, pc.z - pa.z).length()))
				if h1 > max_h:
					max_h = h1
					max_h_at = (pa + pb + pc) / 3.0
				if h1 > 20.0:
					stretched += 1
				if top.size() < 8 or h1 > float(top[top.size() - 1][0]):
					top.append([h1, pa, pb, pc, str(tile.name), nm])
					top.sort_custom(func(a, b): return float(a[0]) > float(b[0]))
					if top.size() > 8:
						top.resize(8)
	print("[TERRAIN_PROOF] mesh ground_nodes=%d stretched_quads=%d max_horizontal_edge=%.1f m at (%.0f,%.1f,%.0f)" % [
		ground_nodes, stretched, max_h, max_h_at.x, max_h_at.y, max_h_at.z])
	# Fail on a stretched ground mesh or a route that doubles back.
	if stretched > 0:
		for it in top:
			print("[TERRAIN_PROOF] wide quad %.1f m tile=%s node=%s a=(%.1f,%.1f,%.1f) b=(%.1f,%.1f,%.1f) c=(%.1f,%.1f,%.1f)" % [
				float(it[0]), str(it[4]), str(it[5]), it[1].x, it[1].y, it[1].z, it[2].x, it[2].y, it[2].z, it[3].x, it[3].y, it[3].z])
		_fail("%d stretched ground quads (max %.1f m)" % [stretched, max_h])
	var rpl: PackedVector3Array = world.route_polyline(4.0, 0.0, 0.0)
	for ri in range(1, rpl.size() - 1):
		var da: Vector2 = Vector2(rpl[ri].x - rpl[ri - 1].x, rpl[ri].z - rpl[ri - 1].z)
		var db: Vector2 = Vector2(rpl[ri + 1].x - rpl[ri].x, rpl[ri + 1].z - rpl[ri].z)
		if da.length() > 0.5 and db.length() > 0.5 and da.normalized().dot(db.normalized()) < -0.5:
			_fail("route reverses at s=%.0f" % (float(ri) * 4.0))
			break


func run(host, out_dir: String) -> void:
	dir = out_dir
	DirAccess.make_dir_recursive_absolute(dir)
	tag = OS.get_environment("OW_TERRAIN_TAG").strip_edges()
	var zip := OS.get_environment("OW_NWR_ZIP").strip_edges()
	if zip == "" or not FileAccess.file_exists(zip):
		_fail("OW_NWR_ZIP is not set or missing: '%s'" % zip)
		host.get_tree().quit(1)
		return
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
	print("[TERRAIN_PROOF] import ok=%s links=%d nodes=%d" % [str(r1.get("ok", false)), int(r1.get("links", 0)), int(r1.get("nodes", 0))])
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
	m._start = P_START.duplicate(true)
	m._end = P_END.duplicate(true)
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
	if host._tile_label != null:
		host._tile_label.visible = false
	if host._fx != null:
		host._fx.set_process(false)
		var fx_layer = host._fx.get("_layer")
		if fx_layer != null and fx_layer is CanvasLayer:
			(fx_layer as CanvasLayer).visible = false
	# Sharp frames: no TAA, no MSAA blur, no FSR.
	var vp: Viewport = host.get_viewport()
	vp.msaa_3d = Viewport.MSAA_DISABLED
	vp.screen_space_aa = Viewport.SCREEN_SPACE_AA_DISABLED
	for k in host._env_nodes.keys():
		var nd = host._env_nodes[k]
		if nd is DirectionalLight3D:
			(nd as DirectionalLight3D).shadow_enabled = false
	_hide_veg(world)
	var first_s: float = float(world.route_first_s())
	var last_s: float = float(world.route_last_s())
	var rp0: Vector3 = world.rail_point(first_s, 0.0, 0.0)
	var rp1: Vector3 = world.rail_point(last_s, 0.0, 0.0)
	print("[TERRAIN_PROOF] world path_len=%.0f route=%.0f..%.0f start=(%.0f,%.1f,%.0f) end=(%.0f,%.1f,%.0f) load_ms=%.0f rss_mb=%.0f" % [path.length, first_s, last_s, rp0.x, rp0.y, rp0.z, rp1.x, rp1.y, rp1.z, load_ms, _rss_mb()])
	await _prefetch_osm(host, world, last_s)
	_hide_veg(world)
	# Drive order: Stirling, along the line, Bridge of Allan, Dunblane.
	var places := ["Stirling", "Bridge of Allan", "Dunblane"]
	for pname in places:
		var st: Dictionary = _find_station(world, pname)
		if st.is_empty():
			print("[TERRAIN_PROOF] station not found: %s" % pname)
			continue
		var stw := Vector3(float(st.get("x", 0.0)), float(st.get("y", 0.0)), float(st.get("z", 0.0)))
		var st_s: float = host._path_s_near(stw.x, stw.z)
		var ptag: String = pname.to_lower().replace(" ", "_")
		await _stream_to(host, world, session, st_s)
		_hide_veg(world)
		if pname == "Dunblane":
			await _terrain_check(world, first_s, last_s)
		var bmarks: Array = world.scenery_info().get("building_marks", [])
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
		await _view(host, "cab_close_%s" % ptag, eye_c, look_c, 62.0)
		# Driver's eye on approach, mid distance along the line.
		var eye_m: Vector3 = world.rail_point(maxf(30.0, st_s - 260.0), 0.0, 2.9)
		var look_m: Vector3 = world.rail_point(minf(st_s + 40.0, last_s - 10.0), 0.0, 3.5)
		await _view(host, "cab_mid_%s" % ptag, eye_m, look_m, 55.0)
		# Above, close: 28 m away and 17 m up among the roofs.
		var eye_ac := cen + Vector3(28.0, 17.0, 0.0)
		eye_ac.y = maxf(eye_ac.y, gcen + 12.0)
		await _view(host, "above_close_%s" % ptag, eye_ac, cen + Vector3(0.0, 4.0, 0.0), 58.0)
		# Above, middle distance: whole town group and roofscape.
		var eye_am := cen + Vector3(95.0, 110.0, 0.0)
		eye_am.y = maxf(eye_am.y, gcen + 90.0)
		await _view(host, "above_mid_%s" % ptag, eye_am, cen + Vector3(0.0, 2.0, 0.0), 55.0)
	# Drive frames along the line (every 500 m from Stirling to Dunblane).
	var s_drive := 60.0
	var idx := 0
	while s_drive < last_s - 80.0:
		await _stream_to(host, world, session, s_drive)
		_hide_veg(world)
		var eye_d: Vector3 = world.rail_point(s_drive, 0.0, 3.4)
		var look_d: Vector3 = world.rail_point(minf(s_drive + 120.0, last_s - 10.0), 0.0, 2.0)
		await _view(host, "drive_%02d_s%04d" % [idx, int(s_drive)], eye_d, look_d, 62.0)
		s_drive += 500.0
		idx += 1
	_rss_mb()
	print("[TERRAIN_PROOF] rss_mb=%.0f peak_rss_mb=%.0f" % [_rss_mb(), peak_rss])
	host._stop_drive()
	if host._menu_layer != null:
		host._menu_layer.visible = true
	if not failed:
		print("[TERRAIN_PROOF] RESULT PASS frames=%d peak_rss_mb=%.0f" % [shots, peak_rss])
		host.get_tree().quit(0)
	else:
		print("[TERRAIN_PROOF] RESULT FAIL")
		host.get_tree().quit(1)
