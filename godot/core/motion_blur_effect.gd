extends CompositorEffect
# Depth-limited motion blur for the 3D view at speed, as a compute pass after
# the 3D transparent pass (before tonemapping). Pixels that do not blur are
# copied back unchanged, and the 2D HUD, minimap, grade and sharpen layers are
# drawn after the 3D pass, so they are never touched.
# Only near lineside pixels that move fast across the screen blur: the offset
# grows with the pixel's distance from the focus of expansion (the direction
# of travel on screen, which is the relative screen motion of the frame) and
# falls to zero with view depth. The far scene, the sky and the track under
# the train stay sharp.
# The color layer is copied to a temporary texture first, so the blur taps
# never read pixels another worker already changed.

const COPY_CODE := "#version 450
layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;
layout(rgba16f, set = 0, binding = 0) uniform image2D src_image;
layout(rgba16f, set = 0, binding = 1) uniform image2D dst_image;
void main() {
	ivec2 px = ivec2(gl_GlobalInvocationID.xy);
	ivec2 size = imageSize(src_image);
	if (px.x >= size.x || px.y >= size.y) {
		return;
	}
	imageStore(dst_image, px, imageLoad(src_image, px));
}
"

const BLUR_CODE := "#version 450
layout(local_size_x = 8, local_size_y = 8, local_size_z = 1) in;
layout(rgba16f, set = 0, binding = 0) uniform image2D src_image;
layout(rgba16f, set = 0, binding = 1) uniform image2D dst_image;
layout(set = 0, binding = 2) uniform sampler2D depth_sampler;
layout(push_constant, std430) uniform Params {
	vec4 screen;
	vec4 focus;
	vec4 extra;
} p;
void main() {
	ivec2 px = ivec2(gl_GlobalInvocationID.xy);
	if (px.x >= int(p.screen.x) || px.y >= int(p.screen.y)) {
		return;
	}
	vec4 base = imageLoad(src_image, px);
	vec2 size = p.screen.xy;
	vec2 uv = (vec2(px) + 0.5) / size;
	// Forward+ depth is reverse-Z: 1 at the near plane, 0 at the sky.
	float d = texture(depth_sampler, uv).r;
	float z = 1.0e6;
	if (d > 0.00001) {
		z = p.screen.w / d;
	}
	float near_w = 1.0 - smoothstep(p.focus.z, p.focus.w, z);
	vec4 out_col = base;
	if (near_w > 0.0005) {
		// Sideways offset from the focus of expansion: small near the travel
		// direction (track ahead), large at the frame sides. The vertical
		// part is kept small so the track under the train stays sharp.
		vec2 rel = vec2(uv.x - p.focus.x, (uv.y - p.focus.y) * p.extra.x);
		vec2 v = rel * p.screen.z * near_w * size;
		const int N = 7;
		vec3 sum = vec3(0.0);
		for (int i = 0; i < N; i++) {
			float t = (float(i) + 0.5) / float(N) - 0.5;
			ivec2 q = clamp(px + ivec2(round(v * t)), ivec2(0), ivec2(size) - 1);
			sum += imageLoad(src_image, q).rgb;
		}
		out_col.rgb = sum / float(N);
	}
	imageStore(dst_image, px, out_col);
}
"

var strength := 0.0
var center := Vector2(0.5, 0.45)
var cam_near := 0.1
var near_m := 12.0
var far_m := 80.0
var lift := 0.22

var _rd: RenderingDevice
var _copy_shader: RID
var _copy_pipe: RID
var _blur_shader: RID
var _blur_pipe: RID
var _sampler: RID
var _temp: RID
var _temp_size := Vector2i.ZERO
var _failed := false
var _reported := false


func _init() -> void:
	effect_callback_type = CompositorEffect.EFFECT_CALLBACK_TYPE_POST_TRANSPARENT
	needs_normal_roughness = false
	RenderingServer.call_on_render_thread(_init_compute)


# Called by WorldFx before it drops this effect: frees the GPU resources on
# the render thread while this object is still alive.
func _shutdown() -> void:
	RenderingServer.call_on_render_thread(_free_compute)


func _free_compute() -> void:
	if _rd == null:
		return
	for r in [_temp, _sampler, _copy_pipe, _blur_pipe, _copy_shader, _blur_shader]:
		if (r as RID).is_valid():
			_rd.free_rid(r)
	_temp = RID()
	_sampler = RID()
	_copy_pipe = RID()
	_blur_pipe = RID()
	_copy_shader = RID()
	_blur_shader = RID()


func _make_pipeline(code: String, tag: String) -> Array:
	var src := RDShaderSource.new()
	src.language = RenderingDevice.SHADER_LANGUAGE_GLSL
	src.source_compute = code
	var spirv: RDShaderSPIRV = _rd.shader_compile_spirv_from_source(src)
	if not spirv.compile_error_compute.is_empty():
		print("[motion_blur] %s compute compile error: %s" % [tag, spirv.compile_error_compute])
		return [RID(), RID()]
	var sh := _rd.shader_create_from_spirv(spirv)
	if not sh.is_valid():
		print("[motion_blur] %s shader create failed" % tag)
		return [RID(), RID()]
	var pipe := _rd.compute_pipeline_create(sh)
	if not pipe.is_valid():
		print("[motion_blur] %s pipeline create failed" % tag)
		return [RID(), RID()]
	return [sh, pipe]


func _init_compute() -> void:
	_rd = RenderingServer.get_rendering_device()
	if _rd == null:
		_failed = true
		print("[motion_blur] no RenderingDevice: motion blur disabled")
		return
	var c: Array = _make_pipeline(COPY_CODE, "copy")
	_copy_shader = c[0]
	_copy_pipe = c[1]
	var b: Array = _make_pipeline(BLUR_CODE, "blur")
	_blur_shader = b[0]
	_blur_pipe = b[1]
	if not _copy_pipe.is_valid() or not _blur_pipe.is_valid():
		_failed = true
		return
	var ss := RDSamplerState.new()
	ss.min_filter = RenderingDevice.SAMPLER_FILTER_NEAREST
	ss.mag_filter = RenderingDevice.SAMPLER_FILTER_NEAREST
	ss.repeat_u = RenderingDevice.SAMPLER_REPEAT_MODE_CLAMP_TO_EDGE
	ss.repeat_v = RenderingDevice.SAMPLER_REPEAT_MODE_CLAMP_TO_EDGE
	_sampler = _rd.sampler_create(ss)
	print("[motion_blur] compute pass ready")


func _ensure_temp(size: Vector2i) -> bool:
	if _temp.is_valid() and _temp_size == size:
		return true
	if _temp.is_valid():
		_rd.free_rid(_temp)
		_temp = RID()
	var fmt := RDTextureFormat.new()
	fmt.format = RenderingDevice.DATA_FORMAT_R16G16B16A16_SFLOAT
	fmt.width = size.x
	fmt.height = size.y
	fmt.depth = 1
	fmt.array_layers = 1
	fmt.mipmaps = 1
	fmt.usage_bits = RenderingDevice.TEXTURE_USAGE_STORAGE_BIT
	_temp = _rd.texture_create(fmt, RDTextureView.new(), [])
	_temp_size = size
	if not _temp.is_valid():
		print("[motion_blur] temporary texture create failed for ", size)
		return false
	return true


func _render_callback(p_effect_callback_type: int, p_render_data: RenderData) -> void:
	if _failed or _rd == null or strength <= 0.00005:
		return
	var rsb: RenderSceneBuffersRD = p_render_data.get_render_scene_buffers()
	if rsb == null:
		return
	var size: Vector2i = rsb.get_internal_size()
	if size.x <= 0 or size.y <= 0:
		return
	var color := rsb.get_color_layer(0)
	var depth := rsb.get_depth_layer(0)
	if not color.is_valid() or not depth.is_valid():
		return
	if not _ensure_temp(size):
		return
	var gx: int = (size.x + 7) / 8
	var gy: int = (size.y + 7) / 8
	# Pass 1: copy the scene color into the temporary texture.
	var u0 := RDUniform.new()
	u0.uniform_type = RenderingDevice.UNIFORM_TYPE_IMAGE
	u0.binding = 0
	u0.add_id(color)
	var u1 := RDUniform.new()
	u1.uniform_type = RenderingDevice.UNIFORM_TYPE_IMAGE
	u1.binding = 1
	u1.add_id(_temp)
	var set_copy := _rd.uniform_set_create([u0, u1], _copy_shader, 0)
	var cl := _rd.compute_list_begin()
	_rd.compute_list_bind_compute_pipeline(cl, _copy_pipe)
	_rd.compute_list_bind_uniform_set(cl, set_copy, 0)
	_rd.compute_list_dispatch(cl, gx, gy, 1)
	_rd.compute_list_end()
	_rd.free_rid(set_copy)
	# Pass 2: blur from the copy into the scene color.
	var b0 := RDUniform.new()
	b0.uniform_type = RenderingDevice.UNIFORM_TYPE_IMAGE
	b0.binding = 0
	b0.add_id(_temp)
	var b1 := RDUniform.new()
	b1.uniform_type = RenderingDevice.UNIFORM_TYPE_IMAGE
	b1.binding = 1
	b1.add_id(color)
	var b2 := RDUniform.new()
	b2.uniform_type = RenderingDevice.UNIFORM_TYPE_SAMPLER_WITH_TEXTURE
	b2.binding = 2
	b2.add_id(_sampler)
	b2.add_id(depth)
	var set_blur := _rd.uniform_set_create([b0, b1, b2], _blur_shader, 0)
	var push := PackedFloat32Array([
		float(size.x), float(size.y), strength, cam_near,
		center.x, center.y, near_m, far_m,
		lift, 0.0, 0.0, 0.0])
	var bytes := push.to_byte_array()
	var cl2 := _rd.compute_list_begin()
	_rd.compute_list_bind_compute_pipeline(cl2, _blur_pipe)
	_rd.compute_list_bind_uniform_set(cl2, set_blur, 0)
	_rd.compute_list_set_push_constant(cl2, bytes, bytes.size())
	_rd.compute_list_dispatch(cl2, gx, gy, 1)
	_rd.compute_list_end()
	_rd.free_rid(set_blur)
	if not _reported:
		_reported = true
		print("[motion_blur] first pass: size=%s strength=%.4f cam_near=%.2f" % [str(size), strength, cam_near])
