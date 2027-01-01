extends RefCounted
# Start points and track sources for the start menu and the driving session.
#
# Open World mode only: every line is the real world, built from the cached
# OpenStreetMap corridor and Copernicus DEM heights by the world core (OWWorld
# on branch main-rc-cpp). There are no built-in demo routes and no offline
# fallback lines: if the world core or its cache is missing, build() returns
# an error note and the game says so.
#
# Hidden debug points: a scenario file with "debug": true (res://scenarios)
# is never listed in the menu. It can be started only when the environment
# variable OW_DEBUG_POINT names its area (or "all").

const TrainPath = preload("train_path.gd")
const TrainEnv = preload("train_env.gd")

# Real route start points, same data as the Rust launcher's shortcut pin.
const REAL_POINTS := [
	{
		"id": "stirling_dunblane",
		"name": "Stirling – Dunblane",
		"start_name": "Stirling",
		"end_name": "Dunblane",
		"description": "Real electrified standard gauge line in Scotland, about 10 km. Built from OpenStreetMap and Copernicus DEM; no route file is stored.",
		"kind": "world",
		"area": "stirling",
		"lat": 56.11965,
		"lon": -3.93430,
		"heading_deg": 345.0,
		"length_km": 10.0,
		"limit_kmh": 160.0,
		"real": true,
	},
]


# Every real scenario line in res://scenarios/*.json (dropped in by the world
# core, for example scenarios/stirling.json). `include_debug` adds the hidden
# debug scenarios; `only_debug` returns only those.
static func _scenario_points(include_debug: bool, only_debug: bool = false) -> Array:
	var out: Array = []
	var dir_path := "res://scenarios"
	if not DirAccess.dir_exists_absolute(dir_path):
		return out
	var d := DirAccess.open(dir_path)
	if d == null:
		return out
	for f in d.get_files():
		var fname := f
		if fname.ends_with(".import"):
			continue
		if not (fname.ends_with(".json") or fname.ends_with(".json.remap")):
			continue
		var path := dir_path + "/" + fname
		var text := FileAccess.get_file_as_string(path)
		var data = JSON.parse_string(text)
		if not (data is Dictionary):
			print("[scenarios] %s is empty, cut short or not a JSON object; skipped" % path)
			continue
		var area := str(data.get("area", fname.get_basename().get_basename()))
		if area == "" or area == "." or area == ".." or area.find("/") >= 0 or area.find("\\") >= 0:
			print("[scenarios] %s has an unsafe area name '%s'; skipped" % [path, area])
			continue
		var is_debug: bool = bool(data.get("debug", false))
		if only_debug and not is_debug:
			continue
		if not only_debug and not include_debug and is_debug:
			continue
		var opts: Dictionary = data.get("opts", {})
		var length_m: float = float(opts.get("back", 500.0)) + float(opts.get("ahead", 1000.0))
		var nice := area.capitalize()
		out.append({
			"id": "scenario_" + area,
			"name": nice,
			"start_name": nice,
			"end_name": "Route end",
			"description": "Real line around %s, built from OpenStreetMap and Copernicus DEM while you drive." % area.capitalize(),
			"kind": "world",
			"area": area,
			"lat": float(data.get("start_lat", 0.0)),
			"lon": float(data.get("start_lon", 0.0)),
			"heading_deg": float(data.get("heading_deg", 0.0)),
			"opts": opts,
			"length_km": length_m / 1000.0,
			"limit_kmh": 160.0,
			"real": true,
			"debug": is_debug,
		})
	return out


# Menu start points: real world lines only. Stirling – Dunblane first.
static func all_points() -> Array:
	var out: Array = []
	for p in REAL_POINTS:
		out.append(p.duplicate(true))
	for p in _scenario_points(false):
		out.append(p)
	return out


# Hidden debug points, only when OW_DEBUG_POINT names the area (or "all").
static func debug_points() -> Array:
	var flag := OS.get_environment("OW_DEBUG_POINT").strip_edges().to_lower()
	if flag == "":
		return []
	var out: Array = []
	for p in _scenario_points(true, true):
		var area := str(p.get("area", "")).to_lower()
		if flag == "all" or flag == area:
			out.append(p)
	return out


static func ow_available() -> bool:
	return ClassDB.class_exists("OWWorld")


static func cache_dir() -> String:
	# The game keeps its own local cache folder. OW_CACHE and
	# LINUX_TRAINSIM_OPENWORLD_DIR can still point it somewhere else.
	var c := OS.get_environment("OW_CACHE")
	if c == "":
		c = OS.get_environment("LINUX_TRAINSIM_OPENWORLD_DIR")
	if c == "":
		var base := OS.get_environment("XDG_DATA_HOME")
		if base == "":
			var home := OS.get_environment("HOME")
			if home != "":
				base = home.path_join(".local/share")
		if base == "":
			base = OS.get_user_data_dir()
		c = base.path_join("open-world-train-sim/cache")
	if c != "":
		DirAccess.make_dir_recursive_absolute(c)
	return c


static func _dress_world(world) -> void:
	world.set_material("ground", TrainEnv.ground_material())
	world.set_material("ballast", TrainEnv.ballast_material())
	world.set_material("sleeper", TrainEnv.sleeper_material())
	world.set_material("rail", TrainEnv.rail_material())
	world.set_material("steel", TrainEnv.steel_material())
	world.set_material("buffer", TrainEnv.steel_material())


# Build the track for a start point. Returns
#   {"path": TrainPath or null, "world": OWWorld or null, "point": point,
#    "is_world": bool, "note": String}
# No demo line is ever substituted: on failure "path" is null and "note" says
# what is missing.
static func build(host: Node3D, point: Dictionary, cache: String = "") -> Dictionary:
	var note := ""
	if str(point.get("kind", "")) != "world":
		note = "Unknown start point."
		return {"path": null, "world": null, "point": point, "is_world": false, "note": note}
	var cdir := cache if cache != "" else cache_dir()
	if not ow_available():
		note = "The world core (OWWorld) is not loaded in this project."
	elif cdir == "":
		note = "Could not make the local world cache folder."
	else:
		var world = ClassDB.instantiate("OWWorld")
		host.add_child(world)
		_dress_world(world)
		var opts: Dictionary = point.get("opts", {})
		var ok: bool = world.build(cdir, str(point.get("area", "area")), float(point.get("lat", 0.0)), float(point.get("lon", 0.0)), float(point.get("heading_deg", 0.0)), opts)
		if ok:
			var wpath = TrainPath.from_world(world, 1.0, float(point.get("limit_kmh", 160.0)))
			if wpath.length > 100.0:
				return {"path": wpath, "world": world, "point": point, "is_world": true, "note": ""}
			note = "The world core built a route shorter than 100 m."
		else:
			note = "The world core could not build this line: %s." % str(world.last_error())
		host.remove_child(world)
		world.queue_free()
	return {"path": null, "world": null, "point": point, "is_world": false, "note": note}


# Start the world build on a worker thread (loading screen path). Returns the
# new OWWorld node at once; poll world.build_progress(), then call finish_build().
static func start_build_async(host: Node3D, point: Dictionary, cache: String = "") -> Dictionary:
	if str(point.get("kind", "")) != "world":
		return {"path": null, "world": null, "point": point, "is_world": false, "note": "Unknown start point."}
	var cdir := cache if cache != "" else cache_dir()
	if not ow_available():
		return {"path": null, "world": null, "point": point, "is_world": false, "note": "The world core (OWWorld) is not loaded in this project."}
	if cdir == "":
		return {"path": null, "world": null, "point": point, "is_world": false, "note": "Could not make the local world cache folder."}
	var world = ClassDB.instantiate("OWWorld")
	host.add_child(world)
	_dress_world(world)
	var opts: Dictionary = point.get("opts", {})
	world.build_async(cdir, str(point.get("area", "area")), float(point.get("lat", 0.0)), float(point.get("lon", 0.0)), float(point.get("heading_deg", 0.0)), opts)
	return {"path": null, "world": world, "point": point, "is_world": true, "note": ""}


# Finish an async build: make the drive path and validate the route length.
static func finish_build(host: Node3D, world, point: Dictionary) -> Dictionary:
	var note := ""
	if world == null:
		return {"path": null, "world": null, "point": point, "is_world": false, "note": "The world core returned no world."}
	var wpath = TrainPath.from_world(world, 1.0, float(point.get("limit_kmh", 160.0)))
	if wpath.length > 100.0:
		return {"path": wpath, "world": world, "point": point, "is_world": true, "note": ""}
	note = "The world core built a route shorter than 100 m."
	host.remove_child(world)
	world.queue_free()
	return {"path": null, "world": null, "point": point, "is_world": false, "note": note}
