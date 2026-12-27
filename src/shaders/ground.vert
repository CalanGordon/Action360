#version 450
// A piece of ground (src/world.h): 17 by 17 corners, the same square of them at every level of detail, placed and
// sized by the app. Over the last stretch of its level's reach a corner slides, by its distance from the eye alone,
// to where the next, coarser level has it: an odd corner to the even one before it. So where two levels meet the
// finer has the coarser's shape exactly, and nothing opens or pops. Time and the view's direction have no say.
//
// A corner is slid by whole steps of its own grid, and its place worked out the same way at both levels, so two
// levels put a shared corner at the very same numbers: no hair of a gap for the sky to show through.

// x, y: the corner's column and row in its piece, 0 to 16. z: its height, metres. w: the height of the corner it
// slides to.
layout(location = 0) in vec4 a_corner;
// Where the corner is in the world, metres.
layout(location = 0) out vec3 v_world;
// rgb: the piece's tint, for the view that shows the levels. a: how far the corner has slid, 0 to 1.
layout(location = 1) out vec4 v_tint;
layout(push_constant) uniform Push {
	// The world into clip space.
	mat4 clip;
	// xyz: the eye.
	vec4 eye;
	// xy: the piece's first corner, x and z in the world. zw: a cell's size along each.
	vec4 place;
	// x: how far from the eye the level's corners start to slide. y: what a metre past there is of the slide.
	vec4 slide;
	// rgb: the piece's tint.
	vec4 tint;
} pc;

void main()
{
	vec2 grid = a_corner.xy;
	vec2 own_place = pc.place.xy + grid * pc.place.zw;
	vec3 own = vec3(own_place.x, a_corner.z, own_place.y);
	float slid = clamp((distance(own, pc.eye.xyz) - pc.slide.x) * pc.slide.y, 0.0, 1.0);
	// 1 for an odd column or row, 0 for an even one.
	vec2 odd = fract(grid * 0.5) * 2.0;
	vec2 moved = pc.place.xy + (grid - odd * slid) * pc.place.zw;
	// Written so that a slide of exactly 0 or 1 gives exactly one height or the other.
	float height = a_corner.z * (1.0 - slid) + a_corner.w * slid;
	vec3 world = vec3(moved.x, height, moved.y);
	gl_Position = pc.clip * vec4(world, 1.0);
	v_world = world;
	v_tint = vec4(pc.tint.rgb, slid);
}
