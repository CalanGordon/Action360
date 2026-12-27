#version 450
// Anything that stands on the ground (src/scene.c): a house, a rock, a bush, the tank. A vertex is as the build
// packed it (src/pack.h): its place in the thing's own space, what it sees of the sky, how far the wind moves it and
// how sooty it is, its normal, its tangent, and where it is in its picture.

layout(location = 0) in vec3 a_place;
// x: how much of the sky it sees. y: how far the wind moves it. z: how sooty. All 0 to 1.
layout(location = 1) in vec4 a_marks;
layout(location = 2) in vec4 a_normal;
// xyz: the way the picture's u runs. w: -1 where the picture is mirrored.
layout(location = 3) in vec4 a_tangent;
layout(location = 4) in vec2 a_uv;
layout(location = 0) out vec3 v_world;
layout(location = 1) out vec3 v_normal;
layout(location = 2) out vec4 v_tangent;
// xy: the place in the picture. z: the sky seen. w: the soot.
layout(location = 3) out vec4 v_paint;
layout(push_constant) uniform Push {
	// The world into clip space.
	mat4 clip;
	// The thing's own axes into the world, a row for each of x, y and z.
	vec4 row_x;
	vec4 row_y;
	vec4 row_z;
	// xy: the way the wind blows, as long as the most it moves a leaf, metres. z: the time, in turns of a sway.
	// w: how far the picture has run along v, for a track.
	vec4 wind;
} pc;

void main()
{
	vec4 place = vec4(a_place, 1.0);
	vec3 world = vec3(dot(pc.row_x, place), dot(pc.row_y, place), dot(pc.row_z, place));
	// The wind: each place in the world sways in its own time, a leaf more than its stem. sin takes -pi to pi.
	float turn = fract(pc.wind.z + world.x * 0.173 + world.z * 0.119);
	float gust = fract(pc.wind.z * 0.37 + world.x * 0.031 - world.z * 0.047);
	float sway = 0.55 + 0.3 * sin((turn - 0.5) * 6.2831853) + 0.15 * sin((gust - 0.5) * 6.2831853);
	world.xz += pc.wind.xy * (a_marks.y * sway);
	gl_Position = pc.clip * vec4(world, 1.0);
	v_world = world;
	v_normal = vec3(dot(pc.row_x.xyz, a_normal.xyz), dot(pc.row_y.xyz, a_normal.xyz), dot(pc.row_z.xyz, a_normal.xyz));
	v_tangent = vec4(dot(pc.row_x.xyz, a_tangent.xyz), dot(pc.row_y.xyz, a_tangent.xyz),
		dot(pc.row_z.xyz, a_tangent.xyz), a_tangent.w);
	v_paint = vec4(a_uv.x, a_uv.y + pc.wind.w, a_marks.x, a_marks.z);
}
