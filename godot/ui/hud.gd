extends Control
# Driving HUD in the Rust Open World look (Rust game, branch main-rc at
# 110c67de: ui/hud.rs): one small text column at the top left, no background
# panel. Regular captions in dim grey, bold values in white with a black 1 px
# shadow. Rows: SPEED, LIMIT, THROTTLE, BRAKE, DIRECTION, SIGNAL, STATION,
# GRADE, TIME (LOCAL), WEATHER, STATUS. A red / amber warning line appears
# under them only when there is something to say. F12 hides it; F3 shows FPS.
#
# Open World readouts: speed and limits in mph, local 24-hour clock, the next
# signal aspect and distance, the next station ahead and distance, the current
# gradient and the weather. The text scales with the screen height so it stays
# readable at 1080p.

const FONT_REGULAR := "res://ui/fonts/LiberationSans-Regular.ttf"
const FONT_BOLD := "res://ui/fonts/LiberationSans-Bold.ttf"

const HUD_TEXT := Color(1.0, 1.0, 1.0)
const HUD_DIM := Color(0.82, 0.82, 0.82)
const HUD_SUB := Color(0.70, 0.73, 0.77)
const HUD_AMBER := Color(1.0, 0.72, 0.20)
const HUD_RED := Color(1.0, 0.42, 0.36)
const HUD_GREEN := Color(0.46, 0.95, 0.58)
const SHADOW := Color(0.0, 0.0, 0.0, 0.85)

const ROWS := ["SPEED", "LIMIT", "THROTTLE", "BRAKE", "DIRECTION", "SIGNAL", "STATION", "GRADE", "TIME (LOCAL)", "WEATHER", "STATUS"]
const CAMERA_LABELS := {"chase": "Chase cam", "cab": "Cab cam", "side": "Side cam", "overhead": "Overhead cam", "trackside": "Trackside cam", "free": "Free cam"}

var state := {}
var show_fps := false
var last_values := {}
var last_colours := {}
var last_draw_us := 0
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


func _dist_text(m: float) -> String:
	if m < 0.0:
		return ""
	if m < 1000.0:
		return "%.0f m" % m
	return "%.1f km" % (m / 1000.0)


func _draw() -> void:
	var t0 := Time.get_ticks_usec()
	var fr := _f(false)
	var fb := _f(true)
	if fr == null or fb == null:
		return
	# Scale the text with the window height (720p base, capped at 1.5x for 1080p).
	var ui: float = clampf(size.y / 720.0, 1.0, 1.5)
	var cap_size: float = 13.0 * ui
	var val_size: float = 15.0 * ui
	var col_w: float = 118.0 * ui
	# Open World uses mph and the local 24-hour clock.
	var conv: float = 0.621371
	var unit_txt := "mph"
	var speed_kmh: float = float(state.get("speed_kmh", 0.0))
	var limit_kmh: float = float(state.get("limit_kmh", 0.0))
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
	if limit > 0.0:
		if excess > 5.0:
			speed_col = HUD_RED
		elif excess > 0.5:
			speed_col = HUD_AMBER
	values["SPEED"] = "%.0f %s" % [speed, unit_txt]
	colours["SPEED"] = speed_col
	# LIMIT: current line limit, then the next change ahead when there is one.
	var next_txt := ""
	var next = state.get("next_limit", null)
	if next is Array and limit > 0.0 and (next as Array).size() >= 2:
		next_txt = "  >  %.0f %s in %s" % [float(next[1]) * conv, unit_txt, _dist_text(maxf(0.0, float(next[0])))]
	if limit > 0.0:
		values["LIMIT"] = "%.0f %s%s" % [limit, unit_txt, next_txt]
		colours["LIMIT"] = speed_col
	else:
		values["LIMIT"] = "--"
		colours["LIMIT"] = HUD_DIM
	values["THROTTLE"] = "%.0f %%" % throttle_pct
	colours["THROTTLE"] = HUD_TEXT if throttle_notch > 0 else HUD_SUB
	values["BRAKE"] = "%.0f %%" % brake_pct
	colours["BRAKE"] = HUD_TEXT if brake_notch > 0 else HUD_SUB
	values["DIRECTION"] = direction
	colours["DIRECTION"] = HUD_TEXT
	# SIGNAL: the next signal ahead, with its aspect and distance.
	var sig: Dictionary = state.get("signal", {}) if state.get("signal", {}) is Dictionary else {}
	if not sig.is_empty() and bool(sig.get("known", false)):
		var aspect: String = str(sig.get("aspect", "Green"))
		var sig_col := HUD_GREEN
		if aspect == "Caution":
			sig_col = HUD_AMBER
		elif aspect == "Red":
			sig_col = HUD_RED
		values["SIGNAL"] = "%s  %s" % [aspect, _dist_text(float(sig.get("dist_m", 0.0)))]
		colours["SIGNAL"] = sig_col
	else:
		values["SIGNAL"] = "No signal ahead"
		colours["SIGNAL"] = HUD_SUB
	# STATION: the next station ahead, with its name and distance.
	var st: Dictionary = state.get("next_station", {}) if state.get("next_station", {}) is Dictionary else {}
	if not st.is_empty() and str(st.get("name", "")) != "":
		values["STATION"] = "%s  %s" % [str(st.get("name", "")), _dist_text(float(st.get("dist_m", 0.0)))]
		colours["STATION"] = HUD_TEXT
	else:
		values["STATION"] = "--"
		colours["STATION"] = HUD_SUB
	# GRADE: current gradient along the line, with a plain word.
	var grade_word := "level"
	if grade > 0.05:
		grade_word = "uphill"
	elif grade < -0.05:
		grade_word = "downhill"
	values["GRADE"] = "%+.1f %%  %s" % [grade, grade_word]
	colours["GRADE"] = HUD_TEXT if absf(grade) > 0.05 else HUD_SUB
	values["TIME (LOCAL)"] = time_text
	colours["TIME (LOCAL)"] = HUD_TEXT
	values["WEATHER"] = str(state.get("weather", "Clear"))
	colours["WEATHER"] = HUD_TEXT
	values["STATUS"] = "%s  |  AWS %s" % [cam_label, "on" if bool(state.get("aws_enabled", false)) else "off"]
	colours["STATUS"] = HUD_SUB
	last_values = values.duplicate()
	last_colours = colours.duplicate()

	# One column at the top left: caption, then the bold value.
	var x := 14.0 * ui
	var y := 12.0 * ui
	var row_h: float = maxf(fr.get_height(cap_size), fb.get_height(val_size)) + 2.0 * ui
	var cap_h: float = fr.get_height(cap_size)
	var val_h: float = fb.get_height(val_size)
	for name in ROWS:
		var val: String = str(values.get(name, ""))
		var vp := Vector2(x + col_w + 8.0 * ui, y + (row_h - val_h) * 0.5 + fb.get_ascent(val_size))
		_txt(fr, Vector2(x, y + (row_h - cap_h) * 0.5 + fr.get_ascent(cap_size)), name, cap_size, HUD_DIM)
		_txt(fb, vp, val, val_size, colours.get(name, HUD_TEXT))
		y += row_h

	# Warning line: only when there is something to say.
	var warning := ""
	var warn_col := HUD_RED
	if limit > 0.0 and excess > 0.5:
		if excess > 5.0:
			warning = "OVERSPEED  +%.0f %s (warning only)" % [excess, unit_txt]
			warn_col = HUD_RED
		else:
			warning = "OVERSPEED  +%.0f %s" % [excess, unit_txt]
			warn_col = HUD_AMBER
	if warning != "":
		_txt(fb, Vector2(x, y + fb.get_ascent(val_size)), warning, val_size, warn_col)

	# FPS counter, top right, off by default (F3).
	if show_fps:
		var fsize := 12.0 * ui
		_txt(fr, Vector2(size.x - 12.0 - 90.0 * ui, 12.0 * ui + fr.get_ascent(fsize)), "FPS %.0f" % maxf(_fps, 0.0), fsize, HUD_DIM, HORIZONTAL_ALIGNMENT_RIGHT, 90.0 * ui)
	last_draw_us = Time.get_ticks_usec() - t0
