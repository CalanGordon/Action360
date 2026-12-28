// Meshes as the baker builds them: parts of one material each, faces laid with their pictures by where they are, the
// slabs and boxes and tubes everything made here is put together from, and the far forms, which meshoptimizer
// (github.com/zeux/meshoptimizer, MIT) works out.

#include "bake.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "meshoptimizer.h"

Mesh **meshes;
uint32_t mesh_count;
Object *objects;
uint32_t object_count;

static const uint8_t OPEN_MARKS[4] = { 255, 0, 0, 255 };
static const float PLAIN_TINT[3] = { 1.0f, 1.0f, 1.0f };

Mesh *mesh_new(const char *name)
{
	Mesh *const mesh = need(sizeof *mesh);
	snprintf(mesh->name, sizeof mesh->name, "%s", name);
	meshes = regrow(meshes, (mesh_count + 1) * sizeof meshes[0]);
	meshes[mesh_count++] = mesh;
	return mesh;
}

uint32_t mesh_index(const Mesh *mesh)
{
	for (uint32_t i = 0; i < mesh_count; i++)
		if (meshes[i] == mesh)
			return i;
	fail("a mesh isn't in the list: %s", mesh->name);
}

Part *mesh_part(Mesh *mesh, uint32_t material, const float tint[3])
{
	if (!tint)
		tint = PLAIN_TINT;
	if (material >= material_count)
		fail("%s asks for a material there isn't", mesh->name);
	for (uint32_t i = 0; i < mesh->part_count; i++) {
		Part *const part = &mesh->parts[i];
		if (part->material == material && part->inner == mesh_inner && part->tint[0] == tint[0] && part->tint[1] == tint[1] &&
			part->tint[2] == tint[2])
			return part;
	}
	mesh->parts = regrow(mesh->parts, (mesh->part_count + 1) * sizeof mesh->parts[0]);
	Part *const part = &mesh->parts[mesh->part_count++];
	memset(part, 0, sizeof *part);
	part->material = material;
	memcpy(part->tint, tint, sizeof part->tint);
	part->inner = mesh_inner;
	part->far_same = true;
	return part;
}

uint32_t part_vertex(Part *part, const Vertex *vertex)
{
	if (part->vertex_count == part->vertex_room) {
		part->vertex_room = part->vertex_room ? part->vertex_room * 2 : 256;
		part->vertices = regrow(part->vertices, part->vertex_room * sizeof part->vertices[0]);
	}
	part->vertices[part->vertex_count] = *vertex;
	return part->vertex_count++;
}

void part_triangle(Part *part, uint32_t a, uint32_t b, uint32_t c)
{
	if (part->index_count + 3 > part->index_room) {
		part->index_room = part->index_room ? part->index_room * 2 : 768;
		part->indices = regrow(part->indices, part->index_room * sizeof part->indices[0]);
		part->pieces = regrow(part->pieces, part->index_room / 3 * sizeof part->pieces[0]);
	}
	part->pieces[part->index_count / 3] = mesh_piece;
	part->indices[part->index_count++] = a;
	part->indices[part->index_count++] = b;
	part->indices[part->index_count++] = c;
}

// Pictures are laid from a place near the set, not from the world's corner, so their coordinates stay small.
Vec3 mesh_picture_origin = { 512.0f, 40.0f, 512.0f };

void part_face(Part *part, const Vec3 *corners, uint32_t count, const uint8_t marks[4])
{
	if (count < 3)
		return;
	if (!marks)
		marks = OPEN_MARKS;
	// Newell's normal, which a corner or two in a line don't upset.
	Vec3 normal = { 0, 0, 0 };
	for (uint32_t i = 0; i < count; i++) {
		const Vec3 a = corners[i];
		const Vec3 b = corners[(i + 1) % count];
		normal.x += (a.y - b.y) * (a.z + b.z);
		normal.y += (a.z - b.z) * (a.x + b.x);
		normal.z += (a.x - b.x) * (a.y + b.y);
	}
	if (vec3_length(normal) < 1e-12f)
		return;
	normal = vec3_normalize(normal);
	// The picture's across runs level along the face, and its up runs up the face: for a floor, across is x.
	const Vec3 tangent = fabsf(normal.y) > 0.99f ? vec3(1.0f, 0.0f, 0.0f) :
		vec3_normalize(vec3_cross(vec3(0.0f, 1.0f, 0.0f), normal));
	const Vec3 bitangent = vec3_cross(normal, tangent);
	const float metres = materials[part->material].record.metres;
	uint32_t first = 0;
	for (uint32_t i = 0; i < count; i++) {
		const Vec3 from = vec3_sub(corners[i], mesh_picture_origin);
		Vertex vertex = {
			.p = { corners[i].x, corners[i].y, corners[i].z },
			.n = { normal.x, normal.y, normal.z },
			.t = { tangent.x, tangent.y, tangent.z, 1.0f },
			.uv = { vec3_dot(from, tangent) / metres, -vec3_dot(from, bitangent) / metres },
		};
		memcpy(vertex.marks, marks, 4);
		const uint32_t index = part_vertex(part, &vertex);
		if (i == 0)
			first = index;
	}
	for (uint32_t i = 1; i + 1 < count; i++)
		part_triangle(part, first, first + i, first + i + 1);
}

void mesh_slab(Mesh *mesh, const Vec3 *corners, uint32_t count, float thickness, const Skin *skin,
	const uint8_t marks[4])
{
	enum { CORNERS_MAX = 16 };
	if (count < 3 || count > CORNERS_MAX)
		fail("%s: a slab of %u corners", mesh->name, (unsigned)count);
	const Vec3 normal = vec3_normalize(vec3_cross(vec3_sub(corners[1], corners[0]), vec3_sub(corners[2], corners[0])));
	Vec3 back[CORNERS_MAX];
	Vec3 reversed[CORNERS_MAX];
	for (uint32_t i = 0; i < count; i++)
		back[i] = vec3_sub(corners[i], vec3_scale(normal, thickness));
	for (uint32_t i = 0; i < count; i++)
		reversed[i] = back[count - 1 - i];
	part_face(mesh_part(mesh, skin->front, skin->front_tint), corners, count, marks);
	part_face(mesh_part(mesh, skin->back, skin->back_tint), reversed, count, marks);
	for (uint32_t i = 0; i < count; i++) {
		const uint32_t next = (i + 1) % count;
		const Vec3 edge[4] = { corners[i], back[i], back[next], corners[next] };
		part_face(mesh_part(mesh, skin->edge, skin->edge_tint), edge, 4, marks);
	}
}

static Vec3 turn(Vec3 own, float yaw)
{
	const float c = cosf(yaw);
	const float s = sinf(yaw);
	return vec3(own.x * c - own.z * s, own.y, own.x * s + own.z * c);
}

void mesh_box(Mesh *mesh, uint32_t material, const float tint[3], Vec3 origin, float yaw, Vec3 low, Vec3 high,
	const uint8_t marks[4])
{
	Vec3 c[8];
	for (uint32_t i = 0; i < 8; i++) {
		const Vec3 own = vec3(i & 1 ? high.x : low.x, i & 2 ? high.y : low.y, i & 4 ? high.z : low.z);
		c[i] = vec3_add(origin, turn(own, yaw));
	}
	// Each face counter-clockwise from outside: corner i has bit 0 for x, bit 1 for y, bit 2 for z.
	static const uint8_t FACES[6][4] = {
		{ 0, 2, 3, 1 }, // z low
		{ 4, 5, 7, 6 }, // z high
		{ 0, 4, 6, 2 }, // x low
		{ 1, 3, 7, 5 }, // x high
		{ 0, 1, 5, 4 }, // y low
		{ 2, 6, 7, 3 }, // y high
	};
	Part *const part = mesh_part(mesh, material, tint);
	for (uint32_t f = 0; f < 6; f++) {
		const Vec3 face[4] = { c[FACES[f][0]], c[FACES[f][1]], c[FACES[f][2]], c[FACES[f][3]] };
		part_face(part, face, 4, marks);
	}
}

void mesh_tube(Mesh *mesh, uint32_t material, const float tint[3], Vec3 a, Vec3 b, float radius_a, float radius_b,
	uint32_t sides, bool cap_a, bool cap_b)
{
	enum { SIDES_MAX = 48 };
	if (sides < 3 || sides > SIDES_MAX)
		fail("%s: a tube of %u sides", mesh->name, (unsigned)sides);
	Part *const part = mesh_part(mesh, material, tint);
	const float metres = materials[material].record.metres;
	const float length = vec3_length(vec3_sub(b, a));
	if (length < 1e-6f)
		return;
	const Vec3 along = vec3_scale(vec3_sub(b, a), 1.0f / length);
	const Vec3 helper = fabsf(along.y) < 0.9f ? vec3(0.0f, 1.0f, 0.0f) : vec3(1.0f, 0.0f, 0.0f);
	const Vec3 e1 = vec3_normalize(vec3_cross(helper, along));
	const Vec3 e2 = vec3_cross(along, e1);
	const float round = 6.2831853f * (radius_a > radius_b ? radius_a : radius_b);
	uint32_t first = 0;
	Vec3 ring_a[SIDES_MAX];
	Vec3 ring_b[SIDES_MAX];
	for (uint32_t i = 0; i <= sides; i++) {
		const float angle = 6.2831853f * (float)i / (float)sides;
		const Vec3 out = vec3_add(vec3_scale(e1, cosf(angle)), vec3_scale(e2, sinf(angle)));
		const Vec3 tangent = vec3_add(vec3_scale(e1, -sinf(angle)), vec3_scale(e2, cosf(angle)));
		const Vec3 at_a = vec3_add(a, vec3_scale(out, radius_a));
		const Vec3 at_b = vec3_add(b, vec3_scale(out, radius_b));
		if (i < sides) {
			ring_a[i] = at_a;
			ring_b[i] = at_b;
		}
		for (uint32_t end = 0; end < 2; end++) {
			const Vec3 at = end ? at_b : at_a;
			Vertex vertex = {
				.p = { at.x, at.y, at.z },
				.n = { out.x, out.y, out.z },
				.t = { tangent.x, tangent.y, tangent.z, 1.0f },
				.uv = { round * (float)i / (float)sides / metres, end ? -length / metres : 0.0f },
				.marks = { 255, 0, 0, 255 },
			};
			const uint32_t index = part_vertex(part, &vertex);
			if (i == 0 && end == 0)
				first = index;
		}
	}
	for (uint32_t i = 0; i < sides; i++) {
		const uint32_t a0 = first + i * 2;
		const uint32_t b0 = a0 + 1;
		const uint32_t a1 = a0 + 2;
		const uint32_t b1 = a0 + 3;
		part_triangle(part, a0, a1, b1);
		part_triangle(part, a0, b1, b0);
	}
	if (cap_b && radius_b > 0.0f)
		part_face(part, ring_b, sides, NULL);
	if (cap_a && radius_a > 0.0f) {
		Vec3 reversed[SIDES_MAX];
		for (uint32_t i = 0; i < sides; i++)
			reversed[i] = ring_a[sides - 1 - i];
		part_face(part, reversed, sides, NULL);
	}
}

void mesh_tangents(Mesh *mesh)
{
	for (uint32_t p = 0; p < mesh->part_count; p++) {
		Part *const part = &mesh->parts[p];
		Vec3 *const across = need(part->vertex_count * sizeof across[0]);
		Vec3 *const up = need(part->vertex_count * sizeof up[0]);
		for (uint32_t i = 0; i + 2 < part->index_count; i += 3) {
			const Vertex *const v0 = &part->vertices[part->indices[i]];
			const Vertex *const v1 = &part->vertices[part->indices[i + 1]];
			const Vertex *const v2 = &part->vertices[part->indices[i + 2]];
			const Vec3 e1 = vec3(v1->p[0] - v0->p[0], v1->p[1] - v0->p[1], v1->p[2] - v0->p[2]);
			const Vec3 e2 = vec3(v2->p[0] - v0->p[0], v2->p[1] - v0->p[1], v2->p[2] - v0->p[2]);
			const float du1 = v1->uv[0] - v0->uv[0];
			const float dv1 = v1->uv[1] - v0->uv[1];
			const float du2 = v2->uv[0] - v0->uv[0];
			const float dv2 = v2->uv[1] - v0->uv[1];
			const float area = du1 * dv2 - du2 * dv1;
			if (fabsf(area) < 1e-12f)
				continue;
			const float r = 1.0f / area;
			const Vec3 by_u = vec3_scale(vec3_sub(vec3_scale(e1, dv2), vec3_scale(e2, dv1)), r);
			// A picture's up is the way its v falls.
			const Vec3 by_v = vec3_scale(vec3_sub(vec3_scale(e1, du2), vec3_scale(e2, du1)), r);
			for (uint32_t k = 0; k < 3; k++) {
				across[part->indices[i + k]] = vec3_add(across[part->indices[i + k]], by_u);
				up[part->indices[i + k]] = vec3_add(up[part->indices[i + k]], by_v);
			}
		}
		for (uint32_t i = 0; i < part->vertex_count; i++) {
			Vertex *const vertex = &part->vertices[i];
			const Vec3 normal = vec3(vertex->n[0], vertex->n[1], vertex->n[2]);
			Vec3 tangent = vec3_sub(across[i], vec3_scale(normal, vec3_dot(normal, across[i])));
			if (vec3_length(tangent) < 1e-8f)
				tangent = vec3_cross(fabsf(normal.y) < 0.9f ? vec3(0.0f, 1.0f, 0.0f) : vec3(1.0f, 0.0f, 0.0f), normal);
			tangent = vec3_normalize(tangent);
			vertex->t[0] = tangent.x;
			vertex->t[1] = tangent.y;
			vertex->t[2] = tangent.z;
			vertex->t[3] = vec3_dot(vec3_cross(normal, tangent), up[i]) < 0.0f ? -1.0f : 1.0f;
		}
		free(across);
		free(up);
	}
}

void mesh_transform(Mesh *mesh, const float rows[3][4])
{
	for (uint32_t p = 0; p < mesh->part_count; p++) {
		Part *const part = &mesh->parts[p];
		for (uint32_t i = 0; i < part->vertex_count; i++) {
			Vertex *const vertex = &part->vertices[i];
			float place[3];
			float normal[3];
			float tangent[3];
			for (uint32_t r = 0; r < 3; r++) {
				place[r] = rows[r][0] * vertex->p[0] + rows[r][1] * vertex->p[1] + rows[r][2] * vertex->p[2] + rows[r][3];
				normal[r] = rows[r][0] * vertex->n[0] + rows[r][1] * vertex->n[1] + rows[r][2] * vertex->n[2];
				tangent[r] = rows[r][0] * vertex->t[0] + rows[r][1] * vertex->t[1] + rows[r][2] * vertex->t[2];
			}
			const Vec3 n = vec3_normalize(vec3(normal[0], normal[1], normal[2]));
			const Vec3 t = vec3_normalize(vec3(tangent[0], tangent[1], tangent[2]));
			memcpy(vertex->p, place, sizeof place);
			vertex->n[0] = n.x;
			vertex->n[1] = n.y;
			vertex->n[2] = n.z;
			vertex->t[0] = t.x;
			vertex->t[1] = t.y;
			vertex->t[2] = t.z;
		}
	}
}

uint32_t mesh_triangles(const Mesh *mesh)
{
	uint32_t count = 0;
	for (uint32_t p = 0; p < mesh->part_count; p++)
		count += mesh->parts[p].index_count / 3;
	return count;
}

// A form of a part brought down to about target indices: by collapsing edges while that keeps its shape, and, if that
// stops well short, by a coarser way that always gets there. Returns how many indices it came to.
static uint32_t simplify(const Part *part, const uint32_t *from, uint32_t from_count, uint32_t target, float error,
	bool prune,
	uint32_t *to)
{
	if (from_count <= target) {
		memcpy(to, from, from_count * sizeof to[0]);
		return from_count;
	}
	float reached = 0.0f;
	size_t count = meshopt_simplify(to, from, from_count, &part->vertices[0].p[0], part->vertex_count,
		sizeof part->vertices[0], target, error, prune ? meshopt_SimplifyPrune : 0, &reached);
	if (count > (size_t)target * 2 && target >= 36) {
		uint32_t *const coarse = need(from_count * sizeof coarse[0]);
		const size_t coarse_count = meshopt_simplifySloppy(coarse, from, from_count, &part->vertices[0].p[0],
			part->vertex_count, sizeof part->vertices[0], NULL, target, 0.5f, &reached);
		if (coarse_count >= 36 && coarse_count < count) {
			memcpy(to, coarse, coarse_count * sizeof to[0]);
			count = coarse_count;
		}
		free(coarse);
	}
	return (uint32_t)count;
}

void mesh_tidy(Mesh *mesh, float metres)
{
	for (uint32_t p = 0; p < mesh->part_count; p++) {
		Part *const part = &mesh->parts[p];
		if (part->index_count < 12)
			continue;
		uint32_t *const remap = need(part->vertex_count * sizeof remap[0]);
		const size_t unique = meshopt_generateVertexRemap(remap, part->indices, part->index_count, part->vertices,
			part->vertex_count, sizeof part->vertices[0]);
		Vertex *const joined = need(unique * sizeof joined[0]);
		meshopt_remapVertexBuffer(joined, part->vertices, part->vertex_count, sizeof part->vertices[0], remap);
		meshopt_remapIndexBuffer(part->indices, part->indices, part->index_count, remap);
		free(remap);
		free(part->vertices);
		part->vertices = joined;
		part->vertex_count = part->vertex_room = (uint32_t)unique;
		// The edge of a part stays as it is, so that it still meets the part beside it corner for corner.
		const float scale = meshopt_simplifyScale(&part->vertices[0].p[0], part->vertex_count, sizeof part->vertices[0]);
		uint32_t *const fewer = need(part->index_count * sizeof fewer[0]);
		const size_t count = meshopt_simplify(fewer, part->indices, part->index_count, &part->vertices[0].p[0],
			part->vertex_count, sizeof part->vertices[0], 0, scale > 0.0f ? metres / scale : 0.0f, meshopt_SimplifyLockBorder,
			NULL);
		if (count >= 3 && count < part->index_count) {
			memcpy(part->indices, fewer, count * sizeof fewer[0]);
			part->index_count = (uint32_t)count;
		}
		free(fewer);
	}
}

void mesh_finish(Mesh *mesh, uint32_t near_triangles, uint32_t far_triangles)
{
	const uint32_t whole = mesh_triangles(mesh);
	for (uint32_t p = 0; p < mesh->part_count; p++) {
		Part *const part = &mesh->parts[p];
		if (!part->index_count)
			continue;
		// Join the vertices that are the same in every number.
		uint32_t *const remap = need(part->vertex_count * sizeof remap[0]);
		const size_t unique = meshopt_generateVertexRemap(remap, part->indices, part->index_count, part->vertices,
			part->vertex_count, sizeof part->vertices[0]);
		Vertex *const joined = need(unique * sizeof joined[0]);
		meshopt_remapVertexBuffer(joined, part->vertices, part->vertex_count, sizeof part->vertices[0], remap);
		meshopt_remapIndexBuffer(part->indices, part->indices, part->index_count, remap);
		free(remap);
		free(part->vertices);
		part->vertices = joined;
		part->vertex_count = part->vertex_room = (uint32_t)unique;

		// Each part gets its share of the triangles the mesh may have.
		const float share = (float)(part->index_count / 3) / (float)(whole ? whole : 1);
		if (near_triangles && whole > near_triangles) {
			uint32_t target = (uint32_t)((float)near_triangles * share) * 3;
			target = target < 36 ? 36 : target;
			uint32_t *const fewer = need(part->index_count * sizeof fewer[0]);
			part->index_count = simplify(part, part->indices, part->index_count, target, 0.05f, false, fewer);
			free(part->indices);
			part->indices = fewer;
		}
		if (far_triangles && part->index_count / 3 > 12) {
			uint32_t target = (uint32_t)((float)far_triangles * share) * 3;
			target = target < 24 ? 24 : target;
			if (target < part->index_count) {
				part->far = need(part->index_count * sizeof part->far[0]);
				part->far_count = simplify(part, part->indices, part->index_count, target, 0.2f,
					!(materials[part->material].record.flags & PACK_CUT), part->far);
				part->far_same = false;
				if (part->far_count >= part->index_count) {
					free(part->far);
					part->far = NULL;
					part->far_count = 0;
					part->far_same = true;
				}
			}
		}

		// Keep only the vertices a form still uses, in the order the near form meets them.
		uint32_t *const kept = need(part->vertex_count * sizeof kept[0]);
		memset(kept, 0xFF, part->vertex_count * sizeof kept[0]);
		Vertex *const used = need(part->vertex_count * sizeof used[0]);
		uint32_t used_count = 0;
		meshopt_optimizeVertexCache(part->indices, part->indices, part->index_count, part->vertex_count);
		if (part->far)
			meshopt_optimizeVertexCache(part->far, part->far, part->far_count, part->vertex_count);
		for (uint32_t pass = 0; pass < 2; pass++) {
			uint32_t *const list = pass ? part->far : part->indices;
			const uint32_t list_count = pass ? part->far_count : part->index_count;
			for (uint32_t i = 0; list && i < list_count; i++) {
				if (kept[list[i]] == 0xFFFFFFFFu) {
					kept[list[i]] = used_count;
					used[used_count++] = part->vertices[list[i]];
				}
				list[i] = kept[list[i]];
			}
		}
		free(kept);
		free(part->vertices);
		part->vertices = used;
		part->vertex_count = part->vertex_room = used_count;
	}
	mesh_bounds(mesh);
}


uint32_t mesh_piece;
bool mesh_inner;

uint32_t mesh_piece_new(Mesh *mesh, uint32_t kind, Vec3 out)
{
	mesh->piece_info = regrow(mesh->piece_info, (mesh->piece_count + 1) * sizeof mesh->piece_info[0]);
	PieceInfo *const info = &mesh->piece_info[mesh->piece_count];
	memset(info, 0, sizeof *info);
	info->kind = kind;
	info->out[0] = out.x;
	info->out[1] = out.y;
	info->out[2] = out.z;
	return ++mesh->piece_count;
}

// A triangle on its way into the order of the pieces.
typedef struct {
	uint32_t piece;
	uint32_t order;
	uint32_t corners[3];
} Sorted;

static int by_piece(const void *a, const void *b)
{
	const Sorted *const ta = a, *const tb = b;
	// Triangles of no piece go last.
	const uint32_t ka = ta->piece ? ta->piece : 0xFFFFFFFFu, kb = tb->piece ? tb->piece : 0xFFFFFFFFu;
	if (ka != kb)
		return ka < kb ? -1 : 1;
	return ta->order < tb->order ? -1 : ta->order > tb->order;
}

static int by_run(const void *a, const void *b)
{
	const Run *const ra = a, *const rb = b;
	if (ra->piece != rb->piece)
		return ra->piece < rb->piece ? -1 : 1;
	return ra->part < rb->part ? -1 : ra->part > rb->part;
}

void mesh_finish_pieces(Mesh *mesh, uint32_t far_triangles)
{
	// Fewer than a draw holds, so that a part cut here is never cut again when the pack is written.
	enum { LIMIT = 60000 };
	const uint32_t kept_piece = mesh_piece;
	Part *made = NULL;
	uint32_t made_count = 0;
	for (uint32_t p = 0; p < mesh->part_count; p++) {
		Part *const part = &mesh->parts[p];
		if (!part->index_count) {
			free(part->vertices);
			free(part->indices);
			free(part->pieces);
			continue;
		}
		// Join the vertices that are the same in every number.
		uint32_t *const remap = need(part->vertex_count * sizeof remap[0]);
		const size_t unique = meshopt_generateVertexRemap(remap, part->indices, part->index_count, part->vertices,
			part->vertex_count, sizeof part->vertices[0]);
		Vertex *const joined = need(unique * sizeof joined[0]);
		meshopt_remapVertexBuffer(joined, part->vertices, part->vertex_count, sizeof part->vertices[0], remap);
		meshopt_remapIndexBuffer(part->indices, part->indices, part->index_count, remap);
		free(remap);
		free(part->vertices);
		part->vertices = joined;
		part->vertex_count = part->vertex_room = (uint32_t)unique;

		const uint32_t triangles = part->index_count / 3;
		Sorted *const sorted = need(triangles * sizeof sorted[0]);
		for (uint32_t t = 0; t < triangles; t++)
			sorted[t] = (Sorted){ part->pieces[t], t, { part->indices[t * 3], part->indices[t * 3 + 1], part->indices[t * 3 + 2] } };
		qsort(sorted, triangles, sizeof sorted[0], by_piece);
		// Which of the parts this one is cut into last took each vertex, and the vertex's number there.
		uint32_t *const taken = need(part->vertex_count * sizeof taken[0]);
		uint32_t *const number = need(part->vertex_count * sizeof number[0]);
		uint32_t cut = 0;
		for (uint32_t first = 0; first < triangles;) {
			cut++;
			Part out = { .material = part->material, .inner = part->inner, .far_same = true };
			memcpy(out.tint, part->tint, sizeof out.tint);
			uint32_t at = first;
			while (at < triangles) {
				uint32_t last = at;
				while (last < triangles && sorted[last].piece == sorted[at].piece)
					last++;
				// A run goes in whole: it may bring three new vertices a triangle, and one more triangle to even it.
				const uint32_t more = (last - at + 1) * 3;
				if (at > first && (out.index_count + more > LIMIT || out.vertex_count + more > LIMIT))
					break;
				const uint32_t run_first = out.index_count;
				mesh_piece = sorted[at].piece;
				for (uint32_t t = at; t < last; t++) {
					uint32_t corners[3];
					for (uint32_t k = 0; k < 3; k++) {
						const uint32_t v = sorted[t].corners[k];
						if (taken[v] != cut) {
							taken[v] = cut;
							number[v] = part_vertex(&out, &part->vertices[v]);
						}
						corners[k] = number[v];
					}
					part_triangle(&out, corners[0], corners[1], corners[2]);
				}
				if (sorted[at].piece) {
					// An even number of triangles is a whole number of 32-bit words of 16-bit indices: one more, of no
					// size, where it is odd.
					if ((last - at) % 2)
						part_triangle(&out, out.indices[run_first], out.indices[run_first], out.indices[run_first]);
					mesh->runs = regrow(mesh->runs, (mesh->run_count + 1) * sizeof mesh->runs[0]);
					mesh->runs[mesh->run_count++] =
						(Run){ .piece = sorted[at].piece, .part = made_count, .first = run_first, .count = out.index_count - run_first };
				}
				at = last;
			}
			first = at;
			made = regrow(made, (made_count + 1) * sizeof made[0]);
			made[made_count++] = out;
		}
		free(taken);
		free(number);
		free(sorted);
		free(part->vertices);
		free(part->indices);
		free(part->pieces);
	}
	mesh_piece = kept_piece;
	free(mesh->parts);
	mesh->parts = made;
	mesh->part_count = made_count;

	// The far form is of the outside alone, and of its real triangles.
	uint32_t whole = 0;
	for (uint32_t p = 0; p < mesh->part_count; p++) {
		const Part *const part = &mesh->parts[p];
		for (uint32_t i = 0; i + 2 < part->index_count && !part->inner; i += 3)
			whole += part->indices[i] != part->indices[i + 1];
	}
	for (uint32_t p = 0; p < mesh->part_count; p++) {
		Part *const part = &mesh->parts[p];
		if (part->inner) {
			part->far_same = false;
			continue;
		}
		uint32_t *const real = need((part->index_count + 3) * sizeof real[0]);
		uint32_t real_count = 0;
		for (uint32_t i = 0; i + 2 < part->index_count; i += 3) {
			if (part->indices[i] == part->indices[i + 1])
				continue;
			memcpy(real + real_count, part->indices + i, 3 * sizeof real[0]);
			real_count += 3;
		}
		const float share = (float)(real_count / 3) / (float)(whole ? whole : 1);
		uint32_t target = (uint32_t)((float)far_triangles * share) * 3;
		target = target < 24 ? 24 : target;
		if (far_triangles && real_count / 3 > 12 && target < real_count) {
			part->far = need(real_count * sizeof part->far[0]);
			part->far_count = simplify(part, real, real_count, target, 0.2f,
				!(materials[part->material].record.flags & PACK_CUT), part->far);
			part->far_same = false;
			if (part->far_count >= real_count) {
				free(part->far);
				part->far = NULL;
				part->far_count = 0;
				part->far_same = true;
			} else {
				meshopt_optimizeVertexCache(part->far, part->far, part->far_count, part->vertex_count);
			}
		}
		free(real);
	}

	// Each piece's box, and what the most of its outside is made of: its wreckage is that.
	float *const most = need((mesh->piece_count + 1) * sizeof most[0]);
	for (uint32_t i = 0; i < mesh->piece_count; i++) {
		PieceInfo *const info = &mesh->piece_info[i];
		for (uint32_t k = 0; k < 3; k++) {
			info->low[k] = 1e30f;
			info->high[k] = -1e30f;
		}
		info->tint[0] = info->tint[1] = info->tint[2] = 1.0f;
		most[i] = -1.0f;
	}
	for (uint32_t r = 0; r < mesh->run_count; r++) {
		const Run *const run = &mesh->runs[r];
		const Part *const part = &mesh->parts[run->part];
		PieceInfo *const info = &mesh->piece_info[run->piece - 1];
		float area = 0.0f;
		for (uint32_t i = run->first; i + 2 < run->first + run->count; i += 3) {
			const Vertex *const a = &part->vertices[part->indices[i]];
			const Vertex *const b = &part->vertices[part->indices[i + 1]];
			const Vertex *const c = &part->vertices[part->indices[i + 2]];
			if (a == b)
				continue;
			const Vertex *const corners[3] = { a, b, c };
			for (uint32_t n = 0; n < 3; n++)
				for (uint32_t k = 0; k < 3; k++) {
					info->low[k] = fminf(info->low[k], corners[n]->p[k]);
					info->high[k] = fmaxf(info->high[k], corners[n]->p[k]);
				}
			area += 0.5f * vec3_length(vec3_cross(vec3(b->p[0] - a->p[0], b->p[1] - a->p[1], b->p[2] - a->p[2]),
				vec3(c->p[0] - a->p[0], c->p[1] - a->p[1], c->p[2] - a->p[2])));
		}
		// The inside counts only where a piece has no outside, and glass never.
		if (part->inner || (materials[part->material].record.flags & PACK_GLASS))
			area *= 0.001f;
		if (area > most[run->piece - 1]) {
			most[run->piece - 1] = area;
			info->material = part->material;
			memcpy(info->tint, part->tint, sizeof info->tint);
		}
	}
	free(most);
	uint32_t empty = 0;
	for (uint32_t i = 0; i < mesh->piece_count; i++) {
		PieceInfo *const info = &mesh->piece_info[i];
		if (info->low[0] > info->high[0]) {
			memset(info->low, 0, sizeof info->low);
			memset(info->high, 0, sizeof info->high);
			empty++;
		}
	}
	if (empty)
		printf("bake: %s has %u pieces of %u with no triangles\n", mesh->name, (unsigned)empty, (unsigned)mesh->piece_count);
	qsort(mesh->runs, mesh->run_count, sizeof mesh->runs[0], by_run);

	// How far each slab lies from a wall that carries one, a slab at a time through the slabs beside it. One more than
	// that it may come to lie and still be held; a slab no wall leads to is held whatever.
	uint32_t *const reach = need((mesh->piece_count + 1) * sizeof reach[0]);
	uint32_t *const queue = need((mesh->piece_count + 1) * sizeof queue[0]);
	uint32_t queued = 0;
	memset(reach, 0xFF, (mesh->piece_count + 1) * sizeof reach[0]);
	for (uint32_t i = 0; i < mesh->piece_count; i++) {
		const PieceInfo *const info = &mesh->piece_info[i];
		const uint32_t slab = info->kind == PACK_WALL ? info->links[2] : 0;
		if (slab && mesh->piece_info[slab - 1].kind == PACK_SLAB && reach[slab] == 0xFFFFFFFFu) {
			reach[slab] = 0;
			queue[queued++] = slab;
		}
	}
	for (uint32_t q = 0; q < queued; q++) {
		const PieceInfo *const info = &mesh->piece_info[queue[q] - 1];
		for (uint32_t k = 0; k < 4; k++) {
			const uint32_t beside = info->links[k];
			if (beside && mesh->piece_info[beside - 1].kind == PACK_SLAB && reach[beside] == 0xFFFFFFFFu) {
				reach[beside] = reach[queue[q]] + 1;
				queue[queued++] = beside;
			}
		}
	}
	for (uint32_t i = 0; i < mesh->piece_count; i++)
		mesh->piece_info[i].limit = reach[i + 1] == 0xFFFFFFFFu ? PACK_NONE : reach[i + 1] + 1;
	free(queue);
	free(reach);
	mesh_bounds(mesh);
}

void mesh_piece_record(const Mesh *mesh, uint32_t piece, PackPiece *record)
{
	const PieceInfo *const info = &mesh->piece_info[piece];
	memset(record, 0, sizeof *record);
	record->kind = info->kind;
	record->material = info->material;
	memcpy(record->low, info->low, sizeof record->low);
	memcpy(record->high, info->high, sizeof record->high);
	memcpy(record->out, info->out, sizeof record->out);
	memcpy(record->tint, info->tint, sizeof record->tint);
	// A slab's is how far from a carrying wall it may lie; a wall's the piece it stands on.
	record->under = info->kind == PACK_SLAB ? info->limit : info->under ? info->under - 1 : PACK_NONE;
	for (uint32_t k = 0; k < 4; k++)
		record->links[k] = info->links[k] ? info->links[k] - 1 : PACK_NONE;
}

void mesh_bounds(Mesh *mesh)
{
	float low[3] = { 1e30f, 1e30f, 1e30f };
	float high[3] = { -1e30f, -1e30f, -1e30f };
	uint32_t any = 0;
	for (uint32_t p = 0; p < mesh->part_count; p++) {
		const Part *const part = &mesh->parts[p];
		for (uint32_t i = 0; i < part->vertex_count; i++) {
			for (uint32_t k = 0; k < 3; k++) {
				low[k] = fminf(low[k], part->vertices[i].p[k]);
				high[k] = fmaxf(high[k], part->vertices[i].p[k]);
			}
			any++;
		}
	}
	if (!any) {
		memset(low, 0, sizeof low);
		memset(high, 0, sizeof high);
	}
	float radius = 0.0f;
	for (uint32_t k = 0; k < 3; k++) {
		mesh->low[k] = low[k];
		mesh->high[k] = high[k];
		mesh->centre[k] = (low[k] + high[k]) * 0.5f;
	}
	for (uint32_t p = 0; p < mesh->part_count; p++) {
		const Part *const part = &mesh->parts[p];
		for (uint32_t i = 0; i < part->vertex_count; i++) {
			const Vec3 from = vec3(part->vertices[i].p[0] - mesh->centre[0], part->vertices[i].p[1] - mesh->centre[1],
				part->vertices[i].p[2] - mesh->centre[2]);
			radius = fmaxf(radius, vec3_length(from));
		}
	}
	mesh->radius = radius;
}

uint32_t object_place_tipped(const Mesh *mesh, Vec3 at, float yaw, float pitch, float roll, float scale,
	uint32_t flags, const float tint[3], float reach)
{
	if (!tint)
		tint = PLAIN_TINT;
	// Own axes to the world's: tipped about own x, rolled about own z, then turned about up.
	const float cy = cosf(yaw), sy = sinf(yaw);
	const float cp = cosf(pitch), sp = sinf(pitch);
	const float cr = cosf(roll), sr = sinf(roll);
	const float tip[3][3] = { { 1, 0, 0 }, { 0, cp, -sp }, { 0, sp, cp } };
	const float lean[3][3] = { { cr, -sr, 0 }, { sr, cr, 0 }, { 0, 0, 1 } };
	const float spin[3][3] = { { cy, 0, -sy }, { 0, 1, 0 }, { sy, 0, cy } };
	float first[3][3];
	float all[3][3];
	for (uint32_t r = 0; r < 3; r++)
		for (uint32_t c = 0; c < 3; c++)
			first[r][c] = lean[r][0] * tip[0][c] + lean[r][1] * tip[1][c] + lean[r][2] * tip[2][c];
	for (uint32_t r = 0; r < 3; r++)
		for (uint32_t c = 0; c < 3; c++)
			all[r][c] = spin[r][0] * first[0][c] + spin[r][1] * first[1][c] + spin[r][2] * first[2][c];
	Object object = { 0 };
	object.record.mesh = mesh_index(mesh);
	object.record.flags = flags;
	const float place[3] = { at.x, at.y, at.z };
	for (uint32_t r = 0; r < 3; r++) {
		for (uint32_t c = 0; c < 3; c++)
			object.record.rows[r][c] = all[r][c] * scale;
		object.record.rows[r][3] = place[r];
	}
	const Vec3 centre = object_point(&object.record, vec3(mesh->centre[0], mesh->centre[1], mesh->centre[2]));
	object.record.centre[0] = centre.x;
	object.record.centre[1] = centre.y;
	object.record.centre[2] = centre.z;
	object.record.radius = mesh->radius * scale;
	memcpy(object.record.tint, tint, sizeof object.record.tint);
	object.record.reach = reach;
	objects = regrow(objects, (object_count + 1) * sizeof objects[0]);
	objects[object_count] = object;
	return object_count++;
}

uint32_t object_place(const Mesh *mesh, Vec3 at, float yaw, float scale, uint32_t flags, const float tint[3],
	float reach)
{
	return object_place_tipped(mesh, at, yaw, 0.0f, 0.0f, scale, flags, tint, reach);
}

Vec3 object_point(const PackObject *object, Vec3 own)
{
	return vec3(object->rows[0][0] * own.x + object->rows[0][1] * own.y + object->rows[0][2] * own.z + object->rows[0][3],
		object->rows[1][0] * own.x + object->rows[1][1] * own.y + object->rows[1][2] * own.z + object->rows[1][3],
		object->rows[2][0] * own.x + object->rows[2][1] * own.y + object->rows[2][2] * own.z + object->rows[2][3]);
}
