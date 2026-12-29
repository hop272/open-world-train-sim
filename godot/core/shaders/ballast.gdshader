shader_type spatial;
render_mode diffuse_burley, specular_schlick_ggx;
// Ballast: procedural stone albedo, normal and roughness maps. Mesh UV:
// x = across the prism (0..1), y = arc length / 3 m.
global uniform float refl_plane_y;

uniform sampler2D albedo_tex : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D normal_tex : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D rough_tex : filter_linear_mipmap_anisotropic, repeat_enable;
uniform float across_m = 4.9;
uniform float along_m = 3.0;
uniform float repeats = 0.85;
uniform float normal_strength = 1.0;
uniform float roughen = 1.0;
uniform float wetness = 0.0;
uniform float snow = 0.0;
uniform vec3 tint : source_color = vec3(1.0, 1.0, 1.0);

varying vec3 wpos;
varying vec3 wnrm;

void vertex() {
	wpos = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
	wnrm = normalize((MODEL_MATRIX * vec4(NORMAL, 0.0)).xyz);
}

void fragment() {
	vec3 n = normalize(wnrm);
	vec2 uva = vec2(UV.x * across_m, UV.y * along_m) * repeats;
	vec2 uvb = uva * 0.41 + vec2(0.37, 0.61);
	vec3 alb = mix(texture(albedo_tex, uva).rgb, texture(albedo_tex, uvb).rgb, 0.32);
	vec3 rgh = mix(texture(rough_tex, uva).rgb, texture(rough_tex, uvb).rgb, 0.32);
	vec3 nm = mix(texture(normal_tex, uva).xyz, texture(normal_tex, uvb).xyz, 0.45) * 2.0 - 1.0;
	float macro = texture(albedo_tex, wpos.xz * 0.021).g;
	alb *= 0.80 + 0.40 * macro;
	// tangent frame from the geometric normal (ballast lies roughly flat)
	vec3 t = normalize(cross(vec3(0.0, 1.0, 0.0), n) + vec3(0.0001, 0.0, 0.0));
	vec3 b = cross(n, t);
	vec3 wn = normalize(n + (t * nm.x + b * nm.y) * normal_strength);
	NORMAL = normalize((VIEW_MATRIX * vec4(wn, 0.0)).xyz);
	alb *= mix(1.0, 0.60, wetness * 0.8);
	alb = mix(alb, vec3(0.80, 0.84, 0.90), snow * 0.85);
	float rough = clamp(rgh.r * roughen, 0.06, 1.0);
	rough = mix(rough, 0.80, snow * 0.8);
	rough = mix(rough, 0.16, wetness * 0.45);
	if (CAMERA_POSITION_WORLD.y < refl_plane_y && wpos.y < refl_plane_y) {
		discard;
	}
	ALBEDO = alb * tint;
	ROUGHNESS = rough;
	METALLIC = 0.0;
	SPECULAR = 0.28;
	AO = clamp(rgh.g * 1.15, 0.0, 1.0);
	AO_LIGHT_AFFECT = 0.15;
}
