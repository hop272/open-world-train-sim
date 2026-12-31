shader_type spatial;
render_mode diffuse_burley, specular_schlick_ggx;
// Sleepers: timber or concrete chosen per sleeper by vertex alpha (1 = timber,
// 0 = concrete); UVs run along the sleeper (U) and across (V).
// Timber: weathered creosoted wood. A brown-black base with per-sleeper tone
// variation, grain streaks along the sleeper, grey bleaching on the top face
// and damp dark patches. Rough, never glossy.
uniform sampler2D timber_albedo : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D timber_normal : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D timber_rough : filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D concrete_albedo : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D concrete_normal : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D concrete_rough : filter_linear_mipmap_anisotropic, repeat_enable;
uniform float wetness = 0.0;
uniform float snow = 0.0;
uniform float normal_strength = 1.0;
uniform float surface_detail = 1.0;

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
	float timber = step(0.5, vcol.a);
	bool top = n.y > 0.55;
	// Box UVs are in metres. Use one tile scale on both axes so the map is
	// not squeezed across the narrow 0.26 m sleeper top.
	vec2 uv = UV * 0.48;
	vec2 uvc = UV * 0.9;
	float dist = length(CAMERA_POSITION_WORLD - wpos);
	float near_fade = 1.0 - smoothstep(30.0, 110.0, dist);
	float ns = normal_strength * near_fade;
	// Per-sleeper seed from the sleeper tint colour: each sleeper samples the
	// grain at its own offset, so neighbours do not look the same.
	float seed = fract(sin(dot(vcol.rgb, vec3(12.9898, 78.233, 37.719))) * 43758.5453);
	vec2 uvt = uv + vec2(seed * 3.7, seed * 1.9);
	vec3 tA = texture(timber_albedo, uvt).rgb;
	vec3 tR = texture(timber_rough, uvt).rgb;
	vec3 tN = texture(timber_normal, uvt).xyz * 2.0 - 1.0;
	// Long grain streaks along the sleeper (U) and a low-frequency weather map.
	float streak = texture(timber_albedo, vec2(uvt.x * 0.42, uvt.y * 3.1) + vec2(seed * 1.3, 0.0)).g;
	streak = smoothstep(0.26, 0.74, streak);
	float macro = texture(timber_albedo, uvt * 0.21 + vec2(seed * 0.7, seed * 1.3)).g;
	vec3 cA = texture(concrete_albedo, uvc).rgb;
	vec3 cR = texture(concrete_rough, uvc).rgb;
	vec3 cN = texture(concrete_normal, uvc).xyz * 2.0 - 1.0;
	// Creosoted timber base: dark brown-black, lifted so the grain reads brown,
	// with dark and light streaks along the grain (U).
	vec3 tLift = tA * vec3(2.20, 1.82, 1.46);
	tLift *= 0.52 + 0.92 * streak;
	// Grey bleaching on the sun- and rain-worn top face.
	float bleach = top ? smoothstep(0.38, 0.80, macro) * 0.60 : 0.0;
	tLift = mix(tLift, vec3(0.42, 0.40, 0.37) * (0.62 + 0.55 * tA.g), bleach);
	// Damp dark patches where water sits in the grain.
	float damp = smoothstep(0.50, 0.86, 1.0 - macro) * 0.60;
	tLift *= mix(1.0, 0.46, damp);
	vec3 alb = mix(cA, tLift, timber) * vcol.rgb;
	vec3 rgh = mix(cR, tR, timber);
	// Rough timber, no gloss: damp patches only take a little roughness off.
	float rough = mix(0.84, clamp(mix(0.80, 0.95, tR.r), 0.62, 0.96), timber);
	rough -= 0.08 * damp * timber;
	vec3 nm = mix(cN, tN, timber);
	vec3 t = normalize(cross(vec3(0.0, 1.0, 0.0), n) + vec3(0.0001, 0.0, 0.0));
	vec3 b = cross(n, t);
	// Timber grain runs along the sleeper (U); swap the normal axes on top faces.
	if (top) nm.xy = nm.yx * vec2(1.0, 0.55);
	vec3 wn = normalize(n + (t * nm.x + b * nm.y) * ns);
	NORMAL = normalize((VIEW_MATRIX * vec4(wn, 0.0)).xyz);
	// Dirt and AO gather at the ends and at the foot of the sleeper.
	float foot_ao = mix(0.62, 1.0, smoothstep(0.15, 0.50, n.y));
	float ao = mix(1.0, clamp(rgh.g * 1.15, 0.0, 1.0), 0.65) * foot_ao;
	float end_fade = top ? (smoothstep(0.0, 0.30, UV.x) * smoothstep(0.0, 0.30, 2.6 - UV.x)) : 1.0;
	alb *= mix(0.70, 1.0, end_fade);
	alb *= mix(1.0, 0.70, wetness * 0.80);
	alb = mix(alb, vec3(0.80, 0.84, 0.90), snow * 0.82 * max(n.y, 0.0));
	rough = mix(rough, 0.80, snow * 0.7);
	rough = mix(rough, 0.30, wetness * 0.36);
	alb = mix(alb, alb * 0.72, smoothstep(110.0, 240.0, dist) * 0.6);
	ALBEDO = alb;
	ROUGHNESS = clamp(rough, 0.22, 1.0);
	METALLIC = 0.0;
	SPECULAR = 0.26;
	AO = clamp(ao, 0.0, 1.0);
	AO_LIGHT_AFFECT = 0.18;
}
