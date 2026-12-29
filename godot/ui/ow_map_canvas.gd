extends Control
# Map painter for the Open World Mode screen. Ported 1:1 from the Rust map
# painter (branch main-rc at 110c67de: openworld/map.rs paint, tiles.rs
# paint_background, basemap.rs): Web Mercator view, Natural Earth land, lakes
# and borders, cached OSM tiles under the rails, OSM rail lines with the same
# colours and widths, route highlight, town and station labels with the 5x7
# bitmap font, start and end pins and the search marker.
#
# Everything is drawn in the 1024 x 640 map canvas space of the Rust painter
# and stretched to this control, the same as the Rust map image.

const MapData = preload("res://ui/ow_map_data.gd")

const MAP_W := 1024.0
const MAP_H := 640.0

# Colours from map.rs.
const SEA := Color8(24, 52, 86)
const LAND := Color8(36, 54, 50)
const LAKE := Color8(30, 66, 104)
const BORDER := Color8(92, 104, 112)
const RAIL_MAIN := Color8(232, 196, 120)
const RAIL_LIGHT := Color8(240, 150, 70)
const RAIL_GREY := Color8(130, 138, 146)
const RAIL_CASING := Color8(8, 14, 20)
const RAIL_TUNNEL := Color8(52, 60, 74)
const ROUTE := Color8(70, 210, 255)
const PIN_START := Color8(80, 230, 120)
const PIN_END := Color8(255, 90, 80)
const MARKER := Color8(255, 240, 120)
const ROUTE_SCREEN_TOL_PX := 0.05

var view := {"cx": 0.5, "cy": 0.5, "zoom": 8.0}
var data := {"ways": [], "stations": [], "places": []}
var basemap := {"land": [], "lakes": [], "borders": [], "land_bounds": [], "lake_bounds": [], "border_bounds": []}
var cache_dir := ""
var preview = null  # route plan dictionary or null
var start_ll = null  # [lat, lon] or null
var end_ll = null
var marker_ll = null
var route_stations := {}

var _tile_cache := {}
var _label_cache := {}


func _ready() -> void:
	clip_contents = true
	texture_filter = CanvasItem.TEXTURE_FILTER_NEAREST
	mouse_filter = Control.MOUSE_FILTER_IGNORE


func _proj(lon: float, lat: float) -> Vector2:
	var latc := clampf(lat, -85.05112878, 85.05112878)
	var x := (lon + 180.0) / 360.0
	var s := sin(deg_to_rad(latc))
	var y := 0.5 - log((1.0 + s) / (1.0 - s)) / (4.0 * PI)
	var span := MapData.view_span(view)
	var scale := MAP_W / span
	return Vector2((x - float(view["cx"])) * scale + MAP_W * 0.5, (y - float(view["cy"])) * scale + MAP_H * 0.5)


func _label_tex(text: String, scale: int, col: Color) -> ImageTexture:
	var key := "%s|%d|%s" % [text, scale, col.to_html()]
	if _label_cache.has(key):
		return _label_cache[key]
	var tex := MapData.make_label_texture(text, scale, col)
	_label_cache[key] = tex
	return tex


func _draw_text(x: float, y: float, text: String, col: Color, scale: int) -> void:
	var sz := MapData.text_size(text, scale)
	var tex := _label_tex(text, scale, col)
	draw_texture_rect(tex, Rect2(x - 1.0, y - 1.0, sz.x + 2.0, sz.y + 2.0), false, Color.WHITE)


func _draw() -> void:
	var sx := size.x / MAP_W
	var sy := size.y / MAP_H
	if sx <= 0.0 or sy <= 0.0:
		return
	draw_set_transform(Vector2.ZERO, 0.0, Vector2(sx, sy))
	draw_rect(Rect2(0.0, 0.0, MAP_W, MAP_H), SEA, true)
	var vis := MapData.view_visible_box(view)
	var margin_deg := maxf(absf(float(vis[3]) - float(vis[1])) * 0.03, 0.01)
	var west := float(vis[0]) - margin_deg
	var south := float(vis[1]) - margin_deg
	var east := float(vis[2]) + margin_deg
	var north := float(vis[3]) + margin_deg
	_draw_basemap(west, south, east, north)
	_draw_tiles()
	_draw_rails(west, south, east, north)
	_draw_route()
	_draw_labels(west, south, east, north, margin_deg)
	_draw_pins()


func _draw_polygon_rings(poly: Array, col: Color) -> void:
	for ri in range(poly.size()):
		var ring: PackedVector2Array = poly[ri]
		if ring.size() < 3:
			continue
		var pts := PackedVector2Array()
		pts.resize(ring.size())
		var xmin := INF
		var xmax := -INF
		var ymin := INF
		var ymax := -INF
		for i in range(ring.size()):
			var p := _proj(ring[i].x, ring[i].y)
			pts[i] = p
			xmin = minf(xmin, p.x)
			xmax = maxf(xmax, p.x)
			ymin = minf(ymin, p.y)
			ymax = maxf(ymax, p.y)
		if xmax < -8.0 or xmin > MAP_W + 8.0 or ymax < -8.0 or ymin > MAP_H + 8.0:
			continue
		if ri == 0:
			draw_colored_polygon(pts, col)
		else:
			# A hole in a land polygon shows the sea behind it.
			draw_colored_polygon(pts, SEA)


func _draw_basemap(west: float, south: float, east: float, north: float) -> void:
	if basemap["land"].is_empty():
		return
	for i in range(basemap["land"].size()):
		var bounds: Array = basemap["land_bounds"][i]
		if not MapData.bounds_visible(bounds, west, south, east, north):
			continue
		var poly: Array = basemap["land"][i]
		if poly.is_empty():
			continue
		if _poly_offscreen(poly[0]):
			continue
		_draw_polygon_rings(poly, LAND)
	for i in range(basemap["lakes"].size()):
		var bounds2: Array = basemap["lake_bounds"][i]
		if not MapData.bounds_visible(bounds2, west, south, east, north):
			continue
		var poly2: Array = basemap["lakes"][i]
		if poly2.is_empty():
			continue
		if _poly_offscreen(poly2[0]):
			continue
		_draw_polygon_rings(poly2, LAKE)
	if float(view["zoom"]) >= 2.5:
		for i in range(basemap["borders"].size()):
			var bounds3: Array = basemap["border_bounds"][i]
			if not MapData.bounds_visible(bounds3, west, south, east, north):
				continue
			var line: PackedVector2Array = basemap["borders"][i]
			var prev := _proj(line[0].x, line[0].y) if line.size() > 0 else Vector2.ZERO
			for k in range(1, line.size()):
				var cur := _proj(line[k].x, line[k].y)
				if absf(prev.x - cur.x) <= MAP_W and absf(prev.y - cur.y) <= MAP_H:
					if _seg_on_canvas(prev, cur, 2.0):
						draw_line(prev, cur, BORDER, 0.9, false)
				prev = cur


func _poly_offscreen(outer_ring: PackedVector2Array) -> bool:
	var xmin := INF
	var xmax := -INF
	var ymin := INF
	var ymax := -INF
	for p in outer_ring:
		var q := _proj(p.x, p.y)
		xmin = minf(xmin, q.x)
		xmax = maxf(xmax, q.x)
		ymin = minf(ymin, q.y)
		ymax = maxf(ymax, q.y)
	return xmax < -8.0 or xmin > MAP_W + 8.0 or ymax < -8.0 or ymin > MAP_H + 8.0


func _seg_on_canvas(a: Vector2, b: Vector2, margin: float) -> bool:
	var w := MAP_W + margin
	var h := MAP_H + margin
	return not ((a.x < -margin and b.x < -margin) or (a.x > w and b.x > w) or (a.y < -margin and b.y < -margin) or (a.y > h and b.y > h))


# ------------------------------------------------------------- tiles --------
func _visible_tiles() -> Array:
	var z := int(round(clampf(float(view["zoom"]), 0.0, 18.0)))
	var n := 1 << z
	var span := MapData.view_span(view)
	var aspect := MAP_H / MAP_W
	var left := float(view["cx"]) - span * 0.5
	var right := float(view["cx"]) + span * 0.5
	var top := float(view["cy"]) - span * aspect * 0.5
	var bottom := float(view["cy"]) + span * aspect * 0.5
	var x0 := clampi(int(floor(left * n)), 0, n - 1)
	var x1 := clampi(int(floor(right * n)), 0, n - 1)
	var y0 := clampi(int(floor(top * n)), 0, n - 1)
	var y1 := clampi(int(floor(bottom * n)), 0, n - 1)
	var out: Array = []
	for y in range(y0, y1 + 1):
		for x in range(x0, x1 + 1):
			out.append(Vector3i(z, x, y))
			if out.size() >= 64:
				return out
	return out


func _tile_texture(key: Vector3i) -> Texture2D:
	if _tile_cache.has(key):
		return _tile_cache[key]
	var path := cache_dir.path_join("tiles").path_join("%d.%d.%d.256.tile.png" % [key.x, key.y, key.z])
	if not FileAccess.file_exists(path):
		return null
	var img := Image.load_from_file(path)
	if img == null:
		return null
	var tex := ImageTexture.create_from_image(img)
	_tile_cache[key] = tex
	return tex


func _draw_tiles() -> void:
	if cache_dir == "":
		return
	var span := MapData.view_span(view)
	var aspect := MAP_H / MAP_W
	var left := float(view["cx"]) - span * 0.5
	var top := float(view["cy"]) - span * aspect * 0.5
	var scale := MAP_W / span
	for key in _visible_tiles():
		var tex := _tile_texture(key)
		if tex == null:
			continue
		var n := float(1 << key.x)
		var tile_w := 1.0 / n
		var x0 := (float(key.y) * tile_w - left) * scale
		var y0 := (float(key.z) * tile_w - top) * scale
		var ts := tile_w * scale
		draw_texture_rect(tex, Rect2(x0, y0, ts, ts), false, Color.WHITE)


# ------------------------------------------------------------- rails --------
func _way_in_view(way: Dictionary, west: float, south: float, east: float, north: float) -> bool:
	var lats: PackedFloat64Array = way["lat"]
	var lons: PackedFloat64Array = way["lon"]
	if lats.is_empty():
		return false
	var min_lat := INF
	var max_lat := -INF
	var min_lon := INF
	var max_lon := -INF
	for i in range(lats.size()):
		min_lon = minf(min_lon, lons[i])
		max_lon = maxf(max_lon, lons[i])
		min_lat = minf(min_lat, lats[i])
		max_lat = maxf(max_lat, lats[i])
	return not (max_lon < west or min_lon > east or max_lat < south or min_lat > north)


func _dashed(pts: PackedVector2Array, col: Color, width: float, dash: float, gap: float) -> void:
	var period := maxf(dash + gap, 0.5)
	var acc := 0.0
	for i in range(pts.size() - 1):
		var a := pts[i]
		var b := pts[i + 1]
		var d := b - a
		var length := d.length()
		if length < 0.01:
			continue
		var t0 := 0.0
		while t0 < length:
			var phase := fposmod(acc + t0, period)
			var t1 := 0.0
			var on := false
			if phase < dash:
				t1 = minf(t0 + (dash - phase), length)
				on = true
			else:
				t1 = minf(t0 + (period - phase), length)
				on = false
			if on:
				draw_line(a + d * (t0 / length), a + d * (t1 / length), col, width, false)
			if t1 <= t0:
				break
			t0 = t1
		acc += length


func _draw_rails(west: float, south: float, east: float, north: float) -> void:
	if float(view["zoom"]) < 4.0:
		return
	var main_segs: Array = []
	var light_segs: Array = []
	var grey_segs: Array = []
	var casing_segs: Array = []
	var pts := PackedVector2Array()
	for way in data["ways"]:
		if not bool(way.get("live", true)):
			continue
		if not _way_in_view(way, west, south, east, north):
			continue
		var lats: PackedFloat64Array = way["lat"]
		var lons: PackedFloat64Array = way["lon"]
		pts.resize(lats.size())
		for i in range(lats.size()):
			pts[i] = _proj(lons[i], lats[i])
		var railway := str(way["railway"])
		var bucket := 2
		if railway == "rail":
			var svc := str(way["service"])
			if svc == "spur" or svc == "siding" or svc == "yard":
				bucket = 2
			elif bool(way["drivable"]):
				bucket = 0
			else:
				bucket = 2
		elif railway == "light_rail":
			bucket = 1
		var width := 1.4 if bucket == 0 else (1.3 if bucket == 1 else 1.0)
		var layer := int(way["layer"])
		var tunnel: bool = bool(way["tunnel"]) and layer <= 0
		var bridge: bool = bool(way["bridge"]) and layer >= 0
		if tunnel:
			_dashed(pts, RAIL_TUNNEL, width, 6.0, 4.0)
			continue
		var target: Array = main_segs if bucket == 0 else (light_segs if bucket == 1 else grey_segs)
		for i in range(pts.size() - 1):
			var a := pts[i]
			var b := pts[i + 1]
			if not _seg_on_canvas(a, b, 6.0):
				continue
			if bridge:
				casing_segs.append([a, b])
			target.append([a, b])
	for s in casing_segs:
		draw_line(s[0], s[1], RAIL_CASING, 4.4, false)
	for s in main_segs:
		draw_line(s[0], s[1], RAIL_MAIN, 1.4, false)
	for s in light_segs:
		draw_line(s[0], s[1], RAIL_LIGHT, 1.3, false)
	for s in grey_segs:
		draw_line(s[0], s[1], RAIL_GREY, 1.0, false)


# ------------------------------------------------------------- route --------
func _simplify(points: PackedVector2Array, tol: float) -> PackedVector2Array:
	var n := points.size()
	if n <= 2 or tol <= 0.0:
		return points
	var keep := PackedByteArray()
	keep.resize(n)
	keep.fill(0)
	keep[0] = 1
	keep[n - 1] = 1
	var stack: Array = [[0, n - 1]]
	var tol2 := tol * tol
	while not stack.is_empty():
		var seg = stack.pop_back()
		var a := int(seg[0])
		var b := int(seg[1])
		if b <= a + 1:
			continue
		var ax := points[a].x
		var ay := points[a].y
		var dx := points[b].x - ax
		var dy := points[b].y - ay
		var len2 := dx * dx + dy * dy
		var best := -1
		var best_d2 := tol2
		for i in range(a + 1, b):
			var px := points[i].x
			var py := points[i].y
			var t := 0.0
			if len2 > 1e-12:
				t = clampf(((px - ax) * dx + (py - ay) * dy) / len2, 0.0, 1.0)
			var ex := px - (ax + dx * t)
			var ey := py - (ay + dy * t)
			var d2 := ex * ex + ey * ey
			if d2 > best_d2:
				best_d2 = d2
				best = i
		if best >= 0:
			keep[best] = 1
			stack.append([a, best])
			stack.append([best, b])
	var out := PackedVector2Array()
	for i in range(n):
		if keep[i] == 1:
			out.append(points[i])
	return out


func _draw_route() -> void:
	if preview == null:
		return
	var lats: PackedFloat64Array = preview.get("lat", PackedFloat64Array())
	var lons: PackedFloat64Array = preview.get("lon", PackedFloat64Array())
	if lats.size() < 2:
		return
	var raw := PackedVector2Array()
	raw.resize(lats.size())
	for i in range(lats.size()):
		raw[i] = _proj(lons[i], lats[i])
	var pts := _simplify(raw, ROUTE_SCREEN_TOL_PX)
	for i in range(pts.size() - 1):
		if _seg_on_canvas(pts[i], pts[i + 1], 8.0):
			draw_line(pts[i], pts[i + 1], Color8(8, 20, 30), 6.0, false)
	for i in range(pts.size() - 1):
		if _seg_on_canvas(pts[i], pts[i + 1], 8.0):
			draw_line(pts[i], pts[i + 1], ROUTE, 3.4, false)


# ------------------------------------------------------------- labels -------
var _placed: Array = []


func _overlaps(x: float, y: float, tw: float, th: float) -> bool:
	for b in _placed:
		if x < float(b[2]) + 7.0 and x + tw + 7.0 > float(b[0]) and y < float(b[3]) + 5.0 and y + th + 5.0 > float(b[1]):
			return true
	return false


func _draw_labels(west: float, south: float, east: float, north: float, margin: float) -> void:
	_placed = []
	var zoom := float(view["zoom"])
	if zoom >= 6.5:
		var places: Array = data["places"].duplicate()
		places.sort_custom(func(a, b): return int(a["rank"]) < int(b["rank"]))
		for p in places:
			var rank := int(p["rank"])
			var min_zoom := 6.5 if rank == 0 else (8.5 if rank == 1 else (11.0 if rank == 2 else 13.0))
			if zoom < min_zoom:
				continue
			var lat := float(p["lat"])
			var lon := float(p["lon"])
			if lon < west - margin or lon > east + margin or lat < south - margin or lat > north + margin:
				continue
			var q := _proj(lon, lat)
			var scale := 3 if rank == 0 else 2
			var sz := MapData.text_size(str(p["name"]), scale)
			if q.x < -sz.x or q.y < -sz.y or q.x > MAP_W + sz.x or q.y > MAP_H + sz.y:
				continue
			var lx := clampf(q.x - sz.x * 0.5, 3.0, maxf(MAP_W - sz.x - 3.0, 3.0))
			var ly := clampf(q.y - sz.y * 0.5, 3.0, maxf(MAP_H - sz.y - 3.0, 3.0))
			if _overlaps(lx, ly, sz.x, sz.y):
				continue
			_placed.append([lx, ly, lx + sz.x, ly + sz.y])
			if rank <= 1:
				draw_circle(q, 2.2, Color8(240, 236, 222))
			_draw_text(lx, ly, str(p["name"]), Color8(246, 242, 228), scale)
	if zoom >= 9.0:
		var st_scale := 3 if zoom >= 13.0 else 2
		for s in data["stations"]:
			var lat2 := float(s["lat"])
			var lon2 := float(s["lon"])
			if lon2 < west - margin or lon2 > east + margin or lat2 < south - margin or lat2 > north + margin:
				continue
			var q2 := _proj(lon2, lat2)
			if q2.x < -10.0 or q2.y < -10.0 or q2.x > MAP_W + 10.0 or q2.y > MAP_H + 10.0:
				continue
			draw_circle(q2, 3.4, Color(12.0 / 255.0, 20.0 / 255.0, 28.0 / 255.0, 230.0 / 255.0))
			draw_circle(q2, 2.3, Color8(250, 250, 250))
			var sname := str(s["name"])
			if sname == "":
				continue
			var sz2 := MapData.text_size(sname, st_scale)
			var ly2 := q2.y - sz2.y * 0.5
			# Leave room for the A/B pin (radius 7.5 map px) over the station dot.
			var lx2 := q2.x + 12.0
			if _overlaps(lx2, ly2, sz2.x, sz2.y):
				lx2 = q2.x - 12.0 - sz2.x
				if _overlaps(lx2, ly2, sz2.x, sz2.y):
					continue
			lx2 = clampf(lx2, 3.0, maxf(MAP_W - sz2.x - 3.0, 3.0))
			ly2 = clampf(ly2, 3.0, maxf(MAP_H - sz2.y - 3.0, 3.0))
			if _overlaps(lx2, ly2, sz2.x, sz2.y):
				continue
			_placed.append([lx2, ly2, lx2 + sz2.x, ly2 + sz2.y])
			var on_route := route_stations.has(sname)
			var colour := Color8(255, 222, 128) if on_route else Color8(232, 237, 244)
			_draw_text(lx2, ly2, sname, colour, st_scale)


func _draw_pins() -> void:
	if start_ll != null:
		var q := _proj(float(start_ll[1]), float(start_ll[0]))
		draw_circle(q, 7.5, Color(10.0 / 255.0, 16.0 / 255.0, 22.0 / 255.0, 240.0 / 255.0))
		draw_circle(q, 5.5, PIN_START)
		_draw_text(q.x - 2.6, q.y - 3.5, "A", Color8(8, 24, 12), 1)
	if end_ll != null:
		var q2 := _proj(float(end_ll[1]), float(end_ll[0]))
		draw_circle(q2, 7.5, Color(10.0 / 255.0, 16.0 / 255.0, 22.0 / 255.0, 240.0 / 255.0))
		draw_circle(q2, 5.5, PIN_END)
		_draw_text(q2.x - 2.6, q2.y - 3.5, "B", Color8(30, 8, 8), 1)
	if marker_ll != null:
		var q3 := _proj(float(marker_ll[1]), float(marker_ll[0]))
		draw_circle(q3, 5.0, Color(255.0 / 255.0, 240.0 / 255.0, 120.0 / 255.0, 230.0 / 255.0))
		draw_circle(q3, 2.0, Color8(30, 30, 30))
