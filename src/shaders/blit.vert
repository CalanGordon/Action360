#version 450
// A picture laid over the screen (src/smoke_draw.c): the smoke, drawn at half the screen's size each way.

// xy: the corner in clip space. zw: its place in the picture.
layout(location = 0) in vec4 a_place;
layout(location = 0) out vec2 v_uv;

void main()
{
	gl_Position = vec4(a_place.xy, 0.0, 1.0);
	v_uv = a_place.zw;
}
