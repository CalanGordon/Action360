#version 450

// The sky: a photograph of a real one, its light already brought into the screen's range, shown as it is.

layout(location = 0) in vec2 v_place;

layout(location = 0) out vec4 o_color;

layout(set = 0, binding = 0) uniform sampler2D u_sky;

void main()
{
	o_color = vec4(texture(u_sky, v_place).rgb, 1.0);
}
