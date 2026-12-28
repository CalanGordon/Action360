// The map: the real block round 4111 Boulder Highway, Las Vegas, and a kilometre and more of what lies round it, made
// from the survey (bake_survey.c): the land from the laser scan's bare ground; the ground's colour from the
// photographs from the air, cleaned of what stands on it; every building OpenStreetMap outlines, raised to the shape
// the scan gives its roof; trees where the scan and the near infrared find them; the sky; and the border.
//
// Inside the border a building is made a cell at a time, its roof at the scan's height in each, with a wall wherever
// the roof steps or the outline ends, and then made regular: level roofs, edges on the building's own wall lines,
// windows and doors. Outside it, buildings are plain shapes gathered into a mesh a tile, there to make the map seem
// to go on.
//
// No name of a real business is written anywhere: what the map takes from the place is its streets and its shapes.

#include "bake.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/world.h"

SetMaterials set_materials;
float set_ground;

#define MIDDLE (WORLD_SIZE * 0.5f)
// The finer photograph and what the ground is made of cover a square this far each way from the middle.
#define NEAR_REACH 512.0f
// How far past the border buildings are made, and how far past it a building or a tree is still made in full.
#define RING 1250.0f
#define FULL_PAST 25.0f
#define TREES_PAST 70.0f
#define PI 3.14159265f

enum { NEAR_SIDE = 4096, FAR_SIDE = 4096, CELLS = 1024, MASKS = 2048, SKY_WIDE = 4096, SKY_HIGH = 1024 };

static const float PLAIN[3] = { 1.0f, 1.0f, 1.0f };
// A photograph from the air holds its own daylight: taken down by this, it stands for the colour of what it shows.
static const float PHOTO[3] = { 0.62f, 0.62f, 0.62f };
// What the land's heights are counted from, metres over the sea.
static float base;
static float (*land_at)(float x, float z);
static uint32_t roof_photo;
// The same for a roof near the middle of the map: the finer photograph, as it was taken.
static uint32_t roof_near;
static uint32_t roof_plain;
// Of the near square's metre cells: whether a building's outline holds it, and how high the highest thing in it
// stands over the ground.
static uint8_t *built;
static float *tops;

static float clamp01(float v)
{
	return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;
}

static float smooth(float low, float high, float v)
{
	const float t = clamp01((v - low) / (high - low));
	return t * t * (3.0f - 2.0f * t);
}

static float brightness(const float rgb[3])
{
	return 0.299f * rgb[0] + 0.587f * rgb[1] + 0.114f * rgb[2];
}

static uint32_t hash(uint32_t v)
{
	v ^= v >> 16;
	v *= 0x7FEB352Du;
	v ^= v >> 15;
	v *= 0x846CA68Bu;
	v ^= v >> 16;
	return v;
}

// The near square's cell of a place, or -1 outside it.
static int32_t cell_of(float x, float z)
{
	const float i = x - (MIDDLE - NEAR_REACH);
	const float j = z - (MIDDLE - NEAR_REACH);
	if (i < 0.0f || j < 0.0f || i >= (float)CELLS || j >= (float)CELLS)
		return -1;
	return (int32_t)j * CELLS + (int32_t)i;
}

// The land

void city_land(float *land)
{
	base = floorf(survey.ground_low) - 2.0f;
	if (survey.ground_high - base > 250.0f)
		fail("the ground rises %.0f m across the map, more than its heights can hold",
			(double)(survey.ground_high - base));
	for (uint32_t z = 0; z < WORLD_SAMPLES; z++)
		for (uint32_t x = 0; x < WORLD_SAMPLES; x++)
			land[(size_t)z * WORLD_SAMPLES + x] = survey_ground((float)x * WORLD_CELL, (float)z * WORLD_CELL) - base;
	printf("bake: the land is counted from %.0f m over the sea and rises to %.1f m over that\n", (double)base,
		(double)(survey.ground_high - base));
}

// The ground's pictures

// Whether the sun, a way and a height up the sky, is hidden from a metre cell by what stands near it.
static bool shaded(int32_t i, int32_t j, float dx, float dz, float rise)
{
	for (float t = 2.0f; t <= 70.0f; t += 2.0f) {
		const int32_t pi = i + (int32_t)lroundf(dx * t);
		const int32_t pj = j + (int32_t)lroundf(dz * t);
		if (pi < 0 || pj < 0 || pi >= CELLS || pj >= CELLS)
			return false;
		if (tops[(size_t)pj * CELLS + pi] > 0.3f + t * rise)
			return true;
	}
	return false;
}

typedef struct {
	float rgb[3];
	float weight;
} Filled;

static void ground_build(const char *assets, PackHeader *header)
{
	const float first = MIDDLE - NEAR_REACH;
	tops = need((size_t)CELLS * CELLS * sizeof tops[0]);
	float *const mask = need((size_t)MASKS * MASKS * sizeof mask[0]);
	float *const light = need((size_t)CELLS * CELLS * sizeof light[0]);
	// What stands over the ground, half a metre a cell, widened by a metre: trees, cars, walls, roofs.
	uint8_t *const raised = need((size_t)MASKS * MASKS);
	#pragma omp parallel for schedule(static)
	for (int32_t j = 0; j < MASKS; j++) {
		for (int32_t i = 0; i < MASKS; i++) {
			const float h = survey_top(first + ((float)i + 0.5f) * 0.5f, first + ((float)j + 0.5f) * 0.5f);
			raised[(size_t)j * MASKS + i] = h > 0.7f;
		}
	}
	for (int32_t j = 0; j < CELLS; j++) {
		for (int32_t i = 0; i < CELLS; i++) {
			const float x = first + (float)i + 0.5f;
			const float z = first + (float)j + 0.5f;
			float high = 0.0f;
			float sum = 0.0f;
			for (uint32_t k = 0; k < 4; k++) {
				const float sx = x + ((float)(k % 2) - 0.5f) * 0.5f;
				const float sz = z + ((float)(k / 2) - 0.5f) * 0.5f;
				const float h = survey_top(sx, sz);
				high = h > high ? h : high;
				float rgb[3];
				survey_colour(sx, sz, rgb);
				sum += brightness(rgb);
			}
			tops[(size_t)j * CELLS + i] = high;
			light[(size_t)j * CELLS + i] = sum * 0.25f;
		}
	}

	// Where the sun stood when the photograph was taken: the place in the sky from which the shadows of what the scan
	// found fall most on the photograph's dark ground.
	enum { TURNS = 60, RISES = 9 };
	static float scores[TURNS * RISES];
	#pragma omp parallel for schedule(dynamic, 4)
	for (int32_t n = 0; n < TURNS * RISES; n++) {
		const float turn = (float)(n % TURNS) * (2.0f * PI / (float)TURNS);
		const float up = (30.0f + (float)(n / TURNS) * 6.0f) * PI / 180.0f;
		const float dx = sinf(turn);
		const float dz = -cosf(turn);
		double count = 0.0, in_shade = 0.0, lit_sum = 0.0, both = 0.0, squares = 0.0;
		for (int32_t j = 2; j < CELLS; j += 4) {
			for (int32_t i = 2; i < CELLS; i += 4) {
				if (tops[(size_t)j * CELLS + i] > 0.5f)
					continue;
				const double shade = shaded(i, j, dx, dz, tanf(up)) ? 1.0 : 0.0;
				const double value = light[(size_t)j * CELLS + i];
				count += 1.0;
				in_shade += shade;
				lit_sum += value;
				both += shade * value;
				squares += value * value;
			}
		}
		const double share = in_shade / count;
		const double mean = lit_sum / count;
		const double spread = sqrt(share * (1.0 - share)) * sqrt(squares / count - mean * mean);
		scores[n] = spread > 1e-9 ? (float)(-(both / count - share * mean) / spread) : 0.0f;
	}
	uint32_t best = 0;
	for (uint32_t n = 1; n < TURNS * RISES; n++)
		best = scores[n] > scores[best] ? n : best;
	const float photo_turn = (float)(best % TURNS) * (2.0f * PI / (float)TURNS);
	const float photo_up = (30.0f + (float)(best / TURNS) * 6.0f) * PI / 180.0f;
	const bool sun_found = scores[best] > 0.12f;
	printf("bake: the photograph's sun stood %.0f degrees round from north and %.0f up (its shadows agree %.2f)%s\n",
		(double)(photo_turn * 180.0f / PI), (double)(photo_up * 180.0f / PI), (double)scores[best],
		sun_found ? "" : ": too little to trust, so its shadows stay");

	// What to take out of the photograph: what is raised, and the shadows.
	#pragma omp parallel for schedule(static)
	for (int32_t j = 0; j < MASKS; j++) {
		for (int32_t i = 0; i < MASKS; i++) {
			bool out = false;
			for (int32_t dj = -2; dj <= 2 && !out; dj++) {
				for (int32_t di = -2; di <= 2 && !out; di++) {
					const int32_t pi = i + di, pj = j + dj;
					out = pi >= 0 && pj >= 0 && pi < MASKS && pj < MASKS && raised[(size_t)pj * MASKS + pi];
				}
			}
			if (!out && sun_found) {
				for (int32_t dj = -1; dj <= 1 && !out; dj++) {
					for (int32_t di = -1; di <= 1 && !out; di++) {
						const int32_t ci = i / 2 + di, cj = j / 2 + dj;
						out = ci >= 0 && cj >= 0 && ci < CELLS && cj < CELLS &&
							shaded(ci, cj, sinf(photo_turn), -cosf(photo_turn), tanf(photo_up));
					}
				}
			}
			mask[(size_t)j * MASKS + i] = out ? 1.0f : 0.0f;
		}
	}
	free(raised);
	size_t taken = 0;
	for (size_t i = 0; i < (size_t)MASKS * MASKS; i++)
		taken += mask[i] > 0.5f;
	printf("bake: %.0f%% of the near photograph is things standing on the ground or their shadows, and is filled in "
		"from the ground round it\n", 100.0 * (double)taken / (double)((size_t)MASKS * MASKS));

	// Fill what was taken out from what is left: each level a quarter of the one before, holding the average of what
	// it has; then back down, each hole taking the coarser level's colour.
	enum { LEVELS = 13 };
	Filled *levels[LEVELS];
	for (uint32_t l = 0; l < LEVELS; l++)
		levels[l] = need((size_t)(NEAR_SIDE >> l) * (NEAR_SIDE >> l) * sizeof(Filled));
	const float photo_span = 2.0f * survey.photo_near_reach;
	#pragma omp parallel for schedule(static)
	for (int32_t j = 0; j < NEAR_SIDE; j++) {
		for (int32_t i = 0; i < NEAR_SIDE; i++) {
			const float x = first + ((float)i + 0.5f) * (2.0f * NEAR_REACH / (float)NEAR_SIDE);
			const float z = first + ((float)j + 0.5f) * (2.0f * NEAR_REACH / (float)NEAR_SIDE);
			float rgba[4];
			picture_sample(&survey.photo_near, 0.5f + (x - MIDDLE) / photo_span, 0.5f + (z - MIDDLE) / photo_span, rgba);
			// The mask a little soft, so a hole's edge has no line.
			float m = 0.0f;
			for (int32_t dj = -1; dj <= 1; dj++) {
				for (int32_t di = -1; di <= 1; di++) {
					int32_t pi = i / 2 + di, pj = j / 2 + dj;
					pi = pi < 0 ? 0 : pi >= MASKS ? MASKS - 1 : pi;
					pj = pj < 0 ? 0 : pj >= MASKS ? MASKS - 1 : pj;
					m += mask[(size_t)pj * MASKS + pi];
				}
			}
			Filled *const at = &levels[0][(size_t)j * NEAR_SIDE + i];
			at->weight = clamp01(1.0f - 3.0f * m / 9.0f);
			memcpy(at->rgb, rgba, sizeof at->rgb);
		}
	}
	free(mask);
	for (uint32_t l = 1; l < LEVELS; l++) {
		const int32_t side = NEAR_SIDE >> l;
		#pragma omp parallel for schedule(static)
		for (int32_t j = 0; j < side; j++) {
			for (int32_t i = 0; i < side; i++) {
				Filled sum = { { 0.0f, 0.0f, 0.0f }, 0.0f };
				for (uint32_t k = 0; k < 4; k++) {
					const Filled *const from = &levels[l - 1][(size_t)(j * 2 + k / 2) * (side * 2) + i * 2 + k % 2];
					for (uint32_t c = 0; c < 3; c++)
						sum.rgb[c] += from->rgb[c] * from->weight;
					sum.weight += from->weight;
				}
				if (sum.weight > 0.0f)
					for (uint32_t c = 0; c < 3; c++)
						sum.rgb[c] /= sum.weight;
				sum.weight = sum.weight > 1.0f ? 1.0f : sum.weight;
				levels[l][(size_t)j * side + i] = sum;
			}
		}
	}
	for (int32_t l = LEVELS - 2; l >= 0; l--) {
		const int32_t side = NEAR_SIDE >> l;
		const int32_t coarse = side / 2;
		#pragma omp parallel for schedule(static)
		for (int32_t j = 0; j < side; j++) {
			for (int32_t i = 0; i < side; i++) {
				Filled *const at = &levels[l][(size_t)j * side + i];
				if (at->weight >= 1.0f)
					continue;
				// The coarser level between its texels.
				const float u = ((float)i + 0.5f) * 0.5f - 0.5f;
				const float v = ((float)j + 0.5f) * 0.5f - 0.5f;
				int32_t i0 = (int32_t)floorf(u), j0 = (int32_t)floorf(v);
				const float tu = u - (float)i0, tv = v - (float)j0;
				float up[3] = { 0.0f, 0.0f, 0.0f };
				for (uint32_t k = 0; k < 4; k++) {
					int32_t pi = i0 + (int32_t)(k % 2), pj = j0 + (int32_t)(k / 2);
					pi = pi < 0 ? 0 : pi >= coarse ? coarse - 1 : pi;
					pj = pj < 0 ? 0 : pj >= coarse ? coarse - 1 : pj;
					const float w = (k % 2 ? tu : 1.0f - tu) * (k / 2 ? tv : 1.0f - tv);
					for (uint32_t c = 0; c < 3; c++)
						up[c] += levels[l + 1][(size_t)pj * coarse + pi].rgb[c] * w;
				}
				for (uint32_t c = 0; c < 3; c++)
					at->rgb[c] = at->rgb[c] * at->weight + up[c] * (1.0f - at->weight);
				at->weight = 1.0f;
			}
		}
	}
	// The cars. The photograph has those that stood there that day, and the scan another day's, so the scan can't
	// point them out. On the streets and where cars are parked, by OpenStreetMap, whatever stands out from the
	// middle colour of the ground for some metres round it is a car, its shadow or paint, and takes that colour.
	{
		enum { METRE_LEVEL = 2, WINDOW = 4 };
		uint8_t *const paved = need((size_t)CELLS * CELLS);
		for (uint32_t w = 0; w < survey.way_count; w++) {
			const Way *const way = &survey.ways[w];
			char kind[32];
			if (way->closed && way_is(way, "amenity", "parking")) {
				for (float z = floorf(way->low[1]) + 0.5f; z < way->high[1]; z += 1.0f) {
					for (float x = floorf(way->low[0]) + 0.5f; x < way->high[0]; x += 1.0f) {
						const int32_t cell = cell_of(x, z);
						if (cell >= 0 && way_holds(way, x, z))
							paved[cell] = 1;
					}
				}
				continue;
			}
			if (way->closed || !way_tag(way, "highway", kind, sizeof kind))
				continue;
			const float half = !strncmp(kind, "motorway", 8) || !strncmp(kind, "trunk", 5) || !strncmp(kind, "primary", 7) ? 8.0f :
				!strncmp(kind, "secondary", 9) || !strncmp(kind, "tertiary", 8) ? 6.5f :
				!strcmp(kind, "residential") || !strcmp(kind, "unclassified") ? 4.5f : !strcmp(kind, "service") ? 3.0f : 0.0f;
			if (half <= 0.0f)
				continue;
			for (uint32_t p = 0; p + 1 < way->count; p++) {
				const float *const a = survey.points[way->first + p];
				const float *const b = survey.points[way->first + p + 1];
				const float length = hypotf(b[0] - a[0], b[1] - a[1]);
				for (float t = 0.0f; t <= length; t += 1.0f) {
					const float x = a[0] + (b[0] - a[0]) * (length > 0.0f ? t / length : 0.0f);
					const float z = a[1] + (b[1] - a[1]) * (length > 0.0f ? t / length : 0.0f);
					for (float dz = -half; dz <= half; dz += 1.0f) {
						for (float dx = -half; dx <= half; dx += 1.0f) {
							const int32_t cell = dx * dx + dz * dz <= half * half ? cell_of(x + dx, z + dz) : -1;
							if (cell >= 0)
								paved[cell] = 1;
						}
					}
				}
			}
		}
		// The middle colour of the paved ground round each metre of it.
		const Filled *const metre = levels[METRE_LEVEL];
		float (*const back)[3] = need((size_t)CELLS * CELLS * sizeof back[0]);
		size_t paved_count = 0;
		#pragma omp parallel for schedule(dynamic, 16) reduction(+ : paved_count)
		for (int32_t j = 0; j < CELLS; j++) {
			for (int32_t i = 0; i < CELLS; i++) {
				const size_t k = (size_t)j * CELLS + i;
				memcpy(back[k], metre[k].rgb, sizeof back[k]);
				if (!paved[k])
					continue;
				paved_count++;
				float bright[(2 * WINDOW + 1) * (2 * WINDOW + 1)];
				uint32_t from[(2 * WINDOW + 1) * (2 * WINDOW + 1)];
				uint32_t count = 0;
				for (int32_t dj = -WINDOW; dj <= WINDOW; dj++) {
					for (int32_t di = -WINDOW; di <= WINDOW; di++) {
						const int32_t pi = i + di, pj = j + dj;
						if (pi < 0 || pj < 0 || pi >= CELLS || pj >= CELLS || !paved[(size_t)pj * CELLS + pi])
							continue;
						// Kept in order as they come.
						const float value = brightness(metre[(size_t)pj * CELLS + pi].rgb);
						uint32_t at = count++;
						while (at > 0 && bright[at - 1] > value) {
							bright[at] = bright[at - 1];
							from[at] = from[at - 1];
							at--;
						}
						bright[at] = value;
						from[at] = (uint32_t)((size_t)pj * CELLS + pi);
					}
				}
				memcpy(back[k], metre[from[count / 2]].rgb, sizeof back[k]);
			}
		}
		// How far each texel of the photograph stands out from that, and so how much of it goes.
		float *const goes = need((size_t)NEAR_SIDE * NEAR_SIDE * sizeof goes[0]);
		const int32_t per = NEAR_SIDE / CELLS;
		#pragma omp parallel for schedule(static)
		for (int32_t j = 0; j < NEAR_SIDE; j++) {
			for (int32_t i = 0; i < NEAR_SIDE; i++) {
				const size_t cell = (size_t)(j / per) * CELLS + (size_t)(i / per);
				if (!paved[cell])
					continue;
				const float *const rgb = levels[0][(size_t)j * NEAR_SIDE + i].rgb;
				float apart = 0.0f;
				for (uint32_t c = 0; c < 3; c++)
					apart = fmaxf(apart, fabsf(rgb[c] - back[cell][c]));
				goes[(size_t)j * NEAR_SIDE + i] = smooth(0.04f, 0.075f, apart);
			}
		}
		size_t gone = 0;
		#pragma omp parallel for schedule(static) reduction(+ : gone)
		for (int32_t j = 0; j < NEAR_SIDE; j++) {
			for (int32_t i = 0; i < NEAR_SIDE; i++) {
				// A car's edge is soft in the photograph, so what goes is widened by half a metre.
				float most = 0.0f;
				for (int32_t dj = -2; dj <= 2; dj++) {
					for (int32_t di = -2; di <= 2; di++) {
						const int32_t pi = i + di, pj = j + dj;
						if (pi >= 0 && pj >= 0 && pi < NEAR_SIDE && pj < NEAR_SIDE)
							most = fmaxf(most, goes[(size_t)pj * NEAR_SIDE + pi]);
					}
				}
				if (most <= 0.0f)
					continue;
				// The ground's colour there, between the four metres round the texel.
				const float u = ((float)i + 0.5f) / (float)per - 0.5f, v = ((float)j + 0.5f) / (float)per - 0.5f;
				const int32_t i0 = (int32_t)floorf(u), j0 = (int32_t)floorf(v);
				const float tu = u - (float)i0, tv = v - (float)j0;
				float ground[3] = { 0.0f, 0.0f, 0.0f };
				for (uint32_t q = 0; q < 4; q++) {
					int32_t pi = i0 + (int32_t)(q % 2), pj = j0 + (int32_t)(q / 2);
					pi = pi < 0 ? 0 : pi >= CELLS ? CELLS - 1 : pi;
					pj = pj < 0 ? 0 : pj >= CELLS ? CELLS - 1 : pj;
					const float weight = (q % 2 ? tu : 1.0f - tu) * (q / 2 ? tv : 1.0f - tv);
					for (uint32_t c = 0; c < 3; c++)
						ground[c] += back[(size_t)pj * CELLS + pi][c] * weight;
				}
				float *const rgb = levels[0][(size_t)j * NEAR_SIDE + i].rgb;
				for (uint32_t c = 0; c < 3; c++)
					rgb[c] += (ground[c] - rgb[c]) * most;
				gone += most > 0.5f;
			}
		}
		printf("bake: %.0f%% of the near photograph is street or car park, and %.1f%% of it stood out as cars and is "
			"painted over\n", 100.0 * (double)paved_count / (double)((size_t)CELLS * CELLS),
			100.0 * (double)gone / (double)((size_t)NEAR_SIDE * NEAR_SIDE));
		free(goes);
		free(back);
		free(paved);
		// The coarser levels again, from the photograph as it now is.
		for (uint32_t l = 1; l <= METRE_LEVEL; l++) {
			const int32_t side = NEAR_SIDE >> l;
			#pragma omp parallel for schedule(static)
			for (int32_t j = 0; j < side; j++) {
				for (int32_t i = 0; i < side; i++) {
					Filled *const at = &levels[l][(size_t)j * side + i];
					for (uint32_t c = 0; c < 3; c++) {
						at->rgb[c] = 0.0f;
						for (uint32_t q = 0; q < 4; q++)
							at->rgb[c] += levels[l - 1][(size_t)(j * 2 + q / 2) * (side * 2) + i * 2 + q % 2].rgb[c] * 0.25f;
					}
				}
			}
		}
	}
	Picture near = picture_new(NEAR_SIDE, NEAR_SIDE);
	for (size_t i = 0; i < (size_t)NEAR_SIDE * NEAR_SIDE; i++) {
		for (uint32_t c = 0; c < 3; c++)
			near.rgba[i * 4 + c] = (uint8_t)(clamp01(levels[0][i].rgb[c]) * 255.0f + 0.5f);
		near.rgba[i * 4 + 3] = 255;
	}
	// The cleaned ground a metre a cell, for telling what it is made of.
	float (*const clean)[3] = need((size_t)CELLS * CELLS * sizeof clean[0]);
	uint32_t metre_level = 0;
	while ((NEAR_SIDE >> metre_level) > CELLS)
		metre_level++;
	for (size_t i = 0; i < (size_t)CELLS * CELLS; i++)
		memcpy(clean[i], levels[metre_level][i].rgb, sizeof clean[0]);
	for (uint32_t l = 0; l < LEVELS; l++)
		free(levels[l]);

	// How bright the streets' tarmac is in this photograph, by OpenStreetMap's streets.
	double road_sum = 0.0, road_squares = 0.0, road_count = 0.0;
	for (uint32_t w = 0; w < survey.way_count; w++) {
		const Way *const way = &survey.ways[w];
		char kind[32];
		if (way->closed || !way_tag(way, "highway", kind, sizeof kind) || !strcmp(kind, "footway") ||
			!strcmp(kind, "path") || !strcmp(kind, "service"))
			continue;
		for (uint32_t p = 0; p + 1 < way->count; p++) {
			const float *const a = survey.points[way->first + p];
			const float *const b = survey.points[way->first + p + 1];
			const float length = hypotf(b[0] - a[0], b[1] - a[1]);
			for (float t = 0.0f; t < length; t += 3.0f) {
				const int32_t cell = cell_of(a[0] + (b[0] - a[0]) * t / length, a[1] + (b[1] - a[1]) * t / length);
				if (cell < 0)
					continue;
				const double value = brightness(clean[cell]);
				road_sum += value;
				road_squares += value * value;
				road_count += 1.0;
			}
		}
	}
	const float tarmac = road_count > 100.0 ? (float)(road_sum / road_count) : 0.38f;
	float tarmac_spread = road_count > 100.0 ?
		(float)sqrt(fmax(road_squares / road_count - (road_sum / road_count) * (road_sum / road_count), 0.0)) : 0.05f;
	tarmac_spread = tarmac_spread < 0.03f ? 0.03f : tarmac_spread > 0.09f ? 0.09f : tarmac_spread;
	printf("bake: the streets' tarmac is %.2f bright in the photograph, give or take %.2f\n", (double)tarmac,
		(double)tarmac_spread);

	// What the ground is made of: concrete in red, sand in green, gravel in blue, the rest tarmac; and how much of
	// the sky it sees past what stands round it.
	Picture kinds = picture_new(CELLS, CELLS);
	#pragma omp parallel for schedule(static)
	for (int32_t j = 0; j < CELLS; j++) {
		for (int32_t i = 0; i < CELLS; i++) {
			const float *const rgb = clean[(size_t)j * CELLS + i];
			const float bright = brightness(rgb);
			const float warm = rgb[0] - rgb[2];
			const float sand = smooth(0.05f, 0.11f, warm) * smooth(tarmac - tarmac_spread, tarmac + tarmac_spread, bright);
			const float concrete = (1.0f - sand) * smooth(tarmac + 2.0f * tarmac_spread, tarmac + 3.5f * tarmac_spread, bright);
			const float gravel = (1.0f - sand - concrete) * smooth(0.02f, 0.05f, warm) * 0.8f;
			float seen = 0.0f;
			for (uint32_t d = 0; d < 8; d++) {
				const float dx = cosf((float)d * PI / 4.0f), dz = sinf((float)d * PI / 4.0f);
				float steepest = 0.0f;
				for (float reach = 1.5f; reach <= 12.0f; reach *= 2.0f) {
					const int32_t pi = i + (int32_t)lroundf(dx * reach), pj = j + (int32_t)lroundf(dz * reach);
					if (pi < 0 || pj < 0 || pi >= CELLS || pj >= CELLS)
						continue;
					const float slope = (tops[(size_t)pj * CELLS + pi] - 0.2f) / reach;
					steepest = slope > steepest ? slope : steepest;
				}
				seen += 1.0f - steepest / sqrtf(1.0f + steepest * steepest);
			}
			uint8_t *const out = kinds.rgba + ((size_t)j * CELLS + i) * 4;
			out[0] = (uint8_t)(clamp01(concrete) * 255.0f + 0.5f);
			out[1] = (uint8_t)(clamp01(sand) * 255.0f + 0.5f);
			out[2] = (uint8_t)(clamp01(gravel) * 255.0f + 0.5f);
			out[3] = (uint8_t)(clamp01(seen / 8.0f) * 255.0f + 0.5f);
		}
	}
	free(clean);
	free(light);

	// The photograph of all the world, as it is.
	Picture far = picture_new(FAR_SIDE, FAR_SIDE);
	#pragma omp parallel for schedule(static)
	for (int32_t j = 0; j < FAR_SIDE; j++) {
		for (int32_t i = 0; i < FAR_SIDE; i++) {
			float rgba[4];
			picture_sample(&survey.photo_far, ((float)i + 0.5f) / (float)FAR_SIDE, ((float)j + 0.5f) / (float)FAR_SIDE,
				rgba);
			for (uint32_t c = 0; c < 3; c++)
				far.rgba[((size_t)j * FAR_SIDE + i) * 4 + c] = (uint8_t)(clamp01(rgba[c]) * 255.0f + 0.5f);
			far.rgba[((size_t)j * FAR_SIDE + i) * 4 + 3] = 255;
		}
	}

	// The four kinds' fine grain, from photographs of each: how much brighter or darker than its own average.
	static const char *const grains[4] = { "asphalt_02", "brushed_concrete", "gravelly_sand", "gravel_floor_02" };
	Picture grain = picture_new(1024, 1024);
	for (uint32_t g = 0; g < 4; g++) {
		char path[1024];
		snprintf(path, sizeof path, "%s/textures/%s/Diffuse.jpg", assets, grains[g]);
		Picture from = picture_load(path);
		double sum = 0.0;
		for (size_t i = 0; i < (size_t)from.width * from.height; i++)
			sum += 0.299 * from.rgba[i * 4] + 0.587 * from.rgba[i * 4 + 1] + 0.114 * from.rgba[i * 4 + 2];
		const float mean = (float)(sum / (double)((size_t)from.width * from.height)) / 255.0f;
		for (uint32_t j = 0; j < 1024; j++) {
			for (uint32_t i = 0; i < 1024; i++) {
				float rgba[4];
				picture_sample(&from, ((float)i + 0.5f) / 1024.0f, ((float)j + 0.5f) / 1024.0f, rgba);
				grain.rgba[((size_t)j * 1024 + i) * 4 + g] = (uint8_t)(clamp01(0.5f * brightness(rgba) / mean) * 255.0f + 0.5f);
			}
		}
		picture_free(&from);
	}

	header->ground_far = texture_add(far, PACK_DXT1);
	header->ground_near = texture_add(near, PACK_DXT1);
	header->ground_kinds = texture_add(kinds, PACK_DXT5);
	header->ground_grain = texture_add(grain, PACK_ARGB8);
	header->ground_lean = materials[set_materials.asphalt].record.normals;
	header->ground_near_first = first;
	header->ground_near_side = 2.0f * NEAR_REACH;
	header->ground_grain_metres = 3.0f;
	roof_photo = material_add("roof_photo", header->ground_far, PACK_NONE, PACK_FLAT, 0.03f, 8.0f, 0.0f, 1.0f);
	// The finer photograph as it was taken, for the roofs it shows: half a metre a texel, which is all it holds.
	Picture roofs = picture_new(2048, 2048);
	#pragma omp parallel for schedule(static)
	for (int32_t j = 0; j < 2048; j++) {
		for (int32_t i = 0; i < 2048; i++) {
			const float x = first + ((float)i + 0.5f) * (2.0f * NEAR_REACH / 2048.0f);
			const float z = first + ((float)j + 0.5f) * (2.0f * NEAR_REACH / 2048.0f);
			float rgba[4];
			picture_sample(&survey.photo_near, 0.5f + (x - MIDDLE) / photo_span, 0.5f + (z - MIDDLE) / photo_span, rgba);
			for (uint32_t c = 0; c < 3; c++)
				roofs.rgba[((size_t)j * 2048 + i) * 4 + c] = (uint8_t)(clamp01(rgba[c]) * 255.0f + 0.5f);
			roofs.rgba[((size_t)j * 2048 + i) * 4 + 3] = 255;
		}
	}
	roof_near = material_add("roof_near", texture_add(roofs, PACK_DXT1), PACK_NONE, PACK_FLAT, 0.03f, 8.0f, 0.0f, 1.0f);
}

// The sky

// The game's sun, which the sky's own decides: how high it stands is the photograph's of the sky, and the way to it is
// the south-east's of a morning.
static Vec3 sun;
// What a cell of the survey's grids holds where it has nothing (tools/bake_survey.c).
static const float NOTHING = -9999.0f;

// The land far round, metres over the sea, between its cells; NOTHING where the survey has none.
static float hills_smooth(const Grid *grid, float x, float z)
{
	if (!grid->values)
		return NOTHING;
	const float u = (x - grid->first) / grid->cell - 0.5f;
	const float v = (z - grid->first) / grid->cell - 0.5f;
	if (u < 0.0f || v < 0.0f || u >= (float)(grid->side - 1) || v >= (float)(grid->side - 1))
		return NOTHING;
	const uint32_t i = (uint32_t)u, j = (uint32_t)v;
	const float *const at = grid->values + (size_t)j * grid->side + i;
	const float a = at[0], b = at[1], c = at[grid->side], d = at[grid->side + 1];
	if (a == NOTHING || b == NOTHING || c == NOTHING || d == NOTHING)
		return NOTHING;
	const float tu = u - (float)i, tv = v - (float)j;
	return (a + (b - a) * tu) * (1.0f - tv) + (c + (d - c) * tu) * tv;
}

static float hills_at(float x, float z)
{
	const float near = hills_smooth(&survey.hills_near, x, z);
	return near != NOTHING ? near : hills_smooth(&survey.hills_far, x, z);
}

// The mountains round the valley, painted into the sky's picture as they stand from the map's middle: the real land,
// from the survey's heights, lit by the game's sun and paled by the air between, the more the further off. They are
// kilometres away and the map a few hundred metres across, so they look the same from anywhere on it.
static void mountains_paint(Picture *sky, float under, const float horizon[3])
{
	if (!survey.hills_near.values && !survey.hills_far.values) {
		printf("bake: the survey has no heights of the land far round, so the sky has no mountains\n");
		return;
	}
	static const float SUN_LIGHT[3] = { 3.0f, 2.75f, 2.4f };
	static const float SKY_LIGHT[3] = { 0.50f, 0.63f, 0.86f };
	// Ground as the desert has it, as light: its fans of gravel, its bare rock, and the dark of trees high up.
	static const float FAN[3] = { 0.33f, 0.27f, 0.21f };
	static const float ROCK[3] = { 0.22f, 0.17f, 0.13f };
	static const float WOODS[3] = { 0.09f, 0.11f, 0.08f };
	// How far the air lets a colour through before it has lost all but a third of itself, metres.
	const float clear = 42000.0f;
	const float first = 1500.0f, last = 78000.0f;
	const float eye = survey_ground(MIDDLE, MIDDLE) + 2.0f;
	const float rows = (float)sky->height;
	// The row of the sky's picture an angle up from level falls in, as a number between rows.
	#define ROW_OF(angle) ((1.0f - (angle) / (PI / 2.0f)) / (1.0f + under) * rows)
	float highest = -1.0f, highest_turn = 0.0f;
	#pragma omp parallel for schedule(dynamic, 16)
	for (int32_t i = 0; i < (int32_t)sky->width; i++) {
		const float turn = ((float)i + 0.5f) / (float)sky->width * 2.0f * PI;
		const float dx = sinf(turn), dz = -cosf(turn);
		// The air's own colour this way, as light: the sky a little over the skyline.
		float air[3];
		const uint8_t *const over = sky->rgba + ((size_t)ROW_OF(7.0f * PI / 180.0f) * sky->width + (size_t)i) * 4;
		for (uint32_t c = 0; c < 3; c++) {
			const float shown = fminf((float)over[c] / 255.0f, 0.97f);
			air[c] = shown * shown / (0.9775f - 0.85f * shown * shown);
		}
		float *const covered = need((size_t)sky->height * sizeof(float));
		float (*const sum)[3] = need((size_t)sky->height * sizeof sum[0]);
		float filled = -under * (PI / 2.0f);
		float top = -1.0f;
		for (float d = first; d < last; d += fmaxf(12.0f, d * 0.004f)) {
			const float x = MIDDLE + dx * d, z = MIDDLE + dz * d;
			const float h = hills_at(x, z);
			if (h == NOTHING)
				continue;
			// The world is round: what is far stands lower, less a little that the air bends light back by.
			const float angle = atan2f(h - d * d / (2.0f * 6371000.0f) * 0.87f - eye, d);
			if (angle <= filled)
				continue;
			const float e = d < 16000.0f ? 30.0f : 110.0f;
			const float east = hills_at(x + e, z), west = hills_at(x - e, z);
			const float south = hills_at(x, z + e), north = hills_at(x, z - e);
			Vec3 normal = vec3(0.0f, 1.0f, 0.0f);
			if (east != NOTHING && west != NOTHING && south != NOTHING && north != NOTHING)
				normal = vec3_normalize(vec3(-(east - west) / (2.0f * e), 1.0f, -(south - north) / (2.0f * e)));
			const float lit = fmaxf(vec3_dot(normal, sun), 0.0f);
			const float steep = smooth(0.03f, 0.30f, 1.0f - normal.y);
			const float woods = smooth(2000.0f, 2700.0f, h) * 0.8f;
			const float thin = expf(-d / clear);
			float colour[3];
			for (uint32_t c = 0; c < 3; c++) {
				float ground = FAN[c] + (ROCK[c] - FAN[c]) * steep;
				ground += (WOODS[c] - ground) * woods;
				const float light = ground * (SUN_LIGHT[c] * lit + SKY_LIGHT[c] * (0.55f + 0.45f * normal.y));
				const float seen = air[c] + (light - air[c]) * thin;
				colour[c] = sqrtf(seen * 0.9775f / (1.0f + seen * 0.85f));
				// At the horizon and under it the land is the colour the far ground goes into, so the map's own edge
				// has nothing to stand against.
				colour[c] += (horizon[c] - colour[c]) * (1.0f - smooth(0.0f, 0.007f, angle));
			}
			// The rows between what was already covered and this place's own height in the sky.
			const float from = ROW_OF(angle), to = ROW_OF(filled);
			for (int32_t j = (int32_t)floorf(from); j <= (int32_t)floorf(to) && j < (int32_t)sky->height; j++) {
				if (j < 0)
					continue;
				const float share = fminf(to, (float)j + 1.0f) - fmaxf(from, (float)j);
				if (share <= 0.0f)
					continue;
				covered[j] += share;
				for (uint32_t c = 0; c < 3; c++)
					sum[j][c] += colour[c] * share;
			}
			filled = angle;
			top = d >= 2500.0f ? angle : top;
		}
		for (uint32_t j = 0; j < sky->height; j++) {
			if (covered[j] <= 0.0f)
				continue;
			const float share = fminf(covered[j], 1.0f);
			uint8_t *const out = sky->rgba + ((size_t)j * sky->width + (size_t)i) * 4;
			for (uint32_t c = 0; c < 3; c++)
				out[c] = (uint8_t)(clamp01((float)out[c] / 255.0f * (1.0f - share) + sum[j][c] / covered[j] * share) * 255.0f + 0.5f);
		}
		free(covered);
		free(sum);
		#pragma omp critical
		if (top > highest) {
			highest = top;
			highest_turn = turn;
		}
	}
	#undef ROW_OF
	printf("bake: the mountains stand highest on the skyline %.1f degrees up, %.0f degrees round from north\n",
		(double)(highest * 180.0f / PI), (double)(highest_turn * 180.0f / PI));
}

static void sky_build(const char *assets, PackHeader *header)
{
	char path[1024];
	snprintf(path, sizeof path, "%s/skies/kloofendal_48d_partly_cloudy_puresky/sky.jpg", assets);
	Picture whole = picture_load(path);
	// The sun is the brightest patch of the upper half.
	const uint32_t patch = whole.width / 256;
	double brightest = -1.0;
	uint32_t sun_i = 0, sun_j = 0;
	for (uint32_t j = 0; j + patch <= whole.height / 2; j += patch) {
		for (uint32_t i = 0; i + patch <= whole.width; i += patch) {
			double sum = 0.0;
			for (uint32_t y = 0; y < patch; y++)
				for (uint32_t x = 0; x < patch; x++) {
					const uint8_t *const at = whole.rgba + ((size_t)(j + y) * whole.width + i + x) * 4;
					sum += at[0] + at[1] + at[2];
				}
			if (sum > brightest) {
				brightest = sum;
				sun_i = i + patch / 2;
				sun_j = j + patch / 2;
			}
		}
	}
	const float sky_turn = ((float)sun_i + 0.5f) / (float)whole.width * 2.0f * PI;
	float sun_up = (0.5f - ((float)sun_j + 0.5f) / (float)whole.height) * PI;
	sun_up = sun_up < 0.35f ? 0.35f : sun_up > 1.1f ? 1.1f : sun_up;
	const float sun_turn = 118.0f * PI / 180.0f;
	sun = vec3(sinf(sun_turn) * cosf(sun_up), sinf(sun_up), -cosf(sun_turn) * cosf(sun_up));
	printf("bake: the sky's sun stands %.0f degrees up; the game's is put %.0f round from north\n",
		(double)(sun_up * 180.0f / PI), (double)(sun_turn * 180.0f / PI));

	const float under = 0.125f;
	Picture sky = picture_new(SKY_WIDE, SKY_HIGH);
	#pragma omp parallel for schedule(static)
	for (int32_t j = 0; j < SKY_HIGH; j++) {
		// From straight up at the top row to a little under the horizon at the bottom.
		const float up = (1.0f - ((float)j + 0.5f) / (float)SKY_HIGH * (1.0f + under)) * (PI / 2.0f);
		for (int32_t i = 0; i < SKY_WIDE; i++) {
			const float turn = ((float)i + 0.5f) / (float)SKY_WIDE * 2.0f * PI;
			const float u = (turn - sun_turn + sky_turn) / (2.0f * PI);
			float rgba[4];
			// Under the horizon the sky's own haze goes on, a little darker: the land hides nearly all of it.
			const float seen_up = up > 0.004f ? up : 0.004f;
			picture_sample(&whole, u - floorf(u), 0.5f - seen_up / PI, rgba);
			const float dim = up < 0.0f ? 1.0f + up * 1.2f : 1.0f;
			uint8_t *const out = sky.rgba + ((size_t)j * SKY_WIDE + i) * 4;
			for (uint32_t c = 0; c < 3; c++)
				out[c] = (uint8_t)(clamp01(rgba[c] * dim) * 255.0f + 0.5f);
			out[3] = 255;
		}
	}
	// The sky at the horizon, all the way round: what the far ground fades into.
	double horizon[3] = { 0.0, 0.0, 0.0 };
	const int32_t level_row = (int32_t)((float)SKY_HIGH / (1.0f + under)) - 4;
	for (int32_t j = level_row - 6; j < level_row; j++)
		for (int32_t i = 0; i < SKY_WIDE; i++)
			for (uint32_t c = 0; c < 3; c++)
				horizon[c] += sky.rgba[((size_t)j * SKY_WIDE + i) * 4 + c];
	for (uint32_t c = 0; c < 3; c++)
		header->sky_horizon[c] = (float)(horizon[c] / (6.0 * SKY_WIDE * 255.0));
	printf("bake: the sky at the horizon is %.2f, %.2f, %.2f\n", (double)header->sky_horizon[0],
		(double)header->sky_horizon[1], (double)header->sky_horizon[2]);
	picture_free(&whole);
	mountains_paint(&sky, under, header->sky_horizon);
	header->sky = texture_add(sky, PACK_DXT1);
	header->sky_under = under;
	// The desert's air is clear: what stands at the far edge of the map is still half there.
	header->haze_per_metre = 1.0f / 2400.0f;
}

Vec3 city_sun(void)
{
	return sun;
}

// Buildings

// An outline with axes of its own: u along its length, v across it.
typedef struct {
	// OpenStreetMap's outline of it, or NULL for a building the scan alone found, which the town's cells hold by its
	// label.
	const Way *way;
	uint32_t label;
	int64_t id;
	float mx, mz;
	float area;
	float ax, az;
	float lo_u, hi_u, lo_v, hi_v;
	// How high it stands: what nine tenths of it is under, and the middle of what is over half of that.
	float tall;
	float roof;
	// How far inside the border its middle is, less than 0 outside.
	float edge;
	// Its outline's share of the box round it.
	float fill;
	// A place cars are parked in, floor over floor.
	bool parking;
} Lot;

static void lot_world(const Lot *lot, float u, float v, float *x, float *z)
{
	*x = u * lot->ax - v * lot->az;
	*z = u * lot->az + v * lot->ax;
}

static int by_height(const void *a, const void *b)
{
	const float fa = *(const float *)a, fb = *(const float *)b;
	return fa < fb ? -1 : fa > fb;
}

// A cell of a building: which roof of it the cell is part of, and how high.
typedef struct {
	uint32_t root;
	float high;
} Held;

static int by_roof(const void *a, const void *b)
{
	const Held *const ha = a, *const hb = b;
	if (ha->root != hb->root)
		return ha->root < hb->root ? -1 : 1;
	return ha->high < hb->high ? -1 : ha->high > hb->high;
}

static bool lot_measure(const Way *way, Lot *lot)
{
	const float (*const ring)[2] = (const float (*)[2])(survey.points + way->first);
	double c4 = 0.0, s4 = 0.0;
	for (uint32_t i = 0; i < way->count; i++) {
		const float *const a = ring[i];
		const float *const b = ring[(i + 1) % way->count];
		const float length = hypotf(b[0] - a[0], b[1] - a[1]);
		const float angle = atan2f(b[1] - a[1], b[0] - a[0]);
		c4 += length * cosf(4.0f * angle);
		s4 += length * sinf(4.0f * angle);
	}
	float turn = atan2f((float)s4, (float)c4) / 4.0f;
	for (uint32_t pass = 0; pass < 2; pass++) {
		lot->ax = cosf(turn);
		lot->az = sinf(turn);
		lot->lo_u = lot->lo_v = 1e30f;
		lot->hi_u = lot->hi_v = -1e30f;
		for (uint32_t i = 0; i < way->count; i++) {
			const float u = ring[i][0] * lot->ax + ring[i][1] * lot->az;
			const float v = -ring[i][0] * lot->az + ring[i][1] * lot->ax;
			lot->lo_u = fminf(lot->lo_u, u);
			lot->hi_u = fmaxf(lot->hi_u, u);
			lot->lo_v = fminf(lot->lo_v, v);
			lot->hi_v = fmaxf(lot->hi_v, v);
		}
		if (lot->hi_u - lot->lo_u >= lot->hi_v - lot->lo_v)
			break;
		turn += PI / 2.0f;
	}
	const float box = (lot->hi_u - lot->lo_u) * (lot->hi_v - lot->lo_v);
	if (box < 4.0f)
		return false;
	lot->way = way;
	lot->label = 0;
	lot->id = way->id;
	lot->mx = way->middle[0];
	lot->mz = way->middle[1];
	lot->area = fabsf(way->area);
	lot->fill = lot->area / box;
	lot->edge = survey_border_distance(way->middle[0], way->middle[1]);
	float step = sqrtf(box) / 14.0f;
	step = step < 0.5f ? 0.5f : step > 3.0f ? 3.0f : step;
	static float heights[4096];
	uint32_t count = 0;
	for (float v = lot->lo_v + step * 0.5f; v < lot->hi_v; v += step) {
		for (float u = lot->lo_u + step * 0.5f; u < lot->hi_u; u += step) {
			float x, z;
			lot_world(lot, u, v, &x, &z);
			if (count < 4096 && way_holds(way, x, z))
				heights[count++] = survey_top(x, z);
		}
	}
	if (!count)
		return false;
	qsort(heights, count, sizeof heights[0], by_height);
	lot->tall = heights[(uint32_t)((float)(count - 1) * 0.9f)];
	uint32_t from = 0;
	while (from < count && heights[from] < lot->tall * 0.5f)
		from++;
	lot->roof = heights[from + (count - from) / 2 < count ? from + (count - from) / 2 : count - 1];
	return true;
}

// Stucco as the desert paints it.
static const float STUCCO[][3] = {
	{ 0.93f, 0.88f, 0.78f }, { 0.89f, 0.82f, 0.70f }, { 0.85f, 0.76f, 0.64f }, { 0.92f, 0.90f, 0.86f },
	{ 0.83f, 0.72f, 0.62f }, { 0.88f, 0.80f, 0.74f }, { 0.78f, 0.74f, 0.68f }, { 0.90f, 0.84f, 0.72f },
	{ 0.86f, 0.70f, 0.58f }, { 0.80f, 0.78f, 0.74f },
};
static const float TRIM[3] = { 0.95f, 0.93f, 0.88f };
static const float SALMON[3] = { 0.86f, 0.62f, 0.50f };
static const float CREAM[3] = { 0.94f, 0.90f, 0.80f };
static const float BRICK[3] = { 0.62f, 0.30f, 0.24f };
static const float DECK[3] = { 0.70f, 0.69f, 0.66f };

// A roof's corner: its picture is the photograph from the air, laid from straight above.
static uint32_t roof_corner(Part *part, Vec3 at, Vec3 normal, bool near)
{
	const Vertex vertex = {
		.p = { at.x, at.y, at.z },
		.n = { normal.x, normal.y, normal.z },
		.t = { 1.0f, 0.0f, 0.0f, 1.0f },
		.uv = { near ? (at.x - (MIDDLE - NEAR_REACH)) / (2.0f * NEAR_REACH) : at.x / WORLD_SIZE,
			near ? (at.z - (MIDDLE - NEAR_REACH)) / (2.0f * NEAR_REACH) : at.z / WORLD_SIZE },
		.marks = { 255, 0, 0, 0 },
	};
	return part_vertex(part, &vertex);
}

// A piece of roof, whichever way round its corners come: its front is up.
static void roof_triangle(Mesh *mesh, uint32_t material, const float tint[3], Vec3 a, Vec3 b, Vec3 c)
{
	Vec3 normal = vec3_cross(vec3_sub(b, a), vec3_sub(c, a));
	if (vec3_length(normal) < 1e-5f)
		return;
	if (normal.y < 0.0f) {
		const Vec3 kept = b;
		b = c;
		c = kept;
		normal = vec3_scale(normal, -1.0f);
	}
	normal = vec3_normalize(normal);
	Part *const part = mesh_part(mesh, material, tint);
	const bool near = material == roof_near;
	const uint32_t ia = roof_corner(part, a, normal, near);
	const uint32_t ib = roof_corner(part, b, normal, near);
	const uint32_t ic = roof_corner(part, c, normal, near);
	part_triangle(part, ia, ib, ic);
}

// A building that comes apart (src/wreck.h) is made in pieces. Its walls: a bay wide and a band high, a band being a
// storey. Its roofs and floors: slabs, a block of cells each. Behind them is its inside, which shows once a piece
// is gone: the walls' backs, the floors, and the underside of the roof.
#define BAND 3.0f
enum { BANDS = 28 };

// A column of wall: the pieces of one bay, a band over another. key says which bay of which line of the cells.
typedef struct {
	uint32_t key;
	uint32_t pieces[BANDS];
	// The slab its lowest piece stands on, where that isn't the ground: a step between two roofs.
	uint32_t rests;
} Column;

// While on, wall_quad cuts what it makes into bands, each band's share going to the column's piece for that band.
static struct {
	bool on;
	Column *column;
	// The height the bands are counted from: the ground at the building's middle.
	float ground;
	Vec3 out;
} banding;

static uint32_t band_of(float y)
{
	const float n = floorf((y - banding.ground) / BAND);
	return n < 0.0f ? 0 : n > (float)(BANDS - 1) ? BANDS - 1 : (uint32_t)n;
}

// What of a face lies at or over a height, or at or under it: its corners into out, which has room for one more
// than the face has. Returns how many.
static uint32_t clip_height(const Vec3 *in, uint32_t count, float height, bool over, Vec3 *out)
{
	uint32_t made = 0;
	for (uint32_t i = 0; i < count; i++) {
		const Vec3 p = in[i], q = in[(i + 1) % count];
		const float dp = over ? p.y - height : height - p.y;
		const float dq = over ? q.y - height : height - q.y;
		if (dp >= 0.0f)
			out[made++] = p;
		if ((dp > 0.0f && dq < 0.0f) || (dp < 0.0f && dq > 0.0f)) {
			const float t = dp / (dp - dq);
			out[made++] = vec3(p.x + (q.x - p.x) * t, height, p.z + (q.z - p.z) * t);
		}
	}
	return made;
}

static Column *column_find(Column *columns, uint32_t count, uint32_t key)
{
	for (uint32_t i = 0; i < count; i++)
		if (columns[i].key == key)
			return &columns[i];
	return NULL;
}

// The column of a key, made if there is none. The columns may move: a pointer to one holds until the next is made.
static Column *column_of(Column **columns, uint32_t *count, uint32_t key)
{
	Column *found = column_find(*columns, *count, key);
	if (found)
		return found;
	*columns = regrow(*columns, (*count + 1) * sizeof (*columns)[0]);
	found = &(*columns)[(*count)++];
	memset(found, 0, sizeof *found);
	found->key = key;
	return found;
}

// A piece of wall between two places, each with a foot and a head, its front towards outward.
static void wall_quad(Mesh *mesh, uint32_t material, const float tint[3], Vec3 a, Vec3 b, float foot_a, float foot_b,
	float head_a, float head_b, Vec3 outward)
{
	if (head_a - foot_a < 0.01f && head_b - foot_b < 0.01f)
		return;
	Vec3 corners[4] = { vec3(a.x, foot_a, a.z), vec3(b.x, foot_b, b.z), vec3(b.x, head_b, b.z), vec3(a.x, head_a, a.z) };
	const Vec3 normal = vec3_cross(vec3_sub(corners[1], corners[0]), vec3(0.0f, 1.0f, 0.0f));
	if (vec3_dot(normal, outward) < 0.0f) {
		const Vec3 kept = corners[1];
		corners[1] = corners[3];
		corners[3] = kept;
	}
	if (!banding.on) {
		part_face(mesh_part(mesh, material, tint), corners, 4, NULL);
		return;
	}
	// A band at a time: what of the face lies between the band's foot and its head. The lowest band takes all that
	// is under it too, the wall's foot in the ground.
	const uint32_t first = band_of(fminf(foot_a, foot_b));
	const uint32_t last = band_of(fmaxf(head_a, head_b) - 0.001f);
	for (uint32_t n = first; n <= last; n++) {
		Vec3 over[6], cut[8];
		uint32_t count = 4;
		memcpy(over, corners, sizeof corners);
		if (n > 0)
			count = clip_height(corners, 4, banding.ground + (float)n * BAND, true, over);
		memcpy(cut, over, count * sizeof over[0]);
		if (n < BANDS - 1 && count >= 3)
			count = clip_height(over, count, banding.ground + (float)(n + 1) * BAND, false, cut);
		if (count < 3)
			continue;
		if (!banding.column->pieces[n])
			banding.column->pieces[n] = mesh_piece_new(mesh, PACK_WALL, banding.out);
		mesh_piece = banding.column->pieces[n];
		part_face(mesh_part(mesh, material, tint), cut, count, NULL);
	}
	mesh_piece = 0;
}

static Vec3 along(Vec3 a, Vec3 b, float t)
{
	return vec3(a.x + (b.x - a.x) * t, 0.0f, a.z + (b.z - a.z) * t);
}

// A wall from its feet to its heads, made as its height asks: a tall one of storeys, each a strip of glass between
// piers; another in courses, a darker one at its foot and a coping at its head.
static void wall_run(Mesh *mesh, Vec3 a, Vec3 b, float foot_a, float foot_b, float head_a, float head_b, Vec3 outward,
	const float tint[3], bool outer)
{
	const SetMaterials *const m = &set_materials;
	const float height = fmaxf(head_a - foot_a, head_b - foot_b);
	if (height < 0.05f)
		return;
	if (height > 22.0f) {
		const float foot = fmaxf(foot_a, foot_b) + (outer ? 5.5f : 0.6f);
		const float head = fminf(head_a, head_b);
		const float fit = (head - foot - 2.6f) / 3.05f;
		const uint32_t storeys = fit > 0.0f ? (uint32_t)fit : 0;
		const float band = foot + (float)storeys * 3.05f;
		wall_quad(mesh, m->stucco, outer ? SALMON : CREAM, a, b, foot_a, foot_b, foot, foot, outward);
		wall_quad(mesh, m->stucco, BRICK, a, b, band, band, head_a, head_b, outward);
		const Vec3 p1 = along(a, b, 0.2f), p2 = along(a, b, 0.8f);
		for (uint32_t s = 0; s < storeys; s++) {
			const float y = foot + (float)s * 3.05f;
			wall_quad(mesh, m->stucco, CREAM, a, p1, y, y, y + 3.05f, y + 3.05f, outward);
			wall_quad(mesh, m->stucco, CREAM, p2, b, y, y, y + 3.05f, y + 3.05f, outward);
			wall_quad(mesh, m->stucco, CREAM, p1, p2, y, y, y + 0.9f, y + 0.9f, outward);
			wall_quad(mesh, m->glass, PLAIN, p1, p2, y + 0.9f, y + 0.9f, y + 2.5f, y + 2.5f, outward);
			wall_quad(mesh, m->stucco, CREAM, p1, p2, y + 2.5f, y + 2.5f, y + 3.05f, y + 3.05f, outward);
		}
		return;
	}
	float low_a = foot_a, low_b = foot_b;
	float high_a = head_a, high_b = head_b;
	if (outer && height > 3.4f) {
		// The foot of an outer wall is a metre under the ground, so its darker course shows 0.8 m.
		const float shade[3] = { tint[0] * 0.8f, tint[1] * 0.78f, tint[2] * 0.76f };
		wall_quad(mesh, m->stucco, shade, a, b, foot_a, foot_b, foot_a + 1.8f, foot_b + 1.8f, outward);
		low_a += 1.8f;
		low_b += 1.8f;
		wall_quad(mesh, m->stucco, TRIM, a, b, head_a - 0.3f, head_b - 0.3f, head_a, head_b, outward);
		high_a -= 0.3f;
		high_b -= 0.3f;
	}
	const uint32_t rows = (uint32_t)ceilf(fmaxf(high_a - low_a, high_b - low_b) / 3.5f);
	for (uint32_t r = 0; r < rows; r++) {
		const float t0 = (float)r / (float)rows, t1 = (float)(r + 1) / (float)rows;
		wall_quad(mesh, m->stucco, tint, a, b, low_a + (high_a - low_a) * t0, low_b + (high_b - low_b) * t0,
			low_a + (high_a - low_a) * t1, low_b + (high_b - low_b) * t1, outward);
	}
}

// The nearest place on an outline to a place, both in the outline's own axes; returns how far.
static float nearest_on(const float (*ring)[2], uint32_t count, float u, float v, float *nu, float *nv)
{
	float least = 1e30f;
	for (uint32_t i = 0; i < count; i++) {
		const float *const a = ring[i];
		const float *const b = ring[(i + 1) % count];
		const float du = b[0] - a[0], dv = b[1] - a[1];
		const float span = du * du + dv * dv;
		const float t = span > 1e-9f ? clamp01(((u - a[0]) * du + (v - a[1]) * dv) / span) : 0.0f;
		const float pu = a[0] + du * t, pv = a[1] + dv * t;
		const float far = hypotf(pu - u, pv - v);
		if (far < least) {
			least = far;
			*nu = pu;
			*nv = pv;
		}
	}
	return least;
}

static uint32_t find_root(uint32_t *roots, uint32_t k)
{
	while (roots[k] != k) {
		roots[k] = roots[roots[k]];
		k = roots[k];
	}
	return k;
}

// The town's metre cells, as far as the scan's coarser grid reaches: which building holds each. 0 is none, TOWN_WAY
// one of OpenStreetMap's outlines, and any other number the label of a building the scan alone found.
enum { TOWN = 3200 };
#define TOWN_REACH 1600.0f
#define TOWN_WAY 0xFFFFFFFFu
static uint32_t *town;

static int32_t town_cell(float x, float z)
{
	const float i = x - (MIDDLE - TOWN_REACH);
	const float j = z - (MIDDLE - TOWN_REACH);
	if (i < 0.0f || j < 0.0f || i >= (float)TOWN || j >= (float)TOWN)
		return -1;
	return (int32_t)j * TOWN + (int32_t)i;
}

static bool lot_holds(const Lot *lot, float x, float z)
{
	if (lot->way)
		return way_holds(lot->way, x, z);
	// The scan's own buildings are known a metre cell at a time, so a place just past one's edge still counts: the
	// scan's height there decides.
	for (uint32_t k = 0; k < 5; k++) {
		static const float beside[5][2] = { { 0.0f, 0.0f }, { 0.8f, 0.0f }, { -0.8f, 0.0f }, { 0.0f, 0.8f }, { 0.0f, -0.8f } };
		const int32_t cell = town_cell(x + beside[k][0], z + beside[k][1]);
		if (cell >= 0 && town[cell] == lot->label)
			return true;
	}
	return false;
}

// How a building's outer walls are made.
enum { WALLS_BARE, WALLS_ROOMS, WALLS_DECKS, WALLS_HALL };
static uint32_t walls_kind;
// How many cells of a building one bay of its rooms takes.
static uint32_t walls_period = 3;
static const float DOOR[3] = { 0.42f, 0.36f, 0.30f };
static const float DARK[3] = { 0.30f, 0.30f, 0.32f };

// An outer wall of rooms: a darker course at its foot, and in every bay a window on each storey, with a door on the
// ground in every other bay. bay is which cell of the building's own this piece of wall belongs to.
static void wall_rooms(Mesh *mesh, Vec3 a, Vec3 b, float foot_a, float foot_b, float head_a, float head_b, Vec3 outward,
	const float tint[3], uint32_t bay)
{
	const SetMaterials *const m = &set_materials;
	const float ground = (foot_a + foot_b) * 0.5f + 1.0f;
	const float head = fminf(head_a, head_b);
	const float length = hypotf(b.x - a.x, b.z - a.z);
	const float shade[3] = { tint[0] * 0.8f, tint[1] * 0.78f, tint[2] * 0.76f };
	const uint32_t storeys = head - ground > 2.75f ? (uint32_t)((head - ground - 0.25f) / 2.9f) : 0;
	const bool window = bay % walls_period == 1 && length > 0.7f;
	const bool door = bay % (walls_period * 2) == walls_period + 1 && length > 0.85f && storeys > 0;
	const Vec3 p1 = along(a, b, 0.12f), p2 = along(a, b, 0.88f);
	float low = ground + 0.8f;
	if (door) {
		const float top = ground + 2.1f;
		wall_quad(mesh, m->stucco, shade, a, p1, foot_a, foot_a, low, low, outward);
		wall_quad(mesh, m->stucco, shade, p2, b, foot_b, foot_b, low, low, outward);
		wall_quad(mesh, m->stucco, tint, a, p1, low, low, top, top, outward);
		wall_quad(mesh, m->stucco, tint, p2, b, low, low, top, top, outward);
		wall_quad(mesh, m->stucco, shade, p1, p2, fminf(foot_a, foot_b), fminf(foot_a, foot_b), ground + 0.04f, ground + 0.04f,
			outward);
		wall_quad(mesh, m->shutter, DOOR, p1, p2, ground + 0.04f, ground + 0.04f, top, top, outward);
		low = top;
	} else {
		wall_quad(mesh, m->stucco, shade, a, b, foot_a, foot_b, low, low, outward);
	}
	for (uint32_t s = door ? 1 : 0; s < storeys && window; s++) {
		const float sill = ground + (float)s * 2.9f + 0.95f, top = sill + 1.25f;
		if (top + 0.35f > head)
			break;
		wall_quad(mesh, m->stucco, tint, a, b, low, low, sill, sill, outward);
		wall_quad(mesh, m->stucco, tint, a, p1, sill, sill, top, top, outward);
		wall_quad(mesh, m->glass, PLAIN, p1, p2, sill, sill, top, top, outward);
		wall_quad(mesh, m->stucco, tint, p2, b, sill, sill, top, top, outward);
		low = top;
	}
	// What is left, up to a coping under the roof.
	const float cope_a = fmaxf(head_a - 0.3f, low), cope_b = fmaxf(head_b - 0.3f, low);
	wall_quad(mesh, m->stucco, tint, a, b, low, low, cope_a, cope_b, outward);
	wall_quad(mesh, m->stucco, TRIM, a, b, cope_a, cope_b, head_a, head_b, outward);
}

// An outer wall of a place cars are parked in, floor over floor: a band of concrete at each, and the dark of the
// floor behind over it.
static void wall_decks(Mesh *mesh, Vec3 a, Vec3 b, float foot_a, float foot_b, float head_a, float head_b, Vec3 outward)
{
	const SetMaterials *const m = &set_materials;
	const float ground = (foot_a + foot_b) * 0.5f + 1.0f;
	const float head = fminf(head_a, head_b);
	wall_quad(mesh, m->stucco, DECK, a, b, foot_a, foot_b, ground + 1.1f, ground + 1.1f, outward);
	float low = ground + 1.1f;
	for (float deck = ground + 3.2f; deck + 1.1f <= head + 0.2f; deck += 3.2f) {
		wall_quad(mesh, m->stucco, DARK, a, b, low, low, deck - 0.5f, deck - 0.5f, outward);
		low = fminf(deck + 1.1f, head);
		wall_quad(mesh, m->stucco, DECK, a, b, deck - 0.5f, deck - 0.5f, low, low, outward);
	}
	wall_quad(mesh, m->stucco, DECK, a, b, low, low, head_a, head_b, outward);
}

// An outer wall of a hall, which has few windows: a darker course at its foot, a pier every few bays, glass doors
// under a lintel now and then, and a deep band under the roof.
static void wall_hall(Mesh *mesh, Vec3 a, Vec3 b, float foot_a, float foot_b, float head_a, float head_b, Vec3 outward,
	const float tint[3], uint32_t bay)
{
	const SetMaterials *const m = &set_materials;
	const float ground = (foot_a + foot_b) * 0.5f + 1.0f;
	const float head = fminf(head_a, head_b);
	const float shade[3] = { tint[0] * 0.8f, tint[1] * 0.78f, tint[2] * 0.76f };
	const float band_a = fmaxf(head_a - 1.1f, ground + 1.2f), band_b = fmaxf(head_b - 1.1f, ground + 1.2f);
	float low = ground + 1.2f;
	if (bay % 12 == 6 && head - ground > 5.0f && hypotf(b.x - a.x, b.z - a.z) > 1.6f) {
		const float top = ground + 2.7f;
		const Vec3 p1 = along(a, b, 0.08f), p2 = along(a, b, 0.92f);
		wall_quad(mesh, m->stucco, shade, a, p1, foot_a, foot_a, low, low, outward);
		wall_quad(mesh, m->stucco, shade, p2, b, foot_b, foot_b, low, low, outward);
		wall_quad(mesh, m->stucco, tint, a, p1, low, low, top, top, outward);
		wall_quad(mesh, m->stucco, tint, p2, b, low, low, top, top, outward);
		wall_quad(mesh, m->stucco, shade, p1, p2, fminf(foot_a, foot_b), fminf(foot_a, foot_b), ground + 0.04f, ground + 0.04f,
			outward);
		wall_quad(mesh, m->glass, PLAIN, p1, p2, ground + 0.04f, ground + 0.04f, top, top, outward);
		wall_quad(mesh, m->stucco, TRIM, a, b, top, top, top + 0.5f, top + 0.5f, outward);
		low = top + 0.5f;
	} else {
		wall_quad(mesh, m->stucco, shade, a, b, foot_a, foot_b, low, low, outward);
	}
	wall_quad(mesh, m->stucco, bay % 4 == 0 ? TRIM : tint, a, b, low, low, band_a, band_b, outward);
	wall_quad(mesh, m->stucco, TRIM, a, b, band_a, band_b, head_a, head_b, outward);
}

// A wall in full, or, for what stands past the border, one plain piece.
static void wall_of(Mesh *mesh, bool plain, Vec3 a, Vec3 b, float foot_a, float foot_b, float head_a, float head_b,
	Vec3 outward, const float tint[3], bool outer, uint32_t bay)
{
	const float height = fmaxf(head_a - foot_a, head_b - foot_b);
	if (plain)
		wall_quad(mesh, set_materials.stucco, tint, a, b, foot_a, foot_b, head_a, head_b, outward);
	else if (outer && walls_kind == WALLS_DECKS && height > 4.0f)
		wall_decks(mesh, a, b, foot_a, foot_b, head_a, head_b, outward);
	else if (outer && walls_kind == WALLS_HALL && height > 4.4f && height <= 22.0f)
		wall_hall(mesh, a, b, foot_a, foot_b, head_a, head_b, outward, tint, bay);
	else if (outer && walls_kind == WALLS_ROOMS && height > 3.4f && height <= 22.0f)
		wall_rooms(mesh, a, b, foot_a, foot_b, head_a, head_b, outward, tint, bay);
	else
		wall_run(mesh, a, b, foot_a, foot_b, head_a, head_b, outward, tint, outer);
}

// How many pieces the buildings in full come apart in.
static uint32_t count_pieces;

// The cells of a building being made, for what is worked out from them in more than one place.
typedef struct {
	const Lot *lot;
	uint32_t nu, nv;
	float c, u0, v0;
	const uint8_t *in;
	const uint32_t *roots;
	const float *high;
	const float (*corner)[2];
	// For a building that comes apart: how many cells a block's side is, how many blocks each way, the ground its
	// floors are counted from, whether it has floors, and for each roof (by its root) the height its level top
	// stands at, or less than -1e29 for a roof that isn't level.
	uint32_t side;
	uint32_t bu, bv;
	float ground;
	bool floors;
	const float *level;
} Cells;

// A corner of the cells as a roof has it: where it is, with the ground there in *ground. A level roof stands at its
// one height; another at the middle of its own cells round the corner, over the ground there.
static Vec3 cells_corner(const Cells *cells, uint32_t ci, uint32_t cj, uint32_t root, float *ground)
{
	float sum = 0.0f, count = 0.0f;
	for (uint32_t n = 0; n < 4; n++) {
		const int32_t pi = (int32_t)ci - (int32_t)(n % 2), pj = (int32_t)cj - (int32_t)(n / 2);
		if (pi < 0 || pj < 0 || pi >= (int32_t)cells->nu || pj >= (int32_t)cells->nv)
			continue;
		const size_t p = (size_t)pj * cells->nu + (size_t)pi;
		if (cells->in[p] && cells->roots[p] == root) {
			sum += cells->high[p];
			count += 1.0f;
		}
	}
	float x, z;
	const float *const at = cells->corner[(size_t)cj * (cells->nu + 1) + ci];
	lot_world(cells->lot, at[0], at[1], &x, &z);
	*ground = land_at(x, z);
	if (cells->level && cells->level[root] > -1e29f)
		return vec3(x, cells->level[root], z);
	return vec3(x, *ground + (count > 0.0f ? sum / count : 0.0f), z);
}

// Whether a cell has a floor at a level: a level is a band's foot, and a floor wants headroom under the roof.
static bool cell_floor(const Cells *cells, int32_t i, int32_t j, uint32_t level)
{
	if (!cells->floors || level >= BANDS || i < 0 || j < 0 || i >= (int32_t)cells->nu || j >= (int32_t)cells->nv)
		return false;
	const size_t k = (size_t)j * cells->nu + (size_t)i;
	return cells->in[k] && cells->high[k] > (float)level * BAND + 1.2f;
}

// Whether the corners along a block's four sides are where the cells put them, none moved onto an outline or along
// a run of steps: a block of whole, level cells is then one flat face.
static bool block_square(const Cells *cells, uint32_t bi, uint32_t bj)
{
	const uint32_t i0 = bi * cells->side, j0 = bj * cells->side;
	if (i0 + cells->side > cells->nu || j0 + cells->side > cells->nv)
		return false;
	for (uint32_t n = 0; n <= cells->side; n++) {
		const uint32_t at[4][2] = { { i0 + n, j0 }, { i0 + n, j0 + cells->side }, { i0, j0 + n }, { i0 + cells->side, j0 + n } };
		for (uint32_t k = 0; k < 4; k++) {
			const float *const corner = cells->corner[(size_t)at[k][1] * (cells->nu + 1) + at[k][0]];
			if (corner[0] != cells->u0 + (float)at[k][0] * cells->c || corner[1] != cells->v0 + (float)at[k][1] * cells->c)
				return false;
		}
	}
	return true;
}

// Whether every cell of a block has the floor at a level.
static bool block_floor(const Cells *cells, uint32_t bi, uint32_t bj, uint32_t level)
{
	for (uint32_t dj = 0; dj < cells->side; dj++)
		for (uint32_t di = 0; di < cells->side; di++)
			if (!cell_floor(cells, (int32_t)(bi * cells->side + di), (int32_t)(bj * cells->side + dj), level))
				return false;
	return true;
}

// The slabs of a building: a roof's by its roof and its block, a floor's by its level and its block.
typedef struct {
	uint32_t root;
	uint32_t piece;
	uint32_t next;
} RoofSlab;

typedef struct {
	Mesh *mesh;
	uint32_t blocks;
	// For each block, one more than the number of the first of its roofs' slabs; each names the next the same way.
	uint32_t *roof_first;
	RoofSlab *roofs;
	uint32_t roof_count;
	// A piece for each level of each block, 0 for none.
	uint32_t *floors;
} Slabs;

static uint32_t roof_slab_find(const Slabs *slabs, uint32_t root, uint32_t block)
{
	for (uint32_t n = slabs->roof_first[block]; n; n = slabs->roofs[n - 1].next)
		if (slabs->roofs[n - 1].root == root)
			return slabs->roofs[n - 1].piece;
	return 0;
}

static uint32_t roof_slab(Slabs *slabs, uint32_t root, uint32_t block)
{
	const uint32_t found = roof_slab_find(slabs, root, block);
	if (found)
		return found;
	const uint32_t piece = mesh_piece_new(slabs->mesh, PACK_SLAB, vec3(0.0f, 1.0f, 0.0f));
	slabs->roofs = regrow(slabs->roofs, (slabs->roof_count + 1) * sizeof slabs->roofs[0]);
	slabs->roofs[slabs->roof_count] = (RoofSlab){ root, piece, slabs->roof_first[block] };
	slabs->roof_first[block] = ++slabs->roof_count;
	return piece;
}

static uint32_t floor_slab(Slabs *slabs, uint32_t level, uint32_t block)
{
	uint32_t *const piece = &slabs->floors[(size_t)level * slabs->blocks + block];
	if (!*piece)
		*piece = mesh_piece_new(slabs->mesh, PACK_SLAB, vec3(0.0f, 1.0f, 0.0f));
	return *piece;
}

// A level face of four corners, whichever way round they come: its front up, or down.
static void level_face(Mesh *mesh, uint32_t material, const float tint[3], const Vec3 corners[4], bool up)
{
	Vec3 turned[4] = { corners[0], corners[1], corners[2], corners[3] };
	const Vec3 normal = vec3_cross(vec3_sub(turned[1], turned[0]), vec3_sub(turned[2], turned[0]));
	if ((normal.y > 0.0f) != up) {
		const Vec3 kept = turned[1];
		turned[1] = turned[3];
		turned[3] = kept;
	}
	part_face(mesh_part(mesh, material, tint), turned, 4, NULL);
}

// The inside of a building: board on the backs of its walls and under its floors and roof, concrete on its floors.
static const float INSIDE[3] = { 0.80f, 0.78f, 0.74f };
static const float FLOOR[3] = { 0.62f, 0.61f, 0.60f };
static const float SLAB_THICK = 0.3f;

// A building a cell at a time across its own axes, its roof at the scan's height in each, a wall wherever the roof
// steps and at its edge; the cells' outer corners are moved onto OpenStreetMap's outline where it has one. Into a
// mesh of its own, in full; or, past the border, into a tile's mesh, coarse cells and plain walls.
static void levels_build(const Lot *lot, bool open, Mesh *into, float coarse)
{
	const Way *const way = lot->way;
	const float box = (lot->hi_u - lot->lo_u) * (lot->hi_v - lot->lo_v);
	const float c = into ? coarse : box < 1500.0f ? 1.0f : box < 14000.0f ? 1.5f : 2.5f;
	const float u0 = lot->lo_u - c, v0 = lot->lo_v - c;
	const uint32_t nu = (uint32_t)ceilf((lot->hi_u - lot->lo_u) / c) + 2;
	const uint32_t nv = (uint32_t)ceilf((lot->hi_v - lot->lo_v) / c) + 2;
	const size_t cells = (size_t)nu * nv;
	uint8_t *const in = need(cells);
	float *const raw = need(cells * sizeof(float));
	float *const high = need(cells * sizeof(float));
	uint32_t *const roots = need(cells * sizeof(uint32_t));
	uint32_t held = 0, standing = 0;
	for (uint32_t j = 0; j < nv; j++) {
		for (uint32_t i = 0; i < nu; i++) {
			float x, z;
			lot_world(lot, u0 + ((float)i + 0.5f) * c, v0 + ((float)j + 0.5f) * c, &x, &z);
			const size_t k = (size_t)j * nu + i;
			roots[k] = (uint32_t)k;
			if (!lot_holds(lot, x, z))
				continue;
			held++;
			raw[k] = survey_top(x, z);
			// Where the scan found nothing standing, nothing is built: a court, or a building newer than the scan.
			in[k] = raw[k] >= (way ? 1.8f : 2.2f);
			standing += in[k];
		}
	}
	if (standing * 3 < held || standing < 4) {
		free(in);
		free(raw);
		free(high);
		free(roots);
		return;
	}
	// Each cell the middle of itself and its neighbours, which drops a stray point of the scan.
	for (uint32_t j = 0; j < nv; j++) {
		for (uint32_t i = 0; i < nu; i++) {
			const size_t k = (size_t)j * nu + i;
			if (!in[k])
				continue;
			float near[9];
			uint32_t count = 0;
			for (int32_t dj = -1; dj <= 1; dj++)
				for (int32_t di = -1; di <= 1; di++) {
					const int32_t pi = (int32_t)i + di, pj = (int32_t)j + dj;
					if (pi >= 0 && pj >= 0 && pi < (int32_t)nu && pj < (int32_t)nv && in[(size_t)pj * nu + pi])
						near[count++] = raw[(size_t)pj * nu + pi];
				}
			qsort(near, count, sizeof near[0], by_height);
			high[k] = near[count / 2];
		}
	}
	// A wall runs straight, but the scan's edge of one wavers by a cell or two, where a tree leans over the roof or
	// the near infrared takes a roof for leaves. Where many cells' edges fall along one line of the building's own
	// axes, that line is a wall, and every edge within two cells of it goes onto it.
	for (uint32_t pass = 0; pass < 3 && !way; pass++) {
		const bool across = pass != 1;
		const uint32_t lines = across ? nu : nv, runs = across ? nv : nu;
		const size_t step = across ? 1 : nu, run_step = across ? nu : 1;
		uint32_t *const tally = need(((size_t)lines + 1) * sizeof tally[0]);
		uint32_t *const sums = need(((size_t)lines + 1) * sizeof sums[0]);
		uint8_t *const wall = need((size_t)lines + 1);
		// An edge at line n lies between cell n - 1 and cell n of its run.
		for (uint32_t run = 0; run < runs; run++)
			for (uint32_t line = 1; line < lines; line++)
				tally[line] += in[run * run_step + (line - 1) * step] != in[run * run_step + line * step];
		for (uint32_t line = 1; line < lines; line++)
			sums[line] = tally[line - 1] + tally[line] + (line + 1 < lines ? tally[line + 1] : 0);
		for (uint32_t line = 1; line < lines; line++) {
			// Six cells at the least: a wall askew to the axes crosses each line once, and is no line's wall.
			bool most = sums[line] >= 6 && tally[line] > 0;
			for (int32_t d = -2; d <= 2 && most; d++) {
				const int32_t other = (int32_t)line + d;
				if (d && other >= 1 && other < (int32_t)lines)
					most = d < 0 ? sums[other] < sums[line] : sums[other] <= sums[line];
			}
			wall[line] = most;
		}
		uint8_t *const was = need(lines);
		for (uint32_t run = 0; run < runs; run++) {
			for (uint32_t line = 0; line < lines; line++)
				was[line] = in[run * run_step + line * step];
			for (uint32_t line = 1; line < lines; line++) {
				if (was[line - 1] == was[line] || wall[line])
					continue;
				// The nearest wall, the nearer of two first.
				int32_t to = -1;
				for (int32_t d = 1; d <= 2 && to < 0; d++) {
					if ((int32_t)line - d >= 1 && wall[line - d])
						to = (int32_t)line - d;
					else if (line + d < lines && wall[line + d])
						to = (int32_t)(line + d);
				}
				if (to < 0)
					continue;
				// The cells between take after the cell on the edge's other side from the wall.
				const uint32_t from = to > (int32_t)line ? line - 1 : line;
				const uint32_t first = to > (int32_t)line ? line : (uint32_t)to;
				const uint32_t last = to > (int32_t)line ? (uint32_t)to - 1 : line - 1;
				for (uint32_t n = first; n <= last; n++) {
					const size_t k = run * run_step + n * step;
					in[k] = was[from];
					high[k] = high[run * run_step + from * step];
				}
			}
		}
		free(was);
		free(wall);
		free(sums);
		free(tally);
	}

	// Cells whose heights run on into each other are one roof; a step of a metre parts two.
	for (uint32_t j = 0; j < nv; j++) {
		for (uint32_t i = 0; i < nu; i++) {
			const size_t k = (size_t)j * nu + i;
			if (!in[k])
				continue;
			if (i + 1 < nu && in[k + 1] && fabsf(high[k] - high[k + 1]) < 0.9f)
				roots[find_root(roots, (uint32_t)k)] = find_root(roots, (uint32_t)k + 1);
			if (j + 1 < nv && in[k + nu] && fabsf(high[k] - high[k + nu]) < 0.9f)
				roots[find_root(roots, (uint32_t)k)] = find_root(roots, (uint32_t)(k + nu));
		}
	}
	for (size_t k = 0; k < cells; k++)
		roots[k] = find_root(roots, (uint32_t)k);

	// A roof too small to be one, what stands on a roof or a stray step of the scan's, is part of the roof beside it
	// that is nearest its own height, and takes that roof's heights.
	{
		const uint32_t least = (uint32_t)(25.0f / (c * c)) + 2;
		uint32_t *const size = need(cells * sizeof size[0]);
		float *const mean = need(cells * sizeof mean[0]);
		uint32_t *const choice = need(cells * sizeof choice[0]);
		float *const nearest = need(cells * sizeof nearest[0]);
		uint8_t *const taken = need(cells);
		for (uint32_t pass = 0; pass < 6; pass++) {
			memset(size, 0, cells * sizeof size[0]);
			memset(mean, 0, cells * sizeof mean[0]);
			for (size_t k = 0; k < cells; k++) {
				if (in[k]) {
					size[roots[k]]++;
					mean[roots[k]] += high[k];
				}
			}
			for (size_t k = 0; k < cells; k++) {
				if (size[k])
					mean[k] /= (float)size[k];
				choice[k] = (uint32_t)k;
				nearest[k] = 1e30f;
			}
			for (uint32_t j = 0; j < nv; j++) {
				for (uint32_t i = 0; i < nu; i++) {
					const size_t k = (size_t)j * nu + i;
					if (!in[k] || size[roots[k]] >= least)
						continue;
					const uint32_t own = roots[k];
					const size_t beside[4] = { k - 1, k + 1, k - nu, k + nu };
					const bool there[4] = { i > 0, i + 1 < nu, j > 0, j + 1 < nv };
					for (uint32_t s = 0; s < 4; s++) {
						if (!there[s] || !in[beside[s]])
							continue;
						const uint32_t other = roots[beside[s]];
						// Into a larger roof alone, so that no two take each other.
						if (other == own || size[other] < size[own] || (size[other] == size[own] && other < own))
							continue;
						const float apart = fabsf(mean[other] - mean[own]);
						if (apart < nearest[own] && apart < 6.0f) {
							nearest[own] = apart;
							choice[own] = other;
						}
					}
				}
			}
			bool any = false;
			for (size_t k = 0; k < cells; k++) {
				if (in[k] && choice[roots[k]] != roots[k]) {
					roots[k] = choice[roots[k]];
					taken[k] = 1;
					any = true;
				}
			}
			if (!any)
				break;
		}
		// What was taken in gets its heights from the roof round it, a ring at a time.
		for (uint32_t pass = 0; pass < 24; pass++) {
			bool any = false;
			memcpy(raw, high, cells * sizeof(float));
			for (uint32_t j = 0; j < nv; j++) {
				for (uint32_t i = 0; i < nu; i++) {
					const size_t k = (size_t)j * nu + i;
					if (!in[k] || taken[k] != 1)
						continue;
					float sum = 0.0f, weight = 0.0f;
					const size_t beside[4] = { k - 1, k + 1, k - nu, k + nu };
					const bool there[4] = { i > 0, i + 1 < nu, j > 0, j + 1 < nv };
					for (uint32_t s = 0; s < 4; s++) {
						if (there[s] && in[beside[s]] && roots[beside[s]] == roots[k] && !taken[beside[s]]) {
							sum += raw[beside[s]];
							weight += 1.0f;
						}
					}
					if (weight > 0.0f) {
						high[k] = sum / weight;
						taken[k] = 2;
						any = true;
					}
				}
			}
			for (size_t k = 0; k < cells; k++)
				taken[k] = taken[k] == 2 ? 0 : taken[k];
			if (!any)
				break;
		}
		free(size);
		free(mean);
		free(choice);
		free(nearest);
		free(taken);
	}

	// A cell goes with most of the nine round it, which straightens the edge between two roofs; and, where the scan
	// alone says what is building, the building's own edge too.
	{
		const uint32_t NONE = 0xFFFFFFFFu;
		uint32_t *const was = need(cells * sizeof was[0]);
		for (uint32_t pass = 0; pass < 2; pass++) {
			for (size_t k = 0; k < cells; k++)
				was[k] = in[k] ? roots[k] : NONE;
			memcpy(raw, high, cells * sizeof(float));
			for (uint32_t j = 1; j + 1 < nv; j++) {
				for (uint32_t i = 1; i + 1 < nu; i++) {
					const size_t k = (size_t)j * nu + i;
					uint32_t most = was[k], most_count = 0;
					for (int32_t dj = -1; dj <= 1; dj++) {
						for (int32_t di = -1; di <= 1; di++) {
							const uint32_t label = was[k + (size_t)((int64_t)dj * nu + di)];
							uint32_t count = 0;
							for (int32_t ej = -1; ej <= 1; ej++)
								for (int32_t ei = -1; ei <= 1; ei++)
									count += was[k + (size_t)((int64_t)ej * nu + ei)] == label;
							if (count > most_count) {
								most_count = count;
								most = label;
							}
						}
					}
					if (most == was[k] || most_count < 5)
						continue;
					if (way && (most == NONE || was[k] == NONE))
						continue;
					if (most == NONE) {
						in[k] = 0;
						continue;
					}
					float sum = 0.0f, weight = 0.0f;
					for (int32_t dj = -1; dj <= 1; dj++) {
						for (int32_t di = -1; di <= 1; di++) {
							const size_t p = k + (size_t)((int64_t)dj * nu + di);
							if (was[p] == most) {
								sum += raw[p];
								weight += 1.0f;
							}
						}
					}
					in[k] = 1;
					roots[k] = most;
					high[k] = sum / weight;
				}
			}
		}
		free(was);
	}

	// A roof that is all but level is level, at the middle of its heights. Another keeps the shape the scan found,
	// smoothed within itself.
	{
		Held *const sorted = need(cells * sizeof sorted[0]);
		uint32_t count = 0;
		for (size_t k = 0; k < cells; k++) {
			if (in[k])
				sorted[count++] = (Held){ roots[k], high[k] };
		}
		qsort(sorted, count, sizeof sorted[0], by_roof);
		float *const level = need(cells * sizeof level[0]);
		for (size_t k = 0; k < cells; k++)
			level[k] = -1.0f;
		for (uint32_t first = 0; first < count;) {
			uint32_t last = first;
			while (last < count && sorted[last].root == sorted[first].root)
				last++;
			const float middle = sorted[first + (last - first) / 2].high;
			double squares = 0.0;
			for (uint32_t n = first; n < last; n++)
				squares += (double)(sorted[n].high - middle) * (double)(sorted[n].high - middle);
			if (sqrt(squares / (double)(last - first)) < 0.45)
				level[sorted[first].root] = middle;
			first = last;
		}
		free(sorted);
		for (uint32_t pass = 0; pass < 2; pass++) {
			memcpy(raw, high, cells * sizeof(float));
			for (uint32_t j = 0; j < nv; j++) {
				for (uint32_t i = 0; i < nu; i++) {
					const size_t k = (size_t)j * nu + i;
					if (!in[k])
						continue;
					if (level[roots[k]] >= 0.0f) {
						high[k] = level[roots[k]];
						continue;
					}
					float sum = raw[k] * 2.0f, weight = 2.0f;
					const size_t beside[4] = { k - 1, k + 1, k - nu, k + nu };
					const bool there[4] = { i > 0, i + 1 < nu, j > 0, j + 1 < nv };
					for (uint32_t s = 0; s < 4; s++) {
						if (there[s] && in[beside[s]] && roots[beside[s]] == roots[k]) {
							sum += raw[beside[s]];
							weight += 1.0f;
						}
					}
					high[k] = sum / weight;
				}
			}
		}
		free(level);
	}

	// The corners, in the outline's own axes; those on the edge of the building go onto the outline.
	const uint32_t cu = nu + 1, cv = nv + 1;
	float (*const corner)[2] = need((size_t)cu * cv * sizeof corner[0]);
	uint8_t *const on_edge = need((size_t)cu * cv);
	for (uint32_t j = 0; j < cv; j++) {
		for (uint32_t i = 0; i < cu; i++) {
			corner[(size_t)j * cu + i][0] = u0 + (float)i * c;
			corner[(size_t)j * cu + i][1] = v0 + (float)j * c;
			uint32_t inside = 0, outside = 0;
			for (uint32_t q = 0; q < 4; q++) {
				const int32_t pi = (int32_t)i - (int32_t)(q % 2), pj = (int32_t)j - (int32_t)(q / 2);
				if (pi >= 0 && pj >= 0 && pi < (int32_t)nu && pj < (int32_t)nv && in[(size_t)pj * nu + pi])
					inside++;
				else
					outside++;
			}
			on_edge[(size_t)j * cu + i] = inside && outside;
		}
	}
	if (way) {
		float (*const ring)[2] = need(way->count * sizeof ring[0]);
		for (uint32_t i = 0; i < way->count; i++) {
			const float *const p = survey.points[way->first + i];
			ring[i][0] = p[0] * lot->ax + p[1] * lot->az;
			ring[i][1] = -p[0] * lot->az + p[1] * lot->ax;
		}
		// The outline's own corners first, each taking the nearest free corner of the cells.
		for (uint32_t i = 0; i < way->count; i++) {
			const int32_t gi = (int32_t)lroundf((ring[i][0] - u0) / c), gj = (int32_t)lroundf((ring[i][1] - v0) / c);
			float least = c * 1.2f;
			int32_t found = -1;
			for (int32_t dj = -1; dj <= 1; dj++)
				for (int32_t di = -1; di <= 1; di++) {
					const int32_t pi = gi + di, pj = gj + dj;
					if (pi < 0 || pj < 0 || pi >= (int32_t)cu || pj >= (int32_t)cv)
						continue;
					const size_t q = (size_t)pj * cu + pi;
					if (on_edge[q] != 1)
						continue;
					const float far = hypotf(u0 + (float)pi * c - ring[i][0], v0 + (float)pj * c - ring[i][1]);
					if (far < least) {
						least = far;
						found = (int32_t)q;
					}
				}
			if (found >= 0) {
				corner[found][0] = ring[i][0];
				corner[found][1] = ring[i][1];
				on_edge[found] = 2;
			}
		}
		for (size_t q = 0; q < (size_t)cu * cv; q++) {
			if (on_edge[q] != 1)
				continue;
			float pu = 0.0f, pv = 0.0f;
			if (nearest_on((const float (*)[2])ring, way->count, corner[q][0], corner[q][1], &pu, &pv) < c * 0.9f) {
				corner[q][0] = pu;
				corner[q][1] = pv;
				on_edge[q] = 2;
			}
		}
		free(ring);
	}
	// An edge that runs askew to the cells comes out as steps. Where an edge turns and turns again at the next
	// corner, each corner goes a quarter of the way to its two neighbours along the edge, which lays a run of steps
	// out straight; a true corner, with a straight run on both sides, stays where it is.
	{
		const uint32_t NONE = 0xFFFFFFFFu;
		const size_t corners = (size_t)cu * cv;
		uint8_t *const turns = need(corners);
		int32_t (*const links)[2] = need(corners * sizeof links[0]);
		for (uint32_t j = 0; j < cv; j++) {
			for (uint32_t i = 0; i < cu; i++) {
				const size_t q = (size_t)j * cu + i;
				// The four cells round this corner, and the four edges that meet at it: up, right, down, left.
				uint32_t round[4];
				for (uint32_t n = 0; n < 4; n++) {
					const int32_t pi = (int32_t)i - 1 + (int32_t)(n % 2), pj = (int32_t)j - 1 + (int32_t)(n / 2);
					const bool held = pi >= 0 && pj >= 0 && pi < (int32_t)nu && pj < (int32_t)nv && in[(size_t)pj * nu + pi];
					round[n] = held ? roots[(size_t)pj * nu + pi] : NONE;
				}
				const bool edge[4] = { round[0] != round[1], round[1] != round[3], round[2] != round[3], round[0] != round[2] };
				const int32_t to[4] = { (int32_t)q - (int32_t)cu, (int32_t)q + 1, (int32_t)q + (int32_t)cu, (int32_t)q - 1 };
				uint32_t count = 0;
				for (uint32_t n = 0; n < 4; n++) {
					if (edge[n]) {
						if (count < 2)
							links[q][count] = to[n];
						count++;
					}
				}
				turns[q] = count != 2 ? 0 : (edge[0] && edge[2]) || (edge[1] && edge[3]) ? 1 : 2;
			}
		}
		float (*const moved)[2] = need(corners * sizeof moved[0]);
		memcpy(moved, corner, corners * sizeof moved[0]);
		for (size_t q = 0; q < corners; q++) {
			if (turns[q] != 2 || on_edge[q] == 2)
				continue;
			const int32_t p = links[q][0], n = links[q][1];
			if (p < 0 || n < 0 || p >= (int32_t)corners || n >= (int32_t)corners)
				continue;
			if (turns[p] != 2 && turns[n] != 2)
				continue;
			moved[q][0] = (corner[p][0] + 2.0f * corner[q][0] + corner[n][0]) * 0.25f;
			moved[q][1] = (corner[p][1] + 2.0f * corner[q][1] + corner[n][1]) * 0.25f;
		}
		memcpy(corner, moved, corners * sizeof moved[0]);
		free(moved);
		free(links);
		free(turns);
	}

	Mesh *mesh = into;
	if (!mesh) {
		char name[64];
		snprintf(name, sizeof name, "building_%s%lld", way ? "" : "s", (long long)lot->id);
		mesh = mesh_new(name);
		mesh->placed = true;
	}
	const Vec3 kept_origin = mesh_picture_origin;
	mesh_picture_origin = vec3(lot->mx, land_at(lot->mx, lot->mz), lot->mz);
	const float *const tint = STUCCO[hash((uint32_t)lot->id) % (sizeof STUCCO / sizeof STUCCO[0])];
	const bool big = lot->area > 9000.0f;
	walls_kind = open || into ? WALLS_BARE : lot->parking ? WALLS_DECKS : big ? WALLS_HALL : WALLS_ROOMS;
	walls_period = c <= 1.0f ? 3 : 2;
	const float *const wall_tint = open ? DECK : big ? SALMON : tint;
	// A building in full comes apart, in pieces: blocks of cells some five metres a side for its roofs and floors,
	// and bays of wall three to five metres wide.
	const bool apart = !into && !open;
	Cells grid = { .lot = lot, .nu = nu, .nv = nv, .c = c, .u0 = u0, .v0 = v0, .in = in, .roots = roots, .high = high,
		.corner = (const float (*)[2])corner };
	grid.side = c <= 1.0f ? 5 : c <= 1.5f ? 4 : 2;
	grid.bu = (nu + grid.side - 1) / grid.side;
	grid.bv = (nv + grid.side - 1) / grid.side;
	grid.ground = land_at(lot->mx, lot->mz);
	grid.floors = apart && !big;
	const uint32_t blocks = grid.bu * grid.bv;
	float *level = NULL;
	uint8_t *square = NULL, *whole = NULL;
	Slabs slabs = { .mesh = mesh, .blocks = blocks };
	Column *columns = NULL;
	uint32_t column_count = 0;
	if (apart) {
		// A level roof stands at one height, its own over the middle of the ground under it, and not at the ground's
		// own height under each corner: so its blocks are flat, and meet along straight lines.
		level = need(cells * sizeof level[0]);
		float *const sum = need(cells * sizeof sum[0]);
		float *const count = need(cells * sizeof count[0]);
		float *const first = need(cells * sizeof first[0]);
		for (uint32_t j = 0; j < nv; j++) {
			for (uint32_t i = 0; i < nu; i++) {
				const size_t k = (size_t)j * nu + i;
				if (!in[k])
					continue;
				float x, z;
				lot_world(lot, u0 + ((float)i + 0.5f) * c, v0 + ((float)j + 0.5f) * c, &x, &z);
				if (count[roots[k]] == 0.0f)
					first[roots[k]] = high[k];
				else if (high[k] != first[roots[k]])
					level[roots[k]] = -1e30f;
				sum[roots[k]] += land_at(x, z);
				count[roots[k]] += 1.0f;
			}
		}
		for (size_t k = 0; k < cells; k++)
			level[k] = count[k] > 0.0f && level[k] > -1e29f ? sum[k] / count[k] + first[k] : -1e30f;
		free(sum);
		free(count);
		free(first);
		grid.level = level;
		square = need(blocks ? blocks : 1);
		whole = need(blocks ? blocks : 1);
		for (uint32_t bj = 0; bj < grid.bv; bj++) {
			for (uint32_t bi = 0; bi < grid.bu; bi++) {
				const uint32_t block = bj * grid.bu + bi;
				square[block] = block_square(&grid, bi, bj);
				// One roof, level, over every cell of it.
				bool one = square[block];
				const size_t k0 = (size_t)(bj * grid.side) * nu + bi * grid.side;
				for (uint32_t dj = 0; dj < grid.side && one; dj++)
					for (uint32_t di = 0; di < grid.side && one; di++) {
						const size_t k = k0 + (size_t)dj * nu + di;
						one = in[k] && roots[k] == roots[k0] && level[roots[k]] > -1e29f;
					}
				whole[block] = one;
			}
		}
		slabs.roof_first = need((blocks ? blocks : 1) * sizeof slabs.roof_first[0]);
		slabs.floors = need((size_t)BANDS * (blocks ? blocks : 1) * sizeof slabs.floors[0]);
		banding.ground = grid.ground;
	}
	const SetMaterials *const m = &set_materials;
	for (uint32_t j = 0; j < nv; j++) {
		for (uint32_t i = 0; i < nu; i++) {
			const size_t k = (size_t)j * nu + i;
			if (!in[k])
				continue;
			// This cell's four corners: where each is, and how high this cell's roof is at it.
			Vec3 at[4];
			float ground[4];
			for (uint32_t q = 0; q < 4; q++)
				at[q] = cells_corner(&grid, i + (q == 1 || q == 2), j + (q >= 2), roots[k], &ground[q]);
			const bool plain_roof = high[k] > 20.0f;
			const uint32_t roof = plain_roof ? roof_plain : into ? roof_photo : roof_near;
			const float *const roof_tint = plain_roof ? DECK : PHOTO;
			const uint32_t bi = i / grid.side, bj = j / grid.side, block = bj * grid.bu + bi;
			const bool block_first = i % grid.side == 0 && j % grid.side == 0;
			if (apart) {
				// The roof and its underside: a block's in one where the block is whole, else a cell's.
				mesh_piece = roof_slab(&slabs, roots[k], block);
				Vec3 top[4] = { at[0], at[1], at[2], at[3] };
				if (whole[block]) {
					float unused;
					for (uint32_t q = 0; q < 4; q++)
						top[q] = cells_corner(&grid, (bi + (q == 1 || q == 2)) * grid.side, (bj + (q >= 2)) * grid.side, roots[k],
							&unused);
				}
				if (!whole[block] || block_first) {
					roof_triangle(mesh, roof, roof_tint, top[0], top[1], top[2]);
					roof_triangle(mesh, roof, roof_tint, top[0], top[2], top[3]);
					Vec3 under[4];
					for (uint32_t q = 0; q < 4; q++)
						under[q] = vec3(top[q].x, top[q].y - SLAB_THICK, top[q].z);
					mesh_inner = true;
					level_face(mesh, m->drywall, INSIDE, under, false);
					mesh_inner = false;
				}
				// Its floors, a level at a time up to the roof: a slab with a top and an underside.
				for (uint32_t n = 1; cell_floor(&grid, (int32_t)i, (int32_t)j, n); n++) {
					const bool all = square[block] && block_floor(&grid, bi, bj, n);
					mesh_piece = floor_slab(&slabs, n, block);
					const float y = grid.ground + (float)n * BAND;
					mesh_inner = true;
					if (!all || block_first) {
						Vec3 face[4], under[4];
						for (uint32_t q = 0; q < 4; q++) {
							Vec3 from = at[q];
							if (all) {
								float unused;
								from = cells_corner(&grid, (bi + (q == 1 || q == 2)) * grid.side, (bj + (q >= 2)) * grid.side,
									roots[k], &unused);
							}
							face[q] = vec3(from.x, y, from.z);
							under[q] = vec3(from.x, y - SLAB_THICK, from.z);
						}
						level_face(mesh, m->concrete, FLOOR, face, true);
						level_face(mesh, m->drywall, INSIDE, under, false);
					}
					// The slab's edge shows where the wall before it is gone: a little inside the wall's line.
					static const int32_t beside[4][2] = { { 0, -1 }, { 1, 0 }, { 0, 1 }, { -1, 0 } };
					const Vec3 centre = vec3_scale(vec3_add(vec3_add(at[0], at[1]), vec3_add(at[2], at[3])), 0.25f);
					for (uint32_t s = 0; s < 4; s++) {
						if (cell_floor(&grid, (int32_t)i + beside[s][0], (int32_t)j + beside[s][1], n))
							continue;
						Vec3 away = vec3_sub(vec3_scale(vec3_add(at[s], at[(s + 1) % 4]), 0.5f), centre);
						away.y = 0.0f;
						away = vec3_normalize(away);
						const Vec3 ea = vec3_sub(at[s], vec3_scale(away, 0.06f)), eb = vec3_sub(at[(s + 1) % 4], vec3_scale(away, 0.06f));
						wall_quad(mesh, m->concrete, FLOOR, ea, eb, y - SLAB_THICK, y - SLAB_THICK, y, y, away);
					}
					mesh_inner = false;
				}
				mesh_piece = 0;
			} else {
				roof_triangle(mesh, roof, roof_tint, at[0], at[1], at[2]);
				roof_triangle(mesh, roof, roof_tint, at[0], at[2], at[3]);
			}
			if (open) {
				// A roof on posts is seen from under it too.
				const Vec3 under[4] = { vec3(at[3].x, at[3].y - 0.25f, at[3].z), vec3(at[2].x, at[2].y - 0.25f, at[2].z),
					vec3(at[1].x, at[1].y - 0.25f, at[1].z), vec3(at[0].x, at[0].y - 0.25f, at[0].z) };
				level_face(mesh, m->concrete, DECK, under, false);
			}
			// Its four sides: corner q to corner q + 1, and the cell past each.
			static const int32_t past[4][2] = { { 0, -1 }, { 1, 0 }, { 0, 1 }, { -1, 0 } };
			const Vec3 middle = vec3_scale(vec3_add(vec3_add(at[0], at[1]), vec3_add(at[2], at[3])), 0.25f);
			for (uint32_t s = 0; s < 4; s++) {
				const Vec3 a = at[s], b = at[(s + 1) % 4];
				const int32_t pi = (int32_t)i + past[s][0], pj = (int32_t)j + past[s][1];
				const bool there = pi >= 0 && pj >= 0 && pi < (int32_t)nu && pj < (int32_t)nv &&
					in[(size_t)pj * nu + pi];
				const size_t p = there ? (size_t)pj * nu + (size_t)pi : k;
				// No wall where the roof runs on, or the roof past this side is the higher: that cell makes the wall.
				if (there && (roots[p] == roots[k] || high[p] >= high[k]))
					continue;
				Vec3 outward = vec3_sub(vec3_scale(vec3_add(a, b), 0.5f), middle);
				outward.y = 0.0f;
				if (open && !there) {
					wall_quad(mesh, m->stucco, TRIM, a, b, a.y - 0.3f, b.y - 0.3f, a.y, b.y, outward);
					continue;
				}
				// The wall's feet: under the ground at the building's edge, and on the lower roof at a step.
				float foot_a = ground[s] - 1.0f, foot_b = ground[(s + 1) % 4] - 1.0f;
				if (there) {
					const float foot = ground[s] * 0.5f + ground[(s + 1) % 4] * 0.5f + high[p];
					foot_a = fminf(foot, a.y);
					foot_b = fminf(foot, b.y);
					if (apart) {
						float unused;
						const uint32_t q = (s + 1) % 4;
						foot_a = fminf(cells_corner(&grid, i + (s == 1 || s == 2), j + (s >= 2), roots[p], &unused).y, a.y);
						foot_b = fminf(cells_corner(&grid, i + (q == 1 || q == 2), j + (q >= 2), roots[p], &unused).y, b.y);
					}
				}
				Column *column = NULL;
				if (apart) {
					// Which bay of which line of the cells this side is part of: its column of pieces.
					const uint32_t bay = s % 2 ? j : i, line = s % 2 ? i : j;
					const uint32_t rests = there ? roof_slab(&slabs, roots[p], (uint32_t)(pj / (int32_t)grid.side) * grid.bu +
						(uint32_t)(pi / (int32_t)grid.side)) : 0;
					column = column_of(&columns, &column_count, s | line << 2 | (bay / walls_period) << 16);
					if (there && !column->rests)
						column->rests = rests;
					banding.column = column;
					banding.out = vec3_normalize(outward);
					banding.on = true;
				}
				if (there)
					wall_of(mesh, into != NULL, a, b, foot_a, foot_b, a.y, b.y, outward, high[k] > 22.0f ? CREAM : wall_tint, false,
						0);
				else
					wall_of(mesh, into != NULL, a, b, foot_a, foot_b, a.y, b.y, outward, wall_tint, true, s % 2 ? j : i);
				if (!apart)
					continue;
				// Its back, which is the building's inside.
				mesh_inner = true;
				wall_quad(mesh, m->drywall, INSIDE, a, b, fmaxf(foot_a, ground[s]), fmaxf(foot_b, ground[(s + 1) % 4]), a.y, b.y,
					vec3_scale(outward, -1.0f));
				mesh_inner = false;
				banding.on = false;
				// What each of its pieces carries: the floor over it, or at its head the roof.
				const uint32_t top_band = band_of((a.y + b.y) * 0.5f - 0.05f);
				for (uint32_t n = 0; n < BANDS; n++) {
					// The slab first: making one may move the pieces.
					uint32_t slab = cell_floor(&grid, (int32_t)i, (int32_t)j, n + 1) ? floor_slab(&slabs, n + 1, block) : 0;
					if (!slab && n == top_band)
						slab = roof_slab(&slabs, roots[k], block);
					if (column->pieces[n] && !mesh->piece_info[column->pieces[n] - 1].links[2])
						mesh->piece_info[column->pieces[n] - 1].links[2] = slab;
				}
			}
		}
	}
	if (apart) {
		// Each piece of wall stands on the one under it, or on the roof a step stands on, and has the bays beside it
		// along its line.
		for (uint32_t n = 0; n < column_count; n++) {
			const Column *const column = &columns[n];
			const uint32_t group = column->key >> 16;
			const Column *const before = group ? column_find(columns, column_count, (column->key & 0xFFFFu) | (group - 1) << 16) : NULL;
			const Column *const after = column_find(columns, column_count, (column->key & 0xFFFFu) | (group + 1) << 16);
			bool lowest = true;
			for (uint32_t b = 0; b < BANDS; b++) {
				if (!column->pieces[b])
					continue;
				PieceInfo *const info = &mesh->piece_info[column->pieces[b] - 1];
				info->under = b && column->pieces[b - 1] ? column->pieces[b - 1] : lowest && b ? column->rests : 0;
				lowest = false;
				info->links[0] = before ? before->pieces[b] : 0;
				info->links[1] = after ? after->pieces[b] : 0;
			}
		}
		// Each slab has the slabs beside it: of its own roof, or of its own level.
		static const int32_t beside[4][2] = { { -1, 0 }, { 1, 0 }, { 0, -1 }, { 0, 1 } };
		for (uint32_t block = 0; block < blocks; block++) {
			const int32_t bi = (int32_t)(block % grid.bu), bj = (int32_t)(block / grid.bu);
			for (uint32_t d = 0; d < 4; d++) {
				const int32_t oi = bi + beside[d][0], oj = bj + beside[d][1];
				if (oi < 0 || oj < 0 || oi >= (int32_t)grid.bu || oj >= (int32_t)grid.bv)
					continue;
				const uint32_t other = (uint32_t)oj * grid.bu + (uint32_t)oi;
				for (uint32_t n = slabs.roof_first[block]; n; n = slabs.roofs[n - 1].next)
					mesh->piece_info[slabs.roofs[n - 1].piece - 1].links[d] = roof_slab_find(&slabs, slabs.roofs[n - 1].root, other);
				for (uint32_t n = 1; n < BANDS; n++) {
					const uint32_t piece = slabs.floors[(size_t)n * blocks + block];
					if (piece)
						mesh->piece_info[piece - 1].links[d] = slabs.floors[(size_t)n * blocks + other];
				}
			}
		}
		free(columns);
		free(slabs.roofs);
		free(slabs.roof_first);
		free(slabs.floors);
		free(level);
		free(square);
		free(whole);
	}
	mesh_picture_origin = kept_origin;
	free(corner);
	free(on_edge);
	free(in);
	free(raw);
	free(high);
	free(roots);
	if (into)
		return;
	if (apart) {
		uint32_t outside = 0;
		for (uint32_t p = 0; p < mesh->part_count; p++)
			outside += mesh->parts[p].inner ? 0 : mesh->parts[p].index_count / 3;
		uint32_t far = outside / 4;
		far = far < 80 ? 80 : far > 3500 ? 3500 : far;
		count_pieces += mesh->piece_count;
		mesh_finish_pieces(mesh, far);
	} else {
		// A level roof and a plain wall need few of their cells' triangles.
		mesh_tidy(mesh, 0.02f);
		const uint32_t triangles = mesh_triangles(mesh);
		uint32_t far = triangles / 4;
		far = far < 80 ? 80 : far > 3500 ? 3500 : far;
		mesh_finish(mesh, 0, far);
	}
	object_place(mesh, vec3(0.0f, 0.0f, 0.0f), 0.0f, 1.0f, 0, NULL, 0.0f);
}

// An outline cut into triangles, an ear at a time; returns how many, their corners' numbers in out (room for
// 3 * (count - 2)).
static uint32_t triangulate(const float (*ring)[2], uint32_t count, uint32_t *out)
{
	uint32_t *const left = need(count * sizeof left[0]);
	double area = 0.0;
	for (uint32_t i = 0; i < count; i++) {
		left[i] = i;
		area += (double)ring[i][0] * ring[(i + 1) % count][1] - (double)ring[(i + 1) % count][0] * ring[i][1];
	}
	const float way_round = area >= 0.0 ? 1.0f : -1.0f;
	uint32_t remaining = count, made = 0, tries = 0;
	while (remaining > 3 && tries < remaining) {
		bool cut = false;
		for (uint32_t i = 0; i < remaining && !cut; i++) {
			const uint32_t ia = left[(i + remaining - 1) % remaining], ib = left[i], ic = left[(i + 1) % remaining];
			const float *const a = ring[ia], *const b = ring[ib], *const c = ring[ic];
			const float turn = ((b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0])) * way_round;
			if (turn <= 1e-7f)
				continue;
			bool empty = true;
			for (uint32_t n = 0; n < remaining && empty; n++) {
				const uint32_t ip = left[n];
				if (ip == ia || ip == ib || ip == ic)
					continue;
				const float *const p = ring[ip];
				const float d0 = ((b[0] - a[0]) * (p[1] - a[1]) - (b[1] - a[1]) * (p[0] - a[0])) * way_round;
				const float d1 = ((c[0] - b[0]) * (p[1] - b[1]) - (c[1] - b[1]) * (p[0] - b[0])) * way_round;
				const float d2 = ((a[0] - c[0]) * (p[1] - c[1]) - (a[1] - c[1]) * (p[0] - c[0])) * way_round;
				empty = !(d0 >= 0.0f && d1 >= 0.0f && d2 >= 0.0f);
			}
			if (!empty)
				continue;
			out[made * 3] = ia;
			out[made * 3 + 1] = ib;
			out[made * 3 + 2] = ic;
			made++;
			memmove(left + i, left + i + 1, (remaining - i - 1) * sizeof left[0]);
			remaining--;
			cut = true;
		}
		tries = cut ? 0 : tries + remaining;
	}
	if (remaining == 3) {
		out[made * 3] = left[0];
		out[made * 3 + 1] = left[1];
		out[made * 3 + 2] = left[2];
		made++;
	}
	free(left);
	return made;
}

// A building past the border: its outline raised to one height under the photograph of its roof, or, a house, a box
// under a roof of four slopes.
static void plain_build(const Lot *lot, Mesh *mesh)
{
	const Way *const way = lot->way;
	const float (*const ring)[2] = way ? (const float (*)[2])(survey.points + way->first) : NULL;
	const float ground = land_at(lot->mx, lot->mz);
	const float *const tint = STUCCO[hash((uint32_t)lot->id) % (sizeof STUCCO / sizeof STUCCO[0])];
	const Vec3 middle = vec3(lot->mx, 0.0f, lot->mz);
	const float wide = lot->hi_u - lot->lo_u, deep = lot->hi_v - lot->lo_v;
	if (lot->area < 520.0f && lot->tall < 9.5f && lot->fill > 0.7f) {
		const float rise = deep * 0.5f * 0.4f;
		const float eave = ground + fmaxf(2.4f, lot->tall - rise * 0.8f);
		const float over = 0.4f;
		const float mid_v = (lot->lo_v + lot->hi_v) * 0.5f;
		const float own[6][2] = { { lot->lo_u - over, lot->lo_v - over }, { lot->hi_u + over, lot->lo_v - over },
			{ lot->hi_u + over, lot->hi_v + over }, { lot->lo_u - over, lot->hi_v + over },
			{ lot->lo_u + fminf(deep, wide) * 0.5f, mid_v }, { lot->hi_u - fminf(deep, wide) * 0.5f, mid_v } };
		Vec3 p[6];
		for (uint32_t i = 0; i < 6; i++) {
			float x, z;
			lot_world(lot, own[i][0], own[i][1], &x, &z);
			p[i] = vec3(x, i < 4 ? eave : eave + rise, z);
		}
		roof_triangle(mesh, roof_photo, PHOTO, p[0], p[1], p[5]);
		roof_triangle(mesh, roof_photo, PHOTO, p[0], p[5], p[4]);
		roof_triangle(mesh, roof_photo, PHOTO, p[2], p[3], p[4]);
		roof_triangle(mesh, roof_photo, PHOTO, p[2], p[4], p[5]);
		roof_triangle(mesh, roof_photo, PHOTO, p[1], p[2], p[5]);
		roof_triangle(mesh, roof_photo, PHOTO, p[3], p[0], p[4]);
		const float box[4][2] = { { lot->lo_u, lot->lo_v }, { lot->hi_u, lot->lo_v }, { lot->hi_u, lot->hi_v },
			{ lot->lo_u, lot->hi_v } };
		for (uint32_t i = 0; i < 4; i++) {
			float ax, az, bx, bz;
			lot_world(lot, box[i][0], box[i][1], &ax, &az);
			lot_world(lot, box[(i + 1) % 4][0], box[(i + 1) % 4][1], &bx, &bz);
			const Vec3 a = vec3(ax, 0.0f, az), b = vec3(bx, 0.0f, bz);
			wall_quad(mesh, set_materials.stucco, tint, a, b, ground - 1.0f, ground - 1.0f, eave, eave,
				vec3_sub(vec3_scale(vec3_add(a, b), 0.5f), middle));
		}
		return;
	}
	if (lot->tall < 2.0f)
		return;
	if (!way) {
		// What the scan alone found has no outline: the box round it, under the photograph of its roof.
		const float head = ground + lot->roof;
		const float box[4][2] = { { lot->lo_u, lot->lo_v }, { lot->hi_u, lot->lo_v }, { lot->hi_u, lot->hi_v },
			{ lot->lo_u, lot->hi_v } };
		Vec3 p[4];
		for (uint32_t i = 0; i < 4; i++) {
			float x, z;
			lot_world(lot, box[i][0], box[i][1], &x, &z);
			p[i] = vec3(x, head, z);
		}
		const bool high_roof = lot->roof > 20.0f;
		roof_triangle(mesh, high_roof ? roof_plain : roof_photo, high_roof ? DECK : PHOTO, p[0], p[1], p[2]);
		roof_triangle(mesh, high_roof ? roof_plain : roof_photo, high_roof ? DECK : PHOTO, p[0], p[2], p[3]);
		for (uint32_t i = 0; i < 4; i++) {
			const Vec3 a = p[i], b = p[(i + 1) % 4];
			Vec3 outward = vec3_sub(vec3_scale(vec3_add(a, b), 0.5f), vec3(lot->mx, head, lot->mz));
			wall_quad(mesh, set_materials.stucco, tint, a, b, ground - 1.0f, ground - 1.0f, head, head, outward);
		}
		return;
	}
	if (way->count < 3)
		return;
	const float head = ground + lot->roof;
	uint32_t *const corners = need((size_t)way->count * 3 * sizeof corners[0]);
	const uint32_t made = triangulate(ring, way->count, corners);
	const bool plain_roof = lot->roof > 20.0f;
	for (uint32_t t = 0; t < made; t++) {
		Vec3 p[3];
		for (uint32_t k = 0; k < 3; k++)
			p[k] = vec3(ring[corners[t * 3 + k]][0], head, ring[corners[t * 3 + k]][1]);
		roof_triangle(mesh, plain_roof ? roof_plain : roof_photo, plain_roof ? DECK : PHOTO, p[0], p[1], p[2]);
	}
	free(corners);
	for (uint32_t i = 0; i < way->count; i++) {
		const Vec3 a = vec3(ring[i][0], 0.0f, ring[i][1]);
		const Vec3 b = vec3(ring[(i + 1) % way->count][0], 0.0f, ring[(i + 1) % way->count][1]);
		// Which side of this edge is outside: the one the outline doesn't hold.
		Vec3 outward = vec3(b.z - a.z, 0.0f, -(b.x - a.x));
		const float length = vec3_length(outward);
		if (length < 0.05f)
			continue;
		outward = vec3_scale(outward, 1.0f / length);
		if (way_holds(way, (a.x + b.x) * 0.5f + outward.x * 0.2f, (a.z + b.z) * 0.5f + outward.z * 0.2f))
			outward = vec3_scale(outward, -1.0f);
		wall_quad(mesh, set_materials.stucco, tint, a, b, ground - 1.0f, ground - 1.0f, head, head, outward);
	}
}

// A house inside the border: built in full (bake_house.c) where it stands, a mesh of its own, so that each can come
// apart by itself.
static void house_place(const Lot *lot)
{
	float wide = lot->hi_u - lot->lo_u, deep = lot->hi_v - lot->lo_v;
	wide = wide < 6.0f ? 6.0f : wide > 30.0f ? 30.0f : wide;
	deep = deep < 5.0f ? 5.0f : deep > 16.0f ? 16.0f : deep;
	const uint32_t storeys = lot->tall > 6.2f ? 2 : 1;
	const uint32_t kind = hash((uint32_t)lot->id) % 3;
	// Whole metres, so that the bays of its walls come out even.
	wide = roundf(wide);
	deep = roundf(deep);
	// Its front is the long side that looks at the nearest street.
	float least_street = 1e30f, sx = 0.0f, sz = 0.0f;
	for (uint32_t w = 0; w < survey.way_count; w++) {
		const Way *const street = &survey.ways[w];
		char text[32];
		if (street->closed || !way_tag(street, "highway", text, sizeof text))
			continue;
		if (street->low[0] > lot->mx + 150.0f || street->high[0] < lot->mx - 150.0f ||
			street->low[1] > lot->mz + 150.0f || street->high[1] < lot->mz - 150.0f)
			continue;
		for (uint32_t p = 0; p < street->count; p++) {
			const float *const at = survey.points[street->first + p];
			const float far = hypotf(at[0] - lot->mx, at[1] - lot->mz);
			if (far < least_street) {
				least_street = far;
				sx = at[0] - lot->mx;
				sz = at[1] - lot->mz;
			}
		}
	}
	const bool towards_low = -sx * lot->az + sz * lot->ax < 0.0f;
	const float mid_u = (lot->lo_u + lot->hi_u) * 0.5f, mid_v = (lot->lo_v + lot->hi_v) * 0.5f;
	// The house's own axes: its front wall's middle, the rest of it behind.
	float x, z;
	lot_world(lot, mid_u, towards_low ? mid_v - deep * 0.5f : mid_v + deep * 0.5f, &x, &z);
	const float yaw = atan2f(lot->az, lot->ax) + (towards_low ? 0.0f : PI);
	const float *const stucco = STUCCO[hash((uint32_t)lot->id + 7) % (sizeof STUCCO / sizeof STUCCO[0])];
	const House house = {
		.frame = { vec3(x, land_at(lot->mx, lot->mz) + 0.05f, z), yaw },
		.width = wide,
		.depth = deep,
		.door_a = wide * (kind == 1 ? 0.3f : 0.62f) - wide * 0.5f,
		.storeys = storeys,
		.stucco = { stucco[0], stucco[1], stucco[2] },
		.trim = { TRIM[0], TRIM[1], TRIM[2] },
		.roof_tint = { 0.80f, 0.70f, 0.62f },
		.door_tint = { 0.36f, 0.26f, 0.20f },
		.roof = kind == 2 ? set_materials.tiles_dark : set_materials.tiles,
		.seed = hash((uint32_t)lot->id),
	};
	char name[64];
	snprintf(name, sizeof name, "house_%lld", (long long)lot->id);
	const Vec3 kept = mesh_picture_origin;
	mesh_picture_origin = house.frame.origin;
	Mesh *const mesh = house_build(&house, name);
	mesh_picture_origin = kept;
	count_pieces += mesh->piece_count;
	mesh_finish_pieces(mesh, 420);
	object_place(mesh, vec3(0.0f, 0.0f, 0.0f), 0.0f, 1.0f, 0, NULL, 0.0f);
}

// The tiles' meshes of what stands past the border.
enum { TILES = 16 };
static Mesh *tiles[TILES][TILES];
static uint32_t count_full, count_houses, count_plain;

// Makes a building as where it stands asks: in full inside the border, a house or a building of its own; plain,
// in its tile's mesh, past it.
static void lot_build(const Lot *lot, bool open)
{
	if (lot->edge > -FULL_PAST) {
		if (!open && lot->area < 420.0f && lot->tall < 10.0f && lot->fill > 0.72f) {
			if (lot->tall >= 2.0f) {
				house_place(lot);
				count_houses++;
			}
		} else {
			levels_build(lot, open, NULL, 0.0f);
			count_full++;
		}
		return;
	}
	if (open)
		return;
	const uint32_t ti = (uint32_t)(lot->mx / (WORLD_SIZE / TILES));
	const uint32_t tj = (uint32_t)(lot->mz / (WORLD_SIZE / TILES));
	if (ti >= TILES || tj >= TILES)
		return;
	if (!tiles[tj][ti]) {
		char name[64];
		snprintf(name, sizeof name, "backdrop_%u_%u", (unsigned)ti, (unsigned)tj);
		tiles[tj][ti] = mesh_new(name);
		tiles[tj][ti]->placed = true;
	}
	const Vec3 kept = mesh_picture_origin;
	mesh_picture_origin = vec3(lot->mx, 0.0f, lot->mz);
	// What the scan alone found, large and not a box, keeps its shape in coarse cells.
	if (!lot->way && lot->area > 700.0f && lot->fill < 0.75f)
		levels_build(lot, false, tiles[tj][ti], 4.0f);
	else
		plain_build(lot, tiles[tj][ti]);
	mesh_picture_origin = kept;
	count_plain++;
}

// What looking at the place told that no survey says: the building that holds each of these spots, degrees north
// and east, is a place cars are parked in, floor over floor.
static const double PARKING[][2] = { { 36.135748, -115.084879 } };

static void buildings_build(void)
{
	built = need((size_t)CELLS * CELLS);
	town = need((size_t)TOWN * TOWN * sizeof town[0]);
	int64_t tallest_id = 0;
	float tallest = 0.0f;
	uint32_t outlined = 0;
	for (uint32_t w = 0; w < survey.way_count; w++) {
		const Way *const way = &survey.ways[w];
		char kind[48];
		if (!way->closed || way->count < 3 || fabsf(way->area) < 12.0f || !way_tag(way, "building", kind, sizeof kind) ||
			!strcmp(kind, "no"))
			continue;
		Lot lot;
		if (!lot_measure(way, &lot) || lot.edge < -RING)
			continue;
		// The cells this outline holds.
		for (float z = floorf(way->low[1]) + 0.5f; z < way->high[1]; z += 1.0f) {
			for (float x = floorf(way->low[0]) + 0.5f; x < way->high[0]; x += 1.0f) {
				if (!way_holds(way, x, z))
					continue;
				const int32_t cell = cell_of(x, z);
				if (cell >= 0)
					built[cell] = 1;
				const int32_t at = town_cell(x, z);
				if (at >= 0)
					town[at] = TOWN_WAY;
			}
		}
		if (lot.tall > tallest) {
			tallest = lot.tall;
			tallest_id = way->id;
		}
		char parked[32];
		lot.parking = !strcmp(kind, "parking") || way_tag(way, "parking", parked, sizeof parked);
		for (uint32_t n = 0; n < sizeof PARKING / sizeof PARKING[0]; n++) {
			float x, z;
			survey_place(PARKING[n][0], PARKING[n][1], &x, &z);
			lot.parking = lot.parking || way_holds(way, x, z);
		}
		lot_build(&lot, !strcmp(kind, "roof") || !strcmp(kind, "carport"));
		outlined++;
	}

	// What stands that OpenStreetMap has no outline of: cells where the scan's top is a storey over the ground and the
	// near infrared sees no leaves, gathered where they touch.
	const float first = MIDDLE - TOWN_REACH;
	uint8_t *const stands = need((size_t)TOWN * TOWN);
	#pragma omp parallel for schedule(static)
	for (int32_t j = 0; j < TOWN; j++) {
		for (int32_t i = 0; i < TOWN; i++) {
			const size_t k = (size_t)j * TOWN + i;
			const float x = first + (float)i + 0.5f, z = first + (float)j + 0.5f;
			stands[k] = !town[k] && survey_top(x, z) >= 2.5f && survey_plants(x, z) < 0.22f;
		}
	}
	uint32_t *const stack = need((size_t)TOWN * TOWN * sizeof stack[0]);
	uint32_t labels = 0, scanned = 0, rough_left = 0;
	for (size_t seed = 0; seed < (size_t)TOWN * TOWN; seed++) {
		if (!stands[seed])
			continue;
		// This building's cells, kept in the stack as they are found.
		const uint32_t label = ++labels;
		uint32_t count = 0, next = 0;
		stack[count++] = (uint32_t)seed;
		stands[seed] = 0;
		town[seed] = label;
		while (next < count) {
			const uint32_t k = stack[next++];
			const uint32_t i = k % TOWN, j = k / TOWN;
			const uint32_t beside[4] = { k - 1, k + 1, k - TOWN, k + TOWN };
			const bool there[4] = { i > 0, i + 1 < TOWN, j > 0, j + 1 < TOWN };
			for (uint32_t s = 0; s < 4; s++) {
				if (there[s] && stands[beside[s]]) {
					stands[beside[s]] = 0;
					town[beside[s]] = label;
					stack[count++] = beside[s];
				}
			}
		}
		if (count < 50) {
			// Too small for a building: a lorry, a sign, a bare tree.
			for (uint32_t n = 0; n < count; n++)
				town[stack[n]] = 0;
			continue;
		}
		// A clump of bare trees or palms stands as high as a building, but its top is rough where a roof's is even:
		// how far each cell's height is from its four neighbours' average tells them apart. A thing with no cell
		// that has all four is a wall or a fence.
		{
			double rough = 0.0;
			uint32_t rough_count = 0;
			const uint32_t stride = count / 2000 + 1;
			for (uint32_t n = 0; n < count; n += stride) {
				const uint32_t k = stack[n];
				const uint32_t i = k % TOWN, j = k / TOWN;
				if (i == 0 || j == 0 || i + 1 >= TOWN || j + 1 >= TOWN || town[k - 1] != label || town[k + 1] != label ||
					town[k - TOWN] != label || town[k + TOWN] != label)
					continue;
				const float x = first + (float)i + 0.5f, z = first + (float)j + 0.5f;
				// A cell is rough if it stands a third of a metre off its four neighbours' average: most of a tree's are,
				// and of a building only those along a step of its roof.
				rough += fabs((double)survey_top(x, z) - 0.25 * ((double)survey_top(x - 1.0f, z) + survey_top(x + 1.0f, z) +
					survey_top(x, z - 1.0f) + survey_top(x, z + 1.0f))) > 0.3 ? 1.0 : 0.0;
				rough_count++;
			}
			if (!rough_count || rough / (double)rough_count > 0.5) {
				for (uint32_t n = 0; n < count; n++)
					town[stack[n]] = 0;
				rough_left++;
				continue;
			}
		}
		Lot lot = { .way = NULL, .label = label, .id = (int64_t)label, .area = (float)count };
		double sum_x = 0.0, sum_z = 0.0, c4 = 0.0, s4 = 0.0;
		static float heights[4096];
		uint32_t height_count = 0;
		const uint32_t stride = count / 4096 + 1;
		for (uint32_t n = 0; n < count; n++) {
			const uint32_t k = stack[n];
			const float x = first + (float)(k % TOWN) + 0.5f, z = first + (float)(k / TOWN) + 0.5f;
			sum_x += x;
			sum_z += z;
			if (n % stride == 0 && height_count < 4096)
				heights[height_count++] = survey_top(x, z);
			// Which way its walls run, from the way the scan's heights fall off at its edge.
			const bool edge = k % TOWN == 0 || k % TOWN == TOWN - 1 || k / TOWN == 0 || k / TOWN == TOWN - 1 ||
				town[k - 1] != label || town[k + 1] != label || town[k - TOWN] != label || town[k + TOWN] != label;
			if (!edge)
				continue;
			const float gx = survey_top(x + 1.0f, z) - survey_top(x - 1.0f, z);
			const float gz = survey_top(x, z + 1.0f) - survey_top(x, z - 1.0f);
			float steep = hypotf(gx, gz);
			if (steep < 0.5f)
				continue;
			steep = steep > 8.0f ? 8.0f : steep;
			const float angle = atan2f(gz, gx);
			c4 += steep * cosf(4.0f * angle);
			s4 += steep * sinf(4.0f * angle);
		}
		lot.mx = (float)(sum_x / count);
		lot.mz = (float)(sum_z / count);
		lot.edge = survey_border_distance(lot.mx, lot.mz);
		if (lot.edge < -RING) {
			for (uint32_t n = 0; n < count; n++)
				town[stack[n]] = 0;
			continue;
		}
		float turn = atan2f((float)s4, (float)c4) / 4.0f;
		for (uint32_t pass = 0; pass < 2; pass++) {
			lot.ax = cosf(turn);
			lot.az = sinf(turn);
			lot.lo_u = lot.lo_v = 1e30f;
			lot.hi_u = lot.hi_v = -1e30f;
			for (uint32_t n = 0; n < count; n++) {
				const float x = first + (float)(stack[n] % TOWN) + 0.5f, z = first + (float)(stack[n] / TOWN) + 0.5f;
				const float u = x * lot.ax + z * lot.az;
				const float v = -x * lot.az + z * lot.ax;
				lot.lo_u = fminf(lot.lo_u, u - 0.5f);
				lot.hi_u = fmaxf(lot.hi_u, u + 0.5f);
				lot.lo_v = fminf(lot.lo_v, v - 0.5f);
				lot.hi_v = fmaxf(lot.hi_v, v + 0.5f);
			}
			if (lot.hi_u - lot.lo_u >= lot.hi_v - lot.lo_v)
				break;
			turn += PI / 2.0f;
		}
		lot.fill = lot.area / ((lot.hi_u - lot.lo_u) * (lot.hi_v - lot.lo_v));
		qsort(heights, height_count, sizeof heights[0], by_height);
		lot.tall = heights[(uint32_t)((float)(height_count - 1) * 0.9f)];
		lot.roof = heights[height_count / 2];
		for (uint32_t n = 0; n < count; n++) {
			const int32_t cell = cell_of(first + (float)(stack[n] % TOWN) + 0.5f, first + (float)(stack[n] / TOWN) + 0.5f);
			if (cell >= 0)
				built[cell] = 1;
		}
		if (lot.tall > tallest) {
			tallest = lot.tall;
			tallest_id = -(int64_t)label;
		}
		for (uint32_t n = 0; n < sizeof PARKING / sizeof PARKING[0]; n++) {
			float x, z;
			survey_place(PARKING[n][0], PARKING[n][1], &x, &z);
			lot.parking = lot.parking || lot_holds(&lot, x, z);
		}
		lot_build(&lot, false);
		scanned++;
	}
	free(stack);
	free(stands);

	uint32_t tile_count = 0;
	for (uint32_t j = 0; j < TILES; j++) {
		for (uint32_t i = 0; i < TILES; i++) {
			if (!tiles[j][i] || !mesh_triangles(tiles[j][i]))
				continue;
			mesh_finish(tiles[j][i], 0, 0);
			object_place(tiles[j][i], vec3(0.0f, 0.0f, 0.0f), 0.0f, 1.0f, PACK_BACKDROP, NULL, 0.0f);
			tile_count++;
		}
	}
	printf("bake: %u things the scan found stand as high as a building but are too rough or too thin to be one, and are "
		"left out\n", (unsigned)rough_left);
	printf("bake: %u buildings have OpenStreetMap's outline and %u more the scan alone found; %u are built in full and "
		"%u are houses, inside the border, and come apart in %u pieces; %u plain ones stand round it in %u tiles; the "
		"tallest (%lld) stands %.1f m\n", (unsigned)outlined, (unsigned)scanned, (unsigned)count_full, (unsigned)count_houses,
		(unsigned)count_pieces, (unsigned)count_plain, (unsigned)tile_count, (long long)tallest_id, (double)tallest);
}

// Trees

static void trees_place(const char *assets)
{
	static const char *const names[] = { "tree_small_02", "island_tree_02", "quiver_tree_01" };
	enum { KINDS = sizeof names / sizeof names[0] };
	Mesh *kinds[KINDS];
	float heights[KINDS];
	for (uint32_t k = 0; k < KINDS; k++) {
		Mesh *made[1];
		if (model_load(assets, names[k], false, 512, 256, 0.04f, made, 1) != 1)
			fail("the model %s isn't one thing", names[k]);
		kinds[k] = made[0];
		mesh_bounds(kinds[k]);
		heights[k] = kinds[k]->high[1] - kinds[k]->low[1];
		// A tree sways more the higher up it.
		for (uint32_t p = 0; p < kinds[k]->part_count; p++) {
			Part *const part = &kinds[k]->parts[p];
			for (uint32_t v = 0; v < part->vertex_count; v++) {
				const float up = (part->vertices[v].p[1] - kinds[k]->low[1]) / heights[k];
				part->vertices[v].marks[MARK_SWAY] = (uint8_t)(255.0f * clamp01(up * up) * 0.6f);
			}
		}
		mesh_finish(kinds[k], 5000, 360);
		printf("bake: the tree %s stands %.1f m\n", names[k], (double)heights[k]);
	}
	// A tree is where the scan's top is the highest for three metres round and the near infrared says a plant.
	const float first = MIDDLE - NEAR_REACH;
	typedef struct {
		float x, z, height;
	} Tree;
	Tree *trees = NULL;
	uint32_t count = 0;
	for (int32_t j = 3; j < CELLS - 3; j++) {
		for (int32_t i = 3; i < CELLS - 3; i++) {
			const size_t k = (size_t)j * CELLS + i;
			const float h = tops[k];
			if (h < 2.5f || h > 24.0f || built[k])
				continue;
			const float x = first + (float)i + 0.5f, z = first + (float)j + 0.5f;
			if (survey_border_distance(x, z) < -TREES_PAST || survey_plants(x, z) < 0.22f)
				continue;
			bool highest = true;
			for (int32_t dj = -3; dj <= 3 && highest; dj++)
				for (int32_t di = -3; di <= 3 && highest; di++) {
					const float other = tops[(size_t)(j + dj) * CELLS + i + di];
					highest = other < h || (other == h && (dj > 0 || (dj == 0 && di >= 0))) || built[(size_t)(j + dj) * CELLS + i + di];
				}
			if (!highest)
				continue;
			trees = regrow(trees, (count + 1) * sizeof trees[0]);
			trees[count++] = (Tree){ x, z, h };
		}
	}
	uint32_t placed = 0;
	for (uint32_t t = 0; t < count; t++) {
		bool crowded = false;
		for (uint32_t o = 0; o < t && !crowded; o++)
			crowded = trees[o].height > 0.0f && hypotf(trees[o].x - trees[t].x, trees[o].z - trees[t].z) < 4.0f;
		if (crowded) {
			trees[t].height = 0.0f;
			continue;
		}
		uint32_t seed = hash((uint32_t)(trees[t].x * 7.0f) * 7919u + (uint32_t)(trees[t].z * 7.0f));
		const uint32_t kind = seed % KINDS;
		const float scale = trees[t].height / heights[kind] * random_between(&seed, 0.92f, 1.08f);
		object_place(kinds[kind], vec3(trees[t].x, land_at(trees[t].x, trees[t].z) - 0.05f, trees[t].z),
			random_between(&seed, 0.0f, 2.0f * PI), scale, PACK_SWAYS, NULL, 420.0f);
		placed++;
	}
	free(trees);
	printf("bake: %u trees stand where the scan and the near infrared find them\n", (unsigned)placed);
}

// Everything

void city_build(const char *assets, float (*height)(float x, float z), PackHeader *header)
{
	land_at = height;
	set_ground = height(MIDDLE, MIDDLE);
	SetMaterials *const m = &set_materials;
	m->asphalt = material_load(assets, "asphalt_02", 1024, 512, 3.0f, 0.22f, 28.0f, 1.0f);
	m->concrete = material_load(assets, "brushed_concrete", 1024, 512, 2.5f, 0.12f, 18.0f, 1.0f);
	m->sand = material_load(assets, "gravelly_sand", 1024, 512, 2.48f, 0.05f, 10.0f, 1.0f);
	m->stony = material_load(assets, "dry_ground_rocks", 512, 512, 4.0f, 0.05f, 10.0f, 1.0f);
	m->gravel = material_load(assets, "gravel_floor_02", 512, 512, 2.0f, 0.08f, 12.0f, 1.0f);
	m->dry_grass = material_load(assets, "withered_grass", 512, 256, 2.0f, 0.03f, 8.0f, 1.0f);
	m->grass = material_load(assets, "leafy_grass", 512, 256, 2.0f, 0.04f, 8.0f, 1.0f);
	m->burned = material_load(assets, "burned_ground_01", 512, 256, 2.0f, 0.06f, 10.0f, 1.0f);
	m->stucco = material_load(assets, "white_stucco", 1024, 512, 2.0f, 0.05f, 10.0f, 1.0f);
	m->tiles = material_load(assets, "clay_roof_tiles_02", 512, 512, 2.5f, 0.14f, 20.0f, 1.0f);
	m->tiles_dark = material_load(assets, "clay_roof_tiles_03", 512, 512, 2.6f, 0.14f, 20.0f, 1.0f);
	m->block = material_load(assets, "concrete_block_wall", 512, 512, 2.0f, 0.06f, 12.0f, 1.0f);
	m->shutter = material_load(assets, "painted_metal_shutter", 512, 256, 2.0f, 0.30f, 40.0f, 1.0f);
	m->planks = material_load(assets, "dark_wooden_planks", 512, 256, 2.0f, 0.12f, 20.0f, 1.0f);
	m->drywall = material_load(assets, "beige_wall_001", 256, 64, 3.0f, 0.04f, 10.0f, 0.5f);
	m->board = material_load(assets, "oriented_strand_board", 256, 128, 2.5f, 0.06f, 12.0f, 1.0f);
	m->armour = material_load(assets, "green_metal_rust", 512, 512, 1.6f, 0.35f, 36.0f, 1.0f);
	m->rust = material_load(assets, "rusty_metal_02", 512, 256, 1.2f, 0.25f, 24.0f, 1.0f);
	Picture pane = picture_new(4, 4);
	for (uint32_t i = 0; i < 16; i++) {
		pane.rgba[i * 4] = 38;
		pane.rgba[i * 4 + 1] = 46;
		pane.rgba[i * 4 + 2] = 52;
		pane.rgba[i * 4 + 3] = 255;
	}
	m->glass = material_add("glass", texture_add(pane, PACK_DXT1), PACK_NONE, PACK_GLASS, 1.0f, 200.0f, 0.0f, 1.0f);
	roof_plain = m->gravel;

	ground_build(assets, header);
	sky_build(assets, header);
	buildings_build();
	trees_place(assets);

	// The border, and the start: the open ground nearest the border's middle.
	if (survey.border_count > PACK_BORDER_MAX)
		fail("the border has %u corners, more than the pack's %u", (unsigned)survey.border_count, PACK_BORDER_MAX);
	header->border_count = survey.border_count;
	float bx = 0.0f, bz = 0.0f;
	light_cover_low[0] = light_cover_low[2] = 1e30f;
	light_cover_high[0] = light_cover_high[2] = -1e30f;
	for (uint32_t i = 0; i < survey.border_count; i++) {
		header->border[i][0] = survey.border[i][0];
		header->border[i][1] = survey.border[i][1];
		bx += survey.border[i][0] / (float)survey.border_count;
		bz += survey.border[i][1] / (float)survey.border_count;
		light_cover_low[0] = fminf(light_cover_low[0], survey.border[i][0] - 25.0f);
		light_cover_low[2] = fminf(light_cover_low[2], survey.border[i][1] - 25.0f);
		light_cover_high[0] = fmaxf(light_cover_high[0], survey.border[i][0] + 25.0f);
		light_cover_high[2] = fmaxf(light_cover_high[2], survey.border[i][1] + 25.0f);
	}
	light_cover_low[1] = 1e30f;
	light_cover_high[1] = -1e30f;
	for (float z = light_cover_low[2]; z <= light_cover_high[2]; z += 8.0f) {
		for (float x = light_cover_low[0]; x <= light_cover_high[0]; x += 8.0f) {
			light_cover_low[1] = fminf(light_cover_low[1], height(x, z));
			light_cover_high[1] = fmaxf(light_cover_high[1], height(x, z));
		}
	}
	// The start: open ground well inside the border with the most room round it, not far from the border's middle,
	// looking at the tallest thing inside the border.
	float start_x = bx, start_z = bz;
	float best = -1e30f;
	for (float z = light_cover_low[2]; z <= light_cover_high[2]; z += 6.0f) {
		for (float x = light_cover_low[0]; x <= light_cover_high[0]; x += 6.0f) {
			if (survey_border_distance(x, z) < 40.0f || cell_of(x, z) < 0)
				continue;
			float room = 60.0f;
			for (float dz = -60.0f; dz <= 60.0f; dz += 3.0f) {
				for (float dx = -60.0f; dx <= 60.0f; dx += 3.0f) {
					const float far = hypotf(dx, dz);
					if (far >= room)
						continue;
					const int32_t at = cell_of(x + dx, z + dz);
					if (at < 0 || built[at] || tops[at] > 2.0f)
						room = far;
				}
			}
			const float score = room - 0.12f * hypotf(x - bx, z - bz);
			if (room >= 9.0f && score > best) {
				best = score;
				start_x = x;
				start_z = z;
			}
		}
	}
	header->start[0] = start_x;
	header->start[1] = height(start_x, start_z);
	header->start[2] = start_z;
	// The tallest thing inside the border: the highest place whose neighbours are as high.
	float landmark_tall = 0.0f;
	float landmark[2] = { bx, bz };
	for (float z = light_cover_low[2]; z <= light_cover_high[2]; z += 4.0f) {
		for (float x = light_cover_low[0]; x <= light_cover_high[0]; x += 4.0f) {
			if (survey_border_distance(x, z) < 0.0f)
				continue;
			float least = 1e30f;
			for (uint32_t k = 0; k < 5; k++) {
				static const float round[5][2] = { { 0.0f, 0.0f }, { 4.0f, 0.0f }, { -4.0f, 0.0f }, { 0.0f, 4.0f }, { 0.0f, -4.0f } };
				const int32_t at = cell_of(x + round[k][0], z + round[k][1]);
				least = fminf(least, at >= 0 ? tops[at] : 0.0f);
			}
			if (least > landmark_tall) {
				landmark_tall = least;
				landmark[0] = x;
				landmark[1] = z;
			}
		}
	}
	header->start_yaw = landmark_tall > 0.0f ? atan2f(landmark[1] - start_z, landmark[0] - start_x) : 0.0f;
	printf("bake: the border's middle is at %.0f, %.0f; the start is on open ground at %.0f, %.0f, %.1f m up, looking at "
		"what stands %.0f m tall at %.0f, %.0f\n", (double)bx, (double)bz, (double)start_x, (double)start_z,
		(double)header->start[1], (double)landmark_tall, (double)landmark[0], (double)landmark[1]);
}
