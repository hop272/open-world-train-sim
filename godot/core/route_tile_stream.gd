extends RefCounted
## Route data tiles: fetch OSM map data in 2.5 km route tiles while driving.
##
## START DRIVING downloads only the start tile(s) (the start station and its
## immediate area) plus the DEM tiles for the route profile. The other route
## tiles are fetched outward from the train on worker threads with a look-ahead
## scaled by speed, saved to the versioned on-disk tile cache and handed to the
## world core, which applies them to the terrain, lineside and scenery as the
## train approaches. A later run finds every tile in the cache and makes no
## network request.

const VERSION := 3
const SPACING_M := 2500.0
const MARGIN_DEG := 0.008
const START_REACH_M := 1500.0
const JIT_AHEAD_M := 700.0
const CACHE_LIMIT_MB_DEFAULT := 128.0
const CACHE_LIMIT_ENV := "OW_TILE_CACHE_MB"
const INDEX_NAME := "tile_cache_index.json"
const TILE_DIR := "tiles"
const TILE_SOURCE := "osm"
const UA := "OpenWorldTrainSim/0.2.0 (Open World Mode; https://github.com/hop272/open-world-train-sim)"
# Same live Overpass mirrors as open_world_map.gd.
const MIRRORS := [
	"https://z.overpass-api.de/api/interpreter",
	"https://overpass-api.de/api/interpreter",
	"https://overpass.openstreetmap.fr/api/interpreter",
	"https://overpass.atownsend.org.uk/api/interpreter",
]


static func _approx_m(la0: float, lo0: float, la1: float, lo1: float) -> float:
	var dy := (la1 - la0) * 111320.0
	var dx := (lo1 - lo0) * 111320.0 * cos(deg_to_rad(0.5 * (la0 + la1)))
	return sqrt(dx * dx + dy * dy)


# Route tiles (same chunking as the old corridor download, with the route
# stretch each tile owns and its cache key).
static func route_chunks(pts: PackedFloat64Array) -> Array:
	var n := int(pts.size() / 2)
	var chunks: Array = []
	if n <= 0:
		return chunks
	var i := 0
	var cum := 0.0
	while i < n:
		var j := i
		var dist := 0.0
		var minlat := pts[i * 2]
		var maxlat := minlat
		var minlon := pts[i * 2 + 1]
		var maxlon := minlon
		while j < n - 1 and (j == i or dist < SPACING_M):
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
		var mlat := MARGIN_DEG
		var mlon := MARGIN_DEG / maxf(0.25, cos(deg_to_rad(0.5 * (minlat + maxlat))))
		chunks.append({
			"index": chunks.size(),
			"south": minlat - mlat, "west": minlon - mlon,
			"north": maxlat + mlat, "east": maxlon + mlon,
			"lat0": float(pts[i * 2]), "lon0": float(pts[i * 2 + 1]),
			"lat1": float(pts[j * 2]), "lon1": float(pts[j * 2 + 1]),
			"s0": cum, "s1": cum + dist,
		})
		cum += dist
		if j >= n - 1:
			break
		i = j
	return chunks


# Cache file name from the data source and the four tile coordinates, so a
# tile file can be found and judged by its name alone.
static func chunk_file(cache_dir: String, ch: Dictionary) -> String:
	var name := "%s_route_%.5f_%.5f_%.5f_%.5f.json" % [
		TILE_SOURCE, float(ch["south"]), float(ch["west"]), float(ch["north"]), float(ch["east"])]
	return cache_dir.path_join(TILE_DIR).path_join(name)


# Plain reason why an Overpass map reply text is not usable, or "" when it
# is. A reply is good only when it parses as JSON with an "elements" array
# and the map service did not report an error (Overpass sends HTTP 200 with a
# "remark" and no or cut-short data when a query fails or times out).
static func text_problem(txt: String) -> String:
	var st := txt.strip_edges()
	if st == "":
		return "is empty"
	var data = JSON.parse_string(st)
	if not (data is Dictionary):
		return "is cut short or not valid JSON"
	var d: Dictionary = data
	var els = d.get("elements", null)
	if not (els is Array):
		return "has no map elements"
	var remark := str(d.get("remark", "")).strip_edges()
	if remark != "":
		var low := remark.to_lower()
		if (els as Array).is_empty() or low.find("error") >= 0 or low.find("timed out") >= 0 or low.find("timeout") >= 0:
			return "was refused by the map service: %s" % remark.substr(0, 100)
	return ""


# Plain reason why a cached tile file is not usable, or "" when it is. A
# partial, zero-byte, cut-short or non-JSON file is bad.
static func file_problem(path: String) -> String:
	if not FileAccess.file_exists(path):
		return "is missing"
	var f := FileAccess.open(path, FileAccess.READ)
	if f == null:
		return "cannot be read"
	var sz := f.get_length()
	f.close()
	if sz <= 0:
		return "is empty (0 bytes)"
	var txt := FileAccess.get_file_as_string(path)
	return text_problem(txt)


static func file_ok(path: String) -> bool:
	return file_problem(path) == ""


# Small cache limit in bytes (OW_TILE_CACHE_MB overrides the default).
static func cache_limit_bytes() -> int:
	var mb := CACHE_LIMIT_MB_DEFAULT
	var env := OS.get_environment(CACHE_LIMIT_ENV).strip_edges()
	if env != "":
		var v := float(env)
		if is_finite(v) and v > 0.0:
			mb = v
	return int(mb * 1024.0 * 1024.0)


static func _index_path(cache_dir: String) -> String:
	return cache_dir.path_join(INDEX_NAME)


static func _index_load(cache_dir: String) -> Dictionary:
	var ipath := _index_path(cache_dir)
	var d := {}
	if FileAccess.file_exists(ipath):
		var txt := FileAccess.get_file_as_string(ipath)
		var p = JSON.parse_string(txt)
		if p is Dictionary:
			d = p
		else:
			print("[tiles] cache index %s is empty, cut short or not JSON; rebuilding it" % ipath)
	if int(d.get("version", 0)) != VERSION:
		d = {"version": VERSION, "key": "route-tile-osm-v%d" % VERSION, "entries": {}}
	if not (d.get("entries", null) is Dictionary):
		d["entries"] = {}
	return d


static func _index_save(cache_dir: String, d: Dictionary) -> bool:
	var ipath := _index_path(cache_dir)
	var tmp := ipath + ".part"
	DirAccess.make_dir_recursive_absolute(cache_dir)
	var f := FileAccess.open(tmp, FileAccess.WRITE)
	if f == null:
		print("[tiles] cannot write cache index %s" % ipath)
		return false
	f.store_string(JSON.stringify(d))
	f.close()
	if DirAccess.rename_absolute(tmp, ipath) != OK:
		print("[tiles] cannot save cache index %s" % ipath)
		return false
	return true


# Rebuild index entries from the files in the tile folder (for example after
# an older or missing index) with each file's modified time as its last use.
static func _index_scan(cache_dir: String, d: Dictionary) -> void:
	var tiles_dir := cache_dir.path_join(TILE_DIR)
	var entries: Dictionary = d["entries"]
	for name in entries.keys():
		if not FileAccess.file_exists(tiles_dir.path_join(str(name))):
			entries.erase(name)
	var dir := DirAccess.open(tiles_dir)
	if dir == null:
		return
	for f in dir.get_files():
		if not f.ends_with(".json"):
			continue
		if entries.has(f):
			continue
		var p := tiles_dir.path_join(f)
		var fh := FileAccess.open(p, FileAccess.READ)
		var sz := fh.get_length() if fh != null else 0
		if fh != null:
			fh.close()
		entries[f] = {"bytes": sz, "last_used": float(FileAccess.get_modified_time(p))}


static func cache_touch(cache_dir: String, path: String) -> void:
	if cache_dir == "" or path == "":
		return
	if not FileAccess.file_exists(path):
		return
	var d := _index_load(cache_dir)
	var entries: Dictionary = d["entries"]
	var fh := FileAccess.open(path, FileAccess.READ)
	var sz := fh.get_length() if fh != null else 0
	if fh != null:
		fh.close()
	entries[path.get_file()] = {"bytes": sz, "last_used": Time.get_unix_time_from_system()}
	_index_save(cache_dir, d)


static func cache_stats(cache_dir: String) -> Dictionary:
	var d := _index_load(cache_dir)
	var entries: Dictionary = d["entries"]
	_index_scan(cache_dir, d)
	var total := 0
	for name in entries:
		total += int(entries[name].get("bytes", 0))
	return {"bytes": total, "files": entries.size(), "limit_bytes": cache_limit_bytes()}


# Drop the oldest tiles by last use until the tile cache is within its limit.
# protect is a set of file names that should not be dropped in this pass.
static func prune_cache(cache_dir: String, protect: Dictionary = {}) -> int:
	if cache_dir == "":
		return 0
	var tiles_dir := cache_dir.path_join(TILE_DIR)
	var d := _index_load(cache_dir)
	var entries: Dictionary = d["entries"]
	_index_scan(cache_dir, d)
	var total := 0
	for name in entries:
		total += int(entries[name].get("bytes", 0))
	var limit := cache_limit_bytes()
	var dropped := 0
	if total > limit:
		var names := entries.keys()
		names.sort_custom(func(a, b): return float(entries[a].get("last_used", 0.0)) < float(entries[b].get("last_used", 0.0)))
		for name in names:
			if total <= limit:
				break
			if protect.has(str(name)):
				continue
			var p := tiles_dir.path_join(str(name))
			var sz := int(entries[name].get("bytes", 0))
			if FileAccess.file_exists(p):
				if DirAccess.remove_absolute(p) != OK:
					continue
				dropped += 1
				print("[tiles] cache over %.0f MB: dropped oldest tile %s (%.1f MB)" % [float(limit) / 1048576.0, str(name), float(sz) / 1048576.0])
			total -= sz
			entries.erase(name)
	_index_save(cache_dir, d)
	return dropped


# Versioned tile cache index: an old or missing index clears the old tile
# files so they rebuild cleanly.
static func ensure_cache(cache_dir: String) -> bool:
	if cache_dir == "":
		return false
	var tiles_dir := cache_dir.path_join(TILE_DIR)
	DirAccess.make_dir_recursive_absolute(tiles_dir)
	var ipath := _index_path(cache_dir)
	var ver := 0
	if FileAccess.file_exists(ipath):
		var txt := FileAccess.get_file_as_string(ipath)
		var d = JSON.parse_string(txt)
		if d is Dictionary:
			ver = int(d.get("version", 0))
		else:
			print("[tiles] cache index %s is empty, cut short or not JSON; clearing old tile files" % ipath)
	if ver != VERSION:
		var dir := DirAccess.open(tiles_dir)
		if dir != null:
			for f in dir.get_files():
				if f.ends_with(".json") or f.ends_with(".part"):
					DirAccess.remove_absolute(tiles_dir.path_join(f))
		var f2 := FileAccess.open(ipath, FileAccess.WRITE)
		if f2 != null:
			f2.store_string(JSON.stringify({"version": VERSION, "key": "route-tile-osm-v%d" % VERSION, "entries": {}}))
			f2.close()
		else:
			print("[tiles] cannot write cache index %s" % ipath)
			return false
	else:
		var idx := _index_load(cache_dir)
		_index_scan(cache_dir, idx)
		_index_save(cache_dir, idx)
	prune_cache(cache_dir)
	return true


static func start_indices(chunks: Array) -> Array:
	var out: Array = []
	for ch in chunks:
		if float(ch["s0"]) <= START_REACH_M:
			out.append(int(ch["index"]))
	if out.is_empty() and not chunks.is_empty():
		out.append(0)
	return out


# Cache dir for the map's rail tile files is provided by the map screen.
static func plan_for_points(pts: PackedFloat64Array, cache_dir: String) -> Dictionary:
	var chunks := route_chunks(pts)
	for ch in chunks:
		ch["file"] = chunk_file(cache_dir, ch)
	var s_idx := start_indices(chunks)
	return {"version": VERSION, "chunks": chunks, "start_indices": s_idx}


# Merge the rail-only OSM replies (already cached by the map preview) into one
# JSON file for the world core: tracks and bridges/tunnels of the whole route
# are known at START with no new network request.
static func write_rail_osm(roots: Array, line_tiles: Array, out_path: String) -> String:
	var seen := {}
	var els: Array = []
	for t in line_tiles:
		var key := "%.4f,%.4f,%.4f,%.4f" % [float(t["south"]), float(t["west"]), float(t["north"]), float(t["east"])]
		var txt := ""
		var found := false
		var bad_path := ""
		for root in roots:
			for prefix in ["rail2:", "rail:"]:
				var p: String = str(root).path_join("rail").path_join(prefix + key + ".json")
				if not FileAccess.file_exists(p):
					continue
				var t_txt := FileAccess.get_file_as_string(p)
				if t_txt.strip_edges() == "":
					bad_path = p
					continue
				var t_data = JSON.parse_string(t_txt)
				if not (t_data is Dictionary) or not (t_data.get("elements", null) is Array):
					bad_path = p
					continue
				txt = t_txt
				found = true
				break
			if found:
				break
		if not found:
			if bad_path != "":
				print("[tiles] cached rail tile %s is empty, cut short or not map JSON; skipped" % bad_path)
			continue
		var data = JSON.parse_string(txt)
		if not (data is Dictionary):
			continue
		var arr = data.get("elements", [])
		if not (arr is Array):
			continue
		for e in arr:
			if not (e is Dictionary):
				continue
			var typ := str(e.get("type", ""))
			var eid := int(e.get("id", 0))
			var ek := "%s:%d" % [typ, eid]
			if seen.has(ek):
				continue
			seen[ek] = true
			# Map rail tiles come from "out geom" replies: ways have geometry
			# but no node id list. Give every vertex a stable synthetic id so
			# ways that share a point (also across tiles) join in the track
			# graph.
			if typ == "way" and not e.has("nodes") and e.has("geometry"):
				var geom = e.get("geometry", [])
				if geom is Array and geom.size() >= 2:
					var ids: Array = []
					for g in geom:
						if g is Dictionary:
							var ck := "%.7f,%.7f" % [float(g.get("lat", 0.0)), float(g.get("lon", 0.0))]
							var h := ck.hash()
							if h == 0:
								h = 1
							ids.append(-(absi(h) % 900000000) - 1000000000)
						else:
							ids.append(-1000000000)
					e["nodes"] = ids
			els.append(e)
	if els.is_empty():
		return ""
	var dirp := out_path.get_base_dir()
	DirAccess.make_dir_recursive_absolute(dirp)
	var tmp := out_path + ".part"
	var f := FileAccess.open(tmp, FileAccess.WRITE)
	if f == null:
		print("[tiles] cannot write route rail file %s" % out_path)
		return ""
	f.store_string(JSON.stringify({"version": 0.6, "elements": els}))
	f.close()
	if DirAccess.rename_absolute(tmp, out_path) != OK:
		print("[tiles] cannot save route rail file %s" % out_path)
		return ""
	return out_path


# ---------------------------------------------------------------- streaming manager

var world = null
var cache_dir := ""
var area := ""
var plan: Dictionary = {}
var chunks: Array = []
var states: Array = []       # pending / fetching / applying / applied / retry
var attempts: Array = []
var retry_at: Array = []
var total := 0
var start_total := 0
var network_fetches := 0
var cache_hits := 0
var retries := 0
var jit_fetches := 0
var cache_bytes := 0
var cache_files := 0
var cache_evicted := 0
var started := false
var finished := false
var _next_idx := 0
var _bad_cache_logged: Dictionary = {}
var _jit_logged: Dictionary = {}
var _jit_counted: Dictionary = {}

var _mutex := Mutex.new()
var _queue: Array = []
var _results: Array = []
var _stop := false
var _threads: Array = []
const WORKERS := 2
const RETRY_BASE_S := 8.0
const MAX_APPLY_INFLIGHT := 3


func setup(w, p_plan: Dictionary, p_cache_dir: String, p_area: String) -> void:
	world = w
	plan = p_plan
	cache_dir = p_cache_dir
	area = p_area
	chunks = plan.get("chunks", [])
	ensure_cache(cache_dir)
	total = chunks.size()
	states.clear()
	attempts.clear()
	retry_at.clear()
	_jit_logged.clear()
	_jit_counted.clear()
	for ch in chunks:
		states.append("pending")
		attempts.append(0)
		retry_at.append(0.0)
	var protect := {}
	for i in plan.get("start_indices", []):
		if i >= 0 and i < states.size():
			states[i] = "applied"
			var sp := str(chunks[i].get("file", ""))
			if sp != "" and FileAccess.file_exists(sp):
				cache_touch(cache_dir, sp)
				protect[sp.get_file()] = true
	start_total = 0
	for s in states:
		if str(s) == "applied":
			start_total += 1
	_next_idx = 0
	cache_evicted += prune_cache(cache_dir, protect)
	var cst := cache_stats(cache_dir)
	cache_bytes = int(cst.get("bytes", 0))
	cache_files = int(cst.get("files", 0))


func start() -> void:
	if started:
		return
	started = true
	_stop = false
	for w in WORKERS:
		var th := Thread.new()
		var err := th.start(_worker_loop)
		if err == OK:
			_threads.append(th)


func _worker_loop() -> void:
	while true:
		var job = null
		_mutex.lock()
		if _stop:
			_mutex.unlock()
			return
		if not _queue.is_empty():
			job = _queue.pop_front()
		_mutex.unlock()
		if job == null:
			OS.delay_msec(8)
			continue
		var res := _fetch_job(job)
		_mutex.lock()
		_results.append(res)
		_mutex.unlock()


func _fetch_job(job: Dictionary) -> Dictionary:
	var idx := int(job["idx"])
	var body := str(job["body"])
	var path := str(job["path"])
	var first_mirror := int(job["mirror0"])
	var last_err := "no mirror answered"
	for k in range(MIRRORS.size()):
		if _is_stopped():
			return {"idx": idx, "ok": false, "path": path, "error": "stopped"}
		var url: String = MIRRORS[(first_mirror + k) % MIRRORS.size()]
		var res := _http_post(url, body)
		if bool(res["ok"]):
			var txt := str(res["text"])
			var pr := text_problem(txt)
			if pr != "":
				last_err = "bad Overpass reply: %s" % pr
				continue
			if not _write_atomic(path, txt):
				last_err = "could not write tile cache file"
				continue
			return {"idx": idx, "ok": true, "path": path, "error": ""}
		last_err = str(res["error"])
	return {"idx": idx, "ok": false, "path": path, "error": last_err}


func _is_stopped() -> bool:
	_mutex.lock()
	var s := _stop
	_mutex.unlock()
	return s


func _write_atomic(path: String, txt: String) -> bool:
	DirAccess.make_dir_recursive_absolute(path.get_base_dir())
	var tmp := path + ".part"
	var f := FileAccess.open(tmp, FileAccess.WRITE)
	if f == null:
		return false
	f.store_string(txt)
	f.close()
	return DirAccess.rename_absolute(tmp, path) == OK


# Blocking HTTPS POST, only called on a worker thread. Checks _stop in the poll
# loops so a drive stop shuts the workers down at once.
func _http_post(url: String, body: String) -> Dictionary:
	var rest := url
	if rest.begins_with("https://"):
		rest = rest.substr(8)
	elif rest.begins_with("http://"):
		rest = rest.substr(7)
	var slash := rest.find("/")
	var host := rest if slash < 0 else rest.substr(0, slash)
	var path := "/" if slash < 0 else rest.substr(slash)
	var http := HTTPClient.new()
	var tls: TLSOptions = TLSOptions.client()
	if rest.begins_with("http://"):
		tls = null
	var err := http.connect_to_host(host, 443 if tls != null else 80, tls)
	if err != OK:
		return {"ok": false, "text": "", "error": "connect error %d" % err}
	var t0 := Time.get_ticks_msec()
	var timeout_ms := 90000
	while true:
		if _is_stopped():
			http.close()
			return {"ok": false, "text": "", "error": "stopped"}
		if Time.get_ticks_msec() - t0 > timeout_ms:
			http.close()
			return {"ok": false, "text": "", "error": "timeout"}
		http.poll()
		var st := http.get_status()
		if st == HTTPClient.STATUS_RESOLVING or st == HTTPClient.STATUS_CONNECTING:
			OS.delay_msec(10)
			continue
		if st == HTTPClient.STATUS_CONNECTED:
			break
		http.close()
		return {"ok": false, "text": "", "error": "connection failed (%d)" % st}
	err = http.request(HTTPClient.METHOD_POST, path, [
		"User-Agent: " + UA,
		"Content-Type: application/x-www-form-urlencoded",
		"Accept: application/json",
	], body)
	if err != OK:
		http.close()
		return {"ok": false, "text": "", "error": "request error %d" % err}
	t0 = Time.get_ticks_msec()
	while true:
		if _is_stopped():
			http.close()
			return {"ok": false, "text": "", "error": "stopped"}
		if Time.get_ticks_msec() - t0 > timeout_ms:
			http.close()
			return {"ok": false, "text": "", "error": "timeout"}
		http.poll()
		var st2 := http.get_status()
		if st2 == HTTPClient.STATUS_REQUESTING:
			OS.delay_msec(10)
			continue
		if st2 == HTTPClient.STATUS_BODY or st2 == HTTPClient.STATUS_CONNECTED:
			break
		http.close()
		return {"ok": false, "text": "", "error": "response failed (%d)" % st2}
	var bytes := PackedByteArray()
	var max_bytes := 256 * 1024 * 1024
	t0 = Time.get_ticks_msec()
	while http.get_status() == HTTPClient.STATUS_BODY:
		if _is_stopped():
			http.close()
			return {"ok": false, "text": "", "error": "stopped"}
		if Time.get_ticks_msec() - t0 > timeout_ms:
			http.close()
			return {"ok": false, "text": "", "error": "timeout"}
		http.poll()
		var chunk := http.read_response_body_chunk()
		if chunk.size() == 0:
			OS.delay_msec(5)
		else:
			bytes.append_array(chunk)
			if bytes.size() > max_bytes:
				http.close()
				return {"ok": false, "text": "", "error": "reply too large"}
	var code := http.get_response_code()
	http.close()
	if code != 200:
		return {"ok": false, "text": "", "error": "HTTP %d: %s" % [code, bytes.get_string_from_utf8().substr(0, 120).replace("\n", " ")]}
	return {"ok": true, "text": bytes.get_string_from_utf8(), "error": ""}


func _apply_chunk(idx: int) -> void:
	var ch: Dictionary = chunks[idx]
	world.queue_osm_tile(idx, str(ch["file"]), float(ch["lat0"]), float(ch["lon0"]), float(ch["lat1"]), float(ch["lon1"]))
	states[idx] = "applying"


func applied_count() -> int:
	var n := 0
	for s in states:
		if str(s) == "applied":
			n += 1
	return n


func fetching_count() -> int:
	var n := 0
	for s in states:
		if str(s) == "fetching":
			n += 1
	return n


func failed_count() -> int:
	var n := 0
	for s in states:
		if str(s) == "retry":
			n += 1
	return n


func is_done() -> bool:
	return applied_count() >= total


func summary() -> Dictionary:
	return {
		"total": total, "applied": applied_count(), "start": start_total,
		"network_fetches": network_fetches, "cache_hits": cache_hits,
		"retries": retries, "failed_waiting": failed_count(),
		"fetching": fetching_count(), "done": is_done(),
		"jit_fetches": jit_fetches, "cache_bytes": cache_bytes,
		"cache_files": cache_files, "cache_evicted": cache_evicted,
		"cache_limit_mb": float(cache_limit_bytes()) / 1048576.0,
	}


func _is_jit(ch: Dictionary, train_s: float, dir: float = 1.0) -> bool:
	if dir < 0.0:
		return float(ch["s1"]) >= train_s - JIT_AHEAD_M and float(ch["s0"]) <= train_s + 100.0
	return float(ch["s0"]) <= train_s + JIT_AHEAD_M and float(ch["s1"]) >= train_s - 100.0


func _protect_cache_names() -> Dictionary:
	var out := {}
	for i in range(chunks.size()):
		if str(states[i]) != "applied":
			var p := str(chunks[i].get("file", ""))
			if p != "":
				out[p.get_file()] = true
	return out


func _cache_note(path: String) -> void:
	cache_touch(cache_dir, path)
	if cache_bytes > cache_limit_bytes():
		cache_evicted += prune_cache(cache_dir, _protect_cache_names())
	var cst := cache_stats(cache_dir)
	cache_bytes = int(cst.get("bytes", 0))
	cache_files = int(cst.get("files", 0))


# Advance the stream: apply finished fetches, hand cached tiles to the world,
# and queue the next tiles outward from the train with a look-ahead scaled for
# its speed. speed_mps is signed: negative means the train travels toward
# lower s (reverse), so the look-ahead and the queue order follow the travel
# direction. Never blocks the frame (file checks and world queueing only).
func update(train_s: float, speed_mps: float) -> void:
	if world == null or chunks.is_empty():
		return
	var now := Time.get_ticks_msec() / 1000.0
	# 1. Worker results.
	var res: Array = []
	_mutex.lock()
	if not _results.is_empty():
		res = _results.duplicate()
		_results.clear()
	_mutex.unlock()
	for r in res:
		var idx := int(r["idx"])
		if idx < 0 or idx >= chunks.size():
			continue
		if bool(r["ok"]):
			network_fetches += 1
			_cache_note(str(r.get("path", "")))
			_apply_chunk(idx)
		else:
			states[idx] = "retry"
			retries += 1
			retry_at[idx] = now + RETRY_BASE_S + minf(30.0, float(attempts[idx]) * 4.0)
			if OS.get_environment("OW_TILE_PROOF") != "":
				print("[OW_TILE_STREAM] fetch failed idx=%d attempt=%d error='%s'" % [idx, int(attempts[idx]), str(r.get("error", ""))])
	# 2. World data thread finished applying its queue.
	if int(world.osm_tiles_pending()) == 0:
		for i in range(states.size()):
			if str(states[i]) == "applying":
				states[i] = "applied"
	# 3. Cache lookup first, then network fetch, in route order from the train.
	# The fetch window looks ahead in the direction of travel: a reversing
	# train still asks for the route tiles it is heading toward (toward lower
	# s) with the full look-ahead instead of only the short behind margin.
	var dir := -1.0 if speed_mps < 0.0 else 1.0
	var look := clampf(4000.0 + absf(speed_mps) * 45.0, 4000.0, 16000.0)
	var lo_s := train_s - (look if dir < 0.0 else 900.0)
	var hi_s := train_s + (900.0 if dir < 0.0 else look)
	var order: Array = []
	for ch in chunks:
		var idx := int(ch["index"])
		var st := str(states[idx])
		if st == "fetching" and _is_jit(ch, train_s, dir) and not _jit_logged.has(idx):
			_jit_logged[idx] = true
			print("[tiles] route tile %d [%.0f..%.0f m] is still downloading as the train arrives (s=%.0f m); loading it just in time" % [
				idx, float(ch["s0"]), float(ch["s1"]), train_s])
		if st == "applied" or st == "applying" or st == "fetching":
			continue
		var s0 := float(ch["s0"])
		var s1 := float(ch["s1"])
		if s1 < lo_s or s0 > hi_s:
			continue
		order.append(ch)
	order.sort_custom(func(a, b):
		var ja := _is_jit(a, train_s, dir)
		var jb := _is_jit(b, train_s, dir)
		if ja != jb:
			return ja
		# Ahead of the train in the travel direction first; behind after.
		var a_ahead: bool = (float(a["s0"]) <= train_s) if dir < 0.0 else (float(a["s1"]) >= train_s)
		var b_ahead: bool = (float(b["s0"]) <= train_s) if dir < 0.0 else (float(b["s1"]) >= train_s)
		if a_ahead != b_ahead:
			return a_ahead
		if a_ahead:
			return (float(a["s0"]) > float(b["s0"])) if dir < 0.0 else (float(a["s0"]) < float(b["s0"]))
		return (float(a["s0"]) < float(b["s0"])) if dir < 0.0 else (float(a["s0"]) > float(b["s0"]))
	)
	var applying := 0
	for i in range(states.size()):
		if str(states[i]) == "applying" or str(states[i]) == "fetching":
			applying += 1
	for ch in order:
		var idx := int(ch["index"])
		var st := str(states[idx])
		var jit := _is_jit(ch, train_s, dir)
		if st == "retry" and now < float(retry_at[idx]) and not jit:
			continue
		if st != "pending" and st != "retry":
			continue
		var path := str(ch["file"])
		var prob := file_problem(path)
		if prob == "":
			cache_hits += 1
			_cache_note(path)
			_apply_chunk(idx)
			continue
		if prob != "is missing" and not _bad_cache_logged.has(path):
			print("[tiles] cached route tile %s %s; fetching it again" % [path.get_file(), prob])
			_bad_cache_logged[path] = true
		var s0 := float(ch["s0"])
		var s1 := float(ch["s1"])
		var ahead := s0 <= hi_s and s1 >= lo_s
		if not ahead:
			continue
		if applying >= WORKERS + MAX_APPLY_INFLIGHT:
			break
		if int(world.osm_tiles_pending()) >= MAX_APPLY_INFLIGHT and cache_hits > 0:
			# Let the world data thread catch up before queueing more cached tiles.
			break
		if started:
			attempts[idx] = int(attempts[idx]) + 1
			states[idx] = "fetching"
			applying += 1
			var qs: Array = plan.get("queries", [])
			var q := str(qs[idx]) if idx < qs.size() else ""
			if q == "":
				states[idx] = "retry"
				if OS.get_environment("OW_TILE_PROOF") != "":
					print("[OW_TILE_STREAM] no query for tile idx=%d" % idx)
				continue
			if jit and not _jit_counted.has(idx):
				_jit_counted[idx] = true
				_jit_logged[idx] = true
				jit_fetches += 1
				print("[tiles] route tile %d [%.0f..%.0f m] was not ready at the train (s=%.0f m); loading it just in time" % [idx, float(ch["s0"]), float(ch["s1"]), train_s])
			_mutex.lock()
			_queue.append({
				"idx": idx, "body": q, "path": path,
				"mirror0": (int(attempts[idx]) - 1) % MIRRORS.size(),
			})
			_mutex.unlock()
	if cache_bytes > cache_limit_bytes():
		cache_evicted += prune_cache(cache_dir, _protect_cache_names())
		var cst := cache_stats(cache_dir)
		cache_bytes = int(cst.get("bytes", 0))
		cache_files = int(cst.get("files", 0))


func _notification(what: int) -> void:
	if what == NOTIFICATION_PREDELETE:
		# Only signal the workers here; calling a method during deletion fails.
		if _mutex != null:
			_mutex.lock()
			_stop = true
			_queue.clear()
			_mutex.unlock()


func stop() -> void:
	_mutex.lock()
	_stop = true
	_queue.clear()
	_mutex.unlock()
	for th in _threads:
		if th.is_started():
			th.wait_to_finish()
	_threads.clear()
	started = false
