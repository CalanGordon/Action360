// Reads the models the build fetched from Poly Haven: each a glTF file, its numbers in a .bin beside it and its
// pictures in textures/. Only what those files hold is read: triangles with places, normals and one set of picture
// coordinates, a colour picture and a normals picture a material.

#include "bake.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "json.h"

typedef struct {
	Json *at;
	size_t count;
} List;

typedef struct {
	const uint8_t *at;
	uint32_t count;
	size_t stride;
	uint32_t kind;
} Access;

enum { PATH_BYTES = 1024, PIECES_MAX = 64 };

static const char *model_name;
static char model_folder[PATH_BYTES];
static const uint8_t *buffer;
static size_t buffer_bytes;
static List nodes, mesh_list, material_list, accessors, views, texture_list, images;
// Each of the file's materials as one of the pack's, PACK_NONE until something is drawn with it.
static uint32_t *material_made;
static uint32_t picture_side;
static uint32_t normals_longest;
static float model_shine;

static List list_of(Json parent, const char *name)
{
	List list = { NULL, 0 };
	Json array;
	if (!json_member(parent, name, &array))
		return list;
	list.count = json_count(array);
	list.at = need((list.count ? list.count : 1) * sizeof list.at[0]);
	Json element;
	size_t i = 0;
	for (bool more = json_first(array, &element); more && i < list.count; more = json_next(&element))
		list.at[i++] = element;
	return list;
}

static Json item(List list, double index, const char *what)
{
	if (index < 0.0 || index >= (double)list.count)
		fail("%s names %s it hasn't", model_name, what);
	return list.at[(size_t)index];
}

static bool number_of(Json object, const char *name, double *number)
{
	Json value;
	return json_member(object, name, &value) && json_number(value, number);
}

static size_t numbers_of(Json object, const char *name, double *numbers, size_t room)
{
	Json array;
	Json element;
	size_t count = 0;
	if (!json_member(object, name, &array))
		return 0;
	for (bool more = json_first(array, &element); more && count < room; more = json_next(&element))
		if (!json_number(element, &numbers[count++]))
			fail("%s: a number of %s isn't one", model_name, name);
	return count;
}

static bool string_of(Json object, const char *name, char *text, size_t room)
{
	Json value;
	text[0] = 0;
	return json_member(object, name, &value) && json_string(value, text, room);
}

// A node's own matrix: the one it gives, or the one its move, turn and scale make.
static Mat4 node_matrix(Json node)
{
	Mat4 matrix = { { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 } };
	double given[16];
	if (numbers_of(node, "matrix", given, 16) == 16) {
		for (uint32_t i = 0; i < 16; i++)
			matrix.m[i] = (float)given[i];
		return matrix;
	}
	double move[3] = { 0, 0, 0 };
	double turn[4] = { 0, 0, 0, 1 };
	double scale[3] = { 1, 1, 1 };
	numbers_of(node, "translation", move, 3);
	numbers_of(node, "rotation", turn, 4);
	numbers_of(node, "scale", scale, 3);
	const double x = turn[0], y = turn[1], z = turn[2], w = turn[3];
	const double rows[3][3] = {
		{ 1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w) },
		{ 2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w) },
		{ 2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y) },
	};
	for (int column = 0; column < 3; column++)
		for (int row = 0; row < 3; row++)
			matrix.m[column * 4 + row] = (float)(rows[row][column] * scale[column]);
	for (int row = 0; row < 3; row++)
		matrix.m[12 + row] = (float)move[row];
	return matrix;
}

static uint32_t le_u32(const uint8_t *at)
{
	return (uint32_t)at[0] | (uint32_t)at[1] << 8 | (uint32_t)at[2] << 16 | (uint32_t)at[3] << 24;
}

static float le_float(const uint8_t *at)
{
	const uint32_t bits = le_u32(at);
	float value;
	memcpy(&value, &bits, sizeof value);
	return value;
}

// An accessor of a type whose numbers are floats, or, for indices, whole numbers of any size.
static Access access_of(double index, const char *type, bool indices, size_t parts)
{
	const Json json = item(accessors, index, "an accessor");
	char has[16];
	Json value;
	double component = 0.0;
	double view_index = 0.0;
	double offset = 0.0;
	double elements = 0.0;
	if (!string_of(json, "type", has, sizeof has) || strcmp(has, type) != 0 ||
		!number_of(json, "componentType", &component) || !number_of(json, "bufferView", &view_index) ||
		!number_of(json, "count", &elements) || json_member(json, "sparse", &value))
		fail("%s: an accessor isn't a plain %s", model_name, type);
	const uint32_t kind = (uint32_t)component;
	if (indices ? kind != 5121 && kind != 5123 && kind != 5125 : kind != 5126)
		fail("%s: a %s accessor's numbers are of kind %u, which this doesn't read", model_name, type, (unsigned)kind);
	const size_t part_bytes = kind == 5126 || kind == 5125 ? 4 : kind == 5123 ? 2 : 1;
	number_of(json, "byteOffset", &offset);
	const Json view = item(views, view_index, "a buffer view");
	double view_offset = 0.0;
	double view_stride = 0.0;
	double view_buffer = 0.0;
	number_of(view, "byteOffset", &view_offset);
	number_of(view, "byteStride", &view_stride);
	number_of(view, "buffer", &view_buffer);
	if (view_buffer != 0.0)
		fail("%s keeps its numbers in more than one file", model_name);
	Access access;
	access.stride = view_stride > 0.0 ? (size_t)view_stride : part_bytes * parts;
	access.count = (uint32_t)elements;
	access.kind = kind;
	const size_t first = (size_t)(view_offset + offset);
	if (elements < 1.0 || first + (size_t)(elements - 1.0) * access.stride + part_bytes * parts > buffer_bytes)
		fail("%s: an accessor reaches past the model's data", model_name);
	access.at = buffer + first;
	return access;
}

static uint32_t index_at(const Access *access, uint32_t i)
{
	const uint8_t *const at = access->at + (size_t)i * access->stride;
	if (access->kind == 5125)
		return le_u32(at);
	if (access->kind == 5123)
		return (uint32_t)at[0] | (uint32_t)at[1] << 8;
	return at[0];
}

// The picture a material's texture entry names, loaded; false if it names none.
static bool picture_of(Json holder, const char *which, Picture *picture, bool *has_alpha)
{
	Json entry;
	double texture = 0.0;
	double source = 0.0;
	if (!json_member(holder, which, &entry) || !number_of(entry, "index", &texture))
		return false;
	if (!number_of(item(texture_list, texture, "a texture"), "source", &source))
		return false;
	char uri[256];
	if (!string_of(item(images, source, "a picture"), "uri", uri, sizeof uri))
		return false;
	char path[PATH_BYTES];
	snprintf(path, sizeof path, "%s/%s", model_folder, uri);
	if (!file_exists(path)) {
		fprintf(stderr, "bake: %s: no %s, so it goes without\n", model_name, uri);
		return false;
	}
	*picture = picture_load(path);
	if (has_alpha) {
		*has_alpha = false;
		for (size_t i = 0; i < (size_t)picture->width * picture->height && !*has_alpha; i++)
			*has_alpha = picture->rgba[i * 4 + 3] < 250;
	}
	return true;
}

static uint32_t material_of(double index)
{
	if (index < 0.0 || index >= (double)material_list.count)
		fail("%s draws with a material it hasn't", model_name);
	const size_t which = (size_t)index;
	if (material_made[which] != PACK_NONE)
		return material_made[which];
	const Json json = material_list.at[which];
	char name[64];
	snprintf(name, sizeof name, "%.50s:%u", model_name, (unsigned)which);
	uint32_t flags = 0;
	char mode[16];
	const bool cut_asked = string_of(json, "alphaMode", mode, sizeof mode) && strcmp(mode, "OPAQUE") != 0;
	Json value;
	if (json_member(json, "doubleSided", &value) && json_kind(value) == 't')
		flags |= PACK_TWO_SIDED;
	Json rough;
	Picture colour = { 0 };
	bool has_alpha = false;
	bool has_colour = json_member(json, "pbrMetallicRoughness", &rough) &&
		picture_of(rough, "baseColorTexture", &colour, &has_alpha);
	if (!has_colour) {
		// A plain colour: a picture of it alone.
		double plain[4] = { 0.6, 0.6, 0.6, 1.0 };
		if (json_member(json, "pbrMetallicRoughness", &rough))
			numbers_of(rough, "baseColorFactor", plain, 4);
		colour = picture_new(4, 4);
		for (uint32_t i = 0; i < 16; i++) {
			for (uint32_t k = 0; k < 3; k++)
				colour.rgba[i * 4 + k] = (uint8_t)(255.0 * sqrt(fmin(fmax(plain[k], 0.0), 1.0)) + 0.5);
			colour.rgba[i * 4 + 3] = 255;
		}
	}
	const bool cut = cut_asked && has_alpha;
	if (cut)
		flags |= PACK_CUT | PACK_TWO_SIDED;
	Picture fitted = picture_fit(&colour, picture_side, cut);
	picture_free(&colour);
	const uint32_t colour_texture = texture_add(fitted, cut ? PACK_DXT5 : PACK_DXT1);
	uint32_t normals_texture = PACK_NONE;
	Picture normals;
	if (normals_longest && picture_of(json, "normalTexture", &normals, NULL)) {
		Picture normals_fitted = picture_fit(&normals, normals_longest, false);
		picture_free(&normals);
		normals_texture = texture_add_normals(normals_fitted);
	}
	material_made[which] = material_add(name, colour_texture, normals_texture, flags, model_shine, 24.0f, 1.0f, 1.0f);
	return material_made[which];
}

static Vec3 by_matrix(const Mat4 *m, const float p[3], float w)
{
	return vec3(m->m[0] * p[0] + m->m[4] * p[1] + m->m[8] * p[2] + m->m[12] * w,
		m->m[1] * p[0] + m->m[5] * p[1] + m->m[9] * p[2] + m->m[13] * w,
		m->m[2] * p[0] + m->m[6] * p[1] + m->m[10] * p[2] + m->m[14] * w);
}

static bool any_tangents_missing;

static void add_primitive(Mesh *mesh, Json primitive, const Mat4 *matrix)
{
	double mode = 4.0;
	number_of(primitive, "mode", &mode);
	if (mode != 4.0)
		return;
	Json attributes;
	double place_index = -1.0, normal_index = -1.0, coords_index = -1.0, tangent_index = -1.0, indices_index = -1.0;
	double material_index = -1.0;
	if (!json_member(primitive, "attributes", &attributes) || !number_of(attributes, "POSITION", &place_index))
		return;
	number_of(attributes, "NORMAL", &normal_index);
	number_of(attributes, "TEXCOORD_0", &coords_index);
	number_of(attributes, "TANGENT", &tangent_index);
	number_of(primitive, "indices", &indices_index);
	number_of(primitive, "material", &material_index);
	if (normal_index < 0.0 || coords_index < 0.0 || indices_index < 0.0 || material_index < 0.0) {
		fprintf(stderr, "bake: %s: a part without normals, picture coordinates, indices or a material is left out\n",
			model_name);
		return;
	}
	const Access places = access_of(place_index, "VEC3", false, 3);
	const Access normals = access_of(normal_index, "VEC3", false, 3);
	const Access coords = access_of(coords_index, "VEC2", false, 2);
	const Access indices = access_of(indices_index, "SCALAR", true, 1);
	Access tangents = { 0 };
	if (tangent_index >= 0.0)
		tangents = access_of(tangent_index, "VEC4", false, 4);
	else
		any_tangents_missing = true;
	if (normals.count != places.count || coords.count != places.count || (tangents.at && tangents.count != places.count))
		fail("%s: a part's lists are of different lengths", model_name);
	Part *const part = mesh_part(mesh, material_of(material_index), NULL);
	const uint32_t first = part->vertex_count;
	// A mirrored node turns its triangles inside out.
	const Vec3 cx = vec3(matrix->m[0], matrix->m[1], matrix->m[2]);
	const Vec3 cy = vec3(matrix->m[4], matrix->m[5], matrix->m[6]);
	const Vec3 cz = vec3(matrix->m[8], matrix->m[9], matrix->m[10]);
	const bool mirrored = vec3_dot(vec3_cross(cx, cy), cz) < 0.0f;
	for (uint32_t i = 0; i < places.count; i++) {
		const uint8_t *const p = places.at + (size_t)i * places.stride;
		const uint8_t *const n = normals.at + (size_t)i * normals.stride;
		const uint8_t *const c = coords.at + (size_t)i * coords.stride;
		const float place[3] = { le_float(p), le_float(p + 4), le_float(p + 8) };
		const float normal[3] = { le_float(n), le_float(n + 4), le_float(n + 8) };
		const Vec3 at = by_matrix(matrix, place, 1.0f);
		const Vec3 facing = vec3_normalize(by_matrix(matrix, normal, 0.0f));
		Vertex vertex = {
			.p = { at.x, at.y, at.z },
			.n = { facing.x, facing.y, facing.z },
			.t = { 1.0f, 0.0f, 0.0f, 1.0f },
			.uv = { le_float(c), le_float(c + 4) },
			.marks = { 255, 0, 0, 255 },
		};
		if (tangents.at) {
			const uint8_t *const t = tangents.at + (size_t)i * tangents.stride;
			const float tangent[3] = { le_float(t), le_float(t + 4), le_float(t + 8) };
			const Vec3 along = vec3_normalize(by_matrix(matrix, tangent, 0.0f));
			vertex.t[0] = along.x;
			vertex.t[1] = along.y;
			vertex.t[2] = along.z;
			vertex.t[3] = le_float(t + 12) < 0.0f ? -1.0f : 1.0f;
			if (mirrored)
				vertex.t[3] = -vertex.t[3];
		}
		part_vertex(part, &vertex);
	}
	for (uint32_t i = 0; i + 2 < indices.count; i += 3) {
		const uint32_t a = index_at(&indices, i);
		const uint32_t b = index_at(&indices, i + 1);
		const uint32_t c = index_at(&indices, i + 2);
		if (a >= places.count || b >= places.count || c >= places.count)
			fail("%s: a triangle names a corner it hasn't", model_name);
		if (mirrored)
			part_triangle(part, first + a, first + c, first + b);
		else
			part_triangle(part, first + a, first + b, first + c);
	}
}

typedef struct {
	Mesh *pieces[PIECES_MAX];
	uint32_t count;
	bool split;
} Gather;

static void walk(Gather *gather, double node_index, const Mat4 *parent, uint32_t depth)
{
	if (depth > 32)
		fail("%s: its nodes nest too deep", model_name);
	const Json node = item(nodes, node_index, "a node");
	const Mat4 own = node_matrix(node);
	const Mat4 matrix = mat4_multiply(parent, &own);
	double mesh_number = -1.0;
	if (number_of(node, "mesh", &mesh_number)) {
		Mesh *mesh;
		if (gather->split || gather->count == 0) {
			// A piece for each thing in the file, or one for all of it.
			if (gather->count == PIECES_MAX)
				fail("%s is of more than %u pieces", model_name, (unsigned)PIECES_MAX);
			char name[64];
			if (gather->split)
				snprintf(name, sizeof name, "%.50s#%u", model_name, (unsigned)gather->count);
			else
				snprintf(name, sizeof name, "%.60s", model_name);
			mesh = mesh_new(name);
			gather->pieces[gather->count++] = mesh;
		} else {
			mesh = gather->pieces[0];
		}
		const List primitives = list_of(item(mesh_list, mesh_number, "a mesh"), "primitives");
		for (size_t i = 0; i < primitives.count; i++)
			add_primitive(mesh, primitives.at[i], &matrix);
		free(primitives.at);
	}
	double children[256];
	const size_t child_count = numbers_of(node, "children", children, 256);
	for (size_t i = 0; i < child_count; i++)
		walk(gather, children[i], &matrix, depth + 1);
}

uint32_t model_load(const char *assets, const char *name, bool split, uint32_t side, uint32_t normals_side, float shine,
	Mesh **made, uint32_t made_room)
{
	model_name = name;
	picture_side = side;
	normals_longest = normals_side;
	model_shine = shine;
	any_tangents_missing = false;
	snprintf(model_folder, sizeof model_folder, "%s/models/%s", assets, name);
	char path[PATH_BYTES];
	snprintf(path, sizeof path, "%s/%s.gltf", model_folder, name);
	size_t text_bytes = 0;
	char *const text = (char *)read_file(path, &text_bytes);
	const Json root = json_text(text, text_bytes);
	const List buffers = list_of(root, "buffers");
	char uri[256];
	if (buffers.count != 1 || !string_of(buffers.at[0], "uri", uri, sizeof uri))
		fail("%s doesn't keep its numbers in one file beside it", name);
	snprintf(path, sizeof path, "%s/%s", model_folder, uri);
	uint8_t *const data = read_file(path, &buffer_bytes);
	buffer = data;
	nodes = list_of(root, "nodes");
	mesh_list = list_of(root, "meshes");
	material_list = list_of(root, "materials");
	accessors = list_of(root, "accessors");
	views = list_of(root, "bufferViews");
	texture_list = list_of(root, "textures");
	images = list_of(root, "images");
	material_made = need((material_list.count ? material_list.count : 1) * sizeof material_made[0]);
	for (size_t i = 0; i < material_list.count; i++)
		material_made[i] = PACK_NONE;

	// The scene's own nodes, or, where the file names no scene, every node nothing else holds.
	Gather gather = { .split = split };
	const Mat4 identity = { { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 } };
	const List scenes = list_of(root, "scenes");
	double scene = 0.0;
	number_of(root, "scene", &scene);
	double roots[256];
	size_t root_count = 0;
	if (scenes.count)
		root_count = numbers_of(item(scenes, scene, "a scene"), "nodes", roots, 256);
	if (!root_count)
		fail("%s has no scene", name);
	for (size_t i = 0; i < root_count; i++)
		walk(&gather, roots[i], &identity, 0);
	if (!gather.count)
		fail("%s holds nothing to draw", name);

	uint32_t kept = 0;
	for (uint32_t i = 0; i < gather.count; i++) {
		Mesh *const mesh = gather.pieces[i];
		if (any_tangents_missing)
			mesh_tangents(mesh);
		mesh_bounds(mesh);
		{
			// About its own middle, standing on the ground.
			const float rows[3][4] = {
				{ 1, 0, 0, -mesh->centre[0] },
				{ 0, 1, 0, -mesh->low[1] },
				{ 0, 0, 1, -mesh->centre[2] },
			};
			mesh_transform(mesh, rows);
			mesh_bounds(mesh);
		}
		if (kept < made_room)
			made[kept++] = mesh;
	}
	free(text);
	free(data);
	free(nodes.at);
	free(mesh_list.at);
	free(material_list.at);
	free(accessors.at);
	free(views.at);
	free(texture_list.at);
	free(images.at);
	free(scenes.at);
	free(buffers.at);
	free(material_made);
	return kept;
}
