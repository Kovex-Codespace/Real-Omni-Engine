#include "roe_assets_c_api.h"
#include "roe_model_scene.h"
// Shared bridge layout: instantiated entities must be registered in the
// same bridge-id space RoeScene_* queries resolve.
#include "../../scene/src/roe_scene_bridge_internal.h"
#include <cstring>
#include <string>
#include <vector>

namespace {
void write_error(char* error, uint32_t error_capacity, const std::string& message) {
    if (!error || error_capacity == 0) return;
    const size_t count = message.size() < error_capacity - 1
        ? message.size()
        : static_cast<size_t>(error_capacity - 1);
    std::memcpy(error, message.data(), count);
    error[count] = '\0';
}
} // namespace

extern "C" {

int RoeAssets_IsAvailable(void) { return 1; }

uint32_t RoeAssets_InstantiateModelFromSource(RoeSceneHandle handle,
    const char* project_root, const char* source, const char* name,
    RoeSceneEntity* out_root, RoeSceneEntity* out_entities, uint32_t capacity,
    char* error, uint32_t error_capacity) {
    auto* bridge = roe::bridge::get(handle);
    if (!bridge) {
        write_error(error, error_capacity, "No native scene handle.");
        return 0;
    }
    if (!project_root || !*project_root || !source || !*source) {
        write_error(error, error_capacity,
            "Model instantiation needs a project root and a portable source reference.");
        return 0;
    }
    try {
        auto result = roe::InstantiateModelFromSource(
            bridge->scene, project_root, source,
            name && *name ? name : "Imported Model");
        if (!result.success) {
            write_error(error, error_capacity,
                result.error.empty() ? "Model instantiation failed." : result.error);
            return 0;
        }
        std::vector<RoeSceneEntity> ids;
        ids.reserve(1 + result.instance.nodes.size() +
                    result.instance.mesh_entities.size());
        const RoeSceneEntity root =
            roe::bridge::register_entity(bridge, result.instance.root);
        ids.push_back(root);
        for (const auto& node : result.instance.nodes)
            ids.push_back(roe::bridge::register_entity(bridge, node));
        for (const auto& mesh : result.instance.mesh_entities)
            ids.push_back(roe::bridge::register_entity(bridge, mesh));
        if (out_root) *out_root = root;
        if (out_entities && capacity > 0) {
            const uint32_t count = static_cast<uint32_t>(ids.size()) < capacity
                ? static_cast<uint32_t>(ids.size())
                : capacity;
            for (uint32_t i = 0; i < count; ++i) out_entities[i] = ids[i];
        }
        return static_cast<uint32_t>(ids.size());
    } catch (...) {
        write_error(error, error_capacity, "Model instantiation failed unexpectedly.");
        return 0;
    }
}

} // extern "C"
