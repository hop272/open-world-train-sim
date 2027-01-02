extends RefCounted
## Editable tile library in the user data folder (never the game repo).
##
## Layout under <user data>/tiles/:
##   installed/<id>/         unpacked tiles (tile.json, GLBs, station/, preview, credits)
##   cache/downloads/        downloaded tile zips, hash checked (sha256)
##   cache/indexes/          cached tile index reply, reused offline
##
## The tile index comes from ONE fixed URL (DEFAULT_INDEX_URL, override with
## OW_TILE_INDEX_URL). Tiles are fetched on demand: when a route loads, only the
## tiles that belong to that route (its stations, or their world position near
## the route) are downloaded and applied. Installed tiles are reused on repeat
## routes. OW_TILES_OFF=1 switches tiles off for tests that isolate other
## systems.

const TilePlugin = preload("res://tiles/tile_plugin.gd")

const DEFAULT_INDEX_URL := "https://raw.githubusercontent.com/hop272/owts-stations/main/tiles/index.json"
const INDEX_URL_ENV := "OW_TILE_INDEX_URL"
const TILES_OFF_ENV := "OW_TILES_OFF"
const CACHE_LIMIT_ENV := "OW_TILE_CACHE_MB"
const CACHE_LIMIT_MB_DEFAULT := 256.0
const INDEX_MAX_BYTES := 2 * 1024 * 1024
const ZIP_MAX_BYTES := 128 * 1024 * 1024
const ROUTE_MATCH_M := 600.0
const UA := "OpenWorldTrainSim/0.6.0 (editable tiles; https://github.com/hop272/open-world-train-sim)"

var data_dir := ""
var root_dir := ""
var installed_dir := ""
var cache_dir := ""
var downloads_dir := ""
var indexes_dir := ""
var catalog: Array = []             # index entries
var installed: Dictionary = {}      # id -> validated tile dict
var local_errors: Array = []
var index_notes: Array = []
var status_message := ""
var refreshing := false
var downloading: Dictionary = {}    # id -> version
var notes: Array = []
var active: Array = []              # tiles active for the current route
var stats: Dictionary = {"downloads": 0, "installs": 0, "cache_hits": 0, "index_fetches": 0}
var change_counter := 0

var _catalog_by_id: Dictionary = {}
var _index_entries: Array = []
var _index_url := ""
var _route_world = null
var _route_names: Array = []
var _attempted: Dictionary = {}
var _active_sig := ""
var _jobs: Array = []
var _results: Array = []
var _mutex := Mutex.new()
var _worker: Thread = null
var _stop := false
var _anchor_t := -1000.0


static func is_off() -> bool:
	return OS.get_environment(TILES_OFF_ENV).strip_edges() == "1"


func setup(app_store) -> void:
	data_dir = str(app_store.data_dir()) if app_store != null else OS.get_user_data_dir()
	root_dir = data_dir.path_join("tiles")
	installed_dir = root_dir.path_join("installed")
	cache_dir = root_dir.path_join("cache")
	downloads_dir = cache_dir.path_join("downloads")
	indexes_dir = cache_dir.path_join("indexes")
	for d in [root_dir, installed_dir, cache_dir, downloads_dir, indexes_dir]:
		DirAccess.make_dir_recursive_absolute(d)
	scan_installed()
	_load_cached_index()
	_rebuild_catalog()


func shutdown() -> void:
	_mutex.lock()
	_stop = true
	_mutex.unlock()
	if _worker != null:
		_worker.wait_to_finish()
		_worker = null


func default_index_url() -> String:
	var env := OS.get_environment(INDEX_URL_ENV).strip_edges()
	return env if env != "" else DEFAULT_INDEX_URL


static func is_valid_index_url(url: String) -> bool:
	var u := url.strip_edges()
	if u == "":
		return false
	if u.begins_with("http://") or u.begins_with("https://") or u.begins_with("file://"):
		return true
	if u.begins_with("/") or (u.length() > 2 and u[1] == ":"):
		return true
	return false


static func local_path_of(url: String) -> String:
	var u := url.strip_edges()
	if u.begins_with("http://") or u.begins_with("https://"):
		return ""
	if u.begins_with("file://"):
		return u.substr(7).uri_decode()
	return u


static func resolve_url(base: String, rel: String) -> String:
	var r := rel.strip_edges()
	if r == "":
		return ""
	if r.begins_with("http://") or r.begins_with("https://") or r.begins_with("file://"):
		return r
	if r.begins_with("/") or (r.length() > 2 and r[1] == ":"):
		return r
	var b := base.strip_edges()
	if b.begins_with("file://"):
		return "file://" + b.substr(7).uri_decode().get_base_dir().path_join(r)
	return b.get_base_dir().path_join(r)


func _index_cache_path(url: String) -> String:
	return indexes_dir.path_join(str(url).sha1_text() + ".json")


func _save_cached_index(url: String, text: String) -> void:
	var cp := _index_cache_path(url)
	var tmp := cp + ".part"
	var f := FileAccess.open(tmp, FileAccess.WRITE)
	if f == null:
		return
	f.store_string(text)
	f.close()
	DirAccess.rename_absolute(tmp, cp)


func scan_installed() -> void:
	installed.clear()
	local_errors.clear()
	var d := DirAccess.open(installed_dir)
	if d == null:
		return
	for sub in d.get_directories():
		var s := str(sub)
		if s.begins_with("."):
			continue
		var dir := installed_dir.path_join(s)
		var res := TilePlugin.validate_folder(dir)
		if not bool(res.get("ok", false)):
			local_errors.append({"source": dir, "errors": res.get("errors", [])})
			continue
		var tile: Dictionary = res["tile"]
		installed[str(tile["id"])] = tile


func _load_cached_index() -> void:
	_index_entries = []
	_index_url = default_index_url()
	var cp := _index_cache_path(_index_url)
	if FileAccess.file_exists(cp):
		var res := _parse_index_text(_index_url, FileAccess.get_file_as_string(cp))
		if bool(res.get("ok", false)):
			_index_entries = res["tiles"]


func _parse_index_text(url: String, text: String) -> Dictionary:
	var errors: Array = []
	var out: Array = []
	var parser := JSON.new()
	if parser.parse(text) != OK:
		return {"ok": false, "errors": ["not valid JSON at line %d: %s" % [parser.get_error_line(), parser.get_error_message()]], "tiles": []}
	if not (parser.data is Dictionary):
		return {"ok": false, "errors": ["the top level must be a JSON object"], "tiles": []}
	var d: Dictionary = parser.data
	for k in d.keys():
		if not ["schema", "name", "updated", "description", "tiles"].has(str(k)):
			errors.append("unknown field '%s'" % str(k))
	if not (d.get("schema", null) is int or d.get("schema", null) is float) or int(d.get("schema", 0)) != 1:
		errors.append("schema: must be 1")
	if not (d.get("tiles", null) is Array):
		errors.append("tiles: must be a list")
	if not errors.is_empty():
		return {"ok": false, "errors": errors, "tiles": []}
	var arr: Array = d["tiles"]
	var seen := {}
	for i in range(arr.size()):
		var raw: Variant = arr[i]
		var p := "tiles[%d]" % i
		if not (raw is Dictionary):
			errors.append("%s: must be an object" % p)
			continue
		var e: Dictionary = raw
		var ee: Array = []
		for k in e.keys():
			if not ["id", "name", "author", "version", "licence", "game_version", "stations", "description", "world_position", "zip", "sha256", "size", "preview"].has(str(k)):
				ee.append("%s: unknown field '%s'" % [p, str(k)])
		for key in ["id", "name", "author", "version", "licence", "game_version", "zip", "sha256"]:
			if not e.has(key):
				ee.append("%s.%s: missing" % [p, key])
			elif not (e[key] is String) or str(e[key]).strip_edges() == "":
				ee.append("%s.%s: must not be empty" % [p, key])
		var id := str(e.get("id", "")).strip_edges()
		if id != "" and not TilePlugin.StationPlugin._matches(id, TilePlugin.ID_PATTERN):
			ee.append("%s.id: '%s' is not a lower-case id" % [p, id])
		if id != "" and seen.has(id):
			ee.append("%s.id: duplicate id '%s'" % [p, id])
		var ver := str(e.get("version", "")).strip_edges()
		if ver != "" and TilePlugin.StationPlugin.parse_semver(ver).is_empty():
			ee.append("%s.version: '%s' must be X.Y.Z" % [p, ver])
		var gv := str(e.get("game_version", "")).strip_edges()
		if gv != "" and str(TilePlugin.StationPlugin.check_version_requirement(gv, "1.0.0").get("error", "")).find("has a bad version") >= 0:
			ee.append("%s.game_version: bad requirement '%s'" % [p, gv])
		var sha := str(e.get("sha256", "")).strip_edges().to_lower()
		if sha != "" and (sha.length() != 64 or not sha.is_valid_hex_number()):
			ee.append("%s.sha256: must be 64 hex characters" % p)
		var size := 0
		if e.has("size"):
			if not TilePlugin.StationPlugin._is_intlike(e["size"]) or float(e["size"]) < 0.0:
				ee.append("%s.size: must be a byte count (0 or more)" % p)
			else:
				size = int(e["size"])
		var stations: Array = []
		if e.has("stations"):
			if not (e["stations"] is Array):
				ee.append("%s.stations: must be a list of station names" % p)
			else:
				for s in e["stations"]:
					if not (s is String) or str(s).strip_edges() == "":
						ee.append("%s.stations: must hold non-empty station names" % p)
					else:
						stations.append(str(s).strip_edges())
		if not (e.get("description", "") is String):
			ee.append("%s.description: must be a string" % p)
		var wp_ok := false
		var wx := 0.0
		var wy := 0.0
		var wz := 0.0
		if not (e.get("world_position", null) is Dictionary):
			ee.append("%s.world_position: must be an object with x, y and z" % p)
		else:
			var wp: Dictionary = e["world_position"]
			var wok := true
			for axis in ["x", "y", "z"]:
				if not wp.has(axis) or not TilePlugin._is_number(wp[axis]):
					ee.append("%s.world_position.%s: must be a number" % [p, axis])
					wok = false
			if wok:
				wp_ok = true
				wx = float(wp["x"])
				wy = float(wp["y"])
				wz = float(wp["z"])
		if e.has("preview") and not (e["preview"] is String):
			ee.append("%s.preview: must be a URL or path string" % p)
		if not ee.is_empty():
			for msg in ee:
				errors.append(str(msg))
			continue
		seen[id] = true
		var vchk := TilePlugin.StationPlugin.check_version_requirement(gv, TilePlugin.game_version())
		out.append({
			"id": id, "name": str(e["name"]).strip_edges(), "author": str(e["author"]).strip_edges(),
			"version": ver, "licence": str(e["licence"]).strip_edges(), "game_version": gv,
			"stations": stations, "description": str(e.get("description", "")),
			"world_position": {"x": wx, "y": wy, "z": wz}, "world_position_ok": wp_ok,
			"zip": str(e["zip"]).strip_edges(), "zip_url": resolve_url(url, str(e["zip"])),
			"sha256": sha, "size": size,
			"preview": str(e.get("preview", "")).strip_edges(),
			"preview_url": resolve_url(url, str(e.get("preview", ""))),
			"source_url": url, "compatible": bool(vchk.get("ok", false)),
			"compatible_note": str(vchk.get("error", "")),
		})
	return {"ok": true, "errors": errors, "tiles": out}


func _apply_index_text(url: String, text: String, from_cache: bool) -> void:
	var res := _parse_index_text(url, text)
	if not bool(res.get("ok", false)):
		index_notes.append("%s: %s" % [url, "; ".join(res["errors"])])
		return
	for msg in res["errors"]:
		index_notes.append("%s: %s" % [url, str(msg)])
	_index_entries = res["tiles"]
	_index_url = url
	if not from_cache:
		_save_cached_index(url, text)
	elif res["errors"].is_empty():
		index_notes.append("%s: offline, using the cached tile index" % url)


func _rebuild_catalog() -> void:
	catalog.clear()
	_catalog_by_id.clear()
	for e in _index_entries:
		var id := str(e["id"])
		if _catalog_by_id.has(id):
			continue
		_catalog_by_id[id] = e
		catalog.append(e)


func catalog_entry(id: String) -> Dictionary:
	return _catalog_by_id.get(id, {})


func refresh_all() -> void:
	if is_off() or refreshing:
		return
	refreshing = true
	index_notes.clear()
	status_message = "Reading the tile index..."
	var url := default_index_url()
	_index_url = url
	var lp := local_path_of(url)
	if lp != "":
		if FileAccess.file_exists(lp):
			_apply_index_text(url, FileAccess.get_file_as_string(lp), false)
		else:
			var cp := _index_cache_path(url)
			if FileAccess.file_exists(cp):
				_apply_index_text(url, FileAccess.get_file_as_string(cp), true)
				index_notes.append("%s: index file is missing (%s)" % [url, lp])
			else:
				index_notes.append("%s: index file is missing (%s)" % [url, lp])
		_finish_refresh()
		return
	_enqueue({"kind": "index", "url": url})
	_ensure_worker()


func _finish_refresh() -> void:
	refreshing = false
	_rebuild_catalog()
	status_message = "Tile index: %d tile(s)." % catalog.size()
	print("[tiles] refresh: %s" % status_message)
	for n in index_notes:
		print("[tiles] index: %s" % str(n))
	_apply_route()


# ---------------------------------------------------------------- background jobs

func _ensure_worker() -> void:
	if _worker != null:
		return
	_stop = false
	_worker = Thread.new()
	if _worker.start(_worker_loop) != OK:
		_worker = null


func _enqueue(job: Dictionary) -> void:
	_mutex.lock()
	_jobs.append(job)
	_mutex.unlock()


func _worker_loop() -> void:
	while true:
		var job: Dictionary = {}
		_mutex.lock()
		if _stop:
			_mutex.unlock()
			return
		if not _jobs.is_empty():
			job = _jobs.pop_front()
			_mutex.unlock()
			if job.is_empty():
				OS.delay_msec(12)
				continue
			var res := _run_job(job)
			_mutex.lock()
			_results.append(res)
			_mutex.unlock()
		else:
			_mutex.unlock()
			OS.delay_msec(12)


func _is_stopped() -> bool:
	_mutex.lock()
	var s := _stop
	_mutex.unlock()
	return s


func _run_job(job: Dictionary) -> Dictionary:
	var kind := str(job.get("kind", ""))
	if kind == "index":
		var url := str(job["url"])
		var r := _http_get(url, INDEX_MAX_BYTES, 20.0)
		return {"kind": "index", "url": url, "ok": bool(r["ok"]), "text": str(r.get("text", "")), "error": str(r["error"])}
	if kind == "zip":
		var dest := str(job["dest"])
		var r2 := _http_get(str(job["url"]), ZIP_MAX_BYTES, 90.0)
		if not bool(r2["ok"]):
			return {"kind": "zip", "id": str(job["id"]), "ok": false, "error": str(r2["error"]), "dest": dest}
		var part := dest + ".part"
		DirAccess.make_dir_recursive_absolute(dest.get_base_dir())
		var f := FileAccess.open(part, FileAccess.WRITE)
		if f == null:
			return {"kind": "zip", "id": str(job["id"]), "ok": false, "error": "cannot write %s" % dest, "dest": dest}
		f.store_buffer(r2["bytes"])
		f.close()
		var got := FileAccess.get_sha256(part)
		return {"kind": "zip", "id": str(job["id"]), "ok": true, "error": "", "dest": dest, "part": part, "sha256": got, "expected": str(job.get("sha256", "")), "version": str(job.get("version", ""))}
	return {"kind": kind, "ok": false, "error": "unknown job"}


func poll() -> void:
	if _worker != null or not _results.is_empty():
		var res: Array = []
		_mutex.lock()
		if not _results.is_empty():
			res = _results.duplicate()
			_results.clear()
		_mutex.unlock()
		for r in res:
			_apply_result(r)
	_resolve_pending()


func _apply_result(r: Dictionary) -> void:
	var kind := str(r.get("kind", ""))
	if kind == "index":
		var url := str(r["url"])
		stats["index_fetches"] = int(stats.get("index_fetches", 0)) + 1
		if bool(r["ok"]):
			_apply_index_text(url, str(r["text"]), false)
		else:
			var cp := _index_cache_path(url)
			if FileAccess.file_exists(cp):
				_apply_index_text(url, FileAccess.get_file_as_string(cp), true)
				index_notes.append("%s: %s (offline, using the cached tile index)" % [url, str(r["error"])])
			else:
				index_notes.append("%s: %s" % [url, str(r["error"])])
		_finish_refresh()
		return
	if kind == "zip":
		var id := str(r["id"])
		downloading.erase(id)
		var e := catalog_entry(id)
		if not bool(r["ok"]):
			status_message = "Download of tile '%s' failed: %s" % [id, str(r["error"])]
			notes.append(status_message)
			print("[tiles] download failed: %s" % status_message)
			return
		var got := str(r.get("sha256", "")).to_lower()
		var want := str(r.get("expected", "")).to_lower()
		var part := str(r.get("part", ""))
		if want != "" and got != want:
			if FileAccess.file_exists(part):
				DirAccess.remove_absolute(part)
			status_message = "Checksum mismatch for tile '%s': the index says %s, the downloaded file has %s." % [id, want, got]
			notes.append(status_message)
			print("[tiles] install failed: %s" % status_message)
			return
		var dest := str(r["dest"])
		if FileAccess.file_exists(dest):
			DirAccess.remove_absolute(dest)
		if DirAccess.rename_absolute(part, dest) != OK:
			status_message = "Could not save the downloaded tile zip for '%s'." % id
			notes.append(status_message)
			return
		stats["downloads"] = int(stats.get("downloads", 0)) + 1
		if e.is_empty():
			status_message = "Tile '%s' is not in the tile index." % id
			notes.append(status_message)
			return
		_finish_install(e, dest)


# ---------------------------------------------------------------- install / route

func _key(e: Dictionary) -> String:
	return "%s@%s" % [str(e["id"]), str(e["version"])]


func _sha_matches(path: String, expected: String) -> bool:
	var want := expected.strip_edges().to_lower()
	if want == "":
		return true
	if not FileAccess.file_exists(path):
		return false
	return FileAccess.get_sha256(path).to_lower() == want


func _finish_install(e: Dictionary, zip_path: String) -> void:
	var id := str(e["id"])
	var version := str(e["version"])
	downloading.erase(id)
	var dest_dir := installed_dir.path_join(id)
	var res := TilePlugin.load_zip(zip_path, dest_dir)
	if not bool(res.get("ok", false)):
		var errs: Array = res.get("errors", [])
		status_message = "Tile '%s' failed validation: %s" % [id, "; ".join(errs)]
		notes.append(status_message)
		print("[tiles] install failed: %s" % status_message)
		_apply_route()
		return
	var tile: Dictionary = res["tile"]
	if str(tile["id"]) != id or str(tile["version"]) != version:
		TilePlugin.StationPlugin._remove_dir_recursive(dest_dir)
		status_message = "The zip for tile '%s' holds '%s' %s, but the index says '%s' %s." % [id, str(tile["id"]), str(tile["version"]), id, version]
		notes.append(status_message)
		print("[tiles] install failed: %s" % status_message)
		_apply_route()
		return
	installed[id] = tile
	stats["installs"] = int(stats.get("installs", 0)) + 1
	status_message = "Installed tile %s %s." % [str(tile["name"]), version]
	print("[tiles] installed tile '%s' %s to %s" % [id, version, dest_dir])
	_prune_cache()
	_apply_route()


func _start_download(e: Dictionary) -> void:
	var id := str(e["id"])
	var version := str(e["version"])
	if is_off() or not bool(e.get("compatible", false)) or downloading.has(id):
		return
	var key := _key(e)
	if _attempted.has(key):
		return
	_attempted[key] = true
	var dest := downloads_dir.path_join("%s-%s.zip" % [id, version])
	if FileAccess.file_exists(dest) and _sha_matches(dest, str(e["sha256"])):
		stats["cache_hits"] = int(stats.get("cache_hits", 0)) + 1
		print("[tiles] cached zip for '%s' %s found; installing without download" % [id, version])
		_finish_install(e, dest)
		return
	if FileAccess.file_exists(dest):
		DirAccess.remove_absolute(dest)
	var lp := local_path_of(str(e["zip_url"]))
	if lp != "":
		if not FileAccess.file_exists(lp):
			status_message = "Tile zip is missing: %s" % lp
			notes.append(status_message)
			print("[tiles] install failed: %s" % status_message)
			return
		if not _sha_matches(lp, str(e["sha256"])):
			status_message = "Checksum mismatch for tile zip: %s" % lp
			notes.append(status_message)
			print("[tiles] install failed: %s" % status_message)
			return
		DirAccess.make_dir_recursive_absolute(downloads_dir)
		var bytes := FileAccess.get_file_as_bytes(lp)
		var f := FileAccess.open(dest, FileAccess.WRITE)
		if f == null:
			status_message = "Could not cache tile zip: %s" % dest
			notes.append(status_message)
			return
		f.store_buffer(bytes)
		f.close()
		stats["cache_hits"] = int(stats.get("cache_hits", 0)) + 1
		_finish_install(e, dest)
		return
	downloading[id] = version
	status_message = "Downloading tile %s..." % str(e.get("name", id))
	print("[tiles] route needs tile '%s' %s: downloading %s" % [id, version, str(e["zip_url"])])
	_enqueue({"kind": "zip", "id": id, "url": str(e["zip_url"]), "dest": dest, "sha256": str(e["sha256"]), "version": version})
	_ensure_worker()


# Called after a route is built. Keeps only the tiles whose world position is
# near this route; their zips are fetched on demand and installed tiles are
# reused without a download.
func start_route(world, station_names: Array) -> void:
	_route_world = world
	_route_names = []
	for n in station_names:
		var norm := TilePlugin.normalize_station_name(str(n))
		if norm != "" and not _route_names.has(norm):
			_route_names.append(norm)
	_attempted.clear()
	_anchor_t = -1000.0
	if is_off() or world == null or not world.has_method("route_s_near"):
		active = []
		_active_sig = ""
		change_counter += 1
		return
	_apply_route()
	refresh_all()


func stop_route() -> void:
	_route_world = null
	_route_names = []
	_anchor_t = -1000.0
	if not active.is_empty() or _active_sig != "":
		active = []
		_active_sig = ""
		change_counter += 1


# Station names a tile names: its manifest stations plus the stations of its
# station entries, normalised.
static func _tile_station_names(tile: Dictionary) -> Array:
	var out: Array = []
	for s in tile.get("stations", []):
		var norm := TilePlugin.normalize_station_name(str(s))
		if norm != "" and not out.has(norm):
			out.append(norm)
	for ent in tile.get("entries", []):
		if not (ent is Dictionary) or str(ent.get("kind", "")) != "station":
			continue
		var plugin: Dictionary = ent.get("plugin", {})
		for s in plugin.get("stations", []):
			var norm2 := TilePlugin.normalize_station_name(str(s))
			if norm2 != "" and not out.has(norm2):
				out.append(norm2)
	return out


func _stations_now() -> Array:
	if _route_world == null or not is_instance_valid(_route_world):
		return []
	if _route_world.has_method("stations_snapshot"):
		return _route_world.stations_snapshot()
	return _route_world.lineside_info().get("stations", [])


# Geographic anchor of a tile in the current world frame. A tile with a
# station entry belongs where the map data places that station: the station
# plugin placement rule (platform and offsets from the map platform data)
# instead of the route start frame. On the route the tile was authored for
# this equals world_position; another route can place the station a little
# differently (the platform stretch depends on the route). Returns {"ok":
# true, "anchor": Vector3, "station": String}, {"pending": true} while the
# station map data is not loaded yet, or {} when no station entry can anchor
# the tile.
static func _station_anchor(tile: Dictionary, stations_info: Array) -> Dictionary:
	var saw_station := false
	for ent in tile.get("entries", []):
		if not (ent is Dictionary) or str(ent.get("kind", "")) != "station":
			continue
		var plugin: Dictionary = ent.get("plugin", {})
		if plugin.is_empty() or not bool(plugin.get("game_compatible", false)):
			continue
		for sn in plugin.get("stations", []):
			var want := TilePlugin.normalize_station_name(str(sn))
			if want == "":
				continue
			saw_station = true
			for st in stations_info:
				if not (st is Dictionary):
					continue
				if TilePlugin.normalize_station_name(str(st.get("name", ""))) != want:
					continue
				var tr: Dictionary = TilePlugin.StationPlugin.placement_transform(plugin, st)
				if bool(tr.get("ok", false)):
					var xf: Transform3D = tr["transform"]
					return {"ok": true, "anchor": xf.origin, "station": want}
				break
	if saw_station:
		return {"pending": true}
	return {}


static func _world_pos_of(e: Dictionary) -> Variant:
	var pos: Variant = e.get("world_position", null)
	if not (pos is Dictionary):
		return null
	return Vector3(float(pos.get("x", 0.0)), float(pos.get("y", 0.0)), float(pos.get("z", 0.0)))


func _tile_needed(e: Dictionary) -> Dictionary:
	var w: Variant = _world_pos_of(e)
	if w == null:
		return {}
	var wp: Vector3 = w
	var s := float(_route_world.route_s_near(wp.x, wp.z, ROUTE_MATCH_M))
	if s < 0.0:
		return {}
	var k := int(_route_world.tile_of_s(s))
	if k < 0 or k >= int(_route_world.tile_count()):
		return {}
	return {"k": k, "s": s}


# True when the tile belongs to this route. A tile that names stations belongs
# to a route that visits one of those stations (the names come from the whole
# planned route, not from the route start point). Other tiles use their world
# position near the route.
func _tile_on_route(e: Dictionary, tile: Dictionary) -> bool:
	var names: Array = []
	if tile.is_empty():
		for s in e.get("stations", []):
			var norm := TilePlugin.normalize_station_name(str(s))
			if norm != "" and not names.has(norm):
				names.append(norm)
	else:
		names = _tile_station_names(tile)
	if not names.is_empty() and not _route_names.is_empty():
		for n in names:
			if _route_names.has(n):
				return true
		return false
	return not _tile_needed(e).is_empty()


func _apply_route() -> void:
	if is_off() or _route_world == null or not is_instance_valid(_route_world):
		return
	var want: Array = []
	var stations_info: Array = []
	var stations_loaded := false
	for e in catalog:
		if not bool(e.get("compatible", false)):
			continue
		var id := str(e["id"])
		var ver := str(e["version"])
		var inst: Dictionary = installed.get(id, {})
		if inst.is_empty() or not bool(inst.get("game_compatible", false)):
			if _tile_on_route(e, {}):
				_start_download(e)
			continue
		if not _tile_on_route(e, inst):
			continue
		var anchor: Variant = null
		var pending := false
		var station := ""
		if not _tile_station_names(inst).is_empty():
			if not stations_loaded:
				stations_info = _stations_now()
				stations_loaded = true
			var anc := _station_anchor(inst, stations_info)
			if bool(anc.get("ok", false)):
				anchor = anc["anchor"]
				station = str(anc.get("station", ""))
			elif bool(anc.get("pending", false)):
				pending = true
		if not pending and anchor == null:
			var wp: Variant = _world_pos_of(e)
			if wp == null:
				continue
			anchor = wp
		var k := -1
		if not pending:
			var av: Vector3 = anchor
			var s := float(_route_world.route_s_near(av.x, av.z, ROUTE_MATCH_M))
			if s < 0.0:
				continue
			k = int(_route_world.tile_of_s(s))
			if k < 0 or k >= int(_route_world.tile_count()):
				continue
		var a := {
			"id": id, "version": str(inst["version"]), "index_k": k, "tile": inst, "entry": e,
			"anchor_pending": pending, "anchor_station": station,
		}
		if not pending:
			a["anchor"] = anchor
		want.append(a)
		if str(inst["version"]) != ver:
			_start_download(e)
	want.sort_custom(func(a, b): return str(a["id"]) < str(b["id"]))
	var parts: Array = []
	for a in want:
		parts.append("%s@%s:k%d" % [str(a["id"]), str(a["version"]), int(a["index_k"])])
	var sig := ",".join(parts)
	if sig != _active_sig:
		_active_sig = sig
		active = want
		change_counter += 1
		if want.is_empty():
			print("[tiles] no editable tile applies to this route")
		else:
			for a in want:
				var kinds: Array = []
				for ent in a["tile"].get("entries", []):
					kinds.append(str(ent["kind"]))
				if bool(a.get("anchor_pending", false)):
					print("[tiles] tile '%s' %s is on this route; waiting for its station map data (entries: %s)" % [str(a["id"]), str(a["version"]), ", ".join(kinds)])
				else:
					var ap: Vector3 = a["anchor"]
					print("[tiles] active tile '%s' %s at stream tile %d anchor=(%.2f, %.2f, %.2f) station=%s (entries: %s)" % [str(a["id"]), str(a["version"]), int(a["index_k"]), ap.x, ap.y, ap.z, str(a.get("anchor_station", "")), ", ".join(kinds)])


# Called from poll(): a route map tile that arrives while driving can bring the
# station map data that anchors a pending tile. Re-run the route matching then,
# so the tile takes its own chunk and mask instead of the route start.
func _resolve_pending() -> void:
	if _route_world == null or not is_instance_valid(_route_world):
		return
	var any_pending := false
	for a in active:
		if bool(a.get("anchor_pending", false)):
			any_pending = true
			break
	if not any_pending:
		return
	var now := Time.get_ticks_msec() / 1000.0
	if now - _anchor_t < 0.25:
		return
	_anchor_t = now
	var stations_info: Array = _stations_now()
	for a in active:
		if not bool(a.get("anchor_pending", false)):
			continue
		if bool(_station_anchor(a["tile"], stations_info).get("ok", false)):
			_apply_route()
			return


func station_replace_names() -> Array:
	var out: Array = []
	for idv in installed.keys():
		var t: Dictionary = installed[idv]
		if not bool(t.get("game_compatible", false)):
			continue
		for s in t.get("stations", []):
			if not out.has(str(s)):
				out.append(str(s))
	return out


func _dir_size(path: String) -> int:
	var d := DirAccess.open(path)
	if d == null:
		return 0
	var total := 0
	d.list_dir_begin()
	var f := d.get_next()
	while f != "":
		if f != "." and f != "..":
			var p := path.path_join(f)
			if d.current_is_dir():
				total += _dir_size(p)
			else:
				var fh := FileAccess.open(p, FileAccess.READ)
				if fh != null:
					total += fh.get_length()
					fh.close()
		f = d.get_next()
	d.list_dir_end()
	return total


func cache_limit_bytes() -> int:
	var mb := CACHE_LIMIT_MB_DEFAULT
	var env := OS.get_environment(CACHE_LIMIT_ENV).strip_edges()
	if env != "":
		var v := float(env)
		if is_finite(v) and v > 0.0:
			mb = v
	return int(mb * 1024.0 * 1024.0)


func cache_stats() -> Dictionary:
	return {
		"bytes": _dir_size(root_dir), "installed_bytes": _dir_size(installed_dir),
		"downloads_bytes": _dir_size(downloads_dir), "limit_bytes": cache_limit_bytes(),
		"installed": installed.size(), "active": active.size(),
	}


# Drop cached download zips that are not the zip of an installed tile when the
# tiles folder is over OW_TILE_CACHE_MB (default 256 MB).
func _prune_cache() -> void:
	var limit := cache_limit_bytes()
	var total := _dir_size(root_dir)
	if total <= limit:
		return
	var d := DirAccess.open(downloads_dir)
	if d == null:
		return
	var keep := {}
	for idv in installed.keys():
		var t: Dictionary = installed[idv]
		keep["%s-%s.zip" % [str(idv), str(t["version"])]] = true
	var names: Array = []
	for f in d.get_files():
		names.append(str(f))
	names.sort()
	for f in names:
		if total <= limit:
			break
		if keep.has(f):
			continue
		var p := downloads_dir.path_join(f)
		var sz := 0
		var fh := FileAccess.open(p, FileAccess.READ)
		if fh != null:
			sz = fh.get_length()
			fh.close()
		if DirAccess.remove_absolute(p) == OK:
			total -= sz


# Blocking HTTPS GET with redirects (GitHub release assets answer 302 to a
# content host). Only runs on the worker thread. Stops promptly on shutdown.
func _http_get(url: String, max_bytes: int, timeout_s: float) -> Dictionary:
	var cur := url
	for _hop in range(6):
		var r := _http_get_once(cur, max_bytes, timeout_s)
		if bool(r.get("ok", false)):
			return r
		var code := int(r.get("redirect", 0))
		if code == 0:
			return r
		var loc := str(r.get("location", ""))
		if loc == "":
			return {"ok": false, "bytes": PackedByteArray(), "text": "", "error": "HTTP %d without Location" % code}
		if loc.begins_with("http://") or loc.begins_with("https://"):
			cur = loc
		elif loc.begins_with("/"):
			var s := cur.find("://")
			var s2 := cur.find("/", s + 3) if s >= 0 else -1
			cur = (cur if s2 < 0 else cur.substr(0, s2)) + loc
		else:
			cur = cur.substr(0, cur.rfind("/") + 1) + loc
	return {"ok": false, "bytes": PackedByteArray(), "text": "", "error": "too many redirects"}


func _http_get_once(url: String, max_bytes: int, timeout_s: float) -> Dictionary:
	var rest := url
	var tls: TLSOptions = TLSOptions.client()
	var port := 443
	if rest.begins_with("https://"):
		rest = rest.substr(8)
	elif rest.begins_with("http://"):
		rest = rest.substr(7)
		port = 80
	else:
		return {"ok": false, "bytes": PackedByteArray(), "text": "", "error": "not an http URL"}
	var slash := rest.find("/")
	var host := rest if slash < 0 else rest.substr(0, slash)
	var path := "/" if slash < 0 else rest.substr(slash)
	var http := HTTPClient.new()
	var err := http.connect_to_host(host, port, tls)
	if err != OK:
		return {"ok": false, "bytes": PackedByteArray(), "text": "", "error": "connect error %d" % err}
	var timeout_ms := int(timeout_s * 1000.0)
	var t0 := Time.get_ticks_msec()
	while true:
		if _is_stopped():
			http.close()
			return {"ok": false, "bytes": PackedByteArray(), "text": "", "error": "stopped"}
		if Time.get_ticks_msec() - t0 > timeout_ms:
			http.close()
			return {"ok": false, "bytes": PackedByteArray(), "text": "", "error": "timeout"}
		http.poll()
		var st := http.get_status()
		if st == HTTPClient.STATUS_RESOLVING or st == HTTPClient.STATUS_CONNECTING:
			OS.delay_msec(10)
			continue
		if st == HTTPClient.STATUS_CONNECTED:
			break
		http.close()
		return {"ok": false, "bytes": PackedByteArray(), "text": "", "error": "connection failed (%d)" % st}
	err = http.request(HTTPClient.METHOD_GET, path, ["User-Agent: " + UA, "Accept: */*"])
	if err != OK:
		http.close()
		return {"ok": false, "bytes": PackedByteArray(), "text": "", "error": "request error %d" % err}
	t0 = Time.get_ticks_msec()
	while true:
		if _is_stopped():
			http.close()
			return {"ok": false, "bytes": PackedByteArray(), "text": "", "error": "stopped"}
		if Time.get_ticks_msec() - t0 > timeout_ms:
			http.close()
			return {"ok": false, "bytes": PackedByteArray(), "text": "", "error": "timeout"}
		http.poll()
		var st2 := http.get_status()
		if st2 == HTTPClient.STATUS_REQUESTING:
			OS.delay_msec(10)
			continue
		if st2 == HTTPClient.STATUS_BODY or st2 == HTTPClient.STATUS_CONNECTED:
			break
		http.close()
		return {"ok": false, "bytes": PackedByteArray(), "text": "", "error": "response failed (%d)" % st2}
	var bytes := PackedByteArray()
	t0 = Time.get_ticks_msec()
	while http.get_status() == HTTPClient.STATUS_BODY:
		if _is_stopped():
			http.close()
			return {"ok": false, "bytes": PackedByteArray(), "text": "", "error": "stopped"}
		if Time.get_ticks_msec() - t0 > timeout_ms:
			http.close()
			return {"ok": false, "bytes": PackedByteArray(), "text": "", "error": "timeout"}
		http.poll()
		var chunk := http.read_response_body_chunk()
		if chunk.size() == 0:
			OS.delay_msec(5)
		else:
			bytes.append_array(chunk)
			if bytes.size() > max_bytes:
				http.close()
				return {"ok": false, "bytes": PackedByteArray(), "text": "", "error": "reply too large"}
	var code := http.get_response_code()
	var loc := ""
	if code == 301 or code == 302 or code == 303 or code == 307 or code == 308:
		var hdr: Dictionary = http.get_response_headers_as_dictionary()
		loc = str(hdr.get("location", hdr.get("Location", ""))).strip_edges()
	http.close()
	if code != 200:
		var out := {"ok": false, "bytes": PackedByteArray(), "text": "", "error": "HTTP %d" % code}
		if code == 301 or code == 302 or code == 303 or code == 307 or code == 308:
			out["redirect"] = code
			out["location"] = loc
		return out
	return {"ok": true, "bytes": bytes, "text": bytes.get_string_from_utf8(), "error": ""}
