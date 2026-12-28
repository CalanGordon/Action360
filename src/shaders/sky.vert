#version 450

// The sky: a dome about the eye, drawn before the ground, with a photograph of a real sky laid on it (src/pack.h says
// which way round).

// x: how far round from north, turning east, 0 to 1. y: how far down from straight up, 0 to 1 at the dome's foot.
layout(location = 0) in vec4 a_corner;

layout(location = 0) out vec2 v_place;

layout(push_constant) uniform Push {
	// The world into clip space.
	mat4 clip;
	// xyz: the eye. w: how far under the horizon the dome's foot is, as a share of a right angle.
	vec4 eye;
} pc;

void main()
{
	// Both angles lie within a half turn either way, as sin and cos here need.
	float turn = (a_corner.x - 0.5) * 6.2831853;
	float up = (1.0 - a_corner.y * (1.0 + pc.eye.w)) * 1.5707963;
	float level = cos(up);
	vec3 ray = vec3(-sin(turn) * level, sin(up), cos(turn) * level);
	gl_Position = pc.clip * vec4(pc.eye.xyz + ray * 4000.0, 1.0);
	v_place = a_corner.xy;
}
