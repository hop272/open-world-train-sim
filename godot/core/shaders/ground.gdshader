shader_type spatial;
render_mode diffuse_burley, specular_schlick_ggx;
// Ground: five blended PBR layers (grass, meadow, soil, rock, gravel).
// Land-cover weights come from the C++ ground build in vertex COLOR:
//   r = grass, g = meadow, b = soil, a = rock; gravel is the remainder.
// Slope pushes rock onto cliffs and banks, and shore/verge blends come from
// the build. Wet puddles use the planar reflection.
global uniform float refl_plane_y;

uniform sampler2D grass_alb : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D grass_nrm : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D grass_rgh : filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D meadow_alb : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D meadow_nrm : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D meadow_rgh : filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D soil_alb : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D soil_nrm : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D soil_rgh : filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D rock_alb : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D rock_nrm : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D rock_rgh : filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D gravel_alb : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D gravel_nrm : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D gravel_rgh : filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D refl_tex : filter_linear_mipmap, repeat_disable;

uniform vec3 tint : source_color = vec3(0.98, 1.04, 0.92);
uniform float wetness = 0.0;
uniform float snow = 0.0;
uniform float refl_strength = 0.0;
uniform float refl_gain = 1.2;
uniform float parallax_depth = 0.020;
uniform float surface_detail = 1.0;
uniform float sss_strength = 0.40;
uniform mat4 refl_matrix;

varying vec3 wpos;
varying vec3 wnrm;
varying vec4 lcov;

void vertex() {
	wpos = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
	wnrm = normalize((MODEL_MATRIX * vec4(NORMAL, 0.0)).xyz);
	lcov = COLOR;
}

vec2 rot2(vec2 p, float a) {
	float c = cos(a), s = sin(a);
	return vec2(c * p.x - s * p.y, s * p.x + c * p.y);
}

// One ground layer: a broad scale (about 21 m) mixed with a close scale
// (about 6 m and 2.4 m) by a slowly changing noise weight. One scale dominates
// in each place, so the two patterns do not beat against each other into rings
// or fans, and no single tile size repeats on its own.
void sample_layer(sampler2D a_tex, sampler2D n_tex, sampler2D r_tex, vec2 uvw, vec2 off, float farf,
		out vec3 alb, out vec3 nrm, out vec3 rgh) {
	float w = texture(r_tex, rot2(uvw, 2.3 + off.x * 3.0) * 0.087 + off * 1.7).b;
	float k = smoothstep(0.30, 0.70, w) * (1.0 - farf);
	vec2 u1 = rot2(uvw, off.x * 5.0) * 0.047 + off;
	vec2 u2 = rot2(uvw, 1.13 + off.y * 4.0) * 0.163 - off.yx * 1.3 + vec2(0.37, 0.11);
	vec2 u3 = rot2(uvw, 2.41 + off.x * 7.0) * 0.421 + off * 0.7;
	vec3 a1 = texture(a_tex, u1).rgb, a2 = texture(a_tex, u2).rgb, a3 = texture(a_tex, u3).rgb;
	vec3 r1 = texture(r_tex, u1).rgb, r2 = texture(r_tex, u2).rgb, r3 = texture(r_tex, u3).rgb;
	vec3 n1 = texture(n_tex, u1).xyz, n2 = texture(n_tex, u2).xyz, n3 = texture(n_tex, u3).xyz;
	// Two bands: coarse (u1) and fine (u2 where k < 0.5, u3 where k > 0.5).
	float kf = abs(k - 0.5) * 2.0;                 // 0 at the switch, 1 away from it
	vec3 af = mix(a2, a3, k);
	vec3 rf = mix(r2, r3, k);
	vec3 nf = mix(n2, n3, k);
	float wc = mix(0.30 + 0.62 * kf, 1.0, farf * 0.85);
	alb = mix(a1, af, wc);
	rgh = mix(r1, rf, wc);
	nrm = (mix(n1, nf, wc)) * 2.0 - 1.0;
}

// Cheaper two-scale version for the layers that cover less ground.
void sample_layer2(sampler2D a_tex, sampler2D n_tex, sampler2D r_tex, vec2 uvw, vec2 off, float farf,
		out vec3 alb, out vec3 nrm, out vec3 rgh) {
	float w = texture(r_tex, rot2(uvw, 2.3 + off.x * 3.0) * 0.087 + off * 1.7).b;
	float k = smoothstep(0.35, 0.65, w) * (1.0 - farf);
	vec2 u1 = rot2(uvw, off.x * 5.0) * 0.047 + off;
	vec2 u2 = rot2(uvw, 1.13 + off.y * 4.0) * 0.163 - off.yx * 1.3 + vec2(0.37, 0.11);
	vec3 a1 = texture(a_tex, u1).rgb, a2 = texture(a_tex, u2).rgb;
	vec3 r1 = texture(r_tex, u1).rgb, r2 = texture(r_tex, u2).rgb;
	vec3 n1 = texture(n_tex, u1).xyz, n2 = texture(n_tex, u2).xyz;
	float m = mix(0.25 + 0.5 * abs(k - 0.5) * 2.0, 1.0, farf * 0.85);
	alb = mix(a1, a2, m);
	rgh = mix(r1, r2, m);
	nrm = mix(n1, n2, m) * 2.0 - 1.0;
}

void fragment() {
	vec2 uvw = wpos.xz;
	// Parallax depth: shift the top-down sample by the soil height map in the
	// view direction so stones and ruts read as depth rather than a flat print.
	if (surface_detail > 0.5 && parallax_depth > 0.0) {
		vec3 vw = normalize(CAMERA_POSITION_WORLD - wpos);
		float h0 = texture(soil_rgh, uvw * 0.210).b;
		uvw -= vw.xz / max(abs(vw.y) + 0.45, 0.45) * ((h0 - 0.5) * parallax_depth * 4.0);
	}
	// Broad light/dark and warm/cool drift over ~150 m (macro), plus a fine
	// detail grain at two rotated scales so no band of one tone is visible.
	float macro = dot(texture(grass_alb, rot2(uvw, 0.6) * 0.0029).rgb, vec3(0.3, 0.6, 0.1));
	float macro2 = dot(texture(soil_alb, rot2(uvw, 2.2) * 0.0067 + vec2(0.23, 0.41)).rgb, vec3(0.4, 0.4, 0.2));
	float fine = texture(grass_rgh, rot2(uvw, 0.37) * 0.37).b * 0.5 + texture(soil_rgh, rot2(uvw, 1.7) * 0.71).b * 0.5;
	// Fade the close-up scales out with distance: beyond about 100 m only the
	// broad scale shows, so fine texels cannot alias into moire bands.
	float farf = clamp((length(CAMERA_POSITION_WORLD - wpos) - 20.0) / 80.0, 0.0, 1.0);
	vec3 gA, gN, gR;
	sample_layer(grass_alb, grass_nrm, grass_rgh, uvw, vec2(0.0, 0.0), farf, gA, gN, gR);
	vec3 mA, mN, mR;
	sample_layer(meadow_alb, meadow_nrm, meadow_rgh, uvw, vec2(0.13, 0.71), farf, mA, mN, mR);
	// Grade the photo greens to a muted temperate grass: less saturation, lower
	// value, so pasture reads natural in low winter sun and not like a lawn.
	gA = mix(vec3(dot(gA, vec3(0.30, 0.55, 0.15))), gA, 0.72) * 0.62 + vec3(0.008, 0.012, 0.004);
	mA = mix(vec3(dot(mA, vec3(0.30, 0.55, 0.15))), mA, 0.62) * 0.42 + vec3(0.014, 0.016, 0.006);
	vec3 sA, sN, sR;
	sample_layer2(soil_alb, soil_nrm, soil_rgh, uvw, vec2(0.41, 0.27), farf, sA, sN, sR);
	vec3 rA, rN, rR;
	sample_layer2(rock_alb, rock_nrm, rock_rgh, uvw, vec2(0.73, 0.19), farf, rA, rN, rR);
	vec3 vA, vN, vR;
	sample_layer2(gravel_alb, gravel_nrm, gravel_rgh, uvw, vec2(0.55, 0.83), farf, vA, vN, vR);

	vec3 n = normalize(wnrm);
	// Land-cover weights from the C++ build. Gravel is the remainder.
	vec4 c = clamp(lcov, vec4(0.0), vec4(1.0));
	float w_grass = c.r;
	float w_meadow = c.g;
	float w_soil = c.b;
	float w_rock = c.a;
	float w_gravel = clamp(1.0 - (w_grass + w_meadow + w_soil + w_rock), 0.0, 1.0);
	// Noise breaks up straight polygon edges and mixes neighbours.
	w_grass *= 0.78 + macro * 0.44;
	w_meadow *= 0.78 + (1.0 - macro) * 0.44;
	w_soil *= 0.82 + fine * 0.36;
	w_rock *= 0.82 + fine * 0.36;
	w_gravel *= 0.86 + fine * 0.28;

	// Slope pushes toward rock (about 1:1.8 and steeper).
	float slope = 1.0 - clamp(n.y, 0.0, 1.0);
	float rockw = smoothstep(0.16, 0.24, slope + (macro - 0.5) * 0.04);
	float keep = 1.0 - rockw * 0.92;
	w_grass *= keep;
	w_meadow *= keep;
	w_soil *= keep;
	w_gravel *= keep;
	w_rock = w_rock * keep + rockw * 0.92;
	float wsum = max(w_grass + w_meadow + w_soil + w_rock + w_gravel, 0.0001);
	w_grass /= wsum;
	w_meadow /= wsum;
	w_soil /= wsum;
	w_rock /= wsum;
	w_gravel /= wsum;

	vec3 col = gA * vec3(0.92, 1.03, 0.82) * w_grass
		+ mA * vec3(0.94, 1.02, 0.78) * w_meadow
		+ sA * vec3(1.00, 0.94, 0.84) * w_soil
		+ rA * vec3(1.00, 1.00, 0.98) * w_rock
		+ vA * vec3(0.98, 0.96, 0.92) * w_gravel;
	vec3 mcol = mix(vec3(0.86, 0.94, 0.80), vec3(1.10, 1.04, 0.86), clamp(macro2 * 1.4 - 0.2, 0.0, 1.0));
	col *= mcol * (0.86 + 0.26 * fine) * (0.88 + 0.24 * macro) * tint;

	vec3 topN = normalize(vec3(
		gN.x * w_grass + mN.x * w_meadow + sN.x * w_soil + rN.x * w_rock + vN.x * w_gravel,
		gN.y * w_grass + mN.y * w_meadow + sN.y * w_soil + rN.y * w_rock + vN.y * w_gravel,
		gN.z * w_grass + mN.z * w_meadow + sN.z * w_soil + rN.z * w_rock + vN.z * w_gravel));
	float rough = gR.r * w_grass + mR.r * w_meadow + sR.r * w_soil + rR.r * w_rock + vR.r * w_gravel;
	float ao = gR.g * w_grass + mR.g * w_meadow + sR.g * w_soil + rR.g * w_rock + vR.g * w_gravel;

	// Rock on steep faces, triplanar so cut banks do not stretch.
	vec3 rX = texture(rock_alb, vec2(wpos.z, -wpos.y) * 0.13).rgb;
	vec3 rY = texture(rock_alb, wpos.xz * 0.13).rgb;
	vec3 rZ = texture(rock_alb, vec2(wpos.x, wpos.y) * 0.13).rgb;
	float wx = abs(n.x);
	float wy = abs(n.y);
	float wz = abs(n.z);
	float w3 = max(wx + wy + wz, 0.0001);
	vec3 rock = (rX * wx + rY * wy + rZ * wz) / w3;
	vec3 rrX = texture(rock_rgh, vec2(wpos.z, -wpos.y) * 0.13).rgb;
	vec3 rrY = texture(rock_rgh, wpos.xz * 0.13).rgb;
	vec3 rrZ = texture(rock_rgh, vec2(wpos.x, wpos.y) * 0.13).rgb;
	vec3 rrk = (rrX * wx + rrY * wy + rrZ * wz) / w3;
	vec3 rnX = texture(rock_nrm, vec2(wpos.z, -wpos.y) * 0.13).xyz * 2.0 - 1.0;
	vec3 rnY = texture(rock_nrm, wpos.xz * 0.13).xyz * 2.0 - 1.0;
	vec3 rnZ = texture(rock_nrm, vec2(wpos.x, wpos.y) * 0.13).xyz * 2.0 - 1.0;
	vec3 rnXw = vec3(0.0, 0.0, 1.0) * rnX.x + vec3(0.0, 1.0, 0.0) * rnX.y + vec3(sign(n.x), 0.0, 0.0) * rnX.z;
	vec3 rnYw = vec3(1.0, 0.0, 0.0) * rnY.x + vec3(0.0, 0.0, 1.0) * rnY.y + vec3(0.0, sign(n.y), 0.0) * rnY.z;
	vec3 rnZw = vec3(1.0, 0.0, 0.0) * rnZ.x + vec3(0.0, 1.0, 0.0) * rnZ.y + vec3(0.0, 0.0, sign(n.z)) * rnZ.z;
	vec3 rockN = normalize((rnXw * wx + rnYw * wy + rnZw * wz) / w3);

	col = mix(col, rock, rockw);
	col *= tint;
	rough = mix(rough, rrk.r, rockw);
	// Darker AO in hollows of the rock on cut banks.
	ao = mix(ao, rrk.g * (0.72 + 0.28 * rrk.b), rockw);
	vec3 wn = normalize(n + mix(topN * vec3(0.7, 0.0, 0.7), (rockN - n) * 0.8, rockw));
	NORMAL = normalize((VIEW_MATRIX * vec4(wn, 0.0)).xyz);

	// Settled snow on gentle ground.
	col = mix(col, vec3(0.82, 0.86, 0.92), snow * smoothstep(0.45, 0.85, n.y) * 0.88);
	rough = mix(rough, 0.78, snow * smoothstep(0.45, 0.85, n.y));
	// Wet puddles on gentle ground: only in low hollows inside larger basins, so
	// a wet field is dark wet grass with scattered standing water, not a lake.
	float lowspot = smoothstep(0.44, 0.26, (gR.b + sR.b) * 0.5);
	float basin = smoothstep(0.44, 0.60, texture(soil_rgh, wpos.xz * 0.0085).b);
	float pud = wetness * lowspot * basin * smoothstep(0.965, 0.995, n.y) * (1.0 - rockw);
	col *= mix(1.0, 0.58, wetness * 0.8 + pud * 0.4);
	rough = mix(rough, 0.14, wetness * 0.45);
	rough = mix(rough, 0.025, pud);
	if (pud > 0.001 && refl_strength > 0.001 && CAMERA_POSITION_WORLD.y > refl_plane_y) {
		vec4 cp = refl_matrix * vec4(wpos, 1.0);
		vec2 ruv = cp.xy / max(cp.w, 0.0001) * 0.5 + 0.5;
		if (cp.w > 0.0 && ruv.x > 0.001 && ruv.x < 0.999 && ruv.y > 0.001 && ruv.y < 0.999) {
			vec3 rc = texture(refl_tex, ruv).rgb * refl_gain;
			float fres = pow(1.0 - clamp(dot(normalize(CAMERA_POSITION_WORLD - wpos), wn), 0.0, 1.0), 3.0);
			col = mix(col, rc, clamp(pud * (0.35 + 0.6 * fres) * refl_strength, 0.0, 0.92));
			rough = mix(rough, 0.02, pud * 0.8);
		}
	}
	if (CAMERA_POSITION_WORLD.y < refl_plane_y && wpos.y < refl_plane_y) {
		discard;
	}
	ALBEDO = col;
	ROUGHNESS = clamp(rough, 0.03, 1.0);
	SPECULAR = 0.22;
	METALLIC = 0.0;
	AO = clamp(ao * 1.15, 0.0, 1.0);
	AO_LIGHT_AFFECT = 0.15;
	// Subsurface scattering through grass and meadow: light from behind warms
	// the blade tips and lets the sward glow slightly at low sun.
	float veg = clamp((w_grass + w_meadow) * (1.0 - rockw) * (1.0 - snow * 0.9), 0.0, 1.0);
	BACKLIGHT = col * vec3(0.72, 1.0, 0.34) * (sss_strength * veg * (1.0 - 0.55 * clamp(wetness + pud, 0.0, 1.0)));
}
