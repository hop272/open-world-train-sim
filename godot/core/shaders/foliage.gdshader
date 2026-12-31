shader_type spatial;
render_mode diffuse_burley, specular_schlick_ggx, cull_disabled;
// Foliage for trees and bushes: leaf clump albedo, normal and roughness maps,
// and BACKLIGHT for subsurface scattering so leaves glow when lit from behind.
global uniform float refl_plane_y;

uniform sampler2D albedo_tex : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D normal_tex : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D rough_tex : filter_linear_mipmap_anisotropic, repeat_enable;
uniform float tex_scale = 0.55;
uniform float normal_strength = 0.9;
uniform float backlight_strength = 0.55;
uniform vec3 backlight_tint : source_color = vec3(0.85, 1.0, 0.45);
uniform float roughness = 0.78;

varying vec3 wpos;
varying vec3 wnrm;
varying vec3 vcol;

void vertex() {
	wpos = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
	wnrm = normalize((MODEL_MATRIX * vec4(NORMAL, 0.0)).xyz);
	vcol = COLOR.rgb;
}

vec2 tri_uv(vec3 p, int axis, float sc) {
	if (axis == 0) return vec2(p.z, -p.y) * sc;
	if (axis == 1) return p.xz * sc;
	return vec2(p.x, p.y) * sc;
}

void fragment() {
	// Fade the leaf normal detail with distance so specular highlights and
	// leaf shapes stay steady as the camera moves past trees at speed.
	float dist = length(CAMERA_POSITION_WORLD - wpos);
	float ns = normal_strength * (1.0 - smoothstep(60.0, 200.0, dist));
	vec3 n = normalize(wnrm);
	vec3 bw = pow(abs(n), vec3(4.0));
	bw /= max(bw.x + bw.y + bw.z, 0.0001);
	vec2 uX = tri_uv(wpos, 0, tex_scale);
	vec2 uY = tri_uv(wpos, 1, tex_scale);
	vec2 uZ = tri_uv(wpos, 2, tex_scale);
	vec3 alb = bw.x * texture(albedo_tex, uX).rgb + bw.y * texture(albedo_tex, uY).rgb + bw.z * texture(albedo_tex, uZ).rgb;
	vec3 rgh = bw.x * texture(rough_tex, uX).rgb + bw.y * texture(rough_tex, uY).rgb + bw.z * texture(rough_tex, uZ).rgb;
	vec3 tX = texture(normal_tex, uX).xyz * 2.0 - 1.0;
	vec3 tY = texture(normal_tex, uY).xyz * 2.0 - 1.0;
	vec3 tZ = texture(normal_tex, uZ).xyz * 2.0 - 1.0;
	tX.xy *= ns;
	tY.xy *= ns;
	tZ.xy *= ns;
	vec3 sx = vec3(sign(n.x), 0.0, 0.0);
	vec3 sy = vec3(0.0, sign(n.y), 0.0);
	vec3 sz = vec3(0.0, 0.0, sign(n.z));
	vec3 nXw = vec3(0.0, 0.0, 1.0) * tX.x + vec3(0.0, 1.0, 0.0) * tX.y + sx * tX.z;
	vec3 nYw = vec3(1.0, 0.0, 0.0) * tY.x + vec3(0.0, 0.0, 1.0) * tY.y + sy * tY.z;
	vec3 nZw = vec3(1.0, 0.0, 0.0) * tZ.x + vec3(0.0, 1.0, 0.0) * tZ.y + sz * tZ.z;
	vec3 wn = normalize(bw.x * nXw + bw.y * nYw + bw.z * nZw);
	NORMAL = normalize((VIEW_MATRIX * vec4(wn, 0.0)).xyz);
	vec3 base = alb * vcol * vec3(1.05, 1.08, 1.0);
	if (CAMERA_POSITION_WORLD.y < refl_plane_y && wpos.y < refl_plane_y) {
		discard;
	}
	ALBEDO = base;
	ROUGHNESS = clamp(mix(roughness, rgh.r, 0.4), 0.5, 0.97);
	SPECULAR = 0.28;
	METALLIC = 0.0;
	AO = clamp(rgh.g * 1.1, 0.0, 1.0);
	AO_LIGHT_AFFECT = 0.2;
	// Subsurface transmission: light that comes through from behind.
	BACKLIGHT = base * backlight_tint * backlight_strength;
}
