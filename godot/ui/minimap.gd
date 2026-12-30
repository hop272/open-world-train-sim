extends Control
# Follow-train mini map in the Rust Open World look (Rust game, branch main-rc
# at 110c67de: ui/hud.rs MiniMapGeom): bottom right, a header row with
# "ROUTE MAP", "HDG 000 N" and a 24 px compass rose, a route canvas, and a
# footer with the next signal and station. The Rust map showed the whole line;
# this one is a moving window around the train so the line, the train heading
# and the route ahead for the next few km stay readable on any route length.
#
# Modes (F11): off, small, large. Default: small. The map is north-up; the
# train is an amber arrow that turns with the train heading. The line behind
# the train is grey, the route ahead is white, the next station is a pale blue
# diamond and the next signal is a green / amber / red dot. Route points are
# sampled once (~12 m) and the drawn window is sliced with a binary search, so
# one frame costs a few hundred line segments, not the whole route.

const UI = preload("res://ui/ui_theme.gd")

const STATION_COL := Color("b45309")
const SIGNAL_GREEN := Color("166534")

const MODE_NAMES := ["off", "small", "large"]
const MODE_CFG := {
	1: {"map_w": 204.0, "map_h": 126.0, "half_m": 2200.0, "header_h": 22.0, "footer_h": 40.0, "font": 11.0, "label": 10.0},
	2: {"map_w": 380.0, "map_h": 230.0, "half_m": 4200.0, "header_h": 24.0, "footer_h": 46.0, "font": 12.0, "label": 11.0},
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
# Route geometry, sampled once.
var _rs := PackedFloat32Array()
var _rp := PackedVector2Array()
var _total := 1.0
var _stations: Array = []  # [{name, s}]
var _signals: Array = []   # [{s}]
# Per-frame train state.
var _train := Vector2.ZERO
var _heading := 0.0
var _s := 0.0
var _limit_kmh := 0.0
var _next_station: Dictionary = {}
var _next_signal: Dictionary = {}
var _has_train := false
# Probe data for the proof: last draw and tracking values.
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
var _map_origin := Vector2.ZERO


func _ready() -> void:
	mouse_filter = Control.MOUSE_FILTER_IGNORE
	_canvas = Control.new()
	_canvas.name = "MapCanvas"
	_canvas.mouse_filter = Control.MOUSE_FILTER_IGNORE
	_canvas.clip_contents = true
	add_child(_canvas)
	_canvas.draw.connect(_draw_canvas)
	_apply_mode()


func mode_name() -> String:
	return str(MODE_NAMES[clampi(mode, 0, 2)])


# F11: small -> large -> off -> small.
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


# Route geometry: world x/z points, optional path distance for each point.
# Samples the line to about one point per 12 m so the draw is always cheap.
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


# Kept for older proof hooks and callers.
func set_ahead(next_station: Dictionary, next_signal: Dictionary) -> void:
	_next_station = next_station.duplicate() if next_station is Dictionary else {}
	_next_signal = next_signal.duplicate() if next_signal is Dictionary else {}
	_redraw()


func _redraw() -> void:
	queue_redraw()
	if _canvas != null:
		_canvas.queue_redraw()


func _txt(font: Font, pos: Vector2, s: String, fsize: float, col: Color, align: int = HORIZONTAL_ALIGNMENT_LEFT, width: float = -1.0, shadow: bool = true) -> void:
	draw_string(font, pos, s, align, width, int(round(fsize)), col)


func _canvas_txt(font: Font, pos: Vector2, s: String, fsize: float, col: Color, align: int = HORIZONTAL_ALIGNMENT_LEFT, width: float = -1.0) -> void:
	_canvas.draw_string(font, pos, s, align, width, int(round(fsize)), col)


func _dist_text(m: float) -> String:
	if m < 0.0:
		return ""
	if m < 1000.0:
		return "%.0f m" % m
	return "%.1f km" % (m / 1000.0)


func _aspect_col(aspect: String) -> Color:
	if aspect == "Caution":
		return UI.ACCENT
	if aspect == "Red":
		return UI.ERROR
	return SIGNAL_GREEN


# First index with s >= value (binary search over the sampled route).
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


# World offset -> map pixel inside the canvas. North (-z) is up.
func _to_px(world_xz: Vector2, center: Vector2, scale: float) -> Vector2:
	var mw: float = float(_cfg["map_w"])
	var mh: float = float(_cfg["map_h"])
	return Vector2(mw * 0.5, mh * 0.5) + (world_xz - center) * scale


func _draw() -> void:
	var t_parent := Time.get_ticks_usec()
	if mode == 0:
		last_draw_us = 0
		return
	if _canvas == null:
		return
	var fb := UI.body()
	var fd := UI.display(false)
	var mw: float = float(_cfg["map_w"])
	var header_h: float = float(_cfg["header_h"])
	var footer_h: float = float(_cfg["footer_h"])
	var width: float = mw + SIDE_PAD * 2.0
	var height: float = header_h + GAP + float(_cfg["map_h"]) + footer_h
	var fsize: float = float(_cfg["font"])
	var lsize: float = float(_cfg["label"])
	UI.draw_box(self, Rect2(0.0, 0.0, width, height), UI.CARD, UI.RADIUS_LG, UI.BORDER, 1)
	var text_y: float = (header_h - fd.get_height(fsize)) * 0.5 + fd.get_ascent(fsize)
	_txt(fd, Vector2(SIDE_PAD + 2.0, text_y), "Route map", fsize, UI.TEXT)
	var cx: float = width - SIDE_PAD - 14.0
	var cy: float = header_h * 0.5
	draw_arc(Vector2(cx, cy), 10.5, 0.0, TAU, 32, UI.BORDER, 1.0, true)
	var bearing: float = wrapf(PI - _heading, -PI, PI)
	var ndir := Vector2(sin(bearing), -cos(bearing))
	draw_line(Vector2(cx, cy) - ndir * 8.0, Vector2(cx, cy) + ndir * 8.0, UI.ACCENT, 2.0)
	_txt(fb, Vector2(cx - 11.5 + 8.0, cy - 11.0 + fb.get_ascent(8.0)), "N", 8.0, UI.TEXT, HORIZONTAL_ALIGNMENT_LEFT, -1.0, false)
	var bearing_deg: float = fposmod(rad_to_deg(bearing), 360.0)
	var ci: int = int(floor((bearing_deg + 22.5) / 45.0)) % 8
	var hdg_txt := "HDG %03d %s" % [int(round(bearing_deg)) % 360, str(COMPASS_DIRS[ci])]
	var hdg_w: float = UI.tabular(fb).get_string_size(hdg_txt, HORIZONTAL_ALIGNMENT_LEFT, -1, int(round(lsize))).x
	_txt(UI.tabular(fb), Vector2(cx - 12.0 - 6.0 - hdg_w, (header_h - fb.get_height(lsize)) * 0.5 + fb.get_ascent(lsize)), hdg_txt, lsize, UI.MUTED)
	var fy: float = header_h + GAP + float(_cfg["map_h"]) + 4.0 + fb.get_ascent(lsize)
	var sig_txt := "Signal: no signal ahead"
	var sig_col := UI.MUTED
	if not _next_signal.is_empty() and bool(_next_signal.get("known", false)):
		var aspect := str(_next_signal.get("aspect", "Green"))
		sig_txt = "Signal: %s %s" % [aspect, _dist_text(float(_next_signal.get("dist_m", 0.0)))]
		sig_col = _aspect_col(aspect)
	var st_txt := "Next: --"
	if not _next_station.is_empty() and str(_next_station.get("name", "")) != "":
		st_txt = "Next: %s %s" % [_short_name(str(_next_station.get("name", "")), width - SIDE_PAD * 2.0 - 40.0, fb, lsize), _dist_text(float(_next_station.get("dist_m", 0.0)))]
	last_signal_text = sig_txt
	last_station_text = st_txt
	_txt(fb, Vector2(SIDE_PAD + 2.0, fy), sig_txt, lsize, sig_col)
	_txt(fb, Vector2(SIDE_PAD + 2.0, fy + fb.get_height(lsize) + 1.0), st_txt, lsize, UI.TEXT)
	last_draw_us = Time.get_ticks_usec() - t_parent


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
	var fb := UI.body()
	UI.draw_box(_canvas, Rect2(Vector2.ZERO, Vector2(mw, mh)), UI.PAGE, 0, UI.BORDER, 1)
	last_route_points = 0
	last_station_px = Vector2(-1.0, -1.0)
	last_signal_px = Vector2(-1.0, -1.0)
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
	for i in range(i0, i1 + 1):
		var px: Vector2 = _to_px(_rp[i], center, scale)
		if have_prev:
			if float(_rs[i]) >= _s:
				_canvas.draw_line(prev_px, px, UI.TEXT, 2.2, true)
			else:
				_canvas.draw_line(prev_px, px, UI.BORDER_STRONG, 1.4, true)
			last_route_points += 1
		prev_px = px
		have_prev = true
	if not _next_station.is_empty() and _next_station.has("pos") and str(_next_station.get("name", "")) != "":
		var sp: Vector2 = _to_px(_next_station["pos"], center, scale)
		last_station_px = sp
		if sp.x >= 0.0 and sp.x <= mw and sp.y >= 0.0 and sp.y <= mh:
			var r := 4.5
			var diamond := PackedVector2Array([sp + Vector2(0.0, -r), sp + Vector2(r, 0.0), sp + Vector2(0.0, r), sp + Vector2(-r, 0.0)])
			_canvas.draw_colored_polygon(diamond, STATION_COL)
			var lsize: float = float(_cfg["label"])
			var label: String = _short_name(str(_next_station.get("name", "")), mw * 0.55, fb, lsize)
			var lx: float = clampf(sp.x + 7.0, 2.0, mw - fb.get_string_size(label, HORIZONTAL_ALIGNMENT_LEFT, -1, int(round(lsize))).x - 4.0)
			var ly: float = clampf(sp.y + fb.get_ascent(lsize), fb.get_ascent(lsize) + 1.0, mh - 3.0)
			_canvas_txt(fb, Vector2(lx, ly), label, lsize, UI.TEXT)
	if not _next_signal.is_empty() and bool(_next_signal.get("known", false)) and _next_signal.has("pos"):
		var gp: Vector2 = _to_px(_next_signal["pos"], center, scale)
		last_signal_px = gp
		if gp.x >= 0.0 and gp.x <= mw and gp.y >= 0.0 and gp.y <= mh:
			var aspect := str(_next_signal.get("aspect", "Green"))
			var scol := _aspect_col(aspect)
			_canvas.draw_circle(gp, 5.0, UI.CARD)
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
	var fwd := ahead_dir
	var right := Vector2(fwd.y, -fwd.x)
	var tip: Vector2 = tp + fwd * 8.5
	var bl: Vector2 = tp - fwd * 5.0 - right * 4.8
	var br: Vector2 = tp - fwd * 5.0 + right * 4.8
	var tri := PackedVector2Array([tip, br, tp - fwd * 1.5, bl])
	_canvas.draw_colored_polygon(tri, UI.ACCENT)
	last_draw_us = Time.get_ticks_usec() - t0
