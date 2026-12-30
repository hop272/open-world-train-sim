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
signal open_world_requested

const FONT_REGULAR := "res://ui/fonts/LiberationSans-Regular.ttf"
const FONT_BOLD := "res://ui/fonts/LiberationSans-Bold.ttf"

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
const WEATHERS := ["Clear", "Overcast, rain", "Fog", "Snow"]
const WEATHER_KEYS := ["Clear", "Rain", "Fog", "Snow"]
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
const OwConditions = preload("res://core/ow_conditions.gd")
const TrackSource = preload("res://trains/scripts/track_source.gd")
var _time_h := 12.0
var _weather_i := 0
var _open_field := ""
var _focused := ""
var _hover := ""
var _selected := 0
var _scroll := 0
var _type_buf := ""
var _status := ""
var _help_open := false
var _store = null
var _options_open := false
var options_only := false
var _opt_row := 0
var _opt_hover := ""
var _opt_rect := Rect2()
var _browser_open := false
var _browser_path := ""
var _browser_entries: Array = []
var _browser_sel := 0
var _browser_scroll := 0
var _browser_message := ""
var _folder_status := ""
var _os_status := "OS maps data: not downloaded (download hook comes in a later job)."
var _nwr_status := "NWR Track Model: not set."
var _nwr_lines: Array = []
var _nwr = null
var _browser_mode := "folder"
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
		_time_h = fposmod(float(_store.settings.get("time_of_day", 12.0)), 24.0)
		if str(_store.settings.get("ow_time_mode", "Live")) == "Fixed":
			_time_h = fposmod(float(_store.settings.get("ow_fixed_hour", _time_h)), 24.0)
		var wl := str(_store.settings.get("weather", "Clear")).strip_edges().to_lower()
		var wv := "Clear"
		if wl == "rain" or wl == "overcast, rain" or wl == "overcast" or wl == "cloudy":
			wv = "Rain"
		elif wl == "fog":
			wv = "Fog"
		elif wl == "snow":
			wv = "Snow"
		var wi: int = WEATHER_KEYS.find(wv)
		_weather_i = wi if wi >= 0 else 0
	_train_idx = clampi(_train_idx, 0, maxi(0, _trains.size() - 1))
	_point_idx = clampi(_point_idx, 0, maxi(0, _points.size() - 1))
	_open_field = ""
	_focused = ""
	_status = ""
	_options_open = false
	_scan_openrails_folder()
	_nwr_sync()
	sync_from_store()
	queue_redraw()


# NWR Track Model: open the remembered zip (or clear) and build the status lines.
func _nwr_sync() -> void:
	if not ClassDB.class_exists("OWNwr"):
		_nwr = null
		_nwr_status = "NWR Track Model: the OWNwr reader is not loaded in this build."
		_nwr_lines = [_nwr_status, "File: (none)"]
		return
	if _nwr == null:
		_nwr = ClassDB.instantiate("OWNwr")
	var z := ""
	if _store != null:
		z = str(_store.settings.get("nwr_zip", "")).strip_edges()
	if z == "":
		_nwr.close()
		_nwr_status = "NWR Track Model: no zip chosen. Choose the Track Model zip to make NWR the top rail source. Without it Britain uses OpenStreetMap rail. Network Rail Track Model data (c) Network Rail, Open Government Licence v3.0."
		_nwr_lines = ["NWR Track Model: not set (OpenStreetMap rail is used). Choose a Track Model .zip.", "File: (none chosen)  Credit: Network Rail Track Model (c) Network Rail, Open Government Licence v3.0."]
		return
	var info: Dictionary = _nwr.open(z, TrackSource.cache_dir())
	if bool(info.get("ok", false)):
		var nlinks := int(info.get("links", 0))
		var nnodes := int(info.get("nodes", 0))
		var nsw := int(info.get("switches", 0))
		var ndi := int(info.get("diamonds", 0))
		_nwr_status = "NWR Track Model: %d links, %d nodes (%d switch, %d diamond)%s; %s; index %s at %s; %s" % [nlinks, nnodes, nsw, ndi, ", links carry heights" if bool(info.get("has_z", false)) else ", no link heights (DEM profile)", z, "reused" if bool(info.get("index_hit", false)) else "built", str(info.get("index_path", "")), ownwr_credit()]
		_nwr_lines = ["NWR Track Model: %d links, %d nodes (%d switch, %d diamond) - %s" % [nlinks, nnodes, nsw, ndi, "links carry heights" if bool(info.get("has_z", false)) else "DEM profile (no link heights)"], "File: %s  |  index %s (%d ms)" % [z, "reused" if bool(info.get("index_hit", false)) else "built", int(round(float(info.get("open_ms", 0.0))))]]
		print("[options] %s" % _nwr_status)
	else:
		_nwr_status = str(info.get("error", "NWR: could not read the zip"))
		_nwr_lines = ["NWR Track Model error: %s" % _nwr_status, "File: %s" % z]
		print("[options] NWR import failed: %s" % _nwr_status)


func ownwr_credit() -> String:
	return "Network Rail Track Model (c) Network Rail, Open Government Licence v3.0."


# Keep the last train, route and start point in settings.ron.
func _remember() -> void:
	if _store == null:
		return
	_store.settings["selected_train"] = _train_idx
	_store.settings["selected_route"] = _point_idx
	_store.settings["selected_activity"] = 0
	_store.settings["selected_start"] = str(get_selected_point().get("id", ""))
	_store.settings["time_of_day"] = fposmod(float(_time_h), 24.0)
	_store.settings["weather"] = WEATHER_KEYS[_weather_i]
	_store.save_settings()


# Read Time and Weather back from settings (F7/F8/Y, Open World controls).
func sync_from_store() -> void:
	if _store == null:
		return
	var s: Dictionary = _store.settings
	if str(s.get("ow_time_mode", "Live")) == "Fixed":
		_time_h = fposmod(float(s.get("ow_fixed_hour", 12.0)), 24.0)
	else:
		_time_h = fposmod(float(s.get("time_of_day", 12.0)), 24.0)
	var wl := str(s.get("weather", "Clear")).strip_edges().to_lower()
	var wv := "Clear"
	if wl == "rain" or wl == "overcast, rain" or wl == "overcast" or wl == "cloudy":
		wv = "Rain"
	elif wl == "fog":
		wv = "Fog"
	elif wl == "snow":
		wv = "Snow"
	var wi: int = WEATHER_KEYS.find(wv)
	_weather_i = wi if wi >= 0 else 0
	if _store != null:
		var folder := str(s.get("openrails_folder", "")).strip_edges()
		if _folder_status == "":
			_folder_status = "Folder: not set" if folder == "" else "Folder: %s" % folder
	queue_redraw()


func _step_menu_time(delta: float) -> void:
	if _store == null:
		return
	_time_h = fposmod(float(_time_h) + delta * 0.5, 24.0)
	OwConditions.set_menu_time(_store, _time_h)
	_store.settings["weather"] = WEATHER_KEYS[_weather_i]
	_store.save_settings()
	open_field_close()
	options_changed.emit()
	queue_redraw()


func _step_menu_weather(delta: int) -> void:
	if _store == null:
		return
	_weather_i = posmod(_weather_i + delta, WEATHER_KEYS.size())
	OwConditions.set_menu_weather(_store, WEATHER_KEYS[_weather_i])
	_store.save_settings()
	open_field_close()
	options_changed.emit()
	queue_redraw()


func open_field_close() -> void:
	_open_field = ""


func _subtext() -> String:
	if _store != null:
		return _store.resume_info()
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
		return str(p.get("start_name", ""))
	if key == "heading":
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
		return OwConditions.format_time_of_day(float(_time_h))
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
	{"key": "fsr", "caption": "FSR upscaling"},
	{"key": "sharpen", "caption": "RCAS sharpening"},
	{"key": "sharpen_amount", "caption": "Sharpen strength"},
	{"key": "motion_blur", "caption": "Motion blur"},
	{"key": "particles", "caption": "Particles (smoke, spray, rain)"},
	{"key": "film_look", "caption": "Vignette & film grain"},
	{"key": "light_shafts", "caption": "Light shafts & lamp beams"},
	{"key": "master_volume", "caption": "Sound volume"},
	{"key": "mouse_sensitivity", "caption": "Mouse sensitivity"},
	{"key": "speed_unit", "caption": "Speed units"},
	{"key": "enforce_speed_limit", "caption": "Speed limit assist"},
	{"key": "aws_enabled", "caption": "AWS signal warning"},
	{"key": "time_of_day", "caption": "Time of day"},
	{"key": "weather", "caption": "Weather"},
	{"key": "use_osm_openworld", "caption": "Use OSM in Open World"},
	{"key": "map_source", "caption": "Map source"},
	{"key": "ow_time_mode", "caption": "Time (Live / Fixed / Running)", "right": true},
	{"key": "ow_fixed_hour", "caption": "Fixed hour (24 hour clock)", "right": true},
	{"key": "ow_start_hour", "caption": "Running start hour", "right": true},
	{"key": "ow_time_speed", "caption": "Running speed", "right": true},
	{"key": "ow_weather_pick", "caption": "Weather (Live or preset)", "right": true},
	{"key": "ow_wind_ms", "caption": "Wind", "right": true},
	{"key": "ow_visibility_m", "caption": "Visibility", "right": true},
]
const OPT_LEFT_COUNT := 17
const OPT_OW_PRESETS := ["Live", "clear", "partly cloudy", "overcast", "rain", "heavy rain", "snow", "fog", "thunder"]


func open_options() -> void:
	_options_open = true
	_nwr_sync()
	_opt_row = 0
	_opt_hover = ""
	_open_field = ""
	_help_open = false
	_browser_open = false
	queue_redraw()


func close_options() -> void:
	_options_open = false
	_browser_open = false
	queue_redraw()


func _opt_value(key: String) -> String:
	if _store == null:
		return ""
	var s: Dictionary = _store.settings
	match key:
		"quality":
			return str(s.get("quality", "Medium"))
		"fsr":
			return "On" if bool(s.get("fsr", false)) else "Off"
		"sharpen":
			return "On" if bool(s.get("sharpen", true)) else "Off"
		"sharpen_amount":
			return "%.2f" % float(s.get("sharpen_amount", 0.35))
		"motion_blur":
			return "On" if bool(s.get("motion_blur", true)) else "Off"
		"particles":
			return str(s.get("particles", "Full"))
		"film_look":
			return "On" if bool(s.get("film_look", true)) else "Off"
		"light_shafts":
			return "On" if bool(s.get("light_shafts", true)) else "Off"
		"master_volume":
			return "%d %%" % int(round(float(s.get("master_volume", 0.8)) * 100.0))
		"mouse_sensitivity":
			return "%.2fx" % float(s.get("mouse_sensitivity", 1.0))
		"speed_unit":
			return "km/h" if str(s.get("speed_unit", "Kmh")) == "Kmh" else "mph"
		"enforce_speed_limit":
			return "On" if bool(s.get("enforce_speed_limit", true)) else "Off"
		"aws_enabled":
			return "On" if bool(s.get("aws_enabled", false)) else "Off"
		"time_of_day":
			return OwConditions.format_time_of_day(float(s.get("time_of_day", 12.0)))
		"weather":
			var wl: String = str(s.get("weather", "Clear"))
			return str({"Clear": "Clear", "Rain": "Overcast, rain", "Fog": "Fog", "Snow": "Snow"}.get(wl, wl))
		"use_osm_openworld":
			return "On" if bool(s.get("use_osm_openworld", true)) else "Off (NWR + OS + DEM only)"
		"map_source":
			return str(s.get("map_source", "All"))
		"ow_time_mode":
			return OwConditions.time_choice_label(s)
		"ow_fixed_hour":
			return OwConditions.format_time_of_day(float(s.get("ow_fixed_hour", 14.0)))
		"ow_start_hour":
			return OwConditions.format_time_of_day(float(s.get("ow_start_hour", 8.0)))
		"ow_time_speed":
			return OwConditions.format_clock_speed(float(s.get("ow_time_speed", 1.0)))
		"ow_weather_pick":
			return OwConditions.weather_choice_label(s)
		"ow_wind_ms":
			return "%.0f m/s" % float(s.get("ow_wind_ms", 2.0))
		"ow_visibility_m":
			return OwConditions.format_visibility(float(s.get("ow_visibility_m", 24000.0)))
	return ""


func _ow_time_now_text() -> String:
	if _store == null:
		return ""
	var s: Dictionary = _store.settings
	var mode := str(s.get("ow_time_mode", "Live"))
	if mode == "Live":
		return "Live real time - now %s" % OwConditions.format_time_of_day(OwConditions.now_unix() / 3600.0)
	var pt := get_selected_point()
	var lon: float = float(pt.get("lon", -3.9343)) if not pt.is_empty() else -3.9343
	var rep := OwConditions.read_report_file(OwConditions.cache_path(_store.data_dir()))
	var tz: int = int(rep.get("_utc_offset_s", 0)) if not rep.is_empty() else 0
	var t: Dictionary = OwConditions.resolve_time(mode, float(s.get("ow_fixed_hour", 14.0)), float(s.get("ow_start_hour", 8.0)), float(s.get("ow_time_speed", 1.0)), 0.0, OwConditions.now_unix(), lon, tz)
	return "%s - now %s" % [OwConditions.time_choice_label(s), OwConditions.format_time_of_day(float(t.get("local_time", 0.0)))]


func _ow_weather_now_text() -> String:
	if _store == null:
		return ""
	var s: Dictionary = _store.settings
	if str(s.get("ow_weather_mode", "Live")) == "Preset":
		return "Fixed weather: %s" % OwConditions.preset_label(str(s.get("ow_weather_preset", "clear")))
	var rep := OwConditions.read_report_file(OwConditions.cache_path(_store.data_dir()))
	if not rep.is_empty():
		return "Open-Meteo cache (%s) at %.2f, %.2f" % [str(rep.get("_observation_time", "")), float(rep.get("_lat", 0.0)), float(rep.get("_lon", 0.0))]
	return "Live weather: waiting for first report"


func _opt_step(row: int, delta: int) -> void:
	if _store == null or row < 0 or row >= OPT_ROWS.size():
		return
	var key: String = str(OPT_ROWS[row]["key"])
	var s: Dictionary = _store.settings
	match key:
		"quality":
			var i: int = OPT_QUALITIES.find(str(s.get("quality", "Medium")))
			s["quality"] = OPT_QUALITIES[posmod((i if i >= 0 else 1) + delta, OPT_QUALITIES.size())]
		"fsr":
			s["fsr"] = not bool(s.get("fsr", false))
		"sharpen":
			s["sharpen"] = not bool(s.get("sharpen", true))
		"sharpen_amount":
			var sa: float = snappedf(float(s.get("sharpen_amount", 0.35)) + 0.05 * float(delta), 0.01)
			s["sharpen_amount"] = clampf(sa, 0.0, 1.0)
		"motion_blur":
			s["motion_blur"] = not bool(s.get("motion_blur", true))
		"particles":
			var pmodes := ["Full", "Reduced", "Off"]
			var pi: int = pmodes.find(str(s.get("particles", "Full")))
			s["particles"] = pmodes[posmod((pi if pi >= 0 else 0) + delta, pmodes.size())]
		"film_look":
			s["film_look"] = not bool(s.get("film_look", true))
		"light_shafts":
			s["light_shafts"] = not bool(s.get("light_shafts", true))
		"master_volume":
			s["master_volume"] = clampf(snappedf(float(s.get("master_volume", 0.8)) + 0.05 * float(delta), 0.05), 0.0, 1.0)
		"mouse_sensitivity":
			s["mouse_sensitivity"] = clampf(snappedf(float(s.get("mouse_sensitivity", 1.0)) + 0.1 * float(delta), 0.01), 0.2, 4.0)
		"speed_unit":
			s["speed_unit"] = "Mph" if str(s.get("speed_unit", "Kmh")) == "Kmh" else "Kmh"
		"enforce_speed_limit":
			s["enforce_speed_limit"] = not bool(s.get("enforce_speed_limit", true))
		"aws_enabled":
			s["aws_enabled"] = not bool(s.get("aws_enabled", false))
		"time_of_day":
			var h: float = fposmod(float(s.get("time_of_day", 12.0)) + 0.5 * float(delta), 24.0)
			OwConditions.set_menu_time(_store, h)
			_time_h = h
		"weather":
			var wkeys := ["Clear", "Rain", "Fog", "Snow"]
			var wi: int = wkeys.find(str(s.get("weather", "Clear")))
			var wname: String = wkeys[posmod((wi if wi >= 0 else 0) + delta, 4)]
			OwConditions.set_menu_weather(_store, wname)
			_weather_i = posmod(_weather_i + delta, 4)
		"use_osm_openworld":
			s["use_osm_openworld"] = not bool(s.get("use_osm_openworld", true))
		"map_source":
			var msrc := ["All", "NWR only", "OSM only"]
			var mi2: int = msrc.find(str(s.get("map_source", "All")))
			s["map_source"] = msrc[posmod((mi2 if mi2 >= 0 else 0) + delta, 3)]
			print("[options] map source: %s" % str(s["map_source"]))
		"ow_time_mode":
			var modes := ["Live", "Fixed", "Running"]
			var mi: int = modes.find(str(s.get("ow_time_mode", "Live")))
			s["ow_time_mode"] = modes[posmod((mi if mi >= 0 else 0) + delta, 3)]
			if str(s["ow_time_mode"]) == "Fixed":
				s["time_of_day"] = float(s.get("ow_fixed_hour", 14.0))
				_time_h = float(s["time_of_day"])
		"ow_fixed_hour":
			var fh: float = fposmod(float(s.get("ow_fixed_hour", 14.0)) + 0.5 * float(delta), 24.0)
			s["ow_fixed_hour"] = fh
			s["time_of_day"] = fh
			s["ow_time_mode"] = "Fixed"
			_time_h = fh
		"ow_start_hour":
			s["ow_start_hour"] = fposmod(float(s.get("ow_start_hour", 8.0)) + 0.5 * float(delta), 24.0)
		"ow_time_speed":
			var sp: Array = OwConditions.OW_CLOCK_SPEEDS
			var si: int = 0
			for k in range(sp.size()):
				if absf(float(sp[k]) - float(s.get("ow_time_speed", 1.0))) < 0.01:
					si = k
					break
			s["ow_time_speed"] = float(sp[posmod(si + delta, sp.size())])
		"ow_weather_pick":
			var cur := 0
			if str(s.get("ow_weather_mode", "Live")) == "Preset":
				var pi: int = OPT_OW_PRESETS.find(str(s.get("ow_weather_preset", "clear")).to_lower())
				cur = pi if pi > 0 else 1
			var ni: int = posmod(cur + delta, OPT_OW_PRESETS.size())
			if ni == 0:
				s["ow_weather_mode"] = "Live"
			else:
				var pn: String = OPT_OW_PRESETS[ni]
				s["ow_weather_mode"] = "Preset"
				s["ow_weather_preset"] = pn
				var pst: Dictionary = OwConditions.preset(pn)
				if not pst.is_empty():
					s["ow_wind_ms"] = float(pst.get("wind_ms", 2.0))
					s["ow_visibility_m"] = float(pst.get("visibility_m", 24000.0))
				for wk in ["clear", "rain", "fog", "snow"]:
					if pn == wk:
						s["weather"] = wk.capitalize()
						_weather_i = ["Clear", "Rain", "Fog", "Snow"].find(wk.capitalize())
		"ow_wind_ms":
			s["ow_weather_mode"] = "Preset"
			s["ow_wind_ms"] = clampf(float(s.get("ow_wind_ms", 2.0)) + float(delta), 0.0, 40.0)
		"ow_visibility_m":
			s["ow_weather_mode"] = "Preset"
			s["ow_visibility_m"] = clampf(float(s.get("ow_visibility_m", 24000.0)) + 500.0 * float(delta), 40.0, 40000.0)
	_store.save_settings()
	options_changed.emit()
	sync_from_store()
	_opt_row = row
	queue_redraw()
func _options_panel() -> Rect2:
	var pw: float = minf(1220.0, _w - 24.0)
	var ph: float = minf(664.0, _h - 20.0)
	return Rect2((_w - pw) * 0.5, (_h - ph) * 0.5, pw, ph)


# All Options rects: rows 0..15 left, Open World rows right, buttons, folder block.
func _opt_geom() -> Dictionary:
	var p := _options_panel()
	var lx: float = p.position.x + 18.0
	var top: float = p.position.y + 48.0
	var lw := 520.0
	var rx: float = lx + lw + 16.0
	var rw: float = p.end.x - 18.0 - rx
	var rows: Array = []
	rows.resize(OPT_ROWS.size())
	for i in range(OPT_LEFT_COUNT):
		var y: float = top + float(i) * 25.0
		var plus := Rect2(lx + lw - 24.0, y + 2.0, 22.0, 21.0)
		var val := Rect2(plus.position.x - 4.0 - 150.0, y + 0.0, 150.0, 25.0)
		var minus := Rect2(val.position.x - 4.0 - 22.0, y + 2.0, 22.0, 21.0)
		rows[i] = {"minus": minus, "value": val, "plus": plus, "row": Rect2(lx, y, lw, 25.0), "y": y, "caption_x": lx + 6.0}
	var lb: float = top + float(OPT_LEFT_COUNT) * 25.0 + 3.0
	var btns := {}
	btns["folder_browse"] = Rect2(lx + lw - 70.0 - 4.0 - 70.0, lb + 4.0, 70.0, 22.0)
	btns["folder_reload"] = Rect2(lx + lw - 70.0, lb + 4.0, 70.0, 22.0)
	btns["os_data"] = Rect2(lx + lw - 150.0, lb + 68.0, 150.0, 22.0)
	var rt: float = top
	for j in range(4):
		var i2: int = OPT_LEFT_COUNT + j
		var y2: float = rt + 26.0 + float(j) * 27.0
		var plus2 := Rect2(rx + rw - 22.0, y2 + 3.0, 22.0, 22.0)
		var val2 := Rect2(plus2.position.x - 4.0 - 136.0, y2 + 2.0, 136.0, 24.0)
		var minus2 := Rect2(val2.position.x - 4.0 - 22.0, y2 + 3.0, 22.0, 22.0)
		rows[i2] = {"minus": minus2, "value": val2, "plus": plus2, "row": Rect2(rx, y2, rw, 27.0), "y": y2, "caption_x": rx + 6.0}
	var tafter: float = rt + 26.0 + 4.0 * 27.0
	btns["time_live"] = Rect2(rx + rw - 116.0, tafter + 2.0, 116.0, 22.0)
	var wt: float = tafter + 66.0
	for j in range(3):
		var i3: int = OPT_LEFT_COUNT + 4 + j
		var y3: float = wt + 26.0 + float(j) * 27.0
		var plus3 := Rect2(rx + rw - 22.0, y3 + 3.0, 22.0, 22.0)
		var val3 := Rect2(plus3.position.x - 4.0 - 136.0, y3 + 2.0, 136.0, 24.0)
		var minus3 := Rect2(val3.position.x - 4.0 - 22.0, y3 + 3.0, 22.0, 22.0)
		rows[i3] = {"minus": minus3, "value": val3, "plus": plus3, "row": Rect2(rx, y3, rw, 27.0), "y": y3, "caption_x": rx + 6.0}
	var wafter: float = wt + 26.0 + 3.0 * 27.0
	btns["weather_live"] = Rect2(rx + rw - 140.0, wafter + 2.0, 140.0, 22.0)
	var nwr_y: float = wafter + 118.0
	btns["nwr_site"] = Rect2(rx + 6.0, nwr_y + 26.0, 104.0, 22.0)
	btns["nwr_zip"] = Rect2(rx + 116.0, nwr_y + 26.0, 172.0, 22.0)
	btns["back"] = Rect2(p.end.x - 18.0 - 88.0, p.end.y - 14.0 - 28.0, 88.0, 28.0)
	return {"panel": p, "rows": rows, "buttons": btns, "lb": lb, "rt": rt, "tafter": tafter, "wt": wt, "wafter": wafter, "nwr_y": nwr_y, "lx": lx, "rx": rx, "lw": lw, "rw": rw, "top": top}


func _opt_row_rects(row: int) -> Dictionary:
	var g := _opt_geom()
	return (g["rows"] as Array)[clampi(row, 0, OPT_ROWS.size() - 1)]


func _opt_hit(pos: Vector2) -> Dictionary:
	if not _options_open:
		return {}
	if _browser_open:
		var bp := Rect2((_w - 760.0) * 0.5, (_h - 460.0) * 0.5, 760.0, 460.0)
		if not bp.has_point(pos):
			return {"kind": "panel"}
		var list := Rect2(bp.position.x + 14.0, bp.position.y + 76.0, bp.size.x - 28.0, 300.0)
		if list.has_point(pos):
			var rowi: int = int((pos.y - list.position.y - 4.0) / 24.0) + _browser_scroll
			if rowi >= 0 and rowi < _browser_entries.size():
				return {"kind": "browser_row", "index": rowi}
			return {"kind": "panel"}
		var bb := {
			"browser_up": Rect2(bp.end.x - 14.0 - 110.0 - 130.0 - 130.0 - 24.0, bp.end.y - 14.0 - 28.0, 110.0, 28.0),
			"browser_use": Rect2(bp.end.x - 14.0 - 130.0 - 130.0, bp.end.y - 14.0 - 28.0, 130.0, 28.0),
			"browser_cancel": Rect2(bp.end.x - 14.0 - 130.0, bp.end.y - 14.0 - 28.0, 130.0, 28.0),
		}
		for k in bb.keys():
			if (bb[k] as Rect2).has_point(pos):
				return {"kind": "button", "id": k}
		return {"kind": "panel"}
	var g := _opt_geom()
	var rows: Array = g["rows"]
	for i in range(rows.size()):
		var rr: Dictionary = rows[i]
		if (rr["minus"] as Rect2).has_point(pos):
			return {"kind": "minus", "row": i}
		if (rr["plus"] as Rect2).has_point(pos):
			return {"kind": "plus", "row": i}
		if (rr["value"] as Rect2).has_point(pos):
			return {"kind": "plus", "row": i}
		if i == 9 or i == 10:
			if (rr["row"] as Rect2).has_point(pos):
				return {"kind": "plus", "row": i}
	var btns: Dictionary = g["buttons"]
	for k in btns.keys():
		if (btns[k] as Rect2).has_point(pos):
			return {"kind": "button", "id": k}
	return {"kind": "panel"}


func _browser_load(path: String) -> void:
	_browser_path = path
	_browser_entries.clear()
	_browser_sel = 0
	_browser_scroll = 0
	var d := DirAccess.open(path)
	if d == null:
		_browser_message = "Cannot open %s" % path
		return
	var parent := path.get_base_dir()
	if parent != path and parent != "" and parent != ".":
		_browser_entries.append({"name": "..", "path": parent, "dir": true})
	var dirs: Array = []
	for f in d.get_directories():
		dirs.append(f)
	dirs.sort()
	for dd in dirs:
		_browser_entries.append({"name": "%s/" % str(dd), "path": path.path_join(str(dd)), "dir": true})
	if _browser_mode == "nwr_zip":
		var zips: Array = []
		for f in d.get_files():
			if str(f).to_lower().ends_with(".zip"):
				zips.append(f)
		zips.sort()
		for zf in zips:
			_browser_entries.append({"name": str(zf), "path": path.path_join(str(zf)), "dir": false})
		_browser_message = "Click a folder to open it, or a .zip file to import the NWR Track Model.  Up/Down: pick.  Enter/Use: pick.  Backspace: up.  Esc: cancel."
	else:
		_browser_message = "Click a folder to open it.  Up/Down: pick.  Enter/Use: use this folder.  Backspace: up.  Esc: cancel."


func _browser_open_at(mode: String = "folder") -> void:
	if _store == null:
		return
	_browser_mode = mode
	var start := ""
	if mode == "nwr_zip":
		var z := str(_store.settings.get("nwr_zip", "")).strip_edges()
		if z != "":
			start = z.get_base_dir()
	else:
		start = str(_store.settings.get("openrails_folder", "")).strip_edges()
	if start == "" or not DirAccess.dir_exists_absolute(start):
		start = OS.get_environment("HOME")
	if start == "":
		start = "res://"
	_browser_open = true
	_browser_mode = mode
	_browser_load(start)
	queue_redraw()


func _browser_enter(index: int) -> void:
	if index < 0 or index >= _browser_entries.size():
		return
	var e: Dictionary = _browser_entries[index]
	var p := str(e["path"])
	if not bool(e.get("dir", true)):
		# A chosen .zip file in the NWR zip picker: import it now.
		if _browser_mode == "nwr_zip" and p.to_lower().ends_with(".zip"):
			_browser_path = p
			_browser_use()
		return
	if not DirAccess.dir_exists_absolute(p):
		return
	_browser_load(p)
	queue_redraw()


func _browser_use() -> void:
	if _store != null and _browser_path != "":
		if _browser_mode == "nwr_zip":
			var chosen := _browser_path
			if chosen.to_lower().ends_with(".zip"):
				_store.settings["nwr_zip"] = chosen
				_store.save_settings()
				_nwr_sync()
				_browser_open = false
				options_changed.emit()
				queue_redraw()
				return
			_browser_message = "Pick a .zip file (folders open when clicked)."
			queue_redraw()
			return
		_store.settings["openrails_folder"] = _browser_path
		_store.save_settings()
		_scan_openrails_folder()
		print("[options] OpenRails folder set: %s; %s" % [_browser_path, _folder_status])
		options_changed.emit()
	_browser_open = false
	queue_redraw()


# Test hook: import a chosen zip directly (also used by the proof script).
func nwr_import_zip(path: String) -> Dictionary:
	if _store == null:
		return {"ok": false, "error": "no settings store"}
	_store.settings["nwr_zip"] = path
	_store.save_settings()
	_nwr_sync()
	options_changed.emit()
	queue_redraw()
	if _nwr == null:
		return {"ok": false, "error": _nwr_status}
	var info: Dictionary = _nwr.info()
	info["status_text"] = _nwr_status
	return info


func _scan_openrails_folder() -> void:
	if _store == null:
		return
	var folder := str(_store.settings.get("openrails_folder", "")).strip_edges()
	if folder == "" or not DirAccess.dir_exists_absolute(folder):
		_folder_status = "Folder: not set"
		return
	var d := DirAccess.open(folder)
	var routes := 0
	var trains := 0
	if d != null:
		for f in d.get_files():
			if str(f).to_lower().ends_with(".trk"):
				routes += 1
		for dd in d.get_directories():
			var sub := DirAccess.open(folder.path_join(str(dd)))
			if sub != null:
				for f in sub.get_files():
					if str(f).to_lower().ends_with(".trk"):
						routes += 1
					if str(f).to_lower().ends_with(".eng") or str(f).to_lower().ends_with(".con"):
						trains += 1
	_folder_status = "Using folder: %s  (%d route(s), %d train(s) loaded)" % [folder, routes, trains]


func _opt_button(id: String) -> void:
	match id:
		"back", "browser_cancel":
			if _browser_open:
				_browser_open = false
			else:
				close_options()
		"browser_up":
			var parent := _browser_path.get_base_dir()
			if parent != "" and parent != _browser_path:
				_browser_load(parent)
		"browser_use":
			_browser_use()
		"folder_browse":
			_browser_open_at()
		"folder_reload":
			_scan_openrails_folder()
			print("[options] OpenRails folder reload: %s" % _folder_status)
			options_changed.emit()
		"os_data":
			_os_status = "OS maps data: download hook for a later job (not downloaded)."
			print("[options] %s" % _os_status)
		"nwr_site":
			print("[options] NWR Track Model data site: https://www.networkrail.co.uk/industry-and-commercial/information-for-industry/operational-data/ (open in your browser; no browser opened here)")
			_nwr_lines[0] = "Data site: networkrail.co.uk -> operational data -> Track Model (open in your browser)."
		"nwr_zip":
			_browser_open_at("nwr_zip")
		"time_live":
			if _store != null:
				_store.settings["ow_time_mode"] = "Live"
				_store.save_settings()
				options_changed.emit()
				sync_from_store()
		"weather_live":
			if _store != null:
				_store.settings["ow_weather_mode"] = "Live"
				_store.save_settings()
				options_changed.emit()
				sync_from_store()
	queue_redraw()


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
				"button":
					_opt_button(str(oh2["id"]))
				"browser_row":
					_browser_enter(int(oh2["index"]))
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
					_step_menu_time(1.0)
				elif f == "weather":
					_step_menu_weather(1)
			"button":
				_trigger(str(h["id"]))
			"help":
				_help_open = false
				queue_redraw()
			_:
				if _open_field != "":
					_close()
		accept_event()


func _trigger(id: String) -> void:
	match id:
		"start":
			press_start()
		"owmode":
			open_world_requested.emit()
		"help":
			_help_open = not _help_open
			queue_redraw()
		"content":
			_status = "Content: the world is built from OpenStreetMap and Copernicus DEM data, kept in the local cache folder on this computer."
			queue_redraw()
		"options":
			open_options()
		"resume":
			if _store != null and not _store.save.is_empty():
				resume_requested.emit()
			else:
				var why: String = _store.save_message if _store != null and _store.save_message != "" else "No saved session yet."
				_status = "Resume refused: %s" % why
				queue_redraw()


func _unhandled_key_input(event: InputEvent) -> void:
	if not visible or not (event is InputEventKey):
		return
	var k: InputEventKey = event
	if not k.pressed or k.echo:
		return
	var key: int = k.keycode
	if _options_open:
		if _browser_open:
			match key:
				KEY_UP:
					_browser_sel = clampi(_browser_sel - 1, 0, maxi(0, _browser_entries.size() - 1))
					_browser_scroll = clampi(_browser_scroll, maxi(0, _browser_sel - 11), _browser_sel)
				KEY_DOWN:
					_browser_sel = clampi(_browser_sel + 1, 0, maxi(0, _browser_entries.size() - 1))
					if _browser_sel >= _browser_scroll + 12:
						_browser_scroll = _browser_sel - 11
				KEY_ENTER, KEY_KP_ENTER:
					_browser_use()
				KEY_BACKSPACE:
					_opt_button("browser_up")
				KEY_ESCAPE:
					_browser_open = false
			queue_redraw()
			get_viewport().set_input_as_handled()
			return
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
			KEY_F7:
				_opt_step(9, -1)
			KEY_F8:
				_opt_step(9, 1)
			KEY_Y:
				_opt_step(10, 1)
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
		KEY_F7:
			_step_menu_time(-1.0)
			get_viewport().set_input_as_handled()
		KEY_F8:
			_step_menu_time(1.0)
			get_viewport().set_input_as_handled()
		KEY_Y:
			_step_menu_weather(1)
			get_viewport().set_input_as_handled()
		KEY_SPACE:
			if _focused != "" and COMBO_FIELDS.has(_focused):
				_open(_focused)
			elif _focused == "time":
				_step_menu_time(1.0)
			elif _focused == "weather":
				_step_menu_weather(1)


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
		var hw := 800.0
		var hh := 590.0
		var hr := Rect2((_w - hw) * 0.5, maxf(8.0, (_h - hh) * 0.5), hw, hh)
		_draw_control(hr, BG, BORDER)
		_text(fb, hr.position.x + 14.0, hr.position.y + 10.0, "Key Commands", 14.0, TEXT_MAIN)
		var help := "DRIVING  W / Up throttle up   S / Down throttle down   D / Right brake apply   A / Left brake release\n         R reverser   Space horn   H bell (hold)   O mute   - / = volume   F4 sound list\n         X cancel AWS warning *   G switch points *   Z electric override *\n         F6 save   F9 load   F3 FPS   F7 / F8 time -/+ 30 min   Y next weather\n         E emergency brake (Godot extra)   U headlights (Godot extra)   V cab look reset\nVIEWS    1 Cab   2 Chase   3 Side   4 Overhead   5 Trackside   6 Free   C cab / chase\n         B snap chase behind   T next trackside spot (Trackside view)   Right mouse look / orbit\n         Mouse wheel: zoom chase, move free camera\nFREE     I / K along line   J / L strafe   Q / E lower / raise   Shift faster   N station   M speed limit\nCAB      Hold right mouse button to look around;  V look ahead.\nPAUSE    Esc / Enter continue   F6 save   F9 load   F1 Key Commands   F10 content report\n         Backspace restart   F12 hide HUD\nMENU     Enter Start   F2 Options   F1 Key Commands   F9 Resume   Left/Right route   Up/Down train\n         Click a box to open its list; Up/Down move, Enter pick, Esc close\nNOTES    * G, X and Z do nothing harmful yet: this build has no switch branch data, no\n         signal aspect model and no electric supply warning source; they log and change nothing.\n         In Free view E raises the camera and L strafes (not brake / headlights).\nClick anywhere to close."
		draw_multiline_string(fr, Vector2(hr.position.x + 14.0, hr.position.y + 38.0 + fr.get_ascent(12.0)), help, HORIZONTAL_ALIGNMENT_LEFT, hw - 28.0, 12.0, -1, TEXT_MAIN)

	# ---- Options dialog (F2 / Options...) ----
	if options_only:
		# Options from the map: cover the launcher so only the options panel shows.
		draw_rect(Rect2(0, 0, _w, _h), Color(0.02, 0.03, 0.05, 1.0), true)
	if _options_open:
		draw_rect(Rect2(0, 0, _w, _h), Color(0, 0, 0, 0.32), true)
		var g := _opt_geom()
		var p: Rect2 = g["panel"]
		_draw_control(p, BG, BORDER)
		_text(fb, p.position.x + 18.0, p.position.y + 12.0, "Options", 17.0, TEXT_MAIN)
		var rows: Array = g["rows"]
		var btns: Dictionary = g["buttons"]
		var lx: float = g["lx"]
		var rx: float = g["rx"]
		var lw: float = g["lw"]
		var rw: float = g["rw"]
		for i in range(rows.size()):
			var rr: Dictionary = rows[i]
			var row_r: Rect2 = rr["row"]
			if i == _opt_row:
				draw_rect(row_r, Color(0.898, 0.945, 0.984), true)
			_text(fr, float(rr["caption_x"]), row_r.position.y + (row_r.size.y - fr.get_height(11.5)) * 0.5, str(OPT_ROWS[i]["caption"]), 11.5, TEXT_MAIN)
			for which in ["minus", "plus"]:
				var br: Rect2 = rr[which]
				var hov: bool = _opt_hover == ("opt_minus:%d" % i if which == "minus" else "opt_plus:%d" % i)
				_draw_control(br, BUTTON_HOVER if hov else BUTTON, BUTTON_BORDER)
				_text(fr, br.position.x, br.position.y + (br.size.y - fr.get_height(11.5)) * 0.5, "-" if which == "minus" else "+", 11.5, TEXT_MAIN, br.size.x, HORIZONTAL_ALIGNMENT_CENTER)
			var vr: Rect2 = rr["value"]
			_text(fr, vr.position.x, vr.position.y + (vr.size.y - fr.get_height(11.5)) * 0.5, _opt_value(str(OPT_ROWS[i]["key"])), 11.5, TEXT_MAIN, vr.size.x, HORIZONTAL_ALIGNMENT_CENTER)
			if i + 1 < rows.size() and not bool(OPT_ROWS[i + 1].get("right", false)):
				draw_line(Vector2(lx + 6.0, row_r.end.y), Vector2(lx + lw - 6.0, row_r.end.y), Color(0.88, 0.88, 0.88), 1.0)
			elif i + 1 < rows.size() and bool(OPT_ROWS[i + 1].get("right", false)):
				draw_line(Vector2(lx + 6.0, row_r.end.y), Vector2(lx + lw - 6.0, row_r.end.y), Color(0.88, 0.88, 0.88), 1.0)
		var lb: float = g["lb"]
		_text(fr, lx + 6.0, lb + 18.0, "OpenRails folder", 12.0, TEXT_MAIN)
		for bid in ["folder_browse", "folder_reload"]:
			var fb2: Rect2 = btns[bid]
			_draw_control(fb2, BUTTON_HOVER if _opt_hover == ("button:" + str(bid)) else BUTTON, BUTTON_BORDER)
			_text(fr, fb2.position.x, fb2.position.y + (fb2.size.y - fr.get_height(11.0)) * 0.5, "Browse..." if bid == "folder_browse" else "Reload", 11.0, TEXT_MAIN, fb2.size.x, HORIZONTAL_ALIGNMENT_CENTER)
		_text(fr, lx + 6.0, lb + 44.0, _folder_status, 10.5, TEXT_DIM, lw - 12.0)
		_text(fr, lx + 6.0, lb + 64.0, "OS maps data", 12.0, TEXT_MAIN)
		var osb: Rect2 = btns["os_data"]
		_draw_control(osb, BUTTON, BUTTON_BORDER)
		_text(fr, osb.position.x, osb.position.y + (osb.size.y - fr.get_height(10.5)) * 0.5, "Check maps data", 10.5, TEXT_MAIN, osb.size.x, HORIZONTAL_ALIGNMENT_CENTER)
		_text(fr, lx + 6.0, lb + 104.0, _os_status, 10.5, TEXT_DIM, lw - 12.0)
		_text(fr, lx + 6.0, lb + 136.0, "Help: every row changes the next drive and is saved in settings.ron.  Time (menu) and Weather (menu) set the Open World time and weather to Fixed or Preset.  While driving: F7 = 30 min back, F8 = 30 min on, Y = next weather preset.", 10.5, TEXT_DIM, lw - 12.0)
		# Right column: Open World time and weather
		var rt: float = g["rt"]
		_text(fb, rx + 6.0, rt + 2.0, "Open World time", 13.5, TEXT_MAIN)
		var tafter: float = g["tafter"]
		_text(fr, rx + 6.0, tafter + 30.0, _ow_time_now_text(), 10.5, TEXT_DIM, rw - 12.0)
		var tlb: Rect2 = btns["time_live"]
		_draw_control(tlb, BUTTON_HOVER if _opt_hover == "button:time_live" else BUTTON, BUTTON_BORDER)
		_text(fr, tlb.position.x, tlb.position.y + (tlb.size.y - fr.get_height(10.5)) * 0.5, "Use live time", 10.5, TEXT_MAIN, tlb.size.x, HORIZONTAL_ALIGNMENT_CENTER)
		var wt: float = g["wt"]
		_text(fb, rx + 6.0, wt + 2.0, "Open World weather", 13.5, TEXT_MAIN)
		var wafter: float = g["wafter"]
		_text(fr, rx + 6.0, wafter + 30.0, _ow_weather_now_text(), 10.5, TEXT_DIM, rw - 12.0)
		var wlb: Rect2 = btns["weather_live"]
		_draw_control(wlb, BUTTON_HOVER if _opt_hover == "button:weather_live" else BUTTON, BUTTON_BORDER)
		_text(fr, wlb.position.x, wlb.position.y + (wlb.size.y - fr.get_height(10.5)) * 0.5, "Use live weather", 10.5, TEXT_MAIN, wlb.size.x, HORIZONTAL_ALIGNMENT_CENTER)
		_text(fr, rx + 6.0, wafter + 68.0, "Live time and live weather fetch Open-Meteo for the selected point and cache the last report in weather/last.json.", 10.0, TEXT_DIM, rw - 12.0)
		var nwr_y: float = g["nwr_y"]
		draw_line(Vector2(rx + 6.0, nwr_y), Vector2(rx + rw - 6.0, nwr_y), Color(0.88, 0.88, 0.88), 1.0)
		_text(fb, rx + 6.0, nwr_y + 8.0, "Rail data site (NWR Track Model)", 12.0, TEXT_MAIN)
		for bid2 in ["nwr_site", "nwr_zip"]:
			var nb: Rect2 = btns[bid2]
			_draw_control(nb, BUTTON, BUTTON_BORDER)
			_text(fr, nb.position.x, nb.position.y + (nb.size.y - fr.get_height(10.5)) * 0.5, "Rail data site" if bid2 == "nwr_site" else "Choose Track Model zip", 10.5, TEXT_MAIN, nb.size.x, HORIZONTAL_ALIGNMENT_CENTER)
		var nwr_l0: String = str(_nwr_lines[0]) if _nwr_lines.size() > 0 else _nwr_status
		var nwr_l1: String = str(_nwr_lines[1]) if _nwr_lines.size() > 1 else ""
		_text(fr, rx + 6.0, nwr_y + 64.0, nwr_l0, 9.5, TEXT_DIM, rw - 12.0)
		_text(fr, rx + 6.0, nwr_y + 78.0, nwr_l1, 9.5, TEXT_DIM, rw - 12.0)
		var bk: Rect2 = btns["back"]
		_draw_control(bk, BUTTON_HOVER if _opt_hover == "button:back" else BUTTON, BUTTON_BORDER)
		_text(fr, bk.position.x, bk.position.y + (bk.size.y - fr.get_height(13.0)) * 0.5, "Back", 13.0, TEXT_MAIN, bk.size.x, HORIZONTAL_ALIGNMENT_CENTER)
		_text(fr, p.position.x + 18.0, bk.position.y + (bk.size.y - fr.get_height(10.0)) * 0.5, "Up/Down: row.  Left/Right: change.  F7/F8: time.  Y: weather.  Esc: close.", 10.0, TEXT_DIM)
		# Folder browser overlay
		if _browser_open:
			draw_rect(Rect2(0, 0, _w, _h), Color(0, 0, 0, 0.35), true)
			var bp := Rect2((_w - 760.0) * 0.5, (_h - 460.0) * 0.5, 760.0, 460.0)
			_draw_control(bp, BG, BORDER)
			_text(fb, bp.position.x + 16.0, bp.position.y + 12.0, "OpenRails folder" if _browser_mode != "nwr_zip" else "Choose NWR Track Model zip", 17.0, TEXT_MAIN)
			_text(fr, bp.position.x + 14.0, bp.position.y + 40.0, _browser_path, 11.0, TEXT_MAIN, bp.size.x - 28.0)
			_text(fr, bp.position.x + 14.0, bp.position.y + 58.0, _browser_message, 10.5, TEXT_DIM, bp.size.x - 28.0)
			var list := Rect2(bp.position.x + 14.0, bp.position.y + 76.0, bp.size.x - 28.0, 300.0)
			_draw_control(list, LIST_BG, FIELD_BORDER)
			for n in range(12):
				var idx: int = _browser_scroll + n
				if idx >= _browser_entries.size():
					break
				var er := Rect2(list.position.x + 3.0, list.position.y + 4.0 + float(n) * 24.0, list.size.x - 6.0, 23.0)
				if idx == _browser_sel:
					draw_rect(er, Color(0.898, 0.945, 0.984), true)
				_text(fr, er.position.x + 8.0, er.position.y + (er.size.y - fr.get_height(11.5)) * 0.5, str(_browser_entries[idx]["name"]), 11.5, TEXT_MAIN)
			var b_up := Rect2(bp.end.x - 14.0 - 110.0 - 130.0 - 130.0 - 24.0, bp.end.y - 14.0 - 28.0, 110.0, 28.0)
			var b_use := Rect2(bp.end.x - 14.0 - 130.0 - 130.0, bp.end.y - 14.0 - 28.0, 130.0, 28.0)
			var b_can := Rect2(bp.end.x - 14.0 - 130.0, bp.end.y - 14.0 - 28.0, 130.0, 28.0)
			for bd in [[b_up, "Up one level", "browser_up"], [b_use, "Use this zip" if _browser_mode == "nwr_zip" else "Use this folder", "browser_use"], [b_can, "Cancel", "browser_cancel"]]:
				_draw_control(bd[0], BUTTON, BUTTON_BORDER)
				_text(fr, (bd[0] as Rect2).position.x, (bd[0] as Rect2).position.y + ((bd[0] as Rect2).size.y - fr.get_height(12.0)) * 0.5, str(bd[1]), 12.0, TEXT_MAIN, (bd[0] as Rect2).size.x, HORIZONTAL_ALIGNMENT_CENTER)
