extends RefCounted
# Placement proof (OW_PLACE_PROOF=<dir>, OW_NWR_ZIP=<zip>): Stirling - Dunblane
# on NWR only. Saves fixed cameras for three scenery placement checks:
#   * the two running tracks at Stirling station (duplicate rails),
#   * the signal beside the line and its mast base (signal offset),
#   * river and loch water near the line (water level and outline).
# Set OW_PLACE_SHOTS=station,signal,water or single names to limit the frames.
# Delete the output folder after the run.

var failed := false
var dir := ""
var shots := 0
var only: Array = []

const P_START := {"picked_lat": 56.11965, "picked_lon": -3.9343, "snapped_lat": 56.11965, "snapped_lon": -3.9343, "name": "Stirling", "snap_m": NAN}
const P_END := {"picked_lat": 56.18584, "picked_lon": -3.96571, "snapped_lat": 56.18584, "snapped_lon": -3.96571, "name": "Dunblane", "snap_m": NAN}
# One point inside each mapped water body near the line, in world-local metres
# (x east, z south): the part of the body nearest the driven line, taken from the
# route samples printed by this proof in the NWR-only Stirling - Dunblane plan.
const WATER_SPOTS := [
	["river_forth", -39.0, -856.0],    # River Forth polygon, 7 m from the line
	["allan_line", -974.0, -2865.0],   # Allan Water river way (width=7), 3 m from the line
	["allan_river2", -1379.0, -4404.0], # long Allan Water polygon, 24 m from the line
	["dunblane_burn", -1809.0, -6884.0], # river polygon at Dunblane, 2 m from the line
	["dunblane_weir", -1954.0, -7496.0], # river polygon at Dunblane, 44 m from the line
]


func _fail(note: String) -> void:
	failed = true
	print("[PLACE] FAIL: %s" % note)


func _want(name: String) -> bool:
	if only.is_empty():
		return true
	for k in only:
		if name == k or name.begins_with(k):
			return true
	return false


func _shot(host, fname: String) -> void:
	await RenderingServer.frame_post_draw
	await host._save(dir, fname)
	shots += 1


func _stream_to(host, world, session, sim_s: float) -> void:
	# Move the train and build the stream window around it in one go.
	session.sim.set_s_front(clampf(sim_s, 20.0, float(world.route_last_s()) - 40.0))
	session.sim.set_speed_mps(0.0)
	session.refresh_view()
	var first_s: float = float(world.route_first_s())
	world.update_stream(float(session.sim.get_s_front()) + first_s, true)
	await host.get_tree().process_frame
	var st: Dictionary = world.stream_stats()
	print("[PLACE] stream at s=%.0f: loaded=%d queued=%d" % [float(session.sim.get_s_front()), int(st.get("loaded_count", 0)), int(st.get("queued_count", 0))])


func _view(host, name: String, eye: Vector3, look: Vector3, fov: float) -> void:
	if OS.get_environment("OW_PLACE_SKIP_VIEWS") != "":
		print("[PLACE] view=%s skipped (no frame)" % name)
		return
	host._cam(eye, look, fov)
	await host._frames(2)
	host._cam(eye, look, fov)
	await _shot(host, name + ".png")
	print("[PLACE] view=%s eye=(%.2f,%.2f,%.2f) look=(%.2f,%.2f,%.2f)" % [name, eye.x, eye.y, eye.z, look.x, look.y, look.z])


func run(host, out_dir: String) -> void:
	dir = out_dir
	DirAccess.make_dir_recursive_absolute(dir)
	var spec := OS.get_environment("OW_PLACE_SHOTS").strip_edges()
	if spec != "":
		for k in spec.split(",", false):
			only.append(k.strip_edges())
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
	print("[PLACE] import: ok=%s links=%d nodes=%d" % [str(r1.get("ok", false)), int(r1.get("links", 0)), int(r1.get("nodes", 0))])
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
	m._start = P_START.duplicate(true)
	m._end = P_END.duplicate(true)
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
	m._on_start_driving()
	var ready: bool = await host._wait_drive_ready(600.0)
	if not ready or host.session == null or host.world == null or host.path == null:
		_fail("no driving session (note='%s')" % str(host._load_note))
		host.get_tree().quit(1)
		return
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
	var first_s: float = float(world.route_first_s())
	var st: Dictionary = world.stats()
	var side := int(st.get("running_side", 1))
	var ws_info: Dictionary = world.scenery_info()
	var marks: Array = ws_info.get("signal_marks", [])
	print("[PLACE] route first_s=%.1f len=%.1f side=%d signals=%d water_tris=%d" % [first_s, path.length, side, marks.size(), int(ws_info.get("water_tris", 0))])
	print("[PLACE] tracks: edges=%d len=%.0f m, tris: ballast=%d sleepers=%d rails=%d steel=%d" % [int(st.get("track_edges", 0)), float(st.get("track_len", 0.0)), int(st.get("ballast_tris", 0)), int(st.get("sleeper_tris", 0)), int(st.get("rail_tris", 0)), int(st.get("steel_tris", 0))])

	# ---- station: the two tracks and the platform at the route start ----
	if _want("station"):
		var s0: float = clampf(float(session.sim.get_s_front()), 40.0, path.length - 60.0)
		await _stream_to(host, world, session, s0)
		var ws0: float = s0 + first_s
		var eye: Vector3 = world.rail_point(ws0 - 8.0, 0.0, 24.0)
		var look: Vector3 = world.rail_point(ws0 + 14.0, 0.0, 0.0)
		await _view(host, "station_overhead", eye, look, 55.0)
		eye = world.rail_point(ws0 - 22.0, -side * 10.0, 4.2)
		look = world.rail_point(ws0 + 20.0, 0.0, 1.0)
		await _view(host, "station_tracks", eye, look, 58.0)

	# ---- signal: mast base and offset from the rails ----
	var sig_best := {}
	if _want("signal") and marks.size() > 0:
		var sig_best_d := 1e20
		for sm in marks:
			var mpos := Vector3(float(sm["x"]), float(sm["y"]), float(sm["z"]))
			var sps: float = host._path_s_near(mpos.x, mpos.z)
			var ws: float = sps + first_s
			var p0: Vector3 = world.rail_point(ws, 0.0, 0.0)
			var latv: Vector3 = world.rail_point(ws, 1.0, 0.0) - p0
			var lat: float = (mpos - p0).dot(latv.normalized())
			print("[PLACE] signal mark: path_s=%.1f lateral=%.2f m pos=(%.2f,%.2f,%.2f)" % [sps, lat, mpos.x, mpos.y, mpos.z])
			var near_pen: float = maxf(0.0, absf(lat) - 6.5)
			var gap: float = near_pen * 60.0 + absf(sps - 220.0)
			if gap < sig_best_d and sps > 60.0 and sps < path.length - 140.0:
				sig_best_d = gap
				sig_best = {"s": ws, "sps": sps, "pos": mpos, "lat": lat}
	if _want("signal") and not sig_best.is_empty():
		var sig_sps: float = float(sig_best["sps"])
		var sig_ws: float = float(sig_best["s"])
		var sig_pos: Vector3 = sig_best["pos"]
		var sig_lat: float = float(sig_best["lat"])
		print("[PLACE] signal at path_s=%.1f world_s=%.1f lateral=%.2f m (%s of line) pos=(%.2f,%.2f,%.2f)" % [
			sig_sps, sig_ws, sig_lat, "left" if sig_lat >= 0.0 else "right", sig_pos.x, sig_pos.y, sig_pos.z])
		await _stream_to(host, world, session, sig_sps)
		var rail_y: float = world.rail_level(sig_ws)
		# Low view from the other side of the line: base, mast and the rails.
		var eye_s: Vector3 = world.rail_point(sig_ws - 9.0, side * 7.5, 0.0)
		eye_s.y = rail_y + 2.0
		var look_s := Vector3(sig_pos.x, sig_pos.y + 1.3, sig_pos.z)
		await _view(host, "signal_side", eye_s, look_s, 52.0)
		# Overhead at the signal: mast base relative to sleepers and rails.
		var eye_o: Vector3 = world.rail_point(sig_ws - 3.0, sig_lat, 0.0)
		eye_o.y = rail_y + 9.0
		var look_o := Vector3(sig_pos.x, sig_pos.y + 0.5, sig_pos.z)
		await _view(host, "signal_overhead", eye_o, look_o, 48.0)

	# ---- water: river and loch surfaces at mapped places near the line ----
	if _want("water"):
		for spot in WATER_SPOTS:
			var sname: String = str(spot[0])
			if not _want(sname) and not only.is_empty() and not only.has("water"):
				continue
			if not only.is_empty() and not only.has("water") and not only.has(sname):
				continue
			var wp: Vector3 = Vector3(float(spot[1]), 0.0, float(spot[2]))
			var ps: float = host._path_s_near(wp.x, wp.z)
			await _stream_to(host, world, session, clampf(ps, 30.0, path.length - 50.0))
			var gy: float = float(world.ground_height(wp.x, wp.z))
			var nat: float = float(world.natural_height(wp.x, wp.z))
			var ws_w: float = clampf(ps, 30.0, path.length - 50.0) + first_s
			# Where the water spot lies relative to the line: lateral (+ = left) and along.
			var p0w: Vector3 = world.rail_point(ws_w, 0.0, 0.0)
			var fwdv: Vector3 = (world.rail_point(ws_w + 10.0, 0.0, 0.0) - p0w).normalized()
			var latv: Vector3 = world.rail_point(ws_w, 1.0, 0.0) - p0w
			var offv: Vector3 = wp - p0w
			var wlat: float = offv.dot(latv.normalized())
			var walong: float = offv.dot(fwdv)
			print("[PLACE] water=%s path_s=%.1f local=(%.0f,%.0f) ground=%.2f natural=%.2f lateral=%.0f along=%.0f" % [sname, ps, wp.x, wp.z, gy, nat, wlat, walong])
			# Top-down view that frames both the line and the water spot.
			var mid_ws: float = ws_w + walong * 0.5
			var mid: Vector3 = world.rail_point(mid_ws, wlat * 0.5, 0.0)
			var mid_y: float = float(world.ground_height(mid.x, mid.z))
			var cam_h: float = clampf(maxf(58.0, absf(wlat) * 0.8 + 40.0), 58.0, 170.0)
			var eye_o: Vector3 = Vector3(mid.x + 0.5, mid_y + cam_h, mid.z + 0.5)
			var look_o := Vector3(mid.x, mid_y, mid.z)
			await _view(host, "water_" + sname + "_overhead", eye_o, look_o, 52.0)
			if sname == "river_forth" or sname == "allan_river2":
				# Train-side view: from the cab window, looking ahead down the line
				# and towards the river beside it.
				var eye_l: Vector3 = world.rail_point(ws_w - 30.0, side * 3.0, 3.0)
				var look_l: Vector3 = (wp + fwdv * 12.0) if absf(wlat) <= 80.0 else world.rail_point(ws_w + 25.0, 0.0, 1.0)
				look_l.y = gy + 0.5 if absf(wlat) <= 80.0 else gy + 1.0
				await _view(host, "water_" + sname + "_low", eye_l, look_l, 55.0)

	session.set_camera_mode("chase")
	host._stop_drive()
	if host._menu_layer != null:
		host._menu_layer.visible = true
	if not failed:
		print("[PLACE] RESULT PASS frames=%d" % shots)
		host.get_tree().quit(0)
	else:
		print("[PLACE] RESULT FAIL")
		host.get_tree().quit(1)
