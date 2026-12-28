# An Xbox 360 homebrew app, built with xSDK

This repository is, or was made from, `x360-app-template`: an app for a modified Xbox 360, written in C against
[xSDK](https://github.com/xenosworks/xsdk), an open-source SDK that builds `.xex` titles for the retail kernel. Nothing
here uses Microsoft's XDK or leaked SDK material, and nothing may: facts about the kernel, the GPU or the `.xex` come
from xsdk's docs, Xenia or libxenon.

## The split (the most important rule)

**The Mac only edits, pushes, watches and deploys. Everything Xbox-related is built on GitHub.**

- **On the Mac:** only what macOS ships: git, curl, zsh/sh, osascript, the `security` CLI and the Keychain, plutil,
  openssl, awk, sed. The Mac's work is editing code, committing and pushing, watching the GitHub build, downloading
  the built `.xex`, copying it to the console over FTP, and notifying the user. **Never install a toolchain, a
  compiler, a Homebrew package, Docker or a VM on the Mac, and never try to compile the app there.** If something
  seems to need an install, stop and ask the user first.
- **On GitHub:** the xSDK toolchain, `libxsdk.a`, compiling and packing the `.xex` run only in GitHub Actions on
  `ubuntu-latest` (x86-64, free for public repositories). Never use larger or paid runners.
- **Mac scripts** (`mac/`) are POSIX `sh` and must work with macOS's BSD tools and stock shells: `sed -i ''`, BSD
  `date`, no GNU-only flags, no bash-only syntax, no Python, no `gh`, no `jq` (JSON is read with `plutil -extract`).
- **Secrets:** never commit an IP address, a password or a token. The console's address lives in `mac/.env`, which git
  ignores; the FTP password in the macOS Keychain (`mac/setup-keychain.sh`); the GitHub token in the Keychain through
  git's credential helper, read with `git credential fill`. Never print or log the token or the password, never pass
  either as a command-line argument, and never ask the user to paste one into the chat.

## How the build works

1. `.xsdk-version` pins xsdk to one commit: `9e6de98f6b5d737bce0fecd2864edae94bdd2637` (2026-11-16) as this is written;
   the file decides.
2. `.github/workflows/toolchain.yml` (run by hand) builds xsdk's GCC 15.3, binutils and newlib for `powerpc-xsdk-elf`
   and `libxsdk.a` at that commit, about an hour, and publishes them as the release `toolchain-<xsdk short sha>`. It
   follows xsdk's `docs/GETTING_STARTED.md`, sections 1, 2, 3, 5 and 8.
3. `.github/workflows/build.yml` (every push, or by hand) downloads that release from `CalanGordon/x360-app-template`,
   so copies of the template reuse it and never build a toolchain; unpacks it at `/opt/xsdk`; builds the app with CMake
   (`CMakeLists.txt`, `-DCMAKE_TOOLCHAIN_FILE=/opt/xsdk/xsdk/cmake/xsdk.cmake`, `xsdk_add_xex(app)`); and publishes
   `default.xex` on the rolling release `latest`, with `build.txt` (the commit and the SHA-256) and `NOTICES.txt`.
4. A build that finds no toolchain release fails saying so. The fix is to run the Toolchain workflow in the template
   repository once (`mac/toolchain.sh` there, or its Actions tab), not to build a toolchain anywhere else.

**Moving to another xsdk commit:** change `.xsdk-version` in the template repository, run its Toolchain workflow, then
push. A copy that needs a commit the template has no release for can run its own Toolchain workflow: `build.yml` looks
for the release in its own repository first.

**Not in the toolchain release:** glslang. An app that draws text (`xsdk/text.h`) or clears the screen needs no
shaders of its own, but `xsdk_add_shaders` needs glslang, and HLSL needs glslang-xenon (xsdk's
`docs/GETTING_STARTED.md`, section 4). Adding it means a step in `toolchain.yml` and a new release: agree it with the
user first.

## Where to look in xsdk

Don't guess an API. Clone xsdk into a temporary folder outside this repository, as a read-only reference, at the
pinned commit, and read it there (reading needs no toolchain):

```
git clone https://github.com/xenosworks/xsdk.git "$TMPDIR/xsdk" && git -C "$TMPDIR/xsdk" checkout "$(cat .xsdk-version)"
```

- `docs/GUIDE.md`: the calls by task, in the order a title makes them. Start here.
- `docs/PITFALLS.md`: what breaks a title on the console and not on a PC. Read it before writing code.
- `include/xsdk/*.h`: every call, with a comment each. `samples/` and `tests/`: code that runs on the console.
- `samples/template/AGENTS.md`: xsdk's own rules for an assistant working on a title.
- `docs/GETTING_STARTED.md`: the build the workflows follow. `docs/PARITY.md`: what a title gets and what's missing.
  `docs/HARDWARE.md`: what each console run settled.

The rules the console enforces without a word, from those docs:

- **The CPU is big-endian.** Data made on a PC, in files or arrays, needs its byte order swapped.
- **A resolve undoes the render target, the shaders and texture slot 0.** Set them again every frame, as `src/main.c`
  does with `xsdk_gpu_set_target`.
- **GPU memory takes `volatile uint32_t` stores** or xsdk's `memcpy`; call `xsdk_gpu_invalidate` after writing it.
- **Paths are relative to `game:\`,** the folder the `.xex` was launched from, or name a drive (`game:/data/a.bin`,
  `hdd:`, `usb:`). A path starting with `/` is a kernel device path, not a POSIX one.
- **End on a button the app reads,** never by itself while the Guide may be open: that hangs the console.
  `src/main.c`'s `exit_pressed` shows how.
- **Keep big arrays off the stack** (1 MB); pace frames with `xsdk_present_begin`, not sleeps; keep 32-bit colours
  out of enums.
- Check every call that can fail and log it with its status as `0x%08X`. Code builds with `-Wall -Wextra -Werror`.

## Files on the console

- **FATX names hold 42 characters at most,** files and folders alike (xsdk's `docs/HARDWARE.md`, "Shaders compiled as
  the game asks": a 44-character name failed with `0xC0000033`). A download written as `<name>.part` leaves 37.
- **FATX takes a limited set of characters.** Keep names to ASCII letters, digits, `-`, `_` and `.`; it refuses, among
  others, `< > : " / \ | ? * + , ; =` and anything outside ASCII.
- **Apps go in `Hdd1:\Apps\<name>\`,** one folder each, the `.xex` named `default.xex`. `<name>` is the repository's
  name, which `mac/deploy.sh` reads from the git remote, so the repository's name must be a FATX name too.
- **The log is beside the `.xex`, named after it:** `Hdd1:\Apps\<name>\default.log` (`game:\default.log` to the app).
- Aurora finds the app once `Hdd1:\Apps` is among its scan paths; its file browser launches it either way.

## Shipping

`mac/ship.sh` is the whole loop: push the branch, follow the build, copy `default.xex` to the console, notify.
Commit first; only commits ship.

| Script | What it does |
|---|---|
| `mac/ship.sh [--rebuild] [--no-deploy] [ip]` | `git push`, then `watch-build.sh` |
| `mac/watch-build.sh [--rebuild] [--no-deploy] [ip]` | follows the build of `HEAD` (`--rebuild` starts a new one first), prints a failed build's log up to its first error, runs `deploy.sh` on success, notifies |
| `mac/deploy.sh [ip]` | downloads `latest`'s `default.xex` and `scene.bin`, checks their SHA-256, FTPs them to `Hdd1/Apps/<repo>/` |
| `mac/log.sh [ip]` | prints `default.log` from the console |
| `mac/previews.sh` | fetches the baker's pictures of the survey and the map from the latest build into `previews/` |
| `mac/assets.sh` | writes `tools/assets.txt` and `ASSETS.md` from `tools/assets.want`, asking Poly Haven for each file |
| `mac/map.sh` | fetches OpenStreetMap's streets and outlines of the place in `tools/map/place.txt` into `tools/map/osm.json.gz` |
| `mac/cyberduck.sh [ip]` | opens `Hdd1/Apps/<repo>/` on the console in Cyberduck, for the user to copy by hand |
| `mac/toolchain.sh [--force]` | starts and follows the Toolchain workflow (template repository only) |
| `mac/setup-keychain.sh` | once: stores the console's FTP password in the Keychain |

Aurora's FTP server only runs while Aurora is on screen, so deploy and read the log with the app closed. A running
`.xex` can't be replaced.

**Copying is curl's job; Cyberduck is the user's own window.** Everything a script copies to or from the console goes
over Aurora's FTP server with `curl` (`ftp_curl` in `mac/lib.sh`): the build in `deploy.sh`, the log in `log.sh`, and
any other file an app leaves beside its `.xex`, which a script of the same shape can fetch. The user may also have
Cyberduck, a Mac FTP app, and say they copied or looked at something "with Cyberduck": that is the same server, by
hand. No script may depend on it, its command-line tool `duck` isn't on the Mac, and neither gets installed. So
when a task needs a file on or off the console, do it with `ftp_curl` yourself and don't ask the user to drag it.
The server's top folders are the drives (`Hdd1`, `OnBoardMU`, `Game` among them), it takes several connections at
once, and a folder that isn't there makes curl exit with 9.

## The console is the real test

A build that passes on GitHub proves only that the code compiles and links. Nothing here can run the app: there is no
emulator in the loop, and Xenia has no display controller and gets much else wrong. So:

- **The user launches the app** from Aurora and says what the screen shows. Ask for a run when a change needs the
  console to settle it, and say what they should see and do.
- **The log is how you see it.** After the user leaves the app, `mac/log.sh` prints it. xsdk writes the first and
  last lines; a log without `exit: status <n>` at its end hung or crashed where it stops.
- **Have the app check itself.** `src/main.c` reads its first frame back and logs `PASS:` or `FAIL:` for what it can
  tell, then `checks: <n> passed, <m> failed`. Add a check for each thing a change must get right, and make each one
  able to fail.
- A change is done when the console's log shows its checks passing and the user has seen it on the screen, not when
  the build is green.

## This app: Action

Action is an original first-person, combined-arms military game: its own name, setting, factions, maps, art and
sound. It is in the genre of large-scale battlefield shooters and **recreates none of them**: no existing game's
names, characters, maps, art, music or look. If a request crosses that line, say so and offer the original version.

**The two radii are the renderer's rule.** Inside the near radius (50 m to start, tuned on the console) everything is
drawn at its best; past it, cheaper. Whatever crosses from one to the other changes **by its distance from the eye
alone, never by time and never by where the view points**, over a blend the eye can't see, and the far look must
average to the near look, so there is no line where one ends. What a frame draws is chosen in that frame from the
eye as it then is, so a fast turn never shows an earlier frame's choice. New things (buildings, vehicles, infantry,
effects, shadows) get a near and a far form under the same rule.

What is here so far: phase two, a map to test on.

- **The map is a real place, made from open surveys of it:** the block round 4111 Boulder Highway in Las Vegas,
  some 640 by 745 m, which the user chose and drew a border round. `tools/map/place.txt` is its middle and how far
  the world reaches (4,096 m across), `tools/map/border.txt` the border's corners. The layout and the shapes are the
  place's; **no business's name, sign or logo goes in the game** (signs get invented names; public road names are
  fine). Google's maps and 3D pictures were looked at to understand the place and are never copied into anything.
- **The sources the user agreed:** CC0 textures, models and skies from Poly Haven and ambientCG; OpenStreetMap
  (Open Database License: credit it, which `ASSETS.md` does); and the U.S. Geological Survey's public-domain laser
  scan and elevation model (3DEP) and photographs from the air (NAIP). Anything else needs asking. Poly Haven has
  no palm trees.
- **The survey.** `mac/map.sh` fetches OpenStreetMap's streets and outlines into `tools/map/osm.json.gz`, which is
  committed. `tools/map/survey.sh` runs **on GitHub's machine in the build**: it reads the laser scan with PDAL
  (from PDAL's own Docker image, as Ubuntu has no package) into grids of heights (the tops of things at 0.5 m near
  and 1 m far, the bare ground at 4 m), fetches the photographs, colour and near infrared, in tiles, and the
  heights of the land for 72 km round, for the mountains. Reading the scan takes a quarter of an hour and the
  image server often gives up, so each grid and tile is kept once made, the build caches the survey, and a
  failed survey's work is cached too. OpenStreetMap has only some of the buildings; the baker finds the rest in
  the scan.
- **The baker**, `tools/bake*.c`, runs **on GitHub's machine during the build**: `bake_survey.c` reads the survey,
  `bake_city.c` makes the map from it, `bake_house.c` builds a house a bay at a time, `bake_tank.c` the tank,
  `bake_wreck.c` the shards a building leaves and the tank's shell, `bake_trial.c` runs the console's own rules
  of what breaks (`src/wreck.c`) on every building made and fails the build if one loses a piece untouched,
  mostly falls from one small hit, or stays up with its footings gone, `bake_smoke.c` works out the sixteen small
  clouds smoke is drawn with, each a volume of smoke lit from six sides and looked at from the front,
  `bake_gltf.c` reads the models, `bake_mesh.c` makes each mesh's near and far forms (meshoptimizer, fetched by the
  build), `bake_light.c` works out what each vertex sees of the sky and draws the sun's picture for shadows,
  `bake_preview.c` draws the map to pictures. Anything slow to work out belongs there, not on the console, whose
  CPU is some thirty times slower. The sun is baked in, so it stands still. What `bake_city.c` makes:
  - **The land** from the scan's bare ground, and **the ground's pictures** from the photographs: near the middle,
    what stood on the ground is filled in from the ground round it, and on OpenStreetMap's streets and car parks
    the photograph's cars are painted over (the scan's cars are another day's, so it can't point them out).
  - **A building** for every outline and for everything the scan shows standing with an even top (a rough top is
    a clump of trees). Inside the border it is made a cell at a time across its own axes, and then made regular,
    because a scan's raw shape looks like steps: stray pieces of roof join the roof beside them, edges go onto
    the building's dominant wall lines, a roof that is all but level is level, and a run of steps askew to the
    axes is laid out straight. Outer walls get windows and doors (`wall_rooms`), a hall's get piers and glass
    doors (`wall_hall`), a place cars are parked in gets its decks (`wall_decks`, named by `PARKING`, the one
    thing taken from looking at the place). Its roof is the photograph from the air. A small one with an even
    outline is a house (`bake_house.c`), built where it stands. Past the border, for
    1,250 m, buildings are plain shapes gathered into a mesh a tile.
  - **Pieces.** Every building and house inside the border is made to come apart (`PackPiece`): its walls in
    pieces a bay wide and a storey high (`wall_quad` cuts each wall at the storeys while `banding` is on), its
    roofs and floors in slabs some five metres square, and behind them its inside (`mesh_inner`, `PACK_INNER`):
    the walls' backs, the floors and the roof's underside, drawn only once the building is hurt. Each piece says
    what holds it: a wall the piece under it and the two beside it, and the slab it carries; a slab the slabs
    beside it, and how far from a carrying wall it may lie. `mesh_finish_pieces` puts each part's triangles in the
    order of their pieces, in runs of whole 32-bit words of indices, so the console can take a piece away by
    writing nothing over its run.
  - **Trees** where the scan and the near infrared find them; **the sky**, a photograph with the real mountains
    painted on its skyline and the air's haze (`haze_per_metre`); **the border**; and **the start**, the open
    ground with the most room round it, facing the tallest roof.
- **`scene.bin`** is what the baker writes (`src/pack.h` is its layout): textures (DXT, and plain 32-bit for the
  ground's grain), meshes, things, the sun's picture, the ground's and the sky's pictures, the border and the
  start. It is too large to build into the `.xex` (a `.xex` much over 30 MB isn't known to load), so the build
  publishes it beside `default.xex` and `mac/deploy.sh` copies it to the console when it changes. The app reads it
  from `game:/scene.bin`. Change `src/pack.h` and change `PACK_MAGIC` with it.
- **Previews before the console.** The build puts `preview_*.jpg`, the baker's own pictures of the survey and the
  map, on the release even when the app's build then fails; `mac/previews.sh` fetches them into `previews/`. Look
  at them after any change to the map. They draw the land, the sky and the haze as the console's shaders do, but
  things without their normals pictures or shine, so they show where things stand and how the light falls, not
  the console's picture. `preview_ground.jpg` is the cleaned photograph of the ground itself, and
  `preview_hit_*.jpg` a house and a larger building after `bake_trial.c` hit them as the gun does, wreckage
  and insides drawn: look at these after any change to what breaks. `preview_smoke_*.jpg` are smoke run by the
  console's own rules and drawn as its shaders draw it, small first and laid over: the tank's smoke shells from
  behind the tank and from high to one side, a burst as it goes off and a second on, and a fire;
  `preview_smoke_shapes.jpg` is the sixteen clouds themselves. Look at these after any change to smoke.
- `src/world.c`, `src/world.h`: the land, 1,024 cells of 4 m each way, which pieces of it a frame draws at which
  level of detail, and the border: whether a place is inside it, and the clock that runs outside it. Plain C with
  no xsdk call, so `tests/host_test.c` runs it on GitHub's machine. The land is the ground: nothing lies over it.
- `src/scene.c`: reads the pack, and draws what stands still: each thing in its near or far form by its distance,
  both across the blend; what stands past the border (`PACK_BACKDROP`) has one form. `src/shaders/object.*`: the
  look of a thing. `src/ground.c`, `src/shaders/ground.*`: the land, coloured by the photographs from the air with
  the grain of tarmac, concrete, sand or gravel over them, and `src/shaders/sky.*`, the sky's dome. Both pixel
  shaders of the land and of things start with the same registers of light (`scene_begin`).
- `src/wreck.c`, `src/wreck.h`: what breaks. Which pieces stand: a blast takes those within its reach; a wall with
  nothing under it falls unless the two beside it both stand on something (a hole a bay wide is bridged, a wider
  one brings down what is over it); a slab falls when it can't reach a wall that carries one through the slabs
  beside it; a building with fewer than half the walls it stood on comes down whole, the lower pieces first. And
  the wreckage: up to 320 shards that fly, tip onto their flat side, pile on each other and lie still, the
  longest at rest making room. Plain C with no xsdk call, so `tests/host_test.c` runs it too, on a small building
  of its own. `scene_take` takes a piece's triangles away; a hurt building draws its near form and its inside at
  any distance (the triangles taken are that form's), and `scene_draw_shards` draws the wreckage in what broke's
  own material.
- `src/tank.c`: how the tank drives, where its parts are, its muzzle and its recoil. It still passes through what
  it breaks: nothing stops it.
- `src/smoke.c`, `src/smoke.h`: smoke and dust. All of it is puffs, up to 1,536, each of which drifts with the
  wind, grows, thins as it grows and goes: a shell's burst (a flash, dark smoke, dust of what it hit), the dust
  of pieces that go, the tank's six smoke shells (`smoke_screen`), and a fire. `smoke_sprites` chooses what a
  frame draws, the farthest first, by two rules that each go by a puff's distance from the eye alone. The two
  radii: past the near radius every second puff goes and the one beside it grows to cover both, and three radii
  out the same again. And thick smoke close by: each time a puff's size to the eye doubles, three in four go and
  the fourth hides what the four did, because a puff costs the GPU its whole area on the screen and a cloud the
  eye is in would otherwise cost dozens of screens (xsdk's `docs/HARDWARE.md` has the console's pixel rates).
  A burst's few puffs and a fire's flames are let grow three times as large to the eye first (`whole`), as one
  of a few is missed when it goes, and a flash never goes.
  `smoke_shade` works out how much of the sun's light reaches each puff through the puffs between it and the
  sun (`lit`): a cloud's far side and its inside are darker than its sunward side. It looks at
  `SMOKE_SHADE_PAIRS` pairs of puffs a frame, every new puff at once and the rest in their turn.
  Plain C with no xsdk call: `tests/host_test.c` runs it and the baker's previews draw with it.
- `src/smoke_draw.c`, `src/shaders/smoke.*`, `src/shaders/blit.*`: the puffs on the GPU. Each is a square facing
  the eye whose corners the CPU writes each frame, into one of three blocks in turn (a block comes round only
  after the GPU is done with it), and it stands for a ball of smoke (`SMOKE_BALL_REACH`). The frame's depth is
  first copied to a picture, with nothing cleared (`xsdk_gpu_set_resolve_clears`), and the pixel shader asks it
  how far off what is behind stands: the smoke shows by how much of the ball's depth lies before that, so a
  puff sinks into the ground and walls with no line, and thins as the eye passes through it. The vertex shader
  works out how much of the sun's and the sky's light comes from each of the cloud's six sides, and the pixel
  shader weighs the cloud's two pictures by it and by `lit`. Smoke is the only thing drawn with blending, after
  everything else, and it is drawn one of two ways: small first, into a target of half the screen's size each
  way in eDRAM's spare tiles, which is copied out and laid over the screen (a quarter of the pixels; the
  shader's depth is its only depth test, and edges before smoke are a pixel soft); or at the screen's own size,
  tested against the frame's depth as well. Small first is used once the checks have seen it come out right;
  the right bumper switches between the two. A pixel's middle is on whole coordinates on this GPU, which is why
  the depth is asked a quarter of a texel on and the small picture laid over half a texel on.
  `SMOKE_MERGE_ANGLE` in `src/smoke.h` is the smoke's cost on the GPU, to be tuned on the console: the `run:`
  lines say how many puffs a frame drew, how many screens they covered, and how many frames drew it small.
- `src/main.c`: the controls, the text, the gun (the right trigger; a shell falls as it flies and bursts on the
  first piece or ground in its way, within `WRECK_BLAST_REACH`), the smoke shells (the left bumper, every twelve
  seconds), the hull breaking what it drives into, the dust of what goes and the fire of a building that comes
  down whole, the border's clock (ten seconds past the border, counted on the screen, then back to the start),
  and the checks: plain views read back at the start (frames 1 to 10 show flat colours for a moment). The first
  learns which way round the console takes a face's front; the next three fail on a hole in the ground; the
  rest are each of one puff of smoke: before the sky at the screen's size (it must show in the middle, lit, and
  nowhere else); up and to the left, drawn small first (it must land there, as large); far under the ground
  (nothing may show); and half in the ground seen at a slant (its top must show and its bottom not, which the
  depth read upside down would reverse), the last two drawn both ways. Before the first frame a building is
  brought down on a second set of books (`check_collapse`), and the frame rate is judged only on frames at the
  radii the app starts with. The `run:` lines say what a frame's arithmetic and its draws each cost; one frame
  in 240 waits for the GPU (`gpu_done`) to learn how long it took over all but the smoke and over the smoke.

Still to come, in the order agreed with the user: fire that is flames and not only smoke lit from under, and
fires burning on the map from the start; grass and rubbish in the wind; sound. Known gaps in smoke: smoke in a
building's shadow is lit as if in the sun; drawn small first, smoke behind a thin thing's edge is a pixel soft
there (the small picture could be laid over by the depth beside each pixel); smoke throws no shadow on the
ground; and it passes through walls. Known gaps in what breaks: the sun's baked shadow of
a fallen building stays on the ground, wreckage falls through the floors under it and through standing walls,
shards are plain broken slabs whatever broke, and trees and what stands past the border don't break.

What this app adds to the template's build (`.github/workflows/build.yml`): glslang, built once from
`xenosworks/glslang-xenon` and cached, for `xsdk_add_shaders`; the step "Test what runs anywhere"; the textures and
models, fetched once and cached by `tools/assets.txt`'s hash; the survey, read once and cached; the step "Bake the
world", which builds meshoptimizer and the baker and runs it; and the previews and `scene.bin` on the release.
Shaders are GLSL 4.50 through xost, whose limits are in xsdk's `xenos-toolchain/docs/xsc.md`: no helper functions
with control flow, one `discard` in one `if`, `sin`/`cos` only within -pi to pi, 64 registers a shader, and GLSL's
own keywords (`flat`, `sample`, `smooth`, `patch`) can't be names.

The user dislikes art that looks made by code ("90s 3D") and wants the map to look natural, "not robotic and
computerised". Photographs and scans carry the map; what is still made by arithmetic and looks it is the tank and
the buildings' walls: their shape is the scan's, but their windows, doors and colours are laid out by rule, not
taken from the place. Say so when showing them, and prefer a scanned or photographed source wherever one exists.
