// The set: a walled block of desert suburb, the small town the game is tried out on. A main street runs east to west
// through it with a court off each side; houses stand on lots along them, a park and a half-built lot fill the
// north-east and a staging yard the south-west. Its ground is its own, laid over the land, which lies sunk beneath it
// (src/world.h): streets, walks, drives, yards and floors, each a region with its own height and picture.
//
// Places here are in the set's own u and v, metres east and south of its middle.

#include "bake.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/world.h"

float set_ground = WORLD_SET_GROUND;
SetMaterials set_materials;
SetSurface set_surface_grid;

static float (*land_height)(float x, float z);
static const char *assets_folder;
static uint32_t seed = 0x5EED1234u;

#define PI 3.14159265f

// Heights over set_ground.
#define ROAD_H 0.10f
#define WALK_H 0.25f
#define SLAB_H 0.30f
// How wide a walk is, its curb with it.
#define WALK 2.0f

static Vec3 here(float u, float h, float v)
{
	return vec3(WORLD_SET_X + u, set_ground + h, WORLD_SET_Z + v);
}

// The ground's regions

typedef struct {
	uint32_t material;
	// What its edge down to the next region is made of.
	uint32_t edge;
	float tint[3];
	float height;
	// Slopes down to the road's height over the first of it from the road's edge: a drive.
	bool ramp;
} Group;

// A box with rounded corners; a disc is a box of no size, all corner.
typedef struct {
	uint32_t group;
	float cu, cv, hu, hv, round;
} Shape;

enum {
	GROUPS_MAX = 32,
	SHAPES_MAX = 4096,
	// Corners two to a metre; blocks of four cells; a mesh for each square of sixteen blocks.
	BLOCK_CELLS = 4,
	TILE_BLOCKS = 16,
	GRID_HALF_U = 96,
	GRID_HALF_V = 88,
	COLUMNS = GRID_HALF_U * 4,
	ROWS = GRID_HALF_V * 4,
};
#define CELL 0.5f

static Group groups[GROUPS_MAX];
static uint32_t group_count;
static Shape shapes[SHAPES_MAX];
static uint32_t shape_count;
// Later groups lie over earlier ones.
static uint32_t g_sand, g_stony, g_gravel, g_dry, g_lawn, g_burned, g_path, g_walk, g_drive, g_slab, g_road;

static uint32_t group_new(uint32_t material, uint32_t edge, float red, float green, float blue, float height, bool ramp)
{
	if (group_count == GROUPS_MAX)
		fail("too many kinds of ground");
	groups[group_count] = (Group){ material, edge, { red, green, blue }, height, ramp };
	return group_count++;
}

static void shape_box(uint32_t group, float u0, float v0, float u1, float v1, float round)
{
	if (shape_count == SHAPES_MAX)
		fail("too many shapes of ground");
	const float low_u = fminf(u0, u1), high_u = fmaxf(u0, u1);
	const float low_v = fminf(v0, v1), high_v = fmaxf(v0, v1);
	const float hu = (high_u - low_u) * 0.5f;
	const float hv = (high_v - low_v) * 0.5f;
	round = fminf(round, fminf(hu, hv));
	shapes[shape_count++] = (Shape){ group, (low_u + high_u) * 0.5f, (low_v + high_v) * 0.5f, hu, hv, round };
}

static void shape_disc(uint32_t group, float u, float v, float radius)
{
	if (shape_count == SHAPES_MAX)
		fail("too many shapes of ground");
	shapes[shape_count++] = (Shape){ group, u, v, radius, radius, radius };
}

// How far outside a shape a place is; negative inside.
static float shape_distance(const Shape *shape, float u, float v)
{
	const float qu = fabsf(u - shape->cu) - (shape->hu - shape->round);
	const float qv = fabsf(v - shape->cv) - (shape->hv - shape->round);
	const float ou = qu > 0.0f ? qu : 0.0f;
	const float ov = qv > 0.0f ? qv : 0.0f;
	const float inside = fminf(fmaxf(qu, qv), 0.0f);
	return sqrtf(ou * ou + ov * ov) + inside - shape->round;
}

static float group_distance(uint32_t group, float u, float v)
{
	float nearest = 1e30f;
	for (uint32_t i = 0; i < shape_count; i++)
		if (shapes[i].group == group)
			nearest = fminf(nearest, shape_distance(&shapes[i], u, v));
	return nearest;
}

// The group that lies on top at a place, or GROUPS_MAX where the set has no ground.
static uint32_t group_at(float u, float v)
{
	uint32_t top = GROUPS_MAX;
	for (uint32_t i = 0; i < shape_count; i++)
		if ((top == GROUPS_MAX || shapes[i].group > top) && shape_distance(&shapes[i], u, v) < 0.0f)
			top = shapes[i].group;
	return top;
}

static float group_height(uint32_t group, float u, float v)
{
	const Group *const g = &groups[group];
	if (!g->ramp)
		return g->height;
	const float from_road = group_distance(g_road, u, v);
	const float t = from_road < 0.0f ? 0.0f : from_road > 0.8f ? 1.0f : from_road / 0.8f;
	return ROAD_H + 0.02f + (g->height - ROAD_H - 0.02f) * t;
}

float set_surface(float x, float z)
{
	const float u = x - WORLD_SET_X;
	const float v = z - WORLD_SET_Z;
	const uint32_t group = group_at(u, v);
	if (group == GROUPS_MAX)
		return land_height(x, z);
	return set_ground + group_height(group, u, v);
}

// The meshes of the ground

typedef struct {
	float u, v;
} Flat;

// Each group's field at each corner: negative where the group is the ground.
static float *fields[GROUPS_MAX];
static uint8_t *whole[GROUPS_MAX];

static size_t corner_index(uint32_t column, uint32_t row)
{
	return (size_t)row * (COLUMNS + 1) + column;
}

static Flat corner_place(uint32_t column, uint32_t row)
{
	return (Flat){ (float)column * CELL - (float)GRID_HALF_U, (float)row * CELL - (float)GRID_HALF_V };
}

// Where a field crosses nothing between two corners, worked out the same whichever way round they are given.
static Flat crossing(Flat a, float fa, Flat b, float fb)
{
	if (b.v < a.v || (b.v == a.v && b.u < a.u)) {
		const Flat kept = a;
		const float kept_f = fa;
		a = b;
		fa = fb;
		b = kept;
		fb = kept_f;
	}
	const float t = fa / (fa - fb);
	return (Flat){ a.u + (b.u - a.u) * t, a.v + (b.v - a.v) * t };
}

static void ground_face(Mesh *mesh, uint32_t group, const Flat *points, uint32_t count)
{
	Vec3 corners[16];
	for (uint32_t i = 0; i < count; i++)
		corners[i] = here(points[i].u, group_height(group, points[i].u, points[i].v), points[i].v);
	part_face(mesh_part(mesh, groups[group].material, groups[group].tint), corners, count, NULL);
}

// The edge of a region, down into the ground, facing out of it.
static void ground_edge(Mesh *mesh, uint32_t group, Flat a, Flat b)
{
	const Vec3 quad[4] = {
		here(a.u, group_height(group, a.u, a.v), a.v),
		here(a.u, -0.45f, a.v),
		here(b.u, -0.45f, b.v),
		here(b.u, group_height(group, b.u, b.v), b.v),
	};
	part_face(mesh_part(mesh, groups[group].edge, groups[group].tint), quad, 4, NULL);
}

static void ground_cell(Mesh *mesh, uint32_t group, uint32_t column, uint32_t row)
{
	// Round the cell with the ground on the left seen from above.
	static const uint8_t ROUND[4][2] = { { 0, 0 }, { 0, 1 }, { 1, 1 }, { 1, 0 } };
	Flat places[4];
	float values[4];
	bool any = false;
	for (uint32_t k = 0; k < 4; k++) {
		places[k] = corner_place(column + ROUND[k][0], row + ROUND[k][1]);
		values[k] = fields[group][corner_index(column + ROUND[k][0], row + ROUND[k][1])];
		any = any || values[k] < 0.0f;
	}
	if (!any)
		return;
	Flat points[8];
	bool leaves[8];
	uint32_t count = 0;
	for (uint32_t k = 0; k < 4; k++) {
		const uint32_t next = (k + 1) % 4;
		if (values[k] < 0.0f) {
			points[count] = places[k];
			leaves[count++] = false;
		}
		if ((values[k] < 0.0f) != (values[next] < 0.0f)) {
			points[count] = crossing(places[k], values[k], places[next], values[next]);
			leaves[count++] = values[k] < 0.0f;
		}
	}
	if (count < 3)
		return;
	ground_face(mesh, group, points, count);
	for (uint32_t i = 0; i < count; i++)
		if (leaves[i])
			ground_edge(mesh, group, points[i], points[(i + 1) % count]);
}

static bool block_whole(uint32_t group, int32_t block_u, int32_t block_v)
{
	if (block_u < 0 || block_v < 0 || block_u >= COLUMNS / BLOCK_CELLS || block_v >= ROWS / BLOCK_CELLS)
		return false;
	return whole[group][(size_t)block_v * (COLUMNS / BLOCK_CELLS) + (size_t)block_u] != 0;
}

// A block that is all one region: a fan about its middle, each side one edge where its neighbour is whole too and
// a cell at a time where it isn't, so no corner of a neighbour's cells falls along an edge of this.
static void ground_block(Mesh *mesh, uint32_t group, uint32_t block_u, uint32_t block_v)
{
	const uint32_t c0 = block_u * BLOCK_CELLS;
	const uint32_t r0 = block_v * BLOCK_CELLS;
	Flat ring[4 * BLOCK_CELLS];
	uint32_t count = 0;
	// Down the low-u side, along the high-v side, up the high-u side, back along the low-v side.
	const bool fine[4] = {
		!block_whole(group, (int32_t)block_u - 1, (int32_t)block_v),
		!block_whole(group, (int32_t)block_u, (int32_t)block_v + 1),
		!block_whole(group, (int32_t)block_u + 1, (int32_t)block_v),
		!block_whole(group, (int32_t)block_u, (int32_t)block_v - 1),
	};
	for (uint32_t side = 0; side < 4; side++) {
		const uint32_t step = fine[side] ? 1 : BLOCK_CELLS;
		for (uint32_t i = 0; i < BLOCK_CELLS; i += step) {
			uint32_t column = c0;
			uint32_t row = r0;
			switch (side) {
			case 0:
				row = r0 + i;
				break;
			case 1:
				column = c0 + i;
				row = r0 + BLOCK_CELLS;
				break;
			case 2:
				column = c0 + BLOCK_CELLS;
				row = r0 + BLOCK_CELLS - i;
				break;
			default:
				column = c0 + BLOCK_CELLS - i;
				break;
			}
			ring[count++] = corner_place(column, row);
		}
	}
	if (count == 4) {
		ground_face(mesh, group, ring, 4);
		return;
	}
	const Flat middle = corner_place(c0 + BLOCK_CELLS / 2, r0 + BLOCK_CELLS / 2);
	for (uint32_t i = 0; i < count; i++) {
		const Flat triangle[3] = { middle, ring[i], ring[(i + 1) % count] };
		ground_face(mesh, group, triangle, 3);
	}
}

static void ground_build(void)
{
	const size_t corners = (size_t)(COLUMNS + 1) * (ROWS + 1);
	const uint32_t blocks_u = COLUMNS / BLOCK_CELLS;
	const uint32_t blocks_v = ROWS / BLOCK_CELLS;
	for (uint32_t g = 0; g < group_count; g++) {
		fields[g] = need(corners * sizeof fields[g][0]);
		whole[g] = need((size_t)blocks_u * blocks_v);
		for (size_t i = 0; i < corners; i++)
			fields[g][i] = 1e30f;
	}
	for (uint32_t i = 0; i < shape_count; i++) {
		const Shape *const shape = &shapes[i];
		float *const field = fields[shape->group];
#pragma omp parallel for
		for (uint32_t row = 0; row <= ROWS; row++)
			for (uint32_t column = 0; column <= COLUMNS; column++) {
				const Flat at = corner_place(column, row);
				const float distance = shape_distance(shape, at.u, at.v);
				const size_t index = corner_index(column, row);
				if (distance < field[index])
					field[index] = distance;
			}
	}
	// A group is the ground where it is and no later group is.
	for (size_t i = 0; i < corners; i++) {
		float over = 1e30f;
		for (uint32_t g = group_count; g-- > 0;) {
			const float own = fields[g][i];
			fields[g][i] = fmaxf(own, -over);
			over = fminf(over, own);
		}
	}
	// What drives on the set reads its heights from the corners.
	set_surface_grid.columns = COLUMNS + 1;
	set_surface_grid.rows = ROWS + 1;
	set_surface_grid.first_x = WORLD_SET_X - (float)GRID_HALF_U;
	set_surface_grid.first_z = WORLD_SET_Z - (float)GRID_HALF_V;
	set_surface_grid.cell = CELL;
	set_surface_grid.heights = need(corners);
	for (uint32_t row = 0; row <= ROWS; row++)
		for (uint32_t column = 0; column <= COLUMNS; column++) {
			const Flat at = corner_place(column, row);
			const uint32_t group = group_at(at.u, at.v);
			uint8_t steps = 255;
			if (group != GROUPS_MAX) {
				const float height = group_height(group, at.u, at.v) + 0.5f;
				const float count = height * 128.0f + 0.5f;
				steps = (uint8_t)(count < 0.0f ? 0.0f : count > 254.0f ? 254.0f : count);
			}
			set_surface_grid.heights[corner_index(column, row)] = steps;
		}
	for (uint32_t g = 0; g < group_count; g++)
		for (uint32_t bv = 0; bv < blocks_v; bv++)
			for (uint32_t bu = 0; bu < blocks_u; bu++) {
				bool all = !groups[g].ramp;
				for (uint32_t j = 0; j <= BLOCK_CELLS && all; j++)
					for (uint32_t i = 0; i <= BLOCK_CELLS && all; i++)
						all = fields[g][corner_index(bu * BLOCK_CELLS + i, bv * BLOCK_CELLS + j)] < 0.0f;
				whole[g][(size_t)bv * blocks_u + bu] = all;
			}
	uint32_t triangles = 0;
	for (uint32_t tile_v = 0; tile_v * TILE_BLOCKS < blocks_v; tile_v++)
		for (uint32_t tile_u = 0; tile_u * TILE_BLOCKS < blocks_u; tile_u++) {
			char name[64];
			snprintf(name, sizeof name, "ground %u %u", (unsigned)tile_u, (unsigned)tile_v);
			Mesh *const mesh = mesh_new(name);
			mesh->placed = true;
			mesh->flat = true;
			for (uint32_t g = 0; g < group_count; g++)
				for (uint32_t bv = tile_v * TILE_BLOCKS; bv < (tile_v + 1) * TILE_BLOCKS && bv < blocks_v; bv++)
					for (uint32_t bu = tile_u * TILE_BLOCKS; bu < (tile_u + 1) * TILE_BLOCKS && bu < blocks_u; bu++) {
						if (block_whole(g, (int32_t)bu, (int32_t)bv)) {
							ground_block(mesh, g, bu, bv);
							continue;
						}
						for (uint32_t j = 0; j < BLOCK_CELLS; j++)
							for (uint32_t i = 0; i < BLOCK_CELLS; i++)
								ground_cell(mesh, g, bu * BLOCK_CELLS + i, bv * BLOCK_CELLS + j);
					}
			mesh_finish(mesh, 0, 0);
			triangles += mesh_triangles(mesh);
			if (mesh_triangles(mesh))
				object_place(mesh, vec3(0.0f, 0.0f, 0.0f), 0.0f, 1.0f, PACK_GROUND, NULL, 0.0f);
		}
	printf("bake: the set's ground is %u triangles in %u kinds\n", (unsigned)triangles, (unsigned)group_count);
	for (uint32_t g = 0; g < group_count; g++) {
		free(fields[g]);
		free(whole[g]);
	}
}

// Walls of block

static const float BLOCK_TINT[3] = { 0.90f, 0.84f, 0.76f };

// A wall from one place to another, with a cap along its top and a pier at each end and every few metres between.
static void wall_line(Mesh *mesh, float u0, float v0, float u1, float v1, float height, const float tint[3])
{
	const float length = sqrtf((u1 - u0) * (u1 - u0) + (v1 - v0) * (v1 - v0));
	if (length < 0.3f)
		return;
	const float yaw = atan2f(v1 - v0, u1 - u0);
	const Vec3 origin = here(u0, 0.0f, v0);
	const uint32_t block = set_materials.block;
	mesh_box(mesh, block, tint, origin, yaw, vec3(0.0f, -0.6f, -0.10f), vec3(length, height, 0.10f), NULL);
	mesh_box(mesh, set_materials.concrete, tint, origin, yaw, vec3(0.0f, height, -0.14f),
		vec3(length, height + 0.06f, 0.14f), NULL);
	uint32_t piers = (uint32_t)(length / 4.8f + 0.5f);
	piers = piers ? piers : 1;
	for (uint32_t i = 0; i <= piers; i++) {
		const float s = length * (float)i / (float)piers;
		mesh_box(mesh, block, tint, origin, yaw, vec3(s - 0.20f, -0.6f, -0.20f), vec3(s + 0.20f, height + 0.10f, 0.20f),
			NULL);
		mesh_box(mesh, set_materials.concrete, tint, origin, yaw, vec3(s - 0.24f, height + 0.10f, -0.24f),
			vec3(s + 0.24f, height + 0.17f, 0.24f), NULL);
	}
}

// The things that stand about: models

typedef struct {
	const char *name;
	// A file of several things, each to be its own.
	bool split;
	uint16_t side;
	uint16_t normals;
	float shine;
	uint32_t near_triangles;
	uint32_t far_triangles;
	// Sways in the wind.
	bool plant;
	Mesh *pieces[24];
	uint32_t count;
} Prop;

static Prop props[] = {
	{ "street_lamp_01", false, 256, 128, 0.30f, 1400, 160, false, { 0 }, 0 },
	{ "street_lamp_02", false, 256, 128, 0.30f, 1400, 160, false, { 0 }, 0 },
	{ "fire_hydrant", false, 256, 128, 0.35f, 900, 120, false, { 0 }, 0 },
	{ "metal_trash_can", false, 256, 128, 0.40f, 900, 120, false, { 0 }, 0 },
	{ "concrete_road_barrier", false, 256, 256, 0.08f, 700, 100, false, { 0 }, 0 },
	{ "concrete_road_barrier_02", false, 256, 256, 0.08f, 700, 100, false, { 0 }, 0 },
	{ "covered_car", false, 512, 256, 0.20f, 3000, 400, false, { 0 }, 0 },
	{ "old_tyre", false, 256, 128, 0.10f, 600, 80, false, { 0 }, 0 },
	{ "utility_box_01", false, 256, 128, 0.25f, 700, 100, false, { 0 }, 0 },
	{ "utility_box_02", false, 256, 128, 0.25f, 700, 100, false, { 0 }, 0 },
	{ "exterior_aircon_unit", false, 256, 128, 0.30f, 900, 120, false, { 0 }, 0 },
	{ "water_manhole_cover", false, 256, 128, 0.30f, 300, 60, false, { 0 }, 0 },
	{ "trashbag", false, 256, 128, 0.35f, 600, 80, false, { 0 }, 0 },
	{ "cardboard_box_01", false, 256, 128, 0.05f, 300, 60, false, { 0 }, 0 },
	{ "Barrel_01", false, 256, 128, 0.35f, 700, 100, false, { 0 }, 0 },
	{ "Barrel_02", false, 256, 128, 0.35f, 700, 100, false, { 0 }, 0 },
	{ "barrel_03", false, 256, 128, 0.35f, 700, 100, false, { 0 }, 0 },
	{ "propane_tank", false, 256, 128, 0.35f, 700, 100, false, { 0 }, 0 },
	{ "plastic_crate_02", false, 256, 128, 0.20f, 700, 100, false, { 0 }, 0 },
	{ "wooden_crate_02", false, 256, 128, 0.08f, 500, 80, false, { 0 }, 0 },
	{ "metal_jerrycan_green", false, 256, 128, 0.35f, 600, 80, false, { 0 }, 0 },
	{ "old_military_crate", false, 256, 128, 0.10f, 600, 80, false, { 0 }, 0 },
	{ "ammo_box", false, 256, 128, 0.30f, 500, 80, false, { 0 }, 0 },
	{ "planter_box_01", false, 256, 128, 0.08f, 600, 80, false, { 0 }, 0 },
	{ "potted_plant_04", false, 256, 128, 0.08f, 1200, 150, true, { 0 }, 0 },
	{ "cement_bag", false, 256, 128, 0.05f, 400, 60, false, { 0 }, 0 },
	{ "can_rusted", false, 128, 64, 0.30f, 200, 40, false, { 0 }, 0 },
	{ "garden_gnome", false, 256, 128, 0.25f, 800, 100, false, { 0 }, 0 },
	{ "football", false, 128, 64, 0.20f, 300, 60, false, { 0 }, 0 },
	{ "rusted_wheel_rim_01", false, 256, 128, 0.30f, 700, 100, false, { 0 }, 0 },
	{ "wooden_picnic_table", false, 256, 128, 0.08f, 900, 120, false, { 0 }, 0 },
	{ "painted_wooden_bench", false, 256, 128, 0.10f, 900, 120, false, { 0 }, 0 },
	{ "ladder_sectioned_01", false, 256, 128, 0.35f, 900, 120, false, { 0 }, 0 },
	{ "portable_generator", false, 256, 128, 0.30f, 1500, 160, false, { 0 }, 0 },
	{ "plastic_bottle_gallon", false, 128, 64, 0.40f, 300, 60, false, { 0 }, 0 },
	{ "power_box_01", false, 256, 128, 0.25f, 700, 100, false, { 0 }, 0 },
	{ "hand_truck", false, 256, 128, 0.30f, 900, 120, false, { 0 }, 0 },
	{ "WetFloorSign_01", false, 128, 64, 0.30f, 300, 60, false, { 0 }, 0 },
	{ "namaqualand_boulder_02", false, 256, 256, 0.05f, 700, 90, false, { 0 }, 0 },
	{ "namaqualand_boulder_03", false, 256, 256, 0.05f, 700, 90, false, { 0 }, 0 },
	{ "namaqualand_boulder_05", false, 256, 256, 0.05f, 700, 90, false, { 0 }, 0 },
	{ "namaqualand_boulders_01", true, 256, 256, 0.05f, 500, 70, false, { 0 }, 0 },
	{ "namaqualand_rocks_01", true, 256, 128, 0.05f, 300, 50, false, { 0 }, 0 },
	{ "namaqualand_stones_01", true, 256, 128, 0.05f, 160, 40, false, { 0 }, 0 },
	{ "wild_rooibos_bush", false, 512, 128, 0.04f, 2400, 300, true, { 0 }, 0 },
	{ "quiver_tree_01", false, 512, 256, 0.06f, 5000, 500, true, { 0 }, 0 },
	{ "quiver_tree_02", false, 512, 256, 0.06f, 5000, 500, true, { 0 }, 0 },
	{ "dead_quiver_branch_01", false, 256, 128, 0.05f, 700, 100, false, { 0 }, 0 },
	{ "dead_quiver_branch_02", false, 256, 128, 0.05f, 700, 100, false, { 0 }, 0 },
	{ "dead_quiver_trunk", false, 256, 128, 0.05f, 900, 120, false, { 0 }, 0 },
	{ "crystalline_iceplant", false, 256, 128, 0.10f, 1200, 150, true, { 0 }, 0 },
	{ "shrub_02", false, 512, 128, 0.04f, 2400, 300, true, { 0 }, 0 },
	{ "shrub_03", false, 512, 128, 0.04f, 2400, 300, true, { 0 }, 0 },
	{ "shrub_04", false, 512, 128, 0.04f, 2400, 300, true, { 0 }, 0 },
	{ "dry_branches_medium_01", false, 256, 128, 0.04f, 900, 120, false, { 0 }, 0 },
	{ "weed_plant_02", false, 256, 128, 0.04f, 700, 100, true, { 0 }, 0 },
	{ "grass_bermuda_01", false, 256, 128, 0.04f, 500, 80, true, { 0 }, 0 },
	{ "flower_gazania", false, 256, 128, 0.06f, 900, 120, true, { 0 }, 0 },
};

static Prop *prop_get(const char *name)
{
	for (size_t i = 0; i < sizeof props / sizeof props[0]; i++) {
		Prop *const prop = &props[i];
		if (strcmp(prop->name, name) != 0)
			continue;
		if (prop->count)
			return prop;
		prop->count = model_load(assets_folder, name, prop->split, prop->side, prop->normals, prop->shine, prop->pieces,
			24);
		for (uint32_t p = 0; p < prop->count; p++) {
			Mesh *const mesh = prop->pieces[p];
			if (prop->plant) {
				// It sways more the higher it stands.
				const float tall = mesh->high[1] - mesh->low[1];
				for (uint32_t k = 0; k < mesh->part_count; k++)
					for (uint32_t i = 0; i < mesh->parts[k].vertex_count; i++) {
						Vertex *const vertex = &mesh->parts[k].vertices[i];
						const float up = tall > 0.01f ? (vertex->p[1] - mesh->low[1]) / tall : 0.0f;
						vertex->marks[MARK_SWAY] = (uint8_t)(255.0f * (up < 0.0f ? 0.0f : up > 1.0f ? 1.0f : up));
					}
			}
			const uint32_t before = mesh_triangles(mesh);
			mesh_finish(mesh, prop->near_triangles, prop->far_triangles);
			uint32_t far = 0;
			for (uint32_t k = 0; k < mesh->part_count; k++)
				far += (mesh->parts[k].far_same ? mesh->parts[k].index_count : mesh->parts[k].far_count) / 3;
			printf("bake: %s: %.2f by %.2f by %.2f m, %u triangles, %u near, %u far, %u parts\n", mesh->name,
				(double)(mesh->high[0] - mesh->low[0]), (double)(mesh->high[1] - mesh->low[1]),
				(double)(mesh->high[2] - mesh->low[2]), (unsigned)before, (unsigned)mesh_triangles(mesh), (unsigned)far,
				(unsigned)mesh->part_count);
		}
		return prop;
	}
	fail("the set asks for %s, which isn't among its models", name);
}

// Stands a model at a place on the ground. Returns how wide a ball holds it.
static float put_tipped(const char *name, uint32_t piece, float u, float v, float lift, float yaw, float pitch, float scale)
{
	Prop *const prop = prop_get(name);
	const Mesh *const mesh = prop->pieces[piece % prop->count];
	const float x = WORLD_SET_X + u;
	const float z = WORLD_SET_Z + v;
	const float radius = mesh->radius * scale;
	uint32_t flags = prop->plant ? PACK_SWAYS : 0;
	float reach = 0.0f;
	if (radius < 0.40f) {
		flags |= PACK_DETAIL;
	} else if (radius < 1.5f) {
		reach = 90.0f + radius * 140.0f;
	}
	object_place_tipped(mesh, vec3(x, set_surface(x, z) + lift, z), yaw, pitch, 0.0f, scale, flags, NULL, reach);
	return radius;
}

static float put(const char *name, uint32_t piece, float u, float v, float yaw, float scale)
{
	return put_tipped(name, piece, u, v, 0.0f, yaw, 0.0f, scale);
}

static float chance(void)
{
	return random_unit(&seed);
}

static float between(float low, float high)
{
	return random_between(&seed, low, high);
}

static uint32_t pick(uint32_t count)
{
	const uint32_t at = (uint32_t)(chance() * (float)count);
	return at < count ? at : count - 1;
}

// Whether a place is on open ground: sand, stones, gravel, grass or burnt ground, not paving or a floor.
static bool open_ground(float u, float v)
{
	const uint32_t group = group_at(u, v);
	return group != GROUPS_MAX && group <= g_burned;
}

// Strews models from a list over a box, on open ground alone.
static void strew(const char *const *names, uint32_t name_count, uint32_t count, float u0, float v0, float u1, float v1,
	float low_scale, float high_scale)
{
	for (uint32_t i = 0; i < count; i++) {
		for (uint32_t attempt = 0; attempt < 12; attempt++) {
			const float u = between(fminf(u0, u1), fmaxf(u0, u1));
			const float v = between(fminf(v0, v1), fmaxf(v0, v1));
			if (!open_ground(u, v))
				continue;
			put(names[pick(name_count)], pick(24), u, v, between(-PI, PI), between(low_scale, high_scale));
			break;
		}
	}
}

// The lots

typedef struct {
	float u0, v0, u1, v1;
	// The way its house looks: 'S' south, 'N' north, 'E' east, 'W' west.
	char faces;
	// 0 for an open lot, 1 for a house of one storey, 2 of two, 3 for one not finished.
	uint32_t house;
	float burnt;
	// The ground in front and behind: 'g' gravel, 'l' lawn, 'd' dry grass, 's' sand, 'r' stones.
	char front;
	char back;
	// The walls it builds: 1 the side at its low x, 2 the side at its high x, 4 the back.
	uint32_t walls;
	// How far its house stands back from the walk, and how much further than the walk its drive runs to the road.
	float setback;
	float drive_extra;
	// Which end of the house the garage is at, -1 the low end of its x and 1 the high, and how far along its x the
	// house stands from the lot's middle.
	int garage;
	float shift;
} Lot;

// A lot's own x runs west for a house that looks south, east for one that looks north, south for one that looks
// east and north for one that looks west.
// u0, v0, u1, v1, faces, house, burnt, front, back, walls, setback, drive past the walk, garage, shift
static const Lot LOTS[] = {
	// North of the main street, west to east: a corner lot, the court, three lots, a way into the park, two lots.
	{ -79.5f, -40.0f, -49.5f, -7.0f, 'S', 1, 0.0f, 'g', 'd', 1 | 4, 6.0f, 0.0f, 1, 0.0f },
	{ -38.5f, -40.0f, -14.9f, -7.0f, 'S', 2, 0.0f, 'l', 'l', 2 | 4, 6.0f, 0.0f, -1, 0.0f },
	{ -14.9f, -40.0f, 8.7f, -7.0f, 'S', 1, 0.0f, 'g', 'g', 1 | 2 | 4, 6.0f, 0.0f, 1, 0.0f },
	{ 32.3f, -40.0f, 55.9f, -7.0f, 'S', 1, 0.85f, 's', 's', 1 | 2 | 4, 6.0f, 0.0f, -1, 0.0f },
	{ 55.9f, -40.0f, 79.5f, -7.0f, 'S', 2, 0.0f, 'g', 'd', 4, 6.0f, 0.0f, 1, 0.0f },
	// South of it, west to east: a lot, the lane to the yard, three lots, the court, a corner lot.
	{ -79.5f, 7.0f, -55.9f, 40.0f, 'N', 1, 0.0f, 'd', 's', 2 | 4, 6.0f, 0.0f, -1, 0.0f },
	{ -32.3f, 7.0f, -8.7f, 40.0f, 'N', 1, 0.0f, 'g', 'g', 1 | 2 | 4, 6.0f, 0.0f, 1, 0.0f },
	{ -8.7f, 7.0f, 14.9f, 40.0f, 'N', 2, 0.35f, 'l', 'd', 2 | 4, 6.0f, 0.0f, -1, 0.0f },
	{ 14.9f, 7.0f, 38.5f, 40.0f, 'N', 1, 0.0f, 'g', 'l', 2 | 4, 6.0f, 0.0f, 1, 0.0f },
	{ 49.5f, 7.0f, 79.5f, 40.0f, 'N', 1, 0.0f, 'l', 'g', 1 | 4, 6.0f, 0.0f, -1, 0.0f },
	// The north court: a lot each side of it, and two at its end, their drives running to the round.
	{ -79.5f, -66.0f, -49.5f, -40.0f, 'E', 1, 0.0f, 'g', 's', 1, 7.5f, 0.0f, 1, 0.0f },
	{ -38.5f, -66.0f, -8.5f, -40.0f, 'W', 1, 0.0f, 'd', 'g', 2, 7.5f, 0.0f, 1, 0.0f },
	{ -79.5f, -85.5f, -44.0f, -67.5f, 'S', 1, 1.0f, 's', 's', 0, 3.5f, 3.5f, -1, -7.35f },
	{ -44.0f, -85.5f, -8.5f, -67.5f, 'S', 1, 0.0f, 'g', 'g', 2, 3.5f, 3.5f, 1, 7.35f },
	// The south court the same.
	{ 8.5f, 40.0f, 38.5f, 66.0f, 'E', 2, 0.0f, 'l', 'l', 2, 7.5f, 0.0f, -1, 0.0f },
	{ 49.5f, 40.0f, 79.5f, 66.0f, 'W', 1, 0.0f, 'g', 'd', 1, 7.5f, 0.0f, -1, 0.0f },
	{ 8.5f, 67.5f, 44.0f, 85.5f, 'N', 1, 0.0f, 'd', 'g', 2, 3.5f, 3.5f, 1, 7.35f },
	{ 44.0f, 67.5f, 79.5f, 85.5f, 'N', 1, 0.6f, 's', 's', 0, 3.5f, 3.5f, -1, -7.35f },
	// Half built, by the park.
	{ 46.0f, -85.5f, 79.5f, -44.0f, 'W', 3, 0.0f, 's', 's', 0, 9.0f, 0.0f, 1, 0.0f },
};

static const float STUCCO[6][3] = {
	{ 0.86f, 0.76f, 0.62f }, { 0.85f, 0.66f, 0.54f }, { 0.93f, 0.88f, 0.76f },
	{ 0.74f, 0.63f, 0.50f }, { 0.72f, 0.68f, 0.62f }, { 0.92f, 0.79f, 0.67f },
};
static const float TRIM[3][3] = { { 0.96f, 0.94f, 0.89f }, { 0.50f, 0.40f, 0.33f }, { 0.80f, 0.74f, 0.64f } };
static const float ROOF_TINT[3][3] = { { 1.0f, 1.0f, 1.0f }, { 0.86f, 0.80f, 0.76f }, { 0.74f, 0.70f, 0.68f } };
static const float DOOR_TINT[3][3] = { { 0.75f, 0.55f, 0.42f }, { 0.42f, 0.50f, 0.56f }, { 0.55f, 0.24f, 0.20f } };

static uint32_t yard_group(char kind)
{
	switch (kind) {
	case 'g':
		return g_gravel;
	case 'l':
		return g_lawn;
	case 'd':
		return g_dry;
	case 'r':
		return g_stony;
	default:
		return g_sand;
	}
}

// A lot as its house sees it: axes from the middle of the house's width on the lot's edge by the walk, x along
// the street and z into the lot; the lot's sides along x; its depth.
typedef struct {
	Frame frame;
	float low;
	float high;
	float depth;
} Plot;

static Plot plot_of(const Lot *lot)
{
	Plot plot;
	const float middle_u = (lot->u0 + lot->u1) * 0.5f;
	const float middle_v = (lot->v0 + lot->v1) * 0.5f;
	const bool across_u = lot->faces == 'S' || lot->faces == 'N';
	const float width = across_u ? lot->u1 - lot->u0 : lot->v1 - lot->v0;
	plot.depth = across_u ? lot->v1 - lot->v0 : lot->u1 - lot->u0;
	plot.low = -width * 0.5f - lot->shift;
	plot.high = width * 0.5f - lot->shift;
	Frame middle;
	switch (lot->faces) {
	case 'S':
		middle = (Frame){ here(middle_u, 0.0f, lot->v1), PI };
		break;
	case 'N':
		middle = (Frame){ here(middle_u, 0.0f, lot->v0), 0.0f };
		break;
	case 'E':
		middle = (Frame){ here(lot->u1, 0.0f, middle_v), PI * 0.5f };
		break;
	default:
		middle = (Frame){ here(lot->u0, 0.0f, middle_v), -PI * 0.5f };
		break;
	}
	plot.frame = (Frame){ frame_point(&middle, lot->shift, 0.0f, 0.0f), middle.yaw };
	return plot;
}

// A place of a plot's own axes in the set's u and v.
static Flat plot_flat(const Plot *plot, float a, float b)
{
	const Vec3 at = frame_point(&plot->frame, a, 0.0f, b);
	return (Flat){ at.x - WORLD_SET_X, at.z - WORLD_SET_Z };
}

static void plot_box(const Plot *plot, uint32_t group, float a0, float b0, float a1, float b1, float round)
{
	const Flat low = plot_flat(plot, a0, b0);
	const Flat high = plot_flat(plot, a1, b1);
	shape_box(group, low.u, low.v, high.u, high.v, round);
}

static void plot_wall(const Plot *plot, Mesh *mesh, float a0, float b0, float a1, float b1, float height)
{
	const Flat from = plot_flat(plot, a0, b0);
	const Flat to = plot_flat(plot, a1, b1);
	wall_line(mesh, from.u, from.v, to.u, to.v, height, BLOCK_TINT);
}

static void plot_put(const Plot *plot, const char *name, float a, float b, float yaw, float scale)
{
	const Flat at = plot_flat(plot, a, b);
	put(name, pick(24), at.u, at.v, plot->frame.yaw + yaw, scale);
}

typedef struct {
	const Lot *lot;
	Plot plot;
	House house;
	// The front wall's place along the plot's z, and the garage's ends along its x.
	float front;
	float garage_low;
	float garage_high;
} Built;

static Built built[sizeof LOTS / sizeof LOTS[0]];

// The lot's ground: called before the ground is meshed.
static void lot_ground(uint32_t index)
{
	const Lot *const lot = &LOTS[index];
	Built *const b = &built[index];
	b->lot = lot;
	b->plot = plot_of(lot);
	const Plot *const plot = &b->plot;
	uint32_t own = index * 7919u + 17u;
	plot_box(plot, yard_group(lot->front), plot->low, 0.0f, plot->high, plot->depth, 0.0f);
	if (!lot->house)
		return;

	House *const house = &b->house;
	// As wide as the lot lets it be, in whole bays.
	float width = plot->high - plot->low - 7.0f;
	width = width > 16.8f ? 16.8f : width;
	width = 1.2f * floorf(width / 1.2f + 0.01f);
	house->width = width;
	house->depth = lot->setback < 5.0f ? 8.4f : 8.4f + 1.2f * (float)(uint32_t)(random_unit(&own) * 2.99f);
	house->garage_side = lot->garage;
	house->garage_width = 6.0f;
	house->garage_reach = lot->setback < 5.0f ? 2.4f : 2.4f + 1.2f * (float)(uint32_t)(random_unit(&own) * 1.99f);
	house->storeys = lot->house == 2 ? 2 : 1;
	house->bare = lot->house == 3;
	house->burnt = lot->burnt;
	house->seed = index * 31u + 7u;
	const uint32_t palette = (index * 5u + 2u) % 6u;
	memcpy(house->stucco, STUCCO[palette], sizeof house->stucco);
	memcpy(house->trim, TRIM[index % 3], sizeof house->trim);
	memcpy(house->roof_tint, ROOF_TINT[(index / 2) % 3], sizeof house->roof_tint);
	memcpy(house->door_tint, DOOR_TINT[(index * 2 + 1) % 3], sizeof house->door_tint);
	house->roof = index % 3 == 1 ? set_materials.tiles_dark : set_materials.tiles;
	b->front = lot->setback + house->garage_reach;
	house->frame = (Frame){ frame_point(&plot->frame, 0.0f, SLAB_H - 0.25f, b->front), plot->frame.yaw };
	const float house_half = width * 0.5f;
	b->garage_low = house->garage_side < 0 ? -house_half : house_half - house->garage_width;
	b->garage_high = b->garage_low + house->garage_width;
	// The door stands in the bay next but one to the garage.
	house->door_a = house->garage_side < 0 ? b->garage_high + 1.8f : b->garage_low - 1.8f;

	const float wing = b->front + 1.2f;
	plot_box(plot, yard_group(lot->back), plot->low, wing, plot->high, plot->depth, 0.0f);
	// The floors, the drive, the path to the door and the paving behind.
	plot_box(plot, g_slab, -house_half + 0.05f, b->front + 0.05f, house_half - 0.05f, b->front + house->depth - 0.05f,
		0.0f);
	plot_box(plot, g_slab, b->garage_low + 0.05f, lot->setback + 0.05f, b->garage_high - 0.05f, b->front + 0.1f, 0.0f);
	if (!house->bare) {
		plot_box(plot, g_drive, b->garage_low + 0.3f, -(WALK + 0.5f + lot->drive_extra), b->garage_high - 0.3f,
			lot->setback + 0.1f, 0.0f);
		const float edge = house->garage_side < 0 ? b->garage_high - 0.4f : b->garage_low + 0.4f;
		plot_box(plot, g_path, house->door_a - 0.7f, b->front - 2.6f, house->door_a + 0.7f, b->front + 0.1f, 0.3f);
		plot_box(plot, g_path, fminf(edge, house->door_a - 0.7f), b->front - 2.6f, fmaxf(edge, house->door_a + 0.7f),
			b->front - 1.4f, 0.3f);
		plot_box(plot, g_path, -2.4f, b->front + house->depth - 0.1f, 2.4f, b->front + house->depth + 3.2f, 0.4f);
	}
	if (lot->burnt > 0.3f) {
		// The ground about a burnt house is burnt too.
		for (uint32_t i = 0; i < 7; i++) {
			const Flat at = plot_flat(plot, random_between(&own, -house_half - 2.0f, house_half + 2.0f),
				b->front + random_between(&own, -3.0f, house->depth + 3.0f));
			shape_disc(g_burned, at.u, at.v, random_between(&own, 2.0f, 4.5f) * lot->burnt);
		}
	}
}

static const char *const SHRUBS[] = { "shrub_02", "shrub_03", "shrub_04", "wild_rooibos_bush", "crystalline_iceplant" };
static const char *const ROCKS[] = { "namaqualand_boulder_02", "namaqualand_boulder_03", "namaqualand_boulder_05",
	"namaqualand_boulders_01", "namaqualand_rocks_01", "namaqualand_rocks_01" };
static const char *const STONES[] = { "namaqualand_stones_01", "namaqualand_rocks_01" };
static const char *const SMALL_PLANTS[] = { "weed_plant_02", "flower_gazania", "crystalline_iceplant", "grass_bermuda_01" };
static const char *const RUBBISH[] = { "trashbag", "cardboard_box_01", "can_rusted", "plastic_bottle_gallon", "old_tyre",
	"dry_branches_medium_01", "can_rusted", "cardboard_box_01" };
static const char *const BACK_YARD[] = { "wooden_picnic_table", "painted_wooden_bench", "planter_box_01", "Barrel_01",
	"propane_tank", "plastic_crate_02", "football", "old_tyre", "potted_plant_04", "wooden_crate_02" };
static const char *const TREES[] = { "quiver_tree_01", "quiver_tree_02" };

#define COUNT(list) ((uint32_t)(sizeof(list) / sizeof(list)[0]))

// What stands on the lot: called once the ground is settled.
static void lot_build(uint32_t index)
{
	const Built *const b = &built[index];
	const Lot *const lot = b->lot;
	const Plot *const plot = &b->plot;
	char name[64];
	if (!lot->house)
		return;
	const House *const house = &b->house;
	const float house_half = house->width * 0.5f;
	const float wing = b->front + 1.2f;
	const float back = b->front + house->depth;

	snprintf(name, sizeof name, "house %u", (unsigned)index);
	Mesh *const home = house_build(house, name);
	mesh_finish(home, 0, 0);
	object_place(home, vec3(0.0f, 0.0f, 0.0f), 0.0f, 1.0f, 0, NULL, 0.0f);
	printf("bake: %s: %.1f by %.1f m, %u storeys, %u triangles%s\n", name, (double)house->width, (double)house->depth,
		(unsigned)house->storeys, (unsigned)mesh_triangles(home), house->burnt > 0.0f ? ", burnt" : "");

	snprintf(name, sizeof name, "lot %u walls", (unsigned)index);
	Mesh *const yard = mesh_new(name);
	yard->placed = true;
	if (!house->bare) {
		if (lot->walls & 1)
			plot_wall(plot, yard, plot->low, wing, plot->low, plot->depth, 1.8f);
		if (lot->walls & 2)
			plot_wall(plot, yard, plot->high, wing, plot->high, plot->depth, 1.8f);
		if (lot->walls & 4)
			plot_wall(plot, yard, plot->low, plot->depth, plot->high, plot->depth, 1.8f);
		// A wall from each side of the house to the lot's side, one with a gate of planks in it.
		const bool gate_low = house->garage_side > 0;
		plot_wall(plot, yard, plot->low, wing, -house_half - (gate_low ? 1.1f : 0.0f), wing, 1.8f);
		plot_wall(plot, yard, house_half + (gate_low ? 0.0f : 1.1f), wing, plot->high, wing, 1.8f);
		const float gate_a = gate_low ? -house_half - 1.1f : house_half;
		const Flat gate = plot_flat(plot, gate_a, wing);
		static const float GATE_TINT[3] = { 0.62f, 0.50f, 0.40f };
		mesh_box(yard, set_materials.planks, GATE_TINT, here(gate.u, 0.0f, gate.v), plot->frame.yaw,
			vec3(0.03f, 0.2f, -0.03f), vec3(1.07f, 1.7f, 0.03f), NULL);
	}
	if (mesh_triangles(yard)) {
		mesh_finish(yard, 0, 0);
		object_place(yard, vec3(0.0f, 0.0f, 0.0f), 0.0f, 1.0f, 0, NULL, 0.0f);
	}

	if (house->bare) {
		// A building site.
		for (uint32_t i = 0; i < 6; i++)
			plot_put(plot, "cement_bag", between(-3.0f, 3.0f), b->front - between(1.0f, 4.0f), between(-PI, PI), 1.0f);
		plot_put(plot, "ladder_sectioned_01", house_half + 0.6f, b->front + 2.0f, 0.3f, 1.0f);
		plot_put(plot, "portable_generator", -house_half - 1.5f, b->front + 1.0f, 0.4f, 1.0f);
		plot_put(plot, "hand_truck", 2.0f, b->front - 2.5f, 1.0f, 1.0f);
		plot_put(plot, "wooden_crate_02", -4.0f, b->front - 3.0f, 0.2f, 1.0f);
		plot_put(plot, "wooden_crate_02", -5.2f, b->front - 2.6f, 0.9f, 1.0f);
		plot_put(plot, "plastic_crate_02", 4.5f, b->front - 1.5f, 0.5f, 1.0f);
		plot_put(plot, "WetFloorSign_01", 0.5f, b->front - 5.0f, 0.1f, 1.0f);
		return;
	}

	// Along the front of the house, clear of the door and the garage.
	for (float a = -house_half + 0.9f; a < house_half - 0.5f; a += between(1.6f, 2.6f)) {
		if (a > b->garage_low - 0.8f && a < b->garage_high + 0.8f)
			continue;
		if (fabsf(a - house->door_a) < 1.3f)
			continue;
		if (lot->burnt > 0.3f && chance() < 0.7f)
			continue;
		plot_put(plot, SHRUBS[pick(COUNT(SHRUBS))], a, b->front - between(0.7f, 1.1f), between(-PI, PI),
			between(0.7f, 1.05f));
	}
	if (lot->burnt < 0.3f) {
		plot_put(plot, "potted_plant_04", house->door_a + 0.95f, b->front - 0.5f, between(-PI, PI), 1.0f);
		if (chance() < 0.5f)
			plot_put(plot, "potted_plant_04", house->door_a - 0.95f, b->front - 0.5f, between(-PI, PI), 0.9f);
		if (chance() < 0.3f)
			plot_put(plot, "garden_gnome", house->door_a - 1.6f, b->front - 1.9f, between(-0.6f, 0.6f) + PI, 1.0f);
	}
	// A tree in the front yard, on the side away from the drive.
	{
		const float a = house->garage_side < 0 ? between(1.0f, plot->high - 2.0f) : between(plot->low + 2.0f, -1.0f);
		plot_put(plot, TREES[pick(2)], a, between(1.5f, lot->setback), between(-PI, PI), between(0.8f, 1.1f));
	}
	// The bin by the drive, the cooler at the side of the house, a box on the wall.
	plot_put(plot, "metal_trash_can", house->garage_side < 0 ? b->garage_low - 0.6f : b->garage_high + 0.6f,
		lot->setback + between(0.2f, 1.2f), between(-PI, PI), 1.0f);
	plot_put(plot, "exterior_aircon_unit", house->garage_side < 0 ? house_half + 0.75f : -house_half - 0.75f,
		b->front + house->depth * 0.6f, house->garage_side < 0 ? PI * 0.5f : -PI * 0.5f, 1.0f);
	if (chance() < 0.6f)
		plot_put(plot, "power_box_01", house->garage_side < 0 ? -house_half - 0.35f : house_half + 0.35f, b->front + 1.6f,
			house->garage_side < 0 ? -PI * 0.5f : PI * 0.5f, 1.0f);
	if (index % 4 == 1 && lot->burnt < 0.3f)
		plot_put(plot, "covered_car", (b->garage_low + b->garage_high) * 0.5f - 1.3f, lot->setback - 3.2f, PI * 0.5f, 1.0f);

	// Rocks, small plants, and behind the house whatever a back yard gathers.
	const Flat low = plot_flat(plot, plot->low + 0.6f, 0.4f);
	const Flat high = plot_flat(plot, plot->high - 0.6f, b->front - 0.3f);
	const Flat back_low = plot_flat(plot, plot->low + 0.8f, back + 1.0f);
	const Flat back_high = plot_flat(plot, plot->high - 0.8f, plot->depth - 0.8f);
	strew(ROCKS, COUNT(ROCKS), 2 + pick(4), low.u, low.v, high.u, high.v, 0.35f, 0.8f);
	strew(STONES, COUNT(STONES), 4 + pick(6), low.u, low.v, high.u, high.v, 0.6f, 1.2f);
	strew(SMALL_PLANTS, COUNT(SMALL_PLANTS), 5 + pick(7), low.u, low.v, high.u, high.v, 0.7f, 1.2f);
	if (plot->depth - back > 3.0f) {
		strew(BACK_YARD, COUNT(BACK_YARD), 2 + pick(4), back_low.u, back_low.v, back_high.u, back_high.v, 1.0f, 1.0f);
		strew(SHRUBS, COUNT(SHRUBS), 1 + pick(4), back_low.u, back_low.v, back_high.u, back_high.v, 0.7f, 1.1f);
		strew(SMALL_PLANTS, COUNT(SMALL_PLANTS), 4 + pick(6), back_low.u, back_low.v, back_high.u, back_high.v, 0.7f,
			1.2f);
		if (chance() < 0.5f)
			strew(TREES, 2, 1, back_low.u, back_low.v, back_high.u, back_high.v, 0.8f, 1.1f);
	}
	if (lot->burnt > 0.0f) {
		const Flat all_low = plot_flat(plot, plot->low + 0.6f, 0.4f);
		const Flat all_high = plot_flat(plot, plot->high - 0.6f, plot->depth - 0.6f);
		strew(RUBBISH, COUNT(RUBBISH), (uint32_t)(14.0f * lot->burnt) + 3, all_low.u, all_low.v, all_high.u, all_high.v,
			0.8f, 1.1f);
		static const char *const DEAD[] = { "dead_quiver_branch_01", "dead_quiver_branch_02", "dead_quiver_trunk",
			"dry_branches_medium_01" };
		strew(DEAD, COUNT(DEAD), 3, all_low.u, all_low.v, all_high.u, all_high.v, 0.8f, 1.1f);
	}
}

// The streets

static void streets(void)
{
	// The main street, through the set and a stub past each end; a court off each side, each ending in a round.
	shape_box(g_road, -92.0f, -5.0f, 92.0f, 5.0f, 0.0f);
	shape_box(g_road, -48.0f, -56.0f, -40.0f, -4.0f, 0.0f);
	shape_disc(g_road, -44.0f, -56.0f, 10.0f);
	shape_box(g_road, 40.0f, 4.0f, 48.0f, 56.0f, 0.0f);
	shape_disc(g_road, 44.0f, 56.0f, 10.0f);
	// Where a court meets the street the corners are rounded: a square of road at each, less a round of walk.
	// The walks: a strip along each side of each street, and a ring round each court's end.
	shape_box(g_walk, -92.0f, -5.0f - WALK, 92.0f, 5.0f + WALK, 0.0f);
	shape_box(g_walk, -48.0f - 1.5f, -56.0f, -40.0f + 1.5f, -5.0f, 0.0f);
	shape_disc(g_walk, -44.0f, -56.0f, 11.5f);
	shape_box(g_walk, 40.0f - 1.5f, 5.0f, 48.0f + 1.5f, 56.0f, 0.0f);
	shape_disc(g_walk, 44.0f, 56.0f, 11.5f);
}

static void outer_walls(void)
{
	const float eu = WORLD_SET_HALF_X - 0.2f;
	const float ev = WORLD_SET_HALF_Z - 0.2f;
	const float gate = 9.0f;
	static const float TINT[3] = { 0.84f, 0.78f, 0.70f };
	const float runs[6][4] = {
		{ -eu, -ev, eu, -ev }, { -eu, ev, eu, ev },
		{ -eu, -ev, -eu, -gate }, { -eu, gate, -eu, ev },
		{ eu, -ev, eu, -gate }, { eu, gate, eu, ev },
	};
	for (uint32_t i = 0; i < 6; i++) {
		// In lengths of forty metres or so, so that a view of one end need not draw the other.
		const float length = fmaxf(fabsf(runs[i][2] - runs[i][0]), fabsf(runs[i][3] - runs[i][1]));
		const uint32_t pieces = (uint32_t)(length / 40.0f) + 1;
		for (uint32_t p = 0; p < pieces; p++) {
			char name[64];
			snprintf(name, sizeof name, "outer wall %u %u", (unsigned)i, (unsigned)p);
			Mesh *const mesh = mesh_new(name);
			mesh->placed = true;
			const float t0 = (float)p / (float)pieces;
			const float t1 = (float)(p + 1) / (float)pieces;
			wall_line(mesh, runs[i][0] + (runs[i][2] - runs[i][0]) * t0, runs[i][1] + (runs[i][3] - runs[i][1]) * t0,
				runs[i][0] + (runs[i][2] - runs[i][0]) * t1, runs[i][1] + (runs[i][3] - runs[i][1]) * t1, 2.2f, TINT);
			mesh_finish(mesh, 0, 0);
			object_place(mesh, vec3(0.0f, 0.0f, 0.0f), 0.0f, 1.0f, 0, NULL, 0.0f);
		}
	}
	// The walls inside that no lot builds: along the back of the park and the yard, and beside the lane.
	Mesh *const mesh = mesh_new("inner walls");
	mesh->placed = true;
	wall_line(mesh, -8.5f, -85.5f, -8.5f, -40.0f, 1.8f, BLOCK_TINT);
	wall_line(mesh, 8.5f, 40.0f, 8.5f, 85.5f, 1.8f, BLOCK_TINT);
	mesh_finish(mesh, 0, 0);
	object_place(mesh, vec3(0.0f, 0.0f, 0.0f), 0.0f, 1.0f, 0, NULL, 0.0f);
}

static void street_things(void)
{
	// Lamps down the main street, on one side and then the other, and round the courts.
	uint32_t i = 0;
	for (float u = -70.0f; u < 76.0f; u += 24.0f, i++) {
		const float side = i % 2 ? 1.0f : -1.0f;
		if (fabsf(u - 44.0f * side) < 7.0f)
			continue;
		put("street_lamp_01", 0, u, side * (5.0f + WALK - 0.45f), side > 0.0f ? -PI * 0.5f : PI * 0.5f, 1.0f);
	}
	put("street_lamp_02", 0, -49.0f, -30.0f, 0.0f, 1.0f);
	put("street_lamp_02", 0, -39.0f, -52.0f, PI, 1.0f);
	put("street_lamp_02", 0, 49.0f, 30.0f, PI, 1.0f);
	put("street_lamp_02", 0, 39.0f, 52.0f, 0.0f, 1.0f);
	put("fire_hydrant", 0, -37.4f, -6.2f, 0.4f, 1.0f);
	put("fire_hydrant", 0, 37.4f, 6.2f, 2.0f, 1.0f);
	put("fire_hydrant", 0, 70.0f, -6.2f, 1.0f, 1.0f);
	put("utility_box_01", 0, -12.0f, -6.5f, PI * 0.5f, 1.0f);
	put("utility_box_02", 0, 28.0f, 6.5f, -PI * 0.5f, 1.0f);
	put("utility_box_01", 0, -60.0f, 6.5f, -PI * 0.5f, 1.0f);
	for (float u = -60.0f; u < 80.0f; u += 47.0f)
		put_tipped("water_manhole_cover", 0, u, between(-2.5f, 2.5f), 0.0f, between(-PI, PI), 0.0f, 1.0f);
	// A car left in the street.
	put("covered_car", 0, 12.0f, 3.6f, 0.06f, 1.0f);

	// A roadblock at the east gate: barriers staggered across the street, drums and crates behind them.
	for (uint32_t k = 0; k < 3; k++)
		put("concrete_road_barrier", 0, 66.0f, -4.0f + 2.1f * (float)k, PI * 0.5f + 0.05f, 1.0f);
	for (uint32_t k = 0; k < 3; k++)
		put("concrete_road_barrier_02", 0, 72.0f, 4.0f - 2.1f * (float)k, PI * 0.5f - 0.04f, 1.0f);
	put("Barrel_01", 0, 69.0f, 4.4f, 0.3f, 1.0f);
	put("Barrel_02", 0, 69.9f, 4.1f, 1.3f, 1.0f);
	put("barrel_03", 0, 74.0f, -4.3f, 2.2f, 1.0f);
	put("old_military_crate", 0, 74.5f, -3.0f, 0.2f, 1.0f);
	put("ammo_box", 0, 73.6f, -2.2f, 1.1f, 1.0f);
	put("metal_jerrycan_green", 0, 75.2f, -4.0f, 0.5f, 1.0f);

	// Rubbish along the curbs, which the wind will one day move.
	for (uint32_t k = 0; k < 70; k++) {
		const float u = between(-78.0f, 78.0f);
		const float side = chance() < 0.5f ? -1.0f : 1.0f;
		const float v = side * (chance() < 0.6f ? between(4.2f, 4.9f) : between(5.4f, 6.8f));
		put(RUBBISH[pick(COUNT(RUBBISH))], pick(24), u, v, between(-PI, PI), between(0.8f, 1.1f));
	}
}

static void park(void)
{
	// North-east of the street: grass, a gravel walk through it from the street, tables, benches and trees.
	static const char *const SEATS[] = { "wooden_picnic_table", "painted_wooden_bench", "painted_wooden_bench" };
	for (uint32_t k = 0; k < 7; k++) {
		const float u = between(-4.0f, 40.0f);
		const float v = between(-82.0f, -46.0f);
		if (open_ground(u, v))
			put(SEATS[pick(3)], 0, u, v, between(-PI, PI), 1.0f);
	}
	strew(TREES, 2, 9, -6.0f, -84.0f, 43.0f, -42.0f, 0.85f, 1.25f);
	strew(SHRUBS, COUNT(SHRUBS), 26, -7.0f, -84.5f, 44.0f, -41.0f, 0.7f, 1.2f);
	strew(SMALL_PLANTS, COUNT(SMALL_PLANTS), 90, -7.0f, -84.5f, 44.0f, -41.0f, 0.7f, 1.3f);
	strew(ROCKS, COUNT(ROCKS), 9, -7.0f, -84.5f, 44.0f, -41.0f, 0.4f, 1.0f);
	put("metal_trash_can", 0, 19.0f, -38.0f, 0.0f, 1.0f);
	put("metal_trash_can", 0, 12.0f, -60.0f, 1.0f, 1.0f);
	put("football", 0, 24.0f, -57.0f, 0.5f, 1.0f);
	put("street_lamp_02", 0, 22.5f, -44.0f, PI * 0.5f, 1.0f);
	for (uint32_t k = 0; k < 4; k++)
		put("planter_box_01", 0, 11.0f + 5.5f * (float)k, -8.6f, 0.0f, 1.0f);
	// The way in from the street, between two lots.
	strew(TREES, 2, 3, 9.5f, -39.0f, 31.5f, -9.0f, 0.9f, 1.2f);
	strew(SHRUBS, COUNT(SHRUBS), 10, 9.5f, -39.0f, 31.5f, -9.0f, 0.7f, 1.1f);
	strew(SMALL_PLANTS, COUNT(SMALL_PLANTS), 40, 9.5f, -39.0f, 31.5f, -9.0f, 0.7f, 1.3f);
	put("painted_wooden_bench", 0, 17.6f, -20.0f, PI * 0.5f, 1.0f);
	put("painted_wooden_bench", 0, 23.4f, -30.0f, -PI * 0.5f, 1.0f);
}

static void staging_yard(void)
{
	// South-west: bare ground behind a lane off the street, where an army has set itself down.
	static const char *const STORES[] = { "old_military_crate", "ammo_box", "metal_jerrycan_green", "Barrel_01",
		"Barrel_02", "barrel_03", "wooden_crate_02", "plastic_crate_02", "propane_tank" };
	// Rows of stores, as they are unloaded: in lines, not strewn.
	for (uint32_t row = 0; row < 4; row++) {
		for (uint32_t k = 0; k < 9; k++) {
			if (chance() < 0.2f)
				continue;
			const char *const what = STORES[(row * 2 + k / 3) % COUNT(STORES)];
			put(what, 0, -72.0f + 1.25f * (float)k + between(-0.1f, 0.1f), 50.0f + 4.5f * (float)row + between(-0.1f, 0.1f),
				between(-0.12f, 0.12f) + (chance() < 0.5f ? 0.0f : PI * 0.5f), 1.0f);
		}
	}
	put("portable_generator", 0, -52.0f, 48.0f, 0.3f, 1.0f);
	put("portable_generator", 0, -50.0f, 49.2f, 1.9f, 1.0f);
	put("hand_truck", 0, -58.5f, 52.0f, 0.7f, 1.0f);
	put("ladder_sectioned_01", 0, -31.0f, 41.0f, 0.0f, 1.0f);
	for (uint32_t k = 0; k < 5; k++)
		put("concrete_road_barrier", 0, -54.5f, 9.5f + 2.4f * (float)k, PI * 0.5f + 0.02f, 1.0f);
	for (uint32_t k = 0; k < 5; k++)
		put("concrete_road_barrier_02", 0, -33.8f, 9.5f + 2.4f * (float)k, PI * 0.5f, 1.0f);
	for (uint32_t k = 0; k < 6; k++)
		put("old_tyre", 0, -20.0f + between(-1.5f, 1.5f), 70.0f + between(-1.5f, 1.5f), between(-PI, PI), 1.0f);
	put("rusted_wheel_rim_01", 0, -18.0f, 72.0f, 0.4f, 1.0f);
	put("rusted_wheel_rim_01", 0, -22.5f, 69.0f, 2.4f, 1.0f);
	static const char *const SCRUB[] = { "weed_plant_02", "wild_rooibos_bush", "dry_branches_medium_01",
		"grass_bermuda_01" };
	strew(SCRUB, COUNT(SCRUB), 50, -78.0f, 41.5f, 7.0f, 84.5f, 0.6f, 1.1f);
	strew(STONES, COUNT(STONES), 30, -78.0f, 41.5f, 7.0f, 84.5f, 0.6f, 1.3f);
	strew(RUBBISH, COUNT(RUBBISH), 25, -78.0f, 41.5f, 7.0f, 84.5f, 0.8f, 1.1f);
}

// The desert round the set: rocks, bushes and a few trees, thinning with distance.
static void desert(void)
{
	static const char *const WILD[] = { "wild_rooibos_bush", "wild_rooibos_bush", "shrub_03", "dry_branches_medium_01",
		"namaqualand_boulder_02", "namaqualand_boulder_03", "namaqualand_boulder_05", "namaqualand_boulders_01",
		"namaqualand_rocks_01", "quiver_tree_01", "quiver_tree_02", "dead_quiver_trunk", "weed_plant_02" };
	uint32_t placed = 0;
	for (uint32_t attempt = 0; attempt < 3000 && placed < 420; attempt++) {
		const float u = between(-260.0f, 260.0f);
		const float v = between(-260.0f, 260.0f);
		const float x = WORLD_SET_X + u;
		const float z = WORLD_SET_Z + v;
		if (world_set_sunk(x, z) || (fabsf(u) < WORLD_SET_HALF_X + 2.0f && fabsf(v) < WORLD_SET_HALF_Z + 2.0f))
			continue;
		// Fewer the further out.
		const float out = fmaxf(fabsf(u) - WORLD_SET_HALF_X, fabsf(v) - WORLD_SET_HALF_Z);
		if (chance() < out / 190.0f)
			continue;
		const char *const what = WILD[pick(COUNT(WILD))];
		const bool rock = strncmp(what, "namaqualand", 11) == 0;
		put(what, pick(24), u, v, between(-PI, PI), rock ? between(0.6f, 2.2f) : between(0.8f, 1.3f));
		placed++;
	}
	printf("bake: %u things stand in the desert round the set\n", (unsigned)placed);
}

void set_build(const char *assets, float (*height)(float x, float z), PackHeader *header)
{
	assets_folder = assets;
	land_height = height;
	SetMaterials *const m = &set_materials;
	// name, the colour's and the normals' sides, metres a picture, shine, tightness, relief
	m->asphalt = material_load(assets, "asphalt_02", 1024, 512, 3.0f, 0.22f, 28.0f, 1.0f);
	m->concrete = material_load(assets, "brushed_concrete", 1024, 512, 2.5f, 0.12f, 18.0f, 1.0f);
	m->sand = material_load(assets, "gravelly_sand", 1024, 512, 2.48f, 0.05f, 10.0f, 1.0f);
	m->stony = material_load(assets, "dry_ground_rocks", 512, 512, 4.0f, 0.05f, 10.0f, 1.0f);
	m->gravel = material_load(assets, "gravel_floor_02", 512, 512, 2.0f, 0.08f, 12.0f, 1.0f);
	m->dry_grass = material_load(assets, "withered_grass", 512, 256, 2.0f, 0.03f, 8.0f, 1.0f);
	m->grass = material_load(assets, "leafy_grass", 512, 256, 2.0f, 0.04f, 8.0f, 1.0f);
	m->burned = material_load(assets, "burned_ground_01", 512, 256, 2.0f, 0.06f, 10.0f, 1.0f);
	m->stucco = material_load(assets, "white_stucco", 1024, 512, 2.0f, 0.05f, 10.0f, 1.0f);
	m->tiles = material_load(assets, "clay_roof_tiles_02", 512, 512, 2.5f, 0.14f, 20.0f, 1.0f);
	m->tiles_dark = material_load(assets, "clay_roof_tiles_03", 512, 512, 2.6f, 0.14f, 20.0f, 1.0f);
	m->block = material_load(assets, "concrete_block_wall", 512, 512, 2.0f, 0.06f, 12.0f, 1.0f);
	m->shutter = material_load(assets, "painted_metal_shutter", 512, 256, 2.0f, 0.30f, 40.0f, 1.0f);
	m->planks = material_load(assets, "dark_wooden_planks", 512, 256, 2.0f, 0.12f, 20.0f, 1.0f);
	m->drywall = material_load(assets, "beige_wall_001", 256, 64, 3.0f, 0.04f, 10.0f, 0.5f);
	m->board = material_load(assets, "oriented_strand_board", 256, 128, 2.5f, 0.06f, 12.0f, 1.0f);
	m->armour = material_load(assets, "green_metal_rust", 512, 512, 1.6f, 0.35f, 36.0f, 1.0f);
	m->rust = material_load(assets, "rusty_metal_02", 512, 256, 1.2f, 0.25f, 24.0f, 1.0f);
	{
		// Glass: a dark pane that mirrors the sky.
		Picture pane = picture_new(4, 4);
		for (uint32_t i = 0; i < 16; i++) {
			pane.rgba[i * 4] = 38;
			pane.rgba[i * 4 + 1] = 46;
			pane.rgba[i * 4 + 2] = 52;
			pane.rgba[i * 4 + 3] = 255;
		}
		m->glass = material_add("glass", texture_add(pane, PACK_DXT1), PACK_NONE, PACK_GLASS, 1.0f, 200.0f, 0.0f, 1.0f);
	}
	header->ground_material = m->sand;
	header->ground_stony_material = m->stony;

	// The kinds of ground, the later over the earlier.
	g_sand = group_new(m->sand, m->sand, 1.0f, 1.0f, 1.0f, 0.14f, false);
	g_stony = group_new(m->stony, m->stony, 1.0f, 1.0f, 1.0f, 0.14f, false);
	g_gravel = group_new(m->gravel, m->gravel, 1.0f, 0.97f, 0.93f, 0.16f, false);
	g_dry = group_new(m->dry_grass, m->sand, 1.0f, 1.0f, 1.0f, 0.17f, false);
	g_lawn = group_new(m->grass, m->sand, 0.95f, 1.0f, 0.90f, 0.18f, false);
	g_burned = group_new(m->burned, m->burned, 0.9f, 0.9f, 0.9f, 0.185f, false);
	g_path = group_new(m->concrete, m->concrete, 0.96f, 0.94f, 0.90f, 0.21f, false);
	g_walk = group_new(m->concrete, m->concrete, 1.0f, 1.0f, 1.0f, WALK_H, false);
	g_drive = group_new(m->concrete, m->concrete, 0.93f, 0.92f, 0.90f, WALK_H, true);
	g_slab = group_new(m->concrete, m->concrete, 0.88f, 0.87f, 0.86f, SLAB_H, false);
	g_road = group_new(m->asphalt, m->asphalt, 1.0f, 1.0f, 1.0f, ROAD_H, false);

	// All of the set is sand until something else is laid on it, the stubs of the street with it.
	shape_box(g_sand, -WORLD_SET_HALF_X, -WORLD_SET_HALF_Z, WORLD_SET_HALF_X, WORLD_SET_HALF_Z, 0.0f);
	shape_box(g_sand, -WORLD_SET_HALF_X - WORLD_SET_STUB, -WORLD_SET_STUB_HALF, WORLD_SET_HALF_X + WORLD_SET_STUB,
		WORLD_SET_STUB_HALF, 0.0f);
	streets();
	// The park: grass, with a gravel walk in from the street and round it.
	shape_box(g_lawn, -7.5f, -84.5f, 44.5f, -41.0f, 3.0f);
	shape_box(g_lawn, 9.5f, -39.5f, 31.5f, -8.0f, 2.0f);
	shape_box(g_gravel, 19.0f, -62.0f, 22.0f, -7.0f, 0.0f);
	shape_box(g_gravel, 0.0f, -64.0f, 38.0f, -61.0f, 1.0f);
	shape_disc(g_gravel, 20.5f, -62.5f, 5.0f);
	// The lane to the staging yard, and the yard: stony ground worn bare.
	shape_box(g_stony, -55.5f, 7.0f, -32.7f, 42.0f, 0.0f);
	shape_box(g_stony, -79.0f, 41.0f, 8.0f, 85.0f, 6.0f);
	for (uint32_t i = 0; i < COUNT(LOTS); i++)
		lot_ground(i);
	// Patches of stones on the bare sand.
	for (uint32_t i = 0; i < 40; i++)
		shape_disc(g_stony, between(-78.0f, 78.0f), between(-84.0f, 84.0f), between(1.5f, 4.0f));
	ground_build();

	outer_walls();
	for (uint32_t i = 0; i < COUNT(LOTS); i++)
		lot_build(i);
	street_things();
	park();
	staging_yard();
	desert();

	// The tank starts at the west end of the main street, looking down it.
	header->start[0] = WORLD_SET_X - 70.0f;
	header->start[1] = set_ground + ROAD_H;
	header->start[2] = WORLD_SET_Z;
	header->start_yaw = 0.0f;
	printf("bake: the set has %u meshes and %u objects\n", (unsigned)mesh_count, (unsigned)object_count);
}
