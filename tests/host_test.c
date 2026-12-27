// What of Action runs anywhere, checked on the build's machine before the console has to: the island as the build
// bakes it, and the two radii, for many eyes, radii and views. A piece of ground drawn twice, left out, or meeting
// its neighbour out of step is a hole or a seam on the screen, and here it is a line of text instead.
//
//   cc -std=gnu17 -O2 -Wall -Wextra -Werror tests/host_test.c src/world.c -lm -o host_test && ./host_test

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/world.h"

static uint32_t passed_count;
static uint32_t failed_count;

static void check(const char *name, bool passed)
{
	(void)printf("%s: %s\n", passed ? "PASS" : "FAIL", name);
	passed_count += passed;
	failed_count += !passed;
}

static uint32_t random_state = 0x2545F491u;

// 0 to 1.
static float random_unit(void)
{
	random_state = random_state * 1664525u + 1013904223u;
	return (float)(random_state >> 8) * (1.0f / 16777216.0f);
}

static Mat4 view_clip(Vec3 eye, float yaw, float pitch)
{
	const Vec3 forward = vec3(cosf(pitch) * cosf(yaw), sinf(pitch), cosf(pitch) * sinf(yaw));
	const Mat4 look = mat4_look(eye, forward);
	const Mat4 perspective = mat4_perspective(0.96f, 16.0f / 9.0f, 0.25f, 6000.0f);
	return mat4_multiply(&perspective, &look);
}

static void check_land(const float *land, const World *world)
{
	// The mountains ring the map and stand highest at its edge, so the edge is the skyline.
	bool edge_high = true;
	for (uint32_t i = 0; i < WORLD_SAMPLES; i++) {
		const size_t last = (size_t)WORLD_CELLS * WORLD_SAMPLES;
		const float least = WORLD_SET_GROUND + 20.0f;
		edge_high = edge_high && land[i] > least && land[last + i] > least && land[(size_t)i * WORLD_SAMPLES] > least &&
			land[(size_t)i * WORLD_SAMPLES + WORLD_CELLS] > least;
	}
	check("the map's edge stands over the valley all round, so nothing is seen past it", edge_high);
	float highest = 0.0f;
	float lowest = 1e9f;
	for (size_t i = 0; i < (size_t)WORLD_SAMPLES * WORLD_SAMPLES; i++) {
		highest = world->heights[i] > highest ? world->heights[i] : highest;
		lowest = world->heights[i] < lowest ? world->heights[i] : lowest;
	}
	(void)printf("the land runs from %.2f m to %.2f m; a player starts at %.1f, %.1f, %.1f\n", (double)lowest,
		(double)highest, (double)world->spawn.x, (double)world->spawn.y, (double)world->spawn.z);
	check("the mountains stand between 100 m and 250 m at their highest, within what the baked heights hold",
		highest > 100.0f && highest < 250.0f);
	check("no ground lies under 30 m, so the baked heights lose none of it", lowest > 30.0f);
	// The set's ground lies sunk under the set and level just outside it.
	const float in = world_height(world, WORLD_SET_X + 10.0f, WORLD_SET_Z + 10.0f);
	const float out = world_height(world, WORLD_SET_X, WORLD_SET_Z + WORLD_SET_HALF_Z + 6.0f);
	check("the land lies sunk under the set and level beside it",
		fabsf(in - (WORLD_SET_GROUND - WORLD_SET_SINK)) < 0.01f && fabsf(out - WORLD_SET_GROUND) < 0.01f);
	bool never_over = true;
	for (float x = WORLD_SET_X - 110.0f; x <= WORLD_SET_X + 110.0f; x += 0.5f)
		for (float z = WORLD_SET_Z - 110.0f; z <= WORLD_SET_Z + 110.0f; z += 0.5f)
			if (world_set_sunk(x, z) && world_height(world, x, z) > WORLD_SET_GROUND + 0.01f)
				never_over = false;
	check("the land never stands over the set's own ground", never_over);
	bool boxes = true;
	for (uint32_t level = 0; level + 1 < WORLD_LEVELS; level++)
		boxes = boxes && world->across[level] < world->across[level + 1];
	check("each level's pieces are longer across than the level's below", boxes);
}

static void check_pictures(const float *land)
{
	const size_t map_texels = (size_t)WORLD_MAP_TEXELS * WORLD_MAP_TEXELS;
	uint32_t *const normals = malloc(map_texels * sizeof(uint32_t));
	uint32_t *const colours = malloc(map_texels * sizeof(uint32_t));
	const bool painted = normals && colours && world_paint(land, normals, colours);
	check("the pictures are painted", painted);
	if (painted) {
		size_t stony = 0;
		size_t lit = 0;
		size_t shaded = 0;
		for (size_t i = 0; i < map_texels; i++) {
			stony += (normals[i] >> 24) > 128;
			lit += (colours[i] >> 24) > 200;
			shaded += (colours[i] >> 24) < 50;
		}
		(void)printf("of the map %.0f%% is stony, %.0f%% sees the sun and %.1f%% is in a hill's shadow\n",
			100.0 * (double)stony / (double)map_texels, 100.0 * (double)lit / (double)map_texels,
			100.0 * (double)shaded / (double)map_texels);
		check("some of the map is stony and some is sand", stony > map_texels / 50 && stony < map_texels * 9 / 10);
		check("most of the map sees the sun and some of it is in shadow", lit > map_texels / 2 && shaded > 0);
		// By the set the sand is the picture's own colour, as the set's own ground is.
		const size_t by_set = (size_t)((WORLD_SET_Z + WORLD_SET_HALF_Z + 4.0f) * (float)WORLD_MAP_TEXELS / (float)WORLD_CELLS) *
			WORLD_MAP_TEXELS + (size_t)(WORLD_SET_X * (float)WORLD_MAP_TEXELS / (float)WORLD_CELLS);
		const uint32_t tint = colours[by_set];
		check("by the set the sand keeps its own colour",
			(tint >> 16 & 0xFF) >= 127 && (tint >> 16 & 0xFF) <= 129 && (tint & 0xFF) >= 127 && (tint & 0xFF) <= 129);
	}
	free(normals);
	free(colours);
}

static void check_radii(const World *world)
{
	static const float settings[][2] = {
		{ 50.0f, 15.0f }, { 10.0f, 2.0f }, { 20.0f, 20.0f }, { 35.0f, 8.0f },
		{ 80.0f, 30.0f }, { 120.0f, 12.0f }, { 200.0f, 60.0f },
	};
	enum {
		SETTINGS = sizeof settings / sizeof settings[0],
		EYES = 160,
	};
	WorldPatch *const patches = malloc((size_t)WORLD_PATCHES_MAX * sizeof(WorldPatch));
	if (!patches) {
		check("memory for a selection", false);
		return;
	}
	for (uint32_t s = 0; s < SETTINGS; s++) {
		WorldRanges ranges;
		world_ranges(world, settings[s][0], settings[s][1], &ranges);
		bool ordered = ranges.reach[0] == settings[s][0];
		for (uint32_t level = 0; level < WORLD_LEVELS; level++) {
			ordered = ordered && ranges.start[level] <= ranges.reach[level];
			if (level > 0)
				ordered = ordered && ranges.start[level] > ranges.reach[level - 1];
		}
		(void)printf("near radius %.0f m, blend %.0f m: the levels reach %.0f, %.0f, %.0f, %.0f, %.0f, %.0f m\n",
			(double)settings[s][0], (double)settings[s][1], (double)ranges.reach[0], (double)ranges.reach[1],
			(double)ranges.reach[2], (double)ranges.reach[3], (double)ranges.reach[4], (double)ranges.reach[5]);
		uint32_t sound = 0;
		uint32_t culled_sound = 0;
		uint32_t most = 0;
		uint32_t most_in_view = 0;
		char first_why[160] = "";
		for (uint32_t n = 0; n < EYES; n++) {
			// Most eyes stand or fly over the map; some are high, and some are off it.
			Vec3 eye = vec3(random_unit() * 1400.0f - 188.0f, 0.0f, random_unit() * 1400.0f - 188.0f);
			const float over = n % 4 == 0 ? random_unit() * 600.0f : n % 4 == 1 ? random_unit() * 40.0f : 1.7f;
			eye.y = world_height(world, eye.x, eye.z) + over;
			if (n == 0)
				eye = vec3_add(world->spawn, vec3(0.0f, 1.7f, 0.0f));
			char why[160] = "";
			const uint32_t count = world_select(world, &ranges, eye, NULL, patches);
			most = count > most ? count : most;
			const bool whole = count < WORLD_PATCHES_MAX && world_check(world, &ranges, eye, patches, count, why, sizeof why);
			sound += whole;
			if (!whole && !first_why[0])
				(void)snprintf(first_why, sizeof first_why, "eye %.1f, %.1f, %.1f: %s", (double)eye.x, (double)eye.y,
					(double)eye.z, why);
			const Mat4 clip = view_clip(eye, random_unit() * 6.2831853f, random_unit() * 2.4f - 1.2f);
			WorldFrustum frustum;
			world_frustum(&clip, 0.0f, &frustum);
			const uint32_t in_view = world_select(world, &ranges, eye, &frustum, patches);
			most_in_view = in_view > most_in_view ? in_view : most_in_view;
			const bool culled = in_view <= count &&
				world_check_culled(world, &ranges, eye, &frustum, patches, in_view, why, sizeof why);
			culled_sound += culled;
			if (!culled && !first_why[0])
				(void)snprintf(first_why, sizeof first_why, "eye %.1f, %.1f, %.1f in view: %s", (double)eye.x,
					(double)eye.y, (double)eye.z, why);
		}
		if (first_why[0])
			(void)printf("the first that failed: %s\n", first_why);
		(void)printf("the most pieces an eye drew was %u, and %u in view\n", (unsigned)most, (unsigned)most_in_view);
		char name[200];
		(void)snprintf(name, sizeof name, "near radius %.0f m, blend %.0f m: each level starts to slide past the one below",
			(double)settings[s][0], (double)settings[s][1]);
		check(name, ordered);
		(void)snprintf(name, sizeof name,
			"near radius %.0f m, blend %.0f m: %u eyes each draw all the map once, its levels meeting in step",
			(double)settings[s][0], (double)settings[s][1], (unsigned)EYES);
		check(name, sound == EYES);
		(void)snprintf(name, sizeof name,
			"near radius %.0f m, blend %.0f m: %u views leave out only what they can't see", (double)settings[s][0],
			(double)settings[s][1], (unsigned)EYES);
		check(name, culled_sound == EYES);
	}
	// A selection the check must refuse: one piece taken out leaves a hole, and one a level too coarse a seam.
	WorldRanges ranges;
	world_ranges(world, 50.0f, 15.0f, &ranges);
	const Vec3 eye = vec3_add(world->spawn, vec3(0.0f, 1.7f, 0.0f));
	char why[160] = "";
	const uint32_t count = world_select(world, &ranges, eye, NULL, patches);
	check("a selection with a piece taken out is refused",
		count > 1 && !world_check(world, &ranges, eye, patches + 1, count - 1, why, sizeof why));
	WorldRanges early = ranges;
	early.start[1] = ranges.reach[0] - 10.0f;
	early.scale[1] = 1.0f / (early.reach[1] - early.start[1]);
	check("levels that slide too early are refused", !world_check(world, &early, eye, patches, count, why, sizeof why));
	(void)printf("refused with: %s\n", why);
	free(patches);
}

int main(void)
{
	float *const land = world_make_land();
	uint8_t *const packed = malloc(WORLD_HEIGHTS_BYTES);
	static World world;
	if (!land || !packed) {
		(void)printf("FAIL: memory for the land\n");
		return 1;
	}
	world_pack_heights(land, packed);
	if (!world_create(&world, packed)) {
		(void)printf("FAIL: memory for the world\n");
		return 1;
	}
	check_land(land, &world);
	check_pictures(land);
	check_radii(&world);
	world_free(&world);
	free(packed);
	free(land);
	(void)printf("checks: %u passed, %u failed\n", (unsigned)passed_count, (unsigned)failed_count);
	return failed_count ? 1 : 0;
}
