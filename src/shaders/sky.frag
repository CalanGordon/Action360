#version 450
// The sky: pale at the horizon, where it is the haze's colour (ground.frag, object.frag), and blue overhead, with the sun
// and its glow, as light, which the screen's curve then takes as theirs is. A little noise, less than a step of the
// screen's 256 shades, keeps its slow change from showing as bands.

layout(location = 0) in vec3 v_ray;
layout(location = 0) out vec4 o_color;
layout(push_constant) uniform Push {
	// xyz: the unit vector to the sun.
	vec4 sun;
	// rgb: the sky at the horizon.
	vec4 horizon;
	// rgb: the sky overhead.
	vec4 zenith;
	// rgb: the sun's glow, as the haze has it too.
	vec4 glow;
} pc;

void main()
{
	vec3 ray = normalize(v_ray);
	float low = 1.0 - clamp(ray.y, 0.0, 1.0);
	float low2 = low * low;
	vec3 colour = mix(pc.zenith.rgb, pc.horizon.rgb, low2 * low2);
	float toward = max(dot(ray, pc.sun.xyz), 0.0);
	float toward2 = toward * toward;
	float toward4 = toward2 * toward2;
	float near_sun = max(toward, 0.0001);
	colour += pc.glow.rgb * (toward4 * toward4 + pow(near_sun, 90.0) * 2.0 + pow(near_sun, 1500.0) * 14.0);
	colour = sqrt(colour * 0.9775 / (1.0 + colour * 0.85));
	float noise = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
	o_color = vec4(colour + vec3((noise - 0.5) * 0.006), 1.0);
}
