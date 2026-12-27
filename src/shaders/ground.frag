#version 450
// The ground's look, which owes nothing to how finely its mesh is drawn: the light comes from pictures of the whole
// map, so a hill is lit the same at every level of detail.
//
// The near radius is here. Inside it the ground has its fine detail, bumps and grain a centimetre across; over the
// blend before the radius that detail goes, and at the radius it is gone. It averages nothing (tests/host_test.c),
// so the ground is as light and as coloured with it as without, and coarser grains carry on past the radius: there
// is no line to see where the near look ends.

layout(location = 0) in vec3 v_world;
layout(location = 1) in vec4 v_tint;
layout(location = 0) out vec4 o_color;
// The whole map, a texel a metre. rg: the ground's normal, x and z. b: how much of the sky it sees. a: 1 for sea.
layout(set = 0, binding = 0) uniform sampler2D u_normals;
// The whole map. rgb: the ground's colour. a: how much of the sun it sees, 0 in a hill's shadow.
layout(set = 0, binding = 1) uniform sampler2D u_colours;
// The detail, which repeats. rg: its normal, x and z. b, a: two grains, fine and coarse.
layout(set = 0, binding = 2) uniform sampler2D u_detail;
layout(push_constant) uniform Push {
	// xyz: the eye. w: 1 over the map's side, metres.
	vec4 eye;
	// xyz: the unit vector to the sun. w: 1 to show each piece's tint and nothing else, which the checks read.
	vec4 sun;
	// x: how far from the eye the fine detail starts to go. y: 1 over the stretch it goes in, which ends at the
	// near radius. z: 1 for the view that shows the levels. w: how strong the fine detail's bumps are.
	vec4 fade;
	// xyz: how many times a metre the detail repeats as the fine, the middle and the wide grain. w: how strong the
	// middle grain's bumps are.
	vec4 repeats;
	// rgb: the sun's light. w: how strong the fine grain is in the colour.
	vec4 sunlight;
	// rgb: the sky's light. w: the middle grain's strength.
	vec4 skylight;
	// rgb: the haze's colour, the sky's at the horizon. w: the wide grain's strength.
	vec4 haze;
	// rgb: the sky as the sea mirrors it. w: how much of a metre of air is haze.
	vec4 mirror;
	// rgb: the sun's glow in the haze toward it, as the sky has it (sky.frag).
	vec4 glow;
	// x: how far from the eye the haze starts to close. y: 1 over the stretch it closes in, past which nothing
	// shows through: the ground ends there, short of where it stops being drawn.
	vec4 edge;
} pc;

void main()
{
	vec3 from_eye = v_world - pc.eye.xyz;
	float away = length(from_eye);
	vec3 look = from_eye * (1.0 / max(away, 0.001));
	vec2 place = v_world.xz * pc.eye.w;
	vec4 land = texture(u_normals, place);
	vec4 paint = texture(u_colours, place);
	vec4 fine = texture(u_detail, v_world.xz * pc.repeats.x);
	vec4 middle = texture(u_detail, v_world.xz * pc.repeats.y);
	vec4 wide = texture(u_detail, v_world.xz * pc.repeats.z);

	// 1 inside the near radius, 0 past it, by the distance alone.
	float going = clamp((away - pc.fade.x) * pc.fade.y, 0.0, 1.0);
	float close = 1.0 - going * going * (3.0 - 2.0 * going);
	float sea = land.a;
	float dry = 1.0 - sea;

	vec2 lean = land.rg * 2.0 - 1.0;
	float steep = dot(lean, lean);
	// The sea keeps a little of the fine bumps at any distance, as its ripples.
	vec2 bump = (fine.rg - 0.5) * (pc.fade.w * (close * dry + 0.5 * sea)) + (middle.rg - 0.5) * (pc.repeats.w * dry);
	vec3 normal = normalize(vec3(lean.x + bump.x, sqrt(max(1.0 - steep, 0.04)), lean.y + bump.y));

	float grain = (fine.b - 0.5) * (close * pc.sunlight.w) + (middle.a - 0.5) * pc.skylight.w +
		(wide.a - 0.5) * pc.haze.w;
	vec3 ground = paint.rgb * (1.0 + grain * dry);

	float shadow = paint.a;
	float lit = max(dot(normal, pc.sun.xyz), 0.0) * shadow;
	vec3 shade = ground * (pc.sunlight.rgb * lit + pc.skylight.rgb * (land.b * (0.65 + 0.35 * normal.y)));

	// The sea mirrors the sky, more the flatter the look across it, and the sun.
	float skim = max(1.0 - max(-dot(normal, look), 0.0), 0.0001);
	float mirrored = 0.03 + 0.97 * pow(skim, 5.0);
	vec3 between = normalize(pc.sun.xyz - look);
	float glint = pow(max(dot(normal, between), 0.0001), 180.0) * shadow;
	vec3 water = mix(shade, pc.mirror.rgb, mirrored) + pc.sunlight.rgb * (glint * 1.2);
	shade = mix(shade, water, sea);

	// The haze takes the sky's colour at the horizon, glow and all, so the far ground ends in the sky.
	float toward = max(dot(look, pc.sun.xyz), 0.0);
	float toward2 = toward * toward;
	float toward4 = toward2 * toward2;
	vec3 air = pc.haze.rgb + pc.glow.rgb * (toward4 * toward4);
	float thick = 1.0 - exp(-away * pc.mirror.w);
	float closing = clamp((away - pc.edge.x) * pc.edge.y, 0.0, 1.0);
	vec3 colour = mix(shade, air, max(thick, closing));

	// The view that shows the levels: each piece in its level's colour, lighter where its corners are part slid,
	// and a red ring where the fine detail is part gone.
	float sliding = v_tint.a * (1.0 - v_tint.a) * 4.0;
	float fading = close * (1.0 - close) * 4.0;
	vec3 rings = mix(colour, v_tint.rgb, 0.5) + vec3(sliding * 0.45) + vec3(fading * 0.9, 0.0, 0.0);
	colour = mix(colour, rings, pc.fade.z);
	colour = mix(colour, v_tint.rgb, pc.sun.w);
	o_color = vec4(colour, 1.0);
}
