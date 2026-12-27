// What the build bakes into the .xex: see assets.h. #embed is C23's, which xsdk's GCC 15 takes in C17 too. The files
// are found in the folder CMakeLists.txt names with --embed-dir, where the workflow's "Bake the world" step put them.

#include "assets.h"

#include <stdalign.h>

alignas(16) const uint8_t assets_heights[] = {
#embed <heights.bin>
};
const uint32_t assets_heights_bytes = sizeof assets_heights;

alignas(16) const uint8_t assets_normals[] = {
#embed <normals.bin>
};
const uint32_t assets_normals_bytes = sizeof assets_normals;

alignas(16) const uint8_t assets_colours[] = {
#embed <colours.bin>
};
const uint32_t assets_colours_bytes = sizeof assets_colours;

alignas(16) const uint8_t assets_detail[] = {
#embed <detail.bin>
};
const uint32_t assets_detail_bytes = sizeof assets_detail;
