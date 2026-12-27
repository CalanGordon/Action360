#version 450
// The land's look, which owes nothing to how finely its mesh is drawn: its shape's light comes from pictures of the
// whole map, so a hill is lit the same at every level of detail, and its surface is two photographs, sand and stony
// ground, laid over it by the metre.
//
// The near radius is here. Inside it the ground has its fine relief; over the blend before the radius that goes, and
// at the radius it is gone. Relief averages flat, so the ground is as light with it as without. A photograph laid by
// the metre would show its repeats from far off, so each is laid a second time some nine times larger, and the two
// multiplied: near, the small one gives the grain and the large one the patches; far, the small one has blurred to
// its mean, which the multiplying takes out, and the patches are left as they were. Nothing changes at any one
// distance, so there is no line.

layout(location = 0) in vec3 v_world;
layout(location = 1) in vec4 v_tint;
layout(location = 0) out vec4 o_color;
// The whole map. rg: the land's normal, x and z. b: how much of the sky it sees. a: how stony it is.
layout(set = 0, binding = 0) uniform sampler2D u_normals;
// The whole map. rgb: what the ground's colour is multiplied by, half for 1. a: how much of the sun it sees.
layout(set = 0, binding = 1) uniform sampler2D u_colours;
layout(set = 0, binding = 2) uniform sampler2D u_sand;
// The sand's lean: its x in alpha and its y in green.
layout(set = 0, binding = 3) uniform sampler2D u_sand_lean;
layout(set = 0, binding = 4) uniform sampler2D u_stony;
// The sun's picture of the set (object.frag).
layout(set = 0, binding = 5) uniform sampler2D u_sun;
layout(push_constant) uniform Push {
	// The light, the same numbers as object.frag's, which says what each is.
	vec4 eye;
	vec4 sun;
	vec4 sunlight;
	vec4 skylight;
	vec4 haze;
	vec4 glow;
	vec4 mirror;
	vec4 sun_u;
	vec4 sun_v;
	vec4 sun_d;
	vec4 hull_x;
	vec4 hull_y;
	vec4 hull_z;
	vec4 hull_sun;
	vec4 turret_x;
	vec4 turret_y;
	vec4 turret_z;
	vec4 turret_sun;
	vec4 relief;
	// The ground's own.
	// x: 1 over the map's side, metres. y: 1 for the view that shows the levels. z: how deep the relief is.
	vec4 map;
	// x: how many times a metre the sand's picture repeats. y: the same for its larger laying. z, w: the stony
	// ground's.
	vec4 repeats;
	// rgb: 1 over the sand's mean colour.
	vec4 sand_mean;
	// rgb: 1 over the stony ground's mean colour.
	vec4 stony_mean;
} pc;

void main()
{
	vec3 from_eye = v_world - pc.eye.xyz;
	float away = length(from_eye);
	vec3 look = from_eye * (1.0 / max(away, 0.001));
	vec2 place = v_world.xz * pc.map.x;
	vec4 land = texture(u_normals, place);
	vec4 paint = texture(u_colours, place);
	vec3 sand = texture(u_sand, v_world.xz * pc.repeats.x).rgb;
	vec3 sand_wide = texture(u_sand, v_world.xz * pc.repeats.y).rgb;
	vec4 lean = texture(u_sand_lean, v_world.xz * pc.repeats.x);
	vec3 stony = texture(u_stony, v_world.xz * pc.repeats.z).rgb;
	vec3 stony_wide = texture(u_stony, v_world.xz * pc.repeats.w).rgb;

	// 1 inside the near radius, 0 past it, by the distance alone.
	float going = clamp((away - pc.relief.x) * pc.relief.y, 0.0, 1.0);
	float close = 1.0 - going * going * (3.0 - 2.0 * going);

	// A picture's up is the way its v falls, which here is north.
	vec2 slope = land.rg * 2.0 - 1.0;
	vec3 flat_normal = normalize(vec3(slope.x, sqrt(max(1.0 - dot(slope, slope), 0.04)), slope.y));
	vec2 tilt = (vec2(lean.a, lean.g) * 2.0 - 1.0) * (pc.map.z * close);
	vec3 normal = normalize(flat_normal + vec3(tilt.x, 0.0, -tilt.y));

	// Stony where the map says so, its edge broken by the sand's own patches.
	float stone = clamp((land.a - 0.45) * 5.0 + (sand_wide.g * pc.sand_mean.g - 1.0) * 2.0 + 0.5, 0.0, 1.0);
	vec3 colour = mix(sand * sand_wide * pc.sand_mean.rgb, stony * stony_wide * pc.stony_mean.rgb, stone);
	colour = colour * paint.rgb * 1.9922;
	colour = colour * colour;

	// The sun's picture of the set, its four nearest texels each asked whether this place is before them.
	// Lifted off its surface first, further where the sun skims it, so no face shades itself.
	vec3 lifted = v_world + flat_normal * (pc.skylight.w * (3.0 - 2.0 * max(dot(flat_normal, pc.sun.xyz), 0.0)));
	vec3 in_sun = vec3(dot(pc.sun_u.xyz, lifted) + pc.sun_u.w, dot(pc.sun_v.xyz, lifted) + pc.sun_v.w,
		dot(pc.sun_d.xyz, lifted) + pc.sun_d.w);
	vec2 size = vec2(pc.haze.w, pc.glow.w);
	vec2 texel = in_sun.xy / size - 0.5;
	vec2 part = fract(texel);
	vec2 first = (floor(texel) + 0.5) * size;
	float depth = in_sun.z - pc.sunlight.w;
	vec4 seen = vec4(texture(u_sun, first).r, texture(u_sun, first + vec2(size.x, 0.0)).r,
		texture(u_sun, first + vec2(0.0, size.y)).r, texture(u_sun, first + size).r);
	vec4 open = step(vec4(depth), seen);
	float sunned = mix(mix(open.x, open.y, part.x), mix(open.z, open.w, part.x), part.y) * paint.a;

	// The tank's shadow (object.frag).
	vec3 in_hull = vec3(dot(pc.hull_x.xyz, v_world) + pc.hull_x.w, dot(pc.hull_y.xyz, v_world) + pc.hull_y.w,
		dot(pc.hull_z.xyz, v_world) + pc.hull_z.w);
	vec3 hull_a = (vec3(-1.0) - in_hull) * pc.hull_sun.xyz;
	vec3 hull_b = (vec3(1.0) - in_hull) * pc.hull_sun.xyz;
	vec3 hull_in = min(hull_a, hull_b);
	vec3 hull_out = max(hull_a, hull_b);
	float hull_through = min(min(hull_out.x, hull_out.y), hull_out.z) - max(max(hull_in.x, hull_in.y), max(hull_in.z, 0.0));
	vec3 in_turret = vec3(dot(pc.turret_x.xyz, v_world) + pc.turret_x.w, dot(pc.turret_y.xyz, v_world) + pc.turret_y.w,
		dot(pc.turret_z.xyz, v_world) + pc.turret_z.w);
	vec3 turret_a = (vec3(-1.0) - in_turret) * pc.turret_sun.xyz;
	vec3 turret_b = (vec3(1.0) - in_turret) * pc.turret_sun.xyz;
	vec3 turret_in = min(turret_a, turret_b);
	vec3 turret_out = max(turret_a, turret_b);
	float turret_through =
		min(min(turret_out.x, turret_out.y), turret_out.z) - max(max(turret_in.x, turret_in.y), max(turret_in.z, 0.0));
	float boxed = max(clamp(hull_through * pc.hull_sun.w, 0.0, 1.0), clamp(turret_through * pc.turret_sun.w, 0.0, 1.0));
	sunned = sunned * (1.0 - boxed);

	float lit = max(dot(normal, pc.sun.xyz), 0.0) * sunned;
	vec3 shade = colour * (pc.sunlight.rgb * lit + pc.skylight.rgb * (land.b * (0.6 + 0.4 * normal.y)));

	// The haze, which is the sky's colour at the horizon, and the screen's curve.
	float toward = max(dot(look, pc.sun.xyz), 0.0);
	float toward2 = toward * toward;
	float toward4 = toward2 * toward2;
	vec3 air = pc.haze.rgb + pc.glow.rgb * (toward4 * toward4);
	shade = mix(shade, air, 1.0 - exp(-away * pc.sun.w));
	shade = sqrt(shade * 0.9775 / (1.0 + shade * 0.85));

	// The view that shows the levels: each piece in its level's colour, lighter where its corners are part slid,
	// and a red ring where the fine relief is part gone.
	float sliding = v_tint.a * (1.0 - v_tint.a) * 4.0;
	float fading = close * (1.0 - close) * 4.0;
	vec3 rings = mix(shade, v_tint.rgb, 0.5) + vec3(sliding * 0.45) + vec3(fading * 0.9, 0.0, 0.0);
	shade = mix(shade, rings, pc.map.y);
	o_color = vec4(mix(shade, v_tint.rgb, pc.mirror.w), 1.0);
}
