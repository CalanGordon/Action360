// Smoke and dust on the GPU: a frame's puffs (src/smoke.h), each a square that faces the eye, drawn the farthest
// first over everything else, each lit by the frame's light through the pictures the build baked for it
// (tools/bake_smoke.c, src/shaders/smoke.*).
#ifndef SMOKE_DRAW_H
#define SMOKE_DRAW_H

#include <stdbool.h>
#include <stdint.h>

#include "ground.h"
#include "scene.h"
#include "smoke.h"
#include "xsdk/gpu.h"
#include "xsdk/shader.h"
#include "xsdk/texture.h"

enum {
	// The puffs' corners are written afresh each frame, into one of this many blocks in turn. A frame's front buffer
	// is given only once the GPU is done with the frame that last used it, two frames before; so by the time a block
	// comes round again, three frames on, nothing still reads it (xsdk:docs/GUIDE.md, "Don't write what a queued draw
	// still reads").
	SMOKE_DRAW_BLOCKS = 3,
};

typedef struct {
	XsdkShader vertex;
	XsdkShader pixel;
	XsdkSamplerState sampler;
	XsdkDepthStencilState depth;
	XsdkBlendState blend;
	// The blocks of corners, then the list of which corners make each square's two triangles.
	volatile uint32_t *memory;
	uint32_t block;
	// A turn's cosine and sine, for 256 turns of a circle.
	float turns[256][2];
} SmokeDraw;

// What a frame drew of the smoke: how many puffs, and how much they cover between them, in hundredths of the
// screen (300 is the whole screen three times over).
typedef struct {
	uint32_t puffs;
	uint32_t cover;
} SmokeDrawn;

// False, with the reason in the log, if anything failed.
bool smoke_draw_open(SmokeDraw *draw);
void smoke_draw_close(SmokeDraw *draw);
// Draws the smoke as the view sees it: once a frame at the most, after xsdk_present_begin and the scene's own draws
// and before scene_end.
SmokeDrawn smoke_draw(SmokeDraw *draw, const Scene *scene, const GroundView *view, const Smoke *smoke);

#endif
