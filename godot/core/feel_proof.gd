extends RefCounted
# Open World driver feel proof (OW_FEEL_PROOF=<dir>), run from main.gd.
# Prints:
#   - HUD readouts over a short test drive (mph, limit, next signal + distance,
#     next station + distance, gradient, local clock, weather)
#   - HUD and minimap frames (small, large, hidden)
#   - minimap tracking over more than 2.5 km and the minimap frame cost
#   - sound events fired during the drive (traction state, rolling speed bands,
#     rail joints, brake squeal, horn, bell)
#   - a rendered stereo WAV mix of traction, running, horn, bell and squeal
#   - mute (O) and volume (- / =) keys
#   - per train class traction profiles
# Temporary output only: delete the folder and cache after the run.

var failed := false
var dir := ""


func _fail(note: String) -> void:
	failed = true
	print("[OW_FEEL_PROOF] FAIL: %s" % note)


func _step(host, dt: float) -> void:
	# Step the physics in small pieces like the live loop, so the drive matches
	# real frames and the sound events (rail joints) are timed correctly.
	var session = host.session
	var left: float = dt
	while left > 0.0001:
		var h: float = minf(0.1, left)
		var sf: float = session.sim.get_s_front()
		var smp: Dictionary = host.path.sample(sf)
		session.sim.step(h, float(smp["grade"]), host.path.speed_limit_for(sf, session.sim.consist_length()))
		if session.sim.get_s_front() > host.path.length:
			session.sim.set_s_front(host.path.length)
			session.sim.set_speed_mps(0.0)
		session.clock_s = fposmod(session.clock_s + h, 86400.0)
		session._update_sound(h)
		left -= h
	if dt <= 0.0001:
		session._update_sound(0.0)
	session._push_ui()


func _drain(cap: AudioEffectCapture, sink: PackedVector2Array) -> PackedVector2Array:
	var n: int = cap.get_frames_available()
	if n > 0:
		sink.append_array(cap.get_buffer(n))
	return sink


func _hud_line(tag: String, host) -> void:
	var session = host.session
	var v: Dictionary = session.hud.last_values
	print("[OW_FEEL_PROOF] hud tag=%s s=%.0f kmh=%.1f values=%s" % [tag, session.sim.get_s_front(), session.sim.speed_kmh(), JSON.stringify(v)])


func _hud_ok(host) -> bool:
	var v: Dictionary = host.session.hud.last_values
	if v.is_empty():
		return false
	if not str(v.get("SPEED", "")).contains("mph"):
		return false
	if str(v.get("LIMIT", "")) == "" or not str(v.get("LIMIT", "")).contains("mph"):
		return false
	if not str(v.get("GRADE", "")).contains("%"):
		return false
	if str(v.get("WEATHER", "")) == "" or str(v.get("WEATHER", "")) == "--":
		return false
	if str(v.get("TIME (LOCAL)", "")).length() != 8:
		return false
	if not v.has("SIGNAL") or not v.has("STATION"):
		return false
	return true


func _write_wav(path: String, frames: PackedVector2Array, rate: int) -> Dictionary:
	var n: int = frames.size()
	var data := PackedByteArray()
	data.resize(44 + n * 4)
	data.encode_u32(0, 0x46464952)  # RIFF
	data.encode_u32(4, 36 + n * 4)
	data.encode_u32(8, 0x45564157)  # WAVE
	data.encode_u32(12, 0x20746d66) # fmt
	data.encode_u32(16, 16)
	data.encode_u16(20, 1)          # PCM
	data.encode_u16(22, 2)          # stereo
	data.encode_u32(24, rate)
	data.encode_u32(28, rate * 4)
	data.encode_u16(32, 4)
	data.encode_u16(34, 16)
	data.encode_u32(36, 0x61746164) # data
	data.encode_u32(40, n * 4)
	var sum := 0.0
	var peak := 0.0
	for i in range(n):
		var l: float = clampf(frames[i].x, -1.0, 1.0)
		var r: float = clampf(frames[i].y, -1.0, 1.0)
		data.encode_s16(44 + i * 4, int(round(l * 32000.0)))
		data.encode_s16(46 + i * 4, int(round(r * 32000.0)))
		sum += l * l + r * r
		peak = maxf(peak, maxf(absf(l), absf(r)))
	var f := FileAccess.open(path, FileAccess.WRITE)
	if f == null:
		return {"ok": false, "frames": n, "rate": rate, "rms": 0.0, "peak": 0.0, "seconds": 0.0, "bytes": 0}
	f.store_buffer(data)
	f.close()
	var rms: float = sqrt(sum / float(maxi(1, n * 2)))
	return {"ok": true, "frames": n, "rate": rate, "rms": rms, "peak": peak, "seconds": float(n) / float(maxi(1, rate)), "bytes": data.size()}


func _print_events(sound) -> void:
	var ev: Array = sound.events
	var counts := {}
	for e in ev:
		var nm := str(e.get("name", ""))
		counts[nm] = int(counts.get(nm, 0)) + 1
	var keys: Array = counts.keys()
	keys.sort()
	var parts: Array = []
	for k in keys:
		parts.append("%s=%d" % [str(k), int(counts[k])])
	print("[OW_FEEL_PROOF] sound_event_summary total=%d %s" % [ev.size(), " ".join(PackedStringArray(parts))])
	var joints := 0
	for e in ev:
		var nm2 := str(e.get("name", ""))
		if nm2 == "rail_joint":
			joints += 1
			if joints <= 5:
				print("[OW_FEEL_PROOF] sound_event t=%.2f name=rail_joint s=%.1f kmh=%.1f joint=%d bogie=%d db=%.1f" % [float(e.get("t", 0.0)), float(e.get("s", 0.0)), float(e.get("kmh", 0.0)), int(e.get("joint", 0)), int(e.get("bogie", 0)), float(e.get("db", 0.0))])
			continue
		var line := "[OW_FEEL_PROOF] sound_event t=%.2f name=%s" % [float(e.get("t", 0.0)), nm2]
		for k in ["s", "kmh", "throttle", "brake", "gain", "rolling", "pitch", "db"]:
			if e.has(k):
				line += " %s=%.2f" % [str(k), float(e[k])]
		print(line)
	if joints > 5:
		print("[OW_FEEL_PROOF] sound_event rail_joint total=%d (first 5 printed)" % joints)


func run(host, out_dir: String) -> void:
	dir = out_dir
	DirAccess.make_dir_recursive_absolute(dir)
	host._ensure_env()
	host._open_menu()
	await host._frames(4)
	# Deterministic local clock and weather for the readout proof.
	var store = host.store
	if store != null:
		store.settings["ow_time_mode"] = "Fixed"
		store.settings["ow_fixed_hour"] = 14.0
		store.settings["time_of_day"] = 14.0
		store.settings["ow_weather_mode"] = "Preset"
		store.settings["ow_weather_preset"] = "clear"
		store.settings["weather"] = "Clear"
		store.settings["master_volume"] = 0.8
		store.save_settings()
	# Start the real way: the map's default route shortcut, then START DRIVING.
	var ms = host.map_screen
	if ms == null:
		_fail("no map screen")
		host.get_tree().quit(1)
		return
	await host._wait_map_idle(ms, 20.0)
	await host._click_at(host._map_btn_center(ms, "shortcut", 0))
	var pstate: String = await host._wait_map_preview(ms, 180000.0)
	await host._wait_map_idle(ms, 20.0)
	if pstate != "ready" or float(ms._plan.get("length_m", 0.0)) < 100.0:
		_fail("map route preview not ready (state=%s error='%s')" % [pstate, str(ms._preview_error)])
		host.get_tree().quit(1)
		return
	await host._click_at(host._map_btn_center(ms, "start_driving"))
	var ready: bool = await host._wait_drive_ready()
	if not ready or host.session == null or host.world == null or host.path == null:
		_fail("no driving session (note='%s')" % str(host._load_note))
		host.get_tree().quit(1)
		return
	host._freeze()
	var session = host.session
	var path = host.path
	var conditions = host.conditions
	session.input_enabled = false
	print("[OW_FEEL_PROOF] session train=%s path=%.0f m stations=%d signals=%d conditions=%s weather=%s" % [str(session.info.get("name", "")), path.length, session._stations_ahead.size(), session._signals_ahead.size(), str(conditions.time_label) if conditions != null else "none", str(conditions.weather_state.get("kind", "Clear")) if conditions != null else "Clear"])
	# --- HUD readouts over a short test drive --------------------------------
	session.set_camera_mode("chase")
	await host._frames(2)
	var s0: float = clampf(session.sim.consist_length() + 120.0, 250.0, maxf(250.0, path.length - 4200.0))
	session.sim.set_s_front(s0)
	session.sim.set_speed_mps(0.0)
	session.sim.set_throttle(0)
	session.sim.set_brake(0)
	session.sim.set_reverser(0)
	session.reset_look()
	session.sound.clear_events()
	session.refresh_view()
	await host._frames(2)
	_hud_line("start", host)
	var hud_ok: bool = _hud_ok(host)
	# Throttle 6: accelerate and log HUD values every 10 s for 60 s.
	session.sim.set_throttle(6)
	for step in range(120):
		_step(host, 0.5)
		if (step + 1) % 20 == 0:
			await host._frames(1)
			_hud_line("t=%ds" % int((step + 1) / 2), host)
			hud_ok = hud_ok and _hud_ok(host)
	# Horn and bell events during the drive.
	session.sound.play_horn()
	session.sound.set_bell(true)
	_step(host, 0.5)
	session.sound.set_bell(false)
	# Brake at low speed for the squeal event: slow to about 22 km/h first.
	session.sim.set_throttle(0)
	session.sim.set_brake(4)
	var guard := 0
	while session.sim.speed_kmh() > 22.0 and guard < 160:
		_step(host, 0.5)
		guard += 1
	await host._frames(1)
	_hud_line("braking", host)
	hud_ok = hud_ok and _hud_ok(host)
	session.sim.set_brake(0)
	session.sim.set_throttle(0)
	await host._frames(2)
	print("[OW_FEEL_PROOF] hud_check fields=%s -> %s" % [str(hud_ok), "PASS" if hud_ok else "FAIL"])
	if not hud_ok:
		failed = true
	# --- Minimap tracking over a few km ----------------------------------------
	session.sim.set_throttle(6)
	session.sim.set_brake(0)
	session.sim.set_speed_mps(25.0)
	var track_start: float = session.sim.get_s_front()
	var track_goal: float = minf(path.length - 450.0, track_start + 3200.0)
	var next_mark: float = track_start
	var samples := 0
	var max_pos_err := 0.0
	var max_px_err := 0.0
	var route_drawn_min := 999999
	var st_first := ""
	var st_last := ""
	var sg_first := ""
	var sg_last := ""
	var first_px := Vector2.ZERO
	var s_first := 0.0
	var loops := 0
	while session.sim.get_s_front() < track_goal and loops < 600:
		_step(host, 0.5)
		loops += 1
		if session.sim.get_s_front() >= next_mark:
			await host._frames(2)
			var mm = session.minimap
			var sf_m: float = session.sim.get_s_front()
			var smp_m: Dictionary = path.sample(sf_m)
			var wz: Vector2 = Vector2(float(smp_m["pos"].x), float(smp_m["pos"].z))
			var pos_err: float = mm.last_train.distance_to(wz)
			var half_m: float = float(mm._cfg["half_m"])
			var ahead_dir := Vector2(sin(float(smp_m["heading"])), cos(float(smp_m["heading"])))
			var center_exp: Vector2 = wz + ahead_dir * (half_m * mm.AHEAD_SHIFT)
			var scale_exp: float = minf(float(mm._cfg["map_w"]) / (2.0 * half_m), float(mm._cfg["map_h"]) / (2.0 * half_m))
			var px_exp: Vector2 = Vector2(float(mm._cfg["map_w"]) * 0.5, float(mm._cfg["map_h"]) * 0.5) + (wz - center_exp) * scale_exp
			var px_err: float = mm.last_train_px.distance_to(px_exp)
			max_pos_err = maxf(max_pos_err, pos_err)
			max_px_err = maxf(max_px_err, px_err)
			route_drawn_min = mini(route_drawn_min, mm.last_route_points)
			if samples == 0:
				first_px = mm.last_train_px
				s_first = sf_m
				st_first = mm.last_station_text
				sg_first = mm.last_signal_text
			st_last = mm.last_station_text
			sg_last = mm.last_signal_text
			print("[OW_FEEL_PROOF] minimap_track s=%.0f train=(%.1f,%.1f) marker_px=(%.1f,%.1f) pos_err=%.3f m px_err=%.3f route_points=%d station='%s' signal='%s'" % [sf_m, wz.x, wz.y, mm.last_train_px.x, mm.last_train_px.y, pos_err, px_err, mm.last_route_points, mm.last_station_text, mm.last_signal_text])
			samples += 1
			next_mark += 500.0
	var moved_m: float = session.sim.get_s_front() - s_first
	var track_ok: bool = samples >= 6 and moved_m >= 2500.0 and max_pos_err < 0.01 and max_px_err < 0.05 and route_drawn_min >= 20
	print("[OW_FEEL_PROOF] minimap_check samples=%d moved_m=%.0f max_pos_err_m=%.3f max_marker_px_err=%.3f route_points_min=%d marker_px_first=(%.1f,%.1f) station='%s' -> '%s' signal='%s' -> '%s' -> %s" % [samples, moved_m, max_pos_err, max_px_err, route_drawn_min, first_px.x, first_px.y, st_first, st_last, sg_first, sg_last, "PASS" if track_ok else "FAIL"])
	if not track_ok:
		failed = true
	# --- HUD and minimap frames, F11 and F12 ----------------------------------
	session.sim.set_throttle(3)
	session.sim.set_brake(0)
	session.sim.set_speed_mps(16.0)
	session.set_camera_mode("chase")
	session.minimap.set_mode(1)
	session.hud.visible = true
	session.minimap.set_hud_shown(true)
	session.refresh_view()
	await host._frames(6)
	await host._save(dir, "feel_hud_minimap_small.png")
	# F11: small -> large -> off -> small.
	var modes_seen: Array = []
	modes_seen.append(session.minimap.mode_name())
	session.input_enabled = true
	await host._press_key(KEY_F11)
	modes_seen.append(session.minimap.mode_name())
	await host._frames(4)
	await host._save(dir, "feel_minimap_large.png")
	await host._press_key(KEY_F11)
	modes_seen.append(session.minimap.mode_name())
	var off_hidden: bool = not session.minimap.visible
	await host._press_key(KEY_F11)
	modes_seen.append(session.minimap.mode_name())
	# F12: hide HUD and minimap, then show them again.
	await host._press_key(KEY_F12)
	var hidden_ok: bool = not session.hud.visible and not session.minimap.visible
	await host._frames(3)
	await host._save(dir, "feel_hud_hidden.png")
	await host._press_key(KEY_F12)
	var shown_ok: bool = session.hud.visible and session.minimap.visible
	session.input_enabled = false
	var keys_ok: bool = modes_seen == ["small", "large", "off", "small"] and off_hidden and hidden_ok and shown_ok
	print("[OW_FEEL_PROOF] minimap_keys modes=%s off_hidden=%s f12_hidden=%s f12_shown=%s -> %s" % [str(modes_seen), str(off_hidden), str(hidden_ok), str(shown_ok), "PASS" if keys_ok else "FAIL"])
	if not keys_ok:
		failed = true
	# --- Minimap frame cost: off / large / small over real frames ------------
	var cost := {}
	for mmode in [0, 2, 1]:
		session.minimap.set_mode(mmode)
		session.hud.visible = true
		session.minimap.set_hud_shown(true)
		await host._frames(3)
		var t_us := 0
		var draw_us := 0
		var nf := 6
		for i in range(nf):
			_step(host, 0.08)
			var t_a := Time.get_ticks_usec()
			await host.get_tree().process_frame
			await RenderingServer.frame_post_draw
			t_us += Time.get_ticks_usec() - t_a
			draw_us += int(session.minimap.last_draw_us)
		cost[mmode] = {"frame_ms": float(t_us) / float(nf) / 1000.0, "draw_ms": float(draw_us) / float(nf) / 1000.0}
	print("[OW_FEEL_PROOF] minimap_cost off_frame_ms=%.2f small_frame_ms=%.2f (draw=%.3f ms) large_frame_ms=%.2f (draw=%.3f ms)" % [float(cost[0]["frame_ms"]), float(cost[1]["frame_ms"]), float(cost[1]["draw_ms"]), float(cost[2]["frame_ms"]), float(cost[2]["draw_ms"])])
	session.minimap.set_mode(1)
	session.minimap.set_hud_shown(true)
	# --- Sound mix: real time capture from the Master bus ---------------------
	session.set_camera_mode("cab")
	var s_audio: float = clampf(session.sim.consist_length() + 150.0, 200.0, maxf(200.0, path.length - 1200.0))
	session.sim.set_s_front(s_audio)
	session.sim.set_speed_mps(0.0)
	session.sim.set_throttle(0)
	session.sim.set_brake(0)
	session.sim.set_reverser(0)
	session.clock_s = 14.0 * 3600.0
	session.refresh_view()
	var cap := AudioEffectCapture.new()
	cap.buffer_length = 14.0
	AudioServer.add_bus_effect(0, cap)
	await host.get_tree().process_frame
	cap.clear_buffer()
	var mix := PackedVector2Array()
	var rate: int = int(AudioServer.get_mix_rate())
	var segs := [
		{"name": "traction_running", "dur": 1.4, "throttle": 6, "brake": 0, "speed_mps": 8.0},
		{"name": "horn", "dur": 1.0, "throttle": 6, "brake": 0, "speed_mps": -1.0, "horn": true},
		{"name": "bell", "dur": 0.8, "throttle": 6, "brake": 0, "speed_mps": -1.0, "bell": true},
		{"name": "brake_squeal", "dur": 1.6, "throttle": 0, "brake": 4, "speed_mps": 5.2},
	]
	var seg_info: Array = []
	for seg in segs:
		session.sim.set_throttle(int(seg["throttle"]))
		session.sim.set_brake(int(seg["brake"]))
		if float(seg["speed_mps"]) >= 0.0:
			session.sim.set_speed_mps(float(seg["speed_mps"]))
		var seg_frames0: int = mix.size()
		var seg_t0 := Time.get_ticks_msec()
		var want_ms: int = int(float(seg["dur"]) * 1000.0)
		if bool(seg.get("horn", false)):
			session.sound.play_horn()
		if bool(seg.get("bell", false)):
			session.sound.set_bell(true)
		while Time.get_ticks_msec() - seg_t0 < want_ms:
			var t_a := Time.get_ticks_msec()
			await host.get_tree().create_timer(0.05).timeout
			# Advance the simulation by the real frame time (capped), so speed
			# and sound track the wall clock even on the slow software renderer.
			var rdt: float = clampf(float(Time.get_ticks_msec() - t_a) / 1000.0, 0.05, 0.5)
			_step(host, rdt)
			mix = _drain(cap, mix)
		if bool(seg.get("bell", false)):
			session.sound.set_bell(false)
		mix = _drain(cap, mix)
		seg_info.append("%s=%.2fs/%d frames" % [str(seg["name"]), float(Time.get_ticks_msec() - seg_t0) / 1000.0, mix.size() - seg_frames0])
	AudioServer.remove_bus_effect(0, AudioServer.get_bus_effect_count(0) - 1)
	var wav_path := dir.path_join("feel_sound_mix.wav")
	var wav_info: Dictionary = _write_wav(wav_path, mix, rate)
	var audio_ok: bool = bool(wav_info.get("ok", false)) and int(wav_info.get("frames", 0)) > rate and float(wav_info.get("rms", 0.0)) > 0.002
	print("[OW_FEEL_PROOF] sound_mix file=%s frames=%d rate=%d seconds=%.2f rms=%.4f peak=%.3f bytes=%d segments=[%s] -> %s" % [wav_path, int(wav_info.get("frames", 0)), rate, float(wav_info.get("seconds", 0.0)), float(wav_info.get("rms", 0.0)), float(wav_info.get("peak", 0.0)), int(wav_info.get("bytes", 0)), ", ".join(PackedStringArray(seg_info)), "PASS" if audio_ok else "FAIL"])
	if not audio_ok:
		failed = true
	# Sound event log for the drive and the capture.
	_print_events(session.sound)
	# --- Mute and volume keys -------------------------------------------------
	session.sim.set_throttle(4)
	session.sim.set_brake(0)
	session.sim.set_speed_mps(8.0)
	await host._frames(2)
	_step(host, 0.05)
	var db_on: Dictionary = session.sound.applied_db()
	session.input_enabled = true
	await host._press_key(KEY_O)
	session.input_enabled = true
	_step(host, 0.0)
	var db_muted: Dictionary = session.sound.applied_db()
	var horn_muted: bool = session.sound.play_horn()
	await host._press_key(KEY_O)
	session.input_enabled = true
	_step(host, 0.0)
	var db_unmuted: Dictionary = session.sound.applied_db()
	var vol_before: float = float(store.settings.get("master_volume", 0.8))
	await host._press_key(KEY_MINUS)
	session.input_enabled = true
	_step(host, 0.0)
	var db_quiet: Dictionary = session.sound.applied_db()
	var vol_after: float = float(store.settings.get("master_volume", 0.8))
	await host._press_key(KEY_EQUAL)
	session.input_enabled = true
	_step(host, 0.0)
	var db_restored: Dictionary = session.sound.applied_db()
	var vol_restored: float = float(store.settings.get("master_volume", 0.8))
	var mute_ok: bool = bool(session.sound.muted) == false and float(db_muted.get("idle", 0.0)) <= -79.0 and not horn_muted and float(db_unmuted.get("idle", 0.0)) > -30.0
	var vol_ok: bool = absf(vol_before - 0.8) < 0.011 and absf(vol_after - 0.7) < 0.011 and absf(vol_restored - 0.8) < 0.011 and float(db_quiet.get("idle", 0.0)) < float(db_on.get("idle", 0.0)) - 0.3 and absf(float(db_restored.get("idle", 0.0)) - float(db_on.get("idle", 0.0))) < 0.2
	print("[OW_FEEL_PROOF] mute_volume idle_db on=%.1f muted=%.1f unmuted=%.1f horn_muted=%s | volume %.1f -> %.1f -> %.1f idle_db quiet=%.1f restored=%.1f | mute_ok=%s volume_ok=%s -> %s" % [float(db_on.get("idle", 0.0)), float(db_muted.get("idle", 0.0)), float(db_unmuted.get("idle", 0.0)), str(horn_muted), vol_before, vol_after, vol_restored, float(db_quiet.get("idle", 0.0)), float(db_restored.get("idle", 0.0)), str(mute_ok), str(vol_ok), "PASS" if (mute_ok and vol_ok) else "FAIL"])
	if not (mute_ok and vol_ok):
		failed = true
	session.input_enabled = false
	# --- Per train class traction profiles ------------------------------------
	var CabSound = load("res://trains/scripts/cab_sound.gd")
	var classes_seen: Array = []
	var class_ok := true
	for ti in range(host.core.train_count()):
		var cs = CabSound.new()
		cs.class_kind = clampi(int(host.core.train_info(ti).get("kind", 0)), 0, 4)
		cs.profile = cs.profile_for_kind(cs.class_kind)
		cs.electric = str(cs.profile["traction"]) == "electric"
		var lv0: Dictionary = cs.levels_for(0.0, 0, 0)
		var lv1: Dictionary = cs.levels_for(80.0, 6, 0)
		var lv2: Dictionary = cs.levels_for(80.0, 0, 4)
		var traction_ok: bool = (float(lv1.get("hum", 0.0)) > 0.05 and float(lv1.get("load", 0.0)) < 0.001) if cs.electric else (float(lv1.get("load", 0.0)) > 0.05 and float(lv1.get("hum", 0.0)) < 0.001)
		class_ok = class_ok and traction_ok and float(lv1.get("rolling", 0.0)) > 0.02 and str(cs.profile["id"]) != ""
		classes_seen.append(str(cs.profile["id"]))
		print("[OW_FEEL_PROOF] sound_class train=%d kind=%d id=%s label='%s' traction=%s top=%.0f pitch_idle=%.2f pitch_load=%.2f idle=%.3f load=%.3f hum=%.3f rolling80=%.3f wind80=%.3f squeal=%.3f -> %s" % [ti, cs.class_kind, str(cs.profile["id"]), str(cs.profile["label"]), str(cs.profile["traction"]), float(cs.profile["top_kmh"]), float(lv0.get("engine_speed", 0.0)), float(lv1.get("engine_speed", 0.0)), float(lv0.get("idle", 0.0)), float(lv1.get("load", 0.0)), float(lv1.get("hum", 0.0)), float(lv1.get("rolling", 0.0)), float(lv1.get("wind", 0.0)), float(lv2.get("squeal", 0.0)), "PASS" if traction_ok else "FAIL"])
		cs.free()
	var uniq := {}
	for cid in classes_seen:
		uniq[cid] = true
	var classes_ok: bool = class_ok and uniq.size() == host.core.train_count()
	print("[OW_FEEL_PROOF] sound_classes count=%d unique=%d -> %s" % [host.core.train_count(), uniq.size(), "PASS" if classes_ok else "FAIL"])
	if not classes_ok:
		failed = true
	print("[OW_FEEL_PROOF] RESULT %s" % ("FAIL" if failed else "PASS"))
	host.get_tree().quit(1 if failed else 0)
