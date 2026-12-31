extends RefCounted
# Motion blur proof (OW_BLUR_PROOF=<dir>, OW_NWR_ZIP=<zip>): NWR-only route
# Stirling - Dunblane, clear noon, normal quality, HUD and minimap visible.
# Prints the default setting and the Options row, then at speed saves the same
# camera with motion blur off and on at Stirling and Bridge of Allan. Frames
# are saved without capture_clean, so the shader output stays in them.
# Delete the folder after use.

var failed := false
var dir := ""
var shots := 0

const P_START := {"picked_lat": 56.11965, "picked_lon": -3.9343, "snapped_lat": 56.11965, "snapped_lon": -3.9343, "name": "Stirling", "snap_m": NAN}
const P_END := {"picked_lat": 56.18584, "picked_lon": -3.96571, "snapped_lat": 56.18584, "snapped_lon": -3.96571, "name": "Dunblane", "snap_m": NAN}


func _fail(note: String) -> void:
	failed = true
	print("[BLUR_PROOF] FAIL: %s" % note)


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


func _snap(host, fname: String) -> void:
	for i in range(3):
		await host.get_tree().process_frame
	await RenderingServer.frame_post_draw
	var img: Image = host.get_viewport().get_texture().get_image()
	if img.get_width() != 1280 or img.get_height() != 720:
		img.resize(1280, 720, Image.INTERPOLATE_LANCZOS)
	img.save_png(dir.path_join(fname))
	shots += 1


func _stream_to(host, world, session, sim_s: float) -> void:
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
	print("[BLUR_PROOF] stream at s=%.0f: loaded=%d queued=%d" % [float(session.sim.get_s_front()), int(world.stream_stats().get("loaded_count", 0)), int(world.stream_stats().get("queued_count", 0))])


func _set_blur(host, on: bool) -> void:
	host.store.settings["motion_blur"] = on
	var fx = host._fx
	if fx != null:
		# Apply the Options change without re-entering the drive: the same
		# apply_options path the Options dialog uses, nothing else.
		fx.apply_options()
		fx.capture_clean = false
		# Settle the eased strength on the real code path.
		for i in range(4):
			fx._update_blur(0.2)


func _report(host, label: String) -> void:
	var fx = host._fx
	if fx == null:
		return
	var r: Dictionary = fx.effects_report()
	print("[BLUR_PROOF] %s motion_blur=%s strength=%.4f effect_strength=%s capture_clean=%s rss_mb=%.0f" % [
		label, str(r["motion_blur"]), float(r["blur_strength"]),
		str(fx._blur_fx.strength if fx._blur_fx != null else -1.0), str(r["capture_clean"]), _rss_mb()])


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
	var menu = host.menu
	if store == null or menu == null:
		_fail("store or menu missing")
		host.get_tree().quit(1)
		return
	# Default setting on a fresh config, the Options row, and every preset.
	print("[BLUR_PROOF] fresh config: motion_blur=%s options_row=%s" % [str(store.settings.get("motion_blur", "?")), menu._opt_value("motion_blur")])
	var q0: String = str(store.settings.get("quality", "Medium"))
	for q in ["Low", "Medium", "High"]:
		store.settings["quality"] = q
		host._on_options_changed()
		print("[BLUR_PROOF] preset=%s motion_blur=%s options_row=%s" % [q, str(store.settings.get("motion_blur", "?")), menu._opt_value("motion_blur")])
	store.settings["quality"] = q0
	if bool(store.settings.get("motion_blur", true)):
		_fail("motion blur is on by default")
	store.settings["ow_time_mode"] = "Fixed"
	store.settings["ow_fixed_hour"] = 12.0
	store.settings["time_of_day"] = 12.0
	store.settings["ow_weather_mode"] = "Preset"
	store.settings["ow_weather_preset"] = "clear"
	store.settings["weather"] = "Clear"
	# Film grain changes every frame and would hide the off/on comparison.
	# Then the only difference between the frames is motion blur.
	store.settings["film_look"] = false
	host._on_options_changed()
	print("[BLUR_PROOF] film_look=%s (grain and vignette off for the comparison frames)" % str(store.settings.get("film_look", true)))
	if host.conditions != null:
		host.conditions.sync_weather(0.0)
		host.conditions._blend = 1.0
		if not host.conditions._to.is_empty():
			host.conditions.shown = host.conditions._to.duplicate(true)
			host.conditions.weather_state = host.conditions.shown
	var m = host.map_screen
	if m == null:
		_fail("map screen missing")
		host.get_tree().quit(1)
		return
	var r1: Dictionary = menu.nwr_import_zip(zip)
	print("[BLUR_PROOF] import: ok=%s links=%d nodes=%d" % [str(r1.get("ok", false)), int(r1.get("links", 0)), int(r1.get("nodes", 0))])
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
	if host.session != null:
		# Stop physics as well, so the train and camera hold still between
		# the motion blur off and on frames.
		host.session.set_physics_process(false)
	await host._frames(10)
	if host._fx != null:
		host._fx._refresh_marks()
	var session = host.session
	var world = host.world
	var path = host.path
	print("[BLUR_PROOF] world: path_len=%.0f hud_visible=%s minimap_visible=%s rss_mb=%.0f" % [path.length, str(session.hud != null and session.hud.visible), str(session.minimap != null and session.minimap.visible), _rss_mb()])
	var inf: Dictionary = world.lineside_info()
	var stations: Array = inf.get("stations", [])
	var wanted := ["Stirling", "Bridge of Allan"]
	for wname in wanted:
		var st: Dictionary = {}
		for s in stations:
			if str(s.get("name", "")).to_lower().find(wname.to_lower()) >= 0:
				st = s
				break
		if st.is_empty():
			print("[BLUR_PROOF] station not found: %s" % wname)
			continue
		var stw := Vector3(float(st["x"]), float(st["y"]), float(st["z"]))
		var st_s: float = host._path_s_near(stw.x, stw.z)
		var tag: String = wname.to_lower().replace(" ", "_")
		await _stream_to(host, world, session, st_s)
		# Real chase driving camera at 162 km/h, HUD and minimap visible.
		session.sim.set_s_front(clampf(st_s + 20.0, 20.0, float(world.route_last_s()) - 400.0))
		session.sim.set_speed_mps(45.0)
		session.sim.set_throttle(8)
		session.sim.set_brake(0.0)
		session.refresh_view()
		await host._frames(4)
		session.refresh_view()
		await host._frames(3)
		var cam: Camera3D = host.get_viewport().get_camera_3d()
		var eye: Vector3 = cam.global_position if cam != null else Vector3.ZERO
		print("[BLUR_PROOF] cam=%s mode=%s" % [str(cam.name) if cam != null else "none", str(session.camera_mode)])
		if session.hud != null:
			session.hud.visible = true
		if session.minimap != null:
			session.minimap.visible = true
		print("[BLUR_PROOF] view=%s speed_kmh=%.1f eye=(%.1f,%.1f,%.1f)" % [tag, float(session.sim.speed_kmh()), eye.x, eye.y, eye.z])
		_set_blur(host, false)
		_report(host, tag + "_off")
		await _snap(host, "%s_off.png" % tag)
		_set_blur(host, true)
		_report(host, tag + "_on")
		await _snap(host, "%s_on.png" % tag)
		# Back to the default for the next place.
		_set_blur(host, false)
	session.sim.set_throttle(0)
	session.sim.set_speed_mps(0.0)
	session.refresh_view()
	host._stop_drive()
	if host._menu_layer != null:
		host._menu_layer.visible = true
	if not failed:
		print("[BLUR_PROOF] RESULT PASS frames=%d rss_end=%.0f MB" % [shots, _rss_mb()])
		host.get_tree().quit(0)
	else:
		print("[BLUR_PROOF] RESULT FAIL")
		host.get_tree().quit(1)
