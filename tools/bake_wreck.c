// What a building leaves as it comes apart (src/wreck.h), and what the tank's gun throws at it.

#include "bake.h"

#include <stdio.h>

#define PI 3.14159265f

static const float PLAIN[3] = { 1.0f, 1.0f, 1.0f };
// A shell in flight is seen by its light.
static const float GLOW[3] = { 3.2f, 2.4f, 1.1f };

// A shard: a flat piece of a wall or a slab with a broken edge, one unit across and one thick about its own middle.
// The game draws it at the size of what broke, wide along its x and z and thin along its y, and in what that was
// made of: so its picture is laid a whole picture a unit, whatever the material.
static Mesh *shard_build(uint32_t which)
{
	char name[32];
	snprintf(name, sizeof name, "shard_%u", (unsigned)which);
	Mesh *const mesh = mesh_new(name);
	uint32_t seed = 977u + which * 7919u;
	// Corners round the middle, each its own way out, so that no two edges are alike; none so far in that the
	// outline has a hollow.
	const uint32_t count = 5 + which % 3;
	Vec3 corners[8];
	const float turn = random_unit(&seed);
	for (uint32_t i = 0; i < count; i++) {
		const float angle = ((float)i + turn + random_between(&seed, -0.2f, 0.2f)) / (float)count * 2.0f * PI;
		const float out = random_between(&seed, 0.41f, 0.5f);
		corners[i] = vec3(cosf(angle) * out, 0.5f, -sinf(angle) * out);
	}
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
