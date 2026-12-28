#pragma once
// Internal bridge shared by the scene C ABI and the assets C ABI.
// Not a public header: it exposes the BridgeScene layout so model
// instantiation can register its entities in the same bridge-id space
// (id = index + 1) that RoeScene_* queries resolve. Without this,
// instantiated node/mesh entities would be invisible to GetParent /
// GetChildren / GetTransform.
#include "roe_scene.h"
#include "roe_scene_c_api.h"
#include <cmath>
#include <vector>

namespace roe::bridge {

struct BridgeScene {
    Scene scene;
    std::vector<Entity> entities;
    explicit BridgeScene(const char* name) : scene(name) {}
};

inline BridgeScene* get(RoeSceneHandle handle) {
    return static_cast<BridgeScene*>(handle);
}

inline Entity entity(BridgeScene* scene, RoeSceneEntity id) {
    if (!scene || id == 0 || id > scene->entities.size()) return {};
    auto found = scene->entities[static_cast<size_t>(id - 1)];
    return found.IsValid() ? found : Entity{};
}

inline RoeSceneEntity id_for(BridgeScene* scene, Entity target) {
    if (!scene || !target) return 0;
    for (size_t i = 0; i < scene->entities.size(); ++i) {
        auto candidate = scene->entities[i];
        if (candidate.IsValid() && candidate.Id() == target.Id())
            return static_cast<RoeSceneEntity>(i + 1);
    }
    return 0;
}

// Append an entity created outside the scene C ABI (e.g. by model
// instantiation) and return its bridge id. Ids are append-only, so
// existing ids stay valid for the lifetime of the scene.
inline RoeSceneEntity register_entity(BridgeScene* scene, Entity target) {
    if (!scene || !target) return 0;
    if (auto existing = id_for(scene, target)) return existing;
    scene->entities.push_back(target);
    return static_cast<RoeSceneEntity>(scene->entities.size());
}

inline bool finite(float value) { return std::isfinite(value); }

} // namespace roe::bridge
