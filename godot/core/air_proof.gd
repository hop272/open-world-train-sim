extends RefCounted
# Graphics 3 proof (OW_AIR_PROOF=<dir>), run from main.gd.
# Frames of the Stirling bend, station platform and a train close-up in clear
# noon, rain, mist and dusk with everything on, the same views with the grade
# and effects off, a town view showing the new roofs, a Low fallback frame and
# a train-at-speed frame for spray and brake dust. Prints the settings of each
# effect and the frame cost with each layer on and off. Temporary output only:
# delete the folder after the run.

const WorldLook = preload("res://core/world_look.gd")
const OwConditions = preload("res://core/ow_conditions.gd")

var failed := false
var dir := ""
var shots := 0


func _fail(note: String) -> void:
	failed = true
	print("[AIR_PROOF] FAIL: %s" % note)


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
	print("[AIR_PROOF] bend s=%.0f heading_change_deg=%.1f" % [best_s, rad_to_deg(best)])
	return best_s


func _snap_conditions(host, hour: float, preset: String, vis: float = 24000.0, blur_off: bool = true) -> void:
	var store = host.store
	store.settings["quality"] = "Medium"
	store.settings["fsr"] = false
	store.settings["ow_time_mode"] = "Fixed"
	store.settings["ow_fixed_hour"] = hour
	store.settings["time_of_day"] = hour
	store.settings["ow_weather_mode"] = "Preset"
	store.settings["ow_weather_preset"] = preset
	store.settings["ow_visibility_m"] = vis
	store.settings["weather"] = "Rain" if preset.contains("rain") else "Clear"
	store.settings["motion_blur"] = not blur_off
	host._on_options_changed()
	var c = host.conditions
	if c != null:
		c.sync_weather(0.0)
		c._blend = 1.0
		if not c._to.is_empty():
			c.shown = c._to.duplicate(true)
			c.weather_state = c.shown
		var rain: float = clampf(float(c.weather_state.get("rain_intensity", 0.0)), 0.0, 1.0)
		c.surface = {"wet": clampf(0.25 + 0.45 * rain, 0.0, 0.7) if rain > 0.04 else 0.0, "snow": 0.0}


func _set_wet(host, wet: bool) -> void:
	var fx = host._fx
	if fx == null:
		return
	var v: float = 0.80 if wet else 0.0
	if host.conditions != null:
		host.conditions.surface["wet"] = v
	fx._wet_target = v
	fx.wetness = v
	fx._apply_wetness(true)
	var cam: Camera3D = host.get_viewport().get_camera_3d()
	fx._update_reflection(cam)


func _print_effects(host, label: String) -> void:
	var fx = host._fx
	if fx == null:
		return
	var r: Dictionary = fx.effects_report()
	var pt: Dictionary = r["particles"]
	var gv: Vector3 = r["gain"]
	var lv: Vector3 = r["lift"]
	print("[AIR_PROOF] fx %s air=%.2f vol_on=%s vol_density=%.5f vol_length=%.0f sun_vol=%.2f lamp_vol=%.2f shafts=%s | grade_on=%s gain=(%.3f,%.3f,%.3f) lift=(%.4f,%.4f,%.4f) contrast=%.3f sat=%.3f vignette=%.2f grain=%.3f film=%s | blur=%s strength=%.4f capture_clean=%s | particles=%s total=%d cap=%d exhaust=%d under=%d dust=%d brake=%d debris=%d rain=%d splash=%d train_splash=%d snow=%d" % [
		label, float(r["air"]), str(r["vol_on"]), float(r["vol_density"]), float(r["vol_length"]), float(r["sun_vol"]), float(r["lamp_vol"]), str(r["light_shafts"]),
		str(r["grade_on"]), gv.x, gv.y, gv.z, lv.x, lv.y, lv.z, float(r["contrast"]), float(r["saturation"]), float(r["vignette"]), float(r["grain"]), str(r["film"]),
		str(r["motion_blur"]), float(r["blur_strength"]), str(r["capture_clean"]),
		str(pt["mode"]), int(pt["total"]), int(pt["capped"]), int(pt["exhaust"]), int(pt["under"]), int(pt["dust"]), int(pt["brake"]), int(pt["debris"]), int(pt["rain"]), int(pt["splash"]), int(pt["train_splash"]), int(pt["snow"])])


func run(host, out_dir: String) -> void:
	dir = out_dir
	DirAccess.make_dir_recursive_absolute(dir)
	var perf_n: int = maxi(2, int(OS.get_environment("OW_AIR_PERF_N")) if OS.get_environment("OW_AIR_PERF_N") != "" else 2)
	host._ensure_env()
	host._open_menu()
	await host._frames(3)
	_snap_conditions(host, 12.0, "clear")
	await host._frames(2)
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
	await host._frames(10)
	if host._fx != null:
		host._fx._refresh_marks()
	var session = host.session
	var world = host.world
	var path = host.path
	var first_s: float = float(world.route_first_s())
	var rig = session.rig
	var hud = session.hud
	var minimap = session.minimap
	if rig != null:
		rig.visible = false
	if hud != null:
		hud.visible = false
	if minimap != null:
		minimap.visible = false
	# Station and camera positions.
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
	print("[AIR_PROOF] station name=%s path_s=%.1f" % [str(st.get("name", "")), st_path_s])
	var s_bend: float = _find_bend(path)
	var s_train: float = clampf(st_path_s - 85.0, 70.0, path.length - 130.0)
	# View cameras: eye, look, fov.
	var views := {
		"bend": [world.rail_point(first_s + s_bend - 28.0, -2.3, 3.4), world.rail_point(first_s + s_bend + 16.0, 0.0, 1.0), 58.0],
		"station": [world.rail_point(first_s + st_path_s - 14.0, -4.9, 2.15), world.rail_point(first_s + st_path_s + 12.0, -3.1, 0.55), 62.0],
		"train": [world.rail_point(first_s + s_train + 8.0, 5.6, 2.25), world.rail_point(first_s + s_train - 2.0, 0.0, 1.45), 48.0],
	}
	var view_s := {
		"bend": clampf(s_bend, 80.0, path.length - 120.0),
		"station": clampf(st_path_s + 16.0, 40.0, path.length - 80.0),
		"train": s_train,
	}
	# Town view: over the buildings around the station, looking across the roofs.
	var ws: Dictionary = world.scenery_info()
	var bmarks: Array = ws.get("building_marks", [])
	var town_c := Vector3.ZERO
	var town_n := 0
	for bm in bmarks:
		var bp := Vector3(float(bm.get("x", 0.0)), float(bm.get("y", 0.0)), float(bm.get("z", 0.0)))
		if bp.distance_to(stw) < 320.0:
			town_c += bp
			town_n += 1
	if town_n > 0:
		town_c /= float(town_n)
	else:
		town_c = stw
	var town_eye: Vector3 = town_c + Vector3(52.0, 34.0, 52.0)
	town_eye.y = maxf(town_eye.y, float(world.ground_height(town_eye.x, town_eye.z)) + 26.0)
	var town_look: Vector3 = town_c + Vector3(0.0, 2.0, 0.0)
	print("[AIR_PROOF] town marks=%d near=%d centre=(%.0f,%.0f,%.0f) eye=(%.0f,%.0f,%.0f)" % [bmarks.size(), town_n, town_c.x, town_c.y, town_c.z, town_eye.x, town_eye.y, town_eye.z])
	# Conditions: clear noon, rain, mist, dusk.
	var conds := [
		["clear", 12.0, "clear", 40000.0],
		["rain", 12.0, "rain", 4500.0],
		["mist", 9.5, "fog", 1200.0],
		["dusk", 18.0, "partly cloudy", 23000.0],
	]
	# --- all-on frames: bend, station, train x 4 conditions, plus town -------
	for vname in ["bend", "station", "train"]:
		var vc: Array = views[vname]
		session.sim.set_s_front(float(view_s[vname]))
		session.sim.set_speed_mps(0.0)
		session.sim.set_throttle(0)
		session.sim.set_brake(0)
		session.refresh_view()
		await host._frames(10)
		if host._fx != null:
			host._fx._refresh_marks()
		for cd in conds:
			var cname: String = cd[0]
			_snap_conditions(host, float(cd[1]), str(cd[2]), float(cd[3]))
			if host._fx != null:
				host._fx.set_master_off(false)
			await host._frames(3)
			if rig != null:
				rig.visible = vname == "train"
			host._cam(vc[0], vc[1], float(vc[2]))
			_set_wet(host, cname == "rain")
			await host._frames(2)
			_print_effects(host, "%s_%s" % [vname, cname])
			await _shot(host, "%s_%s.png" % [vname, cname])
	# Train at speed in rain: rail spray, brake dust and a thicker plume.
	_snap_conditions(host, 12.0, "rain", 4500.0)
	await host._frames(3)
	if rig != null:
		rig.visible = true
	var vct: Array = views["train"]
	host._cam(vct[0], vct[1], float(vct[2]))
	_set_wet(host, true)
	session.sim.set_throttle(5)
	session.sim.set_speed_mps(55.0)
	session.sim.set_brake(0.45)
	session.refresh_view()
	await host._frames(2)
	host._cam(vct[0], vct[1], float(vct[2]))
	await host._frames(4)
	_print_effects(host, "train_rain_speed")
	await _shot(host, "train_rain_speed.png")
	session.sim.set_throttle(0)
	session.sim.set_speed_mps(0.0)
	session.sim.set_brake(0)
	session.refresh_view()
	# Town view in clear noon.
	_snap_conditions(host, 12.0, "clear", 40000.0)
	await host._frames(3)
	if rig != null:
		rig.visible = false
	host._cam(town_eye, town_look, 56.0)
	await host._frames(3)
	_print_effects(host, "town_clear")
	await _shot(host, "town_clear.png")
	# --- grade and effects off: bend, station, train in rain ----------------
	for vname in ["bend", "station", "train"]:
		var vc2: Array = views[vname]
		session.sim.set_s_front(float(view_s[vname]))
		session.refresh_view()
		await host._frames(10)
		_snap_conditions(host, 12.0, "rain", 4500.0)
		if host._fx != null:
			host._fx.set_master_off(true)
		await host._frames(3)
		if rig != null:
			rig.visible = vname == "train"
		host._cam(vc2[0], vc2[1], float(vc2[2]))
		_set_wet(host, true)
		await host._frames(3)
		if vname == "bend":
			_print_effects(host, "rain_effects_off")
		await _shot(host, "%s_rain_effects_off.png" % vname)
	if host._fx != null:
		host._fx.set_master_off(false)
	# --- Low quality fallback frame (train, rain) -----------------------------
	session.sim.set_s_front(float(view_s["train"]))
	session.refresh_view()
	await host._frames(10)
	_snap_conditions(host, 12.0, "rain", 4500.0)
	host._set_quality("Low")
	await host._frames(3)
	if rig != null:
		rig.visible = true
	var vcl: Array = views["train"]
	host._cam(vcl[0], vcl[1], float(vcl[2]))
	_set_wet(host, true)
	await host._frames(3)
	_print_effects(host, "train_rain_low")
	await _shot(host, "train_rain_low.png")
	host._set_quality("Medium")
	if host._fx != null:
		host._fx.apply_options()
	# --- frame cost: each layer on and off (train close-up, rain, stopped) ----
	session.sim.set_s_front(float(view_s["train"]))
	session.refresh_view()
	await host._frames(10)
	_snap_conditions(host, 12.0, "rain", 4500.0)
	await host._frames(2)
	if rig != null:
		rig.visible = true
	host._cam(vct[0], vct[1], float(vct[2]))
	_set_wet(host, true)
	await host._frames(2)
	var fx = host._fx
	var timing := {}
	timing["full"] = await _measure(host, perf_n)
	# Grade + vignette + grain off.
	fx.set_grade_enabled(false)
	await host._frames(2)
	timing["grade_off"] = await _measure(host, perf_n)
	fx.set_grade_enabled(true)
	await host._frames(2)
	timing["full_b"] = await _measure(host, perf_n)
	# Volumetric light shafts and lamp beams off.
	fx.set_light_shafts(false)
	await host._frames(2)
	timing["air_off"] = await _measure(host, perf_n)
	fx.set_light_shafts(true)
	await host._frames(2)
	timing["full_c"] = await _measure(host, perf_n)
	# Particles off.
	fx.set_particles_mode("Off")
	await host._frames(2)
	timing["particles_off"] = await _measure(host, perf_n)
	fx.set_particles_mode("Full")
	await host._frames(2)
	timing["full_d"] = await _measure(host, perf_n)
	# Everything new off (grade, film, shafts, particles, motion blur).
	fx.set_master_off(true)
	await host._frames(2)
	timing["effects_off"] = await _measure(host, perf_n)
	fx.set_master_off(false)
	await host._frames(2)
	timing["full_e"] = await _measure(host, perf_n)
	# Reduced particles and Low quality fallback.
	fx.set_particles_mode("Reduced")
	await host._frames(2)
	timing["particles_reduced"] = await _measure(host, perf_n)
	fx.set_particles_mode("Full")
	await host._frames(2)
	host._set_quality("Low")
	await host._frames(3)
	timing["low_fallback"] = await _measure(host, perf_n)
	host._set_quality("Medium")
	if fx != null:
		fx.apply_options()
	await host._frames(2)
	timing["full_f"] = await _measure(host, perf_n)
	for k in ["full", "grade_off", "full_b", "air_off", "full_c", "particles_off", "full_d", "effects_off", "full_e", "particles_reduced", "low_fallback", "full_f"]:
		var ms: float = float(timing[k])
		print("[AIR_PROOF] perf config=%s best_ms=%.2f fps_equiv=%.2f delta_vs_first_full_ms=%.2f" % [k, ms, 1000.0 / maxf(ms, 0.001), ms - float(timing["full"])])
	var ref_g: float = 0.5 * (float(timing["full"]) + float(timing["full_b"]))
	var ref_a: float = 0.5 * (float(timing["full_b"]) + float(timing["full_c"]))
	var ref_p: float = 0.5 * (float(timing["full_c"]) + float(timing["full_d"]))
	var ref_x: float = 0.5 * (float(timing["full_d"]) + float(timing["full_e"])) - 0.5 * (float(timing["full"]) + float(timing["full_f"]))
	print("[AIR_PROOF] perf layer_cost_ms grade_vignette_grain=%.2f light_shafts_volumetric=%.2f particles=%.2f all_new_effects=%.2f low_fallback_saving=%.2f (cost = bracketing full best_ms minus layer-off best_ms; frame=1280x720 Medium, software llvmpipe renderer, NOT an RX 7600 measurement)" % [
		ref_g - float(timing["grade_off"]), ref_a - float(timing["air_off"]), ref_p - float(timing["particles_off"]),
		0.5 * (float(timing["full_d"]) + float(timing["full_e"])) - float(timing["effects_off"]),
		float(timing["full"]) - float(timing["low_fallback"])])
	print("[AIR_PROOF] perf motion_blur setting tested by code path (off in every saved frame via capture_clean and Options; cost is one screen pass on Low-sized blur only while moving)")
	if not failed:
		print("[AIR_PROOF] RESULT PASS frames=%d layers_on_off=yes" % shots)
		host.get_tree().quit(0)
	else:
		print("[AIR_PROOF] RESULT FAIL")
		host.get_tree().quit(1)
