#pragma once

#include "roe_omni_gi_auto.h"
#include "roe_pbr.h"
#include "roe_post_process.h"
#include "roe_tonemap.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace roe {

struct MeshVertex {
    float x, y, z;
    float r, g, b;
    float u = 0.0f, v = 0.0f;
};

struct MeshHandle {
    std::uint32_t index = UINT32_MAX;
    std::uint32_t generation = 0;
    constexpr bool IsValid() const noexcept { return index != UINT32_MAX && generation != 0; }
};

struct TextureHandle {
    std::uint32_t index = UINT32_MAX;
    std::uint32_t generation = 0;
    constexpr bool IsValid() const noexcept { return index != UINT32_MAX && generation != 0; }
};

struct MeshDraw {
    MeshHandle mesh{};
    std::array<float, 16> model{
        1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1
    };
    std::array<float, 4> base_color{1.0f, 1.0f, 1.0f, 1.0f};
    // Metallic/roughness PBR factors, [0, 1] (glTF defaults). Consumed by
    // the shader when PBR shading is enabled via SetPbrSettings; invalid
    // values reject the whole draw batch like invalid base colors.
    float metallic = 0.0f;
    float roughness = 1.0f;
    TextureHandle texture{}; // invalid handle uses the built-in 1x1 white texture
    // 2D overlay draws (sprites): depth test/write off and alpha blending on,
    // so later draws in the list paint over earlier ones. Callers submit
    // sprite draws back-to-front (see roe_sprite_renderer.h).
    bool overlay2d = false;
};

struct TriangleVertex {
    float x, y;
    float r, g, b;
};

enum class PresentResult {
    Presented,     // a frame was submitted and presented
    NeedsRecreate, // surface changed (resize/minimized/out of date); retry next frame
    Failed,
};

// Optional Vulkan 1.2 renderer. Two modes share one device, mesh store, and
// texture store: off-screen targets (tests, thumbnails) and real presentation
// to a window surface. The backend itself has no windowing dependency: the
// caller (GLFW in the native viewport app) supplies the instance extensions it
// needs and creates the surface from the instance handle, then hands ownership
// of the surface to AttachPresentationSurface. Handles cross this boundary as
// uintptr_t so this header does not include Vulkan headers.
class VulkanBackend {
public:
    VulkanBackend() = default;
    ~VulkanBackend();
    VulkanBackend(const VulkanBackend&) = delete;
    VulkanBackend& operator=(const VulkanBackend&) = delete;
    VulkanBackend(VulkanBackend&&) = delete;
    VulkanBackend& operator=(VulkanBackend&&) = delete;

    bool Initialize() noexcept;
    void Shutdown() noexcept;
    bool IsInitialized() const noexcept;
    const char* DeviceName() const noexcept;
    // Post-processing settings (v0.8): bloom, height fog, GTAO and contact
    // shadows. Invalid settings are rejected and the previous settings stay
    // active. Defaults leave every effect
    // effects off so the Fast Test baseline and existing pixel tests are
    // unchanged until a caller opts in through its quality profile.
    bool SetPostProcessSettings(const PostProcessSettings& settings,
                                std::string* error = nullptr) noexcept;
    const PostProcessSettings& GetPostProcessSettings() const noexcept;
    // Final output stage settings. Composite order is contact shadow ->
    // GTAO -> volumetric fog -> bloom (sampling the fogged image) -> ACES.
    // With all composite effects off, ACES runs per 3D draw; with composite
    // effects on, the scene pass stays untonemapped and ACES runs once in
    // the composite pass. 2D overlay draws are rendered after the composite
    // pass, so fog/bloom/ACES never touch sprites/HUD. Default is Off;
    // invalid settings are rejected
    // and the previous settings stay in effect.
    bool SetTonemapSettings(const TonemapSettings& settings) noexcept;
    TonemapSettings GetTonemapSettings() const noexcept;
    // Metallic/roughness PBR shading (v0.8): one directional light, GGX
    // (Full) or the cheap Fast Test path. Default is Off (exact flat
    // albedo) until a caller opts in through its quality profile, like
    // tonemapping; invalid settings are rejected and the previous settings
    // stay in effect. 2D overlay draws always pass through unshaded.
    bool SetPbrSettings(const PbrSettings& settings) noexcept;
    PbrSettings GetPbrSettings() const noexcept;
    // Omni-GI probe layer on screen (v0.8): CPU-measured probes are
    // uploaded to a storage buffer and composited after GTAO, before
    // volumetric fog. Quality Off (Fast Test) composites nothing and
    // the frame is identical to no Omni-GI. Invalid settings/probes are
    // rejected and the previous state stays. Metal does not composite
    // Omni-GI yet.
    bool SetOmniGiProbes(const OmniGiSettings& settings,
                         const OmniGiProbe* probes,
                         std::size_t probe_count) noexcept;
    // Omni-GI automatic loop (v0.8): the engine places and measures
    // probes itself from each frame's draw list (meshes approximated
    // by their world bounding boxes) and feeds the composite, so the
    // caller only picks a quality tier. Quality Off (Fast Test)
    // disables it and clears the field. Setting manual probes with
    // SetOmniGiProbes turns the automatic loop off. Invalid settings
    // are rejected and the previous state stays.
    bool SetOmniGiAuto(const OmniGiSettings& settings) noexcept;
    OmniGiSettings GetOmniGiSettings() const noexcept;
    // Last automatic frame's numbers (zero when the loop is off).
    OmniGiAutoStats GetOmniGiAutoStats() const noexcept;

    bool CreateOffscreenTarget(std::uint32_t width, std::uint32_t height) noexcept;
    bool ClearOffscreenTarget(float r, float g, float b, float a = 1.0f) noexcept;
    MeshHandle CreateMesh(const MeshVertex* vertices, std::uint32_t vertex_count,
                          const std::uint32_t* indices, std::uint32_t index_count) noexcept;
    bool DestroyMesh(MeshHandle mesh) noexcept;
    // Uploads tightly packed RGBA8 pixels (top-to-bottom row order) to a GPU
    // sampled image. The descriptor set is owned by the backend until
    // DestroyTexture or Shutdown.
    TextureHandle CreateTexture(const std::uint8_t* rgba_pixels, std::uint32_t width,
                                std::uint32_t height) noexcept;
    bool DestroyTexture(TextureHandle texture) noexcept;
    bool RenderIndexedMesh(MeshHandle mesh) noexcept;
    bool RenderIndexedMesh(MeshHandle mesh, const float* view_projection, const float* model) noexcept;
    // Draws all meshes in one render pass so depth testing is shared across the frame.
    bool RenderIndexedMeshes(const MeshDraw* draws, std::uint32_t draw_count,
                             const float* view_projection) noexcept;
    bool RenderTriangle(const std::array<TriangleVertex, 3>& vertices) noexcept;
    bool ReadPixel(std::uint32_t x, std::uint32_t y,
                   std::array<std::uint8_t, 4>& rgba) noexcept;

    std::uint32_t TargetWidth() const noexcept;
    std::uint32_t TargetHeight() const noexcept;

    // Presentation setup, in order: create the instance with the windowing
    // system's required extensions, create a surface from the returned
    // instance handle, then attach it. Attach picks a graphics+present
    // device, enables VK_KHR_swapchain, and builds the swapchain.
    bool CreatePresentationInstance(const char* const* extensions,
                                    std::uint32_t extension_count) noexcept;
    std::uintptr_t PresentationInstanceHandle() const noexcept;
    bool AttachPresentationSurface(std::uintptr_t surface, std::uint32_t width,
                                   std::uint32_t height) noexcept;
    bool HasPresentation() const noexcept;
    // Records the new framebuffer size; the swapchain is recreated lazily
    // before the next presented frame. Zero means minimized: presentation
    // pauses and PresentMeshes reports NeedsRecreate.
    void ResizePresentation(std::uint32_t width, std::uint32_t height) noexcept;
    PresentResult PresentMeshes(const MeshDraw* draws, std::uint32_t draw_count,
                                const float* view_projection,
                                float clear_r, float clear_g, float clear_b) noexcept;
    std::uint32_t PresentationWidth() const noexcept;
    std::uint32_t PresentationHeight() const noexcept;

private:
    struct Impl;
    Impl* impl_ = nullptr;
    TonemapSettings tonemap_settings_{}; // Off until SetTonemapSettings
    PbrSettings pbr_settings_{};         // Off until SetPbrSettings
};

} // namespace roe
