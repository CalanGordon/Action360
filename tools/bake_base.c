// The baker's basics: memory, files, noise, pictures, and pictures packed as the console's GPU takes them.

#include "bake.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "stb_image.h"
#include "stb_image_write.h"

Texture *textures;
uint32_t texture_count;
Material *materials;
uint32_t material_count;

void fail(const char *format, ...)
{
	va_list arguments;
	va_start(arguments, format);
	fprintf(stderr, "bake: ");
	vfprintf(stderr, format, arguments);
	fprintf(stderr, "\n");
	va_end(arguments);
	exit(1);
}

void *need(size_t bytes)
{
	void *const at = calloc(1, bytes ? bytes : 1);
	if (!at)
		fail("no memory for %zu bytes", bytes);
	return at;
}

void *regrow(void *at, size_t bytes)
{
	void *const grown = realloc(at, bytes ? bytes : 1);
	if (!grown)
		fail("no memory for %zu bytes", bytes);
	return grown;
}

bool file_exists(const char *path)
{
	FILE *const file = fopen(path, "rb");
	if (file)
		fclose(file);
	return file != NULL;
}

uint8_t *read_file(const char *path, size_t *bytes)
{
	FILE *const file = fopen(path, "rb");
	if (!file)
		fail("%s is missing", path);
	if (fseek(file, 0, SEEK_END) != 0)
		fail("%s can't be read", path);
	const long size = ftell(file);
	rewind(file);
	if (size < 0)
		fail("%s can't be read", path);
	uint8_t *const data = need((size_t)size + 1);
	if (fread(data, 1, (size_t)size, file) != (size_t)size)
		fail("%s can't be read", path);
	fclose(file);
	*bytes = (size_t)size;
	return data;
}

float random_unit(uint32_t *seed)
{
	uint32_t x = *seed ? *seed : 0x9E3779B9u;
	x ^= x << 13;
	x ^= x >> 17;
	x ^= x << 5;
	*seed = x;
	return (float)(x >> 8) * (1.0f / 16777216.0f);
}

float random_between(uint32_t *seed, float low, float high)
{
	return low + (high - low) * random_unit(seed);
}

static float lattice(int32_t x, int32_t y, uint32_t seed)
{
	uint32_t h = (uint32_t)x * 0x9E3779B1u + (uint32_t)y * 0x85EBCA77u + seed * 0xC2B2AE3Du;
	h ^= h >> 15;
	h *= 0x2C1B3C6Du;
	h ^= h >> 12;
	h *= 0x297A2D39u;
	h ^= h >> 15;
	return (float)(h >> 8) * (2.0f / 16777216.0f) - 1.0f;
}

float noise2(float x, float y, uint32_t seed)
{
	const float fx = floorf(x);
	const float fy = floorf(y);
	const int32_t ix = (int32_t)fx;
	const int32_t iy = (int32_t)fy;
	float tx = x - fx;
	float ty = y - fy;
	tx = tx * tx * (3.0f - 2.0f * tx);
	ty = ty * ty * (3.0f - 2.0f * ty);
	const float a = lattice(ix, iy, seed);
	const float b = lattice(ix + 1, iy, seed);
	const float c = lattice(ix, iy + 1, seed);
	const float d = lattice(ix + 1, iy + 1, seed);
	return (a + (b - a) * tx) + ((c + (d - c) * tx) - (a + (b - a) * tx)) * ty;
}

// Pictures

Picture picture_new(uint32_t width, uint32_t height)
{
	Picture picture = { width, height, need((size_t)width * height * 4) };
	return picture;
}

Picture picture_load(const char *path)
{
	int width = 0;
	int height = 0;
	int parts = 0;
	stbi_uc *const pixels = stbi_load(path, &width, &height, &parts, 4);
	if (!pixels)
		fail("%s can't be read as a picture: %s", path, stbi_failure_reason());
	Picture picture = picture_new((uint32_t)width, (uint32_t)height);
	memcpy(picture.rgba, pixels, (size_t)width * (size_t)height * 4);
	stbi_image_free(pixels);
	return picture;
}

Picture picture_half(const Picture *picture, bool cut)
{
	const uint32_t width = picture->width > 1 ? picture->width / 2 : 1;
	const uint32_t height = picture->height > 1 ? picture->height / 2 : 1;
	Picture half = picture_new(width, height);
	for (uint32_t y = 0; y < height; y++) {
		for (uint32_t x = 0; x < width; x++) {
			float sum[4] = { 0, 0, 0, 0 };
			float weight = 0.0f;
			for (uint32_t k = 0; k < 4; k++) {
				const uint32_t sx = (x * 2 + (k & 1)) < picture->width ? x * 2 + (k & 1) : picture->width - 1;
				const uint32_t sy = (y * 2 + (k >> 1)) < picture->height ? y * 2 + (k >> 1) : picture->height - 1;
				const uint8_t *const from = picture->rgba + ((size_t)sy * picture->width + sx) * 4;
				const float w = cut ? ((float)from[3] + 1.0f) / 256.0f : 1.0f;
				sum[0] += (float)from[0] * w;
				sum[1] += (float)from[1] * w;
				sum[2] += (float)from[2] * w;
				sum[3] += (float)from[3];
				weight += w;
			}
			uint8_t *const to = half.rgba + ((size_t)y * width + x) * 4;
			to[0] = (uint8_t)(sum[0] / weight + 0.5f);
			to[1] = (uint8_t)(sum[1] / weight + 0.5f);
			to[2] = (uint8_t)(sum[2] / weight + 0.5f);
			to[3] = (uint8_t)(sum[3] / 4.0f + 0.5f);
		}
	}
	return half;
}

Picture picture_fit(const Picture *picture, uint32_t side, bool cut)
{
	Picture fitted = picture_new(picture->width, picture->height);
	memcpy(fitted.rgba, picture->rgba, (size_t)picture->width * picture->height * 4);
	while (fitted.width > side || fitted.height > side) {
		Picture half = picture_half(&fitted, cut);
		picture_free(&fitted);
		fitted = half;
	}
	return fitted;
}

void picture_free(Picture *picture)
{
	free(picture->rgba);
	picture->rgba = NULL;
	picture->width = picture->height = 0;
}

void picture_sample(const Picture *picture, float u, float v, float rgba[4])
{
	const float x = (u - floorf(u)) * (float)picture->width - 0.5f;
	const float y = (v - floorf(v)) * (float)picture->height - 0.5f;
	const float fx = floorf(x);
	const float fy = floorf(y);
	const float tx = x - fx;
	const float ty = y - fy;
	const uint32_t x0 = (uint32_t)((int32_t)fx + (int32_t)picture->width) % picture->width;
	const uint32_t y0 = (uint32_t)((int32_t)fy + (int32_t)picture->height) % picture->height;
	const uint32_t x1 = (x0 + 1) % picture->width;
	const uint32_t y1 = (y0 + 1) % picture->height;
	const uint8_t *const a = picture->rgba + ((size_t)y0 * picture->width + x0) * 4;
	const uint8_t *const b = picture->rgba + ((size_t)y0 * picture->width + x1) * 4;
	const uint8_t *const c = picture->rgba + ((size_t)y1 * picture->width + x0) * 4;
	const uint8_t *const d = picture->rgba + ((size_t)y1 * picture->width + x1) * 4;
	for (uint32_t k = 0; k < 4; k++) {
		const float top = (float)a[k] + ((float)b[k] - (float)a[k]) * tx;
		const float bottom = (float)c[k] + ((float)d[k] - (float)c[k]) * tx;
		rgba[k] = (top + (bottom - top) * ty) * (1.0f / 255.0f);
	}
}

void picture_save(const Picture *picture, const char *path)
{
	uint8_t *const rgb = need((size_t)picture->width * picture->height * 3);
	for (size_t i = 0; i < (size_t)picture->width * picture->height; i++) {
		rgb[i * 3] = picture->rgba[i * 4];
		rgb[i * 3 + 1] = picture->rgba[i * 4 + 1];
		rgb[i * 3 + 2] = picture->rgba[i * 4 + 2];
	}
	if (!stbi_write_jpg(path, (int)picture->width, (int)picture->height, 3, rgb, 88))
		fail("%s can't be written", path);
	free(rgb);
}

// Packing: DXT1 and DXT5, blocks of 4 by 4 pixels as 16-bit words in the order a .dds file has them (xsdk's
// include/xsdk/texture.h), each word written here big-endian for the console to copy as it lies.

static uint16_t to_565(const int32_t rgb[3])
{
	return (uint16_t)((rgb[0] >> 3) << 11 | (rgb[1] >> 2) << 5 | rgb[2] >> 3);
}

static void from_565(uint16_t colour, int32_t rgb[3])
{
	const int32_t red = colour >> 11;
	const int32_t green = colour >> 5 & 0x3F;
	const int32_t blue = colour & 0x1F;
	rgb[0] = red << 3 | red >> 2;
	rgb[1] = green << 2 | green >> 4;
	rgb[2] = blue << 3 | blue >> 2;
}

// A block's colour words: two colours, the corners of the box the pixels' colours lie in drawn in a little, and
// for each pixel which of the four colours along the line between them is nearest. The first colour is always the
// greater number, which keeps DXT1 from reading the block as one with see-through black.
static void colour_block(const uint8_t pixels[16][4], uint16_t words[4])
{
	int32_t low[3] = { 255, 255, 255 };
	int32_t high[3] = { 0, 0, 0 };
	for (uint32_t i = 0; i < 16; i++) {
		for (uint32_t k = 0; k < 3; k++) {
			const int32_t part = pixels[i][k];
			low[k] = part < low[k] ? part : low[k];
			high[k] = part > high[k] ? part : high[k];
		}
	}
	for (uint32_t k = 0; k < 3; k++) {
		const int32_t inset = (high[k] - low[k]) / 16;
		low[k] += inset;
		high[k] -= inset;
	}
	// Where red or green falls as blue rises, the box's other diagonal is the one the colours lie along.
	int32_t with_blue[2] = { 0, 0 };
	for (uint32_t i = 0; i < 16; i++) {
		const int32_t blue = 2 * pixels[i][2] - low[2] - high[2];
		with_blue[0] += (2 * pixels[i][0] - low[0] - high[0]) * blue;
		with_blue[1] += (2 * pixels[i][1] - low[1] - high[1]) * blue;
	}
	for (uint32_t k = 0; k < 2; k++) {
		if (with_blue[k] < 0) {
			const int32_t kept = low[k];
			low[k] = high[k];
			high[k] = kept;
		}
	}
	const uint16_t one = to_565(high);
	const uint16_t other = to_565(low);
	const uint16_t first = one > other ? one : other;
	const uint16_t second = one > other ? other : one;
	uint32_t which = 0;
	if (first > second) {
		int32_t colours[4][3];
		from_565(first, colours[0]);
		from_565(second, colours[1]);
		for (uint32_t k = 0; k < 3; k++) {
			colours[2][k] = (2 * colours[0][k] + colours[1][k] + 1) / 3;
			colours[3][k] = (colours[0][k] + 2 * colours[1][k] + 1) / 3;
		}
		for (uint32_t i = 0; i < 16; i++) {
			uint32_t best = 0;
			int32_t least = INT32_MAX;
			for (uint32_t c = 0; c < 4; c++) {
				int32_t off = 0;
				for (uint32_t k = 0; k < 3; k++)
					off += (pixels[i][k] - colours[c][k]) * (pixels[i][k] - colours[c][k]);
				if (off < least) {
					least = off;
					best = c;
				}
			}
			which |= best << (2 * i);
		}
	}
	words[0] = first;
	words[1] = second;
	words[2] = (uint16_t)which;
	words[3] = (uint16_t)(which >> 16);
}

// A block's alpha words, DXT5's: the greatest and the least alpha, and for each pixel which of the eight steps
// between them is nearest, three bits each.
static void alpha_block(const uint8_t pixels[16][4], uint16_t words[4])
{
	int32_t low = 255;
	int32_t high = 0;
	for (uint32_t i = 0; i < 16; i++) {
		low = pixels[i][3] < low ? pixels[i][3] : low;
		high = pixels[i][3] > high ? pixels[i][3] : high;
	}
	uint64_t which = 0;
	if (high > low) {
		int32_t steps[8];
		steps[0] = high;
		steps[1] = low;
		for (int32_t k = 1; k < 7; k++)
			steps[k + 1] = ((7 - k) * high + k * low + 3) / 7;
		for (uint32_t i = 0; i < 16; i++) {
			uint32_t best = 0;
			int32_t least = INT32_MAX;
			for (uint32_t s = 0; s < 8; s++) {
				const int32_t off = abs((int32_t)pixels[i][3] - steps[s]);
				if (off < least) {
					least = off;
					best = s;
				}
			}
			which |= (uint64_t)best << (3 * i);
		}
	}
	words[0] = (uint16_t)(high | low << 8);
	words[1] = (uint16_t)which;
	words[2] = (uint16_t)(which >> 16);
	words[3] = (uint16_t)(which >> 32);
}

static size_t level_bytes(uint32_t width, uint32_t height, uint32_t format)
{
	if (format == PACK_ARGB8)
		return (size_t)width * height * 4;
	const size_t blocks = (size_t)((width + 3) / 4) * ((height + 3) / 4);
	return blocks * (format == PACK_DXT5 ? 16 : 8);
}

static void put_word(uint8_t **at, uint16_t word)
{
	(*at)[0] = (uint8_t)(word >> 8);
	(*at)[1] = (uint8_t)word;
	*at += 2;
}

static void pack_level(const Picture *picture, uint32_t format, uint8_t **at)
{
	if (format == PACK_ARGB8) {
		// A word a texel, 0xAARRGGBB, its high byte first.
		for (size_t i = 0; i < (size_t)picture->width * picture->height; i++) {
			const uint8_t *const from = picture->rgba + i * 4;
			const uint8_t word[4] = { from[3], from[0], from[1], from[2] };
			memcpy(*at, word, 4);
			*at += 4;
		}
		return;
	}
	for (uint32_t by = 0; by < (picture->height + 3) / 4; by++) {
		for (uint32_t bx = 0; bx < (picture->width + 3) / 4; bx++) {
			uint8_t pixels[16][4];
			for (uint32_t i = 0; i < 16; i++) {
				const uint32_t x = bx * 4 + i % 4 < picture->width ? bx * 4 + i % 4 : picture->width - 1;
				const uint32_t y = by * 4 + i / 4 < picture->height ? by * 4 + i / 4 : picture->height - 1;
				memcpy(pixels[i], picture->rgba + ((size_t)y * picture->width + x) * 4, 4);
			}
			uint16_t words[4];
			if (format == PACK_DXT5) {
				alpha_block(pixels, words);
				for (uint32_t k = 0; k < 4; k++)
					put_word(at, words[k]);
			}
			colour_block(pixels, words);
			for (uint32_t k = 0; k < 4; k++)
				put_word(at, words[k]);
		}
	}
}

static bool power_of_two(uint32_t n)
{
	return n && !(n & (n - 1));
}

uint32_t texture_add(Picture picture, uint32_t format)
{
	if (!power_of_two(picture.width) || !power_of_two(picture.height) || picture.width < 4 || picture.height < 4)
		fail("a picture of %ux%u can't be packed: its sides must be powers of two, 4 at the least",
			(unsigned)picture.width, (unsigned)picture.height);
	const bool cut = format == PACK_DXT5;
	uint32_t levels = 0;
	size_t bytes = 0;
	for (uint32_t w = picture.width, h = picture.height; w >= 4 && h >= 4; w /= 2, h /= 2) {
		bytes += level_bytes(w, h, format);
		levels++;
	}
	Texture texture = { 0 };
	texture.record.format = format;
	texture.record.width = picture.width;
	texture.record.height = picture.height;
	texture.record.levels = levels;
	texture.record.data_bytes = (uint32_t)bytes;
	texture.data = need(bytes);
	texture.picture = picture;
	uint8_t *at = texture.data;
	Picture level = picture_fit(&picture, picture.width > picture.height ? picture.width : picture.height, cut);
	for (uint32_t i = 0; i < levels; i++) {
		pack_level(&level, format, &at);
		if (level.width <= 64 && !texture.small.rgba)
			texture.small = picture_fit(&level, 64, cut);
		Picture half = picture_half(&level, cut);
		picture_free(&level);
		level = half;
	}
	picture_free(&level);
	if (!texture.small.rgba)
		texture.small = picture_fit(&picture, 64, cut);
	textures = regrow(textures, (texture_count + 1) * sizeof textures[0]);
	textures[texture_count] = texture;
	return texture_count++;
}

uint32_t texture_add_normals(Picture picture)
{
	// x goes in alpha, which DXT5 keeps in eight steps a block, and y in green, the finest of the colour's three; red
	// and blue are left empty so the block's two colours are spent on green alone.
	for (size_t i = 0; i < (size_t)picture.width * picture.height; i++) {
		uint8_t *const pixel = picture.rgba + i * 4;
		pixel[3] = pixel[0];
		pixel[0] = 0;
		pixel[2] = 0;
	}
	return texture_add(picture, PACK_DXT5);
}

uint32_t material_add(const char *name, uint32_t colour, uint32_t normals, uint32_t flags, float shine,
	float tightness, float relief, float metres)
{
	Material material = { 0 };
	snprintf(material.name, sizeof material.name, "%s", name);
	material.record.colour = colour;
	material.record.normals = normals;
	material.record.flags = flags | (normals == PACK_NONE ? PACK_FLAT : 0);
	material.record.shine = shine;
	material.record.tightness = tightness;
	material.record.relief = relief;
	material.record.metres = metres;
	// The average as light: the screen's numbers squared, near enough, as the shaders take them.
	const Picture *const picture = &textures[colour].picture;
	double sum[3] = { 0, 0, 0 };
	double weight = 0.0;
	for (size_t i = 0; i < (size_t)picture->width * picture->height; i++) {
		const uint8_t *const pixel = picture->rgba + i * 4;
		const double w = flags & PACK_CUT ? pixel[3] / 255.0 : 1.0;
		for (uint32_t k = 0; k < 3; k++)
			sum[k] += w * (pixel[k] / 255.0) * (pixel[k] / 255.0);
		weight += w;
	}
	for (uint32_t k = 0; k < 3; k++)
		material.record.average[k] = (float)(sum[k] / (weight > 0.0 ? weight : 1.0));
	materials = regrow(materials, (material_count + 1) * sizeof materials[0]);
	materials[material_count] = material;
	return material_count++;
}

uint32_t material_load(const char *assets, const char *name, uint32_t colour_side, uint32_t normals_side,
	float metres, float shine, float tightness, float relief)
{
	char path[1024];
	snprintf(path, sizeof path, "%s/textures/%s/Diffuse.jpg", assets, name);
	Picture colour_whole = picture_load(path);
	snprintf(path, sizeof path, "%s/textures/%s/arm.jpg", assets, name);
	if (file_exists(path)) {
		// The picture's own shade, in the arm picture's red: some of it goes into the colour, so cracks and gaps
		// stay dark under any light.
		Picture arm = picture_load(path);
		if (arm.width == colour_whole.width && arm.height == colour_whole.height) {
			for (size_t i = 0; i < (size_t)arm.width * arm.height; i++) {
				const float shade = 0.4f + 0.6f * (float)arm.rgba[i * 4] / 255.0f;
				for (uint32_t k = 0; k < 3; k++)
					colour_whole.rgba[i * 4 + k] = (uint8_t)((float)colour_whole.rgba[i * 4 + k] * shade + 0.5f);
			}
		}
		picture_free(&arm);
	}
	Picture colour = picture_fit(&colour_whole, colour_side, false);
	picture_free(&colour_whole);
	snprintf(path, sizeof path, "%s/textures/%s/nor_gl.jpg", assets, name);
	Picture normals_whole = picture_load(path);
	Picture normals = picture_fit(&normals_whole, normals_side, false);
	picture_free(&normals_whole);
	const uint32_t colour_texture = texture_add(colour, PACK_DXT1);
	const uint32_t normals_texture = texture_add_normals(normals);
	return material_add(name, colour_texture, normals_texture, 0, shine, tightness, relief, metres);
}

uint32_t material_find(const char *name)
{
	for (uint32_t i = 0; i < material_count; i++)
		if (strcmp(materials[i].name, name) == 0)
			return i;
	fail("no material is named %s", name);
}
