// The tank: see tank.h.

#include "tank.h"

#include <math.h>
#include <string.h>

// How it drives, all of it to be tuned on the console.
static const float SPEED_AHEAD = 13.0f;
static const float SPEED_BACK = 6.0f;
static const float PICK_UP = 5.0f;
static const float BRAKING = 9.0f;
// Radians a second it turns standing, and at full speed.
static const float TURN_STANDING = 0.95f;
static const float TURN_AT_SPEED = 0.55f;
static const float TURRET_RATE = 1.1f;
static const float GUN_RATE = 0.6f;
static const float GUN_LOW = -0.14f;
static const float GUN_HIGH = 0.33f;
// How far the gun slides back from a shot, metres, and how fast it runs out again, metres a second; and how far
// the shot rocks the hull, radians.
static const float RECOIL = 0.42f;
static const float RUN_OUT = 0.75f;
static const float ROCK = 0.022f;
// How fast it settles onto the ground under it, a second.
static const float SETTLE = 9.0f;
// How far from the map's edge it may go.
static const float EDGE = 40.0f;
// The eye that follows it: how far behind the turret, and how far over it.
static const float EYE_BACK = 10.5f;
static const float EYE_UP = 3.4f;
// The boxes its shadow falls from, in the hull's and the turret's own axes: each its middle, then half its size.
static const float HULL_BOX[2][3] = { { 0.0f, 0.72f, 0.0f }, { 3.45f, 0.62f, 1.74f } };
static const float TURRET_BOX[2][3] = { { -0.25f, 0.40f, 0.0f }, { 1.95f, 0.40f, 1.25f } };

static float clampf(float value, float low, float high)
{
	return value < low ? low : value > high ? high : value;
}

// An angle brought to within half a turn of 0.
static float wrapped(float angle)
{
	while (angle > 3.1415927f)
		angle -= 6.2831853f;
	while (angle < -3.1415927f)
		angle += 6.2831853f;
	return angle;
}

static float toward(float value, float target, float step)
{
	return value < target ? (value + step > target ? target : value + step) : (value - step < target ? target : value - step);
}

// A part's rows from its parent's: moved to a place in the parent, and turned by three axes given in the parent's.
static void rows_of(const float parent[3][4], const float at[3], const float x[3], const float y[3], const float z[3],
	float rows[3][4])
{
	for (uint32_t r = 0; r < 3; r++) {
		rows[r][0] = parent[r][0] * x[0] + parent[r][1] * x[1] + parent[r][2] * x[2];
		rows[r][1] = parent[r][0] * y[0] + parent[r][1] * y[1] + parent[r][2] * y[2];
		rows[r][2] = parent[r][0] * z[0] + parent[r][1] * z[1] + parent[r][2] * z[2];
		rows[r][3] = parent[r][0] * at[0] + parent[r][1] * at[1] + parent[r][2] * at[2] + parent[r][3];
	}
}

static const float AXIS_X[3] = { 1.0f, 0.0f, 0.0f };
static const float AXIS_Y[3] = { 0.0f, 1.0f, 0.0f };
static const float AXIS_Z[3] = { 0.0f, 0.0f, 1.0f };

// The hull's, the turret's and the gun's rows.
static void pose(const Tank *tank, const PackTank *parts, float hull[3][4], float turret[3][4], float gun[3][4])
{
	// Its own x is ahead, y up and z to its right.
	const Vec3 ahead = vec3(cosf(tank->yaw) * cosf(tank->pitch), sinf(tank->pitch), sinf(tank->yaw) * cosf(tank->pitch));
	const Vec3 level = vec3(-sinf(tank->yaw), 0.0f, cosf(tank->yaw));
	const Vec3 over = vec3_cross(level, ahead);
	const Vec3 right = vec3_add(vec3_scale(level, cosf(tank->roll)), vec3_scale(over, sinf(tank->roll)));
	const Vec3 up = vec3_cross(right, ahead);
	const float axes[3][4] = {
		{ ahead.x, up.x, right.x, tank->at.x },
		{ ahead.y, up.y, right.y, tank->at.y },
		{ ahead.z, up.z, right.z, tank->at.z },
	};
	memcpy(hull, axes, sizeof axes);
	const float turn_x[3] = { cosf(tank->turret), 0.0f, sinf(tank->turret) };
	const float turn_z[3] = { -sinf(tank->turret), 0.0f, cosf(tank->turret) };
	rows_of(hull, parts->turret_at, turn_x, AXIS_Y, turn_z, turret);
	const float rise_x[3] = { cosf(tank->gun), sinf(tank->gun), 0.0f };
	const float rise_y[3] = { -sinf(tank->gun), cosf(tank->gun), 0.0f };
	rows_of(turret, parts->gun_at, rise_x, rise_y, AXIS_Z, gun);
	for (uint32_t r = 0; r < 3; r++)
		gun[r][3] -= gun[r][0] * tank->recoil;
}

void tank_start(Tank *tank, const Scene *scene, const World *world)
{
	const PackHeader *const header = scene->header;
	*tank = (Tank){
		.at = vec3(header->start[0], 0.0f, header->start[2]),
		.yaw = header->start_yaw,
	};
	tank->at.y = scene_height(scene, world, tank->at.x, tank->at.z);
}

void tank_move(Tank *tank, const Scene *scene, const World *world, const TankOrders *orders, float seconds)
{
	const PackTank *const parts = &scene->header->tank;
	// The speed it is asked for, reached at the rate its engine or its brakes give.
	const float asked = orders->drive >= 0.0f ? orders->drive * SPEED_AHEAD : orders->drive * SPEED_BACK;
	const bool slowing = fabsf(asked) < fabsf(tank->speed) || asked * tank->speed < 0.0f;
	tank->speed = toward(tank->speed, asked, (slowing ? BRAKING : PICK_UP) * seconds);
	const float share = clampf(fabsf(tank->speed) / SPEED_AHEAD, 0.0f, 1.0f);
	// Backing, it steers as a car does: the other way.
	const float turn = orders->steer * (TURN_STANDING + (TURN_AT_SPEED - TURN_STANDING) * share) *
		(tank->speed < -0.3f ? -1.0f : 1.0f);
	tank->yaw = wrapped(tank->yaw + turn * seconds);
	tank->at.x += cosf(tank->yaw) * tank->speed * seconds;
	tank->at.z += sinf(tank->yaw) * tank->speed * seconds;
	const float map = WORLD_SIZE;
	tank->at.x = clampf(tank->at.x, EDGE, map - EDGE);
	tank->at.z = clampf(tank->at.z, EDGE, map - EDGE);
	// Each track runs as the hull moves and turns: the outer one further.
	tank->run[0] += (tank->speed - turn * parts->track_half_gauge) * seconds;
	tank->run[1] += (tank->speed + turn * parts->track_half_gauge) * seconds;

	// The ground under its four corners says how it sits.
	const float along = parts->half_length * 0.75f;
	const float across = parts->track_half_gauge;
	const float c = cosf(tank->yaw);
	const float s = sinf(tank->yaw);
	const float front = scene_height(scene, world, tank->at.x + c * along, tank->at.z + s * along);
	const float back = scene_height(scene, world, tank->at.x - c * along, tank->at.z - s * along);
	const float right = scene_height(scene, world, tank->at.x - s * across, tank->at.z + c * across);
	const float left = scene_height(scene, world, tank->at.x + s * across, tank->at.z - c * across);
	const float settle = clampf(SETTLE * seconds, 0.0f, 1.0f);
	const float standing = (front + back + right + left) * 0.25f;
	tank->at.y += (standing - tank->at.y) * settle;
	tank->pitch += (atan2f(front - back, 2.0f * along) - tank->pitch) * settle;
	tank->roll += (atan2f(right - left, 2.0f * across) - tank->roll) * settle;

	// The turret follows the gunner's look, at the rate its motors give.
	const float turret_asked = wrapped(orders->aim_yaw - tank->yaw);
	tank->turret = wrapped(tank->turret + clampf(wrapped(turret_asked - tank->turret), -TURRET_RATE * seconds, TURRET_RATE * seconds));
	tank->gun = toward(tank->gun, clampf(orders->aim_pitch + 0.10f, GUN_LOW, GUN_HIGH), GUN_RATE * seconds);
	tank->recoil = toward(tank->recoil, 0.0f, RUN_OUT * seconds);
}

void tank_muzzle(const Tank *tank, const Scene *scene, Vec3 *at, Vec3 *along)
{
	const PackTank *const parts = &scene->header->tank;
	float hull[3][4];
	float turret[3][4];
	float gun[3][4];
	pose(tank, parts, hull, turret, gun);
	*along = vec3(gun[0][0], gun[1][0], gun[2][0]);
	*at = vec3(gun[0][3] + gun[0][0] * parts->muzzle, gun[1][3] + gun[1][0] * parts->muzzle,
		gun[2][3] + gun[2][0] * parts->muzzle);
}

void tank_fire(Tank *tank)
{
	tank->recoil = RECOIL;
	// Its nose lifts from a shot ahead, and the side the gun points over from a shot abeam.
	tank->pitch += ROCK * cosf(tank->turret);
	tank->roll += ROCK * sinf(tank->turret);
}

void tank_shadow(const Tank *tank, Scene *scene)
{
	const PackTank *const parts = &scene->header->tank;
	float hull[3][4];
	float turret[3][4];
	float gun[3][4];
	float hull_box[3][4];
	float turret_box[3][4];
	pose(tank, parts, hull, turret, gun);
	rows_of(hull, HULL_BOX[0], AXIS_X, AXIS_Y, AXIS_Z, hull_box);
	rows_of(turret, TURRET_BOX[0], AXIS_X, AXIS_Y, AXIS_Z, turret_box);
	scene_boxes(scene, hull_box, HULL_BOX[1], turret_box, TURRET_BOX[1]);
}

static void add(SceneCount *count, SceneCount more)
{
	count->things += more.things;
	count->draws += more.draws;
	count->triangles += more.triangles;
}

SceneCount tank_draw(const Tank *tank, Scene *scene)
{
	const PackTank *const parts = &scene->header->tank;
	float hull[3][4];
	float turret[3][4];
	float gun[3][4];
	float rows[3][4];
	SceneCount count = { 0 };
	pose(tank, parts, hull, turret, gun);
	add(&count, scene_draw_mesh(scene, parts->hull, hull, 0.0f));
	add(&count, scene_draw_mesh(scene, parts->turret, turret, 0.0f));
	add(&count, scene_draw_mesh(scene, parts->gun, gun, 0.0f));
	const uint32_t wheels = parts->wheel_count < 10 ? parts->wheel_count : 10;
	const float radius = parts->wheel_radius > 0.05f ? parts->wheel_radius : 0.05f;
	const float pitch = parts->track_pitch > 0.1f ? parts->track_pitch : 1.0f;
	for (uint32_t side = 0; side < 2; side++) {
		const float z = side == 0 ? -parts->track_half_gauge : parts->track_half_gauge;
		// A wheel turns as its track runs under it: its front going down as the tank goes ahead.
		const float turned = -tank->run[side] / radius;
		const float spin = turned - 6.2831853f * floorf(turned / 6.2831853f);
		for (uint32_t i = 0; i < wheels; i++) {
			// The idler is smaller than a road wheel, and the last is the sprocket.
			const float size = i == 0 ? 0.26f / radius : 1.0f;
			const float at[3] = { parts->wheel_along[i], parts->wheel_height[i], z };
			const float spin_x[3] = { cosf(spin) * size, sinf(spin) * size, 0.0f };
			const float spin_y[3] = { -sinf(spin) * size, cosf(spin) * size, 0.0f };
			const float spin_z[3] = { 0.0f, 0.0f, size };
			rows_of(hull, at, spin_x, spin_y, spin_z, rows);
			add(&count, scene_draw_mesh(scene, i + 1 == wheels ? parts->sprocket : parts->wheel, rows, 0.0f));
		}
		const float at[3] = { 0.0f, 0.0f, z };
		const float ran = tank->run[side] / pitch;
		rows_of(hull, at, AXIS_X, AXIS_Y, AXIS_Z, rows);
		add(&count, scene_draw_mesh(scene, parts->track, rows, ran - floorf(ran)));
	}
	return count;
}

Vec3 tank_eye(const Tank *tank, const Scene *scene, const World *world, float aim_yaw, float aim_pitch)
{
	const Vec3 look = vec3(cosf(aim_pitch) * cosf(aim_yaw), sinf(aim_pitch), cosf(aim_pitch) * sinf(aim_yaw));
	Vec3 eye = vec3_add(tank->at, vec3(0.0f, EYE_UP, 0.0f));
	eye = vec3_sub(eye, vec3_scale(look, EYE_BACK));
	const float floor_y = scene_height(scene, world, eye.x, eye.z) + 0.6f;
	eye.y = eye.y < floor_y ? floor_y : eye.y;
	return eye;
}
