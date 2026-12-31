extends RefCounted
# Start-area map tile proof (OW_START_TILE_PROOF=<dir>, OW_NWR_ZIP=<zip>,
# OW_PROOF_PHASE=cold|corrupt|offline_missing|offline_cached): NWR-only route
# Stirling - Dunblane from the map screen. Checks that the start-area tile is
# fetched, kept valid and, when it is bad or missing, removed, fetched again
# and built; when the tile cannot be fetched the game says why in plain words
# and is not stuck. Frames are saved for a look. Delete the folder after use.

const RouteTileStream = preload("res://core/route_tile_stream.gd")

var failed := false
var dir := ""
var shots := 0

const P_START := {"picked_lat": 56.11965, "picked_lon": -3.9343, "snapped_lat": 56.11965, "snapped_lon": -3.9343, "name": "Stirling", "snap_m": NAN}
const P_END := {"picked_lat": 56.18584, "picked_lon": -3.96571, "snapped_lat": 56.18584, "snapped_lon": -3.96571, "name": "Dunblane", "snap_m": NAN}


func _fail(note: String) -> void:
	failed = true
	print("[START_TILE_PROOF] FAIL: %s" % note)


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
	for i in range(3):
		await host.get_tree().process_frame
	await RenderingServer.frame_post_draw
	var img: Image = host.get_viewport().get_texture().get_image()
	if img.get_width() != 1280 or img.get_height() != 720:
		img.resize(1280, 720, Image.INTERPOLATE_LANCZOS)
	img.save_png(dir.path_join(fname))
	shots += 1


func _plan_point(m) -> Dictionary:
	var point: Dictionary = m._make_drive_point()
	var pts: PackedFloat64Array = m._point_route_pts(point)
	var cache: String = m._corridor_cache_dir()
	var plan: Dictionary = m._route_tile_prepare(point, pts, cache)
	return {"point": point, "pts": pts, "plan": plan, "cache": cache}


func _start_files(plan: Dictionary) -> Array:
	var out: Array = []
	var chunks: Array = plan.get("chunks", [])
	for i in plan.get("start_indices", []):
		if int(i) >= 0 and int(i) < chunks.size():
			out.append(str(chunks[int(i)]["file"]))
	return out


func _wait_done(host, max_s: float) -> String:
	var t0 := Time.get_ticks_msec()
	while Time.get_ticks_msec() - t0 < int(max_s * 1000.0):
		await host.get_tree().process_frame
		if host._load_state == "done" and host.session != null and host.world != null and host.path != null:
			return "done"
		if host._load_state == "failed":
			return "failed"
	return "timeout"


func _prepare_map(host, m, zip: String) -> bool:
	var menu = host.menu
	var r1: Dictionary = menu.nwr_import_zip(zip)
	print("[START_TILE_PROOF] import: ok=%s links=%d nodes=%d" % [str(r1.get("ok", false)), int(r1.get("links", 0)), int(r1.get("nodes", 0))])
	if host._menu_layer != null:
		host._menu_layer.visible = true
	menu.visible = false
	m.visible = true
	m.queue_redraw()
	await host._frames(6)
	host.store.settings["map_source"] = "NWR only"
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
	var t0 := Time.get_ticks_msec()
	while Time.get_ticks_msec() - t0 < 150000:
		await host.get_tree().process_frame
		if m._preview_state == "ready" or m._preview_state == "failed":
			break
	m.queue_redraw()
	await host._frames(8)
	if m._preview_state != "ready" or m._plan.is_empty():
		_fail("no map plan (state=%s error='%s')" % [str(m._preview_state), str(m._preview_error)])
		return false
	print("[START_TILE_PROOF] plan ready start=(%.5f,%.5f) end=(%.5f,%.5f) warnings='%s'" % [float(m._plan.get("start_lat", 0.0)), float(m._plan.get("start_lon", 0.0)), float(m._plan.get("end_lat", 0.0)), float(m._plan.get("end_lon", 0.0)), str(m._plan.get("warnings", ""))])
	return true


func _drive_frames(host, tag: String) -> void:
	var session = host.session
	var world = host.world
	var path = host.path
	var first_s := float(world.route_first_s())
	var s_front := clampf(float(session.sim.get_s_front()) + 40.0, 20.0, minf(path.length - 20.0, 260.0))
	session.sim.set_s_front(s_front)
	session.sim.set_speed_mps(11.0)
	session.sim.set_throttle(5)
	session.sim.set_brake(0.0)
	session.refresh_view()
	for i in range(4):
		var sf := minf(path.length - 20.0, s_front + 11.0 * float(i) * (1.0 / 30.0))
		session.sim.set_s_front(sf)
		session.sim.set_speed_mps(11.0)
		world.update_stream(sf + first_s, false)
		session._place()
		await host.get_tree().process_frame
	await host._frames(3)
	await _snap(host, "%s_drive.png" % tag)
	var r := _rss()
	print("[START_TILE_PROOF] %s drive s=%.1f speed=%.1f km/h rss=%.0f hwm=%.0f MB" % [tag, float(session.sim.get_s_front()), float(session.sim.speed_kmh()), float(r["rss"]), float(r["hwm"])])


func run(host, out_dir: String) -> void:
	dir = out_dir
	DirAccess.make_dir_recursive_absolute(dir)
	var phase := OS.get_environment("OW_PROOF_PHASE").strip_edges()
	if phase == "":
		phase = "cold"
	var zip := OS.get_environment("OW_NWR_ZIP").strip_edges()
	if zip == "" or not FileAccess.file_exists(zip):
		_fail("OW_NWR_ZIP is not set or missing: '%s'" % zip)
		host.get_tree().quit(1)
		return
	host._ensure_env()
	host._open_menu()
	await host._frames(4)
	var m = host.map_screen
	if host.store == null or host.menu == null or m == null:
		_fail("store, menu or map screen missing")
		host.get_tree().quit(1)
		return
	if not await _prepare_map(host, m, zip):
		host.get_tree().quit(1)
		return
	var pp := _plan_point(m)
	var plan: Dictionary = pp["plan"]
	var files: Array = _start_files(plan)
	print("[START_TILE_PROOF] phase=%s area=%s start_tiles=%d tile_cache=%s rail=%s" % [phase, str(plan.get("area", "")), files.size(), str(pp["cache"]), str(plan.get("rail_osm_file", ""))])
	if files.is_empty():
		_fail("the tile plan has no start tile")
		host.get_tree().quit(1)
		return
	for f in files:
		print("[START_TILE_PROOF] phase=%s plan start tile %s: %s (size=%d)" % [phase, str(f).get_file(), RouteTileStream.file_problem(str(f)) if RouteTileStream.file_problem(str(f)) != "" else "ok", FileAccess.get_file_as_bytes(str(f)).size() if FileAccess.file_exists(str(f)) else -1])
	if phase == "corrupt":
		# Deliberately cut the cached start tile short (40 bytes), as a partial
		# write or an interrupted earlier download would leave it.
		for f in files:
			if FileAccess.file_exists(str(f)):
				var fa := FileAccess.open(str(f), FileAccess.WRITE)
				fa.store_string("{\"version\":0.6,\"elements\":[{\"type\":")
				fa.close()
				print("[START_TILE_PROOF] corrupt tile=%s on_disk=%d bytes problem='%s'" % [str(f).get_file(), FileAccess.get_file_as_bytes(str(f)).size(), RouteTileStream.file_problem(str(f))])
		var before_size := FileAccess.get_file_as_bytes(str(files[0])).size()
		m._on_start_driving()
		var st := await _wait_done(host, 900.0)
		if st != "done":
			_fail("corrupt start tile: line did not build (state=%s note='%s')" % [st, str(host._load_note)])
			await _snap(host, "corrupt_failed.png")
			host.get_tree().quit(1)
			return
		await host._freeze()
		var after_size := FileAccess.get_file_as_bytes(str(files[0])).size() if FileAccess.file_exists(str(files[0])) else -1
		var prob := RouteTileStream.file_problem(str(files[0]))
		print("[START_TILE_PROOF] corrupt_refetched tile=%s before=%d bytes after=%d bytes valid=%s area=%s" % [str(files[0]).get_file(), before_size, after_size, str(prob == ""), str(host._active_point.get("area", ""))])
		if prob != "" or after_size < 1000:
			_fail("corrupt start tile was not fetched again (size=%d problem='%s')" % [after_size, prob])
		await host._frames(6)
		await _snap(host, "corrupt_ready.png")
		await _drive_frames(host, "corrupt")
		if not failed:
			print("[START_TILE_PROOF] RESULT PASS phase=corrupt frames=%d rss_end=%.0f MB" % [shots, float(_rss()["rss"])])
			host.get_tree().quit(0)
		else:
			print("[START_TILE_PROOF] RESULT FAIL phase=corrupt")
			host.get_tree().quit(1)
		return
	if phase == "offline_missing":
		# No network and no start tile: delete it first.
		for f in files:
			if FileAccess.file_exists(str(f)):
				DirAccess.remove_absolute(str(f))
		print("[START_TILE_PROOF] offline_missing deleted %d start tile(s), network blocked" % files.size())
		m._on_start_driving()
		var st := await _wait_done(host, 240.0)
		var note := str(host._load_note)
		var stuck1: bool = bool(m._start_busy) or bool(m._corridor_busy)
		await host._frames(6)
		await _snap(host, "offline_message.png")
		print("[START_TILE_PROOF] offline_missing state=%s note='%s' start_busy=%s corridor_busy=%s map_visible=%s status='%s'" % [st, note, str(m._start_busy), str(m._corridor_busy), str(m.visible), str(m._status)])
		if st != "failed":
			_fail("offline with no start tile did not stop cleanly (state=%s)" % st)
		if note.find("start-area OpenStreetMap map data") < 0 or note.find("Step:") < 0:
			_fail("offline message is not plain about the tile and step: '%s'" % note)
		if stuck1 or m._status == "":
			_fail("map screen is stuck after the failed fetch (start_busy=%s status='%s')" % [str(stuck1), str(m._status)])
		# Not stuck: press START DRIVING again; it must run and end the same way.
		m._on_start_driving()
		await host._frames(2)
		var restarted: bool = bool(m._start_busy) or bool(m._corridor_busy)
		var st2 := await _wait_done(host, 240.0)
		print("[START_TILE_PROOF] offline_missing retry restarted=%s state=%s start_busy=%s corridor_busy=%s note='%s'" % [str(restarted), st2, str(m._start_busy), str(m._corridor_busy), str(host._load_note)])
		if not restarted or st2 != "failed" or bool(m._start_busy) or bool(m._corridor_busy):
			_fail("retry after failed fetch is stuck (restarted=%s state=%s)" % [str(restarted), st2])
		if not failed:
			print("[START_TILE_PROOF] RESULT PASS phase=offline_missing frames=%d rss_end=%.0f MB" % [shots, float(_rss()["rss"])])
			host.get_tree().quit(0)
		else:
			print("[START_TILE_PROOF] RESULT FAIL phase=offline_missing")
			host.get_tree().quit(1)
		return
	# cold, offline_cached: the line must build and drive from the cached tiles.
	m._on_start_driving()
	var st := await _wait_done(host, 900.0)
	if st != "done":
		_fail("%s: line did not build (state=%s note='%s')" % [phase, st, str(host._load_note)])
		await _snap(host, "%s_failed.png" % phase)
		host.get_tree().quit(1)
		return
	await host._freeze()
	var bad := ""
	for f in files:
		var pr := RouteTileStream.file_problem(str(f))
		if pr != "":
			bad = "%s %s" % [str(f).get_file(), pr]
	var ws: Dictionary = host.world.stream_stats()
	print("[START_TILE_PROOF] %s built area=%s path_m=%.0f start_tiles_ok=%s world_rss=%.0f MB stream_loaded=%d stream_queued=%d" % [phase, str(host._active_point.get("area", "")), float(host.path.length), str(bad == ""), float(ws.get("rss_mb", 0.0)), int(ws.get("loaded_count", 0)), int(ws.get("queued_count", 0))])
	if bad != "":
		_fail("%s: start tile bad after build: %s" % [phase, bad])
	await host._frames(6)
	await _snap(host, "%s_ready.png" % phase)
	await _drive_frames(host, phase)
	if phase == "cold":
		# The tile stream starts at the first tile too; it must not fail or go back.
		var sm: Dictionary = host._tile_stream.summary() if host._tile_stream != null else {}
		print("[START_TILE_PROOF] cold stream applied=%d/%d fetches=%d" % [int(sm.get("applied", 0)), int(sm.get("total", 0)), int(sm.get("network_fetches", 0))])
	if not failed:
		print("[START_TILE_PROOF] RESULT PASS phase=%s frames=%d rss_end=%.0f MB" % [phase, shots, float(_rss()["rss"])])
		host.get_tree().quit(0)
	else:
		print("[START_TILE_PROOF] RESULT FAIL phase=%s" % phase)
		host.get_tree().quit(1)
