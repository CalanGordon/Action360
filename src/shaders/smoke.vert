#version 450
// A puff of smoke or dust (src/smoke.h, src/smoke_draw.c): a square that faces the eye, its corners worked out by the
// CPU, standing for a ball of smoke about its middle.
//
// The light is worked out here, a corner at a time, and the pixel shader only weighs the puff's picture by it: the
// picture holds how bright the cloud is lit from each of six sides (tools/bake_smoke.c), and a light from any way
// is the sides it comes from, each by the square of how far it comes from there.

// xyz: the corner. w: how far the ball reaches from its middle, metres.
layout(location = 0) in vec4 a_place;
// rgb: the puff's own colour, as the screen holds colours. a: how much it hides.
layout(location = 1) in vec4 a_colour;
// xyz: the unit vector to the sun as the puff's picture lies: x to its right, y to its top, z toward the eye.
// w: light of its own, a flame's, an eighth of it.
layout(location = 2) in vec4 a_sun;
// xyz: the way up in the world, as the picture lies. w: how much of the sun's light reaches the puff through the
// smoke between it and the sun.
layout(location = 3) in vec4 a_up;
// xy: the corner's place in the pictures, as bytes: 256ths of the way across and down.
layout(location = 4) in vec4 a_picture;
// xy: the place in the pictures. z: how much the puff hides. w: how far the ball reaches from its middle.
layout(location = 0) out vec4 v_paint;
// How much of the sun's light comes from the picture's right, top and back; and from its left, bottom and front.
layout(location = 1) out vec3 v_sun_first;
layout(location = 2) out vec3 v_sun_second;
// The same for the sky's light.
layout(location = 3) out vec3 v_sky_first;
layout(location = 4) out vec3 v_sky_second;
// The puff's colour under the sun's light, and under the sky's.
layout(location = 5) out vec3 v_sunlit;
layout(location = 6) out vec3 v_skylit;
// Its own light.
layout(location = 7) out vec3 v_fire;
// rgb: the haze between it and the eye. a: how much of what is seen is that haze.
layout(location = 8) out vec4 v_air;
// xy over z: where on the screen this is, 0 to 1 across and down. z: how far off the puff's middle is, metres.
layout(location = 9) out vec3 v_screen;
layout(push_constant) uniform Push {
	// The world into clip space.
	mat4 clip;
	// The first of the light everything is drawn by (object.frag; src/scene.c, scene_begin).
	vec4 eye;
	vec4 sun;
	vec4 sunlight;
	vec4 skylight;
	vec4 haze;
	vec4 glow;
	// The depth the screen keeps for something so far off is y + x over how far. z: the nearest anything is drawn.
	vec4 depth;
} pc;

void main()
{
	vec4 place = pc.clip * vec4(a_place.xyz, 1.0);
	// The square is given the depth of the ball's near side, so that it is hidden only where all the ball is: the
	// pixel shader works out how much of the ball shows where something stands in it.
	float front = max(place.w - a_place.w, pc.depth.z);
	gl_Position = vec4(place.xy, (pc.depth.y + pc.depth.x / front) * place.w, place.w);
	v_paint = vec4(a_picture.xy * (255.0 / 256.0), a_colour.a, a_place.w);
	v_screen = vec3(place.x * 0.5 + place.w * 0.5, place.w * 0.5 - place.y * 0.5, place.w);

	vec3 to_sun = a_sun.xyz;
	vec3 sun_from = max(to_sun, vec3(0.0));
	vec3 sun_against = max(-to_sun, vec3(0.0));
	v_sun_first = sun_from * sun_from;
	v_sun_second = sun_against * sun_against;
	// The sky's light comes mostly from above, and some from all round.
	vec3 sky_from = max(a_up.xyz, vec3(0.0));
	vec3 sky_against = max(-a_up.xyz, vec3(0.0));
	v_sky_first = sky_from * sky_from * 0.62 + vec3(0.063);
	v_sky_second = sky_against * sky_against * 0.62 + vec3(0.063);

	// Smoke throws light on the way it was going more than back: a cloud is brighter with the sun behind it. What
	// the cloud between the puff and the sun takes of the sun's light, it takes of some of the sky's too.
	float behind = sun_against.z * sun_against.z;
	float reaches = max(a_up.w, 0.0);
	vec3 colour = a_colour.rgb * a_colour.rgb;
	v_sunlit = colour * pc.sunlight.rgb * ((1.0 + 0.7 * behind * behind) * reaches);
	v_skylit = colour * pc.skylight.rgb * (0.55 + 0.45 * reaches);
	v_fire = vec3(1.0, 0.48, 0.14) * (max(a_sun.w, 0.0) * 8.0);

	// The haze, as everything has it.
	vec3 from_eye = a_place.xyz - pc.eye.xyz;
	float away = length(from_eye);
	float toward = max(dot(from_eye, pc.sun.xyz) / max(away, 0.001), 0.0);
	float toward2 = toward * toward;
	float toward4 = toward2 * toward2;
	v_air = vec4(pc.haze.rgb + pc.glow.rgb * (toward4 * toward4), 1.0 - exp(-away * pc.sun.w));
}
