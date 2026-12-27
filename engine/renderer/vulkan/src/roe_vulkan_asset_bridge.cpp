#include "roe_vulkan_asset_bridge.h"

#include <limits>
#include <new>
#include <vector>

namespace roe {

MeshHandle UploadImportedMesh(VulkanBackend& backend, const ModelAsset& asset,
                              std::uint32_t mesh_index) noexcept {
    if (!backend.IsInitialized() || !asset.IsValid() || mesh_index >= asset.meshes.size())
        return {};

    const auto& source = asset.meshes[mesh_index];
    if (!source.IsValid() || source.material_index >= asset.materials.size() ||
        source.vertices.size() > std::numeric_limits<std::uint32_t>::max() ||
        source.indices.size() > std::numeric_limits<std::uint32_t>::max())
        return {};

    const auto& material = asset.materials[source.material_index];
    std::vector<MeshVertex> vertices;
    try {
        vertices.reserve(source.vertices.size());
        for (const auto& vertex : source.vertices) {
            vertices.push_back({vertex.position.x, vertex.position.y, vertex.position.z,
                                material.base_color[0], material.base_color[1],
                                material.base_color[2], vertex.uv_x, vertex.uv_y});
        }
    } catch (...) {
        return {};
    }

    return backend.CreateMesh(vertices.data(), static_cast<std::uint32_t>(vertices.size()),
                              source.indices.data(), static_cast<std::uint32_t>(source.indices.size()));
}

} // namespace roe
