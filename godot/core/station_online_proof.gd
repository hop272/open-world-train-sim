extends RefCounted
# Station plugin online proof (OW_STATION_ONLINE_PROOF=<dir>): real download.
# Uses the game's default station index URL (GitHub owts-stations), fetches the
# index, previews and the release zips over the network:
#  1. stirling-test (v1.0.0): checks index fields and that the Install button
#     still downloads the zip from the GitHub release and installs it, then
#     removes it again.
#  2. stirling (1.0.0 old release, or 1.1.0 with the signs fixed): installs
#     the detailed Stirling station model through
#     the Stations tab clicks, builds the real Stirling - Dunblane route (NWR
#     only, plugin on) and checks the model is drawn at Stirling platform 7,
#     the normal OSM station building is skipped and the name board stays.
#     Saves frames of the overhead, platform 2, entrance front, frontage,
#     island and footbridge views. Then switches the plugin off, rebuilds and
#     checks the normal station is back.
# Saves frames under OW_STATION_ONLINE_PROOF and prints [STATION_PROOF] lines.

const StationPlugin = preload("res://station_plugins/station_plugin.gd")
const StationStore = preload("res://station_plugins/station_store.gd")

const P_START := {"picked_lat": 56.11965, "picked_lon": -3.9343, "snapped_lat": 56.11965, "snapped_lon": -3.9343, "name": "Stirling", "snap_m": NAN}
const P_END := {"picked_lat": 56.18584, "picked_lon": -3.96571, "snapped_lat": 56.18584, "snapped_lon": -3.96571, "name": "Dunblane", "snap_m": NAN}
const TEST_STATION := "Stirling"
const PLUGIN_ID := "stirling"
const TEST_PLUGIN_ID := "stirling-test"
const EXPECTED_INDEX_URL := "https://raw.githubusercontent.com/hop272/owts-stations/main/index.json"
const RELEASES := [
	{"version": "1.0.0", "zip_url": "https://github.com/hop272/owts-stations/releases/download/v1.1.0/stirling-1.0.0.zip", "sha256": "d91111ac5408a3be6e672892ae3b22494e2c78dae81de5ea7dde13688d6c6800", "size": 2611255, "glb_size": 4178700, "tris": 49956},
	{"version": "1.1.0", "zip_url": "https://github.com/hop272/owts-stations/releases/download/v1.2.0/stirling-1.1.0.zip", "sha256": "20543440719d760321d3bb8332116805fd9a43a2846a5882a9f121ad54a523ee", "size": 2611272, "glb_size": 4178364, "tris": 49838},
]
const EXPECTED_PREVIEW_URL := "https://raw.githubusercontent.com/hop272/owts-stations/main/stations/stirling/preview.png"
const TEST_ZIP_URL := "https://github.com/hop272/owts-stations/releases/download/v1.0.0/stirling-test-1.0.0.zip"
const TEST_SHA256 := "cf15b7d79edc169abce7505797184fed97c7833b25ccc135bad73f966f70e4cc"
const TEST_SIZE := 8532

var failed := false
var dir := ""
var shots := 0
var checks := 0


func _fail(note: String) -> void:
	failed = true
	print("[STATION_PROOF] FAIL: %s" % note)


func _check(cond: bool, label: String, detail: String = "") -> bool:
	checks += 1
	if cond:
		print("[STATION_PROOF] check ok: %s%s" % [label, (" [" + detail + "]") if detail != "" else ""])
	else:
		_fail("check failed: %s%s" % [label, (" [" + detail + "]") if detail != "" else ""])
	return cond


func _shot(host, fname: String) -> void:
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


static func _near_marks(marks: Array, pos: Vector3, radius: float) -> int:
	var n := 0
	for m in marks:
		var dx := float(m["x"]) - pos.x
		var dz := float(m["z"]) - pos.z
		if dx * dx + dz * dz <= radius * radius:
			n += 1
	return n


func _click(ctrl, pos: Vector2) -> void:
	var ev := InputEventMouseButton.new()
	ev.button_index = MOUSE_BUTTON_LEFT
	ev.pressed = true
	ev.position = pos
	ev.global_position = pos
	ctrl._gui_input(ev)


func _wait_until(host, cond: Callable, max_s: float) -> bool:
	var t0 := Time.get_ticks_msec()
	while Time.get_ticks_msec() - t0 < int(max_s * 1000.0):
		if cond.call():
			return true
		await host.get_tree().process_frame
	return bool(cond.call())


func _wait_refresh(host, sstore, max_s: float = 60.0) -> void:
	var t0 := Time.get_ticks_msec()
	while sstore.refreshing and Time.get_ticks_msec() - t0 < int(max_s * 1000.0):
		await host.get_tree().process_frame
	await host._frames(3)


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
	print("[STATION_PROOF] stream at s=%.0f: loaded=%d queued=%d" % [float(session.sim.get_s_front()), int(st.get("loaded_count", 0)), int(st.get("queued_count", 0))])


func _view(host, name: String, eye: Vector3, look: Vector3, fov: float) -> void:
	if OS.get_environment("OW_STATION_SKIP_VIEWS") != "":
		print("[STATION_PROOF] view=%s skipped (no frame)" % name)
		return
	host._cam(eye, look, fov)
	await host._frames(2)
	host._cam(eye, look, fov)
	await _shot(host, name)
	print("[STATION_PROOF] view=%s eye=(%.2f,%.2f,%.2f) look=(%.2f,%.2f,%.2f)" % [name, eye.x, eye.y, eye.z, look.x, look.y, look.z])


func _open_stations_tab(host, menu, m, options_only: bool) -> void:
	if host._menu_layer != null:
		host._menu_layer.visible = true
	menu.options_only = options_only
	menu.visible = true
	m.visible = false
	m.queue_redraw()
	menu.open_options()
	await host._frames(2)
	var g: Dictionary = menu._opt_geom()
	var tabs: Array = menu._opt_tab_rects(g["panel"])
	_click(menu, (tabs[1] as Rect2).get_center())
	await host._frames(3)


func _close_options_by_click(host, menu) -> void:
	var tab = menu._station_tab
	if menu._opt_tab == 1 and tab != null:
		tab.handle_click((tab.geom()["tabs"][0] as Rect2).get_center())
		await host._frames(2)
	var g: Dictionary = menu._opt_geom()
	_click(menu, (g["buttons"]["back"] as Rect2).get_center())
	await host._frames(3)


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


func _card_scroll_to(tab, id: String) -> int:
	var ix: int = int(tab.card_index_of(id))
	if ix >= 0:
		tab.scroll_to_card(ix)
	return ix


func run(host, out_dir: String) -> void:
	dir = out_dir
	DirAccess.make_dir_recursive_absolute(dir)
	var zip := OS.get_environment("OW_NWR_ZIP").strip_edges()
	if zip == "" or not FileAccess.file_exists(zip):
		_fail("OW_NWR_ZIP is not set or missing: '%s'" % zip)
		host.get_tree().quit(1)
		return

	host._ensure_env()
	host._open_menu()
	await host._frames(4)
	var store = host.store
	var sstore = host.station_store
	var menu = host.menu
	var m = host.map_screen
	if store == null or sstore == null or menu == null or m == null:
		_fail("menu, store, station store or map screen missing")
		host.get_tree().quit(1)
		return
	_configure_env(host, store)
	print("[STATION_PROOF] RAM start %s static_mb=%.1f" % [_rss_text(), OS.get_static_memory_usage() / 1048576.0])

	# ---- the real index URL, nothing overridden, no local test files ----
	_check(OS.get_environment(StationStore.INDEX_URL_ENV) == "", "index URL environment override is not set")
	_check(sstore.default_index_url() == EXPECTED_INDEX_URL, "default index URL is the GitHub owts-stations index", sstore.default_index_url())
	_check(sstore.index_urls() == [EXPECTED_INDEX_URL], "only the fixed GitHub index URL is used", str(sstore.index_urls()))
	_check(sstore.local_plugins.is_empty(), "fresh user folder starts with no station plugins")

	# ---- Stations tab opens with a simulated click; index comes from GitHub ----
	await _open_stations_tab(host, menu, m, true)
	var tab = menu._station_tab
	_check(menu._opt_tab == 1 and tab != null and tab.visible, "Stations tab opens by clicking the Stations tab button")
	if tab == null:
		host.get_tree().quit(1)
		return
	await _wait_refresh(host, sstore, 60.0)
	_check(not sstore.refreshing, "index refresh from GitHub finished")
	var entry: Dictionary = sstore.catalog_entry(PLUGIN_ID)
	_check(not entry.is_empty(), "GitHub index read: stirling listed", str(sstore.index_notes))
	var test_entry: Dictionary = sstore.catalog_entry(TEST_PLUGIN_ID)
	_check(not test_entry.is_empty(), "GitHub index read: stirling-test still listed", str(sstore.index_notes))
	if entry.is_empty() or test_entry.is_empty():
		host.get_tree().quit(1)
		return
	# stirling-test (v1.0.0) index fields
	_check(str(test_entry.get("zip", "")) == TEST_ZIP_URL, "stirling-test index zip field is the GitHub release asset URL", str(test_entry.get("zip", "")))
	_check(str(test_entry.get("sha256", "")) == TEST_SHA256, "stirling-test index sha256 matches the release asset", str(test_entry.get("sha256", "")))
	_check(int(test_entry.get("size", 0)) == TEST_SIZE, "stirling-test index size matches the release asset", str(test_entry.get("size", 0)))
	# stirling index fields (known release versions: 1.0.0 old, 1.1.0 signs fixed)
	var rel_info := {}
	for cand in RELEASES:
		if str(cand["version"]) == str(entry.get("version", "")):
			rel_info = cand
	_check(not rel_info.is_empty(), "stirling index version is a known release", str(entry.get("version", "")))
	if rel_info.is_empty():
		host.get_tree().quit(1)
		return
	var rel_ver := str(rel_info["version"])
	var rel_zip := str(rel_info["zip_url"])
	var rel_sha := str(rel_info["sha256"])
	var rel_size := int(rel_info["size"])
	var rel_glb := int(rel_info["glb_size"])
	var rel_tris := int(rel_info["tris"])
	_check(str(entry.get("zip", "")) == rel_zip, "stirling index zip field is the GitHub release asset URL", str(entry.get("zip", "")))
	_check(str(entry.get("sha256", "")) == rel_sha, "stirling index sha256 matches the release asset", str(entry.get("sha256", "")))
	_check(int(entry.get("size", 0)) == rel_size, "stirling index size matches the release asset", str(entry.get("size", 0)))
	_check(str(entry.get("preview", "")) == EXPECTED_PREVIEW_URL, "stirling index preview URL is on GitHub", str(entry.get("preview", "")))
	_check(str(entry.get("licence", "")) == "CC-BY-4.0", "stirling index shows CC-BY-4.0", str(entry.get("licence", "")))
	_check(FileAccess.file_exists(sstore._index_cache_path(EXPECTED_INDEX_URL)), "GitHub index reply cached in the user folder", sstore._index_cache_path(EXPECTED_INDEX_URL))
	var card_ready: bool = await _wait_until(host, func() -> bool: return tab.card_index_of(TEST_PLUGIN_ID) >= 0 and tab.card_index_of(PLUGIN_ID) >= 0, 15.0)
	_check(card_ready, "Stirling and Stirling Test cards shown in the Stations tab")
	var idx_t: int = _card_scroll_to(tab, TEST_PLUGIN_ID)
	await host._frames(2)
	var card_t: Dictionary = tab.current_cards()[idx_t] if idx_t >= 0 else {}
	if idx_t >= 0:
		_check(bool(card_t.get("compatible", false)), "stirling-test card shows the game version check passed", str(card_t.get("game_version", "")))
		_check(str(card_t.get("author", "")) == "Open World Train Sim test" and str(card_t.get("version", "")) == "1.0.0", "stirling-test card shows name, author and version", "%s / %s" % [str(card_t.get("author", "")), str(card_t.get("version", ""))])
		var pv_ok_t: bool = await _wait_until(host, func() -> bool: return sstore.preview_texture(card_t) != null, 30.0)
		_check(pv_ok_t, "stirling-test preview picture downloaded from GitHub for the card")

	# ---- stirling-test still installs from the GitHub release; then remove it ----
	if idx_t >= 0:
		var b_inst_t: Rect2 = tab.button_rect_for(idx_t, "install")
		_check(b_inst_t.size.x > 0.0, "Install button shown for Stirling Test")
		tab.handle_click(b_inst_t.get_center())
		var got_t: bool = await _wait_until(host, func() -> bool: return sstore.local_plugins.has(TEST_PLUGIN_ID), 120.0)
		_check(got_t, "stirling-test Install button downloaded the zip from GitHub and installed the plugin", "%.1fs %s" % [(Time.get_ticks_msec() - 0) / 1000.0, str(sstore.status_message)])
		if got_t:
			var pl_t: Dictionary = sstore.local_plugins.get(TEST_PLUGIN_ID, {})
			var model_t: String = sstore.plugins_dir.path_join(TEST_PLUGIN_ID).path_join("station.glb")
			_check(str(pl_t.get("version", "")) == "1.0.0", "stirling-test installed manifest has version 1.0.0", str(pl_t.get("version", "")))
			_check(FileAccess.file_exists(model_t) and FileAccess.get_file_as_bytes(model_t).size() == 36304, "stirling-test installed model file has the release size (36304 bytes)", str(FileAccess.get_file_as_bytes(model_t).size()) if FileAccess.file_exists(model_t) else "missing")
			var rm_ready: bool = await _wait_until(host, func() -> bool:
				var ix: int = tab.card_index_of(TEST_PLUGIN_ID)
				return ix >= 0 and tab.button_rect_for(ix, "remove").size.x > 0.0, 10.0)
			if rm_ready:
				var ix2: int = tab.card_index_of(TEST_PLUGIN_ID)
				tab.handle_click(tab.button_rect_for(ix2, "remove").get_center())
				var gone_t: bool = await _wait_until(host, func() -> bool: return not sstore.local_plugins.has(TEST_PLUGIN_ID), 20.0)
				_check(gone_t, "stirling-test Remove button deleted the installed plugin files")
			else:
				_check(false, "Remove button shown for stirling-test")
	await host._frames(3)
	await _shot(host, "01_online_index.png")

	# ---- stirling card and preview ----
	var i_d: int = _card_scroll_to(tab, PLUGIN_ID)
	await host._frames(3)
	var card: Dictionary = tab.current_cards()[i_d] if i_d >= 0 else {}
	if i_d >= 0:
		_check(bool(card.get("compatible", false)), "stirling card shows the game version check passed", str(card.get("game_version", "")))
		_check(str(card.get("author", "")) == "Struan Mountford" and str(card.get("version", "")) == rel_ver, "stirling card shows name, author and version", "%s / %s" % [str(card.get("author", "")), str(card.get("version", ""))])
		_check(str(card.get("preview_url", "")) == EXPECTED_PREVIEW_URL, "stirling card preview URL is on GitHub", str(card.get("preview_url", "")))
		var pv_ok: bool = await _wait_until(host, func() -> bool: return sstore.preview_texture(card) != null, 30.0)
		_check(pv_ok, "stirling preview picture downloaded from GitHub for the card")

	# ---- Install stirling with the Install button: zip downloaded from the GitHub release ----
	i_d = _card_scroll_to(tab, PLUGIN_ID)
	await host._frames(3)
	var b_inst: Rect2 = tab.button_rect_for(i_d, "install")
	_check(b_inst.size.x > 0.0, "Install button shown for the Stirling station plugin")
	var t_inst := Time.get_ticks_msec()
	tab.handle_click(b_inst.get_center())
	var got: bool = await _wait_until(host, func() -> bool: return sstore.local_plugins.has(PLUGIN_ID), 120.0)
	_check(got, "Install button downloaded the zip from GitHub and installed the plugin", "%.1fs %s" % [(Time.get_ticks_msec() - t_inst) / 1000.0, str(sstore.status_message)])
	if not got:
		await _shot(host, "02_online_install_failed.png")
		host.get_tree().quit(1)
		return
	var plugin: Dictionary = sstore.local_plugins.get(PLUGIN_ID, {})
	_check(str(plugin.get("id", "")) == PLUGIN_ID and str(plugin.get("version", "")) == rel_ver, "installed manifest has the release id and version", "%s %s" % [str(plugin.get("id", "")), str(plugin.get("version", ""))])
	var inst_dir: String = sstore.plugins_dir.path_join(PLUGIN_ID)
	var model_path := inst_dir.path_join("station.glb")
	_check(FileAccess.file_exists(model_path) and FileAccess.get_file_as_bytes(model_path).size() == rel_glb, "installed model file has the release size (%d bytes)" % rel_glb, str(FileAccess.get_file_as_bytes(model_path).size()) if FileAccess.file_exists(model_path) else "missing")
	var inst_ready: bool = await _wait_until(host, func() -> bool:
		var ix: int = int(tab.card_index_of(PLUGIN_ID))
		if ix < 0:
			return false
		var cc: Dictionary = tab.current_cards()[ix]
		return bool(cc.get("installed", false)) and tab.button_rect_for(ix, "toggle").size.x > 0.0, 10.0)
	_check(inst_ready, "card refreshed with the installed plugin and its buttons")
	i_d = tab.card_index_of(PLUGIN_ID)
	var c_inst: Dictionary = tab.current_cards()[i_d]
	_check(bool(c_inst.get("installed", false)) and not bool(c_inst.get("enabled", true)), "card shows installed and switched off")
	_check(sstore.enabled_plugins().is_empty() and sstore.replace_station_names().is_empty(), "no plugin replaces stations while switched off")
	_check(int(sstore.cache_stats().get("bytes", 0)) > 0, "plugin files are in the user data folder", "%.1f KB" % (float(sstore.cache_stats().get("bytes", 0)) / 1024.0))
	await _shot(host, "02_online_installed.png")

	# ---- Switch on with the Switch on button ----
	var b_tog: Rect2 = tab.button_rect_for(i_d, "toggle")
	_check(b_tog.size.x > 0.0, "Switch on button shown")
	tab.handle_click(b_tog.get_center())
	await host._frames(4)
	_check(sstore.is_enabled(PLUGIN_ID), "Switch on button enabled the plugin", str(sstore.status_message))
	_check(sstore.replace_station_names() == [TEST_STATION], "enabled plugin passes 'Stirling' to the world core", str(sstore.replace_station_names()))
	await _shot(host, "03_online_enabled.png")
	await _close_options_by_click(host, menu)
	_check(not menu._options_open and not tab.visible, "Back closes Options and returns to the map")
	await host._frames(3)
	# ---- build the real Stirling - Dunblane route with the plugin ON ----
	var r1: Dictionary = menu.nwr_import_zip(zip)
	print("[STATION_PROOF] import: ok=%s links=%d nodes=%d" % [str(r1.get("ok", false)), int(r1.get("links", 0)), int(r1.get("nodes", 0))])
	store.settings["map_source"] = "NWR only"
	store.settings["nwr_zip"] = zip
	if not await _prepare_plan(host, m):
		_fail("no map plan with plugin on (state=%s error='%s')" % [str(m._preview_state), str(m._preview_error)])
		host.get_tree().quit(1)
		return
	if not await _start_route(host, m):
		_fail("no driving session with plugin on (note='%s')" % str(host._load_note))
		host.get_tree().quit(1)
		return
	host._freeze()
	await host._frames(3)
	var session = host.session
	var world = host.world
	var path = host.path
	_hide_train(host, session)
	var station := _find_station(world, TEST_STATION)
	_check(not station.is_empty(), "Stirling station is in the built world")
	plugin = sstore.local_plugins.get(PLUGIN_ID, {})
	var tr_res: Dictionary = StationPlugin.placement_transform(plugin, station)
	_check(bool(tr_res.get("ok", false)), "placement computed from the map platform data", str(tr_res.get("error", "")))
	if failed:
		host._stop_drive()
		host.get_tree().quit(1)
		return
	var tr: Transform3D = tr_res["transform"]
	var anchor: Vector3 = tr_res["anchor"]
	var tangent: Vector3 = tr_res["tangent"]
	var lateral: Vector3 = tr_res["lateral"]
	var nodes: Array = host.get_tree().get_nodes_in_group("station_plugins")
	_check(nodes.size() == 1, "one plugin model node is drawn in the world", "count=%d" % nodes.size())
	var node: Node3D = null
	for n in nodes:
		if n is Node3D and str(n.get_meta("station_plugin_id", "")) == PLUGIN_ID:
			node = n
	if not _check(node != null, "plugin node has the plugin id"):
		host._stop_drive()
		host.get_tree().quit(1)
		return
	_check(StationPlugin.normalize_station_name(str(node.get_meta("station_name", ""))) == "stirling", "plugin model is placed by station name at Stirling", str(node.get_meta("station_name", "")))
	var tris := int(node.get_meta("model_triangles", 0))
	_check(tris == rel_tris, "plugin GLB model loaded with triangles", "triangles=%d" % tris)
	_check(node.transform.origin.distance_to(tr.origin) < 0.05, "model drawn at the placement position", "node=%s expected=%s" % [str(node.transform.origin), str(tr.origin)])
	_check(node.transform.basis.z.dot(tangent) > 0.99, "model rotation follows the track direction", "dot=%.4f" % node.transform.basis.z.dot(tangent))
	var pl_index := int(tr_res["platform_index"])
	var p: Dictionary = station.get("platform_list", [])[pl_index]
	var plat_count: int = (station.get("platform_list", []) as Array).size()
	_check(pl_index == 7 and plat_count == 9, "placement chose platform 7 of 9 at Stirling (longest)", "platform=%d of %d" % [pl_index, plat_count])
	print("[STATION_PROOF] placement: station='%s' platform=%d of %d anchor=(%.2f, %.2f, %.2f) tangent=(%.3f, %.3f, %.3f) lateral=(%.3f, %.3f, %.3f) edge=%.2f width=%.2f offset=%.2f -> pos=(%.2f, %.2f, %.2f)" % [
		str(station.get("name", "")), pl_index, plat_count, anchor.x, anchor.y, anchor.z,
		tangent.x, tangent.y, tangent.z, lateral.x, lateral.y, lateral.z,
		float(p.get("edge", 0.0)), float(p.get("width", 0.0)), float(plugin.get("placement", {}).get("offset_m", 0.0)),
		node.position.x, node.position.y, node.position.z])

	var first_s: float = float(world.route_first_s())
	var ps: float = host._path_s_near(anchor.x, anchor.z)
	var s_target: float = clampf(ps, 60.0, path.length - 60.0)
	await _stream_to(host, world, session, s_target)
	await host._frames(3)
	var si: Dictionary = world.scenery_info()
	var skipped_on := int(si.get("buildings_skipped_station", 0))
	_check(skipped_on >= 1, "normal OSM station building skipped while the plugin is on", "buildings_skipped_station=%d" % skipped_on)
	var boards: Array = world.lineside_info().get("boards", [])
	var has_board := false
	for b in boards:
		if b is Dictionary and StationPlugin.normalize_station_name(str(b.get("name", ""))) == "stirling":
			has_board = true
	_check(has_board, "station name board stays while the plugin is on", "boards=%d" % boards.size())
	var station_pos := Vector3(float(station.get("x", anchor.x)), 0.0, float(station.get("z", anchor.z)))
	var marks_on := _near_marks(si.get("building_marks", []), station_pos, 160.0)
	_check(int(si.get("building_tris", 0)) > 0, "scenery buildings are drawn while the plugin is on", "building_tris=%d" % int(si.get("building_tris", 0)))
	print("[STATION_PROOF] ON: buildings_skipped_station=%d near_building_marks=%d station_boards=%d building_tris=%d" % [skipped_on, marks_on, int(world.stats().get("station_boards", 0)), int(si.get("building_tris", 0))])

	# ---- frames: overhead, platform 2, entrance front, frontage, island, bridge ----
	var X := lateral
	var Z := tangent
	var U := Vector3.UP
	var O: Vector3 = node.position
	await _view(host, "04_online_plugin_overhead.png", O + U * 40.0 + X * 24.0 - Z * 88.0, O + U * 2.0 + X * 2.0 - Z * 28.0, 62.0)
	await _view(host, "05_online_plugin_platform.png", O + U * 2.2 - X * 4.2 - Z * 48.0, O + U * 3.2 + X * 6.0 - Z * 8.0, 68.0)
	await _view(host, "06_online_plugin_entrance.png", O + U * 3.4 + X * 52.0 - Z * 30.0, O + U * 5.0 + X * 33.0 - Z * 22.0, 62.0)
	await _view(host, "07_online_plugin_frontage.png", O + U * 4.2 + X * 47.0 - Z * 66.0, O + U * 4.6 + X * 34.0 - Z * 31.0, 60.0)
	await _view(host, "08_online_plugin_island.png", O + U * 2.2 - X * 14.0 - Z * 36.0, O + U * 3.0 - X * 19.0 - Z * 8.0, 68.0)
	await _view(host, "09_online_plugin_bridge.png", O + U * 2.4 - X * 3.6 - Z * 38.0, O + U * 5.2 - X * 12.0 - Z * 19.0, 64.0)

	# ---- switch the plugin off through the Stations tab, then rebuild the route ----
	host._stop_drive()
	await host._frames(3)
	await _open_stations_tab(host, menu, m, false)
	await _wait_refresh(host, sstore, 60.0)
	tab = menu._station_tab
	var i_off: int = _card_scroll_to(tab, PLUGIN_ID)
	await host._frames(3)
	var b_off: Rect2 = tab.button_rect_for(i_off, "toggle")
	_check(b_off.size.x > 0.0, "Switch off button shown for the enabled plugin")
	tab.handle_click(b_off.get_center())
	await host._frames(4)
	_check(not sstore.is_enabled(PLUGIN_ID), "Switch off button disabled the plugin", str(sstore.status_message))
	_check(sstore.replace_station_names().is_empty(), "no station replacement is passed to the world when switched off")
	_check(not sstore.catalog_entry(TEST_PLUGIN_ID).is_empty(), "stirling-test stays in the catalog after installing stirling")
	await _shot(host, "10_online_switched_off.png")
	await _close_options_by_click(host, menu)
	await host._frames(3)

	if not await _prepare_plan(host, m):
		_fail("no map plan with plugin off (state=%s error='%s')" % [str(m._preview_state), str(m._preview_error)])
		host.get_tree().quit(1)
		return
	if not await _start_route(host, m):
		_fail("no driving session with plugin off (note='%s')" % str(host._load_note))
		host.get_tree().quit(1)
		return
	host._freeze()
	await host._frames(3)
	session = host.session
	world = host.world
	path = host.path
	_hide_train(host, session)
	station = _find_station(world, TEST_STATION)
	var station_pos2 := Vector3(float(station.get("x", 0.0)), 0.0, float(station.get("z", 0.0)))
	tr_res = StationPlugin.placement_transform(sstore.local_plugins.get(PLUGIN_ID, {}), station)
	tr = tr_res["transform"]
	anchor = tr_res["anchor"]
	tangent = tr_res["tangent"]
	lateral = tr_res["lateral"]
	var nodes_off: Array = host.get_tree().get_nodes_in_group("station_plugins")
	_check(nodes_off.size() == 0, "no plugin model node drawn when the plugin is off", "count=%d" % nodes_off.size())
	var first_s2: float = float(world.route_first_s())
	var ps2: float = host._path_s_near(anchor.x, anchor.z)
	var s_target2: float = clampf(ps2, 60.0, path.length - 60.0)
	await _stream_to(host, world, session, s_target2)
	await host._frames(3)
	var si2: Dictionary = world.scenery_info()
	var skipped_off := int(si2.get("buildings_skipped_station", 0))
	_check(skipped_off == 0, "normal OSM station building is kept when the plugin is off", "buildings_skipped_station=%d" % skipped_off)
	var marks_off := _near_marks(si2.get("building_marks", []), station_pos2, 160.0)
	_check(marks_off == marks_on, "normal buildings near Stirling match the normal game when the plugin is off", "near_marks on=%d off=%d" % [marks_on, marks_off])
	var placed_on := int(si.get("buildings_placed", 0))
	var placed_off := int(si2.get("buildings_placed", 0))
	_check(placed_off == placed_on, "normal OSM building count is unchanged when the plugin is off", "placed on=%d off=%d" % [placed_on, placed_off])
	var base_skips_on := 0
	var base_skips_off := 0
	for k in ["buildings_skipped_bounds", "buildings_skipped_track", "buildings_skipped_road", "buildings_skipped_platform", "buildings_skipped_water", "buildings_skipped_broken"]:
		base_skips_on += int(si.get(k, 0))
		base_skips_off += int(si2.get(k, 0))
	_check(base_skips_off == base_skips_on + 1, "normal station building is handled by the normal skip rules when the plugin is off", "normal_skips on=%d off=%d" % [base_skips_on, base_skips_off])
	_check(int(si2.get("building_tris", 0)) > 0, "normal scenery buildings are drawn when the plugin is off", "building_tris=%d" % int(si2.get("building_tris", 0)))
	var boards2: Array = world.lineside_info().get("boards", [])
	var has_board2 := false
	for b in boards2:
		if b is Dictionary and StationPlugin.normalize_station_name(str(b.get("name", ""))) == "stirling":
			has_board2 = true
	_check(has_board2, "station name board is still drawn when the plugin is off", "boards=%d" % boards2.size())
	_check(not sstore.local_plugins.is_empty(), "plugin files stay installed while switched off", "installed=%d" % sstore.local_plugins.size())
	print("[STATION_PROOF] OFF: buildings_skipped_station=%d near_building_marks=%d station_boards=%d building_tris=%d" % [skipped_off, marks_off, int(world.stats().get("station_boards", 0)), int(si2.get("building_tris", 0))])
	var centre2: Vector3 = tr.origin
	await _view(host, "11_online_normal_overhead.png", centre2 + U * 24.0 - lateral * 30.0 + tangent * 14.0, centre2 + U * 2.2, 50.0)
	await _view(host, "12_online_normal_platform.png", centre2 + U * 3.4 - lateral * 21.0 - tangent * 8.0, centre2 + U * 2.3, 55.0)

	host._stop_drive()
	if host._menu_layer != null:
		host._menu_layer.visible = true
	print("[STATION_PROOF] RAM end %s static_mb=%.1f" % [_rss_text(), OS.get_static_memory_usage() / 1048576.0])
	if not failed:
		print("[STATION_PROOF] RESULT PASS checks=%d frames=%d" % [checks, shots])
		host.get_tree().quit(0)
	else:
		print("[STATION_PROOF] RESULT FAIL checks=%d frames=%d" % [checks, shots])
		host.get_tree().quit(1)
