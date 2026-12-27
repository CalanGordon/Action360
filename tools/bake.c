// Bakes the world on the build's machine: the island's heights, the pictures of the whole map with the hills'
// shadows in them, and the picture of fine detail. The app embeds what this writes (src/assets.c), so the console
// starts by copying, not by working any of it out: its CPU is some thirty times slower than the build's.
//
//   bake <folder>   writes heights.bin, normals.bin, colours.bin and detail.bin there
//
// Everything is written as the console reads it, big-endian. A picture is all its levels, the largest first, each
// half the side of the one before down to a single texel, each texel its bytes A, R, G, B.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/world.h"

static bool write_file(const char *folder, const char *name, const uint8_t *bytes, size_t size)
{
	char path[1024];
	(void)snprintf(path, sizeof path, "%s/%s", folder, name);
	FILE *const file = fopen(path, "wb");
	if (!file) {
		(void)fprintf(stderr, "bake: can't open %s to write\n", path);
		return false;
	}
	const bool written = fwrite(bytes, 1, size, file) == size;
	const bool closed = fclose(file) == 0;
	if (!written || !closed) {
		(void)fprintf(stderr, "bake: writing %s failed\n", path);
		return false;
	}
	(void)printf("bake: %s, %zu bytes\n", path, size);
	return true;
}

// The picture, which this halves in place down to its last level.
static bool write_picture(const char *folder, const char *name, uint32_t *picture, uint32_t side)
{
	size_t texels = 0;
	for (uint32_t level = side; level > 0; level /= 2)
		texels += (size_t)level * level;
	uint8_t *const bytes = malloc(texels * 4);
	uint32_t *const smaller = malloc((size_t)side * side / 4 * sizeof(uint32_t) + sizeof(uint32_t));
	if (!bytes || !smaller) {
		(void)fprintf(stderr, "bake: no memory for %s\n", name);
		free(bytes);
		free(smaller);
		return false;
	}
	size_t at = 0;
	for (uint32_t level = side; level > 0; level /= 2) {
		for (size_t i = 0; i < (size_t)level * level; i++) {
			bytes[at++] = (uint8_t)(picture[i] >> 24);
			bytes[at++] = (uint8_t)(picture[i] >> 16);
			bytes[at++] = (uint8_t)(picture[i] >> 8);
			bytes[at++] = (uint8_t)picture[i];
		}
		if (level > 1) {
			world_halve(picture, level, smaller);
			memcpy(picture, smaller, (size_t)(level / 2) * (level / 2) * sizeof(uint32_t));
		}
	}
	const bool written = write_file(folder, name, bytes, at);
	free(bytes);
	free(smaller);
	return written;
}

int main(int argc, char **argv)
{
	if (argc != 2) {
		(void)fprintf(stderr, "usage: bake <folder>\n");
		return 2;
	}
	const char *const folder = argv[1];
	const size_t map_texels = (size_t)WORLD_MAP_TEXELS * WORLD_MAP_TEXELS;
	const size_t detail_texels = (size_t)WORLD_DETAIL_TEXELS * WORLD_DETAIL_TEXELS;
	float *const land = world_make_land();
	uint8_t *const packed = malloc(WORLD_HEIGHTS_BYTES);
	uint32_t *const normals = malloc(map_texels * sizeof(uint32_t));
	uint32_t *const colours = malloc(map_texels * sizeof(uint32_t));
	uint32_t *const detail = malloc(detail_texels * sizeof(uint32_t));
	if (!land || !packed || !normals || !colours || !detail) {
		(void)fprintf(stderr, "bake: no memory\n");
		return 1;
	}
	float highest = 0.0f;
	size_t dry = 0;
	for (size_t i = 0; i < (size_t)WORLD_SAMPLES * WORLD_SAMPLES; i++) {
		highest = land[i] > highest ? land[i] : highest;
		dry += land[i] > 0.0f;
	}
	(void)printf("bake: the island stands %.1f m at its highest and is %.0f%% of the map\n", (double)highest,
		100.0 * (double)dry / ((double)WORLD_SAMPLES * WORLD_SAMPLES));
	world_pack_heights(land, packed);
	if (!world_paint(land, normals, colours) || !world_paint_detail(detail)) {
		(void)fprintf(stderr, "bake: no memory for the pictures\n");
		return 1;
	}
	const bool written = write_file(folder, "heights.bin", packed, WORLD_HEIGHTS_BYTES) &&
		write_picture(folder, "normals.bin", normals, WORLD_MAP_TEXELS) &&
		write_picture(folder, "colours.bin", colours, WORLD_MAP_TEXELS) &&
		write_picture(folder, "detail.bin", detail, WORLD_DETAIL_TEXELS);
	free(detail);
	free(colours);
	free(normals);
	free(packed);
	free(land);
	return written ? 0 : 1;
}
