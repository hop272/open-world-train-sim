extends Node3D
## Open World core entry scene: builds the world from cached OSM + DEM data
## through the C++ GDExtension and renders proof frames when OW_SHOT_DIR is set.

var ow: Node3D
var cam: Camera3D
var env_node: WorldEnvironment
var sun: DirectionalLight3D


func _texture(name: String) -> ImageTexture:
	var path := "res://core/textures/%s.png" % name
	var img := Image.load_from_file(ProjectSettings.globalize_path(path))
	if img == null:
		push_error("missing texture " + path)
		return null
	return ImageTexture.create_from_image(img)


func _make_materials() -> Dictionary:
	var m := {}
	var shader: Shader = load("res://core/ground.gdshader")
	var gm := ShaderMaterial.new()
	gm.shader = shader
	gm.set_shader_parameter("grass_tex", _texture("grass"))
	gm.set_shader_parameter("rock_tex", _texture("rock"))
	gm.set_shader_parameter("soil_tex", _texture("soil"))
	m["ground"] = gm

	m["ballast"] = _standard("ballast", Color(0.78, 0.76, 0.72), 0.95, 0.0)
	m["sleeper"] = _standard("sleeper", Color(0.72, 0.64, 0.56), 0.88, 0.0)
	m["rail"] = _standard("", Color(0.33, 0.30, 0.27), 0.34, 0.78)
	m["steel"] = _standard("metal", Color(0.42, 0.40, 0.38), 0.5, 0.55)
	m["buffer"] = _standard("", Color(0.62, 0.07, 0.05), 0.6, 0.1)
	return m


func _standard(tex_name: String, color: Color, rough: float, metal: float) -> StandardMaterial3D:
	var mat := StandardMaterial3D.new()
	if tex_name != "":
		mat.albedo_texture = _texture(tex_name)
	mat.albedo_color = color
	mat.roughness = rough
	mat.metallic = metal
	mat.texture_filter = BaseMaterial3D.TEXTURE_FILTER_LINEAR_WITH_MIPMAPS_ANISOTROPIC
	return mat


func _make_environment() -> void:
	env_node = WorldEnvironment.new()
	var env := Environment.new()
	var sky := Sky.new()
	var sky_mat := ProceduralSkyMaterial.new()
	sky_mat.sky_top_color = Color(0.24, 0.42, 0.72)
	sky_mat.sky_horizon_color = Color(0.70, 0.78, 0.87)
	sky_mat.sky_curve = 0.12
	sky_mat.ground_bottom_color = Color(0.20, 0.22, 0.20)
	sky_mat.ground_horizon_color = Color(0.62, 0.68, 0.72)
	sky_mat.sun_angle_max = 12.0
	sky_mat.sun_curve = 0.08
	sky.sky_material = sky_mat
	env.background_mode = Environment.BG_SKY
	env.sky = sky
	env.ambient_light_source = Environment.AMBIENT_SOURCE_SKY
	env.ambient_light_sky_contribution = 1.0
	env.ambient_light_energy = 0.45
	env.tonemap_mode = Environment.TONE_MAPPER_FILMIC
	env.tonemap_white = 1.6
	env.fog_enabled = true
	env.fog_mode = Environment.FOG_MODE_EXPONENTIAL
	env.fog_light_color = Color(0.70, 0.77, 0.85)
	env.fog_light_energy = 1.0
	env.fog_sun_scatter = 0.25
	env.fog_aerial_perspective = 0.45
	env.fog_depth_curve = 1.0
	env.fog_density = 0.0006
	env.glow_enabled = false
	env_node.environment = env
	add_child(env_node)

	sun = DirectionalLight3D.new()
	sun.rotation_degrees = Vector3(-27.0, 24.0, 0.0)
	sun.light_color = Color(1.0, 0.96, 0.88)
	sun.light_energy = 1.8
	sun.shadow_enabled = true
	sun.directional_shadow_mode = DirectionalLight3D.SHADOW_PARALLEL_2_SPLITS
	sun.directional_shadow_max_distance = 600.0
	sun.directional_shadow_split_1 = 0.25
	sun.directional_shadow_blend_splits = true
	sun.shadow_bias = 0.08
	sun.shadow_normal_bias = 1.2
	add_child(sun)


func _ready() -> void:
	var cache_dir := OS.get_environment("OW_CACHE")
	if cache_dir == "":
		cache_dir = OS.get_user_data_dir() + "/ow_cache"
	var scen_path := OS.get_environment("OW_SCENARIO")
	if scen_path == "":
		scen_path = "res://scenarios/" + OS.get_environment("OW_AREA") + ".json"
		if OS.get_environment("OW_AREA") == "":
			push_error("set OW_AREA or OW_SCENARIO")
			get_tree().quit(2)
			return
	var text := FileAccess.get_file_as_string(scen_path)
	if text == "":
		push_error("cannot read scenario " + scen_path)
		get_tree().quit(2)
		return
	var scen = JSON.parse_string(text)
	if scen == null:
		push_error("bad scenario JSON " + scen_path)
		get_tree().quit(2)
		return

	_make_environment()
	cam = Camera3D.new()
	cam.near = 0.15
	cam.far = 9000.0
	cam.fov = 65.0
	add_child(cam)
	cam.make_current()

	var mats := _make_materials()
	ow = ClassDB.instantiate("OWWorld")
	ow.name = "OWWorld"
	add_child(ow)
	for k in mats.keys():
		ow.set_material(k, mats[k])
	var opts: Dictionary = scen.get("opts", {})
	var t0 := Time.get_ticks_msec()
	var ok: bool = ow.build(cache_dir, String(scen["area"]), float(scen["start_lat"]), float(scen["start_lon"]), float(scen["heading_deg"]), opts)
	var build_ms := Time.get_ticks_msec() - t0
	if not ok:
		push_error("OWWorld build failed: " + String(ow.last_error()))
		get_tree().quit(3)
		return
	var hide := OS.get_environment("OW_HIDE")
	if hide != "":
		for hn in hide.split(","):
			var hc: Node = ow.get_node_or_null(hn)
			if hc:
				hc.visible = false
	var st: Dictionary = ow.stats()
	print("OW build ms=", build_ms)
	print("OW stats=", JSON.stringify(st))

	var shot_dir := OS.get_environment("OW_SHOT_DIR")
	if shot_dir == "":
		# interactive: put the camera in the driver seat at the route start
		cam.position = ow.rail_point(0.0, 0.0, 2.6)
		cam.look_at(ow.rail_point(120.0, 0.0, 1.2), Vector3.UP)
		return
	DirAccess.make_dir_recursive_absolute(shot_dir)
	var only := OS.get_environment("OW_ONLY")
	var settle := int(OS.get_environment("OW_SETTLE")) if OS.get_environment("OW_SETTLE") != "" else 4
	var overview: Array = []
	for v in scen.get("views", []):
		var vname := String(v["name"])
		if only != "" and not (vname in only.split(",")):
			continue
		var look_s := float(v.get("look_s", 0.0))
		var look_lat := float(v.get("look_lateral", 0.0))
		var look_h := float(v.get("look_height", 1.2))
		var look: Vector3 = ow.rail_point(look_s, look_lat, look_h)
		var eye: Vector3
		var up := Vector3.UP
		if bool(v.get("top", false)):
			eye = ow.rail_point(look_s, look_lat, float(v.get("height", 120.0)))
			up = Vector3(0, 0, -1)
		else:
			eye = ow.rail_point(float(v.get("s", 0.0)), float(v.get("lateral", 0.0)), float(v.get("eye", 2.6)))
		cam.fov = float(v.get("fov", 65.0))
		cam.position = eye
		cam.look_at(look, up)
		for i in range(settle):
			await get_tree().process_frame
		await RenderingServer.frame_post_draw
		var img := get_viewport().get_texture().get_image()
		# crop to the 1280x720 top-left if the window scaled
		if img.get_width() != 1280 or img.get_height() != 720:
			img.resize(1280, 720, Image.INTERPOLATE_LANCZOS)
		var out_path := shot_dir.path_join(vname + ".png")
		img.save_png(out_path)
		print("OW shot ", vname, " eye=", eye, " look=", look)
		overview.append({"name": vname, "file": out_path, "eye": [eye.x, eye.y, eye.z], "look": [look.x, look.y, look.z]})
	var sf := OS.get_environment("OW_STATS_FILE")
	if sf != "":
		var f := FileAccess.open(sf, FileAccess.WRITE)
		if f:
			f.store_string(JSON.stringify({"build_ms": build_ms, "stats": st, "views": overview}, "  "))
	get_tree().quit(0)
