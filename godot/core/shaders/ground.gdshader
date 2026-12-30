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

// Sample one layer at two world scales and return albedo, normal, roughness, ao.
void sample_layer(sampler2D a_tex, sampler2D n_tex, sampler2D r_tex, vec2 uv, vec2 uv2,
		out vec3 alb, out vec3 nrm, out vec3 rgh) {
	alb = mix(texture(a_tex, uv).rgb, texture(a_tex, uv2).rgb, 0.35);
	rgh = mix(texture(r_tex, uv).rgb, texture(r_tex, uv2).rgb, 0.35);
	nrm = mix(texture(n_tex, uv).xyz, texture(n_tex, uv2).xyz, 0.35) * 2.0 - 1.0;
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
	vec3 gA, gN, gR;
	sample_layer(grass_alb, grass_nrm, grass_rgh, uvw * 0.125, uvw * 0.047, gA, gN, gR);
	vec3 mA, mN, mR;
	sample_layer(meadow_alb, meadow_nrm, meadow_rgh, uvw * 0.110 + vec2(0.13, 0.71), uvw * 0.053 + vec2(0.19, 0.43), mA, mN, mR);
	vec3 sA, sN, sR;
	sample_layer(soil_alb, soil_nrm, soil_rgh, uvw * 0.210, uvw * 0.083, sA, sN, sR);
	vec3 rA, rN, rR;
	sample_layer(rock_alb, rock_nrm, rock_rgh, uvw * 0.130, uvw * 0.061, rA, rN, rR);
	vec3 vA, vN, vR;
	sample_layer(gravel_alb, gravel_nrm, gravel_rgh, uvw * 0.300, uvw * 0.117, vA, vN, vR);

	vec3 n = normalize(wnrm);
	vec3 macro_t = texture(grass_alb, uvw * 0.0041).rgb;
	float macro = dot(macro_t, vec3(0.3, 0.6, 0.1));
	float fine = texture(grass_rgh, uvw * 0.031).b;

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
	col *= (0.84 + 0.30 * fine) * tint;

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
