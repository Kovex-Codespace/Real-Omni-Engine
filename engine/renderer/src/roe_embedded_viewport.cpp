#include "roe_embedded_viewport.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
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

struct Vec {
    float x = 0.0f, y = 0.0f, z = 0.0f;
    Vec operator+(const Vec& o) const { return {x + o.x, y + o.y, z + o.z}; }
    Vec operator-(const Vec& o) const { return {x - o.x, y - o.y, z - o.z}; }
    Vec operator*(float s) const { return {x * s, y * s, z * s}; }
};

float Dot(const Vec& a, const Vec& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec Cross(const Vec& a, const Vec& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z,
            a.x * b.y - a.y * b.x};
}
float Length(const Vec& a) { return std::sqrt(Dot(a, a)); }
Vec Normalized(const Vec& a) {
    const float length = Length(a);
    return length > 1e-6f ? a * (1.0f / length) : Vec{1.0f, 0.0f, 0.0f};
}

// Column-major model matrix from basis columns and a center, matching
// the scene convention (translation in values[12..14]).
std::array<float, 16> BasisMatrix(const Vec& x_axis, const Vec& y_axis,
                                  const Vec& z_axis, const Vec& center) {
    return {x_axis.x, x_axis.y, x_axis.z, 0.0f,
            y_axis.x, y_axis.y, y_axis.z, 0.0f,
            z_axis.x, z_axis.y, z_axis.z, 0.0f,
            center.x, center.y, center.z, 1.0f};
}

// White unit cube (-0.5..0.5); every overlay bar/box is this geometry
// under a basis matrix, colored through base_color.
MetalSceneGeometry UnitCubeGeometry() {
    MetalSceneGeometry geometry;
    const float corners[8][3] = {
        {-0.5f, -0.5f, -0.5f}, {0.5f, -0.5f, -0.5f},
        {0.5f, 0.5f, -0.5f},   {-0.5f, 0.5f, -0.5f},
        {-0.5f, -0.5f, 0.5f},  {0.5f, -0.5f, 0.5f},
        {0.5f, 0.5f, 0.5f},    {-0.5f, 0.5f, 0.5f},
    };
    for (const auto& corner : corners) {
        MetalMeshVertex vertex;
        vertex.x = corner[0];
        vertex.y = corner[1];
        vertex.z = corner[2];
        geometry.vertices.push_back(vertex);
    }
    const std::uint32_t faces[36] = {
        0, 1, 2, 0, 2, 3, 4, 6, 5, 4, 7, 6, 0, 4, 5, 0, 5, 1,
        2, 6, 7, 2, 7, 3, 1, 5, 6, 1, 6, 2, 0, 3, 7, 0, 7, 4,
    };
    geometry.indices.assign(faces, faces + 36);
    return geometry;
}

// Four-sided cone along +X: base square at x=0 (radius 0.5), tip at
// x=1. Gizmo arrow heads.
MetalSceneGeometry ArrowHeadGeometry() {
    MetalSceneGeometry geometry;
    const float base[4][3] = {
        {0.0f, -0.5f, -0.5f}, {0.0f, 0.5f, -0.5f},
        {0.0f, 0.5f, 0.5f},   {0.0f, -0.5f, 0.5f},
    };
    for (const auto& corner : base) {
        MetalMeshVertex vertex;
        vertex.x = corner[0];
        vertex.y = corner[1];
        vertex.z = corner[2];
        geometry.vertices.push_back(vertex);
    }
    MetalMeshVertex tip;
    tip.x = 1.0f;
    geometry.vertices.push_back(tip);
    const std::uint32_t faces[] = {
        0, 1, 4, 1, 2, 4, 2, 3, 4, 3, 0, 4,  // sides
        0, 2, 1, 0, 3, 2,                    // base
    };
    geometry.indices.assign(faces, faces + 18);
    return geometry;
}

struct OverlayBuilder {
    EmbeddedOverlay overlay;
    std::size_t cube = 0;
    std::size_t arrow_head = 0;

    OverlayBuilder() {
        cube = overlay.geometries.size();
        overlay.geometries.push_back(UnitCubeGeometry());
        arrow_head = overlay.geometries.size();
        overlay.geometries.push_back(ArrowHeadGeometry());
    }

    void Add(std::size_t geometry, const std::array<float, 16>& model,
             const std::array<float, 4>& color) {
        const MetalSceneGeometry& source = overlay.geometries[geometry];
        MetalMeshDraw draw;
        draw.vertices = source.vertices.data();
        draw.vertex_count =
            static_cast<std::uint32_t>(source.vertices.size());
        draw.indices = source.indices.data();
        draw.index_count = static_cast<std::uint32_t>(source.indices.size());
        draw.model = model;
        draw.base_color = color;
        draw.overlay2d = true;  // depth off, unshaded, after composite
        overlay.draws.push_back(draw);
    }

    // A bar from p0 to p1 with square cross-section `thickness`.
    void Bar(const Vec& p0, const Vec& p1, float thickness,
             const std::array<float, 4>& color) {
        const Vec axis = p1 - p0;
        const float length = Length(axis);
        if (length < 1e-6f) return;
        const Vec dir = axis * (1.0f / length);
        const Vec helper =
            std::fabs(dir.y) < 0.9f ? Vec{0.0f, 1.0f, 0.0f}
                                    : Vec{1.0f, 0.0f, 0.0f};
        const Vec side = Normalized(Cross(dir, helper));
        const Vec up = Cross(side, dir);
        Add(cube,
            BasisMatrix(axis, side * thickness, up * thickness,
                        (p0 + p1) * 0.5f),
            color);
    }

    void Box(const Vec& center, float size,
             const std::array<float, 4>& color) {
        Add(cube,
            BasisMatrix({size, 0.0f, 0.0f}, {0.0f, size, 0.0f},
                        {0.0f, 0.0f, size}, center),
            color);
    }
};

Vec TransformPoint(const std::array<float, 16>& model, const Vec& point) {
    return {
        model[0] * point.x + model[4] * point.y + model[8] * point.z +
            model[12],
        model[1] * point.x + model[5] * point.y + model[9] * point.z +
            model[13],
        model[2] * point.x + model[6] * point.y + model[10] * point.z +
            model[14],
    };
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

EmbeddedOverlay BuildEmbeddedSelectionOverlay(
    const SceneDocument& document, const std::vector<Entity>& entities,
    const MetalSceneDrawList& scene_draws,
    const EmbeddedSelection& selection,
    const float camera_position[3]) {
    EmbeddedOverlay empty;
    if (!selection.has_selection || !camera_position) return empty;
    std::size_t selected_index = document.objects.size();
    for (std::size_t i = 0; i < document.objects.size(); ++i) {
        if (document.objects[i].has_id &&
            document.objects[i].id == selection.object_id) {
            selected_index = i;
            break;
        }
    }
    if (selected_index >= document.objects.size() ||
        selected_index >= entities.size())
        return empty;

    // Bounds from the object's own 3D draws; overlay (sprite/text)
    // draws are flat quads and would skew the box.
    Vec bounds_min{std::numeric_limits<float>::max(),
                   std::numeric_limits<float>::max(),
                   std::numeric_limits<float>::max()};
    Vec bounds_max{-bounds_min.x, -bounds_min.y, -bounds_min.z};
    bool has_bounds = false;
    const std::size_t draw_count =
        std::min(scene_draws.draws.size(),
                 scene_draws.draw_object_index.size());
    for (std::size_t d = 0; d < draw_count; ++d) {
        if (scene_draws.draw_object_index[d] != selected_index) continue;
        const MetalMeshDraw& draw = scene_draws.draws[d];
        if (draw.overlay2d || !draw.vertices) continue;
        for (std::uint32_t v = 0; v < draw.vertex_count; ++v) {
            const MetalMeshVertex& vertex = draw.vertices[v];
            const Vec world = TransformPoint(
                draw.model, Vec{vertex.x, vertex.y, vertex.z});
            bounds_min.x = std::min(bounds_min.x, world.x);
            bounds_min.y = std::min(bounds_min.y, world.y);
            bounds_min.z = std::min(bounds_min.z, world.z);
            bounds_max.x = std::max(bounds_max.x, world.x);
            bounds_max.y = std::max(bounds_max.y, world.y);
            bounds_max.z = std::max(bounds_max.z, world.z);
            has_bounds = true;
        }
    }
    const Vec origin = [&] {
        const Vec3 position = entities[selected_index].WorldPosition();
        return Vec{position.x, position.y, position.z};
    }();
    if (!has_bounds) {
        bounds_min = origin - Vec{0.5f, 0.5f, 0.5f};
        bounds_max = origin + Vec{0.5f, 0.5f, 0.5f};
    }
    // A flat object (plane) still gets a visible box.
    const float pad = 0.02f;
    bounds_min = bounds_min - Vec{pad, pad, pad};
    bounds_max = bounds_max + Vec{pad, pad, pad};

    const Vec camera{camera_position[0], camera_position[1],
                     camera_position[2]};
    const float distance = std::max(Length(camera - origin), 0.5f);
    const float gizmo_length = std::clamp(distance * 0.16f, 0.35f, 3.0f);
    const float thickness = gizmo_length * 0.035f;

    OverlayBuilder builder;
    // Selection outline: the 12 edges of the bounds box.
    const std::array<float, 4> outline_color{1.0f, 0.72f, 0.20f, 1.0f};
    Vec corners[8];
    for (int i = 0; i < 8; ++i) {
        corners[i] = {(i & 1) ? bounds_max.x : bounds_min.x,
                      (i & 2) ? bounds_max.y : bounds_min.y,
                      (i & 4) ? bounds_max.z : bounds_min.z};
    }
    const int edges[12][2] = {{0, 1}, {1, 3}, {3, 2}, {2, 0},
                              {4, 5}, {5, 7}, {7, 6}, {6, 4},
                              {0, 4}, {1, 5}, {2, 6}, {3, 7}};
    for (const auto& edge : edges)
        builder.Bar(corners[edge[0]], corners[edge[1]], thickness * 0.7f,
                    outline_color);

    // Gizmo handles for the active tool. Interaction stays with the
    // web TransformControls underneath (pointer pass-through); these
    // are the visible handles over the native picture.
    const Vec axes[3] = {{1.0f, 0.0f, 0.0f},
                         {0.0f, 1.0f, 0.0f},
                         {0.0f, 0.0f, 1.0f}};
    const std::array<float, 4> axis_colors[3] = {
        {0.92f, 0.26f, 0.24f, 1.0f},
        {0.30f, 0.85f, 0.36f, 1.0f},
        {0.28f, 0.52f, 0.98f, 1.0f},
    };
    if (selection.tool == EmbeddedTool::Translate ||
        selection.tool == EmbeddedTool::Scale) {
        for (int axis = 0; axis < 3; ++axis) {
            const Vec tip = origin + axes[axis] * gizmo_length;
            builder.Bar(origin, tip, thickness, axis_colors[axis]);
            if (selection.tool == EmbeddedTool::Translate) {
                const Vec side =
                    Normalized(Cross(axes[axis], axes[(axis + 1) % 3]));
                const Vec up = Cross(side, axes[axis]);
                const float head = gizmo_length * 0.28f;
                builder.Add(builder.arrow_head,
                            BasisMatrix(axes[axis] * head, side * head,
                                        up * head, tip),
                            axis_colors[axis]);
            } else {
                builder.Box(tip, gizmo_length * 0.16f, axis_colors[axis]);
            }
        }
        builder.Box(origin, gizmo_length * 0.10f,
                    std::array<float, 4>{0.95f, 0.95f, 0.95f, 1.0f});
    } else if (selection.tool == EmbeddedTool::Rotate) {
        constexpr int kSegments = 28;
        for (int axis = 0; axis < 3; ++axis) {
            const Vec u = axes[(axis + 1) % 3];
            const Vec v = axes[(axis + 2) % 3];
            Vec previous = origin + u * gizmo_length;
            for (int segment = 1; segment <= kSegments; ++segment) {
                const float angle =
                    static_cast<float>(segment) / kSegments * 6.2831853f;
                const Vec point =
                    origin + (u * std::cos(angle) + v * std::sin(angle)) *
                                 gizmo_length;
                builder.Bar(previous, point, thickness * 0.8f,
                            axis_colors[axis]);
                previous = point;
            }
        }
    }
    return std::move(builder.overlay);
}

EmbeddedViewport::EmbeddedViewport() : impl_(new Impl{}) {}
EmbeddedViewport::~EmbeddedViewport() {
    Detach();
    delete impl_;
}

bool EmbeddedViewport::Attach(const EmbeddedHost& host,
                              const EmbeddedViewportRect& rect,
                              double scale_factor, std::string* error) {
    if (!host.a) return Fail(error, "embedded viewport: no host window");
    if (!IsValidEmbeddedViewportRect(rect))
        return Fail(error, "embedded viewport: invalid rectangle");
    if (impl_->attached) {
        if (impl_->host.kind == host.kind && impl_->host.a == host.a &&
            impl_->host.b == host.b)
            return SetRect(rect, scale_factor, error);
        Detach();
    }
    if (!std::isfinite(scale_factor) || scale_factor <= 0.0)
        scale_factor = 1.0;
    if (!embedded_detail::AttachChildView(*impl_, host, rect, scale_factor,
                                          error))
        return false;
    impl_->attached = true;
    impl_->host = host;
    impl_->rect = rect;
    impl_->scale_factor = scale_factor;
    return true;
}

bool EmbeddedViewport::SetRect(const EmbeddedViewportRect& rect,
                               double scale_factor, std::string* error) {
    if (!impl_->attached)
        return Fail(error, "embedded viewport is not attached");
    if (!IsValidEmbeddedViewportRect(rect))
        return Fail(error, "embedded viewport: invalid rectangle");
    if (!std::isfinite(scale_factor) || scale_factor <= 0.0)
        scale_factor = 1.0;
    if (rect.x == impl_->rect.x && rect.y == impl_->rect.y &&
        rect.width == impl_->rect.width && rect.height == impl_->rect.height &&
        scale_factor == impl_->scale_factor)
        return true;
    if (!embedded_detail::ResizeChildView(*impl_, rect, scale_factor, error))
        return false;
    impl_->rect = rect;
    impl_->scale_factor = scale_factor;
    return true;
}

void EmbeddedViewport::Detach() noexcept {
    if (!impl_) return;
    if (impl_->attached) embedded_detail::DetachChildView(*impl_);
    impl_->attached = false;
    impl_->host = EmbeddedHost{};
    impl_->backend_name = "";
    impl_->width = 0;
    impl_->height = 0;
}

bool EmbeddedViewport::IsAttached() const noexcept {
    return impl_ && impl_->attached;
}

const char* EmbeddedViewport::BackendName() const noexcept {
    return impl_ ? impl_->backend_name : "";
}

EmbeddedViewportFrame EmbeddedViewport::RenderSceneJson(
    const std::string& scene_json, const std::string& project_root,
    const float camera_position[3], const float camera_target[3],
    const EmbeddedSelection& selection) {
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
        ++impl_->scene_generation;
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
    const std::uint32_t width = impl_->width;
    const std::uint32_t height = impl_->height;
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
    // Selection outline + gizmo handles, rebuilt per frame from the
    // cached scene (cheap bars, no geometry reload).
    EmbeddedOverlay overlay = BuildEmbeddedSelectionOverlay(
        impl_->document, impl_->entities, impl_->draws, selection,
        camera_position);
    std::vector<MetalMeshDraw> all_draws = impl_->draws.draws;
    all_draws.insert(all_draws.end(), overlay.draws.begin(),
                     overlay.draws.end());
    // Editor preview background (0x202832).
    const MetalColor clear{0.125f, 0.157f, 0.196f, 1.0f};
    std::string present_error;
    if (!embedded_detail::PresentDraws(
            *impl_, clear, all_draws.data(),
            static_cast<std::uint32_t>(impl_->draws.draws.size()),
            static_cast<std::uint32_t>(all_draws.size()),
            view_projection_array, camera_array, &present_error)) {
        frame.error = present_error;
        return frame;
    }
    frame.presented = true;
    frame.draw_count = static_cast<std::uint32_t>(all_draws.size());
    return frame;
}

} // namespace roe

namespace {

void WriteMessage(const std::string& message, char* out,
                  std::uint32_t capacity) {
    if (!out || capacity == 0) return;
    const std::size_t count =
        std::min<std::size_t>(message.size(), capacity - 1);
    std::memcpy(out, message.data(), count);
    out[count] = '\0';
}

} // namespace

extern "C" {

void* RoeEmbeddedViewport_Create() { return new roe::EmbeddedViewport(); }

void RoeEmbeddedViewport_Destroy(void* viewport) {
    delete static_cast<roe::EmbeddedViewport*>(viewport);
}

int RoeEmbeddedViewport_Attach(void* viewport, std::uint32_t host_kind,
                               void* host_a, void* host_b, double x, double y,
                               double width, double height,
                               double scale_factor, char* error_out,
                               std::uint32_t error_capacity) {
    if (!viewport) return 0;
    if (host_kind > 3) {
        WriteMessage("embedded viewport: unknown host kind", error_out,
                     error_capacity);
        return 0;
    }
    std::string error;
    const roe::EmbeddedHost host{
        static_cast<roe::EmbeddedHostKind>(host_kind), host_a, host_b};
    const bool ok = static_cast<roe::EmbeddedViewport*>(viewport)->Attach(
        host, roe::EmbeddedViewportRect{x, y, width, height}, scale_factor,
        &error);
    if (!ok) WriteMessage(error, error_out, error_capacity);
    return ok ? 1 : 0;
}

int RoeEmbeddedViewport_SetRect(void* viewport, double x, double y,
                                double width, double height,
                                double scale_factor, char* error_out,
                                std::uint32_t error_capacity) {
    if (!viewport) return 0;
    std::string error;
    const bool ok = static_cast<roe::EmbeddedViewport*>(viewport)->SetRect(
        roe::EmbeddedViewportRect{x, y, width, height}, scale_factor,
        &error);
    if (!ok) WriteMessage(error, error_out, error_capacity);
    return ok ? 1 : 0;
}

void RoeEmbeddedViewport_Detach(void* viewport) {
    if (viewport) static_cast<roe::EmbeddedViewport*>(viewport)->Detach();
}

void RoeEmbeddedViewport_BackendName(void* viewport, char* out,
                                     std::uint32_t capacity) {
    WriteMessage(viewport ? static_cast<roe::EmbeddedViewport*>(viewport)
                                ->BackendName()
                          : "",
                 out, capacity);
}

int RoeEmbeddedViewport_RenderSceneJson(
    void* viewport, const char* scene_json, const char* project_root,
    float camera_x, float camera_y, float camera_z, float target_x,
    float target_y, float target_z, std::int64_t selected_id,
    std::uint32_t tool, char* error_out, std::uint32_t error_capacity) {
    if (!viewport) return -1;
    const float camera_position[3] = {camera_x, camera_y, camera_z};
    const float camera_target[3] = {target_x, target_y, target_z};
    roe::EmbeddedSelection selection;
    selection.has_selection = selected_id >= 0;
    selection.object_id =
        selected_id >= 0 ? static_cast<std::uint64_t>(selected_id) : 0;
    selection.tool = tool <= 3 ? static_cast<roe::EmbeddedTool>(tool)
                               : roe::EmbeddedTool::Select;
    const roe::EmbeddedViewportFrame frame =
        static_cast<roe::EmbeddedViewport*>(viewport)->RenderSceneJson(
            scene_json ? scene_json : "", project_root ? project_root : "",
            camera_position, camera_target, selection);
    std::string message = frame.error;
    if (frame.presented) {
        message.clear();
        for (const std::string& warning : frame.warnings) {
            if (!message.empty()) message += '\n';
            message += warning;
        }
    }
    WriteMessage(message, error_out, error_capacity);
    return frame.presented ? static_cast<int>(frame.draw_count) : -1;
}

} // extern "C"
