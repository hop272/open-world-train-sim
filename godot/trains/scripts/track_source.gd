extends RefCounted
# Start points and track sources for the start menu and the driving session.
#
# Real lines come from the world core (OWWorld, branch main-rc-cpp): the
# cached OpenStreetMap corridor and Copernicus DEM heights are built around the
# start point, and the drivable route becomes a TrainPath. Built-in lines
# (assets/routes/*.ron in the Rust game) work offline with no data.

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

# Built-in lines copied from the Rust game's assets/routes/*.ron. They work
# without any cached map data, so the game is playable offline.
const DEMO_POINTS := [
	{
		"id": "pennine",
		"name": "Pennine Moors Line",
		"start_name": "Moorland Junction",
		"end_name": "Moorside Terminus",
		"description": "Built-in moorland branch: a long climb to the high moor, a sweeping summit curve and a fast descent to the valley terminus.",
		"kind": "demo",
		"demo": "pennine",
		"length_km": 6.4,
		"limit_kmh": 100.0,
		"real": false,
	},
	{
		"id": "northline",
		"name": "North Pennine Main Line",
		"start_name": "Ribble Bridge",
		"end_name": "Fell End",
		"description": "Built-in CC0 sample route: 20 km, 125 mph line with 40 mph restrictions, stations and junctions.",
		"kind": "demo",
		"demo": "northline",
		"length_km": 20.0,
		"limit_kmh": 201.0,
		"real": false,
	},
]


# Real scenario lines dropped into res://scenarios/*.json by the world core
# (for example scenarios/tuebingen.json on main-rc-cpp).
static func scenario_points() -> Array:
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
			continue
		var area := str(data.get("area", fname.get_basename().get_basename()))
		var opts: Dictionary = data.get("opts", {})
		var length_m: float = float(opts.get("back", 500.0)) + float(opts.get("ahead", 1000.0))
		var nice := area.capitalize()
		if area == "tuebingen":
			nice = "Tübingen – Neckar Valley"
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
		})
	return out


static func all_points() -> Array:
	var out: Array = []
	for p in REAL_POINTS:
		out.append(p.duplicate(true))
	for p in scenario_points():
		out.append(p)
	for p in DEMO_POINTS:
		out.append(p.duplicate(true))
	return out


static func demo_path(kind: String):
	if kind == "pennine":
		return TrainPath.pennine()
	if kind == "northline":
		return TrainPath.northline()
	return TrainPath.demo()


static func minimap_geometry(p) -> Dictionary:
	return {"points": p.minimap_points(), "limits": p.l_arr}


# Route geometry for the start menu map (built-in lines only; real lines have
# no geometry until the world core loads them).
static func menu_geometry() -> Dictionary:
	var out := {}
	for p in DEMO_POINTS:
		var tp = demo_path(str(p["demo"]))
		out[str(p["id"])] = minimap_geometry(tp)
	return out


static func ow_available() -> bool:
	return ClassDB.class_exists("OWWorld")


static func cache_dir() -> String:
	var c := OS.get_environment("OW_CACHE")
	if c == "":
		c = OS.get_environment("LINUX_TRAINSIM_OPENWORLD_DIR")
	return c


static func _dress_world(world) -> void:
	world.set_material("ground", TrainEnv.ground_material())
	world.set_material("ballast", TrainEnv.ballast_material())
	world.set_material("sleeper", TrainEnv.sleeper_material())
	world.set_material("rail", TrainEnv.rail_material())
	world.set_material("steel", TrainEnv.steel_material())
	world.set_material("buffer", TrainEnv.steel_material())


# Build the track for a start point. Returns
#   {"path": TrainPath, "world": OWWorld or null, "point": point,
#    "is_world": bool, "note": String}
# If the world core or its cache is missing, the built-in demo line is used
# and "note" says why.
static func build(host: Node3D, point: Dictionary, cache: String = "") -> Dictionary:
	var note := ""
	if str(point.get("kind", "demo")) == "world":
		var cdir := cache if cache != "" else cache_dir()
		if ow_available() and cdir != "":
			var world = ClassDB.instantiate("OWWorld")
			host.add_child(world)
			_dress_world(world)
			var opts: Dictionary = point.get("opts", {})
			var ok: bool = world.build(cdir, str(point.get("area", "area")), float(point.get("lat", 0.0)), float(point.get("lon", 0.0)), float(point.get("heading_deg", 0.0)), opts)
			if ok:
				var wpath = TrainPath.from_world(world, 2.0, float(point.get("limit_kmh", 160.0)))
				if wpath.length > 100.0:
					return {"path": wpath, "world": world, "point": point, "is_world": true, "note": ""}
				note = "The world core built a route shorter than 100 m."
			else:
				note = "The world core could not build this line: %s." % str(world.last_error())
			host.remove_child(world)
			world.queue_free()
		elif not ow_available():
			note = "The world core (OWWorld) is not loaded in this project."
		else:
			note = "No world data cache is set (OW_CACHE)."
		if note != "":
			note += " The built-in demo line was loaded instead."
	var p
	if str(point.get("kind", "demo")) == "world":
		p = TrainPath.demo()
	else:
		p = demo_path(str(point.get("demo", "demo")))
	return {"path": p, "world": null, "point": point, "is_world": false, "note": note}
