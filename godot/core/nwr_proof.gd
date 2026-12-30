extends RefCounted
# NWR Track Model proof (OW_NWR_PROOF=<dir>, OW_NWR_ZIP=<zip>), run from main.gd.
# Imports a made-up Track Model zip, checks bad-file errors, index build and
# reuse, plans Stirling - Dunblane from NWR link geometry on the map, then
# drives the route on All sources, NWR only and OSM only. Checks the source
# report rows for all three modes and that the NWR only HUD shows a next
# station, a next signal and the gradient. Saves map and driving frames,
# prints the source report, profile and memory. Temporary output only: delete
# the folder after the run.

var failed := false
var dir := ""
var shots := 0
var zip := ""

const P_START := {"picked_lat": 56.11965, "picked_lon": -3.9343, "snapped_lat": 56.11965, "snapped_lon": -3.9343, "name": "Stirling", "snap_m": NAN}
const P_END := {"picked_lat": 56.18584, "picked_lon": -3.96571, "snapped_lat": 56.18584, "snapped_lon": -3.96571, "name": "Dunblane", "snap_m": NAN}


func _fail(note: String) -> void:
	failed = true
	print("[NWR_PROOF] FAIL: %s" % note)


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


func _plan_mode(host, m, mode: String) -> Dictionary:
	if host._menu_layer != null:
		host._menu_layer.visible = true
	if host.menu != null:
		host.menu.visible = false
	m.visible = true
	m.queue_redraw()
	await host._frames(6)
	host.store.settings["map_source"] = mode
	host.store.settings["nwr_zip"] = zip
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
	return m._plan


func _print_plan(tag: String, m) -> void:
	var p: Dictionary = m._plan
	print("[NWR_PROOF] %s plan: state=%s source=%s len=%.0f m way_count=%d points=%d can_drive=%s start_snap=%.0f end_snap=%.0f error='%s' warnings=%s" % [
		tag, str(m._preview_state), str(p.get("source", "(OSM)")), float(p.get("length_m", 0.0)), int(p.get("way_count", 0)),
		int(p.get("points", PackedFloat64Array()).size() / 2), str(p.get("can_drive", false)),
		float(p.get("start_snap_m", 0.0)), float(p.get("end_snap_m", 0.0)), str(m._preview_error), str(p.get("warnings", []))])


func _drive_mode(host, m, mode: String, tag: String) -> void:
	var plan: Dictionary = await _plan_mode(host, m, mode)
	_print_plan(tag, m)
	if m._preview_state != "ready" or plan.is_empty():
		_fail("%s: no map plan (state=%s error=%s)" % [tag, str(m._preview_state), str(m._preview_error)])
		return
	await _shot(host, "%s_map_plan.png" % tag)
	if not bool(plan.get("can_drive", false)):
		_fail("%s: plan can_drive=false (snap %.0f / %.0f m)" % [tag, float(plan.get("start_snap_m", 0.0)), float(plan.get("end_snap_m", 0.0))])
		return
	var point: Dictionary = m._make_drive_point()
	m._on_start_driving()
	var ready: bool = await host._wait_drive_ready(600.0)
	if not ready or host.session == null or host.world == null or host.path == null:
		_fail("%s: no driving session (note='%s')" % [tag, str(host._load_note)])
		return
	var world = host.world
	var session = host.session
	var path = host.path
	await host._frames(10)
	var st: Dictionary = world.stats()
	print("[NWR_PROOF] %s world: nwr_active=%s nwr_links_loaded=%d nwr_links_dropped_osm=%d nwr_switches_found=%d used=%d fallback=%d profile_source=%d profile_links=%d profile_joints=%d grad_min=%.2f%% grad_max=%.2f%% joint_step_max=%.2f%%" % [
		tag, str(st.get("nwr_active", false)), int(st.get("nwr_links_loaded", 0)), int(st.get("nwr_links_dropped_osm", 0)),
		int(st.get("nwr_switches_found", 0)), int(st.get("nwr_switches_used", 0)), int(st.get("nwr_switches_fallback", 0)),
		int(st.get("nwr_profile_source", 0)), int(st.get("nwr_profile_links", 0)), int(st.get("nwr_profile_joints", 0)),
		float(st.get("nwr_grad_min_pct", 0.0)), float(st.get("nwr_grad_max_pct", 0.0)), float(st.get("nwr_joint_step_max_pct", 0.0))])
	var rep := str(world.source_report())
	print("[NWR_PROOF] %s report:\n%s" % [tag, rep])
	# Every mode must name the source of each data type on its own row.
	for row in ["Route:", "Other rails:", "Terrain:", "Stations:", "Signals:", "Lineside:"]:
		if rep.find(row) < 0:
			_fail("%s: source report has no '%s' row" % [tag, row])
	if tag == "02_nwr_only":
		for need in ["Map source: NWR only", "Other rails: NWR links only", "OpenStreetMap rail is off", "Terrain: Copernicus DEM only", "OpenStreetMap land cover and water are off", "Stations: OpenStreetMap", "Signals: OpenStreetMap", "Lineside: OpenStreetMap"]:
			if rep.find(need) < 0:
				_fail("02_nwr_only: source report missing '%s'" % need)
	var note := str(world.nwr_note())
	if note != "":
		print("[NWR_PROOF] %s nwr_note: %s" % [tag, note])
	print("[NWR_PROOF] %s stats: route_len=%.0f m track_len=%.0f m ways=%d frogs=%d crossings=%d stations=%d platforms=%d" % [
		tag, float(st.get("routes_last_s", 0.0)) - float(st.get("routes_first_s", 0.0)), float(st.get("track_len", 0.0)),
		int(st.get("ways", 0)), int(st.get("frogs", 0)), int(st.get("crossings", 0)), int(st.get("stations", 0)), int(st.get("platforms", 0))])
	# Drive a stretch where a station and a signal both lie ahead, so the frame
	# shows the track ahead and the HUD with a next station, signal and grade.
	var drive_s := minf(path.length - 60.0, 220.0)
	for cand in [220.0, 350.0, 500.0, 700.0, 900.0, 1200.0, 1600.0, 2000.0]:
		if float(cand) < path.length - 120.0:
			var nsx: Dictionary = session._next_station_ahead(float(cand))
			var nsg: Dictionary = session._next_signal_ahead(float(cand), path.speed_limit_for(float(cand), session.sim.consist_length()))
			if not nsx.is_empty() and bool(nsg.get("known", false)) and float(nsg.get("dist_m", 0.0)) > 250.0 and float(nsx.get("dist_m", 0.0)) > 150.0:
				drive_s = float(cand)
				break
	session.sim.set_s_front(drive_s)
	session.sim.set_throttle(5)
	session.sim.set_speed_mps(20.0)
	session.refresh_view()
	var s0: float = session.sim.get_s_front()
	for i in range(30):
		await host.get_tree().process_frame
	await RenderingServer.frame_post_draw
	var s1: float = session.sim.get_s_front()
	var nst: Dictionary = session._next_station_ahead(s1)
	var nsig: Dictionary = session._next_signal_ahead(s1, path.speed_limit_for(s1, session.sim.consist_length()))
	var grd: float = float(path.sample(s1).get("grade", 0.0))
	var hv: Dictionary = session.hud.last_values if session.hud != null else {}
	print("[NWR_PROOF] %s hud: s=%.0f station='%s' (%.0f m) signal_known=%s aspect='%s' (%.0f m) grade=%.2f%% | HUD STATION='%s' SIGNAL='%s' GRADE='%s' | stations_ahead=%d signals_ahead=%d" % [
		tag, s1, str(nst.get("name", "")), float(nst.get("dist_m", 0.0)), str(nsig.get("known", false)), str(nsig.get("aspect", "")), float(nsig.get("dist_m", 0.0)), grd,
		str(hv.get("STATION", "")), str(hv.get("SIGNAL", "")), str(hv.get("GRADE", "")), session._stations_ahead.size(), session._signals_ahead.size()])
	if tag == "02_nwr_only":
		if nst.is_empty() or str(nst.get("name", "")) == "" or str(hv.get("STATION", "--")) == "--":
			_fail("02_nwr_only: HUD has no next station ahead (HUD STATION='%s')" % str(hv.get("STATION", "")))
		if not bool(nsig.get("known", false)) or str(hv.get("SIGNAL", "No signal ahead")) == "No signal ahead":
			_fail("02_nwr_only: HUD has no next signal ahead (HUD SIGNAL='%s')" % str(hv.get("SIGNAL", "")))
		if str(hv.get("GRADE", "")) == "":
			_fail("02_nwr_only: HUD has no gradient")
	print("[NWR_PROOF] %s drive: s %.1f -> %.1f m speed=%.1f km/h rss=%.0f MB" % [tag, s0, s1, session.sim.speed_kmh(), _rss_mb()])
	await _shot(host, "%s_drive.png" % tag)
	session.sim.set_throttle(0)
	session.sim.set_speed_mps(0.0)
	host._stop_drive()
	await host._frames(3)
	if host._menu_layer != null:
		host._menu_layer.visible = true
	if host.menu != null:
		host.menu.visible = false
	m.visible = true
	m.queue_redraw()
	await host._frames(4)


func run(host, out_dir: String) -> void:
	dir = out_dir
	DirAccess.make_dir_recursive_absolute(dir)
	zip = OS.get_environment("OW_NWR_ZIP").strip_edges()
	if zip == "" or not FileAccess.file_exists(zip):
		_fail("OW_NWR_ZIP is not set or missing: '%s'" % zip)
		host.get_tree().quit(1)
		return
	host._ensure_env()
	host._open_menu()
	await host._frames(4)
	var store0 = host.store
	if store0 != null:
		store0.settings["ow_time_mode"] = "Fixed"
		store0.settings["ow_fixed_hour"] = 12.0
		store0.settings["time_of_day"] = 12.0
		store0.settings["ow_weather_mode"] = "Preset"
		store0.settings["ow_weather_preset"] = "clear"
		store0.settings["weather"] = "Clear"
		host._on_options_changed()
		if host.conditions != null:
			host.conditions.sync_weather(0.0)
			host.conditions._blend = 1.0
			if not host.conditions._to.is_empty():
				host.conditions.shown = host.conditions._to.duplicate(true)
				host.conditions.weather_state = host.conditions.shown
	var menu = host.menu
	var store = host.store
	var m = host.map_screen
	if menu == null or store == null or m == null:
		_fail("menu, store or map screen missing")
		host.get_tree().quit(1)
		return
	# 1. Bad files must give a clear error, not a crash.
	var bad := "/tmp/ow_nwr_bad.zip"
	var bf := FileAccess.open(bad, FileAccess.WRITE)
	bf.store_string("this is not a Track Model zip")
	bf.close()
	var b1: Dictionary = menu.nwr_import_zip(bad)
	print("[NWR_PROOF] bad zip: ok=%s error='%s' status='%s'" % [str(b1.get("ok", false)), str(b1.get("error", "")), str(String(b1.get("status_text", "")).substr(0, 180))])
	if bool(b1.get("ok", false)):
		_fail("a non-zip file was accepted")
	var b2: Dictionary = menu.nwr_import_zip("/tmp/ow_nwr_missing_file.zip")
	print("[NWR_PROOF] missing file: ok=%s error='%s'" % [str(b2.get("ok", false)), str(b2.get("error", ""))])
	if bool(b2.get("ok", false)):
		_fail("a missing zip was accepted")
	# 2. Import the good made-up zip; check counts, status, saved path, index reuse.
	var t0 := Time.get_ticks_msec()
	var r1: Dictionary = menu.nwr_import_zip(zip)
	print("[NWR_PROOF] import: ok=%s links=%d nodes=%d switch=%d diamond=%d has_z=%s index_hit=%s open_ms=%.1f index='%s'" % [
		str(r1.get("ok", false)), int(r1.get("links", 0)), int(r1.get("nodes", 0)), int(r1.get("switches", 0)), int(r1.get("diamonds", 0)),
		str(r1.get("has_z", false)), str(r1.get("index_hit", false)), float(r1.get("open_ms", 0.0)), str(r1.get("index_path", ""))])
	print("[NWR_PROOF] status line: %s" % str(menu._nwr_lines[0]))
	print("[NWR_PROOF] status line 2: %s" % str(menu._nwr_lines[1]))
	print("[NWR_PROOF] settings saved: nwr_zip=%s" % str(store.settings.get("nwr_zip", "")))
	if not bool(r1.get("ok", false)) or int(r1.get("links", 0)) <= 0 or int(r1.get("nodes", 0)) <= 0:
		_fail("good zip import failed")
	if str(store.settings.get("nwr_zip", "")) != zip:
		_fail("nwr_zip was not saved in settings")
	var idx := str(r1.get("index_path", ""))
	if idx == "" or not FileAccess.file_exists(idx):
		_fail("index file missing on disk: '%s'" % idx)
	var r2: Dictionary = menu.nwr_import_zip(zip)
	print("[NWR_PROOF] second open: index_hit=%s open_ms=%.2f links=%d nodes=%d" % [str(r2.get("index_hit", false)), float(r2.get("open_ms", 0.0)), int(r2.get("links", 0)), int(r2.get("nodes", 0))])
	if not bool(r2.get("index_hit", false)) or float(r2.get("open_ms", 0.0)) > 250.0:
		_fail("second open did not reuse the index quickly")
	# 3. Options: "Map source" row cycles All -> NWR only -> OSM only -> All.
	var ms_row := -1
	for i in range(menu.OPT_ROWS.size()):
		if str(menu.OPT_ROWS[i].get("key", "")) == "map_source":
			ms_row = i
	print("[NWR_PROOF] options Map source row=%d caption='%s'" % [ms_row, str(menu.OPT_ROWS[ms_row].get("caption", "")) if ms_row >= 0 else "(missing)"])
	var seq: Array = [str(menu._opt_value("map_source"))]
	for i in range(3):
		menu._opt_step(ms_row, 1)
		seq.append(str(menu._opt_value("map_source")))
	print("[NWR_PROOF] options Map source cycle: %s" % str(seq))
	if seq != ["All", "NWR only", "OSM only", "All"]:
		_fail("Map source row did not cycle correctly: %s" % str(seq))
	# 4. Drive the route in all three Map source modes.
	await _drive_mode(host, m, "All", "01_all")
	await _drive_mode(host, m, "NWR only", "02_nwr_only")
	await _drive_mode(host, m, "OSM only", "03_osm_only")
	host._stop_drive()
	if host._menu_layer != null:
		host._menu_layer.visible = true
	if not failed:
		print("[NWR_PROOF] RESULT PASS frames=%d rss_end=%.0f MB" % [shots, _rss_mb()])
		host.get_tree().quit(0)
	else:
		print("[NWR_PROOF] RESULT FAIL")
		host.get_tree().quit(1)
