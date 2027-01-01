extends RefCounted
# Editable tile online proof (OW_TILE_ONLINE_PROOF=<dir>): real download and load.
# Uses a fresh empty user folder and the network. With OW_TILE_INDEX_URL unset
# the tile index comes from main; while the content PR is open the proof passes
# the PR branch index URL (still the normal online download path).
#  1. Reads tiles/index.json, checks the Stirling tile entry fields and that the
#     index reply is cached in the user folder.
#  2. Builds the real Stirling - Dunblane route (NWR only); the route load asks
#     the tile store for its tile, downloads only stirling-tile-1.0.0.zip from
#     the v1.2.0 release, hash checks, unpacks and validates it.
#  3. Checks the tile station model (station plugin format inside the tile,
#     version 1.1.0, 49838 triangles, no signs material/primitives) is placed on
#     Stirling platform 7; the game station name board and generated ground,
#     roads, buildings and track around it are still drawn (fallback layers).
#  4. With OW_TILE_PROOF_NO_FRAMES=1 (headless pass) rebuilds the route to check
#     the installed tile is reused with no second download.
#  5. Otherwise saves frames of the platform, canopy, buildings and ground.
# Prints [TILE_PROOF] lines ending with RESULT PASS or RESULT FAIL.

const TilePlugin = preload("res://tiles/tile_plugin.gd")
const TileStore = preload("res://tiles/tile_store.gd")
const StationPlugin = preload("res://station_plugins/station_plugin.gd")

const P_START := {"picked_lat": 56.11965, "picked_lon": -3.9343, "snapped_lat": 56.11965, "snapped_lon": -3.9343, "name": "Stirling", "snap_m": NAN}
const P_END := {"picked_lat": 56.18584, "picked_lon": -3.96571, "snapped_lat": 56.18584, "snapped_lon": -3.96571, "name": "Dunblane", "snap_m": NAN}
const STATION := "Stirling"
const TILE_ID := "stirling"
const EXPECTED_INDEX_URL := "https://raw.githubusercontent.com/hop272/owts-stations/main/tiles/index.json"
const PR_BRANCH_INDEX_URL := "https://raw.githubusercontent.com/hop272/owts-stations/tiles-stirling/tiles/index.json"
const EXPECTED_ZIP_URL := "https://github.com/hop272/owts-stations/releases/download/v1.2.0/stirling-tile-1.0.0.zip"
const EXPECTED_SHA256 := "850c58f69db60ea5c3be5a250aa715154d7c56b1cd39e099f7ed5da78372a7c5"
const EXPECTED_SIZE := 4467536
const EXPECTED_TILE_VERSION := "1.0.0"
const EXPECTED_STATION_VERSION := "1.1.0"
const EXPECTED_GLB_SIZE := 4178364
const EXPECTED_TRIS := 49838
const EXPECTED_WORLD_POS := Vector3(-71.59, 14.40, -53.53)

var failed := false
var dir := ""
var shots := 0
var checks := 0


func _fail(note: String) -> void:
	failed = true
	print("[TILE_PROOF] FAIL: %s" % note)


func _check(cond: bool, label: String, detail: String = "") -> bool:
	checks += 1
	if cond:
		print("[TILE_PROOF] check ok: %s%s" % [label, (" [" + detail + "]") if detail != "" else ""])
	else:
		_fail("check failed: %s%s" % [label, (" [" + detail + "]") if detail != "" else ""])
	return cond


func _shot(host, fname: String) -> void:
	if OS.get_environment("OW_TILE_PROOF_NO_FRAMES") == "1" or DisplayServer.get_name() == "headless":
		return
	await RenderingServer.frame_post_draw
	await host._save(dir, fname)
	shots += 1


static func _rss_text() -> String:
	var out: Array = []
	var code := OS.execute("sh", ["-c", "cat /proc/$PPID/status"], out)
	if code == 0 and out.size() > 0:
		var rss := -1.0
		var peak := -1.0
		for line in str(out[0]).split("\n"):
			var norm := line.replace("\t", " ").strip_edges()
			if norm.begins_with("VmRSS:"):
				var p := norm.split(" ", false)
				if p.size() >= 2:
					rss = float(p[1]) / 1024.0
			elif norm.begins_with("VmHWM:"):
				var p2 := norm.split(" ", false)
				if p2.size() >= 2:
					peak = float(p2[1]) / 1024.0
		return "rss_mb=%.1f peak_rss_mb=%.1f" % [rss, peak]
	return "rss_mb=-1.0 peak_rss_mb=-1.0"


func _wait_until(host, cond: Callable, max_s: float) -> bool:
	var t0 := Time.get_ticks_msec()
	while Time.get_ticks_msec() - t0 < int(max_s * 1000.0):
		if cond.call():
			return true
		await host.get_tree().process_frame
	return bool(cond.call())


func _find_station(world, name: String) -> Dictionary:
	var info: Dictionary = world.lineside_info()
	var want := StationPlugin.normalize_station_name(name)
	for st in info.get("stations", []):
		if st is Dictionary and StationPlugin.normalize_station_name(str(st.get("name", ""))) == want:
			return st
	return {}


func _prepare_plan(host, m) -> bool:
	host._menu_layer.visible = true
	host.menu.visible = false
	m.visible = true
	m.queue_redraw()
	await host._frames(4)
	m._plan = {}
	m._plan_pending = false
	m._preview_state = ""
	m._preview_error = ""
	m._start = P_START.duplicate(true)
	m._end = P_END.duplicate(true)
	m._start_preview()
	var tp := Time.get_ticks_msec()
	while Time.get_ticks_msec() - tp < 150000:
		await host.get_tree().process_frame
		if m._preview_state == "ready" or m._preview_state == "failed":
			break
	return m._preview_state == "ready" and not m._plan.is_empty()


func _start_route(host, m) -> bool:
	m._on_start_driving()
	var ready: bool = await host._wait_drive_ready(600.0)
	return ready and host.session != null and host.world != null and host.path != null


func _stream_to(host, world, session, sim_s: float) -> void:
	session.sim.set_s_front(clampf(sim_s, 20.0, float(world.route_last_s()) - 40.0))
	session.sim.set_speed_mps(0.0)
	session.refresh_view()
	var first_s: float = float(world.route_first_s())
	world.update_stream(float(session.sim.get_s_front()) + first_s, true)
	await host.get_tree().process_frame
	var st: Dictionary = world.stream_stats()
	print("[TILE_PROOF] stream at s=%.0f: loaded=%d queued=%d" % [float(session.sim.get_s_front()), int(st.get("loaded_count", 0)), int(st.get("queued_count", 0))])


func _view(host, name: String, eye: Vector3, look: Vector3, fov: float) -> void:
	if OS.get_environment("OW_TILE_PROOF_NO_FRAMES") == "1" or DisplayServer.get_name() == "headless":
		print("[TILE_PROOF] view=%s skipped (headless pass)" % name)
		return
	host._cam(eye, look, fov)
	await host._frames(2)
	host._cam(eye, look, fov)
	await _shot(host, name)
	print("[TILE_PROOF] view=%s eye=(%.2f,%.2f,%.2f) look=(%.2f,%.2f,%.2f)" % [name, eye.x, eye.y, eye.z, look.x, look.y, look.z])


func _configure_env(host, store) -> void:
	store.settings["ow_time_mode"] = "Fixed"
	store.settings["ow_fixed_hour"] = 12.0
	store.settings["time_of_day"] = 12.0
	store.settings["ow_weather_mode"] = "Preset"
	store.settings["ow_weather_preset"] = "clear"
	store.settings["weather"] = "Clear"
	host._on_options_changed()
	if host.conditions != null:
		host.conditions.sync_weather(0.0)
		host.conditions._blend = 1.0
		if not host.conditions._to.is_empty():
			host.conditions.shown = host.conditions._to.duplicate(true)
			host.conditions.weather_state = host.conditions.shown


func _hide_train(host, session) -> void:
	if session.rig != null:
		session.rig.visible = false
	if session.hud != null:
		session.hud.visible = false
	if session.minimap != null:
		session.minimap.visible = false


func _count_files(path: String) -> int:
	var d := DirAccess.open(path)
	if d == null:
		return 0
	var n := 0
	for f in d.get_files():
		if not str(f).begins_with("."):
			n += 1
	return n


func _glb_info(path: String) -> Dictionary:
	var data := FileAccess.get_file_as_bytes(path)
	if data.size() < 20 or data.slice(0, 4).get_string_from_ascii() != "glTF":
		return {}
	var jl := int(data[12]) | (int(data[13]) << 8) | (int(data[14]) << 16) | (int(data[15]) << 24)
	if jl <= 0 or 20 + jl > data.size():
		return {}
	var jv: Variant = JSON.parse_string(data.slice(20, 20 + jl).get_string_from_utf8())
	if not (jv is Dictionary):
		return {}
	var j: Dictionary = jv
	var mats: Array = j.get("materials", [])
	var accs: Array = j.get("accessors", [])
	var signs := false
	var signs_mats := 0
	for m in mats:
		if m is Dictionary and str(m.get("name", "")) == "signs":
			signs = true
			signs_mats += 1
	var tris := 0
	var prims := 0
	for mv in j.get("meshes", []):
		if not (mv is Dictionary):
			continue
		for prv in mv.get("primitives", []):
			if not (prv is Dictionary):
				continue
			prims += 1
			var pr: Dictionary = prv
			var mi := int(pr.get("material", -1))
			if mi >= 0 and mi < mats.size() and mats[mi] is Dictionary and str(mats[mi].get("name", "")) == "signs":
				signs = true
			var ia := int(pr.get("indices", -1))
			if ia >= 0 and ia < accs.size() and accs[ia] is Dictionary:
				tris += int(accs[ia].get("count", 0)) / 3
			else:
				var attrs: Dictionary = pr.get("attributes", {})
				var pa := int(attrs.get("POSITION", -1))
				if pa >= 0 and pa < accs.size() and accs[pa] is Dictionary:
					tris += int(accs[pa].get("count", 0)) / 3
	return {"tris": tris, "signs": signs, "signs_materials": signs_mats, "primitives": prims, "materials": mats.size()}


func _validation_checks() -> void:
	var good := {
		"schema": 1, "id": "demo-tile", "name": "Demo Tile", "author": "Tester", "version": "1.0.0",
		"licence": "CC0-1.0", "game_version": ">=0.6.0",
		"world_position": {"x": 0.0, "y": 1.0, "z": -2.0},
		"entries": [
			{"kind": "station", "dir": "station"},
			{"kind": "buildings", "file": "buildings.glb"},
			{"kind": "roads", "file": "roads.glb"},
			{"kind": "track_detail", "file": "track_detail.glb"},
			{"kind": "ground", "file": "ground.glb"},
		],
	}
	_check(TilePlugin.validate_manifest(good).is_empty(), "tile manifest accepts station, buildings, roads, track_detail and ground entries", str(TilePlugin.validate_manifest(good)))
	var bad: Dictionary = good.duplicate(true)
	bad["schema"] = 2
	bad["id"] = "Bad Id"
	bad["version"] = "1.0"
	bad["world_position"] = {"x": 0.0}
	bad["entries"] = [
		{"kind": "station", "file": "station.glb"},
		{"kind": "buildings", "file": "buildings.glb"},
		{"kind": "buildings", "file": "other.glb"},
		{"kind": "ground", "file": "../ground.glb"},
		{"kind": "nope", "file": "x.glb"},
	]
	var errs := TilePlugin.validate_manifest(bad)
	var joined := "; ".join(errs)
	for needle in ["schema:", "id:", "version:", "world_position.y:", "entries[0].file:", "duplicate entry", "file: must be a plain file name", "entries[4].kind:"]:
		_check(joined.find(needle) >= 0, "tile manifest rejects bad field (%s)" % needle, joined if joined.find(needle) < 0 else "")


func run(host, out_dir: String) -> void:
	dir = out_dir
	DirAccess.make_dir_recursive_absolute(dir)
	var headless := OS.get_environment("OW_TILE_PROOF_NO_FRAMES") == "1" or DisplayServer.get_name() == "headless"
	var zip := OS.get_environment("OW_NWR_ZIP").strip_edges()
	if zip == "" or not FileAccess.file_exists(zip):
		_fail("OW_NWR_ZIP is not set or missing: '%s'" % zip)
		host.get_tree().quit(1)
		return

	host._ensure_env()
	host._open_menu()
	await host._frames(4)
	var store = host.store
	var tstore = host.tile_store
	var tworld = host.tile_world
	var menu = host.menu
	var m = host.map_screen
	if store == null or tstore == null or tworld == null or menu == null or m == null:
		_fail("menu, store, tile store or map screen missing")
		host.get_tree().quit(1)
		return
	_configure_env(host, store)
	print("[TILE_PROOF] mode=%s RAM start %s static_mb=%.1f" % ["headless" if headless else "frames", _rss_text(), OS.get_static_memory_usage() / 1048576.0])

	# ---- fresh user folder, index URL, no preinstalled content ----
	_check(TileStore.DEFAULT_INDEX_URL == EXPECTED_INDEX_URL, "default tile index URL is the GitHub owts-stations tile index", TileStore.DEFAULT_INDEX_URL)
	var used_url: String = str(tstore.default_index_url())
	_check(used_url == EXPECTED_INDEX_URL or used_url == PR_BRANCH_INDEX_URL, "tile index URL is the GitHub owts-stations tiles/index.json", used_url)
	_check(tstore.installed.is_empty(), "fresh user folder starts with no installed tiles")
	_check(tstore.active.is_empty(), "fresh user folder starts with no active tiles")
	_check(host.get_tree().get_nodes_in_group("tile_stations").is_empty(), "fresh user folder starts with no tile station drawn")
	_check(host.get_tree().get_nodes_in_group("station_plugins").is_empty(), "fresh user folder starts with no station plugin drawn")
	_validation_checks()

	# ---- real route build; tile is fetched on demand by the route load ----
	var r1: Dictionary = menu.nwr_import_zip(zip)
	print("[TILE_PROOF] import: ok=%s links=%d nodes=%d" % [str(r1.get("ok", false)), int(r1.get("links", 0)), int(r1.get("nodes", 0))])
	store.settings["map_source"] = "NWR only"
	store.settings["nwr_zip"] = zip
	if not await _prepare_plan(host, m):
		_fail("no map plan (state=%s error='%s')" % [str(m._preview_state), str(m._preview_error)])
		host.get_tree().quit(1)
		return
	var tb := Time.get_ticks_msec()
	if not await _start_route(host, m):
		_fail("no driving session (note='%s')" % str(host._load_note))
		host.get_tree().quit(1)
		return
	print("[TILE_PROOF] route built in %.1fs" % (float(Time.get_ticks_msec() - tb) / 1000.0))
	host._freeze()
	await host._frames(3)

	var entry: Dictionary = tstore.catalog_entry(TILE_ID)
	_check(not entry.is_empty(), "GitHub tile index read: stirling listed", str(tstore.index_notes))
	if entry.is_empty():
		host._stop_drive()
		host.get_tree().quit(1)
		return
	_check(str(entry.get("zip", "")) == EXPECTED_ZIP_URL, "tile index zip field is the GitHub release asset URL", str(entry.get("zip", "")))
	_check(str(entry.get("sha256", "")) == EXPECTED_SHA256, "tile index sha256 matches the release asset", str(entry.get("sha256", "")))
	_check(int(entry.get("size", 0)) == EXPECTED_SIZE, "tile index size matches the release asset", str(entry.get("size", 0)))
	_check(str(entry.get("version", "")) == EXPECTED_TILE_VERSION and str(entry.get("licence", "")) == "CC-BY-4.0", "tile index shows version 1.0.0 and CC-BY-4.0", "%s / %s" % [str(entry.get("version", "")), str(entry.get("licence", ""))])
	_check(str(entry.get("game_version", "")) == ">=0.6.0", "tile index game version is >=0.6.0", str(entry.get("game_version", "")))
	var wp: Dictionary = entry.get("world_position", {})
	_check(absf(float(wp.get("x", 0.0)) - EXPECTED_WORLD_POS.x) < 0.01 and absf(float(wp.get("z", 0.0)) - EXPECTED_WORLD_POS.z) < 0.01, "tile index world position matches the Stirling tile", str(wp))

	# wait for the on-demand download, unpack and tile draw
	var installed_ok: bool = await _wait_until(host, func() -> bool:
		return tstore.installed.has(TILE_ID) and not tstore.active.is_empty(), 180.0)
	_check(installed_ok, "route load downloaded and installed the Stirling tile from the release", str(tstore.status_message))
	if not installed_ok:
		print("[TILE_PROOF] tile notes: %s" % "; ".join(tstore.notes))
		host._stop_drive()
		host.get_tree().quit(1)
		return
	await host._frames(3)
	tworld.update_now()
	await host._frames(4)
	_check(FileAccess.file_exists(tstore._index_cache_path(used_url)), "tile index reply cached in the user folder", tstore._index_cache_path(used_url))
	_check(int(tstore.stats.get("downloads", 0)) == 1, "exactly one tile zip was downloaded for this route", "downloads=%d" % int(tstore.stats.get("downloads", 0)))
	_check(_count_files(tstore.downloads_dir) == 1, "only the needed tile zip is in the download cache", "files=%d" % _count_files(tstore.downloads_dir))
	_check(tstore.active.size() == 1 and str(tstore.active[0].get("id", "")) == TILE_ID, "one tile is active for the route")
	_check(int(tstore.active[0].get("index_k", -1)) >= 0, "tile is mapped to a 500 m stream tile", str(tstore.active[0].get("index_k", -1)))
	_check(int(tstore.active[0].get("index_k", -1)) == int(host.world.tile_of_s(host._path_s_near(EXPECTED_WORLD_POS.x, EXPECTED_WORLD_POS.z))), "tile stream index matches its world position on the route")
	print("[TILE_PROOF] tile: id=%s version=%s dir=%s" % [str(tstore.installed[TILE_ID].get("id", "")), str(tstore.installed[TILE_ID].get("version", "")), str(tstore.installed[TILE_ID].get("dir", ""))])

	var tile: Dictionary = tstore.installed[TILE_ID]
	var tile_dir := str(tile.get("dir", ""))
	for rel in ["tile.json", "preview.png", "credits.txt", "station/station.json", "station/station.glb", "station/preview.png", "station/credits.txt"]:
		_check(FileAccess.file_exists(tile_dir.path_join(rel)), "installed tile has %s" % rel)
	var sres := StationPlugin.validate_folder(tile_dir.path_join("station"))
	_check(bool(sres.get("ok", false)), "station folder inside the tile passes the station plugin validator", str(sres.get("errors", [])))
	var splugin: Dictionary = sres.get("plugin", {})
	_check(str(splugin.get("version", "")) == EXPECTED_STATION_VERSION, "tile station plugin version is 1.1.0", str(splugin.get("version", "")))
	_check(str(splugin.get("id", "")) == TILE_ID, "tile station plugin id is stirling", str(splugin.get("id", "")))
	var glb_path := tile_dir.path_join("station").path_join("station.glb")
	_check(FileAccess.file_exists(glb_path) and FileAccess.get_file_as_bytes(glb_path).size() == EXPECTED_GLB_SIZE, "tile station GLB has the fixed model size (%d bytes)" % EXPECTED_GLB_SIZE, str(FileAccess.get_file_as_bytes(glb_path).size()) if FileAccess.file_exists(glb_path) else "missing")
	var gi := _glb_info(glb_path)
	_check(int(gi.get("tris", 0)) == EXPECTED_TRIS, "tile station GLB has %d triangles (signs primitive removed)" % EXPECTED_TRIS, str(gi))
	_check(not bool(gi.get("signs", true)) and int(gi.get("signs_materials", -1)) == 0, "tile station GLB has no hanging 'signs' material or primitives", str(gi))
	var entries: Array = tile.get("entries", [])
	_check(entries.size() == 1 and str(entries[0].get("kind", "")) == "station", "Stirling tile has one station entry (other layers stay generated)", str(entries))

	var session = host.session
	var world = host.world
	var path = host.path
	_hide_train(host, session)
	var station := _find_station(world, STATION)
	_check(not station.is_empty(), "Stirling station is in the built world")
	var tr_res: Dictionary = StationPlugin.placement_transform(splugin, station)
	_check(bool(tr_res.get("ok", false)), "station placement computed from the map platform data", str(tr_res.get("error", "")))
	if failed:
		host._stop_drive()
		host.get_tree().quit(1)
		return
	var tr: Transform3D = tr_res["transform"]
	var anchor: Vector3 = tr_res["anchor"]
	var tangent: Vector3 = tr_res["tangent"]
	var lateral: Vector3 = tr_res["lateral"]
	var nodes: Array = host.get_tree().get_nodes_in_group("tile_stations")
	_check(nodes.size() == 1, "one tile station model is drawn in the world", "count=%d" % nodes.size())
	var node: Node3D = null
	for n in nodes:
		if n is Node3D and str(n.get_meta("tile_id", "")) == TILE_ID:
			node = n
	if not _check(node != null, "tile station node has the tile id"):
		host._stop_drive()
		host.get_tree().quit(1)
		return
	_check(str(node.get_meta("tile_version", "")) == EXPECTED_TILE_VERSION, "tile station node comes from tile version 1.0.0", str(node.get_meta("tile_version", "")))
	_check(StationPlugin.normalize_station_name(str(node.get_meta("station_name", ""))) == "stirling", "tile station model is placed by station name at Stirling", str(node.get_meta("station_name", "")))
	var tris := int(node.get_meta("model_triangles", 0))
	_check(tris == EXPECTED_TRIS, "tile station GLB model loaded with triangles", "triangles=%d" % tris)
	_check(node.transform.origin.distance_to(tr.origin) < 0.05, "tile station model drawn at the platform placement position", "node=%s expected=%s" % [str(node.transform.origin), str(tr.origin)])
	_check(node.transform.basis.z.dot(tangent) > 0.99, "tile station model rotation follows the track direction", "dot=%.4f" % node.transform.basis.z.dot(tangent))
	var pl_index := int(tr_res["platform_index"])
	var plat_count: int = (station.get("platform_list", []) as Array).size()
	_check(pl_index == 7 and plat_count == 9, "tile station placement chose platform 7 of 9 at Stirling (longest)", "platform=%d of %d" % [pl_index, plat_count])
	_check(host.get_tree().get_nodes_in_group("station_plugins").is_empty(), "no separate station plugin node is drawn (the tile supplies the station)")
	_check(host.get_tree().get_nodes_in_group("tile_content").size() >= 1, "tile content node is in the scene", "count=%d" % host.get_tree().get_nodes_in_group("tile_content").size())

	var first_s: float = float(world.route_first_s())
	var ps: float = host._path_s_near(anchor.x, anchor.z)
	var s_target: float = clampf(ps, 60.0, path.length - 60.0)
	await _stream_to(host, world, session, s_target)
	await host._frames(3)
	var si: Dictionary = world.scenery_info()
	var boards: Array = world.lineside_info().get("boards", [])
	var has_board := false
	for b in boards:
		if b is Dictionary and StationPlugin.normalize_station_name(str(b.get("name", ""))) == "stirling":
			has_board = true
	_check(has_board, "game station name board stays on the platform (no tile sign repeats)", "boards=%d" % boards.size())
	_check(tworld.applied_masks.is_empty(), "station-only tile leaves generated layers in place (mask 0)", str(tworld.applied_masks))
	var k_tile := int(tstore.active[0].get("index_k", 0))
	_check(world.tile_override_mask(k_tile) == 0, "world core reports no layer override for the station-only tile", str(world.tile_override_mask(k_tile)))
	_check(int(world.stats().get("ground_tris", 0)) > 0, "generated ground fallback is drawn", "ground_tris=%d" % int(world.stats().get("ground_tris", 0)))
	_check(int(world.stats().get("rail_tris", 0)) > 0, "generated track detail fallback is drawn", "rail_tris=%d" % int(world.stats().get("rail_tris", 0)))
	_check(int(si.get("road_surface_verts", 0)) > 0, "generated roads fallback is drawn", "road_surface_verts=%d" % int(si.get("road_surface_verts", 0)))
	_check(int(si.get("building_tris", 0)) > 0, "generated buildings fallback is drawn", "building_tris=%d" % int(si.get("building_tris", 0)))
	# exercise the general override setter without changing the drawn station tile
	world.set_tile_override(k_tile, 2)
	_check(world.tile_override_mask(k_tile) == 2, "world core accepts a per-tile layer override mask")
	world.set_tile_override(k_tile, 0)
	_check(world.tile_override_mask(k_tile) == 0, "world core clears the per-tile layer override mask")

	# ---- frames: platform, canopy, buildings and ground ----
	var X := lateral
	var Z := tangent
	var U := Vector3.UP
	var O: Vector3 = node.position
	await _view(host, "01_tile_platform.png", O + U * 2.2 - X * 4.2 - Z * 48.0, O + U * 3.2 + X * 6.0 - Z * 8.0, 68.0)
	await _view(host, "02_tile_canopy.png", O + U * 2.2 - X * 14.0 - Z * 36.0, O + U * 3.4 - X * 19.0 - Z * 8.0, 68.0)
	await _view(host, "03_tile_buildings.png", O + U * 40.0 + X * 24.0 - Z * 88.0, O + U * 2.0 + X * 2.0 - Z * 28.0, 62.0)
	await _view(host, "04_tile_entrance.png", O + U * 3.4 + X * 52.0 - Z * 30.0, O + U * 5.0 + X * 33.0 - Z * 22.0, 62.0)
	await _view(host, "05_tile_ground.png", O + U * 72.0 + X * 64.0 - Z * 92.0, O + U * 2.0 + X * 8.0 - Z * 8.0, 64.0)

	# ---- repeat route: installed tile is reused with no second download ----
	if headless:
		var dl_before := int(tstore.stats.get("downloads", 0))
		var inst_before := int(tstore.stats.get("installs", 0))
		host._stop_drive()
		await host._frames(3)
		if not await _prepare_plan(host, m):
			_fail("no map plan on repeat route (state=%s error='%s')" % [str(m._preview_state), str(m._preview_error)])
		elif not await _start_route(host, m):
			_fail("no driving session on repeat route (note='%s')" % str(host._load_note))
		else:
			host._freeze()
			await host._frames(3)
			tworld = host.tile_world
			var active_again: bool = await _wait_until(host, func() -> bool:
				return not tstore.active.is_empty() and host.tile_world.station_nodes.size() >= 1, 60.0)
			_check(active_again, "repeat route applies the installed Stirling tile", str(tstore.status_message))
			_check(int(tstore.stats.get("downloads", 0)) == dl_before, "repeat route reuses the cached tile with no second download", "downloads=%d" % int(tstore.stats.get("downloads", 0)))
			_check(int(tstore.stats.get("installs", 0)) == inst_before, "repeat route reuses the installed tile without reinstalling", "installs=%d" % int(tstore.stats.get("installs", 0)))
			_check(host.get_tree().get_nodes_in_group("tile_stations").size() == 1, "repeat route draws the tile station model again")
		host._stop_drive()
	else:
		host._stop_drive()
	if host._menu_layer != null:
		host._menu_layer.visible = true
	print("[TILE_PROOF] RAM end %s static_mb=%.1f" % [_rss_text(), OS.get_static_memory_usage() / 1048576.0])
	if not failed:
		print("[TILE_PROOF] RESULT PASS checks=%d frames=%d" % [checks, shots])
		host.get_tree().quit(0)
	else:
		print("[TILE_PROOF] RESULT FAIL checks=%d frames=%d" % [checks, shots])
		host.get_tree().quit(1)
