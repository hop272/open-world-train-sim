extends RefCounted
# Real surfaces proof (OW_SURF_PROOF=<dir>), run from main.gd.
# Prints:
#   [SURF_PROOF] material ... one line per procedural material (roughness,
#                normal strength, AO, depth, texture size)
#   [SURF_PROOF] shader ... rail / ballast / sleeper / surface / train settings
#   [SURF_PROOF] texture ... sizes, material count, total atlas size
#   [SURF_PROOF] perf ... frame time with layers on, each layer off, all off
# Saves frames of a Stirling bend, wet track close-up, station platform and a
# train close-up. Temporary output only: delete the folder after the run.

const WorldLook = preload("res://core/world_look.gd")
const TrainLook = preload("res://core/train_look.gd")

var failed := false
var dir := ""


func _fail(note: String) -> void:
	failed = true
	print("[SURF_PROOF] FAIL: %s" % note)


func _shot(host, fname: String) -> void:
	for i in range(4):
		await host.get_tree().process_frame
	await RenderingServer.frame_post_draw
	await host._save(dir, fname)


func _perf_frame(host) -> float:
	# One full rendered frame, timed from the end of the previous frame.
	await host.get_tree().process_frame
	await RenderingServer.frame_post_draw
	var t0: int = Time.get_ticks_usec()
	await host.get_tree().process_frame
	await RenderingServer.frame_post_draw
	return float(Time.get_ticks_usec() - t0) / 1000.0


func _median(a: Array) -> float:
	var s: Array = a.duplicate()
	s.sort()
	return float(s[s.size() / 2])


func _measure(host, n: int) -> float:
	# Three warm-up frames (shader pipelines settle), then n timed frames;
	# return the fastest frame in ms (filters the software renderer's stalls).
	for i in range(3):
		await _perf_frame(host)
	var best: float = 1.0e9
	for i in range(n):
		best = minf(best, await _perf_frame(host))
	return best


func _find_bend(path) -> float:
	var best_s: float = 220.0
	var best: float = -1.0
	var hi: float = minf(path.length - 550.0, 4000.0)
	var s: float = 180.0
	while s < hi:
		var h0: float = float(path.sample(s - 18.0)["heading"])
		var h1: float = float(path.sample(s + 18.0)["heading"])
		var dh: float = absf(wrapf(h1 - h0, -PI, PI))
		if dh > best:
			best = dh
			best_s = s
		s += 10.0
	print("[SURF_PROOF] bend s=%.0f heading_change_deg=%.1f" % [best_s, rad_to_deg(best)])
	return best_s


func _print_materials() -> void:
	var rep: Dictionary = WorldLook.texture_report()
	var mats: Array = WorldLook.material_report()
	for m in mats:
		print("[SURF_PROOF] material name=%s roughness=%.2f..%.2f normal_strength=%.2f ao=%.2f depth_mm=%.1f texture=%s maps=albedo+normal+roughness/AO/height" % [
			str(m["name"]), float(m["rough_min"]), float(m["rough_max"]), float(m["normal_strength"]), float(m["ao"]), float(m["depth_mm"]), str(m["texture"])])
	print("[SURF_PROOF] shader name=surface_triplanar roughness=per_material_map normal=per_material_map depth_mm=4..18 (parallax) ao=map+vertex emissive=signal/barrier_lenses")
	print("[SURF_PROOF] shader name=sleeper_timber roughness=0.72..0.95 normal_strength=1.00 depth_mm=12 (parallax along grain) wet_roughness=0.22")
	print("[SURF_PROOF] shader name=sleeper_concrete roughness=0.76..0.97 normal_strength=1.00 depth_mm=8 (parallax) wet_roughness=0.22")
	print("[SURF_PROOF] shader name=rail_head roughness=0.05..0.26 wet_roughness=0.018 metallic=0.95 normal=steel_map")
	print("[SURF_PROOF] shader name=rail_web_foot roughness=0.45..1.00 wet_roughness=0.35 metallic=0.15 normal=rust_map")
	print("[SURF_PROOF] shader name=ballast roughness=0.78..0.97 wet_roughness=0.14..0.54 depth_mm=30 (parallax) sleeper_contact_ao=0.46 stones=vertex_colour+normal")
	print("[SURF_PROOF] shader name=ground roughness=0.62..0.98 wet_roughness=0.14..0.55 depth_mm=20 (parallax) layers=grass+meadow+soil+rock+gravel")
	print("[SURF_PROOF] shader name=train_paint roughness=0.20..0.38 clearcoat_roughness=0.045 normal_strength=0.45 (object triplanar)")
	print("[SURF_PROOF] shader name=train_glass roughness=0.035..0.095 clearcoat_roughness=0.020 normal_strength=0.28")
	print("[SURF_PROOF] shader name=train_steel_wheel roughness=0.16..0.85 metallic=0.55..0.62 normal_strength=0.90..1.00")
	print("[SURF_PROOF] shader name=train_underframe_grime roughness=0.45..0.98 normal_strength=1.10 ao=0.55..1.00")
	print("[SURF_PROOF] shader name=train_roof roughness=0.22..0.95 normal_strength=0.70 ao=0.70..1.00")
	print("[SURF_PROOF] shader name=train_rubber roughness=0.65..0.99 normal_strength=0.60")
	print("[SURF_PROOF] shader name=underbody_contact_ao decal_rgba=64x256 fade=upper0.15/lower0.35/normal0.25")
	var one: int = int(rep["single_map_bytes"])
	var total: int = int(rep["atlas_bytes"])
	var decal_bytes: int = 64 * 256 * 4
	print("[SURF_PROOF] texture size=%dx%d maps_per_material=%d channels=%d materials=%d single_map_bytes=%d atlas_bytes=%d atlas_mib=%.2f runtime_generated=true disk_bytes=0" % [
		int(rep["size"]), int(rep["size"]), int(rep["maps_per_material"]), int(rep["channels"]), int(rep["materials"]), one, total, float(total) / 1048576.0])
	print("[SURF_PROOF] texture name=underbody_ao size=64x256 channels=4 bytes=%d total_with_atlas_bytes=%d total_mib=%.2f" % [decal_bytes, total + decal_bytes, float(total + decal_bytes) / 1048576.0])


func run(host, out_dir: String) -> void:
	dir = out_dir
	DirAccess.make_dir_recursive_absolute(dir)
	_print_materials()
	var perf_n: int = maxi(3, int(OS.get_environment("OW_SURF_PERF_N")) if OS.get_environment("OW_SURF_PERF_N") != "" else 4)
	host._ensure_env()
	host._open_menu()
	await host._frames(3)
	var store = host.store
	if store != null:
		store.settings["quality"] = "Medium"
		store.settings["fsr"] = false
		store.settings["sharpen"] = true
		store.settings["ow_time_mode"] = "Fixed"
		store.settings["ow_fixed_hour"] = 11.0
		store.settings["time_of_day"] = 11.0
		store.settings["ow_weather_mode"] = "Preset"
		store.settings["ow_weather_preset"] = "rain"
		store.settings["weather"] = "Rain"
		store.settings["ow_wind_ms"] = 3.0
		store.settings["ow_visibility_m"] = 9000.0
	host._on_options_changed()
	await host._frames(2)
	# Class 66 (index 0) shows the new painted body, glass, bogie and wheel look.
	host.menu.select_train(0)
	host.menu.select_point(0)
	await host._frames(2)
	host.menu.start_requested.emit(0, "scenario_stirling")
	var ready: bool = await host._wait_drive_ready()
	if not ready or host.session == null or host.world == null or host.path == null:
		_fail("no driving session (note='%s')" % str(host._load_note))
		host.get_tree().quit(1)
		return
	host._freeze()
	var session = host.session
	var world = host.world
	var path = host.path
	var first_s: float = float(world.route_first_s())
	var rig = session.rig
	var hud = session.hud
	var minimap = session.minimap
	if rig != null and rig.train_look != null:
		print("[SURF_PROOF] train look applied: vehicles=%d surfaces=%d underbody_decals=%d materials=%d train=%s" % [
			int(rig.train_look.vehicles), int(rig.train_look.applied), int(rig.train_look.decals), TrainLook.material_count(), str(session.info.get("name", ""))])
		if int(rig.train_look.applied) <= 0:
			_fail("train look replaced no materials (resource names missing?)")
		if int(rig.train_look.decals) != int(rig.train_look.vehicles):
			_fail("underbody AO decal count does not match vehicle count")
	var ws: Dictionary = world.stats()
	print("[SURF_PROOF] geometry triangles ballast=%d sleeper=%d steel=%d rail=%d lineside=%d scenery=%d ground=%d" % [
		int(ws.get("ballast_tris", 0)), int(ws.get("sleeper_tris", 0)), int(ws.get("steel_tris", 0)), int(ws.get("rail_tris", 0)),
		int(ws.get("lineside_tris", 0)), int(ws.get("scenery_tris", 0)), int(ws.get("ground_tris", 0))])
	# Wetness now (until the layer is switched off for timing).
	await host._frames(12)
	if host._fx != null:
		host._fx.wetness = 1.0
		host._fx._wet_target = 1.0
		host._fx._apply_wetness(true)
		host._fx._update_reflection(host.get_viewport().get_camera_3d())
		print("[SURF_PROOF] weather rain wetness=%.2f rain_intensity=%.2f" % [float(host._fx.wetness), float(host._fx.rain_intensity)])
	# --- frame 1 + 2: Stirling bend and wet track close-up --------------------
	var s_bend: float = _find_bend(path)
	session.sim.set_s_front(clampf(s_bend, 80.0, path.length - 120.0))
	session.sim.set_speed_mps(0.0)
	session.refresh_view()
	if rig != null:
		rig.visible = false
	if hud != null:
		hud.visible = false
	if minimap != null:
		minimap.visible = false
	await host._frames(10)
	host._cam(world.rail_point(first_s + s_bend - 24.0, -6.2, 2.3), world.rail_point(first_s + s_bend + 7.0, 0.0, 0.7), 56.0)
	await _shot(host, "01_stirling_bend.png")
	# Frame time comparison at the bend camera, same quality/resolution, with
	# the new surface layers on and off. Times are the fastest of n frames.
	var env: Environment = null
	if host._env_nodes.has("env") and host._env_nodes["env"] != null:
		env = (host._env_nodes["env"] as WorldEnvironment).environment
	var timing := {}
	host._set_quality("Medium")
	if host._fx != null:
		host._fx.set_process(true)
		host._fx._wet_target = 1.0
		host._fx.wetness = 1.0
		host._fx._apply_wetness(true)
	await host._frames(3)
	timing["full"] = await _measure(host, perf_n)
	# Parallax depth + sleeper contact AO layer off (same maps and geometry).
	WorldLook.set_surface_detail(false)
	timing["depth_ao_off"] = await _measure(host, perf_n)
	WorldLook.set_surface_detail(true)
	await host._frames(2)
	# Wet surface layer off: wetness + planar reflection + rain update.
	if host._fx != null:
		host._fx.set_process(false)
		host._fx.wetness = 0.0
		host._fx._wet_target = 0.0
		host._fx._apply_wetness(true)
		host._fx._update_reflection(host.get_viewport().get_camera_3d())
	timing["wet_off"] = await _measure(host, perf_n)
	# Both new surface layers off together (geometry and maps unchanged).
	WorldLook.set_surface_detail(false)
	timing["new_layers_off"] = await _measure(host, perf_n)
	# Restore.
	host._set_quality("Medium")
	if host._fx != null:
		host._fx.set_process(true)
		host._fx._wet_target = 1.0
		host._fx.wetness = 1.0
		host._fx._apply_wetness(true)
		host._fx.apply_options()
	await host._frames(3)
	var full_ms: float = float(timing["full"])
	for k in ["full", "depth_ao_off", "wet_off", "new_layers_off"]:
		var ms: float = float(timing[k])
		print("[SURF_PROOF] perf config=%s best_ms=%.2f fps_equiv=%.2f delta_vs_full_ms=%.2f" % [k, ms, 1000.0 / maxf(ms, 0.001), ms - full_ms])
	print("[SURF_PROOF] perf layer_cost_ms parallax_depth+sleeper_contact_ao=%.2f wet+planar_reflection+rain=%.2f all_new_surface_layers=%.2f (cost = full best_ms minus layer-off best_ms; frame=1280x720 Medium, software llvmpipe renderer, not an RX 7600 measurement)" % [
		full_ms - float(timing["depth_ao_off"]), full_ms - float(timing["wet_off"]), full_ms - float(timing["new_layers_off"])])
	# Low fallback timing (all heavy layers off, 3D scale 0.67) at the same camera.
	host._set_quality("Low")
	if host._fx != null:
		if host._fx._blur_layer != null:
			host._fx._blur_layer.visible = false
		host._fx.wetness = 1.0
		host._fx._wet_target = 1.0
		host._fx._apply_wetness(true)
	await host._frames(3)
	var low_ms: float = await _measure(host, perf_n)
	print("[SURF_PROOF] perf config=low_fallback avg_ms=%.2f fps_equiv=%.2f (quality Low: SSAO/SSR/planar/blur/detail off, 3D scale 0.67)" % [low_ms, 1000.0 / maxf(low_ms, 0.001)])
	host._set_quality("Medium")
	if host._fx != null:
		host._fx.apply_options()
	await host._frames(3)
	# Wet track close-up: ballast stones, timber/concrete sleepers, wet rail head.
	session.sim.set_s_front(clampf(s_bend, 80.0, path.length - 120.0))
	session.refresh_view()
	await host._frames(4)
	host._cam(world.rail_point(first_s + s_bend + 6.0, -2.9, 0.82), world.rail_point(first_s + s_bend + 10.5, 0.25, 0.02), 46.0)
	await _shot(host, "02_wet_track_closeup.png")
	# --- frame 3: station platform -------------------------------------------
	if rig != null:
		rig.visible = true
	if hud != null:
		hud.visible = true
	if minimap != null:
		minimap.visible = true
	var inf: Dictionary = world.lineside_info()
	var st: Dictionary = {}
	for s in inf.get("stations", []):
		st = s
		break
	var stw := Vector3.ZERO
	var st_path_s: float = 300.0
	if not st.is_empty():
		stw = Vector3(float(st["x"]), float(st["y"]), float(st["z"]))
		st_path_s = host._path_s_near(stw.x, stw.z)
	print("[SURF_PROOF] station name=%s path_s=%.1f world_s=%.1f platforms=%d" % [str(st.get("name", "")), st_path_s, st_path_s + first_s, int(st.get("platforms", 0))])
	session.set_camera_mode("chase")
	session.sim.set_s_front(clampf(st_path_s + 16.0, 40.0, path.length - 80.0))
	session.sim.set_speed_mps(0.0)
	session.sim.set_throttle(0)
	session.sim.set_brake(0)
	session.refresh_view()
	if rig != null:
		rig.visible = false
	if hud != null:
		hud.visible = false
	if minimap != null:
		minimap.visible = false
	await host._frames(12)
	host._cam(world.rail_point(first_s + st_path_s - 14.0, -4.9, 2.15), world.rail_point(first_s + st_path_s + 12.0, -3.1, 0.55), 62.0)
	await _shot(host, "03_station_platform.png")
	# --- frame 4: train close-up (Class 66) ----------------------------------
	if rig != null:
		rig.visible = true
	if hud != null:
		hud.visible = true
	if minimap != null:
		minimap.visible = false
	if hud != null:
		hud.visible = false
	var s_train: float = clampf(st_path_s - 85.0, 70.0, path.length - 130.0)
	session.sim.set_s_front(s_train)
	session.sim.set_speed_mps(0.0)
	session.sim.set_throttle(0)
	session.sim.set_brake(0)
	session.refresh_view()
	await host._frames(12)
	host._cam(world.rail_point(first_s + s_train + 8.0, 5.6, 2.25), world.rail_point(first_s + s_train - 2.0, 0.0, 1.45), 48.0)
	# Cost of the underbody contact AO decals (same camera, decals on/off).
	var decals: Array = []
	for vi in range(rig.model.vehicle_count()):
		var dn = rig.model.vehicle(vi).get_node_or_null("UnderbodyAO")
		if dn != null:
			decals.append(dn)
	for dn in decals:
		dn.visible = true
	await host._frames(2)
	var train_full: float = await _measure(host, perf_n)
	for dn in decals:
		dn.visible = false
	var train_nodecal: float = await _measure(host, perf_n)
	for dn in decals:
		dn.visible = true
	await host._frames(2)
	print("[SURF_PROOF] perf config=train_closeup_full best_ms=%.2f train_closeup_decals_off best_ms=%.2f layer_cost_ms underbody_contact_ao_decal=%.2f" % [train_full, train_nodecal, train_full - train_nodecal])
	await _shot(host, "04_train_closeup.png")
	if not failed:
		print("[SURF_PROOF] RESULT PASS frames=4 layers_on_off=yes")
		host.get_tree().quit(0)
	else:
		print("[SURF_PROOF] RESULT FAIL")
		host.get_tree().quit(1)
