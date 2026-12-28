#version 450
// A puff of smoke or dust: the cloud's picture, lit. smoke.vert says how.

layout(location = 0) in vec3 v_paint;
layout(location = 1) in vec3 v_sun_first;
layout(location = 2) in vec3 v_sun_second;
layout(location = 3) in vec3 v_sky_first;
layout(location = 4) in vec3 v_sky_second;
layout(location = 5) in vec3 v_sunlit;
layout(location = 6) in vec3 v_skylit;
layout(location = 7) in vec3 v_fire;
layout(location = 8) in vec4 v_air;
layout(location = 0) out vec4 o_color;
// rgb: how bright the cloud is lit from its right, its top and its back, as square roots. a: how much it hides.
layout(set = 0, binding = 0) uniform sampler2D u_lit;
// rgb: the same from its left, its bottom and its front.
layout(set = 0, binding = 1) uniform sampler2D u_lit_too;

void main()
{
	vec4 first = texture(u_lit, v_paint.xy);
	vec3 second = texture(u_lit_too, v_paint.xy).rgb;
	vec3 lit_first = first.rgb * first.rgb;
	vec3 lit_second = second * second;
	float sun = dot(v_sun_first, lit_first) + dot(v_sun_second, lit_second);
	float sky = dot(v_sky_first, lit_first) + dot(v_sky_second, lit_second);
	// A flame's light shows most where the smoke before it is thin.
	vec3 shade = v_sunlit * sun + v_skylit * sky + v_fire * (0.3 + 0.7 * lit_second.b);
	// The haze and the screen's curve, as everything has them (object.frag).
	shade = mix(shade, v_air.rgb, v_air.a);
	shade = sqrt(shade * 0.9775 / (1.0 + shade * 0.85));
	o_color = vec4(shade, first.a * v_paint.z);
}
