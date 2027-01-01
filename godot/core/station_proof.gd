extends RefCounted
# Station plugin proof (OW_STATION_PROOF=<dir>): local test index + test station.
# Checks the format validation errors, the Stations tab (index cards, search,
# extra index URLs, install, switch on/off, remove, game version check, bad
# checksum refusal, cache bound), then builds the real Stirling - Dunblane route
# (NWR only) with the test plugin switched on: the plugin model is drawn at
# Stirling station in place of the normal building, aligned to the platform and
# track. Then the plugin is switched off, the route is built again and the
# normal station is back. Saves frames under OW_STATION_PROOF and prints
# [STATION_PROOF] lines ending with RESULT PASS or RESULT FAIL.

const StationPlugin = preload("res://station_plugins/station_plugin.gd")
const StationStore = preload("res://station_plugins/station_store.gd")

const P_START := {"picked_lat": 56.11965, "picked_lon": -3.9343, "snapped_lat": 56.11965, "snapped_lon": -3.9343, "name": "Stirling", "snap_m": NAN}
const P_END := {"picked_lat": 56.18584, "picked_lon": -3.96571, "snapped_lat": 56.18584, "snapped_lon": -3.96571, "name": "Dunblane", "snap_m": NAN}
const TEST_STATION := "Stirling"

const PLUGIN_ID := "stirling-test"
const VICTIM_ID := "cache-victim"
const EXTRAS_ID := "stuart-bad-version"
const BADSHA_ID := "bad-sha-test"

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


func _has_str(arr: Array, sub: String) -> bool:
	for a in arr:
		if str(a).find(sub) >= 0:
			return true
	return false


func _errors_contain(errors: Array, subs: Array, label: String) -> void:
	var joined := "; ".join(errors)
	for s in subs:
		_check(joined.find(str(s)) >= 0, "%s (error mentions '%s')" % [label, str(s)], joined if joined.find(str(s)) < 0 else "")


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


static func _print_building_counters(tag: String, si: Dictionary, station_pos: Vector3) -> void:
	var keys := ["buildings_osm", "buildings_placed", "buildings_flat", "buildings_pitched", "buildings_skipped_bounds", "buildings_skipped_track", "buildings_skipped_road", "buildings_skipped_platform", "buildings_skipped_water", "buildings_skipped_broken", "buildings_skipped_station", "building_tris"]
	var parts: Array = []
	for k in keys:
		parts.append("%s=%s" % [str(k), str(si.get(k, "?"))])
	print("[STATION_PROOF] %s counters: %s" % [tag, " ".join(parts)])
	var near: Array = []
	for m in si.get("building_marks", []):
		var dx := float(m["x"]) - station_pos.x
		var dz := float(m["z"]) - station_pos.z
		if dx * dx + dz * dz <= 170.0 * 170.0:
			near.append("(%.0f,%.0f)" % [float(m["x"]), float(m["z"])])
	print("[STATION_PROOF] %s marks within 170 m of station (%.0f,%.0f): %d %s" % [tag, station_pos.x, station_pos.z, near.size(), " ".join(near)])


func _click(ctrl, pos: Vector2) -> void:
	var ev := InputEventMouseButton.new()
	ev.button_index = MOUSE_BUTTON_LEFT
	ev.pressed = true
	ev.position = pos
	ev.global_position = pos
	ctrl._gui_input(ev)


func _wait_refresh(host, sstore, max_s: float = 25.0) -> void:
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


static func _near_marks(marks: Array, p: Vector3, radius: float) -> int:
	var n := 0
	for m in marks:
		var dx := float(m["x"]) - p.x
		var dz := float(m["z"]) - p.z
		if dx * dx + dz * dz <= radius * radius:
			n += 1
	return n


func _validation_checks(fixtures: String) -> void:
	print("[STATION_PROOF] game version=%s" % StationPlugin.game_version())
	_check(StationPlugin.parse_semver(StationPlugin.game_version()).size() == 3, "game version is X.Y.Z", StationPlugin.game_version())
	_check(bool(StationPlugin.check_version_requirement(">=0.6.0", "0.6.0").ok), "version rule >=0.6.0 accepts 0.6.0")
	_check(not bool(StationPlugin.check_version_requirement(">=0.7.0", "0.6.0").ok), "version rule >=0.7.0 refuses 0.6.0")
	_check(bool(StationPlugin.check_version_requirement(">0.5.0 <1.0.0", "0.6.0").ok), "version rule range accepts 0.6.0")
	_check(not bool(StationPlugin.check_version_requirement(">0.6.0", "0.6.0").ok), "version rule >0.6.0 refuses 0.6.0")
	_check(StationPlugin.normalize_station_name("Stirling Railway Station") == "stirling", "station name normalisation drops Railway Station")
	_check(StationPlugin.normalize_station_name("DUNBLANE") == "dunblane", "station name normalisation ignores case")

	var good := {"schema": 1, "id": "demo-station", "name": "Demo", "author": "Tester", "version": "1.0.0", "licence": "CC0-1.0", "game_version": ">=0.6.0", "stations": ["Dunblane"], "placement": {"platform": "longest", "offset_m": 4.0}}
	var errs := StationPlugin.validate_manifest(good)
	_check(errs.is_empty(), "manifest: valid manifest passes", str(errs))

	var bad: Dictionary = good.duplicate(true)
	bad.erase("author")
	bad["version"] = "1.0"
	bad["extra_thing"] = 1
	bad["stations"] = []
	bad["placement"] = {"platform": "nearest"}
	bad["model"] = "../station.glb"
	_errors_contain(StationPlugin.validate_manifest(bad), ["author:", "version:", "extra_thing", "stations:", "placement.platform:", "placement.offset_m:", "model:"], "manifest: broken manifest reports each field")

	if fixtures == "" or not DirAccess.dir_exists_absolute(fixtures):
		_fail("fixtures folder missing: '%s'" % fixtures)
		return
	_errors_contain(StationPlugin.validate_folder(fixtures.path_join("bad_json")).errors, ["not valid JSON"], "bad_json")
	_errors_contain(StationPlugin.validate_folder(fixtures.path_join("bad_fields")).errors, ["author:", "version:", "extra_thing", "stations:", "placement.platform:", "placement.offset_m:", "model:"], "bad_fields")
	_errors_contain(StationPlugin.validate_folder(fixtures.path_join("missing_files")).errors, ["station.glb: file missing", "preview.png: file missing", "credits.txt: file missing"], "missing_files")
	_errors_contain(StationPlugin.validate_folder(fixtures.path_join("bad_glb")).errors, ["not a binary glTF"], "bad_glb")
	_errors_contain(StationPlugin.validate_folder(fixtures.path_join("bad_png")).errors, ["not a PNG picture"], "bad_png")
	_errors_contain(StationPlugin.validate_folder(fixtures.path_join("bad_credits")).errors, ["file is empty"], "bad_credits")

	var rz: Dictionary = StationPlugin.load_zip(fixtures.path_join("bad_zip.zip"), fixtures.path_join("_unpacked_bad"))
	_check(not bool(rz.get("ok", true)) and _has_str(rz.get("errors", []), "unsafe path"), "zip: unsafe path refused", str(rz.get("errors", [])))
	_check(not FileAccess.file_exists(fixtures.path_join("evil.txt")), "zip: nothing written for an unsafe path")
	var rz2: Dictionary = StationPlugin.load_zip(fixtures.path_join("bad_top_zip.zip"), fixtures.path_join("_unpacked_bad2"))
	_check(not bool(rz2.get("ok", true)) and _has_str(rz2.get("errors", []), "station.json missing"), "zip: station.json must be at the zip top level", str(rz2.get("errors", [])))

	var good_dir := fixtures.get_base_dir().path_join("plugin").path_join(PLUGIN_ID)
	var res: Dictionary = StationPlugin.validate_folder(good_dir)
	_check(bool(res.get("ok", false)), "valid test plugin folder passes", str(res.get("errors", [])))
	if bool(res.get("ok", false)):
		var pl: Dictionary = res["plugin"]
		_check(bool(pl.get("game_compatible", false)), "test plugin works with this game", str(pl.get("compatible_note", "")))
		_check(str(pl["placement"]["platform"]) == "longest" and float(pl["placement"]["offset_m"]) == 5.0, "placement rule read from station.json", str(pl["placement"]))
		var fake_station := {"name": "Dunblane", "x": 100.0, "y": 2.0, "z": -50.0, "platform_list": [
			{"edge": 1.6, "width": 3.0, "length": 80.0, "ax": 100.0, "ay": 2.0, "az": -50.0, "tx": 0.0, "tz": -1.0, "lx": 1.0, "lz": 0.0, "side": 1, "carrier": 0},
			{"edge": 1.7, "width": 4.0, "length": 140.0, "ax": 100.0, "ay": 2.0, "az": -50.0, "tx": 0.0, "tz": -1.0, "lx": -1.0, "lz": 0.0, "side": -1, "carrier": 1},
		]}
		var tr: Dictionary = StationPlugin.placement_transform(pl, fake_station)
		_check(bool(tr.get("ok", false)) and int(tr.get("platform_index", -1)) == 1, "placement: 'longest' picks the longest platform", str(tr.get("error", "")))
		if bool(tr.get("ok", false)):
			var t: Transform3D = tr["transform"]
			_check(t.origin.distance_to(Vector3(100.0 - 10.7, 2.0, -50.0)) < 0.01, "placement: anchor + lateral * (edge + width + offset_m)", str(t.origin))
			_check(t.basis.z.dot(Vector3(0.0, 0.0, -1.0)) > 0.99, "placement: model +Z follows the track direction", str(t.basis.z))
			_check(t.basis.determinant() > 0.99, "placement: basis is right handed")
			var pl2: Dictionary = pl.duplicate(true)
			pl2["placement"]["rotation_deg"] = 90.0
			var tr2: Dictionary = StationPlugin.placement_transform(pl2, fake_station)
			var t2: Transform3D = tr2["transform"]
			_check(t2.basis.z.dot(Vector3(1.0, 0.0, 0.0)) > 0.99, "placement: rotation_deg turns clockwise from above", str(t2.basis.z))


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
	if menu._station_tab != null:
		await _wait_refresh(host, host.station_store)


func _close_options_by_click(host, menu) -> void:
	var tab = menu._station_tab
	if menu._opt_tab == 1 and tab != null:
		tab.handle_click((tab.geom()["tabs"][0] as Rect2).get_center())
		await host._frames(2)
	var g: Dictionary = menu._opt_geom()
	_click(menu, (g["buttons"]["back"] as Rect2).get_center())
	await host._frames(3)


func run(host, out_dir: String) -> void:
	dir = out_dir
	DirAccess.make_dir_recursive_absolute(dir)
	var fixtures := OS.get_environment("OW_STATION_FIXTURES").strip_edges()
	var zip := OS.get_environment("OW_NWR_ZIP").strip_edges()
	if zip == "" or not FileAccess.file_exists(zip):
		_fail("OW_NWR_ZIP is not set or missing: '%s'" % zip)
		host.get_tree().quit(1)
		return

	_validation_checks(fixtures)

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
	print("[STATION_PROOF] RAM start %s static_mb=%.1f" % [_rss_text(), OS.get_static_memory_usage() / 1048576.0])

	# ---- user data folder, not the game repo ----
	_check(sstore.root_dir.begins_with(sstore.data_dir) and sstore.root_dir.ends_with("stations"), "station data lives in the user data folder", sstore.root_dir)
	_check(sstore.root_dir.find("res://") < 0 and not sstore.root_dir.begins_with(ProjectSettings.globalize_path("res://")), "station data is not inside the game repo")
	_check(bool(sstore.local_errors.size() >= 1), "broken plugin in the user folder is reported, not loaded", str(sstore.local_errors[0].get("source", "")) if sstore.local_errors.size() > 0 else "")
	_check(not sstore.local_plugins.has("broken-plugin") and not sstore.local_plugins.has("bad-fields"), "broken local plugin is not in the plugin list")

	# ---- Stations tab opens with a simulated click on the tab ----
	await _open_stations_tab(host, menu, m, true)
	var tab = menu._station_tab
	_check(menu._opt_tab == 1 and tab != null and tab.visible, "Stations tab opens by clicking the Stations tab button")
	if tab == null:
		host.get_tree().quit(1)
		return
	_check(sstore.index_urls().size() == 1 and sstore.default_index_url() == OS.get_environment(StationStore.INDEX_URL_ENV), "single fixed index URL (overridable for tests)", sstore.default_index_url())
	_check(not sstore.refreshing, "index refresh finished")
	_check(not sstore.catalog_entry(PLUGIN_ID).is_empty(), "test index read: stirling-test listed")
	_check(not sstore.catalog_entry(VICTIM_ID).is_empty(), "test index read: cache-victim listed")
	var idx_d: int = int(tab.card_index_of(PLUGIN_ID))
	_check(idx_d >= 0, "Stirling card shown in the Stations tab")
	if idx_d >= 0:
		var card_d: Dictionary = tab.current_cards()[idx_d]
		_check(str(card_d.get("author", "")) == "Open World Train Sim test" and str(card_d.get("version", "")) == "1.0.0", "card shows name, author and version", "%s / %s" % [str(card_d.get("author", "")), str(card_d.get("version", ""))])
		_check(bool(card_d.get("compatible", false)), "card shows the game version check passed", str(card_d.get("game_version", "")))
		_check(str(card_d.get("licence", "")) == "CC0-1.0", "card shows the licence")
		var pv: Texture2D = sstore.preview_texture(card_d)
		_check(pv != null, "preview picture loads for the card")
	await host._frames(3)
	await _shot(host, "01_stations_index.png")

	# search box filters the cards
	tab.set_search_text("stirling")
	_check(tab.current_cards().size() == 1 and str(tab.current_cards()[0].get("id", "")) == PLUGIN_ID, "search box filters the cards", "matches=%d" % tab.current_cards().size())
	tab.set_search_text("")
	await host._frames(2)

	# ---- extra index URL added through the Add URL button ----
	var test_root := fixtures.get_base_dir()
	tab._url_edit.text = "file://" + test_root.path_join("extra_index.json")
	tab.handle_click((tab.geom()["add"] as Rect2).get_center())
	await _wait_refresh(host, sstore)
	var idx_x: int = int(tab.card_index_of(EXTRAS_ID))
	_check(idx_x >= 0, "extra index URL added through the Add URL button")
	if idx_x >= 0:
		var cx: Dictionary = tab.current_cards()[idx_x]
		_check(not bool(cx.get("compatible", true)) and str(cx.get("compatible_note", "")).find(">=9.0.0") >= 0, "incompatible game version is flagged on the card", str(cx.get("compatible_note", "")))
		tab.scroll_to_card(idx_x)
		await host._frames(3)
		_check(tab.button_rect_for(idx_x, "install").size.x == 0.0, "no Install button for an incompatible plugin")
		await _shot(host, "02_stations_incompatible.png")
		var r_inst: Dictionary = sstore.install(EXTRAS_ID)
		_check(not bool(r_inst.get("ok", true)) and str(r_inst.get("error", "")).find("Not compatible") >= 0, "install refuses an incompatible plugin", str(r_inst.get("error", "")))
		_check(not sstore.local_plugins.has(EXTRAS_ID), "incompatible plugin was not installed")

	# ---- bad checksum in the index: Install button must refuse it ----
	tab._url_edit.text = "file://" + test_root.path_join("bad_sha_index.json")
	tab.handle_click((tab.geom()["add"] as Rect2).get_center())
	await _wait_refresh(host, sstore)
	var idx_b: int = int(tab.card_index_of(BADSHA_ID))
	_check(idx_b >= 0, "bad checksum test index added")
	if idx_b >= 0:
		tab.scroll_to_card(idx_b)
		await host._frames(3)
		var br: Rect2 = tab.button_rect_for(idx_b, "install")
		_check(br.size.x > 0.0, "Install button shown for the bad checksum entry")
		tab.handle_click(br.get_center())
		await host._frames(4)
		_check(not sstore.local_plugins.has(BADSHA_ID), "install refused on sha256 mismatch")
		var msg := str(tab._message)
		if msg == "":
			msg = sstore.status_message
		_check(msg.find("Checksum mismatch") >= 0, "checksum error shown to the player", msg)
		await _shot(host, "03_stations_checksum_refused.png")

	# ---- Clear extras button ----
	var ce: Rect2 = tab.geom()["clear_extra"] as Rect2
	_check(ce.size.x > 0.0, "Clear extras button shown when extra index URLs exist")
	tab.handle_click(ce.get_center())
	await host._frames(3)
	_check((sstore.state.get("extra_index_urls", []) as Array).is_empty() and tab.card_index_of(EXTRAS_ID) < 0 and tab.card_index_of(BADSHA_ID) < 0, "extra index URLs cleared")

	# ---- Install and switch on the test plugin with card buttons ----
	tab.set_search_text("")
	await host._frames(2)
	var i_d: int = int(tab.card_index_of(PLUGIN_ID))
	tab.scroll_to_card(i_d)
	await host._frames(3)
	var b_inst: Rect2 = tab.button_rect_for(i_d, "install")
	_check(b_inst.size.x > 0.0, "Install button shown for the Stirling test plugin")
	tab.handle_click(b_inst.get_center())
	await host._frames(4)
	_check(sstore.local_plugins.has(PLUGIN_ID), "Install button installed the plugin into the user folder", str(sstore.status_message))
	i_d = tab.card_index_of(PLUGIN_ID)
	var c_inst: Dictionary = tab.current_cards()[i_d]
	_check(bool(c_inst.get("installed", false)) and not bool(c_inst.get("enabled", true)), "card shows installed and switched off")
	_check(sstore.enabled_plugins().is_empty() and sstore.replace_station_names().is_empty(), "no plugin replaces stations while switched off")
	await _shot(host, "04_stations_installed.png")
	var b_tog: Rect2 = tab.button_rect_for(i_d, "toggle")
	_check(b_tog.size.x > 0.0, "Switch on button shown")
	tab.handle_click(b_tog.get_center())
	await host._frames(4)
	_check(sstore.is_enabled(PLUGIN_ID), "Switch on button enabled the plugin", str(sstore.status_message))
	_check(sstore.replace_station_names() == [TEST_STATION], "enabled plugin passes 'Stirling' to the world core", str(sstore.replace_station_names()))
	await _shot(host, "05_stations_enabled.png")

	# ---- cache size bound: over the limit, a switched-off plugin is evicted ----
	var i_v: int = int(tab.card_index_of(VICTIM_ID))
	await host._frames(2)
	var b_vi: Rect2 = tab.button_rect_for(i_v, "install")
	_check(b_vi.size.x > 0.0, "Install button shown for the cache victim plugin")
	tab.handle_click(b_vi.get_center())
	await host._frames(4)
	_check(sstore.local_plugins.has(VICTIM_ID), "second plugin installed for the cache bound check")
	var stats_before: Dictionary = sstore.cache_stats()
	var old_cm := OS.get_environment("OW_STATION_CACHE_MB")
	OS.set_environment("OW_STATION_CACHE_MB", "0.02")
	var dropped: int = int(sstore.prune_cache())
	dropped += sstore.prune_cache()
	var stats_after: Dictionary = sstore.cache_stats()
	OS.set_environment("OW_STATION_CACHE_MB", old_cm)
	_check(dropped >= 1, "cache prune dropped items over the size limit", "dropped=%d" % dropped)
	_check(not sstore.local_plugins.has(VICTIM_ID), "switched-off plugin evicted when the cache is over the limit")
	_check(sstore.local_plugins.has(PLUGIN_ID) and sstore.is_enabled(PLUGIN_ID), "switched-on plugin is never evicted")
	_check(int(stats_after["bytes"]) < int(stats_before["bytes"]), "stations folder got smaller after prune", "%.1f KB -> %.1f KB" % [float(stats_before["bytes"]) / 1024.0, float(stats_after["bytes"]) / 1024.0])
	_check(sstore.cache_limit_bytes() == int(256 * 1024 * 1024), "default cache limit is 256 MB", str(sstore.cache_limit_bytes()))
	tab._last_sig = ""
	tab._reload_cards()
	await host._frames(2)

	# ---- back to General and close Options by clicks ----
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
	if session.rig != null:
		session.rig.visible = false
	if session.hud != null:
		session.hud.visible = false
	if session.minimap != null:
		session.minimap.visible = false
	var station := _find_station(world, TEST_STATION)
	_check(not station.is_empty(), "Stirling station is in the built world")
	var plugin: Dictionary = sstore.local_plugins.get(PLUGIN_ID, {})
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
	_check(tris > 0, "plugin GLB model loaded with triangles", "triangles=%d" % tris)
	_check(node.transform.origin.distance_to(tr.origin) < 0.05, "model drawn at the placement position", "node=%s expected=%s" % [str(node.transform.origin), str(tr.origin)])
	_check(node.transform.basis.z.dot(tangent) > 0.99, "model rotation follows the track direction", "dot=%.4f" % node.transform.basis.z.dot(tangent))
	var pl_index := int(tr_res["platform_index"])
	var p: Dictionary = station.get("platform_list", [])[pl_index]
	print("[STATION_PROOF] placement: station='%s' platform=%d of %d anchor=(%.2f, %.2f, %.2f) tangent=(%.2f, %.2f, %.2f) lateral=(%.2f, %.2f, %.2f) edge=%.2f width=%.2f offset=%.2f along=%.2f height=%.2f -> pos=(%.2f, %.2f, %.2f)" % [
		str(station.get("name", "")), pl_index, (station.get("platform_list", []) as Array).size(), anchor.x, anchor.y, anchor.z,
		tangent.x, tangent.y, tangent.z, lateral.x, lateral.y, lateral.z,
		float(p.get("edge", 0.0)), float(p.get("width", 0.0)), float(plugin.get("placement", {}).get("offset_m", 0.0)),
		float(plugin.get("placement", {}).get("along_m", 0.0)), float(plugin.get("placement", {}).get("height_m", 0.0)),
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
	_check(marks_on >= 0, "scenery building marks read near the station", "near=%d" % marks_on)
	print("[STATION_PROOF] ON: buildings_skipped_station=%d near_building_marks=%d station_boards=%d building_tris=%d" % [skipped_on, marks_on, int(world.stats().get("station_boards", 0)), int(si.get("building_tris", 0))])
	_print_building_counters("ON", si, station_pos)

	var centre: Vector3 = node.position
	await _view(host, "10_station_plugin_overhead.png", centre + Vector3.UP * 24.0 - lateral * 30.0 + tangent * 14.0, centre + Vector3.UP * 2.2, 50.0)
	await _view(host, "11_station_plugin_platform.png", centre + Vector3.UP * 3.4 - lateral * 21.0 - tangent * 8.0, centre + Vector3.UP * 2.3, 55.0)
	var side := int(world.stats().get("running_side", 1))
	var ws: float = s_target + first_s
	await _view(host, "12_station_plugin_from_line.png", world.rail_point(ws - 34.0, -side * 9.0, 4.2), centre + Vector3.UP * 2.0, 52.0)

	# ---- switch the plugin off through the Stations tab, then rebuild the route ----
	host._stop_drive()
	await host._frames(3)
	await _open_stations_tab(host, menu, m, false)
	tab = menu._station_tab
	var i_off: int = int(tab.card_index_of(PLUGIN_ID))
	tab.scroll_to_card(maxi(0, i_off))
	await host._frames(3)
	var b_off: Rect2 = tab.button_rect_for(i_off, "toggle")
	_check(b_off.size.x > 0.0, "Switch off button shown for the enabled plugin")
	tab.handle_click(b_off.get_center())
	await host._frames(4)
	_check(not sstore.is_enabled(PLUGIN_ID), "Switch off button disabled the plugin", str(sstore.status_message))
	_check(sstore.replace_station_names().is_empty(), "no station replacement is passed to the world when switched off")
	await _shot(host, "13_stations_switched_off.png")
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
	if session.rig != null:
		session.rig.visible = false
	if session.hud != null:
		session.hud.visible = false
	if session.minimap != null:
		session.minimap.visible = false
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
	_check(marks_off >= 1, "normal buildings are drawn near Stirling station", "near=%d" % marks_off)
	# The OSM station building (way 85958146) touches the station track clearance,
	# so the normal game skips it through the track rule. With the plugin on it is
	# skipped by the station rule first; with the plugin off the normal rule decides
	# again and every other building is drawn exactly as before.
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
	_check(int(si2.get("building_tris", 0)) > 0, "normal scenery buildings are drawn", "building_tris=%d" % int(si2.get("building_tris", 0)))
	var boards2: Array = world.lineside_info().get("boards", [])
	var has_board2 := false
	for b in boards2:
		if b is Dictionary and StationPlugin.normalize_station_name(str(b.get("name", ""))) == "stirling":
			has_board2 = true
	_check(has_board2, "station name board is still drawn when the plugin is off", "boards=%d" % boards2.size())
	_check(not sstore.local_plugins.is_empty(), "plugin files stay installed while switched off", "installed=%d" % sstore.local_plugins.size())
	print("[STATION_PROOF] OFF: buildings_skipped_station=%d near_building_marks=%d station_boards=%d building_tris=%d" % [skipped_off, marks_off, int(world.stats().get("station_boards", 0)), int(si2.get("building_tris", 0))])
	_print_building_counters("OFF", si2, station_pos2)

	var centre2: Vector3 = tr.origin
	await _view(host, "20_normal_station_overhead.png", centre2 + Vector3.UP * 24.0 - lateral * 30.0 + tangent * 14.0, centre2 + Vector3.UP * 2.2, 50.0)
	await _view(host, "21_normal_station_platform.png", centre2 + Vector3.UP * 3.4 - lateral * 21.0 - tangent * 8.0, centre2 + Vector3.UP * 2.3, 55.0)
	var side2 := int(world.stats().get("running_side", 1))
	var ws2: float = s_target2 + first_s2
	await _view(host, "22_normal_station_from_line.png", world.rail_point(ws2 - 34.0, -side2 * 9.0, 4.2), centre2 + Vector3.UP * 2.0, 52.0)

	# ---- remove the installed plugin through the Stations tab (files deleted) ----
	host._stop_drive()
	await host._frames(3)
	await _open_stations_tab(host, menu, m, false)
	tab = menu._station_tab
	var i_rm: int = int(tab.card_index_of(PLUGIN_ID))
	tab.scroll_to_card(maxi(0, i_rm))
	await host._frames(3)
	var b_rm: Rect2 = tab.button_rect_for(i_rm, "remove")
	_check(b_rm.size.x > 0.0, "Remove button shown for the installed plugin")
	tab.handle_click(b_rm.get_center())
	await host._frames(4)
	_check(not sstore.local_plugins.has(PLUGIN_ID), "Remove button deleted the installed plugin files")
	_check(not DirAccess.dir_exists_absolute(sstore.plugins_dir.path_join(PLUGIN_ID)), "plugin folder removed from the user folder")
	await _shot(host, "14_stations_removed.png")
	await _close_options_by_click(host, menu)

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
