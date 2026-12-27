// The world of Action: see world.h. Plain C, no xsdk call, so tests/host_test.c checks it on the build's machine.

#include "world.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Noise

static uint32_t hash(int32_t x, int32_t y, uint32_t seed)
{
	uint32_t h = (uint32_t)x * 0x9E3779B1u + (uint32_t)y * 0x85EBCA77u + seed * 0xC2B2AE3Du;
	h ^= h >> 15;
	h *= 0x2C1B3C6Du;
	h ^= h >> 12;
	h *= 0x297A2D39u;
	h ^= h >> 15;
	return h;
}

// -1 to 1 at a whole point; with a period, the same again every period points, so a picture made of it repeats.
static float lattice(int32_t x, int32_t y, uint32_t seed, int32_t period)
{
	if (period > 0) {
		x %= period;
		y %= period;
		if (x < 0)
			x += period;
		if (y < 0)
			y += period;
	}
	return (float)(hash(x, y, seed) >> 8) * (2.0f / 16777216.0f) - 1.0f;
}

static float ease(float t)
{
	return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f);
}

static float value_noise(float x, float y, uint32_t seed, int32_t period)
{
	const float floor_x = floorf(x);
	const float floor_y = floorf(y);
	const int32_t ix = (int32_t)floor_x;
	const int32_t iy = (int32_t)floor_y;
	const float tx = ease(x - floor_x);
	const float ty = ease(y - floor_y);
	const float a = lattice(ix, iy, seed, period);
	const float b = lattice(ix + 1, iy, seed, period);
	const float c = lattice(ix, iy + 1, seed, period);
	const float d = lattice(ix + 1, iy + 1, seed, period);
	const float top = a + (b - a) * tx;
	const float bottom = c + (d - c) * tx;
	return top + (bottom - top) * ty;
}

// Octaves of noise, each twice as fine and half as strong, summed to within -1 to 1.
static float fbm(float x, float y, uint32_t octaves, uint32_t seed, int32_t period)
{
	float sum = 0.0f;
	float total = 0.0f;
	float strength = 1.0f;
	for (uint32_t octave = 0; octave < octaves; octave++) {
		sum += strength * value_noise(x, y, seed + octave * 101u, period);
		total += strength;
		strength *= 0.5f;
		x *= 2.0f;
		y *= 2.0f;
		period *= 2;
	}
	return sum / total;
}

static float saturate(float x)
{
	return x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x;
}

static float smooth(float from, float to, float x)
{
	const float t = saturate((x - from) / (to - from));
	return t * t * (3.0f - 2.0f * t);
}

// The island

// The land's height at a corner, metres over the sea; negative is sea bed. An island of hills with one ridge, its
// coast wandering, the sea all round it out to the map's edge.
static float land_height(float x, float z)
{
	const float half = (float)WORLD_CELLS / 2.0f;
	const float u = (x - half) / half;
	const float v = (z - half) / half;
	const float coast = sqrtf(u * u + v * v) + 0.22f * fbm(x / 190.0f, z / 190.0f, 3, 11, 0);
	const float inland = 1.0f - smooth(0.52f, 0.80f, coast);
	const float hills = 0.5f + 0.5f * fbm(x / 260.0f, z / 260.0f, 5, 23, 0);
	const float crest = 1.0f - fabsf(fbm(x / 330.0f, z / 330.0f, 4, 37, 0));
	const float rough = fbm(x / 21.0f, z / 21.0f, 3, 51, 0);
	return -12.0f + inland * (15.0f + 24.0f * hills + 42.0f * crest * crest * crest * inland + 1.2f * rough);
}

static float sample(const float *heights, uint32_t x, uint32_t z)
{
	return heights[(size_t)z * WORLD_SAMPLES + x];
}

static float bilinear(const float *heights, float x, float z)
{
	const float limit = (float)WORLD_CELLS;
	x = x < 0.0f ? 0.0f : x > limit ? limit : x;
	z = z < 0.0f ? 0.0f : z > limit ? limit : z;
	uint32_t ix = (uint32_t)x;
	uint32_t iz = (uint32_t)z;
	if (ix > WORLD_CELLS - 1)
		ix = WORLD_CELLS - 1;
	if (iz > WORLD_CELLS - 1)
		iz = WORLD_CELLS - 1;
	const float tx = x - (float)ix;
	const float tz = z - (float)iz;
	const float a = sample(heights, ix, iz);
	const float b = sample(heights, ix + 1, iz);
	const float c = sample(heights, ix, iz + 1);
	const float d = sample(heights, ix + 1, iz + 1);
	const float near_row = a + (b - a) * tx;
	const float far_row = c + (d - c) * tx;
	return near_row + (far_row - near_row) * tz;
}

float *world_make_land(void)
{
	float *const land = malloc((size_t)WORLD_SAMPLES * WORLD_SAMPLES * sizeof(float));
	if (!land)
		return NULL;
	for (uint32_t z = 0; z < WORLD_SAMPLES; z++)
		for (uint32_t x = 0; x < WORLD_SAMPLES; x++)
			land[(size_t)z * WORLD_SAMPLES + x] = land_height((float)x, (float)z);
	return land;
}

void world_pack_heights(const float *land, uint8_t *packed)
{
	const size_t samples = (size_t)WORLD_SAMPLES * WORLD_SAMPLES;
	for (size_t i = 0; i < samples; i++) {
		const float height = land[i] > 0.0f ? land[i] : 0.0f;
		uint32_t steps = (uint32_t)(height * (float)WORLD_HEIGHT_STEPS + 0.5f);
		if (steps > 0xFFFF)
			steps = 0xFFFF;
		packed[i * 2] = (uint8_t)(steps >> 8);
		packed[i * 2 + 1] = (uint8_t)(steps & 0xFF);
	}
}

// The pictures

static uint32_t pack(float red, float green, float blue, float alpha)
{
	const uint32_t r = (uint32_t)(saturate(red) * 255.0f + 0.5f);
	const uint32_t g = (uint32_t)(saturate(green) * 255.0f + 0.5f);
	const uint32_t b = (uint32_t)(saturate(blue) * 255.0f + 0.5f);
	const uint32_t a = (uint32_t)(saturate(alpha) * 255.0f + 0.5f);
	return a << 24 | r << 16 | g << 8 | b;
}

static Vec3 blend(Vec3 a, Vec3 b, float t)
{
	return vec3_add(a, vec3_scale(vec3_sub(b, a), t));
}

// How much of the sun a place sees, 0 to 1: how far the sun stands over the highest ground toward it, soft over a
// little, as the sun is a disc and a texel is a metre.
static float sun_seen(const float *heights, float x, float z)
{
	const float flat = sqrtf(WORLD_SUN_X * WORLD_SUN_X + WORLD_SUN_Z * WORLD_SUN_Z);
	const float step_x = WORLD_SUN_X / flat;
	const float step_z = WORLD_SUN_Z / flat;
	const float sun_rise = WORLD_SUN_Y / flat;
	const float here = bilinear(heights, x, z);
	float highest = -1e9f;
	for (float away = 1.5f; away < 700.0f; away *= 1.06f) {
		const float rise = (bilinear(heights, x + step_x * away, z + step_z * away) - here) / away;
		highest = rise > highest ? rise : highest;
	}
	return smooth(-0.02f, 0.07f, sun_rise - highest);
}

// How much of the sky a place sees, 0 to 1: less in a hollow or at the foot of a slope.
static float sky_seen(const float *heights, float x, float z)
{
	enum {
		TURNS = 8,
		STEPS = 7,
	};
	static const float reaches[STEPS] = { 2.0f, 4.0f, 7.0f, 12.0f, 20.0f, 33.0f, 55.0f };
	const float here = bilinear(heights, x, z);
	float seen = 0.0f;
	for (uint32_t turn = 0; turn < TURNS; turn++) {
		const float angle = ((float)turn + 0.5f) * (6.2831853f / (float)TURNS);
		const float step_x = cosf(angle);
		const float step_z = sinf(angle);
		float highest = 0.0f;
		for (uint32_t step = 0; step < STEPS; step++) {
			const float away = reaches[step];
			const float rise = (bilinear(heights, x + step_x * away, z + step_z * away) - here) / away;
			highest = rise > highest ? rise : highest;
		}
		seen += 1.0f - highest / sqrtf(1.0f + highest * highest);
	}
	return seen / (float)TURNS;
}

bool world_paint(const float *land, uint32_t *normals, uint32_t *colours)
{
	const size_t samples = (size_t)WORLD_SAMPLES * WORLD_SAMPLES;
	float *const heights = malloc(samples * sizeof(float));
	if (!heights)
		return false;
	for (size_t i = 0; i < samples; i++)
		heights[i] = land[i] > 0.0f ? land[i] : 0.0f;
	const Vec3 grass = vec3(0.25f, 0.34f, 0.15f);
	const Vec3 dry = vec3(0.45f, 0.42f, 0.23f);
	const Vec3 rock = vec3(0.43f, 0.41f, 0.38f);
	const Vec3 dark_rock = vec3(0.29f, 0.28f, 0.27f);
	const Vec3 sand = vec3(0.68f, 0.62f, 0.47f);
	const Vec3 shallows = vec3(0.15f, 0.36f, 0.38f);
	const Vec3 deep = vec3(0.05f, 0.15f, 0.24f);
	for (uint32_t j = 0; j < WORLD_MAP_TEXELS; j++) {
		for (uint32_t i = 0; i < WORLD_MAP_TEXELS; i++) {
			const float x = (float)i + 0.5f;
			const float z = (float)j + 0.5f;
			const float lean_x = 0.5f * (bilinear(heights, x + 1.0f, z) - bilinear(heights, x - 1.0f, z));
			const float lean_z = 0.5f * (bilinear(heights, x, z + 1.0f) - bilinear(heights, x, z - 1.0f));
			const Vec3 normal = vec3_normalize(vec3(-lean_x, 1.0f, -lean_z));
			const float ground = bilinear(land, x, z);
			const float patchy = fbm(x / 70.0f, z / 70.0f, 3, 71, 0);
			Vec3 colour;
			if (ground < 0.0f) {
				// Past 8 m deep the sea is one colour, which the map's edge is all round, so the sea drawn beyond the
				// map carries on in it.
				colour = blend(shallows, deep, saturate(-ground / 8.0f));
			} else {
				const float rocky = smooth(0.10f, 0.26f, (1.0f - normal.y) * (1.0f + 0.5f * patchy));
				const Vec3 green = blend(grass, dry, saturate(0.5f + 0.9f * patchy + ground / 160.0f));
				const Vec3 stone = blend(rock, dark_rock, saturate(0.5f + fbm(x / 23.0f, z / 23.0f, 2, 83, 0)));
				colour = blend(green, stone, rocky);
				colour = blend(sand, colour, smooth(0.5f, 2.4f, ground + 0.6f * patchy));
			}
			const size_t texel = (size_t)j * WORLD_MAP_TEXELS + i;
			normals[texel] = pack(normal.x * 0.5f + 0.5f, normal.z * 0.5f + 0.5f, sky_seen(heights, x, z),
				ground < 0.0f ? 1.0f : 0.0f);
			colours[texel] = pack(colour.x, colour.y, colour.z, sun_seen(heights, x, z));
		}
	}
	free(heights);
	return true;
}

bool world_paint_detail(uint32_t *detail)
{
	enum {
		SIDE = WORLD_DETAIL_TEXELS,
		// Lumps this many across the picture at their coarsest.
		LUMPS = 8,
		COARSE_LUMPS = 4,
	};
	// How steep a bump of the picture stands in its normal.
	const float steep = 4.0f;
	const size_t texels = (size_t)SIDE * SIDE;
	float *const bumps = malloc(texels * 2 * sizeof(float));
	if (!bumps)
		return false;
	float *const coarse = bumps + texels;
	double fine_sum = 0.0;
	double coarse_sum = 0.0;
	for (uint32_t j = 0; j < SIDE; j++) {
		for (uint32_t i = 0; i < SIDE; i++) {
			const float u = (float)i / (float)SIDE;
			const float v = (float)j / (float)SIDE;
			const float fine = fbm(u * LUMPS, v * LUMPS, 6, 131, LUMPS);
			const float wide = fbm(u * COARSE_LUMPS, v * COARSE_LUMPS, 4, 149, COARSE_LUMPS);
			bumps[(size_t)j * SIDE + i] = fine;
			coarse[(size_t)j * SIDE + i] = wide;
			fine_sum += fine;
			coarse_sum += wide;
		}
	}
	const float fine_mean = (float)(fine_sum / (double)texels);
	const float coarse_mean = (float)(coarse_sum / (double)texels);
	for (uint32_t j = 0; j < SIDE; j++) {
		for (uint32_t i = 0; i < SIDE; i++) {
			const uint32_t left = (i + SIDE - 1) % SIDE;
			const uint32_t right = (i + 1) % SIDE;
			const uint32_t up = (j + SIDE - 1) % SIDE;
			const uint32_t down = (j + 1) % SIDE;
			const float lean_x = steep * (bumps[(size_t)j * SIDE + right] - bumps[(size_t)j * SIDE + left]);
			const float lean_z = steep * (bumps[(size_t)down * SIDE + i] - bumps[(size_t)up * SIDE + i]);
			const Vec3 normal = vec3_normalize(vec3(-lean_x, 1.0f, -lean_z));
			const float fine = 0.5f + 0.95f * (bumps[(size_t)j * SIDE + i] - fine_mean);
			const float wide = 0.5f + 0.95f * (coarse[(size_t)j * SIDE + i] - coarse_mean);
			detail[(size_t)j * SIDE + i] = pack(normal.x * 0.5f + 0.5f, normal.z * 0.5f + 0.5f, fine, wide);
		}
	}
	free(bumps);
	return true;
}

void world_halve(const uint32_t *picture, uint32_t side, uint32_t *smaller)
{
	const uint32_t half = side / 2;
	for (uint32_t j = 0; j < half; j++) {
		for (uint32_t i = 0; i < half; i++) {
			const uint32_t a = picture[(size_t)(j * 2) * side + i * 2];
			const uint32_t b = picture[(size_t)(j * 2) * side + i * 2 + 1];
			const uint32_t c = picture[(size_t)(j * 2 + 1) * side + i * 2];
			const uint32_t d = picture[(size_t)(j * 2 + 1) * side + i * 2 + 1];
			uint32_t texel = 0;
			for (uint32_t shift = 0; shift < 32; shift += 8) {
				const uint32_t sum =
					(a >> shift & 0xFF) + (b >> shift & 0xFF) + (c >> shift & 0xFF) + (d >> shift & 0xFF);
				texel |= ((sum + 2) / 4) << shift;
			}
			smaller[(size_t)j * half + i] = texel;
		}
	}
}

// The world as the app holds it

float world_height(const World *world, float x, float z)
{
	return bilinear(world->heights, x, z);
}

static void find_spawn(World *world)
{
	const float middle = (float)WORLD_CELLS / 2.0f;
	world->spawn = vec3(middle, world_height(world, middle, middle), middle);
	for (uint32_t ring = 0; ring < 40; ring++) {
		for (uint32_t turn = 0; turn < 16; turn++) {
			const float angle = (float)turn * (6.2831853f / 16.0f);
			const float x = middle + (float)ring * 8.0f * cosf(angle);
			const float z = middle + (float)ring * 8.0f * sinf(angle);
			const float height = world_height(world, x, z);
			const float lean_x = fabsf(world_height(world, x + 2.0f, z) - world_height(world, x - 2.0f, z));
			const float lean_z = fabsf(world_height(world, x, z + 2.0f) - world_height(world, x, z - 2.0f));
			if (height > 4.0f && height < 30.0f && lean_x < 0.8f && lean_z < 0.8f) {
				world->spawn = vec3(x, height, z);
				return;
			}
		}
	}
}

bool world_create(World *world, const uint8_t *packed)
{
	memset(world, 0, sizeof *world);
	const size_t samples = (size_t)WORLD_SAMPLES * WORLD_SAMPLES;
	world->heights = malloc(samples * sizeof(float));
	bool got = world->heights != NULL;
	for (uint32_t level = 0; level < WORLD_LEVELS; level++) {
		const size_t pieces = (size_t)world_pieces(level) * world_pieces(level);
		world->spans[level] = malloc(pieces * sizeof(WorldSpan));
		got = got && world->spans[level];
	}
	if (!got) {
		world_free(world);
		return false;
	}
	for (size_t i = 0; i < samples; i++) {
		const uint32_t steps = (uint32_t)packed[i * 2] << 8 | packed[i * 2 + 1];
		world->heights[i] = (float)steps * (1.0f / (float)WORLD_HEIGHT_STEPS);
	}
	// Each finest piece's lowest and highest ground, then each coarser piece's from the four under it, so a piece's
	// box holds every corner any level draws there.
	for (uint32_t pz = 0; pz < WORLD_FINEST_PIECES; pz++) {
		for (uint32_t px = 0; px < WORLD_FINEST_PIECES; px++) {
			WorldSpan span = { 1e9f, -1e9f };
			for (uint32_t j = 0; j < WORLD_PIECE_SIDE; j++) {
				for (uint32_t i = 0; i < WORLD_PIECE_SIDE; i++) {
					const float h = sample(world->heights, px * WORLD_PIECE_CELLS + i, pz * WORLD_PIECE_CELLS + j);
					span.low = h < span.low ? h : span.low;
					span.high = h > span.high ? h : span.high;
				}
			}
			world->spans[0][pz * WORLD_FINEST_PIECES + px] = span;
		}
	}
	for (uint32_t level = 1; level < WORLD_LEVELS; level++) {
		const uint32_t pieces = world_pieces(level);
		const uint32_t under = world_pieces(level - 1);
		for (uint32_t pz = 0; pz < pieces; pz++) {
			for (uint32_t px = 0; px < pieces; px++) {
				WorldSpan span = { 1e9f, -1e9f };
				for (uint32_t quarter = 0; quarter < 4; quarter++) {
					const WorldSpan child =
						world->spans[level - 1][(pz * 2 + quarter / 2) * under + px * 2 + quarter % 2];
					span.low = child.low < span.low ? child.low : span.low;
					span.high = child.high > span.high ? child.high : span.high;
				}
				world->spans[level][pz * pieces + px] = span;
			}
		}
	}
	for (uint32_t level = 0; level < WORLD_LEVELS; level++) {
		const uint32_t pieces = world_pieces(level);
		const float side = (float)(WORLD_PIECE_CELLS << level);
		float longest = 0.0f;
		for (uint32_t i = 0; i < pieces * pieces; i++) {
			const float tall = world->spans[level][i].high - world->spans[level][i].low;
			const float across = sqrtf(2.0f * side * side + tall * tall);
			longest = across > longest ? across : longest;
		}
		world->across[level] = longest;
	}
	find_spawn(world);
	return true;
}

void world_free(World *world)
{
	free(world->heights);
	for (uint32_t level = 0; level < WORLD_LEVELS; level++)
		free(world->spans[level]);
	memset(world, 0, sizeof *world);
}

void world_piece_corners(
	const World *world, uint32_t level, uint32_t x, uint32_t z, float corners[WORLD_PIECE_CORNERS][4])
{
	const uint32_t step = 1u << level;
	const uint32_t x0 = x * WORLD_PIECE_CELLS * step;
	const uint32_t z0 = z * WORLD_PIECE_CELLS * step;
	for (uint32_t j = 0; j < WORLD_PIECE_SIDE; j++) {
		for (uint32_t i = 0; i < WORLD_PIECE_SIDE; i++) {
			float *const corner = corners[j * WORLD_PIECE_SIDE + i];
			const float own = sample(world->heights, x0 + i * step, z0 + j * step);
			// An odd corner slides to the even one before it, where the next level has a corner too. The coarsest
			// level has no next and never slides.
			const float next = sample(world->heights, x0 + (i & ~1u) * step, z0 + (j & ~1u) * step);
			corner[0] = (float)i;
			corner[1] = (float)j;
			corner[2] = own;
			corner[3] = level + 1 < WORLD_LEVELS ? next : own;
		}
	}
}

// The two radii

// A reach nothing is past.
static const float EVERYWHERE = 1e9f;
// The share of its stretch a slide is whole by. It ends short of the reach, so that what arithmetic a GPU does on
// the way can't leave a corner a hair from its place where two levels meet.
static const float SLIDE_WHOLE_BY = 0.97f;

void world_ranges(const World *world, float near_radius, float blend, WorldRanges *ranges)
{
	if (near_radius < 4.0f)
		near_radius = 4.0f;
	if (blend < 0.5f)
		blend = 0.5f;
	if (blend > near_radius)
		blend = near_radius;
	ranges->reach[0] = near_radius;
	ranges->start[0] = near_radius - blend;
	for (uint32_t level = 1; level + 1 < WORLD_LEVELS; level++) {
		// Where this level meets the finer one, the finer has slid all the way, as that edge lies past the finer's
		// reach. This level must not have begun: the edge can lie as far out as the finer's reach and a piece of
		// the finer across, so this level starts to slide only past that.
		const float stretch = blend * (float)(1u << level);
		const float clear = ranges->reach[level - 1] + world->across[level - 1] * 1.03f + 0.5f;
		float reach = ranges->reach[level - 1] * 2.0f;
		if (reach < clear + stretch)
			reach = clear + stretch;
		ranges->reach[level] = reach;
		ranges->start[level] = reach - stretch;
	}
	ranges->reach[WORLD_LEVELS - 1] = EVERYWHERE;
	ranges->start[WORLD_LEVELS - 1] = EVERYWHERE;
	for (uint32_t level = 0; level < WORLD_LEVELS; level++) {
		const float stretch = ranges->reach[level] - ranges->start[level];
		ranges->scale[level] = stretch > 0.0f ? 1.0f / (stretch * SLIDE_WHOLE_BY) : 0.0f;
	}
}

float world_slide(const WorldRanges *ranges, uint32_t level, float distance)
{
	return saturate((distance - ranges->start[level]) * ranges->scale[level]);
}

void world_frustum(const Mat4 *clip, float margin, WorldFrustum *frustum)
{
	// Row i of the matrix; inside is -w <= x <= w, -w <= y <= w, 0 <= z <= w.
	float rows[4][4];
	for (uint32_t row = 0; row < 4; row++)
		for (uint32_t column = 0; column < 4; column++)
			rows[row][column] = clip->m[column * 4 + row];
	for (uint32_t k = 0; k < 4; k++) {
		frustum->planes[0][k] = rows[3][k] + rows[0][k];
		frustum->planes[1][k] = rows[3][k] - rows[0][k];
		frustum->planes[2][k] = rows[3][k] + rows[1][k];
		frustum->planes[3][k] = rows[3][k] - rows[1][k];
		frustum->planes[4][k] = rows[2][k];
		frustum->planes[5][k] = rows[3][k] - rows[2][k];
	}
	for (uint32_t plane = 0; plane < 6; plane++) {
		float *const p = frustum->planes[plane];
		const float length = sqrtf(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]);
		if (length > 0.0f) {
			for (uint32_t k = 0; k < 4; k++)
				p[k] /= length;
		}
		p[3] += margin;
	}
}

typedef struct {
	float x0;
	float x1;
	float y0;
	float y1;
	float z0;
	float z1;
} Box;

static Box piece_box(const World *world, uint32_t level, uint32_t x, uint32_t z)
{
	const float side = (float)(WORLD_PIECE_CELLS << level);
	const WorldSpan span = world->spans[level][z * world_pieces(level) + x];
	return (Box){ (float)x * side, (float)(x + 1) * side, span.low, span.high, (float)z * side, (float)(z + 1) * side };
}

static float beyond(float value, float low, float high)
{
	return value < low ? low - value : value > high ? value - high : 0.0f;
}

// The square of how far the box's nearest point is from the eye.
static float box_distance2(const Box *box, Vec3 eye)
{
	const float dx = beyond(eye.x, box->x0, box->x1);
	const float dy = beyond(eye.y, box->y0, box->y1);
	const float dz = beyond(eye.z, box->z0, box->z1);
	return dx * dx + dy * dy + dz * dz;
}

// Whether the whole box lies outside one of the planes: its corner farthest along the plane's normal is outside.
static bool box_outside(const WorldFrustum *frustum, const Box *box)
{
	for (uint32_t plane = 0; plane < 6; plane++) {
		const float *const p = frustum->planes[plane];
		const float x = p[0] >= 0.0f ? box->x1 : box->x0;
		const float y = p[1] >= 0.0f ? box->y1 : box->y0;
		const float z = p[2] >= 0.0f ? box->z1 : box->z0;
		if (p[0] * x + p[1] * y + p[2] * z + p[3] < 0.0f)
			return true;
	}
	return false;
}

typedef struct {
	const World *world;
	const WorldRanges *ranges;
	Vec3 eye;
	const WorldFrustum *frustum;
	WorldPatch *patches;
	uint32_t count;
} Selecting;

static void emit(Selecting *selecting, uint32_t level, uint32_t part, uint32_t x, uint32_t z, float distance2)
{
	if (selecting->count >= WORLD_PATCHES_MAX)
		return;
	selecting->patches[selecting->count++] = (WorldPatch){
		.level = (uint8_t)level, .part = (uint8_t)part, .x = (uint8_t)x, .z = (uint8_t)z, .distance = sqrtf(distance2)
	};
}

// Whether this piece's ground is seen to, by itself or by finer pieces: false when it lies past its level's reach, so
// that the piece over it draws that quarter at its own, coarser level.
static bool select_piece(Selecting *selecting, uint32_t level, uint32_t x, uint32_t z)
{
	const Box box = piece_box(selecting->world, level, x, z);
	const float distance2 = box_distance2(&box, selecting->eye);
	const float reach = selecting->ranges->reach[level];
	if (distance2 > reach * reach)
		return false;
	if (selecting->frustum && box_outside(selecting->frustum, &box))
		return true;
	const float finer = level > 0 ? selecting->ranges->reach[level - 1] : 0.0f;
	if (level == 0 || distance2 > finer * finer) {
		emit(selecting, level, WORLD_PART_WHOLE, x, z, distance2);
		return true;
	}
	bool seen_to[4];
	uint32_t any = 0;
	for (uint32_t quarter = 0; quarter < 4; quarter++) {
		seen_to[quarter] = select_piece(selecting, level - 1, x * 2 + quarter % 2, z * 2 + quarter / 2);
		any += seen_to[quarter];
	}
	if (!any) {
		emit(selecting, level, WORLD_PART_WHOLE, x, z, distance2);
		return true;
	}
	for (uint32_t quarter = 0; quarter < 4; quarter++) {
		if (seen_to[quarter])
			continue;
		const Box under = piece_box(selecting->world, level - 1, x * 2 + quarter % 2, z * 2 + quarter / 2);
		if (selecting->frustum && box_outside(selecting->frustum, &under))
			continue;
		emit(selecting, level, 1 + quarter, x, z, box_distance2(&under, selecting->eye));
	}
	return true;
}

static int nearer_first(const void *a, const void *b)
{
	const float da = ((const WorldPatch *)a)->distance;
	const float db = ((const WorldPatch *)b)->distance;
	return da < db ? -1 : da > db ? 1 : 0;
}

uint32_t world_select(
	const World *world, const WorldRanges *ranges, Vec3 eye, const WorldFrustum *frustum, WorldPatch *patches)
{
	Selecting selecting = { .world = world, .ranges = ranges, .eye = eye, .frustum = frustum, .patches = patches };
	(void)select_piece(&selecting, WORLD_LEVELS - 1, 0, 0);
	// Nearest first, so the GPU's depth test throws out the hidden ground behind before shading it.
	qsort(patches, selecting.count, sizeof patches[0], nearer_first);
	return selecting.count;
}

// The checks of a selection

enum {
	NOT_DRAWN = 255,
};

// A patch's place in finest pieces, and its corners' columns and rows within its piece.
typedef struct {
	uint32_t first_x;
	uint32_t first_z;
	uint32_t pieces;
	uint32_t first_i;
	uint32_t first_j;
	uint32_t cells;
} Extent;

static Extent patch_extent(const WorldPatch *patch)
{
	Extent extent;
	if (patch->part == WORLD_PART_WHOLE) {
		extent.pieces = 1u << patch->level;
		extent.first_x = (uint32_t)patch->x << patch->level;
		extent.first_z = (uint32_t)patch->z << patch->level;
		extent.first_i = 0;
		extent.first_j = 0;
		extent.cells = WORLD_PIECE_CELLS;
	} else {
		const uint32_t quarter = patch->part - 1u;
		extent.pieces = 1u << (patch->level - 1);
		extent.first_x = ((uint32_t)patch->x * 2 + quarter % 2) << (patch->level - 1);
		extent.first_z = ((uint32_t)patch->z * 2 + quarter / 2) << (patch->level - 1);
		extent.first_i = quarter % 2 * (WORLD_PIECE_CELLS / 2);
		extent.first_j = quarter / 2 * (WORLD_PIECE_CELLS / 2);
		extent.cells = WORLD_PIECE_CELLS / 2;
	}
	return extent;
}

// Each finest piece's level as the patches draw it, NOT_DRAWN where none does; false if two draw the same ground or
// a patch is none a selection can hold.
static bool map_levels(const WorldPatch *patches, uint32_t count,
	uint8_t levels[WORLD_FINEST_PIECES][WORLD_FINEST_PIECES], char *why, size_t why_bytes)
{
	memset(levels, NOT_DRAWN, (size_t)WORLD_FINEST_PIECES * WORLD_FINEST_PIECES);
	for (uint32_t n = 0; n < count; n++) {
		const WorldPatch *const patch = &patches[n];
		if (patch->level >= WORLD_LEVELS || patch->part >= WORLD_PARTS ||
			(patch->part != WORLD_PART_WHOLE && patch->level == 0)) {
			(void)snprintf(why, why_bytes, "patch %u is level %u part %u", (unsigned)n, (unsigned)patch->level,
				(unsigned)patch->part);
			return false;
		}
		const Extent extent = patch_extent(patch);
		for (uint32_t z = extent.first_z; z < extent.first_z + extent.pieces; z++) {
			for (uint32_t x = extent.first_x; x < extent.first_x + extent.pieces; x++) {
				if (x >= WORLD_FINEST_PIECES || z >= WORLD_FINEST_PIECES || levels[z][x] != NOT_DRAWN) {
					(void)snprintf(why, why_bytes,
						"the ground of finest piece %u, %u is drawn twice or lies off the map", (unsigned)x,
						(unsigned)z);
					return false;
				}
				levels[z][x] = patch->level;
			}
		}
	}
	return true;
}

// One corner on a patch's edge against the finest piece across that edge: a level apart at the most, the finer side
// fully slid and the coarser not at all.
static bool edge_agrees(const WorldPatch *patch, float slid, uint32_t across_level, uint32_t x, uint32_t z, char *why,
	size_t why_bytes)
{
	const uint32_t level = patch->level;
	if (across_level == NOT_DRAWN || across_level == level)
		return true;
	const bool coarser_across = across_level > level;
	const bool a_level_apart = coarser_across ? across_level == level + 1 : across_level + 1 == level;
	const bool settled = coarser_across ? slid >= 1.0f : slid <= 0.0f;
	if (a_level_apart && settled)
		return true;
	(void)snprintf(why, why_bytes, "at %u, %u level %u meets level %u having slid %.4f", (unsigned)x, (unsigned)z,
		(unsigned)level, (unsigned)across_level, (double)slid);
	return false;
}

bool world_check(const World *world, const WorldRanges *ranges, Vec3 eye, const WorldPatch *patches, uint32_t count,
	char *why, size_t why_bytes)
{
	static uint8_t levels[WORLD_FINEST_PIECES][WORLD_FINEST_PIECES];
	if (!map_levels(patches, count, levels, why, why_bytes))
		return false;
	for (uint32_t z = 0; z < WORLD_FINEST_PIECES; z++) {
		for (uint32_t x = 0; x < WORLD_FINEST_PIECES; x++) {
			if (levels[z][x] == NOT_DRAWN) {
				(void)snprintf(
					why, why_bytes, "the ground of finest piece %u, %u isn't drawn", (unsigned)x, (unsigned)z);
				return false;
			}
		}
	}
	const int32_t last = WORLD_FINEST_PIECES - 1;
	for (uint32_t n = 0; n < count; n++) {
		const WorldPatch *const patch = &patches[n];
		const Extent extent = patch_extent(patch);
		const uint32_t step = 1u << patch->level;
		const int32_t first_x = (int32_t)extent.first_x;
		const int32_t first_z = (int32_t)extent.first_z;
		const int32_t end_x = first_x + (int32_t)extent.pieces;
		const int32_t end_z = first_z + (int32_t)extent.pieces;
		for (uint32_t j = extent.first_j; j <= extent.first_j + extent.cells; j++) {
			for (uint32_t i = extent.first_i; i <= extent.first_i + extent.cells; i++) {
				const bool on_low_x = i == extent.first_i;
				const bool on_high_x = i == extent.first_i + extent.cells;
				const bool on_low_z = j == extent.first_j;
				const bool on_high_z = j == extent.first_j + extent.cells;
				if (!on_low_x && !on_high_x && !on_low_z && !on_high_z)
					continue;
				const uint32_t x = ((uint32_t)patch->x * WORLD_PIECE_CELLS + i) * step;
				const uint32_t z = ((uint32_t)patch->z * WORLD_PIECE_CELLS + j) * step;
				const Vec3 corner = vec3((float)x, sample(world->heights, x, z), (float)z);
				const float slid = world_slide(ranges, patch->level, vec3_length(vec3_sub(corner, eye)));
				// The finest pieces this corner touches to either side along an edge: the one before it and the one
				// after, which are the same piece when the corner isn't on a line between two.
				const int32_t along_x[2] = { x > 0 ? ((int32_t)x - 1) / WORLD_PIECE_CELLS : 0,
					(int32_t)x / WORLD_PIECE_CELLS };
				const int32_t along_z[2] = { z > 0 ? ((int32_t)z - 1) / WORLD_PIECE_CELLS : 0,
					(int32_t)z / WORLD_PIECE_CELLS };
				for (uint32_t k = 0; k < 2; k++) {
					const int32_t cx = along_x[k];
					const int32_t cz = along_z[k];
					// Only the pieces beside this patch: one that touches it at a corner alone shares no edge.
					const bool beside_x = cz >= first_z && cz < end_z;
					const bool beside_z = cx >= first_x && cx < end_x;
					if (on_low_x && first_x > 0 && beside_x &&
						!edge_agrees(patch, slid, levels[cz][first_x - 1], x, z, why, why_bytes))
						return false;
					if (on_high_x && end_x <= last && beside_x &&
						!edge_agrees(patch, slid, levels[cz][end_x], x, z, why, why_bytes))
						return false;
					if (on_low_z && first_z > 0 && beside_z &&
						!edge_agrees(patch, slid, levels[first_z - 1][cx], x, z, why, why_bytes))
						return false;
					if (on_high_z && end_z <= last && beside_z &&
						!edge_agrees(patch, slid, levels[end_z][cx], x, z, why, why_bytes))
						return false;
				}
			}
		}
	}
	return true;
}

bool world_check_culled(const World *world, const WorldRanges *ranges, Vec3 eye, const WorldFrustum *frustum,
	const WorldPatch *patches, uint32_t count, char *why, size_t why_bytes)
{
	static uint8_t drawn[WORLD_FINEST_PIECES][WORLD_FINEST_PIECES];
	static uint8_t whole[WORLD_FINEST_PIECES][WORLD_FINEST_PIECES];
	WorldPatch *const all = malloc((size_t)WORLD_PATCHES_MAX * sizeof(WorldPatch));
	if (!all) {
		(void)snprintf(why, why_bytes, "no memory for the whole selection");
		return false;
	}
	const uint32_t all_count = world_select(world, ranges, eye, NULL, all);
	const bool mapped =
		map_levels(all, all_count, whole, why, why_bytes) && map_levels(patches, count, drawn, why, why_bytes);
	free(all);
	if (!mapped)
		return false;
	for (uint32_t z = 0; z < WORLD_FINEST_PIECES; z++) {
		for (uint32_t x = 0; x < WORLD_FINEST_PIECES; x++) {
			if (drawn[z][x] == NOT_DRAWN) {
				const Box box = piece_box(world, 0, x, z);
				if (!box_outside(frustum, &box)) {
					(void)snprintf(
						why, why_bytes, "finest piece %u, %u is in view and isn't drawn", (unsigned)x, (unsigned)z);
					return false;
				}
			} else if (drawn[z][x] != whole[z][x]) {
				(void)snprintf(why, why_bytes, "finest piece %u, %u is drawn at level %u in view and %u without a view",
					(unsigned)x, (unsigned)z, (unsigned)drawn[z][x], (unsigned)whole[z][x]);
				return false;
			}
		}
	}
	return true;
}
