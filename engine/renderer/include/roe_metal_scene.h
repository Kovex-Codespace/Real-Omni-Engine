#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "roe_metal.h"
#include "roe_scene_document.h"

namespace roe {

// Scene document -> Metal draw list conversion (v0.8). This is the CPU
// half of "a scene in a Mac window": pure, platform-neutral, and tested
// everywhere, so the Apple window code only has to present the result.
// Primitive sizes/colors mirror the Vulkan native viewport exactly, so
// the same scene looks the same on either backend.
//
// Honest limits until Metal texturing/asset upload lands: imported
// models become a placeholder cube, and sprites/text become flat
// overlay quads (authored color, no texture/glyphs). Every such
// substitution is reported in warnings; nothing is faked silently.
struct MetalSceneGeometry {
    std::vector<MetalMeshVertex> vertices;
    std::vector<std::uint32_t> indices;
};

// Owns the geometry the draws borrow. Move-only: moving keeps the
// vertex/index buffers (and therefore the draw pointers) valid, while
// copying would leave draws pointing at the source list.
struct MetalSceneDrawList {
    std::vector<MetalSceneGeometry> geometries;
    std::vector<MetalMeshDraw> draws;
    // Parallel to draws: index into SceneDocument::objects, so Play
    // movement can be applied per object like the Vulkan viewport.
    std::vector<std::size_t> draw_object_index;
    std::vector<std::string> warnings;

    MetalSceneDrawList() = default;
    MetalSceneDrawList(const MetalSceneDrawList&) = delete;
    MetalSceneDrawList& operator=(const MetalSceneDrawList&) = delete;
    MetalSceneDrawList(MetalSceneDrawList&&) = default;
    MetalSceneDrawList& operator=(MetalSceneDrawList&&) = default;
};

// entities must be parallel to document.objects (InstantiateSceneDocument
// output). A size mismatch yields an empty list plus one warning.
MetalSceneDrawList BuildMetalSceneDraws(
    const SceneDocument& document, const std::vector<Entity>& entities);

// No-scene demo: ground plus a cube rotating with time, matching the
// Vulkan viewport demo. draw_object_index is empty.
MetalSceneDrawList BuildMetalDemoDraws(float time_seconds);

} // namespace roe
