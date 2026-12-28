// What of Action runs anywhere, checked on the build's machine before the console has to: the island as the build
// bakes it, and the two radii, for many eyes, radii and views. A piece of ground drawn twice, left out, or meeting
// its neighbour out of step is a hole or a seam on the screen, and here it is a line of text instead.
//
//   cc -std=gnu17 -O2 -Wall -Wextra -Werror tests/host_test.c src/world.c src/wreck.c src/smoke.c -lm -o host_test
//   ./host_test

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/world.h"
#include "../src/smoke.h"
#include "../src/wreck.h"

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

// What breaks (src/wreck.h), on a building made here: nine metres square and two storeys high, three bays of wall a
// side on each storey, and a roof of nine slabs. Its pieces: the lower storey's twelve bays, round from the corner
// at the origin; the upper storey's twelve; then the slabs, row by row.
enum { TRY_BAYS = 12, TRY_WALLS = 24, TRY_PIECES = 33 };

static float flat_ground(void *context, float x, float z)
{
	(void)context;
	(void)x;
	(void)z;
	return 0.0f;
}

static void try_building(PackPiece *pieces, PackMesh *mesh)
{
	memset(pieces, 0, TRY_PIECES * sizeof pieces[0]);
	for (uint32_t level = 0; level < 2; level++) {
		for (uint32_t bay = 0; bay < TRY_BAYS; bay++) {
			PackPiece *const piece = &pieces[level * TRY_BAYS + bay];
			const uint32_t side = bay / 3;
			const float along = (float)(bay % 3) * 3.0f;
			// Each side's line, the way it runs and the way it faces.
			static const float from[4][2] = { { 0.0f, 0.0f }, { 9.0f, 0.0f }, { 9.0f, 9.0f }, { 0.0f, 9.0f } };
			static const float run[4][2] = { { 1.0f, 0.0f }, { 0.0f, 1.0f }, { -1.0f, 0.0f }, { 0.0f, -1.0f } };
			static const float out[4][2] = { { 0.0f, -1.0f }, { 1.0f, 0.0f }, { 0.0f, 1.0f }, { -1.0f, 0.0f } };
			const float x0 = from[side][0] + run[side][0] * along, x1 = x0 + run[side][0] * 3.0f;
			const float z0 = from[side][1] + run[side][1] * along, z1 = z0 + run[side][1] * 3.0f;
			piece->kind = PACK_WALL;
			piece->low[0] = fminf(x0, x1);
			piece->high[0] = fmaxf(x0, x1);
			piece->low[1] = (float)level * 3.0f;
			piece->high[1] = (float)level * 3.0f + 3.0f;
			piece->low[2] = fminf(z0, z1);
			piece->high[2] = fmaxf(z0, z1);
			piece->out[0] = out[side][0];
			piece->out[2] = out[side][1];
			piece->under = level ? bay : PACK_NONE;
			piece->links[0] = level * TRY_BAYS + (bay + TRY_BAYS - 1) % TRY_BAYS;
			piece->links[1] = level * TRY_BAYS + (bay + 1) % TRY_BAYS;
			piece->links[3] = PACK_NONE;
			// The upper storey carries the roof: the slab over each bay.
			static const uint32_t over[TRY_BAYS][2] = { { 0, 0 }, { 1, 0 }, { 2, 0 }, { 2, 0 }, { 2, 1 }, { 2, 2 },
				{ 2, 2 }, { 1, 2 }, { 0, 2 }, { 0, 2 }, { 0, 1 }, { 0, 0 } };
			piece->links[2] = level ? TRY_WALLS + over[bay][1] * 3 + over[bay][0] : PACK_NONE;
			piece->run_count = 1;
		}
	}
	for (uint32_t j = 0; j < 3; j++) {
		for (uint32_t i = 0; i < 3; i++) {
			PackPiece *const piece = &pieces[TRY_WALLS + j * 3 + i];
			piece->kind = PACK_SLAB;
			piece->low[0] = (float)i * 3.0f;
			piece->high[0] = (float)i * 3.0f + 3.0f;
			piece->low[1] = 5.9f;
			piece->high[1] = 6.0f;
			piece->low[2] = (float)j * 3.0f;
			piece->high[2] = (float)j * 3.0f + 3.0f;
			piece->out[1] = 1.0f;
			// The middle slab is one from a wall, and may lie two from one; the rest lie on walls, and may lie one.
			piece->under = i == 1 && j == 1 ? 2 : 1;
			piece->links[0] = i > 0 ? TRY_WALLS + j * 3 + i - 1 : PACK_NONE;
			piece->links[1] = i < 2 ? TRY_WALLS + j * 3 + i + 1 : PACK_NONE;
			piece->links[2] = j > 0 ? TRY_WALLS + (j - 1) * 3 + i : PACK_NONE;
			piece->links[3] = j < 2 ? TRY_WALLS + (j + 1) * 3 + i : PACK_NONE;
			piece->run_count = 1;
		}
	}
	memset(mesh, 0, sizeof *mesh);
	mesh->piece_count = TRY_PIECES;
}

// Runs the clock, and counts the pieces that leave the picture.
static uint32_t try_run(Wreck *wreck, float seconds)
{
	uint32_t taken = 0;
	for (float at = 0.0f; at < seconds; at += 1.0f / 60.0f) {
		const uint32_t *pieces;
		const uint32_t *meshes;
		wreck_step(wreck, 1.0f / 60.0f);
		taken += wreck_taken(wreck, &pieces, &meshes);
	}
	return taken;
}

static Vec3 try_middle(const PackPiece *piece)
{
	return vec3((piece->low[0] + piece->high[0]) * 0.5f, (piece->low[1] + piece->high[1]) * 0.5f,
		(piece->low[2] + piece->high[2]) * 0.5f);
}

// Whether every shard has come to rest, flat, on the ground or on the heap.
static bool try_rested(const Wreck *wreck, uint32_t *lying)
{
	bool rested = wreck_flying(wreck) == 0;
	*lying = 0;
	for (uint32_t i = 0; i < WRECK_BODIES; i++) {
		const WreckBody *const body = &wreck->bodies[i];
		if (body->state == WRECK_FREE)
			continue;
		(*lying)++;
		rested = rested && body->state == WRECK_LIES && body->at.y > 0.0f && body->at.y < 6.0f &&
			fabsf(body->axes[1].y) > 0.99f;
	}
	return rested;
}

static void check_wreck(void)
{
	static PackPiece pieces[TRY_PIECES];
	static Wreck wreck;
	PackMesh mesh;
	const Vec3 still = vec3(0.0f, 0.0f, 0.0f);
	try_building(pieces, &mesh);
	check("the building's pieces name each other soundly", wreck_sound(pieces, TRY_PIECES, &mesh, 1));
	pieces[14].links[2] = 3;
	check("a wall said to carry another wall is not sound", !wreck_sound(pieces, TRY_PIECES, &mesh, 1));
	try_building(pieces, &mesh);

	// Whole, it stands.
	if (!wreck_create(&wreck, pieces, TRY_PIECES, &mesh, 1, flat_ground, NULL, 4.5f, 4.5f)) {
		check("memory for the wreckage", false);
		return;
	}
	check("a whole building stands on twelve walls", wreck.building_count == 1 && wreck.buildings[0].footing == TRY_BAYS);
	check("left alone it stands", try_run(&wreck, 3.0f) == 0 && wreck_standing(&wreck, 0) == TRY_PIECES);
	// A line through it meets the nearest wall first, and once that is gone the far one.
	const Vec3 from = vec3(4.5f, 1.5f, -10.0f), to = vec3(4.5f, 1.5f, 20.0f);
	float along = 0.0f;
	uint32_t piece = 0;
	check("a line through it meets the near wall's middle bay, a third of the way along",
		wreck_meets(&wreck, from, to, &along, &piece) && piece == 1 && fabsf(along - 1.0f / 3.0f) < 0.02f);
	check("a line over its roof meets nothing",
		!wreck_meets(&wreck, vec3(4.5f, 8.0f, -10.0f), vec3(4.5f, 8.0f, 20.0f), &along, &piece));
	// One bay gone at the ground: the wall over it hangs between the two beside it.
	check("a small blast at a bay's middle breaks that bay alone", wreck_blast(&wreck, try_middle(&pieces[1]), 0.5f, still) == 1);
	// The piece a blast breaks leaves the picture with the rest, at the next step of the clock.
	uint32_t taken = try_run(&wreck, 3.0f);
	check("over a hole one bay wide the wall stays up", taken == 1 && wreck_standing(&wreck, 0) == TRY_PIECES - 1 &&
		wreck.state[13] == WRECK_STANDS);
	check("the line now meets the far wall",
		wreck_meets(&wreck, from, to, &along, &piece) && piece == 7 && fabsf(along - 19.0f / 30.0f) < 0.02f);
	// Two bays gone: what was over them falls, and the roof holds by the slabs beside.
	check("a blast at the next bay breaks it", wreck_blast(&wreck, try_middle(&pieces[2]), 0.5f, still) == 1);
	taken += try_run(&wreck, 3.0f);
	check("over a hole two bays wide the two walls above fall, and nothing else",
		taken == 4 && wreck.state[13] == WRECK_GONE && wreck.state[14] == WRECK_GONE &&
			wreck_standing(&wreck, 0) == TRY_PIECES - 4 && wreck.fallen == 2 && wreck.blasted == 2);
	(void)try_run(&wreck, 30.0f);
	uint32_t lying = 0;
	check("their wreckage comes to rest, flat, on the ground", try_rested(&wreck, &lying) && lying >= 4);
	float heap = 0.0f;
	for (float z = -8.0f; z < 17.0f; z += 0.75f)
		for (float x = -8.0f; x < 17.0f; x += 0.75f)
			heap = fmaxf(heap, wreck_floor(&wreck, x, z));
	check("and the ground is higher where it lies, by a shard or a few", heap > 0.1f && heap < 3.0f);
	wreck_free(&wreck);

	// The upper storey gone: the roof has nothing to lie on.
	if (!wreck_create(&wreck, pieces, TRY_PIECES, &mesh, 1, flat_ground, NULL, 4.5f, 4.5f))
		return;
	uint32_t broke = 0;
	for (uint32_t bay = 0; bay < TRY_BAYS; bay++)
		broke += wreck_blast(&wreck, try_middle(&pieces[TRY_BAYS + bay]), 0.5f, still);
	taken = try_run(&wreck, 4.0f);
	check("with the walls under it gone the whole roof falls, and the storey below stands",
		broke == TRY_BAYS && taken == TRY_BAYS + 9 && wreck_standing(&wreck, 0) == TRY_BAYS && wreck.fallen == 9);
	(void)try_run(&wreck, 30.0f);
	check("the roof's wreckage comes to rest", try_rested(&wreck, &lying) && lying >= 9);
	wreck_free(&wreck);

	// Most of what it stands on gone: all of it comes down.
	if (!wreck_create(&wreck, pieces, TRY_PIECES, &mesh, 1, flat_ground, NULL, 4.5f, 4.5f))
		return;
	broke = 0;
	for (uint32_t bay = 0; bay < 7; bay++)
		broke += wreck_blast(&wreck, try_middle(&pieces[bay]), 0.5f, still);
	taken = try_run(&wreck, 6.0f);
	check("with seven of the twelve walls it stands on gone, the whole building comes down",
		broke == 7 && taken == TRY_PIECES && wreck_standing(&wreck, 0) == 0 && wreck.blasted + wreck.fallen == TRY_PIECES);
	(void)try_run(&wreck, 30.0f);
	check("and all its wreckage comes to rest", try_rested(&wreck, &lying) && lying >= 20);
	// A blast that reaches nothing breaks nothing.
	check("a blast far from any building breaks nothing", wreck_blast(&wreck, vec3(200.0f, 1.0f, 200.0f), 3.0f, still) == 0);
	wreck_free(&wreck);
}

// Smoke and dust (src/smoke.h), over flat ground in a light wind.
static void smoke_run(Smoke *smoke, float seconds)
{
	for (float at = 0.0f; at < seconds; at += 1.0f / 60.0f)
		smoke_step(smoke, 1.0f / 60.0f);
}

// Whether every puff in the air is a sound one: a place, a size and a time that are numbers, and over the ground.
static bool smoke_sound(const Smoke *smoke, float *highest)
{
	bool sound = true;
	*highest = 0.0f;
	for (uint32_t i = 0; i < SMOKE_PUFFS; i++) {
		const SmokePuff *const puff = &smoke->puffs[i];
		if (!puff->live)
			continue;
		sound = sound && puff->at.x == puff->at.x && puff->at.y == puff->at.y && puff->at.z == puff->at.z &&
			puff->size >= puff->size_made && puff->size < 40.0f && puff->age < puff->life && puff->at.y > -0.5f;
		*highest = puff->at.y > *highest ? puff->at.y : *highest;
	}
	return sound;
}

// What the sprites of a view hide, taken together: each one's share of the light it stops times its area.
static float smoke_cover(const SmokeSprite *sprites, uint32_t count)
{
	float cover = 0.0f;
	for (uint32_t i = 0; i < count; i++)
		cover += sprites[i].alpha * sprites[i].size * sprites[i].size;
	return cover;
}

// How much light the sprites of a view stop between them: each one's depth of smoke times its area.
static float smoke_stops(const SmokeSprite *sprites, uint32_t count)
{
	float stops = 0.0f;
	for (uint32_t i = 0; i < count; i++)
		stops += -logf(1.0f - sprites[i].alpha) * sprites[i].size * sprites[i].size;
	return stops;
}

// How much of the screen the sprites of a view fill between them, which is what they cost: each one's size over its
// distance, squared, and no more than a screen is.
static float smoke_fill(const SmokeSprite *sprites, uint32_t count, Vec3 eye, Vec3 forward)
{
	float fill = 0.0f;
	for (uint32_t i = 0; i < count; i++) {
		const float depth = vec3_dot(vec3_sub(sprites[i].at, eye), forward);
		const float angle = sprites[i].size / (depth > 0.1f ? depth : 0.1f);
		fill += angle * angle < 2.0f ? angle * angle : 2.0f;
	}
	return fill;
}

// The most any one of a view's sprites hides.
static float smoke_thickest(const SmokeSprite *sprites, uint32_t count)
{
	float thickest = 0.0f;
	for (uint32_t i = 0; i < count; i++)
		thickest = sprites[i].alpha > thickest ? sprites[i].alpha : thickest;
	return thickest;
}

// A merging angle no puff reaches.
static const float NEVER_MERGE = 1000.0f;

static void check_smoke(void)
{
	static Smoke smoke;
	static SmokeSprite sprites[SMOKE_PUFFS];
	static const float dust[3] = { 0.7f, 0.65f, 0.6f };
	float highest = 0.0f;
	smoke_start(&smoke, vec3(1.2f, 0.0f, 0.6f), flat_ground, NULL);
	check("smoke: there is none until something makes it", smoke_count(&smoke) == 0);
	smoke_burst(&smoke, vec3(0.0f, 1.0f, 0.0f), vec3(0.0f, 1.0f, 0.0f), dust);
	check("smoke: a burst is a flash, seven puffs of smoke and ten of dust", smoke_count(&smoke) == SMOKE_BURST_PUFFS);
	smoke_run(&smoke, 1.0f);
	check("smoke: a second on the flash has gone and the rest hang, over the ground",
		smoke_count(&smoke) == SMOKE_BURST_PUFFS - 1 && smoke_sound(&smoke, &highest) && highest > 1.5f);
	smoke_run(&smoke, 9.0f);
	check("smoke: ten seconds on the burst has cleared", smoke_count(&smoke) == 0);

	// A wall coming down raises dust that stays low.
	smoke_dust(&smoke, vec3(0.0f, 1.5f, 0.0f), vec3(1.5f, 1.5f, 0.2f), vec3(0.0f, 0.0f, -1.0f), dust, 12);
	smoke_run(&smoke, 3.0f);
	check("smoke: the dust of a wall hangs low", smoke_count(&smoke) == 12 && smoke_sound(&smoke, &highest) && highest < 6.0f);
	smoke_run(&smoke, 8.0f);
	check("smoke: and is gone in eleven seconds", smoke_count(&smoke) == 0);

	// Puffs that are large to the eye are drawn as fewer, thicker ones. Where that has only begun, with a thin cloud of
	// dust a little way off, what is drawn stops as much light as the whole cloud did.
	smoke_dust(&smoke, vec3(0.0f, 3.0f, 30.0f), vec3(10.0f, 2.0f, 4.0f), vec3(0.0f, 0.0f, 0.0f), dust, 480);
	smoke_run(&smoke, 4.0f);
	{
		const Vec3 from = vec3(0.0f, 2.0f, 0.0f), ahead = vec3(0.0f, 0.0f, 1.0f);
		const uint32_t whole_count = smoke_sprites(&smoke, from, ahead, 400.0f, 15.0f, NEVER_MERGE, sprites, SMOKE_PUFFS);
		const float whole_stops = smoke_stops(sprites, whole_count);
		const float whole_thickest = smoke_thickest(sprites, whole_count);
		const uint32_t merged_count = smoke_sprites(&smoke, from, ahead, 400.0f, 15.0f, 0.12f, sprites, SMOKE_PUFFS);
		const float merged_stops = smoke_stops(sprites, merged_count);
		const float merged_thickest = smoke_thickest(sprites, merged_count);
		check("smoke: a cloud that is large to the eye is drawn with thicker puffs, which stop the light all of them did",
			whole_count > 400 && merged_count > 100 && merged_thickest > whole_thickest * 1.3f &&
				merged_stops > whole_stops * 0.7f && merged_stops < whole_stops * 1.4f);
	}
	smoke_run(&smoke, 8.0f);
	check("smoke: and that dust too is gone", smoke_count(&smoke) == 0);

	// A fire's smoke rises.
	smoke_fire(&smoke, vec3(0.0f, 0.0f, 0.0f), 4.0f, 0.0f, 10.0f);
	smoke_run(&smoke, 8.0f);
	check("smoke: a fire's smoke rises", smoke_count(&smoke) > 12 && smoke_sound(&smoke, &highest) && highest > 10.0f);
	smoke_run(&smoke, 25.0f);
	check("smoke: a fire that is out leaves the air clear", smoke_count(&smoke) == 0);

	// A smoke screen: six shells in a row, looked at from fifty metres.
	for (uint32_t i = 0; i < 6; i++)
		smoke_shell(&smoke, vec3((float)i * 5.0f, 0.0f, 30.0f), 0.5f);
	smoke_run(&smoke, 0.25f);
	check("smoke: a smoke shell gives nothing off until it lands", smoke_count(&smoke) == 0);
	smoke_run(&smoke, 12.0f);
	const uint32_t hanging = smoke_count(&smoke);
	check("smoke: six shells lay some hundreds of puffs", hanging > 300 && hanging <= SMOKE_PUFFS && smoke_sound(&smoke, &highest));
	const Vec3 eye = vec3(12.5f, 2.0f, -20.0f), forward = vec3(0.0f, 0.0f, 1.0f);
	const uint32_t near_count = smoke_sprites(&smoke, eye, forward, 400.0f, 15.0f, NEVER_MERGE, sprites, SMOKE_PUFFS);
	const float near_cover = smoke_cover(sprites, near_count);
	bool ordered = true;
	for (uint32_t i = 1; i < near_count; i++)
		ordered = ordered && vec3_dot(vec3_sub(sprites[i].at, eye), forward) <
			vec3_dot(vec3_sub(sprites[i - 1].at, eye), forward) + 2.0f;
	check("smoke: inside the near radius every puff in view is drawn, the farthest first",
		near_count > hanging * 9 / 10 && near_count <= hanging && ordered);
	// The same cloud from the same place, with radii that put all of it past the second of them.
	const uint32_t far_count = smoke_sprites(&smoke, eye, forward, 8.0f, 2.0f, NEVER_MERGE, sprites, SMOKE_PUFFS);
	const float far_cover = smoke_cover(sprites, far_count);
	check("smoke: far off a quarter of the puffs are drawn", far_count * 3 < near_count && far_count * 6 > near_count);
	check("smoke: and they hide what the whole cloud hid", far_cover > near_cover * 0.7f && far_cover < near_cover * 1.4f);
	// And with the cloud across the near radius: between the two.
	const uint32_t mid_count = smoke_sprites(&smoke, eye, forward, 56.0f, 15.0f, NEVER_MERGE, sprites, SMOKE_PUFFS);
	const float mid_cover = smoke_cover(sprites, mid_count);
	check("smoke: across the near radius the cloud hides the same",
		mid_count <= near_count && mid_count >= far_count && mid_cover > near_cover * 0.7f && mid_cover < near_cover * 1.4f);
	check("smoke: with room for fewer the nearest are kept",
		smoke_sprites(&smoke, eye, forward, 400.0f, 15.0f, NEVER_MERGE, sprites, 40) == 40);
	// From inside the cloud, where every puff about the eye would fill the screen, a few thick ones do.
	const Vec3 inside = vec3(26.0f, 2.0f, 36.0f), along = vec3(-1.0f, 0.0f, 0.0f);
	const uint32_t thick_count = smoke_sprites(&smoke, inside, along, 400.0f, 15.0f, 0.14f, sprites, SMOKE_PUFFS);
	const float thick_fill = smoke_fill(sprites, thick_count, inside, along);
	float thickest = 0.0f;
	for (uint32_t i = 0; i < thick_count; i++)
		thickest = sprites[i].alpha > thickest ? sprites[i].alpha : thickest;
	const uint32_t thin_count = smoke_sprites(&smoke, inside, along, 400.0f, 15.0f, NEVER_MERGE, sprites, SMOKE_PUFFS);
	const float thin_fill = smoke_fill(sprites, thin_count, inside, along);
	check("smoke: from inside a cloud fewer puffs are drawn, and they fill a third of what all of them would or less",
		thin_count > 40 && thick_count * 3 < thin_count * 2 && thick_fill * 3.0f < thin_fill && thick_count > 0);
	check("smoke: and those few are thick: nothing shows through the cloud about the eye", thickest > 0.9f);
	// Smoke shades smoke: with the sun low to one side of the screen, its sunward puffs are in the light and those
	// behind them are not, and none is black.
	{
		smoke_shade(&smoke, vec3_normalize(vec3(-1.0f, 0.5f, 0.0f)), 100000000u);
		const uint32_t lit_count = smoke_sprites(&smoke, eye, forward, 400.0f, 15.0f, NEVER_MERGE, sprites, SMOKE_PUFFS);
		float darkest = 1.0f, brightest = 0.0f, mean = 0.0f;
		for (uint32_t i = 0; i < lit_count; i++) {
			darkest = sprites[i].lit < darkest ? sprites[i].lit : darkest;
			brightest = sprites[i].lit > brightest ? sprites[i].lit : brightest;
			mean += sprites[i].lit / (float)lit_count;
		}
		check("smoke: a cloud shades itself: its sunward puffs are lit, those behind them dark, and none black",
			lit_count > 100 && brightest > 0.9f && darkest < 0.45f && darkest >= 0.1f && mean > 0.15f && mean < 0.9f);
	}
	smoke_run(&smoke, 35.0f);
	check("smoke: three quarters of a minute on the screen has gone", smoke_count(&smoke) == 0);

	// More than there is room for: the oldest make way, and nothing breaks.
	for (uint32_t i = 0; i < 200; i++)
		smoke_burst(&smoke, vec3((float)(i % 20) * 3.0f, 1.0f, (float)(i / 20) * 3.0f), vec3(0.0f, 1.0f, 0.0f), dust);
	smoke_run(&smoke, 0.5f);
	check("smoke: two hundred bursts at once fill the air and no more",
		smoke_count(&smoke) > SMOKE_PUFFS / 2 && smoke_count(&smoke) <= SMOKE_PUFFS && smoke_sound(&smoke, &highest));

	// Three puffs in still air under a sun straight overhead: one under another, and one off to a side.
	{
		static Smoke cloud;
		static const float pale[3] = { 0.8f, 0.8f, 0.8f };
		const Vec3 overhead = vec3(0.0f, 1.0f, 0.0f);
		smoke_start(&cloud, vec3(0.0f, 0.0f, 0.0f), NULL, NULL);
		smoke_puff(&cloud, vec3(0.0f, 10.0f, 0.0f), 4.0f, pale);
		smoke_puff(&cloud, vec3(0.0f, 13.0f, 0.0f), 4.0f, pale);
		smoke_puff(&cloud, vec3(30.0f, 10.0f, 0.0f), 4.0f, pale);
		const uint32_t unshaded = smoke_sprites(&cloud, vec3(10.0f, 11.0f, -60.0f), vec3(0.0f, 0.0f, 1.0f), 400.0f, 15.0f,
			NEVER_MERGE, sprites, SMOKE_PUFFS);
		check("smoke: a puff nothing has shaded yet is drawn in full light",
			unshaded == 3 && sprites[0].lit == 1.0f && sprites[1].lit == 1.0f && sprites[2].lit == 1.0f);
		smoke_shade(&cloud, overhead, 1);
		const uint32_t shaded = smoke_sprites(&cloud, vec3(10.0f, 11.0f, -60.0f), vec3(0.0f, 0.0f, 1.0f), 400.0f, 15.0f,
			NEVER_MERGE, sprites, SMOKE_PUFFS);
		float under = -1.0f, over = -1.0f, beside = -1.0f;
		for (uint32_t i = 0; i < shaded; i++) {
			if (sprites[i].at.x > 20.0f)
				beside = sprites[i].lit;
			else if (sprites[i].at.y > 11.5f)
				over = sprites[i].lit;
			else
				under = sprites[i].lit;
		}
		check("smoke: the puff under another is in its shade, however few pairs a frame may look at",
			shaded == 3 && under > 0.1f && under < 0.4f);
		check("smoke: the one over it and the one off to a side are in the sun", over > 0.99f && beside > 0.99f);
		// The sun the other way: the shade is the other puff's.
		smoke_shade(&cloud, vec3(0.0f, -1.0f, 0.0f), 100000000u);
		smoke_shade(&cloud, vec3(0.0f, -1.0f, 0.0f), 100000000u);
		smoke_shade(&cloud, vec3(0.0f, -1.0f, 0.0f), 100000000u);
		smoke_shade(&cloud, vec3(0.0f, -1.0f, 0.0f), 100000000u);
		const uint32_t turned = smoke_sprites(&cloud, vec3(10.0f, 11.0f, -60.0f), vec3(0.0f, 0.0f, 1.0f), 400.0f, 15.0f,
			NEVER_MERGE, sprites, SMOKE_PUFFS);
		for (uint32_t i = 0; i < turned; i++) {
			if (sprites[i].at.x > 20.0f)
				beside = sprites[i].lit;
			else if (sprites[i].at.y > 11.5f)
				over = sprites[i].lit;
			else
				under = sprites[i].lit;
		}
		check("smoke: with the light the other way the shade moves to the other puff, a part of the way each time",
			turned == 3 && under > 0.9f && under < 1.0f && over < 0.4f && beside > 0.99f);
	}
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
	check_wreck();
	check_smoke();
	world_free(&world);
	free(packed);
	free(land);
	(void)printf("checks: %u passed, %u failed\n", (unsigned)passed_count, (unsigned)failed_count);
	return failed_count ? 1 : 0;
}
