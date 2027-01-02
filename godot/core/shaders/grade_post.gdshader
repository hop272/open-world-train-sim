shader_type canvas_item;
// Final grade for the 3D view: clean cool clear weather, greyer rain, warmer
// dawn and dusk, plus a gentle vignette that can be turned off. There is no
// film grain by default (grain = 0 keeps the image clean and crisp).
// Drawn on a canvas layer above the 3D view and sharpen, below the HUD.
uniform sampler2D screen_tex : hint_screen_texture, filter_linear, repeat_disable;
uniform float enabled = 1.0;
uniform vec3 gain = vec3(1.0);
uniform vec3 lift = vec3(0.0);
uniform float contrast = 1.05;
uniform float saturation = 1.0;
uniform float vignette = 0.20;
uniform float grain = 0.0;
uniform float time_s = 0.0;

float hash12(vec2 p) {
	vec3 p3 = fract(vec3(p.xyx) * 0.1031);
	p3 += dot(p3, p3.yzx + 33.33);
	return fract((p3.x + p3.y) * p3.z);
}

void fragment() {
	vec2 uv = SCREEN_UV;
	vec3 c = texture(screen_tex, uv).rgb;
	if (enabled > 0.5) {
		// White balance and gain, then a small lift so shadows keep detail.
		c *= gain;
		c = c * (1.0 - lift) + lift;
		// Contrast about mid grey, keeping the clear look crisp.
		c = (c - 0.5) * contrast + 0.5;
		// Saturation around perceptual luma.
		float luma = dot(c, vec3(0.2126, 0.7152, 0.0722));
		c = mix(vec3(luma), c, saturation);
		// Gentle vignette (off when vignette = 0).
		if (vignette > 0.0001) {
			vec2 d = uv - 0.5;
			d.x *= 1.25;
			float r = dot(d, d);
			c *= 1.0 - vignette * smoothstep(0.10, 0.62, r);
		}
		// Fine film grain, stronger in the shadows than in the highlights.
		if (grain > 0.0001) {
			vec2 px = floor(uv / SCREEN_PIXEL_SIZE);
			float g = hash12(px + vec2(time_s * 61.7, time_s * 37.3)) - 0.5;
			float amount = grain * (1.0 - 0.65 * clamp(dot(c, vec3(0.3333)), 0.0, 1.0));
			c += vec3(g) * amount;
		}
		c = clamp(c, 0.0, 1.0);
	}
	COLOR = vec4(c, 1.0);
}
