// The real place, as it was measured: the grids and photographs tools/map/survey.sh made from the United States'
// laser scan and photographs from the air, and the streets and outlines OpenStreetMap holds (tools/map/osm.json.gz).
// Everything here is in the world's own metres: x east and z south from the world's north-west corner, the place in
// tools/map/place.txt at the world's middle.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bake.h"
#include "json.h"

Survey survey;

static const float NOTHING = -9999.0f;
static const float FOOT = 0.3048006096f;

static Grid grid_load(const char *folder, const char *name, float reach, float cell, uint32_t side)
{
	char path[512];
	snprintf(path, sizeof path, "%s/%s.bin", folder, name);
	size_t bytes;
	uint8_t *const data = read_file(path, &bytes);
	if (bytes != (size_t)side * side * sizeof(float))
		fail("%s holds %zu bytes, not %u squared floats", path, bytes, side);
	Grid grid = { side, survey.half - reach, cell, (float *)(void *)data };
	return grid;
}

float grid_at(const Grid *grid, float x, float z)
{
	const float u = (x - grid->first) / grid->cell;
	const float v = (z - grid->first) / grid->cell;
	if (u < 0.0f || v < 0.0f || u >= (float)grid->side || v >= (float)grid->side)
		return NOTHING;
	return grid->values[(size_t)v * grid->side + (size_t)u];
}

// Between the middles of the four cells about a place; NOTHING if any of them is.
static float grid_between(const Grid *grid, float x, float z)
{
	float u = (x - grid->first) / grid->cell - 0.5f;
	float v = (z - grid->first) / grid->cell - 0.5f;
	const float last = (float)(grid->side - 1);
	u = u < 0.0f ? 0.0f : u > last ? last : u;
	v = v < 0.0f ? 0.0f : v > last ? last : v;
	uint32_t iu = (uint32_t)u;
	uint32_t iv = (uint32_t)v;
	if (iu > grid->side - 2)
		iu = grid->side - 2;
	if (iv > grid->side - 2)
		iv = grid->side - 2;
	const float tu = u - (float)iu;
	const float tv = v - (float)iv;
	const float *const row = grid->values + (size_t)iv * grid->side + iu;
	const float a = row[0], b = row[1], c = row[grid->side], d = row[grid->side + 1];
	if (a == NOTHING || b == NOTHING || c == NOTHING || d == NOTHING)
		return NOTHING;
	return (a + (b - a) * tu) * (1.0f - tv) + (c + (d - c) * tu) * tv;
}

// Fills the cells with nothing in them from the cells round them, a ring at a time: the ground under a building is
// what the ground about it is.
static void grid_fill(Grid *grid)
{
	const uint32_t side = grid->side;
	float *const next = need((size_t)side * side * sizeof(float));
	for (uint32_t pass = 0; pass < 4096; pass++) {
		size_t holes = 0;
		memcpy(next, grid->values, (size_t)side * side * sizeof(float));
		for (uint32_t z = 0; z < side; z++) {
			for (uint32_t x = 0; x < side; x++) {
				if (grid->values[(size_t)z * side + x] != NOTHING)
					continue;
				float sum = 0.0f;
				uint32_t count = 0;
				for (int32_t dz = -1; dz <= 1; dz++) {
					for (int32_t dx = -1; dx <= 1; dx++) {
						const int32_t nx = (int32_t)x + dx, nz = (int32_t)z + dz;
						if (nx < 0 || nz < 0 || nx >= (int32_t)side || nz >= (int32_t)side)
							continue;
						const float value = grid->values[(size_t)nz * side + nx];
						if (value != NOTHING) {
							sum += value;
							count++;
						}
					}
				}
				if (count)
					next[(size_t)z * side + x] = sum / (float)count;
				else
					holes++;
			}
		}
		memcpy(grid->values, next, (size_t)side * side * sizeof(float));
		if (!holes)
			break;
	}
	free(next);
}

static int by_value(const void *a, const void *b)
{
	const float x = *(const float *)a, y = *(const float *)b;
	return x < y ? -1 : x > y;
}

void survey_place(double lat, double lon, float *x, float *z)
{
	// A transverse Mercator about the middle, as the grids are laid, to within a centimetre over the world.
	const double pi = 3.14159265358979323846;
	const double phi = lat * pi / 180.0;
	const double turn = (lon - survey.lon) * pi / 180.0;
	const double e2 = 0.00669438002290;
	const double n = 6378137.0 / sqrt(1.0 - e2 * sin(phi) * sin(phi));
	const double east = n * cos(phi) * turn;
	const double north = (lat - survey.lat) * survey.lat_metres + n * sin(phi) * cos(phi) * turn * turn / 2.0;
	*x = (float)(survey.half + east);
	*z = (float)(survey.half - north);
}

float survey_ground(float x, float z)
{
	return grid_between(&survey.ground, x, z);
}

float survey_top(float x, float z)
{
	const float near = grid_at(&survey.top_near, x, z);
	const float top = near != NOTHING ? near : grid_at(&survey.top_far, x, z);
	if (top == NOTHING)
		return 0.0f;
	const float over = top - survey_ground(x, z);
	return over > 0.0f ? over : 0.0f;
}

static void photo_sample(const Picture *near, const Picture *far, float x, float z, float rgba[4])
{
	const float near_first = survey.half - survey.photo_near_reach;
	const float u = (x - near_first) / (2.0f * survey.photo_near_reach);
	const float v = (z - near_first) / (2.0f * survey.photo_near_reach);
	if (u > 0.001f && v > 0.001f && u < 0.999f && v < 0.999f) {
		picture_sample(near, u, v, rgba);
		return;
	}
	float fu = x / (2.0f * survey.half);
	float fv = z / (2.0f * survey.half);
	fu = fu < 0.0005f ? 0.0005f : fu > 0.9995f ? 0.9995f : fu;
	fv = fv < 0.0005f ? 0.0005f : fv > 0.9995f ? 0.9995f : fv;
	picture_sample(far, fu, fv, rgba);
}

void survey_colour(float x, float z, float rgb[3])
{
	float rgba[4];
	photo_sample(&survey.photo_near, &survey.photo_far, x, z, rgba);
	memcpy(rgb, rgba, 3 * sizeof(float));
}

float survey_plants(float x, float z)
{
	// Near infrared against red: leaves throw back the first and soak up the second.
	float rgba[4];
	photo_sample(&survey.plants_near, &survey.plants_far, x, z, rgba);
	const float index = (rgba[0] - rgba[1]) / (rgba[0] + rgba[1] + 0.02f);
	return index < 0.0f ? 0.0f : index > 1.0f ? 1.0f : index;
}

bool survey_inside(float x, float z)
{
	bool inside = false;
	for (uint32_t i = 0, j = survey.border_count - 1; i < survey.border_count; j = i++) {
		const float *const a = survey.border[i];
		const float *const b = survey.border[j];
		if ((a[1] > z) != (b[1] > z) && x < (b[0] - a[0]) * (z - a[1]) / (b[1] - a[1]) + a[0])
			inside = !inside;
	}
	return inside;
}

float survey_border_distance(float x, float z)
{
	float nearest = 1e9f;
	for (uint32_t i = 0, j = survey.border_count - 1; i < survey.border_count; j = i++) {
		const float *const a = survey.border[j];
		const float *const b = survey.border[i];
		const float ex = b[0] - a[0], ez = b[1] - a[1];
		float t = ((x - a[0]) * ex + (z - a[1]) * ez) / (ex * ex + ez * ez);
		t = t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t;
		const float dx = x - (a[0] + ex * t), dz = z - (a[1] + ez * t);
		const float distance = sqrtf(dx * dx + dz * dz);
		nearest = distance < nearest ? distance : nearest;
	}
	return survey_inside(x, z) ? nearest : -nearest;
}

bool way_tag(const Way *way, const char *name, char *text, size_t room)
{
	Json value;
	text[0] = 0;
	return json_member(way->tags, name, &value) && json_string(value, text, room);
}

bool way_is(const Way *way, const char *name, const char *value)
{
	char text[64];
	return way_tag(way, name, text, sizeof text) && !strcmp(text, value);
}

float way_number(const Way *way, const char *name, float otherwise)
{
	char text[64];
	if (!way_tag(way, name, text, sizeof text))
		return otherwise;
	char *end;
	const float number = strtof(text, &end);
	return end == text ? otherwise : number;
}

static void load_ways(const char *path)
{
	size_t bytes;
	const char *const text = (const char *)read_file(path, &bytes);
	const Json root = json_text(text, bytes);
	Json elements, element;
	if (!json_member(root, "elements", &elements) || !json_first(elements, &element))
		fail("%s holds no elements", path);
	uint32_t way_room = 0, point_room = 0, spot_room = 0;
	do {
		Json type, geometry, tags, id;
		char kind[16];
		if (!json_member(element, "type", &type) || !json_string(type, kind, sizeof kind))
			continue;
		const bool tagged = json_member(element, "tags", &tags);
		double number = 0.0;
		if (json_member(element, "id", &id))
			json_number(id, &number);
		if (!strcmp(kind, "node") && tagged) {
			Json lat, lon;
			double a, o;
			if (!json_member(element, "lat", &lat) || !json_member(element, "lon", &lon) || !json_number(lat, &a) ||
				!json_number(lon, &o))
				continue;
			if (survey.spot_count == spot_room) {
				spot_room = spot_room ? spot_room * 2 : 1024;
				survey.spots = regrow(survey.spots, spot_room * sizeof(Way));
			}
			Way *const spot = &survey.spots[survey.spot_count++];
			memset(spot, 0, sizeof *spot);
			spot->id = (int64_t)number;
			spot->tags = tags;
			survey_place(a, o, &spot->middle[0], &spot->middle[1]);
			continue;
		}
		if (strcmp(kind, "way") || !tagged || !json_member(element, "geometry", &geometry))
			continue;
		if (survey.way_count == way_room) {
			way_room = way_room ? way_room * 2 : 4096;
			survey.ways = regrow(survey.ways, way_room * sizeof(Way));
		}
		Way *const way = &survey.ways[survey.way_count];
		memset(way, 0, sizeof *way);
		way->id = (int64_t)number;
		way->tags = tags;
		way->first = survey.point_count;
		Json corner;
		if (!json_first(geometry, &corner))
			continue;
		do {
			Json lat, lon;
			double a, o;
			if (!json_member(corner, "lat", &lat) || !json_member(corner, "lon", &lon) || !json_number(lat, &a) ||
				!json_number(lon, &o))
				continue;
			if (survey.point_count == point_room) {
				point_room = point_room ? point_room * 2 : 65536;
				survey.points = regrow(survey.points, point_room * sizeof *survey.points);
			}
			survey_place(a, o, &survey.points[survey.point_count][0], &survey.points[survey.point_count][1]);
			survey.point_count++;
		} while (json_next(&corner));
		way->count = survey.point_count - way->first;
		if (way->count < 2) {
			survey.point_count = way->first;
			continue;
		}
		const float *const first = survey.points[way->first];
		const float *const last = survey.points[way->first + way->count - 1];
		way->closed = way->count > 3 && fabsf(first[0] - last[0]) < 0.01f && fabsf(first[1] - last[1]) < 0.01f;
		if (way->closed)
			way->count--;
		// Its box, its middle, and for an outline the ground it covers.
		way->low[0] = way->low[1] = 1e9f;
		way->high[0] = way->high[1] = -1e9f;
		float area = 0.0f;
		for (uint32_t i = 0; i < way->count; i++) {
			const float *const p = survey.points[way->first + i];
			const float *const q = survey.points[way->first + (i + 1) % way->count];
			for (uint32_t axis = 0; axis < 2; axis++) {
				way->low[axis] = p[axis] < way->low[axis] ? p[axis] : way->low[axis];
				way->high[axis] = p[axis] > way->high[axis] ? p[axis] : way->high[axis];
			}
			area += p[0] * q[1] - q[0] * p[1];
		}
		way->middle[0] = (way->low[0] + way->high[0]) / 2.0f;
		way->middle[1] = (way->low[1] + way->high[1]) / 2.0f;
		way->area = way->closed ? fabsf(area) / 2.0f : 0.0f;
		survey.way_count++;
	} while (json_next(&element));
}

bool way_holds(const Way *way, float x, float z)
{
	if (!way->closed || x < way->low[0] || x > way->high[0] || z < way->low[1] || z > way->high[1])
		return false;
	bool inside = false;
	for (uint32_t i = 0, j = way->count - 1; i < way->count; j = i++) {
		const float *const a = survey.points[way->first + i];
		const float *const b = survey.points[way->first + j];
		if ((a[1] > z) != (b[1] > z) && x < (b[0] - a[0]) * (z - a[1]) / (b[1] - a[1]) + a[0])
			inside = !inside;
	}
	return inside;
}

// A photograph the survey fetched in tiles (name_column_row.jpg, 0_0 the north-west one), put together.
static Picture photo_load(const char *folder, const char *name, uint32_t tiles)
{
	char path[512];
	Picture whole = { 0 };
	for (uint32_t j = 0; j < tiles; j++) {
		for (uint32_t i = 0; i < tiles; i++) {
			snprintf(path, sizeof path, "%s/%s_%u_%u.jpg", folder, name, (unsigned)i, (unsigned)j);
			Picture tile = picture_load(path);
			if (!whole.rgba)
				whole = picture_new(tile.width * tiles, tile.height * tiles);
			if (tile.width * tiles != whole.width || tile.height * tiles != whole.height)
				fail("%s is %ux%u, not the size of the other tiles of %s", path, (unsigned)tile.width, (unsigned)tile.height,
					name);
			for (uint32_t y = 0; y < tile.height; y++)
				memcpy(whole.rgba + ((size_t)(j * tile.height + y) * whole.width + i * tile.width) * 4,
					tile.rgba + (size_t)y * tile.width * 4, (size_t)tile.width * 4);
			picture_free(&tile);
		}
	}
	return whole;
}

void survey_load(const char *folder, const char *osm, const char *border)
{
	char path[512], line[256];
	snprintf(path, sizeof path, "%s/survey.txt", folder);
	FILE *const list = fopen(path, "r");
	if (!list)
		fail("there is no %s: tools/map/survey.sh makes it", path);
	while (fgets(line, sizeof line, list)) {
		char name[64];
		double a, b, c;
		if (sscanf(line, "place %lf %lf %lf", &a, &b, &c) == 3) {
			survey.lat = a;
			survey.lon = b;
			survey.half = (float)c;
		} else if (sscanf(line, "metres %lf %lf", &a, &b) == 2) {
			survey.lat_metres = a;
			survey.lon_metres = b;
		} else if (sscanf(line, "grid %63s %lf %lf %lf", name, &a, &b, &c) == 4) {
			Grid *const grid = !strcmp(name, "top_near") ? &survey.top_near : !strcmp(name, "top_far") ? &survey.top_far :
				!strcmp(name, "ground") ? &survey.ground : !strcmp(name, "hills_near") ? &survey.hills_near :
				!strcmp(name, "hills_far") ? &survey.hills_far : NULL;
			if (grid)
				*grid = grid_load(folder, name, (float)a, (float)b, (uint32_t)c);
		} else if (sscanf(line, "photo %63s %lf %lf %lf", name, &a, &b, &c) == 4) {
			Picture *const picture = !strcmp(name, "photo_near") ? &survey.photo_near :
				!strcmp(name, "plants_near") ? &survey.plants_near : !strcmp(name, "photo_far") ? &survey.photo_far :
				!strcmp(name, "plants_far") ? &survey.plants_far : NULL;
			if (!picture)
				continue;
			*picture = photo_load(folder, name, (uint32_t)c);
			if (!strcmp(name, "photo_near"))
				survey.photo_near_reach = (float)a;
		}
	}
	fclose(list);
	if (!survey.ground.values || !survey.top_near.values || !survey.top_far.values || !survey.photo_near.rgba ||
		!survey.photo_far.rgba || !survey.plants_near.rgba || !survey.plants_far.rgba || survey.lat_metres == 0.0)
		fail("%s/survey.txt doesn't list all the survey made", folder);

	// The scan's heights are in metres or in survey feet, as each county was flown, and the file doesn't say which.
	// The place stands some 540 m over the sea, so the ground itself tells.
	Grid *const grids[3] = { &survey.ground, &survey.top_near, &survey.top_far };
	const size_t cells = (size_t)survey.ground.side * survey.ground.side;
	float *const sorted = need(cells * sizeof(float));
	size_t found = 0;
	for (size_t i = 0; i < cells; i++)
		if (survey.ground.values[i] != NOTHING)
			sorted[found++] = survey.ground.values[i];
	if (found < cells / 4)
		fail("the scan found ground in only %zu of %zu cells", found, cells);
	qsort(sorted, found, sizeof(float), by_value);
	const float middle = sorted[found / 2];
	const bool feet = middle > 1100.0f;
	free(sorted);
	if (feet) {
		for (uint32_t g = 0; g < 3; g++) {
			const size_t count = (size_t)grids[g]->side * grids[g]->side;
			for (size_t i = 0; i < count; i++)
				if (grids[g]->values[i] != NOTHING)
					grids[g]->values[i] *= FOOT;
		}
	}
	grid_fill(&survey.ground);
	float low = 1e9f, high = -1e9f;
	for (size_t i = 0; i < cells; i++) {
		low = survey.ground.values[i] < low ? survey.ground.values[i] : low;
		high = survey.ground.values[i] > high ? survey.ground.values[i] : high;
	}
	survey.ground_low = low;
	survey.ground_high = high;
	printf("bake: the scan's heights are in %s; the ground lies from %.1f to %.1f m over the sea, %zu of %zu cells seen\n",
		feet ? "survey feet" : "metres", low, high, found, cells);

	load_ways(osm);
	size_t bytes;
	char *text = (char *)read_file(border, &bytes);
	for (char *row = strtok(text, "\n"); row; row = strtok(NULL, "\n")) {
		double lat, lon;
		if (row[0] == '#' || sscanf(row, "%lf %lf", &lat, &lon) != 2)
			continue;
		if (survey.border_count == SURVEY_BORDER_MAX)
			fail("%s has more than %d corners", border, SURVEY_BORDER_MAX);
		survey_place(lat, lon, &survey.border[survey.border_count][0], &survey.border[survey.border_count][1]);
		survey.border_count++;
	}
	if (survey.border_count < 3)
		fail("%s holds no border", border);
	uint32_t buildings = 0, inside = 0;
	float tallest = 0.0f;
	for (uint32_t i = 0; i < survey.way_count; i++) {
		const Way *const way = &survey.ways[i];
		char text_[8];
		if (!way->closed || !way_tag(way, "building", text_, sizeof text_))
			continue;
		buildings++;
		if (survey_inside(way->middle[0], way->middle[1]))
			inside++;
		const float top = survey_top(way->middle[0], way->middle[1]);
		tallest = top > tallest ? top : tallest;
	}
	printf("bake: OpenStreetMap gives %u ways and %u places; %u are buildings, %u of them inside the border of %u corners; "
		"the tallest stands %.1f m at its middle\n",
		survey.way_count, survey.spot_count, buildings, inside, survey.border_count, tallest);
}

// Pictures of the survey itself, from straight above, north up: what was measured, before anything is built of it.

static void dot(Picture *picture, int32_t x, int32_t y, uint32_t rgb)
{
	if (x < 0 || y < 0 || x >= (int32_t)picture->width || y >= (int32_t)picture->height)
		return;
	uint8_t *const pixel = picture->rgba + ((size_t)y * picture->width + (size_t)x) * 4;
	pixel[0] = (uint8_t)(rgb >> 16);
	pixel[1] = (uint8_t)(rgb >> 8);
	pixel[2] = (uint8_t)rgb;
	pixel[3] = 255;
}

static void stroke(Picture *picture, float x0, float y0, float x1, float y1, uint32_t rgb)
{
	const float reach = fmaxf(fabsf(x1 - x0), fabsf(y1 - y0));
	const uint32_t steps = (uint32_t)reach + 1;
	if (steps > 100000)
		return;
	for (uint32_t i = 0; i <= steps; i++) {
		const float t = (float)i / (float)steps;
		dot(picture, (int32_t)(x0 + (x1 - x0) * t), (int32_t)(y0 + (y1 - y0) * t), rgb);
	}
}

void survey_preview(const char *folder)
{
	enum { SIDE = 2048 };
	// The middle 1,434 m of the world, 0.7 m a pixel: the border and a little of what lies round it.
	const float metres = 0.7f;
	const float first = survey.half - metres * SIDE / 2.0f;
	for (uint32_t which = 0; which < 2; which++) {
		Picture picture = picture_new(SIDE, SIDE);
		#pragma omp parallel for schedule(dynamic, 16)
		for (uint32_t y = 0; y < SIDE; y++) {
			for (uint32_t x = 0; x < SIDE; x++) {
				const float wx = first + ((float)x + 0.5f) * metres;
				const float wz = first + ((float)y + 0.5f) * metres;
				uint8_t *const pixel = picture.rgba + ((size_t)y * SIDE + x) * 4;
				if (which == 0) {
					// Height over the ground: black on it, white at 16 m, and warmer above, to the tower's 55.
					const float top = survey_top(wx, wz);
					const float shade = top < 16.0f ? top / 16.0f : 1.0f;
					const float tall = top > 16.0f ? fminf((top - 16.0f) / 40.0f, 1.0f) : 0.0f;
					pixel[0] = (uint8_t)(40.0f + 215.0f * shade);
					pixel[1] = (uint8_t)((40.0f + 215.0f * shade) * (1.0f - 0.55f * tall));
					pixel[2] = (uint8_t)((40.0f + 215.0f * shade) * (1.0f - 0.85f * tall));
				} else {
					float rgb[3];
					survey_colour(wx, wz, rgb);
					const float plants = survey_plants(wx, wz);
					pixel[0] = (uint8_t)(255.0f * rgb[0] * (1.0f - 0.5f * plants));
					pixel[1] = (uint8_t)(255.0f * fminf(rgb[1] + 0.5f * plants, 1.0f));
					pixel[2] = (uint8_t)(255.0f * rgb[2] * (1.0f - 0.5f * plants));
				}
				pixel[3] = 255;
			}
		}
		for (uint32_t i = 0; i < survey.way_count; i++) {
			const Way *const way = &survey.ways[i];
			char text[8];
			const bool building = way->closed && way_tag(way, "building", text, sizeof text);
			if (!building && !way_tag(way, "highway", text, sizeof text))
				continue;
			const uint32_t ends = way->closed ? way->count : way->count - 1;
			for (uint32_t p = 0; p < ends; p++) {
				const float *const a = survey.points[way->first + p];
				const float *const b = survey.points[way->first + (p + 1) % way->count];
				stroke(&picture, (a[0] - first) / metres, (a[1] - first) / metres, (b[0] - first) / metres,
					(b[1] - first) / metres, building ? 0xFFE600 : 0x00D8FF);
			}
		}
		for (uint32_t i = 0; i < survey.border_count; i++) {
			const float *const a = survey.border[i];
			const float *const b = survey.border[(i + 1) % survey.border_count];
			for (int32_t wide = -1; wide <= 1; wide++)
				stroke(&picture, (a[0] - first) / metres + (float)wide, (a[1] - first) / metres, (b[0] - first) / metres + (float)wide,
					(b[1] - first) / metres, 0xFF2BD6);
		}
		char path[512];
		snprintf(path, sizeof path, "%s/preview_survey_%s.jpg", folder, which ? "photo" : "shape");
		picture_save(&picture, path);
		picture_free(&picture);
	}
}
