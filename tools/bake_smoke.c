// The pictures smoke is drawn with (src/smoke.h): sixteen small clouds, each worked out as a cloud is and not
// painted. A cloud here is a volume of smoke, thick in the middle of its billows and gone at their edges. Light is
// sent through it from each of six sides in turn, right, left, top, bottom, front and back, losing what the smoke
// in its way takes, and the cloud is then looked at from the front: for each pixel, how much of what is behind
// the cloud shows through it, and how bright the smoke seen there is under each of the six lights. The console
// has the sun's direction and mixes the six, so one picture is a cloud lit from wherever the sun is: bright on
// the sun's side, dark on the other, and glowing at its edges with the sun behind it.
//
// Two textures hold them, the clouds in rows: one with the light from the right, the top and the back in red,
// green and blue and what the cloud hides in alpha; one with the light from the left, the bottom and the front.
// The lights are kept as their square roots, as colours are, for the sake of the dark end.

#include "bake.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/smoke.h"

enum {
	// A cloud's picture, a side, and how many layers deep its volume is.
	CELL = 256,
	DEEP = 128,
	BLOBS = 7,
};

// How much light a length of thick smoke takes: through the cloud to the eye, and on the light's own way in, which
// is less, as light scattered aside in smoke mostly finds its way on.
static const float THICK = 4.2f;
static const float SHADE = 3.0f;
// How much larger a cloud is made than its balls of smoke say, to fill its picture: what a puff's square has of
// nothing in it costs the GPU as much as what it has of smoke, and puffs with room between them look like a string
// of balls and not like a cloud.
static const float FILL = 1.3f;
// The least of each light anywhere in a cloud: what has been scattered about it many times.
static const float FLOOR = 0.06f;

static float lattice3(int32_t x, int32_t y, int32_t z, uint32_t seed)
{
	uint32_t h = (uint32_t)x * 0x8da6b343u ^ (uint32_t)y * 0xd8163841u ^ (uint32_t)z * 0xcb1ab31fu ^ seed * 0x9e3779b9u;
	h ^= h >> 15;
	h *= 0x2c1b3c6du;
	h ^= h >> 12;
	h *= 0x297a2d39u;
	h ^= h >> 15;
	return (float)(h & 0xFFFFFFu) / 8388607.5f - 1.0f;
}

// Smooth noise in a volume, -1 to 1, a feature about 1 across.
static float noise3(float x, float y, float z, uint32_t seed)
{
	const float fx = floorf(x), fy = floorf(y), fz = floorf(z);
	const int32_t ix = (int32_t)fx, iy = (int32_t)fy, iz = (int32_t)fz;
	float tx = x - fx, ty = y - fy, tz = z - fz;
	tx = tx * tx * (3.0f - 2.0f * tx);
	ty = ty * ty * (3.0f - 2.0f * ty);
	tz = tz * tz * (3.0f - 2.0f * tz);
	float layer[2];
	for (int32_t k = 0; k < 2; k++) {
		const float a = lattice3(ix, iy, iz + k, seed);
		const float b = lattice3(ix + 1, iy, iz + k, seed);
		const float c = lattice3(ix, iy + 1, iz + k, seed);
		const float d = lattice3(ix + 1, iy + 1, iz + k, seed);
		layer[k] = (a + (b - a) * tx) + ((c + (d - c) * tx) - (a + (b - a) * tx)) * ty;
	}
	return layer[0] + (layer[1] - layer[0]) * tz;
}

// Noise of four sizes, each half the one before and half as strong: billows on billows.
static float billows(float x, float y, float z, uint32_t seed)
{
	float sum = 0.0f;
	float strength = 0.5f;
	for (uint32_t octave = 0; octave < 4; octave++) {
		sum += noise3(x, y, z, seed + octave * 131u) * strength;
		x *= 2.03f;
		y *= 2.03f;
		z *= 2.03f;
		strength *= 0.5f;
	}
	return sum / 0.9375f;
}

typedef struct {
	float x, y, z, r;
} Blob;

// How thick the smoke is at a place in a cloud's box, which runs from -1 to 1 each way: 0 to 1.
static float thickness(const Blob *blobs, float x, float y, float z, uint32_t seed)
{
	// The air's own turning bends a cloud's billows: a place is pushed about before it is asked what is there.
	const float sx = x / FILL, sy = y / FILL, sz = z / FILL;
	const float wx = sx + 0.16f * noise3(sx * 1.3f + 7.1f, sy * 1.3f, sz * 1.3f, seed + 901u);
	const float wy = sy + 0.16f * noise3(sx * 1.3f, sy * 1.3f + 3.7f, sz * 1.3f, seed + 902u);
	const float wz = sz + 0.16f * noise3(sx * 1.3f, sy * 1.3f, sz * 1.3f + 5.3f, seed + 903u);
	float shape = -1.0f;
	for (uint32_t b = 0; b < BLOBS; b++) {
		const float dx = wx - blobs[b].x, dy = wy - blobs[b].y, dz = wz - blobs[b].z;
		const float in = 1.0f - sqrtf(dx * dx + dy * dy + dz * dz) / blobs[b].r;
		shape = in > shape ? in : shape;
	}
	if (shape < -0.4f)
		return 0.0f;
	const float thick = (shape * 1.3f + billows(wx * 2.6f, wy * 2.6f, wz * 2.6f, seed) * 0.85f - 0.08f) * 2.0f;
	// Nothing at the box's sides, whatever the noise says: a picture's edge must be clear.
	const float side = fmaxf(fmaxf(fabsf(x), fabsf(y)), fabsf(z));
	const float edge = side > 0.97f ? 0.0f : side > 0.78f ? (0.97f - side) / 0.19f : 1.0f;
	return (thick < 0.0f ? 0.0f : thick > 1.0f ? 1.0f : thick) * edge;
}

static uint8_t byte_of(float value)
{
	const float rooted = sqrtf(value < 0.0f ? 0.0f : value > 1.0f ? 1.0f : value);
	return (uint8_t)(rooted * 255.0f + 0.5f);
}

void smoke_build(PackHeader *header)
{
	const uint32_t side = CELL * SMOKE_SHAPES_ACROSS;
	Picture first = picture_new(side, side);
	Picture second = picture_new(side, side);
	const size_t cells = (size_t)CELL * CELL * DEEP;
	float *const thick = need(cells * sizeof thick[0]);
	// The smoke from each side of the box up to and with each cell: along x, along y and along z.
	float *const along_x = need(cells * sizeof along_x[0]);
	float *const along_y = need(cells * sizeof along_y[0]);
	float *const along_z = need(cells * sizeof along_z[0]);
	const float step_xy = 2.0f / (float)CELL;
	const float step_z = 2.0f / (float)DEEP;
	float covered = 0.0f;
	for (uint32_t shape = 0; shape < SMOKE_SHAPES; shape++) {
		uint32_t seed = 4201u + shape * 7907u;
		// A cloud: one large ball of smoke about the middle and smaller ones budding from it.
		Blob blobs[BLOBS];
		blobs[0] = (Blob){ random_between(&seed, -0.08f, 0.08f), random_between(&seed, -0.08f, 0.08f),
			random_between(&seed, -0.08f, 0.08f), random_between(&seed, 0.5f, 0.56f) };
		for (uint32_t b = 1; b < BLOBS; b++) {
			const float round = random_between(&seed, -3.14159f, 3.14159f);
			const float up = random_between(&seed, -1.0f, 1.0f);
			const float level = sqrtf(1.0f - up * up);
			const float out = random_between(&seed, 0.26f, 0.44f);
			blobs[b] = (Blob){ cosf(round) * level * out, up * out, sinf(round) * level * out,
				random_between(&seed, 0.24f, 0.36f) };
		}
		const uint32_t noise_seed = seed;
		#pragma omp parallel for schedule(static)
		for (int32_t k = 0; k < DEEP; k++) {
			const float z = ((float)k + 0.5f) * step_z - 1.0f;
			for (uint32_t j = 0; j < CELL; j++) {
				const float y = ((float)j + 0.5f) * step_xy - 1.0f;
				for (uint32_t i = 0; i < CELL; i++)
					thick[((size_t)k * CELL + j) * CELL + i] = thickness(blobs, ((float)i + 0.5f) * step_xy - 1.0f, y, z, noise_seed);
			}
		}
		for (uint32_t k = 0; k < DEEP; k++) {
			for (uint32_t j = 0; j < CELL; j++) {
				for (uint32_t i = 0; i < CELL; i++) {
					const size_t at = ((size_t)k * CELL + j) * CELL + i;
					along_x[at] = thick[at] + (i ? along_x[at - 1] : 0.0f);
					along_y[at] = thick[at] + (j ? along_y[at - CELL] : 0.0f);
					along_z[at] = thick[at] + (k ? along_z[at - (size_t)CELL * CELL] : 0.0f);
				}
			}
		}
		// Looked at from the front, which is the box's far side along z: a row of the picture is a height in the box,
		// the top row the highest.
		const uint32_t cell_x = shape % SMOKE_SHAPES_ACROSS * CELL;
		const uint32_t cell_y = shape / SMOKE_SHAPES_ACROSS * CELL;
		#pragma omp parallel for schedule(static) reduction(+ : covered)
		for (int32_t py = 0; py < CELL; py++) {
			const uint32_t j = (uint32_t)(CELL - 1 - py);
			for (uint32_t px = 0; px < CELL; px++) {
				const uint32_t i = px;
				float through = 1.0f;
				// Right, top, back; left, bottom, front.
				float lit[6] = { 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f };
				for (uint32_t k = DEEP; k-- > 0;) {
					const size_t at = ((size_t)k * CELL + j) * CELL + i;
					if (thick[at] <= 0.0f)
						continue;
					const float stops = 1.0f - expf(-thick[at] * THICK * step_z);
					const float seen = through * stops;
					const float half = thick[at] * 0.5f;
					const size_t row_end = ((size_t)k * CELL + j) * CELL + (CELL - 1);
					const size_t column_end = ((size_t)k * CELL + (CELL - 1)) * CELL + i;
					const size_t pile_end = ((size_t)(DEEP - 1) * CELL + j) * CELL + i;
					const float in_way[6] = {
						(along_x[row_end] - along_x[at] + half) * step_xy,
						(along_y[column_end] - along_y[at] + half) * step_xy,
						(along_z[at] - half) * step_z,
						(along_x[at] - half) * step_xy,
						(along_y[at] - half) * step_xy,
						(along_z[pile_end] - along_z[at] + half) * step_z,
					};
					for (uint32_t l = 0; l < 6; l++)
						lit[l] += seen * (FLOOR + (1.0f - FLOOR) * expf(-in_way[l] * SHADE));
					through *= 1.0f - stops;
				}
				const float hides = 1.0f - through;
				covered += hides;
				uint8_t *const a = &first.rgba[((size_t)(cell_y + (uint32_t)py) * side + cell_x + px) * 4];
				uint8_t *const b = &second.rgba[((size_t)(cell_y + (uint32_t)py) * side + cell_x + px) * 4];
				for (uint32_t l = 0; l < 3; l++) {
					// Where there is next to no smoke its light is a middling one, so the picture's smaller levels and the
					// texels between take no dark edge from it.
					a[l] = byte_of(hides > 0.02f ? lit[l] / hides : 0.5f);
					b[l] = byte_of(hides > 0.02f ? lit[l + 3] / hides : 0.5f);
				}
				a[3] = (uint8_t)(hides * 255.0f + 0.5f);
				b[3] = 255;
			}
		}
	}
	free(thick);
	free(along_x);
	free(along_y);
	free(along_z);
	header->smoke_lit = texture_add(first, PACK_DXT5);
	header->smoke_lit_too = texture_add(second, PACK_DXT1);
	printf("bake: smoke is %u clouds of %u by %u, lit from six sides; a cloud hides %.0f%% of its picture\n",
		(unsigned)SMOKE_SHAPES, (unsigned)CELL, (unsigned)CELL,
		(double)(covered / (float)(SMOKE_SHAPES * CELL * CELL) * 100.0f));
}
