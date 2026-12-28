// A house of the set: stucco walls a bay at a time, windows and doors in them, a tiled hip roof in panels, a garage
// standing out in front. Every wall bay and roof panel is a slab of its own with a front, a back and edges, so that
// one day each can be knocked out by itself.

#include "bake.h"

#include <stdio.h>
#include <string.h>

// A storey's height, a bay's width as near as the wall's length allows, and a wall's thickness.
#define STOREY 2.7f
#define BAY 1.2f
#define THICK 0.2f
#define SILL 0.95f
#define HEAD 2.15f
#define DOOR_HEAD 2.1f
#define ROOF_THICK 0.12f
#define OVERHANG 0.45f
#define PITCH 0.42f

enum { WALLS = 8, LEVELS = 4, WALL_BAYS = 40, ROOF_PANELS = 24 };

typedef struct {
	Mesh *mesh;
	const House *house;
	uint32_t seed;
	// Where the garage stands along the front, if there is one.
	float garage_low;
	float garage_high;
	Skin wall;
	Skin inner;
	Skin trim;
	Skin glass;
	Skin door;
	Skin shutter;
	Skin roof;
	float soot_tint[3];
	// The pieces it comes apart in. Its walls: by wall (0 to 3 the house's own, the side at low a, the back, the side at
	// high a and the front; 4 to 7 the garage's the same way), level and bay. Its roofs' panels: by roof (the
	// house's, the garage's), face and panel. And its ceiling.
	uint32_t wall_pieces[WALLS][LEVELS][WALL_BAYS];
	uint32_t wall_bays[WALLS];
	uint32_t roof_pieces[2][4][ROOF_PANELS];
	uint32_t roof_panels[2][4];
	uint32_t roof_now;
	uint32_t ceiling;
} Build;

static const float DARK_WOOD[3] = { 0.34f, 0.27f, 0.22f };
static const float CHARRED[3] = { 0.10f, 0.09f, 0.085f };
static const float PLAIN[3] = { 1.0f, 1.0f, 1.0f };
static const float GLASS_TINT[3] = { 1.0f, 1.0f, 1.0f };
static const float CEILING[3] = { 0.93f, 0.92f, 0.90f };

Vec3 frame_point(const Frame *frame, float a, float h, float b)
{
	const float c = cosf(frame->yaw);
	const float s = sinf(frame->yaw);
	return vec3(frame->origin.x + a * c - b * s, frame->origin.y + h, frame->origin.z + a * s + b * c);
}

// How sooty a slab at a height is, as a mark: more the higher, and by chance.
static void soot_marks(Build *build, float height, float top, uint8_t marks[4])
{
	const float burnt = build->house->burnt;
	float soot = 0.0f;
	if (burnt > 0.0f)
		soot = burnt * (0.25f + 0.45f * random_unit(&build->seed) + 0.45f * height / top);
	soot = soot < 0.0f ? 0.0f : soot > 1.0f ? 1.0f : soot;
	marks[MARK_SKY] = 255;
	marks[MARK_SWAY] = 0;
	marks[MARK_SOOT] = (uint8_t)(soot * 255.0f + 0.5f);
	marks[MARK_SPARE] = 255;
}

// A slab standing on a wall's line: the wall runs from a place along a unit direction with the house on its left,
// the slab from s0 to s1 along it and h0 to h1 up, its front set back by inset from the wall's outer face.
static void wall_slab(Build *build, const float from[2], const float along[2], float s0, float s1, float h0, float h1,
	float inset, float thickness, const Skin *skin, float top)
{
	if (s1 - s0 < 0.01f || h1 - h0 < 0.01f)
		return;
	// Outward is to the right of the way the wall runs.
	const float out_a = -along[1];
	const float out_b = along[0];
	const float a0 = from[0] + along[0] * s0 - out_a * inset;
	const float b0 = from[1] + along[1] * s0 - out_b * inset;
	const float a1 = from[0] + along[0] * s1 - out_a * inset;
	const float b1 = from[1] + along[1] * s1 - out_b * inset;
	const Frame *const frame = &build->house->frame;
	const Vec3 corners[4] = {
		frame_point(frame, a0, h0, b0),
		frame_point(frame, a1, h0, b1),
		frame_point(frame, a1, h1, b1),
		frame_point(frame, a0, h1, b0),
	};
	uint8_t marks[4];
	soot_marks(build, (h0 + h1) * 0.5f, top, marks);
	mesh_slab(build->mesh, corners, 4, thickness, skin, marks);
}

// The piece of a bay of a wall at a level, made if there is none: out is the way the wall faces, in the house's
// own axes.
static uint32_t wall_piece(Build *build, uint32_t ordinal, uint32_t level, uint32_t bay, uint32_t count, float out_a,
	float out_b)
{
	if (ordinal >= WALLS || level >= LEVELS || bay >= WALL_BAYS)
		return 0;
	build->wall_bays[ordinal] = count < WALL_BAYS ? count : WALL_BAYS;
	uint32_t *const piece = &build->wall_pieces[ordinal][level][bay];
	if (!*piece) {
		const float c = cosf(build->house->frame.yaw), s = sinf(build->house->frame.yaw);
		*piece = mesh_piece_new(build->mesh, PACK_WALL, vec3(out_a * c - out_b * s, 0.0f, out_a * s + out_b * c));
	}
	return *piece;
}

// What holds what: each bay of wall stands on the bay under it and has the bays beside it, round the corners too;
// the bays at the walls' heads carry the roof's panels over them; each panel has the panels beside it, round the
// hips, and the ceiling hangs from them all.
static void link_pieces(Build *build, uint32_t storeys)
{
	PieceInfo *const info = build->mesh->piece_info;
	// The house's walls go round it and meet; the garage's run from the house's front and back to it.
	static const uint32_t ROUND[2][4] = { { 0, 1, 2, 3 }, { 6, 7, 4, 4 } };
	static const uint32_t ROUND_COUNT[2] = { 4, 3 };
	for (uint32_t group = 0; group < 2; group++) {
		const uint32_t levels = group ? 1 : storeys < LEVELS ? storeys : LEVELS;
		for (uint32_t level = 0; level < levels; level++) {
			uint32_t first = 0, last = 0;
			for (uint32_t w = 0; w < ROUND_COUNT[group]; w++) {
				const uint32_t wall = ROUND[group][w];
				for (uint32_t bay = 0; bay < build->wall_bays[wall]; bay++) {
					const uint32_t piece = build->wall_pieces[wall][level][bay];
					if (!piece)
						continue;
					if (level)
						info[piece - 1].under = build->wall_pieces[wall][level - 1][bay];
					if (last) {
						info[piece - 1].links[0] = last;
						info[last - 1].links[1] = piece;
					}
					first = first ? first : piece;
					last = piece;
					// The roof's face over a wall is the one of its own number.
					const uint32_t face = wall % 4, panels = build->roof_panels[group][face];
					if (level + 1 == levels && panels) {
						uint32_t panel = (uint32_t)(((float)bay + 0.5f) / (float)build->wall_bays[wall] * (float)panels);
						panel = panel < panels ? panel : panels - 1;
						info[piece - 1].links[2] = build->roof_pieces[group][face][panel];
					}
				}
			}
			if (group == 0 && first && last && first != last) {
				info[first - 1].links[0] = last;
				info[last - 1].links[1] = first;
			}
		}
		uint32_t first = 0, last = 0;
		for (uint32_t face = 0; face < 4; face++) {
			for (uint32_t panel = 0; panel < build->roof_panels[group][face]; panel++) {
				const uint32_t piece = build->roof_pieces[group][face][panel];
				if (!piece)
					continue;
				if (last) {
					info[piece - 1].links[0] = last;
					info[last - 1].links[1] = piece;
				}
				if (group == 0)
					info[piece - 1].links[2] = build->ceiling;
				first = first ? first : piece;
				last = piece;
			}
		}
		if (first && last && first != last) {
			info[first - 1].links[0] = last;
			info[last - 1].links[1] = first;
		}
	}
}

// What stands in a bay: 'S' a solid wall, 'W' a window, 'D' a door.
static char bay_kind(const Build *build, char side, uint32_t i, uint32_t count, uint32_t level, float a_middle)
{
	const House *const house = build->house;
	const float bay = house->width / (float)count;
	switch (side) {
	case 'F': {
		// Behind the garage the front wall is blind.
		if (house->garage_side && a_middle > build->garage_low - 0.3f && a_middle < build->garage_high + 0.3f)
			return 'S';
		if (fabsf(a_middle - house->door_a) < bay * 0.5f)
			return level == 0 ? 'D' : 'W';
		if (fabsf(a_middle - house->door_a) < bay * 1.5f)
			return 'S';
		return (i + (house->seed & 1)) % 3 != 2 ? 'W' : 'S';
	}
	case 'B':
		if (level == 0 && i == count / 2)
			return 'D';
		return i % 3 != 0 && i + 1 != count ? 'W' : 'S';
	default:
		// The sides: a window or two, clear of the corners.
		if (count >= 7)
			return i == 2 || i + 3 == count ? 'W' : 'S';
		return i == count / 2 ? 'W' : 'S';
	}
}

// A wall from one corner of the plan to the next, the house on its left, from h0 up a storey: its bays.
static void wall(Build *build, float a0, float b0, float a1, float b1, float h0, char side, uint32_t level, float top,
	uint32_t ordinal)
{
	const float length = sqrtf((a1 - a0) * (a1 - a0) + (b1 - b0) * (b1 - b0));
	if (length < 0.2f)
		return;
	const float from[2] = { a0, b0 };
	const float along[2] = { (a1 - a0) / length, (b1 - b0) / length };
	uint32_t count = (uint32_t)(length / BAY + 0.5f);
	count = count ? count : 1;
	const float bay = length / (float)count;
	const House *const house = build->house;
	const bool broken = house->burnt > 0.0f;
	for (uint32_t i = 0; i < count; i++) {
		const float s0 = bay * (float)i;
		const float s1 = s0 + bay;
		const float a_middle = a0 + along[0] * (s0 + s1) * 0.5f;
		char kind = side == 'G' ? 'S' : bay_kind(build, side, i, count, level, a_middle);
		mesh_piece = wall_piece(build, ordinal, level, i, count, -along[1], along[0]);
		if (house->bare && kind == 'D')
			kind = 'W';
		if (kind == 'S') {
			wall_slab(build, from, along, s0, s1, h0, h0 + STOREY * 0.5f, 0.0f, THICK, &build->wall, top);
			wall_slab(build, from, along, s0, s1, h0 + STOREY * 0.5f, h0 + STOREY, 0.0f, THICK, &build->wall, top);
		} else if (kind == 'W') {
			const float jamb = 0.12f;
			wall_slab(build, from, along, s0, s1, h0, h0 + SILL, 0.0f, THICK, &build->wall, top);
			wall_slab(build, from, along, s0, s1, h0 + HEAD, h0 + STOREY, 0.0f, THICK, &build->wall, top);
			wall_slab(build, from, along, s0, s0 + jamb, h0 + SILL, h0 + HEAD, 0.0f, THICK, &build->wall, top);
			wall_slab(build, from, along, s1 - jamb, s1, h0 + SILL, h0 + HEAD, 0.0f, THICK, &build->wall, top);
			if (!house->bare) {
				// A frame standing a little proud of the wall, and the glass set back in it.
				const float proud = 0.035f;
				wall_slab(build, from, along, s0 + 0.02f, s1 - 0.02f, h0 + HEAD, h0 + HEAD + 0.10f, -proud, proud,
					&build->trim, top);
				wall_slab(build, from, along, s0 + 0.02f, s1 - 0.02f, h0 + SILL - 0.09f, h0 + SILL, -proud - 0.02f,
					proud + 0.02f, &build->trim, top);
				wall_slab(build, from, along, s0 + 0.02f, s0 + jamb, h0 + SILL, h0 + HEAD, -proud, proud, &build->trim,
					top);
				wall_slab(build, from, along, s1 - jamb, s1 - 0.02f, h0 + SILL, h0 + HEAD, -proud, proud, &build->trim,
					top);
				if (!broken || random_unit(&build->seed) > house->burnt)
					wall_slab(build, from, along, s0 + jamb, s1 - jamb, h0 + SILL, h0 + HEAD, 0.08f, 0.02f, &build->glass,
						top);
			}
		} else {
			const float jamb = 0.11f;
			wall_slab(build, from, along, s0, s1, h0 + DOOR_HEAD, h0 + STOREY, 0.0f, THICK, &build->wall, top);
			wall_slab(build, from, along, s0, s0 + jamb, h0, h0 + DOOR_HEAD, 0.0f, THICK, &build->wall, top);
			wall_slab(build, from, along, s1 - jamb, s1, h0, h0 + DOOR_HEAD, 0.0f, THICK, &build->wall, top);
			if (!broken || random_unit(&build->seed) > house->burnt * 0.7f)
				wall_slab(build, from, along, s0 + jamb, s1 - jamb, h0 + 0.02f, h0 + DOOR_HEAD, 0.07f, 0.05f, &build->door,
					top);
		}
		mesh_piece = 0;
	}
}

// The four walls of a box of the plan, from its low corner round with the house on the left: the side at low a,
// the back, the side at high a, the front. front names what the front's bays are.
static void walls(Build *build, float a0, float b0, float a1, float b1, float h0, char front, bool with_back,
	uint32_t level, float top, uint32_t base)
{
	wall(build, a0, b0, a0, b1, h0, front == 'G' ? 'G' : 'L', level, top, base);
	if (with_back)
		wall(build, a0, b1, a1, b1, h0, front == 'G' ? 'G' : 'B', level, top, base + 1);
	wall(build, a1, b1, a1, b0, h0, front == 'G' ? 'G' : 'R', level, top, base + 2);
	if (front != 'G')
		wall(build, a1, b0, a0, b0, h0, front, level, top, base + 3);
}

// A face of a roof, from its eave (e0 to e1, the roof on the left seen from above) up to its ridge (r0 over e0, r1
// over e1; the same place for a hip's triangle), in panels along the eave.
static void roof_face(Build *build, Vec3 e0, Vec3 e1, Vec3 r0, Vec3 r1, uint32_t face)
{
	const House *const house = build->house;
	const float length = vec3_length(vec3_sub(e1, e0));
	uint32_t panels = (uint32_t)(length / 2.4f + 0.5f);
	panels = panels ? panels : 1;
	panels = panels < ROOF_PANELS ? panels : ROOF_PANELS;
	build->roof_panels[build->roof_now][face] = panels;
	const bool pointed = vec3_length(vec3_sub(r1, r0)) < 0.01f;
	for (uint32_t i = 0; i < panels; i++) {
		const float t0 = (float)i / (float)panels;
		const float t1 = (float)(i + 1) / (float)panels;
		// A burnt roof has fallen in, in part.
		if (house->burnt > 0.0f && random_unit(&build->seed) < house->burnt * 0.75f)
			continue;
		const Vec3 low0 = vec3_add(e0, vec3_scale(vec3_sub(e1, e0), t0));
		const Vec3 low1 = vec3_add(e0, vec3_scale(vec3_sub(e1, e0), t1));
		const Vec3 high0 = vec3_add(r0, vec3_scale(vec3_sub(r1, r0), t0));
		const Vec3 high1 = vec3_add(r0, vec3_scale(vec3_sub(r1, r0), t1));
		mesh_piece = build->roof_pieces[build->roof_now][face][i] =
			mesh_piece_new(build->mesh, PACK_SLAB, vec3(0.0f, 1.0f, 0.0f));
		uint8_t marks[4] = { 255, 0, 0, 255 };
		if (house->burnt > 0.0f)
			marks[MARK_SOOT] = (uint8_t)(255.0f * fminf(1.0f, house->burnt * (0.6f + 0.6f * random_unit(&build->seed))));
		if (pointed) {
			const Vec3 corners[3] = { low0, low1, high0 };
			mesh_slab(build->mesh, corners, 3, ROOF_THICK, &build->roof, marks);
		} else {
			const Vec3 corners[4] = { low0, low1, high1, high0 };
			mesh_slab(build->mesh, corners, 4, ROOF_THICK, &build->roof, marks);
		}
	}
	mesh_piece = 0;
}

// A hip roof over a box of the plan whose walls stand to a height: its ridge along the box's longer way.
static void roof(Build *build, float a0, float b0, float a1, float b1, float height)
{
	const Frame *const frame = &build->house->frame;
	const float ea0 = a0 - OVERHANG;
	const float ea1 = a1 + OVERHANG;
	const float eb0 = b0 - OVERHANG;
	const float eb1 = b1 + OVERHANG;
	// The roof's top passes just over the walls' outer edge.
	const float eave = height - OVERHANG * PITCH + 0.03f;
	const bool along_a = ea1 - ea0 >= eb1 - eb0;
	const float span = along_a ? eb1 - eb0 : ea1 - ea0;
	const float ridge = eave + span * 0.5f * PITCH;
	// The eave's corners, the roof on the left going round.
	const Vec3 c0 = frame_point(frame, ea0, eave, eb0);
	const Vec3 c1 = frame_point(frame, ea0, eave, eb1);
	const Vec3 c2 = frame_point(frame, ea1, eave, eb1);
	const Vec3 c3 = frame_point(frame, ea1, eave, eb0);
	if (along_a) {
		const float middle = (eb0 + eb1) * 0.5f;
		const Vec3 low = frame_point(frame, ea0 + span * 0.5f, ridge, middle);
		const Vec3 high = frame_point(frame, ea1 - span * 0.5f, ridge, middle);
		roof_face(build, c0, c1, low, low, 0);
		roof_face(build, c1, c2, low, high, 1);
		roof_face(build, c2, c3, high, high, 2);
		roof_face(build, c3, c0, high, low, 3);
	} else {
		const float middle = (ea0 + ea1) * 0.5f;
		const Vec3 low = frame_point(frame, middle, ridge, eb0 + span * 0.5f);
		const Vec3 high = frame_point(frame, middle, ridge, eb1 - span * 0.5f);
		roof_face(build, c0, c1, low, high, 0);
		roof_face(build, c1, c2, high, high, 1);
		roof_face(build, c2, c3, high, low, 2);
		roof_face(build, c3, c0, low, low, 3);
	}
}

// A level slab seen from below: a ceiling.
static void ceiling(Build *build, float a0, float b0, float a1, float b1, float height)
{
	const Frame *const frame = &build->house->frame;
	// Clockwise seen from above, so its front faces down.
	const Vec3 corners[4] = {
		frame_point(frame, a0, height, b0),
		frame_point(frame, a1, height, b0),
		frame_point(frame, a1, height, b1),
		frame_point(frame, a0, height, b1),
	};
	const Skin skin = { set_materials.drywall, set_materials.board, set_materials.board, CEILING, PLAIN, PLAIN };
	uint8_t marks[4] = { 255, 0, 0, 255 };
	if (build->house->burnt > 0.0f)
		marks[MARK_SOOT] = (uint8_t)(255.0f * fminf(1.0f, build->house->burnt * 1.1f));
	mesh_piece = build->ceiling = mesh_piece_new(build->mesh, PACK_SLAB, vec3(0.0f, 1.0f, 0.0f));
	mesh_slab(build->mesh, corners, 4, 0.1f, &skin, marks);
	mesh_piece = 0;
}

Mesh *house_build(const House *house, const char *name)
{
	Build build = { 0 };
	build.mesh = mesh_new(name);
	build.mesh->placed = true;
	build.house = house;
	build.seed = house->seed * 2654435761u + 12345u;
	const float half = house->width * 0.5f;
	if (house->garage_side < 0) {
		build.garage_low = -half;
		build.garage_high = -half + house->garage_width;
	} else if (house->garage_side > 0) {
		build.garage_low = half - house->garage_width;
		build.garage_high = half;
	}
	const SetMaterials *const m = &set_materials;
	// A burnt house's wood is charred.
	const float *const wood = house->burnt > 0.5f ? CHARRED : DARK_WOOD;
	if (house->bare) {
		build.wall = (Skin){ m->board, m->board, m->board, PLAIN, PLAIN, PLAIN };
	} else {
		build.wall = (Skin){ m->stucco, m->drywall, m->stucco, house->stucco, CEILING, house->stucco };
	}
	build.inner = (Skin){ m->drywall, m->drywall, m->drywall, CEILING, CEILING, CEILING };
	build.trim = (Skin){ m->stucco, m->stucco, m->stucco, house->trim, house->trim, house->trim };
	build.glass = (Skin){ m->glass, m->glass, m->glass, GLASS_TINT, GLASS_TINT, GLASS_TINT };
	build.door = (Skin){ m->planks, m->planks, m->planks, house->door_tint, house->door_tint, house->door_tint };
	build.shutter = (Skin){ m->shutter, m->shutter, m->shutter, house->trim, house->trim, house->trim };
	build.roof = (Skin){ house->roof, m->board, m->planks, house->roof_tint, PLAIN, wood };

	const float top = STOREY * (float)house->storeys;
	for (uint32_t level = 0; level < house->storeys; level++)
		walls(&build, -half, 0.0f, half, house->depth, STOREY * (float)level, 'F', true, level, top, 0);
	if (!house->bare) {
		roof(&build, -half, 0.0f, half, house->depth, top);
		if (house->burnt < 0.5f)
			ceiling(&build, -half + THICK, THICK, half - THICK, house->depth - THICK, top - 0.12f);
	}
	// Two walls inside, each with a way through.
	{
		const float across = house->depth * 0.55f;
		const float from[2] = { -half + THICK, across };
		const float along[2] = { 1.0f, 0.0f };
		const float length = house->width - 2.0f * THICK;
		const float c = cosf(house->frame.yaw), s = sinf(house->frame.yaw);
		mesh_piece = mesh_piece_new(build.mesh, PACK_WALL, vec3(s, 0.0f, -c));
		wall_slab(&build, from, along, 0.0f, length * 0.4f, 0.0f, STOREY, 0.0f, 0.12f, &build.inner, top);
		mesh_piece = mesh_piece_new(build.mesh, PACK_WALL, vec3(s, 0.0f, -c));
		wall_slab(&build, from, along, length * 0.4f + 1.0f, length, 0.0f, STOREY, 0.0f, 0.12f, &build.inner, top);
		const float from_b[2] = { house->door_a + 1.6f, THICK };
		const float along_b[2] = { 0.0f, 1.0f };
		if (from_b[0] < half - 1.0f) {
			mesh_piece = mesh_piece_new(build.mesh, PACK_WALL, vec3(-c, 0.0f, -s));
			wall_slab(&build, from_b, along_b, 0.0f, across - 1.2f, 0.0f, STOREY, 0.0f, 0.12f, &build.inner, top);
		}
		mesh_piece = 0;
	}

	if (house->garage_side) {
		const float g0 = build.garage_low;
		const float g1 = build.garage_high;
		const float front = -house->garage_reach;
		walls(&build, g0, front, g1, 0.0f, 0.0f, 'G', false, 0, STOREY, 4);
		// The garage's front: a jamb each side, a head over, and the door between.
		const float from[2] = { g1, front };
		const float along[2] = { -1.0f, 0.0f };
		const float length = g1 - g0;
		const float jamb = 0.4f;
		const float head = 2.25f;
		mesh_piece = wall_piece(&build, 7, 0, 0, 1, 0.0f, -1.0f);
		wall_slab(&build, from, along, 0.0f, jamb, 0.0f, head, 0.0f, THICK, &build.wall, STOREY);
		wall_slab(&build, from, along, length - jamb, length, 0.0f, head, 0.0f, THICK, &build.wall, STOREY);
		wall_slab(&build, from, along, 0.0f, length, head, STOREY, 0.0f, THICK, &build.wall, STOREY);
		if (!house->bare && (house->burnt <= 0.0f || random_unit(&build.seed) > house->burnt * 0.6f))
			wall_slab(&build, from, along, jamb, length - jamb, 0.02f, head, 0.10f, 0.05f, &build.shutter, STOREY);
		mesh_piece = 0;
		build.roof_now = 1;
		if (!house->bare)
			roof(&build, g0, front, g1, 1.0f, STOREY);
	}

	// What is left of a burnt roof: charred beams across the walls' tops.
	if (house->burnt > 0.5f && !house->bare) {
		for (float a = -half + 1.2f; a < half - 0.6f; a += 2.4f) {
			if (random_unit(&build.seed) < 0.25f)
				continue;
			const float sag = random_between(&build.seed, 0.0f, 0.5f);
			const Vec3 low = vec3(a - 0.05f, top - 0.18f - sag, 0.0f);
			const Vec3 high = vec3(a + 0.05f, top - sag, house->depth);
			const uint8_t marks[4] = { 255, 0, 255, 255 };
			mesh_box(build.mesh, m->planks, CHARRED, house->frame.origin, house->frame.yaw, low, high, marks);
		}
	}
	link_pieces(&build, house->storeys);
	return build.mesh;
}
