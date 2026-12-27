// What the build bakes into the .xex (tools/bake.c, src/assets.c): the island's heights and the ground's pictures.
#ifndef ASSETS_H
#define ASSETS_H

#include <stdint.h>

// WORLD_HEIGHTS_BYTES of heights, as world_create takes them.
extern const uint8_t assets_heights[];
extern const uint32_t assets_heights_bytes;
// Pictures: all the levels, the largest first, each texel its bytes A, R, G, B, which is 0xAARRGGBB as the console
// holds a word. They start on a 16-byte boundary, so their rows upload in whole words.
extern const uint8_t assets_normals[];
extern const uint32_t assets_normals_bytes;
extern const uint8_t assets_colours[];
extern const uint32_t assets_colours_bytes;
extern const uint8_t assets_detail[];
extern const uint32_t assets_detail_bytes;

#endif
