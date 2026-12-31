extends Control

# Follow-train minimap, bottom right. Modes (F11): off, small, large.

const FONT_REGULAR := "res://ui/fonts/LiberationSans-Regular.ttf"
const FONT_BOLD := "res://ui/fonts/LiberationSans-Bold.ttf"

const HUD_TEXT := Color(1.0, 1.0, 1.0)
const HUD_DIM := Color(0.82, 0.82, 0.82)
const HUD_SUB := Color(0.68, 0.71, 0.75)
const HUD_AMBER := Color(1.0, 0.72, 0.20)
const HUD_GREEN := Color(0.46, 0.95, 0.58)
const HUD_RED := Color(1.0, 0.42, 0.36)
const SHADOW := Color(0.0, 0.0, 0.0, 0.85)
const STATION_COL := Color(0.62, 0.82, 1.0)

const MODE_NAMES := ["off", "small", "large"]
const MODE_CFG := {
	1: {"map_w": 204.0, "map_h": 126.0, "half_m": 2200.0, "header_h": 22.0, "footer_h": 30.0, "font": 11.0, "label": 10.0},
	2: {"map_w": 380.0, "map_h": 230.0, "half_m": 4200.0, "header_h": 24.0, "footer_h": 34.0, "font": 12.0, "label": 11.0},
}
const SIDE_PAD := 6.0
const GAP := 3.0
const SAMPLE_STEP_M := 12.0
const AHEAD_SHIFT := 0.30  # map centre sits this far ahead of the train (map half-size units)
const COMPASS_DIRS := ["N", "NE", "E", "SE", "S", "SW", "W", "NW"]

var mode := 1
var _hud_shown := true
var _cfg: Dictionary = MODE_CFG[1]
var _canvas: Control
var _regular: Font = null
var _bold: Font = null
var _rs := PackedFloat32Array()
var _rp := PackedVector2Array()
var _total := 1.0
var _stations: Array = []  # [{name, s}]
var _signals: Array = []   # [{s}]
var _train := Vector2.ZERO
var _heading := 0.0
var _s := 0.0
var _limit_kmh := 0.0
var _next_station: Dictionary = {}
var _next_signal: Dictionary = {}
var _has_train := false
var last_draw_us := 0
var last_route_points := 0
var last_train := Vector2.ZERO
var last_s := 0.0
var last_train_px := Vector2.ZERO
var last_station_px := Vector2(-1.0, -1.0)
var last_signal_px := Vector2(-1.0, -1.0)
var last_station_text := ""
var last_signal_text := ""
var last_center := Vector2.ZERO
var last_scale := 1.0


func _ready() -> void:
	mouse_filter = Control.MOUSE_FILTER_IGNORE
	_regular = _load_font(FONT_REGULAR)
	_bold = _load_font(FONT_BOLD)
	_canvas = Control.new()
	_canvas.name = "MapCanvas"
	_canvas.mouse_filter = Control.MOUSE_FILTER_IGNORE
	_canvas.clip_contents = true
	add_child(_canvas)
	_canvas.draw.connect(_draw_canvas)
	_apply_mode()


func _load_font(path: String) -> Font:
	# Imported FontFile (res://....ttf.import -> .fontdata): the only form that
	# exists in an exported .pck.
	if ResourceLoader.exists(path):
		var res = ResourceLoader.load(path)
		if res is Font:
			return res
	# Raw .ttf beside the script (dev checkout, or a build that packs the file).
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
	var fb: Font = ThemeDB.fallback_font
	if fb != null:
		return fb
	return get_theme_default_font()


func mode_name() -> String:
	return str(MODE_NAMES[clampi(mode, 0, 2)])


func cycle_mode() -> int:
	mode = (mode + 1) % 3
	_apply_mode()
	return mode


func set_mode(m: int) -> void:
	mode = clampi(m, 0, 2)
	_apply_mode()


func set_hud_shown(on: bool) -> void:
	_hud_shown = on
	visible = _hud_shown and mode != 0
	if visible:
		queue_redraw()
		if _canvas != null:
			_canvas.queue_redraw()


func _apply_mode() -> void:
	_cfg = MODE_CFG.get(clampi(mode, 0, 2), MODE_CFG[1])
	visible = _hud_shown and mode != 0
	if mode == 0:
		_canvas.visible = false
		return
	var mw: float = float(_cfg["map_w"])
	var mh: float = float(_cfg["map_h"])
	var header_h: float = float(_cfg["header_h"])
	var footer_h: float = float(_cfg["footer_h"])
	var width: float = mw + SIDE_PAD * 2.0
	var height: float = header_h + GAP + mh + footer_h
	anchor_left = 1.0
	anchor_right = 1.0
	anchor_top = 1.0
	anchor_bottom = 1.0
	offset_left = -(12.0 + width)
	offset_right = -12.0
	offset_top = -(12.0 + height)
	offset_bottom = -12.0
	_canvas.position = Vector2(SIDE_PAD, header_h + GAP)
	_canvas.size = Vector2(mw, mh)
	_canvas.visible = true
	queue_redraw()
	if _canvas != null:
		_canvas.queue_redraw()


func set_route(points: PackedVector2Array, _limits = null, total_len: float = 0.0, s_values = null, stations: Array = [], signals: Array = []) -> void:
	_total = total_len if total_len > 0.0 else 1.0
	_stations = stations.duplicate(true)
	_signals = signals.duplicate(true)
	_rs.clear()
	_rp.clear()
	if points.size() >= 2:
		var has_s: bool = s_values is PackedFloat32Array and (s_values as PackedFloat32Array).size() == points.size()
		var last_s := -1e12
		var n: int = points.size()
		for i in range(n):
			var s: float = float(s_values[i]) if has_s else (float(i) / float(n - 1) * _total)
			if i == 0 or i == n - 1 or s - last_s >= SAMPLE_STEP_M:
				_rs.append(s)
				_rp.append(points[i])
				last_s = s
		if _rs.size() == 0 or _rs[_rs.size() - 1] < _total:
			_rs.append(_total)
			_rp.append(points[n - 1])
	_redraw()


func set_train(pos_xz: Vector2, heading: float, s: float = 0.0, limit_kmh: float = 0.0, next_station: Dictionary = {}, next_signal: Dictionary = {}) -> void:
	_train = pos_xz
	_heading = heading
	_s = s
	_limit_kmh = limit_kmh
	_has_train = true
	_next_station = next_station.duplicate() if next_station is Dictionary else {}
	_next_signal = next_signal.duplicate() if next_signal is Dictionary else {}
	_redraw()


func _redraw() -> void:
	queue_redraw()
	if _canvas != null:
		_canvas.queue_redraw()


func _txt(font: Font, pos: Vector2, s: String, fsize: float, col: Color, align: int = HORIZONTAL_ALIGNMENT_LEFT, width: float = -1.0, shadow: bool = true) -> void:
	if shadow:
		draw_string(font, pos + Vector2(1.0, 1.0), s, align, width, int(round(fsize)), SHADOW)
	draw_string(font, pos, s, align, width, int(round(fsize)), col)


func _canvas_txt(font: Font, pos: Vector2, s: String, fsize: float, col: Color, align: int = HORIZONTAL_ALIGNMENT_LEFT, width: float = -1.0) -> void:
	_canvas.draw_string(font, pos + Vector2(1.0, 1.0), s, align, width, int(round(fsize)), SHADOW)
	_canvas.draw_string(font, pos, s, align, width, int(round(fsize)), col)


func _dist_text(m: float) -> String:
	if m < 0.0:
		return ""
	if m < 1000.0:
		return "%.0f m" % m
	return "%.1f km" % (m / 1000.0)


func _aspect_col(aspect: String) -> Color:
	if aspect == "Caution":
		return HUD_AMBER
	if aspect == "Red":
		return HUD_RED
	return HUD_GREEN


func _lower_bound(value: float) -> int:
	var lo := 0
	var hi := _rs.size()
	while lo < hi:
		var mid: int = (lo + hi) >> 1
		if _rs[mid] < value:
			lo = mid + 1
		else:
			hi = mid
	return lo


func _to_px(world_xz: Vector2, center: Vector2, scale: float) -> Vector2:
	var mw: float = float(_cfg["map_w"])
	var mh: float = float(_cfg["map_h"])
	return Vector2(mw * 0.5, mh * 0.5) + (world_xz - center) * scale


func _draw() -> void:
	var t_parent := Time.get_ticks_usec()
	if mode == 0:
		last_draw_us = 0
		return
	var fr := _f(false)
	if fr == null or _canvas == null:
		return
	var mw: float = float(_cfg["map_w"])
	var header_h: float = float(_cfg["header_h"])
	var footer_h: float = float(_cfg["footer_h"])
	var width: float = mw + SIDE_PAD * 2.0
	var fsize: float = float(_cfg["font"])
	var lsize: float = float(_cfg["label"])
	var text_y: float = (header_h - fr.get_height(fsize)) * 0.5 + fr.get_ascent(fsize)
	_txt(fr, Vector2(SIDE_PAD, text_y), "ROUTE MAP", fsize, HUD_TEXT)
	var cx: float = width - SIDE_PAD - 12.0
	var cy: float = header_h * 0.5
	draw_arc(Vector2(cx, cy), 11.5, 0.0, TAU, 32, Color(0.82, 0.82, 0.82, 0.55), 1.0, true)
	var bearing: float = wrapf(PI - _heading, -PI, PI)
	var ndir := Vector2(sin(bearing), -cos(bearing))
	draw_line(Vector2(cx, cy) - ndir * 9.0, Vector2(cx, cy) + ndir * 9.0, HUD_AMBER, 2.0)
	_txt(fr, Vector2(cx - 11.5 + 9.0, cy - 12.0 + fr.get_ascent(7.0)), "N", 7.0, HUD_TEXT, HORIZONTAL_ALIGNMENT_LEFT, -1.0, false)
	var bearing_deg: float = fposmod(rad_to_deg(bearing), 360.0)
	var ci: int = int(floor((bearing_deg + 22.5) / 45.0)) % 8
	var hdg_txt := "HDG %03d %s" % [int(round(bearing_deg)) % 360, str(COMPASS_DIRS[ci])]
	var hdg_w: float = fr.get_string_size(hdg_txt, HORIZONTAL_ALIGNMENT_LEFT, -1, int(round(fsize))).x
	_txt(fr, Vector2(cx - 12.0 - 6.0 - hdg_w, text_y), hdg_txt, fsize, HUD_DIM)

	var fy: float = header_h + GAP + float(_cfg["map_h"]) + 3.0 + fr.get_ascent(lsize)
	var sig_txt := "SIGNAL  no signal ahead"
	var sig_col := HUD_SUB
	if not _next_signal.is_empty() and bool(_next_signal.get("known", false)):
		var aspect := str(_next_signal.get("aspect", "Green"))
		sig_txt = "SIGNAL  %s %s" % [aspect, _dist_text(float(_next_signal.get("dist_m", 0.0)))]
		sig_col = _aspect_col(aspect)
	var st_txt := "NEXT  --"
	if not _next_station.is_empty() and str(_next_station.get("name", "")) != "":
		st_txt = "NEXT  %s %s" % [_short_name(str(_next_station.get("name", "")), width - SIDE_PAD * 2.0 - 34.0, fr, lsize), _dist_text(float(_next_station.get("dist_m", 0.0)))]
	last_signal_text = sig_txt
	last_station_text = st_txt
	_txt(fr, Vector2(SIDE_PAD, fy), sig_txt, lsize, sig_col)
	_txt(fr, Vector2(SIDE_PAD, fy + fr.get_height(lsize) + 1.0), st_txt, lsize, HUD_DIM)
	last_draw_us = Time.get_ticks_usec() - t_parent


func _draw_route_poly(pts: PackedVector2Array, ahead: bool) -> void:
	if ahead:
		_canvas.draw_polyline(pts, Color(0.0, 0.0, 0.0, 0.55), 4.2, true)
		_canvas.draw_polyline(pts, Color(0.96, 0.97, 1.0, 0.95), 2.0, true)
	else:
		_canvas.draw_polyline(pts, Color(0.0, 0.0, 0.0, 0.35), 3.2, true)
		_canvas.draw_polyline(pts, Color(0.66, 0.70, 0.75, 0.65), 1.4, true)


func _short_name(name: String, max_w: float, font: Font, fsize: float) -> String:
	if font.get_string_size(name, HORIZONTAL_ALIGNMENT_LEFT, -1, int(round(fsize))).x <= max_w:
		return name
	var out := name
	while out.length() > 2 and font.get_string_size(out + "..", HORIZONTAL_ALIGNMENT_LEFT, -1, int(round(fsize))).x > max_w:
		out = out.substr(0, out.length() - 1)
	return out + ".."


func _draw_canvas() -> void:
	var t0 := Time.get_ticks_usec()
	var mw: float = float(_cfg["map_w"])
	var mh: float = float(_cfg["map_h"])
	var half_m: float = float(_cfg["half_m"])
	var fr := _f(false)
	var fb := _f(true)
	_canvas.draw_rect(Rect2(Vector2.ZERO, Vector2(mw, mh)), Color(0.025, 0.045, 0.065, 0.62), true)
	_canvas.draw_rect(Rect2(Vector2.ZERO, Vector2(mw, mh)), Color(0.55, 0.60, 0.66, 0.35), false, 1.0)
	last_route_points = 0
	last_station_px = Vector2(-1.0, -1.0)
	last_signal_px = Vector2(-1.0, -1.0)
	if fr == null or fb == null:
		last_draw_us = Time.get_ticks_usec() - t0
		return
	if not _has_train or _rs.size() < 2:
		last_draw_us = Time.get_ticks_usec() - t0
		return
	var ahead_dir := Vector2(sin(_heading), cos(_heading))
	var scale: float = minf(mw / (2.0 * half_m), mh / (2.0 * half_m))
	var center: Vector2 = _train + ahead_dir * (half_m * AHEAD_SHIFT)
	last_center = center
	last_scale = scale
	var s_min: float = _s - half_m * 0.80
	var s_max: float = _s + half_m * 1.55
	var i0: int = maxi(0, _lower_bound(s_min) - 1)
	var i1: int = mini(_rs.size() - 1, _lower_bound(s_max) + 1)
	var prev_px := Vector2.ZERO
	var have_prev := false
	var split_done := false
	var chain := PackedVector2Array()
	for i in range(i0, i1 + 1):
		var px: Vector2 = _to_px(_rp[i], center, scale)
		if not have_prev:
			chain.append(px)
			prev_px = px
			have_prev = true
			continue
		var ahead_seg: bool = float(_rs[i]) >= _s
		if ahead_seg and not split_done:
			if chain.size() >= 2:
				_draw_route_poly(chain, false)
			chain = PackedVector2Array([prev_px, px])
			split_done = true
		else:
			chain.append(px)
		last_route_points += 1
		prev_px = px
	if chain.size() >= 2:
		_draw_route_poly(chain, split_done)
	if not _next_station.is_empty() and _next_station.has("pos") and str(_next_station.get("name", "")) != "":
		var sp: Vector2 = _to_px(_next_station["pos"], center, scale)
		last_station_px = sp
		if sp.x >= 0.0 and sp.x <= mw and sp.y >= 0.0 and sp.y <= mh:
			var r := 4.5
			var diamond := PackedVector2Array([sp + Vector2(0.0, -r), sp + Vector2(r, 0.0), sp + Vector2(0.0, r), sp + Vector2(-r, 0.0)])
			_canvas.draw_colored_polygon(diamond, STATION_COL)
			_canvas.draw_polyline(PackedVector2Array([diamond[0], diamond[1], diamond[2], diamond[3], diamond[0]]), Color(0.0, 0.0, 0.0, 0.7), 1.0, true)
			var lsize: float = float(_cfg["label"])
			var label: String = _short_name(str(_next_station.get("name", "")), mw * 0.55, fb, lsize)
			var lx: float = clampf(sp.x + 7.0, 2.0, mw - fb.get_string_size(label, HORIZONTAL_ALIGNMENT_LEFT, -1, int(round(lsize))).x - 4.0)
			var ly: float = clampf(sp.y + fb.get_ascent(lsize), fb.get_ascent(lsize) + 1.0, mh - 3.0)
			_canvas_txt(fb, Vector2(lx, ly), label, lsize, STATION_COL)
	if not _next_signal.is_empty() and bool(_next_signal.get("known", false)) and _next_signal.has("pos"):
		var gp: Vector2 = _to_px(_next_signal["pos"], center, scale)
		last_signal_px = gp
		if gp.x >= 0.0 and gp.x <= mw and gp.y >= 0.0 and gp.y <= mh:
			var aspect := str(_next_signal.get("aspect", "Green"))
			var scol := _aspect_col(aspect)
			_canvas.draw_circle(gp, 5.2, Color(0.0, 0.0, 0.0, 0.75))
			_canvas.draw_circle(gp, 3.4, scol)
			var lsize2: float = float(_cfg["label"])
			var stxt := "%s %s" % [aspect, _dist_text(float(_next_signal.get("dist_m", 0.0)))]
			var sw: float = fb.get_string_size(stxt, HORIZONTAL_ALIGNMENT_LEFT, -1, int(round(lsize2))).x
			var sx: float = clampf(gp.x - sw * 0.5, 2.0, mw - sw - 4.0)
			var sy: float = clampf(gp.y - 8.0, fb.get_ascent(lsize2) + 1.0, mh - 3.0)
			_canvas_txt(fb, Vector2(sx, sy), stxt, lsize2, scol)
	var tp: Vector2 = _to_px(_train, center, scale)
	last_train_px = tp
	last_train = _train
	last_s = _s
	var fwd := ahead_dir  # screen x: sin(h), screen y: cos(h) (z down, north up)
	var right := Vector2(fwd.y, -fwd.x)
	var tip: Vector2 = tp + fwd * 8.5
	var bl: Vector2 = tp - fwd * 5.0 - right * 4.8
	var br: Vector2 = tp - fwd * 5.0 + right * 4.8
	var tri := PackedVector2Array([tip, br, tp - fwd * 1.5, bl])
	_canvas.draw_colored_polygon(PackedVector2Array([tip + Vector2(1.0, 1.0), br + Vector2(1.0, 1.0), tp - fwd * 1.5 + Vector2(1.0, 1.0), bl + Vector2(1.0, 1.0)]), Color(0.0, 0.0, 0.0, 0.55))
	_canvas.draw_colored_polygon(tri, HUD_AMBER)
	last_draw_us = Time.get_ticks_usec() - t0
