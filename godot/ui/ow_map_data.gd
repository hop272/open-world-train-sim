extends RefCounted
# Data, projection, routing and text helpers for the Open World Mode map
# screen. Ported from the Rust Open World mode (branch main-rc at 110c67de:
# openworld/map.rs, map_data.rs, fetch.rs parse_overpass_rail, graph.rs
# plan_route, basemap.rs, openworld/mod.rs credits).
#
# The Godot build never touches the network. The map reads the real world
# data that is already in the local cache (OW_CACHE): the Overpass JSON files
# osm_<area>.json and the Natural Earth basemap file shipped with the project.

const MAP_W := 1024.0
const MAP_H := 640.0
const MIN_ZOOM := 0.0
const MAX_ZOOM := 18.0
const TILE_DEG := 0.25
const DRIVE_SNAP_STATION_M := 250.0
const PREVIEW_SNAP_STATION_M := 2000.0
const PREVIEW_SNAP_RAIL_M := 500.0
const SNAP_CANDIDATES := 8
const PATH_TIE_BREAK := 0.001
const STATION_ON_DEAD_LINE_M := 250.0

const OSM_CREDIT := "Map data © OpenStreetMap contributors, ODbL 1.0"
const NOMINATIM_CREDIT := "Station search: OpenStreetMap railway station data"
const NATURAL_EARTH_CREDIT := "Basemap: Natural Earth (public domain)"
const DEM_CREDIT := "Elevation: Copernicus DEM GLO-30 © DLR e.V. 2010-2014, Airbus DS GmbH, ESA"
const WEATHER_CREDIT := "Weather data by Open-Meteo.com (CC BY 4.0)"
const MAP_CREDITS := OSM_CREDIT + "\n" + NOMINATIM_CREDIT + "  ·  " + NATURAL_EARTH_CREDIT + "\n" + DEM_CREDIT + "\n" + WEATHER_CREDIT

const DEAD_RAIL_KINDS := ["abandoned", "disused", "dismantled", "razed", "removed", "lifted", "proposed", "construction"]
const DEAD_RAIL_KEYS := ["abandoned:railway", "disused:railway", "razed:railway", "construction:railway", "proposed:railway", "dismantled:railway", "removed:railway"]
const DEAD_RAIL_FLAGS := ["abandoned", "disused", "razed", "dismantled", "removed", "proposed", "construction"]
const RAIL_LINE_KINDS := ["rail", "light_rail", "narrow_gauge", "preserved", "tram", "subway", "funicular", "miniature", "monorail"]


# ------------------------------------------------------------ tag filters ---
static func _has_dead_rail_key(t: Dictionary) -> bool:
	for key in DEAD_RAIL_KEYS:
		if t.has(key):
			var v := str(t[key]).strip_edges()
			if v != "" and v.to_lower() != "no":
				return true
	for key in DEAD_RAIL_FLAGS:
		if t.has(key):
			var v2 := str(t[key]).strip_edges().to_lower()
			if v2 == "yes" or v2 == "rail" or v2 == "true" or v2 == "1":
				return true
	return false


static func _tag_live(t: Dictionary) -> bool:
	if _has_dead_rail_key(t):
		return false
	if not t.has("railway"):
		return false
	return not DEAD_RAIL_KINDS.has(str(t["railway"]).strip_edges())


static func _is_rail_station_tags(t: Dictionary) -> bool:
	if _has_dead_rail_key(t):
		return false
	if t.has("railway") and DEAD_RAIL_KINDS.has(str(t["railway"]).strip_edges()):
		return false
	var r := str(t.get("railway", ""))
	if r == "station" or r == "halt":
		return true
	if str(t.get("public_transport", "")) != "station":
		return false
	if str(t.get("amenity", "")) == "bus_station":
		return false
	var bus := str(t.get("bus", ""))
	return bus != "yes" and bus != "designated"


static func _is_yes(v: String) -> bool:
	var s := v.strip_edges().to_lower()
	return s == "yes" or s == "true" or s == "1"


static func _is_bridge_tag(v: String) -> bool:
	var s := v.strip_edges().to_lower()
	return s == "yes" or s == "viaduct" or s == "aqueduct" or s == "true" or s == "1"


static func _is_tunnel_tag(v: String) -> bool:
	var s := v.strip_edges().to_lower()
	return s == "yes" or s == "building_passage" or s == "covered" or s == "culvert" or s == "true" or s == "1"


static func _parse_gauge(text: String) -> Array:
	# [gauge_mm or 0, gauge_odd]
	var t := text.strip_edges().to_lower()
	if t == "":
		return [0.0, false]
	if t.contains("ft") or t.contains("'") or (t.contains("in") and t.contains("\"")):
		return [0.0, true]
	var cleaned := t.replace(",", "").replace("mm", " ")
	var parts := cleaned.split(" ", false)
	if parts.is_empty():
		return [0.0, true]
	var first := parts[0]
	if first.is_valid_float():
		var v := first.to_float()
		if is_finite(v) and v > 100.0:
			return [v, false]
	return [0.0, true]


static func _parse_maxspeed_kmh(text: String) -> float:
	# 0 = not tagged
	var t := text.strip_edges().to_lower()
	if t == "":
		return 0.0
	var mph := t.contains("mph")
	var num := ""
	for i in range(t.length()):
		var c := t[i]
		if (c >= "0" and c <= "9") or (c == "." and num != ""):
			num += c
		else:
			break
	if not num.is_valid_float():
		return 0.0
	var v := num.to_float()
	if not is_finite(v) or v <= 0.0:
		return 0.0
	return v * 1.609344 if mph else v


static func _parse_layer(text: String) -> int:
	var t := text.strip_edges()
	if t.is_valid_int():
		return int(t)
	if t.is_valid_float():
		return int(t.to_float())
	return 0


static func _parse_tracks(text: String) -> int:
	var t := text.strip_edges()
	if t == "":
		return 0
	for sep in [";", " "]:
		var idx := t.find(sep)
		if idx >= 0:
			t = t.substr(0, idx)
	if t.is_valid_int():
		return int(t)
	return 0


# --------------------------------------------------------------- OSM parse --
static func parse_rail_document(doc: Dictionary) -> Dictionary:
	var out := {"ways": [], "stations": [], "places": []}
	var els = doc.get("elements", [])
	if not (els is Array):
		return out
	var dead_lines: Array = []
	for el in els:
		if not (el is Dictionary):
			continue
		var kind := str(el.get("type", ""))
		var id := int(el.get("id", 0))
		var tags = el.get("tags", null)
		if not (tags is Dictionary):
			continue
		if kind == "way":
			var station_way := _is_rail_station_tags(tags)
			var railway := str(tags.get("railway", "")).strip_edges()
			var rail_line := RAIL_LINE_KINDS.has(railway)
			var geom = el.get("geometry", null)
			if not (geom is Array):
				continue
			var lats := PackedFloat64Array()
			var lons := PackedFloat64Array()
			var broken := false
			for p in geom:
				if p is Dictionary and p.has("lat") and p.has("lon"):
					var la := float(p["lat"])
					var lo := float(p["lon"])
					if is_finite(la) and is_finite(lo):
						lats.append(la)
						lons.append(lo)
					else:
						broken = true
				else:
					broken = true
			if lats.size() < 2 or broken:
				continue
			if station_way:
				var st_kind := str(tags.get("station", ""))
				var non_rail := ["subway", "tram", "monorail", "funicular"].has(st_kind) or str(tags.get("subway", "")) == "yes"
				if not non_rail:
					var mlat := 0.0
					var mlon := 0.0
					for i in range(lats.size()):
						mlat += lats[i]
						mlon += lons[i]
					mlat /= float(lats.size())
					mlon /= float(lats.size())
					var sname := str(tags.get("name", "Station"))
					var dup := false
					for s in out["stations"]:
						if s["name"] == sname and absf(float(s["lat"]) - mlat) < 2e-4 and absf(float(s["lon"]) - mlon) < 2e-4:
							dup = true
							break
					if not dup:
						out["stations"].append({"name": sname, "lat": mlat, "lon": mlon, "kind": str(tags.get("railway", "station"))})
				continue
			if railway == "":
				continue
			if not _tag_live(tags):
				dead_lines.append([lats, lons])
				continue
			if not RAIL_LINE_KINDS.has(railway):
				continue
			var gauge_mm := 0.0
			var gauge_odd := false
			if tags.has("gauge"):
				var g := _parse_gauge(str(tags["gauge"]))
				gauge_mm = g[0]
				gauge_odd = g[1]
			var drivable := (railway == "rail" or railway == "light_rail") and not gauge_odd and (gauge_mm == 0.0 or absf(gauge_mm - 1435.0) <= 15.0)
			var bridge_v := str(tags.get("bridge", ""))
			var tunnel_v := str(tags.get("tunnel", ""))
			var w := {
				"id": id,
				"railway": railway,
				"name": str(tags.get("name", "")),
				"usage": str(tags.get("usage", "")),
				"service": str(tags.get("service", "")),
				"gauge_mm": gauge_mm,
				"gauge_odd": gauge_odd,
				"electrified": str(tags.get("electrified", "")),
				"tracks": _parse_tracks(str(tags.get("tracks", ""))),
				"maxspeed_kmh": _parse_maxspeed_kmh(str(tags.get("maxspeed", ""))),
				"bridge": _is_bridge_tag(bridge_v) or str(tags.get("man_made", "")) == "bridge",
				"tunnel": _is_tunnel_tag(tunnel_v) or _is_yes(str(tags.get("covered", ""))),
				"layer": _parse_layer(str(tags.get("layer", ""))),
				"drivable": drivable,
				"live": true,
				"lat": lats,
				"lon": lons,
			}
			out["ways"].append(w)
		elif kind == "node":
			if not (el.has("lat") and el.has("lon")):
				continue
			var la2 := float(el["lat"])
			var lo2 := float(el["lon"])
			if _is_rail_station_tags(tags):
				var st_kind2 := str(tags.get("station", ""))
				var non_rail2 := ["subway", "tram", "monorail", "funicular"].has(st_kind2) or str(tags.get("subway", "")) == "yes"
				if not non_rail2:
					var sname2 := str(tags.get("name", "Station"))
					var dup2 := false
					for s2 in out["stations"]:
						if s2["name"] == sname2 and absf(float(s2["lat"]) - la2) < 2e-4 and absf(float(s2["lon"]) - lo2) < 2e-4:
							dup2 = true
							break
					if not dup2:
						out["stations"].append({"name": sname2, "lat": la2, "lon": lo2, "kind": str(tags.get("railway", "station"))})
				continue
			if tags.has("railway"):
				continue
			var place := str(tags.get("place", ""))
			var rank := -1
			if place == "city":
				rank = 0
			elif place == "town":
				rank = 1
			elif place == "village" or place == "suburb":
				rank = 2
			elif place == "hamlet":
				rank = 3
			if rank >= 0:
				var pname := str(tags.get("name", "")).strip_edges()
				if pname != "":
					out["places"].append({"name": pname, "lat": la2, "lon": lo2, "rank": rank})
	if not dead_lines.is_empty():
		var keep: Array = []
		for s3 in out["stations"]:
			if not _hangs_only_on_dead_line(s3["lat"], s3["lon"], dead_lines, out["ways"], STATION_ON_DEAD_LINE_M):
				keep.append(s3)
		out["stations"] = keep
	return out


static func _station_key(s: Dictionary) -> String:
	return "%s|%d|%d" % [str(s["name"]).strip_edges().to_lower(), int(round(float(s["lat"]) * 1e5)), int(round(float(s["lon"]) * 1e5))]


static func load_data(cache_dir: String) -> Dictionary:
	var out := {"ways": [], "stations": [], "places": [], "error": ""}
	if cache_dir == "":
		out["error"] = "No world data cache is set (OW_CACHE)."
		return out
	var dir := DirAccess.open(cache_dir)
	if dir == null:
		out["error"] = "No world data cache folder at %s." % cache_dir
		return out
	var files: Array = []
	for f in dir.get_files():
		if f.begins_with("osm_") and f.ends_with(".json"):
			files.append(f)
	files.sort()
	if files.is_empty():
		out["error"] = "No OSM cache file (osm_<area>.json) in %s." % cache_dir
		return out
	var way_at := {}
	var seen_station := {}
	var seen_place := {}
	for fname in files:
		var text := FileAccess.get_file_as_string(cache_dir.path_join(fname))
		if text == "":
			continue
		var doc = JSON.parse_string(text)
		if not (doc is Dictionary):
			continue
		var parsed := parse_rail_document(doc)
		for w in parsed["ways"]:
			var wid := int(w["id"])
			if way_at.has(wid):
				out["ways"][int(way_at[wid])] = w
			else:
				way_at[wid] = out["ways"].size()
				out["ways"].append(w)
		for s in parsed["stations"]:
			var sk := _station_key(s)
			if not seen_station.has(sk):
				seen_station[sk] = true
				out["stations"].append(s)
		for p in parsed["places"]:
			var pk := "%s|%d|%d" % [p["name"], int(round(float(p["lat"]) * 1e5)), int(round(float(p["lon"]) * 1e5))]
			if not seen_place.has(pk):
				seen_place[pk] = true
				out["places"].append(p)
	if out["ways"].is_empty() and out["stations"].is_empty():
		out["error"] = "No railway data in the cache folder."
	return out


# --------------------------------------------------------- geodesy helpers --
static func haversine_m(a_lat: float, a_lon: float, b_lat: float, b_lon: float) -> float:
	var r := 6371008.8
	var p1 := deg_to_rad(a_lat)
	var p2 := deg_to_rad(b_lat)
	var dp := p2 - p1
	var dl := deg_to_rad(b_lon - a_lon)
	var h := sin(dp * 0.5) * sin(dp * 0.5) + cos(p1) * cos(p2) * sin(dl * 0.5) * sin(dl * 0.5)
	return 2.0 * r * asin(sqrt(clampf(h, 0.0, 1.0)))


# Nearest point on a polyline: [q_lat, q_lon, dist_m, seg_index, t]
static func nearest_point_polyline(p_lat: float, p_lon: float, lats: PackedFloat64Array, lons: PackedFloat64Array) -> Array:
	var n := lats.size()
	if n == 0:
		return [p_lat, p_lon, INF, 0, 0.0]
	if n == 1:
		return [lats[0], lons[0], haversine_m(p_lat, p_lon, lats[0], lons[0]), 0, 0.0]
	var mx := 111320.0 * cos(deg_to_rad(p_lat))
	var my := 110574.0
	var best_lat := p_lat
	var best_lon := p_lon
	var best_d := INF
	var best_seg := 0
	var best_t := 0.0
	for i in range(n - 1):
		var ax := (lons[i] - p_lon) * mx
		var ay := (lats[i] - p_lat) * my
		var bx := (lons[i + 1] - p_lon) * mx
		var by := (lats[i + 1] - p_lat) * my
		var dx := bx - ax
		var dy := by - ay
		var den := dx * dx + dy * dy
		var t := 0.0
		if den > 0.0:
			t = clampf(-(ax * dx + ay * dy) / den, 0.0, 1.0)
		var qlat := lats[i] + t * (lats[i + 1] - lats[i])
		var qlon := lons[i] + t * (lons[i + 1] - lons[i])
		var d := haversine_m(p_lat, p_lon, qlat, qlon)
		if d < best_d:
			best_d = d
			best_lat = qlat
			best_lon = qlon
			best_seg = i
			best_t = t
	return [best_lat, best_lon, best_d, best_seg, best_t]


static func distance_to_way_m(p_lat: float, p_lon: float, w: Dictionary) -> float:
	return float(nearest_point_polyline(p_lat, p_lon, w["lat"], w["lon"])[2])


static func _near_lines_m(p_lat: float, p_lon: float, lines: Array, within_m: float) -> bool:
	for line in lines:
		var r := nearest_point_polyline(p_lat, p_lon, line[0], line[1])
		if float(r[2]) <= within_m:
			return true
	return false


static func _near_live_ways_m(p_lat: float, p_lon: float, ways: Array, within_m: float) -> bool:
	for w in ways:
		if distance_to_way_m(p_lat, p_lon, w) <= within_m:
			return true
	return false


static func _hangs_only_on_dead_line(p_lat: float, p_lon: float, dead_lines: Array, live_ways: Array, near_m: float) -> bool:
	if dead_lines.is_empty() or not _near_lines_m(p_lat, p_lon, dead_lines, near_m):
		return false
	return not _near_live_ways_m(p_lat, p_lon, live_ways, near_m)


# ---------------------------------------------------- mercator and view -----
static func lonlat_to_merc(lon: float, lat: float) -> Array:
	lat = clampf(lat, -85.05112878, 85.05112878)
	var x := (lon + 180.0) / 360.0
	var s := sin(deg_to_rad(lat))
	var y := 0.5 - log((1.0 + s) / (1.0 - s)) / (4.0 * PI)
	return [x, y]


static func merc_to_lonlat(x: float, y: float) -> Array:
	# [lat, lon]
	var lon := x * 360.0 - 180.0
	var n := PI * (1.0 - 2.0 * y)
	var lat := rad_to_deg(atan(sinh(n)))
	return [lat, lon]


static func zoom_to_span(zoom: float) -> float:
	return minf(4.0 / pow(2.0, clampf(zoom, MIN_ZOOM, MAX_ZOOM)), 1.0)


static func span_to_zoom(span: float) -> float:
	return clampf(log(4.0 / maxf(span, 1e-9)) / log(2.0), MIN_ZOOM, MAX_ZOOM)


static func view_span(view: Dictionary) -> float:
	return zoom_to_span(float(view["zoom"]))


static func clamp_center(cx: float, cy: float, span: float) -> Array:
	var half_x := minf(span * 0.5, 0.5)
	var half_y := minf(span * 0.5, 0.5)
	var x := 0.5 if span >= 1.0 else clampf(cx, half_x, 1.0 - half_x)
	var y := clampf(cy, half_y, 1.0 - half_y)
	return [x, y]


static func view_lonlat_at_norm(view: Dictionary, u: float, v: float) -> Array:
	# [lat, lon]
	var span := view_span(view)
	var aspect := MAP_H / MAP_W
	var x := float(view["cx"]) + (u - 0.5) * span
	var y := float(view["cy"]) + (v - 0.5) * span * aspect
	return merc_to_lonlat(x, y)


static func view_norm_at_lonlat(view: Dictionary, lat: float, lon: float) -> Array:
	# [u, v]
	var m := lonlat_to_merc(lon, lat)
	var span := view_span(view)
	var aspect := MAP_H / MAP_W
	return [(float(m[0]) - float(view["cx"])) / span + 0.5, (float(m[1]) - float(view["cy"])) / (span * aspect) + 0.5]


static func view_center_latlon(view: Dictionary) -> Array:
	return view_lonlat_at_norm(view, 0.5, 0.5)


static func view_pan_norm(view: Dictionary, du: float, dv: float) -> void:
	var span := view_span(view)
	var aspect := MAP_H / MAP_W
	view["cx"] = float(view["cx"]) - du * span
	view["cy"] = float(view["cy"]) - dv * span * aspect
	var c := clamp_center(float(view["cx"]), float(view["cy"]), span)
	view["cx"] = c[0]
	view["cy"] = c[1]


static func view_zoom_at(view: Dictionary, delta: float, anchor) -> void:
	var before = null
	if anchor != null:
		before = view_lonlat_at_norm(view, float(anchor[0]), float(anchor[1]))
	view["zoom"] = clampf(float(view["zoom"]) + delta, MIN_ZOOM, MAX_ZOOM)
	if before != null and anchor != null:
		var span := view_span(view)
		var aspect := MAP_H / MAP_W
		var m := lonlat_to_merc(float(before[1]), float(before[0]))
		view["cx"] = float(m[0]) - (float(anchor[0]) - 0.5) * span
		view["cy"] = float(m[1]) - (float(anchor[1]) - 0.5) * span * aspect
	var c := clamp_center(float(view["cx"]), float(view["cy"]), view_span(view))
	view["cx"] = c[0]
	view["cy"] = c[1]


static func view_fit_lonlat(a_lat: float, a_lon: float, b_lat: float, b_lon: float) -> Dictionary:
	var m0 := lonlat_to_merc(a_lon, a_lat)
	var m1 := lonlat_to_merc(b_lon, b_lat)
	var aspect := MAP_H / MAP_W
	var need_w := maxf(absf(float(m1[0]) - float(m0[0])) * 1.20, 1e-6)
	var need_h := maxf(absf(float(m1[1]) - float(m0[1])) * 1.20 / aspect, 1e-6)
	var span := maxf(maxf(need_w, need_h), zoom_to_span(13.0))
	var zoom := clampf(span_to_zoom(span), 7.5, 13.0)
	var c := clamp_center((float(m0[0]) + float(m1[0])) * 0.5, (float(m0[1]) + float(m1[1])) * 0.5, zoom_to_span(zoom))
	return {"cx": c[0], "cy": c[1], "zoom": zoom}


static func view_focus(lat: float, lon: float, zoom: float) -> Dictionary:
	var m := lonlat_to_merc(lon, lat)
	var span := zoom_to_span(zoom)
	var c := clamp_center(float(m[0]), float(m[1]), span)
	return {"cx": c[0], "cy": c[1], "zoom": clampf(zoom, MIN_ZOOM, MAX_ZOOM)}


static func view_visible_box(view: Dictionary) -> Array:
	# [west, south, east, north]
	var tl := view_lonlat_at_norm(view, 0.0, 0.0)
	var br := view_lonlat_at_norm(view, 1.0, 1.0)
	return [minf(float(tl[1]), float(br[1])), minf(float(tl[0]), float(br[0])), maxf(float(tl[1]), float(br[1])), maxf(float(tl[0]), float(br[0]))]


# ------------------------------------------------------- snapping / places ---
static func nearest_station(data: Dictionary, lat: float, lon: float, max_m: float) -> Variant:
	var best = null
	var best_d := max_m
	for s in data["stations"]:
		var d := haversine_m(lat, lon, float(s["lat"]), float(s["lon"]))
		if d <= best_d:
			best_d = d
			best = [float(s["lat"]), float(s["lon"]), str(s["name"]), d]
	return best


static func nearest_track(data: Dictionary, lat: float, lon: float, max_m: float) -> Variant:
	var best = null
	var best_d := max_m
	for w in data["ways"]:
		if not bool(w["drivable"]) or w["lat"].size() < 2:
			continue
		var r := nearest_point_polyline(lat, lon, w["lat"], w["lon"])
		var d := float(r[2])
		if d <= best_d:
			best_d = d
			best = [float(r[0]), float(r[1]), "", d]
	return best


# Rust OpenWorldUi::snap_hint: nearest station within 2 km, else track within 500 m.
static func snap_hint(data: Dictionary, lat: float, lon: float) -> Variant:
	var st = nearest_station(data, lat, lon, PREVIEW_SNAP_STATION_M)
	if st != null:
		return st
	return nearest_track(data, lat, lon, PREVIEW_SNAP_RAIL_M)


# --------------------------------------------------------------- search -----
static func _normalize_station_name(text: String) -> String:
	var out := ""
	var last_space := true
	for i in range(text.length()):
		var lower := text.substr(i, 1).to_lower()
		for j in range(lower.length()):
			var ch := lower.substr(j, 1)
			if ch == "'" or ch == "’" or ch == "‘":
				continue
			if ch == " " or ch == "-" or ch == "_" or ch == "." or ch == ",":
				if not last_space and out != "":
					out += " "
					last_space = true
			else:
				out += ch
				last_space = false
	while out.ends_with(" "):
		out = out.substr(0, out.length() - 1)
	return out


static func _tokens(text: String) -> Array:
	var out: Array = []
	for t in text.split(" ", false):
		out.append(t)
	return out


static func _station_match_rank(q: String, name: String) -> int:
	if q == "" or name == "":
		return -1
	if name == q:
		return 0
	if name.begins_with(q) or name.contains(" " + q):
		return 1
	var qt := _tokens(q)
	var nt := _tokens(name)
	var ni := 0
	var all_words := true
	for qw in qt:
		while ni < nt.size() and not str(nt[ni]).begins_with(str(qw)):
			ni += 1
		if ni >= nt.size():
			all_words = false
			break
		ni += 1
	if all_words:
		return 2
	if name.contains(q):
		return 3
	ni = 0
	var all_sub := true
	for qw in qt:
		while ni < nt.size() and not str(nt[ni]).contains(str(qw)):
			ni += 1
		if ni >= nt.size():
			all_sub = false
			break
		ni += 1
	if all_sub:
		return 4
	return -1


static func _station_area(s: Dictionary, data: Dictionary) -> String:
	var slat := float(s["lat"])
	var slon := float(s["lon"])
	var best_line := ""
	var best_line_d := INF
	for w in data["ways"]:
		if str(w["name"]).strip_edges() == "" or not _tag_live({"railway": w["railway"]}):
			continue
		var near := false
		var wlats: PackedFloat64Array = w["lat"]
		var wlons: PackedFloat64Array = w["lon"]
		for i in range(wlats.size()):
			if absf(wlats[i] - slat) < 0.025 and absf(wlons[i] - slon) < 0.05:
				near = true
				break
		if not near:
			continue
		var d := distance_to_way_m(slat, slon, w)
		if d <= 2000.0 and d < best_line_d:
			best_line_d = d
			best_line = str(w["name"]).strip_edges()
	if best_line != "":
		return best_line
	var best_place := ""
	var best_place_d := INF
	for p in data["places"]:
		var dp := haversine_m(slat, slon, float(p["lat"]), float(p["lon"]))
		if dp <= 30000.0 and dp < best_place_d:
			best_place_d = dp
			best_place = str(p["name"])
	if best_place != "":
		return best_place + " area"
	return "halt" if str(s["kind"]) == "halt" else "railway station"


static func search_stations(data: Dictionary, query: String, center: Array, limit: int) -> Array:
	# center = [lat, lon]
	var q := _normalize_station_name(query)
	if q == "" or limit <= 0:
		return []
	var hits: Array = []
	for s in data["stations"]:
		var name := _normalize_station_name(str(s["name"]))
		var rank := _station_match_rank(q, name)
		if rank < 0:
			continue
		var d := haversine_m(float(center[0]), float(center[1]), float(s["lat"]), float(s["lon"]))
		hits.append({"rank": rank, "dist": d, "name": str(s["name"]), "s": s})
	hits.sort_custom(func(a, b):
		if a["rank"] != b["rank"]:
			return a["rank"] < b["rank"]
		if absf(a["dist"] - b["dist"]) > 0.001:
			return a["dist"] < b["dist"]
		return a["name"] < b["name"])
	var out: Array = []
	for i in range(mini(limit, hits.size())):
		var h = hits[i]
		var s = h["s"]
		out.append({
			"name": str(s["name"]),
			"display_name": _station_area(s, data),
			"pos": [float(s["lat"]), float(s["lon"])],
			"kind": str(s["kind"]),
			"distance_m": float(h["dist"]),
		})
	return out


# ---------------------------------------------------------- route graph -----
static func _vkey(lat: float, lon: float) -> String:
	return "%d,%d" % [int(round(lat * 1e7)), int(round(lon * 1e7))]


static func _cost_penalty(w: Dictionary) -> float:
	var service := str(w["service"])
	var sp := 1.0
	if service == "" or service == "main" or service == "branch" or service == "passenger" or service == "freight":
		sp = 1.0
	elif service == "spur" or service == "siding" or service == "yard" or service == "crossover":
		sp = 4.0
	else:
		sp = 2.0
	var kind := 1.3 if str(w["railway"]) == "light_rail" else 1.0
	return sp * kind


static func _build_graph(ways_pts: Array, extra_junctions: Dictionary) -> Dictionary:
	var count := {}
	for wp in ways_pts:
		var lats: PackedFloat64Array = wp["lat"]
		var lons: PackedFloat64Array = wp["lon"]
		for i in range(lats.size()):
			var k := _vkey(lats[i], lons[i])
			count[k] = int(count.get(k, 0)) + 1
	var junction := {}
	for k in count.keys():
		if int(count[k]) > 1:
			junction[k] = true
	for k in extra_junctions.keys():
		junction[k] = true
	for wp in ways_pts:
		var lats2: PackedFloat64Array = wp["lat"]
		var lons2: PackedFloat64Array = wp["lon"]
		if lats2.size() > 0:
			junction[_vkey(lats2[0], lons2[0])] = true
			junction[_vkey(lats2[lats2.size() - 1], lons2[lats2.size() - 1])] = true
	var edges: Array = []
	for wp in ways_pts:
		var lats3: PackedFloat64Array = wp["lat"]
		var lons3: PackedFloat64Array = wp["lon"]
		var start := 0
		for i in range(1, lats3.size()):
			var key := _vkey(lats3[i], lons3[i])
			var is_end := i == lats3.size() - 1
			if is_end or junction.has(key):
				var ela := PackedFloat64Array()
				var elo := PackedFloat64Array()
				var length := 0.0
				for j in range(start, i + 1):
					ela.append(lats3[j])
					elo.append(lons3[j])
					if j > start:
						length += haversine_m(lats3[j - 1], lons3[j - 1], lats3[j], lons3[j])
				edges.append({
					"a": _vkey(lats3[start], lons3[start]),
					"b": key,
					"lat": ela,
					"lon": elo,
					"len": length,
					"wi": int(wp["wi"]),
					"first": start,
				})
				start = i
	var adj := {}
	for ei in range(edges.size()):
		var e = edges[ei]
		if not adj.has(e["a"]):
			adj[e["a"]] = []
		adj[e["a"]].append(ei)
		if not adj.has(e["b"]):
			adj[e["b"]] = []
		adj[e["b"]].append(ei)
	return {"edges": edges, "adj": adj}


static func _snap_candidates(graph: Dictionary, p_lat: float, p_lon: float, max_count: int, limit_m: float) -> Array:
	var all: Array = []
	var edges: Array = graph["edges"]
	for ei in range(edges.size()):
		var e = edges[ei]
		var r := nearest_point_polyline(p_lat, p_lon, e["lat"], e["lon"])
		var d := float(r[2])
		if d > limit_m:
			continue
		var seg := int(r[3])
		var t := float(r[4])
		var qlat := float(r[0])
		var qlon := float(r[1])
		var at_vertex := t <= 1e-6 or t >= 1.0 - 1e-6
		var key := ""
		if at_vertex:
			var idx: int = seg if t <= 0.5 else seg + 1
			var elats: PackedFloat64Array = e["lat"]
			var elons: PackedFloat64Array = e["lon"]
			key = _vkey(elats[idx], elons[idx])
		else:
			key = _vkey(qlat, qlon)
		all.append({
			"key": key,
			"lat": qlat,
			"lon": qlon,
			"dist": d,
			"wi": int(e["wi"]),
			"after": int(e["first"]) + seg,
			"t": t,
			"at_vertex": at_vertex,
		})
	all.sort_custom(func(a, b): return a["dist"] < b["dist"])
	# Keep one candidate per vertex key (nearest first).
	var out: Array = []
	var seen := {}
	for c in all:
		if seen.has(c["key"]):
			continue
		seen[c["key"]] = true
		out.append(c)
		if out.size() >= max_count:
			break
	return out


static func _shortest_path(graph: Dictionary, from_key: String, to_key: String, ways: Array) -> Array:
	var edges: Array = graph["edges"]
	var adj: Dictionary = graph["adj"]
	var dist := {from_key: 0.0}
	var prev := {}
	var visited := {}
	while true:
		var best := ""
		var best_c := INF
		for k in dist.keys():
			if not visited.has(k) and float(dist[k]) < best_c:
				best_c = float(dist[k])
				best = str(k)
		if best == "" or best == to_key:
			break
		visited[best] = true
		if not adj.has(best):
			continue
		for ei in adj[best]:
			var e = edges[ei]
			var nxt: String = e["b"] if e["a"] == best else e["a"]
			var pen := _cost_penalty(ways[int(e["wi"])])
			var c := best_c + float(e["len"]) * pen
			if not dist.has(nxt) or c < float(dist[nxt]):
				dist[nxt] = c
				prev[nxt] = [best, ei]
	if not dist.has(to_key):
		return []
	var path: Array = []
	var cur := to_key
	while cur != from_key:
		if not prev.has(cur):
			return []
		var pr = prev[cur]
		path.append(int(pr[1]))
		cur = str(pr[0])
	path.reverse()
	return path


static func _nearest_drivable_distance(drivable: Array, p_lat: float, p_lon: float) -> float:
	var best := INF
	for w in drivable:
		var d := distance_to_way_m(p_lat, p_lon, w)
		if d < best:
			best = d
	return best


static func plan_route(data: Dictionary, start: Array, end: Array, start_name: String, end_name: String) -> Dictionary:
	# start, end = [lat, lon]
	var all_drivable: Array = []
	for w in data["ways"]:
		if bool(w["drivable"]) and w["lat"].size() >= 2:
			all_drivable.append(w)
	if all_drivable.is_empty():
		return {"error": "No drivable standard gauge railway in this area."}
	var wps0: Array = []
	for wi in range(all_drivable.size()):
		wps0.append({"lat": all_drivable[wi]["lat"], "lon": all_drivable[wi]["lon"], "wi": wi})
	var g0 := _build_graph(wps0, {})
	var s_lat := float(start[0])
	var s_lon := float(start[1])
	var e_lat := float(end[0])
	var e_lon := float(end[1])
	if absf(s_lat - e_lat) < 1e-7 and absf(s_lon - e_lon) < 1e-7:
		return {"error": "Start and end are on the same point of track. Pick two different stations."}
	var sc := _snap_candidates(g0, s_lat, s_lon, SNAP_CANDIDATES, DRIVE_SNAP_STATION_M)
	if sc.is_empty():
		return {"error": "No railway near %s. The nearest drivable rail is %.0f m away." % [start_name, _nearest_drivable_distance(all_drivable, s_lat, s_lon)]}
	var ec := _snap_candidates(g0, e_lat, e_lon, SNAP_CANDIDATES, DRIVE_SNAP_STATION_M)
	if ec.is_empty():
		return {"error": "No railway near %s. The nearest drivable rail is %.0f m away." % [end_name, _nearest_drivable_distance(all_drivable, e_lat, e_lon)]}
	# Insert the snap points into their ways, then rebuild the graph with
	# those points as junctions (Rust plan_route).
	var inserts := {}
	var extra := {}
	for c in sc + ec:
		extra[c["key"]] = true
		if not bool(c["at_vertex"]):
			var wi2 := int(c["wi"])
			if not inserts.has(wi2):
				inserts[wi2] = []
			inserts[wi2].append(c)
	var wps: Array = []
	for wi in range(all_drivable.size()):
		var w = all_drivable[wi]
		var la := PackedFloat64Array()
		var lo := PackedFloat64Array()
		var wlats: PackedFloat64Array = w["lat"]
		var wlons: PackedFloat64Array = w["lon"]
		var ins: Array = inserts.get(wi, [])
		ins.sort_custom(func(a, b): return int(a["after"]) < int(b["after"]) or (int(a["after"]) == int(b["after"]) and float(a["t"]) < float(b["t"])))
		var next := 0
		for i in range(wlats.size()):
			la.append(wlats[i])
			lo.append(wlons[i])
			while next < ins.size() and int(ins[next]["after"]) == i:
				var c2 = ins[next]
				next += 1
				if _vkey(float(c2["lat"]), float(c2["lon"])) != _vkey(wlats[i], wlons[i]):
					la.append(float(c2["lat"]))
					lo.append(float(c2["lon"]))
		wps.append({"lat": la, "lon": lo, "wi": wi})
	var graph := _build_graph(wps, extra)
	var order: Array = []
	for i in range(sc.size()):
		for j in range(ec.size()):
			order.append([float(sc[i]["dist"]) + float(ec[j]["dist"]), i, j])
	order.sort_custom(func(a, b): return float(a[0]) < float(b[0]))
	var chosen = null
	var same_point := false
	var path: Array = []
	for entry in order:
		if chosen != null and float(entry[0]) >= float(chosen["score"]):
			break
		var c_s = sc[int(entry[1])]
		var c_e = ec[int(entry[2])]
		if c_s["key"] == c_e["key"]:
			same_point = true
			continue
		var p := _shortest_path(graph, str(c_s["key"]), str(c_e["key"]), all_drivable)
		if p.is_empty():
			continue
		var cost := 0.0
		for ei in p:
			cost += float(graph["edges"][ei]["len"]) * _cost_penalty(all_drivable[int(graph["edges"][ei]["wi"])])
		var score := float(entry[0]) + PATH_TIE_BREAK * cost
		if chosen == null or score < float(chosen["score"]):
			chosen = {"score": score, "sc": c_s, "ec": c_e, "path": p}
	if chosen == null:
		if same_point:
			return {"error": "Start and end are on the same point of track. Pick two different stations."}
		return {"error": "No connected standard gauge railway between %s and %s." % [start_name, end_name]}
	path = chosen["path"]
	# Walk the chosen edges from the start vertex and collect the points.
	var pts: Array = []  # [lat, lon] pairs
	var at_key := str(chosen["sc"]["key"])
	for pi in range(path.size()):
		var e2 = graph["edges"][int(path[pi])]
		var forward: bool = e2["a"] == at_key
		var elats2: PackedFloat64Array = e2["lat"]
		var elons2: PackedFloat64Array = e2["lon"]
		var n2 := elats2.size()
		if forward:
			for k in range(n2):
				if pi > 0 and k == 0:
					continue
				pts.append([elats2[k], elons2[k]])
			at_key = str(e2["b"])
		else:
			for k in range(n2 - 1, -1, -1):
				if pi > 0 and k == n2 - 1:
					continue
				pts.append([elats2[k], elons2[k]])
			at_key = str(e2["a"])
	# Remove repeated join points.
	var dedup: Array = []
	for p2 in pts:
		if not dedup.is_empty():
			var q = dedup[dedup.size() - 1]
			if haversine_m(float(p2[0]), float(p2[1]), float(q[0]), float(q[1])) < 1e-4:
				continue
		dedup.append(p2)
	pts = dedup
	var length_m := 0.0
	var plat := PackedFloat64Array()
	var plon := PackedFloat64Array()
	for i in range(pts.size()):
		plat.append(float(pts[i][0]))
		plon.append(float(pts[i][1]))
		if i > 0:
			length_m += haversine_m(float(pts[i - 1][0]), float(pts[i - 1][1]), float(pts[i][0]), float(pts[i][1]))
	var electrified_len := 0.0
	var gauge_assumed := false
	var maxspeed := 0.0
	var tracks_max := 1
	var used_ways: Array = []
	for ei in path:
		var e3 = graph["edges"][int(ei)]
		var w3 = all_drivable[int(e3["wi"])]
		if str(w3["electrified"]) != "" and not ["no", "none", "false", "0"].has(str(w3["electrified"])):
			electrified_len += float(e3["len"])
		if float(w3["gauge_mm"]) == 0.0 and not bool(w3["gauge_odd"]):
			gauge_assumed = true
		if float(w3["maxspeed_kmh"]) > maxspeed:
			maxspeed = float(w3["maxspeed_kmh"])
		tracks_max = maxi(tracks_max, int(w3["tracks"]) if int(w3["tracks"]) > 0 else 1)
		if not used_ways.has(int(w3["id"])):
			used_ways.append(int(w3["id"]))
	var warnings: Array = []
	if gauge_assumed:
		warnings.append("Gauge was not tagged on part of this line: 1435 mm was assumed.")
	if electrified_len + 1.0 < length_m:
		warnings.append("Only %.0f%% of this line is tagged as electrified in OpenStreetMap." % (100.0 * electrified_len / maxf(length_m, 1.0)))
	# Stations and halts within 250 m of the path, in travel order.
	var found: Array = []
	for s in data["stations"]:
		if str(s["kind"]) == "platform":
			continue
		var best_i := -1
		var best_d := INF
		for i in range(pts.size()):
			var d2 := haversine_m(float(s["lat"]), float(s["lon"]), float(pts[i][0]), float(pts[i][1]))
			if d2 < best_d:
				best_d = d2
				best_i = i
		if best_d <= 250.0:
			var hit = false
			for f in found:
				if str(f[2]) == str(s["name"]):
					if best_i < int(f[0]):
						f[0] = best_i
					hit = true
					break
			if not hit:
				found.append([best_i, best_d, str(s["name"])])
	found.sort_custom(func(a, b): return int(a[0]) < int(b[0]))
	var stations: Array = []
	for f in found:
		stations.append(str(f[2]))
	if stations.is_empty():
		warnings.append("No station is tagged in OpenStreetMap within 250 m of this route.")
	var sc_pick = chosen["sc"]
	var ec_pick = chosen["ec"]
	var start_snap := haversine_m(float(start[0]), float(start[1]), float(sc_pick["lat"]), float(sc_pick["lon"]))
	var end_snap := haversine_m(float(end[0]), float(end[1]), float(ec_pick["lat"]), float(ec_pick["lon"]))
	return {
		"error": "",
		"lat": plat,
		"lon": plon,
		"length_m": length_m,
		"stations": stations,
		"start_snap_m": start_snap,
		"end_snap_m": end_snap,
		"start": [float(sc_pick["lat"]), float(sc_pick["lon"])],
		"end": [float(ec_pick["lat"]), float(ec_pick["lon"])],
		"electrified": electrified_len >= length_m - 1.0 and length_m > 0.0,
		"electrified_fraction": clampf(electrified_len / maxf(length_m, 1.0), 0.0, 1.0),
		"gauge_assumed": gauge_assumed,
		"maxspeed_kmh": maxspeed,
		"tracks_max": tracks_max,
		"warnings": warnings,
		"way_count": used_ways.size(),
		"can_drive": start_snap <= DRIVE_SNAP_STATION_M and end_snap <= DRIVE_SNAP_STATION_M,
	}


# ------------------------------------------------------------- area pins ----
# Shortcut pins from assets/openworld/areas.ron (copied with the UI): each pin
# has an id, a start and an end coordinate in degrees. A shortcut only moves
# the map pins, as in Rust (openworld/mod.rs AreaPin).
static func load_area_pins(path: String) -> Dictionary:
	var out := {}
	if not FileAccess.file_exists(path):
		return out
	var text := FileAccess.get_file_as_string(path)
	text = text.replace("\n", " ").replace("\r", " ")
	var re := RegEx.new()
	re.compile("\\(([^()]*?)id\\s*:\\s*\"([^\"]+)\"([^()]*?)\\s*start\\s*:\\s*\\(\\s*([-0-9.]+)\\s*,\\s*([-0-9.]+)\\s*\\)\\s*,\\s*end\\s*:\\s*\\(\\s*([-0-9.]+)\\s*,\\s*([-0-9.]+)\\s*\\)")
	for m in re.search_all(text):
		var id := m.get_string(2)
		out[id] = {
			"id": id,
			"start": [float(m.get_string(4)), float(m.get_string(5))],
			"end": [float(m.get_string(6)), float(m.get_string(7))],
		}
	return out


# --------------------------------------------------------------- basemap ----
class _BmReader:
	var d: PackedByteArray
	var pos := 0

	func u32() -> int:
		var v := d.decode_u32(pos)
		pos += 4
		return v

	func ring() -> PackedVector2Array:
		var n := u32()
		var r := PackedVector2Array()
		r.resize(n)
		for i in range(n):
			var lon := float(d.decode_s32(pos)) / 100000.0
			pos += 4
			var lat := float(d.decode_s32(pos)) / 100000.0
			pos += 4
			r[i] = Vector2(lon, lat)
		return r

	func polygons() -> Array:
		var count := u32()
		var out: Array = []
		for i in range(count):
			var rings := u32()
			var poly: Array = []
			for j in range(rings):
				poly.append(ring())
			out.append(poly)
		return out


static func _ring_bounds(r: PackedVector2Array) -> Array:
	var b := [INF, INF, -INF, -INF]
	for p in r:
		b[0] = minf(b[0], p.x)
		b[1] = minf(b[1], p.y)
		b[2] = maxf(b[2], p.x)
		b[3] = maxf(b[3], p.y)
	if not is_finite(b[0]):
		return [0.0, 0.0, 0.0, 0.0]
	return b


static func _polygon_bounds(poly: Array) -> Array:
	var b := [INF, INF, -INF, -INF]
	for r in poly:
		var rb := _ring_bounds(r)
		if rb[2] < rb[0]:
			continue
		b[0] = minf(b[0], rb[0])
		b[1] = minf(b[1], rb[1])
		b[2] = maxf(b[2], rb[2])
		b[3] = maxf(b[3], rb[3])
	if not is_finite(b[0]):
		return [0.0, 0.0, 0.0, 0.0]
	return b


static func bounds_visible(b: Array, west: float, south: float, east: float, north: float) -> bool:
	return not (float(b[2]) < west or float(b[0]) > east or float(b[3]) < south or float(b[1]) > north)


static func load_basemap(path: String) -> Dictionary:
	var out := {"land": [], "lakes": [], "borders": [], "land_bounds": [], "lake_bounds": [], "border_bounds": []}
	if not FileAccess.file_exists(path):
		return out
	var bytes := FileAccess.get_file_as_bytes(path)
	if bytes.size() < 5:
		return out
	var magic := bytes.slice(0, 5).get_string_from_ascii()
	if magic != "LTBM1":
		return out
	var rd := _BmReader.new()
	rd.d = bytes
	rd.pos = 5
	out["land"] = rd.polygons()
	out["lakes"] = rd.polygons()
	var bc := rd.u32()
	var borders: Array = []
	for i in range(bc):
		borders.append(rd.ring())
	out["borders"] = borders
	var lb: Array = []
	for p in out["land"]:
		lb.append(_polygon_bounds(p))
	out["land_bounds"] = lb
	var kb: Array = []
	for p in out["lakes"]:
		kb.append(_polygon_bounds(p))
	out["lake_bounds"] = kb
	var bb: Array = []
	for r in borders:
		bb.append(_ring_bounds(r))
	out["border_bounds"] = bb
	return out


# ------------------------------------------------------ 5x7 bitmap font -----
const GLYPHS := {
	"A": [0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11],
	"B": [0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E],
	"C": [0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E],
	"D": [0x1E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x1E],
	"E": [0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F],
	"F": [0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10],
	"G": [0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F],
	"H": [0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11],
	"I": [0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E],
	"J": [0x07, 0x02, 0x02, 0x02, 0x02, 0x12, 0x0C],
	"K": [0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11],
	"L": [0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F],
	"M": [0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11],
	"N": [0x11, 0x19, 0x15, 0x13, 0x11, 0x11, 0x11],
	"O": [0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E],
	"P": [0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10],
	"Q": [0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D],
	"R": [0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11],
	"S": [0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E],
	"T": [0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04],
	"U": [0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E],
	"V": [0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04],
	"W": [0x11, 0x11, 0x11, 0x15, 0x15, 0x1B, 0x11],
	"X": [0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11],
	"Y": [0x11, 0x11, 0x0A, 0x04, 0x04, 0x04, 0x04],
	"Z": [0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F],
	"0": [0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E],
	"1": [0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E],
	"2": [0x0E, 0x11, 0x01, 0x06, 0x08, 0x10, 0x1F],
	"3": [0x1E, 0x01, 0x01, 0x0E, 0x01, 0x01, 0x1E],
	"4": [0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02],
	"5": [0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E],
	"6": [0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E],
	"7": [0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08],
	"8": [0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E],
	"9": [0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C],
	"-": [0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00],
	".": [0x00, 0x00, 0x00, 0x00, 0x00, 0x0C, 0x0C],
	",": [0x00, 0x00, 0x00, 0x00, 0x0C, 0x04, 0x08],
	"'": [0x04, 0x04, 0x08, 0x00, 0x00, 0x00, 0x00],
	"&": [0x0C, 0x12, 0x14, 0x08, 0x15, 0x12, 0x0D],
	"/": [0x01, 0x02, 0x02, 0x04, 0x08, 0x08, 0x10],
	"(": [0x02, 0x04, 0x08, 0x08, 0x08, 0x04, 0x02],
	")": [0x08, 0x04, 0x02, 0x02, 0x02, 0x04, 0x08],
	":": [0x00, 0x0C, 0x0C, 0x00, 0x0C, 0x0C, 0x00],
	" ": [0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00],
}


static func _plain_cap(ch: String) -> String:
	if "ÀÁÂÃÄÅàáâãäå".contains(ch):
		return "A"
	if "Çç".contains(ch):
		return "C"
	if "ÈÉÊËèéêë".contains(ch):
		return "E"
	if "ÌÍÎÏìíîï".contains(ch):
		return "I"
	if "Ññ".contains(ch):
		return "N"
	if "ÒÓÔÕÖØòóôõöø".contains(ch):
		return "O"
	if "ÙÚÛÜùúûü".contains(ch):
		return "U"
	if "ÝŸýÿ".contains(ch):
		return "Y"
	if "Žž".contains(ch):
		return "Z"
	if "Šš".contains(ch):
		return "S"
	if "Łł".contains(ch):
		return "L"
	var up := ch.to_upper()
	if up.length() == 1 and up.unicode_at(0) < 128:
		return up
	return ch


static func glyph(ch: String):
	var up := _plain_cap(ch)
	return GLYPHS.get(up, null)


static func text_size(text: String, scale: int) -> Vector2:
	var n := mini(text.length(), 48)
	return Vector2(float(maxi(0, n * 6 - 1) * scale), float(7 * scale))


static func make_label_texture(text: String, scale: int, col: Color) -> ImageTexture:
	var n := mini(text.length(), 48)
	var tw := maxi(0, n * 6 - 1) * scale
	var th := 7 * scale
	var img := Image.create(tw + 2, th + 2, false, Image.FORMAT_RGBA8)
	img.fill(Color(0, 0, 0, 0))
	var halo := Color(8.0 / 255.0, 12.0 / 255.0, 18.0 / 255.0, 235.0 / 255.0)
	var fg := Color(col.r, col.g, col.b, 235.0 / 255.0)
	var cx := 0
	var iw := img.get_width()
	var ih := img.get_height()
	var offs := [Vector2i(-1, 0), Vector2i(1, 0), Vector2i(0, -1), Vector2i(0, 1)]
	for ci in range(n):
		var ch := text.substr(ci, 1)
		var rows = glyph(ch)
		if rows != null:
			for row in range(7):
				var bits := int(rows[row])
				for c in range(5):
					if (bits & (0x10 >> c)) != 0:
						var px: int = 1 + cx + c * scale
						var py: int = 1 + row * scale
						for off in offs:
							var offv: Vector2i = off
							for oy in range(scale):
								for ox in range(scale):
									var hx: int = px + offv.x + ox
									var hy: int = py + offv.y + oy
									if hx >= 0 and hy >= 0 and hx < iw and hy < ih:
										img.set_pixel(hx, hy, halo)
						for oy in range(scale):
							for ox in range(scale):
								var gx: int = px + ox
								var gy: int = py + oy
								if gx >= 0 and gy >= 0 and gx < iw and gy < ih:
									img.set_pixel(gx, gy, fg)
		cx += 6 * scale
	return ImageTexture.create_from_image(img)
