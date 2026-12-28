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
	// The square over the whole screen: two triangles, a corner four floats.
	OVER_VERTEX_BYTES = 16,
	OVER_VERTICES = 6,
	OVER_BYTES = OVER_VERTICES * OVER_VERTEX_BYTES,
	// smoke.vert's constants: the matrix, the first of the frame's light, and how depth is kept.
	CLIP_REGISTERS = 4,
	LIGHT_REGISTERS = 6,
	DEPTH_REGISTERS = 1,
	// A picture's cell as the bytes a corner carries: 256ths across the pictures.
	CELL_BYTE = 256 / SMOKE_SHAPES_ACROSS,
};

_Static_assert((int)SMOKE_VERT_PUSH_REGISTERS == CLIP_REGISTERS + LIGHT_REGISTERS + DEPTH_REGISTERS,
	"smoke.vert takes a mat4 and seven vec4");
_Static_assert((int)SMOKE_FRAG_PUSH_REGISTERS == (int)DEPTH_REGISTERS, "smoke.frag takes one vec4");
_Static_assert((int)LIGHT_REGISTERS <= (int)SCENE_LIGHT_REGISTERS, "smoke.vert takes the first of the scene's light");
_Static_assert(SMOKE_PUFFS * 6 <= 65535, "a draw takes 65,535 indices at the most, and they are 16 bits each");
_Static_assert(SMOKE_SHAPES == SMOKE_SHAPES_ACROSS * SMOKE_SHAPES_ACROSS, "the puffs' pictures are a square of them");
_Static_assert(INDEX_BYTES % 4 == 0, "the screen's square starts on a word");

// smoke.vert's inputs, by location: 32 bytes a corner, as everything else has (src/pack.h).
static const XsdkVertexElement layout[] = {
	{ .usage = XSDK_USAGE_POSITION, .format = XSDK_VERTEX_FLOAT4, .offset_bytes = 0 },
	{ .usage = XSDK_USAGE_COLOR, .format = XSDK_VERTEX_UBYTE4N, .offset_bytes = 16 },
	{ .usage = XSDK_USAGE_TEXCOORD, .usage_index = 0, .format = XSDK_VERTEX_BYTE4N, .offset_bytes = 20 },
	{ .usage = XSDK_USAGE_TEXCOORD, .usage_index = 1, .format = XSDK_VERTEX_BYTE4N, .offset_bytes = 24 },
	{ .usage = XSDK_USAGE_TEXCOORD, .usage_index = 2, .format = XSDK_VERTEX_UBYTE4N, .offset_bytes = 28 },
};

// blit.vert's.
static const XsdkVertexElement over_layout[] = {
	{ .usage = XSDK_USAGE_POSITION, .format = XSDK_VERTEX_FLOAT4, .offset_bytes = 0 },
};

static uint32_t float_word(float value)
{
	uint32_t word;
	memcpy(&word, &value, sizeof word);
	return word;
}

bool smoke_draw_open(SmokeDraw *draw, uint32_t width, uint32_t height)
{
	memset(draw, 0, sizeof *draw);
	draw->width = width;
	draw->height = height;
	NTSTATUS status = xsdk_shader_load(&draw->vertex, smoke_vert.container, smoke_vert.container_bytes);
	if (NT_SUCCESS(status))
		status = xsdk_shader_load(&draw->pixel, smoke_frag.container, smoke_frag.container_bytes);
	if (NT_SUCCESS(status))
		status = xsdk_shader_set_vertex_layout(
			&draw->vertex, layout, sizeof layout / sizeof layout[0], (const uint32_t[]){ PACK_VERTEX_BYTES });
	if (NT_SUCCESS(status))
		status = xsdk_shader_load(&draw->over_vertex, blit_vert.container, blit_vert.container_bytes);
	if (NT_SUCCESS(status))
		status = xsdk_shader_load(&draw->over_pixel, blit_frag.container, blit_frag.container_bytes);
	if (NT_SUCCESS(status))
		status = xsdk_shader_set_vertex_layout(&draw->over_vertex, over_layout, sizeof over_layout / sizeof over_layout[0],
			(const uint32_t[]){ OVER_VERTEX_BYTES });
	if (!NT_SUCCESS(status)) {
		xsdk_log_write("smoke: loading the shaders failed: 0x%08X", (unsigned)status);
		return false;
	}
	// A puff's picture ends in nothing at its edges, and stops there.
	const XsdkSampler smooth = {
		.mag_filter = XSDK_FILTER_LINEAR,
		.min_filter = XSDK_FILTER_LINEAR,
		.mip_filter = XSDK_FILTER_LINEAR,
		.address_u = XSDK_ADDRESS_CLAMP,
		.address_v = XSDK_ADDRESS_CLAMP,
	};
	xsdk_texture_sampler_state(&draw->sampler, &smooth);
	// The small picture has the one level, and is laid over the screen at twice its size.
	const XsdkSampler stretched = {
		.mag_filter = XSDK_FILTER_LINEAR,
		.min_filter = XSDK_FILTER_LINEAR,
		.mip_filter = XSDK_FILTER_POINT,
		.address_u = XSDK_ADDRESS_CLAMP,
		.address_v = XSDK_ADDRESS_CLAMP,
	};
	xsdk_texture_sampler_state(&draw->small_sampler, &stretched);
	// A depth is one place's: two of them mixed is neither.
	const XsdkSampler exact = {
		.mag_filter = XSDK_FILTER_POINT,
		.min_filter = XSDK_FILTER_POINT,
		.mip_filter = XSDK_FILTER_POINT,
		.address_u = XSDK_ADDRESS_CLAMP,
		.address_v = XSDK_ADDRESS_CLAMP,
	};
	xsdk_texture_sampler_state(&draw->depth_sampler, &exact);
	// Hidden by what is before it, and hiding nothing itself: the puffs are drawn in order instead.
	const XsdkDepthStencil tested = {
		.depth_test = true,
		.depth_write = false,
		.depth_compare = XSDK_COMPARE_LESS_EQUAL,
	};
	xsdk_gpu_depth_stencil_state(&draw->depth, &tested);
	const XsdkDepthStencil untested = {
		.depth_test = false,
		.depth_write = false,
		.depth_compare = XSDK_COMPARE_LESS_EQUAL,
	};
	xsdk_gpu_depth_stencil_state(&draw->no_depth, &untested);
	// The shaders give a colour already times how much it hides, so that smoke on smoke adds up the same whether
	// it lands on the frame or on a picture that began as nothing.
	const XsdkBlend over = {
		.color_source = XSDK_BLEND_ONE,
		.color_dest = XSDK_BLEND_ONE_MINUS_SRC_ALPHA,
		.color_op = XSDK_BLEND_OP_ADD,
		.alpha_source = XSDK_BLEND_ONE,
		.alpha_dest = XSDK_BLEND_ONE_MINUS_SRC_ALPHA,
		.alpha_op = XSDK_BLEND_OP_ADD,
		.write_mask = XSDK_WRITE_ALL,
	};
	xsdk_gpu_blend_state(&draw->blend, &over);
	const XsdkBlend replace = {
		.color_source = XSDK_BLEND_ONE,
		.color_dest = XSDK_BLEND_ZERO,
		.color_op = XSDK_BLEND_OP_ADD,
		.alpha_source = XSDK_BLEND_ONE,
		.alpha_dest = XSDK_BLEND_ZERO,
		.alpha_op = XSDK_BLEND_OP_ADD,
		.write_mask = XSDK_WRITE_ALL,
	};
	xsdk_gpu_blend_state(&draw->opaque, &replace);

	status = xsdk_texture_create(&draw->depths, XSDK_FORMAT_D24S8, width, height, 1, true);
	if (!NT_SUCCESS(status)) {
		xsdk_log_write("smoke: xsdk_texture_create failed for the frame's depth, %ux%u: 0x%08X", (unsigned)width,
			(unsigned)height, (unsigned)status);
		return false;
	}
	draw->has_depths = true;
	// The screen's own target takes eDRAM's first tiles, depth then colour; the small picture goes after them, with
	// tiles for a depth it never tests or writes. A resolve's width is a multiple of 32, and it copies 8 rows at a time.
	const uint32_t screen_tiles = xsdk_gpu_target_tiles(width, height);
	const uint32_t small_tiles = xsdk_gpu_target_tiles(width / 2, height / 2);
	if (width % 64 != 0 || height % 16 != 0 || 2 * screen_tiles + 2 * small_tiles > XSDK_EDRAM_TILES) {
		xsdk_log_write("smoke: a screen of %ux%u leaves no room for a picture of half its size: smoke is drawn at its size",
			(unsigned)width, (unsigned)height);
	} else {
		status = xsdk_texture_create(&draw->small, XSDK_FORMAT_A8R8G8B8, width / 2, height / 2, 1, true);
		if (NT_SUCCESS(status)) {
			draw->has_small = true;
			draw->small_tile = 2 * screen_tiles;
			draw->small_depth_tile = draw->small_tile + small_tiles;
		} else {
			xsdk_log_write("smoke: xsdk_texture_create failed for the small picture: 0x%08X; smoke is drawn at the screen's size",
				(unsigned)status);
		}
	}

	draw->memory = xsdk_gpu_alloc(SMOKE_DRAW_BLOCKS * BLOCK_BYTES + INDEX_BYTES + OVER_BYTES);
	if (!draw->memory) {
		xsdk_log_write("smoke: xsdk_gpu_alloc failed for %u bytes",
			(unsigned)(SMOKE_DRAW_BLOCKS * BLOCK_BYTES + INDEX_BYTES + OVER_BYTES));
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
	// The screen's square: clip space has y up, and a picture's first row is its top. A pixel's middle is on whole
	// coordinates on this GPU (xsdk:docs/HARDWARE.md, "Pixel centres sit on whole coordinates"), so the small picture's
	// pixel j was drawn for the screen's pixel 2j: laid over half a texel on, it lands there and not a pixel off.
	const float on_x = 1.0f / (float)width;
	const float on_y = 1.0f / (float)height;
	const float square[OVER_VERTICES][4] = {
		{ -1.0f, 1.0f, on_x, on_y },		 { 1.0f, 1.0f, 1.0f + on_x, on_y },	{ 1.0f, -1.0f, 1.0f + on_x, 1.0f + on_y },
		{ -1.0f, 1.0f, on_x, on_y },		 { 1.0f, -1.0f, 1.0f + on_x, 1.0f + on_y }, { -1.0f, -1.0f, on_x, 1.0f + on_y },
	};
	volatile uint32_t *const corners = indices + INDEX_BYTES / 4;
	for (uint32_t i = 0; i < OVER_VERTICES; i++)
		for (uint32_t k = 0; k < 4; k++)
			corners[i * 4 + k] = float_word(square[i][k]);
	xsdk_gpu_invalidate(xsdk_gpu_address(indices), INDEX_BYTES + OVER_BYTES);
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
	if (draw->has_small)
		xsdk_texture_free(&draw->small);
	if (draw->has_depths)
		xsdk_texture_free(&draw->depths);
	xsdk_shader_free(&draw->over_pixel);
	xsdk_shader_free(&draw->over_vertex);
	xsdk_shader_free(&draw->pixel);
	xsdk_shader_free(&draw->vertex);
	memset(draw, 0, sizeof *draw);
}

bool smoke_draw_can_small(const SmokeDraw *draw)
{
	return draw->has_small;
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

SmokeDrawn smoke_draw(SmokeDraw *draw, const Scene *scene, const GroundView *view, const Smoke *smoke, bool small_first)
{
	static SmokeSprite sprites[SMOKE_PUFFS];
	SmokeDrawn drawn = { 0 };
	const PackHeader *const header = scene->header;
	if (!draw->memory)
		return drawn;
	const uint32_t count = smoke_sprites(smoke, view->eye, view->forward, view->near_radius, view->blend, SMOKE_MERGE_ANGLE,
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
		const uint32_t reach = float_word(sprite->size * SMOKE_BALL_REACH);
		// A corner's four bytes are one word, the first of them lowest.
		const uint32_t colour = share_byte(sprite->colour[0]) | share_byte(sprite->colour[1]) << 8 |
			share_byte(sprite->colour[2]) << 16 | share_byte(sprite->alpha) << 24;
		const uint32_t to_sun = signed_byte(c * sun_x + s * sun_y) | signed_byte(c * sun_y - s * sun_x) << 8 |
			signed_byte(sun_z) << 16 | signed_byte(sprite->glow * 0.125f) << 24;
		const uint32_t to_up = signed_byte(c * up_x + s * up_y) | signed_byte(c * up_y - s * up_x) << 8 |
			signed_byte(up_z) << 16 | signed_byte(sprite->lit) << 24;
		// Its picture's cell, in 256ths of the pictures: the last cell's far side is a 256th short, in the clear edge.
		const uint32_t left = sprite->shape % SMOKE_SHAPES_ACROSS * CELL_BYTE;
		const uint32_t top = sprite->shape / SMOKE_SHAPES_ACROSS % SMOKE_SHAPES_ACROSS * CELL_BYTE;
		const uint32_t far_side = left + CELL_BYTE > 255 ? 255 : left + CELL_BYTE;
		const uint32_t bottom = top + CELL_BYTE > 255 ? 255 : top + CELL_BYTE;
		// The corners: the top's left and right, then the bottom's right and left.
		const Vec3 above = vec3_add(sprite->at, rise);
		const Vec3 below = vec3_sub(sprite->at, rise);
		const Vec3 corners[4] = { vec3_sub(above, across), vec3_add(above, across), vec3_add(below, across),
			vec3_sub(below, across) };
		const uint32_t pictures[4] = { left | top << 8, far_side | top << 8, far_side | bottom << 8, left | bottom << 8 };
		for (uint32_t k = 0; k < 4; k++) {
			out[0] = float_word(corners[k].x);
			out[1] = float_word(corners[k].y);
			out[2] = float_word(corners[k].z);
			out[3] = reach;
			out[4] = colour;
			out[5] = to_sun;
			out[6] = to_up;
			out[7] = pictures[k];
			out += 8;
		}
		// How much of the screen it covers: what the GPU pays for it at the screen's size.
		const float depth = vec3_dot(vec3_sub(sprite->at, view->eye), forward);
		const float spread = half / (depth > 0.05f ? depth : 0.05f);
		const float across_share = spread / wide;
		const float down_share = spread / tall;
		cover += (across_share < 1.0f ? across_share : 1.0f) * (down_share < 1.0f ? down_share : 1.0f);
	}
	const uint32_t vertices = xsdk_gpu_address(draw->memory) + block * BLOCK_BYTES;
	xsdk_gpu_invalidate(vertices, count * SQUARE_BYTES);
	const uint32_t indices = xsdk_gpu_address(draw->memory) + SMOKE_DRAW_BLOCKS * BLOCK_BYTES;

	// How the screen keeps depth (src/vecmath.h, mat4_perspective): something so far off has the depth far over
	// (far - near), less near times that over how far. The nearest a ball's near side is put is just past near.
	const float scale = GROUND_FAR / (GROUND_NEAR - GROUND_FAR);
	const float for_corners[4] = { GROUND_NEAR * scale, -scale, GROUND_NEAR * 1.02f, 0.0f };
	// A quarter of a texel on. A pixel's middle is on whole coordinates, the line between two texels of the depth:
	// so much on, it is in the texel of that pixel, and drawn small in that of the pixel it stands for.
	const float for_pixels[4] = { GROUND_NEAR * scale, -scale, 0.25f / (float)draw->width, 0.25f / (float)draw->height };

	// The frame's depth so far, copied to a picture and left as it is. A resolve leaves no target behind, nor depth
	// test, blending, shaders or the first texture, so all are set again after each.
	const bool small = small_first && draw->has_small;
	xsdk_gpu_set_resolve_clears(false, false);
	xsdk_gpu_resolve_depth_texture(&draw->depths);
	if (small) {
		if (!draw->small_clear) {
			// Whatever eDRAM held where the small picture goes: copied out and cleared, once.
			xsdk_gpu_set_target_at(draw->width / 2, draw->height / 2, draw->small_tile, draw->small_depth_tile);
			xsdk_gpu_set_resolve_clears(true, false);
			xsdk_gpu_resolve_texture(&draw->small, 0x00000000);
			draw->small_clear = true;
		}
		xsdk_gpu_set_target_at(draw->width / 2, draw->height / 2, draw->small_tile, draw->small_depth_tile);
		xsdk_gpu_set_depth_stencil(&draw->no_depth);
	} else {
		xsdk_gpu_set_target(draw->width, draw->height);
		xsdk_gpu_set_depth_stencil(&draw->depth);
	}
	xsdk_gpu_set_blend(&draw->blend);
	xsdk_gpu_set_raster(&scene->both_sides);
	xsdk_gpu_set_shaders(&draw->vertex, &draw->pixel);
	xsdk_built_shader_set_literals(&smoke_vert);
	xsdk_built_shader_set_literals(&smoke_frag);
	xsdk_gpu_set_vertex_constants(SMOKE_VERT_PUSH, scene->clip, CLIP_REGISTERS);
	xsdk_gpu_set_vertex_constants(SMOKE_VERT_PUSH + CLIP_REGISTERS, scene->light, LIGHT_REGISTERS);
	xsdk_gpu_set_vertex_constants(SMOKE_VERT_PUSH + CLIP_REGISTERS + LIGHT_REGISTERS, for_corners, DEPTH_REGISTERS);
	xsdk_gpu_set_pixel_constants(SMOKE_FRAG_PUSH, for_pixels, DEPTH_REGISTERS);
	xsdk_gpu_set_texture(SMOKE_FRAG_SAMPLER_0_0, &scene->textures[header->smoke_lit], &draw->sampler);
	xsdk_gpu_set_texture(SMOKE_FRAG_SAMPLER_0_1, &scene->textures[header->smoke_lit_too], &draw->sampler);
	xsdk_gpu_set_texture(SMOKE_FRAG_SAMPLER_0_2, &draw->depths, &draw->depth_sampler);
	xsdk_gpu_set_vertices(0, vertices, count * SQUARE_BYTES);
	xsdk_gpu_draw_indexed(XSDK_PRIMITIVE_TRIANGLE_LIST, indices, count * 6, false);
	if (small) {
		// The small picture is copied out, its part of eDRAM cleared to nothing for the next frame's smoke, and laid
		// over the screen, which is as it was left.
		xsdk_gpu_set_resolve_clears(true, false);
		xsdk_gpu_resolve_texture(&draw->small, 0x00000000);
		xsdk_gpu_set_target(draw->width, draw->height);
		xsdk_gpu_set_depth_stencil(&draw->no_depth);
		xsdk_gpu_set_blend(&draw->blend);
		xsdk_gpu_set_raster(&scene->both_sides);
		xsdk_gpu_set_shaders(&draw->over_vertex, &draw->over_pixel);
		xsdk_built_shader_set_literals(&blit_vert);
		xsdk_built_shader_set_literals(&blit_frag);
		xsdk_gpu_set_texture(BLIT_FRAG_SAMPLER_0_0, &draw->small, &draw->small_sampler);
		xsdk_gpu_set_vertices(0, indices + INDEX_BYTES, OVER_BYTES);
		xsdk_gpu_draw(XSDK_PRIMITIVE_TRIANGLE_LIST, OVER_VERTICES);
	}
	// The frame's own resolve clears colour and depth, as it did; and what is drawn after the smoke is drawn as if
	// there had been none.
	xsdk_gpu_set_resolve_clears(true, true);
	xsdk_gpu_set_depth_stencil(&draw->no_depth);
	xsdk_gpu_set_blend(&draw->opaque);
	drawn.puffs = count;
	drawn.small = small;
	drawn.cover = (uint32_t)(cover * 100.0f + 0.5f);
	return drawn;
}
