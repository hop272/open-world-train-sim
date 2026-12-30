shader_type spatial;
render_mode diffuse_burley, specular_schlick_ggx;
// Water: scrolling ripple normal maps, Fresnel, sun glint and the planar
// reflection render target (falls back to a sky gradient when planar is off).
global uniform float refl_plane_y;

uniform sampler2D ripple_normal : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D ripple_rough : filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D refl_tex : filter_linear_mipmap, repeat_disable;
uniform mat4 refl_matrix;
uniform float refl_strength = 0.85;
uniform float refl_gain = 1.25;
uniform float ripple_scale = 0.085;
uniform float ripple_speed = 0.035;
uniform vec3 deep_color : source_color = vec3(0.055, 0.11, 0.13);
uniform vec3 sky_low : source_color = vec3(0.58, 0.68, 0.80);
uniform vec3 sky_high : source_color = vec3(0.14, 0.30, 0.60);
uniform vec3 sss_color : source_color = vec3(0.10, 0.34, 0.29);
uniform float sss_strength = 0.38;

varying vec3 wpos;
varying vec3 wnrm;
varying vec3 vcol;

void vertex() {
	wpos = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
	wnrm = normalize((MODEL_MATRIX * vec4(NORMAL, 0.0)).xyz);
	vcol = COLOR.rgb;
}

void fragment() {
	vec3 n0 = normalize(wnrm);
	float t = TIME * ripple_speed;
	vec2 u1 = wpos.xz * ripple_scale + vec2(t, t * 0.63);
	vec2 u2 = wpos.xz * (ripple_scale * 2.37) - vec2(t * 1.7, t * 0.91);
	vec3 r1 = texture(ripple_normal, u1).xyz * 2.0 - 1.0;
	vec3 r2 = texture(ripple_normal, u2).xyz * 2.0 - 1.0;
	vec3 rr = texture(ripple_rough, u1 * 1.7).rgb;
	vec3 wob = vec3((r1.x + r2.x * 0.6) * 0.22, 0.0, (r1.y + r2.y * 0.6) * 0.22);
	vec3 wn = normalize(n0 + wob);
	NORMAL = normalize((VIEW_MATRIX * vec4(wn, 0.0)).xyz);

	vec3 vdir = normalize(CAMERA_POSITION_WORLD - wpos);
	float ndv = clamp(dot(vdir, wn), 0.0, 1.0);
	float fres = 0.02 + 0.98 * pow(1.0 - ndv, 5.0);
	vec3 rdir = reflect(-vdir, wn);
	vec3 skyc = mix(sky_low, sky_high, clamp(rdir.y * 1.4, 0.0, 1.0));
	vec3 refl = skyc;
	if (refl_strength > 0.001) {
		vec4 cp = refl_matrix * vec4(wpos + wob * 1.2, 1.0);
		vec2 ruv = cp.xy / max(cp.w, 0.0001) * 0.5 + 0.5;
		if (cp.w > 0.0 && ruv.x > 0.002 && ruv.x < 0.998 && ruv.y > 0.002 && ruv.y < 0.998) {
			vec3 rc = texture(refl_tex, ruv).rgb * refl_gain;
			refl = mix(skyc, rc, refl_strength);
		}
	}
	vec3 deep = mix(deep_color, vcol * 2.2, 0.35);
	float fmix = clamp(0.10 + fres * 0.90, 0.0, 0.94);
	vec3 col = mix(deep, refl, fmix * mix(0.35, 1.0, refl_strength));
	if (CAMERA_POSITION_WORLD.y < refl_plane_y && wpos.y < refl_plane_y) {
		discard;
	}
	// Subsurface scattering on the water surface: sunlit wave crests let light
	// through and the body glows when the light comes from behind.
	float crest = smoothstep(0.52, 0.92, rr.g);
	float through = clamp(rdir.y * 0.5 + 0.5, 0.0, 1.0);
	col += sss_color * (crest * 0.045 * sss_strength * 2.0 + fres * 0.02 * sss_strength);
	ALBEDO = col;
	ROUGHNESS = clamp(mix(0.05, 0.16, rr.b), 0.03, 0.3);
	METALLIC = 0.0;
	SPECULAR = 0.7;
	AO = 1.0;
	BACKLIGHT = sss_color * (0.55 + 0.75 * through) * sss_strength;
}
