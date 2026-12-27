// The set as the build packs it and the console reads it: one block of bytes, scene.bin, built into the .xex
// (src/assets.c). tools/bake.c writes it on GitHub's machine; src/scene.c reads it where it lies. Every table is rows
// of 32-bit words, whole numbers or floats, big-endian as the console's CPU holds them, and every "_at" is a count of
// bytes from the block's start.
#ifndef PACK_H
#define PACK_H

#include <stdint.h>

enum {
	PACK_MAGIC = 0x41435405,
	// A vertex: its place (three floats), its marks (four bytes: how much sky it sees, how it sways in wind, soot, and
	// one spare), its normal and its tangent (four signed bytes each, the tangent's fourth the bitangent's sign), and
	// its place on its picture (two floats). src/shaders/object.vert reads them in this order.
	PACK_VERTEX_BYTES = 32,
	PACK_NONE = 0xFFFFFFFFu,
	// A draw takes this many indices at the most (xsdk's include/xsdk/gpu.h), so a part holds no more.
	PACK_PART_INDICES_MAX = 65535,
};

// Texture formats: 4 by 4 blocks of 16-bit words, big-endian here.
enum {
	PACK_DXT1,
	PACK_DXT5,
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

// What an object is, as bits.
enum {
	// A small thing, there only inside the near radius: it fades out over the blend and has no far form.
	PACK_DETAIL = 1,
	// Moved by the game, not drawn with the set: the tank's parts.
	PACK_LOOSE = 2,
	// Sways in the wind by its vertices' marks.
	PACK_SWAYS = 4,
	// A piece of the set's own ground.
	PACK_GROUND = 8,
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
} PackPart;

typedef struct {
	uint32_t first_part;
	uint32_t part_count;
	// A ball round all of it, in its own axes.
	float centre[3];
	float radius;
} PackMesh;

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
	// The set's own ground, for what drives on it: surface_columns by surface_rows heights, a byte each, rows from
	// the low z, a cell apart from (surface_x, surface_z). A height is surface_low + byte * surface_step metres; 255
	// is where the set has no ground and the land's own (src/world.h) is the ground.
	uint32_t surface_columns;
	uint32_t surface_rows;
	uint32_t surface_at;
	float surface_x;
	float surface_z;
	float surface_cell;
	float surface_low;
	float surface_step;
	// The unit vector to the sun.
	float sun[3];
	// Where the tank starts, and the way it faces, radians from x towards z.
	float start[3];
	float start_yaw;
	// The materials the ground itself is drawn with (src/shaders/ground.frag): open desert, and stonier desert.
	uint32_t ground_material;
	uint32_t ground_stony_material;
	PackTank tank;
} PackHeader;

#endif
