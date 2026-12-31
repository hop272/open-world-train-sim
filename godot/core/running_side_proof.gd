extends RefCounted
# Running side proof (OW_RUN_SIDE_PROOF=<dir>): loads one real route
# (OW_RUN_SIDE_SCEN=tuebingen, default stirling) and shows which side the train
# and the signals use.
#   OW_NWR_ZIP=<zip> starts Stirling with the NWR Track Model (Great Britain).
#   OW_COUNTRY=XX forces a country, to check the rule both ways.
# Prints the running side, the country, the lateral shift onto the running line
# and the side of every signal. Saves frames: overhead on the running line, a
# side view of the train with the other line, the signal from across the track
# and the cab approach. Delete the output folder after the run.

var failed := false
var dir := ""
var shots := 0
var no_shots := false

# Stirling to Dunblane plan points (NWR Track Model), as on the map screen.
const P_START := {"picked_lat": 56.11965, "picked_lon": -3.9343, "snapped_lat": 56.11965, "snapped_lon": -3.9343, "name": "Stirling", "snap_m": NAN}
const P_END := {"picked_lat": 56.18584, "picked_lon": -3.96571, "snapped_lat": 56.18584, "snapped_lon": -3.96571, "name": "Dunblane", "snap_m": NAN}


func _fail(note: String) -> void:
	failed = true
	print("[RUN_SIDE] FAIL: %s" % note)


func _shot(host, fname: String) -> void:
	if no_shots:
		return
	for i in range(2):
		await host.get_tree().process_frame
	await RenderingServer.frame_post_draw
	await host._save(dir, fname)
	shots += 1


func run(host, out_dir: String) -> void:
	dir = out_dir
	DirAccess.make_dir_recursive_absolute(dir)
	no_shots = OS.get_environment("OW_RUN_SIDE_NO_SHOTS").strip_edges() != ""
	var scen := OS.get_environment("OW_RUN_SIDE_SCEN").strip_edges().to_lower()
	if scen == "":
		scen = "stirling"
	if scen == "tuebingen":
		OS.set_environment("OW_DEBUG_POINT", "tuebingen")
	host._ensure_env()
	host._open_menu()
	await host._frames(4)
	var store = host.store
	var zip := OS.get_environment("OW_NWR_ZIP").strip_edges()
	if store != null:
		store.settings["ow_time_mode"] = "Fixed"
		store.settings["ow_fixed_hour"] = 11.0
		store.settings["time_of_day"] = 11.0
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
		if scen == "stirling":
			store.settings["map_source"] = "NWR only"
			store.settings["nwr_zip"] = zip
		else:
			store.settings["map_source"] = "OSM only"
			store.settings["nwr_zip"] = ""
	var menu = host.menu
	var m = host.map_screen
	if menu == null:
		_fail("menu missing")
		host.get_tree().quit(1)
		return
	var ready := false
	if scen == "stirling":
		# Plan Stirling - Dunblane on NWR only from the map screen.
		if m == null or store == null or zip == "" or not FileAccess.file_exists(zip):
			_fail("map screen, store or OW_NWR_ZIP missing")
			host.get_tree().quit(1)
			return
		var r1: Dictionary = menu.nwr_import_zip(zip)
		print("[RUN_SIDE] nwr import ok=%s links=%d nodes=%d" % [str(r1.get("ok", false)), int(r1.get("links", 0)), int(r1.get("nodes", 0))])
		if host._menu_layer != null:
			host._menu_layer.visible = true
		menu.visible = false
		m.visible = true
		m.queue_redraw()
		await host._frames(6)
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
		print("[RUN_SIDE] plan Stirling-Dunblane: source=%s len=%.0f m links=%d" % [
			str(m._plan.get("source", "")), float(m._plan.get("length_m", 0.0)), int(m._plan.get("links_used", 0))])
		m._on_start_driving()
		ready = await host._wait_drive_ready(600.0)
	else:
		menu.start_requested.emit(1, "scenario_" + scen)
		for _w in range(120):
			await host._frames(1)
			if host._load_state != "done":
				break
		ready = await host._wait_drive_ready(600.0)
	if not ready or host.session == null or host.world == null or host.path == null:
		_fail("no driving session for %s (note='%s')" % [scen, str(host._load_note)])
		host.get_tree().quit(1)
		return
	var world = host.world
	var session = host.session
	var path = host.path
	host._freeze()
	host._proof_set_weather("clear")
	var st: Dictionary = world.stats()
	var side := int(st.get("running_side", 1))
	var country := str(st.get("running_country", ""))
	var samples := int(st.get("running_samples", 0))
	var pl := int(st.get("running_parallel_left", 0))
	var pr := int(st.get("running_parallel_right", 0))
	var pn := int(st.get("running_parallel_none", 0))
	var hand := "left" if side < 0 else "right"
	var tag := "%s_%s" % [scen, hand]
	print("[RUN_SIDE] route=%s country=%s hand=%s side=%d shift_max_m=%.2f samples=%d parallel_left=%d parallel_right=%d none=%d" % [
		scen, country if country != "" else "unknown", hand, side,
		float(st.get("running_shift_max", 0.0)), samples, pl, pr, pn])
	var first_s: float = float(world.route_first_s())
	var last_s: float = float(world.route_last_s())
	var cp: Dictionary = world.curve_proof(first_s, last_s)
	print("[RUN_SIDE] curve: route_before=%.2f route_after=%.2f deg mean=%.3f gap=%.3f m" % [
		float(cp.get("max_angle_before", 0.0)), float(cp.get("max_angle_after", 0.0)),
		float(cp.get("mean_angle_after", 0.0)), float(cp.get("max_route_track_gap", 0.0))])
	var sp: Dictionary = world.start_platform()
	print("[RUN_SIDE] start_platform found=%s station='%s' osm=%d s0=%.1f s1=%.1f stop_s=%.1f" % [
		str(sp.get("found", false)), str(sp.get("station", "")), int(sp.get("osm_id", 0)),
		float(sp.get("s0", 0.0)), float(sp.get("s1", 0.0)), float(sp.get("stop_s", 0.0))])
	# Signals: lateral position from the driven line (+ = left of travel).
	var sinf: Dictionary = world.scenery_info()
	var marks: Array = sinf.get("signal_marks", [])
	var sig_left := 0
	var sig_right := 0
	var sig_best := {}
	var sig_best_d := 1e20
	for sm in marks:
		var mpos := Vector3(float(sm["x"]), float(sm["y"]), float(sm["z"]))
		var sps: float = host._path_s_near(mpos.x, mpos.z)
		var ws: float = sps + first_s
		var p0: Vector3 = world.rail_point(ws, 0.0, 0.0)
		var latv: Vector3 = world.rail_point(ws, 1.0, 0.0) - p0
		var lat: float = (mpos - p0).dot(latv.normalized())
		if lat >= 0.0:
			sig_left += 1
		else:
			sig_right += 1
		# Prefer a signal that stands close beside the driven line (2..7 m).
		var near_pen: float = maxf(0.0, absf(lat) - 6.0)
		var gap: float = near_pen * 60.0 + absf(sps - 220.0)
		if gap < sig_best_d and sps > 60.0 and sps < path.length - 140.0:
			sig_best_d = gap
			sig_best = {"s": ws, "sps": sps, "pos": mpos, "lat": lat}
	var sig_on_side := sig_left if side < 0 else sig_right
	var sig_off_side := sig_right if side < 0 else sig_left
	print("[RUN_SIDE] signals={osm:%d placed:%d skipped:%d} left_of_line=%d right_of_line=%d driver_side=%d other_side=%d" % [
		int(sinf.get("signals_osm", 0)), int(sinf.get("signals_placed", 0)), int(sinf.get("signals_skipped", 0)),
		sig_left, sig_right, sig_on_side, sig_off_side])
	if not sig_best.is_empty():
		print("[RUN_SIDE] signal frame at path_s=%.1f lateral=%.2f m (%s of the line)" % [
			float(sig_best["sps"]), float(sig_best["lat"]), "left" if float(sig_best["lat"]) >= 0.0 else "right"])
	# Checks: the route has the other running line on the non-driver side, and
	# every signal stands on the driver's side.
	var ok_route := (pr > pl) if side < 0 else (pl > pr)
	var ok_signals := sig_on_side > 0 and sig_off_side == 0
	print("[RUN_SIDE] check route_side=%s signals_side=%s" % [str(ok_route), str(ok_signals)])
	if not ok_route:
		_fail("route is not on the %s-hand line: parallel_left=%d parallel_right=%d" % [hand, pl, pr])
	if not ok_signals:
		_fail("signals not all on the driver's side: driver_side=%d other_side=%d" % [sig_on_side, sig_off_side])
	# ---- frames ----
	session.set_camera_mode("chase")
	session.sim.set_throttle(0)
	session.sim.set_brake(0)
	session.sim.set_speed_mps(0.0)
	var lat0 := 56.11965 if scen == "stirling" else 48.5155
	var lon0 := -3.9343 if scen == "stirling" else 9.0555
	var pf: Vector3 = world.rail_point(first_s + 5.0, 0.0, 0.0)
	var pl2: Vector3 = world.rail_point(last_s - 5.0, 0.0, 0.0)
	print("[RUN_SIDE] route ends: start=%.6f,%.6f end=%.6f,%.6f" % [
		lat0 - pf.z / 110574.0, lon0 + pf.x / (111320.0 * cos(deg_to_rad(lat0))),
		lat0 - pl2.z / 110574.0, lon0 + pl2.x / (111320.0 * cos(deg_to_rad(lat0)))])
	var s_start: float = clampf(float(session.sim.get_s_front()), 40.0, path.length - 60.0)
	var s_mid: float = clampf(path.length * 0.55, 120.0, path.length - 120.0)
	session.rig.visible = true
	session.hud.visible = false
	session.minimap.visible = false
	# 1. Overhead at the start, then at mid-route. Travel is up the image, so the
	#    left-hand line is on the image left and the right-hand line on the right.
	var fi := 1
	for s_view in [s_start, s_mid]:
		var sv: float = float(s_view)
		var sw: float = sv + first_s
		var p0s: Vector3 = world.rail_point(sw, 0.0, 0.0)
		var fwd: Vector3 = (world.rail_point(sw + 10.0, 0.0, 0.0) - p0s).normalized()
		print("[RUN_SIDE] overhead %d at path_s=%.1f geo=%.6f,%.6f heading=(%.2f,%.2f)" % [
			fi, sv, lat0 - p0s.z / 110574.0, lon0 + p0s.x / (111320.0 * cos(deg_to_rad(lat0))), fwd.x, fwd.z])
		session.sim.set_s_front(sv)
		session.refresh_view()
		await host._frames(4)
		var top_eye: Vector3 = p0s + Vector3(0.0, 30.0, 0.0) - fwd * 4.0
		var top_look: Vector3 = p0s + fwd * 4.0
		host._cam(top_eye, top_look, 52.0, fwd)
		await host._frames(4)
		host._cam(top_eye, top_look, 52.0, fwd)
		await _shot(host, tag + ("_01_overhead_start.png" if fi == 1 else "_02_overhead_double.png"))
		fi += 1
	# 3. Side view at mid-route from the driver's side of the running line: the
	#    train sits on the near line, the other running line is behind it.
	var swm: float = s_mid + first_s
	session.sim.set_s_front(s_mid)
	session.refresh_view()
	await host._frames(4)
	# rail_point lateral: + = left of travel, so the driver's side is -side.
	var eye_side: Vector3 = world.rail_point(swm - 24.0, -side * 9.0, 10.5)
	var side_look: Vector3 = world.rail_point(swm + 2.0, 0.0, 2.5)
	host._cam(eye_side, side_look, 56.0)
	await host._frames(4)
	host._cam(eye_side, side_look, 56.0)
	await _shot(host, tag + "_03_side.png")
	# 4. The signal from across the track, the train and both lines in view.
	if not sig_best.is_empty():
		var sig_s: float = float(sig_best["sps"])
		var sig_pos: Vector3 = sig_best["pos"]
		session.sim.set_s_front(clampf(sig_s - 55.0, 20.0, path.length - 20.0))
		session.refresh_view()
		# Look at the signal from across the track (opposite the driver's side).
		var eye_sig: Vector3 = world.rail_point(float(sig_best["s"]) - 16.0, side * 10.0, 4.6)
		host._cam(eye_sig, Vector3(sig_pos.x, sig_pos.y + 3.4, sig_pos.z), 52.0)
		await host._frames(6)
		host._cam(eye_sig, Vector3(sig_pos.x, sig_pos.y + 3.4, sig_pos.z), 52.0)
		await _shot(host, tag + "_04_signal_outside.png")
		# 4. Cab approach: the signal head on the driver's side of the windscreen.
		session.rig.visible = true
		session.hud.visible = true
		session.minimap.visible = true
		session.set_camera_mode("cab")
		session.reset_look()
		session.sim.set_throttle(0)
		session.sim.set_brake(0)
		session.sim.set_speed_mps(0.0)
		session.sim.set_s_front(clampf(sig_s - 42.0, 20.0, path.length - 20.0))
		session.refresh_view()
		await host._frames(8)
		session.refresh_view()
		await _shot(host, tag + "_05_cab_signal.png")
	else:
		print("[RUN_SIDE] no signal in reach: signal frames skipped")
	session.set_camera_mode("chase")
	host._stop_drive()
	if host._menu_layer != null:
		host._menu_layer.visible = true
	if not failed:
		print("[RUN_SIDE] RESULT PASS frames=%d" % shots)
		host.get_tree().quit(0)
	else:
		print("[RUN_SIDE] RESULT FAIL")
		host.get_tree().quit(1)
