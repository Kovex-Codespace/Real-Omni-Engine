#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "roe_pbr.h"
#include "roe_post_process.h"
#include "roe_renderer.h"
#include "roe_runtime_config.h"

namespace roe {

// Metal is essential on Apple platforms: there is no native Vulkan there,
// and Mac must not be abandoned. Decision (v0.8): the shipped Mac/iPhone/
// iPad backend is native Metal. A Vulkan translation layer (MoltenVK) may
// be used only as an interim proof that Mac runs; it is not the backend
// ROE ships, so no translation-layer dependency enters the engine.
//
// Big milestone (v0.8): backend selection, a real MTLDevice probe, the
// first drawn frame, and now scene meshes drawn offscreen (depth-tested,
// metallic/roughness PBR shading, quality tiers) plus a CAMetalLayer
// presentation path a window can attach to. Real Mac/iPhone screens are
// still unverified; CI proves pixels offscreen, not a shown window.
enum class PlatformKind : std::uint8_t { Apple, Windows, Linux, Android, Web, Other };

// Pure selection, testable on every platform: Apple -> Metal, else Vulkan
// (DirectX is not planned; Windows uses Vulkan).
constexpr RenderBackend PreferredRenderBackend(PlatformKind platform) noexcept {
    return platform == PlatformKind::Apple ? RenderBackend::Metal
                                            : RenderBackend::Vulkan;
}

// The platform this binary was built for.
PlatformKind CurrentPlatform() noexcept;

struct MetalDeviceInfo {
    bool available = false;
    std::string name;
    bool unified_memory = false;
    std::uint64_t max_buffer_length = 0;
};

MetalDeviceInfo ProbeMetalDevice();

struct MetalColor {
    float r = 0.0f;
    float g = 0.0f;
    float b = 0.0f;
    float a = 1.0f;
};

struct MetalFrame {
    bool rendered = false;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::vector<std::uint8_t> rgba;  // width*height*4, top row first
    std::string error;
    std::uint32_t draw_count = 0;  // scene draws submitted (scene path)
};

bool IsValidMetalFrameRequest(std::uint32_t width, std::uint32_t height,
                              MetalColor clear, MetalColor triangle) noexcept;

MetalFrame RenderMetalFirstFrame(std::uint32_t width, std::uint32_t height,
                                 MetalColor clear, MetalColor triangle);

// ---- Scene meshes -------------------------------------------------------
// Backend-neutral scene draw list, mirroring the Vulkan MeshDraw shape
// (model matrix, base color, metallic/roughness, 2D overlay flag) without
// including Vulkan headers, so one scene can feed either backend. Vertex
// and index arrays are borrowed for the duration of the call only.
struct MetalMeshVertex {
    float x = 0.0f, y = 0.0f, z = 0.0f;
    float r = 1.0f, g = 1.0f, b = 1.0f;
    float u = 0.0f, v = 0.0f;  // texture coordinates (repeat wrap)
};

struct MetalMeshDraw {
    const MetalMeshVertex* vertices = nullptr;
    std::uint32_t vertex_count = 0;
    const std::uint32_t* indices = nullptr;  // null/0 = non-indexed
    std::uint32_t index_count = 0;
    std::array<float, 16> model{1, 0, 0, 0, 0, 1, 0, 0,
                                0, 0, 1, 0, 0, 0, 0, 1};
    std::array<float, 4> base_color{1.0f, 1.0f, 1.0f, 1.0f};
    float metallic = 0.0f;
    float roughness = 1.0f;
    // 2D overlay: depth test/write off, alpha blending on, unshaded.
    bool overlay2d = false;
    // Optional base-color texture: borrowed RGBA8 pixels, top row
    // first (the roe_image decoder output shape, PNG/JPG included).
    // Null with 0x0 means untextured; sampled color multiplies vertex
    // color and base_color, sampled alpha multiplies base alpha.
    const std::uint8_t* texture_rgba = nullptr;
    std::uint32_t texture_width = 0;
    std::uint32_t texture_height = 0;
};

// Quality tiers, resolved from the runtime profile exactly like the
// Vulkan path: Fast Test is the minimum-spec baseline (cheap shading, no
// MSAA, no tonemapping, no contact shadows, no fog, no bloom);
// Recommended gets full GGX PBR, 4x MSAA where the device supports it,
// contact shadows, GTAO, volumetric fog, bloom and ACES tonemapping.
// Composite order mirrors Vulkan: contact shadow -> GTAO ->
// volumetric fog (with shadow occlusion of the shafts) -> bloom ->
// ACES, with 2D overlay draws after the
// composite so sprites/HUD are never shadowed, occluded, fogged,
// bloomed or tonemapped.
struct MetalQualitySettings {
    PbrMode pbr_mode = PbrMode::Cheap;
    std::uint32_t sample_count = 1;  // 1 or 4
    bool aces_tonemap = false;
    BloomSettings bloom{};  // disabled by default (Fast Test baseline)
    VolumetricFogSettings volumetric_fog{};  // disabled by default
    ContactShadowSettings contact_shadow{};  // disabled by default
    GtaoSettings gtao{};  // disabled by default
};

inline MetalQualitySettings ResolveMetalQuality(RuntimeProfile profile) noexcept {
    if (profile == RuntimeProfile::FastTest) return MetalQualitySettings{};
    MetalQualitySettings settings{};
    settings.pbr_mode = PbrMode::Full;
    settings.sample_count = 4;
    settings.aces_tonemap = true;
    const PostProcessSettings post = DefaultPostProcessSettings(profile);
    settings.bloom = post.bloom;
    settings.volumetric_fog = post.volumetric_fog;
    settings.contact_shadow = post.contact_shadow;
    settings.gtao = post.gtao;
    return settings;
}

bool IsValidMetalQualitySettings(const MetalQualitySettings& settings) noexcept;

// Pure scene validation, identical on every platform. Rejects the whole
// batch (like the Vulkan backend) on bad dimensions, too many
// draws/vertices, null or non-triangle geometry, out-of-range indices,
// non-finite vertices/matrices, or colors/material outside [0, 1].
// view_projection is ROE's camera matrix (column-major, Vulkan clip
// convention); the backend converts it for Metal internally.
bool IsValidMetalSceneRequest(std::uint32_t width, std::uint32_t height,
                              MetalColor clear, const MetalMeshDraw* draws,
                              std::uint32_t draw_count,
                              const std::array<float, 16>& view_projection,
                              const std::array<float, 3>& camera_position,
                              const MetalQualitySettings& quality) noexcept;

// Draws a scene offscreen: clear, then every draw in one depth-tested
// pass, MSAA-resolved when the tier asks for it, pixels read back. Face
// normals come from screen derivatives, matching the Vulkan PBR path.
// Elsewhere/without a device: rendered=false with a reason, no fake pixels.
MetalFrame RenderMetalScene(std::uint32_t width, std::uint32_t height,
                            MetalColor clear, const MetalMeshDraw* draws,
                            std::uint32_t draw_count,
                            const std::array<float, 16>& view_projection,
                            const std::array<float, 3>& camera_position,
                            RuntimeProfile profile);

// Same scene path with explicit quality settings instead of a profile
// tier (test fixtures such as the fog/shadow comparison, where the
// shipping defaults are deliberately too subtle to judge by eye).
// Settings are validated exactly like the profile path.
MetalFrame RenderMetalScene(std::uint32_t width, std::uint32_t height,
                            MetalColor clear, const MetalMeshDraw* draws,
                            std::uint32_t draw_count,
                            const std::array<float, 16>& view_projection,
                            const std::array<float, 3>& camera_position,
                            const MetalQualitySettings& quality);

// A unit cube draw referencing static storage (safe to keep).
MetalMeshDraw MakeMetalCubeDraw(const std::array<float, 16>& model,
                                std::array<float, 4> base_color,
                                float metallic = 0.0f,
                                float roughness = 1.0f) noexcept;

// ---- Window presentation ------------------------------------------------
// CAMetalLayer presentation foundation. The window layer stays owned by
// the caller; this class borrows it as an opaque handle so no Apple
// headers leak into the engine. Attach validates the layer really is a
// CAMetalLayer and binds the device; PresentScene renders the same scene
// path into the next drawable and presents it. On non-Apple platforms
// every call fails cleanly. A real shown window is still unverified.
class MetalPresenter {
public:
    MetalPresenter();
    ~MetalPresenter();
    MetalPresenter(const MetalPresenter&) = delete;
    MetalPresenter& operator=(const MetalPresenter&) = delete;
    MetalPresenter(MetalPresenter&&) = delete;
    MetalPresenter& operator=(MetalPresenter&&) = delete;

    bool Attach(void* ca_metal_layer, std::uint32_t width,
                std::uint32_t height, std::string* error = nullptr);
    void Detach() noexcept;
    bool IsAttached() const noexcept;
    void Resize(std::uint32_t width, std::uint32_t height) noexcept;
    std::uint32_t Width() const noexcept;
    std::uint32_t Height() const noexcept;

    bool PresentScene(MetalColor clear, const MetalMeshDraw* draws,
                      std::uint32_t draw_count,
                      const std::array<float, 16>& view_projection,
                      const std::array<float, 3>& camera_position,
                      RuntimeProfile profile, std::string* error = nullptr);

private:
    struct Impl;
    Impl* impl_ = nullptr;
};

} // namespace roe
