shader_type spatial;
render_mode diffuse_burley, specular_schlick_ggx;
// Rails: only the up-facing head top (the running surface where the wheels
// touch) is polished worn steel. The head sides, web and foot are rusty
// brown-orange oxide with darker dirt at the foot. Mesh UV: x = height in the
// rail profile (0 foot bottom, 1 rail top), y = arc length / 2 m.
global uniform float refl_plane_y;

uniform sampler2D steel_albedo : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D steel_normal : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D steel_rough : filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D rust_albedo : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D rust_normal : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D rust_rough : filter_linear_mipmap_anisotropic, repeat_enable;
uniform float wetness = 0.0;
uniform float snow = 0.0;
uniform float head_rough_min = 0.08;
uniform float head_rough_max = 0.28;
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
	// Only the flat top face of the head is the running surface. The head sides
	// and the sloping foot tops are rust.
	float head = smoothstep(0.985, 0.999, n.y);
	float hfrac = clamp(UV.x, 0.0, 1.0);          // 0 foot bottom .. 1 rail top
	float along = UV.y * 2.0;                      // arc length in metres
	// Texture coordinates are locked to the rail (arc length and cross
	// position), never to the view, so the polished top and rust do not crawl.
	vec2 us = vec2(along * 0.9, (wpos.x + wpos.z) * 0.35);
	vec2 ur1 = vec2(along * 0.55, wpos.y * 2.4 + (wpos.x + wpos.z) * 0.35);
	vec2 ur2 = vec2(along * 1.7 + 0.31, wpos.y * 5.1 + (wpos.x - wpos.z) * 0.35 + 0.57);
	vec3 sa = texture(steel_albedo, us).rgb;
	vec3 sr = texture(steel_rough, us).rgb;
	vec3 sn = texture(steel_normal, us).xyz * 2.0 - 1.0;
	vec3 ra = texture(rust_albedo, ur1).rgb;
	vec3 rb = texture(rust_albedo, ur2).rgb;
	vec3 rr = texture(rust_rough, ur1).rgb;
	vec3 rn = texture(rust_normal, ur1).xyz * 2.0 - 1.0;
	vec3 t = normalize(cross(vec3(0.0, 1.0, 0.0), n) + vec3(0.0001, 0.0, 0.0));
	vec3 b = cross(n, t);
	vec3 nm = mix(rn, sn, head);
	// Thin rails are sub-pixel at distance: fade the normal bump and make the
	// polished head rougher there, so the bright line stops crawling.
	float rdist = length(CAMERA_POSITION_WORLD - wpos);
	float near_fade = 1.0 - smoothstep(30.0, 140.0, rdist);
	vec3 wn = normalize(n + (t * nm.x + b * nm.y) * 0.55 * near_fade);
	NORMAL = normalize((VIEW_MATRIX * vec4(wn, 0.0)).xyz);
	float hr = clamp(mix(head_rough_max, head_rough_min, sr.r), head_rough_min, head_rough_max);
	hr = mix(hr, 0.70, 1.0 - near_fade);
	hr = mix(hr, wet_head_rough, wetness * 0.92);
	float rr2 = clamp(rr.r, 0.55, 1.0);
	rr2 = mix(rr2, wet_web_rough, wetness * 0.45);
	// Rust: dark brown base, brown-orange oxide patches on the web and head
	// sides, and darker oily dirt at the foot (hfrac below the web).
	float oxide = smoothstep(0.30, 0.80, ra.g * 0.55 + rb.g * 0.65);
	vec3 rust = mix(vec3(0.16, 0.09, 0.052), vec3(0.46, 0.22, 0.085), oxide);
	rust *= 0.70 + 0.60 * ra.r;
	float foot = 1.0 - smoothstep(0.12, 0.42, hfrac);
	float dirt = foot * (0.55 + 0.45 * rb.b);
	rust = mix(rust, vec3(0.065, 0.055, 0.05), clamp(dirt, 0.0, 1.0) * 0.78);
	// Running surface: worn steel, brighter than the sides, with fine wear lines.
	vec3 steel = sa * vec3(0.86, 0.88, 0.92);
	steel *= 0.88 + 0.24 * texture(steel_rough, us * vec2(0.35, 1.0)).g;
	vec3 alb = mix(rust, steel, head);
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
	METALLIC = mix(0.0, 0.95, head);
	SPECULAR = mix(0.22, 0.85, head);
	AO = clamp(mix(rr.g * mix(1.0, 0.62, dirt), sr.g, head), 0.0, 1.0);
	AO_LIGHT_AFFECT = 0.1;
}
