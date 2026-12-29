extends RefCounted
# Settings and saves, same user folder layout as the Rust Open World mode.
#
# Config folder: $LINUX_TRAINSIM_CONFIG_DIR, else $XDG_CONFIG_HOME, else
#   $HOME/.config, plus "linux-trainsim".
#   settings.ron  player settings (quality, sound volume, camera, FPS counter,
#                 mouse sensitivity, last route / train / start point)
#   save.ron      last session, format version 2 (written atomically)
# Open world data folder: $LINUX_TRAINSIM_OPENWORLD_DIR, else $XDG_DATA_HOME,
#   else $HOME/.local/share, plus "linux-trainsim/openworld".
#   map/last_area.txt  "lat,lon,lat,lon" of the last route
#
# Both files are RON text, the same names as the Rust mode uses, so the two
# modes share the same folders and read each other's files.

const SAVE_VERSION := 2
const QUALITIES := ["Low", "Medium", "High"]
const CAMERAS := ["Chase", "Cab", "Side"]
const CAMERA_KEYS := {"Chase": "chase", "Cab": "cab", "Side": "side"}
const CAMERA_NAMES := {"chase": "Chase", "cab": "Cab", "side": "Side"}
const SPEED_UNITS := ["Kmh", "Mph"]

var settings: Dictionary = {}
var save: Dictionary = {}  # empty when there is no valid saved session
var save_message := "No saved session yet."


func _init() -> void:
	settings = default_settings()
	load_settings()
	reload_save()


static func default_settings() -> Dictionary:
	return {
		"quality": "Medium",
		"master_volume": 0.8,
		"mouse_sensitivity": 1.0,
		"camera_mode": "Chase",
		"show_fps": false,
		"enforce_speed_limit": true,
		"speed_unit": "Kmh",
		"selected_route": 0,
		"selected_train": 1,
		"selected_activity": 0,
		"selected_start": "",
		"time_of_day": 12.0,
		"weather": "Clear",
	}


static func _env(name: String) -> String:
	return OS.get_environment(name).strip_edges()


func config_dir() -> String:
	var d := _env("LINUX_TRAINSIM_CONFIG_DIR")
	if d != "":
		return d
	var base := _env("XDG_CONFIG_HOME")
	if base == "":
		var home := _env("HOME")
		base = home.path_join(".config") if home != "" else ".config"
	return base.path_join("linux-trainsim")


func data_dir() -> String:
	var d := _env("LINUX_TRAINSIM_OPENWORLD_DIR")
	if d != "":
		return d
	var base := _env("XDG_DATA_HOME")
	if base == "":
		var home := _env("HOME")
		base = home.path_join(".local/share") if home != "" else ".local/share"
	return base.path_join("linux-trainsim").path_join("openworld")


func settings_path() -> String:
	return config_dir().path_join("settings.ron")


func save_path() -> String:
	return config_dir().path_join("save.ron")


func last_area_path() -> String:
	return data_dir().path_join("map").path_join("last_area.txt")


# --- small RON reader / writer (flat struct of scalars and lists) ----------

static func _strip_comments(text: String) -> String:
	var out := ""
	for line in text.split("\n"):
		var idx := line.find("//")
		if idx >= 0:
			line = line.substr(0, idx)
		out += line + "\n"
	return out


static func _parse_scalar(v: String) -> Variant:
	v = v.strip_edges()
	if v.begins_with("\""):
		var end := v.rfind("\"")
		if end > 0:
			return v.substr(1, end - 1).replace("\\\"", "\"").replace("\\\\", "\\")
		return v
	if v == "true":
		return true
	if v == "false":
		return false
	if v.begins_with("Some(") and v.ends_with(")"):
		return _parse_scalar(v.substr(5, v.length() - 6))
	if v == "None":
		return null
	if v.begins_with("[") and v.ends_with("]"):
		var arr: Array = []
		var inner := v.substr(1, v.length() - 2).strip_edges()
		if inner != "":
			for part in inner.split(","):
				arr.append(_parse_scalar(part))
		return arr
	if v.is_valid_int():
		return int(v)
	if v.is_valid_float():
		return float(v)
	return v


# Read the top-level fields of a RON struct: "( key: value, ... )".
static func parse_ron(text: String) -> Dictionary:
	var out := {}
	var s := _strip_comments(text).strip_edges()
	if s.begins_with("("):
		s = s.substr(1)
	if s.ends_with(")"):
		s = s.substr(0, s.length() - 1)
	var depth := 0
	var in_str := false
	var cur := ""
	var parts: Array = []
	for i in range(s.length()):
		var ch := s[i]
		if in_str:
			cur += ch
			if ch == "\"" and (i == 0 or s[i - 1] != "\\"):
				in_str = false
			continue
		if ch == "\"":
			in_str = true
			cur += ch
			continue
		if ch == "(" or ch == "[" or ch == "{":
			depth += 1
		elif ch == ")" or ch == "]" or ch == "}":
			depth -= 1
		if ch == "," and depth == 0:
			parts.append(cur)
			cur = ""
			continue
		cur += ch
	if cur.strip_edges() != "":
		parts.append(cur)
	for p in parts:
		var idx: int = p.find(":")
		if idx < 0:
			continue
		var k: String = p.substr(0, idx).strip_edges()
		if k != "":
			out[k] = _parse_scalar(p.substr(idx + 1))
	return out


static func _quoted(s: String) -> String:
	return "\"" + s.replace("\\", "\\\\").replace("\"", "\\\"") + "\""


static func _fnum(v: float) -> String:
	# RON floats always carry a decimal point.
	var s := "%.4f" % v
	while s.ends_with("0") and not s.ends_with(".0"):
		s = s.substr(0, s.length() - 1)
	return s


static func _fmt_list(name: String, values: Array) -> String:
	if values.is_empty():
		return name + ": [],"
	return name + ": [" + ", ".join(PackedStringArray(values)) + "],"


# --- settings ---------------------------------------------------------------

func load_settings() -> void:
	settings = default_settings()
	var path := settings_path()
	if not FileAccess.file_exists(path):
		return
	var text := FileAccess.get_file_as_string(path)
	if text.strip_edges() == "":
		return
	var d := parse_ron(text)
	if d.is_empty():
		push_warning("Settings: invalid config (%s); using default settings" % path)
		return
	for k in d.keys():
		if settings.has(k) and d[k] != null:
			settings[k] = d[k]
	_sanitize()


func _sanitize() -> void:
	var mv: float = float(settings.get("master_volume", 0.8))
	settings["master_volume"] = clampf(mv, 0.0, 1.0) if is_finite(mv) else 0.8
	var ms: float = float(settings.get("mouse_sensitivity", 1.0))
	settings["mouse_sensitivity"] = clampf(ms, 0.2, 4.0) if is_finite(ms) else 1.0
	if not QUALITIES.has(str(settings.get("quality", "Medium"))):
		settings["quality"] = "Medium"
	if not CAMERAS.has(str(settings.get("camera_mode", "Chase"))):
		settings["camera_mode"] = "Chase"
	if not SPEED_UNITS.has(str(settings.get("speed_unit", "Kmh"))):
		settings["speed_unit"] = "Kmh"
	settings["show_fps"] = bool(settings.get("show_fps", false))
	settings["enforce_speed_limit"] = bool(settings.get("enforce_speed_limit", true))
	settings["selected_route"] = maxi(0, int(settings.get("selected_route", 0)))
	settings["selected_train"] = maxi(0, int(settings.get("selected_train", 1)))
	settings["selected_activity"] = maxi(0, int(settings.get("selected_activity", 0)))
	settings["selected_start"] = str(settings.get("selected_start", ""))
	var tod: float = float(settings.get("time_of_day", 12.0))
	settings["time_of_day"] = fposmod(tod, 24.0) if is_finite(tod) else 12.0
	settings["weather"] = str(settings.get("weather", "Clear"))


func encode_settings() -> String:
	_sanitize()
	var lines: Array = ["("]
	lines.append("    quality: %s," % str(settings["quality"]))
	lines.append("    master_volume: %s," % _fnum(float(settings["master_volume"])))
	lines.append("    mouse_sensitivity: %s," % _fnum(float(settings["mouse_sensitivity"])))
	lines.append("    camera_mode: %s," % _quoted(str(settings["camera_mode"])))
	lines.append("    show_fps: %s," % ("true" if bool(settings["show_fps"]) else "false"))
	lines.append("    enforce_speed_limit: %s," % ("true" if bool(settings["enforce_speed_limit"]) else "false"))
	lines.append("    speed_unit: %s," % str(settings["speed_unit"]))
	lines.append("    selected_route: %d," % int(settings["selected_route"]))
	lines.append("    selected_train: %d," % int(settings["selected_train"]))
	lines.append("    selected_activity: %d," % int(settings["selected_activity"]))
	lines.append("    selected_start: %s," % _quoted(str(settings["selected_start"])))
	lines.append("    time_of_day: %s," % _fnum(float(settings["time_of_day"])))
	lines.append("    weather: %s," % str(settings["weather"]))
	lines.append(")")
	return "\n".join(PackedStringArray(lines)) + "\n"


func save_settings() -> bool:
	var dir := config_dir()
	var err := DirAccess.make_dir_recursive_absolute(dir)
	if err != OK and not DirAccess.dir_exists_absolute(dir):
		push_warning("Could not create settings folder %s" % dir)
		return false
	var path := settings_path()
	var f := FileAccess.open(path, FileAccess.WRITE)
	if f == null:
		push_warning("Could not save settings to %s" % path)
		return false
	f.store_string(encode_settings())
	f.close()
	return true


# --- saves ------------------------------------------------------------------

static func _finite(v: Variant) -> bool:
	return (v is float or v is int) and is_finite(float(v))


# Short one-line summary for the menu, same shape as the Rust mode's.
func summary() -> String:
	var t: float = float(save.get("in_game_time_s", 0.0))
	var minutes: int = int(floor(t / 60.0))
	var seconds: int = int(floor(fposmod(t, 60.0)))
	var hour: float = fposmod(float(save.get("time_of_day", 12.0)), 24.0)
	var hh: int = int(floor(hour))
	var mm: int = int(floor((hour - float(hh)) * 60.0))
	return "%s / %s / %.1f km / %02d:%02d / %02d:%02d" % [str(save.get("route_name", "")), str(save.get("train_name", "")), float(save.get("s_front", 0.0)) / 1000.0, minutes, seconds, hh, mm]


func validate_save(d: Dictionary) -> String:
	if int(d.get("version", 0)) != SAVE_VERSION:
		return "Saved session is in an old format (version %d, this game uses %d). Start a new session." % [int(d.get("version", 0)), SAVE_VERSION]
	if str(d.get("route_name", "")).strip_edges() == "" or str(d.get("train_name", "")).strip_edges() == "":
		return "Saved session has no route or train name."
	if not _finite(d.get("s_front", null)) or float(d.get("s_front", -1.0)) < 0.0:
		return "Saved position is not valid."
	if not _finite(d.get("speed_mps", null)) or absf(float(d.get("speed_mps", 0.0))) > 150.0:
		return "Saved speed is not valid."
	var th := int(d.get("throttle", -1))
	var bk := int(d.get("brake", -1))
	if th < 0 or th > 8:
		return "Saved throttle is not valid."
	if bk < 0 or bk > 5:
		return "Saved brake is not valid."
	if not ["Forward", "Neutral", "Reverse"].has(str(d.get("reverser", ""))):
		return "Saved reverser is not valid."
	var cam := str(d.get("camera_mode", ""))
	if not CAMERA_KEYS.has(cam):
		return "Saved camera is not valid."
	for k in ["chase_yaw", "chase_pitch", "cab_yaw", "cab_pitch", "free_yaw", "free_pitch"]:
		if not _finite(d.get(k, null)):
			return "Saved camera angles are not valid."
	if not _finite(d.get("chase_distance", null)) or float(d.get("chase_distance", 0.0)) < 1.0 or float(d.get("chase_distance", 0.0)) > 300.0:
		return "Saved camera distance is not valid."
	if not _finite(d.get("in_game_time_s", null)) or float(d.get("in_game_time_s", -1.0)) < 0.0:
		return "Saved time is not valid."
	if not _finite(d.get("time_of_day", null)) or float(d.get("time_of_day", -1.0)) < 0.0 or float(d.get("time_of_day", 24.0)) > 24.0:
		return "Saved clock time is not valid."
	return ""


func reload_save() -> void:
	save = {}
	save_message = "No saved session yet."
	var path := save_path()
	if not FileAccess.file_exists(path):
		return
	var text := FileAccess.get_file_as_string(path)
	if not text.contains("version"):
		save_message = "Saved session is in an old format with no version number. Start a new session."
		return
	var d := parse_ron(text)
	var why := validate_save(d)
	if why != "":
		save_message = why
		return
	save = d
	save_message = ""


func encode_save(d: Dictionary) -> String:
	var lines: Array = ["("]
	lines.append("    version: %d," % SAVE_VERSION)
	lines.append("    route_name: %s," % _quoted(str(d.get("route_name", ""))))
	lines.append("    route_index: %d," % int(d.get("route_index", 0)))
	lines.append("    train_name: %s," % _quoted(str(d.get("train_name", ""))))
	lines.append("    train_index: %d," % int(d.get("train_index", 1)))
	lines.append("    start_point: %s," % _quoted(str(d.get("start_point", ""))))
	lines.append("    s_front: %s," % _fnum(float(d.get("s_front", 0.0))))
	lines.append("    speed_mps: %s," % _fnum(float(d.get("speed_mps", 0.0))))
	lines.append("    throttle: %d," % int(d.get("throttle", 0)))
	lines.append("    brake: %d," % int(d.get("brake", 0)))
	lines.append("    reverser: %s," % _quoted(str(d.get("reverser", "Forward"))))
	lines.append("    camera_mode: %s," % _quoted(str(d.get("camera_mode", "Chase"))))
	lines.append("    chase_yaw: %s," % _fnum(float(d.get("chase_yaw", 0.0))))
	lines.append("    chase_pitch: %s," % _fnum(float(d.get("chase_pitch", 0.3))))
	lines.append("    chase_distance: %s," % _fnum(float(d.get("chase_distance", 24.0))))
	lines.append("    cab_yaw: %s," % _fnum(float(d.get("cab_yaw", 0.0))))
	lines.append("    cab_pitch: %s," % _fnum(float(d.get("cab_pitch", -0.02))))
	lines.append("    free_pos: None,")
	lines.append("    free_yaw: %s," % _fnum(float(d.get("free_yaw", 0.0))))
	lines.append("    free_pitch: %s," % _fnum(float(d.get("free_pitch", 0.0))))
	lines.append("    drive_mode: %s," % _quoted(str(d.get("drive_mode", "Explore"))))
	lines.append("    in_game_time_s: %s," % _fnum(float(d.get("in_game_time_s", 0.0))))
	lines.append("    car_s_m: [],")
	lines.append("    car_speed_mps: [],")
	lines.append("    coupler_slack_m: [],")
	lines.append("    brake_pipe_psi: [],")
	lines.append("    brake_cylinder_psi: [],")
	lines.append("    tilt_rad: [],")
	lines.append("    brake_command: %s," % _fnum(float(d.get("brake_command", 0.0))))
	lines.append("    time_of_day: %s," % _fnum(float(d.get("time_of_day", 12.0))))
	lines.append("    weather: %s," % str(d.get("weather", "Clear")))
	lines.append("    branch_switches: [],")
	lines.append(")")
	return "\n".join(PackedStringArray(lines)) + "\n"


# Write save.ron; the old file is only replaced after the new one is written.
func write_save(d: Dictionary) -> bool:
	var why := validate_save(d)
	if why != "":
		push_warning("Save not written: %s" % why)
		return false
	var dir := config_dir()
	var err := DirAccess.make_dir_recursive_absolute(dir)
	if err != OK and not DirAccess.dir_exists_absolute(dir):
		push_warning("Could not create save folder %s" % dir)
		return false
	var path := save_path()
	var tmp := path + ".tmp"
	var f := FileAccess.open(tmp, FileAccess.WRITE)
	if f == null:
		push_warning("Could not write save: %s" % tmp)
		return false
	f.store_string(encode_save(d))
	f.close()
	err = DirAccess.rename_absolute(tmp, path)
	if err != OK:
		push_warning("Could not replace save: %s" % path)
		return false
	save = d.duplicate(true)
	save_message = ""
	return true


# Remember the area of the start point (start and end lat/lon), same file as
# the Rust mode's map uses to open on the last route.
func save_last_area(point: Dictionary) -> void:
	var lat: float = float(point.get("lat", 0.0))
	var lon: float = float(point.get("lon", 0.0))
	var lat2: float = float(point.get("lat2", NAN))
	var lon2: float = float(point.get("lon2", NAN))
	if is_nan(lat2) or is_nan(lon2):
		var heading: float = deg_to_rad(float(point.get("heading_deg", 0.0)))
		var dist_m: float = maxf(1000.0, float(point.get("length_km", 10.0)) * 1000.0)
		var dlat: float = cos(heading) * dist_m / 111320.0
		var dlon: float = sin(heading) * dist_m / (111320.0 * maxf(0.1, cos(deg_to_rad(lat))))
		lat2 = clampf(lat + dlat, -89.9, 89.9)
		lon2 = fposmod(lon + dlon + 180.0, 360.0) - 180.0
	var path := last_area_path()
	var dir := path.get_base_dir()
	var err := DirAccess.make_dir_recursive_absolute(dir)
	if err != OK and not DirAccess.dir_exists_absolute(dir):
		return
	var text := "%.5f,%.5f,%.5f,%.5f\n" % [lat, lon, lat2, lon2]
	var tmp := path + ".tmp"
	var f := FileAccess.open(tmp, FileAccess.WRITE)
	if f == null:
		return
	f.store_string(text)
	f.close()
	DirAccess.rename_absolute(tmp, path)
