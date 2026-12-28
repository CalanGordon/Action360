#version 450
// A puff of smoke or dust: the cloud's picture, lit, as a ball of smoke and not a flat picture. smoke.vert says how
// it is lit.
//
// The ball is as deep, here, as its picture is thick, and it is asked how far off what is behind it stands (the
// depth the frame has drawn so far, copied to a picture): the smoke shows by how much of its depth lies before
// that. So a puff sinks into the ground and into walls with no line where they meet, and one the eye is in thins
// as the eye passes through it. What it gives is its colour times how much it hides, and how much it hides: it is
// laid over what is there as it is, or drawn small first and that laid over (src/smoke_draw.c).

layout(location = 0) in vec4 v_paint;
layout(location = 1) in vec3 v_sun_first;
layout(location = 2) in vec3 v_sun_second;
layout(location = 3) in vec3 v_sky_first;
layout(location = 4) in vec3 v_sky_second;
layout(location = 5) in vec3 v_sunlit;
layout(location = 6) in vec3 v_skylit;
layout(location = 7) in vec3 v_fire;
layout(location = 8) in vec4 v_air;
layout(location = 9) in vec3 v_screen;
layout(location = 0) out vec4 o_color;
// rgb: how bright the cloud is lit from its right, its top and its back, as square roots. a: how much it hides.
layout(set = 0, binding = 0) uniform sampler2D u_lit;
// rgb: the same from its left, its bottom and its front.
layout(set = 0, binding = 1) uniform sampler2D u_lit_too;
// The depth of what the frame has drawn, 0 at the nearest to 1.
layout(set = 0, binding = 2) uniform sampler2D u_depth;
layout(push_constant) uniform Push {
	// Something whose depth is d stands x over (d - y) off, metres. zw: added to the place on the screen, to ask
	// one texel of the depth for each pixel of a smaller picture.
	vec4 depth;
} pc;

void main()
{
	vec4 first = texture(u_lit, v_paint.xy);
	vec3 second = texture(u_lit_too, v_paint.xy).rgb;
	float behind = pc.depth.x / (texture(u_depth, v_screen.xy / v_screen.z + pc.depth.zw).r - pc.depth.y);
	// The ball's depth here, each way from its middle: all of its reach where the cloud is thick, a third at its wisps.
	float deep = v_paint.w * (0.3 + 0.7 * first.a);
	float seen = clamp((min(v_screen.z + deep, behind) - max(v_screen.z - deep, 0.0)) / (2.0 * deep), 0.0, 1.0);
	vec3 lit_first = first.rgb * first.rgb;
	vec3 lit_second = second * second;
	float sun = dot(v_sun_first, lit_first) + dot(v_sun_second, lit_second);
	float sky = dot(v_sky_first, lit_first) + dot(v_sky_second, lit_second);
	// A flame's light shows most where the smoke before it is thin.
	vec3 shade = v_sunlit * sun + v_skylit * sky + v_fire * (0.3 + 0.7 * lit_second.b);
	// The haze and the screen's curve, as everything has them (object.frag).
	shade = mix(shade, v_air.rgb, v_air.a);
	shade = sqrt(shade * 0.9775 / (1.0 + shade * 0.85));
	float hides = first.a * v_paint.z * seen;
	o_color = vec4(shade * hides, hides);
}
