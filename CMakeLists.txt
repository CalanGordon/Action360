# Action, an Xbox 360 game built with xSDK. It is only ever built by .github/workflows/build.yml, on GitHub's runners:
#   cmake -S . -B build -G Ninja -DCMAKE_TOOLCHAIN_FILE=<xsdk>/cmake/xsdk.cmake -DXSDK_TOOLCHAIN=<prefix> \
#     -DCMAKE_BUILD_TYPE=RelWithDebInfo
#   cmake --build build
# That makes build/app.xex, which the workflow publishes as default.xex. Keep it to one xsdk_add_xex target: the
# workflow expects exactly one .xex in build/.
cmake_minimum_required(VERSION 3.25)
project(app C)

# The workflow's "Bake the world" step fills this with tools/bake.c: the land's heights. The map, scene.bin, with
# its pictures, is made there too, and goes beside the .xex on the console (src/scene.h).
set(ACTION_BAKED "${CMAKE_CURRENT_SOURCE_DIR}/baked" CACHE PATH "The folder tools/bake.c wrote the world into")
set(ACTION_BAKED_FILES heights.bin)
set(ACTION_BAKED_PATHS "")
foreach(file ${ACTION_BAKED_FILES})
	if(NOT EXISTS "${ACTION_BAKED}/${file}")
		message(FATAL_ERROR "ACTION_BAKED (\"${ACTION_BAKED}\") must hold ${file}, which tools/bake.c makes")
	endif()
	list(APPEND ACTION_BAKED_PATHS "${ACTION_BAKED}/${file}")
endforeach()

add_executable(app
	src/assets.c
	src/ground.c
	src/main.c
	src/scene.c
	src/smoke.c
	src/smoke_draw.c
	src/tank.c
	src/wreck.c
	src/world.c
)
set_target_properties(app PROPERTIES C_STANDARD 17 C_EXTENSIONS ON)
target_compile_options(app PRIVATE -Wall -Wextra -Werror)

# The baked world is built into the .xex with #embed (src/assets.c).
set_source_files_properties(src/assets.c PROPERTIES
	COMPILE_OPTIONS "--embed-dir=${ACTION_BAKED}"
	OBJECT_DEPENDS "${ACTION_BAKED_PATHS}")

# GLSL goes through glslang and xost's compiler into app_shaders.h (src/ground.c). The workflow builds glslang, which
# the toolchain release doesn't hold (CLAUDE.md, "Not in the toolchain release"), and puts it where xsdk looks for it.
xsdk_add_shaders(app
	src/shaders/blit.frag
	src/shaders/blit.vert
	src/shaders/ground.frag
	src/shaders/ground.vert
	src/shaders/object.frag
	src/shaders/object.vert
	src/shaders/sky.frag
	src/shaders/sky.vert
	src/shaders/smoke.frag
	src/shaders/smoke.vert
)

# A title ID and a name of its own, so the dashboard shows it as Action and its saves, when it has any, are its own.
xsdk_add_xex(app TITLE_ID 0x41435431 NAME "Action" VERSION 0.2.0.0)
