shader_type spatial;
render_mode diffuse_burley, specular_schlick_ggx;

uniform sampler2D grass_tex : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D rock_tex : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D soil_tex : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform vec3 tint : source_color = vec3(0.84, 0.90, 0.82);

varying vec3 wpos;
varying vec3 wnrm;

void vertex() {
	wpos = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
	wnrm = normalize((MODEL_MATRIX * vec4(NORMAL, 0.0)).xyz);
}

void fragment() {
	vec2 uv = wpos.xz * 0.105;
	vec2 uv2 = wpos.xz * 0.041;
	vec3 grass = mix(texture(grass_tex, uv).rgb, texture(grass_tex, uv2).rgb, 0.4);
	vec3 soil = texture(soil_tex, uv * 1.4).rgb;
	vec3 rock = mix(texture(rock_tex, uv * 1.7).rgb, texture(rock_tex, uv2 * 2.0).rgb, 0.35);
	float macro = texture(grass_tex, wpos.xz * 0.0031).g;
	float fine = texture(grass_tex, wpos.xz * 0.019).r;
	// meadow / bare soil patches on gentle ground
	vec3 base = mix(grass, soil, smoothstep(0.42, 0.68, macro) * 0.55);
	// Fade the finest contrast at distance so the grass does not sparkle.
	float gdist = length(CAMERA_POSITION_WORLD - wpos);
	float gdetail = 1.0 - smoothstep(45.0, 190.0, gdist);
	base *= 0.78 + 0.44 * mix(1.0, fine, gdetail);
	// cliffs and steep banks only (1:2.5 cut slopes stay grass)
	vec3 n = FRONT_FACING ? wnrm : -wnrm;
	float slope = 1.0 - clamp(n.y, 0.0, 1.0);
	float rockw = smoothstep(0.16, 0.24, slope + (macro - 0.5) * 0.04);
	ALBEDO = mix(base, rock, rockw) * tint;
	ROUGHNESS = 0.94;
	SPECULAR = 0.12;
	METALLIC = 0.0;
}
