// Smoke and dust (smoke.h): the puffs, what makes them, how they move, and which of them a frame draws.

#include "smoke.h"

#include <math.h>
#include <string.h>

#define PI 3.14159265f

// How fast a puff takes up the air's own movement, a share a second, and how fast its heat's lift dies away.
static const float PULL = 1.6f;
static const float LIFT_FADES = 0.18f;
// How near the eye a puff starts to go, and over how far, metres: a picture can't be flown through.
static const float EYE_NEAR = 0.3f;
static const float EYE_FADE = 1.2f;
// How far off puffs are told apart by distance, to draw the farthest first, metres.
static const float SORT_REACH = 2400.0f;

static float random_unit(Smoke *smoke)
{
	smoke->random ^= smoke->random << 13;
	smoke->random ^= smoke->random >> 17;
	smoke->random ^= smoke->random << 5;
	return (float)(smoke->random >> 8) / 16777216.0f;
}

static float random_between(Smoke *smoke, float low, float high)
{
	return low + (high - low) * random_unit(smoke);
}

// A unit vector level with the ground, any way round.
static Vec3 random_round(Smoke *smoke)
{
	const float way = random_between(smoke, -PI, PI);
	return vec3(cosf(way), 0.0f, sinf(way));
}

static float clamp01(float x)
{
	return x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x;
}

void smoke_start(Smoke *smoke, Vec3 wind, SmokeGround ground, void *ground_context)
{
	memset(smoke, 0, sizeof *smoke);
	smoke->random = 0x51f15e7du;
	smoke->wind = wind;
	smoke->ground = ground;
	smoke->ground_context = ground_context;
}

// A place for a new puff: a free one, looked for from where the last was found; failing one, the puff nearest its
// end among those passed.
static SmokePuff *puff_new(Smoke *smoke)
{
	enum { TRIES = 96 };
	SmokePuff *chosen = NULL;
	float most = -1.0f;
	uint32_t passed = TRIES;
	for (uint32_t tried = 0; tried < TRIES; tried++) {
		SmokePuff *const puff = &smoke->puffs[(smoke->next + tried) % SMOKE_PUFFS];
		if (!puff->live) {
			chosen = puff;
			passed = tried + 1;
			break;
		}
		const float spent = puff->age / puff->life;
		if (spent > most) {
			most = spent;
			chosen = puff;
		}
	}
	smoke->next = (smoke->next + passed) % SMOKE_PUFFS;
	memset(chosen, 0, sizeof *chosen);
	chosen->live = true;
	chosen->rank = smoke->made++;
	chosen->shape = (uint8_t)((smoke->random >> 9) % SMOKE_SHAPES);
	chosen->turn = random_between(smoke, -PI, PI);
	chosen->spin = random_between(smoke, -0.25f, 0.25f);
	const Vec3 wander = vec3_scale(random_round(smoke), random_between(smoke, 0.15f, 0.6f));
	chosen->wander_x = wander.x;
	chosen->wander_z = wander.z;
	chosen->rise = 0.12f;
	chosen->grow_slows = 0.35f;
	chosen->clear = 0.3f;
	chosen->whole = 1.0f;
	// Not yet worked out.
	chosen->lit = -1.0f;
	chosen->glow_fade = 6.0f;
	chosen->life = 1.0f;
	return chosen;
}

static void paint(Smoke *smoke, SmokePuff *puff, const float colour[3], float low, float high)
{
	const float shade = random_between(smoke, low, high);
	for (uint32_t k = 0; k < 3; k++)
		puff->colour[k] = clamp01(colour[k] * shade);
}

void smoke_burst(Smoke *smoke, Vec3 at, Vec3 away, const float dust[3])
{
	static const float FLASH[3] = { 0.55f, 0.5f, 0.45f };
	static const float SOOT[3] = { 1.0f, 0.97f, 0.93f };
	// The flash: bright, large at once, and gone in a fifth of a second.
	SmokePuff *const flash = puff_new(smoke);
	flash->at = vec3_add(at, vec3_scale(away, 0.5f));
	flash->size = flash->size_made = 3.0f;
	flash->grow = 16.0f;
	flash->life = 0.2f;
	flash->thick = 3.0f;
	flash->rise = 0.01f;
	flash->glow = 8.0f;
	flash->glow_fade = 4.0f;
	flash->clear = 0.0f;
	// One puff, for a moment: never one of four.
	flash->whole = 1000.0f;
	paint(smoke, flash, FLASH, 1.0f, 1.0f);
	// Dark smoke, thrown out fast and soon slowed, which its heat then lifts; lit by the flash for a moment.
	for (uint32_t i = 0; i < 7; i++) {
		SmokePuff *const puff = puff_new(smoke);
		puff->at = vec3_add(vec3_add(at, vec3_scale(away, random_between(smoke, 0.2f, 1.2f))),
			vec3(random_between(smoke, -0.6f, 0.6f), random_between(smoke, -0.2f, 0.6f), random_between(smoke, -0.6f, 0.6f)));
		puff->velocity = vec3_add(vec3_scale(away, random_between(smoke, 1.5f, 4.0f)),
			vec3_scale(random_round(smoke), random_between(smoke, 0.0f, 2.0f)));
		puff->velocity.y += random_between(smoke, 0.8f, 2.5f);
		puff->size = puff->size_made = random_between(smoke, 1.4f, 2.2f);
		puff->grow = random_between(smoke, 5.0f, 7.0f);
		puff->grow_slows = 1.4f;
		puff->life = random_between(smoke, 4.5f, 7.5f);
		puff->thick = random_between(smoke, 4.0f, 6.0f);
		puff->whole = 3.0f;
		puff->lift = random_between(smoke, 1.8f, 3.0f);
		puff->glow = random_between(smoke, 0.6f, 1.4f);
		puff->glow_fade = 4.0f;
		paint(smoke, puff, SOOT, 0.3f, 0.42f);
	}
	// Dust of what was hit, thrown off round the burst.
	for (uint32_t i = 0; i < 10; i++) {
		SmokePuff *const puff = puff_new(smoke);
		puff->at = vec3_add(at,
			vec3(random_between(smoke, -0.5f, 0.5f), random_between(smoke, -0.2f, 0.5f), random_between(smoke, -0.5f, 0.5f)));
		puff->velocity = vec3_add(vec3_scale(random_round(smoke), random_between(smoke, 3.0f, 8.0f)),
			vec3_scale(away, random_between(smoke, 0.5f, 3.0f)));
		puff->velocity.y += random_between(smoke, 0.5f, 3.0f);
		puff->size = puff->size_made = random_between(smoke, 1.2f, 2.0f);
		puff->grow = random_between(smoke, 4.0f, 6.0f);
		puff->grow_slows = 1.2f;
		puff->life = random_between(smoke, 3.5f, 6.5f);
		puff->thick = random_between(smoke, 2.0f, 3.5f);
		puff->whole = 3.0f;
		paint(smoke, puff, dust, 0.85f, 1.05f);
	}
}

void smoke_dust(Smoke *smoke, Vec3 at, Vec3 half, Vec3 drift, const float dust[3], uint32_t puffs)
{
	for (uint32_t i = 0; i < puffs; i++) {
		SmokePuff *const puff = puff_new(smoke);
		puff->at = vec3_add(at, vec3(random_between(smoke, -1.0f, 1.0f) * half.x, random_between(smoke, -1.0f, 1.0f) * half.y,
			random_between(smoke, -1.0f, 1.0f) * half.z));
		puff->velocity = vec3_add(vec3_scale(drift, random_between(smoke, 0.4f, 1.0f)),
			vec3_scale(random_round(smoke), random_between(smoke, 0.2f, 1.2f)));
		puff->velocity.y += random_between(smoke, -0.3f, 0.6f);
		puff->size = puff->size_made = random_between(smoke, 1.4f, 2.4f);
		puff->grow = random_between(smoke, 1.4f, 2.2f);
		puff->grow_slows = 0.4f;
		puff->life = random_between(smoke, 6.0f, 10.0f);
		puff->thick = random_between(smoke, 1.4f, 2.4f);
		puff->rise = 0.35f;
		paint(smoke, puff, dust, 0.85f, 1.05f);
	}
}

// A place for a new source: a free one, or failing one the source with the least time left.
static SmokeSource *source_new(Smoke *smoke)
{
	SmokeSource *chosen = &smoke->sources[0];
	for (uint32_t i = 0; i < SMOKE_SOURCES; i++) {
		SmokeSource *const source = &smoke->sources[i];
		if (!source->live) {
			chosen = source;
			break;
		}
		if (source->left < chosen->left)
			chosen = source;
	}
	memset(chosen, 0, sizeof *chosen);
	chosen->live = true;
	return chosen;
}

void smoke_shell(Smoke *smoke, Vec3 at, float wait)
{
	SmokeSource *const source = source_new(smoke);
	source->kind = SMOKE_SHELL;
	source->at = at;
	source->wait = wait > 0.0f ? wait : 0.0001f;
	source->left = 20.0f;
}

void smoke_screen(Smoke *smoke, Vec3 from, float facing)
{
	enum { SHELLS = 6 };
	// How far off the middle ones land, metres, and how wide the fan is, radians either way.
	static const float THROW = 30.0f;
	static const float FAN = 0.62f;
	for (uint32_t i = 0; i < SHELLS; i++) {
		const float side = (float)i / (float)(SHELLS - 1) * 2.0f - 1.0f;
		const float way = facing + side * FAN;
		// The outer ones land a little nearer: the fan is a curve about the tank.
		const float out = THROW * (1.0f - 0.14f * fabsf(side));
		Vec3 at = vec3(from.x + cosf(way) * out, from.y, from.z + sinf(way) * out);
		if (smoke->ground)
			at.y = smoke->ground(smoke->ground_context, at.x, at.z);
		// They land one after another, in no order.
		smoke_shell(smoke, at, 0.55f + 0.07f * (float)(i * 5 % SHELLS));
	}
}

void smoke_fire(Smoke *smoke, Vec3 at, float wide, float wait, float seconds)
{
	SmokeSource *const source = source_new(smoke);
	source->kind = SMOKE_FIRE;
	source->at = at;
	source->wide = wide;
	source->wait = wait;
	source->left = seconds;
}

void smoke_puff(Smoke *smoke, Vec3 at, float size, const float colour[3])
{
	SmokePuff *const puff = puff_new(smoke);
	puff->at = at;
	puff->size = puff->size_made = size;
	puff->life = 60.0f;
	puff->thick = 6.0f;
	puff->whole = 1000.0f;
	puff->rise = 0.0f;
	puff->wander_x = 0.0f;
	puff->wander_z = 0.0f;
	puff->spin = 0.0f;
	puff->turn = 0.0f;
	puff->clear = -1000.0f;
	paint(smoke, puff, colour, 1.0f, 1.0f);
}

// One puff of a smoke shell's smoke: pale, thick, slow to thin; quick is the first of it, as the shell bursts.
static SmokePuff *shell_puff(Smoke *smoke, const SmokeSource *source, bool quick)
{
	static const float PALE[3] = { 0.86f, 0.86f, 0.84f };
	SmokePuff *const puff = puff_new(smoke);
	puff->at = vec3_add(source->at, vec3_scale(random_round(smoke), random_between(smoke, 0.0f, 1.0f)));
	puff->at.y += quick ? random_between(smoke, 0.6f, 2.0f) : 0.6f;
	// The shell's own burst throws its first smoke out and up, a cloud at once; what follows wells up from where it lies.
	puff->velocity = vec3_scale(random_round(smoke), quick ? random_between(smoke, 2.0f, 6.0f) : random_between(smoke, 0.4f, 1.8f));
	puff->velocity.y = quick ? random_between(smoke, 2.0f, 7.0f) : random_between(smoke, 0.3f, 1.2f);
	puff->size = puff->size_made = quick ? random_between(smoke, 2.4f, 3.2f) : random_between(smoke, 2.2f, 3.0f);
	puff->grow = quick ? random_between(smoke, 4.0f, 5.5f) : random_between(smoke, 1.6f, 2.2f);
	puff->grow_slows = quick ? 1.0f : 0.3f;
	puff->life = random_between(smoke, 16.0f, 22.0f);
	puff->thick = random_between(smoke, 7.0f, 10.0f);
	puff->rise = quick ? 0.12f : 0.5f;
	puff->lift = random_between(smoke, 0.5f, 1.4f);
	paint(smoke, puff, PALE, 0.93f, 1.0f);
	return puff;
}

// One puff of a fire's smoke, dark and rising, or a flame at its foot.
static SmokePuff *fire_puff(Smoke *smoke, const SmokeSource *source, bool flame)
{
	static const float SOOT[3] = { 1.0f, 0.96f, 0.9f };
	SmokePuff *const puff = puff_new(smoke);
	puff->at = vec3_add(source->at, vec3_scale(random_round(smoke), random_between(smoke, 0.0f, source->wide * 0.5f)));
	if (flame) {
		// A flame is a puff with light of its own, which is soot once that has gone.
		puff->at.y += random_between(smoke, 0.3f, 1.0f);
		puff->velocity = vec3(0.0f, random_between(smoke, 1.0f, 2.5f), 0.0f);
		puff->size = puff->size_made = random_between(smoke, 1.2f, 2.0f);
		puff->grow = 1.0f;
		puff->life = random_between(smoke, 0.5f, 0.9f);
		puff->thick = 3.0f;
		puff->whole = 3.0f;
		puff->rise = 0.08f;
		puff->lift = 3.0f;
		puff->glow = random_between(smoke, 3.5f, 5.5f);
		puff->glow_fade = 2.2f;
		puff->clear = 0.4f;
		paint(smoke, puff, SOOT, 0.32f, 0.4f);
		return puff;
	}
	puff->at.y += random_between(smoke, 0.8f, 2.0f);
	puff->velocity = vec3_scale(random_round(smoke), random_between(smoke, 0.0f, 0.6f));
	puff->velocity.y = random_between(smoke, 1.0f, 2.0f);
	puff->size = puff->size_made = random_between(smoke, 2.0f, 3.0f);
	puff->grow = random_between(smoke, 1.3f, 2.0f);
	puff->grow_slows = 0.22f;
	puff->life = random_between(smoke, 14.0f, 20.0f);
	puff->thick = random_between(smoke, 6.0f, 9.0f);
	puff->rise = 0.6f;
	puff->lift = random_between(smoke, 3.0f, 4.5f);
	puff->glow = random_between(smoke, 0.5f, 1.2f);
	puff->glow_fade = 1.5f;
	paint(smoke, puff, SOOT, 0.28f, 0.4f);
	return puff;
}

void smoke_step(Smoke *smoke, float seconds)
{
	seconds = seconds < 0.0f ? 0.0f : seconds > 0.05f ? 0.05f : seconds;
	for (uint32_t i = 0; i < SMOKE_SOURCES; i++) {
		SmokeSource *const source = &smoke->sources[i];
		if (!source->live)
			continue;
		if (source->wait > 0.0f) {
			source->wait -= seconds;
			if (source->wait > 0.0f)
				continue;
			// It lands, and bursts.
			if (source->kind == SMOKE_SHELL)
				for (uint32_t n = 0; n < 14; n++)
					shell_puff(smoke, source, true)->rank = source->made++;
		}
		source->left -= seconds;
		if (source->left <= 0.0f) {
			source->live = false;
			continue;
		}
		source->owed += (source->kind == SMOKE_SHELL ? 5.0f : 12.0f) * seconds;
		while (source->owed >= 1.0f) {
			source->owed -= 1.0f;
			// Each source counts its own puffs, so that under the two radii its own take turns to go and to grow; a
			// fire gives off two flames to each puff of smoke, and its smoke takes its own turns.
			const uint32_t made = source->made++;
			if (source->kind == SMOKE_SHELL)
				shell_puff(smoke, source, false)->rank = made;
			else
				fire_puff(smoke, source, made % 3 != 0)->rank = made / 3;
		}
	}
	const float pull = PULL * seconds < 1.0f ? PULL * seconds : 1.0f;
	// The ground is asked about a quarter of the puffs a step, each in its turn: a puff sinks little in four steps.
	const uint32_t turn = smoke->steps++;
	for (uint32_t i = 0; i < SMOKE_PUFFS; i++) {
		SmokePuff *const puff = &smoke->puffs[i];
		if (!puff->live)
			continue;
		puff->age += seconds;
		if (puff->age >= puff->life) {
			puff->live = false;
			continue;
		}
		// Its own wandering goes slowly round, one way or the other.
		const float round = (puff->rank & 1 ? 0.5f : -0.5f) * seconds;
		puff->wander_x -= puff->wander_z * round;
		puff->wander_z += puff->wander_x * round;
		puff->velocity.x += (smoke->wind.x + puff->wander_x - puff->velocity.x) * pull;
		puff->velocity.z += (smoke->wind.z + puff->wander_z - puff->velocity.z) * pull;
		puff->velocity.y += (smoke->wind.y + puff->lift - puff->velocity.y) * pull;
		puff->lift *= 1.0f - LIFT_FADES * seconds;
		puff->at = vec3_add(puff->at, vec3_scale(puff->velocity, seconds));
		puff->size += puff->grow * seconds;
		puff->grow *= 1.0f - puff->grow_slows * seconds;
		puff->turn += puff->spin * seconds;
		const float fade = 1.0f - puff->glow_fade * seconds;
		puff->glow *= fade > 0.0f ? fade : 0.0f;
		if (smoke->ground && ((i + turn) & 3) == 0) {
			const float bed = smoke->ground(smoke->ground_context, puff->at.x, puff->at.z) + puff->size * puff->clear;
			if (puff->at.y < bed) {
				puff->at.y = bed;
				puff->velocity.y = puff->velocity.y < 0.0f ? 0.0f : puff->velocity.y;
			}
		}
	}
}

uint32_t smoke_count(const Smoke *smoke)
{
	uint32_t count = 0;
	for (uint32_t i = 0; i < SMOKE_PUFFS; i++)
		count += smoke->puffs[i].live;
	return count;
}

// How deep a puff's smoke is to look through, through its middle, as it now is: it comes up quickly, thins as it
// grows, and goes over the last part of its time.
static float puff_deep(const SmokePuff *puff)
{
	const float in = puff->age < puff->rise ? puff->age / puff->rise : 1.0f;
	const float left = (puff->life - puff->age) / (0.45f * puff->life);
	const float out = left < 1.0f ? left * left : 1.0f;
	// The same smoke over more ground: how deep it is falls by the square of how far across it is.
	const float ratio = puff->size_made / puff->size;
	return puff->thick * ratio * ratio * in * out;
}

// How far from a puff's middle it stops the light, as a share of its size: its picture's cloud is that wide.
static const float SHADE_REACH = 0.4f;
// How much of a depth of smoke the sun's light loses in it, light scattered aside in smoke mostly finding its way on;
// and the least that reaches anywhere in a cloud, by being scattered about it.
static const float SHADE_TAKES = 0.55f;
static const float SHADE_FLOOR = 0.1f;

// What each puff in the air is to the light: where, how wide (as 1 over its reach, and over that squared), how deep,
// and which puff it is.
static float shade_places[SMOKE_PUFFS][3];
static float shade_near[SMOKE_PUFFS];
static float shade_narrow[SMOKE_PUFFS];
static float shade_deeps[SMOKE_PUFFS];
static uint16_t shade_which[SMOKE_PUFFS];

// How much of the sun's light reaches the nth of count puffs through the others.
static float shade_reaching(uint32_t n, uint32_t count, Vec3 to_sun)
{
	const float x = shade_places[n][0], y = shade_places[n][1], z = shade_places[n][2];
	float in_way = 0.0f;
	for (uint32_t m = 0; m < count; m++) {
		const float dx = shade_places[m][0] - x, dy = shade_places[m][1] - y, dz = shade_places[m][2] - z;
		// How far toward the sun the other is, and how far off the line to it.
		const float along = dx * to_sun.x + dy * to_sun.y + dz * to_sun.z;
		if (along <= 0.0f)
			continue;
		const float share = 1.0f - (dx * dx + dy * dy + dz * dz - along * along) * shade_narrow[m];
		if (share <= 0.0f)
			continue;
		// One that all but shares its place is its own smoke as much as its shadow.
		const float apart = along * shade_near[m];
		in_way += shade_deeps[m] * share * (apart < 1.0f ? apart : 1.0f);
	}
	const float through = in_way * SHADE_TAKES;
	// e to the power of less it, near enough.
	return SHADE_FLOOR + (1.0f - SHADE_FLOOR) / (1.0f + through + 0.5f * through * through);
}

void smoke_shade(Smoke *smoke, Vec3 to_sun, uint32_t pairs)
{
	uint32_t count = 0;
	for (uint32_t i = 0; i < SMOKE_PUFFS; i++) {
		const SmokePuff *const puff = &smoke->puffs[i];
		if (!puff->live)
			continue;
		const float reach = puff->size * SHADE_REACH;
		shade_places[count][0] = puff->at.x;
		shade_places[count][1] = puff->at.y;
		shade_places[count][2] = puff->at.z;
		shade_near[count] = 1.0f / reach;
		shade_narrow[count] = 1.0f / (reach * reach);
		shade_deeps[count] = puff_deep(puff);
		shade_which[count] = (uint16_t)i;
		count++;
	}
	if (!count)
		return;
	// The new puffs, each at once: one that came out lit and then darkened would flicker.
	for (uint32_t n = 0; n < count; n++) {
		SmokePuff *const puff = &smoke->puffs[shade_which[n]];
		if (puff->lit < 0.0f)
			puff->lit = shade_reaching(n, count, to_sun);
	}
	// Then as many of them all as the pairs allowed pay for, taking up where the last call left off, each going half
	// the way to what it now should be.
	uint32_t turns = pairs / count;
	turns = turns < 1 ? 1 : turns > count ? count : turns;
	const uint32_t first = smoke->shade_next % count;
	smoke->shade_next = (first + turns) % count;
	for (uint32_t turn = 0; turn < turns; turn++) {
		const uint32_t n = (first + turn) % count;
		SmokePuff *const puff = &smoke->puffs[shade_which[n]];
		puff->lit += (shade_reaching(n, count, to_sun) - puff->lit) * 0.5f;
	}
}

// How much a puff hides, through its middle.
static float puff_alpha(const SmokePuff *puff)
{
	const float deep = puff_deep(puff);
	// What gets through that depth is e to the power of less it, near enough.
	const float alpha = 1.0f - 1.0f / (1.0f + deep + 0.5f * deep * deep);
	return alpha > 0.96f ? 0.96f : alpha;
}

uint32_t smoke_sprites(const Smoke *smoke, Vec3 eye, Vec3 forward, float near_radius, float blend, float merge_angle,
	SmokeSprite *sprites, uint32_t room)
{
	enum { BUCKETS = 1024, MERGES = 3 };
	static uint16_t found[SMOKE_PUFFS];
	static uint16_t keys[SMOKE_PUFFS];
	static float alphas[SMOKE_PUFFS];
	static float sizes[SMOKE_PUFFS];
	static uint16_t starts[BUCKETS + 1];
	memset(starts, 0, sizeof starts);
	blend = blend > 0.5f ? blend : 0.5f;
	uint32_t count = 0;
	for (uint32_t i = 0; i < SMOKE_PUFFS; i++) {
		const SmokePuff *const puff = &smoke->puffs[i];
		if (!puff->live)
			continue;
		const Vec3 to = vec3_sub(puff->at, eye);
		const float depth = vec3_dot(to, forward);
		if (depth < EYE_NEAR)
			continue;
		// Left out if it is far off to a side of where the eye looks.
		const float away2 = vec3_dot(to, to);
		const float reach = depth * 1.6f + puff->size * 1.5f;
		if (away2 - depth * depth > reach * reach)
			continue;
		const float away = sqrtf(away2);
		float alpha = puff_alpha(puff);
		float size = puff->size;
		// The two radii. Across the near radius every second puff goes, and the puff beside it grows to the size of
		// both; three radii out the same happens again to those left. What the cloud hides stays as it was.
		const float first = clamp01((away - (near_radius - blend)) / blend);
		const float second = clamp01((away - (3.0f * near_radius - 2.0f * blend)) / (2.0f * blend));
		if (puff->rank & 1) {
			alpha *= 1.0f - first;
		} else {
			float area = 1.0f + first;
			if (puff->rank & 2)
				alpha *= 1.0f - second;
			else
				area *= 1.0f + second;
			size *= sqrtf(area);
		}
		// Thick smoke close by. A puff that is large on the screen costs the GPU its whole area, and a cloud the eye is
		// in has many: so each time a puff's size as the eye sees it doubles, three in four go and the fourth hides
		// what the four did, by how far off each is alone. Close to, a cloud is a few thick puffs. A burst's few puffs
		// are let grow three times as large first.
		const float angle = size / away;
		const float merge = merge_angle * puff->whole;
		if (angle > merge) {
			// How many times it has doubled: 1 at twice the angle, 2 at four times, and no more than MERGES.
			float level = 0.0f;
			float ratio = angle / merge;
			while (ratio >= 2.0f && level < (float)MERGES) {
				ratio *= 0.5f;
				level += 1.0f;
			}
			const float part = level < (float)MERGES ? ratio - 1.0f : 0.0f;
			// Which doubling it lasts to: one puff in four lasts past each, spread evenly among those made.
			const uint32_t lot = puff->rank * 0x9E3779B1u;
			const float lasts = lot < 1u << 26 ? 3.0f : lot < 1u << 28 ? 2.0f : lot < 1u << 30 ? 1.0f : 0.0f;
			if (lasts < level)
				continue;
			float many = level >= 3.0f ? 64.0f : level >= 2.0f ? 16.0f : level >= 1.0f ? 4.0f : 1.0f;
			many *= lasts > level ? 1.0f + 3.0f * part : 1.0f - part;
			// That many puffs behind each other let through what one does, to the power of how many.
			alpha = 1.0f - powf(1.0f - alpha, many);
			alpha = alpha > 0.985f ? 0.985f : alpha;
		}
		// A large puff goes over more of the way to the eye than a small one.
		const float fade = puff->size * 0.25f > EYE_FADE ? puff->size * 0.25f : EYE_FADE;
		alpha *= clamp01((depth - EYE_NEAR) / fade);
		if (alpha < 0.004f)
			continue;
		const float share = depth < SORT_REACH ? depth / SORT_REACH : 1.0f;
		const uint32_t key = (uint32_t)(sqrtf(share) * (float)(BUCKETS - 1));
		found[count] = (uint16_t)i;
		keys[count] = (uint16_t)key;
		alphas[count] = alpha;
		sizes[count] = size;
		starts[key]++;
		count++;
	}
	// The farthest first: each bucket's place counted down from the far end.
	uint32_t at = 0;
	for (uint32_t b = BUCKETS; b-- > 0;) {
		const uint32_t held = starts[b];
		starts[b] = (uint16_t)at;
		at += held;
	}
	// With no room for them all the farthest are left out.
	const uint32_t over = count > room ? count - room : 0;
	for (uint32_t n = 0; n < count; n++) {
		const uint32_t place = starts[keys[n]]++;
		if (place < over)
			continue;
		const SmokePuff *const puff = &smoke->puffs[found[n]];
		SmokeSprite *const sprite = &sprites[place - over];
		sprite->at = puff->at;
		sprite->size = sizes[n];
		sprite->turn = puff->turn;
		memcpy(sprite->colour, puff->colour, sizeof sprite->colour);
		sprite->alpha = alphas[n];
		sprite->glow = puff->glow;
		sprite->shape = puff->shape;
		sprite->lit = puff->lit < 0.0f ? 1.0f : puff->lit;
	}
	return count - over;
}
