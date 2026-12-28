extends Control
# Open World launcher (start menu). Same layout and colours as the Rust game's
# Open World screen: top bar, map on the left, route / start points / route
# preview / train / START DRIVING panel on the right.
#
# Pick a train (the five built-in trains) and a start point (real lines from
# the Open World map or the built-in routes), then press START DRIVING. The
# host listens for `start_requested(train_index, point_id)` and builds the
# session (see godot/trains/scripts/track_source.gd and proof/main.gd).
#
# Signals: start_requested(train_index: int, point_id: String), back_requested
# API:     setup(core, points, route_points), select_train(i), select_point(i),
#          set_route_points(id, geometry), can_start(), press_start(),
#          get_selected_train(), get_selected_point()

signal start_requested(train_index: int, point_id: String)
signal back_requested

const C_BG := Color(0.047, 0.078, 0.110, 1.0)
const C_PANEL := Color(0.075, 0.114, 0.152, 1.0)
const C_PANEL_LINE := Color(0.165, 0.235, 0.300, 1.0)
const C_TOP := Color(0.063, 0.100, 0.137, 1.0)
const C_FIELD := Color(0.035, 0.063, 0.090, 1.0)
const C_BTN := Color(0.118, 0.180, 0.235, 1.0)
const C_BTN_ACTIVE := Color(0.090, 0.420, 0.620, 1.0)
const C_BTN_START := Color(0.110, 0.560, 0.330, 1.0)
const C_BTN_OFF := Color(0.130, 0.160, 0.190, 1.0)
const C_TEXT := Color(0.902, 0.933, 0.961, 1.0)
const C_DIM := Color(0.560, 0.640, 0.720, 1.0)
const C_GOOD := Color(0.420, 0.900, 0.600, 1.0)
const C_WARN := Color(1.0, 0.760, 0.360, 1.0)
const C_ERROR := Color(1.0, 0.440, 0.400, 1.0)

var _bold: Font = null
var _regular: Font = null
var _core = null
var _trains: Array = []
var _points: Array = []
var _route_points := {}
var _train_idx := 1
var _point_idx := 0
var _status := ""
var _hover := ""
var _buttons: Array = []
var _map_rect := Rect2()
var _panel_rect := Rect2()
var _pan := Vector2.ZERO
var _zoom := 1.0
var _dragging := false
var _drag_last := Vector2.ZERO


func _ready() -> void:
	set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	mouse_filter = Control.MOUSE_FILTER_STOP
	_bold = _load_font("res://ui/fonts/LiberationSans-Bold.ttf")
	_regular = _load_font("res://ui/fonts/LiberationSans-Regular.ttf")
	if _core == null and ClassDB.class_exists("TrainCore"):
		_core = ClassDB.instantiate("TrainCore")
		_load_catalog()
	queue_redraw()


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


func _load_catalog() -> void:
	_trains.clear()
	if _core == null:
		return
	var n: int = _core.train_count()
	for i in range(n):
		_trains.append(_core.train_info(i))


# Hand over the train catalog and the start points. route_points maps a point
# id to {"points": PackedVector2Array, "limits": PackedFloat32Array} for the
# map preview; real lines fill this in after the world core loads.
func setup(core_obj, points: Array, route_points: Dictionary = {}) -> void:
	_core = core_obj
	_load_catalog()
	_points = points
	_route_points = route_points
	_train_idx = clampi(_train_idx, 0, maxi(0, _trains.size() - 1))
	_point_idx = clampi(_point_idx, 0, maxi(0, _points.size() - 1))
	_status = ""
	queue_redraw()


func set_route_points(point_id: String, geometry) -> void:
	_route_points[point_id] = geometry
	queue_redraw()


func select_train(i: int) -> void:
	if _trains.is_empty():
		return
	_train_idx = posmod(i, _trains.size())
	_status = ""
	queue_redraw()


func select_point(i: int) -> void:
	if _points.is_empty():
		return
	_point_idx = posmod(i, _points.size())
	_pan = Vector2.ZERO
	_zoom = 1.0
	_status = ""
	queue_redraw()


func get_selected_train() -> int:
	return _train_idx


func get_selected_point() -> Dictionary:
	if _point_idx >= 0 and _point_idx < _points.size():
		return _points[_point_idx]
	return {}


func can_start() -> bool:
	return _core != null and not _trains.is_empty() and not _points.is_empty()


# Same as pressing the START DRIVING button.
func press_start() -> bool:
	if not can_start():
		_status = "Pick a train and a start point first."
		queue_redraw()
		return false
	var pt := get_selected_point()
	_status = ""
	emit_signal("start_requested", _train_idx, str(pt.get("id", "")))
	return true


# ------------------------------------------------------------- input -------
func _hit(pos: Vector2) -> Dictionary:
	for i in range(_buttons.size() - 1, -1, -1):
		var b: Dictionary = _buttons[i]
		if (b["rect"] as Rect2).has_point(pos):
			return b
	return {}


func _trigger(id: String, data) -> void:
	match id:
		"back":
			emit_signal("back_requested")
		"zoom_in":
			_zoom = clampf(_zoom * 1.25, 0.5, 4.0)
			queue_redraw()
		"zoom_out":
			_zoom = clampf(_zoom / 1.25, 0.5, 4.0)
			queue_redraw()
		"point":
			select_point(int(data))
		"train":
			select_train(int(data))
		"start":
			press_start()


func _gui_input(event: InputEvent) -> void:
	if event is InputEventMouseMotion:
		var mm: InputEventMouseMotion = event
		if _dragging:
			_pan += mm.position - _drag_last
			_drag_last = mm.position
			queue_redraw()
		var h := _hit(mm.position)
		var hid: String = str(h.get("id", ""))
		if hid != _hover:
			_hover = hid
			queue_redraw()
	elif event is InputEventMouseButton:
		var mb: InputEventMouseButton = event
		if mb.button_index == MOUSE_BUTTON_WHEEL_UP and mb.pressed and _map_rect.has_point(mb.position):
			_zoom = clampf(_zoom * 1.15, 0.5, 4.0)
			queue_redraw()
		elif mb.button_index == MOUSE_BUTTON_WHEEL_DOWN and mb.pressed and _map_rect.has_point(mb.position):
			_zoom = clampf(_zoom / 1.15, 0.5, 4.0)
			queue_redraw()
		elif mb.button_index == MOUSE_BUTTON_LEFT:
			if mb.pressed:
				var b := _hit(mb.position)
				if not b.is_empty():
					_trigger(str(b["id"]), b.get("data", null))
				elif _map_rect.has_point(mb.position):
					_dragging = true
					_drag_last = mb.position
			else:
				_dragging = false


func _unhandled_key_input(event: InputEvent) -> void:
	if not visible or not (event is InputEventKey):
		return
	var k: InputEventKey = event
	if not k.pressed or k.echo:
		return
	match k.keycode:
		KEY_UP, KEY_W:
			select_train(_train_idx - 1)
		KEY_DOWN, KEY_S:
			select_train(_train_idx + 1)
		KEY_LEFT, KEY_A:
			select_point(_point_idx - 1)
		KEY_RIGHT, KEY_D:
			select_point(_point_idx + 1)
		KEY_ENTER, KEY_KP_ENTER:
			if press_start():
				get_viewport().set_input_as_handled()
		KEY_ESCAPE:
			emit_signal("back_requested")
		KEY_1, KEY_2, KEY_3, KEY_4, KEY_5:
			select_train(k.keycode - KEY_1)


# ------------------------------------------------------------- drawing -----
func _limit_colour(l: float) -> Color:
	if l >= 190.0:
		return Color(0.55, 0.78, 1.0, 1.0)
	if l >= 150.0:
		return Color(0.50, 0.90, 0.60, 1.0)
	if l >= 95.0:
		return Color(1.0, 0.76, 0.30, 1.0)
	return Color(1.0, 0.40, 0.36, 1.0)


func _truncate(text: String, max_chars: int) -> String:
	if text.length() <= max_chars:
		return text
	return text.substr(0, max_chars - 1) + "…"


func _add_button(id: String, rect: Rect2, label: String, style: Color, bold: bool, fsize: float, data = null, label_col: Color = C_TEXT) -> void:
	var hovered: bool = _hover == id
	var col: Color = style.lightened(0.14) if hovered else style
	draw_rect(rect, col, true)
	draw_rect(rect, Color(1, 1, 1, 0.16 if hovered else 0.10), false, 1.0)
	var font := _f(bold)
	draw_string(font, Vector2(rect.position.x, rect.position.y + rect.size.y * 0.5 + fsize * 0.36), label, HORIZONTAL_ALIGNMENT_CENTER, rect.size.x, int(fsize), label_col)
	_buttons.append({"id": id, "rect": rect, "data": data})


func _caption(font: Font, x: float, y: float, text: String) -> float:
	draw_string(font, Vector2(x, y + 10.0), text, HORIZONTAL_ALIGNMENT_LEFT, -1, 11, C_DIM)
	return y + 16.0


func _line(font: Font, x: float, y: float, text: String, fsize: int, col: Color, width: float = -1.0) -> float:
	draw_string(font, Vector2(x, y + fsize), text, HORIZONTAL_ALIGNMENT_LEFT, width, fsize, col)
	return y + fsize + 3.0


func _wrap(font: Font, x: float, y: float, text: String, fsize: int, col: Color, width: float, max_lines: int = 3) -> float:
	if text == "":
		return y
	var sz: Vector2 = font.get_multiline_string_size(text, HORIZONTAL_ALIGNMENT_LEFT, width, fsize, max_lines)
	draw_multiline_string(font, Vector2(x, y + fsize), text, HORIZONTAL_ALIGNMENT_LEFT, width, fsize, max_lines, col)
	return y + sz.y + 4.0


func _button_row(x: float, y: float, width: float, items: Array, fsize: float, height: float) -> float:
	# items: [{id, label, action, data, selected}]
	var cx := x
	var cy := y
	for it in items:
		var label: String = str(it["label"])
		var selected: bool = bool(it.get("selected", false))
		var font := _f(selected)
		var bw: float = minf(width, font.get_string_size(label, HORIZONTAL_ALIGNMENT_LEFT, -1, int(fsize)).x + 22.0)
		if cx > x and cx + bw > x + width + 0.5:
			cx = x
			cy += height + 4.0
		var rect := Rect2(cx, cy, bw, height)
		var bid: String = str(it["action"]) + ":" + str(it["data"])
		_add_button(bid, rect, label, C_BTN_ACTIVE if selected else C_BTN, selected, fsize, it["data"])
		cx += bw + 5.0
	return cy + height + 4.0


func _draw() -> void:
	var w: float = size.x
	var h: float = size.y
	if w < 100.0 or h < 100.0:
		w = 1280.0
		h = 720.0
	_buttons.clear()
	var fb := _f(true)
	var fr := _f(false)

	draw_rect(Rect2(0, 0, w, h), C_BG, true)

	# ---- top bar ----
	draw_rect(Rect2(0, 0, w, 40.0), C_TOP, true)
	draw_line(Vector2(0, 40.0), Vector2(w, 40.0), C_PANEL_LINE, 1.0)
	draw_string(fb, Vector2(12, 26), "OPEN WORLD MODE", HORIZONTAL_ALIGNMENT_LEFT, -1, 16, C_TEXT)
	var tw: float = fb.get_string_size("OPEN WORLD MODE", HORIZONTAL_ALIGNMENT_LEFT, -1, 16).x
	draw_string(fr, Vector2(12 + tw + 14, 25), "Real map · real railway · five British trains · pick a train and a start point, then drive", HORIZONTAL_ALIGNMENT_LEFT, maxf(10.0, w - 12 - tw - 14 - 150), 11, C_DIM)
	_add_button("back", Rect2(w - 128, 7, 118, 26), "Back to Menu", C_BTN, false, 12.0)

	# ---- body rects ----
	var body_top := 48.0
	var body_h: float = maxf(100.0, h - body_top - 8.0)
	var panel_w := 398.0
	_map_rect = Rect2(8.0, body_top, maxf(100.0, w - 16.0 - panel_w - 8.0), body_h)
	_panel_rect = Rect2(_map_rect.end.x + 8.0, body_top, panel_w, body_h)

	_draw_map(fr, fb)
	_draw_panel(fr, fb)


func _draw_map(fr: Font, fb: Font) -> void:
	var m := _map_rect
	draw_rect(m, Color(0.036, 0.060, 0.086, 1.0), true)
	# Graticule
	var step: float = 64.0 * clampf(_zoom, 0.5, 2.5)
	var ox: float = fposmod(_pan.x, step)
	var oy: float = fposmod(_pan.y, step)
	var gx: float = m.position.x + ox
	while gx < m.end.x:
		draw_line(Vector2(gx, m.position.y + 1.0), Vector2(gx, m.end.y - 1.0), Color(0.10, 0.16, 0.21, 0.8), 1.0)
		gx += step
	var gy: float = m.position.y + oy
	while gy < m.end.y:
		draw_line(Vector2(m.position.x + 1.0, gy), Vector2(m.end.x - 1.0, gy), Color(0.10, 0.16, 0.21, 0.8), 1.0)
		gy += step

	var pt := get_selected_point()
	var pid: String = str(pt.get("id", ""))
	var geo = _route_points.get(pid, null)
	var pts: PackedVector2Array = PackedVector2Array()
	var lims: PackedFloat32Array = PackedFloat32Array()
	if geo is Dictionary:
		var gd: Dictionary = geo
		pts = gd.get("points", PackedVector2Array())
		lims = gd.get("limits", PackedFloat32Array())
	elif geo is PackedVector2Array:
		pts = geo
	var inner: Rect2 = m.grow(-26.0)
	if pts.size() >= 2:
		var lo: Vector2 = pts[0]
		var hi: Vector2 = pts[0]
		for p in pts:
			lo = Vector2(minf(lo.x, p.x), minf(lo.y, p.y))
			hi = Vector2(maxf(hi.x, p.x), maxf(hi.y, p.y))
		var span: Vector2 = Vector2(maxf(hi.x - lo.x, 1.0), maxf(hi.y - lo.y, 1.0))
		var k: float = minf(inner.size.x / span.x, inner.size.y / span.y) * _zoom
		var mid: Vector2 = (lo + hi) * 0.5
		var ctr: Vector2 = inner.get_center() + _pan
		for i in range(pts.size() - 1):
			var a := Vector2(ctr.x + (pts[i].x - mid.x) * k, ctr.y - (pts[i].y - mid.y) * k)
			var b := Vector2(ctr.x + (pts[i + 1].x - mid.x) * k, ctr.y - (pts[i + 1].y - mid.y) * k)
			var col := _limit_colour(lims[i + 1] if i + 1 < lims.size() else 160.0)
			draw_line(a, b, Color(0.02, 0.03, 0.05, 0.92), 5.5, true)
			draw_line(a, b, col, 2.8, true)
		var p0 := Vector2(ctr.x + (pts[0].x - mid.x) * k, ctr.y - (pts[0].y - mid.y) * k)
		var p1 := Vector2(ctr.x + (pts[pts.size() - 1].x - mid.x) * k, ctr.y - (pts[pts.size() - 1].y - mid.y) * k)
		draw_circle(p0, 5.0, C_TEXT)
		draw_circle(p1, 5.0, C_ERROR)
	else:
		# Real line without cached geometry yet: show the pin and its place.
		var c: Vector2 = m.get_center() + _pan
		draw_circle(c, 30.0, Color(C_WARN.r, C_WARN.g, C_WARN.b, 0.10))
		draw_circle(c, 15.0, Color(C_WARN.r, C_WARN.g, C_WARN.b, 0.22))
		draw_circle(c, 8.0, C_WARN)
		draw_circle(c, 3.5, C_BG)
		draw_string(fb, Vector2(c.x - 240.0, c.y + 42.0), str(pt.get("start_name", "")).to_upper(), HORIZONTAL_ALIGNMENT_CENTER, 480.0, 15, C_TEXT)
		var lat: float = float(pt.get("lat", 0.0))
		var lon: float = float(pt.get("lon", 0.0))
		var where := "%.4f° %s, %.4f° %s" % [absf(lat), "N" if lat >= 0.0 else "S", absf(lon), "E" if lon >= 0.0 else "W"]
		draw_string(fr, Vector2(c.x - 240.0, c.y + 62.0), where + "  ·  real line, OpenStreetMap + Copernicus DEM", HORIZONTAL_ALIGNMENT_CENTER, 480.0, 11, C_DIM)
		draw_string(fr, Vector2(c.x - 240.0, c.y + 80.0), "The track is built from the map cache when you press START DRIVING.", HORIZONTAL_ALIGNMENT_CENTER, 480.0, 10.5, C_DIM)

	# Zoom buttons, top right of the map
	_add_button("zoom_in", Rect2(m.end.x - 38.0, m.position.y + 8.0, 30.0, 28.0), "+", C_BTN, true, 16.0)
	_add_button("zoom_out", Rect2(m.end.x - 38.0, m.position.y + 40.0, 30.0, 28.0), "–", C_BTN, true, 16.0)

	# Caption bottom left
	var cap := "Drag to pan · wheel to zoom · pick a start point and a train, then press START DRIVING"
	var capw: float = fr.get_string_size(cap, HORIZONTAL_ALIGNMENT_LEFT, -1, 10).x + 16.0
	draw_rect(Rect2(m.position.x + 10.0, m.end.y - 32.0, capw, 22.0), Color(0.02, 0.04, 0.06, 0.72), true)
	draw_string(fr, Vector2(m.position.x + 18.0, m.end.y - 17.0), cap, HORIZONTAL_ALIGNMENT_LEFT, -1, 10, Color(0.85, 0.90, 0.95, 1.0))

	# Map legend top left
	var lx := m.position.x + 12.0
	var ly := m.position.y + 22.0
	draw_string(fb, Vector2(lx, ly), "ROUTE MAP", HORIZONTAL_ALIGNMENT_LEFT, -1, 11, C_DIM)
	draw_line(Vector2(lx, ly + 12.0), Vector2(lx + 22.0, ly + 12.0), Color(0.55, 0.78, 1.0), 2.8, true)
	draw_string(fr, Vector2(lx + 28.0, ly + 16.0), "190+ km/h", HORIZONTAL_ALIGNMENT_LEFT, -1, 10, C_DIM)
	draw_line(Vector2(lx, ly + 26.0), Vector2(lx + 22.0, ly + 26.0), Color(1.0, 0.76, 0.30), 2.8, true)
	draw_string(fr, Vector2(lx + 28.0, ly + 30.0), "95–150 km/h", HORIZONTAL_ALIGNMENT_LEFT, -1, 10, C_DIM)
	draw_line(Vector2(lx, ly + 40.0), Vector2(lx + 22.0, ly + 40.0), Color(1.0, 0.40, 0.36), 2.8, true)
	draw_string(fr, Vector2(lx + 28.0, ly + 44.0), "below 95 km/h", HORIZONTAL_ALIGNMENT_LEFT, -1, 10, C_DIM)

	draw_rect(m, C_PANEL_LINE, false, 1.0)


func _draw_panel(fr: Font, fb: Font) -> void:
	var p := _panel_rect
	draw_rect(p, C_PANEL, true)
	draw_rect(p, C_PANEL_LINE, false, 1.0)
	var x: float = p.position.x + 10.0
	var iw: float = p.size.x - 20.0
	var y: float = p.position.y + 10.0
	var pt := get_selected_point()

	# ---- ROUTE ----
	y = _caption(fr, x, y, "ROUTE")
	var start_name: String = str(pt.get("start_name", "—"))
	var end_name: String = str(pt.get("end_name", "—"))
	draw_string(fb, Vector2(x, y + 13.0), "Start", HORIZONTAL_ALIGNMENT_LEFT, 46.0, 12, C_DIM)
	draw_string(fr, Vector2(x + 48.0, y + 13.0), start_name, HORIZONTAL_ALIGNMENT_LEFT, iw - 48.0, 12, C_TEXT)
	y += 17.0
	draw_string(fb, Vector2(x, y + 13.0), "End", HORIZONTAL_ALIGNMENT_LEFT, 46.0, 12, C_DIM)
	draw_string(fr, Vector2(x + 48.0, y + 13.0), end_name, HORIZONTAL_ALIGNMENT_LEFT, iw - 48.0, 12, C_TEXT)
	y += 19.0
	y = _wrap(fr, x, y, str(pt.get("description", "")), 10.5, C_DIM, iw, 2)
	if bool(pt.get("real", false)):
		y = _line(fr, x, y, "Real line · shortcut pin selected from the Open World launcher", 10.5, C_WARN, iw)
	else:
		y = _line(fr, x, y, "Built-in line · works offline, no map cache needed", 10.5, C_WARN, iw)
	y += 4.0

	# ---- START POINTS ----
	y = _caption(fr, x, y, "START POINTS")
	var pitems: Array = []
	for i in range(_points.size()):
		var q: Dictionary = _points[i]
		var nm: String = str(q.get("name", ""))
		if not bool(q.get("real", false)):
			nm += " (built-in)"
		pitems.append({"id": "p%d" % i, "label": _truncate(nm, 40), "action": "point", "data": i, "selected": i == _point_idx})
	y = _button_row(x, y, iw, pitems, 11.0, 23.0)
	y += 3.0

	# ---- ROUTE PREVIEW ----
	y = _caption(fr, x, y, "ROUTE PREVIEW")
	var tr: Dictionary = _trains[_train_idx] if _train_idx < _trains.size() else {}
	var tname: String = str(tr.get("name", "—"))
	var tnum: String = str(tr.get("number", ""))
	var tmax: float = float(tr.get("max_speed_kmh", 160.0))
	var lim: float = float(pt.get("limit_kmh", 160.0))
	var km: float = float(pt.get("length_km", 0.0))
	y = _line(fr, x, y, "%s · about %.1f km · line limit %d km/h" % [str(pt.get("name", "")), km, roundi(lim)], 11, C_TEXT, iw)
	y = _line(fr, x, y, "Train: %s · max %d km/h · limit assist on" % [tname, roundi(tmax)], 11, C_DIM, iw)
	y += 5.0

	# ---- TRAIN ----
	y = _caption(fr, x, y, "TRAIN")
	var titems: Array = []
	for i in range(_trains.size()):
		var t: Dictionary = _trains[i]
		titems.append({"id": "t%d" % i, "label": _truncate(str(t.get("name", "")), 26), "action": "train", "data": i, "selected": i == _train_idx})
	y = _button_row(x, y, iw, titems, 11.0, 23.0)
	y += 2.0
	y = _wrap(fr, x, y, str(tr.get("description", "")), 11, C_DIM, iw, 3)
	var mass_t: float = float(tr.get("mass_kg", 0.0)) / 1000.0
	y = _line(fr, x, y, "Power %d kW · Tractive %.0f kN · Mass %.1f t · Max %d km/h" % [roundi(float(tr.get("power_kw", 0.0))), float(tr.get("max_tractive_kn", 0.0)), mass_t, roundi(tmax)], 10.5, C_TEXT, iw)
	y += 8.0

	# ---- START DRIVING ----
	var ready := can_start()
	var start_rect := Rect2(x, y, iw, 34.0)
	_add_button("start", start_rect, "START DRIVING", C_BTN_START if ready else C_BTN_OFF, true, 14.5, null, C_TEXT if ready else C_DIM)
	y += 40.0
	if _status != "":
		draw_string(fr, Vector2(x, y + 11.0), _status, HORIZONTAL_ALIGNMENT_LEFT, iw, 10.5, C_ERROR)
	elif ready and not pt.is_empty():
		draw_string(fr, Vector2(x, y + 11.0), "Ready: %s on %s" % [tname, str(pt.get("name", ""))], HORIZONTAL_ALIGNMENT_LEFT, iw, 10.5, C_GOOD)

	# ---- credits (anchored to the bottom) ----
	var credits := [
		"Map data © OpenStreetMap contributors, ODbL 1.0  ·  Basemap: Natural Earth",
		"Elevation: Copernicus DEM GLO-30 © DLR e.V. / Airbus DS  ·  Weather: Open-Meteo.com",
		"Textures: procedural maps generated in game  ·  Five built-in British trains",
	]
	var cy: float = p.end.y - 12.0 - 13.0 * (credits.size() - 1)
	for c in credits:
		draw_string(fr, Vector2(x, cy), str(c), HORIZONTAL_ALIGNMENT_LEFT, iw, 9, C_DIM)
		cy += 13.0
