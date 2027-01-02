extends Node
## Draws enabled station plugin models at the stations they cover in the loaded
## world. It uses only the station data the world core builds from the map
## (station name, platform anchors, track direction); no coordinates are typed
## in by hand. When a plugin is switched off, or no plugin matches, nothing is
## added and the game draws the station the normal way.

const StationPlugin = preload("res://station_plugins/station_plugin.gd")

var world: Node3D = null
var store = null
var _nodes: Dictionary = {}      # key -> Node3D child of world
var _logged: Dictionary = {}     # key -> true (one log line per problem)
var _t := 0.0


func setup(p_world: Node3D, p_store) -> void:
	_nodes.clear()
	_logged.clear()
	world = p_world
	store = p_store
	update_now()


func detach() -> void:
	_nodes.clear()
	_logged.clear()
	world = null


func _process(delta: float) -> void:
	_t += delta
	if _t < 0.5:
		return
	_t = 0.0
	update_now()


static func _station_key(plugin_id: String, station: Dictionary) -> String:
	var sx := int(round(float(station.get("x", 0.0))))
	var sz := int(round(float(station.get("z", 0.0))))
	return "%s|%s|%d,%d" % [plugin_id, StationPlugin.normalize_station_name(str(station.get("name", ""))), sx, sz]


func update_now() -> void:
	if world == null or store == null or not is_instance_valid(world):
		return
	var info: Dictionary = world.lineside_info()
	var stations: Array = info.get("stations", [])
	var by_station: Dictionary = {}
	for p in store.enabled_plugins():
		for sn in p.get("stations", []):
			var key := StationPlugin.normalize_station_name(str(sn))
			if key != "" and not by_station.has(key):
				by_station[key] = p
	var desired: Dictionary = {}
	for si in range(stations.size()):
		var stv = stations[si]
		if not (stv is Dictionary):
			continue
		var st: Dictionary = stv
		var norm := StationPlugin.normalize_station_name(str(st.get("name", "")))
		if not by_station.has(norm):
			continue
		var plugin: Dictionary = by_station[norm]
		var key2 := _station_key(str(plugin["id"]), st)
		desired[key2] = true
		if _nodes.has(key2) and is_instance_valid(_nodes[key2]):
			continue
		_spawn(plugin, st, key2, norm, si)
	for k in _nodes.keys():
		if not desired.has(str(k)):
			var n = _nodes[k]
			if n != null and is_instance_valid(n):
				n.queue_free()
			_nodes.erase(k)
			print("[stations] removed plugin model %s" % str(k))


func _spawn(plugin: Dictionary, st: Dictionary, key: String, norm: String, station_index: int = -1) -> void:
	if _logged.has(key):
		return
	var tr_res: Dictionary = StationPlugin.placement_transform(plugin, st)
	if not bool(tr_res.get("ok", false)):
		_logged[key] = true
		print("[stations] cannot place plugin '%s' at station '%s': %s" % [str(plugin.get("id", "")), str(st.get("name", "")), str(tr_res.get("error", ""))])
		return
	var model := StationPlugin.load_model(str(plugin.get("model_path", "")))
	if model == null:
		_logged[key] = true
		print("[stations] cannot load the model of plugin '%s': %s" % [str(plugin.get("id", "")), str(plugin.get("model_path", ""))])
		return
	var root := Node3D.new()
	root.name = ("StationPlugin_%s" % str(plugin.get("id", "plugin"))).validate_node_name()
	root.transform = tr_res["transform"]
	root.add_child(model)
	var tris_raw := _count_triangles(model)
	# Curved placement: when follow_track is on, bend the placed model along
	# the platform carrier track curve over its whole length.
	var curved := false
	var rule: Dictionary = plugin.get("placement", {})
	if bool(rule.get("follow_track", true)) and station_index >= 0 and world.has_method("station_curve"):
		var cv: Dictionary = world.station_curve(station_index, int(tr_res["platform_index"]))
		if bool(cv.get("ok", false)):
			curved = StationPlugin.bend_model(root, model, tr_res, cv) > 0
	root.set_meta("follow_curve", curved)
	var tris := _count_triangles(model)
	root.set_meta("station_plugin_id", str(plugin["id"]))
	root.set_meta("station_plugin_name", str(plugin.get("name", "")))
	root.set_meta("station_plugin_version", str(plugin.get("version", "")))
	root.set_meta("station_name", str(st.get("name", "")))
	root.set_meta("platform_index", int(tr_res["platform_index"]))
	root.set_meta("model_triangles_raw", tris_raw)
	root.set_meta("model_triangles", tris)
	root.add_to_group("station_plugins")
	world.add_child(root)
	_nodes[key] = root
	print("[stations] placed plugin '%s' v%s at station '%s' (platform %d): pos=(%.2f, %.2f, %.2f) rotation_y=%.1f deg, curve=%s, model triangles=%d (raw %d)" % [
		str(plugin["id"]), str(plugin.get("version", "")), str(st.get("name", "")),
		int(tr_res["platform_index"]), root.position.x, root.position.y, root.position.z,
		rad_to_deg(root.rotation.y), str(curved), tris, tris_raw])


static func _count_triangles(node: Node) -> int:
	var n := 0
	if node is MeshInstance3D:
		var mi := node as MeshInstance3D
		if mi.mesh != null:
			n += mi.mesh.get_faces().size() / 3
	for c in node.get_children():
		n += _count_triangles(c)
	return n


func placed_count() -> int:
	return _nodes.size()
