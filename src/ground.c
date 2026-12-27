// The land and the sky on the GPU: see ground.h. The calls are in xsdk's docs/GUIDE.md and samples/cube.

#include "ground.h"

#include <string.h>

#include "app_shaders.h"
#include "assets.h"
#include "xsdk/kernel.h"
#include "xsdk/log.h"

enum {
	// A corner is four floats: ground.vert's a_corner.
	CORNER_BYTES = 16,
	PIECE_BYTES = WORLD_PIECE_CORNERS * CORNER_BYTES,
	CHUNK_BYTES = GROUND_CHUNK_PIECES * PIECE_BYTES,
	// Two triangles a cell. A whole piece's come first, then each quarter's.
	WHOLE_INDICES = WORLD_PIECE_CELLS * WORLD_PIECE_CELLS * 6,
	QUARTER_INDICES = WHOLE_INDICES / 4,
	INDICES = WHOLE_INDICES + 4 * QUARTER_INDICES,
	INDICES_BYTES = INDICES * 2,
	SKY_CORNERS = 6,
	SKY_BYTES = SKY_CORNERS * CORNER_BYTES,
	MAX_ANISOTROPY = 4,
	// Where in ground.vert's constants a piece's own start: after the matrix and the eye.
	PIECE_REGISTER = 5,
	PIECE_REGISTERS = 3,
	// ground.frag's own constants, after the light.
	OWN_REGISTERS = 4,
};

_Static_assert(GROUND_VERT_PUSH_REGISTERS == PIECE_REGISTER + PIECE_REGISTERS, "ground.vert takes a mat4 and four vec4");
_Static_assert(GROUND_FRAG_PUSH_REGISTERS == GROUND_LIGHT_REGISTERS + OWN_REGISTERS, "ground.frag takes the light and four vec4");
_Static_assert(SKY_VERT_PUSH_REGISTERS == 3, "sky.vert takes three vec4");
_Static_assert(SKY_FRAG_PUSH_REGISTERS == 4, "sky.frag takes four vec4");

// The sky overhead, as light; at the horizon it is the haze's (src/scene.c).
static const float ZENITH[3] = { 0.26f, 0.51f, 1.09f };
// How many times larger a ground picture's second laying is than its first (ground.frag): no whole number, so the
// two never line up.
static const float WIDE = 9.3f;

// Each level's colour in the view that shows them, the finest first.
static const float LEVEL_TINTS[WORLD_LEVELS][3] = {
	{ 0.20f, 0.90f, 0.30f }, { 1.00f, 0.85f, 0.20f }, { 1.00f, 0.50f, 0.15f }, { 0.95f, 0.25f, 0.25f },
	{ 0.70f, 0.30f, 0.90f }, { 0.30f, 0.50f, 1.00f }, { 0.55f, 0.55f, 0.55f },
};
static const float PLAIN_TINT[3] = { 1.0f, 0.0f, 1.0f };
const uint32_t ground_plain_argb = 0xFFFF00FF;
// The haze as the screen shows it, which the far ground ends in.
const uint32_t ground_horizon_argb = 0xFFBCC2C9;

// ground.vert's and sky.vert's one input, at location 0.
static const XsdkVertexElement layout[] = {
	{ .usage = XSDK_USAGE_POSITION, .format = XSDK_VERTEX_FLOAT4, .offset_bytes = 0 },
};

// Writes words into GPU memory with volatile 32-bit stores (xsdk's docs/PITFALLS.md).
static void write_words(volatile uint32_t *memory, const void *data, uint32_t size_bytes)
{
	for (uint32_t i = 0; i < size_bytes / 4; i++) {
		uint32_t word;
		memcpy(&word, (const uint8_t *)data + i * 4, 4);
		memory[i] = word;
	}
}

static uint32_t piece_address(const Ground *ground, uint32_t piece)
{
	return xsdk_gpu_address(ground->chunks[piece / GROUND_CHUNK_PIECES]) + piece % GROUND_CHUNK_PIECES * PIECE_BYTES;
}

// corners: WORLD_PIECE_CORNERS of four floats each.
static void write_piece(Ground *ground, uint32_t piece, const void *corners)
{
	volatile uint32_t *const memory =
		ground->chunks[piece / GROUND_CHUNK_PIECES] + piece % GROUND_CHUNK_PIECES * (PIECE_BYTES / 4);
	write_words(memory, corners, PIECE_BYTES);
}

// Every piece of every level, built once: a frame only chooses among them.
static bool make_pieces(Ground *ground, const World *world)
{
	for (uint32_t chunk = 0; chunk < GROUND_CHUNKS; chunk++) {
		ground->chunks[chunk] = xsdk_gpu_alloc(CHUNK_BYTES);
		if (!ground->chunks[chunk]) {
			xsdk_log_write("ground: xsdk_gpu_alloc failed for block %u of the pieces", (unsigned)chunk);
			return false;
		}
	}
	static float corners[WORLD_PIECE_CORNERS][4];
	uint32_t piece = 0;
	for (uint32_t level = 0; level < WORLD_LEVELS; level++) {
		ground->first_piece[level] = piece;
		const uint32_t pieces = world_pieces(level);
		for (uint32_t z = 0; z < pieces; z++) {
			for (uint32_t x = 0; x < pieces; x++) {
				world_piece_corners(world, level, x, z, corners);
				write_piece(ground, piece++, corners);
			}
		}
	}
	if (piece != GROUND_PIECES) {
		xsdk_log_write("ground: the levels hold %u pieces, not %u", (unsigned)piece, (unsigned)GROUND_PIECES);
		return false;
	}
	for (uint32_t i = 0; i < WORLD_PIECE_CORNERS; i++) {
		corners[i][0] = (float)(i % WORLD_PIECE_SIDE);
		corners[i][1] = (float)(i / WORLD_PIECE_SIDE);
		corners[i][2] = 0.0f;
		corners[i][3] = 0.0f;
	}
	write_piece(ground, GROUND_FLAT_PIECE, corners);
	for (uint32_t chunk = 0; chunk < GROUND_CHUNKS; chunk++)
		xsdk_gpu_invalidate(xsdk_gpu_address(ground->chunks[chunk]), CHUNK_BYTES);
	return true;
}

// The first index of a part of a piece, and how many it has.
static uint32_t part_first(uint32_t part)
{
	return part == WORLD_PART_WHOLE ? 0 : WHOLE_INDICES + (part - 1) * QUARTER_INDICES;
}

static uint32_t part_indices(uint32_t part)
{
	return part == WORLD_PART_WHOLE ? WHOLE_INDICES : QUARTER_INDICES;
}

// Each cell as two triangles, cut the same way in every cell: a slid piece then has the next level's triangles
// exactly (ground.vert). Indices are 16 bits, big-endian as the CPU is.
static bool make_indices(Ground *ground)
{
	static uint16_t indices[INDICES];
	uint32_t at = 0;
	for (uint32_t part = 0; part < WORLD_PARTS; part++) {
		const uint32_t cells = part == WORLD_PART_WHOLE ? WORLD_PIECE_CELLS : WORLD_PIECE_CELLS / 2;
		const uint32_t first_i = part == WORLD_PART_WHOLE ? 0 : (part - 1) % 2 * cells;
		const uint32_t first_j = part == WORLD_PART_WHOLE ? 0 : (part - 1) / 2 * cells;
		for (uint32_t j = 0; j < cells; j++) {
			for (uint32_t i = 0; i < cells; i++) {
				const uint16_t a = (uint16_t)((first_j + j) * WORLD_PIECE_SIDE + first_i + i);
				const uint16_t b = (uint16_t)(a + 1);
				const uint16_t c = (uint16_t)(a + WORLD_PIECE_SIDE);
				const uint16_t d = (uint16_t)(c + 1);
				const uint16_t cell[6] = { a, c, b, b, c, d };
				memcpy(&indices[at], cell, sizeof cell);
				at += 6;
			}
		}
	}
	ground->indices = xsdk_gpu_alloc(INDICES_BYTES);
	if (at != INDICES || !ground->indices) {
		xsdk_log_write("ground: xsdk_gpu_alloc failed for the indices, or they count %u", (unsigned)at);
		return false;
	}
	write_words(ground->indices, indices, INDICES_BYTES);
	xsdk_gpu_invalidate(xsdk_gpu_address(ground->indices), INDICES_BYTES);
	return true;
}

static bool make_sky(Ground *ground)
{
	static const float corners[SKY_CORNERS][4] = {
		{ -1, -1, 0, 1 }, { 1, -1, 0, 1 }, { -1, 1, 0, 1 }, { -1, 1, 0, 1 }, { 1, -1, 0, 1 }, { 1, 1, 0, 1 },
	};
	ground->sky = xsdk_gpu_alloc(SKY_BYTES);
	if (!ground->sky) {
		xsdk_log_write("ground: xsdk_gpu_alloc failed for the sky");
		return false;
	}
	write_words(ground->sky, corners, SKY_BYTES);
	xsdk_gpu_invalidate(xsdk_gpu_address(ground->sky), SKY_BYTES);
	return true;
}

// A baked picture into a texture: all its levels, the largest first (tools/bake.c).
static bool make_picture(XsdkTexture *texture, const uint8_t *bytes, uint32_t size_bytes, uint32_t side, const char *name)
{
	uint32_t levels = 0;
	uint32_t expected = 0;
	for (uint32_t level_side = side; level_side > 0; level_side /= 2) {
		levels++;
		expected += level_side * level_side * 4;
	}
	if (size_bytes != expected) {
		xsdk_log_write("ground: the picture of the %s is %u bytes, not %u", name, (unsigned)size_bytes, (unsigned)expected);
		return false;
	}
	const NTSTATUS status = xsdk_texture_create(texture, XSDK_FORMAT_A8R8G8B8, side, side, levels, true);
	if (!NT_SUCCESS(status)) {
		xsdk_log_write("ground: xsdk_texture_create failed for the %s: 0x%08X", name, (unsigned)status);
		return false;
	}
	uint32_t at = 0;
	uint32_t level = 0;
	for (uint32_t level_side = side; level_side > 0; level_side /= 2) {
		xsdk_texture_upload(texture, level++, bytes + at, level_side * 4);
		at += level_side * level_side * 4;
	}
	xsdk_gpu_invalidate(texture->address, texture->size_bytes);
	return true;
}

static bool make_shaders(Ground *ground)
{
	NTSTATUS status = xsdk_shader_load(&ground->vertex, ground_vert.container, ground_vert.container_bytes);
	if (NT_SUCCESS(status))
		status = xsdk_shader_load(&ground->pixel, ground_frag.container, ground_frag.container_bytes);
	if (NT_SUCCESS(status))
		status = xsdk_shader_load(&ground->sky_vertex, sky_vert.container, sky_vert.container_bytes);
	if (NT_SUCCESS(status))
		status = xsdk_shader_load(&ground->sky_pixel, sky_frag.container, sky_frag.container_bytes);
	if (NT_SUCCESS(status))
		status = xsdk_shader_set_vertex_layout(
			&ground->vertex, layout, sizeof layout / sizeof layout[0], (const uint32_t[]){ CORNER_BYTES });
	if (NT_SUCCESS(status))
		status = xsdk_shader_set_vertex_layout(
			&ground->sky_vertex, layout, sizeof layout / sizeof layout[0], (const uint32_t[]){ CORNER_BYTES });
	if (!NT_SUCCESS(status)) {
		xsdk_log_write("ground: loading the shaders failed: 0x%08X", (unsigned)status);
		return false;
	}
	return true;
}

bool ground_create(Ground *ground, const World *world)
{
	memset(ground, 0, sizeof *ground);
	if (!make_shaders(ground) || !make_pieces(ground, world) || !make_indices(ground) || !make_sky(ground))
		return false;
	if (!make_picture(&ground->normals, assets_normals, assets_normals_bytes, WORLD_MAP_TEXELS, "map's normals") ||
		!make_picture(&ground->colours, assets_colours, assets_colours_bytes, WORLD_MAP_TEXELS, "map's colours"))
		return false;
	// The map's pictures stop at its edge. The ground's photographs repeat.
	XsdkSampler sampler = {
		.mag_filter = XSDK_FILTER_LINEAR,
		.min_filter = XSDK_FILTER_LINEAR,
		.mip_filter = XSDK_FILTER_LINEAR,
		.address_u = XSDK_ADDRESS_CLAMP,
		.address_v = XSDK_ADDRESS_CLAMP,
		.max_anisotropy = MAX_ANISOTROPY,
	};
	xsdk_texture_sampler_state(&ground->map_sampler, &sampler);
	sampler.address_u = XSDK_ADDRESS_WRAP;
	sampler.address_v = XSDK_ADDRESS_WRAP;
	xsdk_texture_sampler_state(&ground->picture_sampler, &sampler);
	const XsdkDepthStencil depth = {
		.depth_test = true,
		.depth_write = true,
		.depth_compare = XSDK_COMPARE_LESS_EQUAL,
	};
	xsdk_gpu_depth_stencil_state(&ground->depth, &depth);
	return true;
}

void ground_free(Ground *ground)
{
	xsdk_texture_free(&ground->colours);
	xsdk_texture_free(&ground->normals);
	if (ground->sky)
		xsdk_gpu_free(ground->sky);
	if (ground->indices)
		xsdk_gpu_free(ground->indices);
	for (uint32_t chunk = 0; chunk < GROUND_CHUNKS; chunk++) {
		if (ground->chunks[chunk])
			xsdk_gpu_free(ground->chunks[chunk]);
	}
	xsdk_shader_free(&ground->sky_pixel);
	xsdk_shader_free(&ground->sky_vertex);
	xsdk_shader_free(&ground->pixel);
	xsdk_shader_free(&ground->vertex);
	memset(ground, 0, sizeof *ground);
}

void ground_view(GroundView *view, Vec3 eye, float yaw, float pitch, float aspect)
{
	const Vec3 forward = vec3(cosf(pitch) * cosf(yaw), sinf(pitch), cosf(pitch) * sinf(yaw));
	const Vec3 right = vec3_normalize(vec3_cross(forward, vec3(0.0f, 1.0f, 0.0f)));
	const Vec3 up = vec3_cross(right, forward);
	const Mat4 look = mat4_look(eye, forward);
	const Mat4 perspective = mat4_perspective(GROUND_FIELD_OF_VIEW, aspect, GROUND_NEAR, GROUND_FAR);
	const float tall = tanf(GROUND_FIELD_OF_VIEW / 2.0f);
	*view = (GroundView){
		.clip = mat4_multiply(&perspective, &look),
		.eye = eye,
		.forward = forward,
		.right = vec3_scale(right, tall * aspect),
		.up = vec3_scale(up, tall),
		.near_radius = 50.0f,
		.blend = 15.0f,
	};
}

void ground_draw_sky(const Ground *ground, const GroundView *view, const GroundLook *look)
{
	xsdk_gpu_set_shaders(&ground->sky_vertex, &ground->sky_pixel);
	xsdk_built_shader_set_literals(&sky_vert);
	xsdk_built_shader_set_literals(&sky_frag);
	const float rays[SKY_VERT_PUSH_REGISTERS * 4] = {
		view->right.x, view->right.y, view->right.z, 0.0f,
		view->up.x, view->up.y, view->up.z, 0.0f,
		view->forward.x, view->forward.y, view->forward.z, 0.0f,
	};
	xsdk_gpu_set_vertex_constants(SKY_VERT_PUSH, rays, SKY_VERT_PUSH_REGISTERS);
	// The light's registers, as object.frag lists them: 1 the sun, 4 the haze, 5 the sun's glow.
	const float *const light = look->light;
	const float sky[SKY_FRAG_PUSH_REGISTERS * 4] = {
		light[4], light[5], light[6], 0.0f,
		light[16], light[17], light[18], 0.0f,
		ZENITH[0], ZENITH[1], ZENITH[2], 0.0f,
		light[20], light[21], light[22], 0.0f,
	};
	xsdk_gpu_set_pixel_constants(SKY_FRAG_PUSH, sky, SKY_FRAG_PUSH_REGISTERS);
	xsdk_gpu_set_vertices(0, xsdk_gpu_address(ground->sky), SKY_BYTES);
	xsdk_gpu_draw(XSDK_PRIMITIVE_TRIANGLE_LIST, SKY_CORNERS);
}

static void draw_piece(const Ground *ground, uint32_t piece, uint32_t part, const float constants[PIECE_REGISTERS * 4])
{
	xsdk_gpu_set_vertex_constants(GROUND_VERT_PUSH + PIECE_REGISTER, constants, PIECE_REGISTERS);
	xsdk_gpu_set_vertices(0, piece_address(ground, piece), PIECE_BYTES);
	xsdk_gpu_draw_indexed(XSDK_PRIMITIVE_TRIANGLE_LIST, xsdk_gpu_address(ground->indices) + part_first(part) * 2,
		part_indices(part), false);
}

uint32_t ground_draw(const Ground *ground, const GroundView *view, const GroundLook *look, const WorldRanges *ranges,
	const WorldPatch *patches, uint32_t count)
{
	// A resolve leaves no depth test, shaders or texture slot 0 behind, so each frame sets them again.
	xsdk_gpu_set_depth_stencil(&ground->depth);
	xsdk_gpu_set_shaders(&ground->vertex, &ground->pixel);
	xsdk_built_shader_set_literals(&ground_vert);
	xsdk_built_shader_set_literals(&ground_frag);
	float frame[PIECE_REGISTER * 4];
	memcpy(frame, view->clip.m, sizeof view->clip.m);
	frame[16] = view->eye.x;
	frame[17] = view->eye.y;
	frame[18] = view->eye.z;
	frame[19] = 0.0f;
	xsdk_gpu_set_vertex_constants(GROUND_VERT_PUSH, frame, PIECE_REGISTER);
	xsdk_gpu_set_pixel_constants(GROUND_FRAG_PUSH, look->light, GROUND_LIGHT_REGISTERS);
	const float own[OWN_REGISTERS * 4] = {
		1.0f / (float)WORLD_CELLS, view->rings ? 1.0f : 0.0f, look->sand_relief, 0.0f,
		1.0f / look->sand_metres, 1.0f / (look->sand_metres * WIDE), 1.0f / look->stony_metres,
		1.0f / (look->stony_metres * WIDE),
		1.0f / look->sand_mean[0], 1.0f / look->sand_mean[1], 1.0f / look->sand_mean[2], 0.0f,
		1.0f / look->stony_mean[0], 1.0f / look->stony_mean[1], 1.0f / look->stony_mean[2], 0.0f,
	};
	xsdk_gpu_set_pixel_constants(GROUND_FRAG_PUSH + GROUND_LIGHT_REGISTERS, own, OWN_REGISTERS);
	xsdk_gpu_set_texture(GROUND_FRAG_SAMPLER_0_0, &ground->normals, &ground->map_sampler);
	xsdk_gpu_set_texture(GROUND_FRAG_SAMPLER_0_1, &ground->colours, &ground->map_sampler);
	xsdk_gpu_set_texture(GROUND_FRAG_SAMPLER_0_2, look->sand, &ground->picture_sampler);
	xsdk_gpu_set_texture(GROUND_FRAG_SAMPLER_0_3, look->sand_lean, &ground->picture_sampler);
	xsdk_gpu_set_texture(GROUND_FRAG_SAMPLER_0_4, look->stony, &ground->picture_sampler);
	xsdk_gpu_set_texture(GROUND_FRAG_SAMPLER_0_5, look->sun, look->sun_sampler);

	uint32_t triangles = 0;
	for (uint32_t n = 0; n < count; n++) {
		const WorldPatch *const patch = &patches[n];
		const float cell = (float)(1u << patch->level);
		const float *const tint = view->plain ? PLAIN_TINT : LEVEL_TINTS[patch->level];
		const float constants[PIECE_REGISTERS * 4] = {
			(float)patch->x * (float)WORLD_PIECE_CELLS * cell, (float)patch->z * (float)WORLD_PIECE_CELLS * cell, cell, cell,
			ranges->start[patch->level], ranges->scale[patch->level], 0.0f, 0.0f,
			tint[0], tint[1], tint[2], 0.0f,
		};
		const uint32_t piece =
			ground->first_piece[patch->level] + (uint32_t)patch->z * world_pieces(patch->level) + patch->x;
		draw_piece(ground, piece, patch->part, constants);
		triangles += part_indices(patch->part) / 3;
	}
	return triangles;
}
