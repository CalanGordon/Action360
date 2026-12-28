// The set's light, worked out once on the build's machine: how much of the sky each vertex sees, by rays cast at
// everything that stands still, and the sun's view of it all, a picture of depths the console's shaders read shadows
// from.

#include "bake.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
	float low[3];
	float high[3];
	// A leaf holds count triangles from first; else its two children are first and first + 1.
	uint32_t first;
	uint32_t count;
} Node;

typedef struct {
	// Three corners each.
	float (*triangles)[9];
	uint32_t triangle_count;
	Node *nodes;
	uint32_t node_count;
} Tree;

enum { LEAF_TRIANGLES = 4, SKY_RAYS = 32 };

static Tree world;
// Whether each of the world's triangles casts a shadow, in the order they were gathered, and the triangles so.
static float (*gathered)[9];
static uint8_t *gathered_casts;
static uint32_t gathered_count;

static void bounds_of(const Tree *tree, uint32_t first, uint32_t count, float low[3], float high[3])
{
	for (uint32_t k = 0; k < 3; k++) {
		low[k] = 1e30f;
		high[k] = -1e30f;
	}
	for (uint32_t i = first; i < first + count; i++)
		for (uint32_t c = 0; c < 9; c++) {
			low[c % 3] = fminf(low[c % 3], tree->triangles[i][c]);
			high[c % 3] = fmaxf(high[c % 3], tree->triangles[i][c]);
		}
}

static uint32_t split_axis;

static int by_middle(const void *a, const void *b)
{
	const float *const ta = a;
	const float *const tb = b;
	const float ma = ta[split_axis] + ta[3 + split_axis] + ta[6 + split_axis];
	const float mb = tb[split_axis] + tb[3 + split_axis] + tb[6 + split_axis];
	return (ma > mb) - (ma < mb);
}

static void build_node(Tree *tree, uint32_t node_index, uint32_t first, uint32_t count)
{
	Node *node = &tree->nodes[node_index];
	bounds_of(tree, first, count, node->low, node->high);
	if (count <= LEAF_TRIANGLES) {
		node->first = first;
		node->count = count;
		return;
	}
	uint32_t axis = 0;
	for (uint32_t k = 1; k < 3; k++)
		if (node->high[k] - node->low[k] > node->high[axis] - node->low[axis])
			axis = k;
	split_axis = axis;
	qsort(tree->triangles + first, count, sizeof tree->triangles[0], by_middle);
	const uint32_t half = count / 2;
	const uint32_t children = tree->node_count;
	tree->node_count += 2;
	node->first = children;
	node->count = 0;
	build_node(tree, children, first, half);
	build_node(tree, children + 1, first + half, count - half);
}

static void tree_build(Tree *tree, float (*triangles)[9], uint32_t count)
{
	tree->triangles = triangles;
	tree->triangle_count = count;
	tree->nodes = need(((size_t)count * 2 + 2) * sizeof tree->nodes[0]);
	tree->node_count = 1;
	if (count)
		build_node(tree, 0, 0, count);
	else
		tree->nodes[0].count = 0;
}

static bool box_hit(const Node *node, const float from[3], const float inverse[3], float reach)
{
	float near = 0.0f;
	float far = reach;
	for (uint32_t k = 0; k < 3; k++) {
		float t0 = (node->low[k] - from[k]) * inverse[k];
		float t1 = (node->high[k] - from[k]) * inverse[k];
		if (t0 > t1) {
			const float kept = t0;
			t0 = t1;
			t1 = kept;
		}
		near = t0 > near ? t0 : near;
		far = t1 < far ? t1 : far;
		if (near > far)
			return false;
	}
	return true;
}

static bool triangle_hit(const float t[9], Vec3 from, Vec3 direction, float reach)
{
	const Vec3 a = vec3(t[0], t[1], t[2]);
	const Vec3 e1 = vec3(t[3] - t[0], t[4] - t[1], t[5] - t[2]);
	const Vec3 e2 = vec3(t[6] - t[0], t[7] - t[1], t[8] - t[2]);
	const Vec3 p = vec3_cross(direction, e2);
	const float det = vec3_dot(e1, p);
	if (fabsf(det) < 1e-12f)
		return false;
	const float inverse = 1.0f / det;
	const Vec3 s = vec3_sub(from, a);
	const float u = vec3_dot(s, p) * inverse;
	if (u < 0.0f || u > 1.0f)
		return false;
	const Vec3 q = vec3_cross(s, e1);
	const float v = vec3_dot(direction, q) * inverse;
	if (v < 0.0f || u + v > 1.0f)
		return false;
	const float distance = vec3_dot(e2, q) * inverse;
	return distance > 1e-4f && distance < reach;
}

static bool tree_blocked(const Tree *tree, Vec3 from, Vec3 direction, float reach)
{
	if (!tree->triangle_count)
		return false;
	const float origin[3] = { from.x, from.y, from.z };
	const float inverse[3] = {
		1.0f / (fabsf(direction.x) > 1e-9f ? direction.x : 1e-9f),
		1.0f / (fabsf(direction.y) > 1e-9f ? direction.y : 1e-9f),
		1.0f / (fabsf(direction.z) > 1e-9f ? direction.z : 1e-9f),
	};
	uint32_t stack[64];
	uint32_t depth = 0;
	stack[depth++] = 0;
	while (depth) {
		const Node *const node = &tree->nodes[stack[--depth]];
		if (!box_hit(node, origin, inverse, reach))
			continue;
		if (node->count) {
			for (uint32_t i = node->first; i < node->first + node->count; i++)
				if (triangle_hit(tree->triangles[i], from, direction, reach))
					return true;
		} else if (depth + 2 <= 64) {
			stack[depth++] = node->first;
			stack[depth++] = node->first + 1;
		}
	}
	return false;
}

void light_gather(void)
{
	uint32_t count = 0;
	for (uint32_t o = 0; o < object_count; o++) {
		if (objects[o].record.flags & (PACK_LOOSE | PACK_DETAIL))
			continue;
		count += mesh_triangles(meshes[objects[o].record.mesh]);
	}
	gathered = need((size_t)(count ? count : 1) * sizeof gathered[0]);
	gathered_casts = need(count ? count : 1);
	gathered_count = 0;
	for (uint32_t o = 0; o < object_count; o++) {
		const PackObject *const object = &objects[o].record;
		if (object->flags & (PACK_LOOSE | PACK_DETAIL))
			continue;
		const Mesh *const mesh = meshes[object->mesh];
		for (uint32_t p = 0; p < mesh->part_count; p++) {
			const Part *const part = &mesh->parts[p];
			for (uint32_t i = 0; i + 2 < part->index_count; i += 3) {
				for (uint32_t k = 0; k < 3; k++) {
					const Vertex *const vertex = &part->vertices[part->indices[i + k]];
					const Vec3 at = object_point(object, vec3(vertex->p[0], vertex->p[1], vertex->p[2]));
					gathered[gathered_count][k * 3] = at.x;
					gathered[gathered_count][k * 3 + 1] = at.y;
					gathered[gathered_count][k * 3 + 2] = at.z;
				}
				gathered_casts[gathered_count] = !mesh->flat;
				gathered_count++;
			}
		}
	}
	float (*const sorted)[9] = need((size_t)(gathered_count ? gathered_count : 1) * sizeof sorted[0]);
	memcpy(sorted, gathered, (size_t)gathered_count * sizeof sorted[0]);
	tree_build(&world, sorted, gathered_count);
	printf("bake: %u triangles stand still to cast shadows and shade\n", (unsigned)gathered_count);
}

bool light_blocked(Vec3 from, Vec3 direction, float reach)
{
	return tree_blocked(&world, from, direction, reach);
}

// The share of the sky a place with this normal sees: rays spread over the half of the sky it faces, more of them
// near its normal, as light falls on a face. ground adds a flat ground at height 0, for a thing shaded by itself.
static float sky_seen(const Tree *tree, Vec3 at, Vec3 normal, float reach, bool ground)
{
	const Vec3 helper = fabsf(normal.y) < 0.9f ? vec3(0.0f, 1.0f, 0.0f) : vec3(1.0f, 0.0f, 0.0f);
	const Vec3 e1 = vec3_normalize(vec3_cross(helper, normal));
	const Vec3 e2 = vec3_cross(normal, e1);
	const Vec3 from = vec3_add(at, vec3_scale(normal, 0.03f));
	uint32_t open = 0;
	for (uint32_t k = 0; k < SKY_RAYS; k++) {
		// A spiral over the disc, lifted onto the half ball.
		const float u = ((float)k + 0.5f) / (float)SKY_RAYS;
		const float angle = 2.3999632f * (float)k;
		const float r = sqrtf(u);
		const Vec3 direction = vec3_add(vec3_add(vec3_scale(e1, r * cosf(angle)), vec3_scale(e2, r * sinf(angle))),
			vec3_scale(normal, sqrtf(1.0f - u)));
		bool blocked = tree_blocked(tree, from, direction, reach);
		if (!blocked && ground && direction.y < -1e-4f && from.y > 0.0f)
			blocked = -from.y / direction.y < reach;
		open += !blocked;
	}
	return (float)open / (float)SKY_RAYS;
}

void light_shade(void)
{
	for (uint32_t m = 0; m < mesh_count; m++) {
		Mesh *const mesh = meshes[m];
		Tree own = { 0 };
		float (*own_triangles)[9] = NULL;
		const Tree *tree = &world;
		float reach = 4.0f;
		if (!mesh->placed) {
			// A thing placed many times is shaded by itself, standing on flat ground.
			const uint32_t count = mesh_triangles(mesh);
			own_triangles = need((size_t)(count ? count : 1) * sizeof own_triangles[0]);
			uint32_t at = 0;
			for (uint32_t p = 0; p < mesh->part_count; p++) {
				const Part *const part = &mesh->parts[p];
				for (uint32_t i = 0; i + 2 < part->index_count; i += 3, at++)
					for (uint32_t k = 0; k < 3; k++)
						memcpy(&own_triangles[at][k * 3], part->vertices[part->indices[i + k]].p, 3 * sizeof(float));
			}
			tree_build(&own, own_triangles, count);
			tree = &own;
			reach = fmaxf(0.3f, mesh->radius * 1.5f);
		}
		for (uint32_t p = 0; p < mesh->part_count; p++) {
			Part *const part = &mesh->parts[p];
			const bool leaves = (materials[part->material].record.flags & PACK_TWO_SIDED) != 0;
#pragma omp parallel for schedule(dynamic, 256)
			for (uint32_t i = 0; i < part->vertex_count; i++) {
				Vertex *const vertex = &part->vertices[i];
				const Vec3 at = vec3(vertex->p[0], vertex->p[1], vertex->p[2]);
				const Vec3 normal = vec3(vertex->n[0], vertex->n[1], vertex->n[2]);
				float seen = sky_seen(tree, at, normal, reach, !mesh->placed);
				if (leaves) {
					// A leaf is lit from both sides.
					const float other = sky_seen(tree, at, vec3_scale(normal, -1.0f), reach, !mesh->placed);
					seen = fmaxf(seen, other);
				}
				// The inside of a building is lit by what comes in at its windows, which no ray here finds.
				if (part->inner)
					seen = fmaxf(seen, 0.3f);
				vertex->marks[MARK_SKY] = (uint8_t)(255.0f * powf(seen, 0.8f) + 0.5f);
			}
		}
		if (!mesh->placed) {
			free(own.nodes);
			free(own_triangles);
		}
	}
}

float light_cover_low[3];
float light_cover_high[3];

uint16_t *light_shadow(PackHeader *header, Vec3 sun, uint32_t width, uint32_t height)
{
	const Vec3 across = vec3_normalize(vec3_cross(vec3(0.0f, 1.0f, 0.0f), sun));
	const Vec3 up = vec3_cross(sun, across);
	// The picture covers what casts a shadow inside the box it was given, and the ground there, low and high.
	float low[3] = { 1e30f, 1e30f, 1e30f };
	float high[3] = { -1e30f, -1e30f, -1e30f };
	const float reach_x = (light_cover_high[0] - light_cover_low[0]) * 0.5f;
	const float reach_z = (light_cover_high[2] - light_cover_low[2]) * 0.5f;
	const float cx = (light_cover_high[0] + light_cover_low[0]) * 0.5f;
	const float cz = (light_cover_high[2] + light_cover_low[2]) * 0.5f;
	for (uint32_t i = 0; i < gathered_count + 1; i++) {
		float corners[9];
		if (i < gathered_count) {
			if (!gathered_casts[i])
				continue;
			memcpy(corners, gathered[i], sizeof corners);
		} else {
			// The ground's own corners: two triangles' worth, as three of the four and the fourth thrice.
			const float ground[9] = { cx - reach_x, light_cover_low[1], cz - reach_z, cx + reach_x, light_cover_low[1], cz - reach_z,
				cx + reach_x, light_cover_low[1], cz + reach_z };
			memcpy(corners, ground, sizeof corners);
		}
		bool inside = true;
		for (uint32_t k = 0; k < 3; k++)
			inside = inside && fabsf(corners[k * 3] - cx) <= reach_x && fabsf(corners[k * 3 + 2] - cz) <= reach_z;
		if (!inside)
			continue;
		for (uint32_t k = 0; k < 3; k++) {
			const Vec3 at = vec3(corners[k * 3], corners[k * 3 + 1], corners[k * 3 + 2]);
			const float in_light[3] = { vec3_dot(at, across), vec3_dot(at, up), vec3_dot(at, sun) };
			for (uint32_t c = 0; c < 3; c++) {
				low[c] = fminf(low[c], in_light[c]);
				high[c] = fmaxf(high[c], in_light[c]);
			}
		}
	}
	for (uint32_t k = 0; k < 4; k++) {
		const Vec3 at = vec3(k % 2 ? cx + reach_x : cx - reach_x, light_cover_high[1], k / 2 ? cz + reach_z : cz - reach_z);
		const float in_light[3] = { vec3_dot(at, across), vec3_dot(at, up), vec3_dot(at, sun) };
		for (uint32_t c = 0; c < 3; c++) {
			low[c] = fminf(low[c], in_light[c]);
			high[c] = fmaxf(high[c], in_light[c]);
		}
	}
	const Vec3 fourth = vec3(cx - reach_x, light_cover_low[1], cz + reach_z);
	const float fourth_in_light[3] = { vec3_dot(fourth, across), vec3_dot(fourth, up), vec3_dot(fourth, sun) };
	for (uint32_t c = 0; c < 3; c++) {
		low[c] = fminf(low[c], fourth_in_light[c]);
		high[c] = fmaxf(high[c], fourth_in_light[c]);
		// A margin, so the picture's edge is always open sky.
		const float margin = (high[c] - low[c]) * 0.02f + 0.5f;
		low[c] -= margin;
		high[c] += margin;
	}
	const float range[3] = { high[0] - low[0], high[1] - low[1], high[2] - low[2] };
	const float axes[3][3] = { { across.x, across.y, across.z }, { up.x, up.y, up.z }, { sun.x, sun.y, sun.z } };
	for (uint32_t k = 0; k < 3; k++) {
		// Across from the left; down from the top; depth from the sun's side.
		header->shadow_rows[0][k] = axes[0][k] / range[0];
		header->shadow_rows[1][k] = -axes[1][k] / range[1];
		header->shadow_rows[2][k] = -axes[2][k] / range[2];
	}
	header->shadow_rows[0][3] = -low[0] / range[0];
	header->shadow_rows[1][3] = high[1] / range[1];
	header->shadow_rows[2][3] = high[2] / range[2];
	header->shadow_width = width;
	header->shadow_height = height;
	header->shadow_bias = 0.10f / range[2];
	header->shadow_lift = 0.07f;
	printf("bake: the sun's picture is %ux%u over %.0f by %.0f m, %.0f m deep: a texel %.2f by %.2f m\n",
		(unsigned)width, (unsigned)height, range[0], range[1], range[2], range[0] / (float)width,
		range[1] / (float)height);

	float *const depths = need((size_t)width * height * sizeof depths[0]);
	for (size_t i = 0; i < (size_t)width * height; i++)
		depths[i] = 1.0f;
	for (uint32_t i = 0; i < gathered_count; i++) {
		if (!gathered_casts[i])
			continue;
		float x[3], y[3], d[3];
		for (uint32_t k = 0; k < 3; k++) {
			const float *const p = &gathered[i][k * 3];
			x[k] = (header->shadow_rows[0][0] * p[0] + header->shadow_rows[0][1] * p[1] +
				header->shadow_rows[0][2] * p[2] + header->shadow_rows[0][3]) * (float)width;
			y[k] = (header->shadow_rows[1][0] * p[0] + header->shadow_rows[1][1] * p[1] +
				header->shadow_rows[1][2] * p[2] + header->shadow_rows[1][3]) * (float)height;
			d[k] = header->shadow_rows[2][0] * p[0] + header->shadow_rows[2][1] * p[1] +
				header->shadow_rows[2][2] * p[2] + header->shadow_rows[2][3];
		}
		const float area = (x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0]);
		if (fabsf(area) < 1e-9f)
			continue;
		const float min_x = fminf(x[0], fminf(x[1], x[2]));
		const float max_x = fmaxf(x[0], fmaxf(x[1], x[2]));
		const float min_y = fminf(y[0], fminf(y[1], y[2]));
		const float max_y = fmaxf(y[0], fmaxf(y[1], y[2]));
		if (max_x < 0.0f || max_y < 0.0f || min_x >= (float)width || min_y >= (float)height)
			continue;
		const int32_t x0 = (int32_t)fmaxf(floorf(min_x), 0.0f);
		const int32_t x1 = (int32_t)fminf(ceilf(max_x), (float)width - 1.0f);
		const int32_t y0 = (int32_t)fmaxf(floorf(min_y), 0.0f);
		const int32_t y1 = (int32_t)fminf(ceilf(max_y), (float)height - 1.0f);
		for (int32_t py = y0; py <= y1; py++) {
			for (int32_t px = x0; px <= x1; px++) {
				const float sx = (float)px + 0.5f;
				const float sy = (float)py + 0.5f;
				float w0 = ((x[1] - sx) * (y[2] - sy) - (x[2] - sx) * (y[1] - sy)) / area;
				float w1 = ((x[2] - sx) * (y[0] - sy) - (x[0] - sx) * (y[2] - sy)) / area;
				float w2 = 1.0f - w0 - w1;
				// A texel the triangle only grazes still takes its depth, so thin things cast too.
				const float slack = -0.35f;
				if (w0 < slack || w1 < slack || w2 < slack)
					continue;
				w0 = fminf(fmaxf(w0, 0.0f), 1.0f);
				w1 = fminf(fmaxf(w1, 0.0f), 1.0f);
				w2 = fminf(fmaxf(w2, 0.0f), 1.0f);
				const float depth = (w0 * d[0] + w1 * d[1] + w2 * d[2]) / (w0 + w1 + w2);
				float *const at = &depths[(size_t)py * width + (size_t)px];
				if (depth < *at)
					*at = depth;
			}
		}
	}
	uint16_t *const shadow = need((size_t)width * height * sizeof shadow[0]);
	for (size_t i = 0; i < (size_t)width * height; i++) {
		const float depth = fminf(fmaxf(depths[i], 0.0f), 1.0f);
		shadow[i] = (uint16_t)(depth * 65535.0f + 0.5f);
	}
	// The outermost texels are open sky whatever was drawn there, as places past the picture read them.
	for (uint32_t px = 0; px < width; px++)
		shadow[px] = shadow[(size_t)(height - 1) * width + px] = 65535;
	for (uint32_t py = 0; py < height; py++)
		shadow[(size_t)py * width] = shadow[(size_t)py * width + width - 1] = 65535;
	free(depths);
	return shadow;
}

float light_sun(const PackHeader *header, const uint16_t *shadow, Vec3 at)
{
	const float u = header->shadow_rows[0][0] * at.x + header->shadow_rows[0][1] * at.y +
		header->shadow_rows[0][2] * at.z + header->shadow_rows[0][3];
	const float v = header->shadow_rows[1][0] * at.x + header->shadow_rows[1][1] * at.y +
		header->shadow_rows[1][2] * at.z + header->shadow_rows[1][3];
	const float depth = header->shadow_rows[2][0] * at.x + header->shadow_rows[2][1] * at.y +
		header->shadow_rows[2][2] * at.z + header->shadow_rows[2][3];
	const float x = u * (float)header->shadow_width - 0.5f;
	const float y = v * (float)header->shadow_height - 0.5f;
	const float fx = floorf(x);
	const float fy = floorf(y);
	float lit[4];
	for (uint32_t k = 0; k < 4; k++) {
		int32_t px = (int32_t)fx + (int32_t)(k & 1);
		int32_t py = (int32_t)fy + (int32_t)(k >> 1);
		px = px < 0 ? 0 : px >= (int32_t)header->shadow_width ? (int32_t)header->shadow_width - 1 : px;
		py = py < 0 ? 0 : py >= (int32_t)header->shadow_height ? (int32_t)header->shadow_height - 1 : py;
		const float first = (float)shadow[(size_t)py * header->shadow_width + (size_t)px] / 65535.0f;
		lit[k] = depth - header->shadow_bias <= first ? 1.0f : 0.0f;
	}
	const float tx = x - fx;
	const float ty = y - fy;
	return (lit[0] + (lit[1] - lit[0]) * tx) + ((lit[2] + (lit[3] - lit[2]) * tx) - (lit[0] + (lit[1] - lit[0]) * tx)) * ty;
}
