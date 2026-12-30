// Embedded viewport stub for builds/platforms without a native
// embedding path yet (no Vulkan SDK at build time, or an OS the
// embedding does not cover). Attach fails with a named reason so the
// editor keeps the labeled Three.js preview instead of silently
// pretending the pane is native.
#include "roe_embedded_viewport_internal.h"

namespace roe::embedded_detail {

bool AttachChildView(EmbeddedViewportAccess::Impl&,
                     const EmbeddedHost& host,
                     const EmbeddedViewportRect&, double, std::string* error) {
    if (error) {
        *error = host.kind == EmbeddedHostKind::WaylandSurface
                     ? "embedded native viewport does not support Wayland "
                       "yet; run the editor under X11/XWayland or keep "
                       "the Three.js preview"
                     : "embedded native viewport is not built for this "
                       "platform/configuration (needs Metal on macOS or "
                       "the Vulkan SDK on Windows/Linux); the Three.js "
                       "preview remains";
    }
    return false;
}

bool ResizeChildView(EmbeddedViewportAccess::Impl&,
                     const EmbeddedViewportRect&, double, std::string* error) {
    if (error) *error = "embedded viewport is not attached";
    return false;
}

void DetachChildView(EmbeddedViewportAccess::Impl&) noexcept {}

bool PresentDraws(EmbeddedViewportAccess::Impl&, MetalColor,
                  const MetalMeshDraw*, std::uint32_t, std::uint32_t,
                  const std::array<float, 16>&,
                  const std::array<float, 3>&, std::string* error) {
    if (error) *error = "embedded viewport is not attached";
    return false;
}

} // namespace roe::embedded_detail
