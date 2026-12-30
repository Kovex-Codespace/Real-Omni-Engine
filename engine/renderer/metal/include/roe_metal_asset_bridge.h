#pragma once

#include "roe_metal_scene.h"

namespace roe {

// Metal counterpart of the Vulkan asset bridge: supplies the model
// loader BuildMetalSceneDraws uses to turn an imported GLB/glTF/FBX
// model into real Metal mesh draws (geometry, node transforms, the
// model's own metallic/roughness material, embedded or bundled
// base-color texture). OBJ is not supported, by design: FBX/GLB are
// where the effort pays.
//
// The returned loader caches by source reference, so placing the same
// model twice imports it once. It is not thread-safe; build draw
// lists on one thread, like the rest of scene conversion.
MetalModelLoader MakeMetalModelLoader();

} // namespace roe
