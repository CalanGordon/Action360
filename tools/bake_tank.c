// The tank: Action's own design, put together here from plates, prisms and tubes and skinned with photographs of
// painted and rusted steel. Its parts are meshes of their own, each about its own pivot, which the game moves: the
// hull, the turret that turns on it, the gun that tips in the turret, a road wheel, a sprocket, and a track.
//
// The hull's own x runs forward, y up, z to its right; its y of 0 is the ground it stands on.

#include "bake.h"

#include <stdlib.h>
#include <string.h>

static const float PAINT[3] = { 0.86f, 0.86f, 0.74f };
static const float PAINT_DARK[3] = { 0.62f, 0.63f, 0.55f };
static const float STEEL[3] = { 0.36f, 0.35f, 0.34f };
static const float RUBBER[3] = { 0.15f, 0.15f, 0.16f };
static const float LINKS[3] = { 0.46f, 0.43f, 0.40f };
static const Vec3 ORIGIN = { 0.0f, 0.0f, 0.0f };

#define GAUGE 1.38f
#define TRACK_WIDTH 0.58f
#define WHEEL_RADIUS 0.33f
#define TRACK_THICK 0.05f

// A flat outline in x and y pushed along z: its two ends and its sides, each face flat.
static void prism(Mesh *mesh, uint32_t material, const float tint[3], const float (*outline)[2], uint32_t count,
	float z0, float z1)
{
	enum { MOST = 16 };
	float points[MOST][2];
	if (count > MOST)
		fail("%s: a prism of %u corners", mesh->name, (unsigned)count);
	// Counter-clockwise seen from high z, whichever way it was given.
	float area = 0.0f;
	for (uint32_t i = 0; i < count; i++) {
		const uint32_t next = (i + 1) % count;
		area += outline[i][0] * outline[next][1] - outline[next][0] * outline[i][1];
	}
	for (uint32_t i = 0; i < count; i++)
		memcpy(points[i], outline[area >= 0.0f ? i : count - 1 - i], sizeof points[i]);
	Part *const part = mesh_part(mesh, material, tint);
	Vec3 front[MOST];
	Vec3 back[MOST];
	for (uint32_t i = 0; i < count; i++) {
		front[i] = vec3(points[i][0], points[i][1], z1);
		back[count - 1 - i] = vec3(points[i][0], points[i][1], z0);
	}
	part_face(part, front, count, NULL);
	part_face(part, back, count, NULL);
	for (uint32_t i = 0; i < count; i++) {
		const uint32_t next = (i + 1) % count;
		const Vec3 side[4] = {
			vec3(points[i][0], points[i][1], z0),
			vec3(points[next][0], points[next][1], z0),
			vec3(points[next][0], points[next][1], z1),
			vec3(points[i][0], points[i][1], z1),
		};
		part_face(part, side, 4, NULL);
	}
}

// A flat outline in x and z raised from y0 to y1, its top drawn in toward a middle by a scale: sides and a top.
static void tower(Mesh *mesh, uint32_t material, const float tint[3], const float (*outline)[2], uint32_t count,
	float y0, float y1, float scale, float middle_x)
{
	enum { MOST = 16 };
	float points[MOST][2];
	if (count > MOST)
		fail("%s: a tower of %u corners", mesh->name, (unsigned)count);
	// The way round that faces a level face up.
	float area = 0.0f;
	for (uint32_t i = 0; i < count; i++) {
		const uint32_t next = (i + 1) % count;
		area += outline[i][0] * outline[next][1] - outline[next][0] * outline[i][1];
	}
	for (uint32_t i = 0; i < count; i++)
		memcpy(points[i], outline[area <= 0.0f ? i : count - 1 - i], sizeof points[i]);
	Part *const part = mesh_part(mesh, material, tint);
	Vec3 low[MOST];
	Vec3 high[MOST];
	for (uint32_t i = 0; i < count; i++) {
		low[i] = vec3(points[i][0], y0, points[i][1]);
		high[i] = vec3(middle_x + (points[i][0] - middle_x) * scale, y1, points[i][1] * scale);
	}
	part_face(part, high, count, NULL);
	for (uint32_t i = 0; i < count; i++) {
		const uint32_t next = (i + 1) % count;
		const Vec3 side[4] = { low[i], low[next], high[next], high[i] };
		part_face(part, side, 4, NULL);
	}
}

static void box(Mesh *mesh, uint32_t material, const float tint[3], float x0, float y0, float z0, float x1, float y1,
	float z1)
{
	mesh_box(mesh, material, tint, ORIGIN, 0.0f, vec3(x0, y0, z0), vec3(x1, y1, z1), NULL);
}

// The same on both sides of the hull.
static void box_pair(Mesh *mesh, uint32_t material, const float tint[3], float x0, float y0, float z0, float x1,
	float y1, float z1)
{
	box(mesh, material, tint, x0, y0, z0, x1, y1, z1);
	box(mesh, material, tint, x0, y0, -z1, x1, y1, -z0);
}

typedef struct {
	float x, y;
} Point;

static int by_place(const void *a, const void *b)
{
	const Point *const pa = a;
	const Point *const pb = b;
	if (pa->x != pb->x)
		return pa->x < pb->x ? -1 : 1;
	return pa->y < pb->y ? -1 : pa->y > pb->y ? 1 : 0;
}

static float turn_of(Point o, Point a, Point b)
{
	return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x);
}

// The band a track makes round its wheels: the hull of circles, counter-clockwise seen from high z.
static uint32_t band_round(const float (*circles)[3], uint32_t circle_count, Point *hull, uint32_t room)
{
	enum { STEPS = 28 };
	Point *const points = need(sizeof points[0] * circle_count * STEPS);
	uint32_t count = 0;
	for (uint32_t c = 0; c < circle_count; c++)
		for (uint32_t i = 0; i < STEPS; i++) {
			const float angle = 6.2831853f * (float)i / (float)STEPS;
			points[count++] = (Point){ circles[c][0] + circles[c][2] * cosf(angle), circles[c][1] + circles[c][2] * sinf(angle) };
		}
	qsort(points, count, sizeof points[0], by_place);
	uint32_t n = 0;
	for (uint32_t i = 0; i < count; i++) {
		while (n >= 2 && turn_of(hull[n - 2], hull[n - 1], points[i]) <= 0.0f)
			n--;
		if (n < room)
			hull[n++] = points[i];
	}
	const uint32_t lower = n + 1;
	for (uint32_t i = count - 1; i-- > 0;) {
		while (n >= lower && turn_of(hull[n - 2], hull[n - 1], points[i]) <= 0.0f)
			n--;
		if (n < room)
			hull[n++] = points[i];
	}
	free(points);
	// The last is the first again.
	return n - 1;
}

// What track_build found, for the pack.
static float track_pitch;

static void track_build(Mesh *mesh, uint32_t material, const float (*circles)[3], uint32_t circle_count)
{
	enum { MOST = 256 };
	Point loop[MOST + 1];
	const uint32_t count = band_round(circles, circle_count, loop, MOST);
	Part *const part = mesh_part(mesh, material, LINKS);
	// How many metres of track a picture's height is: near 2.4, and such that the band is a whole number of them, so
	// the picture meets itself where the band closes.
	float whole = 0.0f;
	for (uint32_t i = 0; i < count; i++) {
		const Point at = loop[i];
		const Point after = loop[(i + 1) % count];
		whole += sqrtf((after.x - at.x) * (after.x - at.x) + (after.y - at.y) * (after.y - at.y));
	}
	const float pitch = whole / floorf(whole / 2.4f + 0.5f);
	track_pitch = pitch;
	const float half = TRACK_WIDTH * 0.5f;
	float along = 0.0f;
	uint32_t first = 0;
	for (uint32_t side = 0; side < 2; side++) {
		// The outside of the band, then its inside, a little within and facing the other way.
		along = 0.0f;
		for (uint32_t i = 0; i <= count; i++) {
			const Point at = loop[i % count];
			const Point before = loop[(i + count - 1) % count];
			const Point after = loop[(i + 1) % count];
			const Vec3 n0 = vec3_normalize(vec3(at.y - before.y, -(at.x - before.x), 0.0f));
			const Vec3 n1 = vec3_normalize(vec3(after.y - at.y, -(after.x - at.x), 0.0f));
			Vec3 normal = vec3_normalize(vec3_add(n0, n1));
			const float in = side ? TRACK_THICK : 0.0f;
			const Vec3 place = vec3(at.x - normal.x * in, at.y - normal.y * in, 0.0f);
			if (side)
				normal = vec3_scale(normal, -1.0f);
			for (uint32_t edge = 0; edge < 2; edge++) {
				Vertex vertex = {
					.p = { place.x, place.y, edge ? half : -half },
					.n = { normal.x, normal.y, 0.0f },
					.t = { 0.0f, 0.0f, 1.0f, side ? -1.0f : 1.0f },
					.uv = { (edge ? TRACK_WIDTH : 0.0f) / pitch, along / pitch },
					.marks = { 255, 0, 0, 255 },
				};
				const uint32_t index = part_vertex(part, &vertex);
				if (i == 0 && edge == 0)
					first = index;
			}
			along += sqrtf((after.x - at.x) * (after.x - at.x) + (after.y - at.y) * (after.y - at.y));
		}
		for (uint32_t i = 0; i < count; i++) {
			const uint32_t a0 = first + i * 2;
			const uint32_t a1 = a0 + 1;
			const uint32_t b0 = a0 + 2;
			const uint32_t b1 = a0 + 3;
			if (side) {
				part_triangle(part, a0, b1, b0);
				part_triangle(part, a0, a1, b1);
			} else {
				part_triangle(part, a0, b0, b1);
				part_triangle(part, a0, b1, a1);
			}
		}
	}
}

static void wheel_build(Mesh *mesh, const SetMaterials *m, float radius, uint32_t sides, bool toothed)
{
	const float half = 0.23f;
	if (toothed) {
		// The sprocket: two toothed rings on a drum.
		mesh_tube(mesh, m->rust, STEEL, vec3(0.0f, 0.0f, -half), vec3(0.0f, 0.0f, -half + 0.06f), radius, radius, sides,
			true, true);
		mesh_tube(mesh, m->rust, STEEL, vec3(0.0f, 0.0f, half - 0.06f), vec3(0.0f, 0.0f, half), radius, radius, sides,
			true, true);
		mesh_tube(mesh, m->armour, PAINT_DARK, vec3(0.0f, 0.0f, -half), vec3(0.0f, 0.0f, half), radius * 0.62f,
			radius * 0.62f, 12, true, true);
	} else {
		// A road wheel: a rubber tyre on a dished steel wheel.
		mesh_tube(mesh, m->rust, RUBBER, vec3(0.0f, 0.0f, -half), vec3(0.0f, 0.0f, half), radius, radius, sides, true,
			true);
		mesh_tube(mesh, m->armour, PAINT_DARK, vec3(0.0f, 0.0f, -half - 0.015f), vec3(0.0f, 0.0f, half + 0.015f),
			radius * 0.74f, radius * 0.74f, sides, true, true);
	}
	mesh_tube(mesh, m->rust, STEEL, vec3(0.0f, 0.0f, -half - 0.05f), vec3(0.0f, 0.0f, half + 0.05f), radius * 0.24f,
		radius * 0.24f, 8, true, true);
}

void tank_build(const char *assets, PackHeader *header)
{
	(void)assets;
	const SetMaterials *const m = &set_materials;
	PackTank *const tank = &header->tank;
	const Vec3 picture_kept = mesh_picture_origin;
	mesh_picture_origin = ORIGIN;

	// The hull: a tub between the tracks, and over it a deck as wide as the tracks, sloped down at the front.
	Mesh *const hull = mesh_new("tank hull");
	{
		static const float TUB[4][2] = { { -3.25f, 0.45f }, { 2.85f, 0.45f }, { 3.35f, 0.95f }, { -3.40f, 0.95f } };
		static const float DECK[5][2] = { { -3.40f, 0.95f }, { 3.35f, 0.95f }, { 3.20f, 1.06f }, { 2.30f, 1.32f },
			{ -3.40f, 1.32f } };
		prism(hull, m->armour, PAINT, TUB, 4, -1.03f, 1.03f);
		prism(hull, m->armour, PAINT, DECK, 5, -1.70f, 1.70f);
		// Skirts hung over the tops of the tracks, in plates.
		for (uint32_t i = 0; i < 5; i++) {
			const float x0 = -3.05f + 1.16f * (float)i;
			box_pair(hull, m->armour, PAINT_DARK, x0, 0.52f, 1.70f, x0 + 1.13f, 0.96f, 1.735f);
		}
		// The engine's deck behind, with its grilles; boxes of kit on the deck's sides; lamps and hooks in front.
		box(hull, m->armour, PAINT, -3.30f, 1.32f, -1.30f, -1.35f, 1.39f, 1.30f);
		box_pair(hull, m->rust, STEEL, -3.10f, 1.39f, 0.25f, -1.60f, 1.415f, 1.15f);
		box_pair(hull, m->armour, PAINT_DARK, -1.10f, 1.32f, 1.28f, 0.30f, 1.50f, 1.66f);
		box_pair(hull, m->armour, PAINT_DARK, -3.36f, 1.32f, 1.34f, -2.50f, 1.47f, 1.66f);
		box_pair(hull, m->rust, STEEL, 3.22f, 0.98f, 1.20f, 3.33f, 1.10f, 1.42f);
		box_pair(hull, m->rust, STEEL, 3.30f, 0.60f, 0.55f, 3.48f, 0.72f, 0.67f);
		box_pair(hull, m->rust, STEEL, -3.52f, 0.62f, 0.50f, -3.38f, 0.76f, 0.64f);
		// The driver's hatch and its three sights.
		mesh_tube(hull, m->armour, PAINT_DARK, vec3(1.75f, 1.32f, 0.0f), vec3(1.75f, 1.355f, 0.0f), 0.34f, 0.32f, 14,
			false, true);
		for (int i = -1; i <= 1; i++)
			box(hull, m->glass, NULL, 2.12f, 1.32f, (float)i * 0.24f - 0.09f, 2.20f, 1.40f, (float)i * 0.24f + 0.09f);
		// Exhausts at the back.
		mesh_tube(hull, m->rust, STEEL, vec3(-3.40f, 1.10f, 0.75f), vec3(-3.62f, 1.10f, 0.75f), 0.09f, 0.09f, 10, false,
			true);
		mesh_tube(hull, m->rust, STEEL, vec3(-3.40f, 1.10f, -0.75f), vec3(-3.62f, 1.10f, -0.75f), 0.09f, 0.09f, 10, false,
			true);
	}

	// The turret, about the middle of its ring.
	Mesh *const turret = mesh_new("tank turret");
	{
		static const float PLAN[8][2] = { { 2.00f, -0.50f }, { 2.00f, 0.50f }, { 1.15f, 1.28f }, { -1.55f, 1.30f },
			{ -2.15f, 0.85f }, { -2.15f, -0.85f }, { -1.55f, -1.30f }, { 1.15f, -1.28f } };
		mesh_tube(turret, m->armour, PAINT_DARK, vec3(0.0f, -0.07f, 0.0f), vec3(0.0f, 0.02f, 0.0f), 1.12f, 1.12f, 24,
			false, false);
		tower(turret, m->armour, PAINT, PLAN, 8, 0.0f, 0.66f, 0.84f, -0.15f);
		// The commander's cupola and its lid, the loader's hatch, the gunner's sight.
		mesh_tube(turret, m->armour, PAINT_DARK, vec3(-0.45f, 0.64f, 0.52f), vec3(-0.45f, 0.82f, 0.52f), 0.36f, 0.33f, 16,
			false, true);
		mesh_tube(turret, m->armour, PAINT, vec3(-0.45f, 0.82f, 0.52f), vec3(-0.45f, 0.85f, 0.52f), 0.27f, 0.26f, 14, false,
			true);
		mesh_tube(turret, m->armour, PAINT_DARK, vec3(-0.50f, 0.64f, -0.50f), vec3(-0.50f, 0.70f, -0.50f), 0.31f, 0.30f,
			14, false, true);
		box(turret, m->armour, PAINT_DARK, 0.70f, 0.64f, 0.42f, 1.05f, 0.88f, 0.74f);
		box(turret, m->glass, NULL, 1.05f, 0.70f, 0.47f, 1.06f, 0.84f, 0.69f);
		// A rack of kit behind.
		box(turret, m->rust, STEEL, -2.72f, 0.10f, -0.98f, -2.12f, 0.16f, 0.98f);
		box(turret, m->rust, STEEL, -2.72f, 0.10f, -0.98f, -2.66f, 0.52f, 0.98f);
		box(turret, m->armour, PAINT_DARK, -2.62f, 0.16f, -0.90f, -2.20f, 0.44f, -0.10f);
		box(turret, m->armour, PAINT_DARK, -2.60f, 0.16f, 0.05f, -2.22f, 0.38f, 0.88f);
		// The smoke launchers: four barrels a side, turned outward and up.
		for (int side = -1; side <= 1; side += 2) {
			for (uint32_t i = 0; i < 4; i++) {
				const Vec3 base = vec3(0.70f + 0.17f * (float)(i % 2) + 0.10f * (float)(i / 2), 0.30f + 0.15f * (float)(i / 2),
					(float)side * (1.24f + 0.02f * (float)(i % 2)));
				const Vec3 aim = vec3_normalize(vec3(0.45f + 0.2f * (float)(i % 2), 0.50f, (float)side * 0.72f));
				mesh_tube(turret, m->rust, STEEL, base, vec3_add(base, vec3_scale(aim, 0.30f)), 0.055f, 0.055f, 8, true, true);
			}
			box(turret, m->armour, PAINT_DARK, 0.62f, 0.22f, (float)side * 1.21f - 0.04f, 1.04f, 0.50f,
				(float)side * 1.21f + 0.04f);
			// An aerial at each back corner.
			mesh_tube(turret, m->rust, STEEL, vec3(-1.85f, 0.62f, (float)side * 0.95f), vec3(-1.95f, 2.5f, (float)side * 0.98f),
				0.014f, 0.006f, 5, false, false);
		}
		// The machine gun on the cupola.
		mesh_tube(turret, m->rust, STEEL, vec3(-0.30f, 0.98f, 0.52f), vec3(0.85f, 1.02f, 0.52f), 0.024f, 0.018f, 6, true,
			true);
		box(turret, m->rust, STEEL, -0.48f, 0.90f, 0.46f, -0.10f, 1.04f, 0.58f);
		box(turret, m->rust, STEEL, -0.36f, 0.82f, 0.49f, -0.30f, 0.92f, 0.55f);
	}

	// The gun, about its trunnion, pointing along x.
	Mesh *const gun = mesh_new("tank gun");
	{
		static const float MANTLET[6][2] = { { -0.20f, -0.30f }, { 0.35f, -0.30f }, { 0.62f, -0.14f }, { 0.62f, 0.14f },
			{ 0.35f, 0.30f }, { -0.20f, 0.30f } };
		prism(gun, m->armour, PAINT, MANTLET, 6, -0.44f, 0.44f);
		mesh_tube(gun, m->armour, PAINT_DARK, vec3(0.55f, 0.0f, 0.0f), vec3(2.30f, 0.0f, 0.0f), 0.105f, 0.100f, 14, false,
			true);
		mesh_tube(gun, m->armour, PAINT, vec3(2.30f, 0.0f, 0.0f), vec3(5.30f, 0.0f, 0.0f), 0.078f, 0.072f, 14, false, true);
		mesh_tube(gun, m->armour, PAINT_DARK, vec3(3.00f, 0.0f, 0.0f), vec3(3.70f, 0.0f, 0.0f), 0.125f, 0.125f, 14, true,
			true);
		mesh_tube(gun, m->rust, STEEL, vec3(5.14f, 0.0f, 0.0f), vec3(5.30f, 0.0f, 0.0f), 0.094f, 0.094f, 14, true, true);
	}

	Mesh *const wheel = mesh_new("tank wheel");
	wheel_build(wheel, m, WHEEL_RADIUS, 18, false);
	Mesh *const sprocket = mesh_new("tank sprocket");
	wheel_build(sprocket, m, 0.27f, 11, true);

	// Each side's wheels from the front: an idler, six road wheels, the sprocket.
	tank->wheel_count = 8;
	tank->wheel_along[0] = 2.92f;
	tank->wheel_height[0] = 0.60f;
	for (uint32_t i = 0; i < 6; i++) {
		tank->wheel_along[1 + i] = 2.10f - 0.84f * (float)i;
		tank->wheel_height[1 + i] = WHEEL_RADIUS + TRACK_THICK;
	}
	tank->wheel_along[7] = -2.95f;
	tank->wheel_height[7] = 0.60f;
	Mesh *const track = mesh_new("tank track");
	{
		const float circles[4][3] = {
			{ tank->wheel_along[0], tank->wheel_height[0], 0.26f + TRACK_THICK },
			{ tank->wheel_along[1], tank->wheel_height[1], WHEEL_RADIUS + TRACK_THICK },
			{ tank->wheel_along[6], tank->wheel_height[6], WHEEL_RADIUS + TRACK_THICK },
			{ tank->wheel_along[7], tank->wheel_height[7], 0.27f + TRACK_THICK },
		};
		track_build(track, m->shutter, circles, 4);
	}

	Mesh *const parts[6] = { hull, turret, gun, wheel, sprocket, track };
	for (uint32_t i = 0; i < 6; i++)
		mesh_finish(parts[i], 0, 0);
	tank->hull = mesh_index(hull);
	tank->turret = mesh_index(turret);
	tank->gun = mesh_index(gun);
	tank->wheel = mesh_index(wheel);
	tank->sprocket = mesh_index(sprocket);
	tank->track = mesh_index(track);
	tank->turret_at[0] = 0.20f;
	tank->turret_at[1] = 1.34f;
	tank->turret_at[2] = 0.0f;
	tank->gun_at[0] = 1.85f;
	tank->gun_at[1] = 0.33f;
	tank->gun_at[2] = 0.0f;
	tank->muzzle = 5.30f;
	tank->track_half_gauge = GAUGE;
	tank->track_width = TRACK_WIDTH;
	tank->wheel_radius = WHEEL_RADIUS;
	tank->track_pitch = track_pitch;
	tank->half_length = 3.45f;
	tank->half_width = 1.74f;
	tank->height = 2.45f;
	mesh_picture_origin = picture_kept;
}

// Rows that put a thing at a place of a parent's own axes, turned as the parent is and scaled.
static void rows_at(const float parent[3][4], float x, float y, float z, float scale, float rows[3][4])
{
	for (uint32_t r = 0; r < 3; r++) {
		for (uint32_t c = 0; c < 3; c++)
			rows[r][c] = parent[r][c] * scale;
		rows[r][3] = parent[r][0] * x + parent[r][1] * y + parent[r][2] * z + parent[r][3];
	}
}

void tank_pose(const PackHeader *header, Vec3 at, float yaw, void (*draw)(const Mesh *mesh, const float rows[3][4]))
{
	const PackTank *const tank = &header->tank;
	const float c = cosf(yaw);
	const float s = sinf(yaw);
	const float hull[3][4] = { { c, 0.0f, -s, at.x }, { 0.0f, 1.0f, 0.0f, at.y }, { s, 0.0f, c, at.z } };
	float turret[3][4];
	float rows[3][4];
	draw(meshes[tank->hull], hull);
	rows_at(hull, tank->turret_at[0], tank->turret_at[1], tank->turret_at[2], 1.0f, turret);
	draw(meshes[tank->turret], turret);
	rows_at(turret, tank->gun_at[0], tank->gun_at[1], tank->gun_at[2], 1.0f, rows);
	draw(meshes[tank->gun], rows);
	for (int side = -1; side <= 1; side += 2) {
		const float z = (float)side * tank->track_half_gauge;
		for (uint32_t i = 0; i < tank->wheel_count; i++) {
			const bool last = i + 1 == tank->wheel_count;
			rows_at(hull, tank->wheel_along[i], tank->wheel_height[i], z, i == 0 ? 0.26f / WHEEL_RADIUS : 1.0f, rows);
			draw(meshes[last ? tank->sprocket : tank->wheel], rows);
		}
		rows_at(hull, 0.0f, 0.0f, z, 1.0f, rows);
		draw(meshes[tank->track], rows);
	}
}
