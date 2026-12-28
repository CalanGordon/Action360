// Smoke and dust: what a burst throws up, what a falling wall raises, what a smoke shell lays and what a fire gives
// off.
//
// All of it is puffs: each is somewhere, moves with the wind and its own way, grows as it takes in air and thins as
// it grows, turns a little, and is gone after its time. A puff is drawn as one of the pictures the build bakes
// (tools/bake_smoke.c), each a small cloud lit from six sides, so that a puff takes the sun from where the sun
// is. Many puffs over each other are a cloud.
//
// The two radii (CLAUDE.md) are kept in smoke_sprites: past the near radius every second puff goes and the one
// beside it grows to cover what both did, and further out the same again, by each puff's distance from the eye
// alone. What a cloud hides is the same either way; only how many pictures make it changes.
//
// Nothing here calls xsdk, so tests/host_test.c runs it on the build's machine and the baker draws it in its
// previews.
#ifndef SMOKE_H
#define SMOKE_H

#include <stdbool.h>
#include <stdint.h>

#include "vecmath.h"

enum {
	SMOKE_PUFFS = 1536,
	SMOKE_SOURCES = 32,
	// The puffs' pictures, in rows in one picture: this many a side, and in all.
	SMOKE_SHAPES_ACROSS = 4,
	SMOKE_SHAPES = 16,
	// The puffs of a shell's burst: a flash, seven of smoke and ten of dust.
	SMOKE_BURST_PUFFS = 18,
};

typedef struct {
	bool live;
	// Which of the pictures it is drawn as.
	uint8_t shape;
	// Its number among the puffs of what made it, which says whether it is one that goes or one that grows past each
	// radius, and whether it lasts when a cloud close by is drawn with fewer.
	uint32_t rank;
	Vec3 at;
	Vec3 velocity;
	// Its own wandering, metres a second, which goes slowly round.
	float wander_x;
	float wander_z;
	// How far across it is, metres; how far across it was made; and how fast it grows, metres a second, which slows.
	float size;
	float size_made;
	float grow;
	// How fast its growing slows, a share a second.
	float grow_slows;
	// How long it has been, and how long it lasts, seconds.
	float age;
	float life;
	// How far it is turned in its picture, radians, and how fast it turns.
	float turn;
	float spin;
	// How deep its smoke is to look through at the size it was made (1 lets through a third of the light, 3 a
	// twentieth), and how long it takes to come to that, seconds.
	float thick;
	float rise;
	// Its own colour, as the screen holds colours: what it gives back of the light on it is this squared.
	float colour[3];
	// Light of its own, a burst's flash or a fire's flame, which dies away.
	float glow;
	float glow_fade;
	// How fast its heat lifts it, metres a second, which dies away too.
	float lift;
	// How far over the ground its middle keeps, as a share of its size.
	float clear;
	// How many times larger to the eye than the merging angle it may be before it and those about it are drawn as
	// fewer: 1 for a puff of a cloud of hundreds, more for one of a few, which are missed when they go.
	float whole;
	// How much of the sun's light reaches it through the smoke between it and the sun, 0 to 1 (smoke_shade); under 0
	// until that is first worked out.
	float lit;
} SmokePuff;

enum {
	// A smoke shell on the ground: thick pale smoke for a third of a minute.
	SMOKE_SHELL,
	// Something burning: dark smoke that rises, lit from under.
	SMOKE_FIRE,
};

// Something that goes on giving off puffs.
typedef struct {
	bool live;
	uint8_t kind;
	Vec3 at;
	// How long before it starts, and how long it then lasts, seconds.
	float wait;
	float left;
	// How many puffs it has made, and puffs it owes, a share of one.
	uint32_t made;
	float owed;
	// How wide what burns is, metres.
	float wide;
} SmokeSource;

// The ground's height at a place.
typedef float (*SmokeGround)(void *context, float x, float z);

typedef struct {
	SmokePuff puffs[SMOKE_PUFFS];
	SmokeSource sources[SMOKE_SOURCES];
	uint32_t next;
	uint32_t made;
	// How many times the clock has been run.
	uint32_t steps;
	// Where smoke_shade goes on from.
	uint32_t shade_next;
	uint32_t random;
	// The wind, metres a second.
	Vec3 wind;
	SmokeGround ground;
	void *ground_context;
} Smoke;

// How large a puff may be to the eye, its size over its distance, before it and those about it are drawn as fewer,
// thicker ones: what a cloud the eye is in costs the GPU. To be tuned on the console.
#define SMOKE_MERGE_ANGLE 0.11f
// How far a puff's ball of smoke reaches from its middle, as a share of the puff's size: its picture's cloud is that
// wide. What draws a puff asks how much of the ball lies before what stands behind it.
#define SMOKE_BALL_REACH 0.4f
// How many pairs of puffs a frame looks at to shade the smoke by itself (smoke_shade): what it costs the CPU.
#define SMOKE_SHADE_PAIRS 12000u

// A puff as a frame draws it.
typedef struct {
	Vec3 at;
	float size;
	float turn;
	float colour[3];
	// How much it hides, 0 to 1.
	float alpha;
	float glow;
	uint8_t shape;
	// How much of the sun's light reaches it, 0 to 1.
	float lit;
} SmokeSprite;

void smoke_start(Smoke *smoke, Vec3 wind, SmokeGround ground, void *ground_context);
// A shell's burst at a place: a flash, dark smoke that rises, and dust of a colour thrown off round it and away
// along a unit vector (the way out of what it hit, or up).
void smoke_burst(Smoke *smoke, Vec3 at, Vec3 away, const float dust[3]);
// The dust of a piece of a building coming away: so many puffs of a colour, somewhere in a box about a place,
// drifting the way of a vector.
void smoke_dust(Smoke *smoke, Vec3 at, Vec3 half, Vec3 drift, const float dust[3], uint32_t puffs);
// A smoke shell that lands at a place after a wait and smokes there.
void smoke_shell(Smoke *smoke, Vec3 at, float wait);
// A tank's smoke shells: six thrown in a fan ahead of a place, about the way it faces (radians, from x toward z),
// to land on the ground some thirty metres off and smoke there.
void smoke_screen(Smoke *smoke, Vec3 from, float facing);
// A fire at a place, so wide, that starts after a wait and burns for so many seconds.
void smoke_fire(Smoke *smoke, Vec3 at, float wide, float wait, float seconds);
// One puff that stays as it is put, so large and of a colour, for a minute: for trying how a puff is drawn.
void smoke_puff(Smoke *smoke, Vec3 at, float size, const float colour[3]);
// Runs the clock.
void smoke_step(Smoke *smoke, float seconds);
// Works out how much of the sun's light reaches puffs through the smoke between them and the sun, which lies along a
// unit vector: a cloud's far side from the sun, and its inside, are darker than its near side. Every new puff, and
// as many of the rest, each in its turn, as so many pairs of puffs looked at pay for: a frame's share.
void smoke_shade(Smoke *smoke, Vec3 to_sun, uint32_t pairs);
// How many puffs are in the air.
uint32_t smoke_count(const Smoke *smoke);
// The puffs to draw for an eye that looks along a unit vector, the farthest first, under the two radii; no more than
// room of them. merge_angle is how large a puff may be to the eye, its size over its distance, before it and those
// about it are drawn as fewer, thicker ones. Returns how many.
uint32_t smoke_sprites(const Smoke *smoke, Vec3 eye, Vec3 forward, float near_radius, float blend, float merge_angle,
	SmokeSprite *sprites, uint32_t room);

#endif
