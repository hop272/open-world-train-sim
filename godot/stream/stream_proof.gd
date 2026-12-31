extends RefCounted
## Streaming proof run at Stirling on the HST 43159, real cached data.
##
## Start with:  OW_CACHE=/tmp/owcache OW_STREAM_PROOF=<dir> godot --path godot
##
## Drives the HST along the real line from the start through the tile
## boundaries at world s = 1120, 1620, 2120 and 2620, past the old corridor
## end (1140 m). At every boundary it saves cab, outside (side) and seam
## close-up frames, checks the tile seam geometry and prints streaming numbers
## (tiles loaded, tiles queued, frame time, memory).

const DT := 1.0 / 30.0


func run(main, dir: String) -> void:
	DirAccess.make_dir_recursive_absolute(dir)
	main._ensure_env()
	main._open_menu()
	await main._frames(2)
	main.menu.start_requested.emit(1, "scenario_stirling")
	await main._wait_drive_ready()
	if main.session == null or main.world == null or main.path == null:
		print("[stream] FAILED: no real driving session for scenario_stirling")
		main.get_tree().quit(1)
		return
	var session = main.session
	var world = main.world
	var path = main.path
	session.input_enabled = false
	session.set_process(false)
	main._freeze()
	session.set_camera_mode("cab")
	session.refresh_view()

	var first_s: float = float(world.route_first_s())
	var tile_len: float = float(world.tile_len())
	var tile_s0: float = float(world.tile_start())
	var nt: int = int(world.tile_count())
	var st: Dictionary = world.stream_stats()
	print("[stream] HST %s %s | route s %.0f..%.0f | tiles=%d len=%.0f start=%.0f" % [
		str(session.info.get("name", "")), str(session.info.get("number", "")),
		first_s, float(world.route_last_s()), nt, tile_len, tile_s0])
	var grid := PackedStringArray()
	for k in range(nt):
		grid.append("%d:[%.0f..%.0f]" % [k, tile_s0 + k * tile_len, tile_s0 + (k + 1) * tile_len])
	print("[stream] tile grid: ", " ".join(grid))
	print("[stream] stream window: behind=%.0f ahead=%.0f hysteresis=%.0f budget=%.1f ms workers=%d" % [
		float(st.get("behind", 0.0)), float(st.get("ahead", 0.0)), float(st.get("hysteresis", 0.0)),
		float(st.get("budget_ms", 0.0)), int(st.get("worker_threads", 0))])
	print("[stream] initial: loaded=%s queued=%s loaded_mb=%.1f rss_mb=%.0f initial_load_ms=%.1f" % [
		str(st.get("tiles_loaded", [])), str(st.get("tiles_queued", [])),
		float(st.get("loaded_mb", 0.0)), float(st.get("rss_mb", 0.0)), float(st.get("initial_load_ms", 0.0))])

	var stops: Array = [
		{"kind": "boundary", "s": 1120.0},
		{"kind": "old_end", "s": 1140.0},
		{"kind": "boundary", "s": 1620.0},
		{"kind": "boundary", "s": 2120.0},
		{"kind": "boundary", "s": 2620.0},
	]
	session.sim.set_throttle(7)
	session.sim.set_brake(0)
	session.sim.set_reverser(0)
	var frames := 0
	var frame_us_sum := 0
	var frame_us_max := 0
	var over_4ms := 0
	var over_8ms := 0
	var rss_max := 0.0
	var stop_idx := 0
	var sim_time := 0.0
	var drive_start_s: float = session.sim.get_s_front() + first_s
	var last_log_s := -1000.0
	while stop_idx < stops.size() and frames < 30000:
		var sf: float = session.sim.get_s_front()
		var t0 := Time.get_ticks_usec()
		var smp: Dictionary = path.sample(sf)
		session.sim.step(DT, float(smp["grade"]), path.speed_limit_for(sf, session.sim.consist_length()))
		if session.sim.get_s_front() > path.length:
			session.sim.set_s_front(path.length)
			session.sim.set_speed_mps(0.0)
		var s_world: float = session.sim.get_s_front() + first_s
		world.update_stream(s_world, false)
		# Keep the train, the listener camera and the 3D sound running while
		# tiles stream in and out, as in play.
		session._place()
		session._update_camera()
		session._update_sound(DT)
		var us := Time.get_ticks_usec() - t0
		frames += 1
		sim_time += DT
		frame_us_sum += us
		if us > frame_us_max:
			frame_us_max = us
		if us > 4000:
			over_4ms += 1
		if us > 8000:
			over_8ms += 1
		if s_world - last_log_s >= 250.0:
			last_log_s = s_world
			var ls: Dictionary = world.stream_stats()
			if float(ls.get("rss_mb", 0.0)) > rss_max:
				rss_max = float(ls.get("rss_mb", 0.0))
			print("[stream] drive s=%.0f km/h=%.0f loaded=%s queued=%s loaded_mb=%.1f rss_mb=%.0f max_update_ms=%.2f max_integrate_ms=%.2f builds=%d unloads=%d" % [
				s_world, session.sim.speed_kmh(), str(ls.get("tiles_loaded", [])), str(ls.get("tiles_queued", [])),
				float(ls.get("loaded_mb", 0.0)), float(ls.get("rss_mb", 0.0)),
				float(ls.get("max_update_ms", 0.0)), float(ls.get("max_integrate_ms", 0.0)),
				int(ls.get("tiles_built_total", 0)), int(ls.get("tiles_unloaded_total", 0))])
		var stop: Dictionary = stops[stop_idx]
		if s_world >= float(stop["s"]) - 0.005:
			var rs: Dictionary = world.stream_stats()
			if float(rs.get("rss_mb", 0.0)) > rss_max:
				rss_max = float(rs.get("rss_mb", 0.0))
			await _capture(main, dir, stop, s_world, session, world)
			stop_idx += 1

	# Summary.
	var fs: Dictionary = world.stream_stats()
	var total_m = float(session.sim.get_s_front() + first_s) - drive_start_s
	print("[stream] SUMMARY frames=%d sim_s=%.1f distance_m=%.0f s_world=%.1f speed_kmh=%.0f" % [
		frames, sim_time, total_m, float(session.sim.get_s_front() + first_s), session.sim.speed_kmh()])
	print("[stream] FRAME TIME (30 Hz simulation step, no render): avg=%.3f ms max=%.3f ms over_4ms=%d over_8ms=%d" % [
		float(frame_us_sum) / float(maxi(frames, 1)) / 1000.0, float(frame_us_max) / 1000.0, over_4ms, over_8ms])
	print("[stream] STREAM: initial_load_ms=%.1f last_update_ms=%.3f max_update_ms=%.3f max_integrate_ms=%.3f" % [
		float(fs.get("initial_load_ms", 0.0)), float(fs.get("last_update_ms", 0.0)), float(fs.get("max_update_ms", 0.0)), float(fs.get("max_integrate_ms", 0.0))])
	print("[stream] MEMORY: loaded_mb=%.1f peak_loaded_mb=%.1f rss_mb_max=%.0f rss_mb_end=%.0f" % [
		float(fs.get("loaded_mb", 0.0)), float(fs.get("peak_loaded_mb", 0.0)), rss_max, float(fs.get("rss_mb", 0.0))])
	print("[stream] TILES: built=%d unloaded=%d loaded=%s queued=%s" % [
		int(fs.get("tiles_built_total", 0)), int(fs.get("tiles_unloaded_total", 0)),
		str(fs.get("tiles_loaded", [])), str(fs.get("tiles_queued", []))])
	var snd = session.sound
	if snd != null:
		var lv: Dictionary = snd.last_levels
		var db: Dictionary = snd.applied_db()
		var sp: Dictionary = snd.spatial_report()
		print("[stream] SOUND (3D, cab listener, updated every frame while tiles stream): clacks=%d horn_plays=%d | idle %.3f (%.1f dB) load %.3f (%.1f dB) wind %.3f (%.1f dB) rolling %.3f (%.1f dB) clack %.1f dB squeal %.3f (%.1f dB) hum %.3f (%.1f dB) | engine_dist=%.1f m gain=%.3f wheel_dist=%.1f m gain=%.3f horn_gain=%.3f bogies=%d clack_players=%d | kmh=%.0f | tiles built=%d unloaded=%d" % [
			int(snd.clack_count), int(snd.horn_count),
			float(lv.get("idle", 0.0)), float(db.get("idle", -80.0)), float(lv.get("load", 0.0)), float(db.get("load", -80.0)),
			float(lv.get("wind", 0.0)), float(db.get("wind", -80.0)), float(lv.get("rolling", 0.0)), float(db.get("rolling", -80.0)),
			float(db.get("clack", -80.0)), float(lv.get("squeal", 0.0)), float(db.get("squeal", -80.0)),
			float(lv.get("hum", 0.0)), float(db.get("hum", -80.0)),
			float(sp.get("engine_dist", 0.0)), float(sp.get("engine_gain", 0.0)), float(sp.get("wheel_dist", 0.0)),
			float(sp.get("wheel_gain", 0.0)), float(sp.get("horn_gain", 0.0)), int(sp.get("bogies", 0)), int(sp.get("clack_players", 0)),
			session.sim.speed_kmh(), int(fs.get("tiles_built_total", 0)), int(fs.get("tiles_unloaded_total", 0))])
	var sinf: Dictionary = world.scenery_info()
	print("[stream] SCENERY: buildings_placed=%d buildings_pitched=%d buildings_flat=%d signals_placed=%d masts_placed=%d trees_placed=%d bushes_placed=%d wall_panels=%d water_areas_placed=%d water_lines_placed=%d roads_placed=%d bridges_placed=%d clearances_violations=%d scenery_tris=%d" % [
		int(sinf.get("buildings_placed", 0)), int(sinf.get("buildings_pitched", 0)), int(sinf.get("buildings_flat", 0)),
		int(sinf.get("signals_placed", 0)), int(sinf.get("masts_placed", 0)), int(sinf.get("trees_placed", 0)),
		int(sinf.get("bushes_placed", 0)), int(sinf.get("wall_panels", 0)), int(sinf.get("water_areas_placed", 0)),
		int(sinf.get("water_lines_placed", 0)), int(sinf.get("roads_placed", 0)), int(sinf.get("bridges_placed", 0)),
		int(sinf.get("clearances_violations", 0)), int(sinf.get("scenery_tris", 0))])
	print("[stream] done")
	main.get_tree().quit(0)


func _capture(main, dir: String, stop: Dictionary, s_world: float, session, world) -> void:
	var sf: float = session.sim.get_s_front()
	# Pose and HUD only; tiles were streamed in frame by frame, no flush here.
	session._stream_update(false)
	session._place()
	session._update_camera()
	session._push_ui()
	var st: Dictionary = world.stream_stats()
	var s0: float = float(world.tile_start())
	var tile_len: float = float(world.tile_len())
	var k_now: int = int(world.tile_of_s(s_world))
	print("[stream] STOP %s s_world=%.2f path_s=%.2f speed=%.1f km/h tile_now=%d window=[%d..%d] loaded=%s queued=%s loaded_mb=%.1f peak_mb=%.1f rss_mb=%.0f builds=%d unloads=%d max_update_ms=%.2f max_integrate_ms=%.2f" % [
		str(stop["kind"]), s_world, sf, session.sim.speed_kmh(), k_now,
		int(st.get("window_first", 0)), int(st.get("window_last", 0)),
		str(st.get("tiles_loaded", [])), str(st.get("tiles_queued", [])),
		float(st.get("loaded_mb", 0.0)), float(st.get("peak_loaded_mb", 0.0)), float(st.get("rss_mb", 0.0)),
		int(st.get("tiles_built_total", 0)), int(st.get("tiles_unloaded_total", 0)),
		float(st.get("max_update_ms", 0.0)), float(st.get("max_integrate_ms", 0.0))])
	if str(stop["kind"]) == "boundary":
		var B: float = float(stop["s"])
		var k: int = int(round((B - s0) / tile_len))
		var seam: Dictionary = world.seam_check(k)
		print("[stream] SEAM boundary=%.0f tiles=%d|%d ground_shared=%d ballast_shared=%d rails_shared=%d sleepers_shared=%d track_crosses=%s max_error_m=%.7f ok=%s" % [
			B, int(seam.get("tile_lo", -1)), int(seam.get("tile_hi", -1)),
			int(seam.get("ground_shared", 0)), int(seam.get("ballast_shared", 0)),
			int(seam.get("rails_shared", 0)), int(seam.get("sleepers_shared", 0)),
			str(seam.get("track_crosses", false)), float(seam.get("max_error_m", -1.0)), str(seam.get("ok", false))])
		session.set_camera_mode("cab")
		session._place()
		session._update_camera()
		session._push_ui()
		await main._save(dir, "seam%d_cab.png" % int(B))
		session.set_camera_mode("side")
		session._place()
		session._update_camera()
		session._push_ui()
		await main._save(dir, "seam%d_side.png" % int(B))
		# Outside close-up looking along the line across the tile join.
		main._cam(world.rail_point(B - 26.0, 8.0, 4.2), world.rail_point(B + 26.0, 0.0, 0.7), 58.0)
		await main._save(dir, "seam%d_outside.png" % int(B))
		session.set_camera_mode("cab")
		session._place()
		session._update_camera()
		session._push_ui()
	else:
		session.set_camera_mode("cab")
		session._place()
		session._update_camera()
		session._push_ui()
		await main._save(dir, "old_end_%d_cab.png" % int(stop["s"]))
		session.set_camera_mode("chase")
		session._place()
		session._update_camera()
		session._push_ui()
		await main._save(dir, "old_end_%d_chase.png" % int(stop["s"]))
		session.set_camera_mode("cab")
