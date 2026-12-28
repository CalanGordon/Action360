// Bakes the world on the build's machine: the land's heights, the map with all that stands on it, the ground's
// pictures, the sky, the light, and the tank. The console starts by copying what this writes, not by working any
// of it out: its CPU is some thirty times slower than the build's.
//
//   bake <assets> <folder> <previews> <survey> <osm.json> <border.txt>
//
// reads the textures and models the build fetched into <assets> (tools/assets.txt), and the real place as
// tools/map/survey.sh measured it into <survey>, as OpenStreetMap draws it and with the border round it; writes
// heights.bin, which the .xex holds, and scene.bin, which lies beside it, into <folder>; and draws the map to
// preview_*.jpg in <previews>.
//
// Everything is written as the console reads it, big-endian. scene.bin is src/pack.h's.

#include "bake.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/world.h"

static float *land;

// The land's height between its corners.
static float land_at(float x, float z)
{
	const float limit = (float)WORLD_CELLS;
	x *= 1.0f / WORLD_CELL;
	z *= 1.0f / WORLD_CELL;
	x = x < 0.0f ? 0.0f : x > limit ? limit : x;
	z = z < 0.0f ? 0.0f : z > limit ? limit : z;
	uint32_t ix = (uint32_t)x;
	uint32_t iz = (uint32_t)z;
	ix = ix > WORLD_CELLS - 1 ? WORLD_CELLS - 1 : ix;
	iz = iz > WORLD_CELLS - 1 ? WORLD_CELLS - 1 : iz;
	const float tx = x - (float)ix;
	const float tz = z - (float)iz;
	const float *const row = land + (size_t)iz * WORLD_SAMPLES + ix;
	const float near_row = row[0] + (row[1] - row[0]) * tx;
	const float far_row = row[WORLD_SAMPLES] + (row[WORLD_SAMPLES + 1] - row[WORLD_SAMPLES]) * tx;
	return near_row + (far_row - near_row) * tz;
}

static void write_file(const char *folder, const char *name, const uint8_t *bytes, size_t size)
{
	char path[1024];
	snprintf(path, sizeof path, "%s/%s", folder, name);
	FILE *const file = fopen(path, "wb");
	if (!file)
		fail("can't open %s to write", path);
	const bool written = fwrite(bytes, 1, size, file) == size;
	if (fclose(file) != 0 || !written)
		fail("writing %s failed", path);
	printf("bake: %s, %zu bytes\n", path, size);
}

// The pack

static uint8_t *pack;
static size_t pack_bytes;
static size_t pack_room;

static size_t pack_grow(size_t bytes, size_t align)
{
	while (pack_bytes % align)
		pack_bytes++;
	const size_t at = pack_bytes;
	if (at + bytes > pack_room) {
		const size_t was = pack_room;
		pack_room = (at + bytes) * 2 + 4096;
		pack = regrow(pack, pack_room);
		memset(pack + was, 0, pack_room - was);
	}
	pack_bytes = at + bytes;
	return at;
}

// A record of 32-bit words, whole numbers or floats, as the console's CPU holds them.
static void put_words(size_t at, const void *record, size_t bytes)
{
	const uint8_t *const from = record;
	for (size_t i = 0; i + 3 < bytes; i += 4) {
		uint32_t word;
		memcpy(&word, from + i, sizeof word);
		pack[at + i] = (uint8_t)(word >> 24);
		pack[at + i + 1] = (uint8_t)(word >> 16);
		pack[at + i + 2] = (uint8_t)(word >> 8);
		pack[at + i + 3] = (uint8_t)word;
	}
}

static uint32_t signed_byte(float value)
{
	float scaled = value * 127.0f;
	scaled = scaled < -127.0f ? -127.0f : scaled > 127.0f ? 127.0f : scaled;
	const int32_t whole = (int32_t)(scaled < 0.0f ? scaled - 0.5f : scaled + 0.5f);
	return (uint32_t)whole & 0xFFu;
}

static void put_vertex(size_t at, const Vertex *vertex)
{
	put_words(at, vertex->p, 12);
	// Four bytes in a word, the first lowest (xsdk's include/xsdk/shader.h).
	const uint32_t marks = (uint32_t)vertex->marks[0] | (uint32_t)vertex->marks[1] << 8 | (uint32_t)vertex->marks[2] << 16 |
		(uint32_t)vertex->marks[3] << 24;
	const uint32_t normal = signed_byte(vertex->n[0]) | signed_byte(vertex->n[1]) << 8 | signed_byte(vertex->n[2]) << 16;
	const uint32_t tangent = signed_byte(vertex->t[0]) | signed_byte(vertex->t[1]) << 8 | signed_byte(vertex->t[2]) << 16 |
		signed_byte(vertex->t[3]) << 24;
	put_words(at + 12, &marks, 4);
	put_words(at + 16, &normal, 4);
	put_words(at + 20, &tangent, 4);
	put_words(at + 24, vertex->uv, 8);
}

static void put_index(size_t at, uint32_t index)
{
	pack[at] = (uint8_t)(index >> 8);
	pack[at + 1] = (uint8_t)index;
}

typedef struct {
	PackPart record;
	const Part *part;
	// Triangles of the part's near form this piece holds, from one to before another, where a part is in pieces.
	uint32_t first;
	uint32_t count;
	bool whole;
} Piece;

static void write_pack(const char *folder, PackHeader *header, const uint16_t *shadow)
{
	// A part too long for one draw goes in pieces, each with its own vertices and no far form of its own.
	Piece *pieces = NULL;
	uint32_t piece_count = 0;
	PackMesh *const mesh_records = need((mesh_count ? mesh_count : 1) * sizeof mesh_records[0]);
	uint32_t vertex_total = 0;
	uint32_t index_total = 0;
	uint32_t piece_total = 0;
	uint32_t run_total = 0;
	for (uint32_t m = 0; m < mesh_count; m++) {
		const Mesh *const mesh = meshes[m];
		mesh_records[m].first_part = piece_count;
		memcpy(mesh_records[m].centre, mesh->centre, sizeof mesh->centre);
		mesh_records[m].radius = mesh->radius;
		for (uint32_t p = 0; p < mesh->part_count; p++) {
			const Part *const part = &mesh->parts[p];
			if (!part->index_count)
				continue;
			const bool fits = part->index_count <= PACK_PART_INDICES_MAX && part->vertex_count <= 65535 &&
				(part->far_same || part->far_count <= PACK_PART_INDICES_MAX);
			const uint32_t step = fits ? part->index_count : 60000;
			for (uint32_t first = 0; first < part->index_count; first += step) {
				pieces = regrow(pieces, (piece_count + 1) * sizeof pieces[0]);
				Piece *const piece = &pieces[piece_count++];
				memset(piece, 0, sizeof *piece);
				piece->part = part;
				piece->first = first;
				piece->count = part->index_count - first < step ? part->index_count - first : step;
				piece->whole = fits;
				piece->record.material = part->material;
				piece->record.flags = part->inner ? PACK_INNER : 0;
				memcpy(piece->record.tint, part->tint, sizeof part->tint);
				if (!fits)
					printf("bake: %s has a part of %u indices, which goes in pieces\n", mesh->name,
						(unsigned)part->index_count);
			}
		}
		mesh_records[m].part_count = piece_count - mesh_records[m].first_part;
		mesh_records[m].first_piece = piece_total;
		mesh_records[m].piece_count = mesh->piece_count;
		piece_total += mesh->piece_count;
		run_total += mesh->run_count;
	}
	// How many vertices and indices in all: a piece of a part in pieces has three vertices a triangle at the most.
	for (uint32_t i = 0; i < piece_count; i++) {
		const Piece *const piece = &pieces[i];
		vertex_total += piece->whole ? piece->part->vertex_count : piece->count;
		index_total += piece->count + (piece->whole && !piece->part->far_same ? piece->part->far_count : 0) + 2;
	}

	pack_grow(sizeof *header, 4);
	header->magic = PACK_MAGIC;
	header->texture_count = texture_count;
	header->textures_at = (uint32_t)pack_grow(texture_count * sizeof(PackTexture), 4);
	header->material_count = material_count;
	header->materials_at = (uint32_t)pack_grow(material_count * sizeof(PackMaterial), 4);
	header->part_count = piece_count;
	header->parts_at = (uint32_t)pack_grow(piece_count * sizeof(PackPart), 4);
	header->mesh_count = mesh_count;
	header->meshes_at = (uint32_t)pack_grow(mesh_count * sizeof(PackMesh), 4);
	header->object_count = object_count;
	header->objects_at = (uint32_t)pack_grow(object_count * sizeof(PackObject), 4);
	// The tables the console keeps come before all that goes to its GPU.
	header->piece_count = piece_total;
	header->pieces_at = (uint32_t)pack_grow((size_t)piece_total * sizeof(PackPiece), 4);
	header->run_count = run_total;
	header->runs_at = (uint32_t)pack_grow((size_t)run_total * sizeof(PackRun), 4);
	header->vertices_at = (uint32_t)pack_grow((size_t)vertex_total * PACK_VERTEX_BYTES, 16);
	header->indices_at = (uint32_t)pack_grow((size_t)index_total * 2, 4);

	uint32_t vertex_at = 0;
	uint32_t index_at = 0;
	for (uint32_t i = 0; i < piece_count; i++) {
		Piece *const piece = &pieces[i];
		const Part *const part = piece->part;
		piece->record.first_vertex = vertex_at;
		// A draw's indices start on a whole word.
		index_at += index_at & 1;
		piece->record.first_index = index_at;
		piece->record.index_count = piece->count;
		if (piece->whole) {
			piece->record.vertex_count = part->vertex_count;
			for (uint32_t v = 0; v < part->vertex_count; v++)
				put_vertex(header->vertices_at + (size_t)(vertex_at + v) * PACK_VERTEX_BYTES, &part->vertices[v]);
			for (uint32_t k = 0; k < part->index_count; k++)
				put_index(header->indices_at + (size_t)(index_at + k) * 2, part->indices[k]);
			vertex_at += part->vertex_count;
			index_at += part->index_count;
			if (part->far_same) {
				piece->record.far_first_index = piece->record.first_index;
				piece->record.far_index_count = piece->record.index_count;
			} else {
				index_at += index_at & 1;
				piece->record.far_first_index = index_at;
				piece->record.far_index_count = part->far_count;
				for (uint32_t k = 0; k < part->far_count; k++)
					put_index(header->indices_at + (size_t)(index_at + k) * 2, part->far[k]);
				index_at += part->far_count;
			}
		} else {
			piece->record.vertex_count = piece->count;
			for (uint32_t k = 0; k < piece->count; k++) {
				put_vertex(header->vertices_at + (size_t)(vertex_at + k) * PACK_VERTEX_BYTES,
					&part->vertices[part->indices[piece->first + k]]);
				put_index(header->indices_at + (size_t)(index_at + k) * 2, k);
			}
			vertex_at += piece->count;
			index_at += piece->count;
			piece->record.far_first_index = piece->record.first_index;
			piece->record.far_index_count = piece->record.index_count;
		}
		put_words(header->parts_at + (size_t)i * sizeof(PackPart), &piece->record, sizeof(PackPart));
	}
	header->vertex_count = vertex_at;
	header->index_count = index_at;
	// The buildings' pieces, their runs counted from the pack's first index now that every part's place is known.
	{
		uint32_t piece_at = 0;
		uint32_t run_at = 0;
		for (uint32_t m = 0; m < mesh_count; m++) {
			const Mesh *const mesh = meshes[m];
			uint32_t next_run = 0;
			for (uint32_t i = 0; i < mesh->piece_count; i++) {
				const PieceInfo *const info = &mesh->piece_info[i];
				PackPiece record = { .kind = info->kind, .first_run = run_at, .material = info->material };
				memcpy(record.low, info->low, sizeof record.low);
				memcpy(record.high, info->high, sizeof record.high);
				memcpy(record.out, info->out, sizeof record.out);
				memcpy(record.tint, info->tint, sizeof record.tint);
				record.under = info->kind == PACK_SLAB ? info->limit : info->under ? info->under - 1 : PACK_NONE;
				for (uint32_t k = 0; k < 4; k++)
					record.links[k] = info->links[k] ? info->links[k] - 1 : PACK_NONE;
				// The mesh's runs are in the order of its pieces.
				while (next_run < mesh->run_count && mesh->runs[next_run].piece == i + 1) {
					const Run *const run = &mesh->runs[next_run++];
					const Piece *found = NULL;
					for (uint32_t p = 0; p < mesh_records[m].part_count; p++)
						if (pieces[mesh_records[m].first_part + p].part == &mesh->parts[run->part])
							found = &pieces[mesh_records[m].first_part + p];
					if (!found || !found->whole)
						fail("%s: a piece's triangles are in a part the pack cut up", mesh->name);
					const PackRun packed = { .first_index = found->record.first_index + run->first, .index_count = run->count };
					if (packed.first_index % 2 || packed.index_count % 2)
						fail("%s: a piece's run isn't whole words", mesh->name);
					put_words(header->runs_at + (size_t)run_at * sizeof(PackRun), &packed, sizeof packed);
					run_at++;
				}
				record.run_count = run_at - record.first_run;
				put_words(header->pieces_at + (size_t)piece_at * sizeof(PackPiece), &record, sizeof record);
				piece_at++;
			}
			if (next_run != mesh->run_count)
				fail("%s: its runs aren't in the order of its pieces", mesh->name);
		}
		printf("bake: buildings come apart in %u pieces, drawn in %u runs\n", (unsigned)piece_at, (unsigned)run_at);
	}
	for (uint32_t m = 0; m < mesh_count; m++)
		put_words(header->meshes_at + (size_t)m * sizeof(PackMesh), &mesh_records[m], sizeof(PackMesh));
	for (uint32_t o = 0; o < object_count; o++)
		put_words(header->objects_at + (size_t)o * sizeof(PackObject), &objects[o].record, sizeof(PackObject));
	for (uint32_t m = 0; m < material_count; m++)
		put_words(header->materials_at + (size_t)m * sizeof(PackMaterial), &materials[m].record, sizeof(PackMaterial));
	const size_t geometry_bytes = pack_bytes;

	const size_t shadow_texels = (size_t)header->shadow_width * header->shadow_height;
	header->shadow_at = (uint32_t)pack_grow(shadow_texels * 2, 16);
	for (size_t i = 0; i < shadow_texels; i++) {
		pack[header->shadow_at + i * 2] = (uint8_t)(shadow[i] >> 8);
		pack[header->shadow_at + i * 2 + 1] = (uint8_t)shadow[i];
	}

	size_t texture_bytes = 0;
	for (uint32_t t = 0; t < texture_count; t++) {
		Texture *const texture = &textures[t];
		texture->record.data_at = (uint32_t)pack_grow(texture->record.data_bytes, 16);
		memcpy(pack + texture->record.data_at, texture->data, texture->record.data_bytes);
		put_words(header->textures_at + (size_t)t * sizeof(PackTexture), &texture->record, sizeof(PackTexture));
		texture_bytes += texture->record.data_bytes;
	}
	pack_grow(0, 16);
	header->bytes = (uint32_t)pack_bytes;
	put_words(0, header, sizeof *header);
	write_file(folder, "scene.bin", pack, pack_bytes);
	printf("bake: the pack holds %u textures (%.1f MB), %u materials, %u meshes in %u parts, %u objects, %u vertices "
		"and %u indices (%.1f MB), a shadow picture of %.1f MB\n",
		(unsigned)texture_count, (double)texture_bytes / 1048576.0, (unsigned)material_count, (unsigned)mesh_count,
		(unsigned)piece_count, (unsigned)object_count, (unsigned)vertex_at, (unsigned)index_at,
		(double)geometry_bytes / 1048576.0, (double)shadow_texels * 2.0 / 1048576.0);
	free(pieces);
	free(mesh_records);
}

int main(int argc, char **argv)
{
	if (argc != 7) {
		fprintf(stderr, "usage: bake <assets> <folder> <previews> <survey> <osm.json> <border.txt>\n");
		return 2;
	}
	const char *const assets = argv[1];
	const char *const folder = argv[2];
	const char *const previews = argv[3];
	survey_load(argv[4], argv[5], argv[6]);
	survey_preview(previews);
	land = need((size_t)WORLD_SAMPLES * WORLD_SAMPLES * sizeof land[0]);
	city_land(land);
	uint8_t *const packed = need(WORLD_HEIGHTS_BYTES);
	world_pack_heights(land, packed);
	write_file(folder, "heights.bin", packed, WORLD_HEIGHTS_BYTES);

	PackHeader header;
	memset(&header, 0, sizeof header);
	city_build(assets, land_at, &header);
	tank_build(assets, &header);
	wreck_build(&header);
	light_gather();
	light_shade();
	const Vec3 sun = city_sun();
	header.sun[0] = sun.x;
	header.sun[1] = sun.y;
	header.sun[2] = sun.z;
	uint16_t *const shadow = light_shadow(&header, sun, 2048, 2048);
	write_pack(folder, &header, shadow);
	preview_draw(previews, &header, shadow, land_at);
	return 0;
}
