shader_type spatial;
render_mode diffuse_burley, specular_schlick_ggx;
// Ballast: procedural stone albedo/normal/roughness/height, fixed track UVs,
// contact AO around each sleeper and real low-poly stones (vertex alpha > 0.5).
// Mesh UV: x = across the prism (0..1), y = arc length / 3 m.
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
uniform float surface_detail = 1.0;
uniform float sleeper_spacing_m = 0.65;
uniform float sleeper_ao_strength = 0.46;
uniform float sleeper_start_m = 0.30;
// Oil and dirt down the four foot (between the rails), fading to the shoulders.
uniform float four_foot_strength = 0.78;
uniform vec3 tint : source_color = vec3(1.0, 1.0, 1.0);
uniform sampler2D refl_tex : filter_linear_mipmap, repeat_disable;
uniform mat4 refl_matrix;
uniform float refl_strength = 0.0;
uniform float refl_gain = 1.05;

varying vec3 wpos;
varying vec3 wnrm;
varying vec4 vcol;

void vertex() {
	wpos = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
	wnrm = normalize((MODEL_MATRIX * vec4(NORMAL, 0.0)).xyz);
	vcol = COLOR;
}

void fragment() {
	vec3 n = normalize(wnrm);
	vec3 view_w = normalize(CAMERA_POSITION_WORLD - wpos);
	float dist = length(CAMERA_POSITION_WORLD - wpos);
	float near_fade = 1.0 - smoothstep(55.0, 150.0, dist);
	float ns = normal_strength * near_fade;
	bool stone = vcol.a > 0.5;
	vec2 uva = vec2(UV.x * across_m, UV.y * along_m) * repeats;
	vec2 uvb = uva * 0.41 + vec2(0.37, 0.61);
	// Tangent frame from the geometric normal (ballast lies roughly flat).
	vec3 t = normalize(cross(vec3(0.0, 1.0, 0.0), n) + vec3(0.0001, 0.0, 0.0));
	vec3 b = cross(n, t);
	// UVs are fixed to the track geometry (arc length and cross-section).
	// No view-dependent offset, so the stones stay locked to the ballast.
	vec3 alb = mix(texture(albedo_tex, uva).rgb, texture(albedo_tex, uvb).rgb, 0.32);
	vec3 rgh = mix(texture(rough_tex, uva).rgb, texture(rough_tex, uvb).rgb, 0.32);
	vec3 nm = mix(texture(normal_tex, uva).xyz, texture(normal_tex, uvb).xyz, 0.45) * 2.0 - 1.0;
	float rough;
	float ao;
	vec3 wn;
	if (stone) {
		// Real geometry stones: vertex colour is the stone colour, maps add
		// fine grain and roughness variation.
		vec3 sc = vcol.rgb * (0.72 + 0.24 * rgh.b);
		alb = sc * (0.86 + 0.24 * texture(albedo_tex, uva * 2.3).g);
		rough = clamp(0.82 + 0.16 * rgh.r, 0.60, 0.99);
		rough = mix(rough, 0.46, wetness * 0.30);
		ao = mix(0.62, 1.0, rgh.g);
		wn = normalize(n + (t * nm.x + b * nm.y) * (0.55 * ns));
	} else {
		float macro = texture(albedo_tex, wpos.xz * 0.021).g;
		alb *= 0.80 + 0.40 * macro;
		rough = clamp(rgh.r * roughen, 0.06, 1.0);
		ao = rgh.g;
		wn = normalize(n + (t * nm.x + b * nm.y) * ns);
		// Contact AO on the ballast around each sleeper (procedural from arc length).
		float arc = UV.y * along_m;
		float rel = mod(arc - sleeper_start_m + sleeper_spacing_m * 0.5, sleeper_spacing_m) - sleeper_spacing_m * 0.5;
		float ed = abs(rel);
		float halo = smoothstep(0.125, 0.165, ed) * smoothstep(0.285, 0.165, ed);
		halo *= smoothstep(0.18, 0.26, UV.x) * smoothstep(0.18, 0.26, 1.0 - UV.x);
		alb *= 1.0 - sleeper_ao_strength * halo;
		ao *= 1.0 - 0.30 * halo;
		// Oil and dirt down the four foot (between the rails): a dark stain that
		// fades out to the shoulders. The map UV is fixed to the track, so the
		// stain stays still.
		float four = 1.0 - smoothstep(0.07, 0.36, abs(UV.x - 0.5));
		float oiln = texture(albedo_tex, vec2(UV.x * 0.8, arc * 0.12) + vec2(0.37, 0.13)).g;
		float oil = four * (0.40 + 0.60 * smoothstep(0.22, 0.72, oiln)) * four_foot_strength;
		alb = mix(alb, alb * vec3(0.40, 0.385, 0.37), oil);
		rough = mix(rough, rough * 0.84, oil);
		ao *= 1.0 - 0.18 * oil;
	}
	alb *= mix(1.0, 0.58, wetness * 0.78);
	alb = mix(alb, vec3(0.80, 0.84, 0.90), snow * 0.85);
	rough = mix(rough, 0.80, snow * 0.8);
	rough = mix(rough, 0.14, wetness * (stone ? 0.0 : 0.46));
	// Standing water in the low spots between packed stones (planar mirror).
	float pud = 0.0;
	if (!stone) {
		pud = wetness * smoothstep(0.46, 0.24, rgh.b) * smoothstep(0.55, 0.85, n.y);
		if (pud > 0.001) {
			alb = mix(alb, alb * 0.62, pud);
			rough = mix(rough, 0.06, pud * 0.85);
		}
	}
	if (pud > 0.001 && refl_strength > 0.001 && CAMERA_POSITION_WORLD.y > refl_plane_y) {
		vec4 cp = refl_matrix * vec4(wpos, 1.0);
		vec2 ruv = cp.xy / max(cp.w, 0.0001);
		if (ruv.x > 0.0 && ruv.x < 1.0 && ruv.y > 0.0 && ruv.y < 1.0) {
			vec3 vdir = normalize(CAMERA_POSITION_WORLD - wpos);
			float fres = pow(1.0 - clamp(dot(vdir, wn), 0.0, 1.0), 3.0);
			vec3 rc = texture(refl_tex, ruv).rgb * refl_gain;
			alb = mix(alb, rc, clamp(pud * (0.30 + 0.60 * fres) * refl_strength, 0.0, 0.80));
		}
	}
	NORMAL = normalize((VIEW_MATRIX * vec4(wn, 0.0)).xyz);
	if (CAMERA_POSITION_WORLD.y < refl_plane_y && wpos.y < refl_plane_y) {
		discard;
	}
	ALBEDO = alb * tint;
	ROUGHNESS = clamp(rough, 0.05, 1.0);
	METALLIC = 0.0;
	SPECULAR = stone ? 0.14 : 0.28;
	AO = clamp(ao * 1.15, 0.0, 1.0);
	AO_LIGHT_AFFECT = 0.15;
}
