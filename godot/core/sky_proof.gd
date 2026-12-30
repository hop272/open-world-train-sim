extends RefCounted
# Graphics 2 proof (OW_SKY_PROOF=<dir>), run from main.gd.
# Prints sun position, sky brightness and shadow settings for morning, midday
# and dusk (dry and wet weather), the frame cost with each new layer on/off,
# and saves proof frames of the Stirling bend, station platform and a train
# close-up. Temporary output only: delete the folder after the run.

const WorldLook = preload("res://core/world_look.gd")
const OwConditions = preload("res://core/ow_conditions.gd")

var failed := false
var dir := ""
var shots := 0


func _fail(note: String) -> void:
	failed = true
	print("[SKY_PROOF] FAIL: %s" % note)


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
	print("[SKY_PROOF] bend s=%.0f heading_change_deg=%.1f" % [best_s, rad_to_deg(best)])
	return best_s


func _snap_conditions(host, hour: float, preset: String) -> void:
	var store = host.store
	store.settings["quality"] = "Medium"
	store.settings["fsr"] = false
	store.settings["ow_time_mode"] = "Fixed"
	store.settings["ow_fixed_hour"] = hour
	store.settings["time_of_day"] = hour
	store.settings["ow_weather_mode"] = "Preset"
	store.settings["ow_weather_preset"] = preset
	store.settings["weather"] = "Rain" if preset.contains("rain") else "Clear"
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


func _print_light(host, label: String) -> void:
	var c = host.conditions
	var fx = host._fx
	var hour: float = float(fx.hour) if fx != null else float(c.time.get("local_time", 12.0))
	var ws: Dictionary = c.weather_state if c != null else {}
	var rep: Dictionary = WorldLook.light_report(hour, ws, host._env_nodes)
	var sh: Dictionary = rep.get("shadow", {})
	var sc: Color = rep.get("sun_color", Color.WHITE)
	print("[SKY_PROOF] light %s hour=%.2f sun_az=%.1f sun_el=%.1f sun_energy=%.3f sun_rgb=(%.2f,%.2f,%.2f) sky_lum=%.4f ambient=%.3f exposure=%.2f moon=%.3f night=%.2f stars=%.2f cloud=%.2f weather=%s" % [
		label, hour, float(rep["sun_az_deg"]), float(rep["sun_el_deg"]), float(rep["sun_energy"]), sc.r, sc.g, sc.b,
		float(rep["sky_lum"]), float(rep["ambient_energy"]), float(rep["exposure"]), float(rep["moon_energy"]),
		float(rep["night"]), float(rep["stars"]), float(rep["cloud_cover"]), str(ws.get("kind", "?"))])
	print("[SKY_PROOF] shadow %s mode=%s max_distance=%.0f blur=%.2f bias=%.3f normal_bias=%.2f angular=%.2f enabled=%s low=%s" % [
		label, str(sh.get("mode", "?")), float(sh.get("max_distance_m", 0.0)), float(sh.get("blur", 0.0)),
		float(sh.get("bias", 0.0)), float(sh.get("normal_bias", 0.0)), float(sh.get("angular_deg", 0.0)),
		str(sh.get("enabled", false)), str(sh.get("low", false))])


func run(host, out_dir: String) -> void:
	dir = out_dir
	DirAccess.make_dir_recursive_absolute(dir)
	var perf_n: int = maxi(2, int(OS.get_environment("OW_SKY_PERF_N")) if OS.get_environment("OW_SKY_PERF_N") != "" else 3)
	host._ensure_env()
	host._open_menu()
	await host._frames(3)
	_snap_conditions(host, 12.0, "partly cloudy")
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
	await host._frames(12)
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
	var ws: Dictionary = world.scenery_info()
	print("[SKY_PROOF] world signal_marks=%d lamp_marks=%d location=%.4f,%.4f" % [
		(ws.get("signal_marks", []) as Array).size(), (ws.get("lamp_marks", []) as Array).size(),
		float(host.conditions.lat), float(host.conditions.lon)])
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
	print("[SKY_PROOF] station name=%s path_s=%.1f" % [str(st.get("name", "")), st_path_s])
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
	var times := [["morning", 8.0], ["midday", 12.0], ["dusk", 18.0]]
	var weathers := [["dry", "partly cloudy"], ["wet", "rain"]]
	# Optional short night-only run: stars, moon, platform lamps, signal lamps and
	# train headlamps at 22:00.
	if OS.get_environment("OW_SKY_NIGHT_ONLY") == "1":
		_snap_conditions(host, 22.0, "clear")
		await host._frames(5)
		for vname in ["bend", "station", "train"]:
			session.sim.set_s_front(float(view_s[vname]))
			session.sim.set_speed_mps(0.0)
			session.refresh_view()
			await host._frames(18)
			var vcn: Array = views[vname]
			if rig != null:
				rig.visible = vname == "train"
			host._cam(vcn[0], vcn[1], float(vcn[2]))
			_set_wet(host, false)
			await host._frames(3)
			_print_light(host, "night_%s" % vname)
			await _shot(host, "%s_night_dry.png" % vname)
		# One moon-facing frame: stars and the moon disc at full sky resolution.
		var eye_m: Vector3 = views["station"][0]
		var lr: Dictionary = WorldLook.light_report(22.0, host.conditions.weather_state if host.conditions != null else {}, host._env_nodes)
		var md: Vector3 = lr.get("moon_dir", Vector3(0.0, 1.0, 0.0))
		if rig != null:
			rig.visible = false
		host._cam(eye_m, eye_m + md * 60.0 + Vector3(0.0, 1.5, 0.0), 55.0)
		_set_wet(host, false)
		await host._frames(3)
		await _shot(host, "station_night_moon.png")
		if not failed:
			print("[SKY_PROOF] RESULT PASS frames=%d layers_on_off=night_only" % shots)
			host.get_tree().quit(0)
		else:
			print("[SKY_PROOF] RESULT FAIL")
			host.get_tree().quit(1)
		return
	# --- frames: 3 views x 3 times x dry/wet --------------------------------
	# Move the train to each view first so the streamed tiles around the camera load.
	for vname in ["bend", "station", "train"]:
		var vc: Array = views[vname]
		session.sim.set_s_front(float(view_s[vname]))
		session.sim.set_speed_mps(0.0)
		session.sim.set_throttle(0)
		session.sim.set_brake(0)
		session.refresh_view()
		await host._frames(18)
		if host._fx != null:
			host._fx._refresh_marks()
		for tw in times:
			var tname: String = tw[0]
			var hour: float = float(tw[1])
			for ww in weathers:
				var wname: String = ww[0]
				_snap_conditions(host, hour, ww[1])
				await host._frames(5)
				if rig != null:
					rig.visible = vname == "train"
				host._cam(vc[0], vc[1], float(vc[2]))
				_set_wet(host, wname == "wet")
				await host._frames(2)
				_print_light(host, "%s_%s_%s" % [vname, tname, wname])
				await _shot(host, "%s_%s_%s.png" % [vname, tname, wname])
	# --- same views with reflections off and shadows low --------------------
	WorldLook.set_reflections_off(true)
	WorldLook.set_shadows_low(true)
	WorldLook.apply_shadow_settings(host._env_nodes, "Medium")
	for vname in ["bend", "station", "train"]:
		var vc2: Array = views[vname]
		session.sim.set_s_front(float(view_s[vname]))
		session.refresh_view()
		await host._frames(18)
		_snap_conditions(host, 12.0, "rain")
		await host._frames(5)
		host._fx.set_quality("Medium")
		host._fx.apply_options()
		if rig != null:
			rig.visible = vname == "train"
		host._cam(vc2[0], vc2[1], float(vc2[2]))
		_set_wet(host, true)
		await host._frames(3)
		if vname == "bend":
			_print_light(host, "midday_wet_refloff_shadowslow")
		await _shot(host, "%s_midday_wet_refloff_shadowslow.png" % vname)
	WorldLook.set_reflections_off(false)
	WorldLook.set_shadows_low(false)
	WorldLook.apply_shadow_settings(host._env_nodes, "Medium")
	host._fx.set_quality("Medium")
	host._fx.apply_options()
	# --- frame cost: each layer on and off (bend, midday wet) ----------------
	session.sim.set_s_front(float(view_s["bend"]))
	session.refresh_view()
	await host._frames(18)
	_snap_conditions(host, 12.0, "rain")
	await host._frames(5)
	if rig != null:
		rig.visible = false
	var vcb: Array = views["bend"]
	host._cam(vcb[0], vcb[1], float(vcb[2]))
	_set_wet(host, true)
	await host._frames(3)
	# Interleaved on/off blocks with a full reference before and after each layer
	# so slow drift on the software renderer does not look like layer cost.
	var timing := {}
	timing["full"] = await _measure(host, perf_n)
	# Planar reflections off (mirror camera + reflection shader sample).
	host._fx.set_planar_enabled(false)
	await host._frames(2)
	timing["reflections_off"] = await _measure(host, perf_n)
	host._fx.set_planar_enabled(true)
	host._fx.set_quality("Medium")
	host._fx.apply_options()
	_set_wet(host, true)
	await host._frames(2)
	timing["full_b"] = await _measure(host, perf_n)
	# Shadows low (single orthogonal cascade, short distance).
	WorldLook.set_shadows_low(true)
	WorldLook.apply_shadow_settings(host._env_nodes, "Medium")
	await host._frames(2)
	timing["shadows_low"] = await _measure(host, perf_n)
	WorldLook.set_shadows_low(false)
	WorldLook.apply_shadow_settings(host._env_nodes, "Medium")
	await host._frames(2)
	timing["full_c"] = await _measure(host, perf_n)
	# Local lights off (signal and platform lamp lights).
	host._fx.lights_off = true
	for l in host._fx._sig_lights + host._fx._lamp_lights:
		l.visible = false
	await host._frames(2)
	timing["local_lights_off"] = await _measure(host, perf_n)
	host._fx.lights_off = false
	await host._frames(2)
	timing["full_d"] = await _measure(host, perf_n)
	# Low quality fallback (planar off, SSAO/SSR/glow/detail off, 3D scale 0.67).
	host._set_quality("Low")
	await host._frames(3)
	timing["low_fallback"] = await _measure(host, perf_n)
	host._set_quality("Medium")
	WorldLook.apply_shadow_settings(host._env_nodes, "Medium")
	if host._fx != null:
		host._fx.apply_options()
	_set_wet(host, true)
	await host._frames(2)
	timing["full_e"] = await _measure(host, perf_n)
	for k in ["full", "reflections_off", "full_b", "shadows_low", "full_c", "local_lights_off", "full_d", "low_fallback", "full_e"]:
		var ms: float = float(timing[k])
		print("[SKY_PROOF] perf config=%s best_ms=%.2f fps_equiv=%.2f delta_vs_first_full_ms=%.2f" % [k, ms, 1000.0 / maxf(ms, 0.001), ms - float(timing["full"])])
	var ref_r: float = 0.5 * (float(timing["full"]) + float(timing["full_b"]))
	var ref_s: float = 0.5 * (float(timing["full_b"]) + float(timing["full_c"]))
	var ref_l: float = 0.5 * (float(timing["full_c"]) + float(timing["full_d"]))
	print("[SKY_PROOF] perf layer_cost_ms planar_reflections=%.2f sun_shadows_pssm4_to_low=%.2f local_lights=%.2f all_graphics2_layers_full_vs_low=%.2f (cost = bracketing full best_ms minus layer-off best_ms; frame=1280x720 Medium, software llvmpipe renderer, NOT an RX 7600 measurement)" % [
		ref_r - float(timing["reflections_off"]), ref_s - float(timing["shadows_low"]),
		ref_l - float(timing["local_lights_off"]), float(timing["full"]) - float(timing["low_fallback"])])
	if not failed:
		print("[SKY_PROOF] RESULT PASS frames=%d layers_on_off=yes" % shots)
		host.get_tree().quit(0)
	else:
		print("[SKY_PROOF] RESULT FAIL")
		host.get_tree().quit(1)
