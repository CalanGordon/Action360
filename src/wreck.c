// What breaks (wreck.h): which pieces of a building stand, and the wreckage of those that don't.

#include "wreck.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define GRAVITY 9.81f
// A piece's box is taken this much larger: a wall of no thickness still has an inside.
#define MARGIN 0.2f
// How long wreckage may fly before it is laid where it is.
#define FLIGHT_SECONDS 9.0f
// A step of the rubble's heights, metres.
#define RUBBLE_STEP 0.02f

static float random_unit(Wreck *wreck)
{
	wreck->random ^= wreck->random << 13;
	wreck->random ^= wreck->random >> 17;
	wreck->random ^= wreck->random << 5;
	return (float)(wreck->random >> 8) * (1.0f / 16777216.0f);
}

static float random_between(Wreck *wreck, float low, float high)
{
	return low + (high - low) * random_unit(wreck);
}

static Vec3 piece_centre(const PackPiece *piece)
{
	return vec3((piece->low[0] + piece->high[0]) * 0.5f, (piece->low[1] + piece->high[1]) * 0.5f,
		(piece->low[2] + piece->high[2]) * 0.5f);
}

// The way a wall faces, level and a unit long whatever the pack says.
static Vec3 piece_out(const PackPiece *piece)
{
	const float length = sqrtf(piece->out[0] * piece->out[0] + piece->out[2] * piece->out[2]);
	if (length < 0.001f)
		return vec3(1.0f, 0.0f, 0.0f);
	return vec3(piece->out[0] / length, 0.0f, piece->out[2] / length);
}

bool wreck_sound(const PackPiece *pieces, uint32_t piece_count, const PackMesh *meshes, uint32_t mesh_count)
{
	for (uint32_t m = 0; m < mesh_count; m++) {
		const uint32_t count = meshes[m].piece_count;
		if (!count)
			continue;
		if (meshes[m].first_piece > piece_count || count > piece_count - meshes[m].first_piece)
			return false;
		const PackPiece *const own = pieces + meshes[m].first_piece;
		for (uint32_t i = 0; i < count; i++) {
			const PackPiece *const piece = &own[i];
			if (piece->kind != PACK_WALL && piece->kind != PACK_SLAB)
				return false;
			for (uint32_t k = 0; k < 3; k++)
				if (!(piece->low[k] <= piece->high[k]))
					return false;
			if (piece->kind == PACK_WALL) {
				// It stands on the ground or on a piece of either kind; beside it are walls, and it carries a slab.
				if (piece->under != PACK_NONE && (piece->under >= count || piece->under == i))
					return false;
				for (uint32_t k = 0; k < 2; k++)
					if (piece->links[k] != PACK_NONE && (piece->links[k] >= count || own[piece->links[k]].kind != PACK_WALL))
						return false;
				if (piece->links[2] != PACK_NONE && (piece->links[2] >= count || own[piece->links[2]].kind != PACK_SLAB))
					return false;
			} else {
				for (uint32_t k = 0; k < 4; k++)
					if (piece->links[k] != PACK_NONE && (piece->links[k] >= count || own[piece->links[k]].kind != PACK_SLAB))
						return false;
			}
		}
	}
	return true;
}

bool wreck_create(Wreck *wreck, const PackPiece *pieces, uint32_t piece_count, const PackMesh *meshes,
	uint32_t mesh_count, WreckGround ground, void *ground_context, float middle_x, float middle_z)
{
	memset(wreck, 0, sizeof *wreck);
	wreck->pieces = pieces;
	wreck->piece_count = piece_count;
	wreck->ground = ground;
	wreck->ground_context = ground_context;
	wreck->random = 0x9E3779B9u;
	wreck->rubble_x = middle_x - (float)WRECK_RUBBLE_CELLS * WRECK_RUBBLE_CELL * 0.5f;
	wreck->rubble_z = middle_z - (float)WRECK_RUBBLE_CELLS * WRECK_RUBBLE_CELL * 0.5f;
	uint32_t buildings = 0;
	uint32_t most = 1;
	for (uint32_t m = 0; m < mesh_count; m++) {
		buildings += meshes[m].piece_count != 0;
		most = meshes[m].piece_count > most ? meshes[m].piece_count : most;
	}
	const size_t room = piece_count ? piece_count : 1;
	wreck->buildings = calloc(buildings ? buildings : 1, sizeof wreck->buildings[0]);
	wreck->state = calloc(room, sizeof wreck->state[0]);
	wreck->due = calloc(room, sizeof wreck->due[0]);
	wreck->held = calloc(most, sizeof wreck->held[0]);
	wreck->reach = calloc(most, sizeof wreck->reach[0]);
	wreck->queue = calloc(most, sizeof wreck->queue[0]);
	wreck->taken = calloc(room, sizeof wreck->taken[0]);
	wreck->taken_mesh = calloc(room, sizeof wreck->taken_mesh[0]);
	wreck->rubble = calloc((size_t)WRECK_RUBBLE_CELLS * WRECK_RUBBLE_CELLS, 1);
	if (!wreck->buildings || !wreck->state || !wreck->due || !wreck->held || !wreck->reach || !wreck->queue ||
		!wreck->taken || !wreck->taken_mesh || !wreck->rubble) {
		wreck_free(wreck);
		return false;
	}
	for (uint32_t m = 0; m < mesh_count; m++) {
		if (!meshes[m].piece_count)
			continue;
		WreckBuilding *const building = &wreck->buildings[wreck->building_count++];
		building->mesh = m;
		building->first_piece = meshes[m].first_piece;
		building->piece_count = meshes[m].piece_count;
		for (uint32_t k = 0; k < 3; k++) {
			building->low[k] = 1e30f;
			building->high[k] = -1e30f;
		}
		for (uint32_t i = 0; i < building->piece_count; i++) {
			const PackPiece *const piece = &pieces[building->first_piece + i];
			building->footing += piece->kind == PACK_WALL && piece->under == PACK_NONE;
			// A piece of no triangles is nowhere.
			if (!piece->run_count)
				continue;
			for (uint32_t k = 0; k < 3; k++) {
				building->low[k] = piece->low[k] < building->low[k] ? piece->low[k] : building->low[k];
				building->high[k] = piece->high[k] > building->high[k] ? piece->high[k] : building->high[k];
			}
		}
	}
	return true;
}

void wreck_free(Wreck *wreck)
{
	free(wreck->buildings);
	free(wreck->state);
	free(wreck->due);
	free(wreck->held);
	free(wreck->reach);
	free(wreck->queue);
	free(wreck->taken);
	free(wreck->taken_mesh);
	free(wreck->rubble);
	memset(wreck, 0, sizeof *wreck);
}

float wreck_floor(const Wreck *wreck, float x, float z)
{
	const float ground = wreck->ground(wreck->ground_context, x, z);
	const float i = (x - wreck->rubble_x) / WRECK_RUBBLE_CELL;
	const float j = (z - wreck->rubble_z) / WRECK_RUBBLE_CELL;
	if (i < 0.0f || j < 0.0f || i >= (float)WRECK_RUBBLE_CELLS || j >= (float)WRECK_RUBBLE_CELLS)
		return ground;
	return ground + (float)wreck->rubble[(size_t)j * WRECK_RUBBLE_CELLS + (size_t)i] * RUBBLE_STEP;
}

// What of a line from a place along delta lies in a box taken margin larger: where it comes in, 0 to 1.
static bool line_box(Vec3 from, Vec3 delta, const float low[3], const float high[3], float margin, float *enter)
{
	const float f[3] = { from.x, from.y, from.z };
	const float d[3] = { delta.x, delta.y, delta.z };
	float t0 = 0.0f;
	float t1 = 1.0f;
	for (uint32_t k = 0; k < 3; k++) {
		const float lo = low[k] - margin;
		const float hi = high[k] + margin;
		if (fabsf(d[k]) < 1e-7f) {
			if (f[k] < lo || f[k] > hi)
				return false;
			continue;
		}
		float a = (lo - f[k]) / d[k];
		float b = (hi - f[k]) / d[k];
		if (a > b) {
			const float kept = a;
			a = b;
			b = kept;
		}
		t0 = a > t0 ? a : t0;
		t1 = b < t1 ? b : t1;
		if (t0 > t1)
			return false;
	}
	*enter = t0;
	return true;
}

bool wreck_meets(const Wreck *wreck, Vec3 from, Vec3 to, float *along, uint32_t *piece)
{
	const Vec3 delta = vec3_sub(to, from);
	// The box round the line itself, a margin larger: nearly every piece lies outside it, and a few comparisons
	// say so with no division, which matters to a console that asks this of thousands of pieces a frame.
	const float low[3] = { fminf(from.x, to.x) - MARGIN, fminf(from.y, to.y) - MARGIN, fminf(from.z, to.z) - MARGIN };
	const float high[3] = { fmaxf(from.x, to.x) + MARGIN, fmaxf(from.y, to.y) + MARGIN, fmaxf(from.z, to.z) + MARGIN };
	float least = 2.0f;
	uint32_t found = PACK_NONE;
	for (uint32_t b = 0; b < wreck->building_count; b++) {
		const WreckBuilding *const building = &wreck->buildings[b];
		if (building->low[0] > high[0] || building->high[0] < low[0] || building->low[2] > high[2] ||
			building->high[2] < low[2] || building->low[1] > high[1] || building->high[1] < low[1])
			continue;
		float enter;
		if (!line_box(from, delta, building->low, building->high, MARGIN, &enter) || enter >= least)
			continue;
		for (uint32_t i = 0; i < building->piece_count; i++) {
			const uint32_t number = building->first_piece + i;
			const PackPiece *const own = &wreck->pieces[number];
			if (own->low[0] > high[0] || own->high[0] < low[0] || own->low[2] > high[2] || own->high[2] < low[2] ||
				own->low[1] > high[1] || own->high[1] < low[1])
				continue;
			if (wreck->state[number] == WRECK_GONE || !own->run_count)
				continue;
			if (!line_box(from, delta, own->low, own->high, MARGIN, &enter) || enter >= least)
				continue;
			if (own->kind == PACK_WALL) {
				// A wall is flat, and askew to the axes its box is mostly air: where the line crosses the wall itself.
				const Vec3 out = piece_out(own);
				const float facing = vec3_dot(delta, out);
				if (fabsf(facing) < 1e-6f)
					continue;
				const float t = vec3_dot(vec3_sub(piece_centre(own), from), out) / facing;
				if (t < 0.0f || t > 1.0f || t >= least)
					continue;
				const Vec3 p = vec3_add(from, vec3_scale(delta, t));
				if (p.x < own->low[0] - MARGIN || p.x > own->high[0] + MARGIN || p.y < own->low[1] - MARGIN ||
					p.y > own->high[1] + MARGIN || p.z < own->low[2] - MARGIN || p.z > own->high[2] + MARGIN)
					continue;
				enter = t;
			}
			least = enter;
			found = number;
		}
	}
	if (found == PACK_NONE)
		return false;
	*along = least;
	*piece = found;
	return true;
}

// A piece as a flat body: its middle, its own axes (thin along the second) and half its size along each.
static void piece_body(const PackPiece *piece, Vec3 *centre, Vec3 axes[3], Vec3 *half)
{
	*centre = piece_centre(piece);
	const float dx = (piece->high[0] - piece->low[0]) * 0.5f;
	const float dy = (piece->high[1] - piece->low[1]) * 0.5f;
	const float dz = (piece->high[2] - piece->low[2]) * 0.5f;
	if (piece->kind == PACK_WALL) {
		const Vec3 out = piece_out(piece);
		axes[0] = vec3(-out.z, 0.0f, out.x);
		axes[1] = out;
		axes[2] = vec3(0.0f, 1.0f, 0.0f);
		*half = vec3(fabsf(axes[0].x) * dx + fabsf(axes[0].z) * dz, 0.1f, dy);
	} else {
		axes[0] = vec3(1.0f, 0.0f, 0.0f);
		axes[1] = vec3(0.0f, 1.0f, 0.0f);
		axes[2] = vec3(0.0f, 0.0f, 1.0f);
		*half = vec3(dx, dy < 0.08f ? 0.08f : dy > 0.15f ? 0.15f : dy, dz);
	}
	half->x = half->x < 0.15f ? 0.15f : half->x;
	half->z = half->z < 0.15f ? 0.15f : half->z;
}

// Room for one more body: one that is free, or else the one longest at rest. NULL while every one is in flight.
static WreckBody *body_new(Wreck *wreck)
{
	WreckBody *oldest = NULL;
	for (uint32_t i = 0; i < WRECK_BODIES; i++) {
		WreckBody *const body = &wreck->bodies[i];
		if (body->state == WRECK_FREE) {
			oldest = body;
			break;
		}
		if (body->state == WRECK_LIES && (!oldest || body->born < oldest->born))
			oldest = body;
	}
	if (!oldest)
		return NULL;
	memset(oldest, 0, sizeof *oldest);
	oldest->born = wreck->born++;
	return oldest;
}

// A piece goes to wreckage, in so many shards along its length and its height: thrown off from a blast, or let
// fall from where it stood.
static void shards(Wreck *wreck, const PackPiece *piece, bool blasted, Vec3 blast_at, Vec3 push)
{
	if (!piece->run_count)
		return;
	Vec3 centre, axes[3], half;
	piece_body(piece, &centre, axes, &half);
	uint32_t across = half.x > 1.25f ? 2 : 1;
	uint32_t up = half.z > 1.25f ? 2 : 1;
	if (!blasted && across * up > 2)
		up = 1;
	const Vec3 out = piece->kind == PACK_WALL ? axes[1] : vec3(0.0f, 0.0f, 0.0f);
	for (uint32_t j = 0; j < up; j++) {
		for (uint32_t i = 0; i < across; i++) {
			WreckBody *const body = body_new(wreck);
			if (!body)
				return;
			body->state = WRECK_FLIES;
			body->shard = (uint8_t)(wreck->random % PACK_SHARDS);
			body->material = piece->material;
			memcpy(body->tint, piece->tint, sizeof body->tint);
			const float a = (((float)i + 0.5f) / (float)across * 2.0f - 1.0f) * half.x;
			const float b = (((float)j + 0.5f) / (float)up * 2.0f - 1.0f) * half.z;
			body->at = vec3_add(centre, vec3_add(vec3_scale(axes[0], a), vec3_scale(axes[2], b)));
			// Turned its own way in the plane it lay in, and its own size: what breaks doesn't break into tiles.
			const float turn = random_between(wreck, -3.14159f, 3.14159f);
			const float c = cosf(turn), s = sinf(turn);
			body->axes[0] = vec3_add(vec3_scale(axes[0], c), vec3_scale(axes[2], s));
			body->axes[1] = axes[1];
			body->axes[2] = vec3_sub(vec3_scale(axes[2], c), vec3_scale(axes[0], s));
			// No wider either way than the lesser of its share of the piece, so that turned it is no larger than it.
			const float share = fminf(half.x / (float)across, half.z / (float)up);
			body->half = vec3(share * random_between(wreck, 0.6f, 1.15f), half.y, share * random_between(wreck, 0.6f, 1.15f));
			if (blasted) {
				Vec3 away = vec3_sub(body->at, blast_at);
				away.y += 0.4f;
				const float far = vec3_length(away);
				away = far > 0.001f ? vec3_scale(away, 1.0f / far) : vec3(0.0f, 1.0f, 0.0f);
				body->velocity = vec3_add(vec3_scale(away, random_between(wreck, 3.0f, 8.0f)),
					vec3_scale(push, random_between(wreck, 0.4f, 1.0f)));
				body->velocity.y += random_between(wreck, 1.0f, 3.5f);
				body->spin = vec3(random_between(wreck, -7.0f, 7.0f), random_between(wreck, -7.0f, 7.0f),
					random_between(wreck, -7.0f, 7.0f));
			} else {
				// It leans the way it faced as it goes.
				body->velocity = vec3_add(vec3_scale(out, random_between(wreck, 0.2f, 1.3f)),
					vec3(random_between(wreck, -0.4f, 0.4f), 0.0f, random_between(wreck, -0.4f, 0.4f)));
				body->spin = vec3_add(vec3_scale(vec3_cross(vec3(0.0f, 1.0f, 0.0f), out), random_between(wreck, 0.3f, 1.4f)),
					vec3(random_between(wreck, -0.6f, 0.6f), random_between(wreck, -0.6f, 0.6f),
						random_between(wreck, -0.6f, 0.6f)));
			}
		}
	}
}

static void take(Wreck *wreck, const WreckBuilding *building, uint32_t number)
{
	wreck->state[number] = WRECK_GONE;
	wreck->taken[wreck->taken_count] = number;
	wreck->taken_mesh[wreck->taken_count] = building->mesh;
	wreck->taken_count++;
}

uint32_t wreck_blast(Wreck *wreck, Vec3 at, float reach, Vec3 push)
{
	uint32_t went = 0;
	for (uint32_t b = 0; b < wreck->building_count; b++) {
		WreckBuilding *const building = &wreck->buildings[b];
		if (at.x < building->low[0] - reach || at.x > building->high[0] + reach || at.y < building->low[1] - reach ||
			at.y > building->high[1] + reach || at.z < building->low[2] - reach || at.z > building->high[2] + reach)
			continue;
		for (uint32_t i = 0; i < building->piece_count; i++) {
			const uint32_t number = building->first_piece + i;
			const PackPiece *const piece = &wreck->pieces[number];
			if (wreck->state[number] == WRECK_GONE || !piece->run_count)
				continue;
			float far2;
			if (piece->kind == PACK_WALL) {
				// How far from the wall itself: off its face, and past its ends and its head or foot.
				Vec3 centre, axes[3], half;
				piece_body(piece, &centre, axes, &half);
				const Vec3 from = vec3_sub(at, centre);
				const float off = vec3_dot(from, axes[1]);
				const float u = fabsf(vec3_dot(from, axes[0])) - half.x;
				const float v = fabsf(from.y) - half.z;
				far2 = off * off + (u > 0.0f ? u * u : 0.0f) + (v > 0.0f ? v * v : 0.0f);
			} else {
				const float p[3] = { at.x, at.y, at.z };
				far2 = 0.0f;
				for (uint32_t k = 0; k < 3; k++) {
					const float d = p[k] < piece->low[k] ? piece->low[k] - p[k] : p[k] > piece->high[k] ? p[k] - piece->high[k] : 0.0f;
					far2 += d * d;
				}
			}
			if (far2 > reach * reach)
				continue;
			if (wreck->state[number] == WRECK_FALLS)
				building->falling--;
			take(wreck, building, number);
			shards(wreck, piece, true, at, push);
			building->unsettled = true;
			wreck->blasted++;
			went++;
		}
	}
	return went;
}

// Which of a building's standing slabs are held: those the held walls carry, and those that reach one of them
// through the slabs beside them, each no further than it may. Returns how many more are held than were.
static uint32_t hold_slabs(Wreck *wreck, const WreckBuilding *building)
{
	const PackPiece *const pieces = wreck->pieces + building->first_piece;
	const uint8_t *const state = wreck->state + building->first_piece;
	const uint32_t count = building->piece_count;
	uint32_t queued = 0;
	for (uint32_t i = 0; i < count; i++)
		wreck->reach[i] = PACK_NONE;
	for (uint32_t i = 0; i < count; i++) {
		const uint32_t slab = pieces[i].links[2];
		if (pieces[i].kind != PACK_WALL || !wreck->held[i] || state[i] != WRECK_STANDS || slab >= count)
			continue;
		if (pieces[slab].kind == PACK_SLAB && state[slab] == WRECK_STANDS && wreck->reach[slab] == PACK_NONE) {
			wreck->reach[slab] = 0;
			wreck->queue[queued++] = slab;
		}
	}
	// The nearest are come to first, so the first time a slab is come to is by its shortest way.
	for (uint32_t q = 0; q < queued; q++) {
		const uint32_t slab = wreck->queue[q];
		for (uint32_t k = 0; k < 4; k++) {
			const uint32_t beside = pieces[slab].links[k];
			if (beside >= count || pieces[beside].kind != PACK_SLAB || state[beside] != WRECK_STANDS ||
				wreck->reach[beside] != PACK_NONE)
				continue;
			if (pieces[beside].under != PACK_NONE && wreck->reach[slab] + 1 > pieces[beside].under)
				continue;
			wreck->reach[beside] = wreck->reach[slab] + 1;
			wreck->queue[queued++] = beside;
		}
	}
	uint32_t more = 0;
	for (uint32_t i = 0; i < count; i++) {
		if (pieces[i].kind != PACK_SLAB || state[i] != WRECK_STANDS || wreck->held[i])
			continue;
		// A slab no wall led to when it was built is held whatever.
		if (wreck->reach[i] != PACK_NONE || pieces[i].under == PACK_NONE) {
			wreck->held[i] = 1;
			more++;
		}
	}
	return more;
}

// Looks a building over: what of it is held, and sets what isn't to fall, the lower the sooner.
static void settle(Wreck *wreck, WreckBuilding *building)
{
	const PackPiece *const pieces = wreck->pieces + building->first_piece;
	uint8_t *const state = wreck->state + building->first_piece;
	uint8_t *const held = wreck->held;
	const uint32_t count = building->piece_count;
	memset(held, 0, count);
	uint32_t footing = 0;
	for (uint32_t i = 0; i < count; i++)
		footing += pieces[i].kind == PACK_WALL && pieces[i].under == PACK_NONE && state[i] == WRECK_STANDS;
	if (footing * 2 < building->footing && !building->doomed) {
		building->doomed = true;
		wreck->felled++;
	}
	while (!building->doomed) {
		// Walls on the ground, and walls on what is held, from the ground up.
		for (bool more = true; more;) {
			more = false;
			for (uint32_t i = 0; i < count; i++) {
				if (held[i] || state[i] != WRECK_STANDS || pieces[i].kind != PACK_WALL)
					continue;
				const uint32_t under = pieces[i].under;
				if (under == PACK_NONE || (under < count && state[under] == WRECK_STANDS && held[under])) {
					held[i] = 1;
					more = true;
				}
			}
		}
		// A wall with nothing under it hangs between the two beside it where both stand on something.
		bool bridged = false;
		for (uint32_t i = 0; i < count; i++) {
			if (held[i] || state[i] != WRECK_STANDS || pieces[i].kind != PACK_WALL)
				continue;
			const uint32_t a = pieces[i].links[0];
			const uint32_t b = pieces[i].links[1];
			if (a < count && b < count && state[a] == WRECK_STANDS && state[b] == WRECK_STANDS && held[a] == 1 && held[b] == 1) {
				held[i] = 2;
				bridged = true;
			}
		}
		// What stands on a wall that hangs, and then the slabs: each may hold up more walls.
		if (!bridged && !hold_slabs(wreck, building))
			break;
	}
	for (uint32_t i = 0; i < count; i++) {
		if (state[i] != WRECK_STANDS || (held[i] && !building->doomed))
			continue;
		state[i] = WRECK_FALLS;
		const float height = (pieces[i].low[1] + pieces[i].high[1]) * 0.5f - building->low[1];
		wreck->due[building->first_piece + i] = 0.06f + 0.035f * (height > 0.0f ? height : 0.0f) +
			random_between(wreck, 0.0f, 0.18f);
		building->falling++;
	}
}

// A body's axes square to each other and a unit long again.
static void square(WreckBody *body)
{
	body->axes[0] = vec3_normalize(body->axes[0]);
	body->axes[1] = vec3_normalize(
		vec3_sub(body->axes[1], vec3_scale(body->axes[0], vec3_dot(body->axes[0], body->axes[1]))));
	body->axes[2] = vec3_cross(body->axes[0], body->axes[1]);
}

// Lays a body where it is, flat, and counts it into the wreckage on the ground there.
static void lay(Wreck *wreck, WreckBody *body, float bed)
{
	const float sign = body->axes[1].y >= 0.0f ? 1.0f : -1.0f;
	body->axes[1] = vec3(0.0f, sign, 0.0f);
	body->axes[0].y = 0.0f;
	if (vec3_length(body->axes[0]) < 0.001f)
		body->axes[0] = vec3(1.0f, 0.0f, 0.0f);
	square(body);
	body->at.y = bed + body->half.y;
	body->velocity = vec3(0.0f, 0.0f, 0.0f);
	body->spin = vec3(0.0f, 0.0f, 0.0f);
	body->state = WRECK_LIES;
	// The cells its middle covers are that much higher for the next to land on.
	const float ground = wreck->ground(wreck->ground_context, body->at.x, body->at.z);
	float top = (bed - ground + body->half.y * 2.0f) / RUBBLE_STEP;
	top = top > 255.0f ? 255.0f : top;
	float round = (body->half.x < body->half.z ? body->half.x : body->half.z) * 0.8f;
	round = round > 2.5f ? 2.5f : round;
	const int32_t i0 = (int32_t)floorf((body->at.x - round - wreck->rubble_x) / WRECK_RUBBLE_CELL);
	const int32_t i1 = (int32_t)floorf((body->at.x + round - wreck->rubble_x) / WRECK_RUBBLE_CELL);
	const int32_t j0 = (int32_t)floorf((body->at.z - round - wreck->rubble_z) / WRECK_RUBBLE_CELL);
	const int32_t j1 = (int32_t)floorf((body->at.z + round - wreck->rubble_z) / WRECK_RUBBLE_CELL);
	for (int32_t j = j0; j <= j1; j++) {
		for (int32_t i = i0; i <= i1; i++) {
			if (i < 0 || j < 0 || i >= WRECK_RUBBLE_CELLS || j >= WRECK_RUBBLE_CELLS)
				continue;
			uint8_t *const cell = &wreck->rubble[(size_t)j * WRECK_RUBBLE_CELLS + (size_t)i];
			if ((float)*cell < top)
				*cell = (uint8_t)top;
		}
	}
}

static void fly(Wreck *wreck, WreckBody *body, float seconds)
{
	body->age += seconds;
	body->velocity.y -= GRAVITY * seconds;
	body->at = vec3_add(body->at, vec3_scale(body->velocity, seconds));
	for (uint32_t k = 0; k < 3; k++)
		body->axes[k] = vec3_add(body->axes[k], vec3_scale(vec3_cross(body->spin, body->axes[k]), seconds));
	square(body);
	const float bed = wreck_floor(wreck, body->at.x, body->at.z);
	// How far under its middle its lowest corner is.
	const float low = fabsf(body->axes[0].y) * body->half.x + fabsf(body->axes[1].y) * body->half.y +
		fabsf(body->axes[2].y) * body->half.z;
	if (body->at.y - low >= bed) {
		if (body->age > FLIGHT_SECONDS)
			lay(wreck, body, bed);
		return;
	}
	body->at.y = bed + low;
	if (body->velocity.y < 0.0f)
		body->velocity.y *= -0.22f;
	const float grip = 1.0f - 9.0f * seconds;
	body->velocity.x *= grip > 0.0f ? grip : 0.0f;
	body->velocity.z *= grip > 0.0f ? grip : 0.0f;
	// It tips onto whichever of its flat sides is the nearer.
	const float sign = body->axes[1].y >= 0.0f ? 1.0f : -1.0f;
	const Vec3 tip = vec3_cross(vec3_scale(body->axes[1], sign), vec3(0.0f, 1.0f, 0.0f));
	const float ease = 1.0f - 6.0f * seconds;
	body->spin = vec3_add(vec3_scale(body->spin, ease > 0.0f ? ease : 0.0f), vec3_scale(tip, 16.0f * seconds));
	const float speed2 = vec3_dot(body->velocity, body->velocity);
	if ((fabsf(body->axes[1].y) > 0.985f && speed2 < 0.6f && vec3_dot(body->spin, body->spin) < 1.2f) ||
		body->age > FLIGHT_SECONDS)
		lay(wreck, body, bed);
}

void wreck_step(Wreck *wreck, float seconds)
{
	seconds = seconds < 0.0f ? 0.0f : seconds > 0.05f ? 0.05f : seconds;
	// One building looked over a step: a second of arithmetic is long on the console.
	for (uint32_t b = 0; b < wreck->building_count; b++) {
		WreckBuilding *const building = &wreck->buildings[b];
		if (!building->unsettled)
			continue;
		building->unsettled = false;
		settle(wreck, building);
		break;
	}
	for (uint32_t b = 0; b < wreck->building_count; b++) {
		WreckBuilding *const building = &wreck->buildings[b];
		if (!building->falling)
			continue;
		for (uint32_t i = 0; i < building->piece_count; i++) {
			const uint32_t number = building->first_piece + i;
			if (wreck->state[number] != WRECK_FALLS)
				continue;
			wreck->due[number] -= seconds;
			if (wreck->due[number] > 0.0f)
				continue;
			building->falling--;
			take(wreck, building, number);
			shards(wreck, &wreck->pieces[number], false, vec3(0.0f, 0.0f, 0.0f), vec3(0.0f, 0.0f, 0.0f));
			wreck->fallen++;
		}
	}
	for (uint32_t i = 0; i < WRECK_BODIES; i++)
		if (wreck->bodies[i].state == WRECK_FLIES)
			fly(wreck, &wreck->bodies[i], seconds);
}

uint32_t wreck_taken(Wreck *wreck, const uint32_t **pieces, const uint32_t **meshes)
{
	const uint32_t count = wreck->taken_count;
	*pieces = wreck->taken;
	*meshes = wreck->taken_mesh;
	wreck->taken_count = 0;
	return count;
}

uint32_t wreck_standing(const Wreck *wreck, uint32_t building)
{
	uint32_t standing = 0;
	if (building >= wreck->building_count)
		return 0;
	for (uint32_t i = 0; i < wreck->buildings[building].piece_count; i++)
		standing += wreck->state[wreck->buildings[building].first_piece + i] != WRECK_GONE;
	return standing;
}

uint32_t wreck_flying(const Wreck *wreck)
{
	uint32_t flying = 0;
	for (uint32_t i = 0; i < WRECK_BODIES; i++)
		flying += wreck->bodies[i].state == WRECK_FLIES;
	return flying;
}
