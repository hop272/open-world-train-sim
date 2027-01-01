extends RefCounted
## Station plugin library in the user data folder (never the game repo).
##
## Layout under <user data>/stations/:
##   state.json              enabled ids, extra index URLs, install records
##   plugins/<id>/           installed plugin folders (station.json, glb, png, credits)
##   <name>.zip              a plugin zip dropped in by hand (unpacked to cache/extracted)
##   cache/downloads/        downloaded plugin zips, hash checked (sha256)
##   cache/indexes/          cached index.json replies, reused offline
##   cache/previews/         cached preview pictures for the menu cards
##   cache/extracted/        unpacked hand-dropped zips
##
## The index comes from ONE fixed URL (DEFAULT_INDEX_URL, easy to change or
## override with OW_STATION_INDEX_URL) plus any extra index URLs the player adds.
## The whole stations folder is bounded by OW_STATION_CACHE_MB (default 256 MB).

const StationPlugin = preload("res://station_plugins/station_plugin.gd")

const DEFAULT_INDEX_URL := "https://raw.githubusercontent.com/hop272/owts-stations/main/index.json"
const INDEX_URL_ENV := "OW_STATION_INDEX_URL"
const CACHE_LIMIT_ENV := "OW_STATION_CACHE_MB"
const CACHE_LIMIT_MB_DEFAULT := 256.0
const STATE_VERSION := 1
const INDEX_MAX_BYTES := 2 * 1024 * 1024
const PREVIEW_MAX_BYTES := 4 * 1024 * 1024
const ZIP_MAX_BYTES := 64 * 1024 * 1024
const UA := "OpenWorldTrainSim/0.6.0 (station plugins; https://github.com/hop272/open-world-train-sim)"

var data_dir := ""
var root_dir := ""
var plugins_dir := ""
var cache_dir := ""
var state: Dictionary = {}
var catalog: Array = []             # index entries merged from all index URLs (first id wins)
var local_plugins: Dictionary = {}  # id -> validated plugin dict (folders and loose zips)
var local_errors: Array = []        # {source, errors}
var index_notes: Array = []         # plain messages about the last index refresh
var status_message := ""
var refreshing := false
var installing: Dictionary = {}     # id -> "Downloading..." / "Installing..."
var notes: Array = []               # recent messages shown on the Stations tab

var _catalog_by_id: Dictionary = {}
var _index_entries: Dictionary = {}  # url -> Array of accepted entries
var _index_pending := 0
var _preview_queued: Dictionary = {}
var _preview_textures: Dictionary = {}
var _auto_fetched: Dictionary = {}
var _jobs: Array = []
var _results: Array = []
var _mutex := Mutex.new()
var _worker: Thread = null
var _stop := false


func setup(app_store) -> void:
	data_dir = str(app_store.data_dir()) if app_store != null else OS.get_user_data_dir()
	root_dir = data_dir.path_join("stations")
	plugins_dir = root_dir.path_join("plugins")
	cache_dir = root_dir.path_join("cache")
	for d in [root_dir, plugins_dir, cache_dir, cache_dir.path_join("downloads"), cache_dir.path_join("indexes"), cache_dir.path_join("previews"), cache_dir.path_join("extracted")]:
		DirAccess.make_dir_recursive_absolute(d)
	state = _load_state()
	scan_local()
	_load_cached_indexes()
	_rebuild_catalog()
	prune_cache()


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


func index_urls() -> Array:
	var out: Array = [default_index_url()]
	var extra: Array = state.get("extra_index_urls", [])
	for u in extra:
		var s := str(u).strip_edges()
		if s != "" and not out.has(s):
			out.append(s)
	return out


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
		var bp := b.substr(7).uri_decode()
		return "file://" + bp.get_base_dir().path_join(r)
	if b.begins_with("http://") or b.begins_with("https://"):
		return b.get_base_dir().path_join(r)
	return b.get_base_dir().path_join(r)


func add_index_url(url: String) -> String:
	var u := url.strip_edges()
	if not is_valid_index_url(u):
		return "Use an http://, https:// or file:// URL, or a full folder path."
	if u == default_index_url():
		return ""
	var extra: Array = state.get("extra_index_urls", [])
	if extra.has(u):
		return ""
	extra.append(u)
	state["extra_index_urls"] = extra
	_save_state()
	status_message = "Added index URL. Press Refresh to load it."
	refresh_all()
	return ""


func clear_extra_index_urls() -> void:
	var extra: Array = state.get("extra_index_urls", [])
	for u in extra:
		_index_entries.erase(str(u))
	state["extra_index_urls"] = []
	_save_state()
	_rebuild_catalog()
	status_message = "Removed all extra index URLs."


func remove_index_url(url: String) -> void:
	var extra: Array = state.get("extra_index_urls", [])
	var kept: Array = []
	for u in extra:
		if str(u) != url:
			kept.append(u)
	state["extra_index_urls"] = kept
	_index_entries.erase(url)
	_save_state()
	_rebuild_catalog()
	status_message = "Removed index URL."


# ---------------------------------------------------------------- state file

func _default_state() -> Dictionary:
	return {
		"version": STATE_VERSION, "enabled": [], "extra_index_urls": [],
		"installed": {}, "last_used": {},
	}


func _load_state() -> Dictionary:
	var d := _default_state()
	var path := root_dir.path_join("state.json")
	if FileAccess.file_exists(path):
		var txt := FileAccess.get_file_as_string(path)
		var p: Variant = JSON.parse_string(txt)
		if p is Dictionary:
			var pd: Dictionary = p
			if int(pd.get("version", 0)) == STATE_VERSION:
				d = pd
		if not (d.get("enabled", null) is Array):
			d["enabled"] = []
		if not (d.get("extra_index_urls", null) is Array):
			d["extra_index_urls"] = []
		if not (d.get("installed", null) is Dictionary):
			d["installed"] = {}
		if not (d.get("last_used", null) is Dictionary):
			d["last_used"] = {}
	return d


func _save_state() -> void:
	var path := root_dir.path_join("state.json")
	var tmp := path + ".part"
	var f := FileAccess.open(tmp, FileAccess.WRITE)
	if f == null:
		return
	f.store_string(JSON.stringify(state, "  "))
	f.close()
	DirAccess.rename_absolute(tmp, path)


# ---------------------------------------------------------------- local scan

static func _dir_size(path: String) -> int:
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


static func _remove_dir(path: String) -> void:
	StationPlugin._remove_dir_recursive(path)


func scan_local() -> void:
	local_plugins.clear()
	local_errors.clear()
	# 1. Installed and hand-copied folders: <root>/plugins/<dir> and <root>/<dir>.
	var dirs: Array = []
	var pd := DirAccess.open(plugins_dir)
	if pd != null:
		for sub in pd.get_directories():
			if not str(sub).begins_with("."):
				dirs.append(plugins_dir.path_join(str(sub)))
	var rd := DirAccess.open(root_dir)
	if rd != null:
		for sub in rd.get_directories():
			var s := str(sub)
			if s != "cache" and s != "plugins" and not s.begins_with("."):
				var p := root_dir.path_join(s)
				if FileAccess.file_exists(p.path_join("station.json")):
					dirs.append(p)
	# 2. Loose plugin zips in the user folder: <root>/*.zip.
	if rd != null:
		var zips: Array = []
		for f in rd.get_files():
			if str(f).to_lower().ends_with(".zip"):
				zips.append(str(f))
		zips.sort()
		for zf in zips:
			var zp := root_dir.path_join(str(zf))
			var key := ("%s|%d" % [zp, int(FileAccess.get_modified_time(zp))]).sha1_text().substr(0, 16)
			var dest := cache_dir.path_join("extracted").path_join(key)
			if not FileAccess.file_exists(dest.path_join("station.json")):
				var res: Dictionary = StationPlugin.load_zip(zp, dest)
				if not bool(res.get("ok", false)):
					local_errors.append({"source": str(zf), "errors": res.get("errors", [])})
					continue
			dirs.append(dest)
	var seen := {}
	for dir in dirs:
		var res2: Dictionary = StationPlugin.validate_folder(str(dir))
		if not bool(res2.get("ok", false)):
			local_errors.append({"source": str(dir), "errors": res2.get("errors", [])})
			continue
		var plugin: Dictionary = res2["plugin"]
		var id := str(plugin["id"])
		if seen.has(id):
			continue
		seen[id] = true
		local_plugins[id] = plugin
		var inst: Dictionary = state.get("installed", {})
		var prev: Dictionary = inst.get(id, {}) if inst.get(id, null) is Dictionary else {}
		inst[id] = {"version": str(plugin["version"]), "last_used": float(prev.get("last_used", Time.get_unix_time_from_system()))}
		state["installed"] = inst
	# Drop install records for files that are gone.
	var inst2: Dictionary = state.get("installed", {})
	for id in inst2.keys():
		if not local_plugins.has(str(id)):
			inst2.erase(id)
	_save_state()


# ---------------------------------------------------------------- indexes

func _index_cache_path(url: String) -> String:
	return cache_dir.path_join("indexes").path_join(str(url).sha1_text() + ".json")


func _load_cached_indexes() -> void:
	_index_entries.clear()
	for url in index_urls():
		var cp := _index_cache_path(str(url))
		if FileAccess.file_exists(cp):
			var txt := FileAccess.get_file_as_string(cp)
			var res := _parse_index_text(str(url), txt)
			if bool(res["ok"]):
				_index_entries[str(url)] = res["plugins"]


func _save_cached_index(url: String, text: String) -> void:
	var cp := _index_cache_path(url)
	var tmp := cp + ".part"
	var f := FileAccess.open(tmp, FileAccess.WRITE)
	if f == null:
		return
	f.store_string(text)
	f.close()
	DirAccess.rename_absolute(tmp, cp)


# Validate index.json text. Returns {"ok", "errors", "plugins"}; each accepted
# entry is normalised with resolved URLs and the game version check.
func _parse_index_text(url: String, text: String) -> Dictionary:
	var errors: Array = []
	var out: Array = []
	var parser := JSON.new()
	if parser.parse(text) != OK:
		return {"ok": false, "errors": ["not valid JSON at line %d: %s" % [parser.get_error_line(), parser.get_error_message()]], "plugins": []}
	if not (parser.data is Dictionary):
		return {"ok": false, "errors": ["the top level must be a JSON object"], "plugins": []}
	var d: Dictionary = parser.data
	if not (d.get("schema", null) is int or d.get("schema", null) is float) or int(d.get("schema", 0)) != 1:
		errors.append("schema: must be 1")
	if not (d.get("plugins", null) is Array):
		errors.append("plugins: must be a list")
	if not errors.is_empty():
		return {"ok": false, "errors": errors, "plugins": []}
	var arr: Array = d["plugins"]
	var seen := {}
	for i in range(arr.size()):
		var raw: Variant = arr[i]
		if not (raw is Dictionary):
			errors.append("plugins[%d]: must be an object" % i)
			continue
		var e: Dictionary = raw
		var ee: Array = []
		var id := _req_str(e, "id", ee, "plugins[%d].id" % i)
		if id != "" and not StationPlugin._matches(id, StationPlugin.ID_PATTERN):
			ee.append("plugins[%d].id: '%s' is not a lower-case id" % [i, id])
		var name := _req_str(e, "name", ee, "plugins[%d].name" % i)
		var author := _req_str(e, "author", ee, "plugins[%d].author" % i)
		var version := _req_str(e, "version", ee, "plugins[%d].version" % i)
		if version != "" and StationPlugin.parse_semver(version).is_empty():
			ee.append("plugins[%d].version: '%s' must be X.Y.Z" % [i, version])
		var licence := _req_str(e, "licence", ee, "plugins[%d].licence" % i)
		var gv := _req_str(e, "game_version", ee, "plugins[%d].game_version" % i)
		if gv != "" and str(StationPlugin.check_version_requirement(gv, "1.0.0").get("error", "")).find("has a bad version") >= 0:
			ee.append("plugins[%d].game_version: bad requirement '%s'" % [i, gv])
		var zip := _req_str(e, "zip", ee, "plugins[%d].zip" % i)
		var sha := _req_str(e, "sha256", ee, "plugins[%d].sha256" % i).to_lower()
		if sha != "" and (sha.length() != 64 or not sha.is_valid_hex_number()):
			ee.append("plugins[%d].sha256: must be 64 hex characters" % i)
		var stations: Array = []
		if not (e.get("stations", null) is Array):
			ee.append("plugins[%d].stations: must be a list of station names" % i)
		else:
			var sa: Array = e["stations"]
			if sa.is_empty():
				ee.append("plugins[%d].stations: must list at least one station" % i)
			for j in range(sa.size()):
				if not (sa[j] is String) or str(sa[j]).strip_edges() == "":
					ee.append("plugins[%d].stations[%d]: must be a non-empty station name" % [i, j])
				else:
					stations.append(str(sa[j]).strip_edges())
		var size := 0
		if e.has("size"):
			if not StationPlugin._is_intlike(e["size"]) or float(e["size"]) < 0.0:
				ee.append("plugins[%d].size: must be a byte count (0 or more)" % i)
			else:
				size = int(e["size"])
		var preview := ""
		if e.has("preview"):
			if not (e["preview"] is String):
				ee.append("plugins[%d].preview: must be a URL or path string" % i)
			else:
				preview = str(e["preview"]).strip_edges()
		var desc := ""
		if e.has("description"):
			if not (e["description"] is String):
				ee.append("plugins[%d].description: must be a string" % i)
			else:
				desc = str(e["description"])
		if not ee.is_empty():
			for msg in ee:
				errors.append(str(msg))
			continue
		if seen.has(id):
			errors.append("plugins[%d]: duplicate id '%s' in this index" % [i, id])
			continue
		seen[id] = true
		var vchk := StationPlugin.check_version_requirement(gv, StationPlugin.game_version())
		out.append({
			"id": id, "name": name, "author": author, "version": version, "licence": licence,
			"game_version": gv, "stations": stations, "description": desc,
			"zip": zip, "zip_url": resolve_url(url, zip), "sha256": sha, "size": size,
			"preview": preview, "preview_url": resolve_url(url, preview),
			"source_url": url, "compatible": bool(vchk.get("ok", false)),
			"compatible_note": str(vchk.get("error", "")),
		})
	return {"ok": true, "errors": errors, "plugins": out}


static func _req_str(d: Dictionary, key: String, errors: Array, path: String) -> String:
	if not d.has(key):
		errors.append("%s: missing" % path)
		return ""
	if not (d[key] is String):
		errors.append("%s: must be a string" % path)
		return ""
	var s := str(d[key]).strip_edges()
	if s == "":
		errors.append("%s: must not be empty" % path)
	return s


func _apply_index_text(url: String, text: String, from_cache: bool) -> void:
	var res := _parse_index_text(url, text)
	var errs: Array = res["errors"]
	if not bool(res["ok"]):
		index_notes.append("%s: %s" % [url, "; ".join(errs)])
		return
	for msg in errs:
		index_notes.append("%s: %s" % [url, str(msg)])
	_index_entries[url] = res["plugins"]
	if not from_cache:
		_save_cached_index(url, text)
	elif errs.is_empty():
		index_notes.append("%s: offline, using the cached index" % url)


func _rebuild_catalog() -> void:
	catalog.clear()
	_catalog_by_id.clear()
	for url in index_urls():
		var arr: Array = _index_entries.get(str(url), [])
		for e in arr:
			var id := str(e["id"])
			if _catalog_by_id.has(id):
				continue
			_catalog_by_id[id] = e
			catalog.append(e)


func refresh_all() -> void:
	if refreshing:
		return
	refreshing = true
	index_notes.clear()
	status_message = "Reading the station index..."
	_index_pending = 0
	for u in index_urls():
		var url := str(u)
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
		else:
			_index_pending += 1
			_enqueue({"kind": "index", "url": url})
			_ensure_worker()
	if _index_pending == 0:
		_finish_refresh()


func _finish_refresh() -> void:
	refreshing = false
	_rebuild_catalog()
	var ok_sources := 0
	for u in index_urls():
		if _index_entries.has(str(u)):
			ok_sources += 1
	status_message = "Index: %d plugin(s) from %d of %d source(s)." % [catalog.size(), ok_sources, index_urls().size()]
	prune_cache()
	print("[stations] refresh: %s" % status_message)
	for n in index_notes:
		print("[stations] index: %s" % str(n))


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
		var r2 := _http_get(str(job["url"]), ZIP_MAX_BYTES, 60.0)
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
	if kind == "preview":
		var r3 := _http_get(str(job["url"]), PREVIEW_MAX_BYTES, 20.0)
		if not bool(r3["ok"]):
			return {"kind": "preview", "url": str(job["url"]), "ok": false, "error": str(r3["error"])}
		var p := str(job["dest"])
		DirAccess.make_dir_recursive_absolute(p.get_base_dir())
		var part2 := p + ".part"
		var f2 := FileAccess.open(part2, FileAccess.WRITE)
		if f2 == null:
			return {"kind": "preview", "url": str(job["url"]), "ok": false, "error": "cannot write preview"}
		f2.store_buffer(r3["bytes"])
		f2.close()
		DirAccess.rename_absolute(part2, p)
		return {"kind": "preview", "url": str(job["url"]), "ok": true, "error": ""}
	return {"kind": kind, "ok": false, "error": "unknown job"}


func poll() -> void:
	if _worker == null and _results.is_empty():
		return
	var res: Array = []
	_mutex.lock()
	if not _results.is_empty():
		res = _results.duplicate()
		_results.clear()
	_mutex.unlock()
	for r in res:
		_apply_result(r)


func _apply_result(r: Dictionary) -> void:
	var kind := str(r.get("kind", ""))
	if kind == "index":
		var url := str(r["url"])
		_index_pending = maxi(0, _index_pending - 1)
		if bool(r["ok"]):
			_apply_index_text(url, str(r["text"]), false)
		else:
			var cp := _index_cache_path(url)
			if FileAccess.file_exists(cp):
				_apply_index_text(url, FileAccess.get_file_as_string(cp), true)
				index_notes.append("%s: %s (offline, using the cached index)" % [url, str(r["error"])])
			else:
				index_notes.append("%s: %s" % [url, str(r["error"])])
		if _index_pending <= 0:
			_finish_refresh()
		return
	if kind == "zip":
		var id := str(r["id"])
		if not bool(r["ok"]):
			installing.erase(id)
			status_message = "Download of '%s' failed: %s" % [id, str(r["error"])]
			notes.append(status_message)
			print("[stations] install failed: %s" % status_message)
			return
		var got := str(r.get("sha256", "")).to_lower()
		var want := str(r.get("expected", "")).to_lower()
		var part := str(r.get("part", ""))
		if want != "" and got != want:
			if FileAccess.file_exists(part):
				DirAccess.remove_absolute(part)
			installing.erase(id)
			status_message = "Checksum mismatch for '%s': the index says %s, the downloaded file has %s." % [id, want, got]
			notes.append(status_message)
			print("[stations] install failed: %s" % status_message)
			return
		var dest := str(r["dest"])
		if FileAccess.file_exists(dest):
			DirAccess.remove_absolute(dest)
		if DirAccess.rename_absolute(part, dest) != OK:
			installing.erase(id)
			status_message = "Could not save the downloaded zip for '%s'." % id
			notes.append(status_message)
			return
		_finish_install(id, str(r.get("version", "")), dest)
		return
	if kind == "preview":
		if not bool(r["ok"]):
			print("[stations] preview failed for %s: %s" % [str(r.get("url", "")), str(r.get("error", ""))])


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
		tls = null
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


# ---------------------------------------------------------------- install / remove

func catalog_entry(id: String) -> Dictionary:
	return _catalog_by_id.get(id, {})


func installed_plugin(id: String) -> Dictionary:
	return local_plugins.get(id, {})


func is_enabled(id: String) -> bool:
	var en: Array = state.get("enabled", [])
	return en.has(id)


func enabled_plugins() -> Array:
	var out: Array = []
	var en: Array = state.get("enabled", [])
	for id in en:
		var p: Dictionary = local_plugins.get(str(id), {})
		if p.is_empty():
			continue
		if not bool(p.get("game_compatible", false)):
			continue
		out.append(p)
	return out


# Station names whose normal station building an enabled, installed and
# compatible plugin replaces. Passed to the world core as opts.station_replace.
func replace_station_names() -> Array:
	var out: Array = []
	for p in enabled_plugins():
		for s in p.get("stations", []):
			var name := str(s)
			if not out.has(name):
				out.append(name)
	return out


func set_enabled(id: String, on: bool) -> Dictionary:
	var plugin: Dictionary = local_plugins.get(id, {})
	var cat := catalog_entry(id)
	var req := ""
	var label := id
	if not plugin.is_empty():
		req = str(plugin.get("game_version", ""))
		label = str(plugin.get("name", id))
	elif not cat.is_empty():
		req = str(cat.get("game_version", ""))
		label = str(cat.get("name", id))
	else:
		return {"ok": false, "error": "Unknown station plugin '%s'." % id}
	var en: Array = state.get("enabled", [])
	if on:
		var chk := StationPlugin.check_version_requirement(req, StationPlugin.game_version())
		if not bool(chk.get("ok", false)):
			var msg := "Not compatible: %s." % str(chk.get("error", ""))
			status_message = msg
			notes.append(msg)
			return {"ok": false, "error": msg}
		if not en.has(id):
			en.append(id)
		var lu: Dictionary = state.get("last_used", {})
		lu[id] = Time.get_unix_time_from_system()
		state["last_used"] = lu
		status_message = "Switched on %s. It is used the next time a route loads." % label
		print("[stations] enabled plugin '%s' (%s)" % [id, label])
	else:
		en.erase(id)
		status_message = "Switched off %s. Normal station buildings return on the next route load." % label
		print("[stations] disabled plugin '%s' (%s)" % [id, label])
	state["enabled"] = en
	_save_state()
	return {"ok": true, "error": ""}


func install(id: String) -> Dictionary:
	var e := catalog_entry(id)
	if e.is_empty():
		return {"ok": false, "error": "No station plugin '%s' in the index." % id}
	if installing.has(id):
		return {"ok": false, "error": "Already installing '%s'." % id}
	if not bool(e.get("compatible", false)):
		var msg := "Not compatible: %s." % str(e.get("compatible_note", ""))
		status_message = msg
		notes.append(msg)
		return {"ok": false, "error": msg}
	var dest := cache_dir.path_join("downloads").path_join("%s-%s.zip" % [id, str(e["version"])])
	var lp := local_path_of(str(e["zip_url"]))
	installing[id] = "Installing..."
	if lp != "":
		var chk := _local_zip_to_cache(lp, dest, str(e["sha256"]))
		if not bool(chk["ok"]):
			installing.erase(id)
			status_message = str(chk["error"])
			notes.append(status_message)
			print("[stations] install failed: %s" % status_message)
			return {"ok": false, "error": status_message}
		return _finish_install(id, str(e["version"]), dest)
	installing[id] = "Downloading..."
	_enqueue({"kind": "zip", "id": id, "url": str(e["zip_url"]), "dest": dest, "sha256": str(e["sha256"]), "version": str(e["version"])})
	_ensure_worker()
	return {"ok": true, "error": "", "pending": true}


func _local_zip_to_cache(src: String, dest: String, expected_sha: String) -> Dictionary:
	if not FileAccess.file_exists(src):
		return {"ok": false, "error": "the plugin zip is missing: %s" % src}
	var f := FileAccess.open(src, FileAccess.READ)
	if f == null:
		return {"ok": false, "error": "cannot read the plugin zip: %s" % src}
	var sz := f.get_length()
	f.close()
	if sz > ZIP_MAX_BYTES:
		return {"ok": false, "error": "the plugin zip is too large (%d bytes)" % sz}
	var got := FileAccess.get_sha256(src).to_lower()
	var want := expected_sha.to_lower()
	if want != "" and got != want:
		return {"ok": false, "error": "Checksum mismatch for %s: the index says %s, the file has %s." % [src.get_file(), want, got]}
	DirAccess.make_dir_recursive_absolute(dest.get_base_dir())
	var bytes := FileAccess.get_file_as_bytes(src)
	var tmp := dest + ".part"
	var out := FileAccess.open(tmp, FileAccess.WRITE)
	if out == null:
		return {"ok": false, "error": "cannot write the plugin cache file %s" % dest}
	out.store_buffer(bytes)
	out.close()
	if FileAccess.file_exists(dest):
		DirAccess.remove_absolute(dest)
	if DirAccess.rename_absolute(tmp, dest) != OK:
		return {"ok": false, "error": "cannot save the plugin cache file %s" % dest}
	return {"ok": true, "error": ""}


func _finish_install(id: String, version: String, zip_path: String) -> Dictionary:
	installing[id] = "Installing..."
	var dest_dir := plugins_dir.path_join(id)
	var res: Dictionary = StationPlugin.load_zip(zip_path, dest_dir)
	if not bool(res.get("ok", false)):
		installing.erase(id)
		var errs: Array = res.get("errors", [])
		status_message = "Plugin '%s' failed validation: %s" % [id, "; ".join(errs)]
		notes.append(status_message)
		print("[stations] install failed: %s" % status_message)
		return {"ok": false, "error": status_message}
	var plugin: Dictionary = res["plugin"]
	var pid := str(plugin["id"])
	var pver := str(plugin["version"])
	if pid != id or (version != "" and pver != version):
		installing.erase(id)
		_remove_dir(dest_dir)
		status_message = "The zip for '%s' holds '%s' %s, but the index says '%s' %s." % [id, pid, pver, id, version]
		notes.append(status_message)
		print("[stations] install failed: %s" % status_message)
		return {"ok": false, "error": status_message}
	local_plugins[pid] = plugin
	var inst: Dictionary = state.get("installed", {})
	var now := Time.get_unix_time_from_system()
	inst[pid] = {"version": pver, "last_used": now}
	state["installed"] = inst
	var lu: Dictionary = state.get("last_used", {})
	lu[pid] = now
	state["last_used"] = lu
	_save_state()
	installing.erase(pid)
	prune_cache()
	status_message = "Installed %s %s." % [str(plugin["name"]), pver]
	print("[stations] installed plugin '%s' %s to %s" % [pid, pver, dest_dir])
	return {"ok": true, "error": "", "plugin": plugin}


func remove(id: String) -> Dictionary:
	var label := id
	var plugin: Dictionary = local_plugins.get(id, {})
	if not plugin.is_empty():
		label = str(plugin["name"])
	var dir := plugins_dir.path_join(id)
	if DirAccess.dir_exists_absolute(dir):
		_remove_dir(dir)
	var dl_dir := cache_dir.path_join("downloads")
	var dd := DirAccess.open(dl_dir)
	if dd != null:
		for f in dd.get_files():
			if str(f).begins_with(id + "-") and (str(f).ends_with(".zip") or str(f).ends_with(".part")):
				DirAccess.remove_absolute(dl_dir.path_join(str(f)))
	local_plugins.erase(id)
	var inst: Dictionary = state.get("installed", {})
	inst.erase(id)
	state["installed"] = inst
	var en: Array = state.get("enabled", [])
	en.erase(id)
	state["enabled"] = en
	_save_state()
	status_message = "Removed %s." % label
	print("[stations] removed plugin '%s' (%s)" % [id, label])
	return {"ok": true, "error": ""}


# When a route loads and an enabled plugin is not installed yet (its files are
# gone, or it was switched on from the index), fetch it in the background. Never
# blocks the route load. Returns the ids started.
func fetch_for_stations(station_names: Array) -> Array:
	var wanted: Dictionary = {}
	for n in station_names:
		wanted[StationPlugin.normalize_station_name(str(n))] = true
	var started: Array = []
	var en: Array = state.get("enabled", [])
	for idv in en:
		var id := str(idv)
		if local_plugins.has(id) or installing.has(id) or _auto_fetched.has(id):
			continue
		var e := catalog_entry(id)
		if e.is_empty() or not bool(e.get("compatible", false)):
			continue
		var covers := false
		for sn in e.get("stations", []):
			if wanted.has(StationPlugin.normalize_station_name(str(sn))):
				covers = true
				break
		if not covers:
			continue
		_auto_fetched[id] = true
		print("[stations] route needs a station covered by the enabled plugin '%s': downloading it in the background (the route is not blocked)" % id)
		notes.append("Downloading %s in the background for this route. It is used on the next route load." % str(e.get("name", id)))
		install(id)
		started.append(id)
	return started


# ---------------------------------------------------------------- previews

func preview_cache_path(url: String) -> String:
	return cache_dir.path_join("previews").path_join(str(url).sha1_text() + ".img")


func preview_texture(item: Dictionary) -> Texture2D:
	var key := str(item.get("preview_key", ""))
	var url := str(item.get("preview_url", ""))
	if key == "":
		key = url if url != "" else str(item.get("preview_path", ""))
	if key == "":
		return null
	if _preview_textures.has(key):
		return _preview_textures[key] as Texture2D
	var lp := str(item.get("preview_path", ""))
	if lp == "" and url != "":
		lp = local_path_of(url)
	if lp == "" and url != "":
		var dest := preview_cache_path(url)
		if FileAccess.file_exists(dest):
			lp = dest
		elif not _preview_queued.has(url):
			_preview_queued[url] = true
			_enqueue({"kind": "preview", "url": url, "dest": dest})
			_ensure_worker()
	if lp == "" or not FileAccess.file_exists(lp):
		return null
	var bytes := FileAccess.get_file_as_bytes(lp)
	if bytes.is_empty():
		return null
	# Preview pictures are PNG; the cache file has a neutral .img suffix, so
	# decode by signature instead of file extension.
	var img := Image.new()
	if img.load_png_from_buffer(bytes) != OK:
		if img.load(lp) != OK:
			return null
	if img.is_empty():
		return null
	var tex := ImageTexture.create_from_image(img)
	_preview_textures[key] = tex
	return tex


# ---------------------------------------------------------------- cards and cache

func entries() -> Array:
	var out: Array = []
	var seen := {}
	for e in catalog:
		var id := str(e["id"])
		seen[id] = true
		var inst: Dictionary = local_plugins.get(id, {})
		var installed := not inst.is_empty()
		var pv_url := str(e.get("preview_url", ""))
		var pv_path := str(inst.get("preview_path", "")) if installed else ""
		out.append({
			"id": id, "name": str(e["name"]), "author": str(e["author"]),
			"version": str(e["version"]), "licence": str(e["licence"]),
			"stations": e.get("stations", []), "description": str(e.get("description", "")),
			"game_version": str(e["game_version"]),
			"compatible": bool(e.get("compatible", false)),
			"compatible_note": str(e.get("compatible_note", "")),
			"installed": installed, "installed_version": str(inst.get("version", "")),
			"enabled": is_enabled(id), "from_index": true,
			"update_available": installed and str(inst.get("version", "")) != str(e["version"]),
			"preview_path": pv_path, "preview_url": pv_url,
			"preview_key": pv_url if pv_url != "" else pv_path,
			"busy": str(installing.get(id, "")),
			"local_only": false, "engine": str(e.get("source_url", "")),
		})
	for idv in local_plugins.keys():
		var id := str(idv)
		if seen.has(id):
			continue
		var p: Dictionary = local_plugins[id]
		out.append({
			"id": id, "name": str(p["name"]), "author": str(p["author"]),
			"version": str(p["version"]), "licence": str(p["licence"]),
			"stations": p.get("stations", []), "description": str(p.get("description", "")),
			"game_version": str(p["game_version"]),
			"compatible": bool(p.get("game_compatible", false)),
			"compatible_note": str(p.get("compatible_note", "")),
			"installed": true, "installed_version": str(p["version"]),
			"enabled": is_enabled(id), "from_index": false,
			"update_available": false,
			"preview_path": str(p.get("preview_path", "")), "preview_url": "",
			"preview_key": str(p.get("preview_path", "")),
			"busy": str(installing.get(id, "")),
			"local_only": true, "engine": "local folder or zip",
		})
	return out


func cache_limit_bytes() -> int:
	var mb := CACHE_LIMIT_MB_DEFAULT
	var env := OS.get_environment(CACHE_LIMIT_ENV).strip_edges()
	if env != "":
		var v := float(env)
		if is_finite(v) and v > 0.0:
			mb = v
	return int(mb * 1024.0 * 1024.0)


func cache_stats() -> Dictionary:
	var cache_bytes := _dir_size(cache_dir)
	var plugins_bytes := _dir_size(plugins_dir)
	return {
		"bytes": _dir_size(root_dir), "cache_bytes": cache_bytes, "plugins_bytes": plugins_bytes,
		"limit_bytes": cache_limit_bytes(), "installed": local_plugins.size(),
	}


# Keep the stations folder within the cache limit. Order: old downloads that are
# not the zip of an installed plugin, then cached previews, then installed
# plugins that are switched off (least recently used first). Switched-on plugins
# and the user's loose folders/zips are never removed.
func prune_cache() -> int:
	var limit := cache_limit_bytes()
	var total := _dir_size(root_dir)
	if total <= limit:
		return 0
	var dropped := 0
	var keep_downloads := {}
	for idv in local_plugins.keys():
		var p: Dictionary = local_plugins[idv]
		keep_downloads["%s-%s.zip" % [str(idv), str(p["version"])]] = true
	var dl_dir := cache_dir.path_join("downloads")
	var dd := DirAccess.open(dl_dir)
	if dd != null:
		var names: Array = []
		for f in dd.get_files():
			names.append(str(f))
		names.sort()
		for f in names:
			if total <= limit:
				break
			if keep_downloads.has(f):
				continue
			var pth := dl_dir.path_join(f)
			var fh := FileAccess.open(pth, FileAccess.READ)
			var sz := fh.get_length() if fh != null else 0
			if fh != null:
				fh.close()
			if DirAccess.remove_absolute(pth) == OK:
				total -= sz
				dropped += 1
	var pv_dir := cache_dir.path_join("previews")
	var pvd := DirAccess.open(pv_dir)
	if pvd != null and total > limit:
		for f in pvd.get_files():
			if total <= limit:
				break
			var pth2 := pv_dir.path_join(str(f))
			var fh2 := FileAccess.open(pth2, FileAccess.READ)
			var sz2 := fh2.get_length() if fh2 != null else 0
			if fh2 != null:
				fh2.close()
			if DirAccess.remove_absolute(pth2) == OK:
				total -= sz2
				dropped += 1
			_preview_textures.clear()
			_preview_queued.clear()
	if total > limit:
		var en: Array = state.get("enabled", [])
		var lu: Dictionary = state.get("last_used", {})
		var cands: Array = []
		for idv in local_plugins.keys():
			var id := str(idv)
			if en.has(id):
				continue
			var dir := str(local_plugins[idv].get("dir", ""))
			if dir.get_base_dir() != plugins_dir:
				continue  # loose folder or zip: user data, leave it
			cands.append({"id": id, "last_used": float(lu.get(id, 0.0))})
		cands.sort_custom(func(a, b): return float(a["last_used"]) < float(b["last_used"]))
		for c in cands:
			if total <= limit:
				break
			var cid := str(c["id"])
			var cdir := plugins_dir.path_join(cid)
			var sz3 := _dir_size(cdir)
			_remove_dir(cdir)
			local_plugins.erase(cid)
			var inst: Dictionary = state.get("installed", {})
			inst.erase(cid)
			state["installed"] = inst
			total -= sz3
			dropped += 1
			print("[stations] cache over %.1f MB: removed switched-off plugin '%s' (%.1f KB)" % [float(limit) / 1048576.0, cid, float(sz3) / 1024.0])
		_save_state()
	if dropped > 0:
		print("[stations] cache over %.1f MB: dropped %d item(s), now %.1f MB" % [float(limit) / 1048576.0, dropped, float(_dir_size(root_dir)) / 1048576.0])
	return dropped
