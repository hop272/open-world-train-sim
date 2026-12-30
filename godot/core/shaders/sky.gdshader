shader_type sky;
// Panorama sky with analytic stars and moon. The HDRI panorama carries the
// gradient, clouds and soft sun glow; stars and the moon are drawn here at full
// viewport resolution so they stay crisp and round at any sky size.
uniform sampler2D panorama : filter_linear, repeat_enable;
uniform float star_strength = 0.0;
uniform vec3 moon_dir = vec3(0.0, 1.0, 0.0);
uniform float moon_energy = 0.0;
uniform vec3 moon_col : source_color = vec3(0.82, 0.90, 1.0);

float hash13(vec3 p) {
	p = fract(p * 0.1031);
	p += dot(p, p.yzx + 33.33);
	return fract((p.x + p.y) * p.z);
}

vec3 star_layer(vec3 d, float cells, float thresh, float core, float gain) {
	vec3 p = d * cells;
	vec3 ip = floor(p);
	vec3 fp = fract(p) - 0.5;
	float h = hash13(ip + cells * 0.713);
	if (h <= thresh) {
		return vec3(0.0);
	}
	vec3 off = vec3(hash13(ip + 1.13), hash13(ip + 2.27), hash13(ip + 3.41)) - 0.5;
	vec3 q = (fp - off * 0.55) / core;
	float dist = length(q);
	float star = smoothstep(1.0, 0.0, dist);
	star *= star;
	float mag = (h - thresh) / (1.0 - thresh);
	float tw = 0.62 + 0.38 * hash13(ip + 5.51);
	float cool = hash13(ip + 7.77);
	vec3 tint = mix(vec3(0.82, 0.90, 1.0), vec3(1.0, 0.94, 0.84), cool);
	return tint * star * mag * tw * gain;
}

void sky() {
	vec3 d = normalize(EYEDIR);
	vec2 uv = vec2(atan(d.x, -d.z) / (2.0 * PI) + 0.5, acos(clamp(d.y, -1.0, 1.0)) / PI);
	vec3 col = texture(panorama, uv).rgb;
	if (star_strength > 0.001 && d.y > -0.03) {
		float horizon = smoothstep(-0.03, 0.12, d.y);
		col += star_layer(d, 105.0, 0.955, 0.140, 2.2) * star_strength * horizon;
		col += star_layer(d, 46.0, 0.972, 0.180, 4.5) * star_strength * horizon;
	}
	if (moon_energy > 0.001) {
		vec3 md = normalize(moon_dir);
		float cd = clamp(dot(d, md), -1.0, 1.0);
		float ang = acos(cd);
		float disc = smoothstep(0.0145, 0.0110, ang);
		float halo = exp(-ang * ang / 0.0035) * 0.10 + pow(max(cd, 0.0), 90.0) * 0.035;
		float m = (disc * 1.7 + halo) * clamp(moon_energy / 0.22, 0.0, 1.0);
		col += moon_col * m;
	}
	COLOR = col;
}
