// The tank: how it drives over the ground, and its parts' places for a frame's draws. Its meshes and where they sit
// on one another are the pack's (src/pack.h, tools/bake_tank.c). What it runs into, and what its gun hits, is src/main.c's.
#ifndef TANK_H
#define TANK_H

#include "scene.h"
#include "vecmath.h"
#include "world.h"

typedef struct {
	// The middle of the hull's underside, on the ground.
	Vec3 at;
	// The way it faces, radians from x towards z; how its nose is raised and its right side lifted by the ground.
	float yaw;
	float pitch;
	float roll;
	// Metres a second along its facing, less than 0 backing.
	float speed;
	// The turret's turn on the hull and the gun's rise on the turret, radians.
	float turret;
	float gun;
	// How far each track has run, metres: the left, then the right.
	float run[2];
	// How far the gun has slid back in its cradle from a shot, metres.
	float recoil;
} Tank;

// What its driver asks of it: -1 to 1 each; and where its gunner looks, a yaw in the world and a pitch.
typedef struct {
	float drive;
	float steer;
	float aim_yaw;
	float aim_pitch;
} TankOrders;

void tank_start(Tank *tank, const Scene *scene, const World *world);
void tank_move(Tank *tank, const Scene *scene, const World *world, const TankOrders *orders, float seconds);
// Where the gun's muzzle is, and the way it points.
void tank_muzzle(const Tank *tank, const Scene *scene, Vec3 *at, Vec3 *along);
// The gun fires: it slides back in its cradle, and the hull rocks away from the shot.
void tank_fire(Tank *tank);
// Tells the scene where the tank's shadow falls from. Before scene_begin.
void tank_shadow(const Tank *tank, Scene *scene);
SceneCount tank_draw(const Tank *tank, Scene *scene);
// Where an eye behind and above the turret is, looking the gunner's way.
Vec3 tank_eye(const Tank *tank, const Scene *scene, const World *world, float aim_yaw, float aim_pitch);

#endif
