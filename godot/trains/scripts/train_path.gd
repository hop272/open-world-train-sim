extends RefCounted
# Track path for one train: samples along the line with position, heading,
# grade and speed limit. The proof builds a demo line with add_straight /
# add_curve; the merged game can hand over its own track samples with
# set_samples() (the track owner supplies the same values: world position of
# the rail top, heading in radians (0 = +Z), grade in percent, limit in km/h).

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
	# Replace the previous limit at the boundary sample so a new limit starts
	# where it is set.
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


static func grade_to_rise(ds: float, grade_pct: float) -> float:
	return ds * grade_pct / 100.0


func sample(s: float) -> Dictionary:
	var n := s_arr.size()
	if n == 0:
		return {"pos": Vector3.ZERO, "heading": 0.0, "grade": 0.0, "limit": 160.0}
	var sc: float = clampf(s, 0.0, length)
	var f: float = sc / STEP
	var i: int = int(floor(f))
	if i >= n - 1:
		i = n - 2
	if i < 0:
		i = 0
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
	var a: float = clampf(s - consist_len, 0.0, length)
	var b: float = clampf(s, 0.0, length)
	var ia: int = clampi(int(a / STEP), 0, s_arr.size() - 1)
	var ib: int = clampi(int(b / STEP), 0, s_arr.size() - 1)
	var lim := 1000.0
	for i in range(ia, ib + 1):
		lim = minf(lim, l_arr[i])
	return lim


func minimap_points() -> PackedVector2Array:
	var pts := PackedVector2Array()
	for i in range(s_arr.size()):
		pts.append(Vector2(x_arr[i], z_arr[i]))
	return pts


# A demo line for the proof: straights and curves with different speed limits,
# about 9 km long.
static func demo():
	var p = new()
	p.add_straight(500.0, 0.0, 200.0)
	p.add_curve(1500.0, 35.0, 0.3, 200.0)
	p.add_straight(700.0, 0.6, 200.0)
	p.add_curve(1100.0, -55.0, 0.0, 160.0)
	p.add_straight(1000.0, -0.4, 160.0)
	p.add_curve(700.0, 80.0, 0.0, 100.0)
	p.add_straight(1400.0, 0.0, 80.0)
	p.add_curve(1300.0, -30.0, 0.4, 160.0)
	p.add_straight(1300.0, 0.2, 200.0)
	p.add_curve(1800.0, 20.0, 0.0, 200.0)
	p.add_straight(1200.0, 0.0, 200.0)
	return p
