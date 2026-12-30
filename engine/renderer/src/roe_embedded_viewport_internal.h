#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "roe_embedded_viewport.h"
#include "roe_scene.h"
#include "roe_scene_document.h"

namespace roe {
struct EmbeddedViewportAccess {
    using Impl = EmbeddedViewport::Impl;
};

struct EmbeddedViewport::Impl {
    // Platform child view + presenter, owned by the platform detail
    // implementation (macOS Metal, Windows/Linux Vulkan, or stub).
    void* platform_state = nullptr;
    EmbeddedHost host{};
    EmbeddedViewportRect rect{};
    double scale_factor = 1.0;
    std::uint64_t scene_generation = 0;  // bumps on scene rebuild
    std::uint32_t width = 0;   // drawable pixels, set by the detail
    std::uint32_t height = 0;
    bool attached = false;
    const char* backend_name = "";

    // Cached scene: rebuilt only when the document JSON or project
    // root changes, never on camera-only frames.
    std::string scene_json;
    std::string project_root;
    SceneDocument document;
    std::unique_ptr<Scene> scene;
    std::vector<Entity> entities;
    MetalSceneDrawList draws;
    bool has_scene = false;
};

namespace embedded_detail {

// One implementation per platform family, chosen by the build:
// roe_embedded_viewport_macos.mm (Metal), roe_embedded_viewport_
// vulkan.cpp (Windows/Linux child window + Vulkan swapchain), or
// roe_embedded_viewport_stub.cpp (named Attach failure).
bool AttachChildView(EmbeddedViewportAccess::Impl& impl,
                     const EmbeddedHost& host,
                     const EmbeddedViewportRect& rect, double scale_factor,
                     std::string* error);
bool ResizeChildView(EmbeddedViewportAccess::Impl& impl,
                     const EmbeddedViewportRect& rect, double scale_factor,
                     std::string* error);
void DetachChildView(EmbeddedViewportAccess::Impl& impl) noexcept;
// Presents scene draws plus overlay draws (selection/gizmo) in one
// frame at the Recommended quality tier.
bool PresentDraws(EmbeddedViewportAccess::Impl& impl, MetalColor clear,
                  const MetalMeshDraw* draws,
                  std::uint32_t scene_draw_count,
                  std::uint32_t draw_count,
                  const std::array<float, 16>& view_projection,
                  const std::array<float, 3>& camera_position,
                  std::string* error);

} // namespace embedded_detail
} // namespace roe
