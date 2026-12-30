#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "roe_metal_scene.h"

namespace roe {

// Editor-embedded native viewport (v0.8): the finished form that
// replaces the Three.js preview pane. A native child view is placed
// inside the editor window exactly over the web viewport rectangle and
// the engine presents into it directly (no frame copy, no second
// window, no separate preview renderer for the picture).
//
// Platforms: macOS presents through an NSView/CAMetalLayer child view
// (Metal); Windows and Linux/X11 create a native child window and
// present through the Vulkan swapchain path. Linux/Wayland and builds
// without the Vulkan SDK fail Attach with a named reason; the editor
// keeps its Three.js preview there and labels it as a preview instead
// of silently pretending. Pointer events pass through the child view
// on every platform, so web orbit/selection/gizmo dragging keep
// working underneath; the native picture draws the selection outline
// and gizmo handles itself (BuildEmbeddedSelectionOverlay).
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

// Opaque host window handles, by kind:
//   AppKitWindow:   a = NSWindow*
//   Win32Window:    a = HWND
//   XlibWindow:     a = Display*, b = Window (as a pointer-sized value)
//   WaylandSurface: a = wl_display*, b = wl_surface* (not embedded yet)
enum class EmbeddedHostKind : std::uint32_t {
    AppKitWindow = 0,
    Win32Window = 1,
    XlibWindow = 2,
    WaylandSurface = 3,
};

struct EmbeddedHost {
    EmbeddedHostKind kind = EmbeddedHostKind::AppKitWindow;
    void* a = nullptr;
    void* b = nullptr;
};

enum class EmbeddedTool : std::uint32_t {
    Select = 0,
    Translate = 1,
    Rotate = 2,
    Scale = 3,
};

// What the editor has selected, so the native picture can draw the
// selection outline and the active tool's gizmo handles. object_id is
// the scene document object id; has_selection=false draws neither.
struct EmbeddedSelection {
    bool has_selection = false;
    std::uint64_t object_id = 0;
    EmbeddedTool tool = EmbeddedTool::Select;
};

struct EmbeddedViewportFrame {
    bool presented = false;
    std::uint32_t draw_count = 0;
    std::vector<std::string> warnings;
    std::string error;
};

// Selection outline + gizmo handles as overlay draws (depth off,
// unshaded, after the composite pass on both backends). Pure CPU
// geometry: tested on every platform. Bounds come from the selected
// object's own scene draws; an object with no draws (empty group)
// gets a unit box at its world position. Gizmo size follows the
// camera distance so handles stay a steady screen size.
struct EmbeddedOverlay {
    std::vector<MetalSceneGeometry> geometries;
    std::vector<MetalMeshDraw> draws;
    EmbeddedOverlay() = default;
    EmbeddedOverlay(const EmbeddedOverlay&) = delete;
    EmbeddedOverlay& operator=(const EmbeddedOverlay&) = delete;
    EmbeddedOverlay(EmbeddedOverlay&&) = default;
    EmbeddedOverlay& operator=(EmbeddedOverlay&&) = default;
};

EmbeddedOverlay BuildEmbeddedSelectionOverlay(
    const SceneDocument& document, const std::vector<Entity>& entities,
    const MetalSceneDrawList& scene_draws,
    const EmbeddedSelection& selection,
    const float camera_position[3]);

class EmbeddedViewport {
public:
    EmbeddedViewport();
    ~EmbeddedViewport();
    EmbeddedViewport(const EmbeddedViewport&) = delete;
    EmbeddedViewport& operator=(const EmbeddedViewport&) = delete;
    EmbeddedViewport(EmbeddedViewport&&) = delete;
    EmbeddedViewport& operator=(EmbeddedViewport&&) = delete;

    // The child view is added above the web view, exactly over rect,
    // and passes pointer events through so editor orbit/selection keep
    // working underneath it. Call on the UI thread.
    bool Attach(const EmbeddedHost& host, const EmbeddedViewportRect& rect,
                double scale_factor = 1.0,
                std::string* error = nullptr);
    bool SetRect(const EmbeddedViewportRect& rect,
                 double scale_factor = 1.0,
                 std::string* error = nullptr);
    void Detach() noexcept;
    bool IsAttached() const noexcept;
    // "Native Metal" / "Native Vulkan" once attached; empty before.
    const char* BackendName() const noexcept;

    // Renders one editor scene document (JSON, the same document Save
    // writes) from the editor camera and presents it in the child
    // view. The parsed document and draw list are cached: passing an
    // empty scene_json reuses the last scene, so camera-only frames do
    // not rebuild geometry, textures or imported models. Imported
    // GLB/glTF/FBX models render their real meshes when this build
    // links the asset bridge (ROE_EMBEDDED_HAS_ASSETS); otherwise they
    // keep the placeholder cube plus a warning, like the standalone
    // viewport without Assimp. The selection outline and gizmo handles
    // are appended every frame, so selection/tool changes never wait
    // for a scene rebuild.
    EmbeddedViewportFrame RenderSceneJson(
        const std::string& scene_json, const std::string& project_root,
        const float camera_position[3], const float camera_target[3],
        const EmbeddedSelection& selection = EmbeddedSelection{});

private:
    struct Impl;
    Impl* impl_ = nullptr;
    friend struct EmbeddedViewportAccess;
};

// Name from the macOS-only slice; the class is platform-neutral now.
using EmbeddedMetalViewport = EmbeddedViewport;

} // namespace roe

// C ABI for the Tauri editor shell. Error text is written into the
// caller's buffer (NUL-terminated, truncated to capacity). Host kind
// values match roe::EmbeddedHostKind; tool values match
// roe::EmbeddedTool. selected_id is the scene document object id, or
// -1 for no selection.
extern "C" {
void* RoeEmbeddedViewport_Create();
void RoeEmbeddedViewport_Destroy(void* viewport);
int RoeEmbeddedViewport_Attach(void* viewport, std::uint32_t host_kind,
                               void* host_a, void* host_b, double x,
                               double y, double width, double height,
                               double scale_factor, char* error_out,
                               std::uint32_t error_capacity);
int RoeEmbeddedViewport_SetRect(void* viewport, double x, double y,
                                double width, double height,
                                double scale_factor, char* error_out,
                                std::uint32_t error_capacity);
void RoeEmbeddedViewport_Detach(void* viewport);
// Writes the backend label ("Native Metal" / "Native Vulkan") or an
// empty string when not attached.
void RoeEmbeddedViewport_BackendName(void* viewport, char* out,
                                     std::uint32_t capacity);
// scene_json may be null/empty to reuse the cached scene. Returns the
// presented draw count, or -1 on failure. error_out receives the
// failure reason, or scene warnings (placeholder substitutions) on
// success.
int RoeEmbeddedViewport_RenderSceneJson(
    void* viewport, const char* scene_json, const char* project_root,
    float camera_x, float camera_y, float camera_z, float target_x,
    float target_y, float target_z, std::int64_t selected_id,
    std::uint32_t tool, char* error_out, std::uint32_t error_capacity);
}
