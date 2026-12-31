extends RefCounted
# Procedural tree prototypes for the instanced tree renderer.
# Builds two shared meshes once per process (cached):
#   [0] broadleaf: trunk, limbs and twigs plus many crossed leaf-cluster cards
#       arranged on an uneven rounded crown shell;
#   [1] conifer: tall trunk plus uneven drooping needle-spray cards in a narrow
#       whorled crown with an irregular outline.
# Each mesh has two surfaces (bark, leaves) and three LOD levels in one vertex
# buffer. UV2.x is the LOD level, UV2.y the card id (0 = bark). tree.gdshader
# collapses the levels the camera does not need and moves each card a little per
# tree so no two crowns are stamped. Leaf and bark textures are generated in
# code here (RGBA8, mipmapped, leaf colours bled into the transparent pixels so
# mips give no dark halo). No downloads and no third-party assets.

const SHADER := "res://core/shaders/tree.gdshader"
const H0 := 10.0          # prototype authoring height (m): local y = 1 is this tall
const BARK_TILE_M := 0.9  # bark texture repeat along the trunk (metres)
const BARK_BROAD := Color(0.63, 0.56, 0.47)
const BARK_CONIFER := Color(0.76, 0.52, 0.38)

static var _cache: Dictionary = {}


class Geo:
	var v := PackedVector3Array()
	var n := PackedVector3Array()
	var c := PackedColorArray()
	var uv := PackedVector2Array()
	var uv2 := PackedVector2Array()
	var idx := PackedInt32Array()

	func vert(p: Vector3, nn: Vector3, col: Color, t: Vector2, lod: float, card: float) -> int:
		var i := v.size()
		v.push_back(p)
		n.push_back(nn)
		c.push_back(col)
		uv.push_back(t)
		uv2.push_back(Vector2(lod, card))
		return i

	func tri(a: int, b: int, c_: int) -> void:
		idx.push_back(a)
		idx.push_back(b)
		idx.push_back(c_)

	func arrays() -> Array:
		var a := []
		a.resize(Mesh.ARRAY_MAX)
		a[Mesh.ARRAY_VERTEX] = v
		a[Mesh.ARRAY_NORMAL] = n
		a[Mesh.ARRAY_COLOR] = c
		a[Mesh.ARRAY_TEX_UV] = uv
		a[Mesh.ARRAY_TEX_UV2] = uv2
		a[Mesh.ARRAY_INDEX] = idx
		return a


static func _rnd(st: Array) -> float:
	st[0] = (int(st[0]) * 1103515245 + 12345) & 0x7fffffff
	return float(st[0]) / 2147483648.0


# Build (or return the cached) prototypes and materials. Returns
# {"broadleaf": ArrayMesh, "conifer": ArrayMesh, "mats": [ShaderMaterial...], "report": String}.
static func build() -> Dictionary:
	if not _cache.is_empty():
		return _cache
	var sh := load(SHADER) as Shader
	if sh == null:
		return {}
	var bark_tex := _bark_tex()
	var leaf_b := _leaf_tex()
	var leaf_c := _needle_tex()
	var bush_tex := _bush_tex()
	var grass_tex := _grass_tex()

	var bark_mat := ShaderMaterial.new()
	bark_mat.shader = sh
	bark_mat.set_shader_parameter("leaf_mode", 0.0)
	bark_mat.set_shader_parameter("bark_tex", bark_tex)
	bark_mat.set_shader_parameter("leaf_tex", leaf_b)

	var leaf_mat_b := ShaderMaterial.new()
	leaf_mat_b.shader = sh
	leaf_mat_b.set_shader_parameter("leaf_mode", 1.0)
	leaf_mat_b.set_shader_parameter("leaf_tex", leaf_b)
	leaf_mat_b.set_shader_parameter("bark_tex", bark_tex)
	leaf_mat_b.set_shader_parameter("jitter", Vector3(0.075, 0.050, 0.075))

	var leaf_mat_c := ShaderMaterial.new()
	leaf_mat_c.shader = sh
	leaf_mat_c.set_shader_parameter("leaf_mode", 1.0)
	leaf_mat_c.set_shader_parameter("leaf_tex", leaf_c)
	leaf_mat_c.set_shader_parameter("bark_tex", bark_tex)
	leaf_mat_c.set_shader_parameter("jitter", Vector3(0.030, 0.040, 0.030))

	# Bushes and grass use the same tree shader and prototype layout (bark +
	# alpha-tested leaf cards, LOD levels in UV2.x, per-instance tint and seed),
	# with shorter LOD and fade distances for their smaller size. Wind stays off
	# for all of them (see OPEN_WORLD.md), so they share the same wind handling.
	var bush_mat := ShaderMaterial.new()
	bush_mat.shader = sh
	bush_mat.set_shader_parameter("leaf_mode", 1.0)
	bush_mat.set_shader_parameter("leaf_tex", bush_tex)
	bush_mat.set_shader_parameter("bark_tex", bark_tex)
	bush_mat.set_shader_parameter("jitter", Vector3(0.030, 0.024, 0.030))
	bush_mat.set_shader_parameter("lod1_dist", 42.0)
	bush_mat.set_shader_parameter("lod2_dist", 115.0)
	bush_mat.set_shader_parameter("fade_start", 240.0)
	bush_mat.set_shader_parameter("fade_end", 320.0)

	var grass_mat := ShaderMaterial.new()
	grass_mat.shader = sh
	grass_mat.set_shader_parameter("leaf_mode", 1.0)
	grass_mat.set_shader_parameter("leaf_tex", grass_tex)
	grass_mat.set_shader_parameter("bark_tex", bark_tex)
	grass_mat.set_shader_parameter("jitter", Vector3.ZERO)
	# Grass uses its own smooth three-level handoff instead of the hard tree LOD
	# switch. Each level shrinks into the ground while the next grows in, over
	# wide bands, so there is no pop or hard ring at any distance.
	grass_mat.set_shader_parameter("lod_blend", 1.0)
	grass_mat.set_shader_parameter("lod0_fade_start", 26.0)
	grass_mat.set_shader_parameter("lod0_fade_end", 46.0)
	grass_mat.set_shader_parameter("lod1_fade_start", 86.0)
	grass_mat.set_shader_parameter("lod1_fade_end", 122.0)
	grass_mat.set_shader_parameter("fade_start", 140.0)
	grass_mat.set_shader_parameter("fade_end", 210.0)

	var bb: Geo = Geo.new()
	var bl: Geo = Geo.new()
	_make_broadleaf(bb, bl)
	var cb: Geo = Geo.new()
	var cl: Geo = Geo.new()
	_make_conifer(cb, cl)

	var broad := _mesh(bb, bl, bark_mat, leaf_mat_b)
	var conifer := _mesh(cb, cl, bark_mat, leaf_mat_c)

	var bushes: Array = []
	var bush_tris: Array = []
	for kind in range(3):
		var bk: Geo = Geo.new()
		var lf: Geo = Geo.new()
		_make_bush(bk, lf, kind)
		bushes.append(_mesh(bk, lf, bark_mat, bush_mat))
		bush_tris.append(bk.idx.size() / 3 + lf.idx.size() / 3)
	var grass: Array = []
	var grass_tris: Array = []
	for kind in range(2):
		var gf: Geo = Geo.new()
		_make_grass(gf, kind)
		grass.append(_single_mesh(gf, grass_mat))
		grass_tris.append(gf.idx.size() / 3)

	var report := "[tree] prototypes: broadleaf tris=%d verts=%d (bark %d + leaves %d), conifer tris=%d verts=%d (bark %d + leaves %d); bushes shrub/gorse/bramble tris=%s, grass tuft/clump total tris=%s (LOD0 10/22 + LOD1 4/6 + LOD2 2/2); textures leaf 256x256 RGBA x4 + bark 128x128 RGB, %d bytes; tree LOD 70/240 m fade 650..820 m, bush LOD 42/115 m fade 240..320 m, grass LOD bands 26..46 / 86..122 m fade 140..210 m" % [
		(bb.idx.size() + bl.idx.size()) / 3, bb.v.size() + bl.v.size(), bb.idx.size() / 3, bl.idx.size() / 3,
		(cb.idx.size() + cl.idx.size()) / 3, cb.v.size() + cl.v.size(), cb.idx.size() / 3, cl.idx.size() / 3,
		str(bush_tris), str(grass_tris),
		256 * 256 * 4 * 4 + 128 * 128 * 3]
	_cache = {"broadleaf": broad, "conifer": conifer, "bushes": bushes, "grass": grass,
		"mats": [leaf_mat_b, leaf_mat_c, bush_mat, grass_mat], "report": report,
		"tris": [bl.idx.size() / 3 + bb.idx.size() / 3, cl.idx.size() / 3 + cb.idx.size() / 3], "bush_tris": bush_tris,
		"grass_tris": grass_tris}
	print(report)
	return _cache


static func _mesh(bark: Geo, leaf: Geo, bark_mat: ShaderMaterial, leaf_mat: ShaderMaterial) -> ArrayMesh:
	var m := ArrayMesh.new()
	m.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, bark.arrays())
	m.surface_set_material(0, bark_mat)
	m.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, leaf.arrays())
	m.surface_set_material(1, leaf_mat)
	return m


# --------------------------------------------------------------- geometry ----
# Tapered tube (trunk, limb or twig) along a polyline. Bark UVs run around the
# circumference and along the length in metres; shade darkens toward the base.
static func _tube(g: Geo, pts: Array, radii: Array, sides: int, lod: float, s0: float, s1: float, tint: Color, uv_off: float) -> void:
	var n := pts.size()
	if n < 2:
		return
	var base := g.v.size()
	var acc := 0.0
	for i in range(n):
		var p: Vector3 = pts[i]
		var t: Vector3
		if i == 0:
			t = pts[1] - p
		elif i == n - 1:
			t = p - pts[i - 1]
		else:
			t = pts[i + 1] - pts[i - 1]
		t = t.normalized()
		var side := t.cross(Vector3(0.0, 1.0, 0.0))
		if side.length() < 0.05:
			side = t.cross(Vector3(1.0, 0.0, 0.0))
		side = side.normalized()
		var fwd := side.cross(t).normalized()
		var r: float = radii[i]
		if i > 0:
			acc += (pts[i] - pts[i - 1]).length()
		var shade := lerpf(s0, s1, float(i) / float(maxi(n - 1, 1)))
		var col := Color(tint.r * shade, tint.g * shade, tint.b * shade, 1.0)
		for k in range(sides):
			var a := TAU * float(k) / float(sides)
			var nrm := side * cos(a) + fwd * sin(a)
			var vv := Vector2(2.0 * float(k) / float(sides), acc * H0 / BARK_TILE_M + uv_off)
			g.vert(p + nrm * r, nrm, col, vv, lod, 0.0)
	for i in range(n - 1):
		for k in range(sides):
			var a0 := base + i * sides + k
			var a1 := base + i * sides + (k + 1) % sides
			var b0 := a0 + sides
			var b1 := a1 + sides
			g.tri(a0, a1, b1)
			g.tri(a0, b1, b0)


# One two-sided leaf-cluster card. The texture is full-card: stem at the bottom
# edge, leaves fanning up to the top edge. All four corners share the card id so
# the shader moves the whole card as one piece.
static func _card(g: Geo, centre: Vector3, normal: Vector3, hw: float, hh: float, roll: float, nrm: Vector3, shade: float, lod: float, card_id: int, flip_u: bool) -> void:
	var nn := normal.normalized()
	var ref := Vector3(0.0, 1.0, 0.0)
	var ux := nn.cross(ref)
	if ux.length() < 0.05:
		ux = nn.cross(Vector3(1.0, 0.0, 0.0))
	ux = ux.normalized()
	var uy := ux.cross(nn).normalized()
	var cr := cos(roll)
	var sr := sin(roll)
	var ax := ux * cr + uy * sr
	var ay := uy * cr - ux * sr
	var c := Color(shade, shade, shade, 1.0)
	var u0 := 1.0 if flip_u else 0.0
	var u1 := 0.0 if flip_u else 1.0
	var cid := float(card_id + 1) / 255.0
	var sn := nrm.normalized()
	var i0 := g.vert(centre - ax * hw - ay * hh, sn, c, Vector2(u0, 1.0), lod, cid)
	var i1 := g.vert(centre + ax * hw - ay * hh, sn, c, Vector2(u1, 1.0), lod, cid)
	var i2 := g.vert(centre + ax * hw + ay * hh, sn, c, Vector2(u1, 0.0), lod, cid)
	var i3 := g.vert(centre - ax * hw + ay * hh, sn, c, Vector2(u0, 0.0), lod, cid)
	g.tri(i0, i1, i2)
	g.tri(i0, i2, i3)


# One conifer branch spray: attached at base_pt (texture bottom) and reaching to
# tip (texture top), width across the branch.
static func _branch(g: Geo, base_pt: Vector3, tip: Vector3, width: float, nrm: Vector3, shade: float, lod: float, card_id: int, roll: float) -> void:
	var along := tip - base_pt
	var L := along.length()
	if L < 1e-5:
		return
	var dir := along / L
	var side := dir.cross(Vector3(0.0, 1.0, 0.0))
	if side.length() < 0.05:
		side = dir.cross(Vector3(1.0, 0.0, 0.0))
	side = side.normalized()
	var upv := side.cross(dir).normalized()
	var ax := side * cos(roll) + upv * sin(roll)
	var half := ax * (width * 0.5)
	var c := Color(shade, shade, shade, 1.0)
	var cid := float(card_id + 1) / 255.0
	var sn := nrm.normalized()
	var i0 := g.vert(base_pt - half, sn, c, Vector2(0.0, 1.0), lod, cid)
	var i1 := g.vert(base_pt + half, sn, c, Vector2(1.0, 1.0), lod, cid)
	var i2 := g.vert(tip + half * 0.55, sn, c, Vector2(1.0, 0.0), lod, cid)
	var i3 := g.vert(tip - half * 0.55, sn, c, Vector2(0.0, 0.0), lod, cid)
	g.tri(i0, i1, i2)
	g.tri(i0, i2, i3)


# ------------------------------------------------------------- broadleaf ----
static func _make_broadleaf(bark: Geo, leaf: Geo) -> void:
	var st := [7331]
	var cid := 0
	# ---- LOD0: full detail (under 70 m)
	var lod := 0.0
	_tube(bark, [Vector3(0, -0.06, 0), Vector3(0, -0.01, 0), Vector3(0.0, 0.16, 0.01), Vector3(-0.01, 0.34, -0.005), Vector3(0.01, 0.50, 0.015), Vector3(0.0, 0.64, 0.0)],
		[0.038, 0.023, 0.019, 0.016, 0.013, 0.009], 8, lod, 0.60, 0.95, BARK_BROAD, 0.0)
	var limbs := 6
	for i in range(limbs):
		var a := TAU * float(i) / float(limbs) + 0.7 + 0.5 * (_rnd(st) - 0.5)
		var y0 := lerpf(0.30, 0.56, _rnd(st))
		var out := 0.20 + 0.12 * _rnd(st)
		var y1 := lerpf(0.60, 0.86, _rnd(st))
		var rb := 0.0075 * (0.8 + 0.4 * _rnd(st))
		var p0 := Vector3(cos(a) * 0.008, y0, sin(a) * 0.008)
		var p1 := Vector3(cos(a) * out * 0.55, lerpf(y0, y1, 0.55), sin(a) * out * 0.55)
		var p2 := Vector3(cos(a + 0.15) * out, y1, sin(a + 0.15) * out)
		_tube(bark, [p0, p1, p2], [rb, rb * 0.6, rb * 0.28], 4, lod, 0.86, 0.98, BARK_BROAD, _rnd(st))
		for k in range(2):
			var ta := a + (0.5 - _rnd(st)) * 0.9
			var tp := p2 + Vector3(cos(ta) * (0.10 + 0.08 * _rnd(st)), (_rnd(st) - 0.3) * 0.14, sin(ta) * (0.10 + 0.08 * _rnd(st)))
			tp.y = clampf(tp.y, 0.46, 0.94)
			_tube(bark, [p1.lerp(p2, 0.55), p2, tp], [rb * 0.45, rb * 0.30, rb * 0.10], 3, lod, 0.90, 1.0, BARK_BROAD, _rnd(st))
	# Crown shell cards: Fibonacci sphere on a rounded, slightly lumpy ellipsoid.
	var c0 := Vector3(0.0, 0.70, 0.0)
	var rad := Vector3(0.44, 0.29, 0.44)
	var n_shell := 46
	for i in range(n_shell):
		var t := (float(i) + 0.5) / float(n_shell)
		var yy := 1.0 - 2.0 * t
		var rr := sqrt(maxf(0.0, 1.0 - yy * yy))
		var ph := float(i) * 2.39996323 + 0.7
		var dir := Vector3(cos(ph) * rr, yy, sin(ph) * rr)
		if dir.y < -0.55:
			dir.y = -0.55 + (dir.y + 0.55) * 0.3
			dir = dir.normalized()
		var k := 0.84 + 0.24 * _rnd(st)
		var pos := c0 + Vector3(dir.x * rad.x, dir.y * rad.y, dir.z * rad.z) * k
		var size := 0.080 + 0.038 * _rnd(st)
		var nn := (dir + Vector3(_rnd(st) - 0.5, _rnd(st) - 0.5, _rnd(st) - 0.5) * 0.9).normalized()
		var soft := (dir + Vector3(0.0, 0.35, 0.0)).normalized()
		var shade := 0.70 + 0.34 * clampf(dir.y * 0.5 + 0.5, 0.0, 1.0) + 0.10 * _rnd(st)
		_card(leaf, pos, nn, size, size, _rnd(st) * TAU, soft, shade, lod, cid, _rnd(st) > 0.5)
		cid += 1
	# Inner cards: darker leaves inside the crown give depth and stop see-through.
	for i in range(14):
		var t := (float(i) + 0.5) / 14.0
		var yy := 1.0 - 2.0 * t
		var rr := sqrt(maxf(0.0, 1.0 - yy * yy))
		var ph := float(i) * 2.39996323 + 2.1
		var dir := Vector3(cos(ph) * rr, yy * 0.7, sin(ph) * rr).normalized()
		var pos := c0 + Vector3(dir.x * rad.x, dir.y * rad.y, dir.z * rad.z) * (0.45 + 0.28 * _rnd(st))
		var size := 0.085 + 0.035 * _rnd(st)
		var nn := (dir + Vector3(_rnd(st) - 0.5, _rnd(st) - 0.5, _rnd(st) - 0.5)).normalized()
		_card(leaf, pos, nn, size, size, _rnd(st) * TAU, dir, 0.50 + 0.20 * _rnd(st), lod, cid, _rnd(st) > 0.5)
		cid += 1

	# ---- LOD1: middle distance (70..240 m)
	lod = 1.0
	_tube(bark, [Vector3(0, -0.05, 0), Vector3(0, 0.30, 0.0), Vector3(0, 0.62, 0.0)], [0.032, 0.017, 0.009], 5, lod, 0.66, 0.95, BARK_BROAD, 0.0)
	for i in range(3):
		var a := TAU * float(i) / 3.0 + 0.4
		_tube(bark, [Vector3(cos(a) * 0.008, 0.38, sin(a) * 0.008), Vector3(cos(a) * 0.16, 0.64, sin(a) * 0.16), Vector3(cos(a) * 0.28, 0.78, sin(a) * 0.28)],
			[0.007, 0.005, 0.002], 3, lod, 0.88, 0.98, BARK_BROAD, 0.0)
	for i in range(24):
		var t := (float(i) + 0.5) / 24.0
		var yy := 1.0 - 2.0 * t
		var rr := sqrt(maxf(0.0, 1.0 - yy * yy))
		var ph := float(i) * 2.39996323 + 1.3
		var dir := Vector3(cos(ph) * rr, yy * 0.95, sin(ph) * rr).normalized()
		var k := 0.88 + 0.20 * _rnd(st)
		var pos := c0 + Vector3(dir.x * rad.x, dir.y * rad.y, dir.z * rad.z) * k
		var size := 0.125 + 0.050 * _rnd(st)
		var nn := (dir + Vector3(_rnd(st) - 0.5, _rnd(st) - 0.5, _rnd(st) - 0.5) * 0.7).normalized()
		var shade := 0.72 + 0.32 * clampf(dir.y * 0.5 + 0.5, 0.0, 1.0) + 0.08 * _rnd(st)
		_card(leaf, pos, nn, size, size, _rnd(st) * TAU, dir + Vector3(0, 0.3, 0), shade, lod, cid, _rnd(st) > 0.5)
		cid += 1

	# ---- LOD2: far distance (240 m and beyond)
	lod = 2.0
	_tube(bark, [Vector3(0, -0.05, 0), Vector3(0, 0.60, 0)], [0.030, 0.008], 3, lod, 0.70, 0.95, BARK_BROAD, 0.0)
	for i in range(7):
		var t := (float(i) + 0.5) / 7.0
		var yy := 1.0 - 2.0 * t
		var rr := sqrt(maxf(0.0, 1.0 - yy * yy))
		var ph := float(i) * 2.39996323 + 1.9
		var dir := Vector3(cos(ph) * rr, yy * 0.9, sin(ph) * rr).normalized()
		var pos := c0 + Vector3(dir.x * rad.x, dir.y * rad.y, dir.z * rad.z) * (0.80 + 0.16 * _rnd(st))
		var size := 0.19 + 0.07 * _rnd(st)
		var shade := 0.72 + 0.30 * clampf(dir.y * 0.5 + 0.5, 0.0, 1.0)
		_card(leaf, pos, dir, size, size, _rnd(st) * TAU, dir + Vector3(0, 0.3, 0), shade, lod, cid, _rnd(st) > 0.5)
		cid += 1


# --------------------------------------------------------------- conifer ----
static func _conifer_radius(u: float) -> float:
	return 0.27 * pow(maxf(0.0, 1.0 - u), 0.85) * (0.72 + 0.28 * (1.0 - u)) + 0.010


static func _make_conifer(bark: Geo, leaf: Geo) -> void:
	var st := [4217]
	var cid := 0
	# ---- LOD0
	var lod := 0.0
	_tube(bark, [Vector3(0, -0.06, 0), Vector3(0, -0.01, 0), Vector3(0.0, 0.25, 0.0), Vector3(0.008, 0.55, 0.0), Vector3(0.0, 0.85, 0.0), Vector3(0.0, 0.99, 0.0)],
		[0.028, 0.018, 0.014, 0.009, 0.005, 0.002], 7, lod, 0.60, 0.92, BARK_CONIFER, 0.0)
	var whorls := 16
	for i in range(whorls):
		var u := pow(float(i) / float(whorls - 1), 0.92)
		var y := 0.14 + 0.82 * u
		var rp := _conifer_radius(u)
		var nb := 4 + (i % 2)
		for k in range(nb):
			if _rnd(st) < 0.07:
				continue
			var yaw := float(i) * 2.39996 + float(k) * TAU / float(nb) + (_rnd(st) - 0.5) * 0.55
			var L := rp * (0.74 + 0.48 * _rnd(st))
			if L < 0.028:
				L = 0.028
			var droop := (0.14 + 0.34 * _rnd(st)) * L
			var base_pt := Vector3(cos(yaw) * 0.007, y + (_rnd(st) - 0.5) * 0.016, sin(yaw) * 0.007)
			var tip := Vector3(base_pt.x + cos(yaw) * L, base_pt.y - droop - 0.006, base_pt.z + sin(yaw) * L)
			var w := L * (0.60 + 0.25 * _rnd(st)) + 0.028
			var nrm := Vector3(cos(yaw) * 0.35, 0.75, sin(yaw) * 0.35)
			var shade := 0.62 + 0.30 * _rnd(st) + 0.16 * u
			_branch(leaf, base_pt, tip, w, nrm, shade, lod, cid, (_rnd(st) - 0.5) * 0.5)
			cid += 1
	# Leader tuft: three upright sprays at the top for the pointed tip.
	for k in range(3):
		var a := float(k) * TAU / 3.0 + 0.4
		var base_pt := Vector3(cos(a) * 0.010, 0.84, sin(a) * 0.010)
		var tip := Vector3(cos(a) * 0.018, 1.0, sin(a) * 0.018)
		_branch(leaf, base_pt, tip, 0.085, Vector3(cos(a) * 0.3, 0.8, sin(a) * 0.3), 0.98, lod, cid, 0.0)
		cid += 1

	# ---- LOD1
	lod = 1.0
	_tube(bark, [Vector3(0, -0.05, 0), Vector3(0, 0.35, 0), Vector3(0, 0.99, 0)], [0.026, 0.013, 0.003], 5, lod, 0.66, 0.92, BARK_CONIFER, 0.0)
	for i in range(8):
		var u := pow(float(i) / 7.0, 0.92)
		var y := 0.15 + 0.80 * u
		var rp := _conifer_radius(u)
		for k in range(4):
			var yaw := float(i) * 2.39996 + float(k) * TAU / 4.0 + (_rnd(st) - 0.5) * 0.5
			var L := maxf(rp * (0.92 + 0.36 * _rnd(st)), 0.045)
			var base_pt := Vector3(cos(yaw) * 0.008, y, sin(yaw) * 0.008)
			var tip := Vector3(base_pt.x + cos(yaw) * L, base_pt.y - 0.20 * L - 0.006, base_pt.z + sin(yaw) * L)
			_branch(leaf, base_pt, tip, L * (0.86 + 0.2 * _rnd(st)) + 0.03, Vector3(cos(yaw) * 0.35, 0.75, sin(yaw) * 0.35), 0.68 + 0.26 * u, lod, cid, 0.0)
			cid += 1
	for k in range(2):
		var a := float(k) * PI + 0.3
		_branch(leaf, Vector3(cos(a) * 0.01, 0.82, sin(a) * 0.01), Vector3(cos(a) * 0.02, 1.0, sin(a) * 0.02), 0.10, Vector3(0, 0.9, 0), 0.96, lod, cid, 0.0)
		cid += 1

	# ---- LOD2
	lod = 2.0
	_tube(bark, [Vector3(0, -0.05, 0), Vector3(0, 0.95, 0)], [0.026, 0.004], 3, lod, 0.72, 0.92, BARK_CONIFER, 0.0)
	for i in range(2):
		var y := 0.24 + 0.42 * float(i)
		var rp := 0.215 - 0.09 * float(i)
		for k in range(4):
			var yaw := float(i) * 0.9 + float(k) * TAU / 4.0 + 0.35
			var base_pt := Vector3(cos(yaw) * 0.008, y, sin(yaw) * 0.008)
			var tip := Vector3(base_pt.x + cos(yaw) * rp, base_pt.y - 0.16 * rp, base_pt.z + sin(yaw) * rp)
			_branch(leaf, base_pt, tip, rp * 1.20 + 0.05, Vector3(cos(yaw) * 0.3, 0.8, sin(yaw) * 0.3), 0.74 + 0.26 * float(i), lod, cid, 0.0)
			cid += 1
	_branch(leaf, Vector3(0.0, 0.80, 0.0), Vector3(0.0, 1.0, 0.0), 0.14, Vector3(0.0, 0.9, 0.2), 0.95, lod, cid, 0.0)


# -------------------------------------------------------------- textures ----
static func _tex(img: Image) -> ImageTexture:
	img.generate_mipmaps()
	return ImageTexture.create_from_image(img)


static func _hash01(x: float, y: float) -> float:
	var v := sin(x * 127.1 + y * 311.7) * 43758.5453
	return v - floor(v)


# One pointed leaf, painted into the image. Base at (bx, by) pixels, axis ang,
# length and half width in pixels. Overlapping leaves replace pixels, so the
# cluster builds up like a painted sprig.
static func _paint_leaf(img: Image, bx: float, by: float, ang: float, length: float, halfw: float, col_a: Color, col_b: Color) -> void:
	var cx := cos(ang)
	var sy := sin(ang)
	var x0 := int(maxf(0.0, floor(bx - length - absf(sy) * halfw - 1.0)))
	var x1 := int(minf(img.get_width() - 1.0, ceil(bx + length + absf(sy) * halfw + 1.0)))
	var y0 := int(maxf(0.0, floor(by - length - absf(cx) * halfw - 1.0)))
	var y1 := int(minf(img.get_height() - 1.0, ceil(by + length + absf(cx) * halfw + 1.0)))
	for y in range(y0, y1 + 1):
		for x in range(x0, x1 + 1):
			var dx := float(x) - bx
			var dy := float(y) - by
			var u := (dx * cx + dy * sy) / length
			if u < 0.0 or u > 1.0:
				continue
			var v := (-dx * sy + dy * cx) / halfw
			var sh := pow(sin(PI * u), 0.72) * (1.0 - 0.22 * u)
			var av := absf(v)
			if av > sh:
				continue
			var a := clampf((sh - av) * halfw * 0.9 + 0.35, 0.0, 1.0)
			if a < 0.3:
				continue
			var t := col_a.lerp(col_b, u)
			var n := (_hash01(float(x), float(y)) - 0.5) * 0.07
			var shade := 0.84 + 0.16 * (1.0 - av / maxf(sh, 0.001))
			if av < 0.10:
				shade += 0.10
			img.set_pixel(x, y, Color(clampf(t.r * shade + n, 0.0, 1.0), clampf(t.g * shade + n, 0.0, 1.0), clampf(t.b * shade + n * 0.6, 0.0, 1.0), a))


# Thin twig line (2-3 px wide) in bark brown, under the leaves.
static func _paint_twig(img: Image, ax: float, ay: float, bx: float, by: float, w: float, col: Color) -> void:
	var steps := int(maxf(absf(bx - ax), absf(by - ay)) * 1.5) + 1
	for i in range(steps + 1):
		var t := float(i) / float(steps)
		var px := lerpf(ax, bx, t)
		var py := lerpf(ay, by, t)
		for oy in range(int(-w) - 1, int(w) + 2):
			for ox in range(int(-w) - 1, int(w) + 2):
				var d := sqrt(float(ox * ox + oy * oy))
				var a := clampf(w + 0.5 - d, 0.0, 1.0)
				if a < 0.35:
					continue
				var x := int(px) + ox
				var y := int(py) + oy
				if x < 0 or y < 0 or x >= img.get_width() or y >= img.get_height():
					continue
				img.set_pixel(x, y, Color(col.r, col.g, col.b, a))


# Broadleaf bough: a twig with side sprigs and many leaves. Transparent pixels
# carry a dark leaf green (not black), so mip maps and bilinear sampling at the
# leaf edge pull leaf colour and leaves get no dark or white halo.
static func _leaf_tex() -> ImageTexture:
	var S := 256
	var img := Image.create(S, S, false, Image.FORMAT_RGBA8)
	img.fill(Color(0.22, 0.36, 0.12, 0.0))
	var st := [90210]
	var brown := Color(0.30, 0.24, 0.14, 1.0)
	# Twig skeleton in unit coordinates (x right, y down): main stem plus sprigs.
	var twigs := [
		[0.50, 0.98, 0.50, 0.26],
		[0.50, 0.82, 0.20, 0.68], [0.50, 0.76, 0.81, 0.62],
		[0.50, 0.60, 0.22, 0.46], [0.50, 0.54, 0.79, 0.40],
		[0.50, 0.40, 0.31, 0.25], [0.50, 0.36, 0.70, 0.21],
	]
	for tw in twigs:
		_paint_twig(img, tw[0] * S, tw[1] * S, tw[2] * S, tw[3] * S, 1.4, brown)
	# Leaves along each twig, alternately each side, plus one at the tip.
	for ti in range(twigs.size()):
		var tw = twigs[ti]
		var ax: float = tw[0] * S
		var ay: float = tw[1] * S
		var bx: float = tw[2] * S
		var by: float = tw[3] * S
		var base_ang := atan2(by - ay, bx - ax)
		var count := 10 if ti == 0 else 6
		for i in range(count + 1):
			var t := 0.08 + 0.92 * float(i) / float(count)
			var px := lerpf(ax, bx, t)
			var py := lerpf(ay, by, t)
			var side := 1.0 if (i % 2) == 0 else -1.0
			var ang := base_ang + side * (0.85 + 0.55 * _rnd(st)) if i < count else base_ang + (_rnd(st) - 0.5) * 0.4
			var length := (27.0 + 13.0 * _rnd(st)) * (0.82 + 0.25 * t)
			if ti == 0:
				length *= 0.92
			var bright := 0.80 + 0.40 * _rnd(st)
			var col_a := Color(0.17 * bright, 0.33 * bright, 0.10 * bright)
			var col_b := Color(0.36 * bright, 0.56 * bright, 0.19 * bright)
			_paint_leaf(img, px, py, ang, length, length * 0.24, col_a, col_b)
	return _tex(img)


# Conifer branch spray: brown stem with side sprays and dense angled needles.
# Texture bottom is the stem base at the trunk, top is the branch tip.
static func _needle_tex() -> ImageTexture:
	var S := 256
	var img := Image.create(S, S, false, Image.FORMAT_RGBA8)
	img.fill(Color(0.14, 0.27, 0.13, 0.0))
	var st := [55123]
	var brown := Color(0.30, 0.23, 0.14, 1.0)
	_paint_twig(img, 0.5 * S, 0.99 * S, 0.5 * S, 0.07 * S, 1.3, brown)
	# Side sprays: (origin y, length, angle up from the stem)
	var sprays := []
	var ns := 9
	for i in range(ns):
		var t := float(i) / float(ns - 1)
		var y := lerpf(0.93, 0.16, t)
		var L := lerpf(0.40, 0.16, t) * (0.85 + 0.30 * _rnd(st))
		var ang := lerpf(1.05, 0.55, t)
		for sgn in [-1.0, 1.0]:
			sprays.append([0.5, y, L, ang, sgn])
	for sp in sprays:
		var ox: float = sp[0] * S
		var oy: float = sp[1] * S
		var L: float = sp[2] * S
		var ang: float = sp[3]
		var sgn: float = sp[4]
		var tx := ox + sgn * sin(ang) * L
		var ty := oy - cos(ang) * L
		_paint_twig(img, ox, oy, tx, ty, 1.1, brown)
		# needles along the spray and the stem
		var nn := int(L * 0.55)
		var dir_a := atan2(ty - oy, tx - ox)
		for i in range(nn):
			var t := (float(i) + 0.5) / float(nn)
			var px := lerpf(ox, tx, t)
			var py := lerpf(oy, ty, t)
			var base := dir_a + (1.0 if (i % 2) == 0 else -1.0) * (0.65 + 0.45 * _rnd(st))
			var nl := 11.0 + 8.0 * _rnd(st)
			_needle(img, px, py, base, nl, 1.3, _rnd(st))
		_needle(img, tx, ty, dir_a, 12.0, 1.4, _rnd(st))
	# Needles along the main stem, both sides, pointing up and outward.
	for i in range(110):
		var t := (float(i) + 0.5) / 110.0
		var py := lerpf(0.97, 0.06, t) * S
		var sgn := 1.0 if (i % 2) == 0 else -1.0
		var base := -PI * 0.5 + sgn * (0.55 + 0.55 * _rnd(st))
		_needle(img, 0.5 * S, py, base, 11.0 + 9.0 * _rnd(st), 1.4, _rnd(st))
	return _tex(img)


static func _needle(img: Image, px: float, py: float, ang: float, length: float, w: float, r: float) -> void:
	var cx := cos(ang)
	var sy := sin(ang)
	var steps := int(length * 1.4) + 1
	var bright := 0.75 + 0.55 * r
	var cr := 0.17 * bright
	var cg := 0.36 * bright
	var cb := 0.20 * bright
	for i in range(steps):
		var t := float(i) / float(steps)
		var x := int(round(px + cx * length * t))
		var y := int(round(py + sy * length * t))
		if x < 0 or y < 0 or x >= img.get_width() or y >= img.get_height():
			continue
		var rad := int(w + 0.5)
		for oy in range(-rad, rad + 1):
			for ox in range(-rad, rad + 1):
				if ox * ox + oy * oy > w * w:
					continue
				var xx := x + ox
				var yy := y + oy
				if xx < 0 or yy < 0 or xx >= img.get_width() or yy >= img.get_height():
					continue
				# Lighter at the needle tip, darker near the twig.
				var tip := 0.88 + 0.30 * t
				img.set_pixel(xx, yy, Color(clampf(cr * tip, 0.0, 1.0), clampf(cg * tip, 0.0, 1.0), clampf(cb * tip, 0.0, 1.0), 1.0))


# Tileable grey-brown bark: long vertical ridges and grooves. Colour comes from
# the vertex colour (broadleaf grey-brown, conifer red-brown), so one texture
# serves both prototypes.
static func _bark_tex() -> ImageTexture:
	var S := 128
	var img := Image.create(S, S, false, Image.FORMAT_RGB8)
	for y in range(S):
		var yn := float(y) / float(S)
		for x in range(S):
			var xn := float(x) / float(S)
			var warp := 0.9 * sin(TAU * xn + 1.7 * sin(TAU * yn)) + 0.5 * sin(TAU * 2.0 * yn + TAU * xn)
			var ridge := 0.5 + 0.5 * sin(TAU * 7.0 * xn + warp * 2.2 + 0.8 * sin(TAU * 4.0 * yn + TAU * 3.0 * xn))
			var fine := 0.5 + 0.5 * sin(TAU * 19.0 * xn + 1.3 * warp + TAU * 5.0 * yn)
			var n := _hash01(float(x) * 0.9, float(y) * 0.9) - 0.5
			var groove := pow(ridge, 1.6)
			var v := 0.52 + 0.42 * groove + 0.10 * fine + 0.10 * n
			# Slow patches so the bark is not evenly striped.
			v *= 0.88 + 0.24 * (0.5 + 0.5 * sin(TAU * yn + 2.0 * sin(TAU * xn)))
			v = clampf(v, 0.0, 1.0)
			img.set_pixel(x, y, Color(v, v * 0.97, v * 0.92))
	return _tex(img)

# --------------------------------------------------------------- bushes -----
# Bush prototypes use the same layout as the trees: two surfaces (bark and
# leaf cards) and three LOD levels in one vertex buffer, drawn by MultiMesh
# with tree.gdshader. Local units: y = 1 is the full bush height, x/z = +-0.5
# is the full bush width. kind: 0 leafy shrub, 1 gorse, 2 bramble clump.
static func _make_bush(bark: Geo, leaf: Geo, kind: int) -> void:
	var st := [9103 + kind * 1361]
	var cid := 0
	var stems := 4 if kind != 1 else 5
	var spread := 0.20 if kind == 0 else (0.14 if kind == 1 else 0.34)
	var stem_h := 0.80 if kind == 0 else (0.90 if kind == 1 else 0.58)
	var r0 := 0.030 if kind == 0 else (0.024 if kind == 1 else 0.022)
	var cx := Vector3(0.0, 0.46 if kind == 0 else (0.48 if kind == 1 else 0.34), 0.0)
	var rad := Vector3(0.44, 0.38, 0.44) if kind == 0 else (Vector3(0.34, 0.44, 0.34) if kind == 1 else Vector3(0.52, 0.28, 0.52))
	var hw0 := 0.20 if kind == 0 else (0.13 if kind == 1 else 0.21)
	var hh0 := 0.17 if kind == 0 else (0.23 if kind == 1 else 0.15)
	var n0 := 28 if kind == 0 else (34 if kind == 1 else 26)
	var n1 := 12 if kind == 0 else (13 if kind == 1 else 10)
	var n2 := 5 if kind == 0 else (5 if kind == 1 else 4)
	# ---- LOD0: woody stems, twigs and many leaf cards on a lumpy shell.
	for lod in [0.0, 1.0, 2.0]:
		var l: float = lod
		var ns := stems if l < 0.5 else (2 if l < 1.5 else 1)
		for s in range(ns):
			var a := TAU * float(s) / float(maxi(ns, 1)) + 0.6 + 0.4 * (_rnd(st) - 0.5)
			var out := spread * (0.75 + 0.5 * _rnd(st))
			var top_y := stem_h * (0.62 + 0.32 * _rnd(st))
			var p0 := Vector3(cos(a) * 0.05, -0.05, sin(a) * 0.05)
			var p1 := Vector3(cos(a) * out * 0.45, top_y * 0.45, sin(a) * out * 0.45)
			var p2 := Vector3(cos(a + 0.12) * out, top_y, sin(a + 0.12) * out)
			var sides := 4 if l < 0.5 else (3 if l < 1.5 else 2)
			_tube(bark, [p0, p1, p2] if l < 1.5 else [p0, p2], [r0, r0 * 0.55, r0 * 0.22] if l < 1.5 else [r0 * 0.7, r0 * 0.25],
				sides, l, 0.52, 0.92, BARK_BROAD, _rnd(st))
			if l < 0.5:
				for k in range(2):
					var ta := a + (0.5 - _rnd(st)) * 1.3
					var tp := p2 + Vector3(cos(ta) * out * (0.5 + 0.4 * _rnd(st)), (0.25 + 0.4 * _rnd(st)) * stem_h * 0.4, sin(ta) * out * (0.5 + 0.4 * _rnd(st)))
					tp.y = clampf(tp.y, 0.2, 0.95)
					_tube(bark, [p1.lerp(p2, 0.55), p2, tp], [r0 * 0.36, r0 * 0.22, r0 * 0.08], 3, l, 0.82, 0.98, BARK_BROAD, _rnd(st))
		var nc: int = n0 if l < 0.5 else (n1 if l < 1.5 else n2)
		var hs: float = 1.0 if l < 0.5 else (1.45 if l < 1.5 else 2.05)
		for i in range(nc):
			var t := (float(i) + 0.5) / float(nc)
			var yy := 1.0 - 2.0 * t
			var rr := sqrt(maxf(0.0, 1.0 - yy * yy))
			var ph := float(i) * 2.39996323 + 0.4 + float(kind) * 0.8
			var dir := Vector3(cos(ph) * rr, yy, sin(ph) * rr)
			if dir.y < -0.30:
				dir.y = -0.30 + (dir.y + 0.30) * 0.3
				dir = dir.normalized()
			var kk := 0.82 + 0.28 * _rnd(st)
			var pos := cx + Vector3(dir.x * rad.x, dir.y * rad.y, dir.z * rad.z) * kk
			var sz := hs * (0.78 + 0.42 * _rnd(st))
			var nn := (dir + Vector3(_rnd(st) - 0.5, _rnd(st) - 0.5, _rnd(st) - 0.5) * 1.0).normalized()
			var soft := (dir + Vector3(0.0, 0.35, 0.0)).normalized()
			var shade := 0.64 + 0.36 * clampf(dir.y * 0.5 + 0.5, 0.0, 1.0) + 0.10 * _rnd(st)
			# Gorse cards stand upright (spiky sprays); shrub and bramble cards
			# turn about their own normal for a rounded leafy shell.
			var roll := 0.0 if kind == 1 else _rnd(st) * TAU
			_card(leaf, pos, nn, hw0 * sz, hh0 * sz, roll, soft, shade, l, cid, _rnd(st) > 0.5)
			cid += 1
		# A few dark inner cards fill the middle so the bush is not see-through.
		if l < 0.5:
			for i in range(6):
				var t2 := (float(i) + 0.5) / 6.0
				var yy2 := 1.0 - 2.0 * t2
				var rr2 := sqrt(maxf(0.0, 1.0 - yy2 * yy2))
				var ph2 := float(i) * 2.39996323 + 1.3
				var dir2 := Vector3(cos(ph2) * rr2, yy2 * 0.6, sin(ph2) * rr2).normalized()
				var pos2 := cx + Vector3(dir2.x * rad.x, dir2.y * rad.y, dir2.z * rad.z) * (0.30 + 0.25 * _rnd(st))
				var sz2 := 0.90 + 0.30 * _rnd(st)
				_card(leaf, pos2, dir2, hw0 * sz2, hh0 * sz2, _rnd(st) * TAU, dir2, 0.42 + 0.16 * _rnd(st), l, cid, _rnd(st) > 0.5)
				cid += 1


# ---------------------------------------------------------------- grass -----
# One grass blade quad, rooted at base_pt and leaning out by `lean` along its
# yaw direction. The texture is full-card: blades grow up from the bottom edge.
static func _blade(g: Geo, base_pt: Vector3, yaw: float, lean: float, half_w: float, h: float, shade: float, card_id: int, lod: float = 0.0) -> void:
	var dir := Vector3(sin(yaw), 0.0, cos(yaw))
	var side := Vector3(cos(yaw), 0.0, -sin(yaw))
	var top := base_pt + Vector3(0.0, h, 0.0) + dir * lean
	var sn := Vector3(dir.x * 0.30, 1.0, dir.z * 0.30).normalized()
	var c := Color(shade, shade, shade, 1.0)
	var cid := float(card_id + 1) / 255.0
	var i0 := g.vert(base_pt - side * half_w, sn, c, Vector2(0.0, 1.0), lod, cid)
	var i1 := g.vert(base_pt + side * half_w, sn, c, Vector2(1.0, 1.0), lod, cid)
	var i2 := g.vert(top + side * half_w, sn, c, Vector2(1.0, 0.0), lod, cid)
	var i3 := g.vert(top - side * half_w, sn, c, Vector2(0.0, 0.0), lod, cid)
	g.tri(i0, i1, i2)
	g.tri(i0, i2, i3)


# Grass prototypes: 0 = small tuft, 1 = clump. Each carries three LOD levels
# in one vertex buffer (UV2.x is the level): LOD0 is the detailed near grass
# (5 cross cards for a tuft, 11 for a clump, 10/22 triangles); LOD1 is a few
# wider cards (2/3 cards, 4/6 triangles); LOD2 is one wide card (2 triangles)
# that the shader turns to face the camera. The shader hand-offs between levels
# and the final fade into the ground are gradual, so nothing pops.
static func _make_grass(leaf: Geo, kind: int) -> void:
	var st := [3301 + kind * 911]
	var cid := 0
	if kind == 0:
		var n := 5
		for i in range(n):
			var yaw := TAU * float(i) / float(n) + 0.35 + 0.3 * (_rnd(st) - 0.5)
			var h := 0.78 + 0.22 * _rnd(st)
			var lean := 0.10 + 0.22 * _rnd(st)
			var base_pt := Vector3((_rnd(st) - 0.5) * 0.08, 0.0, (_rnd(st) - 0.5) * 0.08)
			_blade(leaf, base_pt, yaw, lean, 0.34 + 0.14 * _rnd(st), h, 0.78 + 0.26 * _rnd(st), cid, 0.0)
			cid += 1
	else:
		for t in range(3):
			var ang := TAU * float(t) / 3.0 + 0.5 + 0.4 * (_rnd(st) - 0.5)
			var centre := Vector3(cos(ang) * 0.20, 0.0, sin(ang) * 0.20) * (0.7 + 0.5 * _rnd(st))
			var nb := 3 if t == 0 else 4
			for i in range(nb):
				var yaw := TAU * float(i) / float(nb) + float(t) * 0.9 + 0.3 * (_rnd(st) - 0.5)
				var h := 0.62 + 0.34 * _rnd(st)
				var lean := 0.12 + 0.24 * _rnd(st)
				var base_pt := centre + Vector3((_rnd(st) - 0.5) * 0.07, 0.0, (_rnd(st) - 0.5) * 0.07)
				_blade(leaf, base_pt, yaw, lean, 0.26 + 0.12 * _rnd(st), h, 0.74 + 0.28 * _rnd(st), cid, 0.0)
				cid += 1
	# LOD1: fewer, wider crossed cards cover the same ground with less cost.
	var n1 := 2 if kind == 0 else 3
	var spread := 0.06 if kind == 0 else 0.22
	for i in range(n1):
		var yaw1 := PI * float(i) / float(n1) + 0.22 + 0.10 * (_rnd(st) - 0.5)
		var h1 := 0.92 + 0.08 * _rnd(st)
		var lean1 := 0.05 + 0.05 * _rnd(st)
		var bp1 := Vector3((_rnd(st) - 0.5) * spread * 2.0, 0.0, (_rnd(st) - 0.5) * spread * 2.0)
		_blade(leaf, bp1, yaw1, lean1, 0.58 + 0.08 * _rnd(st), h1, 0.82 + 0.12 * _rnd(st), cid, 1.0)
		cid += 1
	# LOD2: one wide card; the shader billboards it about the vertical axis.
	_blade(leaf, Vector3.ZERO, 0.0, 0.0, 0.92, 1.0, 0.86, cid, 2.0)
	cid += 1


static func _single_mesh(leaf: Geo, mat: ShaderMaterial) -> ArrayMesh:
	var m := ArrayMesh.new()
	m.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, leaf.arrays())
	m.surface_set_material(0, mat)
	return m


# Dense small-leaved bush sprig: twigs with many short oval leaves, used by all
# three bush prototypes. Transparent pixels carry dark leaf green so mips give
# no halo (same rule as the tree leaf texture).
static func _bush_tex() -> ImageTexture:
	var S := 256
	var img := Image.create(S, S, false, Image.FORMAT_RGBA8)
	img.fill(Color(0.20, 0.33, 0.12, 0.0))
	var st := [6151]
	var brown := Color(0.28, 0.22, 0.13, 1.0)
	var twigs := [
		[0.50, 0.99, 0.50, 0.14],
		[0.50, 0.80, 0.16, 0.62], [0.50, 0.74, 0.84, 0.58],
		[0.50, 0.58, 0.18, 0.40], [0.50, 0.52, 0.82, 0.34],
		[0.50, 0.36, 0.28, 0.18], [0.50, 0.32, 0.74, 0.16],
	]
	for tw in twigs:
		_paint_twig(img, tw[0] * S, tw[1] * S, tw[2] * S, tw[3] * S, 1.3, brown)
	for ti in range(twigs.size()):
		var tw = twigs[ti]
		var ax: float = tw[0] * S
		var ay: float = tw[1] * S
		var bx: float = tw[2] * S
		var by: float = tw[3] * S
		var base_ang := atan2(by - ay, bx - ax)
		var count := 12 if ti == 0 else 7
		for i in range(count + 1):
			var t := 0.06 + 0.94 * float(i) / float(count)
			var px := lerpf(ax, bx, t)
			var py := lerpf(ay, by, t)
			var side := 1.0 if (i % 2) == 0 else -1.0
			var ang := base_ang + side * (0.85 + 0.60 * _rnd(st)) if i < count else base_ang + (_rnd(st) - 0.5) * 0.4
			var length := (17.0 + 10.0 * _rnd(st)) * (0.82 + 0.25 * t)
			var bright := 0.78 + 0.44 * _rnd(st)
			var col_a := Color(0.16 * bright, 0.33 * bright, 0.10 * bright)
			var col_b := Color(0.43 * bright, 0.63 * bright, 0.21 * bright)
			_paint_leaf(img, px, py, ang, length, length * 0.30, col_a, col_b)
	# Extra loose leaves fill gaps between the sprigs so cards read as a bush.
	for i in range(70):
		var px2 := S * (0.08 + 0.84 * _rnd(st))
		var py2 := S * (0.06 + 0.84 * _rnd(st))
		var ang2 := _rnd(st) * TAU
		var length2 := 13.0 + 9.0 * _rnd(st)
		var bright2 := 0.74 + 0.42 * _rnd(st)
		_paint_leaf(img, px2, py2, ang2, length2, length2 * 0.30,
			Color(0.16 * bright2, 0.33 * bright2, 0.10 * bright2), Color(0.42 * bright2, 0.62 * bright2, 0.20 * bright2))
	return _tex(img)


# Grass tuft card: many narrow blades rising from the bottom edge and fanning
# out, dark green at the root and pale yellow-green at the tips.
static func _grass_tex() -> ImageTexture:
	var S := 256
	var img := Image.create(S, S, false, Image.FORMAT_RGBA8)
	img.fill(Color(0.23, 0.36, 0.13, 0.0))
	var st := [31771]
	for i in range(64):
		var bx := S * (0.12 + 0.76 * _rnd(st))
		var length := S * (0.50 + 0.46 * _rnd(st))
		var ang := -PI * 0.5 + (bx / S - 0.5) * 1.55 + (_rnd(st) - 0.5) * 0.30
		var bright := 0.72 + 0.52 * _rnd(st)
		var col_a := Color(0.14 * bright, 0.25 * bright, 0.08 * bright)
		var col_b := Color(0.45 * bright, 0.61 * bright, 0.24 * bright)
		_paint_leaf(img, bx, S * 0.99, ang, length, 3.2 + 2.6 * _rnd(st), col_a, col_b)
	return _tex(img)
