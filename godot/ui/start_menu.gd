extends Control
# Start menu ported 1:1 from the Rust Open World mode main form (Rust game,
# branch main-rc at 110c67de: ui/menu_ui.rs build_main, ui/menu_combo.rs,
# ui/menu_actions.rs, ui/ui_theme.rs).
#
# Windows Forms grey form (#F0F0F0), seven drop-down style fields on the
# left (Route, Activity, Locomotive / consist, Starting at, Heading to, Time,
# Weather), a white details panel on the right, the brand and the main
# buttons along the bottom, and the key hint line at the very bottom.
#
# Only real world start points are listed (OpenStreetMap + Copernicus DEM);
# there are no built-in demo routes.
#
# Signals: start_requested(train_index: int, point_id: String), back_requested,
#          options_changed, resume_requested
# API:     setup(core, points, route_points, store), select_train(i), select_point(i),
#          get_selected_train(), get_selected_point(), can_start(), press_start(),
#          open_options(), close_options()

signal start_requested(train_index: int, point_id: String)
signal back_requested
signal options_changed
signal resume_requested

const FONT_REGULAR := "res://ui/fonts/LiberationSans-Regular.ttf"
const FONT_BOLD := "res://ui/fonts/LiberationSans-Bold.ttf"
const MapScreen = preload("res://ui/openworld_map.gd")

# ui_theme.rs colours.
const BG := Color(0.941, 0.941, 0.941)
const LIST_BG := Color(1.0, 1.0, 1.0)
const FIELD_BG := Color(1.0, 1.0, 1.0)
const BUTTON := Color(0.882, 0.882, 0.882)
const BUTTON_HOVER := Color(0.898, 0.945, 0.984)
const BUTTON_PRESSED := Color(0.80, 0.894, 0.969)
const SELECTED := Color(0.0, 0.471, 0.843)
const SELECTED_HOVER := Color(0.125, 0.549, 0.922)
const TEXT_MAIN := Color(0.0, 0.0, 0.0)
const TEXT_DIM := Color(0.35, 0.35, 0.35)
const TEXT_ERROR := Color(0.75, 0.0, 0.0)
const BORDER := Color(0.49, 0.49, 0.49)
const BUTTON_BORDER := Color(0.678, 0.678, 0.678)
const FIELD_BORDER := Color(0.50, 0.62, 0.75)
const BRAND_COL := Color(0.50, 0.50, 0.50)
const WHITE := Color(1.0, 1.0, 1.0)

const COMBO_ROWS := 8
const ROW_H := 24.0
const COMBO_FIELDS := ["route", "activity", "train", "start", "heading"]
const CAPTIONS := {
	"route": "Route:",
	"activity": "Activity:",
	"train": "Locomotive / consist:",
	"start": "Starting at:",
	"heading": "Heading to:",
	"time": "Time:",
	"weather": "Weather:",
}
const ROW_ORDER := ["route", "activity", "train", "start", "heading", "time", "weather"]
const WEATHERS := ["Clear", "Cloudy", "Rain", "Snow", "Fog"]
const HINT := "Click a box to open its list.  Up/Down: move.  Enter: pick.  Esc: close.  Type a letter: jump.  Left/Right: route.  M: activity.  [ / ]: start.  V: direction."
const FOOTER := "Enter: Start   F2: Options   F1: Key Commands   F9: Resume/ Replay...   Esc: Quit"

var _regular: Font = null
var _bold: Font = null
var _core = null
var _trains: Array = []
var _points: Array = []
var _route_points := {}
var _train_idx := 1
var _point_idx := 0
var _time_h := 12
var _weather_i := 0
var _open_field := ""
var _focused := ""
var _hover := ""
var _selected := 0
var _scroll := 0
var _type_buf := ""
var _status := ""
var _help_open := false
var _map_screen = null
var _map_start_name := ""
var _map_heading_name := ""
var _store = null
var _options_open := false
var _opt_row := 0
var _opt_hover := ""
var _opt_rect := Rect2()
# layout cache
var _fields := {}
var _buttons: Array = []
var _list_rect := Rect2()
var _details_rect := Rect2()
var _bar_y := 0.0
var _w := 1280.0
var _h := 720.0


func _ready() -> void:
	set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	mouse_filter = Control.MOUSE_FILTER_STOP
	_regular = _load_font(FONT_REGULAR)
	_bold = _load_font(FONT_BOLD)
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


func setup(core_obj, points: Array, route_points: Dictionary = {}, store_obj = null) -> void:
	_core = core_obj
	_store = store_obj
	_load_catalog()
	_points = points
	_route_points = route_points
	if _store != null:
		# Last train, route and start point from settings.ron.
		_train_idx = int(_store.settings.get("selected_train", _train_idx))
		var want_start: String = str(_store.settings.get("selected_start", ""))
		var route_i: int = int(_store.settings.get("selected_route", 0))
		if route_i >= 0 and route_i < _points.size() and (want_start == "" or str(_points[route_i].get("id", "")) == want_start):
			_point_idx = route_i
		else:
			for i in range(_points.size()):
				if want_start != "" and str(_points[i].get("id", "")) == want_start:
					_point_idx = i
					break
		_time_h = int(round(float(_store.settings.get("time_of_day", 12.0)))) % 24
		var wi: int = WEATHERS.find(str(_store.settings.get("weather", "Clear")))
		_weather_i = wi if wi >= 0 else 0
	_train_idx = clampi(_train_idx, 0, maxi(0, _trains.size() - 1))
	_point_idx = clampi(_point_idx, 0, maxi(0, _points.size() - 1))
	_open_field = ""
	_focused = ""
	_status = ""
	_options_open = false
	queue_redraw()


# Keep the last train, route and start point in settings.ron.
func _remember() -> void:
	if _store == null:
		return
	_store.settings["selected_train"] = _train_idx
	_store.settings["selected_route"] = _point_idx
	_store.settings["selected_activity"] = 0
	_store.settings["selected_start"] = str(get_selected_point().get("id", ""))
	_store.settings["time_of_day"] = float(_time_h)
	_store.settings["weather"] = WEATHERS[_weather_i]
	_store.save_settings()


func _subtext() -> String:
	if _store != null and not _store.save.is_empty():
		return _store.summary()
	if _store != null and _store.save_message != "":
		return _store.save_message
	return "No saved session yet."


func set_route_points(point_id: String, geometry) -> void:
	_route_points[point_id] = geometry
	queue_redraw()


func select_train(i: int) -> void:
	if _trains.is_empty():
		return
	_train_idx = posmod(i, _trains.size())
	_status = ""
	_open_field = ""
	_remember()
	queue_redraw()


func select_point(i: int) -> void:
	if _points.is_empty():
		return
	_point_idx = posmod(i, _points.size())
	_status = ""
	_open_field = ""
	_map_start_name = ""
	_map_heading_name = ""
	_remember()
	queue_redraw()


func get_selected_train() -> int:
	return _train_idx


func get_selected_point() -> Dictionary:
	if _point_idx >= 0 and _point_idx < _points.size():
		return _points[_point_idx]
	return {}


func can_start() -> bool:
	return _core != null and not _trains.is_empty() and not _points.is_empty()


func press_start() -> bool:
	if not can_start():
		_status = "Pick a train and a start point first."
		queue_redraw()
		return false
	var pt := get_selected_point()
	_status = ""
	_open_field = ""
	emit_signal("start_requested", _train_idx, str(pt.get("id", "")))
	return true


# ------------------------------------------------------------- model --------
func _clean_name(n: String) -> String:
	return n.replace(" (OpenRails)", "").strip_edges()


func _route_label(i: int) -> String:
	if i < 0 or i >= _points.size():
		return "(none)"
	return str(_points[i].get("name", ""))


func _point_field(p: Dictionary, key: String) -> String:
	if key == "activity":
		return "Explore Route"
	if key == "start":
		if _map_start_name != "":
			return _map_start_name
		return str(p.get("start_name", ""))
	if key == "heading":
		if _map_heading_name != "":
			return _map_heading_name
		var e: String = str(p.get("end_name", ""))
		return e if e != "" else "Forward"
	return ""


func _choices(field: String) -> Array:
	var out: Array = []
	match field:
		"route":
			for i in range(_points.size()):
				out.append(_route_label(i))
		"activity":
			out.append("Explore Route")
		"train":
			for t in _trains:
				out.append(_clean_name(str(t.get("name", ""))))
		"start", "heading":
			out.append(_point_field(get_selected_point(), field))
	return out


func _field_label(field: String) -> String:
	if field == "time":
		return "%02d:00" % _time_h
	if field == "weather":
		return WEATHERS[_weather_i]
	var items := _choices(field)
	var idx := 0
	match field:
		"route":
			idx = _point_idx
		"train":
			idx = _train_idx
	if items.is_empty():
		return ""
	return str(items[clampi(idx, 0, items.size() - 1)])


func _open(field: String) -> void:
	if not COMBO_FIELDS.has(field):
		return
	_open_field = field
	_focused = field
	var items := _choices(field)
	var idx := 0
	if field == "route":
		idx = _point_idx
	elif field == "train":
		idx = _train_idx
	_selected = clampi(idx, 0, maxi(0, items.size() - 1))
	_scroll = 0
	_type_buf = ""
	_keep_visible()
	queue_redraw()


func _close() -> void:
	_open_field = ""
	_type_buf = ""
	queue_redraw()


func _keep_visible() -> void:
	var n := _choices(_open_field).size()
	if n == 0:
		_selected = 0
		_scroll = 0
		return
	if _selected < _scroll:
		_scroll = _selected
	if _selected >= _scroll + COMBO_ROWS:
		_scroll = _selected + 1 - COMBO_ROWS
	_scroll = clampi(_scroll, 0, maxi(0, n - COMBO_ROWS))


func _move(delta: int) -> void:
	var n := _choices(_open_field).size()
	if n == 0:
		return
	_selected = clampi(_selected + delta, 0, n - 1)
	_keep_visible()
	queue_redraw()


func _pick(index: int) -> void:
	var field := _open_field
	var items := _choices(field)
	if index < 0 or index >= items.size():
		return
	match field:
		"route":
			_point_idx = index
		"train":
			_train_idx = index
	_open_field = ""
	_focused = ""
	_type_buf = ""
	_status = ""
	_remember()
	queue_redraw()


func _type_jump(ch: String) -> void:
	if _open_field == "":
		return
	if _type_buf.length() >= 32:
		_type_buf = ""
	_type_buf += ch.to_lower()
	var items := _choices(_open_field)
	for i in range(items.size()):
		if str(items[i]).to_lower().begins_with(_type_buf):
			_selected = i
			_keep_visible()
			break
	queue_redraw()


# ------------------------------------------------------------- layout -------
func _layout() -> void:
	_w = size.x
	_h = size.y
	if _w < 100.0 or _h < 100.0:
		_w = 1280.0
		_h = 720.0
	var fr := _f(false)
	var cap_h: float = fr.get_height(12.0)
	var foot_h: float = fr.get_height(10.5)
	var body_h: float = _h - 16.0 - 10.0 - 36.0 - 10.0 - foot_h - 16.0
	_bar_y = 16.0 + body_h + 10.0
	_details_rect = Rect2(18.0 + 340.0 + 14.0, 16.0, _w - 18.0 - 340.0 - 14.0 - 18.0, body_h)

	_fields.clear()
	var y := 16.0
	for f in ROW_ORDER:
		_fields[f] = {
			"caption": Vector2(18.0, y),
			"rect": Rect2(18.0, y + cap_h + 2.0, 340.0, 24.0),
		}
		y += cap_h + 2.0 + 24.0 + 7.0

	# Open list.
	if _open_field != "" and _fields.has(_open_field):
		var r: Rect2 = _fields[_open_field]["rect"]
		var n: int = mini(COMBO_ROWS, _choices(_open_field).size())
		_list_rect = Rect2(r.position.x, r.end.y + 2.0, 340.0, 2.0 + 2.0 + maxf(1.0, float(n)) * ROW_H + 2.0)
	else:
		_list_rect = Rect2()

	# Bottom bar buttons: brand left, buttons right, aligned to the bottom.
	_buttons.clear()
	var defs := [
		{"id": "help", "label": "Key Commands", "primary": false},
		{"id": "content", "label": "Content...", "primary": false},
		{"id": "options", "label": "Options...", "primary": false},
		{"id": "resume", "label": "Resume/ Replay...", "primary": false},
		{"id": "owmode", "label": "Open World Mode", "primary": false},
		{"id": "start", "label": "Start", "primary": true},
	]
	var widths: Array = []
	var total := 0.0
	for d in defs:
		var bw: float = 108.0 if bool(d["primary"]) else maxf(92.0, fr.get_string_size(str(d["label"]), HORIZONTAL_ALIGNMENT_LEFT, -1, 13).x + 22.0)
		widths.append(bw)
		total += bw
	total += 8.0 * (defs.size() - 1)
	var bx: float = _w - 18.0 - total
	for i in range(defs.size()):
		var d: Dictionary = defs[i]
		var bw: float = widths[i]
		var bh: float = 36.0 if bool(d["primary"]) else 26.0
		var by: float = _bar_y + 36.0 - bh
		_buttons.append({"id": str(d["id"]), "label": str(d["label"]), "primary": bool(d["primary"]), "rect": Rect2(bx, by, bw, bh)})
		bx += bw + 8.0


# ------------------------------------------------------------- input --------
# --- Options dialog (Rust Options look: title, white list, - value + rows) ---
const OPT_QUALITIES := ["Low", "Medium", "High"]
const OPT_CAMERAS := ["Chase", "Cab", "Side"]
const OPT_ROWS := [
	{"key": "quality", "caption": "Graphics quality"},
	{"key": "master_volume", "caption": "Sound volume"},
	{"key": "camera_mode", "caption": "Camera view"},
	{"key": "show_fps", "caption": "FPS counter"},
	{"key": "mouse_sensitivity", "caption": "Mouse sensitivity"},
	{"key": "enforce_speed_limit", "caption": "Speed limit assist"},
]


func open_options() -> void:
	_options_open = true
	_opt_row = 0
	_open_field = ""
	_help_open = false
	queue_redraw()


func close_options() -> void:
	_options_open = false
	queue_redraw()


func _opt_value(key: String) -> String:
	if _store == null:
		return ""
	var s: Dictionary = _store.settings
	match key:
		"quality":
			return str(s.get("quality", "Medium"))
		"master_volume":
			return "%d %%" % int(round(float(s.get("master_volume", 0.8)) * 100.0))
		"camera_mode":
			return str(s.get("camera_mode", "Chase"))
		"show_fps":
			return "On" if bool(s.get("show_fps", false)) else "Off"
		"mouse_sensitivity":
			return "%.2fx" % float(s.get("mouse_sensitivity", 1.0))
		"enforce_speed_limit":
			return "On" if bool(s.get("enforce_speed_limit", true)) else "Off"
	return ""


func _opt_step(row: int, delta: int) -> void:
	if _store == null or row < 0 or row >= OPT_ROWS.size():
		return
	var key: String = str(OPT_ROWS[row]["key"])
	var s: Dictionary = _store.settings
	match key:
		"quality":
			var i: int = OPT_QUALITIES.find(str(s.get("quality", "Medium")))
			s["quality"] = OPT_QUALITIES[posmod((i if i >= 0 else 1) + delta, OPT_QUALITIES.size())]
		"master_volume":
			s["master_volume"] = clampf(snappedf(float(s.get("master_volume", 0.8)) + 0.05 * float(delta), 0.05), 0.0, 1.0)
		"camera_mode":
			var i2: int = OPT_CAMERAS.find(str(s.get("camera_mode", "Chase")))
			s["camera_mode"] = OPT_CAMERAS[posmod((i2 if i2 >= 0 else 0) + delta, OPT_CAMERAS.size())]
		"show_fps":
			s["show_fps"] = not bool(s.get("show_fps", false))
		"mouse_sensitivity":
			s["mouse_sensitivity"] = clampf(snappedf(float(s.get("mouse_sensitivity", 1.0)) + 0.1 * float(delta), 0.01), 0.2, 4.0)
		"enforce_speed_limit":
			s["enforce_speed_limit"] = not bool(s.get("enforce_speed_limit", true))
	_store.save_settings()
	options_changed.emit()
	_opt_row = row
	queue_redraw()


func _options_panel() -> Rect2:
	return Rect2((_w - 640.0) * 0.5, (_h - 372.0) * 0.5, 640.0, 372.0)


func _opt_row_rects(row: int) -> Dictionary:
	var p := _options_panel()
	var lx: float = p.position.x + 16.0
	var ly: float = p.position.y + 50.0
	var lw: float = p.size.x - 32.0
	var ry: float = ly + 3.0 + float(row) * 31.0
	var rx1: float = lx + lw - 4.0
	var plus := Rect2(rx1 - 22.0, ry + 4.0, 22.0, 22.0)
	var val := Rect2(plus.position.x - 4.0 - 140.0, ry + 2.0, 140.0, 27.0)
	var minus := Rect2(val.position.x - 4.0 - 22.0, ry + 4.0, 22.0, 22.0)
	return {"minus": minus, "value": val, "plus": plus, "back": Rect2(p.end.x - 16.0 - 88.0, p.end.y - 16.0 - 26.0, 88.0, 26.0), "list": Rect2(lx, ly, lw, float(OPT_ROWS.size()) * 31.0 + 6.0)}


# Returns "", "minus", "plus", "back", "row" or "panel" for a click at pos.
func _opt_hit(pos: Vector2) -> Dictionary:
	if not _options_open:
		return {}
	for i in range(OPT_ROWS.size()):
		var rr := _opt_row_rects(i)
		if (rr["minus"] as Rect2).has_point(pos):
			return {"kind": "minus", "row": i}
		if (rr["plus"] as Rect2).has_point(pos):
			return {"kind": "plus", "row": i}
		if (rr["value"] as Rect2).has_point(pos):
			return {"kind": "plus", "row": i}
	if (_opt_row_rects(0)["back"] as Rect2).has_point(pos):
		return {"kind": "back"}
	if _opt_row_rects(0)["list"] is Rect2 and (_opt_row_rects(0)["list"] as Rect2).has_point(pos):
		return {"kind": "row"}
	return {"kind": "panel"}


func _hit(pos: Vector2) -> Dictionary:
	# Open list rows first (they sit above everything).
	if _open_field != "" and _list_rect.size.y > 0.0:
		var inner := Rect2(_list_rect.position.x + 3.0, _list_rect.position.y + 3.0, _list_rect.size.x - 6.0, _list_rect.size.y - 6.0)
		if inner.has_point(pos):
			var row: int = int((pos.y - inner.position.y) / ROW_H)
			var items := _choices(_open_field)
			var index: int = _scroll + row
			if index >= 0 and index < items.size():
				return {"kind": "row", "index": index}
			return {"kind": "list"}
		if _list_rect.has_point(pos):
			return {"kind": "list"}
	for f in _fields.keys():
		var r: Rect2 = _fields[f]["rect"]
		if r.has_point(pos):
			return {"kind": "field", "field": str(f)}
	for b in _buttons:
		if (b["rect"] as Rect2).has_point(pos):
			return {"kind": "button", "id": str(b["id"])}
	if _help_open:
		return {"kind": "help"}
	return {"kind": "none"}


func _id_of(h: Dictionary) -> String:
	match str(h.get("kind", "")):
		"minus":
			return "opt_minus:%d" % int(h["row"])
		"plus":
			return "opt_plus:%d" % int(h["row"])
		"row":
			return "row:%d" % int(h["index"])
		"field":
			return "field:" + str(h["field"])
		"button":
			return "button:" + str(h["id"])
		"help":
			return "help"
	return ""


func _gui_input(event: InputEvent) -> void:
	if _map_screen != null and _map_screen.visible:
		return
	if _options_open:
		if event is InputEventMouseMotion:
			_layout()
			var oh := _opt_hit((event as InputEventMouseMotion).position)
			var oid := _id_of(oh) if oh.has("kind") else ""
			if oid != _opt_hover:
				_opt_hover = oid
				queue_redraw()
		elif event is InputEventMouseButton:
			var omb: InputEventMouseButton = event
			if omb.button_index != MOUSE_BUTTON_LEFT or not omb.pressed:
				return
			_layout()
			var oh2 := _opt_hit(omb.position)
			match str(oh2.get("kind", "")):
				"minus":
					_opt_step(int(oh2["row"]), -1)
				"plus":
					_opt_step(int(oh2["row"]), 1)
				"back":
					close_options()
			accept_event()
		return
	if event is InputEventMouseMotion:
		_layout()
		var h := _hit((event as InputEventMouseMotion).position)
		var hid := _id_of(h)
		if hid != _hover:
			_hover = hid
			queue_redraw()
	elif event is InputEventMouseButton:
		var mb: InputEventMouseButton = event
		if mb.button_index != MOUSE_BUTTON_LEFT or not mb.pressed:
			return
		_layout()
		var h := _hit(mb.position)
		_hover = _id_of(h)
		match str(h.get("kind", "")):
			"row":
				_pick(int(h["index"]))
			"field":
				var f: String = str(h["field"])
				if COMBO_FIELDS.has(f):
					if _open_field == f:
						_close()
					else:
						_open(f)
				elif f == "time":
					_time_h = (_time_h + 1) % 24
					_open_field = ""
					_remember()
					queue_redraw()
				elif f == "weather":
					_weather_i = (_weather_i + 1) % WEATHERS.size()
					_open_field = ""
					_remember()
					queue_redraw()
			"button":
				_trigger(str(h["id"]))
			"help":
				_help_open = false
				queue_redraw()
			_:
				if _open_field != "":
					_close()
		accept_event()


# Open the Open World Mode map screen (Rust MenuScreen::OpenWorldMap).
func _open_map() -> void:
	if _map_screen == null:
		_layout()
		_map_screen = MapScreen.new()
		add_child(_map_screen)
		_map_screen.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
		_map_screen.setup(self, _core, _points, _trains, _store)
		_map_screen.start_requested.connect(_on_map_start)
		_map_screen.back_to_menu.connect(_on_map_closed)
		_map_screen.choice_changed.connect(_on_map_choice)
	else:
		_map_screen._point_idx = _point_idx
		_map_screen._train_idx = _train_idx
	_open_field = ""
	_help_open = false
	_options_open = false
	_map_screen.open()


func _on_map_start(train_index: int, point_id: String) -> void:
	if _map_screen != null:
		_map_screen.visible = false
	_status = ""
	_open_field = ""
	emit_signal("start_requested", train_index, point_id)


func _on_map_closed() -> void:
	if _map_screen != null:
		_map_screen.visible = false
	queue_redraw()


func _on_map_choice(start_name: String, end_name: String) -> void:
	_map_start_name = start_name
	_map_heading_name = end_name
	queue_redraw()


func map_clear_choice() -> void:
	_map_start_name = ""
	_map_heading_name = ""
	queue_redraw()


func _trigger(id: String) -> void:
	match id:
		"start":
			press_start()
		"owmode":
			_open_map()
		"help":
			_help_open = not _help_open
			queue_redraw()
		"content":
			_status = "Content: the world is built from the OpenStreetMap and Copernicus DEM cache (OW_CACHE)."
			queue_redraw()
		"options":
			open_options()
		"resume":
			if _store != null and not _store.save.is_empty():
				resume_requested.emit()
			else:
				_status = _store.save_message if _store != null and _store.save_message != "" else "Resume/ Replay: no saved session yet."
				queue_redraw()


func _unhandled_key_input(event: InputEvent) -> void:
	if not visible or not (event is InputEventKey):
		return
	if _map_screen != null and _map_screen.visible:
		return
	var k: InputEventKey = event
	if not k.pressed or k.echo:
		return
	var key: int = k.keycode
	if _options_open:
		match key:
			KEY_UP:
				_opt_row = posmod(_opt_row - 1, OPT_ROWS.size())
				queue_redraw()
			KEY_DOWN:
				_opt_row = posmod(_opt_row + 1, OPT_ROWS.size())
				queue_redraw()
			KEY_LEFT:
				_opt_step(_opt_row, -1)
			KEY_RIGHT, KEY_ENTER, KEY_KP_ENTER, KEY_SPACE:
				_opt_step(_opt_row, 1)
			KEY_ESCAPE, KEY_F2:
				close_options()
		get_viewport().set_input_as_handled()
		return
	if _help_open:
		if key == KEY_ESCAPE or key == KEY_ENTER or key == KEY_F1 or key == KEY_SPACE:
			_help_open = false
			queue_redraw()
			get_viewport().set_input_as_handled()
		return
	if _open_field != "":
		match key:
			KEY_UP:
				_move(-1)
			KEY_DOWN:
				_move(1)
			KEY_ENTER, KEY_KP_ENTER:
				_pick(_selected)
			KEY_ESCAPE:
				_close()
			_:
				if k.unicode >= 32 and k.unicode <= 126:
					_type_jump(char(k.unicode))
		get_viewport().set_input_as_handled()
		return
	match key:
		KEY_ENTER, KEY_KP_ENTER:
			if press_start():
				get_viewport().set_input_as_handled()
		KEY_ESCAPE:
			emit_signal("back_requested")
			get_viewport().set_input_as_handled()
		KEY_LEFT:
			select_point(_point_idx - 1)
		KEY_RIGHT:
			select_point(_point_idx + 1)
		KEY_UP:
			select_train(_train_idx - 1)
		KEY_DOWN:
			select_train(_train_idx + 1)
		KEY_F1:
			_help_open = true
			queue_redraw()
		KEY_F2:
			_trigger("options")
			get_viewport().set_input_as_handled()
		KEY_F9:
			_trigger("resume")
			get_viewport().set_input_as_handled()
		KEY_SPACE:
			if _focused != "" and COMBO_FIELDS.has(_focused):
				_open(_focused)
			elif _focused == "time":
				_time_h = (_time_h + 1) % 24
				_remember()
				queue_redraw()
			elif _focused == "weather":
				_weather_i = (_weather_i + 1) % WEATHERS.size()
				_remember()
				queue_redraw()


# ------------------------------------------------------------- drawing ------
func _text(font: Font, x: float, y_top: float, s: String, fsize: float, col: Color, width: float = -1.0, align: int = HORIZONTAL_ALIGNMENT_LEFT) -> void:
	draw_string(font, Vector2(x, y_top + font.get_ascent(fsize)), s, align, width, int(round(fsize)), col)


func _wrap_height(font: Font, s: String, fsize: float, width: float) -> float:
	if s == "":
		return 0.0
	return font.get_multiline_string_size(s, HORIZONTAL_ALIGNMENT_LEFT, width, int(round(fsize))).y


func _draw_control(r: Rect2, fill: Color, border: Color) -> void:
	draw_rect(r, fill, true)
	if border.a > 0.0:
		draw_rect(Rect2(r.position.x + 0.5, r.position.y + 0.5, r.size.x - 1.0, r.size.y - 1.0), border, false, 1.0)


func _draw() -> void:
	_layout()
	var fr := _f(false)
	var fb := _f(true)
	draw_rect(Rect2(0, 0, _w, _h), BG, true)

	# ---- Left column: seven fields ----
	for f in ROW_ORDER:
		var cap: Vector2 = _fields[f]["caption"]
		var r: Rect2 = _fields[f]["rect"]
		_text(fr, cap.x, cap.y, str(CAPTIONS[f]), 12.0, TEXT_MAIN)
		_draw_control(r, FIELD_BG, FIELD_BORDER)
		# Current choice on the left, 5 px margin.
		_text(fr, r.position.x + 6.0, r.position.y + (r.size.y - fr.get_height(12.0)) * 0.5, _field_label(f), 12.0, TEXT_MAIN, r.size.x - 6.0 - 19.0)
		# Arrow button on the right: 19 px wide, grey, left border.
		var ar := Rect2(r.end.x - 1.0 - 19.0, r.position.y + 1.0, 19.0, r.size.y - 2.0)
		draw_rect(ar, BUTTON, true)
		draw_line(Vector2(ar.position.x, ar.position.y), Vector2(ar.position.x, ar.end.y), BUTTON_BORDER, 1.0)
		# Small down triangle (the Windows combo arrow); the font has no "▾" glyph.
		var ac := ar.position + ar.size * 0.5
		draw_colored_polygon(PackedVector2Array([ac + Vector2(-3.5, -1.5), ac + Vector2(3.5, -1.5), ac + Vector2(0.0, 2.5)]), TEXT_MAIN)
	# Hint text under the fields (margin-top 6, 11 px, dim).
	var last: Rect2 = _fields["weather"]["rect"]
	var hint_y: float = last.end.y + 7.0 + 6.0
	draw_multiline_string(fr, Vector2(18.0, hint_y + fr.get_ascent(11.0)), HINT, HORIZONTAL_ALIGNMENT_LEFT, 340.0, 11, -1, TEXT_DIM)

	# ---- Right column: white details panel ----
	var d := _details_rect
	_draw_control(d, LIST_BG, BORDER)
	var dx: float = d.position.x + 11.0
	var dw: float = d.size.x - 22.0
	var dy: float = d.position.y + 11.0
	var pt := get_selected_point()
	var tr: Dictionary = _trains[_train_idx] if _train_idx >= 0 and _train_idx < _trains.size() else {}
	var route_name: String = str(pt.get("name", "")) if not pt.is_empty() else ""
	var train_name: String = _clean_name(str(tr.get("name", "")))
	var start_label: String = _point_field(pt, "start")
	var heading_label: String = _point_field(pt, "heading")
	var veh: Array = tr.get("vehicles", [])
	var length_m: float = float(tr.get("length_m", 0.0))
	var specs := "Number: %s\nVehicles: %d   Length: %.0f m   Max. speed: %.0f km/h" % [
		str(tr.get("number", "")), veh.size(), length_m, float(tr.get("max_speed_kmh", 0.0))]
	var path_line := "Starting at: %s\nHeading to: %s" % [start_label, heading_label]
	var lines := [
		{"t": ("Route: %s" % route_name) if route_name != "" else "Route: (none)", "bold": true, "size": 13.0},
		{"t": str(pt.get("description", "")), "bold": false, "size": 12.5},
		{"t": "Activity: Explore Route", "bold": true, "size": 13.0},
		{"t": "Free drive. Pick a start point and direction. No schedule is forced.", "bold": false, "size": 12.5},
		{"t": ("Locomotive / consist: %s" % train_name) if train_name != "" else "Locomotive / consist: (none)", "bold": true, "size": 13.0},
		{"t": str(tr.get("description", "")), "bold": false, "size": 12.5},
		{"t": specs, "bold": false, "size": 12.5},
		{"t": path_line, "bold": false, "size": 12.5},
		{"t": ("Content: OpenStreetMap + Copernicus DEM" if not pt.is_empty() else ""), "bold": false, "size": 12.0},
	]
	for ln in lines:
		var txt: String = str(ln["t"])
		var b: bool = bool(ln["bold"])
		var sz: float = float(ln["size"])
		var ff := fb if b else fr
		if txt == "":
			dy += ff.get_height(sz) + 2.0
			continue
		# Each line in the Rust panel is its own text block; wrap long ones to the panel width.
		if txt.contains("\n"):
			draw_multiline_string(ff, Vector2(dx, dy + ff.get_ascent(sz)), txt, HORIZONTAL_ALIGNMENT_LEFT, dw, int(round(sz)), -1, TEXT_MAIN)
			dy += ff.get_multiline_string_size(txt, HORIZONTAL_ALIGNMENT_LEFT, dw, int(round(sz))).y + 2.0
		else:
			var th: float = ff.get_height(sz)
			if ff.get_string_size(txt, HORIZONTAL_ALIGNMENT_LEFT, -1, int(round(sz))).x > dw:
				draw_multiline_string(ff, Vector2(dx, dy + ff.get_ascent(sz)), txt, HORIZONTAL_ALIGNMENT_LEFT, dw, int(round(sz)), -1, TEXT_MAIN)
				dy += ff.get_multiline_string_size(txt, HORIZONTAL_ALIGNMENT_LEFT, dw, int(round(sz))).y + 2.0
			else:
				_text(ff, dx, dy, txt, sz, TEXT_MAIN, dw)
				dy += th + 2.0
	if _status != "":
		var sy: float = d.end.y - 12.0 - fr.get_height(12.0)
		draw_multiline_string(fr, Vector2(dx, sy + fr.get_ascent(12.0)), _status, HORIZONTAL_ALIGNMENT_LEFT, dw, 12, -1, TEXT_ERROR)

	# ---- Bottom bar: brand and buttons ----
	var brand_y: float = _bar_y + 36.0 - fb.get_height(18.0) - 1.0 - fr.get_height(10.5)
	_text(fb, 18.0, brand_y, "Open World Train Sim", 18.0, BRAND_COL)
	_text(fr, 18.0, brand_y + fb.get_height(18.0) + 1.0, _subtext(), 10.5, TEXT_DIM)
	for b in _buttons:
		var r: Rect2 = b["rect"]
		var primary: bool = bool(b["primary"])
		var hovered: bool = _hover == "button:" + str(b["id"])
		var fill: Color = BUTTON_HOVER if hovered else BUTTON
		_draw_control(r, fill, BUTTON_BORDER)
		var ff := fb if primary else fr
		var sz: float = 13.0
		var tw: float = ff.get_string_size(str(b["label"]), HORIZONTAL_ALIGNMENT_LEFT, -1, 13).x
		var tx: float = r.position.x + (r.size.x - tw) * 0.5
		var ty: float = r.position.y + (r.size.y - ff.get_height(sz)) * 0.5
		_text(ff, tx, ty, str(b["label"]), sz, TEXT_MAIN)

	# ---- Footer hint ----
	var foot_y: float = _bar_y + 36.0 + 10.0
	_text(fr, 18.0, foot_y, FOOTER, 10.5, TEXT_DIM)

	# ---- Open drop-down list (above everything, 100% field width) ----
	if _open_field != "" and _list_rect.size.y > 0.0:
		var lr := _list_rect
		_draw_control(lr, LIST_BG, FIELD_BORDER)
		var items := _choices(_open_field)
		var start: int = _scroll
		var end: int = mini(start + COMBO_ROWS, items.size())
		var inner := Rect2(lr.position.x + 3.0, lr.position.y + 3.0, lr.size.x - 6.0, lr.size.y - 6.0)
		if items.is_empty():
			_text(fr, inner.position.x + 6.0, inner.position.y + 3.0, "No choices", 12.0, TEXT_DIM)
		for i in range(start, end):
			var rr := Rect2(inner.position.x, inner.position.y + (i - start) * ROW_H, inner.size.x, ROW_H)
			var sel: bool = i == _selected
			var hov: bool = _hover == "row:%d" % i
			if sel:
				draw_rect(rr, SELECTED_HOVER if hov else SELECTED, true)
			elif hov:
				draw_rect(rr, BUTTON_HOVER, true)
			var lbl: String = str(items[i])
			if lbl.length() > 56:
				lbl = lbl.substr(0, 55) + "…"
			_text(fr, rr.position.x + 6.0, rr.position.y + (ROW_H - fr.get_height(12.5)) * 0.5, lbl, 12.5, WHITE if sel else TEXT_MAIN, rr.size.x - 12.0)

	# ---- Key commands panel (F1 / Key Commands) ----
	if _help_open:
		draw_rect(Rect2(0, 0, _w, _h), Color(0, 0, 0, 0.25), true)
		var hw := 600.0
		var hh := 360.0
		var hr := Rect2((_w - hw) * 0.5, (_h - hh) * 0.5, hw, hh)
		_draw_control(hr, BG, BORDER)
		_text(fb, hr.position.x + 14.0, hr.position.y + 12.0, "Key Commands", 14.0, TEXT_MAIN)
		var help := "Driving:  W / S throttle up / down   D brake apply   A brake release\n          R reverser   Space horn   E emergency   H lights\n          C camera   1 cab   2 chase   3 side   F12 hide HUD   F3 FPS counter\nCab look: hold right mouse button and move the mouse to look around;  V: look ahead.\nMenu:     Enter Start   Esc Quit   Left/Right route   Up/Down train\n          Click a box to open its list; Up/Down move, Enter pick, Esc close\nClick anywhere to close."
		draw_multiline_string(fr, Vector2(hr.position.x + 14.0, hr.position.y + 40.0 + fr.get_ascent(12.5)), help, HORIZONTAL_ALIGNMENT_LEFT, hw - 28.0, 12.5, -1, TEXT_MAIN)

	# ---- Options dialog (F2 / Options...) ----
	if _options_open:
		draw_rect(Rect2(0, 0, _w, _h), Color(0, 0, 0, 0.25), true)
		var p := _options_panel()
		_draw_control(p, BG, BORDER)
		_text(fb, p.position.x + 16.0, p.position.y + 12.0, "Options", 17.0, TEXT_MAIN)
		var list: Rect2 = _opt_row_rects(0)["list"]
		_draw_control(list, LIST_BG, FIELD_BORDER)
		for i in range(OPT_ROWS.size()):
			var rr := _opt_row_rects(i)
			var ry: float = list.position.y + 3.0 + float(i) * 31.0
			if i == _opt_row:
				draw_rect(Rect2(list.position.x + 3.0, ry, list.size.x - 6.0, 31.0), Color(0.898, 0.945, 0.984), true)
			_text(fr, list.position.x + 10.0, ry + (31.0 - fr.get_height(12.0)) * 0.5, str(OPT_ROWS[i]["caption"]), 12.0, TEXT_MAIN)
			for which in ["minus", "plus"]:
				var br: Rect2 = rr[which]
				var hov: bool = _opt_hover == ("opt_minus:%d" % i if which == "minus" else "opt_plus:%d" % i)
				_draw_control(br, BUTTON_HOVER if hov else BUTTON, BUTTON_BORDER)
				_text(fr, br.position.x, br.position.y + (br.size.y - fr.get_height(12.0)) * 0.5, "-" if which == "minus" else "+", 12.0, TEXT_MAIN, br.size.x, HORIZONTAL_ALIGNMENT_CENTER)
			var vr: Rect2 = rr["value"]
			_text(fr, vr.position.x, vr.position.y + (vr.size.y - fr.get_height(12.0)) * 0.5, _opt_value(str(OPT_ROWS[i]["key"])), 12.0, TEXT_MAIN, vr.size.x, HORIZONTAL_ALIGNMENT_CENTER)
			if i + 1 < OPT_ROWS.size():
				draw_line(Vector2(list.position.x + 6.0, ry + 31.0), Vector2(list.end.x - 6.0, ry + 31.0), Color(0.88, 0.88, 0.88), 1.0)
		var bk: Rect2 = _opt_row_rects(0)["back"]
		_draw_control(bk, BUTTON, BUTTON_BORDER)
		_text(fr, bk.position.x, bk.position.y + (bk.size.y - fr.get_height(13.0)) * 0.5, "Back", 13.0, TEXT_MAIN, bk.size.x, HORIZONTAL_ALIGNMENT_CENTER)
		_text(fr, p.position.x + 16.0, bk.position.y + (bk.size.y - fr.get_height(10.5)) * 0.5, "Up/Down: row.  Left/Right: change.  Esc: close.  Saved in settings.ron.", 10.5, TEXT_DIM)
