// The world of Action: the land's heights, its pictures, and which pieces of it a frame draws at which detail.
// Nothing here calls xsdk, so tests/host_test.c runs all of it on the build's machine, and tools/bake.c makes the
// land there, where a second of arithmetic costs a second and not the console's half a minute.
//
// The two radii. Inside the near radius the ground is drawn at its finest, a corner a metre; past it each level of
// detail is twice as coarse and reaches about twice as far. No level ever switches: over the last stretch of its
// reach each corner slides, by its distance from the eye alone, to where the next level has it, so two levels meet
// in the same shape and nothing pops or opens (the method is known as CDLOD, continuous distance-dependent level of
// detail). The distance decides, never time and never the view's direction, so turning fast changes nothing.
#ifndef WORLD_H
#define WORLD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "vecmath.h"

enum {
	// The map is a square of cells a metre across, a height at each corner.
	WORLD_CELLS = 1024,
	WORLD_SAMPLES = WORLD_CELLS + 1,
	// The heights as the build bakes them: 16 bits each, big-endian, in steps of 1/256 m over the sea.
	WORLD_HEIGHT_STEPS = 256,
	WORLD_HEIGHTS_BYTES = WORLD_SAMPLES * WORLD_SAMPLES * 2,
	// A piece of ground is a square of 16 by 16 cells of its level: a metre each at level 0, twice that a level up.
	WORLD_PIECE_CELLS = 16,
	WORLD_PIECE_SIDE = WORLD_PIECE_CELLS + 1,
	WORLD_PIECE_CORNERS = WORLD_PIECE_SIDE * WORLD_PIECE_SIDE,
	// Level 0's pieces are 16 m across, 64 by 64 of them; level 6 is the whole map in one.
	WORLD_LEVELS = 7,
	WORLD_FINEST_PIECES = WORLD_CELLS / WORLD_PIECE_CELLS,
	// A frame's pieces, at the most.
	WORLD_PATCHES_MAX = 4096,
	// The pictures of the whole map, a texel two metres.
	WORLD_MAP_TEXELS = 512,
	// A patch is a whole piece, or one of its quarters, 1 + (x half) + 2 * (z half).
	WORLD_PART_WHOLE = 0,
	WORLD_PARTS = 5,
};

// The set: the small town the game is tried out on, a rectangle in the middle of the map, level, with a stub of its
// main street running out of it east and west. The land is level round it at WORLD_SET_GROUND, and under the set
// and the stubs it lies WORLD_SET_SINK lower, where the set's own streets and yards (tools/bake_set.c) cover it.
#define WORLD_SET_X 512.0f
#define WORLD_SET_Z 512.0f
#define WORLD_SET_HALF_X 80.0f
#define WORLD_SET_HALF_Z 86.0f
#define WORLD_SET_STUB 12.0f
#define WORLD_SET_STUB_HALF 8.0f
#define WORLD_SET_GROUND 40.0f
#define WORLD_SET_SINK 1.0f

// The unit vector to the sun, a third of the way up the sky. The build bakes the land's shadows for it, so it
// stands still for now.
#define WORLD_SUN_X 0.660f
#define WORLD_SUN_Y 0.469f
#define WORLD_SUN_Z 0.587f

// The lowest and highest ground of a piece.
typedef struct {
	float low;
	float high;
} WorldSpan;

typedef struct {
	// WORLD_SAMPLES rows of WORLD_SAMPLES heights, metres over the sea, which lies flat at 0.
	float *heights;
	// Each level's pieces, rows of world_pieces(level).
	WorldSpan *spans[WORLD_LEVELS];
	// The longest way across a piece's box at each level.
	float across[WORLD_LEVELS];
	// Where a player starts: on gentle land near the middle.
	Vec3 spawn;
} World;

// How far each level reaches from the eye, where within that its corners start to slide to the next level's places,
// and what a metre past there is of the slide: it is whole a little before the reach.
typedef struct {
	float reach[WORLD_LEVELS];
	float start[WORLD_LEVELS];
	float scale[WORLD_LEVELS];
} WorldRanges;

// A piece of ground to draw: piece (x, z) of its level, whole or a quarter, and how near its box comes to the eye.
typedef struct {
	uint8_t level;
	uint8_t part;
	uint8_t x;
	uint8_t z;
	float distance;
} WorldPatch;

// Six planes, each (a, b, c, d) with a*x + b*y + c*z + d >= 0 inside, their normals of length 1.
typedef struct {
	float planes[6][4];
} WorldFrustum;

static inline uint32_t world_pieces(uint32_t level)
{
	return (uint32_t)WORLD_FINEST_PIECES >> level;
}

// On the build's machine (tools/bake.c, tests/host_test.c)

// The land, WORLD_SAMPLES squared heights in metres; NULL if memory ran out. The caller frees it.
float *world_make_land(void);
// The heights as the app embeds them, WORLD_HEIGHTS_BYTES of them.
void world_pack_heights(const float *land, uint8_t *packed);
// Whether a place is on the set or its street's stubs, where the land lies sunk under the set's own ground.
bool world_set_sunk(float x, float z);
// The pictures of the whole map, WORLD_MAP_TEXELS squared each, 0xAARRGGBB. normals: the ground's normal, x in red
// and z in green, how much of the sky it sees in blue, and how stony it is in alpha. colours: what the sand's own
// colour is multiplied by, 128 for 1, and in alpha how much of the sun it sees, 0 in the shadow of a hill. False if
// memory ran out.
bool world_paint(const float *land, uint32_t *normals, uint32_t *colours);
// Halves a square picture of side texels into smaller, which must hold side / 2 squared.
void world_halve(const uint32_t *picture, uint32_t side, uint32_t *smaller);

// On both

// The world from its baked heights; false if memory ran out.
bool world_create(World *world, const uint8_t *packed);
void world_free(World *world);
// The ground's height at a place, the map's edge beyond it.
float world_height(const World *world, float x, float z);
// A piece's corners as the vertex shader takes them: its column and row in the piece, its height, and the height of
// the corner it slides to as the next level takes over (src/shaders/ground.vert).
void world_piece_corners(
	const World *world, uint32_t level, uint32_t x, uint32_t z, float corners[WORLD_PIECE_CORNERS][4]);

// The levels' reaches for a near radius and the stretch its corners slide over, both in metres. The reaches are set
// so that two levels always meet where the finer has finished sliding and the coarser hasn't begun.
void world_ranges(const World *world, float near_radius, float blend, WorldRanges *ranges);
// How far a corner of this level has slid at this distance, 0 to 1, as the vertex shader works it out.
float world_slide(const WorldRanges *ranges, uint32_t level, float distance);
// The planes of a view from its clip matrix, each moved out by margin metres.
void world_frustum(const Mat4 *clip, float margin, WorldFrustum *frustum);
// The pieces to draw for an eye, nearest first: every part of the map once, at the level its distance asks, less what
// the frustum can't see; frustum NULL for all of it. Returns how many, WORLD_PATCHES_MAX at the most.
uint32_t world_select(
	const World *world, const WorldRanges *ranges, Vec3 eye, const WorldFrustum *frustum, WorldPatch *patches);
// Whether a selection made with no frustum is sound: every part of the map drawn once, neighbours a level apart at
// the most, and along each edge between two levels the finer fully slid and the coarser not at all. Else says why.
bool world_check(const World *world, const WorldRanges *ranges, Vec3 eye, const WorldPatch *patches, uint32_t count,
	char *why, size_t why_bytes);
// Whether a selection made with a frustum left out only what lies outside it, and drew the rest at the level the
// whole selection has.
bool world_check_culled(const World *world, const WorldRanges *ranges, Vec3 eye, const WorldFrustum *frustum,
	const WorldPatch *patches, uint32_t count, char *why, size_t why_bytes);

#endif
