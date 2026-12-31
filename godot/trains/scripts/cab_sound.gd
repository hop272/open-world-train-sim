extends Node3D
# 3D cab sound for one driving session, ported from the Rust Open World mode's
# src/audio.rs (levels, main-rc 110c67de) and src/sound_engine.rs (vehicle
# placement and OpenRails inverse-distance gain).
#
# Every layer is an AudioStreamPlayer3D on the train, so the sound is panned
# and mixed by its distance to the listener camera (the cab eye in cab view):
#   engine   idle + load (diesel) or hum (electric) + wind at the locomotive
#            centre, track + 1.5 m (the Rust loco_pos);
#   wheels   rolling rumble at every bogie, rail-joint clacks at the leading
#            bogie of every vehicle, brake squeal at the leading bogie of the
#            locomotive, at wheel level;
#   horn     five-chime recording at the locomotive, track + 3.7 m (Rust:
#            loco_pos + 2.2 m, played once on Space).
#
# Levels follow the Rust audio.rs formulas (levels_for, unchanged); the
# distance gain follows the Rust sound_engine.rs OpenRails formula:
# 1.0 within 8 m, 8 / (8 + rolloff * (d - 8)) beyond, floor 0.025 at 2000 m.
# The players use ATTENUATION_DISABLED so Godot applies no second distance
# curve; they still pan the sound from their 3D position relative to the
# listener camera.
#
# Per train class traction: the same Rust WAV layers are shaped by a class
# profile (diesel locomotive, HST power car, DMU, electric, shunter) with its
# own engine pitch, idle / load / hum balance, top-speed reference and rolling
# trim. Electric sets use the hum layer only; diesel sets use idle + load.
# Every sound event (traction state, rolling on / off, rail joint, brake squeal
# on / off, horn, bell) is logged with a time stamp and track position so the
# wiring can be checked without a sound card.
#
# Rolling rumble is not one of the eight Rust WAV files (Rust's built-in
# trains have no rolling loop and Rust's OpenRails SMS rolling streams need
# SMS files the built-in trains do not have). It is generated here as a
# seamless 1.8 s loop and follows a speed curve of the same shape as the Rust
# wind curve: 0.36 * speed01^1.15, pitch 0.70 + 0.55 * speed01.

const SOUND_DIR := "res://trains/assets/sounds/"
const LOOP_NAMES := ["idle", "load", "wind", "squeal", "hum"]
const CLACK_SPACING_M := 18.0
const REF_DISTANCE_M := 8.0
const MAX_DISTANCE_M := 2000.0
const GAIN_AT_MAX_DISTANCE := 0.025
const SILENCE_DB := -80.0
const ENGINE_HEIGHT_M := 1.5   # Rust loco_pos = track sample + 1.5 m
const WHEEL_HEIGHT_M := 0.6    # Rust clack = loco_pos - 0.9 m = track + 0.6 m
const HORN_HEIGHT_M := 3.7     # Rust horn = loco_pos + 2.2 m
const ROLL_LEVEL := 0.36
const ROLL_POWER := 1.15
const BELL_HEIGHT_M := 3.0

# Train kind ids from TrainCore.train_info(): 0 diesel loco, 1 HST, 2 DMU,
# 3 electric, 4 shunter. Each class has its own traction sound shape.
const CLASS_PROFILES := {
	0: {"id": "diesel_loco", "label": "Class 66 diesel locomotive", "traction": "diesel", "top_kmh": 120.0, "engine_pitch": 0.80, "pitch_range": 0.26, "idle_gain": 1.00, "load_gain": 1.00, "wind_gain": 0.90, "roll_gain": 1.00, "hum_gain": 0.0, "squeal_gain": 1.00},
	1: {"id": "diesel_hst", "label": "HST diesel power car", "traction": "diesel", "top_kmh": 145.0, "engine_pitch": 0.95, "pitch_range": 0.28, "idle_gain": 0.82, "load_gain": 1.08, "wind_gain": 1.05, "roll_gain": 1.05, "hum_gain": 0.0, "squeal_gain": 1.00},
	2: {"id": "diesel_dmu", "label": "Class 158 diesel multiple unit", "traction": "diesel", "top_kmh": 145.0, "engine_pitch": 1.12, "pitch_range": 0.24, "idle_gain": 0.74, "load_gain": 0.88, "wind_gain": 0.95, "roll_gain": 0.95, "hum_gain": 0.0, "squeal_gain": 1.00},
	3: {"id": "electric", "label": "Class 390 electric traction", "traction": "electric", "top_kmh": 200.0, "engine_pitch": 1.00, "pitch_range": 0.20, "idle_gain": 0.0, "load_gain": 0.0, "wind_gain": 0.85, "roll_gain": 0.85, "hum_gain": 1.0, "squeal_gain": 1.00},
	4: {"id": "diesel_shunter", "label": "Class 08 diesel shunter", "traction": "diesel", "top_kmh": 32.0, "engine_pitch": 0.68, "pitch_range": 0.22, "idle_gain": 1.15, "load_gain": 0.80, "wind_gain": 0.55, "roll_gain": 1.20, "hum_gain": 0.0, "squeal_gain": 1.10},
}

var store
var electric := false
var muted := false
var loco_offset := 0.0
var _loops := {}                            # snd -> AudioStreamPlayer3D (idle load wind squeal hum)
var _rolling: Array[AudioStreamPlayer3D] = []
var _rolling_stream: AudioStreamWAV
var _clacks: Array[AudioStreamPlayer3D] = []
var _clack_joint: Array[int] = []
var _clack_ready := false
var _clack_last_s := 0.0
var _last_clack_db := SILENCE_DB
var _horn: AudioStreamPlayer3D
var _bell: AudioStreamPlayer3D
var _bell_gain := 0.0
var bell_count := 0
var _horn_gain := 1.0
var _roll_rng := RandomNumberGenerator.new()
var last_levels := {}
var horn_count := 0
var clack_count := 0
var class_kind := 0
var class_id := "diesel_loco"
var class_label := "Class 66 diesel locomotive"
var profile: Dictionary = CLASS_PROFILES[0]
var events: Array = []            # sound events fired, oldest first
var event_limit := 4000
var _event_time := 0.0
var _prev_traction := ""
var _prev_squeal := false
var _prev_rolling := false
var _prev_kmh_band := -1


static func profile_for_kind(kind: int) -> Dictionary:
	return CLASS_PROFILES.get(clampi(kind, 0, 4), CLASS_PROFILES[0]).duplicate()


func setup(store_obj, info: Dictionary, loco_center_offset: float) -> void:
	store = store_obj
	# Train kind ids: 0 diesel loco, 1 HST, 2 DMU, 3 electric, 4 shunter.
	class_kind = clampi(int(info.get("kind", 0)), 0, 4)
	profile = CLASS_PROFILES[class_kind]
	class_id = str(profile["id"])
	class_label = str(profile["label"])
	electric = str(profile["traction"]) == "electric"
	loco_offset = loco_center_offset
	_roll_rng.seed = 0xC1AC
	for snd in LOOP_NAMES:
		var st := _stream(snd, true)
		if st == null:
			continue
		var p := _make_3d("Sound_" + snd, st)
		p.play()
		_loops[snd] = p
	_rolling_stream = _make_rolling_stream()
	_horn = _make_3d("Sound_horn", _stream("horn", false))
	_bell = _make_3d("Sound_bell", _make_bell_stream())


func _stream(snd: String, looped: bool) -> AudioStream:
	var path: String = SOUND_DIR + snd + ".wav"
	var base: AudioStream = null
	if ResourceLoader.exists(path):
		base = load(path)
	if base == null and FileAccess.file_exists(path):
		base = AudioStreamWAV.load_from_file(path)
	if base == null:
		push_warning("Cab sound file missing: %s" % path)
		return null
	if looped and base is AudioStreamWAV:
		var w: AudioStreamWAV = base.duplicate()
		w.loop_mode = AudioStreamWAV.LOOP_FORWARD
		w.loop_begin = 0
		w.loop_end = maxi(1, int(round(w.get_length() * float(w.mix_rate))))
		return w
	return base


func _make_3d(node_name: String, st: AudioStream) -> AudioStreamPlayer3D:
	var p := AudioStreamPlayer3D.new()
	p.name = node_name
	p.stream = st
	# No Godot distance curve: the OpenRails gain is applied in volume_db.
	# The 3D player still pans from its position relative to the listener.
	p.attenuation_model = AudioStreamPlayer3D.ATTENUATION_DISABLED
	p.attenuation_filter_db = 0.0
	p.unit_size = REF_DISTANCE_M
	p.max_distance = 0.0
	p.max_db = 6.0
	p.doppler_tracking = AudioStreamPlayer3D.DOPPLER_TRACKING_DISABLED
	p.volume_db = SILENCE_DB
	add_child(p)
	return p


# Rolling rumble: brown noise plus two filtered noise bands with a slow wheel
# beat, crossfaded at the seam so the loop is seamless. 16-bit mono, 22050 Hz.
func _make_rolling_stream() -> AudioStreamWAV:
	const RATE := 22050
	const FRAMES := 39690   # 1.8 s
	const FADE := 4410      # 0.2 s
	var rng := RandomNumberGenerator.new()
	rng.seed = 0x52A11
	var buf := PackedFloat32Array()
	buf.resize(FRAMES)
	var rumble := 0.0
	var mid := 0.0
	var hiss := 0.0
	var peak := 0.0001
	for i in range(FRAMES):
		var w: float = rng.randf() * 2.0 - 1.0
		rumble = rumble * 0.992 + w * 0.08
		mid = mid * 0.88 + w * 0.12
		hiss += (w - hiss) * 0.22
		var t: float = float(i) / float(RATE)
		# Integer cycles per loop keep the beat in step across the seam.
		var beat: float = 0.72 + 0.16 * sin(TAU * 4.0 * t) + 0.09 * sin(TAU * 11.0 * t + 0.7)
		var s: float = (rumble * 0.45 + mid * 0.42 + hiss * 0.10) * beat
		buf[i] = s
		peak = maxf(peak, absf(s))
	for i in range(FADE):
		var k: float = float(i) / float(FADE)
		buf[i] = buf[i] * k + buf[FRAMES - FADE + i] * (1.0 - k)
	var frames: int = FRAMES - FADE
	var data := PackedByteArray()
	data.resize(frames * 2)
	var gain: float = 0.5 / peak
	for i in range(frames):
		data.encode_s16(i * 2, int(clampf(buf[i] * gain, -1.0, 1.0) * 32000.0))
	var st := AudioStreamWAV.new()
	st.format = AudioStreamWAV.FORMAT_16_BITS
	st.mix_rate = RATE
	st.stereo = false
	st.data = data
	st.loop_mode = AudioStreamWAV.LOOP_FORWARD
	st.loop_begin = 0
	st.loop_end = frames
	return st


func master() -> float:
	if muted:
		return 0.0
	if store == null:
		return 0.8
	return clampf(float(store.settings.get("master_volume", 0.8)), 0.0, 1.0)


# O: mute / unmute all cab sound (runtime only, not saved in settings.ron).
func toggle_mute() -> bool:
	muted = not muted
	if muted:
		if _bell != null and _bell.playing:
			_bell.stop()
	return muted


func event_note(name: String, extra: Dictionary = {}) -> void:
	var e := {"t": snappedf(_event_time, 0.01), "name": name}
	for k in extra.keys():
		e[k] = extra[k]
	events.append(e)
	while events.size() > event_limit:
		events.pop_front()


func clear_events() -> void:
	events.clear()


func events_text(max_lines: int = 120) -> String:
	var lines: Array = []
	var start: int = maxi(0, events.size() - max_lines)
	for i in range(start, events.size()):
		var e: Dictionary = events[i]
		var parts: Array = ["[OW_FEEL_PROOF] sound_event t=%.2f %s" % [float(e.get("t", 0.0)), str(e.get("name", ""))]]
		for k in e.keys():
			if k == "t" or k == "name":
				continue
			var v = e[k]
			if v is float:
				parts.append("%s=%.2f" % [str(k), float(v)])
			else:
				parts.append("%s=%s" % [str(k), str(v)])
		lines.append(" ".join(PackedStringArray(parts)))
	return "\n".join(PackedStringArray(lines))


# H (hold): bell rings while the key is held. It plays on the bell layer at
# the locomotive and stops when the key is released.
func set_bell(on: bool) -> bool:
	if _bell == null or _bell.stream == null:
		return false
	if on:
		if not _bell.playing:
			_bell.play()
			bell_count += 1
			event_note("bell_on", {"kmh": float(last_levels.get("speed_kmh", 0.0))})
	else:
		if _bell.playing:
			event_note("bell_off", {"kmh": float(last_levels.get("speed_kmh", 0.0))})
		_bell.stop()
	return _bell.playing


func bell_playing() -> bool:
	return _bell != null and _bell.playing


func sound_list_text() -> String:
	var lines: Array = []
	lines.append("SOUND FILES  (F4 to close)")
	lines.append("Master: %s, %.0f%%   |   Sources: %d   |   O mute, - / = volume" % ["MUTED" if muted else "on", master() * 100.0, _loops.size() + _rolling.size() + _clacks.size() + 2 + 1])
	lines.append("")
	lines.append("Loaded WAV files (res://trains/assets/sounds):")
	for snd in ["idle", "load", "wind", "squeal", "hum", "horn", "clack", "aws"]:
		var ok: bool = ResourceLoader.exists(SOUND_DIR + snd + ".wav") or FileAccess.file_exists(SOUND_DIR + snd + ".wav")
		lines.append("  %-8s %s" % [snd, "loaded" if ok else "missing"])
	lines.append("")
	lines.append("Generated loops (no WAV file):")
	lines.append("  rolling  %d bogie players at wheel level" % _rolling.size())
	lines.append("  bell     %s (H hold, %d rings)" % ["ringing" if bell_playing() else "idle", bell_count])
	lines.append("")
	lines.append("Engine: %s (%s, top %.0f km/h)" % [class_label, str(profile.get("traction", "diesel")), float(profile.get("top_kmh", 145.0))])
	lines.append("  idle %.2f  load %.2f  hum %.2f  rolling %.2f  wind %.2f" % [float(last_levels.get("idle", 0.0)), float(last_levels.get("load", 0.0)), float(last_levels.get("hum", 0.0)), float(last_levels.get("rolling", 0.0)), float(last_levels.get("wind", 0.0))])
	lines.append("Sound events logged: %d (last: %s)" % [events.size(), str(events[events.size() - 1].get("name", "-")) if events.size() > 0 else "-"])
	lines.append("Master mute: %s   Master volume: %.0f%%" % ["on" if muted else "off", master() * 100.0])
	return "\n".join(PackedStringArray(lines))


# Bell: two inharmonic strike tones, 0.5 s apart, 1.6 s seamless loop.
# 16-bit mono, 22050 Hz. Called on H press (hold) and stopped on release.
func _make_bell_stream() -> AudioStreamWAV:
	const RATE := 22050
	const FRAMES := 35280   # 1.6 s
	var buf := PackedFloat32Array()
	buf.resize(FRAMES)
	var peak := 0.0001
	for i in range(FRAMES):
		var t: float = float(i) / float(RATE)
		var s := 0.0
		for strike in range(2):
			var dt: float = t - float(strike) * 0.8
			if dt < 0.0:
				dt += 1.6
			if dt < 1.2:
				var env: float = exp(-4.8 * dt)
				s += (0.62 * sin(TAU * 880.0 * dt) + 0.24 * sin(TAU * 1777.0 * dt) + 0.10 * sin(TAU * 2637.0 * dt) + 0.04 * sin(TAU * 3560.0 * dt)) * env
		buf[i] = s
		peak = maxf(peak, absf(s))
	var data := PackedByteArray()
	data.resize(FRAMES * 2)
	var gain: float = 0.55 / peak
	for i in range(FRAMES):
		data.encode_s16(i * 2, int(clampf(buf[i] * gain, -1.0, 1.0) * 32000.0))
	var st := AudioStreamWAV.new()
	st.format = AudioStreamWAV.FORMAT_16_BITS
	st.mix_rate = RATE
	st.stereo = false
	st.data = data
	st.loop_mode = AudioStreamWAV.LOOP_FORWARD
	st.loop_begin = 0
	st.loop_end = FRAMES
	return st


# OpenRails inverse-distance gain, the Rust sound_engine.rs formula.
func inverse_distance_gain(distance: float) -> float:
	if distance <= REF_DISTANCE_M:
		return 1.0
	var rolloff: float = REF_DISTANCE_M * (1.0 / GAIN_AT_MAX_DISTANCE - 1.0) / (MAX_DISTANCE_M - REF_DISTANCE_M)
	var g: float = REF_DISTANCE_M / (REF_DISTANCE_M + rolloff * (distance - REF_DISTANCE_M))
	return maxf(g, GAIN_AT_MAX_DISTANCE)


# Loop and effect levels for the current driving state, the same formulas as
# the Rust mode's audio.rs update. Values are before the sound volume.
func levels_for(kmh: float, throttle_n: int, brake_n: int) -> Dictionary:
	var top_kmh: float = maxf(1.0, float(profile.get("top_kmh", 145.0)))
	var speed: float = clampf(kmh / top_kmh, 0.0, 1.0)
	var throttle: float = clampf(float(throttle_n) / 8.0, 0.0, 1.0)
	var brake: float = clampf(float(brake_n) / 5.0, 0.0, 1.0)
	var engine_speed: float = clampf(float(profile.get("engine_pitch", 0.84)) + float(profile.get("pitch_range", 0.24)) * throttle + 0.20 * speed, 0.58, 1.60)
	var diesel: float = 0.0 if electric else 1.0
	var idle_base: float = (0.46 * (1.0 - 0.72 * throttle) + 0.10 * (1.0 - speed)) * (1.0 - 0.25 * throttle)
	var idle_volume: float = idle_base * diesel * float(profile.get("idle_gain", 1.0))
	var load_volume: float = minf(0.10 + 0.62 * throttle + 0.20 * speed, 0.88) * diesel * float(profile.get("load_gain", 1.0))
	var hum_volume: float = (minf(0.12 + 0.34 * throttle + 0.22 * speed, 0.72)) * float(profile.get("hum_gain", 0.0)) if electric else 0.0
	var hum_speed: float = clampf(0.78 + 0.55 * throttle + 0.38 * speed, 0.7, 1.7)
	var wind_volume: float = (0.035 + 0.28 * pow(speed, 1.35)) * float(profile.get("wind_gain", 1.0))
	var wind_speed: float = 0.82 + 0.42 * speed
	var squeal_gate: float = clampf((brake - 0.25) / 0.75, 0.0, 1.0) * clampf(kmh / 6.0, 0.0, 1.0) * pow(1.0 - clampf(kmh / 38.0, 0.0, 1.0), 0.7)
	var squeal_volume: float = 0.52 * squeal_gate * float(profile.get("squeal_gain", 1.0))
	var squeal_speed: float = 0.88 + 0.28 * brake + 0.10 * (1.0 - clampf(kmh / 38.0, 0.0, 1.0))
	var rolling_volume: float = ROLL_LEVEL * pow(speed, ROLL_POWER) * float(profile.get("roll_gain", 1.0))
	var rolling_speed: float = 0.70 + 0.55 * speed
	return {
		"speed01": speed,
		"throttle01": throttle,
		"brake01": brake,
		"speed_kmh": kmh,
		"engine_speed": engine_speed,
		"idle": idle_volume,
		"load": load_volume * (0.70 + 0.30 * engine_speed),
		"hum": hum_volume,
		"hum_speed": hum_speed,
		"wind": wind_volume,
		"wind_speed": wind_speed,
		"squeal": squeal_volume,
		"squeal_speed": squeal_speed,
		"rolling": rolling_volume,
		"rolling_speed": rolling_speed,
		"master": master(),
	}

func _ear() -> Vector3:
	if is_inside_tree():
		var vp := get_viewport()
		if vp != null:
			var cam := vp.get_camera_3d()
			if cam != null:
				return cam.global_position
	return global_position


func _set_player(p: AudioStreamPlayer3D, gain: float, pitch: float) -> void:
	var v: float = clampf(gain, 0.0, 1.0)
	p.volume_db = linear_to_db(v) if v > 0.0001 else SILENCE_DB
	p.pitch_scale = clampf(pitch, 0.5, 2.2)


static func _frac(v: float) -> float:
	return v - floorf(v)


func _ensure_wheel_players(n: int) -> void:
	while _rolling.size() < n:
		var p := _make_3d("Sound_rolling_%d" % _rolling.size(), _rolling_stream)
		_rolling.append(p)
		# A different start offset per bogie so the loops do not line up.
		p.play(_roll_rng.randf() * 1.6)
	while _rolling.size() > n:
		var p: AudioStreamPlayer3D = _rolling.pop_back()
		p.queue_free()


func _ensure_clack_players(n: int) -> void:
	while _clacks.size() < n:
		var p := _make_3d("Sound_clack_%d" % _clacks.size(), _stream("clack", false))
		_clacks.append(p)
		_clack_joint.append(-2147483648)
	while _clacks.size() > n:
		var p: AudioStreamPlayer3D = _clacks.pop_back()
		_clack_joint.pop_back()
		p.queue_free()


# wheels: one Dictionary per bogie from the session, in vehicle order, front
# bogie first: {"s": track s of the bogie, "pos": world position at wheel
# height, "car": vehicle index, "front": true for the leading bogie}.
# loco_pos: world position of the locomotive at rail level (track sample of
# s_front - loco centre offset).
func update_sound(_dt: float, s_front: float, kmh: float, throttle_n: int, brake_n: int, loco_pos: Vector3, wheels: Array = []) -> void:
	if _dt > 0.0:
		_event_time += _dt
	var lv: Dictionary = levels_for(kmh, throttle_n, brake_n)
	# Event log: traction state, rolling on / off, brake squeal on / off and
	# speed bands for the rolling layer. Rail joints, horn and bell log below.
	var traction := "electric_hum" if electric else ("diesel_load" if throttle_n > 0 else "diesel_idle")
	if traction != _prev_traction:
		event_note("traction_" + traction, {"s": s_front, "kmh": kmh, "throttle": throttle_n, "gain": float(lv["hum"] if electric else (lv["load"] if throttle_n > 0 else lv["idle"]))})
		_prev_traction = traction
	var rolling_on: bool = kmh > 1.0 and float(lv["rolling"]) > 0.0005
	if rolling_on != _prev_rolling:
		event_note("rolling_on" if rolling_on else "rolling_off", {"s": s_front, "kmh": kmh, "gain": float(lv["rolling"])})
		_prev_rolling = rolling_on
	var band: int = int(floor(kmh / 20.0)) if kmh > 1.0 else -1
	if band >= 0 and band != _prev_kmh_band:
		event_note("rolling_speed_%d" % (band * 20), {"s": s_front, "kmh": kmh, "rolling": float(lv["rolling"]), "pitch": float(lv["rolling_speed"])})
		_prev_kmh_band = band
	var squeal_on: bool = float(lv["squeal"]) > 0.01 and kmh > 0.5
	if squeal_on != _prev_squeal:
		event_note("brake_squeal_on" if squeal_on else "brake_squeal_off", {"s": s_front, "kmh": kmh, "brake": brake_n, "gain": float(lv["squeal"])})
		_prev_squeal = squeal_on
	var m: float = float(lv["master"])
	var ear: Vector3 = _ear()
	var engine_pos: Vector3 = loco_pos + Vector3(0.0, ENGINE_HEIGHT_M, 0.0)
	var engine_dist: float = ear.distance_to(engine_pos)
	var engine_gain: float = inverse_distance_gain(engine_dist)
	# --- locomotive: idle, load, hum, wind at the loco centre -----------------
	for snd in ["idle", "load", "hum", "wind"]:
		var p: AudioStreamPlayer3D = _loops.get(snd, null)
		if p == null:
			continue
		p.global_position = engine_pos
		var pitch: float = float(lv["engine_speed"])
		if snd == "hum":
			pitch = float(lv["hum_speed"])
		elif snd == "wind":
			pitch = float(lv["wind_speed"])
		_set_player(p, float(lv[snd]) * m * engine_gain, pitch)
	# --- wheels: front bogie of the locomotive for squeal ---------------------
	var front_bogie: Vector3 = loco_pos + Vector3(0.0, WHEEL_HEIGHT_M, 0.0)
	if wheels.size() > 0:
		front_bogie = wheels[0]["pos"]
	var wheel_dist: float = ear.distance_to(front_bogie)
	var wheel_gain: float = inverse_distance_gain(wheel_dist)
	var ps: AudioStreamPlayer3D = _loops.get("squeal", null)
	if ps != null:
		ps.global_position = front_bogie
		_set_player(ps, float(lv["squeal"]) * m * wheel_gain, float(lv["squeal_speed"]))
	# --- rolling rumble on every bogie, energy split over the bogies ----------
	_ensure_wheel_players(wheels.size())
	var roll_energy := 0.0
	var roll_pitch: float = float(lv["rolling_speed"])
	for i in range(wheels.size()):
		var p: AudioStreamPlayer3D = _rolling[i]
		var bp: Vector3 = wheels[i]["pos"]
		p.global_position = bp
		var g: float = inverse_distance_gain(ear.distance_to(bp))
		var trim: float = 0.92 + 0.16 * _frac(float(i) * 0.7548777)
		_set_player(p, float(lv["rolling"]) * m * g / sqrt(float(wheels.size())) * trim, roll_pitch * (0.95 + 0.10 * _frac(float(i) * 0.6180339)))
		roll_energy += g * g
	# --- horn: position and gain at the listener -------------------------------
	if _horn != null:
		_horn.global_position = loco_pos + Vector3(0.0, HORN_HEIGHT_M, 0.0)
		_horn_gain = inverse_distance_gain(ear.distance_to(_horn.global_position))
	# --- bell: position and gain while held ------------------------------------
	if _bell != null:
		_bell.global_position = loco_pos + Vector3(0.0, BELL_HEIGHT_M, 0.0)
		_bell_gain = inverse_distance_gain(ear.distance_to(_bell.global_position))
		_bell.volume_db = linear_to_db(clampf(0.62 * m * _bell_gain, 0.0, 1.0)) if m > 0.001 else SILENCE_DB
	# --- rail joints: each vehicle's leading bogie fires when it crosses -------
	_update_clacks(s_front, kmh, m, ear, wheels, loco_pos)
	last_levels = lv
	last_levels["s_front"] = s_front
	last_levels["engine_distance_m"] = engine_dist
	last_levels["engine_gain"] = engine_gain
	last_levels["wheel_distance_m"] = wheel_dist
	last_levels["wheel_gain"] = wheel_gain
	last_levels["rolling_gain"] = sqrt(roll_energy) / sqrt(float(maxi(1, wheels.size())))


func _update_clacks(s_front: float, kmh: float, m: float, ear: Vector3, wheels: Array, loco_pos: Vector3) -> void:
	var fronts: Array = []
	for w in wheels:
		if bool(w.get("front", false)):
			fronts.append(w)
	if fronts.is_empty():
		fronts.append({"s": 0.0, "pos": loco_pos + Vector3(0.0, WHEEL_HEIGHT_M, 0.0)})
	_ensure_clack_players(fronts.size())
	# Rust clack level and pitch; split over the vehicles so the whole train
	# stays at the single-clack Rust level.
	var level: float = (0.26 + 0.64 * minf(kmh / 105.0, 1.0)) * m
	var pitch: float = clampf(0.86 + 0.30 * minf(kmh / 140.0, 1.0), 0.7, 1.3)
	var n: int = fronts.size()
	var scale: float = 1.0 / sqrt(float(n))
	var jump: bool = (not _clack_ready) or absf(s_front - _clack_last_s) > 40.0
	for i in range(n):
		var f: Dictionary = fronts[i]
		var bs: float = float(f["s"])
		var j: int = int(floor(bs / CLACK_SPACING_M))
		var p: AudioStreamPlayer3D = _clacks[i]
		p.global_position = f["pos"]
		var prev: int = _clack_joint[i]
		_clack_joint[i] = j
		if jump or prev == -2147483648 or j == prev:
			continue
		var g: float = inverse_distance_gain(ear.distance_to(f["pos"]))
		var gain: float = level * scale * g
		if level > 0.02 and kmh > 1.5 and p.stream != null and gain > 0.004:
			p.volume_db = linear_to_db(clampf(gain, 0.0, 1.0))
			p.pitch_scale = clampf(pitch * (0.97 + 0.06 * _frac(float(i) * 0.6180339)), 0.65, 1.35)
			p.play()
			_last_clack_db = p.volume_db
			clack_count += 1
			event_note("rail_joint", {"s": bs, "kmh": kmh, "joint": j, "bogie": i, "db": p.volume_db})
	_clack_ready = true
	_clack_last_s = s_front


# Space: the five-chime horn recording, played once (1.8 s), spatial at the loco.
func play_horn() -> bool:
	var m: float = master()
	if m <= 0.01 or _horn == null or _horn.stream == null:
		return false
	if _horn_gain <= 0.0:
		_horn_gain = inverse_distance_gain(_ear().distance_to(_horn.global_position))
	_horn.volume_db = linear_to_db(clampf(0.95 * m * _horn_gain, 0.0, 1.0))
	_horn.play()
	horn_count += 1
	event_note("horn", {"s": float(last_levels.get("s_front", 0.0)), "kmh": float(last_levels.get("speed_kmh", 0.0)), "db": _horn.volume_db})
	return true


# Levels as actually set on the players (master volume and distance gain
# included), for the proof log. rolling is the incoherent sum of the bogie
# players, in dB.
func applied_db() -> Dictionary:
	var out := {}
	for snd in _loops.keys():
		out[snd] = (_loops[snd] as AudioStreamPlayer3D).volume_db
	var e := 0.0
	for p in _rolling:
		if p.volume_db > SILENCE_DB + 1.0:
			var g: float = db_to_linear(p.volume_db)
			e += g * g
	out["rolling"] = linear_to_db(sqrt(e)) if e > 0.0 else SILENCE_DB
	out["clack"] = _last_clack_db
	return out


# Positions and distance gains at the listener, for the proof log.
func spatial_report() -> Dictionary:
	return {
		"listener": _ear(),
		"engine_dist": float(last_levels.get("engine_distance_m", 0.0)),
		"engine_gain": float(last_levels.get("engine_gain", 1.0)),
		"wheel_dist": float(last_levels.get("wheel_distance_m", 0.0)),
		"wheel_gain": float(last_levels.get("wheel_gain", 1.0)),
		"horn_dist": (_ear().distance_to(_horn.global_position) if _horn != null else 0.0),
		"horn_gain": _horn_gain,
		"bell_playing": bell_playing(),
		"bell_count": bell_count,
		"muted": muted,
		"bogies": _rolling.size(),
		"clack_players": _clacks.size(),
		"rolling_level": float(last_levels.get("rolling", 0.0)),
	}
