// The set on the GPU: see scene.h. The calls are in xsdk's docs/GUIDE.md.

#include "scene.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app_shaders.h"
#include "xsdk/kernel.h"
#include "xsdk/log.h"

enum {
	// A thing's forms in a frame.
	FORM_NEAR = 1,
	FORM_FAR = 2,
	// Both, each on its share of the pixels across the blend.
	FORM_CROSS = 4,
	// Its one form goes with distance: a small thing across the blend, or anything over the last of its reach.
	FORM_GOING = 8,
	READ_BYTES = 1 << 20,
	MAX_ANISOTROPY = 4,
	// object.vert's constants: the matrix, then each draw's own rows and wind.
	DRAW_VERTEX_REGISTER = 4,
	DRAW_VERTEX_REGISTERS = 4,
	// object.frag's: the light, then each draw's own.
	DRAW_PIXEL_REGISTERS = 4,
};

_Static_assert(OBJECT_VERT_PUSH_REGISTERS == DRAW_VERTEX_REGISTER + DRAW_VERTEX_REGISTERS, "object.vert takes a mat4 and four vec4");
_Static_assert(OBJECT_FRAG_PUSH_REGISTERS == SCENE_LIGHT_REGISTERS + DRAW_PIXEL_REGISTERS, "object.frag takes the light and four vec4");
_Static_assert(sizeof(PackHeader) % 4 == 0 && sizeof(PackObject) == 88 && sizeof(PackPart) == 44 && sizeof(PackMesh) == 32 &&
	sizeof(PackPiece) == 84 && sizeof(PackRun) == 8, "the pack is 32-bit words");

// The look, all of it to be tuned on the console: light as red, green and blue, before the screen's curve.
static const float SUNLIGHT[3] = { 3.0f, 2.75f, 2.4f };
static const float SKYLIGHT[3] = { 0.50f, 0.63f, 0.86f };
static const float MIRROR[3] = { 0.62f, 0.80f, 1.10f };
// The ground from the air: what its photographs are taken down by, their own daylight out, before the game's light
// falls on them; how strong the grain laid over them is, 1 for as its own photograph has it; and how deep its lean.
static const float PHOTO_GAIN = 0.62f;
static const float GRAIN = 1.0f;
static const float GRAIN_RELIEF = 0.55f;
// How much of the sun's light its glow in the haze toward it is.
static const float GLOW = 0.16f;
// How much of full shadow a metre of the tank in the sun's way is.
static const float BOX_SOFTNESS = 2.5f;
// The wind: the way it blows, and the most it moves a leaf, metres; how many sways a second.
static const float WIND_X = 0.8f;
static const float WIND_Z = 0.6f;
static const float WIND_REACH = 0.07f;
static const float WIND_RATE = 0.35f;
// The share of a thing's reach over which it goes, and the most of its reach the near radius may be for it.
static const float REACH_GOING = 0.15f;
static const float REACH_NEAR = 0.8f;
// How far off wreckage is still drawn.
static const float SHARD_REACH = 280.0f;
static const float NEVER = 1e9f;
const uint32_t scene_plain_thing_argb = 0xFFFFFF00;
static const float PLAIN_THING[3] = { 1.0f, 1.0f, 0.0f };

// object.vert's inputs, by location: a vertex as src/pack.h lays it out.
static const XsdkVertexElement layout[] = {
	{ .usage = XSDK_USAGE_POSITION, .format = XSDK_VERTEX_FLOAT3, .offset_bytes = 0 },
	{ .usage = XSDK_USAGE_COLOR, .format = XSDK_VERTEX_UBYTE4N, .offset_bytes = 12 },
	{ .usage = XSDK_USAGE_TEXCOORD, .usage_index = 0, .format = XSDK_VERTEX_BYTE4N, .offset_bytes = 16 },
	{ .usage = XSDK_USAGE_TEXCOORD, .usage_index = 1, .format = XSDK_VERTEX_BYTE4N, .offset_bytes = 20 },
	{ .usage = XSDK_USAGE_TEXCOORD, .usage_index = 2, .format = XSDK_VERTEX_FLOAT2, .offset_bytes = 24 },
};

// Writes words into GPU memory with volatile 32-bit stores (xsdk's docs/PITFALLS.md).
static void write_words(volatile uint32_t *memory, const uint8_t *data, uint32_t size_bytes)
{
	for (uint32_t i = 0; i < size_bytes / 4; i++) {
		uint32_t word;
		memcpy(&word, data + i * 4, 4);
		memory[i] = word;
	}
}

static uint8_t *read_pack(const char *path, uint32_t *size_bytes)
{
	FILE *const file = fopen(path, "rb");
	if (!file) {
		xsdk_log_write("scene: %s can't be opened (errno %d): it goes beside the .xex, which mac/deploy.sh sees to", path, errno);
		return NULL;
	}
	long size = -1;
	if (fseek(file, 0, SEEK_END) == 0)
		size = ftell(file);
	uint8_t *data = NULL;
	if (size > (long)sizeof(PackHeader) && fseek(file, 0, SEEK_SET) == 0)
		data = malloc((size_t)size);
	size_t got = 0;
	while (data && got < (size_t)size) {
		const size_t want = (size_t)size - got < READ_BYTES ? (size_t)size - got : READ_BYTES;
		const size_t read = fread(data + got, 1, want, file);
		if (!read)
			break;
		got += read;
	}
	(void)fclose(file);
	if (!data || got != (size_t)size) {
		xsdk_log_write("scene: %s is %ld bytes, of which %u were read (errno %d)", path, size, (unsigned)got, errno);
		free(data);
		return NULL;
	}
	*size_bytes = (uint32_t)size;
	return data;
}

// Whether a table of count records of size bytes each lies within the pack.
static bool within(uint32_t at, uint32_t count, uint32_t size, uint32_t bytes)
{
	return at % 4 == 0 && at <= bytes && (uint64_t)count * size <= bytes - at;
}

static bool make_textures(Scene *scene, const uint8_t *pack, uint32_t bytes)
{
	const PackHeader *const header = scene->header;
	const PackTexture *const records = (const PackTexture *)(pack + header->textures_at);
	scene->textures = calloc(header->texture_count ? header->texture_count : 1, sizeof scene->textures[0]);
	if (!scene->textures)
		return false;
	uint32_t total = 0;
	for (uint32_t t = 0; t < header->texture_count; t++) {
		const PackTexture *const record = &records[t];
		// A block of four texels by four for the DXT formats, a texel for the plain one.
		const bool plain = record->format == PACK_ARGB8;
		const uint32_t unit = plain ? 4 : record->format == PACK_DXT5 ? 16 : 8;
		if (!within(record->data_at, record->data_bytes, 1, bytes)) {
			xsdk_log_write("scene: texture %u lies outside the pack", (unsigned)t);
			return false;
		}
		XsdkTexture *const texture = &scene->textures[t];
		const NTSTATUS status = xsdk_texture_create(texture,
			plain ? XSDK_FORMAT_A8R8G8B8 : record->format == PACK_DXT5 ? XSDK_FORMAT_DXT5 : XSDK_FORMAT_DXT1, record->width,
			record->height, record->levels, true);
		if (!NT_SUCCESS(status)) {
			xsdk_log_write("scene: xsdk_texture_create failed for texture %u of %u, %ux%u with %u levels: 0x%08X", (unsigned)t,
				(unsigned)header->texture_count, (unsigned)record->width, (unsigned)record->height, (unsigned)record->levels,
				(unsigned)status);
			return false;
		}
		scene->texture_count = t + 1;
		uint32_t at = 0;
		for (uint32_t level = 0; level < record->levels; level++) {
			const uint32_t across = plain ? record->width >> level : ((record->width >> level) + 3) / 4;
			const uint32_t down = plain ? record->height >> level : ((record->height >> level) + 3) / 4;
			if (at + across * down * unit > record->data_bytes) {
				xsdk_log_write("scene: texture %u holds fewer levels than it says", (unsigned)t);
				return false;
			}
			xsdk_texture_upload(texture, level, pack + record->data_at + at, across * unit);
			at += across * down * unit;
		}
		xsdk_gpu_invalidate(texture->address, texture->size_bytes);
		total += texture->size_bytes;
	}
	// The sun's picture: 16 bits a texel, as the CPU holds them.
	if (!within(header->shadow_at, header->shadow_width * header->shadow_height, 2, bytes))
		return false;
	const NTSTATUS status =
		xsdk_texture_create(&scene->sun, XSDK_FORMAT_R16, header->shadow_width, header->shadow_height, 1, true);
	if (!NT_SUCCESS(status)) {
		xsdk_log_write("scene: xsdk_texture_create failed for the sun's picture: 0x%08X", (unsigned)status);
		return false;
	}
	xsdk_texture_upload(&scene->sun, 0, pack + header->shadow_at, header->shadow_width * 2);
	xsdk_gpu_invalidate(scene->sun.address, scene->sun.size_bytes);
	xsdk_log_write("scene: %u textures in %u KB of GPU memory, and the sun's picture, %ux%u", (unsigned)header->texture_count,
		(unsigned)(total / 1024), (unsigned)header->shadow_width, (unsigned)header->shadow_height);
	return true;
}

static bool make_geometry(Scene *scene, const uint8_t *pack, uint32_t bytes)
{
	const PackHeader *const header = scene->header;
	const uint32_t vertex_bytes = header->vertex_count * PACK_VERTEX_BYTES;
	const uint32_t index_bytes = (header->index_count * 2 + 3) / 4 * 4;
	if (!within(header->vertices_at, header->vertex_count, PACK_VERTEX_BYTES, bytes) ||
		!within(header->indices_at, index_bytes, 1, bytes)) {
		xsdk_log_write("scene: the vertices or the indices lie outside the pack");
		return false;
	}
	scene->vertices = xsdk_gpu_alloc(vertex_bytes);
	scene->indices = xsdk_gpu_alloc(index_bytes);
	if (!scene->vertices || !scene->indices) {
		xsdk_log_write("scene: xsdk_gpu_alloc failed for %u bytes of vertices or %u of indices", (unsigned)vertex_bytes,
			(unsigned)index_bytes);
		return false;
	}
	write_words(scene->vertices, pack + header->vertices_at, vertex_bytes);
	write_words(scene->indices, pack + header->indices_at, index_bytes);
	xsdk_gpu_invalidate(xsdk_gpu_address(scene->vertices), vertex_bytes);
	xsdk_gpu_invalidate(xsdk_gpu_address(scene->indices), index_bytes);
	return true;
}

// Every part of every thing that stands still, in the order of their materials, so a frame changes textures as
// seldom as it can: leaves and wire last, as they are cut by their pictures and hide least.
static bool make_items(Scene *scene)
{
	const PackHeader *const header = scene->header;
	uint32_t count = 0;
	for (uint32_t o = 0; o < header->object_count; o++) {
		if (scene->objects[o].mesh >= header->mesh_count)
			return false;
		const PackMesh *const mesh = &scene->meshes[scene->objects[o].mesh];
		if (mesh->first_part > header->part_count || mesh->part_count > header->part_count - mesh->first_part)
			return false;
		if (!(scene->objects[o].flags & PACK_LOOSE))
			count += mesh->part_count;
	}
	for (uint32_t p = 0; p < header->part_count; p++) {
		const PackPart *const part = &scene->parts[p];
		if (part->material >= header->material_count || part->first_vertex > header->vertex_count ||
			part->vertex_count > header->vertex_count - part->first_vertex || part->first_index > header->index_count ||
			part->index_count > header->index_count - part->first_index || part->far_first_index > header->index_count ||
			part->far_index_count > header->index_count - part->far_first_index ||
			part->index_count > PACK_PART_INDICES_MAX || part->far_index_count > PACK_PART_INDICES_MAX)
			return false;
	}
	uint32_t *const first = calloc(header->material_count + 1, sizeof first[0]);
	scene->items = malloc((count ? count : 1) * sizeof scene->items[0]);
	scene->forms = calloc(header->object_count ? header->object_count : 1, 1);
	scene->fades = calloc(header->object_count ? header->object_count : 1, 2 * sizeof scene->fades[0]);
	if (!first || !scene->items || !scene->forms || !scene->fades) {
		free(first);
		return false;
	}
	// A material's place in the order: the cut ones after the rest.
	uint32_t *const order = calloc(header->material_count ? header->material_count : 1, sizeof order[0]);
	if (!order) {
		free(first);
		return false;
	}
	uint32_t placed = 0;
	for (uint32_t pass = 0; pass < 2; pass++)
		for (uint32_t m = 0; m < header->material_count; m++)
			if (((scene->materials[m].flags & PACK_CUT) != 0) == (pass == 1))
				order[m] = placed++;
	for (uint32_t o = 0; o < header->object_count; o++) {
		const PackMesh *const mesh = &scene->meshes[scene->objects[o].mesh];
		for (uint32_t p = 0; p < mesh->part_count && !(scene->objects[o].flags & PACK_LOOSE); p++)
			first[order[scene->parts[mesh->first_part + p].material] + 1]++;
	}
	for (uint32_t m = 0; m < header->material_count; m++)
		first[m + 1] += first[m];
	for (uint32_t o = 0; o < header->object_count; o++) {
		const PackMesh *const mesh = &scene->meshes[scene->objects[o].mesh];
		for (uint32_t p = 0; p < mesh->part_count && !(scene->objects[o].flags & PACK_LOOSE); p++) {
			const uint32_t part = mesh->first_part + p;
			scene->items[first[order[scene->parts[part].material]]++] = (SceneItem){ .object = o, .part = part };
		}
	}
	scene->item_count = count;
	free(order);
	free(first);
	return true;
}

static bool make_shaders(Scene *scene)
{
	NTSTATUS status = xsdk_shader_load(&scene->vertex, object_vert.container, object_vert.container_bytes);
	if (NT_SUCCESS(status))
		status = xsdk_shader_load(&scene->pixel, object_frag.container, object_frag.container_bytes);
	if (NT_SUCCESS(status))
		status = xsdk_shader_set_vertex_layout(
			&scene->vertex, layout, sizeof layout / sizeof layout[0], (const uint32_t[]){ PACK_VERTEX_BYTES });
	if (!NT_SUCCESS(status)) {
		xsdk_log_write("scene: loading the shaders failed: 0x%08X", (unsigned)status);
		return false;
	}
	return true;
}

void scene_winding(Scene *scene, bool front_clockwise)
{
	const XsdkRaster one_sided = { .cull = XSDK_CULL_BACK, .front_clockwise = front_clockwise };
	const XsdkRaster both_sides = { .cull = XSDK_CULL_NONE, .front_clockwise = front_clockwise };
	xsdk_gpu_raster_state(&scene->one_sided, &one_sided);
	xsdk_gpu_raster_state(&scene->both_sides, &both_sides);
}

bool scene_load(Scene *scene, const char *path)
{
	memset(scene, 0, sizeof *scene);
	uint32_t bytes = 0;
	uint8_t *const pack = read_pack(path, &bytes);
	if (!pack)
		return false;
	const PackHeader *const header = (const PackHeader *)pack;
	scene->tables = pack;
	scene->header = header;
	if (header->magic != PACK_MAGIC || header->bytes != bytes) {
		xsdk_log_write("scene: %s isn't this build's: it starts %08X and says %u bytes, and is %u; this build reads %08X",
			path, (unsigned)header->magic, (unsigned)header->bytes, (unsigned)bytes, (unsigned)PACK_MAGIC);
		return false;
	}
	if (!within(header->textures_at, header->texture_count, sizeof(PackTexture), bytes) ||
		!within(header->materials_at, header->material_count, sizeof(PackMaterial), bytes) ||
		!within(header->parts_at, header->part_count, sizeof(PackPart), bytes) ||
		!within(header->meshes_at, header->mesh_count, sizeof(PackMesh), bytes) ||
		!within(header->objects_at, header->object_count, sizeof(PackObject), bytes) ||
		!within(header->pieces_at, header->piece_count, sizeof(PackPiece), bytes) ||
		!within(header->runs_at, header->run_count, sizeof(PackRun), bytes) || header->shell >= header->mesh_count ||
		header->ground_far >= header->texture_count || header->ground_near >= header->texture_count ||
		header->ground_kinds >= header->texture_count || header->ground_grain >= header->texture_count ||
		header->ground_lean >= header->texture_count || header->sky >= header->texture_count ||
		header->smoke_lit >= header->texture_count || header->smoke_lit_too >= header->texture_count ||
		header->border_count < 3 || header->border_count > PACK_BORDER_MAX) {
		xsdk_log_write("scene: %s's tables lie outside it", path);
		return false;
	}
	scene->materials = (const PackMaterial *)(pack + header->materials_at);
	scene->parts = (const PackPart *)(pack + header->parts_at);
	scene->meshes = (const PackMesh *)(pack + header->meshes_at);
	scene->objects = (const PackObject *)(pack + header->objects_at);
	scene->pieces = (const PackPiece *)(pack + header->pieces_at);
	scene->runs = (const PackRun *)(pack + header->runs_at);
	// What comes apart: each mesh's pieces and each piece's runs are the pack's own, and a run is whole words of
	// indices, since taking a piece away writes words.
	for (uint32_t m = 0; m < header->mesh_count; m++) {
		const PackMesh *const mesh = &scene->meshes[m];
		if (mesh->first_piece > header->piece_count || mesh->piece_count > header->piece_count - mesh->first_piece) {
			xsdk_log_write("scene: mesh %u names pieces the pack hasn't", (unsigned)m);
			return false;
		}
	}
	for (uint32_t i = 0; i < header->piece_count; i++) {
		const PackPiece *const piece = &scene->pieces[i];
		bool sound = piece->first_run <= header->run_count && piece->run_count <= header->run_count - piece->first_run &&
			piece->material < header->material_count;
		for (uint32_t r = 0; sound && r < piece->run_count; r++) {
			const PackRun *const run = &scene->runs[piece->first_run + r];
			sound = run->first_index % 2 == 0 && run->index_count % 2 == 0 && run->first_index <= header->index_count &&
				run->index_count <= header->index_count - run->first_index;
		}
		if (!sound) {
			xsdk_log_write("scene: piece %u names triangles the pack hasn't", (unsigned)i);
			return false;
		}
	}
	for (uint32_t i = 0; i < PACK_SHARDS; i++) {
		if (header->shards[i] >= header->mesh_count) {
			xsdk_log_write("scene: shard %u isn't a mesh of the pack", (unsigned)i);
			return false;
		}
	}
	scene->hurt = calloc(header->mesh_count ? header->mesh_count : 1, 1);
	if (!scene->hurt) {
		xsdk_log_write("scene: no memory for %u meshes", (unsigned)header->mesh_count);
		return false;
	}
	for (uint32_t m = 0; m < header->material_count; m++) {
		const PackMaterial *const material = &scene->materials[m];
		if (material->colour >= header->texture_count ||
			(material->normals != PACK_NONE && material->normals >= header->texture_count)) {
			xsdk_log_write("scene: material %u names a texture the pack hasn't", (unsigned)m);
			return false;
		}
	}
	if (!make_items(scene)) {
		xsdk_log_write("scene: the pack's meshes don't fit it, or memory ran out");
		return false;
	}
	// The haze is the sky's own colour at the horizon, so the far ground ends in it. The pack has it as the screen's
	// numbers; as light it is what the screen's curve (object.frag) would bring to those.
	for (uint32_t k = 0; k < 3; k++) {
		const float shown = header->sky_horizon[k] < 0.05f ? 0.05f : header->sky_horizon[k] > 0.97f ? 0.97f : header->sky_horizon[k];
		scene->haze[k] = shown * shown / (0.9775f - 0.85f * shown * shown);
	}
	if (!make_shaders(scene) || !make_textures(scene, pack, bytes) || !make_geometry(scene, pack, bytes))
		return false;
	XsdkSampler sampler = {
		.mag_filter = XSDK_FILTER_LINEAR,
		.min_filter = XSDK_FILTER_LINEAR,
		.mip_filter = XSDK_FILTER_LINEAR,
		.address_u = XSDK_ADDRESS_WRAP,
		.address_v = XSDK_ADDRESS_WRAP,
		.max_anisotropy = MAX_ANISOTROPY,
	};
	xsdk_texture_sampler_state(&scene->picture_sampler, &sampler);
	// The sun's picture is asked a texel at a time; past its edge everything is lit, as its edge is.
	sampler = (XsdkSampler){
		.mag_filter = XSDK_FILTER_POINT,
		.min_filter = XSDK_FILTER_POINT,
		.mip_filter = XSDK_FILTER_POINT,
		.address_u = XSDK_ADDRESS_CLAMP,
		.address_v = XSDK_ADDRESS_CLAMP,
	};
	xsdk_texture_sampler_state(&scene->sun_sampler, &sampler);
	const XsdkDepthStencil depth = {
		.depth_test = true,
		.depth_write = true,
		.depth_compare = XSDK_COMPARE_LESS_EQUAL,
	};
	xsdk_gpu_depth_stencil_state(&scene->depth, &depth);
	scene_winding(scene, false);
	// The tables stay; the rest of the pack is on the GPU now. They come before everything else in it.
	uint32_t tables_end = header->objects_at + header->object_count * (uint32_t)sizeof(PackObject);
	const uint32_t ends[6] = {
		header->textures_at + header->texture_count * (uint32_t)sizeof(PackTexture),
		header->materials_at + header->material_count * (uint32_t)sizeof(PackMaterial),
		header->parts_at + header->part_count * (uint32_t)sizeof(PackPart),
		header->meshes_at + header->mesh_count * (uint32_t)sizeof(PackMesh),
		header->pieces_at + header->piece_count * (uint32_t)sizeof(PackPiece),
		header->runs_at + header->run_count * (uint32_t)sizeof(PackRun),
	};
	for (uint32_t i = 0; i < 6; i++)
		tables_end = ends[i] > tables_end ? ends[i] : tables_end;
	xsdk_log_write("scene: %u things of %u meshes in %u parts, %u materials, %u vertices, %u indices; %u parts to draw; "
		"%u pieces that come away, in %u runs",
		(unsigned)header->object_count, (unsigned)header->mesh_count, (unsigned)header->part_count,
		(unsigned)header->material_count, (unsigned)header->vertex_count, (unsigned)header->index_count,
		(unsigned)scene->item_count, (unsigned)header->piece_count, (unsigned)header->run_count);
	uint8_t *const kept = realloc(pack, tables_end);
	if (kept && kept != pack) {
		scene->tables = kept;
		scene->header = (const PackHeader *)kept;
		scene->materials = (const PackMaterial *)(kept + scene->header->materials_at);
		scene->parts = (const PackPart *)(kept + scene->header->parts_at);
		scene->meshes = (const PackMesh *)(kept + scene->header->meshes_at);
		scene->objects = (const PackObject *)(kept + scene->header->objects_at);
		scene->pieces = (const PackPiece *)(kept + scene->header->pieces_at);
		scene->runs = (const PackRun *)(kept + scene->header->runs_at);
	}
	return true;
}

void scene_free(Scene *scene)
{
	for (uint32_t t = 0; scene->textures && t < scene->texture_count; t++)
		xsdk_texture_free(&scene->textures[t]);
	xsdk_texture_free(&scene->sun);
	if (scene->indices)
		xsdk_gpu_free(scene->indices);
	if (scene->vertices)
		xsdk_gpu_free(scene->vertices);
	xsdk_shader_free(&scene->pixel);
	xsdk_shader_free(&scene->vertex);
	free(scene->textures);
	free(scene->forms);
	free(scene->hurt);
	free(scene->fades);
	free(scene->items);
	free(scene->tables);
	memset(scene, 0, sizeof *scene);
}

// A thing's rows turned about: the world into a box that is -1 to 1 along each of the thing's axes.
static void box_rows(const float rows[3][4], const float half[3], float box[3][4])
{
	for (uint32_t axis = 0; axis < 3; axis++) {
		const float size = half[axis] > 0.01f ? half[axis] : 0.01f;
		for (uint32_t k = 0; k < 3; k++)
			box[axis][k] = rows[k][axis] / size;
		box[axis][3] = -(rows[0][axis] * rows[0][3] + rows[1][axis] * rows[1][3] + rows[2][axis] * rows[2][3]) / size;
	}
}

void scene_boxes(Scene *scene, const float hull[3][4], const float hull_half[3], const float turret[3][4],
	const float turret_half[3])
{
	box_rows(hull, hull_half, scene->hull);
	box_rows(turret, turret_half, scene->turret);
	scene->boxes = true;
}

// A box's four registers: the world into it, and 1 over the way to the sun in it.
static void light_box(float *registers, const float box[3][4], const float sun[3], bool there)
{
	for (uint32_t axis = 0; axis < 3; axis++) {
		memcpy(registers + axis * 4, box[axis], 4 * sizeof(float));
		const float way = box[axis][0] * sun[0] + box[axis][1] * sun[1] + box[axis][2] * sun[2];
		const float least = 1e-4f;
		registers[12 + axis] = 1.0f / (way >= 0.0f ? (way > least ? way : least) : (way < -least ? way : -least));
	}
	registers[15] = there ? BOX_SOFTNESS : 0.0f;
	if (!there) {
		// No box: a place a long way from one.
		registers[3] = 1e6f;
		registers[7] = 1e6f;
		registers[11] = 1e6f;
	}
}

void scene_begin(Scene *scene, const GroundView *view, float seconds, bool plain)
{
	const PackHeader *const header = scene->header;
	const float blend = view->blend > 0.5f ? view->blend : 0.5f;
	float *const light = scene->light;
	const float first[7 * 4] = {
		view->eye.x, view->eye.y, view->eye.z, 0.0f,
		header->sun[0], header->sun[1], header->sun[2], header->haze_per_metre,
		SUNLIGHT[0], SUNLIGHT[1], SUNLIGHT[2], header->shadow_bias,
		SKYLIGHT[0], SKYLIGHT[1], SKYLIGHT[2], header->shadow_lift,
		scene->haze[0], scene->haze[1], scene->haze[2], 1.0f / (float)header->shadow_width,
		SUNLIGHT[0] * GLOW, SUNLIGHT[1] * GLOW, SUNLIGHT[2] * GLOW, 1.0f / (float)header->shadow_height,
		MIRROR[0], MIRROR[1], MIRROR[2], plain ? 1.0f : 0.0f,
	};
	memcpy(light, first, sizeof first);
	memcpy(light + 7 * 4, header->shadow_rows, 12 * sizeof(float));
	light_box(light + 10 * 4, scene->hull, header->sun, scene->boxes);
	light_box(light + 14 * 4, scene->turret, header->sun, scene->boxes);
	light[18 * 4] = view->near_radius - blend;
	light[18 * 4 + 1] = 1.0f / blend;
	light[18 * 4 + 2] = 0.0f;
	light[18 * 4 + 3] = 0.0f;
	memcpy(scene->clip, view->clip.m, sizeof scene->clip);
	scene->eye = view->eye;
	scene->near_radius = view->near_radius;
	scene->blend = blend;
	scene->seconds = seconds;
	scene->plain = plain;
}

// Binds what every draw of a thing shares. A resolve leaves no depth test, shaders or texture slot 0 behind, and
// the ground's draws leave theirs.
static void bind(const Scene *scene)
{
	xsdk_gpu_set_depth_stencil(&scene->depth);
	xsdk_gpu_set_shaders(&scene->vertex, &scene->pixel);
	xsdk_built_shader_set_literals(&object_vert);
	xsdk_built_shader_set_literals(&object_frag);
	xsdk_gpu_set_vertex_constants(OBJECT_VERT_PUSH, scene->clip, DRAW_VERTEX_REGISTER);
	xsdk_gpu_set_pixel_constants(OBJECT_FRAG_PUSH, scene->light, SCENE_LIGHT_REGISTERS);
	xsdk_gpu_set_texture(OBJECT_FRAG_SAMPLER_0_2, &scene->sun, &scene->sun_sampler);
}

static void bind_material(const Scene *scene, const PackMaterial *material)
{
	const XsdkTexture *const colour = &scene->textures[material->colour];
	xsdk_gpu_set_texture(OBJECT_FRAG_SAMPLER_0_0, colour, &scene->picture_sampler);
	xsdk_gpu_set_texture(OBJECT_FRAG_SAMPLER_0_1,
		material->normals == PACK_NONE ? colour : &scene->textures[material->normals], &scene->picture_sampler);
	xsdk_gpu_set_raster(material->flags & PACK_TWO_SIDED ? &scene->both_sides : &scene->one_sided);
}

// One part of one thing, in its forms. Returns how many triangles it drew, and adds its draws to *draws.
static uint32_t draw_part(const Scene *scene, const PackPart *part, const float rows[3][4], const float tint[3], uint8_t form,
	float going_from, float going_scale, float run, bool on_tank, const float plain[3], uint32_t *draws)
{
	const PackMaterial *const material = &scene->materials[part->material];
	const bool same = part->far_first_index == part->first_index && part->far_index_count == part->index_count;
	const bool has_far = part->far_index_count > 0;
	bool near = form & FORM_NEAR;
	bool far = (form & FORM_FAR) && has_far;
	if ((form & FORM_FAR) && !(form & FORM_NEAR) && !has_far)
		return 0;
	// Across the blend a part with one form for both draws it once, whole; one with no far form goes.
	float near_from = NEVER;
	float near_scale = 0.0f;
	float far_from = NEVER;
	float far_scale = 0.0f;
	float far_sign = 1.0f;
	if (form & FORM_CROSS) {
		if (same) {
			far = false;
		} else {
			near_from = going_from;
			near_scale = going_scale;
			far_from = near_from;
			far_scale = near_scale;
			far_sign = -1.0f;
		}
	}
	if (form & FORM_GOING) {
		if (near) {
			near_from = going_from;
			near_scale = going_scale;
		} else {
			far_from = going_from;
			far_scale = going_scale;
			far_sign = 1.0f;
		}
	}
	const float wind = on_tank ? 0.0f : WIND_REACH;
	const float turn = scene->seconds * WIND_RATE;
	const float vertex[DRAW_VERTEX_REGISTERS * 4] = {
		rows[0][0], rows[0][1], rows[0][2], rows[0][3],
		rows[1][0], rows[1][1], rows[1][2], rows[1][3],
		rows[2][0], rows[2][1], rows[2][2], rows[2][3],
		WIND_X * wind, WIND_Z * wind, turn - (float)(int32_t)turn, run,
	};
	xsdk_gpu_set_vertex_constants(OBJECT_VERT_PUSH + DRAW_VERTEX_REGISTER, vertex, DRAW_VERTEX_REGISTERS);
	float pixel[DRAW_PIXEL_REGISTERS * 4] = {
		part->tint[0] * tint[0], part->tint[1] * tint[1], part->tint[2] * tint[2], material->flags & PACK_CUT ? 0.5f : 0.0f,
		near_from, near_scale, 1.0f, material->flags & PACK_TWO_SIDED ? 1.0f : 0.0f,
		material->shine, material->tightness > 1.0f ? material->tightness : 1.0f,
		material->normals == PACK_NONE ? 0.0f : material->relief, material->flags & PACK_GLASS ? 1.0f : 0.0f,
		on_tank ? 0.0f : 1.0f, plain[0], plain[1], plain[2],
	};
	xsdk_gpu_set_vertices(0, xsdk_gpu_address(scene->vertices) + part->first_vertex * PACK_VERTEX_BYTES,
		part->vertex_count * PACK_VERTEX_BYTES);
	const uint32_t indices = xsdk_gpu_address(scene->indices);
	uint32_t triangles = 0;
	if (near) {
		xsdk_gpu_set_pixel_constants(OBJECT_FRAG_PUSH + SCENE_LIGHT_REGISTERS, pixel, DRAW_PIXEL_REGISTERS);
		xsdk_gpu_draw_indexed(XSDK_PRIMITIVE_TRIANGLE_LIST, indices + part->first_index * 2, part->index_count, false);
		triangles += part->index_count / 3;
		(*draws)++;
	}
	if (far) {
		pixel[4] = far_from;
		pixel[5] = far_scale;
		pixel[6] = far_sign;
		xsdk_gpu_set_pixel_constants(OBJECT_FRAG_PUSH + SCENE_LIGHT_REGISTERS, pixel, DRAW_PIXEL_REGISTERS);
		xsdk_gpu_draw_indexed(XSDK_PRIMITIVE_TRIANGLE_LIST, indices + part->far_first_index * 2, part->far_index_count, false);
		triangles += part->far_index_count / 3;
		(*draws)++;
	}
	return triangles;
}

// A ball's forms for this frame's eye: 0 if it is out of view or past its reach. *from and *scale are where it starts
// to go and 1 over the stretch it goes in, if it goes.
static uint8_t choose(const Scene *scene, const WorldFrustum *frustum, const float centre[3], float radius, uint32_t flags,
	float reach, float *from, float *scale)
{
	for (uint32_t plane = 0; frustum && plane < 6; plane++) {
		const float *const p = frustum->planes[plane];
		if (p[0] * centre[0] + p[1] * centre[1] + p[2] * centre[2] + p[3] < -radius)
			return 0;
	}
	const Vec3 to = vec3(centre[0] - scene->eye.x, centre[1] - scene->eye.y, centre[2] - scene->eye.z);
	const float away = vec3_length(to);
	const float nearest = away - radius;
	const float furthest = away + radius;
	float near_radius = scene->near_radius;
	if (reach > 0.0f && near_radius > reach * REACH_NEAR)
		near_radius = reach * REACH_NEAR;
	const float blend = scene->blend < near_radius ? scene->blend : near_radius;
	*from = NEVER;
	*scale = 0.0f;
	// What stands past the border has the one form, and is all there or not.
	if (flags & PACK_BACKDROP)
		return FORM_FAR;
	if (flags & PACK_DETAIL) {
		if (nearest >= scene->near_radius)
			return 0;
		if (furthest <= scene->near_radius - scene->blend)
			return FORM_NEAR;
		*from = scene->near_radius - scene->blend;
		*scale = 1.0f / scene->blend;
		return FORM_NEAR | FORM_GOING;
	}
	if (reach > 0.0f) {
		if (nearest >= reach)
			return 0;
		if (furthest > reach * (1.0f - REACH_GOING)) {
			*from = reach * (1.0f - REACH_GOING);
			*scale = 1.0f / (reach * REACH_GOING);
			return FORM_FAR | FORM_GOING;
		}
	}
	if (furthest <= near_radius - blend)
		return FORM_NEAR;
	if (nearest >= near_radius)
		return FORM_FAR;
	*from = near_radius - blend;
	*scale = 1.0f / blend;
	return FORM_NEAR | FORM_FAR | FORM_CROSS;
}

SceneCount scene_draw(Scene *scene, const WorldFrustum *frustum)
{
	const PackHeader *const header = scene->header;
	SceneCount count = { 0 };
	// Each thing's forms once, then its parts wherever they fall in the order.
	for (uint32_t o = 0; o < header->object_count; o++) {
		const PackObject *const object = &scene->objects[o];
		scene->forms[o] = 0;
		if (object->flags & PACK_LOOSE)
			continue;
		scene->forms[o] = choose(scene, frustum, object->centre, object->radius, object->flags, object->reach,
			&scene->fades[o * 2], &scene->fades[o * 2 + 1]);
		count.things += scene->forms[o] != 0;
	}
	bind(scene);
	uint32_t bound = PACK_NONE;
	for (uint32_t i = 0; i < scene->item_count; i++) {
		const SceneItem *const item = &scene->items[i];
		const uint8_t form = scene->forms[item->object];
		if (!form)
			continue;
		const PackObject *const object = &scene->objects[item->object];
		const PackPart *const part = &scene->parts[item->part];
		// A building's inside shows once something of it has gone; and it is then in its near form wherever the eye is,
		// as the triangles taken from it are that form's.
		const bool hurt = scene->hurt[object->mesh] != 0;
		if ((part->flags & PACK_INNER) && !hurt)
			continue;
		if (part->material != bound) {
			bound = part->material;
			bind_material(scene, &scene->materials[bound]);
		}
		count.triangles += draw_part(scene, part, object->rows, object->tint, hurt ? FORM_NEAR : form,
			hurt ? NEVER : scene->fades[item->object * 2], hurt ? 0.0f : scene->fades[item->object * 2 + 1], 0.0f, false,
			PLAIN_THING, &count.draws);
	}
	return count;
}

SceneCount scene_draw_mesh(Scene *scene, uint32_t mesh_index, const float rows[3][4], float run)
{
	SceneCount count = { 0 };
	if (mesh_index >= scene->header->mesh_count)
		return count;
	const PackMesh *const mesh = &scene->meshes[mesh_index];
	// The ball round it in the world; its rows turn and move it, and may scale it.
	float centre[3];
	for (uint32_t r = 0; r < 3; r++)
		centre[r] = rows[r][0] * mesh->centre[0] + rows[r][1] * mesh->centre[1] + rows[r][2] * mesh->centre[2] + rows[r][3];
	const float size = sqrtf(rows[0][0] * rows[0][0] + rows[1][0] * rows[1][0] + rows[2][0] * rows[2][0]);
	float from;
	float scale;
	const uint8_t form = choose(scene, NULL, centre, mesh->radius * size, 0, 0.0f, &from, &scale);
	static const float white[3] = { 1.0f, 1.0f, 1.0f };
	bind(scene);
	count.things = 1;
	for (uint32_t p = 0; p < mesh->part_count; p++) {
		const PackPart *const part = &scene->parts[mesh->first_part + p];
		bind_material(scene, &scene->materials[part->material]);
		count.triangles += draw_part(scene, part, rows, white, form, from, scale, run, true, PLAIN_THING, &count.draws);
	}
	return count;
}

void scene_take(Scene *scene, uint32_t piece, uint32_t mesh)
{
	if (piece >= scene->header->piece_count || mesh >= scene->header->mesh_count)
		return;
	const PackPiece *const record = &scene->pieces[piece];
	for (uint32_t r = 0; r < record->run_count; r++) {
		// A run is whole words of indices: all nothing, they are triangles of no size, which draw nothing.
		const PackRun *const run = &scene->runs[record->first_run + r];
		volatile uint32_t *const words = scene->indices + run->first_index / 2;
		const uint32_t count = run->index_count / 2;
		for (uint32_t w = 0; w < count; w++)
			words[w] = 0;
		xsdk_gpu_invalidate(xsdk_gpu_address(scene->indices) + run->first_index * 2, count * 4);
	}
	scene->hurt[mesh] = 1;
	scene->taken++;
}

SceneCount scene_draw_shards(Scene *scene, const WorldFrustum *frustum, const SceneShard *shards, uint32_t shard_count)
{
	SceneCount count = { 0 };
	static const float white[3] = { 1.0f, 1.0f, 1.0f };
	uint32_t bound = PACK_NONE;
	for (uint32_t i = 0; i < shard_count; i++) {
		const SceneShard *const shard = &shards[i];
		if (shard->mesh >= scene->header->mesh_count || shard->material >= scene->header->material_count)
			continue;
		const PackMesh *const mesh = &scene->meshes[shard->mesh];
		// The ball round it: a shard is a unit across, and its rows make it the size of what broke.
		float size = 0.0f;
		for (uint32_t k = 0; k < 3; k++) {
			const float along = sqrtf(shard->rows[0][k] * shard->rows[0][k] + shard->rows[1][k] * shard->rows[1][k] +
				shard->rows[2][k] * shard->rows[2][k]);
			size = along > size ? along : size;
		}
		const float centre[3] = { shard->rows[0][3], shard->rows[1][3], shard->rows[2][3] };
		float from;
		float scale;
		const uint8_t form = choose(scene, frustum, centre, size, 0, SHARD_REACH, &from, &scale);
		if (!form)
			continue;
		if (!count.things)
			bind(scene);
		count.things++;
		if (shard->material != bound) {
			bound = shard->material;
			bind_material(scene, &scene->materials[bound]);
		}
		for (uint32_t p = 0; p < mesh->part_count; p++) {
			// In what broke's own material and colour, not the shard's.
			PackPart part = scene->parts[mesh->first_part + p];
			part.material = shard->material;
			memcpy(part.tint, shard->tint, sizeof part.tint);
			count.triangles += draw_part(scene, &part, shard->rows, white, form, from, scale, 0.0f, false, PLAIN_THING,
				&count.draws);
		}
	}
	return count;
}

void scene_end(const Scene *scene)
{
	// The text's corners go either way round.
	xsdk_gpu_set_raster(&scene->both_sides);
}

float scene_height(const Scene *scene, const World *world, float x, float z)
{
	// The land's, until what stands on it can be stood on.
	(void)scene;
	return world_height(world, x, z);
}

void scene_ground_look(const Scene *scene, GroundLook *look)
{
	const PackHeader *const header = scene->header;
	*look = (GroundLook){
		.light = scene->light,
		.photo_far = &scene->textures[header->ground_far],
		.photo_near = &scene->textures[header->ground_near],
		.kinds = &scene->textures[header->ground_kinds],
		.grain = &scene->textures[header->ground_grain],
		.lean = &scene->textures[header->ground_lean],
		.sky = &scene->textures[header->sky],
		.sun = &scene->sun,
		.sun_sampler = &scene->sun_sampler,
		.near_first = header->ground_near_first,
		.near_side = header->ground_near_side > 1.0f ? header->ground_near_side : 1.0f,
		.grain_metres = header->ground_grain_metres > 0.1f ? header->ground_grain_metres : 1.0f,
		.grain_strength = GRAIN,
		.relief = GRAIN_RELIEF,
		.photo_gain = PHOTO_GAIN,
		.sky_under = header->sky_under,
	};
}
