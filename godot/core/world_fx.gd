extends Node
# WorldFx: runtime photo-look effects for the Open World scene.
#  * planar reflection (mirror camera into a SubViewport, used by water and by
#    wet ground puddles);
#  * final colour grade, gentle vignette and film grain (canvas layer under the
#    HUD, above the sharpen layer);
#  * light motion blur at speed and on camera swing (compute pass in the 3D
#    pass before tonemapping, below the grade and HUD layers; off by default;
#    depth-limited to nearby lineside pixels);
#  * particles: soft continuous exhaust and under-loco smoke, steam, wheel dust,
#    rail spray, brake dust, rain with ground and train splashes, snow and
#    lineside debris, with a hard count cap and a Reduced / Off setting;
#  * wetness control for rain weather, local signal and platform lights;
#  * time of day: sun, sky light, HDRI sky, fog, air and exposure follow the clock.
# Every effect follows the Low / Medium / High quality preset and can be
# switched off. Low keeps the heavy layers off.

const WorldLook = preload("res://core/world_look.gd")
const TrainLook = preload("res://core/train_look.gd")
const SHARPEN_SHADER := "res://core/shaders/sharpen.gdshader"
const GRADE_SHADER := "res://core/shaders/grade_post.gdshader"

var main
var world: Node3D
var session
var nodes: Dictionary
var mats: Dictionary
var quality := "Medium"
var hour := 12.0
var weather := "clear"
var wetness := 0.0
var snow_cover := 0.0
var rain_intensity := 0.0
var snow_intensity := 0.0
var _wet_target := 0.0
var _snow_target := 0.0
var _rain_target := 0.0
var _snow_intensity := 0.0

var _frame := 0
var _refl_toggle := false
var _no_planar := OS.get_environment("OW_LOOK_NOPLANAR") == "1"
var _planar_on := true
var _vp: SubViewport
var _mcam: Camera3D
var _water_nodes: Array = []
var _scan_t := 0.0
var _blur_fx
var _blur_strength := 0.0
var _prev_cam_fwd := Vector3(0, 0, 1)
var _prev_cam_init := false
var _exhaust: CPUParticles3D
var _under_smoke: CPUParticles3D
var _dust: Array = []
var _brake_dust: CPUParticles3D
var _debris: CPUParticles3D
var _rain: CPUParticles3D
var _splash: CPUParticles3D
var _train_splash: CPUParticles3D
var _snow: CPUParticles3D
var _part_base: Dictionary = {}
var _part_total := 0
var _soft_tex_cache: ImageTexture
var _sharpen_layer: CanvasLayer
var _sharpen_mat: ShaderMaterial
var sharpen_on := true
var sharpen_amount := 0.15
var _grade_layer: CanvasLayer
var _grade_mat: ShaderMaterial
var grade_on := true
var grade_enabled := true
var film_look_on := true
var motion_blur_on := false
var light_shafts_on := true
var particles_mode := "Full"
var _master_off := false
var capture_clean := false
var _post_off := OS.get_environment("OW_FX_OFF") == "1"
var _top_cached := 0.0
var _sig_marks: Array = []
var _lamp_marks: Array = []
var _sig_lights: Array = []
var _lamp_lights: Array = []
var _lamp_glows: Array = []
var _lights_t := 0.0
var _lights_cam := Vector3(1.0e9, 0.0, 0.0)
var _marks_t := 0.0
var _night := 0.0
var lights_off := false


func setup(owner_node: Node, w: Node3D, sess, env_nodes: Dictionary, look_mats: Dictionary) -> void:
	name = "WorldFx"
	main = owner_node
	world = w
	session = sess
	nodes = env_nodes
	mats = look_mats
	weather = OS.get_environment("OW_WEATHER").strip_edges().to_lower()
	if weather == "":
		weather = "clear"
	_wet_target = 1.0 if weather == "rain" else 0.0
	wetness = _wet_target
	_build_reflection()
	_build_blur()
	_build_sharpen()
	_build_grade()
	_build_particles()
	_build_lights()
	if main != null and main.get("conditions") != null:
		WorldLook.set_location(float(main.conditions.lat), float(main.conditions.lon))
	# Train paint and glass materials receive the planar reflection too.
	for tm in TrainLook.refl_materials():
		if not mats.has("refl"):
			mats["refl"] = []
		(mats["refl"] as Array).append({"mat": tm, "kind": "surface"})
	var q := "Medium"
	if main != null and main.store != null:
		q = str(main.store.settings.get("quality", "Medium"))
		apply_options()
	else:
		set_quality(q)
	if main != null and main.get("conditions") != null:
		var cw = main.conditions.weather_state.duplicate(true)
		if not cw.is_empty():
			_apply_weather_state(cw, main.conditions.surface)
			wetness = _wet_target
			snow_cover = _snow_target
			_apply_wetness(true)


# Options: sharpening, motion blur, film look (vignette and grain), particles
# (Full / Reduced / Off) and light shafts, plus the quality preset.
func apply_options() -> void:
	if main == null or main.store == null:
		return
	var s: Dictionary = main.store.settings
	sharpen_on = bool(s.get("sharpen", true))
	sharpen_amount = clampf(float(s.get("sharpen_amount", 0.15)), 0.0, 1.0)
	if _sharpen_mat != null:
		_sharpen_mat.set_shader_parameter("strength", sharpen_amount if sharpen_on else 0.0)
	if _sharpen_layer != null:
		_sharpen_layer.visible = sharpen_on and sharpen_amount > 0.001
	motion_blur_on = bool(s.get("motion_blur", false))
	film_look_on = bool(s.get("film_look", true))
	light_shafts_on = bool(s.get("light_shafts", true))
	particles_mode = str(s.get("particles", "Full"))
	if not ["Full", "Reduced", "Off"].has(particles_mode):
		particles_mode = "Full"
	var q := str(s.get("quality", "Medium"))
	set_quality(q)


# Master switch used by the proof for "grade and effects off" frames. While
# on, the grade, film look, light shafts, particles and motion blur are off;
# geometry, sky, sun, shadows, wet reflections and lamps stay as they are.
func set_master_off(on: bool) -> void:
	_master_off = on
	_apply_flags()


func set_motion_blur(on: bool) -> void:
	motion_blur_on = on


func set_film_look(on: bool) -> void:
	film_look_on = on


func set_grade_enabled(on: bool) -> void:
	grade_enabled = on


func set_particles_mode(mode: String) -> void:
	particles_mode = mode if ["Full", "Reduced", "Off"].has(mode) else "Full"
	_apply_particle_budget()


func set_light_shafts(on: bool) -> void:
	light_shafts_on = on
	_apply_flags()


func _apply_flags() -> void:
	WorldLook.set_air_off((not light_shafts_on) or _master_off or _post_off)
	_apply_particle_budget()
	if _grade_layer != null and (quality == "Low" or _master_off or _post_off):
		_grade_layer.visible = false


# ------------------------------------------------------------- planar mirror --
func _build_reflection() -> void:
	_vp = SubViewport.new()
	_vp.name = "PlanarReflection"
	_vp.size = Vector2i(640, 360)
	_vp.own_world_3d = false
	_vp.transparent_bg = false
	_vp.render_target_update_mode = SubViewport.UPDATE_ONCE
	_vp.msaa_3d = Viewport.MSAA_DISABLED
	_vp.screen_space_aa = Viewport.SCREEN_SPACE_AA_DISABLED
	_vp.use_taa = false
	_vp.scaling_3d_mode = Viewport.SCALING_3D_MODE_BILINEAR
	_vp.scaling_3d_scale = 0.5
	add_child(_vp)
	_mcam = Camera3D.new()
	_mcam.name = "MirrorCam"
	# Layer 2 holds the water surfaces: keep them out of the mirror pass.
	_mcam.cull_mask = 0xFFFFF & ~2
	_mcam.near = 0.1
	_mcam.far = 3500.0
	_mcam.current = true
	_vp.add_child(_mcam)


func _build_sharpen() -> void:
	_sharpen_layer = CanvasLayer.new()
	_sharpen_layer.name = "Sharpen"
	_sharpen_layer.layer = 3
	add_child(_sharpen_layer)
	var rect := ColorRect.new()
	rect.name = "SharpenRect"
	rect.mouse_filter = Control.MOUSE_FILTER_IGNORE
	rect.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	_sharpen_mat = ShaderMaterial.new()
	_sharpen_mat.shader = load(SHARPEN_SHADER)
	_sharpen_mat.set_shader_parameter("strength", 0.0)
	rect.material = _sharpen_mat
	_sharpen_layer.add_child(rect)
	_sharpen_layer.visible = false


func _build_blur() -> void:
	# A compute pass after the 3D transparent pass, before tonemapping: a
	# canvas layer cannot read the depth buffer, and a 3D screen-reading quad
	# would be tonemapped a second time. The HUD, minimap, grade and sharpen
	# layers draw after the 3D pass, so they stay outside it.
	if _blur_fx != null:
		_blur_fx._shutdown()
	_blur_fx = load("res://core/motion_blur_effect.gd").new()
	var env: WorldEnvironment = nodes.get("env", null)
	if env == null:
		return
	var comp := Compositor.new()
	comp.compositor_effects = [_blur_fx]
	env.compositor = comp


func _build_grade() -> void:
	_grade_layer = CanvasLayer.new()
	_grade_layer.name = "Grade"
	_grade_layer.layer = 4
	add_child(_grade_layer)
	var rect := ColorRect.new()
	rect.name = "GradeRect"
	rect.mouse_filter = Control.MOUSE_FILTER_IGNORE
	rect.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	_grade_mat = ShaderMaterial.new()
	_grade_mat.shader = load(GRADE_SHADER)
	_grade_mat.set_shader_parameter("enabled", 1.0)
	_grade_mat.set_shader_parameter("vignette", 0.20)
	_grade_mat.set_shader_parameter("grain", 0.028)
	rect.material = _grade_mat
	_grade_layer.add_child(rect)
	_grade_layer.visible = false


# ----------------------------------------------------------------- particles --
func _grad(offs: Array, alphas: Array) -> Gradient:
	var g := Gradient.new()
	var off := PackedFloat32Array()
	var col := PackedColorArray()
	for i in range(offs.size()):
		off.append(float(offs[i]))
		col.append(Color(1.0, 1.0, 1.0, float(alphas[i])))
	g.offsets = off
	g.colors = col
	return g


func _curve(pts: Array) -> Curve:
	var c := Curve.new()
	c.max_value = 2.0
	for p in pts:
		c.add_point(Vector2(float(p[0]), float(p[1])))
	return c


# Very soft radial sprite with a little noise: overlapping sprites give one
# continuous smoke shape instead of separate round puffs.
func _soft_tex() -> ImageTexture:
	if _soft_tex_cache != null:
		return _soft_tex_cache
	var n := 64
	var buf := PackedByteArray()
	buf.resize(n * n * 4)
	var fn := FastNoiseLite.new()
	fn.seed = 47
	fn.frequency = 0.055
	fn.noise_type = FastNoiseLite.TYPE_SIMPLEX_SMOOTH
	fn.fractal_octaves = 2
	for y in range(n):
		for x in range(n):
			var dx: float = (float(x) + 0.5) / float(n) * 2.0 - 1.0
			var dy: float = (float(y) + 0.5) / float(n) * 2.0 - 1.0
			var r: float = sqrt(dx * dx + dy * dy)
			var nv: float = fn.get_noise_2d(float(x) * 1.3, float(y) * 1.3) * 0.5 + 0.5
			var a: float = exp(-r * r * 3.6) * (0.70 + 0.30 * nv)
			a *= smoothstep(1.0, 0.70, r)
			a = clampf(a * 1.25, 0.0, 1.0)
			var i: int = (y * n + x) * 4
			buf[i] = 255
			buf[i + 1] = 255
			buf[i + 2] = 255
			buf[i + 3] = int(round(a * 255.0))
	var img: Image = Image.create_from_data(n, n, false, Image.FORMAT_RGBA8, buf)
	_soft_tex_cache = ImageTexture.create_from_image(img)
	return _soft_tex_cache


func _sprite_mat(shaded: bool) -> StandardMaterial3D:
	var m := StandardMaterial3D.new()
	m.shading_mode = BaseMaterial3D.SHADING_MODE_PER_PIXEL if shaded else BaseMaterial3D.SHADING_MODE_UNSHADED
	m.transparency = BaseMaterial3D.TRANSPARENCY_ALPHA
	m.billboard_mode = BaseMaterial3D.BILLBOARD_PARTICLES
	m.billboard_keep_scale = true
	m.vertex_color_use_as_albedo = true
	m.albedo_texture = _soft_tex()
	m.albedo_color = Color(1, 1, 1, 1)
	m.roughness = 1.0
	m.metallic_specular = 0.0
	m.cull_mode = BaseMaterial3D.CULL_DISABLED
	m.disable_receive_shadows = true
	return m


func _mk_p(name_str: String, base: Array, amount: int, lifetime: float, cmin: float, cmax: float, ramp: Gradient, shaded: bool = true) -> CPUParticles3D:
	var p := CPUParticles3D.new()
	p.name = name_str
	var qm := QuadMesh.new()
	qm.size = Vector2(2.0, 2.0)
	qm.material = _sprite_mat(shaded)
	p.mesh = qm
	p.amount = amount
	p.lifetime = lifetime
	p.local_coords = false
	p.emission_shape = CPUParticles3D.EMISSION_SHAPE_SPHERE
	p.emission_sphere_radius = 0.3
	p.direction = Vector3(0, 1, 0)
	p.spread = 45.0
	p.gravity = Vector3(0, 0.4, 0)
	p.initial_velocity_min = 1.0
	p.initial_velocity_max = 2.4
	p.scale_amount_min = cmin
	p.scale_amount_max = cmax
	p.scale_amount_curve = _curve([[0.0, 0.42], [0.25, 0.78], [1.0, 1.0]])
	p.damping_min = 0.25
	p.damping_max = 0.5
	p.angle_min = 0.0
	p.angle_max = 360.0
	p.angular_velocity_min = -14.0
	p.angular_velocity_max = 14.0
	p.color_ramp = ramp
	p.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	p.emitting = false
	add_child(p)
	_part_base[p] = base
	return p


func _build_particles() -> void:
	var smoke_ramp := _grad([0.0, 0.07, 0.42, 1.0], [0.0, 0.32, 0.17, 0.0])
	var spray_ramp := _grad([0.0, 0.08, 0.5, 1.0], [0.0, 0.50, 0.24, 0.0])
	var dust_ramp := _grad([0.0, 0.10, 1.0], [0.0, 0.42, 0.0])
	var brake_ramp := _grad([0.0, 0.10, 1.0], [0.0, 0.46, 0.0])
	var debris_ramp := _grad([0.0, 0.08, 0.85, 1.0], [0.0, 0.90, 0.85, 0.0])
	var splash_ramp := _grad([0.0, 0.12, 1.0], [0.0, 0.85, 0.0])
	# Chimney exhaust / steam: long, slow, soft and overlapping so it reads as
	# one thinning plume behind the locomotive.
	_exhaust = _mk_p("Exhaust", [110, 70, 34], 110, 5.0, 1.0, 1.5, smoke_ramp)
	_exhaust.emission_sphere_radius = 0.22
	_exhaust.spread = 11.0
	_exhaust.direction = Vector3(0, 1, 0)
	_exhaust.initial_velocity_min = 1.7
	_exhaust.initial_velocity_max = 2.6
	_exhaust.gravity = Vector3(0, 0.5, 0)
	_exhaust.angle_min = 0.0
	_exhaust.angle_max = 360.0
	_exhaust.angular_velocity_min = -10.0
	_exhaust.angular_velocity_max = 10.0
	_exhaust.color = Color(0.40, 0.40, 0.43, 0.9)
	# Smoke from under the locomotive (auxiliary exhaust and hot air at the bogies).
	_under_smoke = _mk_p("UnderSmoke", [40, 26, 12], 40, 1.9, 0.5, 0.75, smoke_ramp)
	_under_smoke.emission_shape = CPUParticles3D.EMISSION_SHAPE_BOX
	_under_smoke.emission_box_extents = Vector3(0.55, 0.12, 0.85)
	_under_smoke.spread = 50.0
	_under_smoke.initial_velocity_min = 0.6
	_under_smoke.initial_velocity_max = 1.6
	_under_smoke.gravity = Vector3(0, 0.35, 0)
	_under_smoke.color = Color(0.52, 0.52, 0.55, 0.75)
	# Wheel dust (dry) / rail spray (wet): two emitters under the two bogies.
	for nm in ["WheelDustA", "WheelDustB"]:
		var d := _mk_p(nm, [22, 18, 10], 22, 0.95, 0.35, 0.62, spray_ramp)
		d.emission_sphere_radius = 0.18
		d.spread = 68.0
		d.gravity = Vector3(0, -1.2, 0)
		d.initial_velocity_min = 0.7
		d.initial_velocity_max = 2.0
		_dust.append(d)
	# Brake dust from the wheels when the brakes are applied.
	_brake_dust = _mk_p("BrakeDust", [18, 14, 8], 18, 1.35, 0.4, 0.72, brake_ramp)
	_brake_dust.emission_sphere_radius = 0.2
	_brake_dust.spread = 60.0
	_brake_dust.gravity = Vector3(0, -0.3, 0)
	_brake_dust.initial_velocity_min = 0.4
	_brake_dust.initial_velocity_max = 1.3
	_brake_dust.color = Color(0.45, 0.41, 0.37, 0.9)
	# Leaf and coal flecks blowing about beside the track.
	_debris = _mk_p("Debris", [30, 24, 12], 30, 3.2, 0.07, 0.13, debris_ramp, true)
	_debris.emission_shape = CPUParticles3D.EMISSION_SHAPE_BOX
	_debris.emission_box_extents = Vector3(9.0, 0.03, 9.0)
	_debris.spread = 180.0
	_debris.gravity = Vector3(0.2, -0.35, 0.1)
	_debris.initial_velocity_min = 0.5
	_debris.initial_velocity_max = 1.8
	_debris.damping_min = 0.1
	_debris.damping_max = 0.3
	_debris.angular_velocity_min = -200.0
	_debris.angular_velocity_max = 200.0
	_debris.particle_flag_rotate_y = true
	_debris.color_ramp = debris_ramp
	_debris.color = Color(0.50, 0.40, 0.20, 1.0)
	# Rain: thin streaks, only when weather is rain.
	var qmat := StandardMaterial3D.new()
	qmat.shading_mode = BaseMaterial3D.SHADING_MODE_UNSHADED
	qmat.transparency = BaseMaterial3D.TRANSPARENCY_ALPHA
	qmat.albedo_color = Color(0.78, 0.84, 0.92, 0.26)
	qmat.cull_mode = BaseMaterial3D.CULL_DISABLED
	qmat.disable_receive_shadows = true
	var qm := QuadMesh.new()
	qm.size = Vector2(0.011, 0.42)
	qm.material = qmat
	_rain = CPUParticles3D.new()
	_rain.name = "Rain"
	_rain.mesh = qm
	_rain.amount = 420
	_rain.lifetime = 0.75
	_rain.local_coords = false
	_rain.emission_shape = CPUParticles3D.EMISSION_SHAPE_BOX
	_rain.emission_box_extents = Vector3(16.0, 0.5, 16.0)
	_rain.direction = Vector3(0.06, -1.0, 0.02)
	_rain.spread = 2.0
	_rain.gravity = Vector3(0, -12.0, 0)
	_rain.initial_velocity_min = 8.0
	_rain.initial_velocity_max = 12.0
	_rain.particle_flag_align_y = true
	_rain.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	_rain.emitting = false
	add_child(_rain)
	_part_base[_rain] = [700, 420, 240]
	# Rain splashes where drops hit the ground near the camera.
	_splash = _mk_p("RainSplash", [180, 110, 56], 180, 0.34, 0.11, 0.20, splash_ramp, false)
	_splash.emission_shape = CPUParticles3D.EMISSION_SHAPE_BOX
	_splash.emission_box_extents = Vector3(7.0, 0.02, 7.0)
	_splash.spread = 30.0
	_splash.initial_velocity_min = 1.4
	_splash.initial_velocity_max = 3.0
	_splash.gravity = Vector3(0, -9.0, 0)
	_splash.damping_min = 0.2
	_splash.damping_max = 0.5
	_splash.angle_min = 0.0
	_splash.angle_max = 360.0
	_splash.angular_velocity_min = 0.0
	_splash.angular_velocity_max = 0.0
	_splash.color = Color(0.84, 0.89, 0.96, 0.55)
	# Rain splashes on the train roof and body.
	_train_splash = _mk_p("RainTrainSplash", [56, 34, 16], 56, 0.28, 0.10, 0.18, splash_ramp, false)
	_train_splash.emission_shape = CPUParticles3D.EMISSION_SHAPE_BOX
	_train_splash.emission_box_extents = Vector3(1.05, 0.12, 8.0)
	_train_splash.spread = 38.0
	_train_splash.initial_velocity_min = 1.0
	_train_splash.initial_velocity_max = 2.4
	_train_splash.gravity = Vector3(0, -8.0, 0)
	_train_splash.color = Color(0.86, 0.90, 0.96, 0.55)
	# Snow: soft white flakes, only when the weather state has snow.
	var smat := _sprite_mat(false)
	smat.albedo_texture = WorldLook.puff_texture()
	smat.albedo_color = Color(0.96, 0.97, 1.0, 0.85)
	var sm := QuadMesh.new()
	sm.size = Vector2(0.06, 0.06)
	sm.material = smat
	_snow = CPUParticles3D.new()
	_snow.name = "Snow"
	_snow.mesh = sm
	_snow.amount = 440
	_snow.lifetime = 5.5
	_snow.local_coords = false
	_snow.emission_shape = CPUParticles3D.EMISSION_SHAPE_BOX
	_snow.emission_box_extents = Vector3(18.0, 5.0, 18.0)
	_snow.direction = Vector3(0.12, -1.0, 0.04)
	_snow.spread = 22.0
	_snow.gravity = Vector3(0.4, -1.6, 0.1)
	_snow.initial_velocity_min = 0.8
	_snow.initial_velocity_max = 1.8
	_snow.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	_snow.emitting = false
	add_child(_snow)
	_part_base[_snow] = [750, 440, 220]
	_apply_particle_budget()


# Set particle counts from the quality preset and the Particles setting, under
# a hard cap: 1400 on High, 900 on Medium, none on Low or Off.
func _apply_particle_budget() -> void:
	if _part_base.is_empty():
		return
	var mode: float = 1.0
	if particles_mode == "Reduced":
		mode = 0.5
	elif particles_mode == "Off":
		mode = 0.0
	var allowed: bool = (not _master_off) and (not _post_off) and quality != "Low" and mode > 0.0
	var hi: bool = quality == "High"
	var budget: float = 1400.0 if hi else 900.0
	var sum: float = 0.0
	if allowed:
		for p in _part_base:
			var b: Array = _part_base[p]
			sum += float(b[0] if hi else b[1])
	var scale: float = minf(1.0, budget / maxf(sum, 1.0))
	_part_total = 0
	for p in _part_base:
		var cp: CPUParticles3D = p
		var n: int = 0
		if allowed:
			var bb: Array = _part_base[p]
			var base: float = float(bb[0] if hi else bb[1])
			if particles_mode == "Reduced":
				base = minf(base, float(bb[2]))
			n = int(round(base * mode * scale))
		cp.amount = clampi(n, 1, 2000)
		if n <= 0:
			cp.emitting = false
		_part_total += n


func _particles_allowed() -> bool:
	return quality != "Low" and particles_mode != "Off" and not _master_off and not _post_off


func particle_report() -> Dictionary:
	return {"mode": particles_mode, "total": _part_total, "capped": 1400 if quality == "High" else 900,
		"exhaust": _exhaust.amount if _exhaust != null else 0,
		"under": _under_smoke.amount if _under_smoke != null else 0,
		"dust": (_dust[0] as CPUParticles3D).amount if _dust.size() > 0 else 0,
		"brake": _brake_dust.amount if _brake_dust != null else 0,
		"debris": _debris.amount if _debris != null else 0,
		"rain": _rain.amount if _rain != null else 0,
		"splash": _splash.amount if _splash != null else 0,
		"train_splash": _train_splash.amount if _train_splash != null else 0,
		"snow": _snow.amount if _snow != null else 0}


# ------------------------------------------------------------------- lights --
# Real local lights from the world: signal aspects (warm red/amber glow at the
# signal head) and platform lamp heads (warm white, on at dusk and night).
func _refresh_marks() -> void:
	if main == null or main.get("world") == null:
		return
	var ws: Dictionary = main.world.scenery_info()
	_sig_marks = ws.get("signal_marks", [])
	_lamp_marks = ws.get("lamp_marks", [])


func _build_lights() -> void:
	_refresh_marks()
	for i in range(24):
		var l := OmniLight3D.new()
		l.name = "SignalLight%d" % i
		l.light_color = Color(1.0, 0.38, 0.20)
		l.light_energy = 0.0
		l.omni_range = 8.5
		l.omni_attenuation = 1.4
		l.shadow_enabled = false
		l.light_volumetric_fog_energy = 0.0
		l.visible = false
		add_child(l)
		_sig_lights.append(l)
	for i in range(16):
		# Downward spot from the lamp head: gives a real pool on the platform
		# and a visible cone of light in mist, rain and dusk.
		var l := SpotLight3D.new()
		l.name = "PlatformLamp%d" % i
		l.light_color = Color(1.0, 0.83, 0.58)
		l.light_energy = 0.0
		l.spot_range = 15.0
		l.spot_angle = 54.0
		l.spot_attenuation = 1.2
		l.spot_angle_attenuation = 0.9
		l.rotation_degrees = Vector3(-90.0, 0.0, 0.0)
		l.shadow_enabled = false
		l.light_volumetric_fog_energy = 0.0
		l.visible = false
		add_child(l)
		_lamp_lights.append(l)
		# Small warm glow at the lantern itself so the lamp head and its glass
		# light up at dusk and in mist, instead of only the pool below.
		var g := OmniLight3D.new()
		g.name = "PlatformLampGlow%d" % i
		g.light_color = Color(1.0, 0.80, 0.52)
		g.light_energy = 0.0
		g.omni_range = 5.0
		g.omni_attenuation = 1.4
		g.shadow_enabled = false
		g.light_volumetric_fog_energy = 0.0
		g.visible = false
		add_child(g)
		_lamp_glows.append(g)


func _nearest_marks(marks: Array, cam: Vector3, count: int, y_off: float) -> Array:
	var out: Array = []
	for m in marks:
		var p := Vector3(float(m.get("x", 0.0)), float(m.get("y", 0.0)) + y_off, float(m.get("z", 0.0)))
		var d: float = p.distance_squared_to(cam)
		out.append([d, p])
	out.sort_custom(func(a, b): return float(a[0]) < float(b[0]))
	return out.slice(0, mini(count, out.size()))


func _update_local_lights(delta: float, cam: Camera3D) -> void:
	if lights_off:
		return
	if cam == null or (_sig_lights.is_empty() and _lamp_lights.is_empty()):
		return
	_marks_t -= delta
	if _marks_t <= 0.0:
		_marks_t = 1.5
		_refresh_marks()
	var wv = nodes.get("weather", null)
	var st: Dictionary = WorldLook.state(hour, wv if wv is Dictionary else null)
	_night = float(st["night"])
	var cloud: float = float(st["cloud_cover"])
	var el: float = float(st["sun_el_deg"])
	var dark: float = smoothstep(8.0, 0.0, el)
	# Lamps switch on in mist, fog, rain and snow as well as at dusk and night.
	var wx_air := 0.0
	if wv is Dictionary:
		wx_air = clampf(maxf(float(wv.get("rain_intensity", 0.0)) * 0.62, maxf(float(wv.get("fog", 0.0)) * 0.92, float(wv.get("snow_intensity", 0.0)) * 0.5)), 0.0, 1.0)
	var lamp_on: float = clampf(maxf(maxf(dark, smoothstep(0.18, 0.80, _night + 0.35 * cloud)), wx_air), 0.0, 1.0)
	var sig_e: float = 0.45 + 2.2 * _night
	var vol_on: bool = bool(nodes.get("vol_on", false))
	var lamp_vol: float = 3.4 if vol_on else 0.0
	var sig_vol: float = 1.0 if vol_on else 0.0
	for i in range(_lamp_lights.size()):
		(_lamp_lights[i] as SpotLight3D).light_energy = 4.6 * lamp_on
		(_lamp_lights[i] as SpotLight3D).light_volumetric_fog_energy = lamp_vol
		(_lamp_lights[i] as SpotLight3D).visible = lamp_on > 0.02
	for i in range(_lamp_glows.size()):
		(_lamp_glows[i] as OmniLight3D).light_energy = 1.8 * lamp_on
		(_lamp_glows[i] as OmniLight3D).light_volumetric_fog_energy = 1.2 if vol_on else 0.0
		(_lamp_glows[i] as OmniLight3D).visible = lamp_on > 0.02
	for i in range(_sig_lights.size()):
		(_sig_lights[i] as OmniLight3D).light_energy = sig_e
		(_sig_lights[i] as OmniLight3D).light_volumetric_fog_energy = sig_vol
	_lights_t -= delta
	var cpos: Vector3 = cam.global_position
	if _lights_t > 0.0 and _lights_cam.distance_to(cpos) < 3.0:
		return
	_lights_t = 0.35
	_lights_cam = cpos
	var near_sig: Array = _nearest_marks(_sig_marks, cpos, _sig_lights.size(), 4.05)
	for i in range(_sig_lights.size()):
		var l: OmniLight3D = _sig_lights[i]
		if i < near_sig.size() and float(near_sig[i][0]) < 150.0 * 150.0:
			l.global_position = near_sig[i][1]
			l.visible = true
		else:
			l.visible = false
	var near_lamp: Array = _nearest_marks(_lamp_marks, cpos, _lamp_lights.size(), 0.0)
	for i in range(_lamp_lights.size()):
		var l: SpotLight3D = _lamp_lights[i]
		var gl: OmniLight3D = _lamp_glows[i]
		if i < near_lamp.size() and float(near_lamp[i][0]) < 180.0 * 180.0 and lamp_on > 0.02:
			l.global_position = near_lamp[i][1]
			l.visible = true
			gl.global_position = near_lamp[i][1] + Vector3(0.0, 0.18, 0.0)
			gl.visible = true
		else:
			l.visible = false
			gl.visible = false


func set_planar_enabled(on: bool) -> void:
	_no_planar = not on
	set_quality(quality)
	if not _planar_on:
		for r in mats.get("refl", []):
			(r["mat"] as ShaderMaterial).set_shader_parameter("refl_strength", 0.0)


# ------------------------------------------------------------------- quality --
func set_quality(q: String) -> void:
	quality = q if ["Low", "Medium", "High"].has(q) else "Medium"
	_planar_on = quality != "Low" and not _no_planar and not WorldLook.reflections_off()
	if _vp != null:
		_vp.render_target_update_mode = SubViewport.UPDATE_ONCE if _planar_on else SubViewport.UPDATE_DISABLED
		_vp.scaling_3d_scale = 0.7 if quality == "High" else 0.5
		_vp.size = Vector2i(960, 540) if quality == "High" else Vector2i(640, 360)
	_refl_toggle = false
	for f in mats.get("foliage", []):
		(f as ShaderMaterial).set_shader_parameter("backlight_strength", 0.0 if quality == "Low" else (0.66 if quality == "High" else 0.52))
	for r in mats.get("sss", []):
		var sv: float = 0.0 if quality == "Low" else float(r["high"] if quality == "High" else r["med"])
		(r["mat"] as ShaderMaterial).set_shader_parameter("sss_strength", sv)
	_apply_flags()
	_apply_wetness(true)


func _apply_wetness(force: bool = false) -> void:
	var wv: float = wetness
	var sv: float = snow_cover
	for r in mats.get("wet", []):
		var m: ShaderMaterial = r["mat"]
		m.set_shader_parameter("wetness", clampf(wv * float(r["wet"]), 0.0, 1.0))
		if m.shader != null and m.shader.code.find("uniform float snow") >= 0:
			m.set_shader_parameter("snow", sv)
	for r in [mats.get("rail", null)]:
		if r != null:
			(r as ShaderMaterial).set_shader_parameter("wetness", wv)
	TrainLook.set_wetness(clampf(wv, 0.0, 1.0))


func _apply_weather_state(w: Dictionary, surf = {}) -> void:
	weather = str(w.get("kind", "Clear")).to_lower()
	rain_intensity = clampf(float(w.get("rain_intensity", 0.0)), 0.0, 1.0)
	snow_intensity = clampf(float(w.get("snow_intensity", 0.0)), 0.0, 1.0)
	_snow_intensity = snow_intensity
	_rain_target = rain_intensity
	_wet_target = clampf(float(surf.get("wet", 0.0)), 0.0, 1.0) if surf is Dictionary else (rain_intensity if rain_intensity > 0.04 else 0.0)
	_snow_target = clampf(float(surf.get("snow", w.get("snow_cover", 0.0))), 0.0, 1.0) if surf is Dictionary else clampf(float(w.get("snow_cover", 0.0)), 0.0, 1.0)


# ------------------------------------------------------------------- process --
func _process(delta: float) -> void:
	if world == null or session == null or not is_instance_valid(world) or not is_instance_valid(session):
		return
	if session.sim == null:
		return
	_frame += 1
	_update_layers(delta)
	# Time and weather: the conditions choice drives sky, sun, fog, exposure,
	# HDRI, air, wetness and snow. Fall back to the session clock when absent.
	if main != null and main.get("conditions") != null and not main.conditions.weather_state.is_empty():
		var cond = main.conditions
		hour = fposmod(float(cond.time.get("local_time", 0.0)), 24.0)
		nodes["cur_hour"] = hour
		_apply_weather_state(cond.weather_state, cond.surface)
		WorldLook.apply_conditions(nodes, hour, cond.weather_state, cond.surface)
	else:
		hour = fposmod(float(session.clock_s) / 3600.0, 24.0)
		nodes["cur_hour"] = hour
		WorldLook.apply_time(nodes, hour)
	# Wetness and snow ease toward the weather target.
	if absf(wetness - _wet_target) > 0.001:
		wetness = move_toward(wetness, _wet_target, delta * 0.45)
		_apply_wetness()
	if absf(snow_cover - _snow_target) > 0.001:
		snow_cover = move_toward(snow_cover, _snow_target, delta * 0.6)
		_apply_wetness()
	var cam: Camera3D = get_viewport().get_camera_3d()
	_update_particles(delta, cam)
	_update_blur(delta)
	_update_grade(delta)
	_update_local_lights(delta, cam)
	_update_reflection(cam)


func _update_layers(delta: float) -> void:
	_scan_t -= delta
	if _scan_t > 0.0:
		return
	_scan_t = 0.6
	_water_nodes.clear()
	for tile in world.get_children():
		for ch in tile.get_children():
			if ch is MeshInstance3D and str(ch.name).begins_with("SceneryWater"):
				var mi: MeshInstance3D = ch
				if mi.layers != 2:
					mi.layers = 2
				if mi.mesh != null and mi.mesh.get_surface_count() > 0:
					_water_nodes.append(mi)


func _water_plane_near(cpos: Vector3) -> float:
	var best := -1.0e9
	for n in _water_nodes:
		if not is_instance_valid(n):
			continue
		var mi: MeshInstance3D = n
		var ab: AABB = mi.get_aabb()
		var gt: Transform3D = mi.global_transform
		if gt != Transform3D.IDENTITY:
			ab = gt * ab
		var top: float = ab.end.y
		var margin := 30.0
		if cpos.x > ab.position.x - margin and cpos.x < ab.end.x + margin and cpos.z > ab.position.z - margin and cpos.z < ab.end.z + margin:
			if absf(cpos.y - top) < 80.0 and top > best:
				best = top
	return best


func _update_reflection(cam: Camera3D) -> void:
	var refl_list: Array = mats.get("refl", [])
	if refl_list.is_empty():
		return
	if cam == null or not _planar_on or WorldLook.reflections_off():
		for r in refl_list:
			(r["mat"] as ShaderMaterial).set_shader_parameter("refl_strength", 0.0)
		RenderingServer.global_shader_parameter_set("refl_plane_y", -1.0e9)
		return
	var cpos: Vector3 = cam.global_position
	var water_y: float = _water_plane_near(cpos)
	var wet_ok: bool = wetness > 0.05
	var plane_y := 0.0
	var use_water := false
	if water_y > -1.0e8 and cpos.y > water_y + 0.15:
		plane_y = water_y
		use_water = true
	elif wet_ok:
		plane_y = float(world.ground_height(cpos.x, cpos.z)) - 0.02
	else:
		for r in refl_list:
			(r["mat"] as ShaderMaterial).set_shader_parameter("refl_strength", 0.0)
		RenderingServer.global_shader_parameter_set("refl_plane_y", -1.0e9)
		return
	if cpos.y <= plane_y + 0.05:
		for r in refl_list:
			(r["mat"] as ShaderMaterial).set_shader_parameter("refl_strength", 0.0)
		RenderingServer.global_shader_parameter_set("refl_plane_y", -1.0e9)
		return
	# Mirror camera across the plane.
	var t: Transform3D = cam.global_transform
	var mp := Vector3(cpos.x, 2.0 * plane_y - cpos.y, cpos.z)
	var fwd: Vector3 = -t.basis.z
	var mfwd := Vector3(fwd.x, -fwd.y, fwd.z)
	var up: Vector3 = t.basis.y
	var mup := Vector3(up.x, -up.y, up.z)
	if mfwd.normalized().cross(mup.normalized()).length() < 0.01:
		mup = Vector3(mup.x + 0.05, mup.y, mup.z)
	_mcam.global_transform = Transform3D(Basis.looking_at(mfwd.normalized(), mup.normalized()), mp)
	_mcam.fov = cam.fov
	_mcam.near = maxf(0.06, cam.near)
	_mcam.far = cam.far
	_mcam.current = true
	RenderingServer.global_shader_parameter_set("refl_plane_y", plane_y)
	# Medium refreshes the mirror every second frame: half the cost.
	_refl_toggle = not _refl_toggle
	if quality == "Medium" and not _refl_toggle:
		_vp.render_target_update_mode = SubViewport.UPDATE_DISABLED
		return
	_vp.render_target_update_mode = SubViewport.UPDATE_ONCE
	var mat4: Projection = _mcam.get_camera_projection() * Projection(_mcam.global_transform.affine_inverse())
	var rtex: Texture2D = _vp.get_texture()
	for r in refl_list:
		var m: ShaderMaterial = r["mat"]
		m.set_shader_parameter("refl_tex", rtex)
		m.set_shader_parameter("refl_matrix", mat4)
		if str(r["kind"]) == "water":
			m.set_shader_parameter("refl_strength", 0.88 if use_water else 0.0)
		else:
			m.set_shader_parameter("refl_strength", 1.0 if (wet_ok and not use_water) else 0.0)


func _update_blur(delta: float) -> void:
	var kmh: float = float(session.sim.speed_kmh())
	# Camera swing: angular speed of the view direction (mouse look, camera
	# changes, cab look) feeds a small extra blur.
	var swing := 0.0
	var cam: Camera3D = get_viewport().get_camera_3d()
	if cam != null:
		var fwd: Vector3 = -cam.global_transform.basis.z
		if _prev_cam_init:
			var ang: float = _prev_cam_fwd.angle_to(fwd)
			var rate: float = rad_to_deg(ang) / maxf(delta, 0.001)
			swing = clampf(rate / 160.0, 0.0, 1.0)
		_prev_cam_fwd = fwd
		_prev_cam_init = true
	var blur_on: bool = motion_blur_on and quality != "Low" and not _master_off and not _post_off and not capture_clean
	var target := 0.0
	if blur_on:
		var t: float = clampf((kmh - 18.0) / 150.0, 0.0, 1.0)
		target = t * 0.022 + swing * 0.011
		if str(session.camera_mode) == "cab":
			target *= 0.45
		elif str(session.camera_mode) == "side":
			target *= 0.7
		target = minf(target, 0.032)
	_blur_strength = lerpf(_blur_strength, target, clampf(delta * 5.0, 0.0, 1.0))
	if _blur_fx != null:
		# Zero strength passes every pixel through unchanged.
		_blur_fx.strength = _blur_strength if blur_on else 0.0
		if cam != null:
			# Focus of expansion: where the direction of travel lies on
			# screen. The blur spreads near pixels sideways away from it.
			var vp_sz: Vector2 = get_viewport().get_visible_rect().size
			var fp: Vector2 = cam.unproject_position(cam.global_position - cam.global_transform.basis.z * 300.0)
			_blur_fx.center = Vector2(clampf(fp.x / maxf(vp_sz.x, 1.0), 0.15, 0.85), clampf(fp.y / maxf(vp_sz.y, 1.0), 0.15, 0.85))
			_blur_fx.cam_near = cam.near


# Final grade: colour follows time and weather, vignette and grain follow the
# Film look option. Off on Low, when the master proof switch is on, or OW_FX_OFF.
func _update_grade(_delta: float) -> void:
	if _grade_mat == null or _grade_layer == null:
		return
	var wv: Dictionary = {}
	if main != null and main.get("conditions") != null and not main.conditions.weather_state.is_empty():
		wv = main.conditions.weather_state
	var g: Dictionary = WorldLook.grade_for(hour, wv, quality)
	var en: bool = grade_enabled and quality != "Low" and not _master_off and not _post_off and OS.get_environment("OW_GRADE_OFF") != "1"
	var film: bool = film_look_on and en
	_grade_mat.set_shader_parameter("enabled", 1.0 if en else 0.0)
	_grade_mat.set_shader_parameter("gain", g["gain"])
	_grade_mat.set_shader_parameter("lift", g["lift"])
	_grade_mat.set_shader_parameter("contrast", float(g["contrast"]))
	_grade_mat.set_shader_parameter("saturation", float(g["saturation"]))
	_grade_mat.set_shader_parameter("vignette", float(g["vignette"]) if film else 0.0)
	_grade_mat.set_shader_parameter("grain", float(g["grain"]) if film else 0.0)
	_grade_mat.set_shader_parameter("time_s", fposmod(float(Time.get_ticks_msec()) / 1000.0, 100.0))
	_grade_layer.visible = en


func effects_report() -> Dictionary:
	var g: Dictionary = WorldLook.grade_for(hour, (main.conditions.weather_state if main != null and main.get("conditions") != null else {}), quality)
	return {"air": float(nodes.get("air", 0.0)), "vol_on": bool(nodes.get("vol_on", false)),
		"vol_density": float(nodes.get("vol_density", 0.0)), "vol_length": (nodes.get("env", null).environment.volumetric_fog_length if nodes.get("env", null) != null else 0.0),
		"sun_vol": (nodes.get("sun", null).light_volumetric_fog_energy if nodes.get("sun", null) != null else 0.0),
		"lamp_vol": (3.4 if bool(nodes.get("vol_on", false)) else 0.0),
		"grade_on": grade_enabled and quality != "Low" and not _master_off and not _post_off and OS.get_environment("OW_GRADE_OFF") != "1",
		"film": film_look_on and not _master_off and not _post_off and quality != "Low",
		"gain": g["gain"], "lift": g["lift"], "contrast": float(g["contrast"]), "saturation": float(g["saturation"]),
		"vignette": float(g["vignette"]), "grain": float(g["grain"]),
		"motion_blur": motion_blur_on and quality != "Low" and not _master_off and not _post_off and not capture_clean,
		"blur_strength": _blur_strength, "capture_clean": capture_clean,
		"particles": particle_report(), "light_shafts": light_shafts_on and not _master_off and not _post_off}


func _lead_top() -> float:
	if _top_cached > 0.0:
		return _top_cached
	var top := 3.8
	if session != null and session.rig != null and session.rig.lead_vehicle != null:
		for c in session.rig.lead_vehicle.get_children():
			if c is MeshInstance3D and c.mesh != null:
				var ab: AABB = c.get_aabb()
				top = maxf(top, ab.end.y)
	_top_cached = top
	return top


func _ground_near(cam: Camera3D, x: float, z: float) -> float:
	var gy: float = float(world.ground_height(x, z))
	if cam != null and gy > cam.global_position.y - 0.2:
		gy = cam.global_position.y - 1.6
	return gy


func _update_particles(_delta: float, cam: Camera3D) -> void:
	if session.rig == null or session.rig.lead_vehicle == null:
		return
	var rig_vis: bool = (session.rig as Node3D).visible
	var lt: Transform3D = session.rig.lead_vehicle.global_transform
	var info: Dictionary = session.info
	var cab := str(info.get("cab", ""))
	var ll := 18.0
	if info.has("vehicles") and (info["vehicles"] as Array).size() > 0:
		ll = float(info["vehicles"][0]["length_m"])
	var kmh: float = float(session.sim.speed_kmh())
	var thr: int = int(session.sim.get_throttle())
	var brk: float = float(session.sim.get_brake())
	var diesel: bool = ["hst", "class66", "class158", "class08"].has(cab)
	var power: float = clampf((float(thr) - 1.0) / 6.0, 0.0, 1.0)
	var allow: bool = _particles_allowed()
	var ws: Dictionary = {}
	if main != null and main.get("conditions") != null:
		ws = main.conditions.weather_state
	var wms: float = clampf(float(ws.get("wind_ms", 2.0)), 0.0, 20.0)
	var wdeg: float = deg_to_rad(float(ws.get("wind_dir_deg", 250.0)))
	var wind := Vector3(-sin(wdeg), 0.0, -cos(wdeg)) * (wms * 0.32)
	var wet_amb: bool = wetness > 0.12 or weather == "rain" or weather == "heavy rain" or _rain_target > 0.05
	var rain_on: bool = (weather == "rain" or weather == "heavy rain" or _rain_target > 0.05)
	# Chimney smoke (diesel) or steam (other locomotives).
	if _exhaust != null:
		var top: float = _lead_top()
		_exhaust.global_transform = Transform3D(lt.basis, lt * Vector3(0.0, top + 0.12, 0.10 * ll))
		_exhaust.emitting = allow and rig_vis
		_exhaust.gravity = Vector3(wind.x, 0.5, wind.z)
		if diesel:
			var dark: float = lerpf(0.44, 0.15, power)
			_exhaust.color = Color(dark, dark, dark * 1.06, 0.9)
			_exhaust.initial_velocity_min = 1.6 + 0.8 * power
			_exhaust.initial_velocity_max = 2.7 + 2.0 * power
			_exhaust.scale_amount_max = 1.45 + 0.35 * power
			_exhaust.scale_amount_min = 1.0 + 0.15 * power
		else:
			_exhaust.color = Color(0.86, 0.87, 0.90, 1.0)
			_exhaust.initial_velocity_min = 2.4
			_exhaust.initial_velocity_max = 4.0
			_exhaust.scale_amount_max = 1.7
	# Smoke from under the locomotive.
	if _under_smoke != null:
		_under_smoke.global_transform = Transform3D(lt.basis, lt * Vector3(0.0, 0.42, ll * 0.30))
		_under_smoke.emitting = allow and rig_vis and diesel and (power > 0.12 or thr >= 3)
		_under_smoke.gravity = Vector3(wind.x, 0.32, wind.z)
		_under_smoke.color = Color(0.5, 0.5, 0.53, 0.62 + 0.2 * power)
		_under_smoke.initial_velocity_max = 1.1 + 1.3 * power
	# Wheel dust (dry) or rail spray (wet, grows with speed).
	var want_dust: bool = allow and rig_vis and kmh > 8.0
	var spray: float = clampf((kmh - 25.0) / 95.0, 0.0, 1.0)
	for i in range(_dust.size()):
		var d: CPUParticles3D = _dust[i]
		var zoff: float = clampf(ll * 0.33 * (1.0 if i == 0 else -1.0), -ll * 0.42, ll * 0.42)
		d.global_transform = Transform3D(lt.basis, lt * Vector3(0.0, 0.30, zoff))
		d.emitting = want_dust
		if wet_amb:
			d.color = Color(0.82, 0.87, 0.93, 0.50 + 0.28 * spray)
			d.gravity = Vector3(0.0, -2.0, 0.0)
			d.initial_velocity_min = 0.9 + 0.9 * spray
			d.initial_velocity_max = 2.2 + 2.2 * spray
			d.scale_amount_max = 0.62 + 0.5 * spray
		else:
			d.color = Color(0.56, 0.53, 0.48, 0.20 + 0.22 * clampf(kmh / 90.0, 0.0, 1.0))
			d.gravity = Vector3(0.0, -1.2, 0.0)
			d.initial_velocity_min = 0.6
			d.initial_velocity_max = 1.8
			d.scale_amount_max = 0.62
	# Brake dust from the wheels.
	if _brake_dust != null:
		var bz: float = clampf(ll * 0.30, 2.0, 7.0)
		_brake_dust.global_transform = Transform3D(lt.basis, lt * Vector3(0.0, 0.32, bz))
		_brake_dust.emitting = allow and rig_vis and brk > 0.12 and kmh > 3.0
		_brake_dust.gravity = Vector3(wind.x * 0.6, -0.32, wind.z * 0.6)
	# Leaf and coal debris beside the line (around the camera, at ground level).
	if _debris != null:
		_debris.emitting = allow and cam != null
		if cam != null:
			var cf: Vector3 = -cam.global_transform.basis.z
			cf.y = 0.0
			if cf.length() < 0.01:
				cf = Vector3(0, 0, 1)
			cf = cf.normalized()
			var cr: Vector3 = cam.global_transform.basis.x
			var dp: Vector3 = cam.global_position + cf * 8.0 + cr * 5.5
			_debris.global_position = Vector3(dp.x, _ground_near(cam, dp.x, dp.z) + 0.06, dp.z)
			_debris.gravity = Vector3(wind.x * 1.2 + 0.12, -0.22, wind.z * 1.2 + 0.06)
			_debris.direction = Vector3(wind.x + 0.5, 0.0, wind.z + 0.35) if (wind.length() > 0.05) else Vector3(1, 0, 0.4)
			_debris.color = Color(0.52, 0.42, 0.20, 1.0) if (int(hour * 7.0) % 3) != 0 else Color(0.22, 0.20, 0.18, 1.0)
	# Rain streaks and ground splashes.
	if _rain != null:
		_rain.emitting = rain_on and allow and cam != null
		if cam != null:
			var ct: Transform3D = cam.global_transform
			var f: Vector3 = -ct.basis.z
			f.y = 0.0
			if f.length() < 0.01:
				f = Vector3(0, 0, 1)
			f = f.normalized()
			_rain.global_position = ct.origin + f * 7.0 + Vector3(0.0, 8.5, 0.0)
	if _splash != null:
		_splash.emitting = rain_on and allow and cam != null
		if cam != null:
			var cp: Vector3 = cam.global_position
			_splash.global_position = Vector3(cp.x, _ground_near(cam, cp.x, cp.z) + 0.06, cp.z)
	if _train_splash != null:
		_train_splash.global_transform = Transform3D(lt.basis, lt * Vector3(0.0, _lead_top() - 0.3, 0.0))
		_train_splash.emitting = rain_on and allow and rig_vis and kmh > 3.0
	# Snow.
	if _snow != null:
		_snow.emitting = _snow_intensity > 0.05 and allow and cam != null
		if _snow.emitting and cam != null:
			var ct2: Transform3D = cam.global_transform
			var f2: Vector3 = -ct2.basis.z
			f2.y = 0.0
			if f2.length() < 0.01:
				f2 = Vector3(0, 0, 1)
			f2 = f2.normalized()
			_snow.global_position = ct2.origin + f2 * 6.0 + Vector3(0.0, 6.0, 0.0)
