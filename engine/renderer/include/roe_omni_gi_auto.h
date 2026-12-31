#pragma once

// Omni-GI automatic update loop (v0.8, fourth slice): the engine places
// probes, measures them against the scene and hands them to the screen
// composite by itself, every frame, under the same hard budgets as the
// earlier slices. The caller no longer passes probes in; it only picks
// a quality tier (Fast Test = Off = nothing happens at all).
//
// Scene description is deliberately simple analytic geometry: axis-
// aligned boxes, planes and spheres with albedo + emissive, one
// directional light and a few point lights, with shadow rays so light
// does not pass through walls. The Vulkan backend builds this
// description from the frame's draw list (each mesh becomes its world
// axis-aligned box, tinted by its base color), so a complex mesh is
// approximated by its bounding box: bounce color and occlusion are
// approximate for concave or rotated detail. That is the honest limit
// of this slice; exact mesh queries are a later step.
//
// Placement is capped at the screen composite cap (64 Recommended /
// 256 High) so every placed probe actually reaches the screen instead
// of being stride-sampled away, and the whole field refreshes within
// ceil(probes / updates_per_frame) frames. Probes are re-placed only
// when the scene bounds move by more than half a spacing or the
// settings change; objects moving inside the bounds keep the same
// probes and only their measurements follow, which is what keeps the
// result flicker-free while things move.
//
// Quality slice (v0.8, fifth): probes carry directional light
// (first-order spherical harmonic) and six axis wall distances, the
// composite evaluates bounce for the surface normal, and measured
// surfaces reflect the previous frame's probe field, so the bounce is
// multi-bounce by feedback under the same ray/probe caps.
//
// Metal does not composite Omni-GI yet. Real-screen appearance,
// weak-PC frame cost and temporal stability on screen are NOT measured
// yet; the cost numbers below are analytic upper bounds, not timings.

#include "roe_omni_gi_measure.h"
#include "roe_omni_gi_screen.h"

#include <cstddef>
#include <vector>

namespace roe {

// Scene-description caps. They bound the per-ray intersection work no
// matter how large the submitted scene is; geometry past a cap is
// ignored by the GI scene (it still renders normally).
inline constexpr std::size_t kOmniGiAutoMaxBoxes = 1024;
inline constexpr std::size_t kOmniGiAutoMaxPlanes = 64;
inline constexpr std::size_t kOmniGiAutoMaxSpheres = 256;
inline constexpr std::size_t kOmniGiAutoMaxPointLights = 8;

// Probes the composite pass scans per pixel, by tier. Recommended is
// the weak-PC bound; High spends the full screen cap.
inline constexpr std::size_t OmniGiScreenProbeCap(OmniGiQuality quality) noexcept {
    switch (quality) {
        case OmniGiQuality::High: return kOmniGiMaxScreenProbes;
        case OmniGiQuality::Recommended: return 64;
        case OmniGiQuality::Off: return 0;
    }
    return 0;
}

struct OmniGiAutoBox {
    OmniGiVec3 min{0.0f, 0.0f, 0.0f};
    OmniGiVec3 max{0.0f, 0.0f, 0.0f};
    OmniGiColor albedo{1.0f, 1.0f, 1.0f};   // linear RGB, clamped [0, 1]
    OmniGiColor emissive{0.0f, 0.0f, 0.0f}; // outgoing radiance added as-is
};

struct OmniGiAutoPlane {
    OmniGiVec3 point{0.0f, 0.0f, 0.0f};
    OmniGiVec3 normal{0.0f, 1.0f, 0.0f}; // either side may be lit
    OmniGiColor albedo{1.0f, 1.0f, 1.0f};
    OmniGiColor emissive{0.0f, 0.0f, 0.0f};
};

struct OmniGiAutoSphere {
    OmniGiVec3 center{0.0f, 0.0f, 0.0f};
    float radius = 0.5f;
    OmniGiColor albedo{1.0f, 1.0f, 1.0f};
    OmniGiColor emissive{0.0f, 0.0f, 0.0f};
};

struct OmniGiAutoPointLight {
    OmniGiVec3 position{0.0f, 0.0f, 0.0f};
    OmniGiColor color{1.0f, 1.0f, 1.0f};
    // Irradiance scale with 1 / (1 + d^2) falloff: intensity 10 lights
    // a facing white surface at distance 2 to about 10/5/pi = 0.64.
    float intensity = 10.0f;
};

struct OmniGiAutoScene {
    std::vector<OmniGiAutoBox> boxes;
    std::vector<OmniGiAutoPlane> planes;
    std::vector<OmniGiAutoSphere> spheres;
    std::vector<OmniGiAutoPointLight> point_lights; // first 8 are used
    // Direction TO the directional light, world space.
    OmniGiVec3 directional_direction{-0.45f, 0.8f, 0.35f};
    OmniGiColor directional_color{1.0f, 1.0f, 1.0f};
    float directional_intensity = 3.0f; // 0 disables the directional light
    float ambient = 0.2f;               // constant white irradiance
    OmniGiColor environment{0.0f, 0.0f, 0.0f}; // radiance of a missed ray
};

// Answer the measurement scene query against the analytic scene: first
// hit distance, outgoing radiance (emissive + albedo * irradiance / pi,
// shadowed) and the surface normal facing the ray's open side.
// shadow_rays, when given, counts the shadow rays cast for the hit.
// hit_albedo, when given, receives the hit surface's albedo (clamped
// [0, 1]); the automatic loop uses it to add the previous frame's
// probe-field bounce on top of the direct light, which is what makes
// the bounce multi-bounce instead of single-bounce.
OmniGiRayHit QueryOmniGiAutoScene(const OmniGiAutoScene& scene,
                                  const OmniGiVec3& origin,
                                  const OmniGiVec3& direction,
                                  float max_distance,
                                  std::size_t* shadow_rays = nullptr,
                                  OmniGiColor* hit_albedo = nullptr);

struct OmniGiAutoStats {
    std::size_t probes_placed = 0;
    std::size_t probes_updated = 0;
    std::size_t rays_cast = 0;        // measurement rays this frame
    std::size_t shadow_rays_cast = 0; // shadow rays this frame
    bool replaced = false;            // probes were re-placed this frame
    OmniGiVec3 bounds_min{0.0f, 0.0f, 0.0f};
    OmniGiVec3 bounds_max{0.0f, 0.0f, 0.0f};
};

// Analytic per-frame cost upper bounds for a tier (NOT measured
// timings). Intersection tests multiply rays by scene geometry count,
// which is why the scene-description caps above exist.
struct OmniGiAutoCostEstimate {
    std::size_t max_probes = 0;
    std::size_t updates_per_frame = 0;
    std::size_t measure_rays_per_frame = 0;
    std::size_t shadow_rays_per_frame_max = 0;
    // Multi-bounce feedback: each measurement hit samples the previous
    // probe field once, so at most rays * probes probe evaluations.
    std::size_t feedback_probe_evals_per_frame_max = 0;
    std::size_t composite_scans_per_pixel = 0;
    std::size_t probe_buffer_bytes = 0;
};

inline constexpr OmniGiAutoCostEstimate
EstimateOmniGiAutoCost(const OmniGiSettings& settings) noexcept {
    OmniGiAutoCostEstimate estimate{};
    if (settings.quality == OmniGiQuality::Off) return estimate;
    const OmniGiMeasureSettings measure =
        DefaultOmniGiMeasureSettings(settings);
    estimate.max_probes = OmniGiScreenProbeCap(settings.quality);
    estimate.updates_per_frame = settings.updates_per_frame;
    estimate.measure_rays_per_frame =
        OmniGiRayBudgetPerFrame(settings, measure);
    // Every measurement hit can cast one directional plus up to
    // kOmniGiAutoMaxPointLights shadow rays.
    estimate.shadow_rays_per_frame_max =
        estimate.measure_rays_per_frame * (1 + kOmniGiAutoMaxPointLights);
    estimate.feedback_probe_evals_per_frame_max =
        estimate.measure_rays_per_frame * estimate.max_probes;
    estimate.composite_scans_per_pixel = estimate.max_probes;
    estimate.probe_buffer_bytes =
        estimate.max_probes * sizeof(OmniGiGpuProbe);
    return estimate;
}

// The automatic loop. Configure once with a quality tier, then call
// Frame(scene) once per rendered frame with the current scene
// description; probes() is ready to hand to the screen composite
// (PackOmniGiProbesForScreen / ApplyOmniGiToPixel) with no caller
// bookkeeping. Quality Off clears the field and casts no rays.
class OmniGiAutoSystem {
public:
    OmniGiAutoSystem() = default;
    explicit OmniGiAutoSystem(const OmniGiSettings& settings) {
        Configure(settings);
    }

    // Changing quality, spacing or budget re-places the field on the
    // next frame. Strength-only changes keep the field.
    void Configure(const OmniGiSettings& settings);
    const OmniGiSettings& settings() const noexcept { return settings_; }

    OmniGiAutoStats Frame(const OmniGiAutoScene& scene);
    const std::vector<OmniGiProbe>& probes() const noexcept { return probes_; }
    void Reset() noexcept;

private:
    OmniGiSettings settings_{};
    OmniGiMeasureSettings measure_{};
    OmniGiUpdateScheduler scheduler_{0};
    std::vector<OmniGiProbe> probes_;
    OmniGiVec3 placed_bounds_min_{0.0f, 0.0f, 0.0f};
    OmniGiVec3 placed_bounds_max_{0.0f, 0.0f, 0.0f};
    bool placement_valid_ = false;
};

} // namespace roe
