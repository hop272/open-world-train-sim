extends Node
# WorldFx: runtime photo-look effects for the Open World scene.
#  * planar reflection (mirror camera into a SubViewport, used by water and by
#    wet ground puddles);
#  * light motion blur at speed (canvas layer under the HUD, so UI stays sharp);
#  * particles: locomotive exhaust, wheel dust / spray and rain (weather=rain);
#  * wetness control for rain weather;
#  * time of day: sun, sky light, HDRI sky, fog and exposure follow the clock.
# Every effect follows the Low / Medium / High quality preset and switches off.

const WorldLook = preload("res://core/world_look.gd")
const TrainLook = preload("res://core/train_look.gd")
const BLUR_SHADER := "res://core/shaders/motion_blur.gdshader"
const SHARPEN_SHADER := "res://core/shaders/sharpen.gdshader"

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
var _blur_layer: CanvasLayer
var _blur_mat: ShaderMaterial
var _blur_strength := 0.0
var _exhaust: CPUParticles3D
var _dust: Array = []
var _rain: CPUParticles3D
var _snow: CPUParticles3D
var _sharpen_layer: CanvasLayer
var _sharpen_mat: ShaderMaterial
var sharpen_on := true
var sharpen_amount := 0.35
var _top_cached := 0.0
var _sig_marks: Array = []
var _lamp_marks: Array = []
var _sig_lights: Array = []
var _lamp_lights: Array = []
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


# Options: RCAS sharpening on/off and amount.
func apply_options() -> void:
	if main == null or main.store == null:
		return
	var s: Dictionary = main.store.settings
	sharpen_on = bool(s.get("sharpen", true))
	sharpen_amount = clampf(float(s.get("sharpen_amount", 0.35)), 0.0, 1.0)
	if _sharpen_mat != null:
		_sharpen_mat.set_shader_parameter("strength", sharpen_amount if sharpen_on else 0.0)
	if _sharpen_layer != null:
		_sharpen_layer.visible = sharpen_on and sharpen_amount > 0.001
	var q := str(s.get("quality", "Medium"))
	set_quality(q)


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
	_blur_layer = CanvasLayer.new()
	_blur_layer.name = "MotionBlur"
	_blur_layer.layer = 2
	add_child(_blur_layer)
	var rect := ColorRect.new()
	rect.name = "BlurRect"
	rect.mouse_filter = Control.MOUSE_FILTER_IGNORE
	rect.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	_blur_mat = ShaderMaterial.new()
	_blur_mat.shader = load(BLUR_SHADER)
	_blur_mat.set_shader_parameter("strength", 0.0)
	rect.material = _blur_mat
	_blur_layer.add_child(rect)
	_blur_layer.visible = false


# ----------------------------------------------------------------- particles --
func _curve(a: float, b: float) -> Curve:
	var c := Curve.new()
	c.max_value = 2.0
	c.add_point(Vector2(0.0, a))
	c.add_point(Vector2(1.0, b))
	return c


func _mk_puff(name_str: String, amount: int, lifetime: float, cmin: float, cmax: float) -> CPUParticles3D:
	var p := CPUParticles3D.new()
	p.name = name_str
	p.mesh = WorldLook.particle_mesh()
	p.amount = amount
	p.lifetime = lifetime
	p.local_coords = false
	p.emission_shape = CPUParticles3D.EMISSION_SHAPE_SPHERE
	p.emission_sphere_radius = 0.35
	p.direction = Vector3(0, 1, 0)
	p.spread = 55.0
	p.gravity = Vector3(0, 0.5, 0)
	p.initial_velocity_min = 1.0
	p.initial_velocity_max = 2.6
	p.scale_amount_min = cmin
	p.scale_amount_max = cmax
	p.scale_amount_curve = _curve(0.35, 1.0)
	p.damping_min = 0.4
	p.damping_max = 1.0
	p.color_ramp = WorldLook._ramp(true)
	p.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	p.emitting = false
	add_child(p)
	return p


func _build_particles() -> void:
	_exhaust = _mk_puff("Exhaust", 24, 4.2, 0.9, 1.6)
	_exhaust.emission_sphere_radius = 0.25
	_exhaust.spread = 20.0
	_exhaust.gravity = Vector3(0, 0.7, 0)
	_exhaust.initial_velocity_min = 2.4
	_exhaust.initial_velocity_max = 3.6
	_exhaust.scale_amount_curve = _curve(0.30, 1.0)
	_exhaust.color_ramp = WorldLook._ramp(false)
	_exhaust.color = Color(0.36, 0.36, 0.38, 0.8)
	var d0 := _mk_puff("WheelDustA", 14, 1.0, 0.25, 0.7)
	d0.emission_sphere_radius = 0.15
	d0.spread = 75.0
	d0.gravity = Vector3(0, -1.2, 0)
	d0.initial_velocity_min = 0.6
	d0.initial_velocity_max = 2.2
	var d1 := _mk_puff("WheelDustB", 14, 1.0, 0.25, 0.7)
	d1.emission_sphere_radius = 0.15
	d1.spread = 75.0
	d1.gravity = Vector3(0, -1.2, 0)
	d1.initial_velocity_min = 0.6
	d1.initial_velocity_max = 2.2
	_dust = [d0, d1]
	# Rain: thin streaks, only when weather is rain.
	var qmat := StandardMaterial3D.new()
	qmat.shading_mode = BaseMaterial3D.SHADING_MODE_UNSHADED
	qmat.transparency = BaseMaterial3D.TRANSPARENCY_ALPHA
	qmat.albedo_color = Color(0.78, 0.84, 0.92, 0.32)
	qmat.cull_mode = BaseMaterial3D.CULL_DISABLED
	qmat.disable_receive_shadows = true
	var qm := QuadMesh.new()
	qm.size = Vector2(0.018, 0.55)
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
	# Snow: soft white flakes, only when the weather state has snow.
	var smat := StandardMaterial3D.new()
	smat.shading_mode = BaseMaterial3D.SHADING_MODE_UNSHADED
	smat.transparency = BaseMaterial3D.TRANSPARENCY_ALPHA
	smat.albedo_color = Color(0.96, 0.97, 1.0, 0.85)
	smat.cull_mode = BaseMaterial3D.CULL_DISABLED
	smat.disable_receive_shadows = true
	smat.billboard_mode = BaseMaterial3D.BILLBOARD_PARTICLES
	var sm := QuadMesh.new()
	sm.size = Vector2(0.055, 0.055)
	sm.material = smat
	_snow = CPUParticles3D.new()
	_snow.name = "Snow"
	_snow.mesh = sm
	_snow.amount = 700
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
		l.visible = false
		add_child(l)
		_sig_lights.append(l)
	for i in range(16):
		var l := OmniLight3D.new()
		l.name = "PlatformLamp%d" % i
		l.light_color = Color(1.0, 0.83, 0.58)
		l.light_energy = 0.0
		l.omni_range = 15.0
		l.omni_attenuation = 1.25
		l.shadow_enabled = false
		l.visible = false
		add_child(l)
		_lamp_lights.append(l)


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
	var lamp_on: float = clampf(maxf(dark, smoothstep(0.18, 0.80, _night + 0.35 * cloud)), 0.0, 1.0)
	var sig_e: float = 0.45 + 2.2 * _night
	for i in range(_lamp_lights.size()):
		(_lamp_lights[i] as OmniLight3D).light_energy = 3.4 * lamp_on
		(_lamp_lights[i] as OmniLight3D).visible = lamp_on > 0.02
	for i in range(_sig_lights.size()):
		(_sig_lights[i] as OmniLight3D).light_energy = sig_e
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
		var l: OmniLight3D = _lamp_lights[i]
		if i < near_lamp.size() and float(near_lamp[i][0]) < 180.0 * 180.0 and lamp_on > 0.02:
			l.global_position = near_lamp[i][1]
			l.visible = true
		else:
			l.visible = false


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
	if _blur_layer != null:
		_blur_layer.visible = quality != "Low"
	if _vp != null:
		_vp.render_target_update_mode = SubViewport.UPDATE_ONCE if _planar_on else SubViewport.UPDATE_DISABLED
		_vp.scaling_3d_scale = 0.7 if quality == "High" else 0.5
		_vp.size = Vector2i(960, 540) if quality == "High" else Vector2i(640, 360)
	_refl_toggle = false
	if _exhaust != null:
		_exhaust.amount = 44 if quality == "High" else (26 if quality == "Medium" else 8)
	for d in _dust:
		(d as CPUParticles3D).amount = 26 if quality == "High" else (16 if quality == "Medium" else 6)
	for f in mats.get("foliage", []):
		(f as ShaderMaterial).set_shader_parameter("backlight_strength", 0.0 if quality == "Low" else (0.62 if quality == "High" else 0.45))
	if _rain != null:
		_rain.amount = 900 if quality == "High" else (420 if quality == "Medium" else 160)
		_rain.emitting = (weather == "rain" or _rain_target > 0.05) and quality != "Low"
	if _snow != null:
		_snow.emitting = _snow_intensity > 0.05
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
	if _rain != null:
		_rain.emitting = rain_intensity > 0.05 and quality != "Low"
	if _snow != null:
		_snow.emitting = snow_intensity > 0.05


# ------------------------------------------------------------------- process --
func _process(delta: float) -> void:
	if world == null or session == null or not is_instance_valid(world) or not is_instance_valid(session):
		return
	if session.sim == null:
		return
	_frame += 1
	_update_layers(delta)
	# Time and weather: the conditions choice drives sky, sun, fog, exposure,
	# HDRI, wetness and snow. Fall back to the session clock when absent.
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
	var target := 0.0
	if quality != "Low":
		var t: float = clampf((kmh - 20.0) / 140.0, 0.0, 1.0)
		target = t * 0.030
		if str(session.camera_mode) == "cab":
			target *= 0.45
		elif str(session.camera_mode) == "side":
			target *= 0.7
	_blur_strength = lerpf(_blur_strength, target, clampf(delta * 5.0, 0.0, 1.0))
	if _blur_mat != null:
		_blur_mat.set_shader_parameter("strength", _blur_strength)
	if _blur_layer != null:
		_blur_layer.visible = quality != "Low" and _blur_strength > 0.0005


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
	var diesel: bool = ["hst", "class66", "class158", "class08"].has(cab)
	if _exhaust != null:
		var top: float = _lead_top()
		_exhaust.global_transform = Transform3D(lt.basis, lt * Vector3(0.0, top + 0.10, 0.10 * ll))
		var on: bool = diesel and quality != "Low" and rig_vis
		_exhaust.emitting = on
		if on:
			if thr >= 4:
				_exhaust.color = Color(0.16, 0.16, 0.17, 0.9)
				_exhaust.initial_velocity_max = 5.4
			else:
				_exhaust.color = Color(0.42, 0.42, 0.45, 0.7)
				_exhaust.initial_velocity_max = 3.0
	var want_dust: bool = kmh > 10.0 and quality != "Low" and rig_vis
	for i in range(_dust.size()):
		var d: CPUParticles3D = _dust[i]
		var zoff: float = clampf(ll * 0.33 * (1.0 if i == 0 else -1.0), -ll * 0.42, ll * 0.42)
		d.global_transform = Transform3D(lt.basis, lt * Vector3(0.0, 0.30, zoff))
		d.emitting = want_dust
		if weather == "rain":
			d.color = Color(0.80, 0.85, 0.90, 0.78)
		else:
			d.color = Color(0.56, 0.53, 0.48, 0.34 if kmh < 60.0 else 0.50)
	if _rain != null:
		var rain_on: bool = (weather == "rain" or _rain_target > 0.05) and quality != "Low" and cam != null
		_rain.emitting = rain_on
		_rain.amount = 900 if quality == "High" else (420 if quality == "Medium" else 160)
		if cam != null:
			var ct: Transform3D = cam.global_transform
			var f: Vector3 = -ct.basis.z
			f.y = 0.0
			if f.length() < 0.01:
				f = Vector3(0, 0, 1)
			f = f.normalized()
			_rain.global_position = ct.origin + f * 7.0 + Vector3(0.0, 8.5, 0.0)
	if _snow != null:
		_snow.emitting = _snow_intensity > 0.05 and quality != "Low" and cam != null
		if _snow.emitting and cam != null:
			_snow.amount = 1100 if quality == "High" else 700
			var ct2: Transform3D = cam.global_transform
			var f2: Vector3 = -ct2.basis.z
			f2.y = 0.0
			if f2.length() < 0.01:
				f2 = Vector3(0, 0, 1)
			f2 = f2.normalized()
			_snow.global_position = ct2.origin + f2 * 6.0 + Vector3(0.0, 6.0, 0.0)
