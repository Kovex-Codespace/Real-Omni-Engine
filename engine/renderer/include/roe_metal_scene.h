#pragma once

#include <cstddef>
#include <string>
#include <vector>

#include "roe_image.h"
#include "roe_metal.h"
#include "roe_scene_document.h"

namespace roe {

// Scene document -> Metal draw list conversion (v0.8). This is the CPU
// half of "a scene in a Mac window": pure, platform-neutral, and tested
// everywhere, so the Apple window code only has to present the result.
// Primitive sizes/colors mirror the Vulkan native viewport exactly, so
// the same scene looks the same on either backend.
//
// Sprite and material base-color textures (PNG/JPG via the shared
// image decoder) load from the project root and are owned here.
// Honest limits until Metal asset upload lands: imported models become
// a placeholder cube, and text becomes a flat overlay quad (authored
// color, no glyphs). Every substitution is reported in warnings.
struct MetalSceneGeometry {
    std::vector<MetalMeshVertex> vertices;
    std::vector<std::uint32_t> indices;
};

// Owns the geometry the draws borrow. Move-only: moving keeps the
// vertex/index buffers (and therefore the draw pointers) valid, while
// copying would leave draws pointing at the source list.
struct MetalSceneDrawList {
    std::vector<MetalSceneGeometry> geometries;
    std::vector<ImageData> textures;  // draws borrow these pixels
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
// project_root resolves sprite/material texture references (the same
// containment rules as Vulkan). Empty root: textures are reported as
// unloadable and flat colors are shown instead.
MetalSceneDrawList BuildMetalSceneDraws(
    const SceneDocument& document, const std::vector<Entity>& entities,
    const std::string& project_root = "");

// No-scene demo: ground plus a cube rotating with time, matching the
// Vulkan viewport demo. draw_object_index is empty.
MetalSceneDrawList BuildMetalDemoDraws(float time_seconds);

} // namespace roe
