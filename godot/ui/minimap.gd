extends Control
# Track minimap: the whole line with speed-limit colours and a marker that
# follows the train.

var _pts := PackedVector2Array()
var _lim := PackedFloat32Array()
var _total := 1.0
var _train := Vector2.ZERO
var _heading := 0.0
var _s := 0.0
var _lim_now := 0.0
var _font: Font
var _k := 1.0
var _cx := 0.0
var _cy := 0.0
var _mid := Vector2.ZERO
var _inner := Rect2()


func _ready() -> void:
	mouse_filter = Control.MOUSE_FILTER_IGNORE
	anchor_left = 1.0
	anchor_right = 1.0
	anchor_top = 0.0
	anchor_bottom = 0.0
	offset_left = -246.0
	offset_right = -16.0
	offset_top = 16.0
	offset_bottom = 286.0


func set_route(points: PackedVector2Array, limits: PackedFloat32Array, total_len: float) -> void:
	_pts = points
	_lim = limits
	_total = maxf(1.0, total_len)
	_fit()
	queue_redraw()


func _fit() -> void:
	_inner = Rect2(32.0, 22.0, 200.0, 212.0)
	if _pts.size() < 2:
		return
	var lo := _pts[0]
	var hi := _pts[0]
	for p in _pts:
		lo = Vector2(minf(lo.x, p.x), minf(lo.y, p.y))
		hi = Vector2(maxf(hi.x, p.x), maxf(hi.y, p.y))
	_mid = (lo + hi) * 0.5
	var span := hi - lo
	_k = minf(_inner.size.x / maxf(1.0, span.x), _inner.size.y / maxf(1.0, span.y))
	_cx = _inner.position.x + _inner.size.x * 0.5
	_cy = _inner.position.y + _inner.size.y * 0.5


func set_train(pos_xz: Vector2, heading: float, s: float, limit_kmh: float) -> void:
	_train = pos_xz
	_heading = heading
	_s = s
	_lim_now = limit_kmh
	queue_redraw()


func _map(p: Vector2) -> Vector2:
	return Vector2(_cx + (p.x - _mid.x) * _k, _cy - (p.y - _mid.y) * _k)


func _limit_colour(l: float) -> Color:
	if l >= 190.0:
		return Color(0.55, 0.78, 1.0, 1.0)
	if l >= 150.0:
		return Color(0.50, 0.90, 0.60, 1.0)
	if l >= 95.0:
		return Color(1.0, 0.76, 0.30, 1.0)
	return Color(1.0, 0.40, 0.36, 1.0)


func _draw() -> void:
	if _font == null:
		_font = get_theme_default_font()
	if _font == null:
		return
	var w: float = size.x
	var h: float = size.y
	draw_rect(Rect2(0, 0, w, h), Color(0.02, 0.03, 0.05, 0.76), true)
	draw_rect(Rect2(0, 0, w, h), Color(1, 1, 1, 0.16), false, 1.0)
	draw_string(_font, Vector2(12, 18), "TRACK MAP", HORIZONTAL_ALIGNMENT_LEFT, -1, 11, Color(0.66, 0.71, 0.78, 1.0))
	# North arrow
	draw_line(Vector2(w - 20, 22), Vector2(w - 20, 8), Color(0.66, 0.71, 0.78, 0.9), 1.5, true)
	draw_colored_polygon(PackedVector2Array([Vector2(w - 20, 6), Vector2(w - 23, 12), Vector2(w - 17, 12)]), Color(0.9, 0.92, 0.96, 0.9))
	draw_string(_font, Vector2(w - 27, 32), "N", HORIZONTAL_ALIGNMENT_LEFT, -1, 10, Color(0.66, 0.71, 0.78, 0.9))

	if _pts.size() >= 2:
		for i in range(_pts.size() - 1):
			var a: Vector2 = _map(_pts[i])
			var b: Vector2 = _map(_pts[i + 1])
			var l: float = _lim[i + 1] if i + 1 < _lim.size() else 160.0
			draw_line(a, b, _limit_colour(l), 2.6, true)
		# Start and end marks
		var p0: Vector2 = _map(_pts[0])
		var p1: Vector2 = _map(_pts[_pts.size() - 1])
		draw_circle(p0, 3.5, Color(0.93, 0.95, 0.97, 1.0))
		draw_circle(p1, 3.5, Color(1.0, 0.45, 0.40, 1.0))
		# Train marker: a triangle pointing along the heading.
		var tp: Vector2 = _map(_train)
		var dir := Vector2(sin(_heading), -cos(_heading))
		var perp := Vector2(-dir.y, dir.x)
		var glow := Color(1.0, 0.86, 0.35, 1.0)
		draw_circle(tp, 7.5, Color(1.0, 0.86, 0.35, 0.22))
		var tri := PackedVector2Array([tp + dir * 8.5, tp - dir * 4.5 + perp * 5.0, tp - dir * 4.5 - perp * 5.0])
		draw_colored_polygon(tri, glow)
		draw_polyline(PackedVector2Array([tri[0], tri[1], tri[2], tri[0]]), Color(0.1, 0.1, 0.1, 0.9), 1.2, true)

	# Readouts under the map
	var s_txt: String = "%.1f / %.1f km    LIM %d" % [_s / 1000.0, _total / 1000.0, roundi(_lim_now)]
	draw_string(_font, Vector2(12, h - 12), s_txt, HORIZONTAL_ALIGNMENT_LEFT, w - 24.0, 12, Color(0.88, 0.91, 0.95, 1.0))
