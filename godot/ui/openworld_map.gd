extends Control
# Open World Mode map screen, ported 1:1 from the Rust Open World mode
# (branch main-rc at 110c67de: openworld/ui.rs build_map_screen, map_frame,
# on_map_activate, update_map_labels, update_map_buttons).
#
# Full-screen screen: 40 px top bar ("OPEN WORLD MODE", subtitle, Back to
# Menu), then the map view on the left (flex grow, full body height) and a
# 398 px right panel (ROUTE, SEARCH (RAILWAY STATIONS), ROUTE PREVIEW,
# SHORTCUTS, TRAIN, START DRIVING, credits). The map image is the 1024 x 640
# painter canvas of the Rust mode in ow_map_canvas.gd, stretched to the map
# view. All data comes from the real world cache (OW_CACHE).
#
# Signals: start_requested(train_index, point_id), back_to_menu,
#          choice_changed(start_name, end_name)

signal start_requested(train_index: int, point_id: String)
signal back_to_menu
signal choice_changed(start_name: String, end_name: String)

const MapData = preload("res://ui/ow_map_data.gd")
const MapCanvas = preload("res://ui/ow_map_canvas.gd")
const FONT_REGULAR := "res://ui/fonts/LiberationSans-Regular.ttf"
const FONT_BOLD := "res://ui/fonts/LiberationSans-Bold.ttf"
const BASEMAP_PATH := "res://ui/openworld/basemap.bin"
const AREA_PINS_PATH := "res://ui/openworld/areas.ron"

# ui.rs colours.
const BG := Color(0.047, 0.078, 0.110)
const PANEL := Color(0.075, 0.114, 0.152)
const PANEL_LINE := Color(0.165, 0.235, 0.300)
const TOP_BAR := Color(0.063, 0.100, 0.137)
const FIELD := Color(0.035, 0.063, 0.090)
const BTN := Color(0.118, 0.180, 0.235)
const BTN_ACTIVE := Color(0.090, 0.420, 0.620)
const BTN_START := Color(0.110, 0.560, 0.330)
const BTN_OFF := Color(0.130, 0.160, 0.190)
const BTN_BORDER_ACTIVE := Color(0.35, 0.75, 0.95)
const TEXT := Color(0.902, 0.933, 0.961)
const TEXT_DIM := Color(0.560, 0.640, 0.720)
const TEXT_GOOD := Color(0.420, 0.900, 0.600)
const TEXT_WARN := Color(1.0, 0.760, 0.360)
const TEXT_ERROR := Color(1.0, 0.440, 0.400)
const HINT_TEXT := Color(0.85, 0.90, 0.95)
const HINT_BG := Color(0.02, 0.04, 0.06, 0.72)

var _menu = null
var _core = null
var _store = null
var _points: Array = []
var _trains: Array = []
var _train_idx := 1
var _point_idx := 0

var _data := {"ways": [], "stations": [], "places": [], "error": ""}
var _basemap := {"land": [], "lakes": [], "borders": [], "land_bounds": [], "lake_bounds": [], "border_bounds": []}
var _area_pins := {}
var _cache_dir := ""
var _view := {"cx": 0.5, "cy": 0.5, "zoom": 8.0}
var _canvas = null
var _overlay: Control = null
var _regular: Font = null
var _bold: Font = null

# Route picker state (Rust OpenWorldUi).
var _start = null
var _end = null
var _pick := ""
var _search_query := ""
var _search_results: Array = []
var _search_marker = null
var _search_error := ""
var _search_note := ""
var _preview := {"state": "idle"}
var _preview_key := ""
var _status := ""
var _dragging = null

# Layout cache.
var _w := 1280.0
var _h := 720.0
var _bar_rect := Rect2()
var _map_rect := Rect2()
var _panel_rect := Rect2()
var _back_rect := Rect2()
var _hint_rect := Rect2()
var _items: Array = []
var _buttons: Array = []
var _map_buttons: Array = []
var _credits_rect := Rect2()
var _lx := 0.0
var _ly := 0.0
var _lw := 0.0
var _layout_ready := false
var _data_loaded := false


func _ready() -> void:
	set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	mouse_filter = Control.MOUSE_FILTER_STOP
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


# ---------------------------------------------------------------- setup -----
func setup(menu, core_obj, points: Array, trains: Array, store_obj) -> void:
	_menu = menu
	_core = core_obj
	_points = points
	_trains = trains
	_store = store_obj
	if _store != null:
		_train_idx = int(_store.settings.get("selected_train", _train_idx))
		_point_idx = int(_store.settings.get("selected_route", 0))
	_train_idx = clampi(_train_idx, 0, maxi(0, _trains.size() - 1))
	_point_idx = clampi(_point_idx, 0, maxi(0, _points.size() - 1))
	_cache_dir = OS.get_environment("OW_CACHE").strip_edges()
	if _cache_dir == "":
		_cache_dir = OS.get_environment("LINUX_TRAINSIM_OPENWORLD_DIR").strip_edges()
	if _cache_dir == "" and _store != null:
		_cache_dir = _store.data_dir()
	_data = MapData.load_data(_cache_dir)
	_basemap = MapData.load_basemap(BASEMAP_PATH)
	_area_pins = MapData.load_area_pins(AREA_PINS_PATH)
	_canvas = MapCanvas.new()
	add_child(_canvas)
	_canvas.cache_dir = _cache_dir
	_canvas.basemap = _basemap
	_overlay = Control.new()
	_overlay.mouse_filter = Control.MOUSE_FILTER_IGNORE
	add_child(_overlay)
	_overlay.draw.connect(_draw_overlay)
	_init_view()
	_canvas.view = _view
	_canvas.data = _data
	_data_loaded = true
	_refresh()


func _init_view() -> void:
	# Rust View::default opens on the last route area when there is one.
	var last_path := ""
	if _store != null:
		last_path = _store.last_area_path()
	if last_path != "" and FileAccess.file_exists(last_path):
		var txt := FileAccess.get_file_as_string(last_path).strip_edges()
		var parts := txt.split(",", false)
		if parts.size() >= 4:
			var a_lat := parts[0].to_float()
			var a_lon := parts[1].to_float()
			var b_lat := parts[2].to_float()
			var b_lon := parts[3].to_float()
			if absf(a_lat) <= 90.0 and absf(b_lat) <= 90.0 and absf(a_lon) <= 180.0 and absf(b_lon) <= 180.0:
				_view = MapData.view_fit_lonlat(a_lat, a_lon, b_lat, b_lon)
				return
	# Otherwise fit the selected real start point and its heading/end.
	if _point_idx >= 0 and _point_idx < _points.size():
		var p: Dictionary = _points[_point_idx]
		if p.has("lat") and p.has("lon"):
			var s := _pin_start(p)
			var e := _pin_end(p)
			_view = MapData.view_fit_lonlat(float(s[0]), float(s[1]), float(e[0]), float(e[1]))
			return
	_view = {"cx": 0.5, "cy": 0.5, "zoom": 2.0}


func open() -> void:
	visible = true
	_layout_ready = false
	_layout()
	_refresh()


# ------------------------------------------------------------- helpers ------
func _pin_start(p: Dictionary) -> Array:
	var pin = _area_pins.get(str(p.get("id", "")), null)
	if pin != null:
		return [float(pin["start"][0]), float(pin["start"][1])]
	return [float(p.get("lat", 0.0)), float(p.get("lon", 0.0))]


func _pin_end(p: Dictionary) -> Array:
	var pin = _area_pins.get(str(p.get("id", "")), null)
	if pin != null:
		return [float(pin["end"][0]), float(pin["end"][1])]
	if p.has("end_lat") and p.has("end_lon"):
		return [float(p["end_lat"]), float(p["end_lon"])]
	var lat := float(p.get("lat", 0.0))
	var lon := float(p.get("lon", 0.0))
	var heading := deg_to_rad(float(p.get("heading_deg", 0.0)))
	var dist_m := maxf(1000.0, float(p.get("length_km", 10.0)) * 1000.0)
	var dlat := cos(heading) * dist_m / 111320.0
	var dlon := sin(heading) * dist_m / (111320.0 * maxf(0.1, cos(deg_to_rad(lat))))
	var lat2 := clampf(lat + dlat, -89.9, 89.9)
	var lon2 := fposmod(lon + dlon + 180.0, 360.0) - 180.0
	return [lat2, lon2]


func _truncate(text: String, max_chars: int) -> String:
	if text.length() <= max_chars:
		return text
	return text.substr(0, max_chars - 1) + "…"


func _display_name(p, fallback: String) -> String:
	if p == null:
		return fallback
	var n := str(p.get("name", "")).strip_edges()
	return n if n != "" else fallback


func _dist_text(distance_m: float) -> String:
	if distance_m < 1000.0:
		return "%.0f m" % maxf(distance_m, 0.0)
	return "%.1f km" % (distance_m / 1000.0)


func _point_index_near(lat: float, lon: float) -> int:
	var best := _point_idx
	var best_d := INF
	for i in range(_points.size()):
		var p: Dictionary = _points[i]
		if not (p.has("lat") and p.has("lon")):
			continue
		var d := MapData.haversine_m(lat, lon, float(p["lat"]), float(p["lon"]))
		if d < best_d:
			best_d = d
			best = i
	return clampi(best, 0, maxi(0, _points.size() - 1))


# ------------------------------------------------------- state and actions --
func _set_point(target: String, lat: float, lon: float) -> void:
	var snapped = MapData.snap_hint(_data, lat, lon)
	var point: Dictionary
	if snapped != null:
		point = {
			"picked": [lat, lon],
			"snapped": [float(snapped[0]), float(snapped[1])],
			"name": str(snapped[2]),
			"snap_m": float(snapped[3]),
		}
	else:
		point = {"picked": [lat, lon], "snapped": [lat, lon], "name": "", "snap_m": NAN}
	if target == "start":
		_start = point
	else:
		_end = point
	_pick = ""
	_status = ""
	_update_preview()
	_emit_choice()
	_refresh()


func _update_preview() -> void:
	if _start == null or _end == null:
		if _canvas != null:
			_canvas.preview = null
			_canvas.route_stations = {}
			_canvas.start_ll = _start["snapped"] if _start != null else null
			_canvas.end_ll = _end["snapped"] if _end != null else null
		_preview = {"state": "idle"}
		_preview_key = ""
		return
	var sp = _start["picked"]
	var ep = _end["picked"]
	var key := "%.4f,%.4f,%.4f,%.4f,1" % [float(sp[0]), float(sp[1]), float(ep[0]), float(ep[1])]
	if key == _preview_key:
		_sync_canvas()
		return
	_preview_key = key
	var start_name := _display_name(_start, "start")
	var end_name := _display_name(_end, "end")
	var plan: Dictionary = MapData.plan_route(_data, sp, ep, start_name, end_name)
	if str(plan.get("error", "")) != "":
		_preview = {"state": "failed", "error": str(plan["error"])}
		if _canvas != null:
			_canvas.preview = null
			_canvas.route_stations = {}
	else:
		_start["snapped"] = [float(plan["start"][0]), float(plan["start"][1])]
		_start["snap_m"] = float(plan["start_snap_m"])
		if str(_start["name"]) == "":
			_start["name"] = str(plan["stations"][0]) if plan["stations"].size() > 0 else start_name
		_end["snapped"] = [float(plan["end"][0]), float(plan["end"][1])]
		_end["snap_m"] = float(plan["end_snap_m"])
		if str(_end["name"]) == "":
			_end["name"] = str(plan["stations"][plan["stations"].size() - 1]) if plan["stations"].size() > 0 else end_name
		_preview = {"state": "ready", "plan": plan}
		_status = ""
		if _canvas != null:
			_canvas.preview = plan
			_canvas.route_stations = {}
			for s in plan["stations"]:
				_canvas.route_stations[str(s)] = true
	_sync_canvas()


func _sync_canvas() -> void:
	if _canvas == null:
		return
	_canvas.view = _view
	_canvas.start_ll = _start["snapped"] if _start != null else null
	_canvas.end_ll = _end["snapped"] if _end != null else null
	_canvas.marker_ll = _search_marker
	_canvas.queue_redraw()


func _can_start() -> bool:
	if _trains.is_empty():
		return false
	if not _preview.has("plan"):
		return false
	return bool(_preview["plan"].get("can_drive", false))


func _focus_on(lat: float, lon: float, zoom: float) -> void:
	_view = MapData.view_focus(lat, lon, zoom)
	_canvas.view = _view
	_canvas.queue_redraw()


func _emit_choice() -> void:
	var sn := _display_name(_start, "") if _start != null else ""
	var en := _display_name(_end, "") if _end != null else ""
	choice_changed.emit(sn, en)


func _start_search() -> void:
	var query := _search_query.strip_edges()
	_search_results.clear()
	_search_note = ""
	_search_error = ""
	if query == "":
		_search_error = "Type a railway station name first."
		_refresh()
		return
	var center := MapData.view_center_latlon(_view)
	_search_results = MapData.search_stations(_data, query, center, 4)
	if _search_results.is_empty():
		_search_error = "No stations found for '%s'." % query
	_refresh()


func _button_id(pos: Vector2) -> String:
	for b in _buttons:
		if (b["rect"] as Rect2).has_point(pos):
			return str(b["id"])
	return ""


func _button_active(id: String, base: Color) -> Color:
	match id:
		"start":
			return BTN_START if _can_start() else BTN_OFF
		"setstart":
			return BTN_ACTIVE if _pick == "start" else base
		"setend":
			return BTN_ACTIVE if _pick == "end" else base
	return base


func _on_button(id: String) -> void:
	if id.begins_with("result:"):
		var i := int(id.substr(7))
		if i >= 0 and i < _search_results.size():
			var result: Dictionary = _search_results[i]
			var pos = result["pos"]
			_search_marker = [float(pos[0]), float(pos[1])]
			var zoom := maxf(float(_view["zoom"]), 13.0)
			_focus_on(float(pos[0]), float(pos[1]), zoom)
			var target := _pick
			if target == "":
				target = "start" if _start == null else "end"
			_set_point(target, float(pos[0]), float(pos[1]))
			if target == "start" and _start != null and str(_start["name"]) == "":
				_start["name"] = str(result["name"])
			if target == "end" and _end != null and str(_end["name"]) == "":
				_end["name"] = str(result["name"])
			_search_results.clear()
			_search_note = ""
			_search_error = ""
			_canvas.marker_ll = _search_marker
			_canvas.queue_redraw()
			_emit_choice()
			_refresh()
		return
	if id.begins_with("shortcut:"):
		var si := int(id.substr(9))
		if si >= 0 and si < _points.size():
			var pin: Dictionary = _points[si]
			var s := _pin_start(pin)
			var e := _pin_end(pin)
			var sname := str(pin.get("start_name", ""))
			var ename := str(pin.get("end_name", ""))
			_start = {"picked": s, "snapped": s, "name": sname if sname != "" else "Start", "snap_m": NAN}
			_end = {"picked": e, "snapped": e, "name": ename if ename != "" else "End", "snap_m": NAN}
			_pick = ""
			_preview_key = ""
			_status = ""
			_search_marker = null
			_point_idx = si
			if _menu != null:
				_menu.select_point(si)
				_menu.map_clear_choice()
			# Fit the shortcut start and end with the same fit as the opening view.
			var fit := MapData.view_fit_lonlat(float(s[0]), float(s[1]), float(e[0]), float(e[1]))
			_view = fit
			_canvas.view = _view
			_canvas.queue_redraw()
			_update_preview()
			_emit_choice()
			_refresh()
		return
	if id.begins_with("train:"):
		var ti := int(id.substr(6))
		if ti >= 0 and ti < _trains.size():
			_train_idx = ti
			if _menu != null:
				_menu.select_train(ti)
			_refresh()
		return
	match id:
		"back":
			_dragging = null
			_pick = ""
			emit_signal("back_to_menu")
		"setstart":
			_pick = "" if _pick == "start" else "start"
			_refresh()
		"setend":
			_pick = "" if _pick == "end" else "end"
			_refresh()
		"swap":
			var old_start = _start
			_start = _end
			_end = old_start
			_preview_key = ""
			_status = ""
			_update_preview()
			_emit_choice()
			_refresh()
		"clear":
			_start = null
			_end = null
			_pick = ""
			_preview = {"state": "idle"}
			_preview_key = ""
			_search_marker = null
			_search_results.clear()
			_search_note = ""
			_search_error = ""
			_status = ""
			if _canvas != null:
				_canvas.preview = null
				_canvas.route_stations = {}
			_sync_canvas()
			_emit_choice()
			_refresh()
		"search":
			_start_search()
		"zoomin":
			MapData.view_zoom_at(_view, 1.0, [0.5, 0.5])
			_canvas.view = _view
			_canvas.queue_redraw()
		"zoomout":
			MapData.view_zoom_at(_view, -1.0, [0.5, 0.5])
			_canvas.view = _view
			_canvas.queue_redraw()
		"retry":
			_preview = {"state": "idle"}
			_preview_key = ""
			_status = ""
			_update_preview()
			_refresh()
		"start":
			if _can_start():
				var snap = _start["snapped"] if _start != null else null
				var pid := str(_points[_point_idx].get("id", "")) if _point_idx >= 0 and _point_idx < _points.size() else ""
				if snap != null and not _points.is_empty():
					var ni := _point_index_near(float(snap[0]), float(snap[1]))
					if ni >= 0 and ni < _points.size():
						_point_idx = ni
						pid = str(_points[ni].get("id", pid))
						if _menu != null:
							_menu.select_point(ni)
				if _menu != null:
					_menu.select_train(_train_idx)
				emit_signal("start_requested", _train_idx, pid)
			elif not _preview.has("plan") or _start == null or _end == null:
				_status = "Set a start and an end on a connected standard gauge line first."
				_refresh()
			elif _preview.has("plan"):
				var plan: Dictionary = _preview["plan"]
				_status = "The start point is %.0f m and the end point is %.0f m from the nearest track. The limit to start driving is %.0f m." % [float(plan["start_snap_m"]), float(plan["end_snap_m"]), MapData.DRIVE_SNAP_STATION_M]
				_refresh()


func _refresh() -> void:
	if not _data_loaded:
		return
	_layout()
	queue_redraw()
	if _overlay != null:
		_overlay.queue_redraw()
	if _canvas != null:
		_canvas.queue_redraw()


# -------------------------------------------------------------- input -------
func _gui_input(event: InputEvent) -> void:
	if not visible:
		return
	if event is InputEventMouseMotion:
		_layout()
		if _dragging != null and ((event as InputEventMouseMotion).button_mask & MOUSE_BUTTON_MASK_LEFT) != 0:
			var pos: Vector2 = (event as InputEventMouseMotion).position
			if not bool(_dragging["moved"]):
				if (pos - Vector2(_dragging["press"])).length() > 5.0:
					_dragging["moved"] = true
			if bool(_dragging["moved"]):
				var last: Vector2 = _dragging["last"]
				var delta := pos - last
				if delta.length() > 0.0 and _map_rect.size.x > 1.0 and _map_rect.size.y > 1.0:
					MapData.view_pan_norm(_view, delta.x / _map_rect.size.x, delta.y / _map_rect.size.y)
					_canvas.view = _view
					_canvas.queue_redraw()
				_dragging["last"] = pos
			accept_event()
	elif event is InputEventMouseButton:
		var mb: InputEventMouseButton = event
		if mb.button_index == MOUSE_BUTTON_WHEEL_UP or mb.button_index == MOUSE_BUTTON_WHEEL_DOWN:
			_layout()
			if mb.pressed and _map_rect.has_point(mb.position):
				var anchor := [(mb.position.x - _map_rect.position.x) / _map_rect.size.x, (mb.position.y - _map_rect.position.y) / _map_rect.size.y]
				var delta2 := 0.6 if mb.button_index == MOUSE_BUTTON_WHEEL_UP else -0.6
				MapData.view_zoom_at(_view, delta2, anchor)
				_canvas.view = _view
				_canvas.queue_redraw()
				accept_event()
			return
		if mb.button_index != MOUSE_BUTTON_LEFT:
			return
		_layout()
		if mb.pressed:
			var bid := _button_id(mb.position)
			if bid != "":
				_on_button(bid)
				accept_event()
			elif _map_rect.has_point(mb.position):
				_dragging = {"press": mb.position, "last": mb.position, "moved": false}
				accept_event()
		else:
			if _dragging != null:
				var drag = _dragging
				_dragging = null
				if not bool(drag["moved"]) and _pick != "" and _map_rect.has_point(mb.position):
					var u := (mb.position.x - _map_rect.position.x) / _map_rect.size.x
					var v := (mb.position.y - _map_rect.position.y) / _map_rect.size.y
					var ll := MapData.view_lonlat_at_norm(_view, u, v)
					_set_point(_pick, float(ll[0]), float(ll[1]))
				accept_event()


func _unhandled_key_input(event: InputEvent) -> void:
	if not visible or not (event is InputEventKey):
		return
	var k: InputEventKey = event
	if not k.pressed:
		return
	var key: int = k.keycode
	if key != KEY_BACKSPACE and k.echo:
		return
	if key == KEY_ESCAPE:
		_dragging = null
		_pick = ""
		emit_signal("back_to_menu")
		get_viewport().set_input_as_handled()
	elif key == KEY_ENTER or key == KEY_KP_ENTER:
		_start_search()
		get_viewport().set_input_as_handled()
	elif key == KEY_BACKSPACE:
		if _search_query.length() > 0:
			_search_query = _search_query.substr(0, _search_query.length() - 1)
			_refresh()
		get_viewport().set_input_as_handled()
	elif key == KEY_SPACE:
		if _search_query.length() < 64:
			_search_query += " "
			_refresh()
		get_viewport().set_input_as_handled()
	elif k.unicode >= 32 and k.unicode <= 126:
		var ch := char(k.unicode)
		if " -'&.,/".contains(ch) or (ch >= "a" and ch <= "z") or (ch >= "A" and ch <= "Z") or (ch >= "0" and ch <= "9"):
			if _search_query.length() < 64:
				_search_query += ch
				_refresh()
		get_viewport().set_input_as_handled()


# -------------------------------------------------------------- layout ------
func _gap() -> float:
	_ly += 4.0
	return _ly


func _text_h(font: Font, text: String, size: float, wrap: bool) -> float:
	if wrap:
		if text == "":
			return font.get_height(size)
		return maxf(font.get_height(size), font.get_multiline_string_size(text, HORIZONTAL_ALIGNMENT_LEFT, _lw, int(round(size))).y)
	return font.get_height(size)


func _add_caption(text: String) -> void:
	_ly += 3.0
	var fr := _f(true)
	var h := fr.get_height(10.5)
	_items.append({"t": "text", "x": _lx, "y": _ly, "text": text, "size": 10.5, "bold": true, "color": TEXT_DIM, "wrap": false, "w": _lw})
	_ly += h
	_gap()


func _add_text(text: String, size: float, col: Color, bold: bool = false, wrap: bool = false) -> void:
	var font := _f(bold)
	var h := _text_h(font, text, size, wrap)
	_items.append({"t": "text", "x": _lx, "y": _ly, "text": text, "size": size, "bold": bold, "color": col, "wrap": wrap, "w": _lw})
	_ly += h
	_gap()


func _make_button(id: String, label: String, rect: Rect2, size: float, bold: bool, bg: Color, on_map: bool = false, active_border: bool = false) -> void:
	var b := {"id": id, "label": label, "rect": rect, "size": size, "bold": bold, "bg": bg, "on_map": on_map, "active_border": active_border}
	if on_map:
		_map_buttons.append(b)
		_buttons.append(b)
	else:
		_buttons.append(b)
		_items.append({"t": "button", "id": id})


func _add_button(id: String, label: String, w: float, h: float, size: float, bold: bool, bg: Color, on_map: bool = false, active_border: bool = false) -> void:
	var active := id == "setstart" and _pick == "start" or id == "setend" and _pick == "end" or active_border
	var bg2 := bg
	if id == "setstart" or id == "setend":
		bg2 = BTN_ACTIVE if active else bg
	if id == "start":
		bg2 = BTN_START if _can_start() else BTN_OFF
		active = _can_start()
	_make_button(id, label, Rect2(_lx, _ly, w, h), size, bold, bg2, on_map, active)
	_ly += h + 4.0


func _add_button_at(id: String, label: String, x: float, y: float, w: float, h: float, size: float, bold: bool, bg: Color, on_map: bool = false, active: bool = false) -> void:
	_make_button(id, label, Rect2(x, y, w, h), size, bold, bg, on_map, active)


func _flow(defs: Array, h: float, size: float, bold: bool, gap_x: float, gap_y: float) -> void:
	var x := _lx
	var y := _ly
	for d in defs:
		var w: float = float(d["w"])
		if x > _lx and x + w > _lx + _lw:
			x = _lx
			y += h + gap_y
		_make_button(str(d["id"]), str(d["label"]), Rect2(x, y, w, h), size, bold, d["bg"], false, bool(d.get("active", false)))
		x += w + gap_x
	_ly = y + h
	_gap()


func _start_text() -> String:
	if _start == null:
		return "Start: not set — click Set start, then click the map"
	if _pick == "start":
		return "Start: %s — click the map to move it" % _display_name(_start, "start")
	var n := str(_start["name"])
	if n == "":
		var pk = _start["picked"]
		return "Start: map point (%.4f, %.4f)" % [float(pk[0]), float(pk[1])]
	return "Start: %s" % n


func _end_text() -> String:
	if _end == null:
		return "End: not set — click Set end, then click the map"
	if _pick == "end":
		return "End: %s — click the map to move it" % _display_name(_end, "end")
	var n := str(_end["name"])
	if n == "":
		var pk = _end["picked"]
		return "End: map point (%.4f, %.4f)" % [float(pk[0]), float(pk[1])]
	return "End: %s" % n


func _pick_hint() -> String:
	if _pick == "start":
		return "Click the map to set the START point."
	if _pick == "end":
		return "Click the map to set the END point."
	return ""


func _search_hint() -> Array:
	if _search_error != "":
		return [_search_error, TEXT_ERROR]
	if _search_note != "":
		return [_search_note, TEXT_WARN]
	if not _search_results.is_empty():
		return ["Click a station to move the map and set the next point.", TEXT_DIM]
	return ["Type a station name, then press Enter or Search.", TEXT_DIM]


func _preview_text() -> Array:
	if not _preview.has("state"):
		return ["Set a start and an end to see the real railway route between them.", TEXT_DIM]
	match str(_preview["state"]):
		"idle":
			return ["Set a start and an end to see the real railway route between them.", TEXT_DIM]
		"failed":
			return ["No drivable route.", TEXT_ERROR]
		"ready":
			var plan: Dictionary = _preview["plan"]
			var stations := "none tagged nearby"
			if plan["stations"].size() > 0:
				stations = "  →  ".join(PackedStringArray(plan["stations"]))
			var speed := "not tagged"
			if float(plan["maxspeed_kmh"]) > 0.0:
				speed = "%.0f km/h" % float(plan["maxspeed_kmh"])
			var lines: Array = [
				"Length: %.2f km by rail  ·  %d track(s)  ·  %d OSM way(s)" % [float(plan["length_m"]) / 1000.0, int(plan["tracks_max"]), int(plan["way_count"])],
				"Stations: %s" % stations,
				"Snap: start %.0f m, end %.0f m  ·  speed tag: %s" % [float(plan["start_snap_m"]), float(plan["end_snap_m"]), speed],
				"Electrified: %s (%.0f%%)" % ["yes" if bool(plan["electrified"]) else "partly or no", float(plan["electrified_fraction"]) * 100.0],
			]
			if not bool(plan["can_drive"]):
				lines.append("The start point is %.0f m and the end point is %.0f m from the nearest track. The limit to start driving is %.0f m. Pick a closer point or a station." % [float(plan["start_snap_m"]), float(plan["end_snap_m"]), MapData.DRIVE_SNAP_STATION_M])
			return ["\n".join(PackedStringArray(lines)), TEXT]
	return ["", TEXT_DIM]


func _warning_text() -> Array:
	var parts: Array = []
	if str(_preview.get("state", "")) == "failed":
		parts.append(str(_preview.get("error", "")))
	elif str(_preview.get("state", "")) == "ready":
		for w in _preview["plan"]["warnings"]:
			parts.append(str(w))
	return ["\n".join(PackedStringArray(parts)), TEXT_WARN]


func _start_hint() -> String:
	if _can_start():
		return "The world is built on this computer while you drive. Data is fetched only for this route and saved in the local cache."
	if str(_preview.get("state", "")) == "ready":
		return "Start Driving is off until both ends are on connected standard gauge track."
	return "The world is built on this computer while you drive. Data is fetched only for this route and saved in the local cache."


func _layout() -> void:
	_w = size.x
	_h = size.y
	if _w < 100.0 or _h < 100.0:
		_w = 1280.0
		_h = 720.0
	_bar_rect = Rect2(0.0, 0.0, _w, 40.0)
	var map_w: float = _w - 16.0 - 8.0 - 398.0
	var body_h: float = _h - 48.0 - 8.0
	_map_rect = Rect2(8.0, 48.0, map_w, body_h)
	_panel_rect = Rect2(8.0 + map_w + 8.0, 48.0, 398.0, body_h)
	_back_rect = Rect2(_w - 12.0 - 118.0, (40.0 - 26.0) * 0.5, 118.0, 26.0)
	if _canvas != null:
		_canvas.position = _map_rect.position + Vector2(1.0, 1.0)
		_canvas.size = _map_rect.size - Vector2(2.0, 2.0)
	if _overlay != null:
		_overlay.position = _map_rect.position
		_overlay.size = _map_rect.size
	_items.clear()
	_buttons.clear()
	_map_buttons.clear()

	# Top bar Back button (hit test only; drawn in _draw).
	_buttons.append({"id": "back", "label": "Back to Menu", "rect": _back_rect, "size": 12.0, "bold": false, "bg": BTN, "on_map": false, "active_border": false})
	# Zoom buttons over the map, top right (Rust: right 8, top 8, 30 x 28, gap 4).
	var zx: float = _map_rect.end.x - 1.0 - 8.0 - 30.0
	var zy: float = _map_rect.position.y + 1.0 + 8.0
	_add_button_at("zoomin", "+", zx, zy, 30.0, 28.0, 16.0, true, BTN, true)
	_add_button_at("zoomout", "–", zx, zy + 28.0 + 4.0, 30.0, 28.0, 16.0, true, BTN, true)

	_lx = _panel_rect.position.x + 10.0
	_ly = _panel_rect.position.y + 10.0
	_lw = _panel_rect.size.x - 20.0
	var fr := _f(false)

	_add_caption("ROUTE")
	_add_text(_start_text(), 12.0, TEXT)
	_add_text(_end_text(), 12.0, TEXT)
	var row_y := _ly
	_add_button_at("setstart", "Set start", _lx, row_y, 86.0, 25.0, 12.0, false, BTN, false, _pick == "start")
	_add_button_at("setend", "Set end", _lx + 86.0 + 5.0, row_y, 80.0, 25.0, 12.0, false, BTN, false, _pick == "end")
	_add_button_at("swap", "Swap", _lx + 86.0 + 5.0 + 80.0 + 5.0, row_y, 56.0, 25.0, 12.0, false, BTN)
	_add_button_at("clear", "Clear", _lx + 86.0 + 5.0 + 80.0 + 5.0 + 56.0 + 5.0, row_y, 56.0, 25.0, 12.0, false, BTN)
	_ly = row_y + 25.0 + 4.0
	_add_text(_pick_hint(), 11.0, TEXT_WARN)

	_add_caption("SEARCH (RAILWAY STATIONS)")
	var srow_y := _ly
	var search_btn_w := 66.0
	_items.append({"t": "field", "rect": Rect2(_lx, srow_y, _lw - 5.0 - search_btn_w, 26.0)})
	_add_button_at("search", "Search", _lx + _lw - search_btn_w, srow_y, search_btn_w, 26.0, 12.0, false, BTN_ACTIVE)
	_ly = srow_y + 26.0 + 4.0
	var sh := _search_hint()
	_add_text(str(sh[0]), 10.5, sh[1])
	for i in range(_search_results.size()):
		var result: Dictionary = _search_results[i]
		var area := str(result.get("display_name", "")).strip_edges()
		if area == "":
			area = str(result.get("kind", ""))
		var dist := _dist_text(float(result.get("distance_m", 0.0)))
		var label: String
		if area.strip_edges() == "":
			label = "%s — %s" % [str(result["name"]), dist]
		else:
			label = "%s — %s — %s" % [str(result["name"]), _truncate(area, 34), dist]
		_add_button("result:%d" % i, label, _lw, 23.0, 11.0, false, BTN)

	_add_caption("ROUTE PREVIEW")
	var pt := _preview_text()
	_add_text(str(pt[0]), 11.5, pt[1], false, true)
	var wt := _warning_text()
	_add_text(str(wt[0]), 11.0, wt[1], false, true)
	_ly += 2.0
	_add_button("retry", "Retry", 78.0, 24.0, 11.5, false, BTN)

	_add_caption("SHORTCUTS")
	var sc_defs: Array = []
	for i in range(mini(4, _points.size())):
		var pn: Dictionary = _points[i]
		var nm := str(pn.get("name", ""))
		var wnm: float = fr.get_string_size(nm, HORIZONTAL_ALIGNMENT_LEFT, -1, 11).x + 16.0
		sc_defs.append({"id": "shortcut:%d" % i, "label": nm, "w": maxf(wnm, 24.0), "bg": BTN})
	_flow(sc_defs, 24.0, 11.5, false, 5.0, 4.0)

	_add_caption("TRAIN")
	var tr_defs: Array = []
	for i in range(_trains.size()):
		var tn := _truncate(str(_trains[i].get("name", "")), 26)
		var wtn: float = fr.get_string_size(tn, HORIZONTAL_ALIGNMENT_LEFT, -1, 11).x + 16.0
		var sel: bool = i == _train_idx
		tr_defs.append({"id": "train:%d" % i, "label": tn, "w": maxf(wtn, 24.0), "bg": BTN_ACTIVE if sel else BTN, "active": sel})
	_flow(tr_defs, 23.0, 11.0, false, 4.0, 3.0)

	_ly += 4.0
	_add_button("start", "START DRIVING", _lw, 34.0, 14.5, true, BTN_START)
	_add_text(_start_hint(), 10.5, TEXT_DIM, false, true)
	_add_text(_status, 11.0, TEXT_ERROR, false, true)

	# Credits sit at the bottom of the panel (Rust: flex spacer, then label).
	var fb := _f(false)
	var cred_h: float = maxf(fb.get_height(9.5), fb.get_multiline_string_size(MapData.MAP_CREDITS, HORIZONTAL_ALIGNMENT_LEFT, _lw, 10).y)
	_credits_rect = Rect2(_lx, _panel_rect.end.y - 10.0 - cred_h, _lw, cred_h)
	_layout_ready = true


# -------------------------------------------------------------- drawing -----
func _text(font: Font, x: float, y_top: float, s: String, fsize: float, col: Color, width: float = -1.0, align: int = HORIZONTAL_ALIGNMENT_LEFT) -> void:
	draw_string(font, Vector2(x, y_top + font.get_ascent(fsize)), s, align, width, int(round(fsize)), col)


func _draw_control(r: Rect2, fill: Color, border: Color) -> void:
	draw_rect(r, fill, true)
	if border.a > 0.0:
		draw_rect(Rect2(r.position.x + 0.5, r.position.y + 0.5, r.size.x - 1.0, r.size.y - 1.0), border, false, 1.0)


func _draw_button(canvas: Control, b: Dictionary, font: Font, font_bold: Font) -> void:
	var r: Rect2 = b["rect"]
	var border: Color = BTN_BORDER_ACTIVE if bool(b.get("active_border", false)) else PANEL_LINE
	if canvas == self:
		_draw_control(r, b["bg"], border)
		var ff := font_bold if bool(b["bold"]) else font
		var sz: float = float(b["size"])
		var tw: float = ff.get_string_size(str(b["label"]), HORIZONTAL_ALIGNMENT_LEFT, -1, int(round(sz))).x
		var tx: float = r.position.x + (r.size.x - tw) * 0.5
		var ty: float = r.position.y + (r.size.y - ff.get_height(sz)) * 0.5
		_text(ff, tx, ty, str(b["label"]), sz, TEXT)
	else:
		canvas.draw_rect(r, b["bg"], true)
		canvas.draw_rect(Rect2(r.position.x + 0.5, r.position.y + 0.5, r.size.x - 1.0, r.size.y - 1.0), border, false, 1.0)
		var ff2 := font_bold if bool(b["bold"]) else font
		var sz2: float = float(b["size"])
		var tw2: float = ff2.get_string_size(str(b["label"]), HORIZONTAL_ALIGNMENT_LEFT, -1, int(round(sz2))).x
		var tx2: float = r.position.x + (r.size.x - tw2) * 0.5
		var ty2: float = r.position.y + (r.size.y - ff2.get_height(sz2)) * 0.5
		canvas.draw_string(ff2, Vector2(tx2, ty2 + ff2.get_ascent(sz2)), str(b["label"]), HORIZONTAL_ALIGNMENT_LEFT, -1, int(round(sz2)), TEXT)


func _draw_overlay() -> void:
	_layout()
	if _overlay == null:
		return
	var fr := _f(false)
	var fb := _f(true)
	# Map hint bottom-left.
	var hint := "Drag to pan · wheel to zoom · search or click the map to set start and end"
	var hint_w: float = fr.get_string_size(hint, HORIZONTAL_ALIGNMENT_LEFT, -1, 10).x
	var hint_h: float = fr.get_height(10.5)
	_hint_rect = Rect2(10.0, _overlay.size.y - 8.0 - hint_h, hint_w, hint_h)
	_overlay.draw_rect(_hint_rect, HINT_BG, true)
	_overlay.draw_string(fr, Vector2(_hint_rect.position.x, _hint_rect.position.y + fr.get_ascent(10.5)), hint, HORIZONTAL_ALIGNMENT_LEFT, -1, 10, HINT_TEXT)
	# Zoom buttons top-right.
	for b in _map_buttons:
		var br: Rect2 = (b["rect"] as Rect2)
		br.position -= _map_rect.position
		_overlay.draw_rect(br, b["bg"], true)
		_overlay.draw_rect(Rect2(br.position.x + 0.5, br.position.y + 0.5, br.size.x - 1.0, br.size.y - 1.0), PANEL_LINE, false, 1.0)
		var ff := fb if bool(b["bold"]) else fr
		var sz: float = float(b["size"])
		var tw: float = ff.get_string_size(str(b["label"]), HORIZONTAL_ALIGNMENT_LEFT, -1, int(round(sz))).x
		var tx: float = br.position.x + (br.size.x - tw) * 0.5
		var ty: float = br.position.y + (br.size.y - ff.get_height(sz)) * 0.5
		_overlay.draw_string(ff, Vector2(tx, ty + ff.get_ascent(sz)), str(b["label"]), HORIZONTAL_ALIGNMENT_LEFT, -1, int(round(sz)), TEXT)


func _draw() -> void:
	_layout()
	var fr := _f(false)
	var fb := _f(true)
	draw_rect(Rect2(0.0, 0.0, _w, _h), BG, true)

	# ---- Top bar ----
	_draw_control(_bar_rect, TOP_BAR, PANEL_LINE)
	var title := "OPEN WORLD MODE"
	var title_h: float = fb.get_height(16.0)
	_text(fb, 12.0, (40.0 - title_h) * 0.5, title, 16.0, TEXT)
	var title_w: float = fb.get_string_size(title, HORIZONTAL_ALIGNMENT_LEFT, -1, 16).x
	var sub := "Real map · real railway · built live while you drive"
	var sub_h: float = fr.get_height(11.0)
	_text(fr, 12.0 + title_w + 10.0 + 6.0, (40.0 - sub_h) * 0.5, sub, 11.0, TEXT_DIM)
	# Back to Menu button.
	_draw_control(_back_rect, BTN, PANEL_LINE)
	var back_label := "Back to Menu"
	var btw: float = fr.get_string_size(back_label, HORIZONTAL_ALIGNMENT_LEFT, -1, 12).x
	_text(fr, _back_rect.position.x + (_back_rect.size.x - btw) * 0.5, _back_rect.position.y + (_back_rect.size.y - fr.get_height(12.0)) * 0.5, back_label, 12.0, TEXT)

	# ---- Map frame (the canvas child draws the map inside) ----
	_draw_control(_map_rect, BG, PANEL_LINE)

	# ---- Right panel ----
	_draw_control(_panel_rect, PANEL, PANEL_LINE)
	for it in _items:
		if str(it["t"]) == "text":
			var txt: String = str(it["text"])
			if txt == "":
				continue
			var ff := fb if bool(it["bold"]) else fr
			var sz: float = float(it["size"])
			if bool(it["wrap"]):
				draw_multiline_string(ff, Vector2(float(it["x"]), float(it["y"]) + ff.get_ascent(sz)), txt, HORIZONTAL_ALIGNMENT_LEFT, float(it["w"]), int(round(sz)), -1, it["color"])
			else:
				_text(ff, float(it["x"]), float(it["y"]), txt, sz, it["color"], float(it["w"]))
		elif str(it["t"]) == "button":
			var bid := str(it["id"])
			for b in _buttons:
				if str(b["id"]) == bid:
					_draw_button(self, b, fr, fb)
					break
		elif str(it["t"]) == "field":
			var r: Rect2 = it["rect"]
			_draw_control(r, FIELD, PANEL_LINE)
			var q := _search_query
			var qcol := TEXT
			if q == "":
				q = "Type here…"
				qcol = TEXT_DIM
			_text(fr, r.position.x + 7.0, r.position.y + (r.size.y - fr.get_height(12.0)) * 0.5, q, 12.0, qcol, r.size.x - 14.0)

	# ---- Credits at the bottom ----
	if _credits_rect.size.y > 0.0:
		draw_multiline_string(fr, Vector2(_credits_rect.position.x, _credits_rect.position.y + fr.get_ascent(9.5)), MapData.MAP_CREDITS, HORIZONTAL_ALIGNMENT_LEFT, _credits_rect.size.x, 10, -1, TEXT_DIM)
