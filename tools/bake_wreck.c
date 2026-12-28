// What a building leaves as it comes apart (src/wreck.h), and what the tank's gun throws at it.

#include "bake.h"

#include <stdio.h>
#include <string.h>

#define PI 3.14159265f

static const float PLAIN[3] = { 1.0f, 1.0f, 1.0f };
// A shell in flight is seen by its light.
static const float GLOW[3] = { 3.2f, 2.4f, 1.1f };

// Cuts off what of an outline lies past a line: the line stands reach from the middle, across the way (nx, nz).
// Returns how many corners are left.
static uint32_t cut(float (*points)[2], uint32_t count, float nx, float nz, float reach)
{
	float kept[16][2];
	uint32_t n = 0;
	for (uint32_t i = 0; i < count && n + 2 <= 16; i++) {
		const float *const a = points[i];
		const float *const b = points[(i + 1) % count];
		const float da = nx * a[0] + nz * a[1] - reach;
		const float db = nx * b[0] + nz * b[1] - reach;
		if (da <= 0.0f) {
			kept[n][0] = a[0];
			kept[n][1] = a[1];
			n++;
		}
		if ((da < 0.0f && db > 0.0f) || (da > 0.0f && db < 0.0f)) {
			const float t = da / (da - db);
			kept[n][0] = a[0] + (b[0] - a[0]) * t;
			kept[n][1] = a[1] + (b[1] - a[1]) * t;
			n++;
		}
	}
	memcpy(points, kept, n * sizeof kept[0]);
	return n;
}

// A shard: a flat piece of a wall or a slab, one unit across and one thick about its own middle. It is a square
// broken across: two or three of its corners are gone, each along its own line, so it keeps some of the straight
// edge it had and no two are alike. The game draws it at the size of what broke, wide along its x and z and thin
// along its y, and in what that was made of: so its picture is laid a whole picture a unit, whatever the material.
static Mesh *shard_build(uint32_t which)
{
	char name[32];
	snprintf(name, sizeof name, "shard_%u", (unsigned)which);
	Mesh *const mesh = mesh_new(name);
	uint32_t seed = 977u + which * 7919u;
	float points[16][2] = { { 0.5f, -0.5f }, { -0.5f, -0.5f }, { -0.5f, 0.5f }, { 0.5f, 0.5f } };
	uint32_t count = 4;
	const uint32_t cuts = 2 + which % 2;
	const float turn = random_unit(&seed);
	for (uint32_t c = 0; c < cuts; c++) {
		const float angle = ((float)c + turn + random_between(&seed, -0.3f, 0.3f)) / (float)cuts * 2.0f * PI;
		count = cut(points, count, cosf(angle), sinf(angle), random_between(&seed, 0.16f, 0.4f));
	}
	Vec3 corners[16];
	for (uint32_t i = 0; i < count; i++)
		corners[i] = vec3(points[i][0], 0.5f, points[i][1]);
	if (count < 3)
		fail("shard %u was cut to nothing", (unsigned)which);
	const uint32_t material = set_materials.concrete;
	const Skin skin = { material, material, material, PLAIN, PLAIN, PLAIN };
	mesh_slab(mesh, corners, count, 1.0f, &skin, NULL);
	const float metres = materials[material].record.metres;
	for (uint32_t p = 0; p < mesh->part_count; p++) {
		Part *const part = &mesh->parts[p];
		for (uint32_t v = 0; v < part->vertex_count; v++) {
			part->vertices[v].uv[0] *= metres;
			part->vertices[v].uv[1] *= metres;
		}
	}
	mesh_finish(mesh, 0, 0);
	return mesh;
}

void wreck_build(PackHeader *header)
{
	const Vec3 kept = mesh_picture_origin;
	mesh_picture_origin = vec3(0.0f, 0.0f, 0.0f);
	for (uint32_t i = 0; i < PACK_SHARDS; i++)
		header->shards[i] = mesh_index(shard_build(i));
	// The shell: along its own x, its nose at the origin and its light trailing behind.
	Mesh *const shell = mesh_new("shell");
	mesh_tube(shell, set_materials.armour, GLOW, vec3(-2.2f, 0.0f, 0.0f), vec3(0.0f, 0.0f, 0.0f), 0.03f, 0.09f, 6, true, true);
	mesh_finish(shell, 0, 0);
	header->shell = mesh_index(shell);
	mesh_picture_origin = kept;
}
