// The map as the build packs it and the console reads it: one block of bytes, scene.bin, beside the .xex
// (src/assets.c). tools/bake.c writes it on GitHub's machine; src/scene.c reads it where it lies. Every table is rows
// of 32-bit words, whole numbers or floats, big-endian as the console's CPU holds them, and every "_at" is a count of
// bytes from the block's start.
#ifndef PACK_H
#define PACK_H

#include <stdint.h>

enum {
	PACK_MAGIC = 0x4143540A,
	// A vertex: its place (three floats), its marks (four bytes: how much sky it sees, how it sways in wind, soot, and
	// one spare), its normal and its tangent (four signed bytes each, the tangent's fourth the bitangent's sign), and
	// its place on its picture (two floats). src/shaders/object.vert reads them in this order.
	PACK_VERTEX_BYTES = 32,
	PACK_NONE = 0xFFFFFFFFu,
	// A draw takes this many indices at the most (xsdk's include/xsdk/gpu.h), so a part holds no more.
	PACK_PART_INDICES_MAX = 65535,
	PACK_BORDER_MAX = 32,
	// How many shapes of broken slab the wreckage is made of.
	PACK_SHARDS = 6,
};

// Texture formats. The first two are 4 by 4 blocks of 16-bit words, big-endian here; the third is a 32-bit word a
// texel, 0xAARRGGBB, big-endian.
enum {
	PACK_DXT1,
	PACK_DXT5,
	PACK_ARGB8,
};

// What a material is, as bits.
enum {
	// Its picture's alpha cuts holes: leaves, wire.
	PACK_CUT = 1,
	// Drawn from both sides.
	PACK_TWO_SIDED = 2,
	// Glass: it mirrors the sky.
	PACK_GLASS = 4,
	// Its normals picture is absent.
	PACK_FLAT = 8,
};

// What a part is, as bits.
enum {
	// The inside of a building: drawn only once the building has lost a piece, and in no far form.
	PACK_INNER = 1,
};

// What a piece of a building is.
enum {
	// A piece of wall: it stands on the piece under it, or hangs between the two beside it.
	PACK_WALL,
	// A piece of roof or of a floor: it lies on the walls that carry it, or on the slabs beside it.
	PACK_SLAB,
};

// What an object is, as bits.
enum {
	// A small thing, there only inside the near radius: it fades out over the blend and has no far form.
	PACK_DETAIL = 1,
	// Moved by the game, not drawn with the set: the tank's parts.
	PACK_LOOSE = 2,
	// Sways in the wind by its vertices' marks.
	PACK_SWAYS = 4,
	// Something that stands outside the border: drawn in its one, plain form however near.
	PACK_BACKDROP = 8,
};

typedef struct {
	uint32_t format;
	uint32_t width;
	uint32_t height;
	uint32_t levels;
	// The levels one after another, the largest first.
	uint32_t data_at;
	uint32_t data_bytes;
} PackTexture;

typedef struct {
	uint32_t colour;
	// PACK_NONE where the material is PACK_FLAT.
	uint32_t normals;
	uint32_t flags;
	// The picture's average colour, as light, not as the screen's numbers: what it is drawn as from far off.
	float average[3];
	// How strong its shine is, and how tight: the power of the highlight.
	float shine;
	float tightness;
	// How strongly its normals picture leans the surface.
	float relief;
	// How many metres of the picture's side a unit of its coordinates is, for choosing where it fades to its average.
	float metres;
} PackMaterial;

// The triangles of one material in a mesh. Indices are 16-bit and count from the part's first vertex.
typedef struct {
	uint32_t material;
	uint32_t first_vertex;
	uint32_t vertex_count;
	// The near form.
	uint32_t first_index;
	uint32_t index_count;
	// The far form, which may be the same triangles; a count of 0 for none.
	uint32_t far_first_index;
	uint32_t far_index_count;
	// What its colour is multiplied by.
	float tint[3];
	// PACK_INNER, or 0.
	uint32_t flags;
} PackPart;

typedef struct {
	uint32_t first_part;
	uint32_t part_count;
	// A ball round all of it, in its own axes.
	float centre[3];
	float radius;
	// The pieces it comes apart in, where it is a building: numbers into the pack's pieces. Such a mesh is built
	// where it stands, and one thing alone is made of it.
	uint32_t first_piece;
	uint32_t piece_count;
} PackMesh;

// A piece of a building, which can come away from it (src/wreck.h).
typedef struct {
	// PACK_WALL or PACK_SLAB.
	uint32_t kind;
	// The box round it, in the world.
	float low[3];
	float high[3];
	// A wall's: the unit vector out of the building through it. A slab's: up.
	float out[3];
	// Pieces, by their number in their mesh; PACK_NONE for none. A wall's under is the piece it stands on, none for
	// the ground. A slab's is no piece: it is how many slabs from a wall that carries one it may lie and still be
	// held, PACK_NONE for one that nothing but the whole building's fall brings down.
	uint32_t under;
	// A wall's: the walls beside it, either way along, and third the slab it carries. A slab's: the slabs beside it.
	uint32_t links[4];
	// Its triangles: runs of the pack's indices.
	uint32_t first_run;
	uint32_t run_count;
	// What its wreckage is made of.
	uint32_t material;
	float tint[3];
} PackPiece;

// A run of a piece's triangles in the near form of one part: numbers into the pack's indices. It starts on a whole
// 32-bit word and is whole words long, so it can be written over without reading.
typedef struct {
	uint32_t first_index;
	uint32_t index_count;
} PackRun;

typedef struct {
	uint32_t mesh;
	uint32_t flags;
	// Its own axes into the world: three rows of four, a row for each of x, y and z.
	float rows[3][4];
	// The ball round it in the world.
	float centre[3];
	float radius;
	float tint[3];
	// How far off it is last drawn, metres; 0 for as far as the eye sees.
	float reach;
} PackObject;

// The tank's parts, each a mesh about its own pivot, and where they sit on the hull.
typedef struct {
	uint32_t hull;
	uint32_t turret;
	uint32_t gun;
	uint32_t wheel;
	uint32_t sprocket;
	// The two tracks, each a band whose picture runs along it.
	uint32_t track;
	uint32_t wheel_count;
	// The turret ring's middle on the hull, and the gun's trunnion on the turret.
	float turret_at[3];
	float gun_at[3];
	// The muzzle from the trunnion, along the gun.
	float muzzle;
	// Half the distance between the tracks' middles, a track's width, and a road wheel's radius.
	float track_half_gauge;
	float track_width;
	float wheel_radius;
	// How many metres of track one height of its picture covers, for the picture to run with the track.
	float track_pitch;
	// Each side's wheels: how far along the hull, and how high its axle is over the ground. The first and the last
	// are the idler and the sprocket.
	float wheel_along[10];
	float wheel_height[10];
	// The hull's box, for what it runs into: half its length, half its width, its height.
	float half_length;
	float half_width;
	float height;
} PackTank;

typedef struct {
	uint32_t magic;
	uint32_t bytes;
	uint32_t texture_count;
	uint32_t textures_at;
	uint32_t material_count;
	uint32_t materials_at;
	uint32_t part_count;
	uint32_t parts_at;
	uint32_t mesh_count;
	uint32_t meshes_at;
	uint32_t object_count;
	uint32_t objects_at;
	uint32_t vertex_count;
	uint32_t vertices_at;
	// 16-bit, big-endian.
	uint32_t index_count;
	uint32_t indices_at;
	// The pieces buildings come apart in, and the runs of indices that draw them.
	uint32_t piece_count;
	uint32_t pieces_at;
	uint32_t run_count;
	uint32_t runs_at;
	// Wreckage: broken slabs, each a mesh a metre across about its own middle, thin along its y; and a shell in
	// flight, a mesh that lies along its x.
	uint32_t shards[PACK_SHARDS];
	uint32_t shell;
	// Smoke's pictures (src/smoke.h): textures of small clouds in rows, SMOKE_SHAPES_ACROSS a side. The first holds
	// each cloud's light from its right, its top and its back in red, green and blue, as square roots, and what it
	// hides in alpha; the second its light from its left, its bottom and its front.
	uint32_t smoke_lit;
	uint32_t smoke_lit_too;
	// The sun's view of everything that stands still: how far along its rays the first thing lit lies, 16 bits a
	// texel, big-endian, rows from the top. A place in the world times shadow_rows is where it falls in that picture
	// (0 to 1 across and down) and its own depth (0 nearest the sun to 1).
	uint32_t shadow_width;
	uint32_t shadow_height;
	uint32_t shadow_at;
	float shadow_rows[3][4];
	// How much further from the sun than the picture says a place may be and still be lit, as a depth, and how far
	// along its normal, metres, a place is moved before it is looked up: together they keep a lit face from
	// shading itself.
	float shadow_bias;
	float shadow_lift;
	// The unit vector to the sun.
	float sun[3];
	// Where the tank starts, and the way it faces, radians from x towards z.
	float start[3];
	float start_yaw;
	// The ground's pictures (src/shaders/ground.frag), each a texture's number. Two photographs from the air: one of
	// all the world, one finer of the square of ground_near_side metres whose corner is at ground_near_first on
	// both x and z. Over that same square, what the ground is made of: how much of it is concrete in red, sand in
	// green and gravel in blue, the rest tarmac, and in alpha how much of the sky it sees. The four kinds' fine
	// grain, tarmac's in red, then concrete's, sand's and gravel's in alpha, 0.5 for the kind's own average; and
	// the normals of a fine grain for them all. A grain is laid ground_grain_metres across.
	uint32_t ground_far;
	uint32_t ground_near;
	uint32_t ground_kinds;
	uint32_t ground_grain;
	uint32_t ground_lean;
	float ground_near_first;
	float ground_near_side;
	float ground_grain_metres;
	// The sky all the way round, its upper half and a little under the horizon: a texture's number. Its left edge
	// looks along -z (north) and it turns east from there; its top row is straight up and its bottom row
	// sky_under of a right angle under the horizon.
	uint32_t sky;
	float sky_under;
	// The sky's colour at the horizon, averaged all the way round, as the picture's own numbers, 0 to 1: what the
	// far ground fades into.
	float sky_horizon[3];
	// How much of a metre of air is haze: a place this many metres off, 1 over it, is two thirds gone into the sky.
	float haze_per_metre;
	// The edge of the ground a player may be on: border_count corners, x and z, in order round it. Past it a clock
	// runs, and at its end the player is put back at the start.
	uint32_t border_count;
	float border[PACK_BORDER_MAX][2];
	PackTank tank;
} PackHeader;

#endif
