#include "roe_metal.h"

#include <cmath>

namespace roe {

PlatformKind CurrentPlatform() noexcept {
#if defined(__APPLE__)
    return PlatformKind::Apple;
#elif defined(_WIN32)
    return PlatformKind::Windows;
#elif defined(__ANDROID__)
    return PlatformKind::Android;
#elif defined(__EMSCRIPTEN__)
    return PlatformKind::Web;
#elif defined(__linux__)
    return PlatformKind::Linux;
#else
    return PlatformKind::Other;
#endif
}

namespace {
bool IsUnit(float value) noexcept {
    return std::isfinite(value) && value >= 0.0f && value <= 1.0f;
}
bool IsValidColor(MetalColor color) noexcept {
    return IsUnit(color.r) && IsUnit(color.g) && IsUnit(color.b) &&
           IsUnit(color.a);
}
template <std::size_t N>
bool AllFinite(const std::array<float, N>& values) noexcept {
    for (float value : values)
        if (!std::isfinite(value)) return false;
    return true;
}
} // namespace

bool IsValidMetalFrameRequest(std::uint32_t width, std::uint32_t height,
                              MetalColor clear, MetalColor triangle) noexcept {
    if (width == 0 || height == 0 || width > 4096 || height > 4096) {
        return false;
    }
    return IsValidColor(clear) && IsValidColor(triangle);
}

bool IsValidMetalQualitySettings(const MetalQualitySettings& settings) noexcept {
    if (settings.pbr_mode != PbrMode::Off &&
        settings.pbr_mode != PbrMode::Cheap &&
        settings.pbr_mode != PbrMode::Full) {
        return false;
    }
    if (settings.sample_count != 1 && settings.sample_count != 4) {
        return false;
    }
    auto range = [](float v, float lo, float hi) {
        return std::isfinite(v) && v >= lo && v <= hi;
    };
    // Same bloom ranges as ValidatePostProcessSettings; a disabled
    // effect is still validated so broken settings cannot slip in.
    const BloomSettings& bloom = settings.bloom;
    if (!(std::isfinite(bloom.intensity) && bloom.intensity >= 0.0f &&
          bloom.intensity <= 4.0f && std::isfinite(bloom.threshold) &&
          bloom.threshold >= 0.0f && bloom.threshold <= 1.0f &&
          std::isfinite(bloom.radius) && bloom.radius >= 0.0f &&
          bloom.radius <= 16.0f)) {
        return false;
    }
    // Same contact shadow ranges as ValidatePostProcessSettings.
    const ContactShadowSettings& contact = settings.contact_shadow;
    if (!(range(contact.strength, 0.0f, 1.0f) &&
          range(contact.length, 0.0f, 4.0f) &&
          range(contact.thickness, 0.0f, 1.0f) &&
          range(contact.bias, 0.0f, 1.0f))) {
        return false;
    }
    double contact_direction_length_sq = 0.0;
    for (float channel : contact.direction) {
        if (!std::isfinite(channel) || channel < -1.0f || channel > 1.0f)
            return false;
        contact_direction_length_sq +=
            static_cast<double>(channel) * channel;
    }
    if (contact_direction_length_sq <= 1e-6) return false;
    // Same GTAO ranges as ValidatePostProcessSettings.
    const GtaoSettings& gtao = settings.gtao;
    if (!(range(gtao.radius, 0.01f, 10.0f) &&
          range(gtao.intensity, 0.0f, 4.0f) &&
          range(gtao.bias, 0.0f, 0.5f) && gtao.samples >= 1 &&
          gtao.samples <= 32)) {
        return false;
    }
    // Same volumetric fog ranges as ValidatePostProcessSettings.
    const VolumetricFogSettings& fog = settings.volumetric_fog;
    for (float channel : fog.color)
        if (!IsUnit(channel)) return false;
    for (float channel : fog.light_direction)
        if (!std::isfinite(channel) || channel < -1.0f || channel > 1.0f)
            return false;
    const float light_length = std::sqrt(
        fog.light_direction[0] * fog.light_direction[0] +
        fog.light_direction[1] * fog.light_direction[1] +
        fog.light_direction[2] * fog.light_direction[2]);
    return range(fog.density, 0.0f, 1.0f) &&
           range(fog.height_falloff, 0.0f, 10.0f) &&
           range(fog.base_height, -10000.0f, 10000.0f) &&
           range(fog.anisotropy, -0.9f, 0.9f) &&
           range(fog.intensity, 0.0f, 4.0f) &&
           range(fog.start_distance, 0.0f, 100000.0f) &&
           range(fog.max_distance, 1.0f, 100000.0f) &&
           range(fog.max_opacity, 0.0f, 1.0f) && fog.steps >= 4 &&
           fog.steps <= 32 && light_length > 1e-6f &&
           // Same shadow-occlusion ranges as ValidatePostProcessSettings.
           range(fog.shadow_strength, 0.0f, 1.0f) &&
           range(fog.shadow_length, 0.0f, 1000.0f) &&
           fog.shadow_steps >= 1 && fog.shadow_steps <= 16 &&
           range(fog.shadow_bias, 0.0f, 4.0f);
}

bool IsValidMetalSceneRequest(std::uint32_t width, std::uint32_t height,
                              MetalColor clear, const MetalMeshDraw* draws,
                              std::uint32_t draw_count,
                              const std::array<float, 16>& view_projection,
                              const std::array<float, 3>& camera_position,
                              const MetalQualitySettings& quality) noexcept {
    if (width == 0 || height == 0 || width > 4096 || height > 4096) {
        return false;
    }
    if (!IsValidColor(clear) || !IsValidMetalQualitySettings(quality) ||
        !AllFinite(view_projection) || !AllFinite(camera_position)) {
        return false;
    }
    if (draw_count > 4096 || (draw_count > 0 && draws == nullptr)) {
        return false;
    }
    std::uint64_t total_vertices = 0;
    std::uint64_t total_indices = 0;
    std::uint64_t total_texture_pixels = 0;
    for (std::uint32_t i = 0; i < draw_count; ++i) {
        const MetalMeshDraw& draw = draws[i];
        if (draw.vertices == nullptr || draw.vertex_count == 0 ||
            (draw.vertex_count % 3 != 0 && draw.index_count == 0)) {
            return false;
        }
        if ((draw.index_count == 0) != (draw.indices == nullptr) ||
            draw.index_count % 3 != 0) {
            return false;
        }
        if (!AllFinite(draw.model) || !IsUnit(draw.metallic) ||
            !IsUnit(draw.roughness)) {
            return false;
        }
        for (float channel : draw.base_color)
            if (!IsUnit(channel)) return false;
        // Pixels and both dimensions come together, or none of them:
        // a lone width/height without pixels is invalid too.
        const bool textured = draw.texture_rgba != nullptr;
        if (textured != (draw.texture_width > 0 && draw.texture_height > 0) ||
            (draw.texture_width == 0) != (draw.texture_height == 0) ||
            draw.texture_width > 8192 || draw.texture_height > 8192) {
            return false;
        }
        total_texture_pixels += static_cast<std::uint64_t>(draw.texture_width) *
                                draw.texture_height;
        if (total_texture_pixels > 67108864) return false;  // 64M pixels
        for (std::uint32_t v = 0; v < draw.vertex_count; ++v) {
            const MetalMeshVertex& vertex = draw.vertices[v];
            if (!std::isfinite(vertex.x) || !std::isfinite(vertex.y) ||
                !std::isfinite(vertex.z) || !IsUnit(vertex.r) ||
                !IsUnit(vertex.g) || !IsUnit(vertex.b) ||
                !std::isfinite(vertex.u) || !std::isfinite(vertex.v)) {
                return false;
            }
        }
        for (std::uint32_t v = 0; v < draw.index_count; ++v)
            if (draw.indices[v] >= draw.vertex_count) return false;
        total_vertices += draw.vertex_count;
        total_indices += draw.index_count;
        if (total_vertices > 4000000 || total_indices > 12000000) {
            return false;
        }
    }
    return true;
}

MetalMeshDraw MakeMetalCubeDraw(const std::array<float, 16>& model,
                                std::array<float, 4> base_color,
                                float metallic, float roughness) noexcept {
    // Unit cube centered on the origin, 24 white vertices, 36 indices.
    static const MetalMeshVertex kVertices[24] = {
        {-0.5f,-0.5f, 0.5f, 1, 1, 1, 0.0f, 1.0f},{ 0.5f,-0.5f, 0.5f, 1, 1, 1, 1.0f, 1.0f},{ 0.5f, 0.5f, 0.5f, 1, 1, 1, 1.0f, 0.0f},{-0.5f, 0.5f, 0.5f, 1, 1, 1, 0.0f, 0.0f},
        { 0.5f,-0.5f,-0.5f, 1, 1, 1, 0.0f, 1.0f},{-0.5f,-0.5f,-0.5f, 1, 1, 1, 1.0f, 1.0f},{-0.5f, 0.5f,-0.5f, 1, 1, 1, 1.0f, 0.0f},{ 0.5f, 0.5f,-0.5f, 1, 1, 1, 0.0f, 0.0f},
        {-0.5f, 0.5f, 0.5f, 1, 1, 1, 0.0f, 1.0f},{ 0.5f, 0.5f, 0.5f, 1, 1, 1, 1.0f, 1.0f},{ 0.5f, 0.5f,-0.5f, 1, 1, 1, 1.0f, 0.0f},{-0.5f, 0.5f,-0.5f, 1, 1, 1, 0.0f, 0.0f},
        {-0.5f,-0.5f,-0.5f, 1, 1, 1, 0.0f, 1.0f},{ 0.5f,-0.5f,-0.5f, 1, 1, 1, 1.0f, 1.0f},{ 0.5f,-0.5f, 0.5f, 1, 1, 1, 1.0f, 0.0f},{-0.5f,-0.5f, 0.5f, 1, 1, 1, 0.0f, 0.0f},
        { 0.5f,-0.5f, 0.5f, 1, 1, 1, 0.0f, 1.0f},{ 0.5f,-0.5f,-0.5f, 1, 1, 1, 1.0f, 1.0f},{ 0.5f, 0.5f,-0.5f, 1, 1, 1, 1.0f, 0.0f},{ 0.5f, 0.5f, 0.5f, 1, 1, 1, 0.0f, 0.0f},
        {-0.5f,-0.5f,-0.5f, 1, 1, 1, 0.0f, 1.0f},{-0.5f,-0.5f, 0.5f, 1, 1, 1, 1.0f, 1.0f},{-0.5f, 0.5f, 0.5f, 1, 1, 1, 1.0f, 0.0f},{-0.5f, 0.5f,-0.5f, 1, 1, 1, 0.0f, 0.0f},
    };
    static const std::uint32_t kIndices[36] = {
        0,1,2, 0,2,3, 4,5,6, 4,6,7, 8,9,10, 8,10,11,
        12,13,14, 12,14,15, 16,17,18, 16,18,19, 20,21,22, 20,22,23,
    };
    MetalMeshDraw draw{};
    draw.vertices = kVertices;
    draw.vertex_count = 24;
    draw.indices = kIndices;
    draw.index_count = 36;
    draw.model = model;
    draw.base_color = base_color;
    draw.metallic = metallic;
    draw.roughness = roughness;
    return draw;
}

#if !defined(__APPLE__)
// Real implementations live in roe_metal_device.mm (Apple only).
MetalDeviceInfo ProbeMetalDevice() { return MetalDeviceInfo{}; }

MetalFrame RenderMetalFirstFrame(std::uint32_t width, std::uint32_t height,
                                 MetalColor clear, MetalColor triangle) {
    MetalFrame frame{};
    frame.width = width;
    frame.height = height;
    frame.error = IsValidMetalFrameRequest(width, height, clear, triangle)
                      ? "Metal is only available on Apple platforms"
                      : "invalid Metal frame request";
    return frame;
}

MetalFrame RenderMetalScene(std::uint32_t width, std::uint32_t height,
                            MetalColor clear, const MetalMeshDraw* draws,
                            std::uint32_t draw_count,
                            const std::array<float, 16>& view_projection,
                            const std::array<float, 3>& camera_position,
                            RuntimeProfile profile) {
    return RenderMetalScene(width, height, clear, draws, draw_count,
                            view_projection, camera_position,
                            ResolveMetalQuality(profile));
}

MetalFrame RenderMetalScene(std::uint32_t width, std::uint32_t height,
                            MetalColor clear, const MetalMeshDraw* draws,
                            std::uint32_t draw_count,
                            const std::array<float, 16>& view_projection,
                            const std::array<float, 3>& camera_position,
                            const MetalQualitySettings& quality) {
    MetalFrame frame{};
    frame.width = width;
    frame.height = height;
    frame.error = IsValidMetalSceneRequest(
                      width, height, clear, draws, draw_count,
                      view_projection, camera_position, quality)
                      ? "Metal is only available on Apple platforms"
                      : "invalid Metal scene request";
    return frame;
}

struct MetalPresenter::Impl {};
MetalPresenter::MetalPresenter() = default;
MetalPresenter::~MetalPresenter() = default;
bool MetalPresenter::Attach(void*, std::uint32_t, std::uint32_t,
                            std::string* error) {
    if (error) *error = "Metal is only available on Apple platforms";
    return false;
}
void MetalPresenter::Detach() noexcept {}
bool MetalPresenter::IsAttached() const noexcept { return false; }
void MetalPresenter::Resize(std::uint32_t, std::uint32_t) noexcept {}
std::uint32_t MetalPresenter::Width() const noexcept { return 0; }
std::uint32_t MetalPresenter::Height() const noexcept { return 0; }
bool MetalPresenter::PresentScene(MetalColor, const MetalMeshDraw*,
                                  std::uint32_t,
                                  const std::array<float, 16>&,
                                  const std::array<float, 3>&,
                                  RuntimeProfile, std::string* error) {
    if (error) *error = "Metal is only available on Apple platforms";
    return false;
}
#endif

} // namespace roe
