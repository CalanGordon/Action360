// The ground and the sky on the GPU: every piece of every level of detail built once, the map's pictures, and the
// draws of a frame. Which pieces a frame draws is the world's to say (src/world.h); this draws them.
#ifndef GROUND_H
#define GROUND_H

#include <stdbool.h>
#include <stdint.h>

#include "vecmath.h"
#include "world.h"
#include "xsdk/gpu.h"
#include "xsdk/shader.h"
#include "xsdk/texture.h"

enum {
	// Every level's pieces, 64 by 64 at the finest down to one, and one flat piece more.
	GROUND_PIECES = 4096 + 1024 + 256 + 64 + 16 + 4 + 1,
	GROUND_FLAT_PIECE = GROUND_PIECES,
	// GPU memory comes in few, large blocks (xsdk's docs/PITFALLS.md): this many pieces to each.
	GROUND_CHUNK_PIECES = 512,
	GROUND_CHUNKS = (GROUND_PIECES + 1 + GROUND_CHUNK_PIECES - 1) / GROUND_CHUNK_PIECES,
	// The registers of light ground.frag starts with, which are object.frag's too (src/scene.c works them out).
	GROUND_LIGHT_REGISTERS = 19,
};

// The view: 55 degrees from top to bottom, from a hand's width in front of the eye to 6 km.
#define GROUND_FIELD_OF_VIEW 0.96f
#define GROUND_NEAR 0.25f
#define GROUND_FAR 6000.0f

typedef struct {
	XsdkShader vertex;
	XsdkShader pixel;
	XsdkShader sky_vertex;
	XsdkShader sky_pixel;
	XsdkTexture normals;
	XsdkTexture colours;
	XsdkSamplerState map_sampler;
	XsdkSamplerState picture_sampler;
	XsdkDepthStencilState depth;
	volatile uint32_t *chunks[GROUND_CHUNKS];
	volatile uint32_t *indices;
	volatile uint32_t *sky;
	// Where each level's pieces start among all of them.
	uint32_t first_piece[WORLD_LEVELS];
} Ground;

// A frame's view of the world.
typedef struct {
	// The world into clip space.
	Mat4 clip;
	Vec3 eye;
	Vec3 forward;
	// The view's right and up, each as long as half the screen is wide or tall at a distance of 1.
	Vec3 right;
	Vec3 up;
	// Where the fine detail is gone, and the stretch before it that it goes in, metres.
	float near_radius;
	float blend;
	// Shows each piece in its level's colour, and where corners slide and the fine detail goes.
	bool rings;
	// Draws each piece in one plain colour and nothing else, for the checks to read.
	bool plain;
} GroundView;

// What the land is drawn with that the scene holds: the frame's light, as GROUND_LIGHT_REGISTERS registers of four
// floats, the two photographs of the desert's ground with how many metres each covers, their mean colours as the
// screen's numbers and the sand's relief, and the sun's picture of the set.
typedef struct {
	const float *light;
	const XsdkTexture *sand;
	const XsdkTexture *sand_lean;
	const XsdkTexture *stony;
	const XsdkTexture *sun;
	const XsdkSamplerState *sun_sampler;
	float sand_metres;
	float stony_metres;
	float sand_relief;
	float sand_mean[3];
	float stony_mean[3];
} GroundLook;

// The colour ground_draw gives every piece of a plain view, and the sky where the ground ends, as 0xAARRGGBB.
extern const uint32_t ground_plain_argb;
extern const uint32_t ground_horizon_argb;

// Builds it all; false, with the reason in the log, if anything failed.
bool ground_create(Ground *ground, const World *world);
void ground_free(Ground *ground);
// A view from an eye turned by yaw about the world's up and pitch up or down, radians, on a screen of this shape.
void ground_view(GroundView *view, Vec3 eye, float yaw, float pitch, float aspect);
// Draws the sky over the whole target; before the ground, as it tests no depth.
void ground_draw_sky(const Ground *ground, const GroundView *view, const GroundLook *look);
// Draws the pieces. Returns how many triangles that was.
uint32_t ground_draw(const Ground *ground, const GroundView *view, const GroundLook *look, const WorldRanges *ranges,
	const WorldPatch *patches, uint32_t count);

#endif
