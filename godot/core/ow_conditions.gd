extends Node
## Open World time of day and weather conditions (port of the Rust
## src/openworld/conditions.rs and weather.rs logic, written fresh in GDScript).
##
## The settings choice (ow_time_mode / ow_fixed_hour / ow_start_hour /
## ow_time_speed and ow_weather_mode / ow_weather_preset / ow_wind_ms /
## ow_visibility_m) is turned into the sky time and weather state that the
## drive, HUD, sky, sun, fog and particles read. Live weather comes from
## Open-Meteo; the last good report is cached at weather/last.json.

const OPEN_METEO_URL := "https://api.open-meteo.com/v1/forecast"
const WEATHER_CREDIT := "Weather data by Open-Meteo.com (CC BY 4.0)"
const WEATHER_REFRESH_SECS := 720.0
const WEATHER_BLEND_SECS := 8.0
const WEATHER_PRESETS := ["clear", "partly cloudy", "overcast", "rain", "heavy rain", "snow", "fog", "thunder"]
const OW_CLOCK_SPEEDS := [1.0, 2.0, 5.0, 10.0, 30.0, 60.0, 120.0, 300.0, 600.0, 1800.0, 3600.0]
const MENU_WEATHER_TO_PRESET := {"Clear": "clear", "Rain": "rain", "Fog": "fog", "Snow": "snow"}
const KINDS := ["Clear", "Cloud", "Drizzle", "Rain", "Showers", "Snow", "Thunder", "Fog"]

var store = null
var lat := 56.11965
var lon := -3.9343
var elapsed_s := 0.0
var last_time_mode := "Live"
var time := {"doy": 172.0, "hour_utc": 13.0, "local_hour": null, "local_time": 13.0}
var time_label := "Live real time"
var tz_offset_s := 0
var preset_name := "clear"
var weather_state := {}
var shown := {}
var live_state = null
var manual_state = null
var status := "Live weather: waiting for first report"
var last_error := ""
var offline := false
var injected := false
var pending := false
var observation_time := ""
var surface := {"wet": 0.0, "snow": 0.0}
var _from := {}
var _to := {}
var _blend := 1.0
var _http: HTTPRequest = null
var _req_lat := 0.0
var _req_lon := 0.0
var _since_fetch := 0.0
var _ready_once := false


static func smooth(t: float) -> float:
	t = clampf(t, 0.0, 1.0)
	return t * t * (3.0 - 2.0 * t)


static func format_time_of_day(hours: float) -> String:
	var total: int = int(round(fposmod(hours, 24.0) * 60.0)) % 1440
	return "%02d:%02d" % [total / 60, total % 60]


static func format_clock_speed(speed: float) -> String:
	var s: float = maxf(speed, 0.0)
	var rate := ""
	if absf(s / 3600.0) >= 1.0:
		rate = "%.0f h/s" % (s / 3600.0)
	elif absf(s / 60.0) >= 1.0:
		rate = "%.0f min/s" % (s / 60.0)
	elif absf(s - 1.0) < 0.05:
		rate = "real time"
	else:
		rate = "%.2f s/s" % s
	if absf(s - 1.0) < 0.05:
		return "%dx (real time)" % int(round(s))
	return "%dx (%s)" % [int(round(s)), rate]


static func format_visibility(metres: float) -> String:
	if metres >= 1000.0:
		return "%.1f km" % (metres / 1000.0)
	return "%.0f m" % maxf(metres, 0.0)


static func preset_label(name: String) -> String:
	match name.strip_edges().to_lower():
		"clear":
			return "Clear"
		"partly cloudy", "partly-cloudy", "partly_cloudy":
			return "Partly cloudy"
		"overcast", "cloudy", "cloud":
			return "Overcast"
		"drizzle":
			return "Drizzle"
		"rain":
			return "Rain"
		"heavy rain", "heavy-rain", "heavy_rain", "heavyrain":
			return "Heavy rain"
		"showers":
			return "Rain showers"
		"snow":
			return "Snow"
		"fog":
			return "Fog"
		"thunder":
			return "Thunder"
		_:
			var s := name.strip_edges()
			if s == "":
				return ""
			return s.substr(0, 1).to_upper() + s.substr(1)


static func time_choice_label(s: Dictionary) -> String:
	var mode := str(s.get("ow_time_mode", "Live"))
	if mode == "Fixed":
		return "Fixed %s" % format_time_of_day(float(s.get("ow_fixed_hour", 14.0)))
	if mode == "Running":
		return "Running %s @ %s" % [format_time_of_day(float(s.get("ow_start_hour", 8.0))), format_clock_speed(float(s.get("ow_time_speed", 1.0)))]
	return "Live"


static func weather_choice_label(s: Dictionary) -> String:
	if str(s.get("ow_weather_mode", "Live")) == "Preset":
		return preset_label(str(s.get("ow_weather_preset", "clear")))
	return "Live"


static func _state(kind: String, code: int, cloud: float, rain_mm: float, precip_mm: float, snow_cm: float, temp: float, vis: float, humidity: float, wind: float, wind_dir: float, snow_cover: float = 0.0) -> Dictionary:
	return {
		"kind": kind, "code": code, "cloud": cloud, "precip_mm": precip_mm, "rain_mm": rain_mm,
		"snow_cm": snow_cm, "temperature_c": temp, "visibility_m": vis, "humidity": humidity,
		"fog": 0.0, "wind_ms": wind, "wind_dir_deg": wind_dir, "rain_intensity": 0.0,
		"snow_intensity": 0.0, "snow_cover": snow_cover,
	}


static func default_state() -> Dictionary:
	return derive(_state("Clear", 0, 0.05, 0.0, 0.0, 0.0, 12.0, 24000.0, 60.0, 2.0, 240.0))


static func preset(name: String, wind_ms: float = NAN, visibility_m: float = NAN) -> Dictionary:
	var n := name.strip_edges().to_lower()
	var st := {}
	match n:
		"clear":
			st = _state("Clear", 0, 0.03, 0.0, 0.0, 0.0, 12.0, 40000.0, 60.0, 2.0, 240.0)
		"partly cloudy", "partly-cloudy", "partly_cloudy":
			st = _state("Cloud", 2, 0.42, 0.0, 0.0, 0.0, 13.0, 23000.0, 65.0, 3.0, 230.0)
		"cloudy", "overcast", "cloud":
			st = _state("Cloud", 3, 0.92, 0.0, 0.0, 0.0, 10.0, 20000.0, 75.0, 4.0, 250.0)
		"drizzle":
			st = _state("Drizzle", 53, 1.0, 0.4, 0.4, 0.0, 8.0, 9000.0, 92.0, 3.0, 250.0)
		"rain":
			st = _state("Rain", 63, 1.0, 4.0, 4.0, 0.0, 8.0, 4500.0, 95.0, 6.0, 255.0)
		"heavy rain", "heavy-rain", "heavy_rain", "heavyrain":
			st = _state("Rain", 65, 1.0, 12.0, 12.0, 0.0, 7.0, 1500.0, 97.0, 9.0, 250.0)
		"showers":
			st = _state("Showers", 81, 0.9, 3.0, 3.0, 0.0, 9.0, 6000.0, 90.0, 7.0, 260.0)
		"thunder":
			st = _state("Thunder", 95, 1.0, 8.0, 8.0, 0.0, 14.0, 3000.0, 95.0, 12.0, 230.0)
		"fog":
			st = _state("Fog", 45, 1.0, 0.0, 0.0, 0.0, 4.0, 180.0, 99.0, 0.8, 200.0)
		"snow":
			st = _state("Snow", 73, 1.0, 0.0, 1.0, 1.2, -1.5, 1800.0, 94.0, 3.5, 20.0, 0.92)
		_:
			return {}
	if not is_nan(wind_ms):
		st["wind_ms"] = maxf(wind_ms, 0.0)
	if not is_nan(visibility_m):
		st["visibility_m"] = clampf(visibility_m, 40.0, 40000.0)
	return derive(st)


static func derive(st: Dictionary) -> Dictionary:
	var kind := str(st.get("kind", "Clear"))
	var rainy: bool = ["Drizzle", "Rain", "Showers", "Thunder"].has(kind)
	var rate: float = maxf(maxf(float(st.get("rain_mm", 0.0)), float(st.get("precip_mm", 0.0))), 0.0) if rainy else 0.0
	var rain: float = clampf(pow(rate / 6.0, 0.65), 0.0, 1.0) if rate > 0.0 else 0.0
	match kind:
		"Drizzle":
			rain = maxf(rain, 0.22)
		"Rain", "Showers":
			rain = maxf(rain, 0.36)
		"Thunder":
			rain = maxf(rain, 0.6)
	st["rain_intensity"] = clampf(rain, 0.0, 1.0)
	var snow := 0.0
	if kind == "Snow":
		snow = clampf(pow(maxf(float(st.get("snow_cm", 0.0)), 0.0) / 1.5, 0.6), 0.0, 1.0)
		snow = maxf(snow, 0.28)
	elif float(st.get("temperature_c", 12.0)) <= 1.5:
		snow = clampf(pow(maxf(float(st.get("snow_cm", 0.0)), 0.0) / 1.5, 0.6), 0.0, 1.0)
	st["snow_intensity"] = clampf(snow, 0.0, 1.0)
	var vis: float = clampf(float(st.get("visibility_m", 24000.0)), 0.0, 40000.0)
	var fog: float = clampf((1200.0 - vis) / 1000.0, 0.0, 1.0)
	if kind == "Fog":
		fog = maxf(fog, 0.85)
	elif vis < 1500.0 and float(st.get("humidity", 60.0)) >= 95.0:
		fog = maxf(fog, 0.75)
	st["fog"] = clampf(fog, 0.0, 1.0)
	var cover: float = clampf(float(st.get("snow_cover", 0.0)), 0.0, 1.0)
	if kind == "Snow" and float(st.get("temperature_c", 12.0)) <= 0.5:
		cover = maxf(cover, minf(0.25 + 0.55 * float(st["snow_intensity"]), 0.95))
	st["snow_cover"] = cover
	st["cloud"] = clampf(float(st.get("cloud", 0.0)), 0.0, 1.0)
	st["wind_ms"] = maxf(float(st.get("wind_ms", 0.0)), 0.0)
	st["wind_dir_deg"] = fposmod(float(st.get("wind_dir_deg", 0.0)), 360.0)
	return st


static func blend(a: Dictionary, b: Dictionary, t: float) -> Dictionary:
	t = clampf(t, 0.0, 1.0)
	var key_a := _state("Clear", 0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0)
	var out := {}
	for k in key_a.keys():
		if k == "kind":
			out[k] = str(a.get("kind", "Clear")) if t < 0.5 else str(b.get("kind", "Clear"))
		elif k == "code":
			out[k] = int(a.get("code", 0)) if t < 0.5 else int(b.get("code", 0))
		elif k == "wind_dir_deg":
			var da: float = float(a.get("wind_dir_deg", 0.0))
			var db: float = float(b.get("wind_dir_deg", 0.0))
			var dd: float = fposmod(db - da + 540.0, 360.0) - 180.0
			out[k] = fposmod(da + dd * t, 360.0)
		else:
			out[k] = lerpf(float(a.get(k, 0.0)), float(b.get(k, 0.0)), t)
	return out


static func utc_doy_hour(unix: float) -> Array:
	var d: Dictionary = Time.get_datetime_dict_from_unix_time(int(unix))
	var day: int = int(d.get("day", 1))
	var month: int = int(d.get("month", 1))
	var year: int = int(d.get("year", 2026))
	var cum := [0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334]
	var doy: int = cum[clampi(month - 1, 0, 11)] + day
	var leap: bool = (year % 4 == 0 and year % 100 != 0) or year % 400 == 0
	if leap and month > 2:
		doy += 1
	var hour: float = float(d.get("hour", 0)) + float(d.get("minute", 0)) / 60.0 + float(d.get("second", 0)) / 3600.0
	return [float(doy), hour]


static func resolve_time(mode: String, fixed_hour: float, start_hour: float, speed: float, elapsed: float, now_unix: float, lon_deg: float, tz_s: int) -> Dictionary:
	var dh: Array = utc_doy_hour(now_unix)
	var off: float = float(tz_s) / 3600.0 if tz_s != 0 else round(lon_deg / 15.0)
	var dt: Dictionary = {"doy": dh[0], "hour_utc": dh[1], "local_hour": null, "local_time": fposmod(dh[1], 24.0)}
	if mode == "Fixed":
		var local: float = fposmod(fixed_hour, 24.0)
		dt["local_hour"] = local
		dt["hour_utc"] = fposmod(local - off, 24.0)
		dt["local_time"] = local
	elif mode == "Running":
		var local2: float = fposmod(start_hour + elapsed * maxf(speed, 0.0) / 3600.0, 24.0)
		dt["local_hour"] = local2
		dt["hour_utc"] = fposmod(local2 - off, 24.0)
		dt["local_time"] = local2
	else:
		dt["local_time"] = fposmod(dh[1], 24.0)
	return dt


static func now_unix() -> float:
	return float(Time.get_unix_time_from_system())


static func cache_path(data_dir: String) -> String:
	return data_dir.path_join("weather").path_join("last.json")


static func _kind_from_code(code: int) -> String:
	if code == 0 or code == 1:
		return "Clear"
	if code == 2 or code == 3:
		return "Cloud"
	if code == 45 or code == 48:
		return "Fog"
	if code >= 51 and code <= 57:
		return "Drizzle"
	if code >= 61 and code <= 67:
		return "Rain"
	if code >= 71 and code <= 77 or code == 85 or code == 86:
		return "Snow"
	if code >= 80 and code <= 82:
		return "Showers"
	if code >= 95 and code <= 99:
		return "Thunder"
	return "Cloud"


static func _num(v: Variant, fallback: float = 0.0) -> float:
	if v is float or v is int:
		return float(v)
	return fallback


# Parse an Open-Meteo JSON reply. Pure: no network, no clock.
static func parse_open_meteo(text: String, lat_deg: float, lon_deg: float, fetched: float = -1.0) -> Dictionary:
	var root = JSON.parse_string(text)
	if not (root is Dictionary):
		return {"ok": false, "error": "bad Open-Meteo JSON"}
	if root.has("reason"):
		return {"ok": false, "error": "Open-Meteo refused the request: %s" % str(root["reason"])}
	var cur = root.get("current", null)
	if not (cur is Dictionary):
		return {"ok": false, "error": "Open-Meteo reply has no current weather"}
	var code: int = int(round(_num(cur.get("weather_code", 0.0))))
	var kind: String = _kind_from_code(code)
	var wind: float = _num(cur.get("wind_speed_10m", 0.0))
	var units = root.get("current_units", {})
	if units is Dictionary:
		var unit: String = str(units.get("wind_speed_10m", ""))
		if unit.find("km") >= 0:
			wind /= 3.6
		elif unit.find("mph") >= 0:
			wind *= 0.44704
		elif unit.find("kn") >= 0:
			wind *= 0.514444
	var cur_time: String = str(cur.get("time", ""))
	var offset_s: int = int(_num(root.get("utc_offset_seconds", 0.0)))
	var hourly = root.get("hourly", {})
	var times: Array = []
	if hourly is Dictionary and hourly.get("time", null) is Array:
		times = hourly["time"]
	var key: String = cur_time.substr(0, 13)
	var idx := 0
	if not times.is_empty():
		idx = 0
		for i in range(times.size()):
			if str(times[i]).begins_with(key):
				idx = i
				break
		if idx == 0 and not str(times[0]).begins_with(key):
			for i in range(times.size()):
				if str(times[i]) <= cur_time:
					idx = i
	var vis := 24000.0
	for back in range(0, 3):
		if idx - back >= 0:
			var hv = _hourly(hourly, "visibility", idx - back)
			if hv != null and float(hv) > 0.0:
				vis = float(hv)
				break
	var hum: float = _num(cur.get("relative_humidity_2m", NAN), NAN)
	if is_nan(hum):
		var hh = _hourly(hourly, "relative_humidity_2m", idx)
		hum = float(hh) if hh != null else 70.0
	var snow_cm: float = _num(cur.get("snowfall", NAN), NAN)
	if is_nan(snow_cm):
		var hs = _hourly(hourly, "snowfall", idx)
		snow_cm = float(hs) if hs != null else 0.0
	snow_cm = maxf(snow_cm, 0.0)
	var temp: float = _num(cur.get("temperature_2m", 10.0))
	var snow_24h := 0.0
	for i in range(maxi(0, idx - 24), idx + 1):
		var si = _hourly(hourly, "snowfall", i)
		snow_24h += maxf(float(si), 0.0) if si != null else 0.0
	var snow_cover := 0.0
	if temp <= 0.5:
		snow_cover = clampf(snow_24h * 0.35, 0.0, 1.0)
	elif temp <= 2.0:
		snow_cover = clampf(snow_24h * 0.15, 0.0, 0.5)
	var rain_mm: float = maxf(_num(cur.get("rain", 0.0)) + _num(cur.get("showers", 0.0)), 0.0)
	var precip_mm: float = _num(cur.get("precipitation", NAN), NAN)
	if is_nan(precip_mm):
		precip_mm = rain_mm + snow_cm
	precip_mm = maxf(precip_mm, 0.0)
	var cloud: float = clampf(_num(cur.get("cloud_cover", 0.0)) / 100.0, 0.0, 1.0)
	var wdir: float = fposmod(_num(cur.get("wind_direction_10m", 0.0)), 360.0)
	var state: Dictionary = derive(_state(kind, code, cloud, rain_mm, precip_mm, snow_cm, temp, vis, hum, wind, wdir, snow_cover))
	var t_unix: float = fetched if fetched >= 0.0 else now_unix()
	return {
		"ok": true, "error": "",
		"state": state, "utc_offset_s": offset_s, "observation_time": cur_time,
		"lat": lat_deg, "lon": lon_deg, "fetched_unix_s": t_unix,
	}


static func _hourly(hourly: Variant, key: String, idx: int) -> Variant:
	if not (hourly is Dictionary):
		return null
	var arr = hourly.get(key, null)
	if arr is Array and idx >= 0 and idx < arr.size():
		return arr[idx]
	return null


static func open_meteo_url(lat_deg: float, lon_deg: float) -> String:
	return "%s?latitude=%.4f&longitude=%.4f&current=temperature_2m,relative_humidity_2m,precipitation,rain,showers,snowfall,weather_code,cloud_cover,wind_speed_10m,wind_direction_10m&hourly=visibility,relative_humidity_2m,cloud_cover,precipitation,rain,showers,snowfall,weather_code,temperature_2m,wind_speed_10m,wind_direction_10m&past_days=1&forecast_days=1&timezone=auto&wind_speed_unit=ms" % [OPEN_METEO_URL, lat_deg, lon_deg]


# Read the cached report written by this game or by the Rust mode.
static func read_report_file(path: String) -> Dictionary:
	if not FileAccess.file_exists(path):
		return {}
	var txt := FileAccess.get_file_as_string(path)
	var d = JSON.parse_string(txt)
	if not (d is Dictionary):
		print("[conditions] weather cache %s is empty, cut short or not JSON; ignored" % path)
		return {}
	var st = d.get("state", null)
	if not (st is Dictionary):
		print("[conditions] weather cache %s has no weather state; ignored" % path)
		return {}
	if d.has("utc_offset_s"):
		st["_utc_offset_s"] = int(_num(d.get("utc_offset_s", 0.0)))
	st["_observation_time"] = str(d.get("observation_time", ""))
	st["_lat"] = _num(d.get("lat", 0.0))
	st["_lon"] = _num(d.get("lon", 0.0))
	st["_fetched_unix_s"] = _num(d.get("fetched_unix_s", 0.0))
	# Accept Rust serde field names and any kind text.
	var kind := str(st.get("kind", "Clear"))
	for k in KINDS:
		if kind.to_lower() == k.to_lower():
			kind = k
			break
	st["kind"] = kind
	return derive(st)


static func write_report_file(path: String, report: Dictionary) -> bool:
	var dir := path.get_base_dir()
	if DirAccess.make_dir_recursive_absolute(dir) != OK and not DirAccess.dir_exists_absolute(dir):
		return false
	var st: Dictionary = report.get("state", {})
	var key_state := _state("Clear", 0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0)
	var clean := {}
	for k in key_state.keys():
		if st.has(k):
			clean[k] = st[k]
	var doc := {
		"state": clean,
		"utc_offset_s": int(report.get("utc_offset_s", 0)),
		"observation_time": str(report.get("observation_time", "")),
		"lat": float(report.get("lat", 0.0)),
		"lon": float(report.get("lon", 0.0)),
		"fetched_unix_s": int(report.get("fetched_unix_s", 0.0)),
	}
	var tmp := path + ".tmp"
	var f := FileAccess.open(tmp, FileAccess.WRITE)
	if f == null:
		return false
	f.store_string(JSON.stringify(doc))
	f.close()
	return DirAccess.rename_absolute(tmp, path) == OK


# ---- Drive instance ---------------------------------------------------------

func _ready() -> void:
	_http = HTTPRequest.new()
	_http.name = "WeatherHttp"
	_http.timeout = 20.0
	_http.use_threads = true
	add_child(_http)
	_http.request_completed.connect(_on_http_done)


func start_drive(store_obj, lat_deg: float, lon_deg: float) -> void:
	store = store_obj
	lat = lat_deg
	lon = lon_deg
	elapsed_s = 0.0
	last_time_mode = str(store.settings.get("ow_time_mode", "Live")) if store != null else "Live"
	live_state = null
	manual_state = null
	injected = false
	offline = false
	last_error = ""
	observation_time = ""
	tz_offset_s = 0
	_since_fetch = 0.0
	_from = {}
	_to = {}
	_blend = 1.0
	var env_w := OS.get_environment("OW_WEATHER").strip_edges().to_lower()
	if env_w != "":
		var st_env := preset(env_w)
		if not st_env.is_empty():
			manual_state = st_env
			injected = true
			offline = true
			preset_name = env_w
			status = "Injected weather: %s" % env_w
	var off_env := OS.get_environment("OW_WEATHER_OFFLINE").strip_edges().to_lower()
	if off_env != "" and off_env != "0" and off_env != "false" and off_env != "no":
		offline = true
	sync_weather(0.0)
	# Cached report from disk keeps live weather when offline.
	if store != null:
		var rep := read_report_file(cache_path(store.data_dir()))
		if not rep.is_empty():
			live_state = rep.duplicate(true)
			tz_offset_s = int(rep.get("_utc_offset_s", 0))
			observation_time = str(rep.get("_observation_time", ""))
			if manual_state == null:
				_from = _target_live()
				_to = live_state.duplicate(true)
				shown = live_state.duplicate(true)
				_blend = 1.0
				status = "Open-Meteo cache (%s) at %.2f, %.2f" % [observation_time, float(rep.get("_lat", lat)), float(rep.get("_lon", lon))]
	sync_weather(0.0)
	if _conditions_live(store) and not offline and not injected:
		_fetch_live()
	_ready_once = true


func _conditions_live(store_obj) -> bool:
	if store_obj == null:
		return false
	return str(store_obj.settings.get("ow_weather_mode", "Live")) == "Live"


func _target_live() -> Dictionary:
	return live_state.duplicate(true) if live_state != null else default_state()


func _preset_from_settings() -> Dictionary:
	if store == null:
		return {}
	var name := str(store.settings.get("ow_weather_preset", "clear")).strip_edges().to_lower()
	var wind := float(store.settings.get("ow_wind_ms", 2.0))
	var vis := float(store.settings.get("ow_visibility_m", 24000.0))
	var st := preset(name, wind, vis)
	return st


func _fetch_live() -> void:
	if pending or _http == null:
		return
	_req_lat = lat
	_req_lon = lon
	pending = true
	_since_fetch = 0.0
	last_error = ""
	var err := _http.request(open_meteo_url(lat, lon))
	if err != OK:
		pending = false
		last_error = "Open-Meteo request error %d" % err
		status = "Live weather: %s" % last_error
		print("[conditions] %s" % status)


func _on_http_done(result: int, code: int, _headers: PackedStringArray, body: PackedByteArray) -> void:
	pending = false
	last_error = ""
	var txt := body.get_string_from_utf8()
	if result != HTTPRequest.RESULT_SUCCESS:
		last_error = "Open-Meteo network error %d" % result
	elif code != 200:
		last_error = "Open-Meteo HTTP %d" % code
	else:
		var rep: Dictionary = parse_open_meteo(txt, _req_lat, _req_lon)
		if bool(rep.get("ok", false)):
			live_state = rep["state"].duplicate(true)
			tz_offset_s = int(rep.get("utc_offset_s", 0))
			observation_time = str(rep.get("observation_time", ""))
			if store != null:
				write_report_file(cache_path(store.data_dir()), rep)
			print("[conditions] live weather report: %s at %.2f, %.2f (code %d, cloud %.2f, vis %.0f m)" % [str(rep["state"].get("kind", "?")), _req_lat, _req_lon, int(rep["state"].get("code", 0)), float(rep["state"].get("cloud", 0.0)), float(rep["state"].get("visibility_m", 0.0))])
		else:
			last_error = str(rep.get("error", "bad report"))
	if last_error != "":
		print("[conditions] live weather failed: %s" % last_error)
	sync_weather(0.0)


func sync_weather(_dt: float) -> void:
	if store == null:
		return
	var mode := str(store.settings.get("ow_weather_mode", "Live"))
	var want_manual: Dictionary = {}
	var want_name := "live"
	if injected and manual_state != null:
		want_manual = manual_state.duplicate(true)
		want_name = "injected"
	elif mode == "Preset":
		want_manual = _preset_from_settings()
		want_name = str(store.settings.get("ow_weather_preset", "clear")).strip_edges().to_lower()
	if not want_manual.is_empty():
		if manual_state == null or not _same_state(manual_state, want_manual) or preset_name != want_name:
			manual_state = want_manual
			preset_name = want_name
			_from = shown.duplicate(true) if not shown.is_empty() else want_manual.duplicate(true)
			_to = want_manual.duplicate(true)
			_blend = 0.0
			status = "Fixed weather: %s" % preset_label(want_name)
			print("[conditions] %s" % status)
			if shown.is_empty():
				shown = want_manual.duplicate(true)
				_from = want_manual.duplicate(true)
				_blend = 1.0
	else:
		if manual_state != null:
			manual_state = null
			preset_name = "live"
			status = "Live weather" if live_state != null else "Live weather: waiting for first report"
			print("[conditions] %s" % status)
			if live_state != null:
				_from = shown.duplicate(true) if not shown.is_empty() else live_state.duplicate(true)
				_to = live_state.duplicate(true)
				_blend = 0.0
	if shown.is_empty() and not _to.is_empty():
		shown = _to.duplicate(true)
		_from = _to.duplicate(true)
		_blend = 1.0
	if shown.is_empty():
		shown = default_state()
		_from = shown.duplicate(true)
		_to = shown.duplicate(true)
		_blend = 1.0
	weather_state = shown


static func _same_state(a: Dictionary, b: Dictionary) -> bool:
	for k in ["kind", "cloud", "rain_intensity", "snow_intensity", "fog", "visibility_m", "wind_ms", "snow_cover"]:
		if typeof(a.get(k)) == TYPE_STRING or typeof(b.get(k)) == TYPE_STRING:
			if str(a.get(k, "")) != str(b.get(k, "")):
				return false
		elif absf(float(a.get(k, 0.0)) - float(b.get(k, 0.0))) > 0.0001:
			return false
	return true


# Step the conditions by dt seconds and apply the settings choice.
func update(dt: float, store_obj = null) -> Dictionary:
	if store_obj != null:
		store = store_obj
	if store == null:
		return time
	var mode := str(store.settings.get("ow_time_mode", "Live"))
	if mode != last_time_mode:
		elapsed_s = 0.0
		last_time_mode = mode
	if mode == "Running" and dt > 0.0:
		elapsed_s += clampf(dt, 0.0, 0.5)
	var tz: int = tz_offset_s
	if tz == 0 and str(store.settings.get("ow_weather_mode", "Live")) == "Live" and live_state == null:
		tz = 0
	time = resolve_time(mode, float(store.settings.get("ow_fixed_hour", 14.0)), float(store.settings.get("ow_start_hour", 8.0)), float(store.settings.get("ow_time_speed", 1.0)), elapsed_s, now_unix(), lon, tz)
	if injected:
		time_label = "OW_WEATHER hook"
	elif mode == "Fixed":
		time_label = "Fixed %s" % format_time_of_day(float(store.settings.get("ow_fixed_hour", 14.0)))
	elif mode == "Running":
		time_label = "Running from %s at %dx" % [format_time_of_day(float(store.settings.get("ow_start_hour", 8.0))), int(round(float(store.settings.get("ow_time_speed", 1.0))))]
	else:
		time_label = "Live real time"
	# Weather choice can change from the menu, Y key or options.
	sync_weather(0.0)
	if _blend < 1.0:
		_blend = minf(1.0, _blend + dt / WEATHER_BLEND_SECS)
		if _from.is_empty():
			_from = shown.duplicate(true)
		if _to.is_empty():
			_to = shown.duplicate(true)
		shown = blend(_from, _to, smooth(_blend))
		if _blend >= 1.0:
			_from = _to.duplicate(true)
			shown = _to.duplicate(true)
	weather_state = shown
	surface = {"wet": clampf(0.25 + 0.45 * float(shown.get("rain_intensity", 0.0)), 0.0, 0.7) if float(shown.get("rain_intensity", 0.0)) > 0.04 else 0.0, "snow": clampf(float(shown.get("snow_cover", 0.0)), 0.0, 1.0) if float(shown.get("temperature_c", 12.0)) <= 1.5 else 0.0}
	# Live weather refresh while driving (10 to 15 minutes).
	if not offline and not injected and _conditions_live(store):
		_since_fetch += dt
		if not pending and _since_fetch >= WEATHER_REFRESH_SECS:
			_fetch_live()
	return time


# "Weather now" line for Options and pause menu.
func show_now() -> String:
	return status


func time_now_text() -> String:
	var t: Dictionary = time
	return "%s - now %s" % [time_label, format_time_of_day(float(t.get("local_time", 0.0)))]


# F7 / F8: step the fixed hour by half an hour from the time on screen.
func key_time(store_obj, step_hours: float) -> void:
	if store_obj == null:
		return
	store_obj.settings["ow_time_mode"] = "Fixed"
	var base: float = float(time.get("local_time", 0.0))
	var h: float = fposmod(base + step_hours, 24.0)
	store_obj.settings["ow_fixed_hour"] = h
	store_obj.settings["time_of_day"] = h
	store_obj.save_settings()
	print("[conditions] time %s: %s" % ["+" if step_hours > 0.0 else "-", time_choice_label(store_obj.settings)])
	update(0.0, store_obj)


# Y: next weather choice (Live, clear, partly cloudy, overcast, rain,
# heavy rain, snow, fog, thunder). Picking a preset loads its wind/visibility.
func key_weather(store_obj) -> void:
	if store_obj == null:
		return
	var cur := 0
	if str(store_obj.settings.get("ow_weather_mode", "Live")) == "Preset":
		var idx: int = WEATHER_PRESETS.find(str(store_obj.settings.get("ow_weather_preset", "clear")).strip_edges().to_lower())
		cur = 1 + (idx if idx >= 0 else 0)
	var next: int = posmod(cur + 1, 1 + WEATHER_PRESETS.size())
	if next == 0:
		store_obj.settings["ow_weather_mode"] = "Live"
	else:
		var name: String = WEATHER_PRESETS[next - 1]
		store_obj.settings["ow_weather_mode"] = "Preset"
		store_obj.settings["ow_weather_preset"] = name
		var st := preset(name)
		if not st.is_empty():
			store_obj.settings["ow_wind_ms"] = float(st.get("wind_ms", 2.0))
			store_obj.settings["ow_visibility_m"] = float(st.get("visibility_m", 24000.0))
		for wk in ["clear", "rain", "fog", "snow"]:
			if name == wk:
				store_obj.settings["weather"] = wk.capitalize()
	sync_weather(0.0)
	store_obj.save_settings()
	print("[conditions] weather choice: %s" % weather_choice_label(store_obj.settings))
	update(0.0, store_obj)


# Menu Time / Weather helper: set fixed time and one of the 4 Rust states.
static func set_menu_weather(store_obj, weather_name: String) -> void:
	if store_obj == null:
		return
	var w := str(weather_name)
	if not MENU_WEATHER_TO_PRESET.has(w):
		w = "Clear"
	var pname: String = MENU_WEATHER_TO_PRESET[w]
	store_obj.settings["weather"] = w
	store_obj.settings["ow_weather_mode"] = "Preset"
	store_obj.settings["ow_weather_preset"] = pname
	var st := preset(pname)
	if not st.is_empty():
		store_obj.settings["ow_wind_ms"] = float(st.get("wind_ms", 2.0))
		store_obj.settings["ow_visibility_m"] = float(st.get("visibility_m", 24000.0))


static func set_menu_time(store_obj, hour: float) -> void:
	if store_obj == null:
		return
	store_obj.settings["time_of_day"] = fposmod(hour, 24.0)
	store_obj.settings["ow_time_mode"] = "Fixed"
	store_obj.settings["ow_fixed_hour"] = fposmod(hour, 24.0)
