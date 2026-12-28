// Smoke and dust on the GPU: see smoke_draw.h.

#include "smoke_draw.h"

#include <math.h>
#include <string.h>

#include "app_shaders.h"
#include "xsdk/kernel.h"
#include "xsdk/log.h"

enum {
	SQUARE_BYTES = 4 * PACK_VERTEX_BYTES,
	BLOCK_BYTES = SMOKE_PUFFS * SQUARE_BYTES,
	INDEX_BYTES = SMOKE_PUFFS * 6 * 2,
	// smoke.vert's constants: the matrix, then the first of the frame's light.
	CLIP_REGISTERS = 4,
	LIGHT_REGISTERS = 6,
};

_Static_assert(SMOKE_VERT_PUSH_REGISTERS == CLIP_REGISTERS + LIGHT_REGISTERS, "smoke.vert takes a mat4 and six vec4");
_Static_assert((int)LIGHT_REGISTERS <= (int)SCENE_LIGHT_REGISTERS, "smoke.vert takes the first of the scene's light");
_Static_assert(SMOKE_PUFFS * 6 <= 65535, "a draw takes 65,535 indices at the most, and they are 16 bits each");
_Static_assert(SMOKE_SHAPES == SMOKE_SHAPES_ACROSS * SMOKE_SHAPES_ACROSS, "the puffs' pictures are a square of them");

// How large a puff may be to the eye, its size over its distance, before it and those about it are drawn as fewer,
// thicker ones: what a cloud the eye is in costs the GPU. To be tuned on the console.
static const float MERGE_ANGLE = 0.14f;

// smoke.vert's inputs, by location: the layout everything else has (src/scene.c), with other things in it.
static const XsdkVertexElement layout[] = {
	{ .usage = XSDK_USAGE_POSITION, .format = XSDK_VERTEX_FLOAT3, .offset_bytes = 0 },
	{ .usage = XSDK_USAGE_COLOR, .format = XSDK_VERTEX_UBYTE4N, .offset_bytes = 12 },
	{ .usage = XSDK_USAGE_TEXCOORD, .usage_index = 0, .format = XSDK_VERTEX_BYTE4N, .offset_bytes = 16 },
	{ .usage = XSDK_USAGE_TEXCOORD, .usage_index = 1, .format = XSDK_VERTEX_BYTE4N, .offset_bytes = 20 },
	{ .usage = XSDK_USAGE_TEXCOORD, .usage_index = 2, .format = XSDK_VERTEX_FLOAT2, .offset_bytes = 24 },
};

bool smoke_draw_open(SmokeDraw *draw)
{
	memset(draw, 0, sizeof *draw);
	NTSTATUS status = xsdk_shader_load(&draw->vertex, smoke_vert.container, smoke_vert.container_bytes);
	if (NT_SUCCESS(status))
		status = xsdk_shader_load(&draw->pixel, smoke_frag.container, smoke_frag.container_bytes);
	if (NT_SUCCESS(status))
		status = xsdk_shader_set_vertex_layout(
			&draw->vertex, layout, sizeof layout / sizeof layout[0], (const uint32_t[]){ PACK_VERTEX_BYTES });
	if (!NT_SUCCESS(status)) {
		xsdk_log_write("smoke: loading the shaders failed: 0x%08X", (unsigned)status);
		return false;
	}
	// A puff's picture ends in nothing at its edges, and stops there.
	const XsdkSampler sampler = {
		.mag_filter = XSDK_FILTER_LINEAR,
		.min_filter = XSDK_FILTER_LINEAR,
		.mip_filter = XSDK_FILTER_LINEAR,
		.address_u = XSDK_ADDRESS_CLAMP,
		.address_v = XSDK_ADDRESS_CLAMP,
	};
	xsdk_texture_sampler_state(&draw->sampler, &sampler);
	// Hidden by what is before it, and hiding nothing itself: the puffs are drawn in order instead.
	const XsdkDepthStencil depth = {
		.depth_test = true,
		.depth_write = false,
		.depth_compare = XSDK_COMPARE_LESS_EQUAL,
	};
	xsdk_gpu_depth_stencil_state(&draw->depth, &depth);
	const XsdkBlend blend = {
		.color_source = XSDK_BLEND_SRC_ALPHA,
		.color_dest = XSDK_BLEND_ONE_MINUS_SRC_ALPHA,
		.color_op = XSDK_BLEND_OP_ADD,
		.alpha_source = XSDK_BLEND_ONE,
		.alpha_dest = XSDK_BLEND_ONE_MINUS_SRC_ALPHA,
		.alpha_op = XSDK_BLEND_OP_ADD,
		.write_mask = XSDK_WRITE_ALL,
	};
	xsdk_gpu_blend_state(&draw->blend, &blend);
	draw->memory = xsdk_gpu_alloc(SMOKE_DRAW_BLOCKS * BLOCK_BYTES + INDEX_BYTES);
	if (!draw->memory) {
		xsdk_log_write("smoke: xsdk_gpu_alloc failed for %u bytes", (unsigned)(SMOKE_DRAW_BLOCKS * BLOCK_BYTES + INDEX_BYTES));
		return false;
	}
	// Each square's two triangles: its first, second and third corners, and its first, third and fourth. An index
	// is 16 bits, the first of each two in the high half of a word.
	volatile uint32_t *const indices = draw->memory + SMOKE_DRAW_BLOCKS * BLOCK_BYTES / 4;
	for (uint32_t i = 0; i < SMOKE_PUFFS; i++) {
		const uint32_t first = i * 4;
		indices[i * 3] = first << 16 | (first + 1);
		indices[i * 3 + 1] = (first + 2) << 16 | first;
		indices[i * 3 + 2] = (first + 2) << 16 | (first + 3);
	}
	xsdk_gpu_invalidate(xsdk_gpu_address(indices), INDEX_BYTES);
	for (uint32_t i = 0; i < 256; i++) {
		const float turn = (float)i * (6.2831853f / 256.0f);
		draw->turns[i][0] = cosf(turn);
		draw->turns[i][1] = sinf(turn);
	}
	return true;
}

void smoke_draw_close(SmokeDraw *draw)
{
	if (draw->memory)
		xsdk_gpu_free(draw->memory);
	xsdk_shader_free(&draw->pixel);
	xsdk_shader_free(&draw->vertex);
	memset(draw, 0, sizeof *draw);
}

static uint32_t float_word(float value)
{
	uint32_t word;
	memcpy(&word, &value, sizeof word);
	return word;
}

// 0 to 1 as a byte.
static uint32_t share_byte(float value)
{
	return (uint32_t)((value < 0.0f ? 0.0f : value > 1.0f ? 1.0f : value) * 255.0f + 0.5f);
}

// -1 to 1 as a signed byte.
static uint32_t signed_byte(float value)
{
	float scaled = value * 127.0f;
	scaled = scaled < -127.0f ? -127.0f : scaled > 127.0f ? 127.0f : scaled;
	const int32_t whole = (int32_t)(scaled < 0.0f ? scaled - 0.5f : scaled + 0.5f);
	return (uint32_t)whole & 0xFFu;
}

SmokeDrawn smoke_draw(SmokeDraw *draw, const Scene *scene, const GroundView *view, const Smoke *smoke)
{
	static SmokeSprite sprites[SMOKE_PUFFS];
	SmokeDrawn drawn = { 0 };
	const PackHeader *const header = scene->header;
	if (!draw->memory)
		return drawn;
	const uint32_t count = smoke_sprites(smoke, view->eye, view->forward, view->near_radius, view->blend, MERGE_ANGLE,
		sprites, SMOKE_PUFFS);
	if (!count)
		return drawn;
	// The view's right and up are as long as half the screen is at a distance of 1.
	const float wide = vec3_length(view->right);
	const float tall = vec3_length(view->up);
	const Vec3 right = vec3_scale(view->right, 1.0f / wide);
	const Vec3 up = vec3_scale(view->up, 1.0f / tall);
	const Vec3 forward = view->forward;
	// The way to the sun and the way up, as the screen lies: to its right, to its top, and toward the eye.
	const Vec3 sun = vec3(header->sun[0], header->sun[1], header->sun[2]);
	const float sun_x = vec3_dot(sun, right), sun_y = vec3_dot(sun, up), sun_z = -vec3_dot(sun, forward);
	const float up_x = right.y, up_y = up.y, up_z = -forward.y;
	const uint32_t block = draw->block;
	draw->block = (block + 1) % SMOKE_DRAW_BLOCKS;
	volatile uint32_t *out = draw->memory + block * (BLOCK_BYTES / 4);
	float cover = 0.0f;
	for (uint32_t i = 0; i < count; i++) {
		const SmokeSprite *const sprite = &sprites[i];
		// Its picture is turned on the screen: the picture's right and top in the world, each half the puff long.
		const uint32_t turn = (uint32_t)(int32_t)(sprite->turn * (256.0f / 6.2831853f)) & 255u;
		const float c = draw->turns[turn][0];
		const float s = draw->turns[turn][1];
		const float half = sprite->size * 0.5f;
		const Vec3 across = vec3_scale(vec3_add(vec3_scale(right, c), vec3_scale(up, s)), half);
		const Vec3 rise = vec3_scale(vec3_sub(vec3_scale(up, c), vec3_scale(right, s)), half);
		const uint32_t colour = share_byte(sprite->colour[0]) | share_byte(sprite->colour[1]) << 8 |
			share_byte(sprite->colour[2]) << 16 | share_byte(sprite->alpha) << 24;
		const uint32_t to_sun = signed_byte(c * sun_x + s * sun_y) | signed_byte(c * sun_y - s * sun_x) << 8 |
			signed_byte(sun_z) << 16 | signed_byte(sprite->glow * 0.125f) << 24;
		const uint32_t to_up = signed_byte(c * up_x + s * up_y) | signed_byte(c * up_y - s * up_x) << 8 | signed_byte(up_z) << 16;
		const float u = (float)(sprite->shape % SMOKE_SHAPES_ACROSS) / (float)SMOKE_SHAPES_ACROSS;
		const float v = (float)(sprite->shape / SMOKE_SHAPES_ACROSS % SMOKE_SHAPES_ACROSS) / (float)SMOKE_SHAPES_ACROSS;
		const float step = 1.0f / (float)SMOKE_SHAPES_ACROSS;
		// The corners: the top's left and right, then the bottom's right and left.
		const Vec3 top = vec3_add(sprite->at, rise);
		const Vec3 bottom = vec3_sub(sprite->at, rise);
		const Vec3 corners[4] = { vec3_sub(top, across), vec3_add(top, across), vec3_add(bottom, across), vec3_sub(bottom, across) };
		const float us[4] = { u, u + step, u + step, u };
		const float vs[4] = { v, v, v + step, v + step };
		for (uint32_t k = 0; k < 4; k++) {
			out[0] = float_word(corners[k].x);
			out[1] = float_word(corners[k].y);
			out[2] = float_word(corners[k].z);
			out[3] = colour;
			out[4] = to_sun;
			out[5] = to_up;
			out[6] = float_word(us[k]);
			out[7] = float_word(vs[k]);
			out += 8;
		}
		// How much of the screen it covers: what the GPU pays for it.
		const float depth = vec3_dot(vec3_sub(sprite->at, view->eye), forward);
		const float reach = half / (depth > 0.05f ? depth : 0.05f);
		const float across_share = reach / wide;
		const float down_share = reach / tall;
		cover += (across_share < 1.0f ? across_share : 1.0f) * (down_share < 1.0f ? down_share : 1.0f);
	}
	const uint32_t vertices = xsdk_gpu_address(draw->memory) + block * BLOCK_BYTES;
	xsdk_gpu_invalidate(vertices, count * SQUARE_BYTES);
	// A resolve leaves no blending behind, and the scene's draws leave their own shaders, textures and depth.
	xsdk_gpu_set_depth_stencil(&draw->depth);
	xsdk_gpu_set_blend(&draw->blend);
	xsdk_gpu_set_raster(&scene->both_sides);
	xsdk_gpu_set_shaders(&draw->vertex, &draw->pixel);
	xsdk_built_shader_set_literals(&smoke_vert);
	xsdk_built_shader_set_literals(&smoke_frag);
	xsdk_gpu_set_vertex_constants(SMOKE_VERT_PUSH, scene->clip, CLIP_REGISTERS);
	xsdk_gpu_set_vertex_constants(SMOKE_VERT_PUSH + CLIP_REGISTERS, scene->light, LIGHT_REGISTERS);
	xsdk_gpu_set_texture(SMOKE_FRAG_SAMPLER_0_0, &scene->textures[header->smoke_lit], &draw->sampler);
	xsdk_gpu_set_texture(SMOKE_FRAG_SAMPLER_0_1, &scene->textures[header->smoke_lit_too], &draw->sampler);
	xsdk_gpu_set_vertices(0, vertices, count * SQUARE_BYTES);
	xsdk_gpu_draw_indexed(XSDK_PRIMITIVE_TRIANGLE_LIST, xsdk_gpu_address(draw->memory) + SMOKE_DRAW_BLOCKS * BLOCK_BYTES,
		count * 6, false);
	drawn.puffs = count;
	drawn.cover = (uint32_t)(cover * 100.0f + 0.5f);
	return drawn;
}
