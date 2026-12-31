shader_type spatial;
render_mode diffuse_burley, cull_disabled;
// Instanced trees. Two surfaces share this shader:
//   leaf_mode = 1 : alpha-tested leaf / needle cards (opaque pass, discard cut)
//   leaf_mode = 0 : opaque bark (trunk and branches)
// The shared broadleaf / conifer prototypes carry three LOD levels in one vertex
// buffer; UV2.x is the LOD level (0 near, 1 middle, 2 far) and UV2.y the card id
// (0 on bark). Unused LOD levels and trees past the fade distance collapse to
// their base point, so they draw no pixels. Trees stay still: the Godot world
// has no wind sway on trees, and this shader adds none.
global uniform float refl_plane_y;

uniform sampler2D leaf_tex : source_color, filter_linear_mipmap_anisotropic, repeat_disable;
uniform sampler2D bark_tex : source_color, filter_linear_mipmap_anisotropic, repeat_enable;
uniform float leaf_mode = 1.0;
uniform float leaf_px = 256.0;                       // leaf texture width in pixels (alpha mip fix)
uniform vec3 jitter = vec3(0.07, 0.05, 0.07);        // per-tree card move (prototype units)
uniform float lod1_dist = 70.0;                      // metres: LOD0 -> LOD1
uniform float lod2_dist = 240.0;                     // metres: LOD1 -> LOD2
uniform float fade_start = 650.0;                    // metres: far trees start to shrink
uniform float fade_end = 820.0;                      // metres: trees gone
// Grass uses a smooth three-level handoff (lod_blend = 1): the old level shrinks
// into the ground while the next grows in over a wide band. No hard LOD switch
// and no hard ring. Tree and bush materials keep lod_blend = 0.
uniform float lod_blend = 0.0;
uniform float lod0_fade_start = 26.0;                // metres: near tufts start to hand off
uniform float lod0_fade_end = 46.0;                  // metres: mid cards fully in
uniform float lod1_fade_start = 86.0;                // metres: mid cards start to hand off
uniform float lod1_fade_end = 122.0;                 // metres: far card fully in
uniform float backlight_strength = 0.40;
uniform vec3 backlight_tint : source_color = vec3(0.85, 1.0, 0.5);

varying vec3 v_wpos;
varying vec3 v_wnrm;
varying vec2 v_uv;
varying vec3 v_shade;
varying vec3 v_tint;

float tree_hash(float x) {
	return fract(sin(x * 12.9898) * 43758.5453);
}

void vertex() {
	vec3 base = (MODEL_MATRIX * vec4(0.0, 0.0, 0.0, 1.0)).xyz;
	vec3 eye = INV_VIEW_MATRIX[3].xyz;
	float d = distance(base, eye);
	if (lod_blend > 0.5) {
		// Grass: cross-fade three geometry levels by shrinking each into its
		// base over overlapping bands, then fade the last level into the ground.
		float t01 = smoothstep(lod0_fade_start, lod0_fade_end, d);
		float t12 = smoothstep(lod1_fade_start, lod1_fade_end, d);
		float tout = smoothstep(fade_start, fade_end, d);
		float level = UV2.x;
		float w = 0.0;
		if (level < 0.5) w = 1.0 - t01;
		else if (level < 1.5) w = t01 * (1.0 - t12);
		else w = t12 * (1.0 - tout);
		vec3 v = VERTEX;
		// The far level is one card: turn it about the vertical axis to face
		// the camera, using the instance's own horizontal axes so the
		// per-instance width and height scale stay intact.
		if (level > 1.5) {
			vec3 cam = eye - base;
			vec3 mx = MODEL_MATRIX[0].xyz;
			vec3 mz = MODEL_MATRIX[2].xyz;
			float lx = 0.0;
			float lz = 0.0;
			float lmx = length(mx);
			float lmz = length(mz);
			if (lmx > 1e-6 || lmz > 1e-6) {
				lx = dot(cam, mx / max(lmx, 1e-6));
				lz = dot(cam, mz / max(lmz, 1e-6));
			}
			float ll = sqrt(lx * lx + lz * lz);
			if (ll > 1e-4) {
				vec2 side = vec2(-lz, lx) / ll;
				v = vec3(side.x * VERTEX.x, VERTEX.y, side.y * VERTEX.x);
			}
		}
		VERTEX = v * w;
	} else {
		float lod = d < lod1_dist ? 0.0 : (d < lod2_dist ? 1.0 : 2.0);
		// Collapse vertices of detail levels this distance does not use.
		float keep = UV2.x > lod + 0.5 ? 0.0 : 1.0;
		// Fade distant trees out by shrinking them into their trunk base.
		float fade = clamp((fade_end - d) / max(fade_end - fade_start, 1.0), 0.0, 1.0);
		// Move every leaf card a little differently for every tree: the crown shape
		// changes from tree to tree without extra meshes.
		float card = step(0.001, UV2.y);
		float s = INSTANCE_CUSTOM.a;
		float k = UV2.y * 37.0 + s * 73.0;
		vec3 h = vec3(tree_hash(k), tree_hash(k + 1.7), tree_hash(k + 3.9)) - 0.5;
		VERTEX += h * jitter * card;
		VERTEX *= keep * fade;
	}
	v_wpos = (MODEL_MATRIX * vec4(VERTEX, 1.0)).xyz;
	v_wnrm = normalize(MODEL_NORMAL_MATRIX * NORMAL);
	v_uv = UV;
	v_shade = COLOR.rgb;
	v_tint = INSTANCE_CUSTOM.rgb;
}

void fragment() {
	if (CAMERA_POSITION_WORLD.y < refl_plane_y && v_wpos.y < refl_plane_y) {
		discard;
	}
	if (leaf_mode > 0.5) {
		vec4 t = texture(leaf_tex, v_uv);
		ALBEDO = t.rgb * v_shade * v_tint;
		// Alpha-tested foliage in the opaque pass. A plain discard cut is used
		// instead of ALPHA_SCISSOR: it needs no alpha-test depth pre-pass, so
		// every covered pixel is shaded once, and the cut edge is sharp (no
		// blending, no halo). As mip maps average the leaf alpha down with
		// distance, lower the cut-off so leaf cover stays steady and far crowns
		// do not thin out to bare twigs.
		float mip = clamp(log2(max(fwidth(v_uv.x), fwidth(v_uv.y)) * leaf_px), 0.0, 4.0);
		if (t.a < mix(0.46, 0.16, clamp(mip / 3.0, 0.0, 1.0))) {
			discard;
		}
		ROUGHNESS = 0.88;
		SPECULAR = 0.20;
		METALLIC = 0.0;
		// Soft leaf normal: authored crown-outward direction leaning to the sky.
		// No back-face flip: thin leaves scatter light through the card, so both
		// sides get the same normal and no mirror-white back faces.
		vec3 wn = normalize(v_wnrm + vec3(0.0, 0.40, 0.0));
		NORMAL = normalize((VIEW_MATRIX * vec4(wn, 0.0)).xyz);
		BACKLIGHT = ALBEDO * backlight_tint * backlight_strength;
	} else {
		ALBEDO = texture(bark_tex, v_uv).rgb * v_shade;
		ROUGHNESS = 0.92;
		SPECULAR = 0.16;
		METALLIC = 0.0;
		vec3 wn = normalize(v_wnrm);
		NORMAL = normalize((VIEW_MATRIX * vec4(wn, 0.0)).xyz);
	}
}
