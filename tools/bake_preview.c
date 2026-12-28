// Pictures of the set, drawn on the build's machine so that it can be looked at before a console has it. The
// triangles, pictures, sun, shadows and shade are the console's own; the drawing is not: no normals pictures, no
// shine, and one look for near and far. What these show true is where things stand, how big they are, which way
// they face, and roughly how the light falls.

#include "bake.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/smoke.h"
#include "../src/world.h"

enum {
	WIDE = 1280,
	HIGH = 720,
};
#define FIELD 0.96f
#define NEAR 0.15f
#define PI 3.14159265f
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
	// The land, which has a look of its own.
	bool ground;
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
static const float MIRROR[3] = { 0.62f, 0.80f, 1.10f };
// How much of the sun's light its glow in the haze toward it is, and how much wider the grain's second laying.
#define GLOW 0.16f
#define GRAIN_WIDE 9.3f
static float haze[3];
static Picture grains[12];
static uint32_t grain_count;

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

// The air between the eye and a place: the sky's colour at the horizon, brighter toward the sun (src/shaders).
static void air(Vec3 look_to, float distance, float colour[3])
{
	const float toward = fmaxf(vec3_dot(look_to, sun), 0.0f);
	const float toward8 = powf(toward, 8.0f);
	const float thick = 1.0f - expf(-distance * pack->haze_per_metre);
	for (uint32_t k = 0; k < 3; k++)
		colour[k] += (haze[k] + SUNLIGHT[k] * GLOW * toward8 - colour[k]) * thick;
}

// The grain where one pixel takes in so many of its texels, as the console's smaller pictures of it give.
static void grain_at(float u, float v, float texels, float rgba[4])
{
	float level = texels > 1.0f ? log2f(texels) : 0.0f;
	level = level > (float)(grain_count - 1) ? (float)(grain_count - 1) : level;
	const uint32_t first = (uint32_t)level;
	const uint32_t second = first + 1 < grain_count ? first + 1 : first;
	const float t = level - (float)first;
	float a[4], b[4];
	picture_sample(&grains[first], u - floorf(u), v - floorf(v), a);
	picture_sample(&grains[second], u - floorf(u), v - floorf(v), b);
	for (uint32_t k = 0; k < 4; k++)
		rgba[k] = a[k] + (b[k] - a[k]) * t;
}

// The land as src/shaders/ground.frag draws it: the photographs from the air, the grain over them, the sun's
// picture and the shade of what stands round.
static void shade_land(const Corner *at, float distance, float out[3])
{
	const float x = at->world[0], z = at->world[2];
	const Vec3 place = vec3(x, at->world[1], z);
	const Vec3 look_from = vec3_normalize(vec3_sub(view_eye, place));
	float far_photo[4], near_photo[4], kinds[4];
	picture_sample(&textures[pack->ground_far].picture, x / WORLD_SIZE, z / WORLD_SIZE, far_photo);
	float iu = (x - pack->ground_near_first) / pack->ground_near_side;
	float iv = (z - pack->ground_near_first) / pack->ground_near_side;
	const float margin = fminf(fminf(iu, 1.0f - iu), fminf(iv, 1.0f - iv));
	const float within = margin <= 0.0f ? 0.0f : margin * 24.0f > 1.0f ? 1.0f : margin * 24.0f;
	iu = iu < 0.001f ? 0.001f : iu > 0.999f ? 0.999f : iu;
	iv = iv < 0.001f ? 0.001f : iv > 0.999f ? 0.999f : iv;
	picture_sample(&textures[pack->ground_near].picture, iu, iv, near_photo);
	picture_sample(&textures[pack->ground_kinds].picture, iu, iv, kinds);
	// How much ground a pixel takes in, as the console's filter has it: across the view, and a quarter of along it.
	const float across = distance * 2.0f * tanf(FIELD * 0.5f) / (float)HIGH;
	const float skim = fabsf(look_from.y) > 0.02f ? fabsf(look_from.y) : 0.02f;
	const float taken = across * (0.25f / skim > 1.0f ? 0.25f / skim : 1.0f);
	const float metres = pack->ground_grain_metres;
	float fine[4], wide[4];
	grain_at(x / metres, z / metres, taken / (metres / (float)grains[0].width), fine);
	grain_at(x / (metres * GRAIN_WIDE), z / (metres * GRAIN_WIDE), taken / (metres * GRAIN_WIDE / (float)grains[0].width), wide);
	const float share[4] = { 1.0f - kinds[0] - kinds[1] - kinds[2], kinds[0], kinds[1], kinds[2] };
	float f = -1.0f, w = -1.0f;
	for (uint32_t k = 0; k < 4; k++) {
		f += share[k] * fine[k] * 2.0f;
		w += share[k] * wide[k] * 2.0f;
	}
	const float grained = 1.0f + (f + w * 0.6f + f * w) * within;
	const float sky_seen = 1.0f + (kinds[3] - 1.0f) * within;
	const float lit = light_sun(pack, sun_picture, vec3_add(place, vec3(0.0f, pack->shadow_lift, 0.0f)));
	const float sunned = (sun.y > 0.0f ? sun.y : 0.0f) * lit;
	for (uint32_t k = 0; k < 3; k++) {
		const float screen = (far_photo[k] + (near_photo[k] - far_photo[k]) * within) * PHOTO_GAIN * grained;
		out[k] = screen * screen * (SUNLIGHT[k] * sunned + SKYLIGHT[k] * sky_seen);
	}
	air(vec3_scale(look_from, -1.0f), distance, out);
	// The last of the land before the world's edge goes into the air's colour.
	float rim = fminf(fminf(x, WORLD_SIZE - x), fminf(z, WORLD_SIZE - z)) / WORLD_SIZE * 14.0f;
	rim = rim < 0.0f ? 0.0f : rim > 1.0f ? 1.0f : rim;
	for (uint32_t k = 0; k < 3; k++)
		out[k] = haze[k] + (out[k] - haze[k]) * rim;
}

static void shade(const Corner *at, const Look *look, float distance, float out[3])
{
	if (look->ground) {
		shade_land(at, distance, out);
		return;
	}
	float texel[4];
	picture_sample(distance < 30.0f || look->picture->width > 2048 ? look->picture : look->small, at->uv[0], at->uv[1], texel);
	Vec3 normal = vec3_normalize(vec3(at->normal[0], at->normal[1], at->normal[2]));
	const Vec3 place = vec3(at->world[0], at->world[1], at->world[2]);
	const Vec3 look_from = vec3_normalize(vec3_sub(view_eye, place));
	if (look->two_sided && vec3_dot(normal, look_from) < 0.0f)
		normal = vec3_scale(normal, -1.0f);
	// Lifted off its surface first, further where the sun skims it, as src/shaders/object.frag does.
	const float facing = vec3_dot(normal, sun);
	const float skim = facing > 0.0f ? sqrtf(fmaxf(1.0f - facing * facing, 0.0f)) : 1.0f;
	const float lift = pack->shadow_lift * (1.0f + 9.0f * skim);
	const float lit = light_sun(pack, sun_picture, vec3_add(place, vec3_scale(normal, lift)));
	const float sunned = (facing > 0.0f ? facing : 0.0f) * lit;
	const float skyed = at->sky * (0.6f + 0.4f * normal.y);
	for (uint32_t k = 0; k < 3; k++) {
		const float screen = texel[k] * look->tint[k];
		float colour = screen * screen * (1.0f - 0.93f * at->soot);
		colour *= SUNLIGHT[k] * sunned + SKYLIGHT[k] * skyed;
		if (look->glass) {
			const float skim = 1.0f - fabsf(vec3_dot(normal, look_from));
			const float mirror = 0.25f + 0.75f * skim * skim * skim;
			colour = colour * (1.0f - mirror) + MIRROR[k] * mirror;
		}
		out[k] = colour;
	}
	air(vec3_scale(look_from, -1.0f), distance, out);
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

// The building a picture shows hurt, or none; and the material everything is drawn in for the moment, or PACK_NONE
// for each part's own.
static const Hurt *showing;
static uint32_t dressed = PACK_NONE;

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
		// The inside of a building shows only once it is broken open.
		const bool broken = showing && showing->mesh == mesh;
		if (part->inner && !broken)
			continue;
		const PackMaterial *const material = &materials[dressed != PACK_NONE ? dressed : part->material].record;
		Look look;
		look.picture = &textures[material->colour].picture;
		look.small = &textures[material->colour].small;
		for (uint32_t k = 0; k < 3; k++)
			look.tint[k] = part->tint[k] * object_tint[k];
		look.cut = (material->flags & PACK_CUT) != 0;
		look.glass = (material->flags & PACK_GLASS) != 0;
		look.two_sided = (material->flags & PACK_TWO_SIDED) != 0;
		look.ground = false;
		for (uint32_t i = 0; i + 2 < part->index_count; i += 3) {
			// What the gun took is gone.
			if (broken && part->pieces && showing->gone[part->pieces[i / 3]])
				continue;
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
		const Look look = { picture, picture, { PHOTO_GAIN, PHOTO_GAIN, PHOTO_GAIN }, false, false, false, true };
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

// What the screen's curve makes of light (src/shaders/object.frag), and the light it makes a shown colour from.
static float curve(float light)
{
	return sqrtf(light * 0.9775f / (1.0f + light * 0.85f));
}

static float uncurve(float shown)
{
	shown = shown < 0.0f ? 0.0f : shown > 0.97f ? 0.97f : shown;
	return shown * shown / (0.9775f - 0.85f * shown * shown);
}

// The ground under the smoke, which knows nothing of the baker's own types.
static float (*smoke_height)(float x, float z);

static float smoke_ground(void *context, float x, float z)
{
	(void)context;
	return smoke_height(x, z);
}

// Smoke and dust, as the console draws them (src/smoke_draw.c, src/shaders/smoke.*): the same puffs chosen by the same
// rules, each a square facing the eye that stands for a ball of smoke, lit through its pictures, the farthest first.
// As on the console the smoke is drawn small first, into a picture of half the size each way that starts as nothing,
// each pixel of it asking how far off what is behind it stands; and that picture is laid over what is there, in the
// screen's own numbers.
static void draw_smoke(const Smoke *smoke, Vec3 eye, Vec3 forward, Vec3 right, Vec3 up)
{
	enum { STEP = 2, SMALL_WIDE = WIDE / STEP, SMALL_HIGH = HIGH / STEP };
	static SmokeSprite sprites[SMOKE_PUFFS];
	const uint32_t count = smoke_sprites(smoke, eye, forward, 50.0f, 15.0f, SMOKE_MERGE_ANGLE, sprites, SMOKE_PUFFS);
	const Picture *const lit = &textures[pack->smoke_lit].picture;
	const Picture *const lit_too = &textures[pack->smoke_lit_too].picture;
	// The small picture: a colour times how much it hides, and how much it hides.
	float *const layer = need((size_t)SMALL_WIDE * SMALL_HIGH * 4 * sizeof layer[0]);
	memset(layer, 0, (size_t)SMALL_WIDE * SMALL_HIGH * 4 * sizeof layer[0]);
	const float tangent = tanf(FIELD * 0.5f);
	const float sun_view[3] = { vec3_dot(sun, right), vec3_dot(sun, up), -vec3_dot(sun, forward) };
	const float up_view[3] = { right.y, up.y, -forward.y };
	float cover = 0.0f;
	for (uint32_t i = 0; i < count; i++) {
		const SmokeSprite *const sprite = &sprites[i];
		const Vec3 to = vec3_sub(sprite->at, eye);
		const float depth = vec3_dot(to, forward);
		if (depth < NEAR)
			continue;
		const float scale = (float)HIGH * 0.5f / (tangent * depth);
		const float cx = (float)WIDE * 0.5f + vec3_dot(to, right) * scale;
		const float cy = (float)HIGH * 0.5f - vec3_dot(to, up) * scale;
		const float half = sprite->size * 0.5f * scale;
		const float ball = sprite->size * SMOKE_BALL_REACH;
		const float c = cosf(sprite->turn), s = sinf(sprite->turn);
		// The light, as smoke.vert works it out.
		const float to_sun[3] = { c * sun_view[0] + s * sun_view[1], c * sun_view[1] - s * sun_view[0], sun_view[2] };
		const float to_up[3] = { c * up_view[0] + s * up_view[1], c * up_view[1] - s * up_view[0], up_view[2] };
		float sun_first[3], sun_second[3], sky_first[3], sky_second[3];
		for (uint32_t k = 0; k < 3; k++) {
			const float from = fmaxf(to_sun[k], 0.0f), against = fmaxf(-to_sun[k], 0.0f);
			sun_first[k] = from * from;
			sun_second[k] = against * against;
			const float above = fmaxf(to_up[k], 0.0f), below = fmaxf(-to_up[k], 0.0f);
			sky_first[k] = above * above * 0.62f + 0.063f;
			sky_second[k] = below * below * 0.62f + 0.063f;
		}
		const float behind = sun_second[2] * sun_second[2];
		const float away = vec3_length(to);
		const float toward = fmaxf(vec3_dot(to, sun) / fmaxf(away, 0.001f), 0.0f);
		const float toward8 = powf(toward, 8.0f);
		const float fog = 1.0f - expf(-away * pack->haze_per_metre);
		static const float FIRE[3] = { 1.0f, 0.48f, 0.14f };
		float sunlit[3], skylit[3], fire[3], air[3];
		for (uint32_t k = 0; k < 3; k++) {
			const float colour = sprite->colour[k] * sprite->colour[k];
			sunlit[k] = colour * SUNLIGHT[k] * (1.0f + 0.7f * behind) * sprite->lit;
			skylit[k] = colour * SKYLIGHT[k] * (0.55f + 0.45f * sprite->lit);
			fire[k] = FIRE[k] * fminf(sprite->glow, 8.0f);
			air[k] = haze[k] + SUNLIGHT[k] * GLOW * toward8;
		}
		const float reach = half * 1.4143f;
		const int32_t x0 = (int32_t)fmaxf((cx - reach) / STEP, 0.0f);
		const int32_t x1 = (int32_t)fminf((cx + reach) / STEP + 1.0f, (float)SMALL_WIDE);
		const int32_t y0 = (int32_t)fmaxf((cy - reach) / STEP, 0.0f);
		const int32_t y1 = (int32_t)fminf((cy + reach) / STEP + 1.0f, (float)SMALL_HIGH);
		if (x1 <= x0 || y1 <= y0)
			continue;
		cover += fminf(2.0f * half / (float)WIDE, 1.0f) * fminf(2.0f * half / (float)HIGH, 1.0f);
		const float cell_u = (float)(sprite->shape % SMOKE_SHAPES_ACROSS), cell_v = (float)(sprite->shape / SMOKE_SHAPES_ACROSS);
		#pragma omp parallel for schedule(static)
		for (int32_t sy = y0; sy < y1; sy++) {
			for (int32_t sx = x0; sx < x1; sx++) {
				// The small picture's pixel stands for the first of the screen's pixels it covers. Where that lies in the
				// puff's picture, -1 to 1 each way: the picture is turned on the screen.
				const int32_t px = sx * STEP, py = sy * STEP;
				const float ox = ((float)px + 0.5f - cx) / half, oy = -((float)py + 0.5f - cy) / half;
				const float a = ox * c + oy * s, b = oy * c - ox * s;
				if (fabsf(a) >= 1.0f || fabsf(b) >= 1.0f)
					continue;
				const float u = (cell_u + (a + 1.0f) * 0.5f) / (float)SMOKE_SHAPES_ACROSS;
				const float v = (cell_v + (1.0f - b) * 0.5f) / (float)SMOKE_SHAPES_ACROSS;
				float first[4], second[4];
				picture_sample(lit, u, v, first);
				picture_sample(lit_too, u, v, second);
				// How much of the ball's depth here lies before what the picture has there, as smoke.frag works it out.
				const float kept = depths[(size_t)py * WIDE + (size_t)px];
				const float stands = kept > 1.0f / 6000.0f ? 1.0f / kept : 6000.0f;
				const float deep = ball * (0.3f + 0.7f * first[3]);
				float seen = (fminf(depth + deep, stands) - fmaxf(depth - deep, 0.0f)) / (2.0f * deep);
				seen = seen < 0.0f ? 0.0f : seen > 1.0f ? 1.0f : seen;
				const float alpha = first[3] * sprite->alpha * seen;
				if (alpha <= 0.0f)
					continue;
				float sun_share = 0.0f, sky_share = 0.0f;
				for (uint32_t k = 0; k < 3; k++) {
					sun_share += sun_first[k] * first[k] * first[k] + sun_second[k] * second[k] * second[k];
					sky_share += sky_first[k] * first[k] * first[k] + sky_second[k] * second[k] * second[k];
				}
				const float flame = 0.3f + 0.7f * second[2] * second[2];
				float *const texel = &layer[((size_t)sy * SMALL_WIDE + (size_t)sx) * 4];
				for (uint32_t k = 0; k < 3; k++) {
					float shade = sunlit[k] * sun_share + skylit[k] * sky_share + fire[k] * flame;
					shade += (air[k] - shade) * fog;
					texel[k] = texel[k] * (1.0f - alpha) + curve(shade) * alpha;
				}
				texel[3] = texel[3] * (1.0f - alpha) + alpha;
			}
		}
	}
	// The small picture laid over the screen: each of the screen's pixels takes it from where it stands in it, between
	// the small picture's pixels where it is between them.
	#pragma omp parallel for schedule(static)
	for (int32_t py = 0; py < HIGH; py++) {
		for (int32_t px = 0; px < WIDE; px++) {
			const int32_t sx = px / STEP, sy = py / STEP;
			const int32_t sx1 = sx + 1 < SMALL_WIDE ? sx + 1 : sx, sy1 = sy + 1 < SMALL_HIGH ? sy + 1 : sy;
			const float tx = (float)(px % STEP) / (float)STEP, ty = (float)(py % STEP) / (float)STEP;
			float over[4];
			for (uint32_t k = 0; k < 4; k++) {
				const float top = layer[((size_t)sy * SMALL_WIDE + (size_t)sx) * 4 + k] * (1.0f - tx) +
					layer[((size_t)sy * SMALL_WIDE + (size_t)sx1) * 4 + k] * tx;
				const float bottom = layer[((size_t)sy1 * SMALL_WIDE + (size_t)sx) * 4 + k] * (1.0f - tx) +
					layer[((size_t)sy1 * SMALL_WIDE + (size_t)sx1) * 4 + k] * tx;
				over[k] = top * (1.0f - ty) + bottom * ty;
			}
			if (over[3] <= 0.0f)
				continue;
			const size_t pixel = (size_t)py * WIDE + (size_t)px;
			for (uint32_t k = 0; k < 3; k++)
				colours[pixel * 3 + k] = uncurve(curve(colours[pixel * 3 + k]) * (1.0f - over[3]) + over[k]);
		}
	}
	free(layer);
	printf("bake: of smoke the picture has %u puffs of %u in the air, covering the screen %.2f times over between them\n",
		(unsigned)count, (unsigned)smoke_count(smoke), (double)cover);
}

static void shot(const char *folder, const char *name, Vec3 eye, Vec3 target, float (*height)(float x, float z),
	const Hurt *hurt, const Smoke *smoke)
{
	const Vec3 forward = vec3_normalize(vec3_sub(target, eye));
	const Mat4 look = mat4_look(eye, forward);
	const Mat4 perspective = mat4_perspective(FIELD, (float)WIDE / (float)HIGH, NEAR, 6000.0f);
	view_clip = mat4_multiply(&perspective, &look);
	view_eye = eye;
	const Vec3 right = vec3_normalize(vec3_cross(forward, vec3(0.0f, 1.0f, 0.0f)));
	const Vec3 up = vec3_cross(right, forward);
	const float tangent = tanf(FIELD * 0.5f);
	const Picture *const sky = &textures[pack->sky].picture;
	for (uint32_t py = 0; py < HIGH; py++) {
		for (uint32_t px = 0; px < WIDE; px++) {
			const float nx = (((float)px + 0.5f) / (float)WIDE * 2.0f - 1.0f) * tangent * (float)WIDE / (float)HIGH;
			const float ny = (1.0f - ((float)py + 0.5f) / (float)HIGH * 2.0f) * tangent;
			const Vec3 ray = vec3_normalize(vec3_add(forward, vec3_add(vec3_scale(right, nx), vec3_scale(up, ny))));
			// The sky's photograph, as src/shaders/sky.vert lays it: round from north turning east, down from straight up.
			float round = atan2f(ray.x, -ray.z) / (2.0f * PI);
			round -= floorf(round);
			const float rise = asinf(ray.y < -1.0f ? -1.0f : ray.y > 1.0f ? 1.0f : ray.y);
			float down = (1.0f - rise / (PI * 0.5f)) / (1.0f + pack->sky_under);
			down = down < 0.001f ? 0.001f : down > 0.999f ? 0.999f : down;
			float texel[4];
			picture_sample(sky, round, down, texel);
			const size_t pixel = (size_t)py * WIDE + px;
			for (uint32_t k = 0; k < 3; k++) {
				// What the screen's curve brings back to the photograph's own colour.
				const float shown = texel[k] > 0.97f ? 0.97f : texel[k];
				colours[pixel * 3 + k] = shown * shown / (0.9775f - 0.85f * shown * shown);
			}
			depths[pixel] = 0.0f;
		}
	}
	draw_land(height);
	showing = hurt;
	for (uint32_t o = 0; o < object_count; o++) {
		const PackObject *const object = &objects[o].record;
		if (object->flags & PACK_LOOSE)
			continue;
		draw_mesh(meshes[object->mesh], object->rows, object->tint);
	}
	showing = NULL;
	// A hurt building's wreckage, each shard in what broke's own material.
	for (uint32_t i = 0; hurt && i < hurt->shard_count; i++) {
		dressed = hurt->shards[i].material;
		draw_mesh(meshes[pack->shards[hurt->shards[i].shard]], hurt->shards[i].rows, hurt->shards[i].tint);
	}
	dressed = PACK_NONE;
	tank_pose(pack, vec3(pack->start[0], pack->start[1], pack->start[2]), pack->start_yaw, draw_tank_part);
	if (smoke)
		draw_smoke(smoke, eye, forward, right, up);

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
	// The air's colour as light: what the screen's curve brings back to the sky's at the horizon (src/scene.c).
	for (uint32_t k = 0; k < 3; k++) {
		const float shown = header->sky_horizon[k] < 0.05f ? 0.05f : header->sky_horizon[k] > 0.97f ? 0.97f : header->sky_horizon[k];
		haze[k] = shown * shown / (0.9775f - 0.85f * shown * shown);
	}
	// The grain and its smaller pictures, each half the one before.
	grains[0] = textures[header->ground_grain].picture;
	grain_count = 1;
	while (grain_count < 12 && grains[grain_count - 1].width > 1) {
		grains[grain_count] = picture_half(&grains[grain_count - 1], false);
		grain_count++;
	}
	// The cleaned photograph of the middle of the map, as it is.
	{
		Picture cleaned = picture_fit(&textures[header->ground_near].picture, 2048, false);
		char path[1024];
		snprintf(path, sizeof path, "%s/preview_ground.jpg", folder);
		picture_save(&cleaned, path);
		picture_free(&cleaned);
		printf("bake: drew %s\n", path);
	}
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
		{ "3_plan", { 30.0f, 700.0f, -15.0f }, { 30.0f, 0.0f, -20.0f } },
		{ "4_lot", { -90.0f, 1.8f, -40.0f }, { 55.0f, 14.0f, -30.0f } },
		{ "5_garage", { 40.0f, 1.8f, -150.0f }, { 118.0f, 8.0f, -225.0f } },
		{ "6_houses", { -150.0f, 14.0f, -180.0f }, { -82.0f, 3.0f, -277.0f } },
		{ "7_highway", { 41.0f, 1.8f, 245.0f }, { -162.0f, 3.0f, 24.0f } },
		{ "8_edge", { 300.0f, 1.8f, 0.0f }, { 420.0f, 2.0f, 10.0f } },
		{ "9_far", { -250.0f, 60.0f, 300.0f }, { 300.0f, 10.0f, -300.0f } },
	};
	for (uint32_t s = 0; s < sizeof shots / sizeof shots[0]; s++) {
		Vec3 eye = vec3(m + shots[s].eye[0], 0.0f, m + shots[s].eye[2]);
		const Vec3 ahead = vec3(cosf(header->start_yaw), 0.0f, sinf(header->start_yaw));
		if (s == 0)
			eye = vec3(header->start[0] - ahead.x * 11.0f - ahead.z * 3.5f, 0.0f, header->start[2] - ahead.z * 11.0f + ahead.x * 3.5f);
		eye.y = height(eye.x, eye.z) + shots[s].eye[1];
		Vec3 target = vec3(m + shots[s].target[0], height(m + shots[s].target[0], m + shots[s].target[2]) +
			shots[s].target[1], m + shots[s].target[2]);
		if (s == 0)
			target = vec3(header->start[0] + ahead.x * 60.0f, header->start[1] + 9.0f, header->start[2] + ahead.z * 60.0f);
		shot(folder, shots[s].name, eye, target, height, NULL, NULL);
	}
	// What the gun does, as the trial left it (tools/bake_trial.c).
	for (uint32_t h = 0; h < hurt_count; h++) {
		char name[32];
		snprintf(name, sizeof name, "hit_%u", (unsigned)(h + 1));
		shot(folder, name, hurts[h].eye, hurts[h].target, height, &hurts[h], NULL);
	}
	// The clouds smoke is drawn with (tools/bake_smoke.c), all sixteen, pale and lit from the upper right and a little
	// from the front, over a plain sky: what a single puff looks like.
	{
		const Picture *const lit = &textures[header->smoke_lit].picture;
		const Picture *const lit_too = &textures[header->smoke_lit_too].picture;
		Picture sheet = picture_new(1024, 1024);
		static const float behind[3] = { 0.23f, 0.36f, 0.58f };
		// How much of the sun comes from the right, the top and the front: a unit vector's parts, squared.
		static const float from[3] = { 0.40f, 0.40f, 0.20f };
		for (uint32_t y = 0; y < 1024; y++) {
			for (uint32_t x = 0; x < 1024; x++) {
				float first[4], second[4];
				picture_sample(lit, ((float)x + 0.5f) / 1024.0f, ((float)y + 0.5f) / 1024.0f, first);
				picture_sample(lit_too, ((float)x + 0.5f) / 1024.0f, ((float)y + 0.5f) / 1024.0f, second);
				const float sun_share = from[0] * first[0] * first[0] + from[1] * first[1] * first[1] + from[2] * second[2] * second[2];
				const float sky_share = 0.62f * first[1] * first[1] + 0.063f * (first[0] * first[0] + first[1] * first[1] +
					first[2] * first[2] + second[0] * second[0] + second[1] * second[1] + second[2] * second[2]);
				for (uint32_t k = 0; k < 3; k++) {
					const float shade = 0.72f * (SUNLIGHT[k] * sun_share + SKYLIGHT[k] * sky_share);
					const float shown = behind[k] + (curve(shade) - behind[k]) * first[3];
					sheet.rgba[((size_t)y * 1024 + x) * 4 + k] = (uint8_t)(fminf(fmaxf(shown, 0.0f), 1.0f) * 255.0f + 0.5f);
				}
				sheet.rgba[((size_t)y * 1024 + x) * 4 + 3] = 255;
			}
		}
		char path[1024];
		snprintf(path, sizeof path, "%s/preview_smoke_shapes.jpg", folder);
		picture_save(&sheet, path);
		picture_free(&sheet);
		printf("bake: drew %s\n", path);
	}
	// Smoke and dust (src/smoke.h), run by the console's own rules for as long as each picture says and drawn as the
	// console draws it. The tank's smoke shells from the start, seen from behind the tank and then from high to one
	// side, where most of the screen lies past the near radius; a shell's burst on the first building the trial hit,
	// a twentieth of a second on and again a second after that (smoke_5); and a fire before the next, half a minute on.
	{
		static Smoke smoke;
		smoke_height = height;
		const Vec3 start = vec3(header->start[0], header->start[1], header->start[2]);
		const Vec3 ahead = vec3(cosf(header->start_yaw), 0.0f, sinf(header->start_yaw));
		const Vec3 aside = vec3(-ahead.z, 0.0f, ahead.x);
		const Vec3 wind = vec3(1.3f, 0.0f, 1.0f);
		smoke_start(&smoke, wind, smoke_ground, NULL);
		smoke_screen(&smoke, start, header->start_yaw);
		for (uint32_t step = 0; step < 9 * 30; step++) {
			smoke_step(&smoke, 1.0f / 30.0f);
			smoke_shade(&smoke, sun, SMOKE_SHADE_PAIRS);
		}
		Vec3 eye = vec3_add(vec3_sub(start, vec3_scale(ahead, 11.0f)), vec3_scale(aside, 3.5f));
		eye.y = height(eye.x, eye.z) + 1.8f;
		shot(folder, "smoke_1", eye, vec3_add(start, vec3(ahead.x * 60.0f, 6.0f, ahead.z * 60.0f)), height, NULL, &smoke);
		eye = vec3_add(vec3_sub(start, vec3_scale(ahead, 70.0f)), vec3_scale(aside, 60.0f));
		eye.y = height(eye.x, eye.z) + 40.0f;
		shot(folder, "smoke_2", eye, vec3_add(start, vec3(ahead.x * 30.0f, 2.0f, ahead.z * 30.0f)), height, NULL, &smoke);
		if (hurt_count > 0) {
			static const float dust[3] = { 0.8f, 0.76f, 0.7f };
			Vec3 back = vec3_sub(hurts[0].eye, hurts[0].target);
			back.y = 0.0f;
			back = vec3_normalize(back);
			smoke_start(&smoke, wind, smoke_ground, NULL);
			smoke_burst(&smoke, vec3_add(hurts[0].target, vec3_scale(back, 0.3f)), back, dust);
			for (uint32_t step = 0; step < 3; step++) {
				smoke_step(&smoke, 1.0f / 60.0f);
				smoke_shade(&smoke, sun, SMOKE_SHADE_PAIRS);
			}
			shot(folder, "smoke_3", hurts[0].eye, hurts[0].target, height, &hurts[0], &smoke);
			for (uint32_t step = 0; step < 69; step++) {
				smoke_step(&smoke, 1.0f / 60.0f);
				smoke_shade(&smoke, sun, SMOKE_SHADE_PAIRS);
			}
			shot(folder, "smoke_5", hurts[0].eye, hurts[0].target, height, &hurts[0], &smoke);
			const uint32_t burnt = hurt_count > 1 ? 1 : 0;
			Vec3 foot = hurts[burnt].target;
			foot.y = height(foot.x, foot.z);
			Vec3 off = vec3_sub(hurts[burnt].eye, hurts[burnt].target);
			off.y = 0.0f;
			// The fire is before the face the trial hit, three metres out.
			smoke_start(&smoke, wind, smoke_ground, NULL);
			smoke_fire(&smoke, vec3_add(foot, vec3_scale(vec3_normalize(off), 3.0f)), 5.0f, 0.0f, 60.0f);
			for (uint32_t step = 0; step < 30 * 30; step++) {
				smoke_step(&smoke, 1.0f / 30.0f);
				smoke_shade(&smoke, sun, SMOKE_SHADE_PAIRS);
			}
			eye = vec3_add(hurts[burnt].target, vec3_scale(off, 2.6f));
			eye.y = height(eye.x, eye.z) + 5.0f;
			shot(folder, "smoke_4", eye, vec3_add(foot, vec3(0.0f, 9.0f, 0.0f)), height, &hurts[burnt], &smoke);
		}
	}
	for (uint32_t l = 1; l < grain_count; l++)
		picture_free(&grains[l]);
	free(colours);
	free(depths);
}

void preview_sheet(const char *folder)
{
	(void)folder;
}
