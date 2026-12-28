// What breaks: the buildings' pieces (src/pack.h, PackPiece), which stand, fall and lie as wreckage.
//
// A building is walls and slabs. A piece of wall stands on the ground, or on the piece under it, or between the two
// pieces beside it where both of those stand on something: so a hole a bay wide is bridged, and a wider one brings
// down what is over it. A slab, a floor or a roof, lies on the walls that carry it or reaches them through the slabs
// beside it, a slab further than the build found it and no more. A building with fewer than half the walls it
// stood on comes down whole. What has nothing to hold it falls a moment later, the lower first.
//
// What comes away is wreckage: shards that fly from a blast or drop from where they stood, turn as they fall, land
// on the ground or on the wreckage already there, and lie still. There is room for WRECK_BODIES of them, and the
// longest at rest goes to make room.
//
// Nothing here calls xsdk, so tests/host_test.c runs all of it on the build's machine.
#ifndef WRECK_H
#define WRECK_H

#include <stdbool.h>
#include <stdint.h>

#include "pack.h"
#include "vecmath.h"

enum {
	WRECK_BODIES = 320,
	// The wreckage's own heights over the ground: a square of cells about the map's middle.
	WRECK_RUBBLE_CELLS = 512,
};
#define WRECK_RUBBLE_CELL 1.5f
// A shell's burst: how far from it a piece breaks, metres, and how hard it throws the shards the way it flew,
// metres a second. src/main.c's gun uses them, and the build's trial of it (tools/bake_trial.c).
#define WRECK_BLAST_REACH 1.6f
#define WRECK_BLAST_PUSH 5.0f

enum { WRECK_STANDS, WRECK_FALLS, WRECK_GONE };
enum { WRECK_FREE, WRECK_FLIES, WRECK_LIES };

typedef struct {
	uint8_t state;
	// Which of the pack's shards it is drawn as.
	uint8_t shard;
	uint32_t material;
	float tint[3];
	Vec3 at;
	Vec3 velocity;
	// Its own x, y and z in the world: it is thin along its y.
	Vec3 axes[3];
	// Its turning, radians a second, about the world's axes.
	Vec3 spin;
	// Half its size along each of its axes.
	Vec3 half;
	// How long it has flown, seconds.
	float age;
	// When it was made, counted in bodies: the lowest is the oldest.
	uint32_t born;
} WreckBody;

// A building: one of the pack's meshes with pieces.
typedef struct {
	uint32_t mesh;
	uint32_t first_piece;
	uint32_t piece_count;
	float low[3];
	float high[3];
	// How many pieces of wall it stood on when whole, and whether it has been told to come down whole.
	uint32_t footing;
	bool doomed;
	// How many of its pieces are on their way down.
	uint32_t falling;
	// Something of it has gone since it was last looked over.
	bool unsettled;
} WreckBuilding;

// The ground's height at a place.
typedef float (*WreckGround)(void *context, float x, float z);

typedef struct {
	const PackPiece *pieces;
	uint32_t piece_count;
	WreckBuilding *buildings;
	uint32_t building_count;
	WreckGround ground;
	void *ground_context;
	// For each piece: whether it stands, and when it falls, seconds from now.
	uint8_t *state;
	float *due;
	// Worked over a building at a time.
	uint8_t *held;
	uint32_t *reach;
	uint32_t *queue;
	// The pieces that have gone since wreck_taken was last asked, and the mesh of each.
	uint32_t *taken;
	uint32_t *taken_mesh;
	uint32_t taken_count;
	WreckBody bodies[WRECK_BODIES];
	uint32_t born;
	// The wreckage lying in each cell: how high its top is over the ground, in steps of 2 cm.
	uint8_t *rubble;
	float rubble_x;
	float rubble_z;
	uint32_t random;
	// Counts since the start.
	uint32_t blasted;
	uint32_t fallen;
	// How many buildings have lost so much of what they stood on that they came down whole.
	uint32_t felled;
} Wreck;

// Sets up for a pack's pieces and meshes, which must outlive it; middle_x and middle_z are the map's middle. False
// if memory ran out.
bool wreck_create(Wreck *wreck, const PackPiece *pieces, uint32_t piece_count, const PackMesh *meshes,
	uint32_t mesh_count, WreckGround ground, void *ground_context, float middle_x, float middle_z);
void wreck_free(Wreck *wreck);
// Whether the pack's pieces are sound: every link and footing names a piece of its own mesh of the right kind.
bool wreck_sound(const PackPiece *pieces, uint32_t piece_count, const PackMesh *meshes, uint32_t mesh_count);
// The first standing piece a straight line from one place to another meets: how far along it, 0 to 1, and which
// piece. False if it meets none.
bool wreck_meets(const Wreck *wreck, Vec3 from, Vec3 to, float *along, uint32_t *piece);
// Breaks every standing piece within reach of a place into shards, thrown off from it and along push. Returns how
// many pieces went.
uint32_t wreck_blast(Wreck *wreck, Vec3 at, float reach, Vec3 push);
// Runs the clock: buildings that have lost something are looked over, what has nothing to hold it falls, and the
// wreckage moves.
void wreck_step(Wreck *wreck, float seconds);
// The pieces that have gone since this was last asked, and the mesh of each: to take their triangles away.
uint32_t wreck_taken(Wreck *wreck, const uint32_t **pieces, const uint32_t **meshes);
// How many of a building's pieces still stand, and how many shards fly.
uint32_t wreck_standing(const Wreck *wreck, uint32_t building);
uint32_t wreck_flying(const Wreck *wreck);
// The ground's height at a place with the wreckage lying on it.
float wreck_floor(const Wreck *wreck, float x, float z);

#endif
