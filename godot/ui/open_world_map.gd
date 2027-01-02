extends Control

# Open World map screen.
# Signals: back_requested, start_requested(point: Dictionary, train_index: int)
# API:     setup(core, store), on_shown(), on_drive_finished(ok, note)

signal back_requested
signal start_requested(point: Dictionary, train_index: int)
signal options_requested
signal key_commands_requested
signal quit_requested

const FONT_REGULAR := "res://ui/fonts/LiberationSans-Regular.ttf"
const FONT_BOLD := "res://ui/fonts/LiberationSans-Bold.ttf"
const RouteTileStream = preload("res://core/route_tile_stream.gd")

const USER_AGENT := "OpenWorldTrainSim/0.2.0 (Open World Mode; https://github.com/hop272/open-world-train-sim)"
# Live Overpass mirrors only. Dead entries (overpass.osm.lat: DNS gone,
# maps.vk.com: 404, maps.mail.ru: no answer here) cost one full request
# timeout each before the first good mirror is tried.
const OVERPASS_MIRRORS := [
	"https://z.overpass-api.de/api/interpreter",
	"https://overpass-api.de/api/interpreter",
	"https://overpass.openstreetmap.fr/api/interpreter",
	"https://overpass.atownsend.org.uk/api/interpreter",
]
const NEED_DATA_PREFIX := "getting data for this area"
const NO_RAIL_DATA_PREFIX := "no railway data for this area"
const TILE_DEG := 0.25
const MAP_W := 1024.0
const MAP_H := 640.0

const BG := Color(0.047, 0.078, 0.110)
const PANEL := Color(0.075, 0.114, 0.152)
const PANEL_LINE := Color(0.165, 0.235, 0.300)
const TOP_BAR := Color(0.063, 0.100, 0.137)
const FIELD := Color(0.035, 0.063, 0.090)
const BTN := Color(0.118, 0.180, 0.235)
const BTN_ACTIVE := Color(0.090, 0.420, 0.620)
const BTN_START := Color(0.110, 0.560, 0.330)
const BTN_OFF := Color(0.130, 0.160, 0.190)
const TEXT := Color(0.902, 0.933, 0.961)
const TEXT_DIM := Color(0.560, 0.640, 0.720)
const TEXT_WARN := Color(1.0, 0.760, 0.360)
const TEXT_ERROR := Color(1.0, 0.440, 0.400)
const BTN_BORDER_ACTIVE := Color(0.35, 0.75, 0.95)
const HINT_TEXT := Color(0.85, 0.90, 0.95)
const HINT_BG := Color(0.02, 0.04, 0.06, 0.72)

const OSM_CREDIT := "Map data © OpenStreetMap contributors, ODbL 1.0"
const NOMINATIM_CREDIT := "Station search: OpenStreetMap railway station data"
const NATURAL_EARTH_CREDIT := "Basemap: Natural Earth (public domain)"
const DEM_CREDIT := "Elevation: Copernicus DEM GLO-30 © DLR e.V. 2010-2014, Airbus DS GmbH, ESA"
const WEATHER_CREDIT := "Weather data by Open-Meteo.com (CC BY 4.0)"
const HINT_LINE := "Drag to pan · wheel to zoom · search or click the map to set start and end"
const SUBTITLE := "Real map · real railway · built live while you drive"
const DEFAULT_PIN := {
	"name": "Stirling – Dunblane",
	"start_lat": 56.11965, "start_lon": -3.93430,
	"end_lat": 56.18584, "end_lon": -3.96571,
	"start_name": "Stirling", "end_name": "Dunblane",
}

var _regular: Font = null
var _bold: Font = null
var _core = null
var _store = null
var _ow = null
var _trains: Array = []
var _selected_train := 0

var _view_ready := false
var _cx := 0.5
var _cy := 0.31
var _zoom := 13.0

var _start := {}
var _end := {}
var _pick := ""
var _pins: Array = []

var _search_query := ""
var _search_loading := false
var _search_results: Array = []
var _search_error := ""
var _search_note := ""
var _search_marker = null
var _search_variant := ""
var _search_variant_tried := false

var _preview_state := "idle"
var _plan := {}
var _preview_error := ""
var _preview_no_rail := false
var _preview_stage := ""
var _preview_started_ms := 0
var _preview_key := ""
var _plan_pending := false
var _plan_gen := 0
var _preview_waiting_data := false
var _preview_line_tiles: Array = []
var _preview_rest_tiles: Array = []
var _preview_waiting_tiles := {}
var _preview_rest_phase := false

var _loaded_tiles := {}
var _rail_error := ""
var _rail_loading := false
var _rail_failures := 0
var _last_view_change_ms := 0
var _map_tile_retry_ms := 0

var _map_tex: ImageTexture = null
var _paint_wanted := true
var _paint_busy := false
var _paint_gen := 0

var _search_edit: LineEdit = null
var _btns: Array = []
var _cmds: Array = []
var _map_rect := Rect2()
var _panel_rect := Rect2()
var _dragging := false
var _drag_press := Vector2.ZERO
var _drag_last := Vector2.ZERO
var _drag_moved := false
var _status := ""
var _start_busy := false
var _corridor_busy := false
var _last_tick_redraw_ms := 0

var _http_search: HTTPRequest = null
var _http_tiles: HTTPRequest = null
var _http_corridor: HTTPRequest = null
var _http_dem: HTTPRequest = null

var _tile_queue: Array = []
var _tile_current := {}
var _tile_current_active := false
var _tile_mirror := 0
var _fetching_tiles := {}

var _corridor_plan := {}
var _nwr = null
var _corridor_point := {}
var _corridor_bbox := {}
var _corridor_mirror := 0
var _corridor_tries := 0
var _corridor_last_err := ""
var _corridor_step := ""
var _corridor_dem_list: Array = []
var _corridor_dem_i := 0
var _corridor_dem_name := ""
var _corridor_dem_path := ""
var _corridor_area := ""
var _corridor_chunks: Array = []
var _corridor_chunk_i := 0
var _corridor_part_paths: Array = []
var _dl := {"active": false, "done": false, "ok": false, "note": "", "stage": "", "done_count": 0, "total": 0, "progress": 0.0, "point": {}}
var _dl_done := 0
var _dl_total := 0
var _cache_source := "none"
var _cache_load_ms := 0
var _bad_cache_warned: Dictionary = {}
var _map_open_ms := 0
var _created_ms := 0
var _first_rail_ms := -1
var _stations := {}
var _stations_written := 0
var _ring_logged_key := ""
var _ring_last := -1
var _ring_left := 0
var _ring_log_order: Array = []
var _proof_log := false
var input_blocked := false


func _ready() -> void:
	_created_ms = Time.get_ticks_msec()
	set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	mouse_filter = Control.MOUSE_FILTER_STOP
	_regular = _load_font(FONT_REGULAR)
	_bold = _load_font(FONT_BOLD)
	_proof_log = OS.get_environment("OW_MAP_FIRST_PROOF").strip_edges() != ""
	_pins = [DEFAULT_PIN.duplicate(true)]
	if ClassDB.class_exists("OWMap"):
		_ow = ClassDB.instantiate("OWMap")
		_load_basemap()
	_build_http()
	_build_search_edit()
	queue_redraw()


func _exit_tree() -> void:
	for h in [_http_search, _http_tiles, _http_corridor, _http_dem]:
		if h != null:
			h.cancel_request()
	_ow = null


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


func _build_http() -> void:
	_http_search = HTTPRequest.new()
	_http_search.timeout = 30.0
	_http_search.body_size_limit = -1
	add_child(_http_search)
	_http_search.request_completed.connect(_on_search_done)
	_http_tiles = HTTPRequest.new()
	_http_tiles.timeout = 14.0
	_http_tiles.body_size_limit = -1
	add_child(_http_tiles)
	_http_tiles.request_completed.connect(_on_tile_done)
	_http_corridor = HTTPRequest.new()
	_http_corridor.timeout = 60.0
	_http_corridor.body_size_limit = -1
	add_child(_http_corridor)
	_http_corridor.request_completed.connect(_on_corridor_done)
	_http_dem = HTTPRequest.new()
	_http_dem.timeout = 240.0
	_http_dem.body_size_limit = -1
	add_child(_http_dem)
	_http_dem.request_completed.connect(_on_dem_done)


func _build_search_edit() -> void:
	_search_edit = LineEdit.new()
	_search_edit.placeholder_text = "Type here…"
	_search_edit.max_length = 64
	_search_edit.mouse_filter = Control.MOUSE_FILTER_STOP
	var sb := StyleBoxFlat.new()
	sb.bg_color = FIELD
	sb.border_color = PANEL_LINE
	sb.set_border_width_all(1)
	sb.content_margin_left = 7
	sb.content_margin_right = 7
	sb.content_margin_top = 2
	sb.content_margin_bottom = 2
	_search_edit.add_theme_stylebox_override("normal", sb)
	_search_edit.add_theme_stylebox_override("focus", sb)
	_search_edit.add_theme_stylebox_override("read_only", sb)
	_search_edit.add_theme_color_override("font_color", TEXT)
	_search_edit.add_theme_color_override("font_placeholder_color", TEXT_DIM)
	_search_edit.add_theme_color_override("font_selected_color", Color(1, 1, 1))
	_search_edit.add_theme_color_override("caret_color", TEXT)
	if _regular != null:
		_search_edit.add_theme_font_override("font", _regular)
	_search_edit.add_theme_font_size_override("font_size", 12)
	add_child(_search_edit)
	_search_edit.text_changed.connect(_on_search_text_changed)
	_search_edit.text_submitted.connect(_on_search_submitted)


func _load_basemap() -> void:
	if _ow == null:
		return
	var candidates := ["res://assets/openworld/basemap.bin"]
	var proj := ProjectSettings.globalize_path("res://")
	candidates.append(proj.path_join("../assets/openworld/basemap.bin"))
	for p in candidates:
		if not FileAccess.file_exists(p):
			continue
		var bytes := FileAccess.get_file_as_bytes(p)
		if bytes.size() > 5 and _ow.load_basemap(bytes):
			return
		_ow.load_basemap(bytes)


func setup(core_obj, store_obj = null) -> void:
	_core = core_obj
	_store = store_obj
	_trains.clear()
	if _core != null:
		var n: int = _core.train_count()
		for i in range(n):
			_trains.append(_core.train_info(i))
	_selected_train = 0
	if _store != null:
		_selected_train = int(_store.settings.get("selected_train", 0))
	_selected_train = clampi(_selected_train, 0, maxi(0, _trains.size() - 1))
	if not _view_ready:
		_view_ready = true
		var t_open := Time.get_ticks_msec()
		_load_rail_cache()
		_load_station_index()
		var got := false
		if _store != null:
			var path: String = _store.last_area_path()
			if FileAccess.file_exists(path):
				var txt := FileAccess.get_file_as_string(path).strip_edges()
				var parts := txt.split(",")
				if parts.size() >= 4:
					var la := float(parts[0].strip_edges())
					var lo := float(parts[1].strip_edges())
					var la2 := float(parts[2].strip_edges())
					var lo2 := float(parts[3].strip_edges())
					if absf(la) <= 89.0 and absf(lo) <= 180.0 and absf(la2) <= 89.0 and absf(lo2) <= 180.0:
						_fit_lonlat(la, lo, la2, lo2)
						got = true
		if not got:
			_fit_lonlat(56.1195, -3.9368, 56.1882, -3.9645)
		_load_cached_tiles_for_view()
		_map_open_ms = Time.get_ticks_msec() - t_open
		_paint_wanted = true
	queue_redraw()


func on_shown() -> void:
	visible = true
	_load_cached_tiles_for_view()
	_paint_wanted = true
	_check_preview()
	if _proof_log:
		var rc: Dictionary = _ow.rail_counts() if _ow != null else {}
		print("[OW_MAP_PROOF] map_open cache_source=%s cache_load_ms=%d map_open_ms=%d ways=%d stations=%d boxes=%d tiles_marked=%d" % [_cache_source, _cache_load_ms, _map_open_ms, int(rc.get("ways", 0)), int(rc.get("stations", 0)), int(rc.get("boxes", 0)), _loaded_tiles.size()])
	if _search_edit != null:
		_search_edit.grab_focus()
	queue_redraw()


func on_drive_finished(ok: bool, note: String) -> void:
	_start_busy = false
	if not ok:
		_status = note if note != "" else "Could not start driving."
	else:
		_status = ""
	queue_redraw()


func _zoom_to_span(z: float) -> float:
	return minf(1.0, 4.0 / pow(2.0, clampf(z, 0.0, 18.0)))


func _span_to_zoom(span: float) -> float:
	return clampf(log(4.0 / maxf(1e-9, span)) / log(2.0), 0.0, 18.0)


func _lonlat_to_merc(lon: float, lat: float) -> Vector2:
	var la := clampf(lat, -85.05112878, 85.05112878)
	var x := (lon + 180.0) / 360.0
	var s := sin(deg_to_rad(la))
	var y := 0.5 - log((1.0 + s) / (1.0 - s)) / (4.0 * PI)
	return Vector2(x, y)


func _merc_to_lonlat(x: float, y: float) -> Vector2:
	var lon := x * 360.0 - 180.0
	var n := PI * (1.0 - 2.0 * y)
	var lat := atan(sinh(n)) * 180.0 / PI
	return Vector2(lon, lat) # (lon, lat)


func _clamp_center(cx: float, cy: float, span: float) -> Vector2:
	var half := minf(span * 0.5, 0.5)
	var nx := 0.5 if span >= 1.0 else clampf(cx, half, 1.0 - half)
	var hy := minf(half, 0.5)
	var ny := clampf(cy, hy, 1.0 - hy)
	return Vector2(nx, ny)


func _fit_lonlat(a_lat: float, a_lon: float, b_lat: float, b_lon: float) -> void:
	var a := _lonlat_to_merc(a_lon, a_lat)
	var b := _lonlat_to_merc(b_lon, b_lat)
	var aspect := MAP_H / MAP_W
	var need_w := maxf(absf(b.x - a.x) * 1.20, 1e-6)
	var need_h := maxf(absf(b.y - a.y) * 1.20 / aspect, 1e-6)
	var span := maxf(maxf(need_w, need_h), _zoom_to_span(13.0))
	_zoom = clampf(_span_to_zoom(span), 7.5, 13.0)
	var c := _clamp_center((a.x + b.x) * 0.5, (a.y + b.y) * 0.5, _zoom_to_span(_zoom))
	_cx = c.x
	_cy = c.y
	_last_view_change_ms = Time.get_ticks_msec()


func _lonlat_at_norm(u: float, v: float) -> Vector2:
	var span := _zoom_to_span(_zoom)
	var aspect := MAP_H / MAP_W
	var x := _cx + (u - 0.5) * span
	var y := _cy + (v - 0.5) * span * aspect
	var ll := _merc_to_lonlat(x, y)
	return Vector2(ll.y, ll.x) # (lat, lon)


func _visible_bbox() -> Dictionary:
	var tl := _lonlat_at_norm(0.0, 0.0)
	var br := _lonlat_at_norm(1.0, 1.0)
	return {"south": br.x, "west": tl.y, "north": tl.x, "east": br.y}


func _pan_norm(du: float, dv: float) -> void:
	var span := _zoom_to_span(_zoom)
	var aspect := MAP_H / MAP_W
	_cx -= du * span
	_cy -= dv * span * aspect
	var c := _clamp_center(_cx, _cy, span)
	_cx = c.x
	_cy = c.y
	_last_view_change_ms = Time.get_ticks_msec()
	_request_paint()


func _zoom_at(delta: float, anchor) -> void:
	var before = null
	if anchor != null:
		before = _lonlat_at_norm(anchor.x, anchor.y)
	_zoom = clampf(_zoom + delta, 0.0, 18.0)
	if before != null and anchor != null:
		var span := _zoom_to_span(_zoom)
		var aspect := MAP_H / MAP_W
		var m := _lonlat_to_merc(before.y, before.x)
		_cx = m.x - (anchor.x - 0.5) * span
		_cy = m.y - (anchor.y - 0.5) * span * aspect
	var c := _clamp_center(_cx, _cy, _zoom_to_span(_zoom))
	_cx = c.x
	_cy = c.y
	_last_view_change_ms = Time.get_ticks_msec()
	_request_paint()


func _focus_on(lat: float, lon: float, zoom: float) -> void:
	var m := _lonlat_to_merc(lon, lat)
	_zoom = clampf(zoom, 0.0, 18.0)
	var c := _clamp_center(m.x, m.y, _zoom_to_span(_zoom))
	_cx = c.x
	_cy = c.y
	_last_view_change_ms = Time.get_ticks_msec()
	_request_paint()


func _request_paint() -> void:
	_paint_wanted = true


func _cache_roots() -> Array:
	var home := OS.get_environment("HOME")
	var cache_base := OS.get_environment("XDG_CACHE_HOME")
	if cache_base == "":
		cache_base = home.path_join(".cache")
	var data_base := OS.get_environment("XDG_DATA_HOME")
	if data_base == "":
		data_base = home.path_join(".local/share")
	return [cache_base.path_join("linux-trainsim/openworld/map"), data_base.path_join("linux-trainsim/openworld/map")]


func _tile_key(t: Dictionary) -> String:
	return "%.4f,%.4f,%.4f,%.4f" % [float(t["south"]), float(t["west"]), float(t["north"]), float(t["east"])]


func _tile_at(lat: float, lon: float) -> Dictionary:
	var s: float = floor(lat / TILE_DEG) * TILE_DEG
	var w: float = floor(lon / TILE_DEG) * TILE_DEG
	return {"south": s, "west": w, "north": s + TILE_DEG, "east": w + TILE_DEG}


func _view_tiles() -> Array:
	var vis := _visible_bbox()
	var s: float = floor(float(vis["south"]) / TILE_DEG) * TILE_DEG
	var w: float = floor(float(vis["west"]) / TILE_DEG) * TILE_DEG
	var n: float = ceil(float(vis["north"]) / TILE_DEG) * TILE_DEG
	var e: float = ceil(float(vis["east"]) / TILE_DEG) * TILE_DEG
	var nx: int = int(round((e - w) / TILE_DEG))
	var ny: int = int(round((n - s) / TILE_DEG))
	if nx <= 0 or ny <= 0 or nx * ny > 9:
		return []
	var out: Array = []
	for iy in range(ny):
		for ix in range(nx):
			var ts := s + iy * TILE_DEG
			var tw := w + ix * TILE_DEG
			out.append({"south": ts, "west": tw, "north": ts + TILE_DEG, "east": tw + TILE_DEG})
	return out


func _view_tiles_ordered() -> Array:
	var tiles := _view_tiles()
	if tiles.is_empty():
		return []
	var c_ll := _lonlat_at_norm(0.5, 0.5)
	var ctile := _tile_at(c_ll.x, c_ll.y)
	var cc := _lonlat_to_merc(float(ctile["west"]) + TILE_DEG * 0.5, float(ctile["south"]) + TILE_DEG * 0.5)
	var vc := _lonlat_to_merc(c_ll.y, c_ll.x)
	var out: Array = []
	for t in tiles:
		var tc := _lonlat_to_merc(float(t["west"]) + TILE_DEG * 0.5, float(t["south"]) + TILE_DEG * 0.5)
		var rx: int = int(round((float(t["west"]) - float(ctile["west"])) / TILE_DEG))
		var ry: int = int(round((float(t["south"]) - float(ctile["south"])) / TILE_DEG))
		var ring: int = maxi(absi(rx), absi(ry))
		var d := Vector2(tc.x - vc.x, (tc.y - vc.y) * MAP_H / MAP_W).length()
		out.append({"tile": t, "ring": ring, "dist": d, "key": _tile_key(t)})
	out.sort_custom(func(a, b):
		if int(a["ring"]) != int(b["ring"]):
			return int(a["ring"]) < int(b["ring"])
		return float(a["dist"]) < float(b["dist"]))
	return out


func _load_cached_tiles_for_view() -> void:
	if _ow == null:
		return
	for o in _view_tiles_ordered():
		_load_tile_from_cache(o["tile"])


func _load_tile_from_cache(t: Dictionary) -> bool:
	if _ow == null:
		return false
	var key := _tile_key(t)
	if _loaded_tiles.has(key):
		return true
	for root in _cache_roots():
		for prefix in ["rail2:", "rail:"]:
			var path: String = str(root).path_join("rail").path_join(prefix + key + ".json")
			if not FileAccess.file_exists(path):
				continue
			var txt := FileAccess.get_file_as_string(path)
			if txt.strip_edges() == "":
				if not _bad_cache_warned.has(path):
					print("[map] cached rail tile %s is empty or unreadable; skipped" % path)
					_bad_cache_warned[path] = true
				continue
			var n: int = _ow.add_rail_json(txt, float(t["south"]), float(t["west"]), float(t["north"]), float(t["east"]))
			if n >= 0:
				_loaded_tiles[key] = true
				_rail_error = ""
				_refresh_station_index(false)
				_save_rail_cache()
				_request_paint()
				return true
			if not _bad_cache_warned.has(path):
				print("[map] cached rail tile %s is cut short or not map JSON (%s); skipped" % [path, str(_ow.last_error())])
				_bad_cache_warned[path] = true
	return false


func _write_file_text(path: String, text: String) -> bool:
	var dir := path.get_base_dir()
	var err := DirAccess.make_dir_recursive_absolute(dir)
	if err != OK and not DirAccess.dir_exists_absolute(dir):
		return false
	var tmp := path + ".part"
	var f := FileAccess.open(tmp, FileAccess.WRITE)
	if f == null:
		return false
	f.store_string(text)
	f.close()
	var rerr := DirAccess.rename_absolute(tmp, path)
	return rerr == OK


func _write_tile_cache(t: Dictionary, text: String) -> void:
	var root: String = _cache_roots()[0]
	var dir := root.path_join("rail")
	var key := _tile_key(t)
	_write_file_text(dir.path_join("rail:" + key + ".json"), text)
	_write_file_text(dir.path_join("rail2:" + key + ".json"), text)


func _write_file_bytes(path: String, bytes: PackedByteArray) -> bool:
	var dir := path.get_base_dir()
	var err := DirAccess.make_dir_recursive_absolute(dir)
	if err != OK and not DirAccess.dir_exists_absolute(dir):
		return false
	var tmp := path + ".part"
	var f := FileAccess.open(tmp, FileAccess.WRITE)
	if f == null:
		return false
	f.store_buffer(bytes)
	f.close()
	return DirAccess.rename_absolute(tmp, path) == OK


func _rail_cache_path() -> String:
	return str(_cache_roots()[0]).path_join("rail_cache.owmc")


func _station_index_path() -> String:
	return str(_cache_roots()[0]).path_join("station_index.json")


func _load_rail_cache() -> bool:
	if _ow == null:
		return false
	var t0 := Time.get_ticks_msec()
	for root in _cache_roots():
		var path: String = str(root).path_join("rail_cache.owmc")
		if not FileAccess.file_exists(path):
			continue
		var bytes := FileAccess.get_file_as_bytes(path)
		if bytes.size() < 9:
			print("[map] rail cache %s is empty or cut short; skipped" % path)
			continue
		var n: int = _ow.import_rail_cache(bytes)
		if n < 0:
			print("[map] rail cache %s is corrupt or not a map cache (%s); skipped" % [path, str(_ow.last_error())])
			continue
		for bx in _ow.rail_boxes():
			_loaded_tiles[_tile_key(bx)] = true
		_cache_source = "disk"
		_cache_load_ms = Time.get_ticks_msec() - t0
		_refresh_station_index(true)
		if _proof_log:
			print("[OW_MAP_PROOF] rail_cache_read path=%s bytes=%d ways=%d boxes=%d load_ms=%d" % [path, bytes.size(), n, _loaded_tiles.size(), _cache_load_ms])
		return true
	_cache_source = "none"
	_cache_load_ms = Time.get_ticks_msec() - t0
	return false


func _save_rail_cache() -> void:
	if _ow == null:
		return
	var bytes: PackedByteArray = _ow.export_rail_cache()
	if bytes.size() < 9:
		return
	var path := _rail_cache_path()
	var ok := _write_file_bytes(path, bytes)
	if _proof_log:
		print("[OW_MAP_PROOF] rail_cache_write path=%s bytes=%d ok=%s" % [path, bytes.size(), str(ok)])


func _load_station_index() -> void:
	for root in _cache_roots():
		var path: String = str(root).path_join("station_index.json")
		if not FileAccess.file_exists(path):
			continue
		var txt := FileAccess.get_file_as_string(path)
		var parsed = JSON.parse_string(txt)
		if parsed is Array:
			for item in parsed:
				if typeof(item) == TYPE_DICTIONARY and str(item.get("name", "")) != "":
					_stations[_station_key(item)] = item
			break
		print("[map] station cache %s is empty, cut short or not a JSON list; skipped" % path)


func _station_key(st: Dictionary) -> String:
	return "%s|%.4f|%.4f" % [str(st.get("name", "")).strip_edges(), float(st.get("lat", 0.0)), float(st.get("lon", 0.0))]


func _refresh_station_index(write_now: bool = false) -> void:
	if _ow == null:
		return
	var added := 0
	for st in _ow.station_list():
		var key := _station_key(st)
		if not _stations.has(key):
			_stations[key] = {"name": st.get("name", ""), "kind": st.get("kind", "station"), "lat": float(st.get("lat", 0.0)), "lon": float(st.get("lon", 0.0))}
			added += 1
	if added > 0 or write_now:
		var arr: Array = _stations.values()
		_write_file_text(_station_index_path(), JSON.stringify(arr))
		_stations_written += added
	if _proof_log:
		print("[OW_MAP_PROOF] station_index added=%d total=%d" % [added, _stations.size()])


func _norm_name(s: String) -> String:
	var out := ""
	for i in range(s.length()):
		var c := s.unicode_at(i)
		if (c >= 48 and c <= 57) or (c >= 97 and c <= 122):
			out += char(c)
		elif c >= 65 and c <= 90:
			out += char(c + 32)
	return out


func _local_station_search(q: String) -> Array:
	var needle := _norm_name(q)
	if needle == "":
		return []
	var hits: Array = []
	for st in _stations.values():
		var nm := str(st.get("name", ""))
		var nn := _norm_name(nm)
		var pos := nn.find(needle)
		if pos < 0:
			continue
		var rank := 0 if pos == 0 else 1
		hits.append({"rank": rank, "len": nm.length(), "st": st})
	hits.sort_custom(func(a, b):
		if int(a["rank"]) != int(b["rank"]):
			return int(a["rank"]) < int(b["rank"])
		if int(a["len"]) != int(b["len"]):
			return int(a["len"]) < int(b["len"])
		return str(a["st"].get("name", "")) < str(b["st"].get("name", "")))
	var out: Array = []
	for h in hits:
		if out.size() >= 30:
			break
		var st: Dictionary = h["st"]
		out.append({"name": str(st.get("name", "")), "display_name": "", "kind": str(st.get("kind", "station")), "lat": float(st.get("lat", 0.0)), "lon": float(st.get("lon", 0.0)), "distance_m": 0.0})
	return out


func _apostrophe_variant(q: String) -> String:
	if q.find("'") >= 0 or q.find(" ") < 0:
		return ""
	var parts := q.split(" ", false)
	var changed := false
	for i in range(parts.size()):
		var w := parts[i]
		if w.length() > 3 and w.to_lower().ends_with("s"):
			parts[i] = w.substr(0, w.length() - 1) + "'" + w.substr(w.length() - 1)
			changed = true
	if not changed:
		return ""
	return " ".join(parts)


func _on_search_text_changed(text: String) -> void:
	_search_query = text
	queue_redraw()


func _on_search_submitted(_text: String) -> void:
	_do_search()


func _search_key(query: String) -> String:
	# A hash keeps user text from becoming a path or an unsafe file name.
	return "search_" + query.strip_edges().to_lower().sha256_text().substr(0, 24)


func _do_search() -> void:
	var q := _search_query.strip_edges()
	_search_results.clear()
	_search_note = ""
	_search_error = ""
	_search_variant = _apostrophe_variant(q)
	_search_variant_tried = false
	if q == "":
		_search_error = "Type a railway station name first."
		queue_redraw()
		return
	var local := _local_station_search(q)
	if not local.is_empty():
		_search_note = "Found %d station(s) in the local map cache." % local.size()
		_apply_search_results(local)
		_search_note = "Found %d station(s) in the local map cache." % local.size()
		return
	var key := _search_key(q)
	for root in _cache_roots():
		var path: String = str(root).path_join("search").path_join(key + ".json")
		if FileAccess.file_exists(path):
			var txt := FileAccess.get_file_as_string(path)
			var res: Dictionary = _ow.parse_nominatim(txt)
			if bool(res.get("ok", false)):
				_apply_search_results(res.get("results", []))
				return
			print("[map] cached search reply %s is empty, cut short or not JSON (%s); ignored" % [path, str(res.get("error", "bad JSON"))])
	_search_loading = true
	queue_redraw()
	_http_search.cancel_request()
	var url: String = _ow.nominatim_url(q)
	var err := _http_search.request(url, ["User-Agent: " + USER_AGENT, "Accept: application/json"], HTTPClient.METHOD_GET)
	if err != OK:
		_search_loading = false
		_search_error = "Place search failed: request error %d" % err
		queue_redraw()


func _apply_search_results(results: Array) -> void:
	_search_loading = false
	_search_results = results.duplicate()
	if _search_results.is_empty():
		_search_error = "No railway stations found. Try another name."
	else:
		_search_error = ""
		_search_note = ""
	queue_redraw()


func _http_error_text(result: int) -> String:
	match result:
		HTTPRequest.RESULT_CANT_CONNECT, HTTPRequest.RESULT_CANT_RESOLVE, HTTPRequest.RESULT_CONNECTION_ERROR:
			return "network error"
		HTTPRequest.RESULT_TIMEOUT:
			return "timed out"
		HTTPRequest.RESULT_NO_RESPONSE:
			return "no response"
		_:
			return "request failed (%d)" % result


func _on_search_done(result: int, code: int, _headers: PackedStringArray, body: PackedByteArray) -> void:
	if not _search_loading:
		return
	_search_loading = false
	if result != HTTPRequest.RESULT_SUCCESS:
		_search_error = "Place search failed: %s" % _http_error_text(result)
	elif code != 200:
		_search_error = "Place search failed: HTTP %d" % code
	else:
		var txt := body.get_string_from_utf8()
		var res: Dictionary = _ow.parse_nominatim(txt)
		if not bool(res.get("ok", false)):
			_search_error = str(res.get("error", "bad search JSON"))
		else:
			var results: Array = res.get("results", [])
			if results.is_empty() and _search_variant != "" and not _search_variant_tried:
				_search_variant_tried = true
				_search_loading = true
				_http_search.cancel_request()
				var verr := _http_search.request(_ow.nominatim_url(_search_variant), ["User-Agent: " + USER_AGENT, "Accept: application/json"], HTTPClient.METHOD_GET)
				if verr == OK:
					queue_redraw()
					return
			var root: String = _cache_roots()[0]
			_write_file_text(root.path_join("search").path_join(_search_key(_search_query) + ".json"), txt)
			_apply_search_results(results)
	queue_redraw()


func _pick_result(i: int) -> void:
	if i < 0 or i >= _search_results.size():
		return
	var r: Dictionary = _search_results[i]
	var rlat := float(r["lat"])
	var rlon := float(r["lon"])
	_search_marker = Vector2(rlat, rlon)
	_focus_on(rlat, rlon, maxf(_zoom, 13.0))
	var target := _pick
	if target == "":
		target = "start" if _start.is_empty() else "end"
	_set_point(target, rlat, rlon)
	var pt: Dictionary = _start if target == "start" else _end
	if str(pt.get("name", "")) == "":
		pt["name"] = str(r["name"])
	_search_results.clear()
	_search_note = ""
	_search_error = ""
	_request_paint()
	queue_redraw()


func _set_point(target: String, lat: float, lon: float) -> void:
	var pt := {"picked_lat": lat, "picked_lon": lon, "snapped_lat": lat, "snapped_lon": lon, "name": "", "snap_m": NAN}
	if _ow != null:
		var snap: Dictionary = _ow.snap_point(lat, lon)
		if bool(snap.get("found", false)):
			pt["snapped_lat"] = float(snap["lat"])
			pt["snapped_lon"] = float(snap["lon"])
			pt["snap_m"] = float(snap["snap_m"])
			if str(snap.get("kind", "")) == "station":
				pt["name"] = str(snap.get("name", ""))
	if target == "start":
		_start = pt
	else:
		_end = pt
	_pick = ""
	_preview_key = ""
	_plan = {}
	_preview_state = "idle"
	_preview_error = ""
	_preview_no_rail = false
	_preview_waiting_data = false
	_preview_stage = ""
	_status = ""
	_request_paint()
	queue_redraw()


func _display_name(pt: Dictionary, fallback: String) -> String:
	var n := str(pt.get("name", "")).strip_edges()
	return n if n != "" else fallback


func _route_tiles(a_lat: float, a_lon: float, b_lat: float, b_lon: float) -> Array:
	var dist := _haversine(a_lat, a_lon, b_lat, b_lon)
	var steps := clampi(int(ceil(dist / 3000.0)), 1, 400)
	var line: Array = []
	var line_keys := {}
	for i in range(steps + 1):
		var t := float(i) / float(steps)
		var lat := a_lat + (b_lat - a_lat) * t
		var lon := a_lon + (b_lon - a_lon) * t
		var tile := _tile_at(lat, lon)
		var lats: Array = [tile]
		if lat - float(tile["south"]) < 0.01:
			lats.append(_tile_at(float(tile["south"]) - 0.001, lon))
		if float(tile["north"]) - lat < 0.01:
			lats.append(_tile_at(float(tile["north"]) + 0.001, lon))
		for tt in lats:
			var boxes: Array = [tt]
			if lon - float(tt["west"]) < 0.01:
				boxes.append(_tile_at(lat, float(tt["west"]) - 0.001))
			if float(tt["east"]) - lon < 0.01:
				boxes.append(_tile_at(lat, float(tt["east"]) + 0.001))
			for x in boxes:
				var k := _tile_key(x)
				if not line_keys.has(k):
					line_keys[k] = true
					line.append(x)
	var dlat := b_lat - a_lat
	var dlon := b_lon - a_lon
	var span := sqrt(dlat * dlat + dlon * dlon)
	var plat := 1.0
	var plon := 0.0
	if span > 1e-12:
		plat = -dlon / span
		plon = dlat / span
	var side_steps := clampi(int(ceil(dist / 8000.0)), 1, 160)
	var off := TILE_DEG * 0.75
	var rest: Array = []
	var rest_keys := {}
	for i in range(side_steps + 1):
		var t2 := float(i) / float(side_steps)
		var lat2 := a_lat + dlat * t2
		var lon2 := a_lon + dlon * t2
		for sign in [-1.0, 1.0]:
			var x2 := _tile_at(lat2 + sign * plat * off, lon2 + sign * plon * off)
			var k2 := _tile_key(x2)
			if not line_keys.has(k2) and not rest_keys.has(k2):
				rest_keys[k2] = true
				rest.append(x2)
	return [line, rest]


func _haversine(a_lat: float, a_lon: float, b_lat: float, b_lon: float) -> float:
	var r := 6371008.8
	var p1 := deg_to_rad(a_lat)
	var p2 := deg_to_rad(b_lat)
	var dp := p2 - p1
	var dl := deg_to_rad(b_lon - a_lon)
	var h := sin(dp / 2.0) * sin(dp / 2.0) + cos(p1) * cos(p2) * sin(dl / 2.0) * sin(dl / 2.0)
	return 2.0 * r * asin(sqrt(h))


func _preview_key_for_points() -> String:
	if _start.is_empty() or _end.is_empty():
		return ""
	return "%d,%d,%d,%d" % [
		int(round(float(_start["picked_lat"]) * 1e4)), int(round(float(_start["picked_lon"]) * 1e4)),
		int(round(float(_end["picked_lat"]) * 1e4)), int(round(float(_end["picked_lon"]) * 1e4)),
	]


func _check_preview() -> void:
	if _start.is_empty() or _end.is_empty():
		if _preview_key != "":
			_preview_key = ""
			_preview_state = "idle"
			_plan = {}
			_preview_error = ""
			_preview_no_rail = false
			_preview_waiting_data = false
			_preview_stage = ""
			_plan_pending = false
			_request_paint()
			queue_redraw()
		return
	var key := _preview_key_for_points()
	if key != _preview_key and not _plan_pending:
		_preview_key = key
		_start_preview()


func _start_preview() -> void:
	_plan = {}
	_plan_pending = false
	_preview_state = "loading"
	_preview_error = ""
	_preview_no_rail = false
	_preview_stage = "Planning route from cached rail data…"
	_preview_started_ms = Time.get_ticks_msec()
	_preview_rest_phase = false
	_preview_waiting_tiles.clear()
	var rt := _route_tiles(float(_start["picked_lat"]), float(_start["picked_lon"]), float(_end["picked_lat"]), float(_end["picked_lon"]))
	_preview_line_tiles = rt[0]
	_preview_rest_tiles = rt[1]
	var missing: Array = []
	for t in _preview_line_tiles:
		if not _loaded_tiles.has(_tile_key(t)):
			_load_tile_from_cache(t)
		if not _loaded_tiles.has(_tile_key(t)):
			missing.append(t)
	if missing.is_empty():
		_submit_plan()
	else:
		_preview_waiting_data = true
		_preview_stage = NEED_DATA_PREFIX
		_rail_loading = true
		for t in missing:
			_enqueue_tile_fetch(t, "preview")
		if _map_source() != "OSM only" and _nwr_ensure():
			_submit_plan()
	_request_paint()
	queue_redraw()


func _line_tiles_covered() -> bool:
	for t in _preview_line_tiles:
		if not _loaded_tiles.has(_tile_key(t)):
			return false
	return true


func _nwr_ensure() -> bool:
	if _store == null:
		return false
	var z := str(_store.settings.get("nwr_zip", "")).strip_edges()
	if z == "":
		return false
	if not ClassDB.class_exists("OWNwr"):
		return false
	if _nwr == null:
		_nwr = ClassDB.instantiate("OWNwr")
	if bool(_nwr.ready()) and str(_nwr.info().get("zip_path", "")) == z:
		return true
	_nwr.open(z, _corridor_cache_dir())
	return bool(_nwr.ready())


func _map_source() -> String:
	return str(_store.settings.get("map_source", "All")) if _store != null else "All"


func _nwr_plan_handle(res: Dictionary, msrc: String) -> String:
	if bool(res.get("ok", false)):
		return ""
	var msg := str(res.get("message", res.get("error", "NWR plan failed")))
	if msrc == "NWR only":
		return msg + " (Map source is NWR only. Switch to All sources or OSM only in Options for OpenStreetMap rail.)"
	return msg


func _submit_plan() -> void:
	if _start.is_empty() or _end.is_empty() or _ow == null:
		return
	var msrc := _map_source()
	if msrc != "OSM only" and _nwr_ensure():
		var res: Dictionary = _nwr.plan(float(_start["picked_lat"]), float(_start["picked_lon"]), float(_end["picked_lat"]), float(_end["picked_lon"]), _display_name(_start, "start"), _display_name(_end, "end"))
		if bool(res.get("ok", false)):
			_plan_pending = false
			_on_plan_result(res)
			return
		var nmsg := _nwr_plan_handle(res, msrc)
		if msrc == "NWR only":
			_plan_pending = false
			_on_plan_result({"ok": false, "message": nmsg})
			return
		if not _line_tiles_covered():
			_plan_pending = false
			_preview_state = "loading"
			_preview_stage = NEED_DATA_PREFIX
			_preview_waiting_data = true
			_preview_error = ""
			return
	_plan_pending = true
	_preview_state = "loading"
	_preview_error = ""
	_preview_no_rail = false
	_preview_stage = "Planning route from cached rail data…"
	_preview_started_ms = Time.get_ticks_msec()
	_plan_gen = _ow.plan_submit(float(_start["picked_lat"]), float(_start["picked_lon"]), float(_end["picked_lat"]), float(_end["picked_lon"]), _display_name(_start, "start"), _display_name(_end, "end"))
	queue_redraw()


func _on_plan_result(pl: Dictionary) -> void:
	if bool(pl.get("ok", false)):
		var plan: Dictionary = pl["plan"]
		if not _start.is_empty():
			_start["snapped_lat"] = float(plan["start_lat"])
			_start["snapped_lon"] = float(plan["start_lon"])
			_start["snap_m"] = float(plan["start_snap_m"])
			if str(_start.get("name", "")) == "":
				var sts: Array = plan.get("stations", [])
				_start["name"] = str(sts[0]) if not sts.is_empty() else _display_name(_start, "start")
		if not _end.is_empty():
			_end["snapped_lat"] = float(plan["end_lat"])
			_end["snapped_lon"] = float(plan["end_lon"])
			_end["snap_m"] = float(plan["end_snap_m"])
			if str(_end.get("name", "")) == "":
				var sts2: Array = plan.get("stations", [])
				_end["name"] = str(sts2[sts2.size() - 1]) if not sts2.is_empty() else _display_name(_end, "end")
		_status = ""
		_preview_state = "ready"
		_plan = plan
		_preview_error = ""
		_preview_no_rail = false
		_preview_waiting_data = false
		_preview_stage = ""
		_rail_loading = false
		_request_paint()
		queue_redraw()
		return
	var msg := str(pl.get("message", pl.get("error", "")))
	if msg == "":
		msg = "No drivable route."
	if msg.begins_with(NEED_DATA_PREFIX):
		msg = NEED_DATA_PREFIX
	elif msg.begins_with(NO_RAIL_DATA_PREFIX):
		_preview_no_rail = true
		_preview_state = "failed"
		_preview_error = NO_RAIL_DATA_PREFIX
		_plan = {}
		_preview_waiting_data = false
		_preview_stage = ""
		_rail_loading = false
		queue_redraw()
		return
	elif not _preview_rest_phase and msg.find("not connected by rail") >= 0:
		var missing: Array = []
		for t in _preview_rest_tiles:
			if not _loaded_tiles.has(_tile_key(t)):
				_load_tile_from_cache(t)
			if not _loaded_tiles.has(_tile_key(t)):
				missing.append(t)
		if not missing.is_empty():
			_preview_rest_phase = true
			_preview_state = "loading"
			_preview_waiting_data = true
			_preview_stage = NEED_DATA_PREFIX
			_preview_error = ""
			_rail_loading = true
			for t in missing:
				_enqueue_tile_fetch(t, "preview")
			queue_redraw()
			return
		if int(_ow.rail_counts().get("ways", 0)) == 0:
			_preview_no_rail = true
			_preview_state = "failed"
			_preview_error = NO_RAIL_DATA_PREFIX
			_plan = {}
			_preview_waiting_data = false
			_preview_stage = ""
			_rail_loading = false
			queue_redraw()
			return
	_preview_no_rail = false
	_preview_state = "failed"
	_preview_error = msg
	_plan = {}
	_preview_waiting_data = false
	_preview_stage = ""
	_rail_loading = false
	queue_redraw()


func _enqueue_tile_fetch(t: Dictionary, purpose: String, ring: int = -1) -> void:
	var key := _tile_key(t)
	if _fetching_tiles.has(key):
		return
	for job in _tile_queue:
		if str(job["key"]) == key:
			return
	_fetching_tiles[key] = true
	_tile_queue.append({"tile": t, "purpose": purpose, "key": key, "ring": ring})
	if purpose == "preview":
		_preview_waiting_tiles[key] = true
	elif purpose == "map":
		_ring_last = ring if _ring_last < 0 else maxi(_ring_last, ring)
		_ring_log_order.append(ring)
		_ring_left = _tile_queue.size()
		if _proof_log:
			print("[OW_MAP_PROOF] ring_enqueue ring=%d key=%s purpose=map queue=%d" % [ring, key, _tile_queue.size()])


func _process_tile_queue() -> void:
	if _tile_current_active or _tile_queue.is_empty() or _corridor_busy:
		return
	_tile_current = _tile_queue.pop_front()
	_tile_current_active = true
	_tile_mirror = 0
	if str(_tile_current.get("purpose", "")) == "map":
		queue_redraw()
	if _proof_log and str(_tile_current.get("purpose", "")) == "map":
		print("[OW_MAP_PROOF] ring_fetch ring=%d key=%s t_ms=%d" % [int(_tile_current.get("ring", -1)), str(_tile_current["key"]), Time.get_ticks_msec()])
	_start_tile_request()


func _start_tile_request() -> void:
	if _tile_mirror >= OVERPASS_MIRRORS.size():
		_tile_finish(false, "all mirrors failed")
		return
	var t: Dictionary = _tile_current["tile"]
	var q: String = _ow.rail_query(float(t["south"]), float(t["west"]), float(t["north"]), float(t["east"]))
	var body: String = "data=" + str(_ow.url_encode(q))
	var url: String = OVERPASS_MIRRORS[_tile_mirror]
	_http_tiles.cancel_request()
	var err := _http_tiles.request(url, ["User-Agent: " + USER_AGENT, "Content-Type: application/x-www-form-urlencoded"], HTTPClient.METHOD_POST, body)
	if err != OK:
		_tile_mirror += 1
		_start_tile_request()


func _on_tile_done(result: int, code: int, _headers: PackedStringArray, body: PackedByteArray) -> void:
	if not _tile_current_active:
		return
	var txt := ""
	var ok := false
	var errmsg := ""
	if result != HTTPRequest.RESULT_SUCCESS:
		errmsg = "the map service could not be reached (%s)" % _http_error_text(result)
	elif code != 200:
		errmsg = "HTTP %d" % code
	else:
		txt = body.get_string_from_utf8()
		if txt.strip_edges() == "":
			errmsg = "empty Overpass reply"
		elif not txt.strip_edges().begins_with("{"):
			errmsg = "not Overpass JSON"
		else:
			var t: Dictionary = _tile_current["tile"]
			var n: int = _ow.add_rail_json(txt, float(t["south"]), float(t["west"]), float(t["north"]), float(t["east"]))
			if n < 0:
				errmsg = "not Overpass JSON: " + str(_ow.last_error())
			else:
				ok = true
	if ok:
		_write_tile_cache(_tile_current["tile"], txt)
		_refresh_station_index(false)
		_save_rail_cache()
		_tile_finish(true, "")
	else:
		_tile_mirror += 1
		if _tile_mirror < OVERPASS_MIRRORS.size():
			_start_tile_request()
		else:
			_tile_finish(false, errmsg)


func _tile_finish(ok: bool, err: String) -> void:
	var job := _tile_current
	_tile_current = {}
	_tile_current_active = false
	var key := str(job.get("key", ""))
	_fetching_tiles.erase(key)
	var purpose := str(job.get("purpose", "map"))
	if _proof_log and purpose == "map":
		_ring_left = maxi(0, _tile_queue.size())
		print("[OW_MAP_PROOF] ring_done ring=%d key=%s ok=%s queue=%d t_ms=%d" % [int(job.get("ring", -1)), key, str(ok), _tile_queue.size(), Time.get_ticks_msec()])
	if ok:
		_loaded_tiles[key] = true
		_rail_error = ""
		_rail_failures = 0
		_request_paint()
	else:
		var plain: String = _ow.plain_map_error(err)
		_rail_error = plain
		if purpose == "preview":
			_preview_waiting_data = false
			_preview_state = "failed"
			_preview_error = plain
			_preview_no_rail = false
			_preview_stage = ""
			_rail_loading = false
			_preview_waiting_tiles.erase(key)
			queue_redraw()
			return
		_rail_loading = false
		_rail_failures = mini(_rail_failures + 1, 6)
		var extra := 2.0 + 3.0 * float(maxi(0, _rail_failures - 1))
		_map_tile_retry_ms = Time.get_ticks_msec() + int(extra * 1000.0)
	_preview_waiting_tiles.erase(key)
	if _preview_state == "loading" and _preview_waiting_data and _preview_waiting_tiles.is_empty():
		_preview_waiting_data = false
		if _line_tiles_covered():
			_submit_plan()
		else:
			_preview_state = "failed"
			_preview_error = _rail_error if _rail_error != "" else NEED_DATA_PREFIX
			_preview_no_rail = false
		queue_redraw()
	if _tile_queue.is_empty() and not _tile_current_active:
		_rail_loading = false
	queue_redraw()


func _can_start() -> bool:
	return _preview_state == "ready" and not _plan.is_empty() and bool(_plan.get("can_drive", false)) and not _trains.is_empty() and _selected_train >= 0 and _selected_train < _trains.size()


func _make_drive_point() -> Dictionary:
	var pts: PackedFloat64Array = _plan["points"]
	var n := int(pts.size() / 2)
	var lats := PackedFloat64Array()
	var lons := PackedFloat64Array()
	for i in range(n):
		lats.append(pts[i * 2])
		lons.append(pts[i * 2 + 1])
	var heading := 0.0
	if n >= 2:
		var lat0 := lats[0]
		var lon0 := lons[0]
		for i in range(1, n):
			var dlat := lats[i] - lat0
			var dlon := (lons[i] - lon0) * cos(deg_to_rad(lat0))
			if absf(dlat) + absf(dlon) > 1e-7:
				heading = fposmod(rad_to_deg(atan2(dlon, dlat)), 360.0)
				break
	var s_name := _display_name(_start, "Start")
	var e_name := _display_name(_end, "End")
	return {
		"id": "map_route",
		"name": "%s – %s" % [s_name, e_name],
		"start_name": s_name,
		"end_name": e_name,
		"kind": "world",
		"area": "",
		"lat": float(_plan["start_lat"]),
		"lon": float(_plan["start_lon"]),
		"lat2": float(_plan["end_lat"]),
		"lon2": float(_plan["end_lon"]),
		"heading_deg": heading,
		"length_km": float(_plan["length_m"]) / 1000.0,
		"limit_kmh": 160.0,
		"opts": {
			"back": 0.0,
			# Full built line length (trip plus the overrun tail past the end).
			"ahead": float(_plan.get("route_length_m", _plan["length_m"])),
			"route_trip_end_lat": float(_plan.get("end_lat", _plan.get("lat", 0.0))),
			"route_trip_end_lon": float(_plan.get("end_lon", _plan.get("lon", 0.0))),
			"route_stations": _plan.get("stations", []),
			"route_lat": lats,
			"route_lon": lons,
			"stream_behind": 1150.0,
			"stream_ahead": 2000.0,
			"stream_workers": 2,
			"nwr_zip": str(_store.settings.get("nwr_zip", "")) if _store != null else "",
			"map_source": _map_source(),
		},
		"real": true,
	}


func _on_start_driving() -> void:
	if _start_busy or _corridor_busy:
		return
	if _can_start():
		_status = ""
		_start_busy = true
		var point := _make_drive_point()
		emit_signal("start_requested", point, _selected_train)
		return
	if _preview_state == "failed" or _start.is_empty() or _end.is_empty():
		_status = "Set a start and an end on a connected standard gauge line first."
	elif _preview_state == "loading":
		_status = NEED_DATA_PREFIX
	elif _preview_state == "ready" and not _plan.is_empty() and not bool(_plan.get("can_drive", false)):
		_status = "The start point is %.0f m and the end point is %.0f m from the nearest track. The limit to start driving is %.0f m." % [float(_plan["start_snap_m"]), float(_plan["end_snap_m"]), 250.0]
	queue_redraw()


func _point_route_pts(point: Dictionary) -> PackedFloat64Array:
	var opts: Dictionary = point.get("opts", {})
	var lats = opts.get("route_lat", [])
	var lons = opts.get("route_lon", [])
	var out := PackedFloat64Array()
	var n: int = mini(lats.size(), lons.size())
	for i in range(n):
		out.append(float(lats[i]))
		out.append(float(lons[i]))
	if out.is_empty() and point.has("lat") and point.has("lon"):
		out.append(float(point["lat"]))
		out.append(float(point["lon"]))
	return out


func cached_area_for_point(point: Dictionary) -> Dictionary:
	if _ow == null:
		return {}
	var pts := _point_route_pts(point)
	var cache := _corridor_cache_dir()
	if cache == "" or pts.is_empty():
		return {}
	RouteTileStream.ensure_cache(cache)
	var plan := _route_tile_prepare(point, pts, cache)
	var chunks: Array = plan.get("chunks", [])
	if chunks.is_empty():
		return {}
	var rail_file := str(plan.get("rail_osm_file", ""))
	if rail_file == "" or not FileAccess.file_exists(rail_file):
		return {}
	# DEM tiles must cover the route profile.
	var d := DirAccess.open(cache)
	if d == null:
		return {}
	var dems: Array = []
	for f in d.get_files():
		if f.ends_with(".owdem"):
			var b: Dictionary = _ow.owdem_bounds(cache.path_join(f))
			if bool(b.get("ok", false)):
				dems.append(b)
	if dems.is_empty():
		return {}
	var count := int(pts.size() / 2)
	for i in range(count):
		var la := pts[i * 2]
		var lo := pts[i * 2 + 1]
		var hit := false
		for db in dems:
			if la >= float(db["south"]) - 1e-9 and la <= float(db["north"]) + 1e-9 and lo >= float(db["west"]) - 1e-9 and lo <= float(db["east"]) + 1e-9:
				hit = true
				break
		if not hit:
			return {}
	# The start tile(s) must be in the versioned tile cache and must parse as
	# map data; later tiles may still be missing and are fetched while driving.
	# A bad or stale cached tile is thrown away here so it is fetched again.
	for i in plan.get("start_indices", []):
		var f := str(chunks[int(i)]["file"])
		var pr := RouteTileStream.file_problem(f)
		if pr != "":
			if FileAccess.file_exists(f):
				print("[map] start-area tile %s %s; removed from the cache, it will be fetched again" % [f.get_file(), pr])
				DirAccess.remove_absolute(f)
			return {}
		RouteTileStream.cache_touch(cache, f)
	return {"area": str(plan.get("area", "")), "_tile_plan": plan, "_rail_osm_file": rail_file}


func _line_tiles_for_pts(pts: PackedFloat64Array) -> Array:
	if not _preview_line_tiles.is_empty():
		return _preview_line_tiles
	var out: Array = []
	var seen := {}
	var n := int(pts.size() / 2)
	for i in range(n):
		var la := pts[i * 2]
		var lo := pts[i * 2 + 1]
		var tile := _tile_at(la, lo)
		var box := _tile_key(tile)
		if not seen.has(box):
			seen[box] = true
			out.append(tile)
	return out


func _route_tile_prepare(point: Dictionary, pts: PackedFloat64Array, cache: String) -> Dictionary:
	var area := "map_%d_%d" % [int(round(float(point.get("lat", 0.0)) * 1000.0)), int(round(float(point.get("lon", 0.0)) * 1000.0))]
	area = area.replace("-", "m")
	var plan := RouteTileStream.plan_for_points(pts, cache)
	plan["area"] = area
	var qs: Array = []
	for ch in plan["chunks"]:
		var q: String = _ow.corridor_query(float(ch["south"]), float(ch["west"]), float(ch["north"]), float(ch["east"]))
		qs.append("data=" + str(_ow.url_encode(q)))
	plan["queries"] = qs
	var rail_file := str(point.get("_rail_osm_file", ""))
	if rail_file == "" or not FileAccess.file_exists(rail_file):
		var line_tiles := _line_tiles_for_pts(pts)
		rail_file = RouteTileStream.write_rail_osm(_cache_roots(), line_tiles, cache.path_join("rail_" + area + ".json"))
	plan["rail_osm_file"] = rail_file
	return plan


func route_tile_plan_for_point(point: Dictionary) -> Dictionary:
	if _ow == null:
		return {}
	var pts := _point_route_pts(point)
	var cache := _corridor_cache_dir()
	if cache == "" or pts.is_empty():
		return {}
	RouteTileStream.ensure_cache(cache)
	var plan := _route_tile_prepare(point, pts, cache)
	point["_tile_plan"] = plan
	point["_rail_osm_file"] = str(plan.get("rail_osm_file", ""))
	point["area"] = str(plan.get("area", ""))
	return plan


func start_route_download_for_point(point: Dictionary) -> bool:
	if _corridor_busy or _ow == null:
		return false
	var pts := _point_route_pts(point)
	_start_corridor_fetch(point.duplicate(true), pts)
	return _corridor_busy


func download_state() -> Dictionary:
	return _dl.duplicate()


func _find_cached_area(pts: PackedFloat64Array) -> Dictionary:
	var cache := _corridor_cache_dir()
	if cache == "":
		return {}
	var d := DirAccess.open(cache)
	if d == null:
		return {}
	var files := d.get_files()
	var dems: Array = []
	for f in files:
		if f.ends_with(".owdem"):
			var b: Dictionary = _ow.owdem_bounds(cache.path_join(f))
			if bool(b.get("ok", false)):
				dems.append(b)
	if dems.is_empty():
		return {}
	var count := int(pts.size() / 2)
	for f in files:
		if not (f.begins_with("osm_") and f.ends_with(".json")):
			continue
		var area := f.substr(4, f.length() - 9)
		var b: Dictionary = _ow.osm_bounds(cache.path_join(f))
		if not bool(b.get("ok", false)):
			continue
		var ok := true
		for i in range(count):
			var la := pts[i * 2]
			var lo := pts[i * 2 + 1]
			if la < float(b["south"]) - 1e-9 or la > float(b["north"]) + 1e-9 or lo < float(b["west"]) - 1e-9 or lo > float(b["east"]) + 1e-9:
				ok = false
				break
		if not ok:
			continue
		for i in range(count):
			var la2 := pts[i * 2]
			var lo2 := pts[i * 2 + 1]
			var hit := false
			for db in dems:
				if la2 >= float(db["south"]) - 1e-9 and la2 <= float(db["north"]) + 1e-9 and lo2 >= float(db["west"]) - 1e-9 and lo2 <= float(db["east"]) + 1e-9:
					hit = true
					break
			if not hit:
				ok = false
				break
		if ok:
			return {"area": area}
	return {}


func _approx_m(la0: float, lo0: float, la1: float, lo1: float) -> float:
	var dy := (la1 - la0) * 111320.0
	var dx := (lo1 - lo0) * 111320.0 * cos(deg_to_rad(0.5 * (la0 + la1)))
	return sqrt(dx * dx + dy * dy)


func _corridor_build_chunks(pts: PackedFloat64Array) -> Array:
	var n := int(pts.size() / 2)
	var chunks: Array = []
	if n <= 0:
		return chunks
	var i := 0
	while i < n:
		var j := i
		var dist := 0.0
		var minlat := pts[i * 2]
		var maxlat := minlat
		var minlon := pts[i * 2 + 1]
		var maxlon := minlon
		while j < n - 1 and (j == i or dist < 2500.0):
			var la0 := pts[j * 2]
			var lo0 := pts[j * 2 + 1]
			var la1 := pts[(j + 1) * 2]
			var lo1 := pts[(j + 1) * 2 + 1]
			dist += _approx_m(la0, lo0, la1, lo1)
			minlat = minf(minlat, la1)
			maxlat = maxf(maxlat, la1)
			minlon = minf(minlon, lo1)
			maxlon = maxf(maxlon, lo1)
			j += 1
		var mlat := 0.008
		var mlon := 0.008 / maxf(0.25, cos(deg_to_rad(0.5 * (minlat + maxlat))))
		chunks.append({"south": minlat - mlat, "west": minlon - mlon, "north": maxlat + mlat, "east": maxlon + mlon})
		if j >= n - 1:
			break
		i = j
	return chunks


func _corridor_cache_dir() -> String:
	var cache := OS.get_environment("OW_CACHE")
	if cache == "":
		cache = OS.get_environment("LINUX_TRAINSIM_OPENWORLD_DIR")
	if cache == "":
		var base := OS.get_environment("XDG_DATA_HOME")
		if base == "":
			var home := OS.get_environment("HOME")
			if home != "":
				base = home.path_join(".local/share")
		if base == "":
			base = OS.get_user_data_dir()
		cache = base.path_join("open-world-train-sim/cache")
	if cache != "":
		DirAccess.make_dir_recursive_absolute(cache)
	return cache


func _corridor_part_path(idx: int) -> String:
	return _corridor_cache_dir().path_join("part_%s_%03d.json" % [_corridor_area, idx])


func _corridor_cleanup_parts() -> void:
	for p in _corridor_part_paths:
		if FileAccess.file_exists(str(p)):
			DirAccess.remove_absolute(str(p))
	_corridor_part_paths.clear()


func _dl_update(stage: String, done: int, total: int) -> void:
	_dl["stage"] = stage
	_dl["done_count"] = done
	_dl["total"] = total
	_dl["progress"] = clampf(float(done) / float(maxi(1, total)), 0.0, 1.0)


func _start_corridor_fetch(point: Dictionary, pts: PackedFloat64Array) -> void:
	_corridor_busy = true
	_dl = {"active": true, "done": false, "ok": false, "note": "", "stage": "Downloading data for this route", "done_count": 0, "total": 0, "progress": 0.0, "point": {}}
	_corridor_plan = point
	_corridor_point = point.duplicate(true)
	var minlat := 90.0
	var maxlat := -90.0
	var minlon := 180.0
	var maxlon := -180.0
	for i in range(int(pts.size() / 2)):
		minlat = minf(minlat, pts[i * 2])
		maxlat = maxf(maxlat, pts[i * 2])
		minlon = minf(minlon, pts[i * 2 + 1])
		maxlon = maxf(maxlon, pts[i * 2 + 1])
	var mlat := 0.012
	var mlon := 0.012 / maxf(0.25, cos(deg_to_rad(0.5 * (minlat + maxlat))))
	_corridor_bbox = {"south": minlat - mlat, "west": minlon - mlon, "north": maxlat + mlat, "east": maxlon + mlon}
	var cache := _corridor_cache_dir()
	RouteTileStream.ensure_cache(cache)
	var plan := _route_tile_prepare(_corridor_point, pts, cache)
	_corridor_area = str(plan.get("area", ""))
	_corridor_point["area"] = _corridor_area
	_corridor_point["_tile_plan"] = plan
	_corridor_point["_rail_osm_file"] = str(plan.get("rail_osm_file", ""))
	# Only the start station and its immediate area are loaded now; the rest of
	# the route's tiles stream in while driving and are saved to the tile cache.
	var all_chunks: Array = plan.get("chunks", [])
	var qs: Array = plan.get("queries", [])
	_corridor_chunks = []
	for i in plan.get("start_indices", []):
		if int(i) >= 0 and int(i) < all_chunks.size():
			var ch: Dictionary = all_chunks[int(i)].duplicate()
			ch["query"] = qs[int(i)] if int(i) < qs.size() else ""
			# A good cached start tile is kept and checked again before the line
			# is built; only missing or bad tiles go to the network.
			var prob := RouteTileStream.file_problem(str(ch.get("file", "")))
			if prob == "":
				continue
			if prob != "is missing":
				print("[map] cached start tile %s %s; it will be fetched again" % [str(ch.get("file", "")).get_file(), prob])
			_corridor_chunks.append(ch)
	_corridor_chunk_i = 0
	_corridor_part_paths.clear()
	_corridor_mirror = 0
	_corridor_tries = 0
	_corridor_last_err = ""
	_corridor_step = "osm"
	var dem_n := 0
	for la in range(int(floor(float(_corridor_bbox["south"]))), int(floor(float(_corridor_bbox["north"]))) + 1):
		for lo in range(int(floor(float(_corridor_bbox["west"]))), int(floor(float(_corridor_bbox["east"]))) + 1):
			dem_n += 1
	# Honest progress: this stage counts only the start-area map tiles that
	# must be ready before the drive can begin. Later route tiles stream while
	# driving and the elevation stage has its own count.
	_dl_total = _corridor_chunks.size()
	_dl_done = 0
	if _dl_total > 0:
		_dl_update("Downloading map data", 0, _dl_total)
	if _proof_log:
		print("[OW_MAP_PROOF] download_start area=%s start_tiles=%d route_tiles=%d dem_tiles=%d" % [_corridor_area, _corridor_chunks.size(), all_chunks.size(), dem_n])
	queue_redraw()
	if _corridor_chunks.is_empty():
		if _proof_log:
			print("[OW_MAP_PROOF] download_skip_tiles area=%s (all start tiles cached and valid)" % _corridor_area)
		_corridor_start_dem()
	else:
		_corridor_osm_request()


# Plain message for a start-area tile that cannot be fetched, with the tile,
# the step and what went wrong.
func _corridor_tile_abort(errmsg: String) -> void:
	var n := _corridor_chunks.size()
	var where := "tile 1 of 1"
	if n > 0:
		var bb: Dictionary = _corridor_chunks[clampi(_corridor_chunk_i, 0, n - 1)]
		where = "tile %d of %d (south %.3f, west %.3f, north %.3f, east %.3f)" % [clampi(_corridor_chunk_i, 0, n - 1) + 1, n, float(bb.get("south", 0.0)), float(bb.get("west", 0.0)), float(bb.get("north", 0.0)), float(bb.get("east", 0.0))]
	var why := errmsg if errmsg != "" else "the map service did not answer"
	var msg := "Could not get the start-area OpenStreetMap map data for %s: %s. Step: start-area map data. %s Check your internet connection, then press START DRIVING to try again." % [_corridor_area, why, where]
	_corridor_cleanup_parts()
	_corridor_abort(msg)


func _corridor_osm_request() -> void:
	if _corridor_mirror >= OVERPASS_MIRRORS.size():
		if _corridor_tries < 1:
			# One full retry round on a fetch or parse failure.
			_corridor_tries += 1
			_corridor_mirror = 0
			if _proof_log:
				print("[OW_MAP_PROOF] download_retry chunk=%d err=%s" % [_corridor_chunk_i + 1, _corridor_last_err])
		else:
			_corridor_tile_abort(_corridor_last_err if _corridor_last_err != "" else _ow.plain_map_error("all mirrors failed"))
			return
	var bb: Dictionary = _corridor_chunks[_corridor_chunk_i]
	_status = "Getting OpenStreetMap data for this route… (%d of %d)" % [_corridor_chunk_i + 1, _corridor_chunks.size()]
	_dl_update("Downloading map data", _dl_done, _dl_total)
	if _proof_log:
		print("[OW_MAP_PROOF] download_step stage=map done=%d total=%d item=%d/%d" % [_dl_done, _dl_total, _corridor_chunk_i + 1, _corridor_chunks.size()])
	queue_redraw()
	var body: String = str(bb.get("query", ""))
	if body == "":
		var q: String = _ow.corridor_query(float(bb["south"]), float(bb["west"]), float(bb["north"]), float(bb["east"]))
		body = "data=" + str(_ow.url_encode(q))
	var url: String = OVERPASS_MIRRORS[_corridor_mirror]
	_http_corridor.cancel_request()
	var err := _http_corridor.request(url, ["User-Agent: " + USER_AGENT, "Content-Type: application/x-www-form-urlencoded"], HTTPClient.METHOD_POST, body)
	if err != OK:
		_corridor_mirror += 1
		_corridor_osm_request()


func _on_corridor_done(result: int, code: int, _headers: PackedStringArray, body: PackedByteArray) -> void:
	if _corridor_step != "osm":
		return
	var ok := false
	var txt := ""
	var errmsg := ""
	if result != HTTPRequest.RESULT_SUCCESS:
		errmsg = "the map service could not be reached (%s)" % _http_error_text(result)
	elif code != 200:
		errmsg = "HTTP %d" % code
	else:
		txt = body.get_string_from_utf8()
		errmsg = RouteTileStream.text_problem(txt)
		ok = errmsg == ""
	if ok:
		var path := str(_corridor_chunks[_corridor_chunk_i].get("file", _corridor_part_path(_corridor_chunk_i)))
		if not _write_file_text(path, txt):
			_corridor_cleanup_parts()
			_corridor_abort("Could not save the start-area OpenStreetMap map data for %s: cannot write %s. Check free disk space, then press START DRIVING to try again." % [_corridor_area, path])
			return
		RouteTileStream.cache_touch(_corridor_cache_dir(), path)
		var pcheck := RouteTileStream.file_problem(path)
		if pcheck != "":
			DirAccess.remove_absolute(path)
			errmsg = "the saved tile %s" % pcheck
			ok = false
	if ok:
		_corridor_chunk_i += 1
		_corridor_mirror = 0
		_corridor_tries = 0
		_corridor_last_err = ""
		_dl_done += 1
		_dl_update("Downloading map data", _dl_done, _dl_total)
		if _proof_log:
			print("[OW_MAP_PROOF] download_step stage=map done=%d total=%d saved_chunk=%d" % [_dl_done, _dl_total, _corridor_chunk_i])
		if _corridor_chunk_i < _corridor_chunks.size():
			_corridor_osm_request()
		else:
			_corridor_start_dem()
	else:
		_corridor_last_err = errmsg
		_corridor_mirror += 1
		if _corridor_mirror < OVERPASS_MIRRORS.size():
			_corridor_osm_request()
		elif _corridor_tries < 1:
			_corridor_tries += 1
			_corridor_mirror = 0
			if _proof_log:
				print("[OW_MAP_PROOF] download_retry chunk=%d err=%s" % [_corridor_chunk_i + 1, errmsg])
			_corridor_osm_request()
		else:
			_corridor_tile_abort(errmsg)


func _corridor_merge_and_dem() -> void:
	_corridor_step = "merge"
	_status = "Joining OpenStreetMap data for this route…"
	_dl_update("Joining map data", _dl_done, _dl_total)
	queue_redraw()
	await get_tree().process_frame
	var path := _corridor_cache_dir().path_join("osm_" + _corridor_area + ".json")
	var ok: bool = _ow.merge_osm_parts(PackedStringArray(_corridor_part_paths), path)
	if not ok:
		_corridor_cleanup_parts()
		_corridor_abort("Could not join OpenStreetMap data: " + str(_ow.last_error()))
		return
	_corridor_cleanup_parts()
	_corridor_start_dem()


func _corridor_start_dem() -> void:
	_corridor_step = "dem"
	_corridor_dem_list.clear()
	var s := int(floor(float(_corridor_bbox["south"])))
	var n := int(floor(float(_corridor_bbox["north"])))
	var w := int(floor(float(_corridor_bbox["west"])))
	var e := int(floor(float(_corridor_bbox["east"])))
	for la in range(s, n + 1):
		for lo in range(w, e + 1):
			_corridor_dem_list.append([la, lo])
	_corridor_dem_i = 0
	_dl_done = 0
	_dl_total = _corridor_dem_list.size()
	_dl_update("Downloading elevation data", 0, _dl_total)
	queue_redraw()
	_corridor_dem_next()


func _corridor_dem_next() -> void:
	var cache := _corridor_cache_dir()
	while _corridor_dem_i < _corridor_dem_list.size():
		var la := int(_corridor_dem_list[_corridor_dem_i][0])
		var lo := int(_corridor_dem_list[_corridor_dem_i][1])
		var name: String = _ow.dem_tile_name(float(la), float(lo))
		var path := cache.path_join(name + ".owdem")
		if FileAccess.file_exists(path):
			var b: Dictionary = _ow.owdem_bounds(path)
			if bool(b.get("ok", false)):
				_corridor_dem_i += 1
				_dl_done += 1
				_dl_update("Downloading elevation data", _dl_done, _dl_total)
				if _proof_log:
					print("[OW_MAP_PROOF] download_step stage=dem done=%d total=%d cached=%s" % [_dl_done, _dl_total, name])
				continue
			print("[map] DEM cache %s is empty, cut short or not valid; fetching it again" % path)
		var url := "https://copernicus-dem-30m.s3.amazonaws.com/%s/%s.tif" % [name, name]
		_status = "Getting elevation data (%d of %d)…" % [_corridor_dem_i + 1, _corridor_dem_list.size()]
		_dl_update("Downloading elevation data", _dl_done, _dl_total)
		if _proof_log:
			print("[OW_MAP_PROOF] download_step stage=dem done=%d total=%d item=%d/%d" % [_dl_done, _dl_total, _corridor_dem_i + 1, _corridor_dem_list.size()])
		queue_redraw()
		_corridor_dem_name = name
		_corridor_dem_path = path
		_http_dem.cancel_request()
		var err := _http_dem.request(url, ["User-Agent: " + USER_AGENT], HTTPClient.METHOD_GET)
		if err != OK:
			_corridor_abort("Could not fetch elevation data: request error %d" % err)
		return
	_corridor_finish()


func _on_dem_done(result: int, code: int, _headers: PackedStringArray, body: PackedByteArray) -> void:
	if _corridor_step != "dem":
		return
	if result != HTTPRequest.RESULT_SUCCESS or code != 200:
		var why := str(code) if result == HTTPRequest.RESULT_SUCCESS else _http_error_text(result)
		_corridor_abort("Could not fetch elevation data for %s (%s)." % [_corridor_dem_name, why])
		return
	if not _ow.decode_dem(body, _corridor_dem_path):
		_corridor_abort("Could not decode elevation data: " + str(_ow.last_error()))
		return
	_corridor_dem_i += 1
	_dl_done += 1
	_dl_update("Downloading elevation data", _dl_done, _dl_total)
	if _proof_log:
		print("[OW_MAP_PROOF] download_step stage=dem done=%d total=%d saved=%s" % [_dl_done, _dl_total, _corridor_dem_name])
	_corridor_dem_next()


func _corridor_finish() -> void:
	_corridor_busy = false
	_corridor_step = ""
	_status = "Building the world around the start…"
	_dl_update("Download complete", _dl_total, maxi(_dl_total, 1))
	_dl["active"] = false
	_dl["done"] = true
	_dl["ok"] = true
	_dl["point"] = _corridor_point
	if _proof_log:
		print("[OW_MAP_PROOF] download_done ok=true done=%d total=%d stage=%s" % [_dl_done, _dl_total, str(_dl.get("stage", ""))])
	queue_redraw()


func _corridor_abort(msg: String) -> void:
	_corridor_cleanup_parts()
	_corridor_busy = false
	_corridor_step = ""
	_start_busy = false
	_status = msg
	_dl["active"] = false
	_dl["done"] = true
	_dl["ok"] = false
	_dl["note"] = msg
	if _proof_log:
		print("[OW_MAP_PROOF] download_done ok=false note=%s done=%d total=%d" % [msg, _dl_done, _dl_total])
	queue_redraw()


func _process(_delta: float) -> void:
	if _ow == null:
		return
	var now := Time.get_ticks_msec()
	var pr: Dictionary = _ow.paint_poll()
	if not pr.is_empty():
		if int(pr["gen"]) == _paint_gen:
			_paint_busy = false
			var img := Image.create_from_data(int(pr["width"]), int(pr["height"]), false, Image.FORMAT_RGBA8, pr["data"])
			_map_tex = ImageTexture.create_from_image(img)
			queue_redraw()
			if _first_rail_ms < 0 and _ow != null and int(_ow.rail_counts().get("ways", 0)) > 0:
				_first_rail_ms = Time.get_ticks_msec() - _created_ms
				if _proof_log:
					print("[OW_MAP_PROOF] map_ready cache_source=%s map_ready_ms=%d ways=%d stations=%d boxes=%d" % [_cache_source, _first_rail_ms, int(_ow.rail_counts().get("ways", 0)), int(_ow.rail_counts().get("stations", 0)), int(_ow.rail_counts().get("boxes", 0))])
	if _paint_wanted and not _paint_busy and visible:
		_submit_paint()
	if _plan_pending:
		var pl: Dictionary = _ow.plan_poll()
		if not pl.is_empty() and int(pl["gen"]) == _plan_gen:
			_plan_pending = false
			_on_plan_result(pl)
	_check_preview()
	_process_tile_queue()
	if visible and _zoom >= 9.0 and not _corridor_busy and now - _last_view_change_ms > 250 and now >= _map_tile_retry_ms:
		var ordered := _view_tiles_ordered()
		var missing: Array = []
		for o in ordered:
			var tt: Dictionary = o["tile"]
			if not _loaded_tiles.has(_tile_key(tt)):
				_load_tile_from_cache(tt)
			if not _loaded_tiles.has(_tile_key(tt)):
				missing.append(o)
		if not missing.is_empty() and _zoom >= 8.5:
			var plan_key := "%.3f|%.3f|%.2f|%s" % [_cx, _cy, _zoom, ",".join(missing.map(func(o): return "%d:%s" % [int(o["ring"]), str(o["key"])]))]
			if plan_key != _ring_logged_key:
				_ring_logged_key = plan_key
				if _proof_log:
					print("[OW_MAP_PROOF] ring_plan center=%.4f,%.4f zoom=%.2f tiles=%s" % [_cx, _cy, _zoom, ",".join(missing.map(func(o): return "ring%d:%s" % [int(o["ring"]), str(o["key"])]))])
				_rail_loading = true
				_ring_last = -1
				if _proof_log:
					_ring_log_order.clear()
				for o in missing:
					_enqueue_tile_fetch(o["tile"], "map", int(o["ring"]))
				queue_redraw()
		elif _tile_queue.is_empty() and not _tile_current_active:
			_rail_loading = false
			_ring_left = 0
			_ring_last = -1
	if _preview_state == "loading" and now - _last_tick_redraw_ms > 200:
		_last_tick_redraw_ms = now
		queue_redraw()


func _submit_paint() -> void:
	_paint_wanted = false
	_paint_busy = true
	var start_arr := PackedFloat64Array()
	if not _start.is_empty():
		start_arr = PackedFloat64Array([float(_start["snapped_lat"]), float(_start["snapped_lon"])])
	var end_arr := PackedFloat64Array()
	if not _end.is_empty():
		end_arr = PackedFloat64Array([float(_end["snapped_lat"]), float(_end["snapped_lon"])])
	var marker_arr := PackedFloat64Array()
	if _search_marker != null:
		marker_arr = PackedFloat64Array([float(_search_marker.x), float(_search_marker.y)])
	var route := PackedFloat64Array()
	var stations := PackedStringArray()
	if _preview_state == "ready" and not _plan.is_empty():
		route = _plan.get("points", PackedFloat64Array())
		for s in _plan.get("stations", []):
			stations.append(str(s))
	_paint_gen = _ow.paint_submit(_cx, _cy, _zoom, start_arr, end_arr, marker_arr, route, stations)


func _truncate(text: String, max_chars: int) -> String:
	if text.length() <= max_chars:
		return text
	return text.substr(0, max_chars - 1) + "…"


func _start_text() -> String:
	if _start.is_empty():
		return "Start: not set — click Set start, then click the map"
	var p := _start
	if _pick == "start":
		return "Start: %s — click the map to move it" % _display_name(p, "start")
	if str(p.get("name", "")) == "":
		return "Start: map point (%.4f, %.4f)" % [float(p["picked_lat"]), float(p["picked_lon"])]
	return "Start: %s" % _display_name(p, "start")


func _end_text() -> String:
	if _end.is_empty():
		return "End: not set — click Set end, then click the map"
	var p := _end
	if _pick == "end":
		return "End: %s — click the map to move it" % _display_name(p, "end")
	if str(p.get("name", "")) == "":
		return "End: map point (%.4f, %.4f)" % [float(p["picked_lat"]), float(p["picked_lon"])]
	return "End: %s" % _display_name(p, "end")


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
	if _search_loading:
		return ["Searching railway stations…", TEXT_DIM]
	if not _search_results.is_empty():
		return ["Click a station to move the map and set the next point.", TEXT_DIM]
	return ["Type a station name, then press Enter or Search.", TEXT_DIM]


func _preview_text() -> Array:
	if _preview_state == "idle":
		return ["Set a start and an end to see the real railway route between them.", TEXT_DIM]
	if _preview_state == "loading":
		var stage := _preview_stage if _preview_stage != "" else "Planning route from cached rail data…"
		var elapsed := float(Time.get_ticks_msec() - _preview_started_ms) / 1000.0
		return ["%s %.1f s" % [stage, maxf(0.0, elapsed)], TEXT_DIM]
	if _preview_state == "failed":
		if _preview_no_rail:
			return [NO_RAIL_DATA_PREFIX, TEXT_ERROR]
		return ["No drivable route.", TEXT_ERROR]
	if _plan.is_empty():
		return ["Set a start and an end to see the real railway route between them.", TEXT_DIM]
	var stations: Array = _plan.get("stations", [])
	var st_text := "none tagged nearby" if stations.is_empty() else "  →  ".join(stations)
	var speed := "not tagged"
	if bool(_plan.get("has_maxspeed", false)):
		speed = "%.0f km/h" % float(_plan.get("maxspeed_kmh", 0.0))
	var lines: Array = []
	if str(_plan.get("source", "")) == "NWR":
		lines.append("Length: %.2f km by rail  ·  %d track(s)  ·  %d NWR link(s) (NWR Track Model)" % [float(_plan.get("length_m", 0.0)) / 1000.0, int(_plan.get("tracks_max", 1)), int(_plan.get("links_used", _plan.get("way_count", 0)))])
	else:
		lines.append("Length: %.2f km by rail  ·  %d track(s)  ·  %d OSM way(s)" % [float(_plan.get("length_m", 0.0)) / 1000.0, int(_plan.get("tracks_max", 1)), int(_plan.get("way_count", 0))])
	lines.append("Stations: %s" % st_text)
	lines.append("Snap: start %.0f m, end %.0f m  ·  speed tag: %s" % [float(_plan.get("start_snap_m", 0.0)), float(_plan.get("end_snap_m", 0.0)), speed])
	var el := "yes" if bool(_plan.get("electrified", false)) else "partly or no"
	lines.append("Electrified: %s (%.0f%%)" % [el, float(_plan.get("electrified_fraction", 0.0)) * 100.0])
	if not bool(_plan.get("can_drive", false)):
		lines.append("The start point is %.0f m and the end point is %.0f m from the nearest track. The limit to start driving is %.0f m. Pick a closer point or a station." % [float(_plan.get("start_snap_m", 0.0)), float(_plan.get("end_snap_m", 0.0)), 250.0])
	return ["\n".join(lines), TEXT]


func _warning_text() -> Array:
	var parts: Array = []
	if _preview_state == "failed" and _preview_error != "":
		parts.append(_preview_error)
	elif _preview_state == "ready" and not _plan.is_empty():
		for w in _plan.get("warnings", []):
			parts.append(str(w))
	if _status != "":
		parts.append(_status)
	if _rail_error != "":
		parts.append("Map data: " + _rail_error)
	if _rail_loading and _rail_error == "":
		parts.append(NEED_DATA_PREFIX)
	var col := TEXT_ERROR if _rail_error != "" else TEXT_WARN
	return ["\n".join(parts), col]


func _credits_text() -> String:
	return "%s\n%s  ·  %s\n%s\n%s" % [OSM_CREDIT, NOMINATIM_CREDIT, NATURAL_EARTH_CREDIT, DEM_CREDIT, WEATHER_CREDIT]


func _text_w(font: Font, text: String, sz: float) -> float:
	return font.get_string_size(text, HORIZONTAL_ALIGNMENT_LEFT, -1, int(round(sz))).x


func _add_text(x: float, y: float, width: float, text: String, sz: float, col: Color, bold: bool = false, wrap: bool = true) -> float:
	var font := _f(bold)
	if text == "":
		return 0.0
	var isz := int(round(sz))
	var h := 0.0
	if wrap:
		h = font.get_multiline_string_size(text, HORIZONTAL_ALIGNMENT_LEFT, width, isz).y
	else:
		h = font.get_height(isz)
	var baseline := y + font.get_ascent(isz)
	_cmds.append({"t": "text", "pos": Vector2(x, baseline), "text": text, "size": sz, "col": col, "bold": bold, "width": width, "wrap": wrap})
	return h


func _add_button(rect: Rect2, label: String, action: String, arg, active: bool, bg: Color, sz: float, bold: bool = false) -> void:
	var border := BTN_BORDER_ACTIVE if active else PANEL_LINE
	_cmds.append({"t": "button", "rect": rect, "text": label, "bg": bg, "border": border, "size": sz, "bold": bold})
	_btns.append({"rect": rect, "action": action, "arg": arg})


func _layout() -> void:
	_btns.clear()
	_cmds.clear()
	var W := size.x
	var H := size.y
	if W < 100.0 or H < 100.0:
		return
	var top_h := 40.0
	_map_rect = Rect2(8.0, top_h + 8.0, W - 8.0 - 8.0 - 8.0 - 398.0, H - top_h - 16.0)
	_panel_rect = Rect2(W - 8.0 - 398.0, top_h + 8.0, 398.0, H - top_h - 16.0)

	_cmds.append({"t": "rect", "rect": Rect2(0, 0, W, top_h), "bg": TOP_BAR, "border": Color(0, 0, 0, 0)})
	_cmds.append({"t": "rect", "rect": Rect2(0, top_h - 1.0, W, 1.0), "bg": PANEL_LINE, "border": Color(0, 0, 0, 0)})
	var fb := _f(true)
	var fr := _f(false)
	var title := "OPEN WORLD MODE"
	var title_w := _text_w(fb, title, 16.0)
	_cmds.append({"t": "text", "pos": Vector2(12.0, (top_h + fb.get_ascent(16.0) - fb.get_descent(16.0)) * 0.5), "text": title, "size": 16.0, "col": TEXT, "bold": true, "width": -1.0, "wrap": false})
	_cmds.append({"t": "text", "pos": Vector2(12.0 + title_w + 16.0, (top_h + fr.get_ascent(11.0) - fr.get_descent(11.0)) * 0.5), "text": SUBTITLE, "size": 11.0, "col": TEXT_DIM, "bold": false, "width": -1.0, "wrap": false})
	var quit_rect := Rect2(W - 12.0 - 64.0, (top_h - 26.0) * 0.5, 64.0, 26.0)
	var keys_rect := Rect2(quit_rect.position.x - 8.0 - 112.0, (top_h - 26.0) * 0.5, 112.0, 26.0)
	var opt_rect := Rect2(keys_rect.position.x - 8.0 - 80.0, (top_h - 26.0) * 0.5, 80.0, 26.0)
	_add_button(opt_rect, "Options", "options", null, false, BTN, 12.0, false)
	_add_button(keys_rect, "Key Commands", "key_commands", null, false, BTN, 12.0, false)
	_add_button(quit_rect, "Quit", "quit", null, false, BTN, 12.0, false)

	if _map_tex != null:
		_cmds.append({"t": "tex", "rect": _map_rect, "tex": _map_tex})
	else:
		_cmds.append({"t": "rect", "rect": _map_rect, "bg": BG, "border": Color(0, 0, 0, 0)})
	_cmds.append({"t": "frame", "rect": _map_rect, "col": PANEL_LINE})
	var hint_h := fr.get_height(10.5)
	var hint_w := _text_w(fr, HINT_LINE, 10.5)
	var hint_rect := Rect2(_map_rect.position.x + 10.0, _map_rect.end.y - 8.0 - hint_h - 4.0, hint_w + 8.0, hint_h + 4.0)
	_cmds.append({"t": "rect", "rect": hint_rect, "bg": HINT_BG, "border": Color(0, 0, 0, 0)})
	_cmds.append({"t": "text", "pos": Vector2(hint_rect.position.x + 4.0, hint_rect.position.y + 2.0 + fr.get_ascent(10.5)), "text": HINT_LINE, "size": 10.5, "col": HINT_TEXT, "bold": false, "width": -1.0, "wrap": false})
	var zx := _map_rect.end.x - 8.0 - 30.0
	var zy := _map_rect.position.y + 8.0
	_add_button(Rect2(zx, zy, 30.0, 28.0), "+", "zoom_in", null, false, BTN, 16.0, true)
	_add_button(Rect2(zx, zy + 32.0, 30.0, 28.0), "–", "zoom_out", null, false, BTN, 16.0, true)
	if _rail_loading and not _corridor_busy:
		var ring_i := _ring_last
		var left := maxi(_ring_left, _tile_queue.size() + (1 if _tile_current_active else 0))
		var mark := "Loading nearby rail..."
		if ring_i >= 0:
			mark = "Loading nearby rail  ·  ring %d  ·  %d left" % [ring_i, left]
		var mw := _text_w(fr, mark, 10.0) + 14.0
		var mr := Rect2(_map_rect.position.x + 8.0, _map_rect.position.y + 8.0, mw, 22.0)
		_cmds.append({"t": "rect", "rect": mr, "bg": HINT_BG, "border": Color(0, 0, 0, 0)})
		_cmds.append({"t": "text", "pos": Vector2(mr.position.x + 7.0, mr.position.y + 3.0 + fr.get_ascent(10.0)), "text": mark, "size": 10.0, "col": HINT_TEXT, "bold": false, "width": -1.0, "wrap": false})

	_cmds.append({"t": "rect", "rect": _panel_rect, "bg": PANEL, "border": Color(0, 0, 0, 0)})
	_cmds.append({"t": "frame", "rect": _panel_rect, "col": PANEL_LINE})
	var x := _panel_rect.position.x + 10.0
	var pw := _panel_rect.size.x - 20.0
	var y := _panel_rect.position.y + 10.0
	var bottom := _panel_rect.end.y - 8.0

	y += 3.0
	y += _add_text(x, y, pw, "ROUTE", 10.5, TEXT_DIM, true) + 4.0
	y += _add_text(x, y, pw, _start_text(), 12.0, TEXT) + 4.0
	y += _add_text(x, y, pw, _end_text(), 12.0, TEXT) + 4.0
	_add_button(Rect2(x, y, 86.0, 25.0), "Set start", "set_start", null, _pick == "start", BTN_ACTIVE if _pick == "start" else BTN, 12.0, false)
	_add_button(Rect2(x + 91.0, y, 80.0, 25.0), "Set end", "set_end", null, _pick == "end", BTN_ACTIVE if _pick == "end" else BTN, 12.0, false)
	_add_button(Rect2(x + 176.0, y, 56.0, 25.0), "Swap", "swap", null, false, BTN, 12.0, false)
	_add_button(Rect2(x + 237.0, y, 56.0, 25.0), "Clear", "clear", null, false, BTN, 12.0, false)
	y += 25.0 + 4.0
	y += _add_text(x, y, pw, _pick_hint(), 11.0, TEXT_WARN) + 4.0

	y += 3.0
	y += _add_text(x, y, pw, "SEARCH (RAILWAY STATIONS)", 10.5, TEXT_DIM, true) + 4.0
	var field_w := pw - 66.0 - 5.0
	var field_rect := Rect2(x, y, field_w, 26.0)
	_cmds.append({"t": "rect", "rect": field_rect, "bg": FIELD, "border": Color(0, 0, 0, 0)})
	_cmds.append({"t": "frame", "rect": field_rect, "col": PANEL_LINE})
	_add_button(Rect2(x + pw - 66.0, y, 66.0, 26.0), "Search", "search", null, false, BTN_ACTIVE, 12.0, false)
	y += 26.0 + 4.0
	if _search_edit != null:
		_search_edit.position = field_rect.position
		_search_edit.size = field_rect.size
		_search_edit.visible = true
		if _search_edit.text != _search_query:
			_search_edit.text = _search_query
	var sh := _search_hint()
	y += _add_text(x, y, pw, str(sh[0]), 10.5, sh[1]) + 4.0
	if not _search_results.is_empty():
		var count := mini(4, _search_results.size())
		var center_ll := _lonlat_at_norm(0.5, 0.5)
		for i in range(count):
			var r: Dictionary = _search_results[i]
			var area := str(r.get("display_name", "")).strip_edges()
			if area == "":
				area = str(r.get("kind", ""))
			var d_m := _haversine(center_ll.x, center_ll.y, float(r.get("lat", 0.0)), float(r.get("lon", 0.0)))
			var dist_s := ""
			if d_m < 1000.0:
				dist_s = "%.0f m" % maxf(0.0, d_m)
			else:
				dist_s = "%.1f km" % (d_m / 1000.0)
			var label := str(r.get("name", ""))
			if area != "":
				label += " — " + _truncate(area, 34) + " — " + dist_s
			else:
				label += " — " + dist_s
			_add_button(Rect2(x, y, pw, 23.0), _truncate(label, 64), "search_result", i, false, BTN, 11.0, false)
			y += 23.0 + 4.0

	y += 3.0
	y += _add_text(x, y, pw, "ROUTE PREVIEW", 10.5, TEXT_DIM, true) + 4.0
	var pt := _preview_text()
	y += _add_text(x, y, pw, str(pt[0]), 11.5, pt[1]) + 4.0
	var wt := _warning_text()
	y += _add_text(x, y, pw, str(wt[0]), 11.0, wt[1]) + 4.0
	y += 2.0
	_add_button(Rect2(x, y, 78.0, 24.0), "Retry", "retry", null, false, BTN, 11.5, false)
	y += 24.0 + 4.0

	y += 3.0
	y += _add_text(x, y, pw, "SHORTCUTS", 10.5, TEXT_DIM, true) + 4.0
	var pin_items: Array = []
	for i in range(mini(4, _pins.size())):
		pin_items.append({"text": str(_pins[i].get("name", "")), "arg": i, "active": false})
	y = _flow_buttons(x, y, pw, pin_items, "shortcut", 24.0, 11.5, false, 5.0, 4.0, false)

	y += 3.0
	y += _add_text(x, y, pw, "TRAIN", 10.5, TEXT_DIM, true) + 4.0
	var items: Array = []
	for i in range(_trains.size()):
		items.append({"text": _truncate(str(_trains[i].get("name", "")), 26), "arg": i, "active": i == _selected_train})
	y = _flow_buttons(x, y, pw, items, "train", 23.0, 11.0, false, 4.0, 3.0, true)

	y += 4.0
	var ready := _can_start()
	_add_button(Rect2(x, y, pw, 34.0), "START DRIVING", "start_driving", null, ready, BTN_START if ready else BTN_OFF, 14.5, true)
	y += 34.0 + 4.0

	var cred := _credits_text()
	var cred_h := fr.get_multiline_string_size(cred, HORIZONTAL_ALIGNMENT_LEFT, pw, 10).y
	var cred_y := maxf(y + 2.0, bottom - cred_h)
	_add_text(x, cred_y, pw, cred, 9.5, TEXT_DIM)


func _flow_buttons(x: float, y: float, pw: float, items: Array, action: String, height: float, sz: float, bold: bool, gap_x: float, gap_y: float, selected_style: bool) -> float:
	var font := _f(bold)
	var cx := x
	var cy := y
	for i in range(items.size()):
		var item: Dictionary = items[i]
		var label := str(item.get("text", ""))
		var active := bool(item.get("active", false))
		var w := _text_w(font, label, sz) + 16.0
		if cx > x and cx + w > x + pw:
			cx = x
			cy += height + gap_y
		var arg = item.get("arg", i)
		var is_bold := bold or (selected_style and active)
		_add_button(Rect2(cx, cy, w, height), label, action, arg, active, BTN_ACTIVE if (selected_style and active) else BTN, sz, is_bold)
		cx += w + gap_x
	return cy + height + 4.0


func _draw() -> void:
	_layout()
	for cmd in _cmds:
		var t := str(cmd.get("t", ""))
		if t == "rect":
			draw_rect(cmd["rect"], cmd["bg"], true)
			var bcol: Color = cmd["border"]
			if bcol.a > 0.0:
				draw_rect(cmd["rect"], bcol, false, 1.0)
		elif t == "frame":
			draw_rect(cmd["rect"], cmd["col"], false, 1.0)
		elif t == "tex":
			draw_texture_rect(cmd["tex"], cmd["rect"], false)
		elif t == "text":
			var f := _f(bool(cmd["bold"]))
			if bool(cmd["wrap"]):
				draw_multiline_string(f, cmd["pos"], str(cmd["text"]), HORIZONTAL_ALIGNMENT_LEFT, float(cmd["width"]), int(round(float(cmd["size"]))), -1, cmd["col"])
			else:
				draw_string(f, cmd["pos"], str(cmd["text"]), HORIZONTAL_ALIGNMENT_LEFT, -1, int(round(float(cmd["size"]))), cmd["col"])
		elif t == "button":
			var rect: Rect2 = cmd["rect"]
			draw_rect(rect, cmd["bg"], true)
			draw_rect(rect, cmd["border"], false, 1.0)
			var f2 := _f(bool(cmd["bold"]))
			var sz := int(round(float(cmd["size"])))
			var baseline := rect.position.y + (rect.size.y + f2.get_ascent(sz) - f2.get_descent(sz)) * 0.5
			draw_string(f2, Vector2(rect.position.x + 4.0, baseline), str(cmd["text"]), HORIZONTAL_ALIGNMENT_CENTER, rect.size.x - 8.0, sz, TEXT)


func _hit(pos: Vector2) -> Dictionary:
	for i in range(_btns.size() - 1, -1, -1):
		var b: Dictionary = _btns[i]
		if (b["rect"] as Rect2).has_point(pos):
			return b
	return {}


func _gui_input(event: InputEvent) -> void:
	if event is InputEventMouseButton:
		var mb: InputEventMouseButton = event
		if mb.button_index == MOUSE_BUTTON_WHEEL_UP or mb.button_index == MOUSE_BUTTON_WHEEL_DOWN:
			if mb.pressed and _map_rect.has_point(mb.position):
				var anchor := Vector2((mb.position.x - _map_rect.position.x) / _map_rect.size.x, (mb.position.y - _map_rect.position.y) / _map_rect.size.y)
				var delta := 0.6 if mb.button_index == MOUSE_BUTTON_WHEEL_UP else -0.6
				_zoom_at(delta, anchor)
				accept_event()
			return
		if mb.button_index == MOUSE_BUTTON_LEFT:
			if mb.pressed:
				var hit := _hit(mb.position)
				if not hit.is_empty():
					_on_action(str(hit["action"]), hit.get("arg"))
					accept_event()
					return
				if _map_rect.has_point(mb.position):
					_dragging = true
					_drag_press = mb.position
					_drag_last = mb.position
					_drag_moved = false
					accept_event()
			else:
				if _dragging:
					_dragging = false
					if not _drag_moved and _pick != "" and _map_rect.has_point(mb.position):
						var u := (mb.position.x - _map_rect.position.x) / _map_rect.size.x
						var v := (mb.position.y - _map_rect.position.y) / _map_rect.size.y
						var ll := _lonlat_at_norm(u, v)
						_set_point(_pick, ll.x, ll.y)
					accept_event()
		return
	if event is InputEventMouseMotion:
		var mm: InputEventMouseMotion = event
		if _dragging and (mm.button_mask & MOUSE_BUTTON_MASK_LEFT) != 0:
			var delta2 := mm.position - _drag_last
			if not _drag_moved and (mm.position - _drag_press).length() > 5.0:
				_drag_moved = true
			if _drag_moved and delta2.length() > 0.0:
				_pan_norm(delta2.x / _map_rect.size.x, delta2.y / _map_rect.size.y)
				_drag_last = mm.position
			accept_event()


func _unhandled_key_input(event: InputEvent) -> void:
	if not visible or input_blocked or not (event is InputEventKey):
		return
	var k: InputEventKey = event
	if not k.pressed or k.echo:
		return
	if k.keycode == KEY_ESCAPE:
		if _search_edit != null and _search_edit.has_focus():
			_search_edit.release_focus()
		else:
			_on_back()
		get_viewport().set_input_as_handled()


func _on_back() -> void:
	_pick = ""
	_dragging = false
	_status = ""
	if _search_edit != null:
		_search_edit.release_focus()
	emit_signal("back_requested")


func _on_action(action: String, arg) -> void:
	match action:
		"back":
			_on_back()
		"options":
			options_requested.emit()
		"key_commands":
			key_commands_requested.emit()
		"quit":
			quit_requested.emit()
		"set_start":
			_pick = "" if _pick == "start" else "start"
			queue_redraw()
		"set_end":
			_pick = "" if _pick == "end" else "end"
			queue_redraw()
		"swap":
			var old_start := _start
			_start = _end
			_end = old_start
			_preview_key = ""
			_preview_state = "idle"
			_plan = {}
			_preview_error = ""
			_preview_no_rail = false
			_preview_waiting_data = false
			_plan_pending = false
			_request_paint()
			queue_redraw()
		"clear":
			_start = {}
			_end = {}
			_pick = ""
			_preview_state = "idle"
			_plan = {}
			_preview_key = ""
			_plan_pending = false
			_preview_no_rail = false
			_preview_waiting_data = false
			_preview_stage = ""
			_preview_error = ""
			_search_marker = null
			_status = ""
			_request_paint()
			queue_redraw()
		"search":
			_do_search()
		"search_result":
			_pick_result(int(arg))
		"zoom_in":
			_zoom_at(1.0, Vector2(0.5, 0.5))
		"zoom_out":
			_zoom_at(-1.0, Vector2(0.5, 0.5))
		"shortcut":
			var i := int(arg)
			if i >= 0 and i < _pins.size():
				var pin: Dictionary = _pins[i]
				var slat := float(pin["start_lat"])
				var slon := float(pin["start_lon"])
				var elat := float(pin["end_lat"])
				var elon := float(pin["end_lon"])
				_start = {"picked_lat": slat, "picked_lon": slon, "snapped_lat": slat, "snapped_lon": slon, "name": str(pin.get("start_name", "Start")), "snap_m": NAN}
				_end = {"picked_lat": elat, "picked_lon": elon, "snapped_lat": elat, "snapped_lon": elon, "name": str(pin.get("end_name", "End")), "snap_m": NAN}
				_pick = ""
				_preview_key = ""
				_preview_state = "idle"
				_plan = {}
				_plan_pending = false
				_preview_error = ""
				_preview_no_rail = false
				_preview_waiting_data = false
				_status = ""
				var mid_lat := (slat + elat) * 0.5
				var mid_lon := (slon + elon) * 0.5
				var dist_km := _haversine(slat, slon, elat, elon) / 1000.0
				var z := log(maxf(0.6, dist_km * 2.2)) / log(2.0)
				_focus_on(mid_lat, mid_lon, clampf(z, 8.5, 13.0))
				_request_paint()
				queue_redraw()
		"train":
			var ti := int(arg)
			if ti >= 0 and ti < _trains.size():
				_selected_train = ti
				if _store != null:
					_store.settings["selected_train"] = ti
					_store.save_settings()
				queue_redraw()
		"retry":
			_preview_state = "idle"
			_plan = {}
			_preview_key = ""
			_plan_pending = false
			_preview_no_rail = false
			_preview_waiting_data = false
			_preview_stage = ""
			_preview_error = ""
			_status = ""
			_rail_error = ""
			_rail_loading = false
			_rail_failures = 0
			_map_tile_retry_ms = 0
			_last_view_change_ms = 0
			_request_paint()
			queue_redraw()
		"start_driving":
			_on_start_driving()
