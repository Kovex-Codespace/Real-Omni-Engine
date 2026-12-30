#pragma once

#include <array>
#include <cstddef>
#include <functional>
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
// Imported models (GLB/glTF/FBX) render their real meshes when a
// model loader is supplied (roe_metal_asset_bridge); without one, or
// when importing fails, a placeholder cube marks the object. Text2D
// uses the shared 3x5 ASCII glyph rasterizer (same width, color, and
// caching rules as Vulkan). Every substitution is reported in warnings.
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

// One imported-model mesh, backend-neutral: real geometry plus the
// model's own material. node_transform is the mesh node's world matrix
// inside the model; the scene conversion multiplies it by the object's
// world matrix. Texture: embedded_image when the image lives inside
// the model file (already decoded), otherwise texture_reference is a
// portable project reference ("Assets/...") loaded like any material
// texture. An editor Material on the object overrides all of it.
struct MetalModelMeshDraw {
    MetalSceneGeometry geometry;
    Mat4 node_transform = Mat4::Identity();
    std::array<float, 4> base_color{1.0f, 1.0f, 1.0f, 1.0f};
    float metallic = 0.0f;
    float roughness = 1.0f;
    ImageData embedded_image;
    std::string texture_reference;
};

// Loads an imported model by its portable scene reference
// ("Assets/<name>.glb" / .gltf / .fbx) under project_root. Returns
// false with a reason in error; the caller then shows a placeholder.
// Kept as a callback so the renderer itself never depends on the
// asset importer (Assimp); the bridge library supplies the loader.
using MetalModelLoader = std::function<bool(
    const std::string& source, const std::string& project_root,
    std::vector<MetalModelMeshDraw>& out, std::string& error)>;

// entities must be parallel to document.objects (InstantiateSceneDocument
// output). A size mismatch yields an empty list plus one warning.
// project_root resolves sprite/material texture references (the same
// containment rules as Vulkan). Empty root: textures are reported as
// unloadable and flat colors are shown instead.
MetalSceneDrawList BuildMetalSceneDraws(
    const SceneDocument& document, const std::vector<Entity>& entities,
    const std::string& project_root = "",
    const MetalModelLoader& model_loader = nullptr);

// No-scene demo: ground plus a cube rotating with time, matching the
// Vulkan viewport demo. draw_object_index is empty.
MetalSceneDrawList BuildMetalDemoDraws(float time_seconds);

// Fog + shadow-occlusion test scene (v0.8): five tall dark pillars and
// a top beam in front of a dark back wall, built so volumetric light
// shafts are cut by the pillars at a glance instead of washing the
// frame evenly. The demo scene cannot show this: its fog is the
// conservative Recommended default and nothing occludes the shafts.
// Camera for the intended framing: position (0, 3, 7.5), target
// (0, 2.7, -6). draw_object_index is empty.
MetalSceneDrawList BuildMetalFogShadowTestDraws();

// Quality for the test scene: Recommended tier with deliberately
// strong warm fog (density/intensity far above the shipping default,
// light from the upper right behind the pillars, fog starting behind
// the pillar plane so foreground air stays clear). This is a test
// fixture, not a proposed shipping default. fog_on=false and
// shadow_on=false give the comparison panels; shadow off is exactly
// the legacy unoccluded fog (shadow_strength 0).
MetalQualitySettings FogShadowTestQuality(bool fog_on, bool shadow_on);

} // namespace roe
