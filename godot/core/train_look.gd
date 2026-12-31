extends RefCounted
# TrainLook: give the native train models real PBR surfaces (painted panels,
# glass, steel, wheels, roof, underframe grime, rubber) using the same runtime
# procedural maps as the world, plus a soft contact-shadow decal under each
# vehicle. Textured liveries (HST / Mk3) and cab interiors are left as they are.

const WorldLook = preload("res://core/world_look.gd")

static var _mats := {}
static var _decal_tex: ImageTexture
static var _maps_cache := {}
var applied := 0
var vehicles := 0
var decals := 0


static func _maps() -> Dictionary:
	if not _maps_cache.is_empty():
		return _maps_cache
	var mp: Dictionary = WorldLook._maps()
	_maps_cache = {
		"paint": mp["train_paint"], "glass": mp["train_glass"], "steel": mp["steel"],
		"rust": mp["rust"], "roof": mp["roof"], "soil": mp["soil"],
	}
	return _maps_cache


static func _decal_texture() -> ImageTexture:
	if _decal_tex != null:
		return _decal_tex
	var w: int = 64
	var h: int = 256
	var img: Image = Image.create(w, h, false, Image.FORMAT_RGBA8)
	for y in range(h):
		var v: float = (float(y) + 0.5) / float(h) * 2.0 - 1.0
		for x in range(w):
			var u: float = (float(x) + 0.5) / float(w) * 2.0 - 1.0
			var ax: float = 1.0 - smoothstep(0.42, 1.0, absf(u))
			var az: float = 1.0 - smoothstep(0.62, 1.0, absf(v))
			# Strongest under the middle of the body, softer at the couplers.
			var a: float = pow(ax, 1.25) * pow(az, 0.8) * (0.60 + 0.22 * (1.0 - absf(u)))
			img.set_pixel(x, y, Color(0.0, 0.0, 0.0, clampf(a, 0.0, 0.86)))
	img.generate_mipmaps()
	_decal_tex = ImageTexture.create_from_image(img)
	return _decal_tex


static func _make(orig: StandardMaterial3D, res_name: String) -> ShaderMaterial:
	var col: Color = orig.albedo_color
	var key: String = "%s|%s|%.3f|%.3f|%.2f|%.2f" % [res_name, col.to_html(true), orig.roughness, orig.metallic, orig.emission_energy_multiplier, orig.emission_energy_multiplier]
	if _mats.has(key):
		return _mats[key]
	var maps: Dictionary = _maps()
	var kind: float = 0.0
	var mp: Dictionary = maps["paint"]
	var nstr: float = 0.45
	var dscale: float = 0.85
	var cc: float = 0.0
	var ccr: float = 0.055
	var em: float = 0.0
	match res_name:
		"glass", "lamp_off":
			kind = 1.0
			mp = maps["glass"]
			nstr = 0.28
			dscale = 1.4
			cc = 1.0
			ccr = 0.02
		"steel":
			kind = 2.0
			mp = maps["steel"]
			nstr = 0.9
			dscale = 1.5
		"wheel":
			kind = 2.0
			mp = maps["steel"]
			nstr = 1.0
			dscale = 2.0
		"underframe":
			kind = 3.0
			mp = maps["rust"]
			nstr = 1.1
			dscale = 1.1
		"coal":
			kind = 3.0
			mp = maps["rust"]
			nstr = 1.2
			dscale = 2.2
		"roof":
			kind = 4.0
			mp = maps["roof"]
			nstr = 0.7
			dscale = 0.9
			cc = 0.25
		"dark":
			kind = 4.0
			mp = maps["roof"]
			nstr = 0.7
			dscale = 1.7
		"rubber":
			kind = 5.0
			mp = maps["paint"]
			nstr = 0.6
			dscale = 2.6
		"lamp", "tail":
			kind = 0.0
			mp = maps["glass"]
			nstr = 0.0
			em = maxf(orig.emission_energy_multiplier, 3.0)
		"paint", "stripe", "accent", "band":
			kind = 0.0
			cc = 1.0
			ccr = 0.045
		"white", "cream":
			kind = 0.0
			cc = 0.55
			ccr = 0.08
	var sm := ShaderMaterial.new()
	sm.shader = load(WorldLook.TRAIN_SHADER)
	sm.set_shader_parameter("base_color", col)
	sm.set_shader_parameter("base_rough", orig.roughness)
	sm.set_shader_parameter("base_metal", orig.metallic)
	sm.set_shader_parameter("base_spec", 0.52)
	sm.set_shader_parameter("clearcoat_amt", cc)
	sm.set_shader_parameter("clearcoat_rough", ccr)
	sm.set_shader_parameter("detail_kind", kind)
	sm.set_shader_parameter("detail_alb", mp["alb"])
	sm.set_shader_parameter("detail_nrm", mp["nrm"])
	sm.set_shader_parameter("detail_rgh", mp["rgh"])
	sm.set_shader_parameter("detail_scale", dscale)
	sm.set_shader_parameter("normal_strength", nstr)
	sm.set_shader_parameter("wetness", 0.0)
	sm.set_shader_parameter("refl_tex", WorldLook.white_tex())
	sm.set_shader_parameter("refl_matrix", Projection.IDENTITY)
	sm.set_shader_parameter("refl_strength", 0.0)
	if em > 0.0:
		sm.set_shader_parameter("emission_energy", em)
		sm.set_shader_parameter("emission_color", col)
	sm.resource_name = "TL_" + res_name
	_mats[key] = sm
	return sm


static func _apply_mesh(mi: MeshInstance3D, count: Array) -> void:
	if mi == null or mi.mesh == null:
		return
	var mesh: Mesh = mi.mesh
	for si in range(mesh.get_surface_count()):
		var src: Material = mesh.surface_get_material(si)
		if src == null or not (src is StandardMaterial3D):
			continue
		var orig: StandardMaterial3D = src
		# Keep textured liveries (HST / Mk3 body wraps) and transparent blends.
		if orig.albedo_texture != null:
			continue
		if orig.transparency != BaseMaterial3D.TRANSPARENCY_DISABLED:
			continue
		var nm: String = String(orig.resource_name)
		if nm == "":
			continue
		var sm: ShaderMaterial = _make(orig, nm)
		mi.set_surface_override_material(si, sm)
		count[0] += 1


func apply(model) -> void:
	if model == null:
		return
	applied = 0
	vehicles = 0
	decals = 0
	var n: int = model.vehicle_count()
	for i in range(n):
		var v: Node3D = model.vehicle(i)
		if v == null:
			continue
		vehicles += 1
		var count: Array = [0]
		var body: MeshInstance3D = v.get_node_or_null("Body") as MeshInstance3D
		_apply_mesh(body, count)
		for ch in v.get_children():
			if ch is Node3D and str(ch.name).begins_with("Axle"):
				var ax: Node3D = ch
				for wc in ax.get_children():
					if wc is MeshInstance3D:
						_apply_mesh(wc, count)
		applied += int(count[0])
		# Soft contact shadow / AO under the body, projected onto ballast, rails
		# and platform. One decal per vehicle; no shadow map cost.
		var length: float = 20.0
		if body != null and body.mesh != null:
			var ab: AABB = body.mesh.get_aabb()
			length = maxf(ab.size.z, 6.0)
		var dec := Decal.new()
		dec.name = "UnderbodyAO"
		dec.texture_albedo = _decal_texture()
		dec.albedo_mix = 1.0
		dec.modulate = Color(1.0, 1.0, 1.0, 0.88)
		dec.size = Vector3(3.9, 2.6, length * 0.94)
		dec.position = Vector3(0.0, 0.50, 0.0)
		dec.upper_fade = 0.15
		dec.lower_fade = 0.35
		dec.normal_fade = 0.25
		v.add_child(dec)
		decals += 1
		# Twin headlamp on the leading vehicle, red tail lamp on the last one.
		if i == 0 and v.get_node_or_null("HeadlampTwin") == null:
			var hl := SpotLight3D.new()
			hl.name = "HeadlampTwin"
			hl.light_color = Color(1.0, 0.95, 0.82)
			hl.light_energy = 20.0
			hl.spot_range = 175.0
			hl.spot_angle = 28.0
			hl.spot_attenuation = 1.0
			hl.light_volumetric_fog_energy = 6.0
			hl.shadow_enabled = false
			hl.position = Vector3(0.62, 1.55, length * 0.5 + 0.35)
			hl.rotation_degrees = Vector3(-2.0, 180.0, 0.0)
			v.add_child(hl)
		if i == n - 1 and v.get_node_or_null("TailLamp") == null:
			var tl := OmniLight3D.new()
			tl.name = "TailLamp"
			tl.light_color = Color(1.0, 0.12, 0.08)
			tl.light_energy = 1.6
			tl.omni_range = 7.0
			tl.light_volumetric_fog_energy = 0.6
			tl.shadow_enabled = false
			tl.position = Vector3(0.0, 1.25, -length * 0.5 - 0.30)
			v.add_child(tl)


static func refl_materials() -> Array:
	var out: Array = []
	for k in _mats.keys():
		var m = _mats[k]
		if m is ShaderMaterial and float((m as ShaderMaterial).get_shader_parameter("detail_kind")) < 1.5:
			out.append(m)
	return out


static func set_wetness(v: float) -> void:
	for k in _mats.keys():
		var m = _mats[k]
		if m is ShaderMaterial:
			(m as ShaderMaterial).set_shader_parameter("wetness", v)


static func material_count() -> int:
	return _mats.size()
