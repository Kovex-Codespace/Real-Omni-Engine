#pragma once

#include "roe_asset_importer.h"
#include "roe_vulkan_backend.h"

#include <cstdint>

namespace roe {

// Converts one imported CPU mesh into a persistent Vulkan indexed mesh,
// preserving UVs and material base color as vertex attributes.
// Automatic loading of embedded/external model textures remains pending.
MeshHandle UploadImportedMesh(VulkanBackend& backend, const ModelAsset& asset,
                              std::uint32_t mesh_index) noexcept;

} // namespace roe
