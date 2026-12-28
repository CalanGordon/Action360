// Action, phase two: a map to test on. A block of Las Vegas round a hotel on Boulder Highway, made by the build from
// a survey of the real place (tools/map, tools/bake*.c, ASSETS.md): its ground photographed from the air, its
// buildings and trees as a laser scan found them, lit by a sun whose shadows the build baked, under a photograph of
// a sky, and a tank to drive through it, whose gun and hull break the buildings (src/wreck.h): a piece at a time, and
// what then has nothing to hold it falls. Everything is drawn by the two radii: at its best inside the near radius
// and cheaper past it, the change made by distance alone (src/world.h for the land, src/scene.h for what stands on
// it).
//
// The map has a border. Past it the town goes on, plainer, for a kilometre and more, and a clock runs: ten seconds,
// and whoever is out there is put back in the middle.
//
// The controls. In the tank: the left stick drives and steers, the right one looks, the turret follows the look and
// the right trigger fires the gun, at the cross on the screen; driving into a building breaks what the hull meets.
// The left bumper throws six smoke shells in a fan ahead of the turret, which smoke for a third of a minute
// (src/smoke.h); a burst and a falling wall raise smoke and dust of their own, and a building brought down burns.
// Y leaves the tank for an eye that flies, and comes back: flying, the left stick moves (a click of it for speed),
// the right one looks and the triggers rise and sink. The D-pad tunes the radii: left and right the near radius, up
// and down the blend before it. X shows the land's levels in colours. Start hides the text. Back ends, as does the
// Guide's Xbox Home.
//
// Based on xsdk's samples/template and samples/cube (MIT licence, copyright (c) 2026 Mena; LICENSES/xsdk-MIT.txt).

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "assets.h"
#include "ground.h"
#include "scene.h"
#include "smoke.h"
#include "smoke_draw.h"
#include "tank.h"
#include "world.h"
#include "wreck.h"
#include "xsdk/gpu.h"
#include "xsdk/kernel.h"
#include "xsdk/log.h"
#include "xsdk/present.h"
#include "xsdk/splash.h"
#include "xsdk/text.h"
#include "xsdk/texture.h"
#include "xsdk/xam.h"

enum {
	SPLASH_MS = 2000,
	BUFFERS = 2,
	SWAP_INTERVAL = 1,
	// The Guide's first opening held a frame up 2.7 s (xsdk:docs/HARDWARE.md, "The Guide, milestone 37").
	BEGIN_TIMEOUT_MS = 5000,
	FENCE_TIMEOUT_MS = 2000,
	GPU_DONE_TIMEOUT_US = 200000,
	MAX_WIDTH = 1280,
	MAX_HEIGHT = 720,
	CONTROLLERS = 4,
	// Frames 1 to CHECK_VIEWS are the checks' own: plain views the app reads back. Frame 0 lands on whatever eDRAM
	// held. The first two look down on the map from high over its middle, the third along the ground, the fourth at
	// the sky, and the rest are of one puff of smoke each: before the sky at the screen's size; before the sky up
	// and to the left, drawn small first; from above, far under the ground; from above at a slant, half in the
	// ground; and the last two again at the screen's size.
	CHECK_VIEWS = 10,
	VIEW_DOWN = 0,
	VIEW_DOWN_AGAIN = 1,
	VIEW_STREET = 2,
	VIEW_SKY = 3,
	VIEW_SMOKE = 4,
	VIEW_SMOKE_SMALL = 5,
	VIEW_SMOKE_SUNK = 6,
	VIEW_SMOKE_HALF = 7,
	VIEW_SMOKE_SUNK_FULL = 8,
	VIEW_SMOKE_HALF_FULL = 9,
	// Every so many frames the GPU is waited for, before the frame's draws, after all but the smoke and after the
	// smoke, to learn what each took of it. The wait can cost that frame a refresh, so it is rare, and the frame is
	// not counted among the slow.
	TIME_EVERY_FRAMES = 240,
	TEXT_MAX = 160,
	LOG_EVERY_FRAMES = 900,
	// A held D-pad repeats after this many frames, then every few.
	REPEAT_AFTER_FRAMES = 24,
	REPEAT_EVERY_FRAMES = 4,
	// A frame this long missed its refresh.
	SLOW_FRAME_US = 25000,
	// Shells in flight at once, at the most.
	SHELLS = 4,
	// Of the pieces that go in a frame, how many raise dust.
	DUST_PIECES = 3,
	// Buildings that can be noted as burning.
	ALIGHT = 1024,
};

// Colours stay out of the enum: one past INT_MAX would make every constant in it unsigned (xsdk:docs/PITFALLS.md,
// "Colours in an enum").
static const uint32_t CHECK_CLEAR_ARGB = 0xFF00FF00;
static const uint32_t TEXT_ARGB = 0xFFFFFFFF;
static const uint32_t TEXT_SHADOW_ARGB = 0xFF000000;

// Sticks at rest read a little off centre, so smaller readings count as none.
static const float STICK_DEAD_ZONE = 0.24f;
static const float EYE_HEIGHT = 1.7f;
static const float FLY_SPEED = 14.0f;
static const float FLY_FAST_SPEED = 90.0f;
static const float LOOK_YAW = 2.4f;
static const float LOOK_PITCH = 1.6f;
static const float PITCH_LIMIT = 1.45f;
// In the tank the eye looks no further down or up than this.
static const float AIM_LOW = -0.6f;
static const float AIM_HIGH = 0.5f;
// How near the map's edge an eye may go, and how high.
static const float EDGE = 8.0f;
static const float CEILING = 500.0f;
static const float NEAR_RADIUS = 50.0f;
static const float NEAR_RADIUS_STEP = 5.0f;
static const float NEAR_RADIUS_MIN = 10.0f;
static const float NEAR_RADIUS_MAX = 200.0f;
static const float BLEND = 15.0f;
static const float BLEND_MIN = 1.0f;
// How long a player may be past the border before they are put back at the start, seconds.
static const float OUT_OF_BOUNDS_SECONDS = 10.0f;
static const uint32_t WARNING_ARGB = 0xFFFF5A36;
// The gun: how fast a shell leaves it, metres a second, and how fast it falls; how long a shell flies, and how long
// the gun takes to load, seconds; and how far out the gunner's mark is laid. Its burst is src/wreck.h's.
static const float SHELL_SPEED = 260.0f;
static const float SHELL_FALL = 9.81f;
static const float SHELL_SECONDS = 6.0f;
static const float RELOAD_SECONDS = 1.6f;
static const float MARK_METRES = 150.0f;
// Running into things: the least speed that breaks them, metres a second, how far round the place they break, and
// how high on the hull it is looked for.
static const float RAM_SPEED = 0.5f;
static const float RAM_REACH = 1.3f;
static const float RAM_HEIGHT = 1.0f;
// How high over the start the checks' views down look from, metres.
// How long after the tank throws its smoke shells it can throw the next lot, seconds.
static const float SMOKE_RELOAD_SECONDS = 12.0f;
// The wind that carries smoke, metres a second: the way the leaves lean (src/scene.c).
static const float WIND_X = 1.3f;
static const float WIND_Z = 1.0f;
// The dust a shell throws up off bare ground, as the screen holds colours.
static const float EARTH_DUST[3] = { 0.66f, 0.58f, 0.47f };
// A building that comes down burns where it stood, from this long after it starts to fall, for this long.
static const float FIRE_WAIT = 2.5f;
static const float FIRE_SECONDS = 50.0f;
// The check's puff: how far before the eye, and how large, metres.
static const float CHECK_PUFF_AWAY = 12.0f;
static const float CHECK_PUFF_SIZE = 6.0f;
static const float CHECK_HEIGHT = 420.0f;
// The slant the check of a puff half in the ground looks down at, radians below level.
static const float CHECK_SLANT = 0.6f;
static const char SCENE_PATH[] = "game:/scene.bin";

typedef struct {
	// The flying eye; in the tank the eye follows it (tank_eye).
	Vec3 eye;
	// The look, which in the tank is the gunner's.
	float yaw;
	float pitch;
	bool flying;
	float near_radius;
	float blend;
	bool rings;
	bool text;
} Player;

// The sticks, -1 to 1, the triggers' rise less sink, and the buttons: down now, and those that went down this frame.
typedef struct {
	float move_x;
	float move_y;
	float look_x;
	float look_y;
	float rise;
	// The right trigger alone, 0 to 1: the gun.
	float fire;
	uint16_t down;
	uint16_t pressed;
} Pad;

// What a run did, for the log.
typedef struct {
	uint32_t frames;
	uint32_t slow_frames;
	uint64_t frame_us;
	uint64_t longest_us;
	uint64_t select_us;
	// The tank, the shells and the wreckage; and handing the frame's draws to the GPU.
	uint64_t step_us;
	uint64_t draw_us;
	uint32_t pieces;
	uint32_t things;
	uint32_t draws;
	uint32_t triangles;
	// The smoke: puffs drawn, how much of the screen they covered between them in hundredths, and the most a frame.
	uint32_t puffs;
	uint32_t cover;
	uint32_t most_cover;
	// Frames whose smoke was drawn small first; frames the GPU was timed on, and what it then took for all but the
	// smoke and for the smoke.
	uint32_t small_frames;
	uint32_t timed;
	uint64_t gpu_scene_us;
	uint64_t gpu_smoke_us;
	uint32_t missed_before;
} Run;

typedef struct {
	bool live;
	Vec3 at;
	Vec3 velocity;
	float age;
} Shell;

static WorldPatch patches[WORLD_PATCHES_MAX];
static uint32_t frame_pixels[MAX_HEIGHT * MAX_WIDTH];

static void check(const char *name, bool passed);
static void log_checks(void);
static void check_selection(const World *world, const Player *player, Vec3 eye, float aspect);
static void check_view(Scene *scene, uint32_t address, uint32_t width, uint32_t height, uint32_t view, uint32_t pieces,
	uint32_t whole_pieces, SceneCount drawn, SmokeDrawn smoked);

static uint64_t now_us(void)
{
	struct timespec now;
	clock_gettime(CLOCK_MONOTONIC, &now);
	return (uint64_t)now.tv_sec * 1000000u + (uint64_t)now.tv_nsec / 1000u;
}

static float clampf(float value, float low, float high)
{
	return value < low ? low : value > high ? high : value;
}

// A stick's reading from past its dead zone, 0 there and 1 at its end.
static float stick(int16_t value)
{
	const float reading = (float)value / 32768.0f;
	const float size = fabsf(reading);
	if (size < STICK_DEAD_ZONE)
		return 0.0f;
	const float past = (size - STICK_DEAD_ZONE) / (1.0f - STICK_DEAD_ZONE);
	return reading < 0.0f ? -past : past;
}

// The first connected controller's sticks and triggers, and the buttons down on any of the four.
static Pad read_pad(void)
{
	static uint16_t before;
	Pad pad = { 0 };
	bool found = false;
	for (uint32_t i = 0; i < CONTROLLERS; i++) {
		INPUT_STATE state = { 0 };
		if (XamInputGetState(i, 0, &state) != ERROR_SUCCESS)
			continue;
		pad.down |= state.gamepad.buttons;
		if (found)
			continue;
		found = true;
		pad.move_x = stick(state.gamepad.thumb_lx);
		pad.move_y = stick(state.gamepad.thumb_ly);
		pad.look_x = stick(state.gamepad.thumb_rx);
		pad.look_y = stick(state.gamepad.thumb_ry);
		pad.rise = ((float)state.gamepad.right_trigger - (float)state.gamepad.left_trigger) / 255.0f;
		pad.fire = (float)state.gamepad.right_trigger / 255.0f;
	}
	pad.pressed = (uint16_t)(pad.down & ~before);
	before = pad.down;
	return pad;
}

// Whether Back was pressed to end the app. It counts only once it has been seen up with the Guide closed, so one
// held as the app starts, or pressed in the Guide, doesn't end it: a title that ends while the Guide is open hangs
// (xsdk:docs/PITFALLS.md, "Ending under the Guide").
static bool exit_pressed(uint16_t down, bool guide_open)
{
	static bool armed;
	const bool pressed = down & INPUT_GAMEPAD_BACK;
	if (guide_open || !pressed) {
		armed = !guide_open;
		return false;
	}
	return armed;
}

// Whether a D-pad button counts this frame: as it goes down, and again and again while it is held.
static bool repeats(const Pad *pad, uint16_t button, uint32_t *held_frames)
{
	if (!(pad->down & button)) {
		*held_frames = 0;
		return false;
	}
	const uint32_t held = (*held_frames)++;
	return held == 0 || (held >= REPEAT_AFTER_FRAMES && (held - REPEAT_AFTER_FRAMES) % REPEAT_EVERY_FRAMES == 0);
}

static void tune(Player *player, const Pad *pad)
{
	static uint32_t held[4];
	if (repeats(pad, INPUT_GAMEPAD_DPAD_RIGHT, &held[0]))
		player->near_radius += NEAR_RADIUS_STEP;
	if (repeats(pad, INPUT_GAMEPAD_DPAD_LEFT, &held[1]))
		player->near_radius -= NEAR_RADIUS_STEP;
	if (repeats(pad, INPUT_GAMEPAD_DPAD_UP, &held[2]))
		player->blend += 1.0f;
	if (repeats(pad, INPUT_GAMEPAD_DPAD_DOWN, &held[3]))
		player->blend -= 1.0f;
	player->near_radius = clampf(player->near_radius, NEAR_RADIUS_MIN, NEAR_RADIUS_MAX);
	player->blend = clampf(player->blend, BLEND_MIN, player->near_radius);
	if (pad->pressed & INPUT_GAMEPAD_X)
		player->rings = !player->rings;
	if (pad->pressed & INPUT_GAMEPAD_START)
		player->text = !player->text;
}

// The look turns faster the further the stick is pushed, and slowly near its middle, to aim by.
static void look(Player *player, const Pad *pad, float seconds, float low, float high)
{
	player->yaw += pad->look_x * fabsf(pad->look_x) * LOOK_YAW * seconds;
	if (player->yaw > 3.1415927f)
		player->yaw -= 6.2831853f;
	if (player->yaw < -3.1415927f)
		player->yaw += 6.2831853f;
	player->pitch = clampf(player->pitch + pad->look_y * fabsf(pad->look_y) * LOOK_PITCH * seconds, low, high);
}

static void fly(Player *player, const Scene *scene, const World *world, const Pad *pad, float seconds)
{
	look(player, pad, seconds, -PITCH_LIMIT, PITCH_LIMIT);
	const bool fast = pad->down & INPUT_GAMEPAD_LEFT_THUMB;
	const Vec3 right = vec3(-sinf(player->yaw), 0.0f, cosf(player->yaw));
	const Vec3 forward =
		vec3(cosf(player->pitch) * cosf(player->yaw), sinf(player->pitch), cosf(player->pitch) * sinf(player->yaw));
	const float speed = (fast ? FLY_FAST_SPEED : FLY_SPEED) * seconds;
	player->eye = vec3_add(player->eye, vec3_scale(forward, pad->move_y * speed));
	player->eye = vec3_add(player->eye, vec3_scale(right, pad->move_x * speed));
	player->eye.y += pad->rise * speed;
	const float map = WORLD_SIZE;
	player->eye.x = clampf(player->eye.x, EDGE, map - EDGE);
	player->eye.z = clampf(player->eye.z, EDGE, map - EDGE);
	const float lowest = scene_height(scene, world, player->eye.x, player->eye.z) + 0.4f;
	player->eye.y = clampf(player->eye.y, lowest, CEILING);
}

static void draw_line(int32_t x, int32_t y, uint32_t scale, const char *text)
{
	xsdk_text_draw(x + (int32_t)scale, y + (int32_t)scale, scale, TEXT_SHADOW_ARGB, text);
	xsdk_text_draw(x, y, scale, TEXT_ARGB, text);
}

// The warning past the border, in the middle of the screen: how many seconds are left to come back in.
static void draw_warning(uint32_t width, uint32_t height, float left)
{
	char line[TEXT_MAX];
	const uint32_t whole = left > 0.0f ? (uint32_t)left + 1 : 0;
	(void)snprintf(line, sizeof line, "Back to the start in %u", (unsigned)whole);
	static const char title[] = "OUT OF BOUNDS";
	uint32_t wide = 0;
	uint32_t high = 0;
	xsdk_text_measure(title, 4, &wide, &high);
	const int32_t top = (int32_t)height / 2 - 110;
	const int32_t title_x = ((int32_t)width - (int32_t)wide) / 2;
	xsdk_text_draw(title_x + 3, top + 3, 4, TEXT_SHADOW_ARGB, title);
	xsdk_text_draw(title_x, top, 4, WARNING_ARGB, title);
	xsdk_text_measure(line, 2, &wide, &high);
	draw_line(((int32_t)width - (int32_t)wide) / 2, top + 96, 2, line);
}

// The text over the picture: what the radii are set to and what the frame cost, then the controls.
static void draw_text(const Player *player, const Tank *tank, uint32_t height, float frames_per_second, SceneCount shown,
	uint32_t land_triangles, uint32_t broken)
{
	char line[TEXT_MAX];
	(void)snprintf(line, sizeof line,
		"Near radius %.0f m   Blend %.0f m   %.0f fps   %u things in %u draws   %u triangles   %u pieces broken",
		(double)player->near_radius, (double)player->blend, (double)frames_per_second, (unsigned)shown.things,
		(unsigned)shown.draws, (unsigned)(shown.triangles + land_triangles), (unsigned)broken);
	draw_line(40, 30, 1, line);
	if (player->flying) {
		draw_line(40, (int32_t)height - 74, 1,
			"Flying.  Left stick: move (click for speed)   Right stick: look   Triggers: rise and sink   Y: back to the tank");
	} else {
		(void)snprintf(line, sizeof line,
			"Left stick: drive   Right stick: look and aim   Right trigger: fire   Left bumper: smoke   Y: leave the tank and fly   %.0f km/h",
			(double)fabsf(tank->speed) * 3.6);
		draw_line(40, (int32_t)height - 74, 1, line);
	}
	draw_line(40, (int32_t)height - 50, 1,
		"D-pad left/right: near radius   D-pad up/down: blend   X: show the land's levels   Right bumper: smoke at half size"
		"   Start: hide this   Back: end");
}

// Whether what the checks saw of smoke drawn small first was right: if so it is drawn that way from then on.
static bool smoke_small_right = true;

// Waits until the GPU has done all it has been given, and says when that was.
static uint64_t gpu_done(void)
{
	const uint32_t fence = xsdk_gpu_fence();
	const uint64_t start = now_us();
	uint64_t now = start;
	while (!xsdk_gpu_fence_done(fence) && now - start < GPU_DONE_TIMEOUT_US)
		now = now_us();
	return now;
}

// The one puff a smoke check's view is of, in the air alone. Before the sky it is before the eye, in the middle or
// up and to the left. From above it is far under the ground, or where the middle of the view meets the ground: it
// is past the radii there, where one puff is drawn for four at twice its size, so it shows twice as large as it is
// put in.
static void check_puff(Smoke *smoke, const GroundView *view, uint32_t which)
{
	static const float pale[3] = { 0.86f, 0.86f, 0.84f };
	const Vec3 right = vec3_normalize(view->right);
	const Vec3 up = vec3_normalize(view->up);
	smoke_start(smoke, vec3(0.0f, 0.0f, 0.0f), NULL, NULL);
	switch (which) {
	case VIEW_SMOKE_SMALL:
		smoke_puff(smoke,
			vec3_add(vec3_add(view->eye, vec3_scale(view->forward, CHECK_PUFF_AWAY)),
				vec3_add(vec3_scale(right, -4.0f), vec3_scale(up, 2.5f))),
			CHECK_PUFF_SIZE, pale);
		break;
	case VIEW_SMOKE_SUNK:
	case VIEW_SMOKE_SUNK_FULL:
		smoke_puff(smoke, vec3_add(view->eye, vec3_scale(view->forward, CHECK_HEIGHT * 1.5f)), CHECK_HEIGHT * 0.15f, pale);
		break;
	case VIEW_SMOKE_HALF:
	case VIEW_SMOKE_HALF_FULL:
		smoke_puff(smoke, vec3_add(view->eye, vec3_scale(view->forward, CHECK_HEIGHT / sinf(CHECK_SLANT))), 200.0f, pale);
		break;
	default:
		smoke_puff(smoke, vec3_add(view->eye, vec3_scale(view->forward, CHECK_PUFF_AWAY)), CHECK_PUFF_SIZE, pale);
		break;
	}
}

// The view a check frame takes: fixed, so a run can be told from the last.
static void check_camera(const Scene *scene, uint32_t view, Vec3 *eye, float *yaw, float *pitch)
{
	const PackHeader *const header = scene->header;
	const Vec3 standing = vec3(header->start[0], header->start[1] + EYE_HEIGHT + 1.5f, header->start[2]);
	switch (view) {
	case VIEW_DOWN:
	case VIEW_DOWN_AGAIN:
	case VIEW_SMOKE_SUNK:
	case VIEW_SMOKE_SUNK_FULL:
		// High over the middle of the map, looking down on its roofs.
		*eye = vec3(header->start[0], header->start[1] + CHECK_HEIGHT, header->start[2]);
		*yaw = 0.0f;
		*pitch = -1.4f;
		break;
	case VIEW_SMOKE_HALF:
	case VIEW_SMOKE_HALF_FULL:
		// From as high, at a slant: the ground is far off at the top of the screen and nearer at the bottom.
		*eye = vec3(header->start[0], header->start[1] + CHECK_HEIGHT, header->start[2]);
		*yaw = 0.0f;
		*pitch = -CHECK_SLANT;
		break;
	case VIEW_STREET:
		// Over the tank, looking along the ground.
		*eye = standing;
		*yaw = header->start_yaw;
		*pitch = -0.1f;
		break;
	default:
		// Looking up at the sky alone.
		*eye = standing;
		*yaw = 1.0f;
		*pitch = 1.35f;
		break;
	}
}

static void log_run(Run *run)
{
	XsdkPresentStats stats = { 0 };
	xsdk_present_stats(&stats);
	if (run->frames) {
		xsdk_log_write("run: %u frames at %.1f a second, %u of them slow, the longest %.1f ms; a frame drew %u pieces of land,"
					   " %u things in %u draws and %u triangles; choosing the land took %u us a frame, the tank and the wreckage"
					   " %u us and handing over its draws %u us; %u refreshes missed",
			(unsigned)run->frames, 1e6 * (double)run->frames / (double)run->frame_us, (unsigned)run->slow_frames,
			(double)run->longest_us / 1000.0, (unsigned)(run->pieces / run->frames), (unsigned)(run->things / run->frames),
			(unsigned)(run->draws / run->frames), (unsigned)(run->triangles / run->frames),
			(unsigned)(run->select_us / run->frames), (unsigned)(run->step_us / run->frames),
			(unsigned)(run->draw_us / run->frames), (unsigned)(stats.missed - run->missed_before));
		if (run->puffs)
			xsdk_log_write("run: of smoke, a frame drew %u puffs that covered the screen %.2f times over between them, %.2f at"
						   " the most; %u of the frames drew it small first",
				(unsigned)(run->puffs / run->frames), (double)run->cover / (double)run->frames / 100.0,
				(double)run->most_cover / 100.0, (unsigned)run->small_frames);
		if (run->timed)
			xsdk_log_write("run: on the %u frames it was waited for, the GPU was done with all but the smoke %u us after the"
						   " first of their draws, and with the smoke %u us after that",
				(unsigned)run->timed, (unsigned)(run->gpu_scene_us / run->timed), (unsigned)(run->gpu_smoke_us / run->timed));
	}
	*run = (Run){ .missed_before = stats.missed };
}

// The ground's height for the wreckage, which knows nothing of the world's own types.
static float land_height(void *context, float x, float z)
{
	return world_height((const World *)context, x, z);
}

// The colour of the dust a piece of a building makes: its own, paler.
static void piece_dust(const PackPiece *piece, float dust[3])
{
	for (uint32_t k = 0; k < 3; k++)
		dust[k] = clampf(0.42f + 0.45f * piece->tint[k], 0.0f, 1.0f);
}

// A shell's frame of flight: it falls as it goes, and bursts on the first piece of a building or the first ground in
// its way, breaking what stands within reach of there and throwing up smoke and dust. Returns how many pieces it
// broke, and counts its burst.
static uint32_t shell_fly(Shell *shell, Wreck *wreck, Smoke *smoke, const World *world, float seconds, uint32_t *bursts)
{
	const Vec3 from = shell->at;
	shell->velocity.y -= SHELL_FALL * seconds;
	const Vec3 step = vec3_scale(shell->velocity, seconds);
	shell->age += seconds;
	float along = 1.0f;
	uint32_t piece = 0;
	bool burst = wreck_meets(wreck, from, vec3_add(from, step), &along, &piece);
	bool on_piece = burst;
	if (!burst)
		along = 1.0f;
	// The land, looked for a few places along the way: a shell covers some metres a frame.
	for (uint32_t i = 1; i <= 4; i++) {
		const float t = along * (float)i / 4.0f;
		const Vec3 p = vec3_add(from, vec3_scale(step, t));
		if (p.y < world_height(world, p.x, p.z)) {
			on_piece = on_piece && t >= along;
			along = t;
			burst = true;
			break;
		}
	}
	shell->at = vec3_add(from, vec3_scale(step, along));
	if (!burst) {
		shell->live = shell->age < SHELL_SECONDS;
		return 0;
	}
	shell->live = false;
	(*bursts)++;
	const float speed = vec3_length(shell->velocity);
	// What it throws up: smoke, and the dust of what it hit, off the wall's face or up off the ground and back the
	// way the shell came.
	const Vec3 back = vec3_scale(shell->velocity, speed > 1.0f ? -1.0f / speed : 0.0f);
	Vec3 away = vec3_normalize(vec3_add(vec3_scale(back, 0.5f), vec3(0.0f, 1.0f, 0.0f)));
	float dust[3] = { EARTH_DUST[0], EARTH_DUST[1], EARTH_DUST[2] };
	if (on_piece && piece < wreck->piece_count) {
		const PackPiece *const hit = &wreck->pieces[piece];
		const Vec3 out = vec3(hit->out[0], hit->out[1], hit->out[2]);
		away = vec3_dot(out, back) < 0.0f ? vec3_scale(out, -1.0f) : out;
		piece_dust(hit, dust);
	}
	smoke_burst(smoke, shell->at, away, dust);
	return wreck_blast(wreck, shell->at, WRECK_BLAST_REACH,
		vec3_scale(shell->velocity, speed > 1.0f ? WRECK_BLAST_PUSH / speed : 0.0f));
}

// What the tank runs into breaks, and slows it: looked for ahead of each front corner and its middle, or behind
// them when it backs. Returns how many pieces broke.
static uint32_t ram(Tank *tank, const Scene *scene, Wreck *wreck)
{
	if (fabsf(tank->speed) < RAM_SPEED)
		return 0;
	const PackTank *const parts = &scene->header->tank;
	const float way = tank->speed > 0.0f ? 1.0f : -1.0f;
	const Vec3 ahead = vec3(cosf(tank->yaw) * way, 0.0f, sinf(tank->yaw) * way);
	const Vec3 side = vec3(-sinf(tank->yaw), 0.0f, cosf(tank->yaw));
	uint32_t broke = 0;
	for (int32_t k = -1; k <= 1; k++) {
		const Vec3 from = vec3_add(vec3_add(tank->at, vec3_scale(side, (float)k * parts->half_width * 0.85f)),
			vec3(0.0f, RAM_HEIGHT, 0.0f));
		const Vec3 to = vec3_add(from, vec3_scale(ahead, parts->half_length + 0.6f));
		float along = 1.0f;
		uint32_t piece = 0;
		if (!wreck_meets(wreck, from, to, &along, &piece))
			continue;
		const Vec3 at = vec3_add(from, vec3_scale(vec3_sub(to, from), along));
		broke += wreck_blast(wreck, at, RAM_REACH, vec3_scale(ahead, fabsf(tank->speed) * 0.6f));
		tank->speed *= 0.6f;
	}
	return broke;
}

// The wreckage and the shells in flight, drawn.
static SceneCount draw_wreckage(Scene *scene, const WorldFrustum *frustum, const Wreck *wreck, const Shell *shells)
{
	static SceneShard shards[WRECK_BODIES];
	const PackHeader *const header = scene->header;
	uint32_t count = 0;
	for (uint32_t i = 0; i < WRECK_BODIES; i++) {
		const WreckBody *const body = &wreck->bodies[i];
		if (body->state == WRECK_FREE)
			continue;
		SceneShard *const shard = &shards[count++];
		shard->mesh = header->shards[body->shard % PACK_SHARDS];
		shard->material = body->material;
		memcpy(shard->tint, body->tint, sizeof shard->tint);
		// A shard is a unit across: its rows are the body's axes, each as long as the body is along it.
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
	SceneCount drawn = scene_draw_shards(scene, frustum, shards, count);
	for (uint32_t i = 0; i < SHELLS; i++) {
		if (!shells[i].live)
			continue;
		// The shell's own x is the way it flies.
		const Vec3 x = vec3_normalize(shells[i].velocity);
		Vec3 z = vec3_cross(x, vec3(0.0f, 1.0f, 0.0f));
		z = vec3_length(z) > 0.001f ? vec3_normalize(z) : vec3(0.0f, 0.0f, 1.0f);
		const Vec3 y = vec3_cross(z, x);
		const float rows[3][4] = {
			{ x.x, y.x, z.x, shells[i].at.x },
			{ x.y, y.y, z.y, shells[i].at.y },
			{ x.z, y.z, z.z, shells[i].at.z },
		};
		const SceneCount shell = scene_draw_mesh(scene, header->shell, rows, 0.0f);
		drawn.things += shell.things;
		drawn.draws += shell.draws;
		drawn.triangles += shell.triangles;
	}
	return drawn;
}

// The gunner's mark: a cross on the screen where the gun points, some way out; another colour while the gun loads.
static void draw_mark(const GroundView *view, const Tank *tank, const Scene *scene, uint32_t width, uint32_t height,
	bool loaded)
{
	Vec3 muzzle;
	Vec3 along;
	tank_muzzle(tank, scene, &muzzle, &along);
	const Vec3 p = vec3_add(muzzle, vec3_scale(along, MARK_METRES));
	const float *const m = view->clip.m;
	const float w = m[3] * p.x + m[7] * p.y + m[11] * p.z + m[15];
	if (w < 0.1f)
		return;
	const float x = (m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12]) / w;
	const float y = (m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13]) / w;
	if (x < -1.0f || x > 1.0f || y < -1.0f || y > 1.0f)
		return;
	static const char mark[] = "+";
	uint32_t wide = 0;
	uint32_t high = 0;
	xsdk_text_measure(mark, 3, &wide, &high);
	const int32_t left = (int32_t)((x * 0.5f + 0.5f) * (float)width) - (int32_t)wide / 2;
	const int32_t top = (int32_t)((0.5f - y * 0.5f) * (float)height) - (int32_t)high / 2;
	xsdk_text_draw(left + 2, top + 2, 3, TEXT_SHADOW_ARGB, mark);
	xsdk_text_draw(left, top, 3, loaded ? TEXT_ARGB : WARNING_ARGB, mark);
}

// A building brought down where nobody sees it: on a second set of books, every wall the pack's first small
// building stands on is blasted, and the clock is run half a minute. All of it must go, and its wreckage must
// come to rest, on the ground.
static void check_collapse(const Scene *scene, const World *world)
{
	static Wreck trial;
	const PackHeader *const header = scene->header;
	if (!wreck_create(&trial, scene->pieces, header->piece_count, scene->meshes, header->mesh_count, land_height,
			(void *)world, WORLD_SIZE * 0.5f, WORLD_SIZE * 0.5f)) {
		check("app: there is memory to try a building's fall", false);
		return;
	}
	uint32_t chosen = PACK_NONE;
	for (uint32_t b = 0; b < trial.building_count && chosen == PACK_NONE; b++)
		if (trial.buildings[b].footing >= 4 && trial.buildings[b].piece_count <= 600)
			chosen = b;
	if (chosen == PACK_NONE) {
		check("app: the pack has a small building to try a fall on", false);
		wreck_free(&trial);
		return;
	}
	const WreckBuilding *const building = &trial.buildings[chosen];
	const uint32_t whole = wreck_standing(&trial, chosen);
	uint32_t blasts = 0;
	for (uint32_t i = 0; i < building->piece_count; i++) {
		const PackPiece *const piece = &scene->pieces[building->first_piece + i];
		if (piece->kind != PACK_WALL || piece->under != PACK_NONE || !piece->run_count ||
			trial.state[building->first_piece + i] == WRECK_GONE)
			continue;
		const Vec3 middle = vec3((piece->low[0] + piece->high[0]) * 0.5f, (piece->low[1] + piece->high[1]) * 0.5f,
			(piece->low[2] + piece->high[2]) * 0.5f);
		blasts += wreck_blast(&trial, middle, 0.3f, vec3(0.0f, 0.0f, 0.0f)) != 0;
	}
	for (uint32_t step = 0; step < 900; step++)
		wreck_step(&trial, 1.0f / 30.0f);
	const uint32_t left = wreck_standing(&trial, chosen);
	const uint32_t flying = wreck_flying(&trial);
	bool on_ground = true;
	uint32_t lying = 0;
	for (uint32_t i = 0; i < WRECK_BODIES; i++) {
		const WreckBody *const body = &trial.bodies[i];
		if (body->state == WRECK_FREE)
			continue;
		lying++;
		on_ground = on_ground && body->at.y > world_height(world, body->at.x, body->at.z) - 0.05f &&
			body->at.y < world_height(world, body->at.x, body->at.z) + 8.0f;
	}
	xsdk_log_write("app: a trial on a building of %u pieces: %u blasts at what it stands on left %u standing, %u shards "
				   "lying and %u still in flight",
		(unsigned)whole, (unsigned)blasts, (unsigned)left, (unsigned)lying, (unsigned)flying);
	check("app: a building with the walls it stands on blasted away comes down whole, and its wreckage comes to rest on "
		  "the ground",
		whole > 0 && blasts > 0 && left == 0 && lying > 0 && flying == 0 && on_ground);
	wreck_free(&trial);
}

// Each frame: read the controller, move the tank or the eye, choose the land's pieces and each thing's form for where
// the eye now is and looks, draw the sky, the land, the map and the tank into eDRAM, then resolve eDRAM into the next
// front buffer and show it. What is drawn is chosen in the frame that draws it, from the eye as it is in that frame,
// so however fast the view turns there is never a frame that shows what an earlier one chose.
static void run(const Ground *ground, Scene *scene, const World *world, uint32_t width, uint32_t height)
{
	const float aspect = (float)width / (float)height;
	static Tank tank;
	tank_start(&tank, scene, world);
	Player player = {
		.yaw = tank.yaw,
		.pitch = -0.14f,
		.near_radius = NEAR_RADIUS,
		.blend = BLEND,
		.text = true,
	};
	player.eye = tank_eye(&tank, scene, world, player.yaw, player.pitch);
	xsdk_log_write("app: the tank starts at %.1f, %.2f, %.1f", (double)tank.at.x, (double)tank.at.y, (double)tank.at.z);
	const PackHeader *const header = scene->header;
	check("app: the tank starts on the ground, inside the border",
		world_inside(header->border, header->border_count, tank.at.x, tank.at.z) &&
			fabsf(tank.at.y - world_height(world, tank.at.x, tank.at.z)) < 0.01f);
	check("app: a place two kilometres from the start is past the border",
		!world_inside(header->border, header->border_count, tank.at.x + 2000.0f, tank.at.z));
	float out_seconds = 0.0f;
	uint32_t times_put_back = 0;
	// What breaks: the buildings' pieces, and what the gun and the hull do to them.
	static Wreck wreck;
	static Shell shells[SHELLS];
	memset(shells, 0, sizeof shells);
	check("app: the buildings' pieces name each other soundly",
		wreck_sound(scene->pieces, header->piece_count, scene->meshes, header->mesh_count));
	const bool breaking = wreck_create(&wreck, scene->pieces, header->piece_count, scene->meshes, header->mesh_count,
		land_height, (void *)world, WORLD_SIZE * 0.5f, WORLD_SIZE * 0.5f);
	check("app: there is memory for the buildings to break", breaking);
	if (!breaking)
		return;
	xsdk_log_write("app: %u buildings come apart, in %u pieces", (unsigned)wreck.building_count,
		(unsigned)header->piece_count);
	check_collapse(scene, world);
	// Smoke and dust: what the gun's bursts throw up, what falling pieces raise, the tank's smoke shells, and the
	// fires of buildings brought down.
	static Smoke smoke;
	static Smoke check_smoke;
	static SmokeDraw smoke_drawing;
	static uint8_t alight[ALIGHT];
	memset(alight, 0, sizeof alight);
	smoke_start(&smoke, vec3(WIND_X, 0.0f, WIND_Z), land_height, (void *)world);
	smoke_start(&check_smoke, vec3(0.0f, 0.0f, 0.0f), NULL, NULL);
	const bool smoking = smoke_draw_open(&smoke_drawing, width, height);
	check("app: the smoke's shaders and its memory on the GPU were made", smoking);
	float smoke_reload = 0.0f;
	// Whether the smoke is drawn small first and laid over, at a quarter of the cost: once the checks have seen it
	// drawn so and right. The right bumper turns it off and on.
	bool small_smoke = false;
	uint32_t bursts = 0;
	uint32_t screens = 0;
	uint32_t fires = 0;
	uint32_t dusted = 0;
	uint32_t felled_seen = 0;
	uint32_t most_puffs = 0;
	float reload = 0.0f;
	uint32_t fired = 0;
	uint32_t rammed = 0;
	uint32_t judged_frames = 0;
	uint32_t judged_slow = 0;
	// Whether the frame before waited for the GPU to time it.
	bool timed_before = false;
	check_selection(world, &player, player.eye, aspect);
	Run all = { 0 };
	Run lately = { 0 };
	const uint64_t started = now_us();
	uint64_t before = started;
	float frames_per_second = 60.0f;
	uint64_t window_us = 0;
	SceneCount shown = { 0 };
	uint32_t shown_land = 0;
	for (uint32_t frame = 0;; frame++) {
		const bool guide_open = xsdk_system_ui_open();
		const Pad pad = read_pad();
		if (exit_pressed(pad.down, guide_open)) {
			xsdk_log_write("app: Back pressed");
			break;
		}
		const uint64_t now = now_us();
		const uint64_t frame_us = now - before;
		before = now;
		const bool checking = frame >= 1 && frame <= CHECK_VIEWS;
		const bool playing = frame > CHECK_VIEWS + 1 && !guide_open;
		const float seconds = clampf((float)frame_us / 1e6f, 0.001f, 0.1f);
		const uint64_t step_start = now_us();
		if (playing) {
			tune(&player, &pad);
			if (pad.pressed & INPUT_GAMEPAD_Y) {
				player.flying = !player.flying;
				if (player.flying)
					player.eye = tank_eye(&tank, scene, world, player.yaw, player.pitch);
				else
					player.pitch = clampf(player.pitch, AIM_LOW, AIM_HIGH);
			}
			TankOrders orders = { .aim_yaw = player.yaw, .aim_pitch = player.pitch };
			if (player.flying) {
				fly(&player, scene, world, &pad, seconds);
				// The turret stays where the gunner left it.
				orders.aim_yaw = tank.yaw + tank.turret;
				orders.aim_pitch = tank.gun - 0.10f;
			} else {
				look(&player, &pad, seconds, AIM_LOW, AIM_HIGH);
				orders.drive = pad.move_y;
				orders.steer = pad.move_x;
				orders.aim_yaw = player.yaw;
				orders.aim_pitch = player.pitch;
			}
			tank_move(&tank, scene, world, &orders, seconds);
			// The gun: the right trigger fires it once it has loaded.
			reload = reload > seconds ? reload - seconds : 0.0f;
			if (!player.flying && pad.fire > 0.5f && reload <= 0.0f) {
				for (uint32_t i = 0; i < SHELLS; i++) {
					if (shells[i].live)
						continue;
					Vec3 along;
					tank_muzzle(&tank, scene, &shells[i].at, &along);
					shells[i].velocity = vec3_scale(along, SHELL_SPEED);
					shells[i].age = 0.0f;
					shells[i].live = true;
					tank_fire(&tank);
					reload = RELOAD_SECONDS;
					fired++;
					break;
				}
			}
			for (uint32_t i = 0; i < SHELLS; i++)
				if (shells[i].live)
					(void)shell_fly(&shells[i], &wreck, &smoke, world, seconds, &bursts);
			// The smoke shells: the left bumper throws a fan of them ahead of the turret, to land and smoke there.
			smoke_reload = smoke_reload > seconds ? smoke_reload - seconds : 0.0f;
			if (!player.flying && (pad.pressed & INPUT_GAMEPAD_LEFT_SHOULDER) && smoke_reload <= 0.0f) {
				smoke_screen(&smoke, tank.at, tank.yaw + tank.turret);
				smoke_reload = SMOKE_RELOAD_SECONDS;
				screens++;
			}
			// The right bumper: the smoke drawn small first, or at the screen's size, to see and to time each.
			if ((pad.pressed & INPUT_GAMEPAD_RIGHT_SHOULDER) && smoke_draw_can_small(&smoke_drawing)) {
				small_smoke = !small_smoke;
				xsdk_log_write("app: the right bumper: smoke is now drawn %s", small_smoke ? "small first" : "at the screen's size");
			}
			rammed += ram(&tank, scene, &wreck);
			// What has lost its hold falls, the wreckage moves, and what went this frame leaves the picture.
			wreck_step(&wreck, seconds);
			{
				const uint32_t *gone_pieces = NULL;
				const uint32_t *gone_meshes = NULL;
				const uint32_t gone = wreck_taken(&wreck, &gone_pieces, &gone_meshes);
				for (uint32_t i = 0; i < gone; i++)
					scene_take(scene, gone_pieces[i], gone_meshes[i]);
				// Dust where pieces went: of a few of them a frame, spread among them, as a building that comes down
				// loses hundreds in a second and the air holds only so many puffs.
				const uint32_t every = gone > DUST_PIECES ? gone / DUST_PIECES : 1;
				for (uint32_t i = 0; i < gone; i += every) {
					if (gone_pieces[i] >= header->piece_count)
						continue;
					const PackPiece *const piece = &scene->pieces[gone_pieces[i]];
					float dust[3];
					piece_dust(piece, dust);
					const Vec3 middle = vec3((piece->low[0] + piece->high[0]) * 0.5f, (piece->low[1] + piece->high[1]) * 0.5f,
						(piece->low[2] + piece->high[2]) * 0.5f);
					const Vec3 half = vec3((piece->high[0] - piece->low[0]) * 0.5f + 0.3f, (piece->high[1] - piece->low[1]) * 0.5f + 0.3f,
						(piece->high[2] - piece->low[2]) * 0.5f + 0.3f);
					smoke_dust(&smoke, middle, half, vec3(piece->out[0] * 0.8f, piece->out[1] * 0.8f, piece->out[2] * 0.8f), dust,
						gone > DUST_PIECES ? 1 : 2);
					dusted++;
				}
			}
			// A building told to come down whole burns where it stood, once it is down.
			if (wreck.felled != felled_seen) {
				felled_seen = wreck.felled;
				for (uint32_t b = 0; b < wreck.building_count && b < ALIGHT; b++) {
					const WreckBuilding *const building = &wreck.buildings[b];
					if (!building->doomed || alight[b])
						continue;
					alight[b] = 1;
					Vec3 at = vec3((building->low[0] + building->high[0]) * 0.5f, 0.0f, (building->low[2] + building->high[2]) * 0.5f);
					at.y = world_height(world, at.x, at.z);
					const float across = fminf(building->high[0] - building->low[0], building->high[2] - building->low[2]);
					smoke_fire(&smoke, at, clampf(across * 0.6f, 2.0f, 9.0f), FIRE_WAIT, FIRE_SECONDS);
					fires++;
				}
			}
			smoke_step(&smoke, seconds);
			smoke_shade(&smoke, vec3(scene->header->sun[0], scene->header->sun[1], scene->header->sun[2]), SMOKE_SHADE_PAIRS);
			// The border: whoever is past it, the tank or the eye that flies, has ten seconds to come back.
			const Vec3 at = player.flying ? player.eye : tank.at;
			const bool inside = world_inside(header->border, header->border_count, at.x, at.z);
			if (world_out_of_bounds(&out_seconds, inside, seconds, OUT_OF_BOUNDS_SECONDS)) {
				times_put_back++;
				xsdk_log_write("app: past the border at %.0f, %.0f for %.0f s: back to the start", (double)at.x, (double)at.z,
					(double)OUT_OF_BOUNDS_SECONDS);
				if (player.flying) {
					player.eye = vec3(header->start[0], header->start[1] + EYE_HEIGHT + 1.5f, header->start[2]);
				} else {
					tank_start(&tank, scene, world);
					player.yaw = tank.yaw;
					player.pitch = -0.14f;
				}
			}
		}

		const uint64_t step_us = now_us() - step_start;

		Vec3 eye = player.flying ? player.eye : tank_eye(&tank, scene, world, player.yaw, player.pitch);
		float yaw = player.yaw;
		float pitch = player.pitch;
		if (checking)
			check_camera(scene, frame - 1, &eye, &yaw, &pitch);
		GroundView view;
		ground_view(&view, eye, yaw, pitch, aspect);
		view.near_radius = player.near_radius;
		view.blend = player.blend;
		view.rings = player.rings && !checking;
		view.plain = checking;
		WorldRanges ranges;
		world_ranges(world, player.near_radius, player.blend, &ranges);
		WorldFrustum frustum;
		world_frustum(&view.clip, 0.0f, &frustum);
		const uint64_t select_start = now_us();
		const uint32_t whole_pieces = checking ? world_select(world, &ranges, eye, NULL, patches) : 0;
		const uint32_t pieces = world_select(world, &ranges, eye, &frustum, patches);
		const uint64_t select_us = now_us() - select_start;
		tank_shadow(&tank, scene);
		scene_begin(scene, &view, (float)((now - started) / 1000) / 1000.0f, checking);
		GroundLook land_look;
		scene_ground_look(scene, &land_look);

		uint32_t address;
		const NTSTATUS status = xsdk_present_begin(&address, BEGIN_TIMEOUT_MS);
		if (!NT_SUCCESS(status)) {
			xsdk_log_write("app: xsdk_present_begin failed: 0x%08X", (unsigned)status);
			break;
		}
		// A resolve leaves no target behind, so each frame sets it again; the draws set the rest.
		xsdk_gpu_set_target(width, height);
		// On a frame that is timed, the GPU first finishes what it had.
		const bool timing = playing && frame % TIME_EVERY_FRAMES == 0;
		const bool slow = frame_us > SLOW_FRAME_US && !timed_before;
		timed_before = timing;
		const uint64_t timed_from = timing ? gpu_done() : 0;
		uint64_t timed_scene = 0;
		uint64_t timed_smoke = 0;
		bool drew_small = false;
		uint32_t land_triangles = 0;
		SceneCount drawn = { 0 };
		SmokeDrawn smoked = { 0 };
		const uint64_t draw_start = now_us();
		if (frame > 0) {
			if (!checking)
				ground_draw_sky(ground, &view, &land_look);
			land_triangles = ground_draw(ground, &view, &land_look, &ranges, patches, pieces);
			drawn = scene_draw(scene, &frustum);
			{
				const SceneCount tank_drawn = tank_draw(&tank, scene);
				drawn.things += tank_drawn.things;
				drawn.draws += tank_drawn.draws;
				drawn.triangles += tank_drawn.triangles;
			}
			{
				const SceneCount wreckage = draw_wreckage(scene, &frustum, &wreck, shells);
				drawn.things += wreckage.things;
				drawn.draws += wreckage.draws;
				drawn.triangles += wreckage.triangles;
			}
			if (timing)
				timed_scene = gpu_done();
			// The smoke last, over everything. The last checks' views are each of one puff alone: the first at the screen's
			// size, the rest small first where that can be done.
			if (!checking) {
				smoked = smoke_draw(&smoke_drawing, scene, &view, &smoke, small_smoke);
				drew_small = smoked.small;
			} else if (frame - 1 >= VIEW_SMOKE) {
				check_puff(&check_smoke, &view, frame - 1);
				smoked = smoke_draw(&smoke_drawing, scene, &view, &check_smoke,
					frame - 1 > VIEW_SMOKE && frame - 1 < VIEW_SMOKE_SUNK_FULL && smoke_draw_can_small(&smoke_drawing));
			}
			if (timing)
				timed_smoke = gpu_done();
			scene_end(scene);
		}
		if (out_seconds > 0.0f && !checking)
			draw_warning(width, height, OUT_OF_BOUNDS_SECONDS - out_seconds);
		if (!player.flying && !checking && frame > CHECK_VIEWS)
			draw_mark(&view, &tank, scene, width, height, reload <= 0.0f);
		if (player.text && !checking && frame > 0)
			draw_text(&player, &tank, height, frames_per_second, shown, shown_land, scene->taken);
		const uint64_t draw_us = now_us() - draw_start;
		// The resolve copies eDRAM into the front buffer, then clears eDRAM for the next frame: to the checks' own
		// colour before a frame of theirs, which draws no sky.
		xsdk_gpu_resolve(address, width, height, frame < CHECK_VIEWS ? CHECK_CLEAR_ARGB : ground_horizon_argb);
		if (checking)
			check_view(scene, address, width, height, frame - 1, pieces, whole_pieces, drawn, smoked);
		if (frame == CHECK_VIEWS) {
			small_smoke = smoke_draw_can_small(&smoke_drawing) && smoke_small_right;
			xsdk_log_write("app: smoke is drawn %s", small_smoke ? "small first, then laid over the screen" : "at the screen's size");
		}
		xsdk_present_end();

		if (playing) {
			Run *const runs[2] = { &all, &lately };
			for (uint32_t i = 0; i < 2; i++) {
				runs[i]->frames++;
				runs[i]->slow_frames += slow;
				runs[i]->frame_us += frame_us;
				runs[i]->longest_us = frame_us > runs[i]->longest_us ? frame_us : runs[i]->longest_us;
				runs[i]->select_us += select_us;
				runs[i]->step_us += step_us;
				runs[i]->draw_us += draw_us;
				runs[i]->pieces += pieces;
				runs[i]->things += drawn.things;
				runs[i]->draws += drawn.draws;
				runs[i]->triangles += drawn.triangles + land_triangles;
				runs[i]->puffs += smoked.puffs;
				runs[i]->cover += smoked.cover;
				runs[i]->most_cover = smoked.cover > runs[i]->most_cover ? smoked.cover : runs[i]->most_cover;
				runs[i]->small_frames += drew_small;
				if (timing) {
					runs[i]->timed++;
					runs[i]->gpu_scene_us += timed_scene - timed_from;
					runs[i]->gpu_smoke_us += timed_smoke - timed_scene;
				}
			}
			most_puffs = smoked.puffs > most_puffs ? smoked.puffs : most_puffs;
			// The speed is judged at the radii the app starts with: turned up, they are the player's to pay for.
			if (player.near_radius == NEAR_RADIUS && player.blend == BLEND) {
				judged_frames++;
				judged_slow += slow;
			}
			window_us += frame_us;
			// The text's numbers change twice a second, not every frame, so they can be read.
			if (lately.frames % 30 == 0) {
				frames_per_second = 30e6f / (float)(window_us ? window_us : 1);
				window_us = 0;
				shown = drawn;
				shown_land = land_triangles;
			}
			if (lately.frames >= LOG_EVERY_FRAMES) {
				xsdk_log_write("app: the eye at %.0f, %.0f, %.0f, the tank at %.0f, %.0f, with the near radius %.0f m and the"
							   " blend %.0f m%s",
					(double)eye.x, (double)eye.y, (double)eye.z, (double)tank.at.x, (double)tank.at.z,
					(double)player.near_radius, (double)player.blend, player.flying ? ", flying" : "");
				log_run(&lately);
			}
		} else if (frame == CHECK_VIEWS + 1) {
			log_run(&lately);
		}
	}
	log_run(&lately);
	xsdk_log_write("app: put back from past the border %u times", (unsigned)times_put_back);
	xsdk_log_write("app: the gun fired %u shells; %u pieces of buildings were broken, %u of them by the tank's hull, and "
				   "%u more fell for want of anything to hold them, %u buildings coming down whole; %u pieces were taken from "
				   "the picture",
		(unsigned)fired, (unsigned)wreck.blasted, (unsigned)rammed, (unsigned)wreck.fallen, (unsigned)wreck.felled,
		(unsigned)scene->taken);
	check("app: every piece that broke or fell was taken from the picture", scene->taken == wreck.blasted + wreck.fallen);
	xsdk_log_write("app: %u shells burst, %u lots of smoke shells were thrown and %u fallen buildings burned; %u pieces "
				   "raised dust; %u puffs of smoke and dust were made in all, %u of them in the air at the end, and the most a "
				   "frame drew was %u",
		(unsigned)bursts, (unsigned)screens, (unsigned)fires, (unsigned)dusted, (unsigned)smoke.made,
		(unsigned)smoke_count(&smoke), (unsigned)most_puffs);
	// A burst is SMOKE_BURST_PUFFS puffs; a piece that raises dust, one at the least.
	check("app: every burst threw up its smoke, and every piece that should have raised its dust",
		smoke.made >= bursts * SMOKE_BURST_PUFFS + dusted);
	if (bursts + screens + dusted > 0)
		check("app: where there was smoke in the air, frames drew it", most_puffs > 0);
	smoke_draw_close(&smoke_drawing);
	if (all.frames)
		xsdk_log_write("app: in all %u frames at %.1f a second, %u of them slow", (unsigned)all.frames,
			1e6 * (double)all.frames / (double)all.frame_us, (unsigned)all.slow_frames);
	if (judged_frames >= 600) {
		xsdk_log_write("app: at the radii it starts with, %u frames, %u of them slow", (unsigned)judged_frames,
			(unsigned)judged_slow);
		check("app: at the radii it starts with, fewer than one frame in fifty missed its refresh",
			judged_slow * 50 < judged_frames);
	} else {
		xsdk_log_write("app: %u frames at the radii it starts with is too short a run to judge its speed by",
			(unsigned)judged_frames);
	}
	wreck_free(&wreck);
}

int main(void)
{
	xsdk_log_write("app: Action, a map to test on; press Back to end");
	const NTSTATUS splash = xsdk_splash_show(SPLASH_MS);
	if (!NT_SUCCESS(splash))
		xsdk_log_write("app: xsdk_splash_show failed: 0x%08X", (unsigned)splash);
	NTSTATUS status = xsdk_gpu_open();
	if (!NT_SUCCESS(status)) {
		xsdk_log_write("app: xsdk_gpu_open failed: 0x%08X", (unsigned)status);
		return 1;
	}
	// From here the title's exit gives back whatever is still open.
	status = xsdk_text_open();
	if (!NT_SUCCESS(status)) {
		xsdk_log_write("app: xsdk_text_open failed: 0x%08X", (unsigned)status);
		return 1;
	}
	static World world;
	static Ground ground;
	static Scene scene;
	const uint64_t start = now_us();
	if (assets_heights_bytes != WORLD_HEIGHTS_BYTES || !world_create(&world, assets_heights)) {
		xsdk_log_write("app: the world wasn't made: its heights are %u bytes, or memory ran out", (unsigned)assets_heights_bytes);
		return 1;
	}
	const uint64_t world_made = now_us();
	if (!ground_create(&ground, &world))
		return 1;
	const uint64_t ground_made = now_us();
	const bool loaded = scene_load(&scene, SCENE_PATH);
	check("app: the map's pack, scene.bin beside the .xex, is this build's and was read whole", loaded);
	if (!loaded) {
		log_checks();
		return 1;
	}
	xsdk_log_write("app: the world took %u ms to make, the land %u ms and the map %u ms to read and build",
		(unsigned)((world_made - start) / 1000), (unsigned)((ground_made - world_made) / 1000),
		(unsigned)((now_us() - ground_made) / 1000));
	uint32_t width = 0;
	uint32_t height = 0;
	status = xsdk_present_open(XSDK_DISPLAY_720P, BUFFERS, SWAP_INTERVAL, &width, &height);
	if (!NT_SUCCESS(status)) {
		xsdk_log_write("app: xsdk_present_open failed: 0x%08X", (unsigned)status);
		return 1;
	}
	xsdk_log_write("app: the display is %ux%u", (unsigned)width, (unsigned)height);
	run(&ground, &scene, &world, width, height);
	xsdk_present_close();
	scene_free(&scene);
	ground_free(&ground);
	world_free(&world);
	xsdk_text_close();
	status = xsdk_gpu_close();
	if (!NT_SUCCESS(status))
		xsdk_log_write("app: xsdk_gpu_close failed: 0x%08X", (unsigned)status);
	xsdk_log_write("app: done");
	log_checks();
	return 0;
}

// The checks: what the app can tell of itself from the log, as nobody building it can see the screen.

static uint32_t passed_count;
static uint32_t failed_count;

static void check(const char *name, bool passed)
{
	xsdk_log_write("%s: %s", passed ? "PASS" : "FAIL", name);
	passed_count += passed;
	failed_count += !passed;
}

static void log_checks(void)
{
	xsdk_log_write("checks: %u passed, %u failed", (unsigned)passed_count, (unsigned)failed_count);
}

// The pieces of land chosen for where a player starts, as tests/host_test.c checks them for many eyes on the build's
// machine: here on the console's own arithmetic.
static void check_selection(const World *world, const Player *player, Vec3 eye, float aspect)
{
	WorldRanges ranges;
	world_ranges(world, player->near_radius, player->blend, &ranges);
	xsdk_log_write("app: with the near radius %.0f m and the blend %.0f m the land's levels reach %.0f, %.0f, %.0f, %.0f,"
				   " %.0f and %.0f m",
		(double)player->near_radius, (double)player->blend, (double)ranges.reach[0], (double)ranges.reach[1],
		(double)ranges.reach[2], (double)ranges.reach[3], (double)ranges.reach[4], (double)ranges.reach[5]);
	char why[160] = "";
	const uint32_t whole = world_select(world, &ranges, eye, NULL, patches);
	const bool sound = whole < WORLD_PATCHES_MAX && world_check(world, &ranges, eye, patches, whole, why, sizeof why);
	if (!sound)
		xsdk_log_write("app: the pieces chosen aren't sound: %s", why);
	check("app: the pieces chosen draw all the map once, their levels meeting in step", sound);
	GroundView view;
	ground_view(&view, eye, player->yaw, player->pitch, aspect);
	WorldFrustum frustum;
	world_frustum(&view.clip, 0.0f, &frustum);
	const uint32_t in_view = world_select(world, &ranges, eye, &frustum, patches);
	const bool culled =
		in_view < whole && world_check_culled(world, &ranges, eye, &frustum, patches, in_view, why, sizeof why);
	if (!culled)
		xsdk_log_write("app: the pieces in view aren't sound: %s", why);
	xsdk_log_write("app: a player's first view draws %u pieces of the %u about them", (unsigned)in_view, (unsigned)whole);
	check("app: the view leaves out only pieces it can't see", culled);
}

// A frame the GPU has resolved, into frame_pixels. The frame lies in memory as a tiled texture does, so a download
// untiles it, and holds each pixel's bytes B, G, R, then A (xsdk:docs/HARDWARE.md, "A title's buffer on screen").
static bool read_frame(uint32_t address, uint32_t width, uint32_t height)
{
	XsdkTexture frame;
	if (width > MAX_WIDTH || height > MAX_HEIGHT ||
		!NT_SUCCESS(xsdk_texture_init(&frame, XSDK_FORMAT_A8R8G8B8, width, height, 1, true)))
		return false;
	xsdk_texture_attach(&frame, xsdk_present_pixels(address));
	xsdk_texture_download_rows(&frame, 0, 0, height, frame_pixels, width * 4);
	return true;
}

// A check's frame, read back once the GPU has finished it. Such a frame has the land in one plain colour and
// everything that stands on it in another, on a clear colour, with no sky.
//
// With no roll, a column of the screen is one upright slice of the world, and ground that is a height at each place
// can't hide sky below it: so down every column, once the ground starts, the rest is ground or what stands on it. A
// pixel of the clear colour under ground is a hole: a seam open between two pieces, or a piece left out.
//
// The first view looks down on the map from high over its middle, where roofs lie below, single faces seen from
// above: if none show, the console takes a face's front the other way round from what scene.c assumed, and the app
// turns it about before the second view, which looks again.
static void check_view(Scene *scene, uint32_t address, uint32_t width, uint32_t height, uint32_t view, uint32_t pieces,
	uint32_t whole_pieces, SceneCount drawn, SmokeDrawn smoked)
{
	const uint64_t start = now_us();
	const NTSTATUS status = xsdk_gpu_wait(xsdk_gpu_fence(), FENCE_TIMEOUT_MS);
	if (!NT_SUCCESS(status))
		xsdk_log_write("app: xsdk_gpu_wait failed: 0x%08X", (unsigned)status);
	const bool got = NT_SUCCESS(status) && read_frame(address, width, height);
	uint32_t land_pixels = 0;
	uint32_t thing_pixels = 0;
	uint32_t other_pixels = 0;
	// Those of neither that lie about the middle of the screen: a quarter in from each side, a tenth from top and bottom.
	uint32_t middle_other = 0;
	// Those in the top half of the screen; and those up and to the left: in its left half but for its first eighth, and
	// its top three fifths.
	uint32_t upper_other = 0;
	uint32_t corner_other = 0;
	uint32_t holes = 0;
	uint32_t ground_columns = 0;
	uint32_t first_hole_x = 0;
	uint32_t first_hole_y = 0;
	uint32_t first_other = 0;
	for (uint32_t x = 0; got && x < width; x++) {
		bool below_ground = false;
		for (uint32_t y = 0; y < height; y++) {
			const uint32_t pixel = __builtin_bswap32(frame_pixels[y * width + x]);
			const bool red = (pixel >> 16 & 0xFF) > 0xC0;
			const bool green = (pixel >> 8 & 0xFF) > 0xC0;
			const bool blue = (pixel & 0xFF) > 0xC0;
			const bool dark_red = (pixel >> 16 & 0xFF) < 0x40;
			const bool dark_green = (pixel >> 8 & 0xFF) < 0x40;
			const bool dark_blue = (pixel & 0xFF) < 0x40;
			const bool land = red && dark_green && blue;
			const bool thing = red && green && dark_blue;
			const bool clear = dark_red && green && dark_blue;
			land_pixels += land;
			thing_pixels += thing;
			if (!land && !thing && !clear) {
				middle_other += x >= width / 4 && x < width * 3 / 4 && y >= height / 10 && y < height * 9 / 10;
				upper_other += y < height / 2;
				corner_other += x >= width / 8 && x < width / 2 && y < height * 3 / 5;
				if (!other_pixels++)
					first_other = pixel;
			}
			if (land) {
				below_ground = true;
			} else if (clear && below_ground && !holes++) {
				first_hole_x = x;
				first_hole_y = y;
			}
		}
		ground_columns += below_ground;
	}
	xsdk_log_write("app: check view %u drew %u pieces of land of %u, and %u things in %u draws and %u triangles; %u pixels"
				   " of land, %u of things, %u of neither; %u columns with ground, %u holes; read in %u ms",
		(unsigned)view, (unsigned)pieces, (unsigned)whole_pieces, (unsigned)drawn.things, (unsigned)drawn.draws,
		(unsigned)drawn.triangles, (unsigned)land_pixels, (unsigned)thing_pixels, (unsigned)other_pixels,
		(unsigned)ground_columns, (unsigned)holes, (unsigned)((now_us() - start) / 1000));
	if (holes)
		xsdk_log_write("app: the first hole is at %u, %u", (unsigned)first_hole_x, (unsigned)first_hole_y);
	if (other_pixels)
		xsdk_log_write("app: the first pixel of none of the plain colours held %08X", (unsigned)first_other);
	const uint32_t all_pixels = width * height;
	char name[TEXT_MAX];
	// How the view's smoke was drawn, whether it came out right, and how many pixels the first puff took.
	const char *const how = smoked.small ? "small first" : "at the screen's size";
	static uint32_t puff_pixels;
	bool right = true;
	switch (view) {
	case VIEW_DOWN:
		// Not a check that can fail: it finds which way round the console takes a face.
		if (got && thing_pixels < all_pixels / 50) {
			xsdk_log_write("app: the roofs didn't show from above with fronts counter-clockwise: taking them clockwise");
			scene_winding(scene, true);
		} else {
			xsdk_log_write("app: the roofs show from above with fronts counter-clockwise");
		}
		break;
	case VIEW_DOWN_AGAIN:
		check("app: from above, the map is land and roofs, faces the right way round and no hole in it",
			got && thing_pixels > all_pixels / 50 && land_pixels > all_pixels / 4 &&
				land_pixels + thing_pixels == all_pixels);
		break;
	case VIEW_STREET:
		(void)snprintf(name, sizeof name, "app: check view %u shows ground down every column with no hole in it", (unsigned)view);
		check(name, got && holes == 0 && other_pixels == 0 && ground_columns == width);
		check("app: along the ground the land and what stands on it both show",
			land_pixels > all_pixels / 20 && thing_pixels > all_pixels / 200);
		check("app: the view draws fewer pieces of land than lie about the eye", pieces > 0 && pieces < whole_pieces);
		break;
	case VIEW_SMOKE: {
		// One pale puff before the eye, over a clear sky, drawn at the screen's size: the GPU is asked to blend, to take
		// corners the CPU wrote that frame, to light a cloud by its six pictures, and to read the frame's depth.
		const uint32_t middle = got ? __builtin_bswap32(frame_pixels[height / 2 * width + width / 2]) : 0;
		xsdk_log_write("app: of smoke the view drew %u puffs, covering %u hundredths of the screen: %u pixels of them, %u"
					   " about the middle, and the middle one held %08X",
			(unsigned)smoked.puffs, (unsigned)smoked.cover, (unsigned)other_pixels, (unsigned)middle_other, (unsigned)middle);
		check("app: a puff of smoke before the eye shows about the middle of the screen and nowhere else",
			got && smoked.puffs == 1 && !smoked.small && other_pixels > all_pixels / 50 && other_pixels < all_pixels / 4 &&
				middle_other == other_pixels && land_pixels == 0 && thing_pixels == 0);
		check("app: the puff is lit, and hides the sky where it is thickest",
			(middle >> 16 & 0xFF) > 0x50 && (middle >> 8 & 0xFF) > 0x50 && (middle & 0xFF) > 0x50);
		puff_pixels = other_pixels;
		break;
	}
	case VIEW_SMOKE_SMALL: {
		// The same puff up and to the left of the middle, drawn small first and laid over the screen where that can be
		// done: it must land where it was drawn for, the right way up, and be as large.
		const uint32_t there = got ? __builtin_bswap32(frame_pixels[height * 3 / 10 * width + width * 8 / 25]) : 0;
		xsdk_log_write("app: of smoke drawn %s the view drew %u puffs: %u pixels of them, %u up and to the left, against"
					   " %u at the screen's size, and the one at its middle held %08X",
			how, (unsigned)smoked.puffs, (unsigned)other_pixels, (unsigned)corner_other, (unsigned)puff_pixels,
			(unsigned)there);
		const bool placed = got && smoked.puffs == 1 && other_pixels > all_pixels / 50 && other_pixels < all_pixels / 4 &&
			corner_other == other_pixels && land_pixels == 0 && thing_pixels == 0;
		const bool sized = other_pixels * 5 > puff_pixels * 4 && other_pixels * 4 < puff_pixels * 5;
		const bool lit = (there >> 16 & 0xFF) > 0x50 && (there >> 8 & 0xFF) > 0x50 && (there & 0xFF) > 0x50;
		(void)snprintf(name, sizeof name, "app: a puff drawn %s shows up and to the left of the middle and nowhere else", how);
		check(name, placed);
		(void)snprintf(name, sizeof name, "app: drawn %s the puff is lit, and as large as at the screen's size", how);
		check(name, sized && lit);
		right = placed && sized && lit;
		break;
	}
	case VIEW_SMOKE_SUNK:
	case VIEW_SMOKE_SUNK_FULL:
		// A puff far under the ground, seen from above: the ground's depth must hide all of it.
		(void)snprintf(name, sizeof name, "app: a puff under the ground, drawn %s, shows nowhere", how);
		right = got && smoked.puffs == 1 && other_pixels == 0 && land_pixels + thing_pixels == all_pixels;
		check(name, right);
		break;
	case VIEW_SMOKE_HALF:
	case VIEW_SMOKE_HALF_FULL:
		// A puff with its middle in the ground, seen from above at a slant: the ground comes forward through it down
		// the screen, so its top shows and its bottom is gone, with no line between them. The frame's depth read
		// upside down would show the bottom instead.
		xsdk_log_write("app: of a puff half in the ground, drawn %s, the view drew %u pixels: %u in the top half of the"
					   " screen and %u in the bottom, %u of them about the middle",
			how, (unsigned)other_pixels, (unsigned)upper_other, (unsigned)(other_pixels - upper_other),
			(unsigned)middle_other);
		(void)snprintf(name, sizeof name, "app: a puff half in the ground, drawn %s, shows above where it meets the ground", how);
		right = got && smoked.puffs == 1 && upper_other > all_pixels / 200 && middle_other == other_pixels &&
			upper_other > 2 * (other_pixels - upper_other);
		check(name, right);
		break;
	default:
		check("app: a view of the sky alone shows no ground and nothing standing",
			got && land_pixels == 0 && thing_pixels == 0 && other_pixels == 0);
		break;
	}
	// Smoke that came out wrong drawn small first is drawn at the screen's size from then on.
	if (smoked.small && !right)
		smoke_small_right = false;
}
