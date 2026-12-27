// Action, stage 1 of its renderer: the two radii, on the ground alone. An island to walk and fly over, drawn at its
// finest inside the near radius and coarser by steps past it, each step blended by distance so that none shows
// (src/world.h), under a sky, with the hills' shadows baked by the build (tools/bake.c).
//
// The controls: the left stick moves and the right one looks; a click of the left stick runs. Y flies or walks, and
// flying the triggers rise and sink. The D-pad tunes the radii: left and right the near radius, up and down the
// blend before it. X shows the levels in colours. Start hides the text. Back ends, as does the Guide's Xbox Home.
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
#include "world.h"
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
	MAX_WIDTH = 1280,
	MAX_HEIGHT = 720,
	CONTROLLERS = 4,
	// Frames 1 to CHECK_VIEWS are the checks' own: plain views the app reads back. Frame 0 lands on whatever eDRAM
	// held.
	CHECK_VIEWS = 4,
	TEXT_MAX = 128,
	LOG_EVERY_FRAMES = 900,
	// A held D-pad repeats after this many frames, then every few.
	REPEAT_AFTER_FRAMES = 24,
	REPEAT_EVERY_FRAMES = 4,
	// A frame this long missed its refresh.
	SLOW_FRAME_US = 25000,
};

// Colours stay out of the enum: one past INT_MAX would make every constant in it unsigned (xsdk:docs/PITFALLS.md,
// "Colours in an enum").
static const uint32_t CHECK_CLEAR_ARGB = 0xFF00FF00;
static const uint32_t TEXT_ARGB = 0xFFFFFFFF;
static const uint32_t TEXT_SHADOW_ARGB = 0xFF000000;

// Sticks at rest read a little off centre, so smaller readings count as none.
static const float STICK_DEAD_ZONE = 0.24f;
static const float EYE_HEIGHT = 1.7f;
static const float WALK_SPEED = 5.5f;
static const float RUN_SPEED = 10.0f;
static const float FLY_SPEED = 45.0f;
static const float FLY_FAST_SPEED = 180.0f;
static const float LOOK_YAW = 2.6f;
static const float LOOK_PITCH = 1.8f;
static const float PITCH_LIMIT = 1.45f;
// How far past the map an eye may go, and how high.
static const float ROAM = 1200.0f;
static const float CEILING = 1500.0f;
static const float NEAR_RADIUS = 50.0f;
static const float NEAR_RADIUS_STEP = 5.0f;
static const float NEAR_RADIUS_MIN = 10.0f;
static const float NEAR_RADIUS_MAX = 200.0f;
static const float BLEND = 15.0f;
static const float BLEND_MIN = 1.0f;

typedef struct {
	Vec3 eye;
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
	uint32_t pieces;
	uint32_t triangles;
	uint32_t missed_before;
} Run;

static WorldPatch patches[WORLD_PATCHES_MAX];
static uint32_t frame_pixels[MAX_HEIGHT * MAX_WIDTH];

static void check(const char *name, bool passed);
static void log_checks(void);
static void check_selection(const World *world, const Player *player, float aspect);
static void check_view(uint32_t address, uint32_t width, uint32_t height, uint32_t view, uint32_t pieces,
	uint32_t whole_pieces, uint32_t triangles);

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
	if (pad->pressed & INPUT_GAMEPAD_Y)
		player->flying = !player->flying;
}

static void move(Player *player, const World *world, const Pad *pad, float seconds)
{
	// The look turns faster the further the stick is pushed, and slowly near its middle, to aim by.
	player->yaw += pad->look_x * fabsf(pad->look_x) * LOOK_YAW * seconds;
	if (player->yaw > 3.1415927f)
		player->yaw -= 6.2831853f;
	if (player->yaw < -3.1415927f)
		player->yaw += 6.2831853f;
	player->pitch = clampf(player->pitch + pad->look_y * fabsf(pad->look_y) * LOOK_PITCH * seconds, -PITCH_LIMIT, PITCH_LIMIT);

	const bool fast = pad->down & INPUT_GAMEPAD_LEFT_THUMB;
	const Vec3 ahead = vec3(cosf(player->yaw), 0.0f, sinf(player->yaw));
	const Vec3 right = vec3(-sinf(player->yaw), 0.0f, cosf(player->yaw));
	if (player->flying) {
		const Vec3 forward =
			vec3(cosf(player->pitch) * cosf(player->yaw), sinf(player->pitch), cosf(player->pitch) * sinf(player->yaw));
		const float speed = (fast ? FLY_FAST_SPEED : FLY_SPEED) * seconds;
		player->eye = vec3_add(player->eye, vec3_scale(forward, pad->move_y * speed));
		player->eye = vec3_add(player->eye, vec3_scale(right, pad->move_x * speed));
		player->eye.y += pad->rise * speed;
	} else {
		const float speed = (fast ? RUN_SPEED : WALK_SPEED) * seconds;
		player->eye = vec3_add(player->eye, vec3_scale(ahead, pad->move_y * speed));
		player->eye = vec3_add(player->eye, vec3_scale(right, pad->move_x * speed));
	}
	const float map = (float)WORLD_CELLS;
	player->eye.x = clampf(player->eye.x, -ROAM, map + ROAM);
	player->eye.z = clampf(player->eye.z, -ROAM, map + ROAM);
	const float standing = world_height(world, player->eye.x, player->eye.z) + EYE_HEIGHT;
	if (player->flying) {
		player->eye.y = clampf(player->eye.y, standing, CEILING);
	} else {
		// The eye follows the ground a little behind it, so a step in the ground isn't a jolt.
		const float share = clampf(12.0f * seconds, 0.0f, 1.0f);
		player->eye.y += (standing - player->eye.y) * share;
	}
}

static void draw_line(int32_t x, int32_t y, uint32_t scale, const char *text)
{
	xsdk_text_draw(x + (int32_t)scale, y + (int32_t)scale, scale, TEXT_SHADOW_ARGB, text);
	xsdk_text_draw(x, y, scale, TEXT_ARGB, text);
}

// The text over the picture: what the radii are set to and what the frame cost, then the controls.
static void draw_text(const Player *player, uint32_t height, float frames_per_second, uint32_t pieces, uint32_t triangles)
{
	char line[TEXT_MAX];
	(void)snprintf(line, sizeof line, "Near radius %.0f m   Blend %.0f m   %.0f fps   %u pieces   %u triangles%s",
		(double)player->near_radius, (double)player->blend, (double)frames_per_second, (unsigned)pieces,
		(unsigned)triangles, player->flying ? "   Flying" : "");
	draw_line(40, 30, 1, line);
	draw_line(40, (int32_t)height - 74, 1,
		"Left stick: move (click to run)   Right stick: look   Y: fly or walk   Triggers: rise and sink");
	draw_line(40, (int32_t)height - 50, 1,
		"D-pad left/right: near radius   D-pad up/down: blend   X: show the levels   Start: hide this   Back: end");
}

// The view a check frame takes: fixed, so a run can be told from the last.
static void check_camera(const World *world, uint32_t view, Vec3 *eye, float *yaw, float *pitch)
{
	const float middle = (float)WORLD_CELLS / 2.0f;
	const Vec3 standing = vec3_add(world->spawn, vec3(0.0f, EYE_HEIGHT, 0.0f));
	switch (view) {
	case 0:
		// Standing where a player starts, looking a little down across the island.
		*eye = standing;
		*yaw = 0.6f;
		*pitch = -0.12f;
		break;
	case 1:
		// High over the middle, looking down at all of it: every level and every place two levels meet.
		*eye = vec3(middle, world_height(world, middle, middle) + 220.0f, middle);
		*yaw = 2.2f;
		*pitch = -0.75f;
		break;
	case 2:
		// Standing, turned most of the way round and looking further down.
		*eye = standing;
		*yaw = -2.6f;
		*pitch = -0.4f;
		break;
	default:
		// Standing, looking up at the sky alone.
		*eye = standing;
		*yaw = 1.0f;
		*pitch = 1.25f;
		break;
	}
}

static void log_run(Run *run)
{
	XsdkPresentStats stats = { 0 };
	xsdk_present_stats(&stats);
	if (run->frames) {
		xsdk_log_write("run: %u frames at %.1f a second, %u of them slow, the longest %.1f ms; %u pieces and %u triangles"
					   " a frame; choosing the pieces took %u us a frame; %u refreshes missed",
			(unsigned)run->frames, 1e6 * (double)run->frames / (double)run->frame_us, (unsigned)run->slow_frames,
			(double)run->longest_us / 1000.0, (unsigned)(run->pieces / run->frames),
			(unsigned)(run->triangles / run->frames), (unsigned)(run->select_us / run->frames),
			(unsigned)(stats.missed - run->missed_before));
	}
	*run = (Run){ .missed_before = stats.missed };
}

// Each frame: read the controller, move, choose the pieces of ground for where the eye now is and looks, draw the
// sky, the ground and the text into eDRAM, then resolve eDRAM into the next front buffer and show it. The pieces are
// chosen in the frame that draws them, from the eye as it is in that frame, so however fast the view turns there is
// never a frame that shows what an earlier one chose.
static void run(const Ground *ground, const World *world, uint32_t width, uint32_t height)
{
	const float aspect = (float)width / (float)height;
	Player player = {
		.eye = vec3_add(world->spawn, vec3(0.0f, EYE_HEIGHT, 0.0f)),
		.yaw = 0.6f,
		.pitch = -0.05f,
		.near_radius = NEAR_RADIUS,
		.blend = BLEND,
		.text = true,
	};
	check_selection(world, &player, aspect);
	Run all = { 0 };
	Run lately = { 0 };
	uint64_t before = now_us();
	float frames_per_second = 60.0f;
	uint64_t window_us = 0;
	uint32_t shown_pieces = 0;
	uint32_t shown_triangles = 0;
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
		if (playing) {
			tune(&player, &pad);
			move(&player, world, &pad, clampf((float)frame_us / 1e6f, 0.001f, 0.1f));
		}

		Vec3 eye = player.eye;
		float yaw = player.yaw;
		float pitch = player.pitch;
		if (checking)
			check_camera(world, frame - 1, &eye, &yaw, &pitch);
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

		uint32_t address;
		const NTSTATUS status = xsdk_present_begin(&address, BEGIN_TIMEOUT_MS);
		if (!NT_SUCCESS(status)) {
			xsdk_log_write("app: xsdk_present_begin failed: 0x%08X", (unsigned)status);
			break;
		}
		// A resolve leaves no target behind, so each frame sets it again; the draws set the rest.
		xsdk_gpu_set_target(width, height);
		if (!checking)
			ground_draw_sky(ground, &view);
		const uint32_t triangles = frame == 0 ? 0 : ground_draw(ground, &view, &ranges, patches, pieces);
		if (player.text && !checking && frame > 0)
			draw_text(&player, height, frames_per_second, shown_pieces, shown_triangles);
		// The resolve copies eDRAM into the front buffer, then clears eDRAM for the next frame: to the checks' own
		// colour before a frame of theirs, which draws no sky.
		xsdk_gpu_resolve(address, width, height, frame < CHECK_VIEWS ? CHECK_CLEAR_ARGB : ground_horizon_argb);
		if (checking)
			check_view(address, width, height, frame - 1, pieces, whole_pieces, triangles);
		xsdk_present_end();

		if (playing) {
			Run *const runs[2] = { &all, &lately };
			for (uint32_t i = 0; i < 2; i++) {
				runs[i]->frames++;
				runs[i]->slow_frames += frame_us > SLOW_FRAME_US;
				runs[i]->frame_us += frame_us;
				runs[i]->longest_us = frame_us > runs[i]->longest_us ? frame_us : runs[i]->longest_us;
				runs[i]->select_us += select_us;
				runs[i]->pieces += pieces;
				runs[i]->triangles += triangles;
			}
			window_us += frame_us;
			// The text's numbers change twice a second, not every frame, so they can be read.
			if (lately.frames % 30 == 0) {
				frames_per_second = 30e6f / (float)(window_us ? window_us : 1);
				window_us = 0;
				shown_pieces = pieces;
				shown_triangles = triangles;
			}
			if (lately.frames >= LOG_EVERY_FRAMES) {
				xsdk_log_write("app: at %.0f, %.0f, %.0f with the near radius %.0f m and the blend %.0f m%s",
					(double)player.eye.x, (double)player.eye.y, (double)player.eye.z, (double)player.near_radius,
					(double)player.blend, player.flying ? ", flying" : "");
				log_run(&lately);
			}
		} else if (frame == CHECK_VIEWS + 1) {
			log_run(&lately);
		}
	}
	log_run(&lately);
	if (all.frames >= 600) {
		xsdk_log_write("app: in all %u frames at %.1f a second, %u of them slow", (unsigned)all.frames,
			1e6 * (double)all.frames / (double)all.frame_us, (unsigned)all.slow_frames);
		check("app: fewer than one frame in fifty missed its refresh", all.slow_frames * 50 < all.frames);
	} else {
		xsdk_log_write("app: %u frames is too short a run to judge its speed by", (unsigned)all.frames);
	}
}

int main(void)
{
	xsdk_log_write("app: Action, the two radii on the ground; press Back to end");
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
	const uint64_t start = now_us();
	if (assets_heights_bytes != WORLD_HEIGHTS_BYTES || !world_create(&world, assets_heights)) {
		xsdk_log_write("app: the world wasn't made: its heights are %u bytes, or memory ran out", (unsigned)assets_heights_bytes);
		return 1;
	}
	const uint64_t world_made = now_us();
	if (!ground_create(&ground, &world))
		return 1;
	xsdk_log_write("app: the world took %u ms to make and the ground %u ms; a player starts at %.0f, %.0f, %.0f",
		(unsigned)((world_made - start) / 1000), (unsigned)((now_us() - world_made) / 1000), (double)world.spawn.x,
		(double)world.spawn.y, (double)world.spawn.z);
	uint32_t width = 0;
	uint32_t height = 0;
	status = xsdk_present_open(XSDK_DISPLAY_720P, BUFFERS, SWAP_INTERVAL, &width, &height);
	if (!NT_SUCCESS(status)) {
		xsdk_log_write("app: xsdk_present_open failed: 0x%08X", (unsigned)status);
		return 1;
	}
	xsdk_log_write("app: the display is %ux%u", (unsigned)width, (unsigned)height);
	run(&ground, &world, width, height);
	xsdk_present_close();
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

// The pieces chosen for where a player starts, as tests/host_test.c checks them for many eyes on the build's machine:
// here on the console's own arithmetic.
static void check_selection(const World *world, const Player *player, float aspect)
{
	WorldRanges ranges;
	world_ranges(world, player->near_radius, player->blend, &ranges);
	xsdk_log_write("app: with the near radius %.0f m and the blend %.0f m the levels reach %.0f, %.0f, %.0f, %.0f, %.0f"
				   " and %.0f m",
		(double)player->near_radius, (double)player->blend, (double)ranges.reach[0], (double)ranges.reach[1],
		(double)ranges.reach[2], (double)ranges.reach[3], (double)ranges.reach[4], (double)ranges.reach[5]);
	char why[160] = "";
	const uint32_t whole = world_select(world, &ranges, player->eye, NULL, patches);
	const bool sound = whole < WORLD_PATCHES_MAX && world_check(world, &ranges, player->eye, patches, whole, why, sizeof why);
	if (!sound)
		xsdk_log_write("app: the pieces chosen aren't sound: %s", why);
	check("app: the pieces chosen draw all the map once, their levels meeting in step", sound);
	GroundView view;
	ground_view(&view, player->eye, player->yaw, player->pitch, aspect);
	WorldFrustum frustum;
	world_frustum(&view.clip, 0.0f, &frustum);
	const uint32_t in_view = world_select(world, &ranges, player->eye, &frustum, patches);
	const bool culled = in_view < whole &&
		world_check_culled(world, &ranges, player->eye, &frustum, patches, in_view, why, sizeof why);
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

// A check's frame, read back once the GPU has finished it. Such a frame has the ground in one plain colour on a
// clear one and no sky. With no roll, a column of the screen is one upright slice of the world, and ground that is
// a height at each place can't hide sky below it: so down every column, once the ground starts, the rest is ground.
// A pixel of the clear colour under ground is a hole, a seam open between two pieces or a piece left out.
static void check_view(uint32_t address, uint32_t width, uint32_t height, uint32_t view, uint32_t pieces,
	uint32_t whole_pieces, uint32_t triangles)
{
	const uint64_t start = now_us();
	const NTSTATUS status = xsdk_gpu_wait(xsdk_gpu_fence(), FENCE_TIMEOUT_MS);
	if (!NT_SUCCESS(status))
		xsdk_log_write("app: xsdk_gpu_wait failed: 0x%08X", (unsigned)status);
	const bool got = NT_SUCCESS(status) && read_frame(address, width, height);
	uint32_t ground_pixels = 0;
	uint32_t other_pixels = 0;
	uint32_t holes = 0;
	uint32_t ground_columns = 0;
	uint32_t first_hole_x = 0;
	uint32_t first_hole_y = 0;
	uint32_t first_other = 0;
	for (uint32_t x = 0; got && x < width; x++) {
		bool below_ground = false;
		for (uint32_t y = 0; y < height; y++) {
			const uint32_t pixel = __builtin_bswap32(frame_pixels[y * width + x]);
			const uint32_t red = pixel >> 16 & 0xFF;
			const uint32_t green = pixel >> 8 & 0xFF;
			const uint32_t blue = pixel & 0xFF;
			const bool ground = red > 0xC0 && green < 0x40 && blue > 0xC0;
			const bool clear = red < 0x40 && green > 0xC0 && blue < 0x40;
			ground_pixels += ground;
			if (!ground && !clear && !other_pixels++)
				first_other = pixel;
			if (ground) {
				below_ground = true;
			} else if (below_ground && !holes++) {
				first_hole_x = x;
				first_hole_y = y;
			}
		}
		ground_columns += below_ground;
	}
	xsdk_log_write("app: check view %u drew %u pieces of %u, %u triangles; %u pixels of ground in %u columns, %u holes,"
				   " %u pixels of neither colour; read in %u ms",
		(unsigned)view, (unsigned)pieces, (unsigned)whole_pieces, (unsigned)triangles, (unsigned)ground_pixels,
		(unsigned)ground_columns, (unsigned)holes, (unsigned)other_pixels, (unsigned)((now_us() - start) / 1000));
	if (holes)
		xsdk_log_write("app: the first hole is at %u, %u", (unsigned)first_hole_x, (unsigned)first_hole_y);
	if (other_pixels)
		xsdk_log_write("app: the first pixel of neither colour held %08X", (unsigned)first_other);
	char name[TEXT_MAX];
	if (view + 1 < CHECK_VIEWS) {
		(void)snprintf(name, sizeof name, "app: check view %u shows ground down every column with no hole in it", (unsigned)view);
		check(name, got && holes == 0 && other_pixels == 0 && ground_columns == width);
		(void)snprintf(name, sizeof name, "app: check view %u draws fewer pieces than lie about the eye", (unsigned)view);
		check(name, pieces > 0 && pieces < whole_pieces);
	} else {
		check("app: a view of the sky alone shows no ground", got && ground_pixels == 0 && other_pixels == 0);
		check("app: a view of the sky alone draws few of the pieces about the eye", pieces * 4 < whole_pieces);
	}
}
