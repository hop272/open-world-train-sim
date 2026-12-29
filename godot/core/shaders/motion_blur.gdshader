shader_type canvas_item;
// Light radial motion blur for the 3D view at speed. Drawn on a canvas layer
// below the HUD and menu, so UI stays sharp and unchanged.
uniform sampler2D screen_tex : hint_screen_texture, filter_linear_mipmap;
uniform float strength = 0.0;
uniform vec2 center = vec2(0.5, 0.5);

void fragment() {
	vec2 uv = SCREEN_UV;
	vec2 v = (uv - center) * strength;
	vec3 c = texture(screen_tex, uv).rgb * 0.30;
	const int N = 7;
	for (int i = 0; i < N; i++) {
		float t = (float(i) + 0.5) / float(N) - 0.5;
		vec2 p = clamp(uv + v * t, vec2(0.001), vec2(0.999));
		c += texture(screen_tex, p).rgb * (0.70 / float(N));
	}
	COLOR = vec4(c, 1.0);
}
