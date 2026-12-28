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

// The land here is world_make_land's, rolling ground to try the code on: the game's own is the real ground, which
// the build measures and bakes.
static void check_land(const float *land, const World *world)
{
	float highest = 0.0f;
	float lowest = 1e9f;
	float lost = 0.0f;
	for (size_t i = 0; i < (size_t)WORLD_SAMPLES * WORLD_SAMPLES; i++) {
		highest = world->heights[i] > highest ? world->heights[i] : highest;
		lowest = world->heights[i] < lowest ? world->heights[i] : lowest;
		lost = fmaxf(lost, fabsf(world->heights[i] - land[i]));
	}
	(void)printf("the land runs from %.2f m to %.2f m; the map's middle is at %.1f, %.1f, %.1f\n", (double)lowest,
		(double)highest, (double)world->spawn.x, (double)world->spawn.y, (double)world->spawn.z);
	check("the land lies within what the packed heights hold", lowest > 1.0f && highest < 250.0f);
	check("packing the heights loses less than a centimetre of any", lost < 0.01f);
	// A height is asked for in metres, though a cell is four of them.
	const size_t corner = (size_t)300 * WORLD_SAMPLES + 200;
	const float at_corner = world_height(world, 200.0f * WORLD_CELL, 300.0f * WORLD_CELL);
	const float between = world_height(world, 200.5f * WORLD_CELL, 300.0f * WORLD_CELL);
	check("a corner's height is the land's there, and halfway to the next is halfway between",
		fabsf(at_corner - world->heights[corner]) < 0.001f &&
			fabsf(between - (world->heights[corner] + world->heights[corner + 1]) * 0.5f) < 0.001f);
	check("the map's middle is on the ground",
		fabsf(world->spawn.y - world_height(world, WORLD_SIZE * 0.5f, WORLD_SIZE * 0.5f)) < 0.001f &&
			world->spawn.x == WORLD_SIZE * 0.5f);
	bool boxes = true;
	for (uint32_t level = 0; level + 1 < WORLD_LEVELS; level++)
		boxes = boxes && world->across[level] < world->across[level + 1];
	check("each level's pieces are longer across than the level's below", boxes);
	check("a finest piece is 64 m a side: its longest line is a little over that square's diagonal",
		world->across[0] >= 64.0f * sqrtf(2.0f) - 0.01f && world->across[0] < 64.0f * sqrtf(2.0f) + 30.0f);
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
			Vec3 eye = vec3(random_unit() * 5600.0f - 752.0f, 0.0f, random_unit() * 5600.0f - 752.0f);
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

// The border and its clock. The shape is one with a bite out of it, as the game's own has.
static void check_border(void)
{
	static const float corners[][2] = { { 0, 0 }, { 100, 0 }, { 100, 100 }, { 60, 100 }, { 60, 40 }, { 0, 40 } };
	const uint32_t count = sizeof corners / sizeof corners[0];
	check("border: a place inside it is inside, and one in the bite out of it, or past it, is not",
		world_inside(corners, count, 20.0f, 20.0f) && world_inside(corners, count, 80.0f, 90.0f) &&
			!world_inside(corners, count, 20.0f, 70.0f) && !world_inside(corners, count, -1.0f, 20.0f) &&
			!world_inside(corners, count, 120.0f, 50.0f) && !world_inside(corners, count, 50.0f, 101.0f));
	check("border: fewer than three corners hold nothing", !world_inside(corners, 2, 50.0f, 0.0f));
	// Thirty frames a second past the border.
	float out = 0.0f;
	uint32_t frames = 0;
	while (frames < 1000 && !world_out_of_bounds(&out, false, 1.0f / 30.0f, 10.0f))
		frames++;
	check("border: ten seconds past it puts a player back, and no sooner", frames >= 298 && frames <= 301 && out == 0.0f);
	for (uint32_t i = 0; i < 200; i++)
		(void)world_out_of_bounds(&out, false, 1.0f / 30.0f, 10.0f);
	const float before = out;
	const bool back = world_out_of_bounds(&out, true, 1.0f / 30.0f, 10.0f);
	check("border: coming back inside stops the clock and winds it back", before > 6.0f && !back && out == 0.0f);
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
	check_radii(&world);
	check_border();
	world_free(&world);
	free(packed);
	free(land);
	(void)printf("checks: %u passed, %u failed\n", (unsigned)passed_count, (unsigned)failed_count);
	return failed_count ? 1 : 0;
}
