shader_type spatial;
render_mode diffuse_burley, specular_schlick_ggx;
// Ground: procedural grass, soil and rock with normal and roughness maps,
// slope splatting (rock only on cliffs and banks steeper than about 1:1.9),
// and wet puddles with the planar reflection.
global uniform float refl_plane_y;

uniform sampler2D grass_alb : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D grass_nrm : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D grass_rgh : filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D soil_alb : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D soil_nrm : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D soil_rgh : filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D rock_alb : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D rock_nrm : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D rock_rgh : filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D refl_tex : filter_linear_mipmap, repeat_disable;

uniform vec3 tint : source_color = vec3(0.98, 1.04, 0.92);
uniform float wetness = 0.0;
uniform float snow = 0.0;
uniform float refl_strength = 0.0;
uniform float refl_gain = 1.2;
uniform mat4 refl_matrix;

varying vec3 wpos;
varying vec3 wnrm;

void vertex() {
	wpos = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
	wnrm = normalize((MODEL_MATRIX * vec4(NORMAL, 0.0)).xyz);
}

void fragment() {
	vec2 uv = wpos.xz * 0.125;
	vec2 uv2 = wpos.xz * 0.047;
	vec2 uvs = wpos.xz * 0.21;
	vec3 gA = mix(texture(grass_alb, uv).rgb, texture(grass_alb, uv2).rgb, 0.35);
	vec3 gR = mix(texture(grass_rgh, uv).rgb, texture(grass_rgh, uv2).rgb, 0.35);
	vec3 gN = mix(texture(grass_nrm, uv).xyz, texture(grass_nrm, uv2).xyz, 0.35) * 2.0 - 1.0;
	vec3 sA = texture(soil_alb, uvs).rgb;
	vec3 sR = texture(soil_rgh, uvs).rgb;
	vec3 sN = texture(soil_nrm, uvs).xyz * 2.0 - 1.0;
	vec3 macro_t = texture(grass_alb, wpos.xz * 0.0041).rgb;
	float macro = dot(macro_t, vec3(0.3, 0.6, 0.1));
	float fine = texture(grass_rgh, wpos.xz * 0.031).b;

	vec3 n = normalize(wnrm);
	vec3 ntop = vec3(tint.x, 1.0, tint.z);
	// grass / soil patches
	vec3 gbase = gA * (0.82 + 0.36 * fine);
	vec3 sbase = sA * (0.82 + 0.36 * fine);
	float soilw = smoothstep(0.38, 0.62, macro) * 0.6;
	vec3 base = mix(gbase, sbase, soilw);
	vec3 topN = normalize(mix(vec3(gN.x, gN.z, gN.y), vec3(sN.x, sN.z, sN.y), soilw));
	float rough = mix(gR.r, sR.r, soilw);
	float ao = mix(gR.g, sR.g, soilw);

	// rock on steep faces, triplanar so cut banks do not stretch
	vec3 rX = texture(rock_alb, vec2(wpos.z, -wpos.y) * 0.13).rgb;
	vec3 rY = texture(rock_alb, wpos.xz * 0.13).rgb;
	vec3 rZ = texture(rock_alb, vec2(wpos.x, wpos.y) * 0.13).rgb;
	float wx = abs(n.x);
	float wy = abs(n.y);
	float wz = abs(n.z);
	float wsum = max(wx + wy + wz, 0.0001);
	vec3 rock = (rX * wx + rY * wy + rZ * wz) / wsum;
	vec3 rrX = texture(rock_rgh, vec2(wpos.z, -wpos.y) * 0.13).rgb;
	vec3 rrY = texture(rock_rgh, wpos.xz * 0.13).rgb;
	vec3 rrZ = texture(rock_rgh, vec2(wpos.x, wpos.y) * 0.13).rgb;
	vec3 rrk = (rrX * wx + rrY * wy + rrZ * wz) / wsum;
	vec3 rnX = texture(rock_nrm, vec2(wpos.z, -wpos.y) * 0.13).xyz * 2.0 - 1.0;
	vec3 rnY = texture(rock_nrm, wpos.xz * 0.13).xyz * 2.0 - 1.0;
	vec3 rnZ = texture(rock_nrm, vec2(wpos.x, wpos.y) * 0.13).xyz * 2.0 - 1.0;
	vec3 rnXw = vec3(0.0, 0.0, 1.0) * rnX.x + vec3(0.0, 1.0, 0.0) * rnX.y + vec3(sign(n.x), 0.0, 0.0) * rnX.z;
	vec3 rnYw = vec3(1.0, 0.0, 0.0) * rnY.x + vec3(0.0, 0.0, 1.0) * rnY.y + vec3(0.0, sign(n.y), 0.0) * rnY.z;
	vec3 rnZw = vec3(1.0, 0.0, 0.0) * rnZ.x + vec3(0.0, 1.0, 0.0) * rnZ.y + vec3(0.0, 0.0, sign(n.z)) * rnZ.z;
	vec3 rockN = normalize((rnXw * wx + rnYw * wy + rnZw * wz) / wsum);

	float slope = 1.0 - clamp(n.y, 0.0, 1.0);
	float rockw = smoothstep(0.16, 0.24, slope + (macro - 0.5) * 0.04);
	vec3 col = mix(base, rock, rockw) * tint;
	rough = mix(rough, rrk.r, rockw);
	ao = mix(ao, rrk.g, rockw);
	vec3 wn = normalize(n + mix(topN * vec3(0.7, 0.0, 0.7), (rockN - n) * 0.8, rockw));
	NORMAL = normalize((VIEW_MATRIX * vec4(wn, 0.0)).xyz);

	// settled snow on gentle ground
	col = mix(col, vec3(0.82, 0.86, 0.92), snow * smoothstep(0.45, 0.85, n.y) * 0.88);
	rough = mix(rough, 0.78, snow * smoothstep(0.45, 0.85, n.y));
	// wet puddles on gentle ground
	float pud = wetness * smoothstep(0.52, 0.30, (gR.b + sR.b) * 0.5) * smoothstep(0.965, 0.995, n.y) * (1.0 - rockw);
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
}
