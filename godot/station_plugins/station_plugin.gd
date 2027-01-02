extends RefCounted
## Station plugin format: schema validation, station name matching, game
## version check, placement and loading of plugin folders and zip files.
##
## The format is written in res://station_plugins/station.schema.json and
## STATION_PLUGINS.md. A plugin is a folder or zip holding:
##   station.json  the manifest (id, name, author, version, licence,
##                 game_version, stations, placement, model, preview, credits)
##   station.glb   binary glTF 2.0 model, origin at its ground contact point
##   preview.png   one preview picture for the catalogue card
##   credits.txt   where third-party textures or models came from
##
## Plugins are read from the user data folder, never from the game repo.

const SCHEMA_VERSION := 1
const MODEL_MAX_BYTES := 64 * 1024 * 1024
const PREVIEW_MAX_BYTES := 4 * 1024 * 1024
const ZIP_MAX_BYTES := 64 * 1024 * 1024
const ZIP_MAX_TOTAL_BYTES := 256 * 1024 * 1024
const ZIP_MAX_FILES := 128
const ID_PATTERN := "^[a-z0-9][a-z0-9._-]{1,63}$"

const ALLOWED_FIELDS := [
	"schema", "id", "name", "author", "version", "licence", "game_version",
	"stations", "placement", "model", "preview", "credits", "description",
]
const ALLOWED_PLACEMENT := [
	"platform", "along_m", "offset_m", "height_m", "follow_track", "rotation_deg",
]


static func game_version() -> String:
	var v := str(ProjectSettings.get_setting("application/config/version", "0.6.0")).strip_edges()
	return v if v != "" else "0.6.0"


# Same rule as ow::normalize_station_name in godot/lineside/src/stations.cpp:
# lower case alphanumeric words joined by single spaces, with a trailing
# "railway", "station" or "halt" dropped. "Stirling Railway Station" and
# "STIRLING" give "stirling".
static func normalize_station_name(raw: String) -> String:
	var words: Array[String] = []
	var cur := ""
	for i in range(raw.length()):
		var ch := raw[i]
		var low := ch.to_lower()
		var code := low.unicode_at(0)
		var is_alnum := (code >= 48 and code <= 57) or (code >= 97 and code <= 122)
		if is_alnum:
			cur += low
		elif cur != "":
			words.append(cur)
			cur = ""
	if cur != "":
		words.append(cur)
	while words.size() > 0:
		var last: String = words[words.size() - 1]
		if last == "station" or last == "halt" or last == "railway":
			words.remove_at(words.size() - 1)
		else:
			break
	return " ".join(words)


static func parse_semver(v: String) -> Array:
	var parts := v.strip_edges().split(".")
	if parts.size() != 3:
		return []
	var out: Array = []
	for p in parts:
		if p == "" or not p.is_valid_int():
			return []
		var n := int(p)
		if n < 0:
			return []
		out.append(n)
	return out


# Requirement text: one or more comparators (" >=0.6.0 <1.0.0" or ">=0.6.0, <1.0.0",
# "=0.6.0", "0.6.0"), each with an operator >=, <=, >, <, = or ==.
static func check_version_requirement(req: String, game: String) -> Dictionary:
	var g := parse_semver(game)
	if g.is_empty():
		return {"ok": false, "error": "game version '%s' is not X.Y.Z" % game}
	var r := req.strip_edges()
	if r == "":
		return {"ok": false, "error": "game_version is empty"}
	var tokens := r.replace(",", " ").split(" ", false)
	if tokens.is_empty():
		return {"ok": false, "error": "game_version is empty"}
	for token in tokens:
		var t := str(token)
		var op := "="
		var ver := t
		for cand in [">=", "<=", "==", ">", "<", "="]:
			if t.begins_with(cand):
				op = cand
				ver = t.substr(cand.length())
				break
		var pv := parse_semver(ver)
		if pv.is_empty():
			return {"ok": false, "error": "game_version '%s' has a bad version '%s' (use e.g. >=0.6.0)" % [req, t]}
		var cmp := 0
		for i in range(3):
			if int(g[i]) != int(pv[i]):
				cmp = 1 if int(g[i]) > int(pv[i]) else -1
				break
		var pass_one := false
		match op:
			">=": pass_one = cmp >= 0
			"<=": pass_one = cmp <= 0
			">": pass_one = cmp > 0
			"<": pass_one = cmp < 0
			"=", "==": pass_one = cmp == 0
		if not pass_one:
			return {"ok": false, "error": "needs game version %s, this game is %s" % [req, game]}
	return {"ok": true, "error": ""}


static func compatible(req: String, game: String = "") -> bool:
	var g := game if game != "" else game_version()
	return bool(check_version_requirement(req, g).get("ok", false))


static func _is_number(v: Variant) -> bool:
	return (v is int or v is float) and is_finite(float(v))


static func _is_intlike(v: Variant) -> bool:
	return _is_number(v) and float(v) == floor(float(v))


static func _non_empty_string(d: Dictionary, key: String, errors: Array) -> String:
	if not d.has(key):
		errors.append("%s: missing" % key)
		return ""
	var v: Variant = d[key]
	if not (v is String):
		errors.append("%s: must be a string" % key)
		return ""
	var s := str(v).strip_edges()
	if s == "":
		errors.append("%s: must not be empty" % key)
	return s


static func _plain_file_name(d: Dictionary, key: String, def: String, errors: Array, suffix: String) -> String:
	if not d.has(key):
		return def
	var v: Variant = d[key]
	if not (v is String):
		errors.append("%s: must be a file name string" % key)
		return ""
	var s := str(v)
	if s == "" or s.find("/") >= 0 or s.find("\\") >= 0 or s.find("..") >= 0:
		errors.append("%s: must be a plain file name inside the plugin folder (got '%s')" % [key, s])
		return ""
	if not s.to_lower().ends_with(suffix):
		errors.append("%s: must end with %s" % [key, suffix])
		return ""
	return s


# Validate the manifest fields of station.json. Returns a list of plain-word
# errors with the field path at the start, e.g. "placement.offset_m: must be a number".
static func validate_manifest(data: Variant) -> Array:
	var errors: Array = []
	if not (data is Dictionary):
		errors.append("station.json: the top level must be a JSON object")
		return errors
	var d: Dictionary = data
	for k in d.keys():
		if not ALLOWED_FIELDS.has(str(k)):
			errors.append("station.json: unknown field '%s'" % str(k))
	if not d.has("schema"):
		errors.append("schema: missing (must be %d)" % SCHEMA_VERSION)
	elif not _is_intlike(d["schema"]) or int(d["schema"]) != SCHEMA_VERSION:
		errors.append("schema: must be %d" % SCHEMA_VERSION)

	var id := _non_empty_string(d, "id", errors)
	if id != "" and not _matches(id, ID_PATTERN):
		errors.append("id: '%s' must be a lower-case id (a-z, 0-9, '.', '_', '-'; 2 to 64 characters)" % id)
	_non_empty_string(d, "name", errors)
	_non_empty_string(d, "author", errors)
	var ver := _non_empty_string(d, "version", errors)
	if ver != "" and parse_semver(ver).is_empty():
		errors.append("version: '%s' must be X.Y.Z (for example 1.0.0)" % ver)
	_non_empty_string(d, "licence", errors)
	var gv := _non_empty_string(d, "game_version", errors)
	if gv != "":
		var chk := check_version_requirement(gv, "1.0.0")
		if str(chk.get("error", "")).find("has a bad version") >= 0:
			errors.append("game_version: %s" % str(chk["error"]))

	if not d.has("stations"):
		errors.append("stations: missing (list the station names it covers)")
	elif not (d["stations"] is Array):
		errors.append("stations: must be a list of station names")
	else:
		var arr: Array = d["stations"]
		if arr.is_empty():
			errors.append("stations: must list at least one station name")
		for i in range(arr.size()):
			var s: Variant = arr[i]
			if not (s is String) or str(s).strip_edges() == "":
				errors.append("stations[%d]: must be a non-empty station name" % i)

	if d.has("description") and not (d["description"] is String):
		errors.append("description: must be a string")

	if not d.has("placement"):
		errors.append("placement: missing (platform, offset_m, rotation follows the track)")
	elif not (d["placement"] is Dictionary):
		errors.append("placement: must be an object")
	else:
		var pl: Dictionary = d["placement"]
		for k in pl.keys():
			if not ALLOWED_PLACEMENT.has(str(k)):
				errors.append("placement.%s: unknown field" % str(k))
		if not pl.has("platform"):
			errors.append("placement.platform: missing (platform index 0.., or \"longest\")")
		else:
			var pv: Variant = pl["platform"]
			if pv is String:
				if str(pv) != "longest":
					errors.append("placement.platform: must be a platform index (0, 1, ...) or \"longest\"")
			elif _is_intlike(pv):
				if int(pv) < 0:
					errors.append("placement.platform: must be 0 or more")
			else:
				errors.append("placement.platform: must be a platform index (0, 1, ...) or \"longest\"")
		var ranges := {
			"offset_m": [-20.0, 200.0],
			"along_m": [-1000.0, 1000.0],
			"height_m": [-50.0, 100.0],
			"rotation_deg": [-360.0, 360.0],
		}
		for key in ["offset_m", "along_m", "height_m", "rotation_deg"]:
			if not pl.has(key):
				continue
			if not _is_number(pl[key]):
				errors.append("placement.%s: must be a number" % key)
				continue
			var lim: Array = ranges[key]
			var v := float(pl[key])
			if v < float(lim[0]) or v > float(lim[1]):
				errors.append("placement.%s: must be between %s and %s" % [key, str(lim[0]), str(lim[1])])
		if pl.has("follow_track") and not (pl["follow_track"] is bool):
			errors.append("placement.follow_track: must be true or false")
		if not pl.has("offset_m"):
			errors.append("placement.offset_m: missing (metres out from the platform back edge)")

	_plain_file_name(d, "model", "station.glb", errors, ".glb")
	_plain_file_name(d, "preview", "preview.png", errors, ".png")
	_plain_file_name(d, "credits", "credits.txt", errors, ".txt")
	return errors


static func _matches(s: String, pattern: String) -> bool:
	var re := RegEx.new()
	if re.compile(pattern) != OK:
		return false
	return re.search(s) != null


static func _file_size(path: String) -> int:
	if not FileAccess.file_exists(path):
		return -1
	var f := FileAccess.open(path, FileAccess.READ)
	if f == null:
		return -1
	var n := f.get_length()
	f.close()
	return n


static func _has_magic(path: String, magic: PackedByteArray) -> bool:
	var f := FileAccess.open(path, FileAccess.READ)
	if f == null:
		return false
	var head := f.get_buffer(magic.size())
	f.close()
	return head == magic


# Load and validate one plugin folder. Returns:
#   {"ok": bool, "errors": [String], "plugin": Dictionary}
# The plugin dictionary has the manifest fields, the resolved file paths and
# "game_compatible" / "compatible_note" for the running game version.
static func validate_folder(dir: String) -> Dictionary:
	var errors: Array = []
	var manifest_path := dir.path_join("station.json")
	if not FileAccess.file_exists(manifest_path):
		errors.append("station.json: missing in %s" % dir)
		return {"ok": false, "errors": errors, "plugin": {}}
	var text := FileAccess.get_file_as_string(manifest_path)
	var parser := JSON.new()
	var perr := parser.parse(text)
	if perr != OK:
		errors.append("station.json: not valid JSON at line %d: %s" % [parser.get_error_line(), parser.get_error_message()])
		return {"ok": false, "errors": errors, "plugin": {}}
	var data: Variant = parser.data
	errors = validate_manifest(data)
	if not errors.is_empty():
		return {"ok": false, "errors": errors, "plugin": {}}
	var d: Dictionary = data
	var model_name := str(d.get("model", "station.glb"))
	var preview_name := str(d.get("preview", "preview.png"))
	var credits_name := str(d.get("credits", "credits.txt"))

	var model_path := dir.path_join(model_name)
	var msize := _file_size(model_path)
	if msize < 0:
		errors.append("%s: file missing in the plugin folder" % model_name)
	elif msize == 0:
		errors.append("%s: file is empty (0 bytes)" % model_name)
	elif msize > MODEL_MAX_BYTES:
		errors.append("%s: file is too large (%d bytes; limit %d)" % [model_name, msize, MODEL_MAX_BYTES])
	else:
		var head := FileAccess.open(model_path, FileAccess.READ)
		var hb := head.get_buffer(12) if head != null else PackedByteArray()
		if head != null:
			head.close()
		if hb.size() < 12 or hb.slice(0, 4).get_string_from_ascii() != "glTF":
			errors.append("%s: not a binary glTF (.glb) file (bad magic)" % model_name)
		else:
			var version := int(hb[4]) | (int(hb[5]) << 8) | (int(hb[6]) << 16) | (int(hb[7]) << 24)
			if version != 2:
				errors.append("%s: glTF version %d is not supported (need 2)" % [model_name, version])

	var preview_path := dir.path_join(preview_name)
	var psize := _file_size(preview_path)
	if psize < 0:
		errors.append("%s: file missing in the plugin folder" % preview_name)
	elif psize == 0:
		errors.append("%s: file is empty (0 bytes)" % preview_name)
	elif psize > PREVIEW_MAX_BYTES:
		errors.append("%s: file is too large (%d bytes; limit %d)" % [preview_name, psize, PREVIEW_MAX_BYTES])
	elif not _has_magic(preview_path, PackedByteArray([137, 80, 78, 71, 13, 10, 26, 10])):
		errors.append("%s: not a PNG picture" % preview_name)

	var credits_path := dir.path_join(credits_name)
	var csize := _file_size(credits_path)
	if csize < 0:
		errors.append("%s: file missing in the plugin folder" % credits_name)
	elif csize == 0 or FileAccess.get_file_as_string(credits_path).strip_edges() == "":
		errors.append("%s: file is empty; say where the model and textures came from" % credits_name)

	if not errors.is_empty():
		return {"ok": false, "errors": errors, "plugin": {}}

	var pl: Dictionary = d["placement"]
	var rule := {
		"platform": ("longest" if pl["platform"] is String else int(pl["platform"])),
		"offset_m": float(pl.get("offset_m", 0.0)),
		"along_m": float(pl.get("along_m", 0.0)),
		"height_m": float(pl.get("height_m", 0.0)),
		"follow_track": bool(pl.get("follow_track", true)),
		"rotation_deg": float(pl.get("rotation_deg", 0.0)),
	}
	var stations: Array = []
	for s in d["stations"]:
		stations.append(str(s).strip_edges())
	var req := str(d["game_version"])
	var vchk := check_version_requirement(req, game_version())
	var plugin := {
		"schema": SCHEMA_VERSION,
		"id": str(d["id"]),
		"name": str(d["name"]).strip_edges(),
		"author": str(d["author"]).strip_edges(),
		"version": str(d["version"]).strip_edges(),
		"licence": str(d["licence"]).strip_edges(),
		"game_version": req,
		"stations": stations,
		"placement": rule,
		"description": str(d.get("description", "")),
		"model": model_name,
		"preview": preview_name,
		"credits": credits_name,
		"dir": dir,
		"model_path": model_path,
		"preview_path": preview_path,
		"credits_path": credits_path,
		"game_compatible": bool(vchk.get("ok", false)),
		"compatible_note": str(vchk.get("error", "")),
	}
	return {"ok": true, "errors": [], "plugin": plugin}


static func _zip_entry_safe(name: String) -> bool:
	if name == "":
		return false
	var n := name.replace("\\", "/")
	if n.begins_with("/") or n.find("..") >= 0:
		return false
	var parts := n.split("/")
	if parts.is_empty() or str(parts[0]).find(":") >= 0:
		return false
	return true


static func _remove_dir_recursive(path: String) -> void:
	var d := DirAccess.open(path)
	if d == null:
		return
	d.list_dir_begin()
	var f := d.get_next()
	while f != "":
		if f != "." and f != "..":
			var p := path.path_join(f)
			if d.current_is_dir():
				_remove_dir_recursive(p)
			else:
				DirAccess.remove_absolute(p)
		f = d.get_next()
	d.list_dir_end()
	DirAccess.remove_absolute(path)


# Validate and unpack a station plugin zip into dest_dir (which is replaced).
# Entries may sit at the zip top level or inside one top-level folder. Unsafe
# paths (absolute, "..", drive letters) are refused before anything is written.
static func load_zip(zip_path: String, dest_dir: String) -> Dictionary:
	var errors: Array = []
	var zpath := zip_path
	if not FileAccess.file_exists(zpath):
		return {"ok": false, "errors": ["%s: zip file is missing" % zpath], "plugin": {}}
	var zsize := _file_size(zpath)
	if zsize > ZIP_MAX_BYTES:
		return {"ok": false, "errors": ["%s: zip is too large (%d bytes; limit %d)" % [zpath.get_file(), zsize, ZIP_MAX_BYTES]], "plugin": {}}
	var zip := ZIPReader.new()
	var zerr := zip.open(zpath)
	if zerr != OK:
		return {"ok": false, "errors": ["%s: not a valid zip file (error %d)" % [zpath.get_file(), zerr]], "plugin": {}}
	var names := zip.get_files()
	if names.size() > ZIP_MAX_FILES:
		zip.close()
		return {"ok": false, "errors": ["%s: too many files in the zip (%d; limit %d)" % [zpath.get_file(), names.size(), ZIP_MAX_FILES]], "plugin": {}}
	var prefix := ""
	var has_root := false
	for n in names:
		if str(n) == "station.json":
			has_root = true
		if not _zip_entry_safe(str(n)):
			zip.close()
			return {"ok": false, "errors": ["%s: unsafe path in zip: %s" % [zpath.get_file(), str(n)]], "plugin": {}}
	if not has_root:
		var tops: Array[String] = []
		for n in names:
			var s := str(n)
			if s.ends_with("/"):
				continue
			var slash := s.find("/")
			if slash > 0 and s.substr(slash + 1) == "station.json":
				tops.append(s.substr(0, slash + 1))
		if tops.size() == 1:
			prefix = tops[0]
		else:
			zip.close()
			return {"ok": false, "errors": ["%s: station.json missing at the zip top level" % zpath.get_file()], "plugin": {}}
	if DirAccess.dir_exists_absolute(dest_dir):
		_remove_dir_recursive(dest_dir)
	DirAccess.make_dir_recursive_absolute(dest_dir)
	var total := 0
	for n in names:
		var s := str(n).replace("\\", "/")
		if s.ends_with("/"):
			continue
		if prefix != "" and not s.begins_with(prefix):
			continue
		var rel := s.substr(prefix.length()) if prefix != "" else s
		if rel == "":
			continue
		var bytes := zip.read_file(str(n))
		total += bytes.size()
		if total > ZIP_MAX_TOTAL_BYTES:
			zip.close()
			_remove_dir_recursive(dest_dir)
			return {"ok": false, "errors": ["%s: unpacked zip is too large (limit %d bytes)" % [zpath.get_file(), ZIP_MAX_TOTAL_BYTES]], "plugin": {}}
		var out_path := dest_dir.path_join(rel)
		DirAccess.make_dir_recursive_absolute(out_path.get_base_dir())
		var f := FileAccess.open(out_path, FileAccess.WRITE)
		if f == null:
			zip.close()
			_remove_dir_recursive(dest_dir)
			return {"ok": false, "errors": ["%s: cannot write %s" % [zpath.get_file(), out_path]], "plugin": {}}
		f.store_buffer(bytes)
		f.close()
	zip.close()
	var res := validate_folder(dest_dir)
	if bool(res.get("ok", false)):
		res["plugin"]["zip"] = zpath
	return res


# Select the platform of a station by the placement rule: an index (0..) or
# "longest" (the platform with the longest stretch along its track).
static func choose_platform(rule: Dictionary, platforms: Array) -> int:
	var want: Variant = rule.get("platform", "longest")
	if want is String:
		if str(want) != "longest":
			return -1
		var best := -1
		var best_len := -1.0
		for i in range(platforms.size()):
			var p: Dictionary = platforms[i]
			var l := float(p.get("length", float(p.get("s1", 0.0)) - float(p.get("s0", 0.0))))
			if l > best_len:
				best_len = l
				best = i
		return best
	return int(want)


# Placement of the plugin model at a station, from the map platform data only
# (no hand-typed coordinates):
#   anchor   = platform midpoint on the track at platform top height
#   lateral  = towards the platform side (edge + width + offset_m from the track centre)
#   along    = along_m in the direction of travel
#   height   = height_m above the platform top
#   rotation = +Z along the direction of travel (follow_track), extra rotation_deg
#              clockwise seen from above; +Y up, +X to the left of travel.
# Returns {"ok", "error", "transform", "platform_index", "anchor", "tangent", "lateral", "side", "track"}.
static func placement_transform(plugin: Dictionary, station: Dictionary) -> Dictionary:
	var rule: Dictionary = plugin.get("placement", {})
	var platforms: Array = station.get("platform_list", [])
	var pi := choose_platform(rule, platforms)
	if pi < 0 or pi >= platforms.size():
		return {"ok": false, "error": "station '%s' has no platform %s (it has %d)" % [str(station.get("name", "")), str(rule.get("platform", "longest")), platforms.size()]}
	var p: Dictionary = platforms[pi]
	var anchor := Vector3(float(p.get("ax", station.get("x", 0.0))), float(p.get("ay", station.get("y", 0.0))), float(p.get("az", station.get("z", 0.0))))
	var tangent := Vector3(float(p.get("tx", 0.0)), 0.0, float(p.get("tz", -1.0)))
	if tangent.length() < 0.5:
		tangent = Vector3(0.0, 0.0, -1.0)
	tangent = tangent.normalized()
	var lateral := Vector3(float(p.get("lx", 1.0)), 0.0, float(p.get("lz", 0.0)))
	if lateral.length() < 0.5:
		lateral = Vector3(1.0, 0.0, 0.0)
	lateral = lateral.normalized()
	var edge := float(p.get("edge", 1.6))
	var width := float(p.get("width", 3.0))
	var offset_m := float(rule.get("offset_m", 0.0))
	var along_m := float(rule.get("along_m", 0.0))
	var height_m := float(rule.get("height_m", 0.0))
	var rot_deg := float(rule.get("rotation_deg", 0.0))
	var follow := bool(rule.get("follow_track", true))
	var pos := anchor + lateral * (edge + width + offset_m) + tangent * along_m + Vector3.UP * height_m
	var basis := Basis.IDENTITY
	if follow:
		var z := tangent
		var y := Vector3.UP
		var x := y.cross(z).normalized()
		basis = Basis(x, y, z)
	basis = basis.rotated(Vector3.UP, deg_to_rad(-rot_deg))
	return {
		"ok": true, "error": "", "transform": Transform3D(basis, pos), "platform_index": pi,
		"anchor": anchor, "tangent": tangent, "lateral": lateral,
		"side": int(p.get("side", 0)), "track": int(p.get("carrier", 0)),
		"lat_m": edge + width + offset_m, "along_m": along_m, "height_m": height_m,
		"rot_deg": rot_deg, "follow_track": follow,
	}


# Bend an already placed station model along its track curve. root holds the
# straight anchor transform from placement_transform(); model is a child of
# root with mesh nodes inside. curve comes from station_curve() in the world
# core: the carrier track centreline at platform top height, sampled every
# step metre from u0 (u = 0 at the platform midpoint). Every vertex moves to
# the point at its along-track position u, at its lateral distance from that
# track centre and at the platform-height offset of the rails there. Roofs,
# walls, columns and small parts keep their shape: only the track frame
# changes along the length. Returns the number of bent mesh vertices.
static func bend_model(root: Node3D, model: Node3D, tr_res: Dictionary, curve: Dictionary) -> int:
	if not bool(curve.get("ok", false)):
		return 0
	var raw: PackedFloat32Array = curve.get("samples", PackedFloat32Array())
	var n := raw.size() / 5
	if n < 2:
		return 0
	var u0 := float(curve.get("u0", 0.0))
	var step := float(curve.get("step", 1.0))
	if step <= 0.001:
		step = 1.0
	var cp := PackedVector3Array()
	var ct := PackedVector3Array()
	cp.resize(n)
	ct.resize(n)
	for i in range(n):
		var b := i * 5
		cp[i] = Vector3(raw[b], raw[b + 1], raw[b + 2])
		ct[i] = Vector3(raw[b + 3], 0.0, raw[b + 4])
	var T: Transform3D = root.transform
	var Tinv := T.affine_inverse()
	var Tb_inv := T.basis.inverse()
	var lat_m := float(tr_res.get("lat_m", 0.0))
	var along_m := float(tr_res.get("along_m", 0.0))
	var height_m := float(tr_res.get("height_m", 0.0))
	var rot_rad := deg_to_rad(float(tr_res.get("rot_deg", 0.0)))
	var side := float(tr_res.get("side", 1))
	var sgn := 1.0 if side >= 0.0 else -1.0
	var R := Basis(Vector3.UP, -rot_rad)
	var u_last := u0 + float(n - 1) * step
	var inv_step := 1.0 / step
	# Long model triangles are split along the track every 1.5 m before the
	# bend, so a 100 m platform slab follows the curve instead of its chord.
	var max_du := 1.5
	var stack: Array = [[model, model.transform]]
	var bent_verts := 0
	while not stack.is_empty():
		var item: Array = stack.pop_back()
		var node: Node = item[0]
		var M: Transform3D = item[1]
		for c in node.get_children():
			if c is Node3D:
				stack.append([c, M * (c as Node3D).transform])
		if not (node is MeshInstance3D):
			continue
		var mi := node as MeshInstance3D
		if mi.mesh == null or not (mi.mesh is ArrayMesh):
			continue
		var old_mesh := mi.mesh as ArrayMesh
		var Minv := M.affine_inverse()
		var Mb_inv := M.basis.inverse()
		var new_mesh := ArrayMesh.new()
		for s in range(old_mesh.get_surface_count()):
			var arrays: Array = old_mesh.surface_get_arrays(s)
			if arrays.is_empty():
				continue
			var prim := old_mesh.surface_get_primitive_type(s)
			if prim != Mesh.PRIMITIVE_TRIANGLES:
				new_mesh.add_surface_from_arrays(prim, arrays)
				new_mesh.surface_set_material(s, old_mesh.surface_get_material(s))
				new_mesh.surface_set_name(s, old_mesh.surface_get_name(s))
				continue
			var verts: PackedVector3Array = arrays[Mesh.ARRAY_VERTEX]
			var raw_n = arrays[Mesh.ARRAY_NORMAL]
			var raw_uv = arrays[Mesh.ARRAY_TEX_UV]
			var raw_uv2 = arrays[Mesh.ARRAY_TEX_UV2]
			var raw_col = arrays[Mesh.ARRAY_COLOR]
			var raw_tan = arrays[Mesh.ARRAY_TANGENT]
			var has_n: bool = raw_n is PackedVector3Array
			var has_uv: bool = raw_uv is PackedVector2Array
			var has_uv2: bool = raw_uv2 is PackedVector2Array
			var has_col: bool = raw_col is PackedColorArray
			var has_tan: bool = raw_tan is PackedFloat32Array
			var norms: PackedVector3Array = raw_n if has_n else PackedVector3Array()
			var uvs: PackedVector2Array = raw_uv if has_uv else PackedVector2Array()
			var uvs2: PackedVector2Array = raw_uv2 if has_uv2 else PackedVector2Array()
			var cols: PackedColorArray = raw_col if has_col else PackedColorArray()
			var tans: PackedFloat32Array = raw_tan if has_tan else PackedFloat32Array()
			var idx: PackedInt32Array = PackedInt32Array()
			if arrays[Mesh.ARRAY_INDEX] is PackedInt32Array:
				idx = arrays[Mesh.ARRAY_INDEX]
			var tri_count: int = idx.size() / 3 if idx.size() > 0 else verts.size() / 3
			# Model-space (anchor straight frame) positions/normals of all vertices.
			var mv := PackedVector3Array()
			var mn := PackedVector3Array()
			mv.resize(verts.size())
			if has_n:
				mn.resize(verts.size())
			for k in range(verts.size()):
				mv[k] = M * verts[k]
				if has_n:
					mn[k] = M.basis * norms[k]
			# Output arrays (expanded: one vertex per emitted triangle corner).
			var ov := PackedVector3Array()
			var on := PackedVector3Array()
			var ouv := PackedVector2Array()
			var ouv2 := PackedVector2Array()
			var ocol := PackedColorArray()
			var otan := PackedFloat32Array()
			var r3: Vector3 = R.z
			for t in range(tri_count):
				var ia: int = idx[t * 3] if idx.size() > 0 else t * 3
				var ib: int = idx[t * 3 + 1] if idx.size() > 0 else t * 3 + 1
				var ic: int = idx[t * 3 + 2] if idx.size() > 0 else t * 3 + 2
				var va: Vector3 = mv[ia]
				var vb: Vector3 = mv[ib]
				var vc: Vector3 = mv[ic]
				var ua: float = along_m + va.dot(r3)
				var ub: float = along_m + vb.dot(r3)
				var uc: float = along_m + vc.dot(r3)
				var umin: float = minf(ua, minf(ub, uc))
				var umax: float = maxf(ua, maxf(ub, uc))
				if umax - umin <= max_du:
					# Short triangle: bend its three corners directly.
					for corner in [[ia, va], [ib, vb], [ic, vc]]:
						var ii: int = corner[0]
						var vv: Vector3 = corner[1]
						var rr: Vector3 = R * vv
						var u: float = along_m + rr.z
						var cpos := Vector3.ZERO
						var ctan := Vector3.FORWARD
						if u <= u0:
							ctan = ct[0]
							cpos = cp[0] + ctan * (u - u0)
						elif u >= u_last:
							ctan = ct[n - 1]
							cpos = cp[n - 1] + ctan * (u - u_last)
						else:
							var f: float = (u - u0) * inv_step
							var i0: int = clampi(int(floor(f)), 0, n - 2)
							cpos = cp[i0].lerp(cp[i0 + 1], f - float(i0))
							ctan = ct[i0].lerp(ct[i0 + 1], f - float(i0)).normalized()
						var nleft := Vector3(ctan.z, 0.0, -ctan.x)
						var latdist: float = sgn * lat_m + rr.x
						var wb: Vector3 = cpos + nleft * latdist + Vector3(0.0, height_m + rr.y, 0.0)
						ov.append(Minv * (Tinv * wb))
						if has_n:
							var rn: Vector3 = R * mn[ii]
							var wn: Vector3 = nleft * rn.x + Vector3.UP * rn.y + ctan * rn.z
							on.append((Mb_inv * (Tb_inv * wn)).normalized())
						if has_uv:
							ouv.append(uvs[ii])
						if has_uv2:
							ouv2.append(uvs2[ii])
						if has_col:
							ocol.append(cols[ii])
						if has_tan:
							otan.append_array(PackedFloat32Array([tans[ii * 4], tans[ii * 4 + 1], tans[ii * 4 + 2], tans[ii * 4 + 3]]))
					continue
				# Long triangle: split by planes of constant u. A record holds
				# [v, n, uv, uv2, color, tangent, u].
				var poly: Array = [
					[va, mn[ia] if has_n else Vector3.ZERO, uvs[ia] if has_uv else Vector2.ZERO, uvs2[ia] if has_uv2 else Vector2.ZERO, cols[ia] if has_col else Color.WHITE, tans.slice(ia * 4, ia * 4 + 4) if has_tan else PackedFloat32Array(), ua],
					[vb, mn[ib] if has_n else Vector3.ZERO, uvs[ib] if has_uv else Vector2.ZERO, uvs2[ib] if has_uv2 else Vector2.ZERO, cols[ib] if has_col else Color.WHITE, tans.slice(ib * 4, ib * 4 + 4) if has_tan else PackedFloat32Array(), ub],
					[vc, mn[ic] if has_n else Vector3.ZERO, uvs[ic] if has_uv else Vector2.ZERO, uvs2[ic] if has_uv2 else Vector2.ZERO, cols[ic] if has_col else Color.WHITE, tans.slice(ic * 4, ic * 4 + 4) if has_tan else PackedFloat32Array(), uc],
				]
				var kplane: int = int(floor(umin / max_du)) + 1
				while kplane * max_du < umax - 1e-6:
					var cp_u: float = float(kplane) * max_du
					if cp_u > umin + 1e-6:
						var low: Array = []
						var high: Array = []
						var plen: int = poly.size()
						for pi in range(plen):
							var a_rec: Array = poly[pi]
							var b_rec: Array = poly[(pi + 1) % plen]
							var da: float = float(a_rec[6]) - cp_u
							var db: float = float(b_rec[6]) - cp_u
							var a_in: bool = da <= 0.0
							var b_in: bool = db <= 0.0
							if a_in:
								low.append(a_rec)
							if a_in != b_in:
								low.append(_clip_rec(a_rec, b_rec, da, db))
							var a_hi: bool = da >= 0.0
							var b_hi: bool = db >= 0.0
							if a_hi:
								high.append(a_rec)
							if a_hi != b_hi:
								high.append(_clip_rec(a_rec, b_rec, da, db))
						if low.size() >= 3:
							for j in range(1, low.size() - 1):
								_emit_bent(low[0], low[j], low[j + 1], R, Tb_inv, Mb_inv, Tinv, Minv, cp, ct, n, u0, u_last, inv_step, lat_m, height_m, sgn, along_m, has_n, has_uv, has_uv2, has_col, has_tan, ov, on, ouv, ouv2, ocol, otan)
						if high.size() < 3:
							poly = []
							break
						poly = high
					kplane += 1
				if poly.size() >= 3:
					for j in range(1, poly.size() - 1):
						_emit_bent(poly[0], poly[j], poly[j + 1], R, Tb_inv, Mb_inv, Tinv, Minv, cp, ct, n, u0, u_last, inv_step, lat_m, height_m, sgn, along_m, has_n, has_uv, has_uv2, has_col, has_tan, ov, on, ouv, ouv2, ocol, otan)
			var out_arrays: Array = []
			out_arrays.resize(Mesh.ARRAY_MAX)
			out_arrays[Mesh.ARRAY_VERTEX] = ov
			if has_n:
				out_arrays[Mesh.ARRAY_NORMAL] = on
			if has_uv:
				out_arrays[Mesh.ARRAY_TEX_UV] = ouv
			if has_uv2:
				out_arrays[Mesh.ARRAY_TEX_UV2] = ouv2
			if has_col:
				out_arrays[Mesh.ARRAY_COLOR] = ocol
			if has_tan:
				out_arrays[Mesh.ARRAY_TANGENT] = otan
			new_mesh.add_surface_from_arrays(prim, out_arrays)
			new_mesh.surface_set_material(s, old_mesh.surface_get_material(s))
			new_mesh.surface_set_name(s, old_mesh.surface_get_name(s))
			bent_verts += ov.size()
		mi.mesh = new_mesh
	return bent_verts


static func _clip_rec(a_rec: Array, b_rec: Array, da: float, db: float) -> Array:
	var t: float = da / (da - db) if absf(da - db) > 1e-12 else 0.0
	var out: Array = [
		(a_rec[0] as Vector3).lerp(b_rec[0], t),
		(a_rec[1] as Vector3).lerp(b_rec[1], t),
		(a_rec[2] as Vector2).lerp(b_rec[2], t),
		(a_rec[3] as Vector2).lerp(b_rec[3], t),
		(a_rec[4] as Color).lerp(b_rec[4], t),
		PackedFloat32Array(),
		(a_rec[6] as float) + ((b_rec[6] as float) - (a_rec[6] as float)) * t,
	]
	var ta: PackedFloat32Array = a_rec[5]
	var tb: PackedFloat32Array = b_rec[5]
	if ta.size() >= 4 and tb.size() >= 4:
		out[5] = PackedFloat32Array([
			ta[0] + (tb[0] - ta[0]) * t, ta[1] + (tb[1] - ta[1]) * t,
			ta[2] + (tb[2] - ta[2]) * t, ta[3] + (tb[3] - ta[3]) * t])
	return out


static func _emit_bent(v0: Array, v1: Array, v2: Array, R: Basis, Tb_inv: Basis, Mb_inv: Basis,
		Tinv: Transform3D, Minv: Transform3D, cp: PackedVector3Array, ct: PackedVector3Array,
		n: int, u0: float, u_last: float, inv_step: float, lat_m: float, height_m: float,
		sgn: float, along_m: float, has_n: bool, has_uv: bool, has_uv2: bool, has_col: bool,
		has_tan: bool, ov: PackedVector3Array, on: PackedVector3Array, ouv: PackedVector2Array,
		ouv2: PackedVector2Array, ocol: PackedColorArray, otan: PackedFloat32Array) -> void:
	for rec in [v0, v1, v2]:
		var rr: Vector3 = R * (rec[0] as Vector3)
		var u: float = along_m + rr.z
		var cpos := Vector3.ZERO
		var ctan := Vector3.FORWARD
		if u <= u0:
			ctan = ct[0]
			cpos = cp[0] + ctan * (u - u0)
		elif u >= u_last:
			ctan = ct[n - 1]
			cpos = cp[n - 1] + ctan * (u - u_last)
		else:
			var f: float = (u - u0) * inv_step
			var i0: int = clampi(int(floor(f)), 0, n - 2)
			cpos = cp[i0].lerp(cp[i0 + 1], f - float(i0))
			ctan = ct[i0].lerp(ct[i0 + 1], f - float(i0)).normalized()
		var nleft := Vector3(ctan.z, 0.0, -ctan.x)
		var latdist: float = sgn * lat_m + rr.x
		var wb: Vector3 = cpos + nleft * latdist + Vector3(0.0, height_m + rr.y, 0.0)
		ov.append(Minv * (Tinv * wb))
		if has_n:
			var rn: Vector3 = R * (rec[1] as Vector3)
			var wn: Vector3 = nleft * rn.x + Vector3.UP * rn.y + ctan * rn.z
			on.append((Mb_inv * (Tb_inv * wn)).normalized())
		if has_uv:
			ouv.append(rec[2])
		if has_uv2:
			ouv2.append(rec[3])
		if has_col:
			ocol.append(rec[4])
		if has_tan:
			var tt: PackedFloat32Array = rec[5]
			if tt.size() >= 4:
				otan.append_array(tt)
			else:
				otan.append_array(PackedFloat32Array([0.0, 0.0, 0.0, 1.0]))


# Read a .glb model at runtime (embedded textures; no editor import needed).
static func load_model(path: String) -> Node3D:
	if path == "" or not FileAccess.file_exists(path):
		return null
	var doc := GLTFDocument.new()
	var st := GLTFState.new()
	var err := doc.append_from_file(path, st)
	if err != OK:
		push_warning("station plugin: cannot read model %s (error %d)" % [path, err])
		return null
	var node := doc.generate_scene(st)
	if node == null:
		return null
	_fix_model_textures(node)
	if node is Node3D:
		return node as Node3D
	var wrap := Node3D.new()
	wrap.add_child(node)
	return wrap


# Runtime glTF loading keeps embedded textures without mip maps and with plain
# linear filtering, so model textures shimmer and look pixelated at distance and
# at grazing angles. Build the mip chain once and use anisotropic filtering.
static func _fix_model_textures(node: Node) -> void:
	if node is MeshInstance3D:
		var mesh: Mesh = (node as MeshInstance3D).mesh
		if mesh != null:
			for s in range(mesh.get_surface_count()):
				var mat = mesh.surface_get_material(s)
				if mat is BaseMaterial3D:
					var bm := mat as BaseMaterial3D
					for slot in [BaseMaterial3D.TEXTURE_ALBEDO, BaseMaterial3D.TEXTURE_NORMAL, BaseMaterial3D.TEXTURE_ROUGHNESS,
							BaseMaterial3D.TEXTURE_METALLIC, BaseMaterial3D.TEXTURE_EMISSION, BaseMaterial3D.TEXTURE_ORM]:
						_mip_texture(bm, slot)
					bm.texture_filter = BaseMaterial3D.TEXTURE_FILTER_LINEAR_WITH_MIPMAPS_ANISOTROPIC
	for c in node.get_children():
		_fix_model_textures(c)


static func _mip_texture(mat: BaseMaterial3D, slot: int) -> void:
	var tex: Texture2D = mat.get_texture(slot)
	if tex == null:
		return
	var img: Image = tex.get_image()
	if img == null:
		return
	if img.is_compressed():
		img.decompress()
	if img.has_mipmaps():
		return
	img.generate_mipmaps()
	mat.set_texture(slot, ImageTexture.create_from_image(img))
