extends RefCounted
# WorldLook: the photo-look for the Open World scene.
#  * procedural PBR maps generated in code (albedo, normal, roughness/AO), no
#    downloaded assets: ballast, rail steel and rust, sleepers, platform and
#    building surfaces, roofs, asphalt, grass, rock, soil, foliage and ripples;
#  * world-space triplanar materials for the UV-less lineside/scenery meshes;
#  * HDRI panorama sky (float HDR, generated in code), sun and sky light that
#    follow the time of day;
#  * soft sun shadows, SSAO, SSR, volumetric fog, glow, ACES tone mapping and a
#    filmic colour grade;
#  * quality presets Low / Medium / High. Medium is the default look.
# The menu, HUD, cab and controls are not touched by this file.

const SURFACE_SHADER := "res://core/shaders/surface.gdshader"
const SOLID_SURFACE_SHADER := "res://core/shaders/surface_solid.gdshader"
const GROUND_SHADER := "res://core/shaders/ground.gdshader"
const BALLAST_SHADER := "res://core/shaders/ballast.gdshader"
const RAIL_SHADER := "res://core/shaders/rail.gdshader"
const FOLIAGE_SHADER := "res://core/shaders/foliage.gdshader"
const TREE_MESH := "res://core/tree_mesh.gd"
const WATER_SHADER := "res://core/shaders/water.gdshader"
const SLEEPER_SHADER := "res://core/shaders/sleeper.gdshader"
const TRAIN_SHADER := "res://core/shaders/train_surface.gdshader"
const SKY_SHADER := "res://core/shaders/sky.gdshader"

const TEX_SIZE := 128
const TEX_CHANNELS := 3
const MAPS_PER_MATERIAL := 3

static var _maps_cache := {}
static var _mats_registry: Array = []
static var _detail_on := true
static var _train_mats_cache := {}
static var _white: ImageTexture
static var _hdri_cache := {}
static var _grade_tex: ImageTexture
static var _puff_tex: ImageTexture
static var _puff_mesh: QuadMesh
static var _smoke_ramp: Gradient
static var _spray_ramp: Gradient
static var _last_quality := "Medium"
static var location_lat := 56.11965
static var location_lon := -3.9343
static var _shadows_low := false
static var _refl_off := false
static var _air_off := false


static func set_location(lat: float, lon: float) -> void:
	if absf(lat - location_lat) > 1e-6 or absf(lon - location_lon) > 1e-6:
		location_lat = lat
		location_lon = lon
		_hdri_cache.clear()


static func set_shadows_low(on: bool) -> void:
	_shadows_low = on


static func shadows_low() -> bool:
	return _shadows_low or OS.get_environment("OW_SHADOWS_LOW") == "1"


static func set_reflections_off(on: bool) -> void:
	_refl_off = on


static func reflections_off() -> bool:
	return _refl_off or OS.get_environment("OW_REFL_OFF") == "1"


# Volumetric light shafts and lamp beams (air layer).
static func set_air_off(on: bool) -> void:
	_air_off = on


static func air_off() -> bool:
	return _air_off or OS.get_environment("OW_AIR_OFF") == "1"


# ------------------------------------------------------------- texture specs --
static func _specs() -> Dictionary:
	return {
		# name: lo / hi albedo (sRGB), rlo / rhi roughness, nrm normal strength,
		# ao cavity amount, rmode "inv" or "h", pattern, layers [seed, freq, kind, oct, weight, invert]
		"ballast": {"lo": Color(0.21, 0.215, 0.215), "hi": Color(0.76, 0.765, 0.755), "rlo": 0.78, "rhi": 0.97, "nrm": 5.4, "ao": 0.55, "rmode": "inv", "pattern": "", "depth_mm": 30.0,
			"layers": [[101, 0.095, "cell", 1, 0.60, true], [102, 0.16, "simplex", 4, 0.28, false], [103, 0.05, "simplex", 3, 0.12, false]]},
		"sleeper": {"lo": Color(0.075, 0.065, 0.055), "hi": Color(0.25, 0.225, 0.195), "rlo": 0.72, "rhi": 0.95, "nrm": 3.2, "ao": 0.55, "rmode": "inv", "pattern": "wood", "depth_mm": 12.0,
			"layers": [[111, 0.12, "simplex", 4, 0.6, false], [112, 0.30, "simplex", 3, 0.4, false]]},
		"sleeper_concrete": {"lo": Color(0.25, 0.25, 0.24), "hi": Color(0.58, 0.57, 0.54), "rlo": 0.76, "rhi": 0.97, "nrm": 2.6, "ao": 0.5, "rmode": "inv", "pattern": "", "depth_mm": 8.0,
			"layers": [[231, 0.20, "cell", 1, 0.35, true], [232, 0.42, "simplex", 4, 0.45, false], [233, 0.09, "simplex", 3, 0.20, false]]},
		"train_paint": {"lo": Color(0.86, 0.86, 0.86), "hi": Color(1.0, 1.0, 1.0), "rlo": 0.20, "rhi": 0.38, "nrm": 0.35, "ao": 0.08, "rmode": "h", "pattern": "", "depth_mm": 0.0,
			"layers": [[241, 0.10, "cell", 1, 0.35, true], [242, 0.34, "simplex", 3, 0.65, false]]},
		"train_glass": {"lo": Color(0.80, 0.82, 0.84), "hi": Color(1.0, 1.0, 1.0), "rlo": 0.03, "rhi": 0.11, "nrm": 0.45, "ao": 0.05, "rmode": "inv", "pattern": "", "depth_mm": 0.0,
			"layers": [[251, 0.22, "simplex", 3, 0.6, false], [252, 0.55, "simplex", 2, 0.4, false]]},
		"steel": {"lo": Color(0.44, 0.45, 0.47), "hi": Color(0.86, 0.88, 0.90), "rlo": 0.06, "rhi": 0.30, "nrm": 1.4, "ao": 0.15, "rmode": "inv", "pattern": "", "depth_mm": 6.0,
			"layers": [[121, 0.22, "simplex", 3, 0.6, false], [122, 0.06, "simplex", 2, 0.4, false]]},
		"rust": {"lo": Color(0.12, 0.085, 0.06), "hi": Color(0.36, 0.25, 0.165), "rlo": 0.55, "rhi": 0.94, "nrm": 3.6, "ao": 0.5, "rmode": "inv", "pattern": "", "depth_mm": 10.0,
			"layers": [[131, 0.09, "simplex", 5, 0.55, false], [132, 0.24, "cell", 1, 0.25, true], [133, 0.2, "simplex", 3, 0.2, false]]},
		"concrete": {"lo": Color(0.74, 0.74, 0.72), "hi": Color(0.97, 0.96, 0.93), "rlo": 0.62, "rhi": 0.92, "nrm": 1.0, "ao": 0.22, "rmode": "inv", "pattern": "joint", "depth_mm": 14.0,
			"layers": [[141, 0.14, "simplex", 4, 0.6, false], [142, 0.35, "simplex", 3, 0.4, false]]},
		# Photo wall: red brick, one tile 1.20 m wide (5.5 bricks of 215 mm + joints).
		"wall": {"photo": "brick", "tile_m": 1.20, "lo": Color(0.50, 0.30, 0.22), "hi": Color(0.86, 0.56, 0.44), "rlo": 0.68, "rhi": 0.94, "nrm": 1.6, "ao": 0.40, "rmode": "inv", "pattern": "", "depth_mm": 6.0, "layers": []},
		# Photo wall: sandstone rubble, one tile 1.80 m (stones about 300 mm).
		"wall_b": {"photo": "stone", "tile_m": 1.80, "lo": Color(0.40, 0.36, 0.28), "hi": Color(0.80, 0.74, 0.60), "rlo": 0.72, "rhi": 0.96, "nrm": 2.0, "ao": 0.50, "rmode": "inv", "pattern": "", "depth_mm": 8.0, "layers": []},
		# Photo wall: painted render / harl, one tile 1.90 m.
		"wall_c": {"photo": "render", "tile_m": 1.90, "lo": Color(0.70, 0.70, 0.68), "hi": Color(0.95, 0.95, 0.93), "rlo": 0.70, "rhi": 0.92, "nrm": 0.9, "ao": 0.22, "rmode": "inv", "pattern": "", "depth_mm": 3.0, "layers": []},
		# Photo roof: slate, one tile 2.40 m (8 slates of 300 mm).
		"roof": {"photo": "slate", "tile_m": 2.40, "lo": Color(0.20, 0.23, 0.25), "hi": Color(0.44, 0.48, 0.50), "rlo": 0.30, "rhi": 0.80, "nrm": 1.8, "ao": 0.45, "rmode": "h", "pattern": "", "depth_mm": 6.0, "layers": []},
		# Photo roof: clay tile, one tile 3.00 m (12 tiles of 250 mm).
		"roof_b": {"photo": "tile", "tile_m": 3.00, "lo": Color(0.62, 0.34, 0.24), "hi": Color(0.82, 0.52, 0.38), "rlo": 0.42, "rhi": 0.82, "nrm": 1.4, "ao": 0.35, "rmode": "h", "pattern": "", "depth_mm": 4.0, "layers": []},
		# Photo asphalt, one tile 2.00 m.
		"asphalt": {"photo": "asphalt", "tile_m": 2.00, "lo": Color(0.36, 0.36, 0.38), "hi": Color(0.74, 0.74, 0.76), "rlo": 0.66, "rhi": 0.92, "nrm": 1.5, "ao": 0.35, "rmode": "inv", "pattern": "", "depth_mm": 4.0, "layers": []},
		"grass": {"photo": "grass", "lo": Color(0.09, 0.105, 0.067), "hi": Color(0.295, 0.305, 0.205), "rlo": 0.84, "rhi": 0.97, "nrm": 3.0, "ao": 0.5, "rmode": "inv", "pattern": "", "depth_mm": 8.0,
			"layers": [[181, 0.16, "simplex", 4, 0.5, false], [182, 0.5, "simplex", 2, 0.3, false], [183, 0.045, "simplex", 3, 0.2, false]]},
		"meadow": {"photo": "meadow", "lo": Color(0.11, 0.15, 0.055), "hi": Color(0.36, 0.41, 0.17), "rlo": 0.86, "rhi": 0.97, "nrm": 2.6, "ao": 0.48, "rmode": "inv", "pattern": "", "depth_mm": 8.0,
			"layers": [[185, 0.18, "simplex", 4, 0.5, false], [186, 0.42, "simplex", 2, 0.32, false], [187, 0.06, "cell", 1, 0.2, true]]},
		"gravel": {"photo": "gravel", "lo": Color(0.34, 0.32, 0.28), "hi": Color(0.68, 0.64, 0.56), "rlo": 0.80, "rhi": 0.96, "nrm": 3.4, "ao": 0.5, "rmode": "inv", "pattern": "cell", "depth_mm": 16.0,
			"layers": [[205, 0.14, "cell", 1, 0.55, true], [206, 0.30, "simplex", 3, 0.4, false], [207, 0.04, "simplex", 4, 0.2, false]]},
		"rock": {"photo": "rock", "lo": Color(0.18, 0.18, 0.175), "hi": Color(0.60, 0.59, 0.56), "rlo": 0.72, "rhi": 0.95, "nrm": 4.2, "ao": 0.55, "rmode": "inv", "pattern": "strata", "depth_mm": 24.0,
			"layers": [[191, 0.10, "simplex", 4, 0.55, false], [192, 0.26, "cell", 1, 0.25, true], [193, 0.05, "simplex", 3, 0.20, false]]},
		"soil": {"photo": "soil", "lo": Color(0.16, 0.12, 0.08), "hi": Color(0.52, 0.42, 0.29), "rlo": 0.86, "rhi": 0.98, "nrm": 2.6, "ao": 0.45, "rmode": "inv", "pattern": "", "depth_mm": 10.0,
			"layers": [[201, 0.14, "simplex", 4, 0.55, false], [202, 0.32, "simplex", 3, 0.45, false]]},
		"leaf": {"lo": Color(0.17, 0.25, 0.12), "hi": Color(0.50, 0.62, 0.32), "rlo": 0.62, "rhi": 0.92, "nrm": 3.0, "ao": 0.45, "rmode": "inv", "pattern": "", "depth_mm": 4.0,
			"layers": [[211, 0.16, "cell", 1, 0.5, true], [212, 0.3, "simplex", 4, 0.35, false], [213, 0.07, "simplex", 3, 0.15, false]]},
		"ripple": {"lo": Color(0.1, 0.1, 0.1), "hi": Color(0.9, 0.9, 0.9), "rlo": 0.04, "rhi": 0.30, "nrm": 0.65, "ao": 0.1, "rmode": "inv", "pattern": "", "depth_mm": 0.0,
			"layers": [[221, 0.055, "simplex", 4, 0.6, false], [222, 0.13, "simplex", 3, 0.4, false]]},
	}


static func detail_on() -> bool:
	return _detail_on and OS.get_environment("OW_SURF_LITE") != "1"


static func set_surface_detail(on: bool) -> void:
	_detail_on = on
	var v: float = 1.0 if detail_on() else 0.0
	for m in _mats_registry:
		if is_instance_valid(m):
			(m as ShaderMaterial).set_shader_parameter("surface_detail", v)


static func texture_report() -> Dictionary:
	var sp: Dictionary = _specs()
	var n: int = sp.size()
	var one: int = TEX_SIZE * TEX_SIZE * TEX_CHANNELS
	var total: int = n * MAPS_PER_MATERIAL * one
	return {"size": TEX_SIZE, "maps_per_material": MAPS_PER_MATERIAL, "channels": TEX_CHANNELS,
		"materials": n, "single_map_bytes": one, "atlas_bytes": total, "tools": sp}


static func material_report() -> Array:
	var out: Array = []
	var sp: Dictionary = _specs()
	for key in sp.keys():
		var s: Dictionary = sp[key]
		out.append({"name": str(key), "rough_min": float(s["rlo"]), "rough_max": float(s["rhi"]),
			"normal_strength": float(s["nrm"]), "ao": float(s["ao"]), "depth_mm": float(s.get("depth_mm", 0.0)),
			"texture": "%dx%d x3" % [TEX_SIZE, TEX_SIZE], "format": "albedo RGB + normal RGB + rough/AO/height RGB"})
	return out


static func white_tex() -> ImageTexture:
	if _white == null:
		var img := Image.create(4, 4, false, Image.FORMAT_RGB8)
		img.fill(Color(1, 1, 1))
		_white = ImageTexture.create_from_image(img)
	return _white


static func _maps() -> Dictionary:
	if not _maps_cache.is_empty():
		return _maps_cache
	var specs: Dictionary = _specs()
	for key in specs.keys():
		_maps_cache[key] = _gen_maps(key, specs[key])
	return _maps_cache


# Photo PBR maps (CC0, ambientCG; see THIRD_PARTY_NOTICES.md): albedo, OpenGL
# normal and roughness JPGs in assets/openworld/textures. The material spec
# gives the real width of one tile in metres so bricks and slates keep their
# true size (brick 215 mm long, slate 300 mm, storey 2.8 m).
# Read the pixels of a texture from the imported resource (inside the .pck in an
# exported build) or, if that is missing, from the source JPG on disk.
static func _tex_image(res_path: String) -> Image:
	if ResourceLoader.exists(res_path):
		var res = ResourceLoader.load(res_path)
		if res is Texture2D:
			var img: Image = (res as Texture2D).get_image()
			if img != null:
				if img.is_compressed():
					img.decompress()
				if img.get_format() != Image.FORMAT_RGB8:
					img.convert(Image.FORMAT_RGB8)
				return img
	var path: String = ProjectSettings.globalize_path(res_path)
	if FileAccess.file_exists(path):
		var raw := Image.new()
		if raw.load(path) == OK:
			return raw
	return null


static func _photo_maps(base: String, remap_sp: Dictionary = {}) -> Dictionary:
	var dir := "res://assets/openworld/textures/"
	var out := {}
	for pair in [["alb", "_color.jpg"], ["nrm", "_normal.jpg"], ["rgh", "_rough.jpg"]]:
		var img: Image = _tex_image(dir + base + str(pair[1]))
		if img == null:
			return {}
		var tex_img := img
		if pair[0] == "rgh" and not remap_sp.is_empty():
			tex_img = _dry_photo_rough(img, remap_sp)
		tex_img.generate_mipmaps()
		out[pair[0]] = ImageTexture.create_from_image(tex_img)
	return out


# Photo roughness scans are not dry-ground roughness: for example the meadow
# scan averages 0.29 and its dark spots reach 0.01, so fields read as wet gloss.
# Build the ground map channels the shader expects from the scan:
#   r = roughness mapped into the dry [rlo, rhi] range from the material spec,
#   g = occlusion from the scan value (1.0 is fully open),
#   b = scan value kept as the cavity/height stand-in.
static func _dry_photo_rough(img: Image, sp: Dictionary) -> Image:
	var rlo := float(sp.get("rlo", 0.84))
	var rhi := float(sp.get("rhi", 0.97))
	var ao_amt := float(sp.get("ao", 0.5))
	var lut_r := PackedByteArray()
	var lut_g := PackedByteArray()
	lut_r.resize(256)
	lut_g.resize(256)
	for v in range(256):
		var raw: float = float(v) / 255.0
		lut_r[v] = int(round(clampf(lerpf(rlo, rhi, raw), 0.0, 1.0) * 255.0))
		lut_g[v] = int(round(clampf(1.0 - ao_amt * (1.0 - raw), 0.0, 1.0) * 255.0))
	var src := img.duplicate() as Image
	src.convert(Image.FORMAT_L8)
	var data: PackedByteArray = src.get_data()
	var n: int = data.size()
	var out := PackedByteArray()
	out.resize(n * 3)
	for i in range(n):
		var v: int = data[i]
		out[i * 3] = lut_r[v]
		out[i * 3 + 1] = lut_g[v]
		out[i * 3 + 2] = v
	var rgh := Image.create_from_data(src.get_width(), src.get_height(), false, Image.FORMAT_RGB8, out)
	rgh.generate_mipmaps()
	return rgh


static func _gen_maps(key: String, sp: Dictionary) -> Dictionary:
	if sp.has("photo"):
		var remap: Dictionary = sp if key in ["grass", "meadow", "soil", "rock", "gravel"] else {}
		var pm: Dictionary = _photo_maps(str(sp["photo"]), remap)
		if not pm.is_empty():
			return pm
	var size := TEX_SIZE
	var layers: Array = sp["layers"]
	if layers.is_empty():
		# No photo maps and no procedural layers: use one plain noise layer so
		# the maps are never built from an empty sum (which would give black).
		layers = [[7, 0.12, "simplex", 4, 1.0, false]]
	var h := PackedFloat32Array()
	h.resize(size * size)
	var wsum := 0.0
	for L in layers:
		var wt := float(L[4])
		wsum += wt
		var n := FastNoiseLite.new()
		n.seed = int(L[0])
		n.frequency = float(L[1])
		var kind := str(L[2])
		n.fractal_octaves = int(L[3])
		if kind == "cell":
			n.noise_type = FastNoiseLite.TYPE_CELLULAR
			n.cellular_return_type = FastNoiseLite.RETURN_DISTANCE
			n.fractal_type = FastNoiseLite.FRACTAL_NONE
		else:
			n.noise_type = FastNoiseLite.TYPE_SIMPLEX_SMOOTH
			n.fractal_type = FastNoiseLite.FRACTAL_FBM
		# Tileable map: blend the four quadrants of a 2S x 2S noise sample.
		var ss: int = size * 2
		var im: Image = n.get_image(ss, ss)
		if im == null:
			continue
		if im.get_format() != Image.FORMAT_L8:
			im.convert(Image.FORMAT_L8)
		var vals: PackedByteArray = im.get_data()
		var inv: bool = bool(L[5])
		for y in range(size):
			var fy: float = float(y) / float(size)
			for x in range(size):
				var fx: float = float(x) / float(size)
				var a00: float = float(vals[y * ss + x])
				var a10: float = float(vals[y * ss + x + size])
				var a01: float = float(vals[(y + size) * ss + x])
				var a11: float = float(vals[(y + size) * ss + x + size])
				var v: float = (a00 * (1.0 - fx) * (1.0 - fy) + a10 * fx * (1.0 - fy) + a01 * (1.0 - fx) * fy + a11 * fx * fy) / 255.0
				if inv:
					v = 1.0 - v
				h[y * size + x] += v * wt
	if wsum <= 0.0:
		wsum = 1.0
	for i in range(size * size):
		h[i] /= wsum
	var pat := str(sp.get("pattern", ""))
	if pat != "":
		var h2 := h.duplicate()
		for y in range(size):
			for x in range(size):
				var idx := y * size + x
				if pat == "wood":
					var sx: int = int(fposmod(float(x) * 0.16, float(size)))
					var sy: int = int(fposmod(float(y) * 2.6, float(size)))
					h[idx] = 0.72 * h2[sy * size + sx] + 0.28 * h2[idx]
				elif pat == "brick":
					var row: int = y / 14
					var off: int = 16 if (row % 2) == 1 else 0
					var xx: int = (x + off) % 32
					var yy: int = y % 14
					var edge: float = 1.0
					if xx < 2 or yy < 2:
						edge = 0.58
					else:
						edge = 0.86 + 0.28 * float(((row * 37 + ((x + off) / 32) * 17) % 7)) / 7.0
					h[idx] = h2[idx] * edge
				elif pat == "tile":
					var row2: int = y / 16
					var off2: int = 11 if (row2 % 2) == 1 else 0
					var xx2: int = (x + off2) % 22
					var yy2: int = y % 16
					var edge2: float = 1.0
					if xx2 < 2 or yy2 < 2:
						edge2 = 0.55
					else:
						edge2 = 0.86 + 0.28 * float(((row2 * 13 + ((x + off2) / 22) * 7) % 5)) / 5.0
					h[idx] = h2[idx] * edge2
				elif pat == "joint":
					var xx3: int = x % 48
					var yy3: int = y % 48
					if xx3 < 2 or yy3 < 2:
						h[idx] = h2[idx] * 0.62
					else:
						h[idx] = h2[idx] * (0.90 + 0.16 * float((((x + 48) / 48) * 5 + ((y + 48) / 48) * 11) % 4) / 4.0)
				elif pat == "strata":
					var sy2: int = int(fposmod(float(y) * 3.0, float(size)))
					h[idx] = 0.62 * h2[sy2 * size + x] + 0.38 * h2[idx]

	var lo: Color = sp["lo"]
	var hi: Color = sp["hi"]
	var rlo := float(sp["rlo"])
	var rhi := float(sp["rhi"])
	var nstr := float(sp["nrm"])
	var ao_amt := float(sp["ao"])
	var rmode := str(sp.get("rmode", "inv"))
	var alb := PackedByteArray()
	alb.resize(size * size * 3)
	var nrm := PackedByteArray()
	nrm.resize(size * size * 3)
	var rgh := PackedByteArray()
	rgh.resize(size * size * 3)
	for y in range(size):
		var yu: int = posmod(y - 1, size)
		var yd: int = (y + 1) % size
		for x in range(size):
			var xl: int = posmod(x - 1, size)
			var xr: int = (x + 1) % size
			var i: int = y * size + x
			var hv: float = clampf((h[i] - 0.15) / 0.70, 0.0, 1.0)
			var c: Color = lo.lerp(hi, hv)
			alb[i * 3] = int(round(clampf(c.r, 0.0, 1.0) * 255.0))
			alb[i * 3 + 1] = int(round(clampf(c.g, 0.0, 1.0) * 255.0))
			alb[i * 3 + 2] = int(round(clampf(c.b, 0.0, 1.0) * 255.0))
			var dx: float = (h[y * size + xl] - h[y * size + xr]) * nstr
			var dy: float = (h[yu * size + x] - h[yd * size + x]) * nstr
			var l: float = sqrt(dx * dx + dy * dy + 1.0)
			nrm[i * 3] = int(round((dx / l * 0.5 + 0.5) * 255.0))
			nrm[i * 3 + 1] = int(round((dy / l * 0.5 + 0.5) * 255.0))
			nrm[i * 3 + 2] = int(round((1.0 / l * 0.5 + 0.5) * 255.0))
			var rt: float = clampf(h[i] if rmode == "h" else 1.0 - h[i], 0.0, 1.0)
			var rv: float = lerpf(rlo, rhi, rt)
			var aov: float = 1.0 - ao_amt * (1.0 - h[i])
			rgh[i * 3] = int(round(clampf(rv, 0.0, 1.0) * 255.0))
			rgh[i * 3 + 1] = int(round(clampf(aov, 0.0, 1.0) * 255.0))
			rgh[i * 3 + 2] = int(round(clampf(h[i], 0.0, 1.0) * 255.0))
	var out := {}
	for pair in [["alb", alb], ["nrm", nrm], ["rgh", rgh]]:
		var img: Image = Image.create_from_data(size, size, false, Image.FORMAT_RGB8, pair[1])
		img.generate_mipmaps()
		out[pair[0]] = ImageTexture.create_from_image(img)
	return out


# ------------------------------------------------------------ material build --
static func _surf(mp: Dictionary, opts: Dictionary = {}) -> ShaderMaterial:
	var sm := ShaderMaterial.new()
	sm.shader = load(SOLID_SURFACE_SHADER if bool(opts.get("solid", false)) else SURFACE_SHADER)
	sm.set_shader_parameter("surface_detail", detail_on())
	_mats_registry.append(sm)
	sm.set_shader_parameter("albedo_tex", mp["alb"])
	sm.set_shader_parameter("normal_tex", mp["nrm"])
	sm.set_shader_parameter("rough_tex", mp["rgh"])
	sm.set_shader_parameter("refl_tex", white_tex())
	sm.set_shader_parameter("refl_matrix", Projection.IDENTITY)
	if bool(opts.get("roof", false)):
		var rm: Dictionary = _maps()["roof"]
		sm.set_shader_parameter("roof_albedo_tex", rm["alb"])
		sm.set_shader_parameter("roof_normal_tex", rm["nrm"])
		sm.set_shader_parameter("roof_rough_tex", rm["rgh"])
		var rm2: Dictionary = _maps()["roof_b"]
		sm.set_shader_parameter("roof2_albedo_tex", rm2["alb"])
		sm.set_shader_parameter("roof2_normal_tex", rm2["nrm"])
		sm.set_shader_parameter("roof2_rough_tex", rm2["rgh"])
		sm.set_shader_parameter("roof_mode", true)
	if bool(opts.get("wall_sets", false)):
		var wb: Dictionary = _maps()["wall_b"]
		sm.set_shader_parameter("wall_b_alb", wb["alb"])
		sm.set_shader_parameter("wall_b_nrm", wb["nrm"])
		sm.set_shader_parameter("wall_b_rgh", wb["rgh"])
		var wc: Dictionary = _maps()["wall_c"]
		sm.set_shader_parameter("wall_c_alb", wc["alb"])
		sm.set_shader_parameter("wall_c_nrm", wc["nrm"])
		sm.set_shader_parameter("wall_c_rgh", wc["rgh"])
	for k in opts.keys():
		if k == "roof" or k == "wall_sets" or k == "solid":
			continue
		sm.set_shader_parameter(k, opts[k])
	return sm


# Dress the whole world (every loaded tile and every tile that loads later).
# Returns material groups for the runtime FX (planar reflection, wetness).
static func dress_world(w) -> Dictionary:
	if w == null or not w.has_method("set_material"):
		return {}
	# Instanced trees: procedural broadleaf and conifer prototypes (meshes, leaf
	# and bark textures, tree shader) handed to the world once. Built first so
	# the trees keep their own materials even when OW_LOOK_NOMATS skips the rest.
	var tree_mats: Array = _build_trees(w)
	if OS.get_environment("OW_LOOK_NOMATS") == "1":
		return {}
	_mats_registry.clear()
	var mp: Dictionary = _maps()
	var out := {"refl": [], "wet": [], "foliage": [], "water": null, "ground": null, "sss": [], "shadowless": []}

	var gm := ShaderMaterial.new()
	gm.shader = load(GROUND_SHADER)
	for lname in ["grass", "meadow", "soil", "rock", "gravel"]:
		gm.set_shader_parameter(lname + "_alb", mp[lname]["alb"])
		gm.set_shader_parameter(lname + "_nrm", mp[lname]["nrm"])
		gm.set_shader_parameter(lname + "_rgh", mp[lname]["rgh"])
	gm.set_shader_parameter("refl_tex", white_tex())
	gm.set_shader_parameter("refl_matrix", Projection.IDENTITY)
	gm.set_shader_parameter("refl_strength", 0.0)
	gm.set_shader_parameter("refl_gain", 1.25)
	gm.set_shader_parameter("surface_detail", detail_on())
	gm.set_shader_parameter("sss_strength", 0.40)
	gm.set_shader_parameter("tint", Color(0.97, 1.0, 0.93))
	_mats_registry.append(gm)
	w.set_material("ground", gm)
	out["ground"] = gm
	out["sss"].append({"mat": gm, "med": 0.40, "high": 0.52})
	out["refl"].append({"mat": gm, "kind": "ground"})
	out["wet"].append({"mat": gm, "wet": 1.0})

	var bm := ShaderMaterial.new()
	bm.shader = load(BALLAST_SHADER)
	bm.set_shader_parameter("albedo_tex", mp["ballast"]["alb"])
	bm.set_shader_parameter("normal_tex", mp["ballast"]["nrm"])
	bm.set_shader_parameter("rough_tex", mp["ballast"]["rgh"])
	bm.set_shader_parameter("refl_tex", white_tex())
	bm.set_shader_parameter("refl_matrix", Projection.IDENTITY)
	bm.set_shader_parameter("normal_strength", 1.0)
	bm.set_shader_parameter("surface_detail", detail_on())
	bm.set_shader_parameter("sleeper_spacing_m", 0.65)
	bm.set_shader_parameter("sleeper_start_m", 0.30)
	bm.set_shader_parameter("sleeper_ao_strength", 0.46)
	_mats_registry.append(bm)
	w.set_material("ballast", bm)
	out["wet"].append({"mat": bm, "wet": 0.5})
	out["refl"].append({"mat": bm, "kind": "surface"})

	var rm := ShaderMaterial.new()
	rm.shader = load(RAIL_SHADER)
	rm.set_shader_parameter("steel_albedo", mp["steel"]["alb"])
	rm.set_shader_parameter("steel_normal", mp["steel"]["nrm"])
	rm.set_shader_parameter("steel_rough", mp["steel"]["rgh"])
	rm.set_shader_parameter("rust_albedo", mp["rust"]["alb"])
	rm.set_shader_parameter("rust_normal", mp["rust"]["nrm"])
	rm.set_shader_parameter("rust_rough", mp["rust"]["rgh"])
	rm.set_shader_parameter("refl_tex", white_tex())
	rm.set_shader_parameter("refl_matrix", Projection.IDENTITY)
	w.set_material("rail", rm)
	out["rail"] = rm
	out["refl"].append({"mat": rm, "kind": "rail"})

	var surf_defs := {
		"road": ["asphalt", {"tex_scale": 0.5, "use_vertex_color": true, "rough_scale": 0.95, "puddle_amount": 0.75, "normal_strength": 0.9, "specular": 0.32}],
		"ramp": ["asphalt", {"tex_scale": 0.5, "use_vertex_color": true, "rough_scale": 0.95, "puddle_amount": 0.6, "normal_strength": 0.9, "specular": 0.32}],
		"deck": ["asphalt", {"tex_scale": 0.5, "use_vertex_color": true, "puddle_amount": 0.5, "normal_strength": 0.9, "specular": 0.32}],
		"platform": ["concrete", {"tex_scale": 0.42, "use_vertex_color": true, "rough_scale": 1.0, "puddle_amount": 0.55, "normal_strength": 0.8}],
		"safety": ["concrete", {"tex_scale": 1.1, "use_vertex_color": true, "puddle_amount": 0.35, "normal_strength": 0.6}],
		"board": ["concrete", {"tex_scale": 1.4, "use_vertex_color": true, "rough_scale": 0.7, "normal_strength": 0.4, "ao_strength": 0.4}],
		"bridge": ["concrete", {"tex_scale": 0.45, "use_vertex_color": true, "normal_strength": 0.9}],
		"subway": ["concrete", {"tex_scale": 0.45, "use_vertex_color": true, "normal_strength": 0.9}],
		"sc_building": ["wall", {"roof": true, "wall_sets": true, "solid": true, "tex_scale": 0.8333, "tex_scale_b": 0.5556, "tex_scale_c": 0.5263,
			"roof_scale": 0.4167, "roof_scale_b": 0.3333, "use_vertex_color": true, "normal_strength": 0.9, "rough_scale": 1.0,
			"ao_strength": 0.8, "puddle_amount": 0.0}],
		"sc_signal": ["steel", {"tex_scale": 1.0, "use_vertex_color": true, "metallic": 0.55, "rough_scale": 0.9, "rough_min": 0.25, "normal_strength": 0.5, "ao_strength": 0.5, "specular": 0.5, "emissive_lights": 2.4}],
		"sc_barrier": ["wall_b", {"tex_scale": 0.5556, "use_vertex_color": true, "normal_strength": 0.9, "emissive_lights": 1.4}],
		"sc_structure": ["concrete", {"tex_scale": 0.4, "use_vertex_color": true, "normal_strength": 0.9}],
		"sc_road": ["asphalt", {"tex_scale": 0.5, "use_vertex_color": true, "puddle_amount": 0.0, "normal_strength": 0.0, "ao_strength": 0.25, "rough_scale": 1.0, "rough_min": 0.88, "specular": 0.18}],
	}
	for key in surf_defs.keys():
		var d: Array = surf_defs[key]
		var ud: Dictionary = d[1]
		var sm := _surf(mp[str(d[0])], ud)
		w.set_material(str(key), sm)
		if ud.has("puddle_amount"):
			out["refl"].append({"mat": sm, "kind": "surface"})
			out["wet"].append({"mat": sm, "wet": 1.0})

	# Tunnel lining: plain unshaded dark vertex-colour material, so no sun or
	# ambient light leaks into the bore. The geometry carries the dark tones.
	var tun_mat := StandardMaterial3D.new()
	tun_mat.shading_mode = BaseMaterial3D.SHADING_MODE_UNSHADED
	tun_mat.vertex_color_use_as_albedo = true
	tun_mat.cull_mode = BaseMaterial3D.CULL_DISABLED
	tun_mat.albedo_color = Color(1.0, 1.0, 1.0)
	w.set_material("sc_tunnel", tun_mat)

	var slp := ShaderMaterial.new()
	slp.shader = load(SLEEPER_SHADER)
	slp.set_shader_parameter("timber_albedo", mp["sleeper"]["alb"])
	slp.set_shader_parameter("timber_normal", mp["sleeper"]["nrm"])
	slp.set_shader_parameter("timber_rough", mp["sleeper"]["rgh"])
	slp.set_shader_parameter("concrete_albedo", mp["sleeper_concrete"]["alb"])
	slp.set_shader_parameter("concrete_normal", mp["sleeper_concrete"]["nrm"])
	slp.set_shader_parameter("concrete_rough", mp["sleeper_concrete"]["rgh"])
	slp.set_shader_parameter("normal_strength", 1.0)
	slp.set_shader_parameter("surface_detail", detail_on())
	_mats_registry.append(slp)
	w.set_material("sleeper", slp)
	out["wet"].append({"mat": slp, "wet": 0.6})
	# Base plates, clips and track fastenings: dark, slightly rusty, not bright steel.
	w.set_material("steel", _surf(mp["rust"], {"tex_scale": 2.4, "use_vertex_color": false, "metallic": 0.15, "rough_scale": 1.0, "rough_min": 0.58, "normal_strength": 0.9, "specular": 0.30, "tint": Color(0.60, 0.52, 0.46)}))
	w.set_material("buffer", _surf(mp["steel"], {"tex_scale": 1.2, "use_vertex_color": false, "metallic": 0.35, "rough_scale": 1.0, "normal_strength": 0.6, "tint": Color(0.95, 0.16, 0.11)}))

	var fm := ShaderMaterial.new()
	fm.shader = load(FOLIAGE_SHADER)
	fm.set_shader_parameter("albedo_tex", mp["leaf"]["alb"])
	fm.set_shader_parameter("normal_tex", mp["leaf"]["nrm"])
	fm.set_shader_parameter("rough_tex", mp["leaf"]["rgh"])
	fm.set_shader_parameter("refl_tex", white_tex())
	fm.set_shader_parameter("refl_matrix", Projection.IDENTITY)
	fm.set_shader_parameter("backlight_strength", 0.45)
	fm.set_shader_parameter("tex_scale", 0.55)
	# sc_bush keeps the opaque leaf-clump shader (hedges, scrub, bushes). Trees are
	# instanced prototypes with their own alpha-tested tree shader (see _build_trees).
	w.set_material("sc_bush", fm)
	out["foliage"].append(fm)
	for tm in tree_mats:
		out["foliage"].append(tm)

	var wm := ShaderMaterial.new()
	wm.shader = load(WATER_SHADER)
	wm.set_shader_parameter("ripple_normal", mp["ripple"]["nrm"])
	wm.set_shader_parameter("ripple_rough", mp["ripple"]["rgh"])
	wm.set_shader_parameter("refl_tex", white_tex())
	wm.set_shader_parameter("refl_matrix", Projection.IDENTITY)
	wm.set_shader_parameter("refl_strength", 0.0)
	wm.set_shader_parameter("refl_gain", 0.5)
	wm.set_shader_parameter("sss_strength", 0.38)
	w.set_material("sc_water", wm)
	out["water"] = wm
	out["sss"].append({"mat": wm, "med": 0.38, "high": 0.50})
	out["refl"].append({"mat": wm, "kind": "water"})
	return out


# Build the shared tree prototypes and hand them to the world. Returns the tree
# leaf materials so the quality presets can tune their backlight.
static func _build_trees(w) -> Array:
	if not w.has_method("set_tree_meshes"):
		return []
	var tb = load(TREE_MESH)
	if tb == null:
		return []
	var res: Dictionary = tb.build()
	if res.is_empty():
		return []
	w.set_tree_meshes([res["broadleaf"], res["conifer"]])
	if w.has_method("set_bush_meshes"):
		w.set_bush_meshes(res["bushes"])
	if w.has_method("set_grass_meshes"):
		w.set_grass_meshes(res["grass"])
	return res["mats"]


# --------------------------------------------------------------- sky + time --
# Real solar position from the route latitude/longitude and local clock time.
# Equinox declination: sunrise near 06:00, sunset near 18:15 at Scottish
# latitudes, noon sun about 34 degrees high. World axes: +X east, -Z north.
static func _solar(hour: float) -> Dictionary:
	hour = fposmod(hour, 24.0)
	var lat: float = deg_to_rad(location_lat)
	var dec: float = deg_to_rad(-0.4)
	var solar_h: float = hour + location_lon / 15.0
	var H: float = deg_to_rad((solar_h - 12.0) * 15.0)
	var east: float = -cos(dec) * sin(H)
	var north: float = sin(dec) * cos(lat) - cos(dec) * cos(H) * sin(lat)
	var up: float = sin(dec) * sin(lat) + cos(dec) * cos(H) * cos(lat)
	var ln: float = sqrt(east * east + north * north + up * up)
	if ln < 1e-9:
		ln = 1.0
	east /= ln
	north /= ln
	up /= ln
	var az: float = rad_to_deg(atan2(east, north))
	if az < 0.0:
		az += 360.0
	var el: float = rad_to_deg(asin(clampf(up, -1.0, 1.0)))
	return {"dir": Vector3(east, up, -north), "az_deg": az, "el_deg": el}


static func _sun_dir(hour: float) -> Vector3:
	return _solar(hour)["dir"]


static func state(hour: float, weather = null) -> Dictionary:
	hour = fposmod(hour, 24.0)
	var sol: Dictionary = _solar(hour)
	var d: Vector3 = sol["dir"]
	var s: float = clampf(d.y, -1.0, 1.0)
	var day: float = smoothstep(-0.10, 0.24, s)
	var night: float = 1.0 - smoothstep(-0.14, 0.06, s)
	var zen: Color = Color(0.004, 0.008, 0.022).lerp(Color(0.10, 0.14, 0.36), smoothstep(-0.20, 0.02, s)).lerp(Color(0.13, 0.31, 0.72), smoothstep(0.06, 0.50, s))
	var hor: Color = Color(0.015, 0.025, 0.055).lerp(Color(0.95, 0.50, 0.26), smoothstep(-0.16, 0.02, s)).lerp(Color(0.62, 0.74, 0.88), smoothstep(0.10, 0.50, s))
	var sun_col: Color = Color(0.55, 0.65, 0.95).lerp(Color(1.0, 0.52, 0.26), smoothstep(-0.04, 0.16, s)).lerp(Color(1.0, 0.95, 0.86), smoothstep(0.16, 0.55, s))
	var sun_energy: float = 0.04 + 2.05 * smoothstep(-0.05, 0.35, s)
	var fog_col: Color = hor.lerp(zen, 0.30)
	var morning: float = exp(-pow((hour - 7.0) / 1.6, 2.0)) + 0.55 * exp(-pow((hour - 19.0) / 1.8, 2.0))
	var fog_density: float = 0.00004 + 0.00008 * morning + 0.00004 * (1.0 - day)
	var ambient_col: Color = (hor.lerp(zen, 0.25) as Color).lerp(Color(0.60, 0.64, 0.70), 0.50)
	var ambient_energy: float = lerpf(0.085, 0.74, day)
	var fill_energy: float = lerpf(0.018, 0.14, day)
	var exposure: float = lerpf(1.55, 0.82, day)
	var cloud_cover := 0.40
	if weather is Dictionary and not (weather as Dictionary).is_empty():
		var w: Dictionary = weather
		var cloud: float = clampf(float(w.get("cloud", 0.0)), 0.0, 1.0)
		var overcast: float = pow(cloud, 1.2)
		var rain: float = clampf(float(w.get("rain_intensity", 0.0)), 0.0, 1.0)
		var snow: float = clampf(float(w.get("snow_intensity", 0.0)), 0.0, 1.0)
		var fog: float = clampf(float(w.get("fog", 0.0)), 0.0, 1.0)
		var storm: float = 1.0 if str(w.get("kind", "")) == "Thunder" else 0.0
		# Overcast and rain flatten the light instead of blacking the scene out:
		# a wet day still reads clearly, with soft shadows and a pale grey sky.
		var light: float = clampf(1.0 - 0.55 * pow(cloud, 1.5), 0.14, 1.0)
		light *= 1.0 - 0.16 * rain
		light *= 1.0 - 0.22 * storm
		light *= 1.0 - 0.38 * fog
		light = maxf(light, 0.08)
		var day_sky_scale: float = 0.12 + 0.88 * day
		var over_zen: Color = Color(0.30, 0.34, 0.42) * (day_sky_scale * 0.78)
		var over_hor: Color = Color(0.54, 0.59, 0.66) * (day_sky_scale * 0.78)
		var rain_zen: Color = Color(0.24, 0.28, 0.35) * (day_sky_scale * 0.88)
		var rain_hor: Color = Color(0.44, 0.48, 0.55) * (day_sky_scale * 0.86)
		var fog_zen: Color = Color(0.52, 0.55, 0.59) * day_sky_scale
		var fog_hor: Color = Color(0.68, 0.71, 0.75) * day_sky_scale
		var snow_zen: Color = Color(0.46, 0.51, 0.60) * day_sky_scale
		var snow_hor: Color = Color(0.72, 0.77, 0.85) * day_sky_scale
		zen = zen.lerp(over_zen, overcast * 0.88)
		hor = hor.lerp(over_hor, overcast * 0.82)
		hor = hor.lerp(rain_hor, rain * 0.78 + storm * 0.25)
		zen = zen.lerp(rain_zen, rain * 0.8 + storm * 0.25)
		hor = hor.lerp(fog_hor, fog * 0.9)
		zen = zen.lerp(fog_zen, fog * 0.9)
		hor = hor.lerp(snow_hor, snow * 0.55)
		zen = zen.lerp(snow_zen, snow * 0.5)
		var grey := Color(0.60, 0.69, 0.83)
		var cloud_tint: float = clampf(overcast * 0.62 + rain * 0.22 + fog * 0.35 + snow * 0.35, 0.0, 0.9)
		sun_col = sun_col.lerp(grey, cloud_tint)
		sun_energy *= light
		var vis: float = clampf(float(w.get("visibility_m", 40000.0)), 40.0, 40000.0)
		var vis_density: float = 1.55 / vis
		fog_density = maxf(fog_density, vis_density) * (1.0 + 0.25 * rain + 0.15 * snow)
		fog_col = hor.lerp(Color(0.86, 0.89, 0.93) * maxf(day_sky_scale, 0.13), fog * 0.55 + snow * 0.22)
		ambient_col = ambient_col.lerp(hor, 0.25)
		ambient_energy *= (0.68 + 0.32 * light)
		fill_energy *= light
		# Overcast and rain flatten contrast; lift exposure a little so a wet
		# day reads as grey daylight rather than dusk.
		exposure += 0.055 * pow(cloud, 1.5) - 0.02 * rain - 0.04 * fog
		cloud_cover = clampf(cloud, 0.0, 1.0)
	var sun_vis: float = smoothstep(-0.10, 0.02, s)
	var cloud_cover_vis := cloud_cover
	if weather is Dictionary and not (weather as Dictionary).is_empty():
		var w2: Dictionary = weather
		sun_vis *= clampf(1.0 - 0.85 * float(w2.get("cloud", 0.0)) - 0.9 * float(w2.get("fog", 0.0)), 0.0, 1.0)
		cloud_cover_vis = clampf(float(w2.get("cloud", 0.0)), 0.0, 1.0)
	var moon_energy: float = 0.22 * night * (1.0 - 0.55 * cloud_cover_vis)
	var moon_dir := Vector3(-d.x, maxf(-d.y, 0.08), -d.z).normalized()
	var stars: float = night * (1.0 - 0.78 * cloud_cover_vis)
	var sky_lum: float = 0.2126 * (zen.r * 0.35 + hor.r * 0.65) + 0.7152 * (zen.g * 0.35 + hor.g * 0.65) + 0.0722 * (zen.b * 0.35 + hor.b * 0.65)
	return {
		"hour": hour, "dir": d, "height": s, "day": day, "night": clampf(night, 0.0, 1.0),
		"sun_az_deg": float(sol["az_deg"]), "sun_el_deg": float(sol["el_deg"]),
		"sun_col": sun_col, "sun_energy": sun_energy,
		"moon_dir": moon_dir, "moon_col": Color(0.60, 0.72, 1.0), "moon_energy": moon_energy,
		"stars": clampf(stars, 0.0, 1.0), "sky_lum": sky_lum,
		"zenith": zen, "horizon": hor, "fog_col": fog_col,
		"fog_density": fog_density, "morning": morning,
		"ambient_col": ambient_col, "ambient_energy": ambient_energy,
		"fill_col": Color(0.80, 0.86, 1.0), "fill_energy": fill_energy,
		"exposure": exposure, "bg_energy": 1.0,
		"cloud_cover": cloud_cover, "sun_visible": sun_vis,
	}


static func _cloud_noise() -> PackedByteArray:
	if _hdri_cache.has("_clouds"):
		return _hdri_cache["_clouds"]
	var n := FastNoiseLite.new()
	n.seed = 7
	n.frequency = 0.014
	n.noise_type = FastNoiseLite.TYPE_SIMPLEX_SMOOTH
	n.fractal_type = FastNoiseLite.FRACTAL_FBM
	n.fractal_octaves = 5
	var im: Image = n.get_image(256, 256)
	if im.get_format() != Image.FORMAT_L8:
		im.convert(Image.FORMAT_L8)
	var raw: PackedByteArray = im.get_data()
	_hdri_cache["_clouds"] = raw
	return raw


static func _make_hdri(hour: float, w: int, h: int, weather = null) -> ImageTexture:
	var st: Dictionary = state(hour, weather)
	var sun_dir: Vector3 = st["dir"]
	var zen: Color = st["zenith"]
	var hor: Color = st["horizon"]
	var sun_col: Color = st["sun_col"]
	var sun_vis: float = float(st["sun_visible"])
	var cover: float = float(st["cloud_cover"])
	var clouds: PackedByteArray = _cloud_noise()
	var buf := PackedFloat32Array()
	buf.resize(w * h * 4)
	var ground_col := Color(0.045, 0.045, 0.04) * (0.4 + 0.6 * float(st["day"]))
	var cloud_lit: Color = hor.lerp(Color(1.0, 0.99, 0.96), 0.62) * (0.45 + 0.45 * float(st["day"]))
	var idx := 0
	for y in range(h):
		var v: float = (float(y) + 0.5) / float(h)
		var theta: float = v * PI
		var sy: float = cos(theta)
		var sr: float = sin(theta)
		for x in range(w):
			var u: float = (float(x) + 0.5) / float(w)
			var phi: float = (u - 0.5) * TAU
			var dir := Vector3(sr * sin(phi), sy, -sr * cos(phi))
			var a: float = dir.y
			var ht: float = pow(1.0 - clampf(a, 0.0, 1.0), 3.0)
			var col: Color
			if a >= 0.0:
				col = zen.lerp(hor, ht)
			else:
				col = hor.lerp(ground_col, clampf(-a * 3.5, 0.0, 1.0))
			# sun disc and glow
			var cd: float = dir.dot(sun_dir)
			var cpos: float = maxf(cd, 0.0)
			if sun_vis > 0.001:
				# Soft multi-scale glow: smooth and round even in a 256 px HDRI
				# (a hard sub-pixel disc would show as a square block).
				var glow: float = pow(cpos, 1400.0) * 9.0 + pow(cpos, 160.0) * 2.6 + pow(cpos, 10.0) * 0.30
				var sc: float = glow * sun_vis
				col.r += sun_col.r * sc
				col.g += sun_col.g * sc
				col.b += sun_col.b * sc
			# clouds on the upper hemisphere
			if a > 0.015 and cover > 0.001:
				var cu: int = int((1.0 - absf(2.0 * fposmod(u * 2.0, 1.0) - 1.0)) * 255.0)
				var cv: int = int((1.0 - absf(2.0 * fposmod((1.0 - a) * 1.1, 1.0) - 1.0)) * 255.0)
				var cn: float = float(clouds[cv * 256 + cu]) / 255.0
				var cn2: float = float(clouds[((cv + 37) % 256) * 256 + ((cu + 91) % 256)]) / 255.0
				var cf: float = smoothstep(0.52, 0.78, cn * 0.7 + cn2 * 0.3 + 0.10 * (1.0 - a))
				cf *= cover * smoothstep(0.015, 0.14, a)
				# lit edges: brighter toward the sun
				var lit: float = clampf(0.45 + 0.55 * cpos + 0.15 * (1.0 - ht), 0.0, 1.2)
				var cc: Color = col.lerp(cloud_lit, clampf(cf * lit, 0.0, 1.0))
				# darker cloud bases
				cc = cc * (1.0 - 0.22 * cf * (1.0 - lit))
				col = cc
			if col.r < 0.0:
				col.r = 0.0
			if col.g < 0.0:
				col.g = 0.0
			if col.b < 0.0:
				col.b = 0.0
			buf[idx] = col.r
			buf[idx + 1] = col.g
			buf[idx + 2] = col.b
			buf[idx + 3] = 1.0
			idx += 4
	var img: Image = Image.create_from_data(w, h, false, Image.FORMAT_RGBAF, buf.to_byte_array())
	var tex: ImageTexture = ImageTexture.create_from_image(img)
	return tex


static func hdri(hour: float, w: int, h: int, weather = null) -> ImageTexture:
	var bucket: float = round(hour * 4.0) / 4.0
	var wsig := ""
	if weather is Dictionary and not (weather as Dictionary).is_empty():
		var ww: Dictionary = weather
		wsig = "_%d_%d_%d_%d" % [int(round(float(ww.get("cloud", 0.0)) * 5.0)), int(round(float(ww.get("rain_intensity", 0.0)) * 4.0)), int(round(float(ww.get("snow_intensity", 0.0)) * 4.0)), int(round(float(ww.get("fog", 0.0)) * 4.0))]
	var lsig := "_%d_%d" % [int(round(location_lat * 10.0)), int(round(location_lon * 10.0))]
	var key: String = "%s_%d_%d%s%s" % [str(bucket), w, h, wsig, lsig]
	if _hdri_cache.has(key):
		return _hdri_cache[key]
	if _hdri_cache.size() > 32:
		for k in _hdri_cache.keys():
			if str(k) != "_clouds":
				_hdri_cache.erase(k)
				break
	var tex: ImageTexture = _make_hdri(bucket, w, h, weather)
	_hdri_cache[key] = tex
	return tex


static func _grade_lut() -> ImageTexture:
	if _grade_tex != null:
		return _grade_tex
	var n := 256
	var buf := PackedByteArray()
	buf.resize(n * 4)
	for i in range(n):
		var t: float = float(i) / float(n - 1)
		var s: float = t * t * (3.0 - 2.0 * t)
		var v: float = lerpf(t, s, 0.45)
		var r: float = v + 0.030 * t * t - 0.008 * (1.0 - t) * (1.0 - t)
		var g: float = v + 0.004
		var b: float = v + 0.022 * (1.0 - t) * (1.0 - t) - 0.020 * t * t
		buf[i * 4] = int(round(clampf(r, 0.0, 1.0) * 255.0))
		buf[i * 4 + 1] = int(round(clampf(g, 0.0, 1.0) * 255.0))
		buf[i * 4 + 2] = int(round(clampf(b, 0.0, 1.0) * 255.0))
		buf[i * 4 + 3] = 255
	var img: Image = Image.create_from_data(n, 1, false, Image.FORMAT_RGBA8, buf)
	_grade_tex = ImageTexture.create_from_image(img)
	return _grade_tex


static func install(parent: Node3D, hour: float = 12.0) -> Dictionary:
	var st: Dictionary = state(hour)
	var skymat := ShaderMaterial.new()
	skymat.shader = load(SKY_SHADER)
	skymat.set_shader_parameter("panorama", hdri(hour, 256, 128))
	skymat.set_shader_parameter("star_strength", 0.0)
	skymat.set_shader_parameter("moon_energy", 0.0)
	var sky := Sky.new()
	sky.sky_material = skymat
	sky.radiance_size = Sky.RADIANCE_SIZE_256
	sky.process_mode = Sky.PROCESS_MODE_QUALITY

	var env := Environment.new()
	env.background_mode = Environment.BG_SKY
	env.sky = sky
	env.ambient_light_source = Environment.AMBIENT_SOURCE_SKY
	env.ambient_light_color = st["ambient_col"]
	env.ambient_light_sky_contribution = 0.35
	env.ambient_light_energy = st["ambient_energy"]
	env.reflected_light_source = Environment.REFLECTION_SOURCE_SKY
	env.tonemap_mode = Environment.TONE_MAPPER_ACES
	env.tonemap_exposure = st["exposure"]
	env.tonemap_white = 1.35
	env.glow_enabled = true
	env.glow_intensity = 0.16
	env.glow_strength = 1.0
	env.glow_bloom = 0.02
	env.glow_hdr_threshold = 1.20
	env.glow_blend_mode = Environment.GLOW_BLEND_MODE_SOFTLIGHT
	env.ssr_enabled = true
	env.ssr_max_steps = 48
	env.ssr_fade_in = 0.15
	env.ssr_fade_out = 2.0
	env.ssr_depth_tolerance = 0.25
	env.ssao_enabled = true
	env.ssao_radius = 1.5
	env.ssao_intensity = 2.0
	env.ssao_power = 1.4
	env.ssao_detail = 0.5
	env.ssao_horizon = 0.06
	env.ssao_light_affect = 0.25
	env.fog_enabled = true
	env.fog_mode = Environment.FOG_MODE_EXPONENTIAL
	env.fog_light_color = st["fog_col"]
	env.fog_light_energy = 1.0
	env.fog_sun_scatter = 0.08
	env.fog_density = st["fog_density"]
	env.fog_aerial_perspective = 0.0
	env.fog_sky_affect = 0.0
	env.volumetric_fog_enabled = false
	env.volumetric_fog_density = 0.0
	env.volumetric_fog_albedo = Color(0.88, 0.92, 0.97)
	env.volumetric_fog_emission = Color(0.0, 0.0, 0.0)
	env.volumetric_fog_emission_energy = 0.0
	env.volumetric_fog_anisotropy = 0.6
	env.volumetric_fog_length = 70.0
	env.volumetric_fog_detail_spread = 2.0
	env.volumetric_fog_ambient_inject = 0.25
	env.volumetric_fog_sky_affect = 0.25
	env.volumetric_fog_temporal_reprojection_enabled = true
	env.volumetric_fog_temporal_reprojection_amount = 0.9
	# Colour grade, vignette and film grain are done in the grade post shader
	# (WorldFx), so the engine adjustment is off here.
	env.adjustment_enabled = false
	env.adjustment_brightness = 1.0
	env.adjustment_contrast = 1.0
	env.adjustment_saturation = 1.0
	env.adjustment_color_correction = null
	if OS.get_environment("OW_LOOK_NOPOST") == "1":
		env.glow_enabled = false
		env.ssr_enabled = false
		env.ssao_enabled = false
		env.volumetric_fog_enabled = false
		env.fog_enabled = false
		env.adjustment_enabled = false
		env.sky = Sky.new()

	var we := WorldEnvironment.new()
	we.name = "WorldEnvironment"
	we.environment = env
	parent.add_child(we)

	var sun := DirectionalLight3D.new()
	sun.name = "Sun"
	sun.light_color = st["sun_col"]
	sun.light_energy = st["sun_energy"]
	sun.shadow_enabled = true
	sun.shadow_opacity = 1.0
	parent.add_child(sun)

	var moon := DirectionalLight3D.new()
	moon.name = "MoonLight"
	moon.light_color = st["moon_col"]
	moon.light_energy = st["moon_energy"]
	moon.shadow_enabled = false
	parent.add_child(moon)

	var fill := DirectionalLight3D.new()
	fill.name = "FillLight"
	fill.light_color = st["fill_col"]
	fill.light_energy = st["fill_energy"]
	fill.shadow_enabled = false
	parent.add_child(fill)

	var nodes := {
		"env": we, "sun": sun, "moon": moon, "sky": sky, "sky_mat": skymat, "fill": fill,
		"hour": -999.0, "hdri_size": Vector2i(256, 128),
	}
	apply_shadow_settings(nodes, "Medium")
	apply_time(nodes, hour, true)
	return nodes


# Shadow setup: soft PSSM sun shadows with tight bias for contact where a
# sleeper meets ballast and a train meets the ground. Low / OW_SHADOWS_LOW
# uses one low-cost orthogonal cascade.
static func apply_shadow_settings(nodes: Dictionary, quality: String = "") -> void:
	if nodes.is_empty():
		return
	var q: String = quality if quality != "" else _last_quality
	var sun: DirectionalLight3D = nodes.get("sun", null)
	if sun == null:
		return
	var low: bool = shadows_low() or q == "Low"
	sun.shadow_enabled = true
	sun.shadow_opacity = 1.0
	sun.directional_shadow_blend_splits = true
	if low:
		sun.directional_shadow_mode = DirectionalLight3D.SHADOW_ORTHOGONAL
		sun.directional_shadow_max_distance = 110.0
		sun.light_angular_distance = 0.25
		sun.shadow_blur = 0.7
		sun.shadow_bias = 0.055
		sun.shadow_normal_bias = 2.0
	else:
		sun.directional_shadow_mode = DirectionalLight3D.SHADOW_PARALLEL_4_SPLITS
		sun.directional_shadow_max_distance = 340.0 if q == "High" else 240.0
		sun.directional_shadow_split_1 = 0.050
		sun.directional_shadow_split_2 = 0.145
		sun.directional_shadow_split_3 = 0.400
		# A wider sun disc makes the penumbra softer. Soft shadow edges change less
		# from pixel to pixel as the camera moves at speed.
		sun.light_angular_distance = 1.4
		sun.shadow_blur = 1.2
		sun.shadow_bias = 0.045
		sun.shadow_normal_bias = 1.6


static func shadow_report(nodes: Dictionary) -> Dictionary:
	var sun: DirectionalLight3D = nodes.get("sun", null)
	if sun == null:
		return {}
	var modes := {DirectionalLight3D.SHADOW_ORTHOGONAL: "orthogonal", DirectionalLight3D.SHADOW_PARALLEL_2_SPLITS: "pssm2", DirectionalLight3D.SHADOW_PARALLEL_4_SPLITS: "pssm4"}
	return {"mode": str(modes.get(sun.directional_shadow_mode, "?")), "max_distance_m": sun.directional_shadow_max_distance,
		"blur": sun.shadow_blur, "bias": sun.shadow_bias, "normal_bias": sun.shadow_normal_bias,
		"angular_deg": sun.light_angular_distance, "enabled": sun.shadow_enabled, "low": shadows_low() or _last_quality == "Low"}


# Final colour grade for the 3D view. Clear weather is crisp and slightly
# cool; rain and fog turn greyer; dawn and dusk turn warmer. Vignette and film
# grain are separate so the user can turn them off.
static func grade_for(hour: float, weather = null, quality: String = "Medium") -> Dictionary:
	var st: Dictionary = state(hour, weather)
	var wv: Dictionary = weather if weather is Dictionary else {}
	var rain: float = clampf(float(wv.get("rain_intensity", 0.0)), 0.0, 1.0)
	var fog: float = clampf(float(wv.get("fog", 0.0)), 0.0, 1.0)
	var snow: float = clampf(float(wv.get("snow_intensity", 0.0)), 0.0, 1.0)
	var el: float = float(st["sun_el_deg"])
	var night: float = float(st["night"])
	var day: float = float(st["day"])
	var wet: float = clampf(maxf(rain, maxf(fog, snow * 0.5)), 0.0, 1.0)
	var dusk: float = clampf(smoothstep(12.0, 1.0, el) * (1.0 - night), 0.0, 1.0)
	var warm: float = clampf(dusk * 1.05, 0.0, 1.0)
	var night_mix: float = clampf(1.0 - day * 2.2, 0.0, 1.0)
	var gain := Vector3(1.025, 1.01, 0.985)
	var lift := Vector3(-0.004, 0.0, 0.006)
	var sat: float = 1.07
	var contrast: float = 1.07
	if wet > 0.001:
		gain = gain.lerp(Vector3(1.000, 1.022, 1.050), wet)
		lift = lift.lerp(Vector3(0.006, 0.009, 0.012), wet)
		sat = lerpf(sat, 0.90, wet)
		contrast = lerpf(contrast, 1.025, wet)
	if warm > 0.001:
		gain = gain.lerp(Vector3(1.065, 1.02, 0.935), warm * 0.9)
		lift = lift.lerp(Vector3(0.016, 0.008, 0.0), warm * 0.75)
		sat = lerpf(sat, 1.04, warm)
	if night_mix > 0.001:
		sat = lerpf(sat, 0.80, night_mix)
		contrast = lerpf(contrast, 0.98, night_mix)
		gain = gain.lerp(Vector3(0.96, 0.98, 1.05), night_mix * 0.6)
	return {"gain": gain, "lift": lift, "contrast": contrast, "saturation": sat, "warm": warm, "wet": wet, "night": night_mix,
		"vignette": 0.20, "grain": 0.028, "quality": quality}


static func light_report(hour: float, weather = null, nodes: Dictionary = {}) -> Dictionary:
	var st: Dictionary = state(hour, weather)
	var out := {"hour": hour, "sun_az_deg": float(st["sun_az_deg"]), "sun_el_deg": float(st["sun_el_deg"]),
		"sun_energy": float(st["sun_energy"]), "sun_color": st["sun_col"], "moon_energy": float(st["moon_energy"]),
		"sky_lum": float(st["sky_lum"]), "ambient_energy": float(st["ambient_energy"]),
		"exposure": float(st["exposure"]), "day": float(st["day"]), "night": float(st["night"]),
		"cloud_cover": float(st["cloud_cover"]), "stars": float(st["stars"]), "moon_dir": st["moon_dir"]}
	if not nodes.is_empty():
		out["shadow"] = shadow_report(nodes)
	return out


# Apply the resolved time and weather state every frame (sky, sun, fog, light).
static func apply_conditions(nodes: Dictionary, hour: float, weather: Dictionary, _surface: Dictionary = {}) -> void:
	if nodes.is_empty():
		return
	nodes["weather"] = weather
	apply_time(nodes, hour)


static func apply_time(nodes: Dictionary, hour: float, force: bool = false) -> void:
	if nodes.is_empty():
		return
	nodes["cur_hour"] = hour
	var weather = nodes.get("weather", null)
	var st: Dictionary = state(hour, weather)
	var sun: DirectionalLight3D = nodes.get("sun", null)
	var moon: DirectionalLight3D = nodes.get("moon", null)
	var fill: DirectionalLight3D = nodes.get("fill", null)
	var we: WorldEnvironment = nodes.get("env", null)
	var skymat = nodes.get("sky_mat", null)
	var d: Vector3 = st["dir"]
	if sun != null:
		var up := Vector3.UP if absf(d.y) < 0.98 else Vector3(0, 0, 1)
		sun.global_transform = Transform3D(Basis.looking_at(-d, up), Vector3.ZERO)
		sun.light_color = st["sun_col"]
		sun.light_energy = st["sun_energy"]
		sun.visible = float(st["sun_energy"]) > 0.015
		sun.shadow_enabled = bool(nodes.get("shadows_on", true)) and float(st["sun_energy"]) > 0.05 and float(st["sun_el_deg"]) > -1.0
	if moon != null:
		var md: Vector3 = st["moon_dir"]
		var mup := Vector3.UP if absf(md.y) < 0.98 else Vector3(0, 0, 1)
		moon.global_transform = Transform3D(Basis.looking_at(-md, mup), Vector3.ZERO)
		moon.light_color = st["moon_col"]
		moon.light_energy = st["moon_energy"]
		moon.visible = float(st["moon_energy"]) > 0.002
	if fill != null:
		var fd: Vector3 = Vector3(-d.x, 0.38, -d.z)
		if fd.length() < 0.01:
			fd = Vector3(0.3, 0.38, 0.4)
		fd = fd.normalized()
		fill.global_transform = Transform3D(Basis.looking_at(-fd, Vector3.UP), Vector3.ZERO)
		fill.light_color = st["fill_col"]
		fill.light_energy = st["fill_energy"]
	if we != null and we.environment != null:
		var env: Environment = we.environment
		# Air: sun shafts and lamp beams appear in rain, mist, fog, snow and at
		# dusk, and stay off in clear daylight so the scene does not look smoky.
		var rain_a := 0.0
		var fog_a := 0.0
		var snow_a := 0.0
		if weather is Dictionary and not (weather as Dictionary).is_empty():
			var wa: Dictionary = weather
			rain_a = clampf(float(wa.get("rain_intensity", 0.0)), 0.0, 1.0)
			fog_a = clampf(float(wa.get("fog", 0.0)), 0.0, 1.0)
			snow_a = clampf(float(wa.get("snow_intensity", 0.0)), 0.0, 1.0)
		var el_a: float = float(st["sun_el_deg"])
		var night_a: float = float(st["night"])
		var cloud_a: float = float(st["cloud_cover"])
		var dusk_a: float = clampf(smoothstep(9.0, 0.0, el_a) * 0.62 + night_a * 0.35, 0.0, 1.0)
		var air: float = clampf(maxf(maxf(rain_a * 0.80, fog_a * 1.20), maxf(snow_a * 0.45, maxf(cloud_a - 0.55, 0.0) * 0.40 + rain_a * 0.20)) + dusk_a * 0.48, 0.0, 1.0)
		var q_a: String = _last_quality
		var vol_ok: bool = q_a != "Low" and not air_off() and OS.get_environment("OW_LOOK_NOPOST") != "1"
		var vol_on: bool = vol_ok and air > 0.05
		var vol_density: float = 0.0
		if vol_on:
			vol_density = air * (0.0052 if q_a == "High" else 0.0040)
		env.volumetric_fog_enabled = vol_on
		env.volumetric_fog_density = vol_density
		env.volumetric_fog_albedo = (st["fog_col"] as Color).lerp(Color(0.92, 0.95, 1.0), 0.55)
		env.volumetric_fog_anisotropy = 0.55
		env.volumetric_fog_length = 95.0 if q_a == "High" else 70.0
		env.volumetric_fog_detail_spread = 2.5 if q_a == "High" else 2.0
		env.volumetric_fog_ambient_inject = 0.90
		env.volumetric_fog_sky_affect = 0.25
		env.ambient_light_color = st["ambient_col"]
		env.ambient_light_energy = st["ambient_energy"]
		env.fog_light_color = st["fog_col"]
		env.fog_density = st["fog_density"]
		env.fog_aerial_perspective = 0.0
		env.fog_sky_affect = 0.0
		env.tonemap_exposure = st["exposure"]
		env.background_energy_multiplier = st["bg_energy"]
		nodes["air"] = air
		nodes["vol_on"] = vol_on
		nodes["vol_density"] = vol_density
	if sun != null:
		sun.light_volumetric_fog_energy = (0.8 + 2.2 * float(nodes.get("air", 0.0))) if bool(nodes.get("vol_on", false)) else 0.0
	if moon != null:
		moon.light_volumetric_fog_energy = 0.5 if bool(nodes.get("vol_on", false)) else 0.0
	if fill != null:
		fill.light_volumetric_fog_energy = 0.2 if bool(nodes.get("vol_on", false)) else 0.0
	if not bool(nodes.get("vol_on", false)):
		if we != null and we.environment != null:
			we.environment.volumetric_fog_enabled = false
			we.environment.volumetric_fog_density = 0.0
	if skymat != null:
		if skymat.has_method("set_shader_parameter"):
			skymat.set_shader_parameter("star_strength", float(st["stars"]))
			skymat.set_shader_parameter("moon_dir", st["moon_dir"])
			skymat.set_shader_parameter("moon_energy", float(st["moon_energy"]))
			skymat.set_shader_parameter("moon_col", st["moon_col"])
		var bucket: float = round(fposmod(hour, 24.0) * 4.0) / 4.0
		var wsig := ""
		if weather is Dictionary and not (weather as Dictionary).is_empty():
			var ww: Dictionary = weather
			wsig = "_%d_%d_%d_%d" % [int(round(float(ww.get("cloud", 0.0)) * 5.0)), int(round(float(ww.get("rain_intensity", 0.0)) * 4.0)), int(round(float(ww.get("snow_intensity", 0.0)) * 4.0)), int(round(float(ww.get("fog", 0.0)) * 4.0))]
		if force or absf(float(nodes.get("hour", -999.0)) - bucket) > 0.001 or str(nodes.get("wsig", "")) != wsig:
			var hs: Vector2i = nodes.get("hdri_size", Vector2i(256, 128))
			skymat.set_shader_parameter("panorama", hdri(fposmod(hour, 24.0), hs.x, hs.y, weather))
			nodes["hour"] = bucket
			nodes["wsig"] = wsig


# --------------------------------------------------------------- quality -----
# Low: cheap settings, most post effects off. Medium: default look. High: more.
static func apply_quality(nodes: Dictionary, quality: String) -> void:
	var q: String = quality if ["Low", "Medium", "High"].has(quality) else "Medium"
	_last_quality = q
	# Low turns off the heaviest surface detail (contact AO) as well as SSAO,
	# SSR, planar reflection and blur. It never changes the 3D
	# render scale. OW_SURF_LITE=1 forces the same shader fallback at any quality.
	_detail_on = q != "Low" and OS.get_environment("OW_SURF_LITE") != "1"
	var df: float = 1.0 if detail_on() else 0.0
	for m in _mats_registry:
		if is_instance_valid(m):
			(m as ShaderMaterial).set_shader_parameter("surface_detail", df)
	var we: WorldEnvironment = nodes.get("env", null)
	var sun: DirectionalLight3D = nodes.get("sun", null)
	var fill: DirectionalLight3D = nodes.get("fill", null)
	var sky: Sky = nodes.get("sky", null)
	if q == "Low":
		nodes["hdri_size"] = Vector2i(128, 64)
	elif q == "High":
		nodes["hdri_size"] = Vector2i(512, 256)
	else:
		nodes["hdri_size"] = Vector2i(256, 128)
	if we != null and we.environment != null:
		var env: Environment = we.environment
		env.glow_enabled = q != "Low"
		env.ssr_enabled = q != "Low"
		env.ssao_enabled = q != "Low"
		env.ssr_max_steps = 96 if q == "High" else 48
		env.ssao_radius = 1.9 if q == "High" else 1.5
		env.ssao_intensity = 2.5 if q == "High" else 2.0
		env.ssao_power = 1.6 if q == "High" else 1.4
		env.volumetric_fog_enabled = false
		env.volumetric_fog_length = 110.0 if q == "High" else 70.0
		env.volumetric_fog_density = 0.0
		env.volumetric_fog_detail_spread = 3.0 if q == "High" else 2.0
		env.fog_density = 0.00004
		env.adjustment_enabled = false
	apply_shadow_settings(nodes, q)
	if fill != null:
		fill.visible = true
	if sky != null:
		sky.radiance_size = Sky.RADIANCE_SIZE_128 if q == "Low" else Sky.RADIANCE_SIZE_256
	# Regenerate the HDRI at the new size and re-apply the time fog density.
	nodes["hour"] = -999.0
	apply_time(nodes, float(nodes.get("cur_hour", 12.0)), true)


# --------------------------------------------------------------- particles ---
static func puff_texture() -> ImageTexture:
	if _puff_tex != null:
		return _puff_tex
	var n := 64
	var buf := PackedByteArray()
	buf.resize(n * n * 4)
	var fn := FastNoiseLite.new()
	fn.seed = 31
	fn.frequency = 0.09
	fn.noise_type = FastNoiseLite.TYPE_SIMPLEX_SMOOTH
	fn.fractal_octaves = 3
	for y in range(n):
		for x in range(n):
			var dx: float = (float(x) + 0.5) / float(n) * 2.0 - 1.0
			var dy: float = (float(y) + 0.5) / float(n) * 2.0 - 1.0
			var r: float = sqrt(dx * dx + dy * dy)
			var nv: float = fn.get_noise_2d(float(x) * 1.7, float(y) * 1.7) * 0.5 + 0.5
			var a: float = clampf(1.0 - r, 0.0, 1.0)
			a = a * a * (0.55 + 0.65 * nv)
			a = clampf(a * 1.6, 0.0, 1.0)
			var i: int = (y * n + x) * 4
			buf[i] = 255
			buf[i + 1] = 255
			buf[i + 2] = 255
			buf[i + 3] = int(round(a * 255.0))
	var img: Image = Image.create_from_data(n, n, false, Image.FORMAT_RGBA8, buf)
	_puff_tex = ImageTexture.create_from_image(img)
	return _puff_tex


static func _ramp(spray: bool) -> Gradient:
	if spray and _spray_ramp != null:
		return _spray_ramp
	if not spray and _smoke_ramp != null:
		return _smoke_ramp
	var g := Gradient.new()
	g.offsets = PackedFloat32Array([0.0, 0.10, 0.55, 1.0])
	if spray:
		g.colors = PackedColorArray([Color(1, 1, 1, 0.0), Color(1, 1, 1, 0.55), Color(1, 1, 1, 0.30), Color(1, 1, 1, 0.0)])
	else:
		g.colors = PackedColorArray([Color(1, 1, 1, 0.0), Color(1, 1, 1, 0.75), Color(1, 1, 1, 0.45), Color(1, 1, 1, 0.0)])
	if spray:
		_spray_ramp = g
	else:
		_smoke_ramp = g
	return g


static func particle_mesh(spray: bool = false) -> QuadMesh:
	if _puff_mesh == null:
		var mat := StandardMaterial3D.new()
		mat.shading_mode = BaseMaterial3D.SHADING_MODE_PER_PIXEL
		mat.transparency = BaseMaterial3D.TRANSPARENCY_ALPHA
		mat.billboard_mode = BaseMaterial3D.BILLBOARD_PARTICLES
		mat.billboard_keep_scale = true
		mat.vertex_color_use_as_albedo = true
		mat.albedo_texture = puff_texture()
		mat.albedo_color = Color(1, 1, 1, 1)
		mat.roughness = 1.0
		mat.metallic_specular = 0.0
		mat.cull_mode = BaseMaterial3D.CULL_DISABLED
		mat.disable_receive_shadows = true
		mat.backlight_enabled = false
		mat.no_depth_test = false
		_puff_mesh = QuadMesh.new()
		_puff_mesh.size = Vector2(1.0, 1.0)
		_puff_mesh.material = mat
	return _puff_mesh
