extends Node
# Cab sound for one driving session, ported from the Rust Open World mode's
# src/audio.rs (main-rc 110c67de).
#
# The Rust mode plays eight ready-made WAV files (trains/assets/sounds):
#   loops, non-spatial, volume follows throttle, brake and speed:
#     idle    diesel idle bed        (diesel trains only)
#     load    diesel engine under load (diesel trains only)
#     hum     electric traction hum  (electric trains only)
#     wind    wind bed that grows with speed
#     squeal  brake squeal when the brakes are well applied and wheels turn
#   one-shots, spatial at the locomotive (so the cab camera hears them
#   louder than the outside views):
#     horn    five-chime horn, 1.8 s, played once on Space
#     clack   rail joint double hit, every 18 m, pitch and level follow speed
#
# Every level is multiplied by the settings sound volume (master_volume).

const SOUND_DIR := "res://trains/assets/sounds/"
const LOOP_NAMES := ["idle", "load", "wind", "squeal", "hum"]
const CLACK_SPACING_M := 18.0
const REF_DISTANCE_M := 8.0
const MAX_DISTANCE_M := 2000.0
const SILENCE_DB := -80.0

var store
var electric := false
var loco_offset := 0.0
var _loops := {}
var _horn: AudioStreamPlayer3D
var _clack: AudioStreamPlayer3D
var _clack_last_s := 0.0
var _clack_ready := false
var last_levels := {}
var horn_count := 0
var clack_count := 0


func setup(store_obj, info: Dictionary, loco_center_offset: float) -> void:
	store = store_obj
	# Train kind ids: 0 diesel loco, 1 HST, 2 DMU, 3 electric, 4 shunter.
	electric = int(info.get("kind", 0)) == 3
	loco_offset = loco_center_offset
	for snd in LOOP_NAMES:
		var st := _stream(snd, true)
		if st == null:
			continue
		var p := AudioStreamPlayer.new()
		p.name = "Sound_" + snd
		p.stream = st
		p.volume_db = SILENCE_DB
		add_child(p)
		p.play()
		_loops[snd] = p
	_horn = _make_3d("Sound_horn", "horn")
	_clack = _make_3d("Sound_clack", "clack")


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


func _make_3d(node_name: String, snd: String) -> AudioStreamPlayer3D:
	var p := AudioStreamPlayer3D.new()
	p.name = node_name
	p.stream = _stream(snd, false)
	p.unit_size = REF_DISTANCE_M
	p.max_distance = MAX_DISTANCE_M
	p.max_db = 0.0
	p.attenuation_model = AudioStreamPlayer3D.ATTENUATION_INVERSE_DISTANCE
	p.volume_db = SILENCE_DB
	add_child(p)
	return p


func master() -> float:
	if store == null:
		return 0.8
	return clampf(float(store.settings.get("master_volume", 0.8)), 0.0, 1.0)


# Loop and effect levels for the current driving state, the same formulas as
# the Rust mode's update_audio. Values are before the sound volume.
func levels_for(kmh: float, throttle_n: int, brake_n: int) -> Dictionary:
	var speed: float = clampf(kmh / 145.0, 0.0, 1.0)
	var throttle: float = clampf(float(throttle_n) / 8.0, 0.0, 1.0)
	var brake: float = clampf(float(brake_n) / 5.0, 0.0, 1.0)
	var engine_speed: float = clampf(0.84 + 0.24 * throttle + 0.20 * speed, 0.75, 1.35)
	var diesel: float = 0.0 if electric else 1.0
	var idle_volume: float = (0.46 * (1.0 - 0.72 * throttle) + 0.10 * (1.0 - speed)) * (1.0 - 0.25 * throttle) * diesel
	var load_volume: float = minf(0.10 + 0.62 * throttle + 0.20 * speed, 0.88) * diesel
	var hum_volume: float = (minf(0.12 + 0.34 * throttle + 0.22 * speed, 0.72)) if electric else 0.0
	var hum_speed: float = clampf(0.78 + 0.55 * throttle + 0.38 * speed, 0.7, 1.7)
	var wind_volume: float = 0.035 + 0.28 * pow(speed, 1.35)
	var wind_speed: float = 0.82 + 0.42 * speed
	var squeal_gate: float = clampf((brake - 0.25) / 0.75, 0.0, 1.0) * clampf(kmh / 6.0, 0.0, 1.0) * pow(1.0 - clampf(kmh / 38.0, 0.0, 1.0), 0.7)
	var squeal_volume: float = 0.52 * squeal_gate
	var squeal_speed: float = 0.88 + 0.28 * brake + 0.10 * (1.0 - clampf(kmh / 38.0, 0.0, 1.0))
	return {
		"speed01": speed,
		"throttle01": throttle,
		"brake01": brake,
		"engine_speed": engine_speed,
		"idle": idle_volume,
		"load": load_volume * (0.70 + 0.30 * engine_speed),
		"hum": hum_volume,
		"hum_speed": hum_speed,
		"wind": wind_volume,
		"wind_speed": wind_speed,
		"squeal": squeal_volume,
		"squeal_speed": squeal_speed,
		"master": master(),
	}


func _apply_loop(snd: String, volume: float, pitch: float) -> void:
	var p: AudioStreamPlayer = _loops.get(snd, null)
	if p == null:
		return
	var v: float = clampf(volume * master(), 0.0, 1.0)
	p.volume_db = linear_to_db(v) if v > 0.0001 else SILENCE_DB
	p.pitch_scale = clampf(pitch, 0.5, 2.2)


# loco_pos: world position of the locomotive at rail level (track sample of
# s_front - loco centre offset).
func update_sound(_dt: float, s_front: float, kmh: float, throttle_n: int, brake_n: int, loco_pos: Vector3) -> void:
	var lv: Dictionary = levels_for(kmh, throttle_n, brake_n)
	last_levels = lv
	_apply_loop("idle", float(lv["idle"]), float(lv["engine_speed"]))
	_apply_loop("load", float(lv["load"]), float(lv["engine_speed"]))
	_apply_loop("hum", float(lv["hum"]), float(lv["hum_speed"]))
	_apply_loop("wind", float(lv["wind"]), float(lv["wind_speed"]))
	_apply_loop("squeal", float(lv["squeal"]), float(lv["squeal_speed"]))
	if _horn != null:
		_horn.global_position = loco_pos + Vector3(0.0, 1.5 + 2.2, 0.0)
	if _clack != null:
		_clack.global_position = loco_pos + Vector3(0.0, 1.5 - 0.9, 0.0)
	# Rail joints every 18 m: the clack file is a double hit (two bogies).
	var m: float = master()
	if not _clack_ready or absf(s_front - _clack_last_s) > 40.0:
		_clack_last_s = s_front
		_clack_ready = true
	if absf(s_front - _clack_last_s) < 5.0 and absf(floor(s_front / CLACK_SPACING_M) - floor(_clack_last_s / CLACK_SPACING_M)) >= 1.0:
		var level: float = (0.26 + 0.64 * minf(kmh / 105.0, 1.0)) * m
		if level > 0.02 and kmh > 1.5 and _clack != null and _clack.stream != null:
			_clack.volume_db = linear_to_db(clampf(level, 0.0, 1.0))
			_clack.pitch_scale = clampf(0.86 + 0.30 * minf(kmh / 140.0, 1.0), 0.7, 1.3)
			_clack.play()
			clack_count += 1
	_clack_last_s = s_front


# Space: the five-chime horn recording, played once (1.8 s), spatial at the loco.
func play_horn() -> bool:
	var m: float = master()
	if m <= 0.01 or _horn == null or _horn.stream == null:
		return false
	_horn.volume_db = linear_to_db(clampf(0.95 * m, 0.0, 1.0))
	_horn.play()
	horn_count += 1
	return true


# Levels as actually set on the players, for the proof log.
func applied_db() -> Dictionary:
	var out := {}
	for snd in _loops.keys():
		out[snd] = (_loops[snd] as AudioStreamPlayer).volume_db
	return out
