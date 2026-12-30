shader_type spatial;
render_mode diffuse_burley, specular_schlick_ggx;
// Sleepers: timber or concrete grain chosen per sleeper by vertex alpha
// (1 = timber, 0 = concrete); UVs run along the sleeper (U) and across (V).
uniform sampler2D timber_albedo : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D timber_normal : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D timber_rough : filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D concrete_albedo : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D concrete_normal : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D concrete_rough : filter_linear_mipmap_anisotropic, repeat_enable;
uniform float wetness = 0.0;
uniform float snow = 0.0;
uniform float parallax_depth = 0.012;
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
	// Box UVs are in metres: top is 2.6 m along (U) by 0.26 m across (V).
	vec2 uv = top ? vec2(UV.x * 0.48, UV.y * 4.2 + UV.x * 0.035) : vec2(UV.x * 1.8 + UV.y * 0.6, UV.y * 2.5);
	vec2 uvc = top ? vec2(UV.x * 0.9, UV.y * 5.6 + UV.x * 0.08) : vec2(UV.x * 3.4 + UV.y * 0.8, UV.y * 4.0);
	vec3 view_w = normalize(CAMERA_POSITION_WORLD - wpos);
	float dist = length(CAMERA_POSITION_WORLD - wpos);
	float near_fade = 1.0 - smoothstep(40.0, 130.0, dist);
	float ns = normal_strength * mix(0.30, 1.0, near_fade);
	// Parallax depth from the height channel of the roughness map.
	float h_t = texture(timber_rough, uv).b;
	float h_c = texture(concrete_rough, uvc).b;
	float h = mix(h_c, h_t, timber);
	if (surface_detail > 0.5 && parallax_depth > 0.0 && near_fade > 0.01) {
		vec3 t = normalize(cross(vec3(0.0, 1.0, 0.0), n) + vec3(0.0001, 0.0, 0.0));
		vec3 b = cross(n, t);
		vec2 vt = vec2(dot(view_w, t), dot(view_w, b));
		vec2 shift = -vt / max(abs(view_w.y) + 0.35, 0.35) * ((h - 0.5) * parallax_depth * 3.0 * near_fade);
		uv += shift * timber;
		uvc += shift * (1.0 - timber);
	}
	vec3 tA = texture(timber_albedo, uv).rgb;
	vec3 tR = texture(timber_rough, uv).rgb;
	vec3 tN = texture(timber_normal, uv).xyz * 2.0 - 1.0;
	vec3 cA = texture(concrete_albedo, uvc).rgb;
	vec3 cR = texture(concrete_rough, uvc).rgb;
	vec3 cN = texture(concrete_normal, uvc).xyz * 2.0 - 1.0;
	// Timber creosote is dark; lift it so the grain reads brown in dry weather.
	vec3 tLift = tA * vec3(2.08, 1.76, 1.44);
	vec3 alb = mix(cA, tLift, timber) * vcol.rgb;
	vec3 rgh = mix(cR, tR, timber);
	float rough = mix(0.84, 0.86, timber);
	rough = mix(rough, clamp(rgh.r, 0.55, 0.98), 0.55);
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
	rough = mix(rough, 0.22, wetness * 0.42);
	alb = mix(alb, alb * 0.72, smoothstep(110.0, 240.0, dist) * 0.6);
	ALBEDO = alb;
	ROUGHNESS = clamp(rough, 0.08, 1.0);
	METALLIC = 0.0;
	SPECULAR = 0.32;
	AO = clamp(ao, 0.0, 1.0);
	AO_LIGHT_AFFECT = 0.18;
}
