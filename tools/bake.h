// What the parts of the baker share. The baker runs on GitHub's machine during the build, never on the console: it
// makes the land (src/world.c), fetches nothing itself, reads the freely licensed textures and models the build
// fetched (tools/assets.txt), builds the set out of them, lights it, and writes it all as the console reads it
// (src/pack.h). It also draws the set to a few pictures, so it can be looked at before a console has it.
#ifndef BAKE_H
#define BAKE_H

#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "../src/pack.h"
#include "../src/vecmath.h"
#include "json.h"

// The basics (bake_base.c)

// Says why on stderr and ends the build.
void fail(const char *format, ...) __attribute__((noreturn, format(printf, 1, 2)));
// Zeroed memory, or the build ends.
void *need(size_t bytes);
void *regrow(void *at, size_t bytes);
// A whole file, a 0 after it; the build ends if it isn't there.
uint8_t *read_file(const char *path, size_t *bytes);
bool file_exists(const char *path);
// The same numbers for the same seed, 0 up to but not 1.
float random_unit(uint32_t *seed);
float random_between(uint32_t *seed, float low, float high);
// Smooth noise, -1 to 1, a feature about 1 across.
float noise2(float x, float y, uint32_t seed);

// Pictures: width by height pixels of red, green, blue and alpha bytes, rows from the top.
typedef struct {
	uint32_t width;
	uint32_t height;
	uint8_t *rgba;
} Picture;

Picture picture_new(uint32_t width, uint32_t height);
// A JPEG or PNG; the build ends if it can't be read.
Picture picture_load(const char *path);
// Half the size each way, each pixel the average of four; colours weighed by their alpha where cut is set, so a
// leaf's edge doesn't take the colour of what was cut away.
Picture picture_half(const Picture *picture, bool cut);
// A copy no longer than side a side, halved until it is.
Picture picture_fit(const Picture *picture, uint32_t side, bool cut);
void picture_free(Picture *picture);
// A pixel's colour between its four neighbours, the picture repeating: red, green, blue, alpha, each 0 to 1.
void picture_sample(const Picture *picture, float u, float v, float rgba[4]);
// Writes it as a JPEG.
void picture_save(const Picture *picture, const char *path);

// Textures and materials as the pack holds them.
typedef struct {
	PackTexture record;
	uint8_t *data;
	// The picture it was made from, kept for the previews, and a smaller one for surfaces seen from far off.
	Picture picture;
	Picture small;
} Texture;

typedef struct {
	PackMaterial record;
	char name[64];
} Material;

extern Texture *textures;
extern uint32_t texture_count;
extern Material *materials;
extern uint32_t material_count;

// Packs a picture with all its smaller levels: PACK_DXT1 for colour, PACK_DXT5 for colour with alpha. The texture
// keeps the picture.
uint32_t texture_add(Picture picture, uint32_t format);
// Packs a picture of normals, x in alpha and y in green, the way that keeps them finest in PACK_DXT5.
uint32_t texture_add_normals(Picture picture);
uint32_t material_add(const char *name, uint32_t colour, uint32_t normals, uint32_t flags, float shine,
	float tightness, float relief, float metres);
// A material from a Poly Haven texture's folder under the assets: its colour, with some of its own shade baked in,
// and its normals, each no longer than its side.
uint32_t material_load(const char *assets, const char *name, uint32_t colour_side, uint32_t normals_side,
	float metres, float shine, float tightness, float relief);
uint32_t material_find(const char *name);

// Meshes (bake_mesh.c)

typedef struct {
	float p[3];
	float n[3];
	// The tangent, and in its fourth the bitangent's sign.
	float t[4];
	float uv[2];
	// How much sky it sees, how it sways, soot, and a spare: 0 to 255.
	uint8_t marks[4];
} Vertex;

enum {
	MARK_SKY,
	MARK_SWAY,
	MARK_SOOT,
	MARK_SPARE,
};

typedef struct {
	uint32_t material;
	float tint[3];
	// The inside of a building (PACK_INNER): made while mesh_inner is set.
	bool inner;
	Vertex *vertices;
	uint32_t vertex_count;
	uint32_t vertex_room;
	uint32_t *indices;
	// Which piece of its mesh each triangle is part of, from 1; 0 for none.
	uint32_t *pieces;
	uint32_t index_count;
	uint32_t index_room;
	// The far form's triangles, of the same vertices; far_same where they are the near form's.
	uint32_t *far;
	uint32_t far_count;
	bool far_same;
} Part;

// A piece of a mesh that can come away (src/pack.h, PackPiece). Here pieces are numbered from 1, 0 for none.
typedef struct {
	uint32_t kind;
	float out[3];
	// A wall's: the piece it stands on.
	uint32_t under;
	uint32_t links[4];
	// What mesh_finish_pieces works out: the box round it, what its wreckage is made of, and for a slab how many
	// slabs from a wall that carries one it may lie (PACK_NONE for any).
	float low[3];
	float high[3];
	uint32_t material;
	float tint[3];
	uint32_t limit;
} PieceInfo;

// A run of a piece's triangles in a part's near form: a piece, a part of its mesh, and indices of that part.
typedef struct {
	uint32_t piece;
	uint32_t part;
	uint32_t first;
	uint32_t count;
} Run;

typedef struct {
	char name[64];
	Part *parts;
	uint32_t part_count;
	// Built where it stands in the world, once: the set's own shadows fall on it. Else a thing placed many times,
	// shaded by itself alone.
	bool placed;
	// Ground: it casts no shadow of its own.
	bool flat;
	float centre[3];
	float radius;
	// The box round it.
	float low[3];
	float high[3];
	// The pieces it comes apart in, for a building, and their triangles; none for anything else.
	PieceInfo *piece_info;
	uint32_t piece_count;
	Run *runs;
	uint32_t run_count;
} Mesh;

typedef struct {
	PackObject record;
} Object;

extern Mesh **meshes;
extern uint32_t mesh_count;
extern Object *objects;
extern uint32_t object_count;

// A new mesh, in the list.
Mesh *mesh_new(const char *name);
uint32_t mesh_index(const Mesh *mesh);
// The piece the triangles made from now on are part of, 0 for none; and whether they are the inside of a building.
extern uint32_t mesh_piece;
extern bool mesh_inner;
// A new piece of a mesh, out the way it faces: its number, from 1.
uint32_t mesh_piece_new(Mesh *mesh, uint32_t kind, Vec3 out);
// The mesh's part of a material and tint, made if it has none.
Part *mesh_part(Mesh *mesh, uint32_t material, const float tint[3]);
uint32_t part_vertex(Part *part, const Vertex *vertex);
void part_triangle(Part *part, uint32_t a, uint32_t b, uint32_t c);
// Where pictures are laid from: near the set for what is built where it stands, and a thing's own middle for a
// thing built about it.
extern Vec3 mesh_picture_origin;
// A flat face of three or more corners, counter-clockwise seen from its front, its picture laid on it by where it is
// in the world, so neighbours' pictures run on into each other. marks NULL for a face in the open.
void part_face(Part *part, const Vec3 *corners, uint32_t count, const uint8_t marks[4]);
// A face pushed back into a slab: its front, its back and its edges each of a material, each with a tint.
typedef struct {
	uint32_t front;
	uint32_t back;
	uint32_t edge;
	const float *front_tint;
	const float *back_tint;
	const float *edge_tint;
} Skin;
void mesh_slab(Mesh *mesh, const Vec3 *corners, uint32_t count, float thickness, const Skin *skin,
	const uint8_t marks[4]);
// A box standing on the ground plane of its own axes: from (x0, y0, z0) to (x1, y1, z1), turned by yaw about the
// world's up through origin, all six faces of one material.
void mesh_box(Mesh *mesh, uint32_t material, const float tint[3], Vec3 origin, float yaw, Vec3 low, Vec3 high,
	const uint8_t marks[4]);
// A tube along an axis from a to b, of this radius at each end and this many sides, with or without its ends.
void mesh_tube(Mesh *mesh, uint32_t material, const float tint[3], Vec3 a, Vec3 b, float radius_a, float radius_b,
	uint32_t sides, bool cap_a, bool cap_b);
// Works out each vertex's tangent from the triangles' pictures, for meshes that come without.
void mesh_tangents(Mesh *mesh);
// Moves and turns every vertex: rows as PackObject has them.
void mesh_transform(Mesh *mesh, const float rows[3][4]);
// Joins vertices that are the same, orders the triangles for the GPU, and gives the mesh a far form of about
// far_triangles, its near form brought down to near_triangles first where it has more; 0 leaves a form as it is.
void mesh_finish(Mesh *mesh, uint32_t near_triangles, uint32_t far_triangles);
// Before mesh_finish: takes out of each part the triangles that add nothing to its shape, a level roof's or a plain
// wall's, leaving the part's own edge alone and moving nothing further than metres.
void mesh_tidy(Mesh *mesh, float metres);
// For a building, in place of mesh_finish: joins vertices, puts each part's triangles in the order of their
// pieces, in runs a whole number of words long, cuts a part too long for one draw in two, gives the outside a far
// form of about far_triangles and the inside none, and works out each piece's box, wreckage and hold.
void mesh_finish_pieces(Mesh *mesh, uint32_t far_triangles);
// A piece as the pack and the console have it, all but where its triangles are: its kind, its box, what holds it and
// what its wreckage is made of. The piece is counted from 0 here.
void mesh_piece_record(const Mesh *mesh, uint32_t piece, PackPiece *record);
// The ball and the box round it.
void mesh_bounds(Mesh *mesh);
uint32_t mesh_triangles(const Mesh *mesh);

// Puts a mesh in the world: at a place, turned by yaw about up, scaled. Returns the object's number.
uint32_t object_place(const Mesh *mesh, Vec3 at, float yaw, float scale, uint32_t flags, const float tint[3],
	float reach);
// The same, tipped as well: turned by pitch about its own x and roll about its own z before the yaw.
uint32_t object_place_tipped(const Mesh *mesh, Vec3 at, float yaw, float pitch, float roll, float scale,
	uint32_t flags, const float tint[3], float reach);
// A place of the object's own axes in the world.
Vec3 object_point(const PackObject *object, Vec3 own);

// Models (bake_gltf.c)

// Reads a Poly Haven model, a glTF file with its data and pictures beside it in assets/models/<name>, into meshes:
// one of all of it, or, where split is set, one for each thing in it, each stood on the ground about its own middle.
// Pictures are made no longer than side a side, normals pictures than normals_side, 0 for none of them. Returns how
// many meshes it made, their pointers in made (room for made_room).
uint32_t model_load(const char *assets, const char *name, bool split, uint32_t side, uint32_t normals_side, float shine,
	Mesh **made, uint32_t made_room);

// Light (bake_light.c)

// Gathers every triangle of every object that stands still and isn't a small detail, for rays to be cast at.
void light_gather(void);
// Whether a ray from a place along a direction, both in the world, meets anything within reach.
bool light_blocked(Vec3 from, Vec3 direction, float reach);
// Gives each vertex of the placed meshes how much of the sky it sees, and each other mesh the same by itself alone,
// standing on flat ground.
void light_shade(void);
// The box of the world the sun's picture must cover: what casts a shadow in it, and its ground.
extern float light_cover_low[3];
extern float light_cover_high[3];
// The sun's view: fills the header's shadow fields and returns the picture, width by height 16-bit depths.
uint16_t *light_shadow(PackHeader *header, Vec3 sun, uint32_t width, uint32_t height);
// How much of the sun a place sees through the shadow picture, 0 or 1, as the console's shaders work it out.
float light_sun(const PackHeader *header, const uint16_t *shadow, Vec3 at);

// The set and the tank (bake_set.c, bake_house.c, bake_tank.c)

// The materials everything built here is made of.
typedef struct {
	uint32_t asphalt, concrete, sand, stony, gravel, dry_grass, grass, burned, stucco, tiles, tiles_dark, block, shutter,
		planks, drywall, board, armour, rust, glass;
} SetMaterials;
extern SetMaterials set_materials;

// Axes of its own for a lot or a house: a place on the ground, and a turn about up. Its own x runs along the street
// and its own z into the lot.
typedef struct {
	Vec3 origin;
	float yaw;
} Frame;
// A place of a frame's own axes in the world: a along its x, h up, b along its z.
Vec3 frame_point(const Frame *frame, float a, float h, float b);

// A house: a main body, its front wall along the frame's x through the origin and the rest of it behind, and a
// garage standing out in front of one end. Built of slabs a bay wide, so that it can come apart one day.
typedef struct {
	Frame frame;
	float width;
	float depth;
	// -1 for a garage at the low end of its x, 1 at the high end, 0 for none.
	int garage_side;
	float garage_width;
	float garage_reach;
	// Where along the front wall the door is.
	float door_a;
	uint32_t storeys;
	float stucco[3];
	float trim[3];
	float roof_tint[3];
	float door_tint[3];
	uint32_t roof;
	// 0 for sound, up to 1 for burnt out: soot, glass gone, the roof fallen in.
	float burnt;
	// Not finished: bare board, no roof, no glass.
	bool bare;
	uint32_t seed;
} House;
// Builds it where it stands, into a new mesh, which the caller finishes and places.
Mesh *house_build(const House *house, const char *name);

// The ground at the map's middle, as the land has it.
extern float set_ground;
// The map (bake_city.c). The land's heights from the survey, WORLD_SAMPLES squared of them, metres.
void city_land(float *land);
// Builds everything that stands on the map, the ground's pictures, the sky and the border; height gives the
// land's height anywhere.
void city_build(const char *assets, float (*height)(float x, float z), PackHeader *header);
// The unit vector to the sun, which the sky's picture decides: after city_build.
Vec3 city_sun(void);
void tank_build(const char *assets, PackHeader *header);
// The shards a building leaves as it comes apart, and the tank's shell: after city_build.
void wreck_build(PackHeader *header);
// Draws the tank's parts where they sit when it stands at a place, for the previews: each call is one mesh and its
// rows.
void tank_pose(const PackHeader *header, Vec3 at, float yaw, void (*draw)(const Mesh *mesh, const float rows[3][4]));

// The survey (bake_survey.c): the real place the map is made from, as tools/map/survey.sh measured it from the
// United States' laser scan and photographs from the air, and as OpenStreetMap draws its streets and outlines. All of
// it in the world's metres, x east and z south, the place in tools/map/place.txt at the world's middle.

// A square of cells about the world's middle, rows from the north: first is the world x and z of its corner.
typedef struct {
	uint32_t side;
	float first;
	float cell;
	float *values;
} Grid;
// The cell's value at a place, -9999 where the grid has none.
float grid_at(const Grid *grid, float x, float z);

// One of OpenStreetMap's ways, or a place of its own: its corners in the world, and its tags as OpenStreetMap
// wrote them.
typedef struct {
	int64_t id;
	uint32_t first;
	uint32_t count;
	// An outline, its last corner joined to its first (and not held twice).
	bool closed;
	float low[2];
	float high[2];
	float middle[2];
	float area;
	Json tags;
} Way;

enum { SURVEY_BORDER_MAX = 64 };

typedef struct {
	double lat, lon, lat_metres, lon_metres;
	float half;
	// The highest thing in each cell, metres over the sea: fine near the middle, coarser round about. The bare ground.
	Grid top_near, top_far, ground;
	// The land far round, metres over the sea, for the mountains on the skyline: finer near, coarser far. Either may
	// be missing (no values).
	Grid hills_near, hills_far;
	float ground_low, ground_high;
	// Photographs from the air, and the same with near infrared for red, red for green and green for blue.
	Picture photo_near, plants_near, photo_far, plants_far;
	float photo_near_reach;
	Way *ways;
	uint32_t way_count;
	float (*points)[2];
	uint32_t point_count;
	Way *spots;
	uint32_t spot_count;
	// The edge of the ground a player may be on (tools/map/border.txt).
	float border[SURVEY_BORDER_MAX][2];
	uint32_t border_count;
} Survey;
extern Survey survey;

void survey_load(const char *folder, const char *osm, const char *border);
// A place in the world from its latitude and longitude.
void survey_place(double lat, double lon, float *x, float *z);
// The bare ground's height at a place, metres over the sea.
float survey_ground(float x, float z);
// How high the highest thing at a place stands over the ground: 0 on open ground.
float survey_top(float x, float z);
// The photograph's colour at a place, and how much of a plant is there, 0 to 1.
void survey_colour(float x, float z, float rgb[3]);
float survey_plants(float x, float z);
bool survey_inside(float x, float z);
// How far inside the border a place is, less than 0 outside it.
float survey_border_distance(float x, float z);
bool way_tag(const Way *way, const char *name, char *text, size_t room);
bool way_is(const Way *way, const char *name, const char *value);
float way_number(const Way *way, const char *name, float otherwise);
bool way_holds(const Way *way, float x, float z);
// Two pictures of the survey from straight above: preview_survey_shape.jpg and preview_survey_photo.jpg.
void survey_preview(const char *folder);

// Smoke's pictures (bake_smoke.c): small clouds, each lit from six sides.
void smoke_build(PackHeader *header);

// What breaks, tried (bake_trial.c)

enum { HURTS = 3, HURT_SHARDS = 320 };

// A shard of wreckage where it came to lie: which of the pack's shards, in what material, and its rows.
typedef struct {
	uint32_t shard;
	uint32_t material;
	float tint[3];
	float rows[3][4];
} HurtShard;

// A building hit as the gun would hit it, for a preview: its mesh, which of the mesh's pieces have gone (by their
// numbers, counted from 1), the wreckage, and where to look at it from.
typedef struct {
	const Mesh *mesh;
	uint8_t *gone;
	Vec3 eye;
	Vec3 target;
	HurtShard shards[HURT_SHARDS];
	uint32_t shard_count;
} Hurt;

extern Hurt hurts[HURTS];
extern uint32_t hurt_count;

// Runs the console's own rules of what breaks (src/wreck.c) on the map's buildings, says what came of it, and
// fills hurts. Returns how many of its trials failed.
uint32_t trial_run(float (*height)(float x, float z));

// Previews (bake_preview.c)

// Draws the set from a few places to preview_<n>.jpg in a folder, with the pictures, the sun and the shadows the
// console will use, though not its shaders.
void preview_draw(const char *folder, const PackHeader *header, const uint16_t *shadow,
	float (*height)(float x, float z));
// One picture of every material and every mesh, in rows.
void preview_sheet(const char *folder);

#endif
