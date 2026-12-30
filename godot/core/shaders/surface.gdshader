shader_type spatial;
render_mode diffuse_burley, specular_schlick_ggx, cull_disabled;
// World-space triplanar PBR surface for lineside and scenery meshes (no UVs).
// Albedo texture is a modulation map; the mesh vertex colour gives the base hue.
// Adds parallax depth from the height channel and optional emissive signal lenses.
global uniform float refl_plane_y;

uniform sampler2D albedo_tex : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D normal_tex : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D rough_tex : filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D roof_albedo_tex : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D roof_normal_tex : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D roof_rough_tex : filter_linear_mipmap_anisotropic, repeat_enable;
// Second and third wall sets (stone, render) and second roof set (clay tile);
// the vertex alpha picks the set: wall 0 brick / 0.5 stone / 1 render,
// roof 0 slate / 1 tile.
uniform sampler2D wall_b_alb : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D wall_b_nrm : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D wall_b_rgh : filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D wall_c_alb : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D wall_c_nrm : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D wall_c_rgh : filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D roof2_albedo_tex : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D roof2_normal_tex : hint_normal, filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D roof2_rough_tex : filter_linear_mipmap_anisotropic, repeat_enable;
uniform sampler2D refl_tex : filter_linear_mipmap, repeat_disable;

uniform float tex_scale = 0.5;
uniform float tex_scale_b = 0.5556;
uniform float tex_scale_c = 0.5263;
uniform float roof_scale = 0.42;
uniform float roof_scale_b = 0.3333;
uniform float normal_strength = 1.0;
uniform float rough_scale = 1.0;
uniform float rough_min = 0.04;
uniform float ao_strength = 0.85;
uniform float metallic = 0.0;
uniform float specular = 0.35;
uniform float wetness = 0.0;
uniform float snow = 0.0;
uniform float puddle_amount = 0.0;
uniform float refl_strength = 0.0;
uniform float refl_gain = 1.2;
uniform float parallax_depth = 0.016;
uniform float surface_detail = 1.0;
uniform float emissive_lights = 0.0;
uniform vec3 tint : source_color = vec3(1.0, 1.0, 1.0);
uniform bool use_vertex_color = true;
uniform bool roof_mode = false;
uniform bool wall_sets = false;
uniform mat4 refl_matrix;

varying vec3 wpos;
varying vec3 wnrm;
varying vec3 vcol;
varying float valpha;

// Mesh vertex colours are authored in sRGB (as the old StandardMaterial3D
// with vertex_color_is_srgb did); the albedo maps and lights work in linear.
vec3 srgb_to_linear(vec3 c) {
	return mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), step(vec3(0.04045), c));
}

void vertex() {
	wpos = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
	wnrm = normalize((MODEL_MATRIX * vec4(NORMAL, 0.0)).xyz);
	vcol = use_vertex_color ? srgb_to_linear(COLOR.rgb) : vec3(1.0);
	valpha = COLOR.a;
}

vec2 tri_uv(vec3 p, int axis, float sc) {
	if (axis == 0) return vec2(p.z, -p.y) * sc;
	if (axis == 1) return p.xz * sc;
	return vec2(p.x, p.y) * sc;
}

// World-space normal from the three per-axis tangent-space normals.
vec3 tri_world_normal(vec3 n, vec3 tX, vec3 tY, vec3 tZ, vec3 bw) {
	vec3 sx = vec3(sign(n.x), 0.0, 0.0);
	vec3 sy = vec3(0.0, sign(n.y), 0.0);
	vec3 sz = vec3(0.0, 0.0, sign(n.z));
	vec3 nx = vec3(0.0, 0.0, 1.0) * tX.x + vec3(0.0, 1.0, 0.0) * tX.y + sx * tX.z;
	vec3 ny = vec3(1.0, 0.0, 0.0) * tY.x + vec3(0.0, 0.0, 1.0) * tY.y + sy * tY.z;
	vec3 nz = vec3(1.0, 0.0, 0.0) * tZ.x + vec3(0.0, 1.0, 0.0) * tZ.y + sz * tZ.z;
	return normalize(bw.x * nx + bw.y * ny + bw.z * nz);
}

float tri_height(sampler2D rg, vec3 p, vec3 bw, float sc) {
	float h = bw.x * texture(rg, tri_uv(p, 0, sc)).b + bw.y * texture(rg, tri_uv(p, 1, sc)).b + bw.z * texture(rg, tri_uv(p, 2, sc)).b;
	return h;
}

void sample_tri(sampler2D a, sampler2D nm, sampler2D rg, vec3 p, vec3 bw, float sc, float ns,
		out vec3 alb, out vec3 rgh, out vec3 tX, out vec3 tY, out vec3 tZ) {
	vec2 uX = tri_uv(p, 0, sc);
	vec2 uY = tri_uv(p, 1, sc);
	vec2 uZ = tri_uv(p, 2, sc);
	alb = bw.x * texture(a, uX).rgb + bw.y * texture(a, uY).rgb + bw.z * texture(a, uZ).rgb;
	rgh = bw.x * texture(rg, uX).rgb + bw.y * texture(rg, uY).rgb + bw.z * texture(rg, uZ).rgb;
	tX = texture(nm, uX).xyz * 2.0 - 1.0;
	tY = texture(nm, uY).xyz * 2.0 - 1.0;
	tZ = texture(nm, uZ).xyz * 2.0 - 1.0;
	tX.xy *= ns;
	tY.xy *= ns;
	tZ.xy *= ns;
}

void fragment() {
	vec3 n = normalize(wnrm);
	// The material is drawn from both sides so buildings are solid from every
	// side. Flip the normal on the back face so it is lit from the side that
	// the camera sees.
	if (!FRONT_FACING) n = -n;
	bool roof = roof_mode && n.y > 0.55;
	vec3 bw = pow(abs(n), vec3(5.0));
	bw /= max(bw.x + bw.y + bw.z, 0.0001);
	vec3 view_w = normalize(CAMERA_POSITION_WORLD - wpos);
	float dist = length(CAMERA_POSITION_WORLD - wpos);
	// Parallax and strong detail normals shimmer at distance. Fade them out
	// smoothly so walls and roofs stay steady while the camera moves.
	float far_fade = 1.0 - smoothstep(90.0, 260.0, dist);
	float ns = normal_strength * mix(0.45, 1.0, far_fade);
	vec3 p = wpos;
	if (surface_detail > 0.5 && parallax_depth > 0.0 && far_fade > 0.01) {
		float sc0 = roof ? roof_scale : tex_scale;
		float h0;
		if (roof) {
			h0 = tri_height(roof_rough_tex, wpos, bw, sc0);
		} else {
			h0 = tri_height(rough_tex, wpos, bw, sc0);
		}
		// Back the sample point along the view ray, scaled in texture tile space.
		p = wpos - view_w * ((h0 - 0.5) * parallax_depth * 2.0 * far_fade);
	}
	vec3 alb;
	vec3 rgh;
	vec3 tX;
	vec3 tY;
	vec3 tZ;
	vec3 wn;
	if (roof) {
		// Slate (alpha 0) or clay tile (alpha 1).
		vec3 a1, r1, x1, y1, z1, a2, r2, x2, y2, z2;
		sample_tri(roof_albedo_tex, roof_normal_tex, roof_rough_tex, p, bw, roof_scale, ns, a1, r1, x1, y1, z1);
		sample_tri(roof2_albedo_tex, roof2_normal_tex, roof2_rough_tex, p, bw, roof_scale_b, ns, a2, r2, x2, y2, z2);
		float wt = smoothstep(0.3, 0.7, valpha);
		alb = mix(a1, a2, wt);
		rgh = mix(r1, r2, wt);
		wn = normalize(mix(tri_world_normal(n, x1, y1, z1, bw), tri_world_normal(n, x2, y2, z2, bw), wt));
	} else if (wall_sets) {
		// Brick (alpha 0), stone (alpha 0.5) or render (alpha 1).
		vec3 a1, r1, x1, y1, z1, a2, r2, x2, y2, z2, a3, r3, x3, y3, z3;
		sample_tri(albedo_tex, normal_tex, rough_tex, p, bw, tex_scale, ns, a1, r1, x1, y1, z1);
		sample_tri(wall_b_alb, wall_b_nrm, wall_b_rgh, p, bw, tex_scale_b, ns, a2, r2, x2, y2, z2);
		sample_tri(wall_c_alb, wall_c_nrm, wall_c_rgh, p, bw, tex_scale_c, ns, a3, r3, x3, y3, z3);
		float ws = smoothstep(0.28, 0.42, valpha);   // 0 brick, 1 else
		float wr = smoothstep(0.62, 0.78, valpha);   // 1 render
		float w0 = 1.0 - ws, w1 = ws * (1.0 - wr), w2 = wr;
		alb = a1 * w0 + a2 * w1 + a3 * w2;
		rgh = r1 * w0 + r2 * w1 + r3 * w2;
		wn = normalize(tri_world_normal(n, x1, y1, z1, bw) * w0 + tri_world_normal(n, x2, y2, z2, bw) * w1 + tri_world_normal(n, x3, y3, z3, bw) * w2);
	} else {
		sample_tri(albedo_tex, normal_tex, rough_tex, p, bw, tex_scale, ns, alb, rgh, tX, tY, tZ);
		wn = tri_world_normal(n, tX, tY, tZ, bw);
	}
	vec3 base = alb * tint * vcol;
	float rough = clamp(rgh.r * rough_scale, rough_min, 1.0);
	float ao = mix(1.0, clamp(rgh.g * 1.15, 0.0, 1.0), ao_strength);
	// Wetness: darker, glossier, and puddles on flat faces with the planar reflection.
	float wet = clamp(wetness + (roof ? 0.35 : 0.0), 0.0, 1.0);
	float pud = puddle_amount * smoothstep(0.50, 0.30, rgh.b) * smoothstep(0.86, 0.98, n.y);
	base *= mix(1.0, 0.62, wet * 0.8 + pud * 0.4);
	float snoww = snow * smoothstep(0.20, 0.80, n.y) * (roof ? 1.0 : 0.82);
	base = mix(base, vec3(0.80, 0.84, 0.90), snoww);
	rough = mix(rough, 0.78, snoww);
	rough = mix(rough, 0.14, wet * 0.45);
	rough = mix(rough, 0.03, pud);
	vec3 col = base;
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
	ROUGHNESS = rough;
	METALLIC = metallic;
	SPECULAR = specular;
	AO = ao;
	AO_LIGHT_AFFECT = 0.15;
	// Saturated bright lens colours (signals, lamps) glow; brick and timber stay dark.
	if (emissive_lights > 0.0) {
		float mx = max(vcol.r, max(vcol.g, vcol.b));
		float mn = min(vcol.r, min(vcol.g, vcol.b));
		float sat = mx - mn;
		float lit = clamp((sat - 0.35) * 2.4, 0.0, 1.0) * smoothstep(0.55, 0.92, mx);
		EMISSION = base * lit * emissive_lights;
	}
}
