#version 450
// A picture laid over the screen: its colour, already times how much it hides, and how much it hides.

layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 o_color;
layout(set = 0, binding = 0) uniform sampler2D u_picture;

void main()
{
	o_color = texture(u_picture, v_uv);
}
