extends Control
# Driving HUD ported 1:1 from the Rust Open World mode HUD (Rust game, branch
# main-rc at 110c67de: ui/hud.rs).
#
# One small text column at the top left, no background panel: regular 12 px
# captions 86 px wide in 0.82 grey, bold 13 px white values with a black
# 1 px shadow. Rows: SPEED, THROTTLE, BRAKE, DIRECTION, TIME, LIMIT, SIGNAL,
# FORCES, STATUS. A red / amber warning line appears under them only when
# there is something to say. The FPS counter is off by default (F3).

const FONT_REGULAR := "res://ui/fonts/LiberationSans-Regular.ttf"
const FONT_BOLD := "res://ui/fonts/LiberationSans-Bold.ttf"

const HUD_TEXT := Color(1.0, 1.0, 1.0)
const HUD_DIM := Color(0.82, 0.82, 0.82)
const HUD_AMBER := Color(1.0, 0.72, 0.20)
const HUD_RED := Color(1.0, 0.42, 0.36)
const SHADOW := Color(0.0, 0.0, 0.0, 0.85)

const ROWS := ["SPEED", "THROTTLE", "BRAKE", "DIRECTION", "TIME", "LIMIT", "SIGNAL", "FORCES", "STATUS"]
const CAMERA_LABELS := {"chase": "Chase cam", "cab": "Cab cam", "side": "Side cam", "overhead": "Overhead cam", "trackside": "Trackside cam", "free": "Free cam"}
const CYL_MAX_PSI := 54.0  # 64 psi * 0.85, train_core.cpp

var state := {}
var show_fps := false
var _fps := 0.0
var _regular: Font = null
var _bold: Font = null


func _ready() -> void:
	mouse_filter = Control.MOUSE_FILTER_IGNORE
	set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	_regular = _load_font(FONT_REGULAR)
	_bold = _load_font(FONT_BOLD)


func _load_font(path: String) -> Font:
	if FileAccess.file_exists(path):
		var f := FontFile.new()
		if f.load_dynamic_font(path) == OK:
			return f
	return null


func _f(bold: bool) -> Font:
	if bold and _bold != null:
		return _bold
	if _regular != null:
		return _regular
	return get_theme_default_font()


func toggle_fps() -> void:
	show_fps = not show_fps
	queue_redraw()


func update_state(d: Dictionary) -> void:
	state = d
	queue_redraw()


func _process(delta: float) -> void:
	if delta > 0.0001:
		var instant: float = 1.0 / clampf(delta, 0.0001, 0.25)
		_fps = instant if _fps <= 0.0 else _fps * 0.9 + instant * 0.1
	if show_fps:
		queue_redraw()


func _txt(font: Font, pos: Vector2, s: String, fsize: float, col: Color, align: int = HORIZONTAL_ALIGNMENT_LEFT, width: float = -1.0, shadow: bool = true) -> void:
	if shadow:
		draw_string(font, pos + Vector2(1.0, 1.0), s, align, width, int(round(fsize)), SHADOW)
	draw_string(font, pos, s, align, width, int(round(fsize)), col)


func _draw() -> void:
	var fr := _f(false)
	var fb := _f(true)
	if fr == null or fb == null:
		return
	var speed_kmh: float = float(state.get("speed_kmh", 0.0))
	var limit_kmh: float = float(state.get("limit_kmh", 0.0))
	var use_mph: bool = str(state.get("speed_unit", "Kmh")) == "Mph"
	var unit_txt: String = "mph" if use_mph else "km/h"
	var conv: float = 0.621371 if use_mph else 1.0
	var speed: float = speed_kmh * conv
	var limit: float = limit_kmh * conv
	var excess: float = speed - limit
	var throttle_notch: int = int(state.get("throttle", 0))
	var brake_notch: int = int(state.get("brake", 0))
	var throttle_pct: float = 100.0 * float(throttle_notch) / 8.0
	var brake_pct: float = 100.0 * float(brake_notch) / 5.0
	var rv_label: String = str(state.get("reverser_label", "FWD")).to_upper()
	var direction := "Forward"
	if rv_label.begins_with("REV"):
		direction = "Reverse"
	elif rv_label.begins_with("NEUT") or rv_label == "N":
		direction = "Neutral"
	var cam_mode: String = str(state.get("camera", "chase"))
	var cam_label: String = str(CAMERA_LABELS.get(cam_mode, "Chase cam"))
	var grade: float = float(state.get("grade", 0.0))
	var t_sec: float = float(state.get("clock_s", 43200.0))
	var secs: int = int(floor(t_sec)) % 86400
	if secs < 0:
		secs += 86400
	var time_text := "%02d:%02d:%02d" % [secs / 3600, (secs / 60) % 60, secs % 60]

	var values := {}
	var colours := {}
	var speed_col := HUD_TEXT
	if excess > 5.0:
		speed_col = HUD_RED
	elif excess > 0.5:
		speed_col = HUD_AMBER
	values["SPEED"] = "%.0f %s" % [speed, unit_txt]
	colours["SPEED"] = speed_col
	values["THROTTLE"] = "%.0f %%" % throttle_pct
	colours["THROTTLE"] = HUD_TEXT if throttle_notch > 0 else HUD_DIM
	values["BRAKE"] = "%.0f %%" % brake_pct
	colours["BRAKE"] = HUD_TEXT if brake_notch > 0 else HUD_DIM
	values["DIRECTION"] = direction
	colours["DIRECTION"] = HUD_TEXT
	values["TIME"] = time_text
	colours["TIME"] = HUD_TEXT
	# LIMIT: current limit, then the next change ahead when there is one.
	var next_txt := ""
	var next = state.get("next_limit", null)
	if next is Array and limit > 0.0 and (next as Array).size() >= 2:
		next_txt = "  >  %.0f %s in %.0f m" % [float(next[1]) * conv, unit_txt, maxf(0.0, float(next[0]))]
	if limit > 0.0:
		values["LIMIT"] = "%.0f %s%s" % [limit, unit_txt, next_txt]
		colours["LIMIT"] = speed_col
	else:
		values["LIMIT"] = "--"
		colours["LIMIT"] = HUD_TEXT
	values["SIGNAL"] = "AWS on" if bool(state.get("aws_enabled", false)) else "None"
	colours["SIGNAL"] = HUD_DIM
	var force_col := HUD_TEXT if (throttle_notch > 0 or brake_notch > 0) else HUD_DIM
	values["FORCES"] = "trac %.0f kN  brk %.0f kN  grav 0 kN  res 0 kN  curve 0 kN  cpl 0 kN  cyl %.0f/%.0f psi  pipe %.0f psi  %s" % [
		float(state.get("traction_kn", 0.0)), float(state.get("brake_kn", 0.0)),
		float(state.get("cyl_psi", 0.0)), CYL_MAX_PSI, float(state.get("pipe_psi", 0.0)), str(state.get("weather", "Clear"))]
	colours["FORCES"] = HUD_DIM
	values["STATUS"] = "%s  |  Grade %+.1f%%  |  %s" % [rv_label, grade, cam_label]
	colours["STATUS"] = HUD_DIM

	# One column at (12, 10), rows 1 px apart.
	var x := 12.0
	var y := 10.0
	var row_h: float = maxf(fr.get_height(12.0), fb.get_height(13.0)) + 1.0
	var cap_h: float = fr.get_height(12.0)
	var val_h: float = fb.get_height(13.0)
	for name in ROWS:
		var val: String = str(values.get(name, ""))
		var vp := Vector2(x + 86.0 + 8.0, y + (row_h - val_h) * 0.5 + fb.get_ascent(13.0))
		_txt(fr, Vector2(x, y + (row_h - cap_h) * 0.5 + fr.get_ascent(12.0)), name, 12.0, HUD_DIM)
		_txt(fb, vp, val, 13.0, colours.get(name, HUD_TEXT))
		y += row_h

	# Warning line: only when there is something to say.
	var warning := ""
	var warn_col := HUD_RED
	if excess > 0.5:
		if excess > 5.0:
			warning = "OVERSPEED  +%.0f %s (warning only)" % [excess, unit_txt]
			warn_col = HUD_RED
		else:
			warning = "OVERSPEED  +%.0f %s" % [excess, unit_txt]
			warn_col = HUD_AMBER
	if warning != "":
		_txt(fb, Vector2(x, y + fb.get_ascent(13.0)), warning, 13.0, warn_col)

	# FPS counter, top right, off by default (F3).
	if show_fps:
		_txt(fr, Vector2(size.x - 92.0, 10.0 + fr.get_ascent(11.5)), "FPS %.0f" % maxf(_fps, 0.0), 11.5, HUD_DIM, HORIZONTAL_ALIGNMENT_RIGHT, 80.0)
