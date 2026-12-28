#version 450
// The land's look, which owes nothing to how finely its mesh is drawn. Its colour is a photograph of the real
// ground from the air: one of all the world, and a finer one of its middle, where the game is played, with what
// stood on the ground cleaned out of it. The photograph is a quarter of a metre a texel at its best, so near the
// eye the ground's grain comes from photographs of tarmac, concrete, sand and gravel taken close, each laid where
// a third picture says the ground is made of it, and each only as brighter or darker than its own average.
//
// So nothing has to change with distance: far off a grain's picture has blurred to its average, which leaves the
// photograph from the air as it is, and near to it adds what that photograph is too coarse to hold. The lean of
// the grain goes over the blend before the near radius, and it averages flat, so the ground is as light with it
// as without. There is no line.

layout(location = 0) in vec3 v_world;
layout(location = 1) in vec4 v_tint;
layout(location = 0) out vec4 o_color;
// The photograph of all the world, and the finer one of its middle.
layout(set = 0, binding = 0) uniform sampler2D u_far;
layout(set = 0, binding = 1) uniform sampler2D u_near;
// Over the finer photograph's square. rgb: how much of the ground is concrete, sand and gravel, the rest tarmac.
// a: how much of the sky it sees past what stands round it.
layout(set = 0, binding = 2) uniform sampler2D u_kinds;
// The four kinds' grain, tarmac's in red, then concrete's, sand's and gravel's in alpha: half for its average.
layout(set = 0, binding = 3) uniform sampler2D u_grain;
// A grain's lean: its x in alpha and its y in green.
layout(set = 0, binding = 4) uniform sampler2D u_lean;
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
	// x: 1 over the world's side, metres. y: 1 for the view that shows the levels. z: how deep the grain's lean is.
	// w: what the photograph is taken down by, its own daylight out.
	vec4 map;
	// x: where the finer photograph's square starts, on x and on z. y: 1 over its side.
	vec4 inner;
	// x: how many times a metre the grain repeats. y: the same for its larger laying. z: how strong the grain is.
	vec4 grain;
} pc;

void main()
{
	vec3 from_eye = v_world - pc.eye.xyz;
	float away = length(from_eye);
	vec3 look = from_eye * (1.0 / max(away, 0.001));
	vec2 place = v_world.xz * pc.map.x;
	vec2 inner = (v_world.xz - vec2(pc.inner.x)) * pc.inner.y;
	vec3 far_photo = texture(u_far, place).rgb;
	vec3 near_photo = texture(u_near, inner).rgb;
	vec4 kinds = texture(u_kinds, inner);
	vec4 grain = texture(u_grain, v_world.xz * pc.grain.x);
	vec4 grain_wide = texture(u_grain, v_world.xz * pc.grain.y);
	vec4 lean = texture(u_lean, v_world.xz * pc.grain.x);
	// 1 well inside the finer photograph's square, 0 at its edge and past it, by the place alone.
	vec2 margin = min(inner, vec2(1.0) - inner);
	float within = clamp(min(margin.x, margin.y) * 24.0, 0.0, 1.0);
	// 1 inside the near radius, 0 past it, by the distance alone.
	float going = clamp((away - pc.relief.x) * pc.relief.y, 0.0, 1.0);
	float close = 1.0 - going * going * (3.0 - 2.0 * going);

	// The land is all but level, so its own normal is up; a picture's up is the way its v falls, which here is north.
	vec3 flat_normal = vec3(0.0, 1.0, 0.0);
	vec2 tilt = (vec2(lean.a, lean.g) * 2.0 - 1.0) * (pc.map.z * close * within);
	vec3 normal = normalize(flat_normal + vec3(tilt.x, 0.0, -tilt.y));
	// Each kind's share of the ground here, and the grain that makes: 1 for no brighter or darker.
	vec4 share = vec4(1.0 - kinds.r - kinds.g - kinds.b, kinds.rgb);
	float fine = dot(share, grain) * 2.0 - 1.0;
	float wide = dot(share, grain_wide) * 2.0 - 1.0;
	float grained = 1.0 + (fine + wide * 0.6 + fine * wide) * (pc.grain.z * within);
	vec3 colour = mix(far_photo, near_photo, within) * (pc.map.w * grained);
	float sky_seen = mix(1.0, kinds.a, within);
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
	// The sun's picture covers the middle of the map alone: over the last of it its shadows go, and past it all is lit.
	vec2 sun_margin = min(in_sun.xy, vec2(1.0) - in_sun.xy);
	float sun_covered = clamp(min(sun_margin.x, sun_margin.y) * 40.0, 0.0, 1.0) * step(in_sun.z, 0.9999);
	float sunned = mix(1.0, mix(mix(open.x, open.y, part.x), mix(open.z, open.w, part.x), part.y), sun_covered);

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
	vec3 shade = colour * (pc.sunlight.rgb * lit + pc.skylight.rgb * (sky_seen * (0.6 + 0.4 * normal.y)));

	// The haze, which is the sky's colour at the horizon, and the screen's curve.
	float toward = max(dot(look, pc.sun.xyz), 0.0);
	float toward2 = toward * toward;
	float toward4 = toward2 * toward2;
	vec3 air = pc.haze.rgb + pc.glow.rgb * (toward4 * toward4);
	shade = mix(shade, air, 1.0 - exp(-away * pc.sun.w));
	// The land ends at the world's edge: over the last of it, it goes into the air's colour, as the sky does under
	// the horizon.
	vec2 rim_margin = min(place, vec2(1.0) - place);
	shade = mix(air, shade, clamp(min(rim_margin.x, rim_margin.y) * 14.0, 0.0, 1.0));
	shade = sqrt(shade * 0.9775 / (1.0 + shade * 0.85));

	// The view that shows the levels: each piece in its level's colour, lighter where its corners are part slid,
	// and a red ring where the fine relief is part gone.
	float sliding = v_tint.a * (1.0 - v_tint.a) * 4.0;
	float fading = close * (1.0 - close) * 4.0;
	vec3 rings = mix(shade, v_tint.rgb, 0.5) + vec3(sliding * 0.45) + vec3(fading * 0.9, 0.0, 0.0);
	shade = mix(shade, rings, pc.map.y);
	o_color = vec4(mix(shade, v_tint.rgb, pc.mirror.w), 1.0);
}
