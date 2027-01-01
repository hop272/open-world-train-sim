extends RefCounted
## Editable tile format: validation, zip loading and manifest parsing.
##
## A tile is one 500 m chunk along the route. Its zip holds:
##   tile.json     manifest: id, version, world_position, entries
##   preview.png   one preview picture
##   credits.txt   where the content and textures came from
##   station/      optional station plugin folder (existing station format)
##   *.glb         optional entry models (buildings, roads, track_detail, ground)
##
## Tile files are read from the user data folder, never from the game repo.
## The format is documented in res://TILES.md and res://tiles/*.schema.json.

const StationPlugin = preload("res://station_plugins/station_plugin.gd")

const SCHEMA_VERSION := 1
const MODEL_MAX_BYTES := 64 * 1024 * 1024
const PREVIEW_MAX_BYTES := 4 * 1024 * 1024
const ZIP_MAX_BYTES := 128 * 1024 * 1024
const ZIP_MAX_TOTAL_BYTES := 384 * 1024 * 1024
const ZIP_MAX_FILES := 512
const ID_PATTERN := "^[a-z0-9][a-z0-9._-]{1,63}$"

const ALLOWED_FIELDS := [
	"schema", "id", "name", "author", "version", "licence", "game_version",
	"world_position", "entries", "stations", "description", "preview", "credits",
]
const ALLOWED_KINDS := ["station", "buildings", "roads", "track_detail", "ground"]
const GLB_KINDS := ["buildings", "roads", "track_detail", "ground"]


static func game_version() -> String:
	return StationPlugin.game_version()


static func normalize_station_name(raw: String) -> String:
	return StationPlugin.normalize_station_name(raw)


static func _is_number(v: Variant) -> bool:
	return (v is int or v is float) and is_finite(float(v))


static func _plain_file_name(d: Dictionary, key: String, def: String, errors: Array, suffix: String) -> String:
	if not d.has(key):
		return def
	var v: Variant = d[key]
	if not (v is String):
		errors.append("%s: must be a file name string" % key)
		return ""
	var s := str(v)
	if s == "" or s.find("/") >= 0 or s.find("\\") >= 0 or s.find("..") >= 0:
		errors.append("%s: must be a plain file name inside the tile folder (got '%s')" % [key, s])
		return ""
	if not s.to_lower().ends_with(suffix):
		errors.append("%s: must end with %s" % [key, suffix])
		return ""
	return s


static func _safe_folder_name(d: Dictionary, key: String, errors: Array) -> String:
	if not d.has(key):
		errors.append("%s: missing (folder holding the station plugin)" % key)
		return ""
	var v: Variant = d[key]
	if not (v is String):
		errors.append("%s: must be a folder name string" % key)
		return ""
	var s := str(v).strip_edges()
	if s == "" or s.begins_with("/") or s.find("\\") >= 0 or s.find("..") >= 0:
		errors.append("%s: must be a safe relative folder inside the tile (got '%s')" % [key, s])
		return ""
	if s.ends_with("/"):
		s = s.substr(0, s.length() - 1)
	if s == "":
		errors.append("%s: must not be empty" % key)
	return s


# Validate tile.json fields. Returns plain-word errors with the field path.
static func validate_manifest(data: Variant) -> Array:
	var errors: Array = []
	if not (data is Dictionary):
		errors.append("tile.json: the top level must be a JSON object")
		return errors
	var d: Dictionary = data
	for k in d.keys():
		if not ALLOWED_FIELDS.has(str(k)):
			errors.append("tile.json: unknown field '%s'" % str(k))
	if not d.has("schema"):
		errors.append("schema: missing (must be %d)" % SCHEMA_VERSION)
	elif not StationPlugin._is_intlike(d["schema"]) or int(d["schema"]) != SCHEMA_VERSION:
		errors.append("schema: must be %d" % SCHEMA_VERSION)
	for key in ["id", "name", "author", "version", "licence", "game_version"]:
		if not d.has(key):
			errors.append("%s: missing" % key)
		elif not (d[key] is String) or str(d[key]).strip_edges() == "":
			errors.append("%s: must not be empty" % key)
	var id := str(d.get("id", "")).strip_edges()
	if id != "" and not StationPlugin._matches(id, ID_PATTERN):
		errors.append("id: '%s' must be a lower-case id (a-z, 0-9, '.', '_', '-'; 2 to 64 characters)" % id)
	var ver := str(d.get("version", "")).strip_edges()
	if ver != "" and StationPlugin.parse_semver(ver).is_empty():
		errors.append("version: '%s' must be X.Y.Z (for example 1.0.0)" % ver)
	var gv := str(d.get("game_version", "")).strip_edges()
	if gv != "":
		var chk := StationPlugin.check_version_requirement(gv, "1.0.0")
		if str(chk.get("error", "")).find("has a bad version") >= 0:
			errors.append("game_version: %s" % str(chk["error"]))
	if d.has("description") and not (d["description"] is String):
		errors.append("description: must be a string")

	if d.has("stations"):
		if not (d["stations"] is Array):
			errors.append("stations: must be a list of station names")
		else:
			var sa: Array = d["stations"]
			for i in range(sa.size()):
				if not (sa[i] is String) or str(sa[i]).strip_edges() == "":
					errors.append("stations[%d]: must be a non-empty station name" % i)

	if not d.has("world_position"):
		errors.append("world_position: missing (x, y, z in game metres)")
	elif not (d["world_position"] is Dictionary):
		errors.append("world_position: must be an object with x, y and z")
	else:
		var wp: Dictionary = d["world_position"]
		for k in wp.keys():
			if not ["x", "y", "z"].has(str(k)):
				errors.append("world_position.%s: unknown field" % str(k))
		for axis in ["x", "y", "z"]:
			if not wp.has(axis):
				errors.append("world_position.%s: missing" % axis)
			elif not _is_number(wp[axis]):
				errors.append("world_position.%s: must be a number" % axis)

	if not d.has("entries"):
		errors.append("entries: missing (at least one of station, buildings, roads, track_detail, ground)")
	elif not (d["entries"] is Array):
		errors.append("entries: must be a list")
	else:
		var arr: Array = d["entries"]
		if arr.is_empty():
			errors.append("entries: must list at least one entry")
		var seen := {}
		for i in range(arr.size()):
			var raw: Variant = arr[i]
			var p := "entries[%d]" % i
			if not (raw is Dictionary):
				errors.append("%s: must be an object" % p)
				continue
			var e: Dictionary = raw
			for k in e.keys():
				if not ["kind", "file", "dir"].has(str(k)):
					errors.append("%s: unknown field '%s'" % [p, str(k)])
			var kind := ""
			if not e.has("kind"):
				errors.append("%s.kind: missing" % p)
			elif not (e["kind"] is String):
				errors.append("%s.kind: must be a string" % p)
			else:
				kind = str(e["kind"]).strip_edges()
				if not ALLOWED_KINDS.has(kind):
					errors.append("%s.kind: '%s' is not one of station, buildings, roads, track_detail, ground" % [p, kind])
			if kind != "" and ALLOWED_KINDS.has(kind):
				if seen.has(kind):
					errors.append("%s.kind: duplicate entry for '%s' (one entry per kind)" % [p, kind])
				seen[kind] = true
				if kind == "station":
					if e.has("file"):
						errors.append("%s.file: a station entry uses 'dir' (a station plugin folder), not 'file'" % p)
					_safe_folder_name(e, "dir", errors)
				else:
					if e.has("dir"):
						errors.append("%s.dir: only a station entry uses 'dir'; this entry needs 'file'" % p)
					_plain_file_name(e, "file", "", errors, ".glb")

	_plain_file_name(d, "preview", "preview.png", errors, ".png")
	_plain_file_name(d, "credits", "credits.txt", errors, ".txt")
	return errors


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


static func _check_glb(path: String, label: String, errors: Array) -> void:
	var sz := _file_size(path)
	if sz < 0:
		errors.append("%s: file missing in the tile folder" % label)
	elif sz == 0:
		errors.append("%s: file is empty (0 bytes)" % label)
	elif sz > MODEL_MAX_BYTES:
		errors.append("%s: file is too large (%d bytes; limit %d)" % [label, sz, MODEL_MAX_BYTES])
	else:
		var f := FileAccess.open(path, FileAccess.READ)
		var hb := f.get_buffer(12) if f != null else PackedByteArray()
		if f != null:
			f.close()
		if hb.size() < 12 or hb.slice(0, 4).get_string_from_ascii() != "glTF":
			errors.append("%s: not a binary glTF (.glb) file (bad magic)" % label)
		else:
			var version := int(hb[4]) | (int(hb[5]) << 8) | (int(hb[6]) << 16) | (int(hb[7]) << 24)
			if version != 2:
				errors.append("%s: glTF version %d is not supported (need 2)" % [label, version])


# Load and validate one tile folder. Returns:
#   {"ok": bool, "errors": [String], "tile": Dictionary}
# The tile dictionary has the manifest fields, resolved entry paths and the
# validated station plugin dictionary for a station entry.
static func validate_folder(dir: String) -> Dictionary:
	var errors: Array = []
	var manifest_path := dir.path_join("tile.json")
	if not FileAccess.file_exists(manifest_path):
		errors.append("tile.json: missing in %s" % dir)
		return {"ok": false, "errors": errors, "tile": {}}
	var text := FileAccess.get_file_as_string(manifest_path)
	var parser := JSON.new()
	var perr := parser.parse(text)
	if perr != OK:
		errors.append("tile.json: not valid JSON at line %d: %s" % [parser.get_error_line(), parser.get_error_message()])
		return {"ok": false, "errors": errors, "tile": {}}
	var data: Variant = parser.data
	errors = validate_manifest(data)
	if not errors.is_empty():
		return {"ok": false, "errors": errors, "tile": {}}
	var d: Dictionary = data
	var preview_name := str(d.get("preview", "preview.png"))
	var credits_name := str(d.get("credits", "credits.txt"))
	var preview_path := dir.path_join(preview_name)
	var psize := _file_size(preview_path)
	if psize < 0:
		errors.append("%s: file missing in the tile folder" % preview_name)
	elif psize == 0:
		errors.append("%s: file is empty (0 bytes)" % preview_name)
	elif psize > PREVIEW_MAX_BYTES:
		errors.append("%s: file is too large (%d bytes; limit %d)" % [preview_name, psize, PREVIEW_MAX_BYTES])
	elif not _has_magic(preview_path, PackedByteArray([137, 80, 78, 71, 13, 10, 26, 10])):
		errors.append("%s: not a PNG picture" % preview_name)
	var credits_path := dir.path_join(credits_name)
	var csize := _file_size(credits_path)
	if csize < 0:
		errors.append("%s: file missing in the tile folder" % credits_name)
	elif csize == 0 or FileAccess.get_file_as_string(credits_path).strip_edges() == "":
		errors.append("%s: file is empty; say where the tile content and textures came from" % credits_name)

	var entries_out: Array = []
	for raw in d["entries"]:
		var e: Dictionary = raw
		var kind := str(e["kind"])
		if kind == "station":
			var sub := str(e["dir"])
			var sres := StationPlugin.validate_folder(dir.path_join(sub))
			if not bool(sres.get("ok", false)):
				for msg in sres.get("errors", []):
					errors.append("station (%s): %s" % [sub, str(msg)])
				continue
			var plugin: Dictionary = sres["plugin"]
			entries_out.append({"kind": kind, "dir": sub, "plugin": plugin})
		else:
			var fname := str(e["file"])
			_check_glb(dir.path_join(fname), fname, errors)
			entries_out.append({"kind": kind, "file": fname, "path": dir.path_join(fname)})
	if not errors.is_empty():
		return {"ok": false, "errors": errors, "tile": {}}

	var gv := str(d["game_version"]).strip_edges()
	var vchk := StationPlugin.check_version_requirement(gv, game_version())
	var wp: Dictionary = d["world_position"]
	var station_names: Array = []
	for s in d.get("stations", []):
		station_names.append(str(s).strip_edges())
	var tile := {
		"schema": SCHEMA_VERSION,
		"id": str(d["id"]).strip_edges(),
		"name": str(d["name"]).strip_edges(),
		"author": str(d["author"]).strip_edges(),
		"version": str(d["version"]).strip_edges(),
		"licence": str(d["licence"]).strip_edges(),
		"game_version": gv,
		"stations": station_names,
		"description": str(d.get("description", "")),
		"world_position": {"x": float(wp["x"]), "y": float(wp["y"]), "z": float(wp["z"])},
		"entries": entries_out,
		"preview": preview_name,
		"credits": credits_name,
		"preview_path": preview_path,
		"credits_path": credits_path,
		"dir": dir,
		"game_compatible": bool(vchk.get("ok", false)),
		"compatible_note": str(vchk.get("error", "")),
	}
	return {"ok": true, "errors": [], "tile": tile}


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


# Validate and unpack a tile zip into dest_dir (which is replaced). Entries may
# sit at the zip top level or inside one top-level folder. Unsafe paths are
# refused before anything is written.
static func load_zip(zip_path: String, dest_dir: String) -> Dictionary:
	var errors: Array = []
	if not FileAccess.file_exists(zip_path):
		return {"ok": false, "errors": ["%s: zip file is missing" % zip_path], "tile": {}}
	var zsize := _file_size(zip_path)
	if zsize > ZIP_MAX_BYTES:
		return {"ok": false, "errors": ["%s: zip is too large (%d bytes; limit %d)" % [zip_path.get_file(), zsize, ZIP_MAX_BYTES]], "tile": {}}
	var zip := ZIPReader.new()
	var zerr := zip.open(zip_path)
	if zerr != OK:
		return {"ok": false, "errors": ["%s: not a valid zip file (error %d)" % [zip_path.get_file(), zerr]], "tile": {}}
	var names := zip.get_files()
	if names.size() > ZIP_MAX_FILES:
		zip.close()
		return {"ok": false, "errors": ["%s: too many files in the zip (%d; limit %d)" % [zip_path.get_file(), names.size(), ZIP_MAX_FILES]], "tile": {}}
	var prefix := ""
	var has_root := false
	for n in names:
		if str(n) == "tile.json":
			has_root = true
		if not _zip_entry_safe(str(n)):
			zip.close()
			return {"ok": false, "errors": ["%s: unsafe path in zip: %s" % [zip_path.get_file(), str(n)]], "tile": {}}
	if not has_root:
		var tops: Array[String] = []
		for n in names:
			var s := str(n)
			if s.ends_with("/"):
				continue
			var slash := s.find("/")
			if slash > 0 and s.substr(slash + 1) == "tile.json":
				tops.append(s.substr(0, slash + 1))
		if tops.size() == 1:
			prefix = tops[0]
		else:
			zip.close()
			return {"ok": false, "errors": ["%s: tile.json missing at the zip top level" % zip_path.get_file()], "tile": {}}
	if DirAccess.dir_exists_absolute(dest_dir):
		StationPlugin._remove_dir_recursive(dest_dir)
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
			StationPlugin._remove_dir_recursive(dest_dir)
			return {"ok": false, "errors": ["%s: unpacked zip is too large (limit %d bytes)" % [zip_path.get_file(), ZIP_MAX_TOTAL_BYTES]], "tile": {}}
		var out_path := dest_dir.path_join(rel)
		DirAccess.make_dir_recursive_absolute(out_path.get_base_dir())
		var f := FileAccess.open(out_path, FileAccess.WRITE)
		if f == null:
			zip.close()
			StationPlugin._remove_dir_recursive(dest_dir)
			return {"ok": false, "errors": ["%s: cannot write %s" % [zip_path.get_file(), out_path]], "tile": {}}
		f.store_buffer(bytes)
		f.close()
	zip.close()
	var res := validate_folder(dest_dir)
	if bool(res.get("ok", false)):
		res["tile"]["zip"] = zip_path
	return res


static func load_model(path: String) -> Node3D:
	return StationPlugin.load_model(path)
