// The set and all that stands on it, on the GPU: the pack the build baked (src/pack.h, tools/bake*.c), read from
// scene.bin beside the .xex, and the draws of a frame.
//
// The two radii, for things: a mesh has a near form and a far one, the far with a fraction of the triangles. A thing
// wholly inside the blend's start draws its near form, one wholly past the near radius its far form, and one across
// the blend both, each on its own share of the pixels by their distance from the eye (object.frag). Small things have
// no far form and go across the blend; anything with a reach goes over the last of it. What is drawn is chosen each
// frame from the eye as it is in that frame.
#ifndef SCENE_H
#define SCENE_H

#include <stdbool.h>
#include <stdint.h>

#include "ground.h"
#include "pack.h"
#include "vecmath.h"
#include "world.h"
#include "xsdk/gpu.h"
#include "xsdk/shader.h"
#include "xsdk/texture.h"

enum {
	// The registers of light the ground's and the things' pixel shaders both start with (object.frag).
	SCENE_LIGHT_REGISTERS = GROUND_LIGHT_REGISTERS,
};

// A part of a mesh on one thing, in the order they draw: by material.
typedef struct {
	uint32_t object;
	uint32_t part;
} SceneItem;

// What a frame drew of the scene.
typedef struct {
	uint32_t things;
	uint32_t draws;
	uint32_t triangles;
} SceneCount;

typedef struct {
	// The pack's start, its header and tables, kept; what follows them went to the GPU.
	uint8_t *tables;
	const PackHeader *header;
	const PackMaterial *materials;
	const PackPart *parts;
	const PackMesh *meshes;
	const PackObject *objects;
	XsdkTexture *textures;
	uint32_t texture_count;
	XsdkTexture sun;
	volatile uint32_t *vertices;
	volatile uint32_t *indices;
	// The set's own ground, a byte a cell (src/pack.h).
	uint8_t *surface;
	SceneItem *items;
	uint32_t item_count;
	// Each thing's forms this frame (scene.c, FORM_*).
	uint8_t *forms;
	// Where each thing's fade starts, and 1 over its stretch.
	float *fades;
	XsdkShader vertex;
	XsdkShader pixel;
	XsdkSamplerState picture_sampler;
	XsdkSamplerState sun_sampler;
	XsdkDepthStencilState depth;
	XsdkRasterState one_sided;
	XsdkRasterState both_sides;
	// The frame's light, as the pixel shaders take it, and its view.
	float light[SCENE_LIGHT_REGISTERS * 4];
	float clip[16];
	Vec3 eye;
	float near_radius;
	float blend;
	float seconds;
	bool plain;
	// The world into each of the tank's two boxes, -1 to 1 each way, for its shadow; none until scene_boxes.
	float hull[3][4];
	float turret[3][4];
	bool boxes;
} Scene;

// Reads the pack and builds it all; false, with the reason in the log, if anything failed.
bool scene_load(Scene *scene, const char *path);
void scene_free(Scene *scene);
// Which way round a face's corners go on the screen when it is seen from its front. The console says.
void scene_winding(Scene *scene, bool front_clockwise);
// The tank's boxes for the frames after: each its own axes into the world, as a thing's rows are, and half its size
// along each.
void scene_boxes(Scene *scene, const float hull[3][4], const float hull_half[3], const float turret[3][4],
	const float turret_half[3]);
// Starts a frame's drawing: works out its light. Before ground_draw and the scene's own draws. seconds is the time
// the wind goes by; plain draws everything in plain colours, for the checks.
void scene_begin(Scene *scene, const GroundView *view, float seconds, bool plain);
// Draws what stands still: every thing in view, in its form for its distance. only_ground draws the set's own ground
// alone.
SceneCount scene_draw(Scene *scene, const WorldFrustum *frustum, bool only_ground);
// Draws one mesh at rows, its own axes into the world: a part of the tank. run is how far its picture has run.
SceneCount scene_draw_mesh(Scene *scene, uint32_t mesh, const float rows[3][4], float run);
// What the land is drawn with that the scene holds. After scene_begin.
void scene_ground_look(const Scene *scene, GroundLook *look);
// Ends the scene's draws, leaving the GPU's state as the text needs it.
void scene_end(const Scene *scene);
// The ground's height at a place: the set's own where it has any, else the land's.
float scene_height(const Scene *scene, const World *world, float x, float z);
// The colours the plain view gives the set's ground and everything else, as 0xAARRGGBB.
extern const uint32_t scene_plain_ground_argb;
extern const uint32_t scene_plain_thing_argb;

#endif
