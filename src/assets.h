// What the build bakes into the .xex (tools/bake.c, src/assets.c): the land's heights.
#ifndef ASSETS_H
#define ASSETS_H

#include <stdint.h>

// WORLD_HEIGHTS_BYTES of heights, as world_create takes them.
extern const uint8_t assets_heights[];
extern const uint32_t assets_heights_bytes;

#endif
