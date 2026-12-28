// Pictures of the set, drawn on the build's machine so that it can be looked at before a console has it. The
// triangles, pictures, sun, shadows and shade are the console's own; the drawing is not: no normals pictures, no
// shine, and one look for near and far. What these show true is where things stand, how big they are, which way
// they face, and roughly how the light falls.

#include "bake.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/world.h"

enum {
	WIDE = 1280,
	HIGH = 720,
};
#define FIELD 0.96f
#define NEAR 0.15f
// What a photograph from the air is taken down by to stand for the colour of what it shows, its own daylight out.
#define PHOTO_GAIN 0.62f

typedef struct {
	// Where it falls in clip space, and what it carries.
	float clip[4];
	float world[3];
	float normal[3];
	float uv[2];
	float sky;
	float soot;
} Corner;

typedef struct {
	const Picture *picture;
	const Picture *small;
	float tint[3];
	bool cut;
	bool glass;
	bool two_sided;
} Look;

static float *colours;
static float *depths;
static Mat4 view_clip;
static Vec3 view_eye;
static const PackHeader *pack;
static const uint16_t *sun_picture;
static Vec3 sun;

static const float SUNLIGHT[3] = { 3.0f, 2.75f, 2.4f };
static const float SKYLIGHT[3] = { 0.50f, 0.63f, 0.86f };
static const float HAZE[3] = { 0.66f, 0.74f, 0.86f };
static const float ZENITH[3] = { 0.16f, 0.32f, 0.68f };

static void to_clip(Corner *corner)
{
	const float *const m = view_clip.m;
	const float x = corner->world[0], y = corner->world[1], z = corner->world[2];
	corner->clip[0] = m[0] * x + m[4] * y + m[8] * z + m[12];
	corner->clip[1] = m[1] * x + m[5] * y + m[9] * z + m[13];
	corner->clip[2] = m[2] * x + m[6] * y + m[10] * z + m[14];
	corner->clip[3] = m[3] * x + m[7] * y + m[11] * z + m[15];
}

static Corner between(const Corner *a, const Corner *b, float t)
{
	Corner c;
	const float *const fa = (const float *)a;
	const float *const fb = (const float *)b;
	float *const fc = (float *)&c;
	for (size_t i = 0; i < sizeof(Corner) / sizeof(float); i++)
		fc[i] = fa[i] + (fb[i] - fa[i]) * t;
	return c;
}

static void shade(const Corner *at, const Look *look, float distance, float out[3])
{
	float texel[4];
	picture_sample(distance < 30.0f || look->picture->width > 2048 ? look->picture : look->small, at->uv[0], at->uv[1], texel);
	Vec3 normal = vec3_normalize(vec3(at->normal[0], at->normal[1], at->normal[2]));
	const Vec3 place = vec3(at->world[0], at->world[1], at->world[2]);
	const Vec3 look_from = vec3_normalize(vec3_sub(view_eye, place));
	if (look->two_sided && vec3_dot(normal, look_from) < 0.0f)
		normal = vec3_scale(normal, -1.0f);
	const float lift = pack->shadow_lift;
	const float lit = light_sun(pack, sun_picture, vec3_add(place, vec3_scale(normal, lift)));
	const float facing = vec3_dot(normal, sun);
	const float sunned = (facing > 0.0f ? facing : 0.0f) * lit;
	const float skyed = at->sky * (0.6f + 0.4f * normal.y);
	const float thick = 1.0f - expf(-distance * 0.0011f);
	for (uint32_t k = 0; k < 3; k++) {
		const float screen = texel[k] * look->tint[k];
		float colour = screen * screen * (1.0f - 0.93f * at->soot);
		colour *= SUNLIGHT[k] * sunned + SKYLIGHT[k] * skyed;
		if (look->glass) {
			const float skim = 1.0f - fabsf(vec3_dot(normal, look_from));
			const float mirror = 0.25f + 0.75f * skim * skim * skim;
			colour = colour * (1.0f - mirror) + (ZENITH[k] * 0.6f + HAZE[k] * 0.6f) * mirror;
		}
		out[k] = colour + (HAZE[k] * 1.6f - colour) * thick;
	}
}

static void triangle(const Corner *a, const Corner *b, const Corner *c, const Look *look)
{
	const Corner *const v[3] = { a, b, c };
	float sx[3], sy[3], iw[3];
	for (uint32_t k = 0; k < 3; k++) {
		iw[k] = 1.0f / v[k]->clip[3];
		sx[k] = (v[k]->clip[0] * iw[k] * 0.5f + 0.5f) * (float)WIDE;
		sy[k] = (0.5f - v[k]->clip[1] * iw[k] * 0.5f) * (float)HIGH;
	}
	const float area = (sx[1] - sx[0]) * (sy[2] - sy[0]) - (sx[2] - sx[0]) * (sy[1] - sy[0]);
	if (fabsf(area) < 1e-6f)
		return;
	// On the screen y runs down, so a face that is counter-clockwise from its front has an area below nothing.
	if (!look->two_sided && area > 0.0f)
		return;
	const float min_x = fminf(sx[0], fminf(sx[1], sx[2]));
	const float max_x = fmaxf(sx[0], fmaxf(sx[1], sx[2]));
	const float min_y = fminf(sy[0], fminf(sy[1], sy[2]));
	const float max_y = fmaxf(sy[0], fmaxf(sy[1], sy[2]));
	if (max_x < 0.0f || max_y < 0.0f || min_x >= (float)WIDE || min_y >= (float)HIGH)
		return;
	const int32_t x0 = (int32_t)fmaxf(floorf(min_x), 0.0f);
	const int32_t x1 = (int32_t)fminf(ceilf(max_x), (float)WIDE - 1.0f);
	const int32_t y0 = (int32_t)fmaxf(floorf(min_y), 0.0f);
	const int32_t y1 = (int32_t)fminf(ceilf(max_y), (float)HIGH - 1.0f);
	const float *const fa = (const float *)a;
	const float *const fb = (const float *)b;
	const float *const fc = (const float *)c;
	for (int32_t py = y0; py <= y1; py++) {
		for (int32_t px = x0; px <= x1; px++) {
			const float x = (float)px + 0.5f;
			const float y = (float)py + 0.5f;
			const float w0 = ((sx[1] - x) * (sy[2] - y) - (sx[2] - x) * (sy[1] - y)) / area;
			const float w1 = ((sx[2] - x) * (sy[0] - y) - (sx[0] - x) * (sy[2] - y)) / area;
			const float w2 = 1.0f - w0 - w1;
			if (w0 < 0.0f || w1 < 0.0f || w2 < 0.0f)
				continue;
			const float inverse = w0 * iw[0] + w1 * iw[1] + w2 * iw[2];
			const size_t pixel = (size_t)py * WIDE + (size_t)px;
			if (inverse <= depths[pixel])
				continue;
			// Each number as it is across the face, not across the screen.
			const float p0 = w0 * iw[0] / inverse;
			const float p1 = w1 * iw[1] / inverse;
			const float p2 = w2 * iw[2] / inverse;
			Corner at;
			float *const fat = (float *)&at;
			for (size_t i = 4; i < sizeof(Corner) / sizeof(float); i++)
				fat[i] = fa[i] * p0 + fb[i] * p1 + fc[i] * p2;
			if (look->cut) {
				float texel[4];
				picture_sample(look->picture, at.uv[0], at.uv[1], texel);
				if (texel[3] < 0.5f)
					continue;
			}
			depths[pixel] = inverse;
			shade(&at, look, 1.0f / inverse, &colours[pixel * 3]);
		}
	}
}

// A triangle, cut where it passes behind the eye.
static void clipped(const Corner *corners, const Look *look)
{
	Corner kept[4];
	uint32_t count = 0;
	for (uint32_t k = 0; k < 3; k++) {
		const Corner *const a = &corners[k];
		const Corner *const b = &corners[(k + 1) % 3];
		const bool in_a = a->clip[3] > NEAR;
		const bool in_b = b->clip[3] > NEAR;
		if (in_a)
			kept[count++] = *a;
		if (in_a != in_b)
			kept[count++] = between(a, b, (NEAR - a->clip[3]) / (b->clip[3] - a->clip[3]));
	}
	for (uint32_t k = 1; k + 1 < count; k++)
		triangle(&kept[0], &kept[k], &kept[k + 1], look);
}

static void draw_mesh(const Mesh *mesh, const float rows[3][4], const float object_tint[3])
{
	// Left out if its ball is behind the eye or far off to a side.
	{
		Corner middle = { 0 };
		for (uint32_t r = 0; r < 3; r++)
			middle.world[r] = rows[r][0] * mesh->centre[0] + rows[r][1] * mesh->centre[1] + rows[r][2] * mesh->centre[2] +
				rows[r][3];
		to_clip(&middle);
		const float scale = sqrtf(rows[0][0] * rows[0][0] + rows[1][0] * rows[1][0] + rows[2][0] * rows[2][0]);
		const float radius = mesh->radius * scale;
		if (middle.clip[3] < -radius || fabsf(middle.clip[0]) > middle.clip[3] + radius * 3.0f ||
			fabsf(middle.clip[1]) > middle.clip[3] + radius * 3.0f)
			return;
	}
	for (uint32_t p = 0; p < mesh->part_count; p++) {
		const Part *const part = &mesh->parts[p];
		const PackMaterial *const material = &materials[part->material].record;
		Look look;
		look.picture = &textures[material->colour].picture;
		look.small = &textures[material->colour].small;
		for (uint32_t k = 0; k < 3; k++)
			look.tint[k] = part->tint[k] * object_tint[k];
		look.cut = (material->flags & PACK_CUT) != 0;
		look.glass = (material->flags & PACK_GLASS) != 0;
		look.two_sided = (material->flags & PACK_TWO_SIDED) != 0;
		for (uint32_t i = 0; i + 2 < part->index_count; i += 3) {
			Corner corners[3];
			for (uint32_t k = 0; k < 3; k++) {
				const Vertex *const vertex = &part->vertices[part->indices[i + k]];
				Corner *const corner = &corners[k];
				for (uint32_t r = 0; r < 3; r++) {
					corner->world[r] = rows[r][0] * vertex->p[0] + rows[r][1] * vertex->p[1] + rows[r][2] * vertex->p[2] +
						rows[r][3];
					corner->normal[r] = rows[r][0] * vertex->n[0] + rows[r][1] * vertex->n[1] + rows[r][2] * vertex->n[2];
				}
				corner->uv[0] = vertex->uv[0];
				corner->uv[1] = vertex->uv[1];
				corner->sky = (float)vertex->marks[MARK_SKY] / 255.0f;
				corner->soot = (float)vertex->marks[MARK_SOOT] / 255.0f;
				to_clip(corner);
			}
			clipped(corners, &look);
		}
	}
}

static void draw_tank_part(const Mesh *mesh, const float rows[3][4])
{
	static const float PLAIN[3] = { 1.0f, 1.0f, 1.0f };
	draw_mesh(mesh, rows, PLAIN);
}

// The land round the set, a corner every few metres, as sand.
// The land under a photograph from the air: the finer one of the middle of the world, the coarser of the rest. The
// photograph holds the day's own light, so it is taken down to stand for the ground's colour alone.
static void draw_land(float (*height)(float x, float z))
{
	const float size = WORLD_SIZE;
	for (uint32_t pass = 0; pass < 2; pass++) {
		const float first = pass ? pack->ground_near_first : 0.0f;
		const float side = pass ? pack->ground_near_side : size;
		const float step = pass ? 4.0f : 16.0f;
		const Picture *const picture = &textures[pass ? pack->ground_near : pack->ground_far].picture;
		const Look look = { picture, picture, { PHOTO_GAIN, PHOTO_GAIN, PHOTO_GAIN }, false, false, false };
		const int32_t count = (int32_t)(side / step);
		for (int32_t j = 0; j < count; j++) {
			for (int32_t i = 0; i < count; i++) {
				const float x0 = first + step * (float)i, z0 = first + step * (float)j;
				// The coarser photograph leaves the middle to the finer.
				if (!pass && x0 >= pack->ground_near_first && z0 >= pack->ground_near_first &&
					x0 + step <= pack->ground_near_first + pack->ground_near_side &&
					z0 + step <= pack->ground_near_first + pack->ground_near_side)
					continue;
				Corner corners[4];
				for (uint32_t k = 0; k < 4; k++) {
					const float x = x0 + step * (float)(k == 2 || k == 3);
					const float z = z0 + step * (float)(k == 1 || k == 2);
					const float y = height(x, z);
					const Vec3 normal = vec3_normalize(vec3(height(x - 2.0f, z) - height(x + 2.0f, z), 4.0f,
						height(x, z - 2.0f) - height(x, z + 2.0f)));
					corners[k] = (Corner){ { 0 }, { x, y, z }, { normal.x, normal.y, normal.z },
						{ (x - first) / side, (z - first) / side }, 1.0f, 0.0f };
					to_clip(&corners[k]);
				}
				const Corner one[3] = { corners[0], corners[1], corners[2] };
				const Corner two[3] = { corners[0], corners[2], corners[3] };
				clipped(one, &look);
				clipped(two, &look);
			}
		}
	}
}

static void shot(const char *folder, const char *name, Vec3 eye, Vec3 target, float (*height)(float x, float z))
{
	const Vec3 forward = vec3_normalize(vec3_sub(target, eye));
	const Mat4 look = mat4_look(eye, forward);
	const Mat4 perspective = mat4_perspective(FIELD, (float)WIDE / (float)HIGH, NEAR, 6000.0f);
	view_clip = mat4_multiply(&perspective, &look);
	view_eye = eye;
	const Vec3 right = vec3_normalize(vec3_cross(forward, vec3(0.0f, 1.0f, 0.0f)));
	const Vec3 up = vec3_cross(right, forward);
	const float tangent = tanf(FIELD * 0.5f);
	for (uint32_t py = 0; py < HIGH; py++) {
		for (uint32_t px = 0; px < WIDE; px++) {
			const float nx = (((float)px + 0.5f) / (float)WIDE * 2.0f - 1.0f) * tangent * (float)WIDE / (float)HIGH;
			const float ny = (1.0f - ((float)py + 0.5f) / (float)HIGH * 2.0f) * tangent;
			const Vec3 ray = vec3_normalize(vec3_add(forward, vec3_add(vec3_scale(right, nx), vec3_scale(up, ny))));
			float low = 1.0f - (ray.y > 0.0f ? ray.y : 0.0f);
			low = low * low * low * low;
			const float toward = fmaxf(vec3_dot(ray, sun), 0.0f);
			const float glow = powf(toward, 8.0f) * 0.35f + powf(toward, 900.0f) * 12.0f;
			const size_t pixel = (size_t)py * WIDE + px;
			for (uint32_t k = 0; k < 3; k++)
				colours[pixel * 3 + k] = (ZENITH[k] + (HAZE[k] - ZENITH[k]) * low) * 1.6f + SUNLIGHT[k] * glow * 0.4f;
			depths[pixel] = 0.0f;
		}
	}
	draw_land(height);
	for (uint32_t o = 0; o < object_count; o++) {
		const PackObject *const object = &objects[o].record;
		if (object->flags & PACK_LOOSE)
			continue;
		draw_mesh(meshes[object->mesh], object->rows, object->tint);
	}
	tank_pose(pack, vec3(pack->start[0], pack->start[1], pack->start[2]), pack->start_yaw, draw_tank_part);

	Picture picture = picture_new(WIDE, HIGH);
	for (size_t i = 0; i < (size_t)WIDE * HIGH; i++) {
		for (uint32_t k = 0; k < 3; k++) {
			const float exposed = colours[i * 3 + k] * 0.85f;
			float mapped = exposed / (1.0f + exposed) * 1.15f;
			mapped = mapped < 0.0f ? 0.0f : mapped > 1.0f ? 1.0f : mapped;
			picture.rgba[i * 4 + k] = (uint8_t)(sqrtf(mapped) * 255.0f + 0.5f);
		}
		picture.rgba[i * 4 + 3] = 255;
	}
	char path[1024];
	snprintf(path, sizeof path, "%s/preview_%s.jpg", folder, name);
	picture_save(&picture, path);
	picture_free(&picture);
	printf("bake: drew %s\n", path);
}

void preview_draw(const char *folder, const PackHeader *header, const uint16_t *shadow,
	float (*height)(float x, float z))
{
	pack = header;
	sun_picture = shadow;
	sun = vec3(header->sun[0], header->sun[1], header->sun[2]);
	colours = need((size_t)WIDE * HIGH * 3 * sizeof colours[0]);
	depths = need((size_t)WIDE * HIGH * sizeof depths[0]);
	const float m = WORLD_SIZE * 0.5f;
	// Each a place to stand and a place to look at, both as metres east and south of the world's middle and up from the
	// ground there. The first stands at the start.
	static const struct {
		const char *name;
		float eye[3];
		float target[3];
	} shots[] = {
		{ "1_start", { 0.0f, 1.8f, 0.0f }, { 56.0f, 25.0f, -36.0f } },
		{ "2_air", { -420.0f, 320.0f, 480.0f }, { 40.0f, 0.0f, -40.0f } },
		{ "3_plan", { 30.0f, 880.0f, -15.0f }, { 30.0f, 0.0f, -20.0f } },
		{ "4_lot", { -90.0f, 1.8f, -40.0f }, { 55.0f, 14.0f, -30.0f } },
		{ "5_garage", { 40.0f, 1.8f, -150.0f }, { 118.0f, 8.0f, -225.0f } },
		{ "6_houses", { -120.0f, 1.8f, -215.0f }, { -82.0f, 3.0f, -277.0f } },
		{ "7_highway", { 41.0f, 1.8f, 245.0f }, { -162.0f, 3.0f, 24.0f } },
		{ "8_edge", { 300.0f, 1.8f, 0.0f }, { 420.0f, 2.0f, 10.0f } },
		{ "9_far", { -250.0f, 60.0f, 300.0f }, { 300.0f, 10.0f, -300.0f } },
	};
	for (uint32_t s = 0; s < sizeof shots / sizeof shots[0]; s++) {
		Vec3 eye = vec3(m + shots[s].eye[0], 0.0f, m + shots[s].eye[2]);
		if (s == 0)
			eye = vec3(header->start[0] - 9.0f, 0.0f, header->start[2] + 6.0f);
		eye.y = height(eye.x, eye.z) + shots[s].eye[1];
		const Vec3 target = vec3(m + shots[s].target[0], height(m + shots[s].target[0], m + shots[s].target[2]) +
			shots[s].target[1], m + shots[s].target[2]);
		shot(folder, shots[s].name, eye, target, height);
	}
	free(colours);
	free(depths);
}

void preview_sheet(const char *folder)
{
	(void)folder;
}
