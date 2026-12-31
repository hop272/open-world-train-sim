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
# The scene look (HDRI sky, sun and sky light with time of day, soft shadows,
# SSAO, SSR, volumetric fog, ACES tone mapping, colour grading) lives in
# res://core/world_look.gd. These two calls keep the same interface for the
# game entry and the proof scripts.
const WorldLook = preload("res://core/world_look.gd")


static func install(parent: Node3D) -> Dictionary:
	return WorldLook.install(parent, 12.0)


# Graphics quality setting (Options dialog): Low / Medium / High. Medium is
# the normal look (the default) with every look effect on at its cheap setting.
# Low is the cheap setting: no glow, SSR, SSAO, volumetric fog, planar
# reflection, motion blur or particles, and short hard shadows. It keeps the
# native 3D render scale.
# High raises the shadow distance and softness, SSAO, SSR steps, volumetric
# fog, planar reflection size and particle counts.
static func apply_quality(nodes: Dictionary, quality: String) -> void:
	WorldLook.apply_quality(nodes, quality)
