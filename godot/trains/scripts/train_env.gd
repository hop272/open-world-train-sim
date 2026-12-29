extends RefCounted
# Lighting, sky and procedural PBR materials for the train scenes. Used by the
# proof scene and by TrackSource when it dresses the world core's track.
# All textures are generated in code (no image files), so they work without an
# import step.


# ------------------------------------------------------------- textures ----
static func noise_image(seed_val: int, freq: float, size_px: int = 128) -> Image:
	var n := FastNoiseLite.new()
	n.seed = seed_val
	n.noise_type = FastNoiseLite.TYPE_SIMPLEX_SMOOTH
	n.frequency = freq
	n.fractal_octaves = 4
	var img: Image = n.get_image(size_px, size_px)
	img.convert(Image.FORMAT_RGB8)
	return img


# Grayscale tileable albedo map in the range lo..hi (multiplies the material
# colour).
static func noise_albedo_texture(seed_val: int, freq: float, lo: float = 0.6, hi: float = 1.0, size_px: int = 128) -> ImageTexture:
	var img := noise_image(seed_val, freq, size_px)
	for y in range(size_px):
		for x in range(size_px):
			var g: float = img.get_pixel(x, y).r
			var v: float = lerpf(lo, hi, clampf(g * 1.12, 0.0, 1.0))
			img.set_pixel(x, y, Color(v, v, v))
	return ImageTexture.create_from_image(img)


# Tangent-space normal map from a tileable noise height field (Sobel).
static func noise_normal_texture(seed_val: int, freq: float, strength: float = 4.0, size_px: int = 128) -> ImageTexture:
	var img := noise_image(seed_val, freq, size_px)
	var out := Image.create(size_px, size_px, false, Image.FORMAT_RGB8)
	for y in range(size_px):
		for x in range(size_px):
			var hl: float = img.get_pixel((x + size_px - 1) % size_px, y).r
			var hr: float = img.get_pixel((x + 1) % size_px, y).r
			var hu: float = img.get_pixel(x, (y + size_px - 1) % size_px).r
			var hd: float = img.get_pixel(x, (y + 1) % size_px).r
			var nx: float = (hl - hr) * strength
			var ny: float = (hu - hd) * strength
			var nz: float = 1.0
			var l: float = sqrt(nx * nx + ny * ny + nz * nz)
			out.set_pixel(x, y, Color(nx / l * 0.5 + 0.5, ny / l * 0.5 + 0.5, nz / l * 0.5 + 0.5))
	return ImageTexture.create_from_image(out)


# ------------------------------------------------------------ materials ----
static func ground_material() -> StandardMaterial3D:
	var m := StandardMaterial3D.new()
	m.albedo_color = Color(0.42, 0.50, 0.28)
	m.albedo_texture = noise_albedo_texture(21, 0.020, 0.80, 1.0)
	m.normal_enabled = true
	m.normal_texture = noise_normal_texture(22, 0.055, 2.6)
	m.normal_scale = 0.7
	m.roughness = 0.96
	m.metallic = 0.0
	m.metallic_specular = 0.25
	m.cull_mode = BaseMaterial3D.CULL_DISABLED
	m.texture_filter = BaseMaterial3D.TEXTURE_FILTER_LINEAR_WITH_MIPMAPS_ANISOTROPIC
	return m


static func ballast_material() -> StandardMaterial3D:
	var m := StandardMaterial3D.new()
	m.albedo_color = Color(0.56, 0.52, 0.48)
	m.albedo_texture = noise_albedo_texture(31, 0.11, 0.72, 1.0)
	m.normal_enabled = true
	m.normal_texture = noise_normal_texture(32, 0.16, 5.0)
	m.normal_scale = 1.1
	m.roughness = 0.92
	m.metallic = 0.0
	m.metallic_specular = 0.3
	m.cull_mode = BaseMaterial3D.CULL_DISABLED
	m.texture_filter = BaseMaterial3D.TEXTURE_FILTER_LINEAR_WITH_MIPMAPS_ANISOTROPIC
	return m


static func sleeper_material() -> StandardMaterial3D:
	var m := StandardMaterial3D.new()
	m.albedo_color = Color(0.24, 0.19, 0.15)
	m.albedo_texture = noise_albedo_texture(41, 0.08, 0.6, 1.0)
	m.normal_enabled = true
	m.normal_texture = noise_normal_texture(42, 0.2, 4.0)
	m.roughness = 0.9
	m.metallic = 0.0
	return m


static func rail_material() -> StandardMaterial3D:
	var m := StandardMaterial3D.new()
	m.albedo_color = Color(0.52, 0.53, 0.55)
	m.metallic = 0.88
	m.roughness = 0.28
	m.metallic_specular = 0.8
	m.cull_mode = BaseMaterial3D.CULL_DISABLED
	return m


static func steel_material() -> StandardMaterial3D:
	var m := StandardMaterial3D.new()
	m.albedo_color = Color(0.48, 0.50, 0.53)
	m.metallic = 0.85
	m.roughness = 0.34
	m.metallic_specular = 0.7
	m.cull_mode = BaseMaterial3D.CULL_DISABLED
	return m


# ------------------------------------------------------------ lighting -----
# Adds a WorldEnvironment (procedural sky, ACES tonemap, glow, SSR, SSAO,
# distance fog) and a soft-shadowed sun to the parent node. Forward+ only for
# SSR/SSAO; other renderers ignore those settings.
static func install(parent: Node3D) -> Dictionary:
	var sky_mat := ProceduralSkyMaterial.new()
	sky_mat.sky_top_color = Color(0.14, 0.30, 0.62)
	sky_mat.sky_horizon_color = Color(0.72, 0.80, 0.89)
	sky_mat.sky_curve = 0.11
	sky_mat.ground_bottom_color = Color(0.34, 0.37, 0.32)
	sky_mat.ground_horizon_color = Color(0.66, 0.71, 0.74)
	sky_mat.sun_angle_max = 14.0
	sky_mat.sun_curve = 0.08
	var sky := Sky.new()
	sky.sky_material = sky_mat
	sky.radiance_size = Sky.RADIANCE_SIZE_256

	var env := Environment.new()
	env.background_mode = Environment.BG_SKY
	env.sky = sky
	env.ambient_light_source = Environment.AMBIENT_SOURCE_SKY
	env.ambient_light_color = Color(0.58, 0.63, 0.70)
	env.ambient_light_sky_contribution = 0.6
	env.ambient_light_energy = 1.25
	env.reflected_light_source = Environment.REFLECTION_SOURCE_SKY
	env.tonemap_mode = Environment.TONE_MAPPER_ACES
	env.tonemap_exposure = 1.05
	env.tonemap_white = 6.0
	env.glow_enabled = true
	env.glow_intensity = 0.35
	env.glow_strength = 1.0
	env.glow_bloom = 0.06
	env.glow_hdr_threshold = 1.1
	env.ssr_enabled = true
	env.ssr_max_steps = 48
	env.ssr_fade_in = 0.12
	env.ssr_fade_out = 2.0
	env.ssr_depth_tolerance = 0.3
	env.ssao_enabled = true
	env.ssao_radius = 1.5
	env.ssao_intensity = 2.0
	env.ssao_power = 1.4
	env.fog_enabled = true
	env.fog_light_color = Color(0.68, 0.76, 0.86)
	env.fog_density = 0.00045
	env.fog_aerial_perspective = 0.35
	env.fog_sky_affect = 0.25
	env.adjustment_enabled = true
	env.adjustment_contrast = 1.05
	env.adjustment_saturation = 1.08

	var we := WorldEnvironment.new()
	we.name = "WorldEnvironment"
	we.environment = env
	parent.add_child(we)

	var sun := DirectionalLight3D.new()
	sun.name = "Sun"
	sun.rotation_degrees = Vector3(-38.0, -52.0, 0.0)
	sun.light_color = Color(1.0, 0.94, 0.84)
	sun.light_energy = 1.6
	sun.shadow_enabled = true
	sun.directional_shadow_mode = DirectionalLight3D.SHADOW_PARALLEL_4_SPLITS
	sun.directional_shadow_max_distance = 300.0
	sun.directional_shadow_split_1 = 0.06
	sun.directional_shadow_split_2 = 0.18
	sun.directional_shadow_split_3 = 0.45
	sun.directional_shadow_blend_splits = true
	sun.shadow_blur = 1.6
	sun.shadow_bias = 0.04
	sun.shadow_normal_bias = 1.8
	sun.shadow_opacity = 0.92
	sun.light_angular_distance = 0.8
	parent.add_child(sun)

	# Soft fill from the opposite side so slopes and walls facing away from
	# the sun keep their colour instead of going black-blue.
	var fill := DirectionalLight3D.new()
	fill.name = "FillLight"
	fill.rotation_degrees = Vector3(-24.0, 128.0, 0.0)
	fill.light_color = Color(0.82, 0.88, 0.98)
	fill.light_energy = 0.32
	fill.shadow_enabled = false
	parent.add_child(fill)
	return {"env": we, "sun": sun, "sky": sky, "fill": fill}


# Graphics quality setting (Options dialog): Low / Medium / High. Medium is
# the normal look (the default); Low turns off glow, SSR and SSAO, shortens
# the sun shadows and renders 3D at 67 %; High raises the SSAO radius/intensity and SSR steps and
# lengthens the sun shadows.
static func apply_quality(nodes: Dictionary, quality: String) -> void:
	var q: String = quality if ["Low", "Medium", "High"].has(quality) else "Medium"
	var we: WorldEnvironment = nodes.get("env", null)
	var sun: DirectionalLight3D = nodes.get("sun", null)
	if we != null and we.environment != null:
		var env: Environment = we.environment
		env.glow_enabled = q != "Low"
		env.ssr_enabled = q != "Low"
		env.ssao_enabled = q != "Low"
		env.ssr_max_steps = 96 if q == "High" else 48
		if q == "High":
			env.ssao_radius = 1.9
			env.ssao_intensity = 2.4
	if sun != null:
		if q == "Low":
			sun.directional_shadow_mode = DirectionalLight3D.SHADOW_ORTHOGONAL
			sun.directional_shadow_max_distance = 140.0
		else:
			sun.directional_shadow_mode = DirectionalLight3D.SHADOW_PARALLEL_4_SPLITS
			sun.directional_shadow_max_distance = 450.0 if q == "High" else 300.0
	if we != null:
		var vp: Viewport = we.get_viewport()
		if vp != null:
			if q == "Low":
				vp.scaling_3d_mode = Viewport.SCALING_3D_MODE_BILINEAR
				vp.scaling_3d_scale = 0.67
			else:
				vp.scaling_3d_scale = 1.0
