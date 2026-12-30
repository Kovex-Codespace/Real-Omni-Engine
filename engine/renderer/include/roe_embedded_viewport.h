#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace roe {

// Editor-embedded native viewport (v0.8): the finished form that
// replaces the Three.js preview pane. A native child view is placed
// inside the editor window exactly over the web viewport rectangle and
// the engine presents into it directly (no frame copy, no second
// window, no separate preview renderer for the picture).
//
// First OS: macOS, where the child view is an NSView whose layer is a
// CAMetalLayer presented by MetalPresenter, so the editor shows the
// same Metal scene (meshes, textures, models, text, fog -> bloom ->
// ACES) as the standalone Mac viewport. Other platforms fail Attach
// with a named reason; the editor keeps its Three.js preview there and
// labels it as a preview instead of silently pretending.
//
// Rectangles are in host-window content coordinates with a top-left
// origin, matching the web layout rectangle the editor reports.
// Conversion to AppKit's bottom-left origin is a pure function so it
// is tested on every platform.
struct EmbeddedViewportRect {
    double x = 0.0;
    double y = 0.0;
    double width = 0.0;
    double height = 0.0;
};

bool IsValidEmbeddedViewportRect(const EmbeddedViewportRect& rect) noexcept;

// Top-left-origin rect -> bottom-left-origin frame inside a content
// view of the given height.
EmbeddedViewportRect EmbeddedFrameFromTopLeftRect(
    const EmbeddedViewportRect& rect, double content_height) noexcept;

struct EmbeddedViewportFrame {
    bool presented = false;
    std::uint32_t draw_count = 0;
    std::vector<std::string> warnings;
    std::string error;
};

class EmbeddedMetalViewport {
public:
    EmbeddedMetalViewport();
    ~EmbeddedMetalViewport();
    EmbeddedMetalViewport(const EmbeddedMetalViewport&) = delete;
    EmbeddedMetalViewport& operator=(const EmbeddedMetalViewport&) = delete;
    EmbeddedMetalViewport(EmbeddedMetalViewport&&) = delete;
    EmbeddedMetalViewport& operator=(EmbeddedMetalViewport&&) = delete;

    // host_window is an opaque native handle: NSWindow* on macOS.
    // The child view is added above the web view, exactly over rect,
    // and passes pointer events through so editor orbit/selection keep
    // working underneath it. Call on the UI thread.
    bool Attach(void* host_window, const EmbeddedViewportRect& rect,
                std::string* error = nullptr);
    bool SetRect(const EmbeddedViewportRect& rect,
                 std::string* error = nullptr);
    void Detach() noexcept;
    bool IsAttached() const noexcept;

    // Renders one editor scene document (JSON, the same document Save
    // writes) from the editor camera and presents it in the child
    // view. The parsed document and draw list are cached: passing an
    // empty scene_json reuses the last scene, so camera-only frames do
    // not rebuild geometry, textures or imported models. Imported
    // GLB/glTF/FBX models render their real meshes when this build
    // links the asset bridge (ROE_EMBEDDED_HAS_ASSETS); otherwise they
    // keep the placeholder cube plus a warning, like the standalone
    // viewport without Assimp.
    EmbeddedViewportFrame RenderSceneJson(
        const std::string& scene_json, const std::string& project_root,
        const float camera_position[3], const float camera_target[3]);

private:
    struct Impl;
    Impl* impl_ = nullptr;
    friend struct EmbeddedViewportAccess;
};

} // namespace roe

// C ABI for the Tauri editor shell. Error text is written into the
// caller's buffer (NUL-terminated, truncated to capacity).
extern "C" {
void* RoeEmbeddedViewport_Create();
void RoeEmbeddedViewport_Destroy(void* viewport);
int RoeEmbeddedViewport_Attach(void* viewport, void* host_window, double x,
                               double y, double width, double height,
                               char* error_out, std::uint32_t error_capacity);
int RoeEmbeddedViewport_SetRect(void* viewport, double x, double y,
                                double width, double height, char* error_out,
                                std::uint32_t error_capacity);
void RoeEmbeddedViewport_Detach(void* viewport);
// scene_json may be null/empty to reuse the cached scene. Returns the
// presented draw count, or -1 on failure. error_out receives the
// failure reason, or scene warnings (placeholder substitutions) on
// success.
int RoeEmbeddedViewport_RenderSceneJson(
    void* viewport, const char* scene_json, const char* project_root,
    float camera_x, float camera_y, float camera_z, float target_x,
    float target_y, float target_z, char* error_out,
    std::uint32_t error_capacity);
}
