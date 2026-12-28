// Smoke and dust on the GPU: a frame's puffs (src/smoke.h), each a square that faces the eye and stands for a ball
// of smoke, drawn the farthest first over everything else, each lit by the frame's light through the pictures the
// build baked for it (tools/bake_smoke.c, src/shaders/smoke.*).
//
// A puff is asked how far off what is behind it stands, so the frame's depth is first copied to a picture of its
// own. Then the smoke is drawn one of two ways. Small first: into a picture of half the screen's size each way,
// which is then laid over the screen, at a quarter of what the smoke's pixels cost; the puffs' own depth against
// what stands before them is all the shader's, and where smoke lies behind something's edge the edge is a pixel
// soft. Or at the screen's own size, straight onto the frame, tested against its depth as everything else is.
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
	// A picture laid over the screen (src/shaders/blit.*).
	XsdkShader over_vertex;
	XsdkShader over_pixel;
	// For the clouds' pictures, for the frame's depth, and for the small picture laid over.
	XsdkSamplerState sampler;
	XsdkSamplerState depth_sampler;
	XsdkSamplerState small_sampler;
	// Tested against the frame's depth and writing none; and neither.
	XsdkDepthStencilState depth;
	XsdkDepthStencilState no_depth;
	// A colour already times how much it hides, laid over what is there; and one that replaces what is there.
	XsdkBlendState blend;
	XsdkBlendState opaque;
	// The frame's depth, and the smoke drawn small.
	XsdkTexture depths;
	XsdkTexture small;
	bool has_depths;
	bool has_small;
	// Whether the small picture's part of eDRAM has been cleared yet.
	bool small_clear;
	// The screen's size, and the first eDRAM tiles of the small picture's colour and of a depth it never uses.
	uint32_t width;
	uint32_t height;
	uint32_t small_tile;
	uint32_t small_depth_tile;
	// The blocks of corners, then the list of which corners make each square's two triangles, then the corners of a
	// square over the whole screen.
	volatile uint32_t *memory;
	uint32_t block;
	// A turn's cosine and sine, for 256 turns of a circle.
	float turns[256][2];
} SmokeDraw;

// What a frame drew of the smoke: how many puffs, and how much they cover between them, in hundredths of the
// screen (300 is the whole screen three times over), and how.
typedef struct {
	uint32_t puffs;
	uint32_t cover;
	// Whether it was drawn small first.
	bool small;
} SmokeDrawn;

// For a screen so large. False, with the reason in the log, if anything failed.
bool smoke_draw_open(SmokeDraw *draw, uint32_t width, uint32_t height);
void smoke_draw_close(SmokeDraw *draw);
// Whether the smoke can be drawn small first.
bool smoke_draw_can_small(const SmokeDraw *draw);
// Draws the smoke as the view sees it, small first or not: once a frame at the most, after xsdk_present_begin and
// everything else that writes depth, and before scene_end. It leaves the screen as the target, with no depth test
// and no blending.
SmokeDrawn smoke_draw(SmokeDraw *draw, const Scene *scene, const GroundView *view, const Smoke *smoke, bool small_first);

#endif
