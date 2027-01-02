extends Node
## Draws the edited tiles active for the loaded world and tells the world core
## which generated layers to skip. A tile with a station entry sits where the
## map data places that station (the anchor found for the route) and keeps the
## station plugin's platform placement rule (by station name and platform, no
## typed coordinates), so it lands in the chunk near that station and not at
## the route start, whatever the route start and direction. Other tiles sit at
## their world_position. A station entry uses the existing station plugin
## format and placement rule.
##
## Layer bit masks in the world core:
##   1 ground:        generated ground and ground shell
##   2 buildings:     generated scenery buildings, walls/barriers and structures
##   4 roads:         generated roads, ramps, decks and scenery roads
##   8 track_detail:  generated rails, ballast, sleepers, steel, buffers,
##                    platforms, safety lines, footbridges and subways
## Layers without an entry in the tile keep their generated content.

const TilePlugin = preload("res://tiles/tile_plugin.gd")
const StationPlugin = preload("res://station_plugins/station_plugin.gd")

const KIND_MASK := {"ground": 1, "buildings": 2, "roads": 4, "track_detail": 8}

var world: Node3D = null
var store = null
var station_store = null
var applied_masks: Dictionary = {}   # tile index -> mask
var station_nodes: Dictionary = {}   # key -> Node3D
var tile_roots: Dictionary = {}      # key -> Node3D
var yielded_station_count := 0
var _logged: Dictionary = {}
var _seen_change := -1
var _t := 0.0


func setup(p_world: Node3D, p_store, p_station_store) -> void:
	_clear_nodes()
	_logged.clear()
	applied_masks.clear()
	yielded_station_count = 0
	_seen_change = -1
	world = p_world
	store = p_store
	station_store = p_station_store
	update_now()


func detach() -> void:
	if world != null and is_instance_valid(world):
		for k in applied_masks.keys():
			if world.has_method("set_tile_override"):
				world.set_tile_override(int(k), 0)
	_clear_nodes()
	applied_masks.clear()
	_logged.clear()
	yielded_station_count = 0
	_seen_change = -1
	world = null
	store = null
	station_store = null


func _clear_nodes() -> void:
	for k in tile_roots.keys():
		var n = tile_roots[k]
		if n != null and is_instance_valid(n):
			n.queue_free()
	tile_roots.clear()
	station_nodes.clear()


func _process(delta: float) -> void:
	_t += delta
	if _t < 0.25:
		return
	_t = 0.0
	update_now()


func update_now() -> void:
	if world == null or store == null or not is_instance_valid(world):
		return
	if int(store.change_counter) == _seen_change:
		return
	_seen_change = int(store.change_counter)
	_clear_nodes()
	for a in store.active:
		_spawn_tile(a)
	_apply_masks()


func _apply_masks() -> void:
	var want: Dictionary = {}
	for a in store.active:
		var k := int(a.get("index_k", -1))
		if k < 0:
			continue
		var mask := 0
		for ent in a["tile"].get("entries", []):
			var bit := int(KIND_MASK.get(str(ent.get("kind", "")), 0))
			mask |= bit
		if mask != 0:
			want[k] = int(want.get(k, 0)) | mask
	for k in applied_masks.keys():
		if not want.has(int(k)):
			world.set_tile_override(int(k), 0)
			applied_masks.erase(int(k))
	for k in want.keys():
		if int(applied_masks.get(int(k), -1)) != int(want[k]):
			world.set_tile_override(int(k), int(want[k]))
			applied_masks[int(k)] = int(want[k])
			print("[tiles] stream tile %d override mask=%d" % [int(k), int(want[k])])


static func _tile_key(a: Dictionary) -> String:
	return "%s|%s|k%d" % [str(a.get("id", "")), str(a.get("version", "")), int(a.get("index_k", 0))]


static func _count_triangles(node: Node) -> int:
	var n := 0
	if node is MeshInstance3D:
		var mi := node as MeshInstance3D
		if mi.mesh != null:
			n += mi.mesh.get_faces().size() / 3
	for c in node.get_children():
		n += _count_triangles(c)
	return n


func _find_station(name: String) -> Dictionary:
	if world.has_method("stations_snapshot"):
		var want := StationPlugin.normalize_station_name(name)
		for st in world.stations_snapshot():
			if st is Dictionary and StationPlugin.normalize_station_name(str(st.get("name", ""))) == want:
				return st
		return {}
	var info: Dictionary = world.lineside_info()
	var want2 := StationPlugin.normalize_station_name(name)
	for st in info.get("stations", []):
		if st is Dictionary and StationPlugin.normalize_station_name(str(st.get("name", ""))) == want2:
			return st
	return {}


func _player_plugin_covers(norm: String) -> bool:
	if station_store == null:
		return false
	for p in station_store.enabled_plugins():
		for sn in p.get("stations", []):
			if StationPlugin.normalize_station_name(str(sn)) == norm:
				return true
	return false


func _spawn_tile(a: Dictionary) -> void:
	# A pending tile has no anchor yet: draw nothing and set no mask until its
	# station map data loads and the tile anchor is known.
	if bool(a.get("anchor_pending", false)) or int(a.get("index_k", -1)) < 0:
		return
	var tile: Dictionary = a["tile"]
	var id := str(tile.get("id", a.get("id", "")))
	var tkey := _tile_key(a)
	var wp: Dictionary = tile.get("world_position", {})
	var pos := Vector3(float(wp.get("x", 0.0)), float(wp.get("y", 0.0)), float(wp.get("z", 0.0)))
	var anchor: Variant = a.get("anchor", null)
	if anchor is Vector3:
		pos = anchor
	var root := Node3D.new()
	root.name = ("TileContent_%s" % id).validate_node_name()
	root.position = pos
	root.set_meta("tile_id", id)
	root.set_meta("tile_version", str(tile.get("version", "")))
	root.set_meta("tile_index", int(a.get("index_k", -1)))
	root.set_meta("tile_world_position", pos)
	world.add_child(root)
	tile_roots[tkey] = root
	for entv in tile.get("entries", []):
		var ent: Dictionary = entv
		var kind := str(ent.get("kind", ""))
		if kind == "station":
			_spawn_station(a, ent, root, pos, tkey)
		else:
			var model := StationPlugin.load_model(str(ent.get("path", "")))
			if model == null:
				print("[tiles] cannot load %s entry of tile '%s'" % [kind, id])
				continue
			var eroot := Node3D.new()
			eroot.name = ("Tile_%s_%s" % [id, kind]).validate_node_name()
			eroot.position = pos
			eroot.add_child(model)
			var tris := _count_triangles(model)
			eroot.set_meta("tile_id", id)
			eroot.set_meta("tile_version", str(tile.get("version", "")))
			eroot.set_meta("tile_index", int(a.get("index_k", -1)))
			eroot.set_meta("tile_kind", kind)
			eroot.set_meta("model_triangles", tris)
			eroot.add_to_group("tile_content")
			world.add_child(eroot)
			print("[tiles] placed '%s' entry of tile '%s' at (%.2f, %.2f, %.2f), triangles=%d" % [kind, id, pos.x, pos.y, pos.z, tris])


func _spawn_station(a: Dictionary, ent: Dictionary, tile_root: Node3D, pos: Vector3, tkey: String) -> void:
	var tile: Dictionary = a["tile"]
	var id := str(tile.get("id", ""))
	var version := str(tile.get("version", ""))
	var plugin: Dictionary = ent.get("plugin", {})
	if plugin.is_empty():
		return
	if not bool(plugin.get("game_compatible", false)):
		var lk := tkey + "|compat"
		if not _logged.has(lk):
			_logged[lk] = true
			print("[tiles] station plugin in tile '%s' is not compatible: %s" % [id, str(plugin.get("compatible_note", ""))])
		return
	for sn in plugin.get("stations", []):
		var norm := StationPlugin.normalize_station_name(str(sn))
		if norm == "":
			continue
		if _player_plugin_covers(norm):
			yielded_station_count += 1
			var yk := tkey + "|yield|" + norm
			if not _logged.has(yk):
				_logged[yk] = true
				print("[tiles] station '%s' in tile '%s' yields to the player's enabled station plugin" % [norm, id])
			continue
		var st := _find_station(str(sn))
		if st.is_empty():
			continue
		var tr_res: Dictionary = StationPlugin.placement_transform(plugin, st)
		if not bool(tr_res.get("ok", false)):
			var fk := tkey + "|place|" + norm
			if not _logged.has(fk):
				_logged[fk] = true
				print("[tiles] cannot place tile station '%s' at '%s': %s" % [str(plugin.get("id", "")), str(st.get("name", "")), str(tr_res.get("error", ""))])
			continue
		var skey := "%s|station|%s" % [tkey, norm]
		if station_nodes.has(skey):
			continue
		var model := StationPlugin.load_model(str(plugin.get("model_path", "")))
		if model == null:
			print("[tiles] cannot load the station model of tile '%s'" % id)
			continue
		var root := Node3D.new()
		root.name = ("TileStation_%s_%s" % [id, norm.replace(" ", "_")]).validate_node_name()
		root.transform = tr_res["transform"]
		root.add_child(model)
		var tris := _count_triangles(model)
		root.set_meta("tile_id", id)
		root.set_meta("tile_version", version)
		root.set_meta("tile_index", int(a.get("index_k", -1)))
		root.set_meta("tile_world_position", pos)
		root.set_meta("station_plugin_id", str(plugin.get("id", "")))
		root.set_meta("station_plugin_name", str(plugin.get("name", "")))
		root.set_meta("station_plugin_version", str(plugin.get("version", "")))
		root.set_meta("station_name", str(st.get("name", "")))
		root.set_meta("platform_index", int(tr_res["platform_index"]))
		root.set_meta("model_triangles", tris)
		root.set_meta("tile_station_source", "tile")
		root.add_to_group("tile_content")
		root.add_to_group("tile_stations")
		world.add_child(root)
		station_nodes[skey] = root
		print("[tiles] placed station '%s' from tile '%s' v%s at platform %d: pos=(%.2f, %.2f, %.2f) rotation_y=%.1f deg, triangles=%d" % [
			str(st.get("name", "")), id, version, int(tr_res["platform_index"]),
			root.position.x, root.position.y, root.position.z, rad_to_deg(root.rotation.y), tris])
