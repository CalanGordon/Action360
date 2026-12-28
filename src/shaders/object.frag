#version 450
// The look of anything that stands on the ground (src/scene.c). Its picture is a photograph, held as the screen
// holds colours; it is squared to light it and the result rooted, which is near enough the true curve. The sun's
// light is cut by the sun's picture, which the build drew from the sun's side with all that stands still in it, and
// by the tank's two boxes, worked out here for each pixel. The sky's light is cut by how much of the sky the build
// found each vertex to see.
//
// The two radii are here as a fade by distance alone: a thing whose near and far forms differ draws both across the
// blend, each on its own share of the pixels, by a pattern that stands still on the screen. Small things, which have
// no far form, go the same way.

layout(location = 0) in vec3 v_world;
layout(location = 1) in vec3 v_normal;
layout(location = 2) in vec4 v_tangent;
layout(location = 3) in vec4 v_paint;
layout(location = 0) out vec4 o_color;
layout(set = 0, binding = 0) uniform sampler2D u_colour;
// The surface's lean: its x in alpha and its y in green, which a DXT5 picture keeps best.
layout(set = 0, binding = 1) uniform sampler2D u_lean;
// The sun's picture: how far from the sun's side the first thing is, 0 to 1.
layout(set = 0, binding = 2) uniform sampler2D u_sun;
layout(push_constant) uniform Push {
	// The light, the same numbers as the ground's (ground.frag; src/scene.c, scene_light).
	// xyz: the eye.
	vec4 eye;
	// xyz: the unit vector to the sun. w: how much of a metre of air is haze.
	vec4 sun;
	// rgb: the sun's light. w: how much nearer than the first thing a place must be to be lit, of the picture's depth.
	vec4 sunlight;
	// rgb: the sky's light. w: how far off its surface a place is looked up in the sun's picture, metres.
	vec4 skylight;
	// rgb: the haze. w: 1 over the sun's picture's width.
	vec4 haze;
	// rgb: the sun's glow in the haze toward it. w: 1 over the sun's picture's height.
	vec4 glow;
	// rgb: the sky as a pane of glass mirrors it. w: 1 to show each thing in one plain colour, for the checks.
	vec4 mirror;
	// The world into the sun's picture: across, down and depth, each 0 to 1.
	vec4 sun_u;
	vec4 sun_v;
	vec4 sun_d;
	// The world into the tank's hull, a box from -1 to 1 each way; then, xyz: 1 over the way to the sun in that
	// box, w: how much of full shadow a metre of the box in the sun's way is.
	vec4 hull_x;
	vec4 hull_y;
	vec4 hull_z;
	vec4 hull_sun;
	// The same for its turret.
	vec4 turret_x;
	vec4 turret_y;
	vec4 turret_z;
	vec4 turret_sun;
	// x: how far from the eye a surface's fine relief starts to go. y: 1 over the stretch it goes in.
	vec4 relief;
	// Each draw's own.
	// rgb: the tint. a: the picture's alpha under which there is nothing, for leaves; 0 for none.
	vec4 tint;
	// x: how far from the eye the fade starts. y: 1 over its stretch. z: 1 for what goes with distance, -1 for what
	// comes. w: 1 where both sides of a face show.
	vec4 fade;
	// x: how strong the sun's glint is. y: how tight. z: how deep the relief is. w: 1 for glass.
	vec4 surface;
	// x: 1 where the tank's shadow can fall, 0 on the tank. yzw: the plain colour, for the checks.
	vec4 own;
} pc;

void main()
{
	vec3 from_eye = v_world - pc.eye.xyz;
	float away = length(from_eye);
	vec3 look = from_eye * (1.0 / max(away, 0.001));
	vec4 paint = texture(u_colour, v_paint.xy);
	vec4 lean = texture(u_lean, v_paint.xy);

	// The fade, and a leaf's cut edge: one test for both.
	float pattern = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715)))) * 0.996 + 0.002;
	float gone = clamp((away - pc.fade.x) * pc.fade.y, 0.0, 1.0);
	float kept = min((pattern - gone) * pc.fade.z, paint.a - pc.tint.a);
	if (kept < 0.0)
		discard;

	// The face's own normal, turned to the eye where both its sides show.
	vec3 flat_normal = normalize(v_normal);
	float behind = step(0.0, dot(flat_normal, look)) * pc.fade.w;
	flat_normal = flat_normal * (1.0 - 2.0 * behind);
	vec3 along = normalize(v_tangent.xyz + vec3(0.00001, 0.0, 0.0));
	vec3 up = cross(flat_normal, along) * v_tangent.w;
	float close = 1.0 - clamp((away - pc.relief.x) * pc.relief.y, 0.0, 1.0);
	vec2 tilt = (vec2(lean.a, lean.g) * 2.0 - 1.0) * (pc.surface.z * close);
	vec3 normal = normalize(flat_normal + along * tilt.x + up * tilt.y);

	// The sun's picture, its four nearest texels each asked whether this place is before them.
	// Lifted off its surface first so that no face shades itself: ten times further where the sun skims it, most
	// of a metre, as a texel of the picture is half a metre and a skimmed wall crosses many depths within one.
	float sun_facing = max(dot(flat_normal, pc.sun.xyz), 0.0);
	vec3 lifted = v_world + flat_normal * (pc.skylight.w * (1.0 + 9.0 * sqrt(max(1.0 - sun_facing * sun_facing, 0.0))));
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

	// The tank's shadow: how much of each of its boxes lies between this place and the sun.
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
	sunned = sunned * (1.0 - boxed * pc.own.x);

	float facing = dot(normal, pc.sun.xyz);
	float lit = max(facing, 0.0) * sunned;
	vec3 colour = paint.rgb * pc.tint.rgb;
	colour = colour * colour * (1.0 - 0.93 * v_paint.w);
	vec3 shade = colour * (pc.sunlight.rgb * lit + pc.skylight.rgb * (v_paint.z * (0.6 + 0.4 * normal.y)));

	// The sun's glint, and for glass the sky it mirrors, more the flatter the look across it.
	vec3 between = normalize(pc.sun.xyz - look);
	float glint = pow(max(dot(normal, between), 0.0001), pc.surface.y) * pc.surface.x * sunned * step(0.0, facing);
	shade += pc.sunlight.rgb * glint;
	float skim = 1.0 - max(-dot(normal, look), 0.0);
	float mirrored = pc.surface.w * (0.22 + 0.78 * skim * skim * skim);
	shade = mix(shade, pc.mirror.rgb * (0.35 + 0.65 * v_paint.z), mirrored);

	// The haze, which is the sky's colour at the horizon, and the screen's curve.
	float toward = max(dot(look, pc.sun.xyz), 0.0);
	float toward2 = toward * toward;
	float toward4 = toward2 * toward2;
	vec3 air = pc.haze.rgb + pc.glow.rgb * (toward4 * toward4);
	shade = mix(shade, air, 1.0 - exp(-away * pc.sun.w));
	shade = sqrt(shade * 0.9775 / (1.0 + shade * 0.85));
	o_color = vec4(mix(shade, pc.own.yzw, pc.mirror.w), 1.0);
}
