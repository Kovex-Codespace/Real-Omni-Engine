#include "roe_embedded_viewport.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <memory>
#include <utility>

#include "roe_camera.h"
#include "roe_embedded_viewport_internal.h"
#ifdef ROE_EMBEDDED_HAS_ASSETS
#include "roe_metal_asset_bridge.h"
#endif

namespace roe {
namespace {

bool Fail(std::string* error, const char* message) {
    if (error) *error = message;
    return false;
}


} // namespace

bool IsValidEmbeddedViewportRect(const EmbeddedViewportRect& rect) noexcept {
    return std::isfinite(rect.x) && std::isfinite(rect.y) &&
           std::isfinite(rect.width) && std::isfinite(rect.height) &&
           rect.width >= 1.0 && rect.height >= 1.0 && rect.width <= 16384.0 &&
           rect.height <= 16384.0;
}

EmbeddedViewportRect EmbeddedFrameFromTopLeftRect(
    const EmbeddedViewportRect& rect, double content_height) noexcept {
    EmbeddedViewportRect frame = rect;
    frame.y = content_height - rect.y - rect.height;
    return frame;
}

EmbeddedMetalViewport::EmbeddedMetalViewport() : impl_(new Impl{}) {}
EmbeddedMetalViewport::~EmbeddedMetalViewport() {
    Detach();
    delete impl_;
}

bool EmbeddedMetalViewport::Attach(void* host_window,
                                   const EmbeddedViewportRect& rect,
                                   std::string* error) {
    if (!host_window) return Fail(error, "embedded viewport: no host window");
    if (!IsValidEmbeddedViewportRect(rect))
        return Fail(error, "embedded viewport: invalid rectangle");
    if (impl_->attached) {
        if (impl_->host_window == host_window) return SetRect(rect, error);
        Detach();
    }
#ifdef __APPLE__
    if (!embedded_detail::AttachChildView(*impl_, host_window, rect, error))
        return false;
    impl_->attached = true;
    impl_->host_window = host_window;
    impl_->rect = rect;
    return true;
#else
    (void)host_window;
    return Fail(error,
                "embedded native viewport is macOS/Metal only in this "
                "slice; the Three.js preview remains on this platform");
#endif
}

bool EmbeddedMetalViewport::SetRect(const EmbeddedViewportRect& rect,
                                    std::string* error) {
    if (!impl_->attached)
        return Fail(error, "embedded viewport is not attached");
    if (!IsValidEmbeddedViewportRect(rect))
        return Fail(error, "embedded viewport: invalid rectangle");
    if (rect.x == impl_->rect.x && rect.y == impl_->rect.y &&
        rect.width == impl_->rect.width && rect.height == impl_->rect.height)
        return true;
#ifdef __APPLE__
    if (!embedded_detail::ResizeChildView(*impl_, rect, error)) return false;
#endif
    impl_->rect = rect;
    return true;
}

void EmbeddedMetalViewport::Detach() noexcept {
    if (!impl_) return;
#ifdef __APPLE__
    if (impl_->attached) embedded_detail::DetachChildView(*impl_);
#endif
    impl_->attached = false;
    impl_->host_window = nullptr;
}

bool EmbeddedMetalViewport::IsAttached() const noexcept {
    return impl_ && impl_->attached;
}

EmbeddedViewportFrame EmbeddedMetalViewport::RenderSceneJson(
    const std::string& scene_json, const std::string& project_root,
    const float camera_position[3], const float camera_target[3]) {
    EmbeddedViewportFrame frame;
    if (!impl_->attached) {
        frame.error = "embedded viewport is not attached";
        return frame;
    }
    if (!camera_position || !camera_target) {
        frame.error = "embedded viewport: no camera";
        return frame;
    }
    const bool scene_changed =
        !scene_json.empty() &&
        (scene_json != impl_->scene_json || project_root != impl_->project_root);
    if (scene_changed || !impl_->has_scene) {
        if (scene_json.empty()) {
            frame.error = "embedded viewport: no scene yet";
            return frame;
        }
        const SceneDocumentResult parsed = ParseSceneDocument(scene_json);
        if (!parsed.success) {
            frame.error = "embedded viewport scene: " + parsed.error;
            return frame;
        }
        // Rebuild into fresh state first so a bad document never
        // replaces the last good picture.
        auto scene = std::make_unique<Scene>("EmbeddedViewportScene");
        std::string error;
        std::vector<Entity> entities =
            InstantiateSceneDocument(*scene, parsed.document, error);
        if (!parsed.document.objects.empty() && entities.empty()) {
            frame.error = "embedded viewport scene: " + error;
            return frame;
        }
#ifdef ROE_EMBEDDED_HAS_ASSETS
        MetalSceneDrawList draws = BuildMetalSceneDraws(
            parsed.document, entities, project_root, MakeMetalModelLoader());
#else
        MetalSceneDrawList draws =
            BuildMetalSceneDraws(parsed.document, entities, project_root);
#endif
        impl_->document = parsed.document;
        impl_->scene = std::move(scene);
        impl_->entities = std::move(entities);
        impl_->draws = std::move(draws);
        impl_->scene_json = scene_json;
        impl_->project_root = project_root;
        impl_->has_scene = true;
    }
    frame.warnings = impl_->draws.warnings;

    Camera camera;
    camera.position = {camera_position[0], camera_position[1],
                       camera_position[2]};
    camera.target = {camera_target[0], camera_target[1], camera_target[2]};
    // Match the editor preview camera so the picture does not jump
    // when the native view replaces it.
    camera.vertical_fov_degrees = 50.0f;
    camera.near_plane = 0.05f;
    camera.far_plane = 2000.0f;
    const std::uint32_t width = impl_->presenter.Width();
    const std::uint32_t height = impl_->presenter.Height();
    if (width == 0 || height == 0) {
        frame.error = "embedded viewport is paused (zero size)";
        return frame;
    }
    const float aspect =
        static_cast<float>(width) / static_cast<float>(height);
    Mat4 view{}, projection{};
    if (!camera.ViewMatrix(view) || !camera.ProjectionMatrix(aspect, projection)) {
        frame.error = "embedded viewport: invalid camera";
        return frame;
    }
    const Mat4 view_projection = projection * view;
    std::array<float, 16> view_projection_array{};
    for (int i = 0; i < 16; ++i)
        view_projection_array[static_cast<std::size_t>(i)] =
            view_projection.values[i];
    const std::array<float, 3> camera_array{camera.position.x,
                                            camera.position.y,
                                            camera.position.z};
    // Editor preview background (0x202832).
    const MetalColor clear{0.125f, 0.157f, 0.196f, 1.0f};
    std::string present_error;
    if (!impl_->presenter.PresentScene(
            clear, impl_->draws.draws.data(),
            static_cast<std::uint32_t>(impl_->draws.draws.size()),
            view_projection_array, camera_array, RuntimeProfile::Recommended,
            &present_error)) {
        frame.error = present_error;
        return frame;
    }
    frame.presented = true;
    frame.draw_count =
        static_cast<std::uint32_t>(impl_->draws.draws.size());
    return frame;
}

} // namespace roe

extern "C" {

void* RoeEmbeddedViewport_Create() {
    return new roe::EmbeddedMetalViewport();
}

void RoeEmbeddedViewport_Destroy(void* viewport) {
    delete static_cast<roe::EmbeddedMetalViewport*>(viewport);
}

int RoeEmbeddedViewport_Attach(void* viewport, void* host_window, double x,
                               double y, double width, double height,
                               char* error_out, std::uint32_t error_capacity) {
    if (!viewport) return 0;
    std::string error;
    const bool ok = static_cast<roe::EmbeddedMetalViewport*>(viewport)->Attach(
        host_window, roe::EmbeddedViewportRect{x, y, width, height}, &error);
    if (!ok) {
        const std::size_t count =
            std::min<std::size_t>(error.size(), error_capacity ? error_capacity - 1 : 0);
        if (error_out && error_capacity > 0) {
            std::memcpy(error_out, error.data(), count);
            error_out[count] = '\0';
        }
    }
    return ok ? 1 : 0;
}

int RoeEmbeddedViewport_SetRect(void* viewport, double x, double y,
                                double width, double height, char* error_out,
                                std::uint32_t error_capacity) {
    if (!viewport) return 0;
    std::string error;
    const bool ok = static_cast<roe::EmbeddedMetalViewport*>(viewport)->SetRect(
        roe::EmbeddedViewportRect{x, y, width, height}, &error);
    if (!ok && error_out && error_capacity > 0) {
        const std::size_t count =
            std::min<std::size_t>(error.size(), error_capacity - 1);
        std::memcpy(error_out, error.data(), count);
        error_out[count] = '\0';
    }
    return ok ? 1 : 0;
}

void RoeEmbeddedViewport_Detach(void* viewport) {
    if (viewport)
        static_cast<roe::EmbeddedMetalViewport*>(viewport)->Detach();
}

int RoeEmbeddedViewport_RenderSceneJson(
    void* viewport, const char* scene_json, const char* project_root,
    float camera_x, float camera_y, float camera_z, float target_x,
    float target_y, float target_z, char* error_out,
    std::uint32_t error_capacity) {
    if (!viewport) return -1;
    const float camera_position[3] = {camera_x, camera_y, camera_z};
    const float camera_target[3] = {target_x, target_y, target_z};
    const roe::EmbeddedViewportFrame frame =
        static_cast<roe::EmbeddedMetalViewport*>(viewport)->RenderSceneJson(
            scene_json ? scene_json : "", project_root ? project_root : "",
            camera_position, camera_target);
    std::string message = frame.error;
    if (frame.presented) {
        message.clear();
        for (const std::string& warning : frame.warnings) {
            if (!message.empty()) message += '\n';
            message += warning;
        }
    }
    if (error_out && error_capacity > 0) {
        const std::size_t count =
            std::min<std::size_t>(message.size(), error_capacity - 1);
        std::memcpy(error_out, message.data(), count);
        error_out[count] = '\0';
    }
    return frame.presented ? static_cast<int>(frame.draw_count) : -1;
}

} // extern "C"
