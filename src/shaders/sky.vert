#version 450
// The sky: two triangles over the whole screen, drawn before the ground, each pixel given the direction it looks in.

// xy: a corner of the screen in clip space, -1 to 1.
layout(location = 0) in vec4 a_corner;
layout(location = 0) out vec3 v_ray;
layout(push_constant) uniform Push {
	// The view's right and up, each as long as half the screen is wide or tall at a distance of 1, and its forward.
	vec4 right;
	vec4 up;
	vec4 forward;
} pc;

void main()
{
	gl_Position = vec4(a_corner.xy, 0.5, 1.0);
	v_ray = pc.forward.xyz + pc.right.xyz * a_corner.x + pc.up.xyz * a_corner.y;
}
