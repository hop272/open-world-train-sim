shader_type spatial;
render_mode diffuse_burley, specular_schlick_ggx;
// Train PBR surface: object-space triplanar procedural detail over the flat
// train palette colour. detail_kind: 0 paint, 1 glass, 2 metal, 3 grime,
// 4 roof/dark castings, 5 rubber.
uniform vec3 base_color : source_color = vec3(0.5);
uniform float base_rough = 0.45;
uniform float base_metal = 0.0;
uniform float base_spec = 0.5;
uniform float clearcoat_amt = 0.0;
uniform float clearcoat_rough = 0.05;
uniform float detail_kind = 0.0;
uniform sampler2D detail_alb : source_color, repeat_enable, filter_linear_mipmap_anisotropic;
uniform sampler2D detail_nrm : hint_normal, repeat_enable, filter_linear_mipmap_anisotropic;
uniform sampler2D detail_rgh : repeat_enable, filter_linear_mipmap_anisotropic;
uniform float detail_scale = 1.2;
uniform float normal_strength = 0.5;
uniform float wetness = 0.0;
uniform float emission_energy = 0.0;
uniform vec3 emission_color : source_color = vec3(0.0);
uniform sampler2D refl_tex : filter_linear_mipmap, repeat_disable;
uniform mat4 refl_matrix;
uniform float refl_strength = 0.0;
uniform float refl_gain = 1.1;
global uniform float refl_plane_y;

varying vec3 opos;
varying vec3 onrm;
varying vec3 wpos;

void vertex() {
	opos = VERTEX;
	onrm = NORMAL;
	wpos = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
}

vec3 tri_alb(vec3 p, vec3 bw) {
	return bw.x * texture(detail_alb, vec2(p.z, -p.y)).rgb + bw.y * texture(detail_alb, p.xz).rgb + bw.z * texture(detail_alb, vec2(p.x, p.y)).rgb;
}

vec3 tri_rgh(vec3 p, vec3 bw) {
	return bw.x * texture(detail_rgh, vec2(p.z, -p.y)).rgb + bw.y * texture(detail_rgh, p.xz).rgb + bw.z * texture(detail_rgh, vec2(p.x, p.y)).rgb;
}

vec3 tri_nrm(vec3 n, vec3 tX, vec3 tY, vec3 tZ, vec3 bw) {
	vec3 sx = vec3(sign(n.x), 0.0, 0.0);
	vec3 sy = vec3(0.0, sign(n.y), 0.0);
	vec3 sz = vec3(0.0, 0.0, sign(n.z));
	vec3 nx = vec3(0.0, 0.0, 1.0) * tX.x + vec3(0.0, 1.0, 0.0) * tX.y + sx * tX.z;
	vec3 ny = vec3(1.0, 0.0, 0.0) * tY.x + vec3(0.0, 0.0, 1.0) * tY.y + sy * tY.z;
	vec3 nz = vec3(1.0, 0.0, 0.0) * tZ.x + vec3(0.0, 1.0, 0.0) * tZ.y + sz * tZ.z;
	return normalize(bw.x * nx + bw.y * ny + bw.z * nz);
}

void fragment() {
	vec3 n = normalize(onrm);
	vec3 bw = pow(abs(n), vec3(5.0));
	bw /= max(bw.x + bw.y + bw.z, 0.0001);
	vec3 p = opos * detail_scale;
	vec3 alb = tri_alb(p, bw);
	vec3 rgh = tri_rgh(p, bw);
	vec3 tX = texture(detail_nrm, vec2(p.z, -p.y)).xyz * 2.0 - 1.0;
	vec3 tY = texture(detail_nrm, p.xz).xyz * 2.0 - 1.0;
	vec3 tZ = texture(detail_nrm, vec2(p.x, p.y)).xyz * 2.0 - 1.0;
	tX.xy *= normal_strength;
	tY.xy *= normal_strength;
	tZ.xy *= normal_strength;
	vec3 detail_n = tri_nrm(n, tX, tY, tZ, bw);
	// Rotate the object-space detail normal to world space with the model basis.
	vec3 wnrm = normalize((MODEL_MATRIX * vec4(normalize(n + detail_n * 0.65 - n * 0.65), 0.0)).xyz);

	vec3 col = base_color;
	float rough = base_rough;
	float metal = base_metal;
	float ao = 1.0;
	float cc = clearcoat_amt;
	float ccr = clearcoat_rough;
	if (detail_kind < 0.5) {
		// Glossy paint: orange-peel micro normal, slight dirt modulation, clearcoat.
		col = base_color * (0.86 + 0.20 * alb.g);
		rough = clamp(base_rough * (0.82 + 0.36 * rgh.r), 0.12, 0.80);
		ao = 0.92 + 0.08 * rgh.g;
	} else if (detail_kind < 1.5) {
		// Window glass: very smooth, slight waviness and rain marks in the normal.
		col = base_color * (0.88 + 0.18 * alb.g);
		rough = clamp(0.035 + 0.06 * rgh.r, 0.02, 0.16);
		metal = 0.0;
		cc = 1.0;
		ccr = 0.02;
		ao = 1.0;
	} else if (detail_kind < 2.5) {
		// Steel, wheels and bogie castings: worn metal, grime in the cavities.
		col = base_color * (0.72 + 0.48 * alb.g);
		rough = clamp(base_rough * (0.65 + 0.75 * rgh.r), 0.16, 0.85);
		metal = clamp(base_metal, 0.0, 1.0);
		ao = mix(0.65, 1.0, rgh.g);
		cc = 0.0;
	} else if (detail_kind < 3.5) {
		// Underframe and coal: brake dust, rust bloom and oil streaks.
		col = mix(base_color, alb * base_color * 1.9 + vec3(0.05, 0.035, 0.02), 0.62);
		rough = clamp(0.78 + 0.20 * rgh.r - 0.10 * base_rough, 0.45, 0.98);
		metal = 0.0;
		ao = mix(0.55, 1.0, rgh.g);
		cc = 0.0;
	} else if (detail_kind < 4.5) {
		// Roof and dark castings: dusty, sun-bleached, lightly textured.
		col = base_color * (0.74 + 0.52 * alb.g);
		rough = clamp(base_rough * (0.80 + 0.45 * rgh.r), 0.22, 0.95);
		metal = base_metal * 0.5;
		ao = mix(0.70, 1.0, rgh.g);
		cc = clearcoat_amt * 0.35;
	} else {
		// Rubber, hoses and seals: matte, slightly mottled.
		col = base_color * (0.80 + 0.35 * alb.g);
		rough = clamp(0.86 + 0.12 * rgh.r, 0.65, 0.99);
		metal = 0.0;
		ao = 0.9;
		cc = 0.0;
	}
	// Rain: paint, glass and metal go darker and glossier.
	float wet = clamp(wetness, 0.0, 1.0);
	if (detail_kind < 2.5 || detail_kind > 3.5) {
		col *= mix(1.0, 0.76, wet * 0.75);
		rough = mix(rough, 0.08, wet * (detail_kind < 1.5 ? 0.30 : 0.45));
		cc = max(cc, wet * 0.55);
	}
	if (detail_kind < 0.5) {
		// Slight darkening low on the body where brake dust clings.
		float low = smoothstep(0.55, -0.85, opos.y);
		col *= mix(1.0, 0.84, low * 0.7);
		rough = mix(rough, 0.82, low * 0.35);
	}
	// Planar reflection on painted sides and glass, fading with wetness.
	if (detail_kind < 1.5 && refl_strength > 0.001 && CAMERA_POSITION_WORLD.y > refl_plane_y) {
		vec4 cp = refl_matrix * vec4(wpos, 1.0);
		vec2 ruv = cp.xy / max(cp.w, 0.0001);
		if (ruv.x > 0.0 && ruv.x < 1.0 && ruv.y > 0.0 && ruv.y < 1.0) {
			vec3 vdir = normalize(CAMERA_POSITION_WORLD - wpos);
			float fres = pow(1.0 - clamp(dot(vdir, wnrm), 0.0, 1.0), 3.0);
			vec3 rc = texture(refl_tex, ruv).rgb * refl_gain;
			float rw = (detail_kind < 0.5) ? wet : mix(0.18, 1.0, wet);
			col = mix(col, rc, clamp((0.18 + 0.62 * fres) * rw * refl_strength, 0.0, 0.85));
		}
	}
	NORMAL = normalize((VIEW_MATRIX * vec4(wnrm, 0.0)).xyz);
	ALBEDO = col;
	ROUGHNESS = clamp(rough, 0.02, 1.0);
	METALLIC = metal;
	SPECULAR = base_spec;
	AO = clamp(ao, 0.0, 1.0);
	AO_LIGHT_AFFECT = 0.2;
	CLEARCOAT = cc;
	CLEARCOAT_ROUGHNESS = ccr;
	// Soft light wrapping the paint and glass edges (grazing rim sheen).
	RIM = (detail_kind < 0.5) ? 0.26 : ((detail_kind < 1.5) ? 0.48 : 0.12);
	RIM_TINT = 0.62;
	BACKLIGHT = col * vec3(1.0, 0.92, 0.84) * ((detail_kind < 0.5) ? 0.07 : 0.0);
	if (emission_energy > 0.0) {
		EMISSION = emission_color * emission_energy;
	}
}
