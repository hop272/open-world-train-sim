extends Control
# Driver's desk HUD: speed and limit board, next signal, next station,
# throttle and brake levers, and the line readouts. F12 hides it; F3 shows FPS.

const UI = preload("res://ui/ui_theme.gd")

const CAMERA_LABELS := {"chase": "Chase cam", "cab": "Cab cam", "side": "Side cam", "overhead": "Overhead cam", "trackside": "Trackside cam", "free": "Free cam"}
const SIGNAL_GREEN := Color("166534")

var state := {}
var show_fps := false
var last_values := {}
var last_colours := {}
var last_draw_us := 0
var _fps := 0.0


func _ready() -> void:
	mouse_filter = Control.MOUSE_FILTER_IGNORE
	set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)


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


func _dist_text(m: float) -> String:
	if m < 0.0:
		return ""
	if m < 1000.0:
		return "%.0f m" % m
	return "%.1f km" % (m / 1000.0)


func _draw() -> void:
	var t0 := Time.get_ticks_usec()
	var fdb := UI.display(true)
	var fb := UI.body()
	var ft := UI.tabular(fb)
	var ftd := UI.tabular(fdb)
	var ui: float = clampf(size.y / 1080.0, 0.85, 1.15)
	var conv := 0.621371
	var unit_txt := "mph"
	var speed: float = float(state.get("speed_kmh", 0.0)) * conv
	var limit: float = float(state.get("limit_kmh", 0.0)) * conv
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
	var cam_label: String = str(CAMERA_LABELS.get(str(state.get("camera", "chase")), "Chase cam"))
	var grade: float = float(state.get("grade", 0.0))
	var t_sec: float = float(state.get("clock_s", 43200.0))
	var secs: int = int(floor(t_sec)) % 86400
	if secs < 0:
		secs += 86400
	var time_text := "%02d:%02d:%02d" % [secs / 3600, (secs / 60) % 60, secs % 60]

	var speed_col := UI.TEXT
	if limit > 0.0:
		if excess > 5.0:
			speed_col = UI.ERROR
		elif excess > 0.5:
			speed_col = UI.ACCENT
	var values := {}
	var colours := {}
	values["SPEED"] = "%.0f %s" % [speed, unit_txt]
	colours["SPEED"] = speed_col
	var next_txt := ""
	var next = state.get("next_limit", null)
	if next is Array and limit > 0.0 and (next as Array).size() >= 2:
		next_txt = "  >  %.0f %s in %s" % [float(next[1]) * conv, unit_txt, _dist_text(maxf(0.0, float(next[0])))]
	if limit > 0.0:
		values["LIMIT"] = "%.0f %s%s" % [limit, unit_txt, next_txt]
		colours["LIMIT"] = speed_col
	else:
		values["LIMIT"] = "--"
		colours["LIMIT"] = UI.MUTED
	values["THROTTLE"] = "%.0f %%" % throttle_pct
	colours["THROTTLE"] = UI.TEXT if throttle_notch > 0 else UI.MUTED
	values["BRAKE"] = "%.0f %%" % brake_pct
	colours["BRAKE"] = UI.TEXT if brake_notch > 0 else UI.MUTED
	values["DIRECTION"] = direction
	colours["DIRECTION"] = UI.TEXT
	var sig: Dictionary = state.get("signal", {}) if state.get("signal", {}) is Dictionary else {}
	var sig_known := not sig.is_empty() and bool(sig.get("known", false))
	var sig_aspect := ""
	var sig_dist := ""
	var sig_col := UI.MUTED
	if sig_known:
		sig_aspect = str(sig.get("aspect", "Green"))
		sig_dist = _dist_text(float(sig.get("dist_m", 0.0)))
		sig_col = SIGNAL_GREEN
		if sig_aspect == "Caution":
			sig_col = UI.ACCENT
		elif sig_aspect == "Red":
			sig_col = UI.ERROR
		values["SIGNAL"] = "%s  %s" % [sig_aspect, sig_dist]
		colours["SIGNAL"] = sig_col
	else:
		values["SIGNAL"] = "No signal ahead"
		colours["SIGNAL"] = UI.MUTED
	var st: Dictionary = state.get("next_station", {}) if state.get("next_station", {}) is Dictionary else {}
	var st_name := ""
	var st_dist := ""
	if not st.is_empty() and str(st.get("name", "")) != "":
		st_name = str(st.get("name", ""))
		st_dist = _dist_text(float(st.get("dist_m", 0.0)))
		values["STATION"] = "%s  %s" % [st_name, st_dist]
		colours["STATION"] = UI.TEXT
	else:
		values["STATION"] = "--"
		colours["STATION"] = UI.MUTED
	var grade_word := "level"
	if grade > 0.05:
		grade_word = "uphill"
	elif grade < -0.05:
		grade_word = "downhill"
	values["GRADE"] = "%+.1f %%  %s" % [grade, grade_word]
	colours["GRADE"] = UI.TEXT if absf(grade) > 0.05 else UI.MUTED
	values["TIME (LOCAL)"] = time_text
	colours["TIME (LOCAL)"] = UI.TEXT
	values["WEATHER"] = str(state.get("weather", "Clear"))
	colours["WEATHER"] = UI.TEXT
	values["STATUS"] = "%s  |  AWS %s" % [cam_label, "on" if bool(state.get("aws_enabled", false)) else "off"]
	colours["STATUS"] = UI.MUTED
	last_values = values.duplicate()
	last_colours = colours.duplicate()

	var pad := 24.0 * ui
	var x := pad
	var w_total: float = minf(980.0 * ui, size.x - pad * 2.0)
	var h_main := 148.0 * ui
	var h_lower := 112.0 * ui
	var gap := 10.0 * ui
	var warning := ""
	var severe := false
	if limit > 0.0 and excess > 0.5:
		severe = excess > 5.0
		if severe:
			warning = "Overspeed by %.0f %s. Warning only." % [excess, unit_txt]
		else:
			warning = "Overspeed by %.0f %s." % [excess, unit_txt]
	var h_warn := (38.0 * ui) if warning != "" else 0.0
	var total_h := h_main + gap + h_lower + (gap + h_warn if warning != "" else 0.0)
	var top := size.y - pad - total_h

	if warning != "":
		UI.draw_box(self, Rect2(x, top, w_total, h_warn), UI.ERROR if severe else UI.ACCENT, UI.RADIUS_MD)
		UI.text_mid(self, fdb, x + 14.0 * ui, top + h_warn * 0.5, warning, 15.0 * ui, UI.ON_ACCENT)
	var row_y := top + (h_warn + gap if warning != "" else 0.0)

	# Speed and limit board.
	var w_speed := 268.0 * ui
	UI.draw_box(self, Rect2(x, row_y, w_speed, h_main), UI.CARD, UI.RADIUS_LG, UI.BORDER, 1)
	UI.text(self, fb, x + 16.0 * ui, row_y + 12.0 * ui, "Speed", 12.0 * ui, UI.MUTED)
	UI.text(self, ftd, x + 16.0 * ui, row_y + 28.0 * ui, "%.0f" % speed, 52.0 * ui, speed_col)
	var sp_w: float = ftd.get_string_size("%.0f" % speed, HORIZONTAL_ALIGNMENT_LEFT, -1, int(round(52.0 * ui))).x
	UI.text(self, fb, x + 22.0 * ui + sp_w, row_y + 56.0 * ui, unit_txt, 15.0 * ui, UI.MUTED)
	var ly := row_y + 98.0 * ui
	if limit > 0.0:
		var badge_col := UI.ERROR if excess > 0.5 else UI.ACCENT
		UI.draw_box(self, Rect2(x + 16.0 * ui, ly, 142.0 * ui, 28.0 * ui), badge_col, UI.RADIUS_SM)
		UI.text_mid(self, UI.tabular(fdb), x + 16.0 * ui, ly + 14.0 * ui, "Limit %.0f %s" % [limit, unit_txt], 14.0 * ui, UI.ON_ACCENT, 142.0 * ui, HORIZONTAL_ALIGNMENT_CENTER)
		UI.text(self, fb, x + 166.0 * ui, ly + 6.0 * ui, "Speed limit", 12.0 * ui, UI.MUTED)
		if next_txt != "":
			UI.text(self, ft, x + 16.0 * ui, ly + 32.0 * ui, "Next %s" % next_txt.strip_edges().substr(1).strip_edges(), 11.5 * ui, UI.MUTED)
	else:
		UI.text_mid(self, fb, x + 16.0 * ui, ly + 14.0 * ui, "Limit --", 14.0 * ui, UI.MUTED)
		UI.text_mid(self, fb, x + 100.0 * ui, ly + 14.0 * ui, "Speed limit", 12.0 * ui, UI.MUTED)

	# Next signal.
	var sx := x + w_speed + gap
	var w_sig := 226.0 * ui
	UI.draw_box(self, Rect2(sx, row_y, w_sig, h_main), UI.CARD, UI.RADIUS_LG, UI.BORDER, 1)
	UI.text(self, fb, sx + 16.0 * ui, row_y + 12.0 * ui, "Next signal", 12.0 * ui, UI.MUTED)
	if sig_known:
		var lamp_c := Vector2(sx + 34.0 * ui, row_y + 62.0 * ui)
		draw_circle(lamp_c, 14.0 * ui, sig_col)
		draw_arc(lamp_c, 14.0 * ui, 0.0, TAU, 32, UI.TEXT, 2.0 * ui, true)
		UI.text(self, fdb, sx + 62.0 * ui, row_y + 44.0 * ui, sig_aspect, 22.0 * ui, sig_col)
		UI.text(self, ft, sx + 62.0 * ui, row_y + 76.0 * ui, sig_dist, 15.0 * ui, UI.TEXT)
		UI.text(self, fb, sx + 16.0 * ui, row_y + 116.0 * ui, "Aspect: %s" % sig_aspect, 12.0 * ui, UI.MUTED)
	else:
		UI.text(self, fdb, sx + 16.0 * ui, row_y + 50.0 * ui, "No signal ahead", 20.0 * ui, UI.MUTED)
		UI.text(self, fb, sx + 16.0 * ui, row_y + 116.0 * ui, "Aspect: none", 12.0 * ui, UI.MUTED)

	# Next station.
	var tx := sx + w_sig + gap
	var w_st := x + w_total - tx
	UI.draw_box(self, Rect2(tx, row_y, w_st, h_main), UI.CARD, UI.RADIUS_LG, UI.BORDER, 1)
	UI.text(self, fb, tx + 16.0 * ui, row_y + 12.0 * ui, "Next station", 12.0 * ui, UI.MUTED)
	if st_name != "":
		var shown: String = st_name
		var max_w := w_st - 32.0 * ui
		if fdb.get_string_size(shown, HORIZONTAL_ALIGNMENT_LEFT, -1, int(round(26.0 * ui))).x > max_w:
			while shown.length() > 2 and fdb.get_string_size(shown + "...", HORIZONTAL_ALIGNMENT_LEFT, -1, int(round(26.0 * ui))).x > max_w:
				shown = shown.substr(0, shown.length() - 1)
			shown += "..."
		UI.text(self, fdb, tx + 16.0 * ui, row_y + 40.0 * ui, shown, 26.0 * ui, UI.TEXT)
		UI.text(self, ft, tx + 16.0 * ui, row_y + 84.0 * ui, st_dist, 20.0 * ui, UI.TEXT)
		UI.text(self, fb, tx + 16.0 * ui, row_y + 120.0 * ui, "Distance to station", 12.0 * ui, UI.MUTED)
	else:
		UI.text(self, fdb, tx + 16.0 * ui, row_y + 50.0 * ui, "--", 24.0 * ui, UI.MUTED)
		UI.text(self, fb, tx + 16.0 * ui, row_y + 120.0 * ui, "Distance to station", 12.0 * ui, UI.MUTED)

	# Throttle and brake levers.
	var low_y := row_y + h_main + gap
	var w_levers := 268.0 * ui
	UI.draw_box(self, Rect2(x, low_y, w_levers, h_lower), UI.CARD, UI.RADIUS_LG, UI.BORDER, 1)
	var bar_top := low_y + 38.0 * ui
	var bar_h := h_lower - 54.0 * ui
	var bar_w := 14.0 * ui
	var lever_x := x + 18.0 * ui
	var lever_items := [
		{"label": "Throttle", "pct": throttle_pct, "val": "%.0f %%" % throttle_pct, "ticks": 8, "on": throttle_notch > 0, "col": UI.ACCENT},
		{"label": "Brake", "pct": brake_pct, "val": "%.0f %%" % brake_pct, "ticks": 5, "on": brake_notch > 0, "col": UI.TEXT},
	]
	for item in lever_items:
		UI.text(self, fb, lever_x, low_y + 10.0 * ui, str(item["label"]), 12.0 * ui, UI.MUTED)
		UI.text(self, ft, lever_x + 74.0 * ui, low_y + 9.0 * ui, str(item["val"]), 13.0 * ui, UI.TEXT if bool(item["on"]) else UI.MUTED)
		UI.draw_box(self, Rect2(lever_x, bar_top, bar_w, bar_h), UI.PAGE, UI.RADIUS_SM, UI.BORDER, 1)
		var fill_h: float = bar_h * clampf(float(item["pct"]) / 100.0, 0.0, 1.0)
		if fill_h > 1.0:
			UI.draw_box(self, Rect2(lever_x + 2.0, bar_top + bar_h - fill_h + 1.0, bar_w - 4.0, maxf(fill_h - 2.0, 1.0)), item["col"] as Color, 0)
		var ticks: int = int(item["ticks"])
		for k in range(1, ticks + 1):
			var ty: float = bar_top + bar_h - bar_h * float(k) / float(ticks)
			draw_line(Vector2(lever_x + bar_w + 4.0 * ui, ty), Vector2(lever_x + bar_w + 11.0 * ui, ty), UI.BORDER_STRONG, 1.0)
		lever_x += 130.0 * ui

	# Line readouts.
	var rx := x + w_levers + gap
	var w_read := x + w_total - rx
	UI.draw_box(self, Rect2(rx, low_y, w_read, h_lower), UI.CARD, UI.RADIUS_LG, UI.BORDER, 1)
	var col_a := rx + 16.0 * ui
	var col_b := rx + w_read * 0.5 + 8.0 * ui
	var ry := low_y + 10.0 * ui
	var line1 := [["Direction", direction], ["Grade", "%+.1f %% %s" % [grade, grade_word]]]
	var line2 := [["Time (local)", time_text], ["Weather", str(state.get("weather", "Clear"))]]
	var line3 := "Status: %s, AWS %s" % [cam_label, "on" if bool(state.get("aws_enabled", false)) else "off"]
	for pair in line1:
		UI.text(self, fb, col_a, ry, str(pair[0]), 11.5 * ui, UI.MUTED)
		UI.text(self, ft, col_a + 92.0 * ui, ry - 1.0 * ui, str(pair[1]), 13.5 * ui, UI.TEXT)
		ry += 24.0 * ui
	ry = low_y + 10.0 * ui
	for pair in line2:
		UI.text(self, fb, col_b, ry, str(pair[0]), 11.5 * ui, UI.MUTED)
		UI.text(self, ft, col_b + 92.0 * ui, ry - 1.0 * ui, str(pair[1]), 13.5 * ui, UI.TEXT)
		ry += 24.0 * ui
	UI.text(self, fb, col_a, low_y + h_lower - 25.0 * ui, line3, 11.5 * ui, UI.MUTED)

	if show_fps:
		var fsize := 12.0 * ui
		var fps_txt := "FPS %.0f" % maxf(_fps, 0.0)
		var fw := 110.0 * ui
		UI.draw_box(self, Rect2(size.x - pad - fw, pad, fw, 26.0 * ui), UI.CARD, UI.RADIUS_SM, UI.BORDER, 1)
		UI.text_mid(self, ft, size.x - pad - fw, pad + 13.0 * ui, fps_txt, fsize, UI.TEXT, fw, HORIZONTAL_ALIGNMENT_CENTER)
	last_draw_us = Time.get_ticks_usec() - t0
