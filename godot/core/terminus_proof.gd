extends RefCounted
# Terminus overrun proof (OW_TERMINUS_PROOF=<dir>, OW_NWR_ZIP=<zip>,
# OW_PROOF_PHASE=nwr_cold|nwr_warm|osm_cold|osm_warm): Stirling - Dunblane from
# the map screen. Records how far the line and the train go past the last
# platform, runs the train at speed into the station and past it, and shows
# the train stops at the end of the line and at the buffer stop without
# clipping. Frames are saved for a look. Delete the folder after use.

const RouteTileStream = preload("res://core/route_tile_stream.gd")

var failed := false
var dir := ""
var shots := 0
var phase := ""

const P_START := {"picked_lat": 56.11965, "picked_lon": -3.9343, "snapped_lat": 56.11965, "snapped_lon": -3.9343, "name": "Stirling", "snap_m": NAN}
const P_END := {"picked_lat": 56.18584, "picked_lon": -3.96571, "snapped_lat": 56.18584, "snapped_lon": -3.96571, "name": "Dunblane", "snap_m": NAN}


func _fail(note: String) -> void:
	failed = true
	print("[TERMINUS_PROOF] FAIL: %s" % note)


func _rss() -> Dictionary:
	var out := {"rss": 0.0, "hwm": 0.0}
	var f := FileAccess.open("/proc/self/status", FileAccess.READ)
	if f == null:
		return out
	while not f.eof_reached():
		var l := f.get_line()
		var parts := l.split(" ", false)
		if parts.size() >= 2 and l.begins_with("VmRSS:"):
			out["rss"] = float(parts[1]) / 1024.0
		elif parts.size() >= 2 and l.begins_with("VmHWM:"):
			out["hwm"] = float(parts[1]) / 1024.0
	return out


func _snap(host, fname: String) -> void:
	for i in range(2):
		await host.get_tree().process_frame
	await RenderingServer.frame_post_draw
	var img: Image = host.get_viewport().get_texture().get_image()
	if img.get_width() != 1280 or img.get_height() != 720:
		img.resize(1280, 720, Image.INTERPOLATE_LANCZOS)
	img.save_png(dir.path_join(fname))
	shots += 1


func _wait_state(host, max_s: float) -> String:
	var t0 := Time.get_ticks_msec()
	while Time.get_ticks_msec() - t0 < int(max_s * 1000.0):
		await host.get_tree().process_frame
		if host._load_state == "done" and host.session != null and host.world != null and host.path != null:
			return "done"
		if host._load_state == "failed":
			return "failed"
	return "timeout"


func _settle_tiles(host, s_world: float) -> void:
	var world = host.world
	var ts = host._tile_stream
	var quiet := 0
	var last_loaded := -1
	# Frames are slow on the software renderer: wait with short sleeps and
	# pump a frame now and then so worker threads and tile data can run.
	for i in range(500):
		world.update_stream(s_world, false)
		if ts != null:
			ts.update(s_world, 30.0)
		if i % 40 == 39:
			await host.get_tree().process_frame
		else:
			OS.delay_msec(40)
		var ws: Dictionary = world.stream_stats()
		var loaded := int(ws.get("loaded_count", 0))
		if int(ws.get("queued_count", 0)) == 0 and loaded > 0 and loaded == last_loaded:
			quiet += 1
			if quiet >= 30:
				break
		else:
			quiet = 0
		last_loaded = loaded


func _snap_at(host, tag: String, fname: String, s_now: float, note: String) -> void:
	var session = host.session
	var world = host.world
	var first_s := float(world.route_first_s())
	session.refresh_view()
	await _settle_tiles(host, s_now + first_s)
	session.refresh_view()
	await host._frames(2)
	await _snap(host, fname)
	print("[TERMINUS_PROOF] %s %s s=%.1f speed=%.1f km/h throttle=%d brake=%d rss=%.0f MB %s" % [phase, tag, float(session.sim.get_s_front()), float(session.sim.speed_kmh()), int(session.sim.get_throttle()), int(session.sim.get_brake()), float(_rss()["rss"]), note])


func _finish(host, code: int) -> void:
	# Stop the tile worker threads first: they must not run during shutdown.
	if host._tile_stream != null:
		host._stop_tile_stream()
	await host.get_tree().process_frame
	host.get_tree().quit(code)


func run(host, out_dir: String) -> void:
	dir = out_dir
	DirAccess.make_dir_recursive_absolute(dir)
	phase = OS.get_environment("OW_PROOF_PHASE").strip_edges()
	if phase == "":
		phase = "nwr_cold"
	var is_nwr := phase.begins_with("nwr")
	var zip := OS.get_environment("OW_NWR_ZIP").strip_edges()
	if is_nwr and (zip == "" or not FileAccess.file_exists(zip)):
		_fail("OW_NWR_ZIP is not set or missing: '%s'" % zip)
		await _finish(host, 1)
		return
	host._ensure_env()
	host._open_menu()
	await host._frames(4)
	var m = host.map_screen
	if host.store == null or host.menu == null or m == null:
		_fail("store, menu or map screen missing")
		await _finish(host, 1)
		return
	# NWR import is needed for the map preview even in OSM runs: NWR only for
	# nwr_*, OSM only for osm_*.
	if zip != "" and FileAccess.file_exists(zip):
		var r1: Dictionary = host.menu.nwr_import_zip(zip)
		print("[TERMINUS_PROOF] %s import: ok=%s links=%d nodes=%d" % [phase, str(r1.get("ok", false)), int(r1.get("links", 0)), int(r1.get("nodes", 0))])
	if host._menu_layer != null:
		host._menu_layer.visible = true
	host.menu.visible = false
	m.visible = true
	m.queue_redraw()
	await host._frames(6)
	host.store.settings["map_source"] = "NWR only" if is_nwr else "OSM only"
	host.store.settings["nwr_zip"] = zip
	host.store.settings["ow_time_mode"] = "Fixed"
	host.store.settings["ow_fixed_hour"] = 12.0
	host.store.settings["time_of_day"] = 12.0
	host.store.settings["ow_weather_mode"] = "Preset"
	host.store.settings["ow_weather_preset"] = "clear"
	host.store.settings["weather"] = "Clear"
	if host.conditions != null:
		host.conditions.sync_weather(0.0)
		host.conditions._blend = 1.0
	m._plan = {}
	m._plan_pending = false
	m._preview_state = ""
	m._preview_error = ""
	m._start = P_START.duplicate(true)
	m._end = P_END.duplicate(true)
	m._start_preview()
	var tp0 := Time.get_ticks_msec()
	while Time.get_ticks_msec() - tp0 < 600000:
		await host.get_tree().process_frame
		if m._preview_state == "ready" or m._preview_state == "failed":
			break
	m.queue_redraw()
	await host._frames(8)
	if m._preview_state != "ready" or m._plan.is_empty():
		_fail("%s: no map plan (state=%s error='%s')" % [phase, str(m._preview_state), str(m._preview_error)])
		await _finish(host, 1)
		return
	var plan: Dictionary = m._plan
	var pts: PackedFloat64Array = plan.get("points", PackedFloat64Array())
	var trip_len := float(plan.get("length_m", 0.0))
	var route_len := float(plan.get("route_length_m", 0.0))
	var overrun := float(plan.get("overrun_m", 0.0))
	print("[TERMINUS_PROOF] %s plan source=%s trip_len=%.1f m route_len=%.1f m overrun=%.1f m points=%d trip_end=(%.5f,%.5f) route_end=(%.5f,%.5f) warnings=%s" % [
		phase, str(plan.get("source", "OSM")), trip_len, route_len, overrun, int(pts.size() / 2),
		float(plan.get("end_lat", 0.0)), float(plan.get("end_lon", 0.0)),
		float(plan.get("route_end_lat", 0.0)), float(plan.get("route_end_lon", 0.0)), str(plan.get("warnings", []))])
	if overrun <= 1.0:
		_fail("%s: no overrun tail past the end point (overrun=%.1f m)" % [phase, overrun])
	m._on_start_driving()
	var st := await _wait_state(host, 900.0)
	if st != "done":
		_fail("%s: line did not build (state=%s note='%s')" % [phase, st, str(host._load_note)])
		await _snap(host, "%s_failed.png" % phase)
		await _finish(host, 1)
		return
	await host._freeze()
	var session = host.session
	var world = host.world
	var path = host.path
	session.set_camera_mode("chase")
	await host._frames(8)
	var r_build := _rss()
	var path_len := float(path.length)
	var trip_end_s := path_len - overrun
	# Load the tiles at the terminus first: stations and platforms come from
	# the OpenStreetMap tiles, and Dunblane is 8 km from the start tile.
	session.refresh_view()
	await _settle_tiles(host, trip_end_s + float(world.route_first_s()))
	session.refresh_view()
	await host._frames(2)
	# Last platform end along the driven path.
	var last_plat := -1e9
	var plat_name := ""
	var inf: Dictionary = world.lineside_info()
	for sta in inf.get("stations", []):
		for pl in sta.get("platform_list", []):
			if float(pl.get("s1", 0.0)) > last_plat:
				last_plat = float(pl.get("s1", 0.0))
				plat_name = str(sta.get("name", ""))
	print("[TERMINUS_PROOF] %s built path_len=%.1f m trip_end_s=%.1f m overrun_s=%.1f m past_platform=%.1f m last_platform='%s' end_s=%.1f rss=%.0f hwm=%.0f MB stations=%d" % [
		phase, path_len, trip_end_s, overrun, trip_end_s - last_plat, plat_name, last_plat, float(r_build["rss"]), float(r_build["hwm"]), inf.get("stations", []).size()])
	if last_plat < 0.0:
		_fail("%s: no platform found along the line" % phase)
	# The old barrier sat at the trip end; the new one is the end of the built line.
	var old_past := trip_end_s - last_plat
	var new_past := (path_len - 1.0) - last_plat
	print("[TERMINUS_PROOF] %s metres past last platform: old_barrier=%.1f m new_barrier=%.1f m gained=%.1f m" % [phase, old_past, new_past, new_past - old_past])
	# Run at speed into the terminus and past the station.
	var consist := float(session.sim.consist_length())
	var v0 := 16.7
	var s_start := maxf(consist + 5.0, trip_end_s - 450.0)
	session.sim.set_reverser(0)
	session.sim.set_s_front(s_start)
	session.sim.set_speed_mps(v0)
	session.sim.set_throttle(8)
	session.sim.set_brake(0)
	session.refresh_view()
	var checkpoints := [
		{"tag": "1_before_station", "s": maxf(s_start + 10.0, trip_end_s - 300.0), "file": "%s_1_before_station.png" % phase, "done": false},
		{"tag": "2_at_station", "s": last_plat - 10.0, "file": "%s_2_at_station.png" % phase, "done": false},
		{"tag": "3_past_station", "s": last_plat + 70.0, "file": "%s_3_past_station.png" % phase, "done": false},
	]
	var time_s := 0.0
	var stopped := false
	var stop_s := 0.0
	var stop_why := ""
	var contact_before := int(session._end_stop_contacts)
	var min_s := 0.0
	var max_s := 0.0
	var speeds: Array = []
	for k in range(3600):
		session._step_sim(0.05)
		time_s += 0.05
		var sf: float = session.sim.get_s_front()
		var v: float = session.sim.speed_mps
		if not is_finite(sf) or not is_finite(v):
			_fail("%s: train state is not finite at t=%.1f s" % [phase, time_s])
			break
		min_s = minf(min_s, sf)
		max_s = maxf(max_s, sf)
		if k % 20 == 0:
			speeds.append(v * 3.6)
		for cp in checkpoints:
			if not bool(cp["done"]) and sf >= float(cp["s"]):
				cp["done"] = true
				await _snap_at(host, str(cp["tag"]), str(cp["file"]), sf, "past_platform=%.1f m" % (sf - last_plat))
		if session.sim.get_s_front() > path.length:
			_fail("%s: train front passed the end of the built line (s=%.2f > %.2f)" % [phase, sf, path_len])
			break
		if v <= 0.02 and time_s > 1.0:
			stopped = true
			stop_s = session.sim.get_s_front()
			stop_why = "auto brake" if int(session._end_stop_contacts) == contact_before else "buffer stop"
			break
		if time_s > 150.0:
			break
	print("[TERMINUS_PROOF] %s speed_run t=%.1f s stopped=%s at s=%.1f m (past last platform %.1f m, %.1f m before line end) why='%s' contacts=%d min_s=%.1f max_s=%.1f speeds_kmh=%s" % [
		phase, time_s, str(stopped), stop_s, stop_s - last_plat, path_len - stop_s, stop_why, int(session._end_stop_contacts) - contact_before, min_s, max_s, str(speeds)])
	if not stopped:
		_fail("%s: train did not stop before the end of the line" % phase)
	if max_s > path_len + 0.001:
		_fail("%s: train front went past the line end (%.2f > %.2f)" % [phase, max_s, path_len])
	await _snap_at(host, "4_stopped", "%s_4_stopped.png" % phase, stop_s, "stopped past last platform=%.1f m" % (stop_s - last_plat))
	# Creep forward with light throttle: the auto brake stops the train again,
	# closer to the end of the line each time.
	session.sim.set_throttle(4)
	session.sim.set_brake(0)
	var t_creep := 0.0
	var creep_v := 0.0
	for k in range(2400):
		session._step_sim(0.05)
		t_creep += 0.05
		creep_v = maxf(creep_v, session.sim.speed_mps)
		if t_creep > 6.0 and session.sim.speed_mps <= 0.02:
			break
	for k in range(80):
		session._step_sim(0.05)
	var creep_s: float = session.sim.get_s_front()
	print("[TERMINUS_PROOF] %s creep_test t=%.1f s max_speed=%.1f km/h stopped_s=%.2f m (%.1f m before line end, %.1f m past last platform) contacts=%d" % [
		phase, t_creep, creep_v * 3.6, creep_s, path_len - creep_s, creep_s - last_plat, int(session._end_stop_contacts) - contact_before])
	if creep_s > path_len + 0.001:
		_fail("%s: creep passed the end of the line (s=%.2f > %.2f)" % [phase, creep_s, path_len])
	if creep_s <= stop_s + 1.0:
		_fail("%s: creep test did not move closer to the end of the line (%.1f -> %.1f)" % [phase, stop_s, creep_s])
	await _snap_at(host, "5_creep", "%s_5_creep.png" % phase, creep_s, "near buffer stop past last platform=%.1f m" % (creep_s - last_plat))
	# Buffer stop guard: a train right at the stop with throttle on must be
	# pushed back and stopped, never pass the end of the line.
	var hit_speed := 0.0
	var hit := false
	session.sim.set_s_front(path_len - 0.5)
	session.sim.set_speed_mps(1.5)
	session.sim.set_throttle(8)
	session.sim.set_brake(0)
	for k in range(200):
		var prev_v: float = session.sim.speed_mps
		session._step_sim(0.05)
		if int(session._end_stop_contacts) > contact_before and not hit:
			hit = true
			hit_speed = prev_v
			break
		if session.sim.get_s_front() > path_len + 0.001:
			_fail("%s: train front passed the line end before the guard (s=%.2f > %.2f)" % [phase, session.sim.get_s_front(), path_len])
			break
	for k in range(80):
		session._step_sim(0.05)
	var final_s: float = session.sim.get_s_front()
	var final_v: float = session.sim.speed_mps
	print("[TERMINUS_PROOF] %s buffer_guard hit=%s hit_speed=%.1f km/h after_pushback s=%.2f m final_speed=%.2f m/s end_s=%.1f m contacts=%d" % [
		phase, str(hit), hit_speed * 3.6, final_s, final_v, path_len, int(session._end_stop_contacts) - contact_before])
	if not hit:
		_fail("%s: buffer guard did not make contact" % phase)
	if final_s > path_len + 0.001 or final_s < path_len - 2.0:
		_fail("%s: train did not stop at the buffer stop (s=%.2f, line end=%.2f)" % [phase, final_s, path_len])
	if final_v < -0.01:
		_fail("%s: train still moving backwards after the buffer stop (v=%.2f)" % [phase, final_v])
	await _snap_at(host, "6_buffer", "%s_6_buffer.png" % phase, final_s, "at buffer stop past last platform=%.1f m" % (final_s - last_plat))
	var r_end := _rss()
	if not failed:
		print("[TERMINUS_PROOF] RESULT PASS phase=%s frames=%d past_platform_stop=%.1f m past_platform_barrier=%.1f m overrun=%.1f m rss_end=%.0f hwm=%.0f MB" % [phase, shots, stop_s - last_plat, final_s - last_plat, overrun, float(r_end["rss"]), float(r_end["hwm"])])
		await _finish(host, 0)
	else:
		print("[TERMINUS_PROOF] RESULT FAIL phase=%s" % phase)
		await _finish(host, 1)
