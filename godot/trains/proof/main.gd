extends Node3D
# Pre-merge proof scene and standalone demo for the train layer.
#
# Proof run (saves PNG frames and quits):
#   godot --path godot/trains -- --shots <dir> [--trains 1,0,2,3,4]
#         [--views chase,side,cab] [--menu] [--sim 45]
#   Saves menu.png, menu_route.png (with --menu) and train<i>_<view>.png.
#   With --flow it also picks the HST and the Pennine line in the menu, presses
#   START DRIVING, drives 35 s and saves flow_drive.png.
#
# Without --shots it opens the Open World launcher (res://ui/start_menu.gd):
# pick a train and a start point, press START DRIVING, then drive with
# W/S throttle, D/A brake, R reverser, Space horn, E emergency, H lights,
# C camera, 1/2/3 views, F12 hide HUD.

const TrainEnv = preload("../scripts/train_env.gd")
const TrackSource = preload("../scripts/track_source.gd")
const TrainPath = preload("../scripts/train_path.gd")

var core
var session
var path
var menu
var _menu_layer: CanvasLayer
var _track_root: Node3D
var _sleepers: MultiMeshInstance3D
var _sleeper_mesh: BoxMesh
var _env_done := false
var _args := {}


func _ready() -> void:
	_args = _parse_args(OS.get_cmdline_user_args())
	if not ClassDB.class_exists("TrainCore"):
		push_error("TrainCore GDExtension is not loaded. Build it with godot/trains/native/build.sh, then run: godot --headless --path godot/trains --import")
		get_tree().quit(1)
		return
	core = ClassDB.instantiate("TrainCore")
	if str(_args.get("shots", "")) != "":
		await _run_proof()
	else:
		_show_menu()


func _parse_args(args: PackedStringArray) -> Dictionary:
	var out := {"shots": "", "trains": [1], "views": ["chase", "side", "cab"], "menu": false, "sim": 0.0, "flow": false}
	var i := 0
	while i < args.size():
		var a: String = args[i]
		if a == "--shots" and i + 1 < args.size():
			out["shots"] = args[i + 1]
			i += 1
		elif a == "--trains" and i + 1 < args.size():
			var arr: Array = []
			for t in args[i + 1].split(","):
				if t.strip_edges() != "":
					arr.append(int(t))
			if not arr.is_empty():
				out["trains"] = arr
			i += 1
		elif a == "--views" and i + 1 < args.size():
			var va: Array = []
			for v in args[i + 1].split(","):
				if v.strip_edges() != "":
					va.append(v.strip_edges())
			if not va.is_empty():
				out["views"] = va
			i += 1
		elif a == "--sim" and i + 1 < args.size():
			out["sim"] = float(args[i + 1])
			i += 1
		elif a == "--menu":
			out["menu"] = true
		elif a == "--flow":
			out["flow"] = true
		i += 1
	return out


# ------------------------------------------------------------- proof -------
func _run_proof() -> void:
	var dir: String = str(_args["shots"])
	DirAccess.make_dir_recursive_absolute(dir)
	if bool(_args["menu"]):
		await _capture_menu(dir)
	path = TrainPath.demo()
	_build_world(path)
	for ti in _args["trains"]:
		await _capture_train(int(ti), dir)
	if session != null:
		session.queue_free()
		session = null
	print("[proof] done")
	get_tree().quit()


func _capture_menu(dir: String) -> void:
	_menu_layer = CanvasLayer.new()
	_menu_layer.layer = 20
	add_child(_menu_layer)
	menu = load("res://ui/start_menu.gd").new()
	_menu_layer.add_child(menu)
	menu.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	menu.setup(core, TrackSource.all_points(), TrackSource.menu_geometry())
	# Frame 1: the real Stirling – Dunblane shortcut pin (default launcher view).
	menu.select_train(1)
	menu.select_point(0)
	await get_tree().process_frame
	await get_tree().process_frame
	await RenderingServer.frame_post_draw
	var img: Image = get_viewport().get_texture().get_image()
	img.save_png(dir + "/menu.png")
	print("[proof] saved %s/menu.png  (%dx%d) train=InterCity 125 HST point=%s" % [dir, img.get_width(), img.get_height(), str(menu.get_selected_point().get("name", ""))])
	# Frame 2: the built-in North Pennine Main Line (map with track and limits).
	var pi := -1
	var pts: Array = TrackSource.all_points()
	for i in range(pts.size()):
		if str(pts[i].get("id", "")) == "northline":
			pi = i
	if pi >= 0:
		menu.select_point(pi)
		menu.select_train(3)
		await get_tree().process_frame
		await get_tree().process_frame
		await RenderingServer.frame_post_draw
		img = get_viewport().get_texture().get_image()
		img.save_png(dir + "/menu_route.png")
		print("[proof] saved %s/menu_route.png  train=Avanti Class 390 point=%s" % [dir, str(menu.get_selected_point().get("name", ""))])
	# Flow test: select the HST and the first built-in line, press START.
	var got: Array = []
	menu.start_requested.connect(func(ti: int, pid: String) -> void: got.append([ti, pid]))
	menu.select_train(1)
	var demo_i := 0
	for i in range(pts.size()):
		if not bool(pts[i].get("real", false)):
			demo_i = i
			break
	menu.select_point(demo_i)
	var ok: bool = menu.press_start()
	print("[proof] menu test: can_start=%s press_start=%s emitted=%s" % [str(menu.can_start()), str(ok), str(got)])
	if bool(_args.get("flow", false)):
		# Full launcher flow: the START button signal opens the driving scene.
		menu.start_requested.connect(_on_start_requested)
		menu.select_train(1)
		menu.select_point(demo_i)
		menu.press_start()
		await get_tree().process_frame
		await get_tree().process_frame
		if session == null:
			print("[proof] flow FAILED: no session after START")
		else:
			session.set_camera_mode("chase")
			var sim = session.sim
			sim.set_brake(0)
			sim.set_reverser(0)
			sim.set_throttle(6)
			session.simulate(35.0)
			session.refresh_view()
			_place_sleepers(sim.get_s_front() - 40.0)
			for k in range(4):
				await get_tree().process_frame
			await RenderingServer.frame_post_draw
			img = get_viewport().get_texture().get_image()
			img.save_png(dir + "/flow_drive.png")
			print("[proof] flow: menu START opened %s on %s; throttle 6 for 35 s -> %.1f km/h, s=%.0f m, consist=%.0f m; saved flow_drive.png" % [str(session.info["name"]), str(pts[demo_i].get("name", "")), sim.speed_kmh(), sim.get_s_front(), sim.consist_length()])
			session.queue_free()
			session = null
		_free_track()
	_menu_layer.queue_free()
	_menu_layer = null
	menu = null
	await get_tree().process_frame


func _capture_train(idx: int, dir: String) -> void:
	var info: Dictionary = core.train_info(idx)
	for view in _args["views"]:
		var vname: String = str(view)
		if session != null:
			session.queue_free()
			session = null
			await get_tree().process_frame
		session = load("res://scripts/train_session.gd").new()
		add_child(session)
		session.setup(core, idx, path)
		session.input_enabled = false
		session.set_process(false)
		var sim = session.sim
		var cl: float = sim.consist_length()
		var start_s: float = clampf(maxf(1500.0, cl + 260.0), cl + 5.0, maxf(cl + 6.0, path.length - 500.0))
		var sim_secs: float = 30.0 if float(info["max_speed_kmh"]) < 40.0 else 45.0
		if float(_args.get("sim", 0.0)) > 0.0:
			sim_secs = float(_args["sim"])
		sim.set_s_front(start_s)
		sim.set_reverser(0)
		sim.set_brake(0)
		sim.set_throttle(6)
		session.simulate(sim_secs)
		session.set_camera_mode(vname)
		session.lights_on = true
		session.refresh_view()
		var sf: float = sim.get_s_front()
		_place_sleepers(sf - 30.0)
		for k in range(4):
			await get_tree().process_frame
		await RenderingServer.frame_post_draw
		var img: Image = get_viewport().get_texture().get_image()
		var file: String = "%s/train%d_%s.png" % [dir, idx, vname]
		img.save_png(file)
		print("[proof] saved %s  train=%s #%s view=%s speed=%.1f km/h s=%.0f m limit=%.0f km/h" % [file, str(info["name"]), str(info["number"]), vname, sim.speed_kmh(), sf, path.speed_limit_for(sf, cl)])


# ------------------------------------------------------- standalone menu ----
func _show_menu() -> void:
	if _menu_layer == null:
		_menu_layer = CanvasLayer.new()
		_menu_layer.layer = 20
		add_child(_menu_layer)
		menu = load("res://ui/start_menu.gd").new()
		_menu_layer.add_child(menu)
		menu.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
		menu.setup(core, TrackSource.all_points(), TrackSource.menu_geometry())
		menu.start_requested.connect(_on_start_requested)
		menu.back_requested.connect(func() -> void:
			if session == null:
				get_tree().quit())
	_menu_layer.visible = true


func _on_start_requested(train_index: int, point_id: String) -> void:
	var pts: Array = TrackSource.all_points()
	var point: Dictionary = {}
	for p in pts:
		if str(p.get("id", "")) == point_id:
			point = p
			break
	if point.is_empty():
		return
	if _menu_layer != null:
		_menu_layer.visible = false
	_free_track()
	if session != null:
		session.queue_free()
		session = null
	var res: Dictionary = TrackSource.build(self, point)
	path = res["path"]
	if not bool(res["is_world"]):
		_build_world(path)
	if str(res.get("note", "")) != "":
		print("[game] ", str(res["note"]))
	session = load("res://scripts/train_session.gd").new()
	add_child(session)
	session.setup(core, train_index, path)
	session.set_camera_mode("chase")
	var sf: float = clampf(path.length * 0.08, session.sim.consist_length() + 10.0, maxf(session.sim.consist_length() + 11.0, path.length - 20.0))
	session.sim.set_s_front(sf)
	session.input_enabled = true
	session.lights_on = true
	session.refresh_view()
	_place_sleepers(sf - 40.0)


# ------------------------------------------------------ world + track ------
func _free_track() -> void:
	if _track_root != null:
		_track_root.queue_free()
		_track_root = null
	_sleepers = null


func _mesh_node(mesh: Mesh, mat: Material, node_name: String) -> MeshInstance3D:
	var mi := MeshInstance3D.new()
	mi.name = node_name
	mi.mesh = mesh
	mi.material_override = mat
	mi.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_ON
	_track_root.add_child(mi)
	return mi


func _build_world(p) -> void:
	if not _env_done:
		TrainEnv.install(self)
		_env_done = true
	_free_track()
	_track_root = Node3D.new()
	_track_root.name = "Track"
	add_child(_track_root)
	_build_ribbons(p)
	_sleeper_mesh = BoxMesh.new()
	_sleeper_mesh.size = Vector3(2.6, 0.14, 0.26)
	_sleeper_mesh.material = TrainEnv.sleeper_material()
	_sleepers = MultiMeshInstance3D.new()
	_sleepers.name = "Sleepers"
	_sleepers.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_ON
	_track_root.add_child(_sleepers)
	_place_sleepers(1500.0)


# One strip of quads along the path between two cross-section points.
func _add_strip(verts: PackedVector3Array, norms: PackedVector3Array, uvs: PackedVector2Array, idx: PackedInt32Array, p, step: float, la: float, ya: float, lb: float, yb: float, nl: float, ny: float, ua: float, ub: float, v_scale: float) -> void:
	var n: int = int(ceil(p.length / step))
	var have := false
	var pa := Vector3.ZERO
	var pb := Vector3.ZERO
	var ps := 0.0
	for i in range(n + 1):
		var s: float = minf(p.length, float(i) * step)
		var smp: Dictionary = p.sample(s)
		var pos: Vector3 = smp["pos"]
		var h: float = float(smp["heading"])
		var side := Vector3(cos(h), 0.0, -sin(h))
		var a: Vector3 = pos + side * la + Vector3.UP * ya
		var b: Vector3 = pos + side * lb + Vector3.UP * yb
		var nrm: Vector3 = (side * nl + Vector3.UP * ny).normalized()
		if have:
			var base: int = verts.size()
			verts.append(pa)
			verts.append(pb)
			verts.append(b)
			verts.append(a)
			for k in range(4):
				norms.append(nrm)
			uvs.append(Vector2(ua, ps * v_scale))
			uvs.append(Vector2(ub, ps * v_scale))
			uvs.append(Vector2(ub, s * v_scale))
			uvs.append(Vector2(ua, s * v_scale))
			idx.append_array([base, base + 1, base + 2, base, base + 2, base + 3])
		pa = a
		pb = b
		ps = s
		have = true


func _build_ribbons(p) -> void:
	# Ground, ballast and rails along the whole line.
	var gv := PackedVector3Array()
	var gn := PackedVector3Array()
	var gu := PackedVector2Array()
	var gi := PackedInt32Array()
	_add_strip(gv, gn, gu, gi, p, 12.0, -240.0, -0.62, 240.0, -0.62, 0.0, 1.0, 0.0, 48.0, 0.1)
	var gmesh := ArrayMesh.new()
	var ga := []
	ga.resize(Mesh.ARRAY_MAX)
	ga[Mesh.ARRAY_VERTEX] = gv
	ga[Mesh.ARRAY_NORMAL] = gn
	ga[Mesh.ARRAY_TEX_UV] = gu
	ga[Mesh.ARRAY_INDEX] = gi
	gmesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, ga)
	_mesh_node(gmesh, TrainEnv.ground_material(), "Ground")

	var bv := PackedVector3Array()
	var bn := PackedVector3Array()
	var bu := PackedVector2Array()
	var bi := PackedInt32Array()
	_add_strip(bv, bn, bu, bi, p, 5.0, -2.45, -0.52, -1.70, -0.17, -0.42, 0.90, -1.2, -0.85, 0.5)
	_add_strip(bv, bn, bu, bi, p, 5.0, -1.70, -0.17, 1.70, -0.17, 0.0, 1.0, -0.85, 0.85, 0.5)
	_add_strip(bv, bn, bu, bi, p, 5.0, 1.70, -0.17, 2.45, -0.52, 0.42, 0.90, 0.85, 1.2, 0.5)
	var bmesh := ArrayMesh.new()
	var ba := []
	ba.resize(Mesh.ARRAY_MAX)
	ba[Mesh.ARRAY_VERTEX] = bv
	ba[Mesh.ARRAY_NORMAL] = bn
	ba[Mesh.ARRAY_TEX_UV] = bu
	ba[Mesh.ARRAY_INDEX] = bi
	bmesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, ba)
	_mesh_node(bmesh, TrainEnv.ballast_material(), "Ballast")

	var rv := PackedVector3Array()
	var rn := PackedVector3Array()
	var ru := PackedVector2Array()
	var ri := PackedInt32Array()
	for sgn in [-1.0, 1.0]:
		var lat: float = sgn * 0.7175
		var hw := 0.036
		_add_strip(rv, rn, ru, ri, p, 5.0, lat - hw, 0.0, lat + hw, 0.0, 0.0, 1.0, 0.0, 0.07, 0.05)
		_add_strip(rv, rn, ru, ri, p, 5.0, lat + sgn * hw, -0.17, lat + sgn * hw, 0.0, sgn, 0.0, 0.0, 0.07, 0.05)
		_add_strip(rv, rn, ru, ri, p, 5.0, lat - sgn * hw, -0.17, lat - sgn * hw, 0.0, -sgn, 0.0, 0.0, 0.07, 0.05)
	var rmesh := ArrayMesh.new()
	var ra := []
	ra.resize(Mesh.ARRAY_MAX)
	ra[Mesh.ARRAY_VERTEX] = rv
	ra[Mesh.ARRAY_NORMAL] = rn
	ra[Mesh.ARRAY_TEX_UV] = ru
	ra[Mesh.ARRAY_INDEX] = ri
	rmesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, ra)
	_mesh_node(rmesh, TrainEnv.rail_material(), "Rails")


func _place_sleepers(center_s: float) -> void:
	if _sleepers == null or _sleeper_mesh == null or path == null:
		return
	var spacing := 0.65
	var s0: float = maxf(0.0, center_s - 40.0)
	var s1: float = minf(path.length, center_s + 420.0)
	var count: int = int((s1 - s0) / spacing) + 1
	var mm := MultiMesh.new()
	mm.transform_format = MultiMesh.TRANSFORM_3D
	mm.mesh = _sleeper_mesh
	mm.instance_count = count
	for i in range(count):
		var s: float = s0 + float(i) * spacing
		var t: Transform3D = path.transform_at(s)
		t.origin += t.basis.y * -0.24
		mm.set_instance_transform(i, t)
	_sleepers.multimesh = mm
