// What of Action runs anywhere, checked on the build's machine before the console has to: the island as the build
// bakes it, and the two radii, for many eyes, radii and views. A piece of ground drawn twice, left out, or meeting
// its neighbour out of step is a hole or a seam on the screen, and here it is a line of text instead.
//
//   cc -std=gnu17 -O2 -Wall -Wextra -Werror tests/host_test.c src/world.c src/wreck.c -lm -o host_test && ./host_test

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/world.h"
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
	world_free(&world);
	free(packed);
	free(land);
	(void)printf("checks: %u passed, %u failed\n", (unsigned)passed_count, (unsigned)failed_count);
	return failed_count ? 1 : 0;
}
