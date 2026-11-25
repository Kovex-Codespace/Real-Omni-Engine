#pragma once

#include "roe_asset_importer.h"
#include "roe_vulkan_backend.h"

#include <cstdint>

namespace roe {

// Converts one imported CPU mesh into a persistent Vulkan indexed mesh.
// The v0.2 renderer currently uses the material base color as vertex color;
// normals, UVs and texture sampling are retained by ModelAsset for v0.4.
MeshHandle UploadImportedMesh(VulkanBackend& backend, const ModelAsset& asset,
                              std::uint32_t mesh_index) noexcept;

} // namespace roe
