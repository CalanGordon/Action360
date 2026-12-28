// What breaks, tried here before the console has to: the rules of src/wreck.c, the console's own, run on the map's
// own buildings. A building nobody touched must lose nothing; one small hit must stay a hole; and a building with the
// walls it stands on gone must come down whole, its wreckage at rest. Then a house and a larger building are hit as
// the gun would hit them, for the previews to draw: the console is the only other place the damage can be seen.

#include "bake.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/world.h"
#include "../src/wreck.h"

Hurt hurts[HURTS];
uint32_t hurt_count;

// A shell's burst, as src/main.c has it.
static const float BLAST_REACH = 2.0f;
static const float BLAST_PUSH = 5.0f;
// A hit that takes one piece and no more.
static const float SMALL = 0.3f;

static float (*land)(float x, float z);
static PackPiece *records;
static PackMesh *mesh_records;
static uint32_t record_count;
static Wreck wreck;

static float ground(void *context, float x, float z)
{
	(void)context;
	return land(x, z);
}

static Vec3 middle(const PackPiece *piece)
{
	return vec3((piece->low[0] + piece->high[0]) * 0.5f, (piece->low[1] + piece->high[1]) * 0.5f,
		(piece->low[2] + piece->high[2]) * 0.5f);
}

static void begin(void)
{
	if (!wreck_create(&wreck, records, record_count, mesh_records, mesh_count, ground, NULL, WORLD_SIZE * 0.5f,
			WORLD_SIZE * 0.5f))
		fail("no memory to try what breaks");
}

static void run(float seconds)
{
	for (float at = 0.0f; at < seconds; at += 1.0f / 30.0f)
		wreck_step(&wreck, 1.0f / 30.0f);
}

// Whether a piece is a wall the building stands on.
static bool footing(uint32_t number)
{
	const PackPiece *const piece = &records[number];
	return piece->kind == PACK_WALL && piece->under == PACK_NONE && piece->run_count;
}

// Whether a wall can be seen from the open: nothing stands between it and a place some way out from it, where *eye
// is then put.
static bool in_view(uint32_t number, float back, Vec3 *eye)
{
	const PackPiece *const piece = &records[number];
	const Vec3 at = middle(piece);
	const Vec3 out = vec3(piece->out[0], 0.0f, piece->out[2]);
	Vec3 from = vec3_add(at, vec3_scale(out, back));
	if (from.x < 8.0f || from.z < 8.0f || from.x > WORLD_SIZE - 8.0f || from.z > WORLD_SIZE - 8.0f)
		return false;
	from.y = land(from.x, from.z) + 1.7f;
	float along = 0.0f;
	uint32_t met = 0;
	if (!wreck_meets(&wreck, from, vec3_sub(at, vec3_scale(out, 0.5f)), &along, &met) || met != number)
		return false;
	*eye = from;
	return true;
}

// The piece some bays along a wall from another, as far as the wall goes.
static uint32_t along_wall(uint32_t first, uint32_t number, uint32_t way, uint32_t bays)
{
	for (uint32_t i = 0; i < bays; i++) {
		const uint32_t next = records[number].links[way];
		if (next == PACK_NONE)
			break;
		number = first + next;
	}
	return number;
}

// Hits a building as the gun would, at a wall and then along it, and keeps what is left for a picture.
static void hit(uint32_t building_number, uint32_t number, Vec3 eye, uint32_t shots, float lift)
{
	const WreckBuilding *const building = &wreck.buildings[building_number];
	const Mesh *const mesh = meshes[building->mesh];
	const PackPiece *const piece = &records[number];
	const Vec3 push = vec3(-piece->out[0] * BLAST_PUSH, 0.0f, -piece->out[2] * BLAST_PUSH);
	const uint32_t whole = wreck_standing(&wreck, building_number);
	const uint32_t blasted_before = wreck.blasted, fallen_before = wreck.fallen;
	for (uint32_t s = 0; s < shots; s++) {
		// The first at the wall in view, the next two bays along one way, the third two the other way.
		const uint32_t target = s == 0 ? number : along_wall(building->first_piece, number, s % 2, 2);
		Vec3 at = middle(&records[target]);
		at.y += s == 1 ? lift : 0.0f;
		(void)wreck_blast(&wreck, at, BLAST_REACH, push);
		run(1.5f);
	}
	run(8.0f);
	Hurt *const hurt = &hurts[hurt_count++];
	memset(hurt, 0, sizeof *hurt);
	hurt->mesh = mesh;
	hurt->gone = need(mesh->piece_count + 1);
	memset(hurt->gone, 0, mesh->piece_count + 1);
	for (uint32_t i = 0; i < building->piece_count; i++)
		hurt->gone[i + 1] = wreck.state[building->first_piece + i] == WRECK_GONE;
	hurt->eye = vec3(eye.x, eye.y + 1.3f, eye.z);
	hurt->target = vec3_add(middle(piece), vec3(0.0f, 1.0f, 0.0f));
	for (uint32_t i = 0; i < WRECK_BODIES && hurt->shard_count < HURT_SHARDS; i++) {
		const WreckBody *const body = &wreck.bodies[i];
		if (body->state == WRECK_FREE)
			continue;
		HurtShard *const shard = &hurt->shards[hurt->shard_count++];
		shard->shard = body->shard % PACK_SHARDS;
		shard->material = body->material;
		memcpy(shard->tint, body->tint, sizeof shard->tint);
		// As src/main.c lays a shard: its rows are the body's axes, each as long as the body is along it.
		const float at[3] = { body->at.x, body->at.y, body->at.z };
		const float size[3] = { body->half.x * 2.0f, body->half.y * 2.0f, body->half.z * 2.0f };
		for (uint32_t k = 0; k < 3; k++) {
			const float axis[3] = { body->axes[k].x, body->axes[k].y, body->axes[k].z };
			for (uint32_t r = 0; r < 3; r++)
				shard->rows[r][k] = axis[r] * size[k];
		}
		for (uint32_t r = 0; r < 3; r++)
			shard->rows[r][3] = at[r];
	}
	printf("bake: %s, %u pieces, hit %u times as the gun hits: %u pieces break and %u more fall, %u stand; %u shards lie "
		   "and %u still fly\n",
		mesh->name, (unsigned)whole, (unsigned)shots, (unsigned)(wreck.blasted - blasted_before),
		(unsigned)(wreck.fallen - fallen_before), (unsigned)wreck_standing(&wreck, building_number),
		(unsigned)hurt->shard_count, (unsigned)wreck_flying(&wreck));
}

// Finds a building to hit, of a kind, with a wall in view, and hits it.
static void hit_one(bool house, float back, uint32_t shots, float lift)
{
	begin();
	for (uint32_t b = 0; b < wreck.building_count; b++) {
		const WreckBuilding *const building = &wreck.buildings[b];
		const bool is_house = strncmp(meshes[building->mesh]->name, "house_", 6) == 0;
		if (is_house != house || (!house && (building->piece_count < 250 || building->high[1] - building->low[1] < 7.0f)))
			continue;
		for (uint32_t i = 0; i < building->piece_count; i++) {
			const uint32_t number = building->first_piece + i;
			const PackPiece *const piece = &records[number];
			Vec3 eye;
			// A bay with wall both ways along it, so the hits along the wall land on it.
			if (!footing(number) || piece->links[0] == PACK_NONE || piece->links[1] == PACK_NONE || !in_view(number, back, &eye))
				continue;
			hit(b, number, eye, shots, lift);
			wreck_free(&wreck);
			return;
		}
	}
	wreck_free(&wreck);
	printf("bake: no %s has a wall in view from %.0f m to hit for a picture\n", house ? "house" : "larger building",
		(double)back);
}

uint32_t trial_run(float (*height)(float x, float z))
{
	land = height;
	// The pieces as the pack has them, but for where their triangles are.
	mesh_records = need((mesh_count ? mesh_count : 1) * sizeof mesh_records[0]);
	memset(mesh_records, 0, (mesh_count ? mesh_count : 1) * sizeof mesh_records[0]);
	record_count = 0;
	for (uint32_t m = 0; m < mesh_count; m++) {
		mesh_records[m].first_piece = record_count;
		mesh_records[m].piece_count = meshes[m]->piece_count;
		record_count += meshes[m]->piece_count;
	}
	records = need((record_count ? record_count : 1) * sizeof records[0]);
	for (uint32_t m = 0; m < mesh_count; m++) {
		const Mesh *const mesh = meshes[m];
		uint32_t next_run = 0;
		for (uint32_t i = 0; i < mesh->piece_count; i++) {
			PackPiece *const record = &records[mesh_records[m].first_piece + i];
			mesh_piece_record(mesh, i, record);
			while (next_run < mesh->run_count && mesh->runs[next_run].piece == i + 1) {
				next_run++;
				record->run_count++;
			}
		}
	}
	uint32_t failed = 0;
	if (!wreck_sound(records, record_count, mesh_records, mesh_count)) {
		printf("bake: TRIAL FAILED: the buildings' pieces don't name each other soundly\n");
		return 1;
	}

	// Untouched: every building looked over as if something of it had gone.
	begin();
	const uint32_t buildings = wreck.building_count;
	uint32_t *const whole = need((buildings ? buildings : 1) * sizeof whole[0]);
	uint32_t groundless = 0;
	for (uint32_t b = 0; b < buildings; b++) {
		whole[b] = wreck_standing(&wreck, b);
		groundless += wreck.buildings[b].footing == 0;
		wreck.buildings[b].unsettled = true;
	}
	run((float)buildings / 30.0f + 6.0f);
	uint32_t shaky = 0;
	for (uint32_t b = 0; b < buildings; b++) {
		const uint32_t standing = wreck_standing(&wreck, b);
		if (standing == whole[b])
			continue;
		if (shaky++ < 6)
			printf("bake: TRIAL FAILED: %s loses %u of its %u pieces with nothing done to it\n",
				meshes[wreck.buildings[b].mesh]->name, (unsigned)(whole[b] - standing), (unsigned)whole[b]);
	}
	failed += shaky != 0;
	wreck_free(&wreck);

	// One small hit at a wall a building stands on, tried at two of its walls.
	uint32_t hits = 0, clean = 0, most = 0, most_of = 0, wide = 0;
	uint64_t lost_in_all = 0;
	const char *most_name = "none";
	for (uint32_t b = 0; b < buildings; b++) {
		for (uint32_t which = 0; which < 2; which++) {
			begin();
			const WreckBuilding *const building = &wreck.buildings[b];
			uint32_t chosen = PACK_NONE;
			uint32_t seen = 0;
			for (uint32_t i = 0; i < building->piece_count && chosen == PACK_NONE; i++)
				if (footing(building->first_piece + i) && seen++ == which * (building->footing / 2))
					chosen = building->first_piece + i;
			if (chosen == PACK_NONE || (which && building->footing < 2)) {
				wreck_free(&wreck);
				continue;
			}
			const uint32_t broke = wreck_blast(&wreck, middle(&records[chosen]), SMALL, vec3(0.0f, 0.0f, 0.0f));
			run(5.0f);
			const uint32_t gone = whole[b] - wreck_standing(&wreck, b);
			const uint32_t lost = gone > broke ? gone - broke : 0;
			hits++;
			clean += lost == 0;
			lost_in_all += lost;
			if (lost > most) {
				most = lost;
				most_of = whole[b];
				most_name = meshes[building->mesh]->name;
			}
			// A building of some size that mostly comes down from one small hit isn't held together as it should be.
			if (building->footing >= 8 && (lost + broke) * 2 > whole[b]) {
				if (wide++ < 6)
					printf("bake: TRIAL FAILED: one small hit at %s brings down %u of its %u pieces\n",
						meshes[building->mesh]->name, (unsigned)(lost + broke), (unsigned)whole[b]);
			}
			wreck_free(&wreck);
		}
	}
	failed += wide != 0;

	// Every wall a building stands on gone: all of it must come down, and its wreckage come to rest.
	uint32_t felled = 0, tried = 0, stuck = 0;
	uint64_t lying_in_all = 0;
	for (uint32_t b = 0; b < buildings; b++) {
		begin();
		const WreckBuilding *const building = &wreck.buildings[b];
		if (!building->footing) {
			wreck_free(&wreck);
			continue;
		}
		tried++;
		for (uint32_t i = 0; i < building->piece_count; i++) {
			const uint32_t number = building->first_piece + i;
			if (footing(number) && wreck.state[number] == WRECK_STANDS)
				(void)wreck_blast(&wreck, middle(&records[number]), SMALL, vec3(0.0f, 0.0f, 0.0f));
		}
		run(30.0f);
		const uint32_t left = wreck_standing(&wreck, b);
		const uint32_t flying = wreck_flying(&wreck);
		uint32_t lying = 0;
		bool rested = true;
		for (uint32_t i = 0; i < WRECK_BODIES; i++) {
			const WreckBody *const body = &wreck.bodies[i];
			if (body->state == WRECK_FREE)
				continue;
			lying++;
			const float bed = land(body->at.x, body->at.z);
			rested = rested && body->at.y > bed - 0.05f && body->at.y < bed + 8.0f;
		}
		lying_in_all += lying;
		if (left == 0 && flying == 0 && rested && lying > 0) {
			felled++;
		} else if (stuck++ < 6) {
			printf("bake: TRIAL FAILED: %s with the walls it stands on gone leaves %u of %u pieces standing, %u shards in "
				   "flight, %u lying%s\n",
				meshes[building->mesh]->name, (unsigned)left, (unsigned)whole[b], (unsigned)flying, (unsigned)lying,
				rested ? "" : ", some of them off the ground");
		}
		wreck_free(&wreck);
	}
	failed += stuck != 0;
	printf("bake: what breaks, tried on %u buildings of %u pieces: left alone, %u lose anything; of %u small hits at a "
		   "wall on the ground %u take nothing else with them, the rest %.1f pieces each, and the most is %u of %u "
		   "(%s); with the walls they stand on gone %u of %u come down whole, leaving %.0f shards each; %u stand on no "
		   "wall of their own\n",
		(unsigned)buildings, (unsigned)record_count, (unsigned)shaky, (unsigned)hits, (unsigned)clean,
		hits > clean ? (double)lost_in_all / (double)(hits - clean) : 0.0, (unsigned)most, (unsigned)most_of, most_name,
		(unsigned)felled, (unsigned)tried, tried ? (double)lying_in_all / (double)tried : 0.0, (unsigned)groundless);
	free(whole);

	// For the previews: a house hit once, a house hit three times, and a larger building hit twice, the second a
	// storey up.
	hit_one(true, 13.0f, 1, 0.0f);
	hit_one(true, 13.0f, 3, 0.0f);
	hit_one(false, 24.0f, 2, 3.0f);
	return failed;
}
