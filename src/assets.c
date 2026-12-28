// What the build bakes into the .xex: see assets.h. The map itself is too large for that (src/scene.h reads it).
// #embed is C23's, which xsdk's GCC 15 takes in C17 too. The file is found in the folder CMakeLists.txt names with
// --embed-dir, where the workflow's "Bake the world" step put it.

#include "assets.h"

#include <stdalign.h>

alignas(16) const uint8_t assets_heights[] = {
#embed <heights.bin>
};
const uint32_t assets_heights_bytes = sizeof assets_heights;
