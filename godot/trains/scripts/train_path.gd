extends RefCounted
# Track path for one train: samples along the line with position, heading,
# grade and speed limit. The proof and the built-in routes use add_straight /
# add_curve; the merged game hands over its own track samples with
# set_samples() (world position of the rail top, heading in radians (0 = +Z),
# grade in percent, limit in km/h) or from_world() with the world core's
# OWWorld node.

const STEP := 5.0

var s_arr := PackedFloat32Array()
var x_arr := PackedFloat32Array()
var y_arr := PackedFloat32Array()
var z_arr := PackedFloat32Array()
var h_arr := PackedFloat32Array()
var g_arr := PackedFloat32Array()
var l_arr := PackedFloat32Array()
var length := 0.0

var _x := 0.0
var _y := 0.0
var _z := 0.0
var _h := 0.0
var _s := 0.0
var _limit := 160.0
var _grade := 0.0


func _init() -> void:
	# First sample at s = 0.
	s_arr.append(0.0)
	x_arr.append(0.0)
	y_arr.append(0.0)
	z_arr.append(0.0)
	h_arr.append(0.0)
	g_arr.append(0.0)
	l_arr.append(160.0)


func add_straight(len_m: float, grade_pct: float, limit_kmh: float) -> void:
	_limit = limit_kmh
	_grade = grade_pct
	var left := len_m
	while left > 0.001:
		var ds: float = min(STEP, left)
		_advance(ds, 0.0)
		left -= ds


# Signed angle in degrees: positive turns toward +X (the train's left when
# facing +Z). radius_m is the curve radius.
func add_curve(radius_m: float, angle_deg: float, grade_pct: float, limit_kmh: float) -> void:
	_limit = limit_kmh
	_grade = grade_pct
	var arc := deg_to_rad(absf(angle_deg)) * radius_m
	var left := arc
	var signum := signf(angle_deg)
	while left > 0.001:
		var ds: float = min(STEP, left)
		_advance(ds, signum * ds / radius_m)
		left -= ds


func _advance(ds: float, dh: float) -> void:
	var hm := _h + dh * 0.5
	_x += sin(hm) * ds
	_z += cos(hm) * ds
	_y += grade_to_rise(ds, _grade)
	_h += dh
	_s += ds
	s_arr.append(_s)
	x_arr.append(_x)
	y_arr.append(_y)
	z_arr.append(_z)
	h_arr.append(_h)
	g_arr.append(_grade)
	l_arr.append(_limit)
	length = _s


# Hand over samples from an existing track (for example the project core's
# track mesh). All arrays must have the same length, sorted by s.
func set_samples(s: PackedFloat32Array, x: PackedFloat32Array, y: PackedFloat32Array, z: PackedFloat32Array, h: PackedFloat32Array, g: PackedFloat32Array, l: PackedFloat32Array) -> void:
	s_arr = s
	x_arr = x
	y_arr = y
	z_arr = z
	h_arr = h
	g_arr = g
	l_arr = l
	length = s_arr[s_arr.size() - 1] if s_arr.size() > 0 else 0.0


# Build a path from the world core's route (OWWorld on branch main-rc-cpp):
# route_polyline(step, 0, 0) gives the rail-top points along the drivable
# line. Heading and terrain grade come from the point deltas. The world core
# also supplies the data-driven line speed profile (OSM maxspeed tags and
# Network Rail speed tables; 0 = no data -> max_limit_kmh default) and real
# gradient profile (NWR gradient tables and OSM tags; -999 = none -> keep the
# terrain grade).
static func from_world(world, step: float = 1.0, max_limit_kmh: float = 160.0):
	var p = new()
	var pts: PackedVector3Array = world.route_polyline(step, 0.0, 0.0)
	if pts.size() < 2:
		return p
	var s_a := PackedFloat32Array()
	var x_a := PackedFloat32Array()
	var y_a := PackedFloat32Array()
	var z_a := PackedFloat32Array()
	var h_a := PackedFloat32Array()
	var g_a := PackedFloat32Array()
	var l_a := PackedFloat32Array()
	var dist := 0.0
	var n: int = pts.size()
	var spd_prof := PackedFloat32Array()
	var grd_prof := PackedFloat32Array()
	if world.has_method("route_speed_profile"):
		spd_prof = world.route_speed_profile()
	if world.has_method("route_grade_profile"):
		grd_prof = world.route_grade_profile()
	var prof_n: int = spd_prof.size()
	for i in range(n):
		var p0: Vector3 = pts[i]
		# A 4 m central baseline keeps heading and grade steady between samples;
		# the route itself is fitted at the same 1 m spacing.
		var p1: Vector3 = pts[maxi(i - 2, 0)]
		var p2: Vector3 = pts[mini(i + 2, n - 1)]
		if i > 0:
			dist += p0.distance_to(pts[i - 1])
		var d: Vector3 = p2 - p1
		var flat: float = Vector2(d.x, d.z).length()
		var heading: float = atan2(d.x, d.z)
		var grade: float = clampf((d.y / maxf(flat, 0.001)) * 100.0, -5.0, 5.0)
		var lim: float = max_limit_kmh
		var grd: float = grade
		if prof_n > 0:
			var pi: int = i if prof_n == n else int(round(float(i) * float(prof_n - 1) / float(maxi(n - 1, 1))))
			var pv: float = spd_prof[pi]
			if pv > 0.0:
				lim = pv
			if pi < grd_prof.size() and grd_prof[pi] > -900.0:
				grd = grd_prof[pi]
		s_a.append(dist)
		x_a.append(p0.x)
		y_a.append(p0.y)
		z_a.append(p0.z)
		h_a.append(heading)
		g_a.append(grd)
		l_a.append(lim)
	p.set_samples(s_a, x_a, y_a, z_a, h_a, g_a, l_a)
	return p


# Override the speed limits along the line. table entries are [at_m, limit_kmh]
# sorted by at_m; each limit applies from at_m to the next entry.
func apply_limits(table: Array) -> void:
	if table.is_empty():
		return
	for i in range(l_arr.size()):
		var lim: float = float(table[0][1])
		for e in table:
			if s_arr[i] >= float(e[0]):
				lim = float(e[1])
		l_arr[i] = lim


static func grade_to_rise(ds: float, grade_pct: float) -> float:
	return ds * grade_pct / 100.0


# Index of the sample segment [i, i+1] that holds s (works for any sample
# spacing, uniform or not).
func _segment_index(s: float) -> int:
	var n := s_arr.size()
	if n < 2:
		return 0
	var lo := 0
	var hi := n - 2
	while lo < hi:
		var mid: int = (lo + hi + 1) >> 1
		if s_arr[mid] <= s:
			lo = mid
		else:
			hi = mid - 1
	return lo


func sample(s: float) -> Dictionary:
	var n := s_arr.size()
	if n == 0:
		return {"pos": Vector3.ZERO, "heading": 0.0, "grade": 0.0, "limit": 160.0}
	var sc: float = clampf(s, s_arr[0], length)
	var i: int = _segment_index(sc)
	var t: float = clampf((sc - s_arr[i]) / maxf(0.0001, s_arr[i + 1] - s_arr[i]), 0.0, 1.0)
	var pos := Vector3(lerpf(x_arr[i], x_arr[i + 1], t), lerpf(y_arr[i], y_arr[i + 1], t), lerpf(z_arr[i], z_arr[i + 1], t))
	var dh := wrapf(h_arr[i + 1] - h_arr[i], -PI, PI)
	return {
		"pos": pos,
		"heading": h_arr[i] + dh * t,
		"grade": lerpf(g_arr[i], g_arr[i + 1], t),
		"limit": l_arr[i + 1] if t > 0.5 else l_arr[i],
	}


func heading_at(s: float) -> float:
	var smp := sample(s)
	return float(smp["heading"])


# World transform of a vehicle whose centre is at distance s along the line,
# fitted through the rail heights at its front and rear bogies. Vehicle local
# +Z is forward, +Y up. The body centre sits at the mean of the two bogie rail
# heights and its pitch comes from the difference between them.
func transform_vehicle(center_s: float, half_bogie_m: float) -> Transform3D:
	var half: float = maxf(0.0, half_bogie_m)
	var s_f: float = clampf(center_s + half, 0.0, length)
	var s_r: float = clampf(center_s - half, 0.0, length)
	var pf: Vector3 = sample(s_f)["pos"]
	var pr: Vector3 = sample(s_r)["pos"]
	var dir: Vector3 = pf - pr
	if dir.length() < 0.0001:
		return transform_at(center_s)
	var fwd: Vector3 = dir.normalized()
	var mid: Vector3 = (pf + pr) * 0.5
	var side: Vector3 = Vector3.UP.cross(fwd)
	if side.length() < 0.0001:
		side = Vector3.RIGHT
	side = side.normalized()
	var up: Vector3 = fwd.cross(side).normalized()
	return Transform3D(Basis(side, up, fwd), mid)


# Body pitch (radians, positive nose up) from the two bogie rail heights.
func bogie_tilt(center_s: float, half_bogie_m: float) -> float:
	var half: float = maxf(0.0, half_bogie_m)
	var s_f: float = clampf(center_s + half, 0.0, length)
	var s_r: float = clampf(center_s - half, 0.0, length)
	var pf: Vector3 = sample(s_f)["pos"]
	var pr: Vector3 = sample(s_r)["pos"]
	var dir: Vector3 = pf - pr
	if dir.length() < 0.0001:
		var g: float = float(sample(center_s)["grade"]) / 100.0
		return atan(g)
	return asin(clampf(dir.normalized().y, -1.0, 1.0))


# World transform of a vehicle whose centre is at distance s along the line.
# Vehicle local +Z is forward, +Y up.
func transform_at(s: float) -> Transform3D:
	var smp := sample(s)
	var pos: Vector3 = smp["pos"]
	var h: float = smp["heading"]
	var g: float = float(smp["grade"]) / 100.0
	var fwd := Vector3(sin(h), g, cos(h)).normalized()
	var side := Vector3.UP.cross(fwd).normalized()
	var up := fwd.cross(side).normalized()
	return Transform3D(Basis(side, up, fwd), pos)


# Speed limit that applies to the front of the train at s: the lowest limit
# under the train, so the whole consist obeys the line.
func speed_limit_for(s: float, consist_len: float) -> float:
	var n := s_arr.size()
	if n == 0:
		return 160.0
	var a: float = clampf(s - consist_len, s_arr[0], length)
	var b: float = clampf(s, s_arr[0], length)
	var ia: int = _segment_index(a)
	var ib: int = _segment_index(b)
	var lim := 1000.0
	for i in range(ia, mini(ib + 1, n - 1) + 1):
		lim = minf(lim, l_arr[i])
	return lim


func minimap_points() -> PackedVector2Array:
	var pts := PackedVector2Array()
	for i in range(s_arr.size()):
		pts.append(Vector2(x_arr[i], z_arr[i]))
	return pts
