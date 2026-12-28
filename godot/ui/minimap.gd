extends Control
# Route mini map and compass, ported 1:1 from the Rust Open World mode HUD
# (Rust game, branch main-rc at 110c67de: ui/hud.rs MiniMapGeom, setup_hud,
# update_hud).
#
# Bottom right, 196 px wide, no panel: a header row with "ROUTE MAP" (11 px
# white), "HDG 000 N" (11 px dim) and a 24 px compass rose, then a 180 x 112
# canvas with the route line (2.8 px black underlay, 1.4 px white line) drawn
# from 160 samples of the real track and an amber 7 px dot for the train.

const FONT_REGULAR := "res://ui/fonts/LiberationSans-Regular.ttf"
const FONT_BOLD := "res://ui/fonts/LiberationSans-Bold.ttf"

const HUD_TEXT := Color(1.0, 1.0, 1.0)
const HUD_DIM := Color(0.82, 0.82, 0.82)
const HUD_AMBER := Color(1.0, 0.72, 0.20)
const SHADOW := Color(0.0, 0.0, 0.0, 0.85)

const MAP_W := 180.0
const MAP_H := 112.0
const HEADER_H := 24.0
const GAP := 4.0
const WIDTH := 196.0
const HEIGHT := HEADER_H + GAP + MAP_H
const SAMPLES := 160
const COMPASS_DIRS := ["N", "NE", "E", "SE", "S", "SW", "W", "NW"]

var _pts := PackedVector2Array()
var _total := 1.0
var _train := Vector2.ZERO
var _heading := 0.0
var _bearing := 0.0
var _regular: Font = null
var _bold: Font = null
# projection
var _min_x := 0.0
var _max_x := 1.0
var _min_z := 0.0
var _max_z := 1.0
var _scale := 1.0
var _off_x := 6.0
var _off_y := 6.0
var _route_px := PackedVector2Array()


func _ready() -> void:
	mouse_filter = Control.MOUSE_FILTER_IGNORE
	anchor_left = 1.0
	anchor_right = 1.0
	anchor_top = 1.0
	anchor_bottom = 1.0
	offset_left = -(12.0 + WIDTH)
	offset_right = -12.0
	offset_top = -(12.0 + HEIGHT)
	offset_bottom = -12.0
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


# Route geometry: the full driven line as world x/z points.
func set_route(points: PackedVector2Array, _limits = null, total_len: float = 0.0) -> void:
	_pts = points
	if total_len > 0.0:
		_total = total_len
	_rebuild()
	queue_redraw()


func set_train(pos_xz: Vector2, heading: float, _s: float = 0.0, _limit_kmh: float = 0.0) -> void:
	_train = pos_xz
	_heading = heading
	_bearing = wrapf(PI - heading, -PI, PI)  # bearing clockwise from north
	queue_redraw()


# MiniMapGeom::from_track: bounds and scale from 160 samples of the track.
func _rebuild() -> void:
	_route_px = PackedVector2Array()
	if _pts.size() < 2:
		return
	var mx := INF
	var mxx := -INF
	var mz := INF
	var mxz := -INF
	var samples: Array = []
	for i in range(SAMPLES + 1):
		var p: Vector2 = _pts[int(round(float(i) / float(SAMPLES) * float(_pts.size() - 1)))]
		samples.append(p)
		mx = minf(mx, p.x)
		mxx = maxf(mxx, p.x)
		mz = minf(mz, p.y)
		mxz = maxf(mxz, p.y)
	if not is_finite(mx) or not is_finite(mz):
		mx = 0.0
		mxx = 1.0
		mz = 0.0
		mxz = 1.0
	var pad := 6.0
	var dx: float = maxf(mxx - mx, 1.0)
	var dz: float = maxf(mxz - mz, 1.0)
	_min_x = mx
	_max_x = mxx
	_min_z = mz
	_max_z = mxz
	_scale = minf((MAP_W - pad * 2.0) / dx, (MAP_H - pad * 2.0) / dz)
	_off_x = (MAP_W - dx * _scale) * 0.5
	_off_y = (MAP_H - dz * _scale) * 0.5
	for p in samples:
		_route_px.append(_project(p.x, p.y))


# Godot world x/z to map pixels: east right, north up.
func _project(x: float, z: float) -> Vector2:
	return Vector2(_off_x + (x - _min_x) * _scale, _off_y + (_max_z - z) * _scale)


func _txt(font: Font, pos: Vector2, s: String, fsize: float, col: Color, align: int = HORIZONTAL_ALIGNMENT_LEFT, width: float = -1.0, shadow: bool = true) -> void:
	if shadow:
		draw_string(font, pos + Vector2(1.0, 1.0), s, align, width, int(round(fsize)), SHADOW)
	draw_string(font, pos, s, align, width, int(round(fsize)), col)


func _draw() -> void:
	var fr := _f(false)
	if fr == null:
		return
	# ---- header row ----
	var text_y: float = (HEADER_H - fr.get_height(11.0)) * 0.5 + fr.get_ascent(11.0)
	_txt(fr, Vector2(0.0, text_y), "ROUTE MAP", 11.0, HUD_TEXT)
	# Compass rose: 24 px circle at the right end of the header.
	var cx: float = WIDTH - 12.0
	var cy: float = HEADER_H * 0.5
	draw_arc(Vector2(cx, cy), 11.5, 0.0, TAU, 32, Color(0.82, 0.82, 0.82, 0.55), 1.0, true)
	# Amber needle, rotated with the heading (0 = north, clockwise).
	var ndir := Vector2(sin(_bearing), -cos(_bearing))
	draw_line(Vector2(cx, cy) - ndir * 9.0, Vector2(cx, cy) + ndir * 9.0, HUD_AMBER, 2.0)
	_txt(fr, Vector2(cx - 11.5 + 9.0, cy - 12.0 + fr.get_ascent(7.0)), "N", 7.0, HUD_TEXT, HORIZONTAL_ALIGNMENT_LEFT, -1.0, false)
	# Heading text right-aligned before the rose.
	var bearing_deg: float = fposmod(rad_to_deg(_bearing), 360.0)
	var ci: int = int(floor((bearing_deg + 22.5) / 45.0)) % 8
	var hdg_txt := "HDG %03d %s" % [int(round(bearing_deg)) % 360, str(COMPASS_DIRS[ci])]
	var hdg_w: float = fr.get_string_size(hdg_txt, HORIZONTAL_ALIGNMENT_LEFT, -1, 11).x
	_txt(fr, Vector2(cx - 12.0 - 6.0 - hdg_w, text_y), hdg_txt, 11.0, HUD_DIM)

	# ---- map canvas 180 x 112 ----
	var ox: float = WIDTH - MAP_W
	var oy: float = HEADER_H + GAP
	if _route_px.size() >= 2:
		for i in range(_route_px.size() - 1):
			var a: Vector2 = _route_px[i] + Vector2(ox, oy)
			var b: Vector2 = _route_px[i + 1] + Vector2(ox, oy)
			if a.distance_to(b) < 0.2:
				continue
			draw_line(a, b, Color(0.0, 0.0, 0.0, 0.45), 2.8, true)
			draw_line(a, b, Color(0.95, 0.95, 0.95, 0.9), 1.4, true)
		# Train marker: 7 px amber dot.
		var tp: Vector2 = _project(_train.x, _train.y) + Vector2(ox, oy)
		draw_circle(tp, 3.5, HUD_AMBER)
