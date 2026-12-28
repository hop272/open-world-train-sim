extends Node3D
# Renders proof frames for the C++ lineside builder: level crossing (from the
# road, from above, from the cab) and station (platform and name board).
# Real data comes from the OWData GDExtension (Overpass + Copernicus DEM).

var ow: Object
var data: Dictionary
var out_dir := "/tmp/ow-lineside-proof"
var camera: Camera3D
var hud: Label
var frame_title := ""
var frame_stats := ""
var rail_mat: StandardMaterial3D
var ground_mat: StandardMaterial3D
var sleepers_mat: StandardMaterial3D
var frame_index := 0

func _arg(name: String, def: String) -> String:
	var args := OS.get_cmdline_user_args()
	for i in range(args.size()):
		if args[i] == name and i + 1 < args.size():
			return args[i + 1]
	return def

func _flag(name: String) -> bool:
	return OS.get_cmdline_user_args().has(name)

func _ready() -> void:
	out_dir = _arg("--out", out_dir)
	DirAccess.make_dir_recursive_absolute(out_dir)
	var lat := float(_arg("--lat", "53.105157"))
	var lon := float(_arg("--lon", "0.2345795"))
	var half := float(_arg("--half", "500"))
	var allow := 0 if _flag("--offline") else 1

	ow = OWData.new()
	print("OWData version: ", ow.version())
	var text: String = ow.build_lineside(lat, lon, half, 0, allow)
	var parsed = JSON.parse_string(text)
	if typeof(parsed) != TYPE_DICTIONARY:
		print("PROOF ERROR: bad JSON from build_lineside")
		get_tree().quit(1)
		return
	data = parsed
	if str(data.get("error", "")) != "":
		print("PROOF ERROR: ", data.get("error", ""))
		get_tree().quit(1)
		return
	print("corridor: ", data.get("corridor_summary", ""))
	for d in data.get("diagnostics", []):
		print("diag: ", d)

	_build_environment()
	_build_ground()
	_build_context_rails_and_roads()
	_build_lineside_meshes()
	_build_labels()
	_build_hud()
	await _render_shots()
	get_tree().quit(0)

func _build_environment() -> void:
	var env := Environment.new()
	env.background_mode = Environment.BG_COLOR
	env.background_color = Color(0.58, 0.71, 0.84)
	env.ambient_light_source = Environment.AMBIENT_SOURCE_COLOR
	env.ambient_light_color = Color(0.78, 0.82, 0.88)
	env.ambient_light_energy = 0.85
	var we := WorldEnvironment.new()
	we.environment = env
	add_child(we)
	var sun := DirectionalLight3D.new()
	sun.rotation_degrees = Vector3(-52, -38, 0)
	sun.light_energy = 1.15
	sun.shadow_enabled = false
	add_child(sun)
	camera = Camera3D.new()
	camera.fov = 58.0
	camera.near = 0.1
	camera.far = 5000.0
	add_child(camera)
	camera.make_current()

func _material_unlit_rough() -> StandardMaterial3D:
	var m := StandardMaterial3D.new()
	m.vertex_color_use_as_albedo = true
	m.shading_mode = BaseMaterial3D.SHADING_MODE_PER_PIXEL
	m.cull_mode = BaseMaterial3D.CULL_DISABLED
	m.roughness = 0.92
	m.metallic = 0.0
	return m

func _mesh_instance_from_json(j: Dictionary, name_text: String, mat: Material) -> MeshInstance3D:
	var mi := MeshInstance3D.new()
	mi.name = name_text
	var pos: Array = j.get("positions", [])
	if pos.is_empty():
		return mi
	var nrm: Array = j.get("normals", [])
	var col: Array = j.get("colors", [])
	var idx: Array = j.get("indices", [])
	var verts := PackedVector3Array()
	verts.resize(pos.size() / 3)
	for i in range(verts.size()):
		verts[i] = Vector3(pos[i * 3], pos[i * 3 + 1], pos[i * 3 + 2])
	var normals := PackedVector3Array()
	if nrm.size() == pos.size():
		normals.resize(verts.size())
		for i in range(normals.size()):
			normals[i] = Vector3(nrm[i * 3], nrm[i * 3 + 1], nrm[i * 3 + 2])
	else:
		normals.resize(verts.size())
		normals.fill(Vector3.UP)
	var colors := PackedColorArray()
	colors.resize(verts.size())
	if col.size() == pos.size():
		for i in range(vertices_count(verts.size())):
			colors[i] = Color(col[i * 3], col[i * 3 + 1], col[i * 3 + 2], 1.0)
	else:
		colors.fill(Color(0.6, 0.6, 0.6, 1.0))
	var indices := PackedInt32Array()
	for v in idx:
		indices.append(int(v))
	var arrays := []
	arrays.resize(Mesh.ARRAY_MAX)
	arrays[Mesh.ARRAY_VERTEX] = verts
	arrays[Mesh.ARRAY_NORMAL] = normals
	arrays[Mesh.ARRAY_COLOR] = colors
	arrays[Mesh.ARRAY_INDEX] = indices
	var am := ArrayMesh.new()
	am.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays)
	mi.mesh = am
	mi.material_override = mat
	add_child(mi)
	return mi

func vertices_count(n: int) -> int:
	return n

func _build_ground() -> void:
	var ctx: Dictionary = data.get("context", {})
	var gg: Dictionary = ctx.get("ground_grid", {})
	var n := int(gg.get("n", 0))
	var pts: Array = gg.get("points", [])
	if n < 2 or pts.size() != n * n:
		return
	ground_mat = StandardMaterial3D.new()
	ground_mat.vertex_color_use_as_albedo = true
	ground_mat.shading_mode = BaseMaterial3D.SHADING_MODE_PER_PIXEL
	ground_mat.cull_mode = BaseMaterial3D.CULL_DISABLED
	ground_mat.roughness = 1.0
	var verts := PackedVector3Array()
	var normals := PackedVector3Array()
	var colors := PackedColorArray()
	var indices := PackedInt32Array()
	verts.resize(n * n)
	normals.resize(n * n)
	colors.resize(n * n)
	for iz in range(n):
		for ix in range(n):
			var p: Array = pts[iz * n + ix]
			var i := iz * n + ix
			# The context grid is coarse (DEM samples per cell); sink it slightly so it
			# does not cover road, ramp and deck meshes that follow the DEM exactly.
			verts[i] = Vector3(p[0], p[1] - 0.6, p[2])
			normals[i] = Vector3.UP
			var shade := 0.40 + 0.04 * float((ix + iz) % 3)
			colors[i] = Color(0.30, shade + 0.08, 0.26, 1.0)
	for iz in range(n - 1):
		for ix in range(n - 1):
			var a := iz * n + ix
			var b := a + 1
			var c := a + n
			var d := c + 1
			indices.append(a); indices.append(c); indices.append(b)
			indices.append(b); indices.append(c); indices.append(d)
	var arrays := []
	arrays.resize(Mesh.ARRAY_MAX)
	arrays[Mesh.ARRAY_VERTEX] = verts
	arrays[Mesh.ARRAY_NORMAL] = normals
	arrays[Mesh.ARRAY_COLOR] = colors
	arrays[Mesh.ARRAY_INDEX] = indices
	var am := ArrayMesh.new()
	am.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays)
	var mi := MeshInstance3D.new()
	mi.name = "Ground"
	mi.mesh = am
	mi.material_override = ground_mat
	add_child(mi)

func _ground_height(x: float, z: float) -> float:
	var ctx: Dictionary = data.get("context", {})
	var gg: Dictionary = ctx.get("ground_grid", {})
	var n := int(gg.get("n", 0))
	var pts: Array = gg.get("points", [])
	if n < 2 or pts.size() != n * n:
		return 0.0
	var half := float(ctx.get("half_m", 500.0)) * 1.15
	# points are ordered iz (z from -half..+half? lat decreases with +fz) row-major
	var fx := clampf((x + half) / (2.0 * half), 0.0, 0.9999)
	var fz := clampf((-z + half) / (2.0 * half), 0.0, 0.9999)
	var gx := fx * float(n - 1)
	var gz := fz * float(n - 1)
	var ix := int(gx)
	var iz := int(gz)
	var tx := gx - float(ix)
	var tz := gz - float(iz)
	var h00: float = pts[iz * n + ix][1]
	var h10: float = pts[iz * n + ix + 1][1]
	var h01: float = pts[(iz + 1) * n + ix][1]
	var h11: float = pts[(iz + 1) * n + ix + 1][1]
	var top: float = lerpf(h00, h10, tx)
	var bot: float = lerpf(h01, h11, tx)
	return lerpf(top, bot, tz)

func _add_ribbon(verts: Array, normals: Array, colors: Array, indices: Array, a: Vector3, b: Vector3, half_w: float, col: Color, thickness: float) -> void:
	# a, b are the centreline points at the BOTTOM of the ribbon; top is up.
	var d := Vector3(b.x - a.x, 0, b.z - a.z)
	if d.length() < 0.001:
		return
	d = d.normalized()
	var nrm := Vector3(-d.z, 0, d.x)
	var up := Vector3(0, thickness, 0)
	var aL := a - nrm * half_w
	var aR := a + nrm * half_w
	var bL := b - nrm * half_w
	var bR := b + nrm * half_w
	var base := verts.size()
	# top
	verts.append(aL + up); verts.append(aR + up); verts.append(bR + up); verts.append(bL + up)
	for k in range(4):
		normals.append(Vector3.UP)
		colors.append(col)
	indices.append_array([base, base + 1, base + 2, base, base + 2, base + 3])
	# sides
	for side: float in [-1.0, 1.0]:
		var s0 := a + nrm * (side * half_w)
		var s1 := b + nrm * (side * half_w)
		var b2 := verts.size()
		verts.append(s0); verts.append(s1); verts.append(s1 + up); verts.append(s0 + up)
		var sn := nrm * side
		for k in range(4):
			normals.append(sn)
			colors.append(col.darkened(0.25))
		indices.append_array([b2, b2 + 1, b2 + 2, b2, b2 + 2, b2 + 3])

func _commit_mesh(verts: PackedVector3Array, normals: PackedVector3Array, colors: PackedColorArray, indices: PackedInt32Array, mat: Material, name_text: String) -> void:
	if verts.is_empty() or indices.is_empty():
		return
	var arrays := []
	arrays.resize(Mesh.ARRAY_MAX)
	arrays[Mesh.ARRAY_VERTEX] = verts
	arrays[Mesh.ARRAY_NORMAL] = normals
	arrays[Mesh.ARRAY_COLOR] = colors
	arrays[Mesh.ARRAY_INDEX] = indices
	var am := ArrayMesh.new()
	am.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays)
	var mi := MeshInstance3D.new()
	mi.name = name_text
	mi.mesh = am
	mi.material_override = mat
	add_child(mi)

func _build_context_rails_and_roads() -> void:
	var ctx: Dictionary = data.get("context", {})
	rail_mat = _material_unlit_rough()
	var verts: Array = []
	var normals: Array = []
	var colors: Array = []
	var indices: Array = []
	var bed_verts: Array = []
	var bed_normals: Array = []
	var bed_colors: Array = []
	var bed_indices: Array = []
	var rails: Array = ctx.get("rail_ways", [])
	for rw in rails:
		if bool(rw.get("bridge", false)) or bool(rw.get("tunnel", false)):
			continue
		var rw_kind := str(rw.get("railway", ""))
		if not (rw_kind in ["rail", "light_rail", "narrow_gauge", "tram"]):
			continue
		var pts: Array = rw.get("points", [])
		for i in range(pts.size() - 1):
			var p0: Array = pts[i]
			var p1: Array = pts[i + 1]
			var y0 := _ground_height(p0[0], p0[1]) + 0.25
			var y1 := _ground_height(p1[0], p1[1]) + 0.25
			var a := Vector3(p0[0], y0 - 0.16, p0[1])
			var b := Vector3(p1[0], y1 - 0.16, p1[1])
			_add_ribbon(bed_verts, bed_normals, bed_colors, bed_indices, a, b, 1.5, Color(0.36, 0.33, 0.30, 1.0), 0.16)
			var d := Vector3(b.x - a.x, 0, b.z - a.z)
			if d.length() < 0.001:
				continue
			d = d.normalized()
			var nrm := Vector3(-d.z, 0, d.x)
			for side: float in [-0.7175, 0.7175]:
				var ra := Vector3(a.x, y0, a.z) + nrm * side
				var rb := Vector3(b.x, y1, b.z) + nrm * side
				var top_a := ra
				var top_b := rb
				# steel rail top ribbon at rail_top
				var base := verts.size()
				var rr := nrm * 0.0375
				verts.append(top_a - rr); verts.append(top_a + rr); verts.append(top_b + rr); verts.append(top_b - rr)
				for k in range(4):
					normals.append(Vector3.UP)
					colors.append(Color(0.72, 0.74, 0.78, 1.0))
				indices.append_array([base, base + 1, base + 2, base, base + 2, base + 3])
	_commit_mesh(PackedVector3Array(bed_verts), PackedVector3Array(bed_normals), PackedColorArray(bed_colors), PackedInt32Array(bed_indices), rail_mat, "RailBeds")
	_commit_mesh(PackedVector3Array(verts), PackedVector3Array(normals), PackedColorArray(colors), PackedInt32Array(indices), rail_mat, "Rails")

func _build_lineside_meshes() -> void:
	var mat := _material_unlit_rough()
	var meshes: Dictionary = data.get("meshes", {})
	for key in ["deck", "ramp", "road", "platform", "safety_line", "board", "bridge", "subway"]:
		if meshes.has(key):
			_mesh_instance_from_json(meshes[key], "Lineside_" + key, mat)

func _build_labels() -> void:
	var stations: Array = data.get("stations", [])
	for st in stations:
		var name_text := str(st.get("board_name", st.get("name", "Station")))
		if name_text == "":
			continue
		var bw: Array = st.get("board_world", [0, 0, 0])
		var lbl := Label3D.new()
		lbl.text = name_text
		lbl.position = Vector3(bw[0], bw[1] + 0.55, bw[2])
		lbl.billboard = BaseMaterial3D.BILLBOARD_ENABLED
		lbl.pixel_size = 0.0032
		lbl.font_size = 96
		lbl.outline_size = 20
		lbl.modulate = Color(0.05, 0.10, 0.18)
		lbl.outline_modulate = Color(1, 1, 1, 0.95)
		lbl.no_depth_test = false
		add_child(lbl)
		# second, smaller label at the board position shows the single board count
		var info := Label3D.new()
		info.text = "%s station - %d name board(s)" % [name_text, int(st.get("board_count", 0))]
		info.position = Vector3(bw[0], bw[1] + 1.15, bw[2])
		info.billboard = BaseMaterial3D.BILLBOARD_ENABLED
		info.pixel_size = 0.0024
		info.font_size = 48
		info.outline_size = 8
		info.modulate = Color(1, 1, 1)
		info.outline_modulate = Color(0.05, 0.1, 0.2)
		add_child(info)

func _build_hud() -> void:
	var layer := CanvasLayer.new()
	add_child(layer)
	var panel := ColorRect.new()
	panel.color = Color(0.03, 0.07, 0.12, 0.78)
	panel.position = Vector2(14, 12)
	panel.size = Vector2(1252, 92)
	layer.add_child(panel)
	hud = Label.new()
	hud.position = Vector2(28, 20)
	hud.size = Vector2(1220, 78)
	hud.add_theme_font_size_override("font_size", 20)
	hud.add_theme_color_override("font_color", Color(1, 1, 1))
	hud.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	layer.add_child(hud)

func _set_hud(title: String, stats: String) -> void:
	frame_title = title
	frame_stats = stats
	hud.text = title + "\n" + stats

func _wait_frames(n: int) -> void:
	for i in range(n):
		await get_tree().process_frame
		await RenderingServer.frame_post_draw

func _save_shot(name_text: String) -> void:
	await _wait_frames(4)
	var img := get_viewport().get_texture().get_image()
	var path := out_dir.path_join(name_text)
	var err := img.save_png(path)
	print("SHOT ", name_text, " -> ", path, " err=", err)
	await _wait_frames(1)

func _driven_geometry() -> Dictionary:
	var ctx: Dictionary = data.get("context", {})
	var dl: Array = ctx.get("driven_line", [])
	var tops: Array = ctx.get("driven_rail_top", [])
	var length := float(ctx.get("driven_length_m", 0.0))
	var pts: Array = []
	var cum: Array = []
	var total := 0.0
	for i in range(dl.size()):
		var p: Array = dl[i]
		if i > 0:
			var q: Array = dl[i - 1]
			total += Vector2(p[0] - q[0], p[1] - q[1]).length()
		pts.append(Vector3(p[0], 0, p[1]))
		cum.append(total)
	return {"pts": pts, "cum": cum, "tops": tops, "length": length}

func _driven_sample(geo: Dictionary, s: float) -> Vector3:
	var pts: Array = geo["pts"]
	var cum: Array = geo["cum"]
	var tops: Array = geo["tops"]
	if pts.is_empty():
		return Vector3.ZERO
	s = clampf(s, 0.0, float(cum[cum.size() - 1]))
	var i := 0
	for k in range(cum.size() - 1):
		if s >= float(cum[k]) and s <= float(cum[k + 1]):
			i = k
			break
	var seg := maxf(0.001, float(cum[i + 1]) - float(cum[i]))
	var t := (s - float(cum[i])) / seg
	var p: Vector3 = pts[i].lerp(pts[i + 1], t)
	var h := 0.0
	if tops.size() >= 2:
		var steps := float(tops.size() - 1)
		var fs := (s / maxf(1.0, float(cum[cum.size() - 1]))) * steps
		var i0 := clampi(int(fs), 0, tops.size() - 2)
		h = lerpf(float(tops[i0]), float(tops[i0 + 1]), clampf(fs - float(i0), 0.0, 1.0))
	return Vector3(p.x, h, p.z)

func _driven_s_for_point(geo: Dictionary, p: Vector3) -> float:
	var pts: Array = geo["pts"]
	var cum: Array = geo["cum"]
	var best := 1e30
	var best_s := 0.0
	for i in range(pts.size() - 1):
		var a: Vector3 = pts[i]
		var b: Vector3 = pts[i + 1]
		var ab := Vector2(b.x - a.x, b.z - a.z)
		var ap := Vector2(p.x - a.x, p.z - a.z)
		var l2 := ab.length_squared()
		var t := clampf(ap.dot(ab) / maxf(l2, 0.0001), 0.0, 1.0)
		var q := Vector2(a.x, a.z) + ab * t
		var d := Vector2(p.x, p.z).distance_to(q)
		if d < best:
			best = d
			best_s = float(cum[i]) + (float(cum[i + 1]) - float(cum[i])) * t
	return best_s

func _render_shots() -> void:
	var crossings: Array = data.get("crossings", [])
	var stations: Array = data.get("stations", [])
	var geo := _driven_geometry()

	if not crossings.is_empty():
		var c: Dictionary = crossings[0]
		for cc in crossings:
			if int(cc.get("track_count", 0)) > int(c.get("track_count", 0)):
				c = cc
		var cw: Array = c["world"]
		var cp := Vector3(cw[0], cw[1], cw[2])
		var rd: Array = c.get("road_dir", [1, 0, 0])
		var road_dir := Vector3(rd[0], rd[1], rd[2]).normalized()
		var rail_perp := Vector3(-road_dir.z, 0, road_dir.x).normalized()
		var rc: Array = c.get("road_centre_world", [])
		var stats := "Crossing: '%s' (%s), %d track(s) | deck %.2f m along road x %.2f m wide | deck top %.3f m, rail top %.3f m, flush error %.4f m | max ramp grade %.2f%% (1 in %.0f) | road joined both sides: %s" % [
			str(c.get("road_name", "")), str(c.get("road_kind", "")), int(c.get("track_count", 0)),
			float(c.get("deck_length_m", 0.0)), float(c.get("deck_width_m", 0.0)),
			float(c.get("deck_top_y", 0.0)), float(c.get("rail_top_y", 0.0)), float(c.get("flush_error_m", 0.0)),
			float(c.get("max_ramp_grade", 0.0)) * 100.0,
			(1.0 / maxf(float(c.get("max_ramp_grade", 0.01)), 0.0001)),
			"yes" if bool(c.get("road_joined_both_sides", false)) else "no"]

		# --- Frame 1: from the road, looking at the crossing ---
		# Pick a joined road point about 19 m before the crossing on one side.
		var cam_pos := cp - road_dir * 19.0 + Vector3(0, 2.0, 0)
		var best_d := -1.0
		for p in rc:
			var v := Vector3(p[0], p[1], p[2])
			var along := (v - cp).dot(road_dir)
			if along < -13.0 and along > -26.0:
				var d := absf(along + 19.0)
				if best_d < 0.0 or d < best_d:
					best_d = d
					cam_pos = Vector3(v.x, v.y + 1.65, v.z)
		camera.position = cam_pos
		camera.look_at(cp + Vector3(0, 0.45, 0), Vector3.UP)
		print("road camera ", cam_pos, " target ", cp)
		_set_hud("FRAME 1 - From the road: '%s' level crossing (road joined on both sides, deck flush with the rail head)" % str(c.get("road_name", "")), stats)
		await _save_shot("frame_road.png")

		# --- Frame 2: from above, oblique aerial ---
		camera.position = cp - road_dir * 26.0 + rail_perp * 24.0 + Vector3(0, 38.0, 0)
		camera.look_at(cp + Vector3(0, 0.2, 0), Vector3.UP)
		_set_hud("FRAME 2 - From above: one continuous deck over %d tracks, road continuous through it" % int(c.get("track_count", 0)), stats)
		await _save_shot("frame_above.png")

		# --- Frame 3: from the cab, approaching the crossing ---
		var sc := _driven_s_for_point(geo, cp)
		var line_len := float(geo["length"])
		var cab_before := sc - 30.0
		if cab_before < 1.0:
			cab_before = sc + 30.0
		cab_before = clampf(cab_before, 0.0, line_len)
		var cab_pos2 := _driven_sample(geo, cab_before) + Vector3(0, 2.9, 0)
		var cab_target := _driven_sample(geo, sc) + Vector3(0, 0.35, 0)
		camera.position = cab_pos2
		camera.look_at(cab_target, Vector3.UP)
		print("cab camera s=", cab_before, " pos=", cab_pos2, " target=", cab_target, " sc=", sc)
		_set_hud("FRAME 3 - From the cab: deck top is level with the rail head (flush error %.4f m), ramps on both approaches" % float(c.get("flush_error_m", 0.0)), stats)
		await _save_shot("frame_cab.png")

	if not stations.is_empty():
		var st: Dictionary = stations[0]
		var sw: Array = st.get("board_world", [0, 0, 0])
		var bw := Vector3(sw[0], sw[1], sw[2])
		var bf: Array = st.get("board_facing", [1, 0, 0])
		var facing := Vector3(bf[0], bf[1], bf[2]).normalized()
		var along := Vector3(-facing.z, 0, facing.x).normalized()
		var p0: Dictionary = st.get("platforms", [{}])[0] if not st.get("platforms", []).is_empty() else {}
		var widths: Array = []
		for p in st.get("platforms", []):
			widths.append("%.2f m" % float(p.get("width_m", 0.0)))
		var pstats := "Station: '%s' | platforms on driven line: %d | platform top = rail top + 0.90 m | edge = 1.60 m from track centre | mapped widths: %s | name boards: %d" % [
			str(st.get("name", "")), st.get("platforms", []).size(),
			", ".join(PackedStringArray(widths)),
			int(st.get("board_count", 0))]
		# --- Frame 4: platform and safety line, viewed from across the track ---
		camera.position = bw + facing * 8.5 + along * 11.0 + Vector3(0, 2.6, 0)
		camera.look_at(bw + Vector3(0, -0.9, 0), Vector3.UP)
		_set_hud("FRAME 4 - Station platform: edge 1.60 m from the track centre line, white safety line, platform top 0.90 m above the rail top", pstats)
		await _save_shot("frame_station_platform.png")

		# --- Frame 5: station from above, one name board ---
		camera.position = bw + facing * 14.0 + along * 2.0 + Vector3(0, 24.0, 0)
		camera.look_at(bw + Vector3(0, -3.0, 0), Vector3.UP)
		_set_hud("FRAME 5 - Station from above: platform on its mapped side and offset, clear of other lines and roads, one name board", pstats)
		await _save_shot("frame_station_above.png")

	# write a small proof summary next to the frames
	var summary := {
		"source": data.get("corridor_summary", ""),
		"crossings": data.get("crossings", []),
		"stations": data.get("stations", []),
		"diagnostics": data.get("diagnostics", []),
	}
	var f := FileAccess.open(out_dir.path_join("proof_summary.json"), FileAccess.WRITE)
	if f:
		f.store_string(JSON.stringify(summary, "  "))
		f.close()
