#pragma once

#include <memory>
#include <string>
#include <vector>

#include "roe_embedded_viewport.h"
#include "roe_metal.h"
#include "roe_metal_scene.h"
#include "roe_scene.h"
#include "roe_scene_document.h"

namespace roe {
struct EmbeddedViewportAccess {
    using Impl = EmbeddedMetalViewport::Impl;
};

struct EmbeddedMetalViewport::Impl {
    MetalPresenter presenter;
    // Platform child view/layer, owned here (retained on macOS).
    void* child_view = nullptr;
    void* metal_layer = nullptr;
    void* host_window = nullptr;
    EmbeddedViewportRect rect{};
    bool attached = false;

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

// Implemented in roe_embedded_viewport_macos.mm on Apple platforms.
bool AttachChildView(EmbeddedViewportAccess::Impl& impl, void* host_window,
                     const EmbeddedViewportRect& rect, std::string* error);
bool ResizeChildView(EmbeddedViewportAccess::Impl& impl,
                     const EmbeddedViewportRect& rect, std::string* error);
void DetachChildView(EmbeddedViewportAccess::Impl& impl) noexcept;

} // namespace embedded_detail
} // namespace roe
