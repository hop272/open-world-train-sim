shader_type spatial;
render_mode diffuse_burley, specular_schlick_ggx;
// Rails: the head (up-facing top face) is polished, wet-looking steel with a
// low roughness from a scratch map; the web, foot and sides are rough rust.
global uniform float refl_plane_y;

uniform sampler2D steel_albedo : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D steel_normal : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D steel_rough : filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D rust_albedo : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D rust_normal : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D rust_rough : filter_linear_mipmap_anisotropic, repeat_enable;
uniform float wetness = 0.0;
uniform float snow = 0.0;
uniform float head_rough_min = 0.05;
uniform float head_rough_max = 0.26;
uniform float wet_head_rough = 0.018;
uniform float wet_web_rough = 0.35;
uniform sampler2D refl_tex : filter_linear_mipmap, repeat_disable;
uniform mat4 refl_matrix;
uniform float refl_strength = 0.0;
uniform float refl_gain = 1.1;

varying vec3 wpos;
varying vec3 wnrm;

void vertex() {
	wpos = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
	wnrm = normalize((MODEL_MATRIX * vec4(NORMAL, 0.0)).xyz);
}

void fragment() {
	vec3 n = normalize(wnrm);
	float head = smoothstep(0.80, 0.95, n.y);
	// along-track coordinate from the mesh UV (arc / 2 m) and world height
	vec2 us = vec2(wpos.x + wpos.z, wpos.y * 3.0 + UV.y * 0.35) * 0.9;
	vec2 ur = vec2(UV.y * 0.7, wpos.y * 2.2 + (wpos.x + wpos.z) * 0.35);
	vec3 sa = texture(steel_albedo, us).rgb;
	vec3 sr = texture(steel_rough, us).rgb;
	vec3 sn = texture(steel_normal, us).xyz * 2.0 - 1.0;
	vec3 ra = texture(rust_albedo, ur).rgb;
	vec3 rr = texture(rust_rough, ur).rgb;
	vec3 rn = texture(rust_normal, ur).xyz * 2.0 - 1.0;
	vec3 t = normalize(cross(vec3(0.0, 1.0, 0.0), n) + vec3(0.0001, 0.0, 0.0));
	vec3 b = cross(n, t);
	vec3 nm = mix(rn, sn, head);
	// Thin rails are sub-pixel at distance: fade the normal bump and make the
	// polished head rougher there, so the bright line stops crawling.
	float rdist = length(CAMERA_POSITION_WORLD - wpos);
	float near_fade = 1.0 - smoothstep(35.0, 160.0, rdist);
	vec3 wn = normalize(n + (t * nm.x + b * nm.y) * 0.55 * mix(0.12, 1.0, near_fade));
	NORMAL = normalize((VIEW_MATRIX * vec4(wn, 0.0)).xyz);
	float hr = clamp(mix(head_rough_max, head_rough_min, sr.r), head_rough_min, head_rough_max);
	hr = mix(hr, 0.66, 1.0 - near_fade);
	hr = mix(hr, wet_head_rough, wetness * 0.92);
	float rr2 = clamp(rr.r, 0.45, 1.0);
	rr2 = mix(rr2, wet_web_rough, wetness * 0.55);
	vec3 alb = mix(ra * vec3(0.85, 0.72, 0.62), sa, head);
	alb *= mix(1.0, 0.72, wetness * head);
	alb = mix(alb, vec3(0.80, 0.84, 0.90), snow * head * 0.65);
	if (head > 0.01 && wetness > 0.01 && refl_strength > 0.001 && CAMERA_POSITION_WORLD.y > refl_plane_y) {
		vec4 cp = refl_matrix * vec4(wpos, 1.0);
		vec2 ruv = cp.xy / max(cp.w, 0.0001);
		if (ruv.x > 0.0 && ruv.x < 1.0 && ruv.y > 0.0 && ruv.y < 1.0) {
			vec3 vdir = normalize(CAMERA_POSITION_WORLD - wpos);
			float fres = pow(1.0 - clamp(dot(vdir, wn), 0.0, 1.0), 3.0);
			vec3 rc = texture(refl_tex, ruv).rgb * refl_gain;
			alb = mix(alb, rc, clamp((0.20 + 0.62 * fres) * head * wetness * refl_strength, 0.0, 0.80));
		}
	}
	if (CAMERA_POSITION_WORLD.y < refl_plane_y && wpos.y < refl_plane_y) {
		discard;
	}
	ALBEDO = alb;
	ROUGHNESS = mix(rr2, hr, head);
	METALLIC = mix(0.15, 0.95, head);
	SPECULAR = mix(0.35, 0.85, head);
	AO = clamp(mix(rr.g, sr.g, head), 0.0, 1.0);
	AO_LIGHT_AFFECT = 0.1;
}
